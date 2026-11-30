#include <asio.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "orm_query.h"
#include "pg_prepared_cache.h"
#include "pg_wire_collect.h"
#include "pg_wire_result.h"

namespace
{

constexpr const char *bench_sql =
    "SELECT g, repeat(md5(g::text), 80) FROM generate_series(1, 2000) AS g";

double megabytes(std::size_t bytes)
{
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

struct value_digest
{
    std::uint64_t value = 14695981039346656037ULL;

    void bytes(std::string_view data)
    {
        for (unsigned char byte : data)
        {
            value ^= byte;
            value *= 1099511628211ULL;
        }
    }

    void number(std::uint64_t number)
    {
        for (unsigned int i = 0; i < 8; ++i)
        {
            const auto byte = static_cast<std::uint8_t>(number >> (i * 8));
            bytes(std::string_view(reinterpret_cast<const char *>(&byte), 1));
        }
    }

    void text(std::string_view data)
    {
        number(data.size());
        bytes(data);
    }
};

}// namespace

int main(int argc, char **argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string conf = argc > 1 ? argv[1] : "conf/orm.conf";
    auto ioc = std::make_shared<asio::io_context>();
    orm::init_orm_conn_pool(ioc, conf);
    if (!orm::get_orm_conn_pool_obj()["pg"])
    {
        std::printf("SETUP_FAIL no [pg] pool\n");
        return 2;
    }

    int failures = 0;
    bool completed = false;
    asio::co_spawn(
        *ioc,
        [&]() -> asio::awaitable<void>
        {
            orm::db_conn link("pg");
            link.lock_conn(true);
            link.pg_select_conn = co_await link.conn_obj->async_get_pg_select_conn();
            if (!link.pg_select_conn || link.pg_select_conn->isclose)
            {
                std::printf("FAIL pg_connect\n");
                ++failures;
                co_return;
            }

            orm::pg_prepared_cache cache(link.pg_select_conn);
            orm::pg_prepared_weak_ptr preferred;
            orm::pg_wire_result raw;
            const std::vector<http::obj_val> no_params;

            const auto raw_begin = std::chrono::steady_clock::now();
            unsigned int raw_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, bench_sql, no_params, preferred, raw, preferred);
            const auto raw_cold_end = std::chrono::steady_clock::now();
            std::string finalize_error;
            const bool cold_finalized = raw.finalize(finalize_error);
            if (raw_rows != 2000 || !raw.ready || !cold_finalized || raw.row_count() != 2000 ||
                raw.row_payload(0).empty() || !link.pg_select_conn->error_msg.empty())
            {
                std::printf("FAIL raw_cold rows=%u ready=%d span=%zu err=%s\n", raw_rows,
                            raw.ready, raw.row_count(), link.pg_select_conn->error_msg.c_str());
                ++failures;
            }
            else
            {
                std::printf("PASS raw_cold rows=%u bytes=%zu (%.2f MiB) spans=%zu\n", raw_rows,
                            raw.byte_count(), megabytes(raw.byte_count()), raw.row_count());
            }

            const std::size_t bench_bytes = raw.byte_count();

            constexpr int raw_rounds = 20;
            std::size_t raw_total = 0;
            bool raw_ok = true;
            const auto raw_warm_begin = std::chrono::steady_clock::now();
            for (int i = 0; i < raw_rounds; ++i)
            {
                raw_rows = co_await orm::pg_async_fetch_prepared_wire(
                    *link.pg_select_conn, cache, bench_sql, no_params, preferred, raw, preferred);
                raw_total += raw.byte_count();
                if (raw_rows != 2000 || !raw.ready)
                    raw_ok = false;
            }
            const auto raw_warm_end = std::chrono::steady_clock::now();
            if (!raw_ok)
            {
                std::printf("FAIL raw_warm err=%s\n", link.pg_select_conn->error_msg.c_str());
                ++failures;
            }
            else
            {
                const double seconds = std::chrono::duration<double>(raw_warm_end - raw_warm_begin).count();
                std::printf("PASS raw_warm rounds=%d total=%.2f MiB throughput=%.2f MiB/s %.0f rows/s\n",
                            raw_rounds, megabytes(raw_total), megabytes(raw_total) / seconds,
                            2000.0 * raw_rounds / seconds);
            }

            auto decode_binary_rows = [&](std::size_t &decoded)
            {
                bool ok = raw.consume([&](std::size_t index,
                                          const std::vector<orm::col_value_variant> &values,
                                          const std::vector<std::string> &)
                {
                    ++decoded;
                    const std::int64_t expected = static_cast<std::int64_t>(index + 1);
                    return values.size() == 2 &&
                           std::get<std::int64_t>(values[0]) == expected &&
                           std::get<std::int64_t>(values[1]) == expected * 2;
                }, finalize_error);
                return ok && decoded == 3;
            };

            orm::pg_prepared_weak_ptr binary_preferred;
            const std::string binary_sql =
                "SELECT g, g * 2 FROM generate_series(1, 3) AS g";
            const unsigned int cold_binary_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, binary_sql, no_params, binary_preferred, raw,
                binary_preferred);
            const bool cold_text_formats =
                raw.col_formats.size() == 2 && raw.col_formats[0] == 0 && raw.col_formats[1] == 0;
            std::size_t cold_decoded = 0;
            const bool cold_values_ok = decode_binary_rows(cold_decoded);
            const unsigned int warm_binary_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, binary_sql, no_params, binary_preferred, raw,
                binary_preferred);
            const bool warm_binary_formats =
                raw.col_formats.size() == 2 && raw.col_formats[0] == 1 && raw.col_formats[1] == 1;
            std::size_t warm_decoded = 0;
            const bool warm_values_ok = decode_binary_rows(warm_decoded);
            if (cold_binary_rows != 3 || warm_binary_rows != 3 || !cold_text_formats ||
                !warm_binary_formats || !cold_values_ok || !warm_values_ok)
            {
                std::printf("FAIL raw_binary_values cold=%u warm=%u cold_decoded=%zu warm_decoded=%zu err=%s\n",
                            cold_binary_rows, warm_binary_rows, cold_decoded, warm_decoded,
                            finalize_error.c_str());
                ++failures;
            }
            else
            {
                std::printf("PASS raw_binary_values cold_text=3 warm_binary=3 exact=1\n");
            }

            {
                orm::pg_prepared_weak_ptr types_preferred;
                const std::string types_sql =
                    "SELECT true, 1234.5678::numeric(18,4), DATE '2000-01-02', "
                    "TIME '01:02:03.123456', TIMETZ '01:02:03.123456+00', "
                    "TIMESTAMP '2000-01-02 03:04:05.123456', "
                    "TIMESTAMPTZ '2000-01-02 03:04:05.123456+00', 123::oid";
                std::size_t type_callbacks = 0;
                bool types_ok = true;
                for (int round = 0; round < 2; ++round)
                {
                    const unsigned int type_rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, types_sql, no_params, types_preferred, raw,
                        types_preferred);
                    const bool round_ok = raw.consume(
                        [&](std::size_t, const std::vector<orm::col_value_variant> &values,
                            const std::vector<std::string> &)
                {
                    ++type_callbacks;
                    if (values.size() != 8)
                        return false;
                            const std::string_view expected[] = {
                                "1234.5678", "2000-01-02", "01:02:03.123456",
                                "01:02:03.123456+00", "2000-01-02 03:04:05.123456",
                                "2000-01-02 03:04:05.123456+00"};
                            if (std::get<std::int64_t>(values[0]) != 1 ||
                                std::get<std::uint64_t>(values[7]) != 123)
                                return false;
                            for (std::size_t i = 0; i < 6; ++i)
                                if (std::get<std::string_view>(values[i + 1]) != expected[i])
                                    return false;
                            return true;
                        }, finalize_error);
                    types_ok = types_ok && type_rows == 1 && round_ok;
                }
                if (!types_ok || type_callbacks != 2)
                {
                    std::printf("FAIL raw_binary_types callbacks=%zu err=%s\n", type_callbacks,
                                finalize_error.c_str());
                    ++failures;
                }
                else
                {
                    std::printf("PASS raw_binary_types cold_warm numeric_date_time_timestamp_oid\n");
                }
            }

            {
                orm::pg_prepared_weak_ptr edge_preferred;
                const std::string edge_sql =
                    "SELECT '-0.00120'::numeric, '0.000'::numeric, '1e10'::numeric(20,0), "
                    "'NaN'::numeric, 'Infinity'::numeric, '-Infinity'::numeric, "
                    "TIMESTAMP '1969-12-31 23:59:59.999999', "
                    "TIMETZ '23:02:03-05:30', NULL::int";
                bool edge_ok = true;
                std::size_t edge_callbacks = 0;
                for (int round = 0; round < 2; ++round)
                {
                    const unsigned int edge_rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, edge_sql, no_params, edge_preferred, raw,
                        edge_preferred);
                    const bool round_ok = raw.consume(
                        [&](std::size_t, const std::vector<orm::col_value_variant> &values,
                            const std::vector<std::string> &)
                {
                    ++edge_callbacks;
                    if (values.size() != 9)
                        return false;
                    const std::string_view expected[] = {"-0.00120", "0.000", "10000000000", "NaN",
                                                         "Infinity", "-Infinity",
                                                         "1969-12-31 23:59:59.999999",
                                                         "23:02:03-05:30"};
                            for (std::size_t i = 0; i < 8; ++i)
                                if (std::get<std::string_view>(values[i]) != expected[i])
                                    return false;
                            return std::holds_alternative<std::monostate>(values[8]);
                        }, finalize_error);
                    edge_ok = edge_ok && edge_rows == 1 && round_ok;
                }
                if (!edge_ok || edge_callbacks != 2)
                {
                    std::printf("FAIL raw_binary_edges callbacks=%zu err=%s\n", edge_callbacks,
                                finalize_error.c_str());
                    ++failures;
                }
                else
                {
                    std::printf("PASS raw_binary_edges cold_warm numeric_special_preepoch_timetz_null\n");
                }
            }

            {
                struct item_value
                {
                    std::int64_t id = 0;
                    std::int64_t price = 0;
                    std::int64_t quantity = 0;
                    std::int64_t rating_score = 0;
                    std::int64_t rating_count = 0;
                    bool active = false;
                    std::string name;
                    std::string category;
                    std::string tags;
                };
                std::vector<item_value> items;
                const std::string items_sql =
                    "SELECT id,name,category,price,quantity,active,tags,rating_score,rating_count "
                    "FROM items WHERE price BETWEEN $1 AND $2 LIMIT $3";
                const std::vector<http::obj_val> item_params = {
                    http::obj_val(10), http::obj_val(50), http::obj_val(3)};
                orm::pg_prepared_weak_ptr items_preferred;
                auto collect_items = [&]() -> asio::awaitable<std::uint64_t>
                {
                    items.clear();
                    const unsigned int rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, items_sql, item_params, items_preferred, raw,
                        items_preferred);
                    bool ok = rows == 3 && raw.consume(
                        [&](std::size_t, const std::vector<orm::col_value_variant> &values,
                            const std::vector<std::string> &)
                        {
                            if (values.size() != 9)
                                return false;
                            const auto *id = std::get_if<std::int64_t>(&values[0]);
                            const auto *name = std::get_if<std::string_view>(&values[1]);
                            const auto *category = std::get_if<std::string_view>(&values[2]);
                            const auto *price = std::get_if<std::int64_t>(&values[3]);
                            const auto *quantity = std::get_if<std::int64_t>(&values[4]);
                            const auto *active = std::get_if<std::int64_t>(&values[5]);
                            const auto *tags = std::get_if<std::string_view>(&values[6]);
                            const auto *score = std::get_if<std::int64_t>(&values[7]);
                            const auto *count = std::get_if<std::int64_t>(&values[8]);
                            if (!id || !name || !category || !price || !quantity || !active ||
                                !tags || !score || !count)
                                return false;
                            items.push_back(item_value{*id, *price, *quantity, *score, *count,
                                                       *active != 0, std::string(*name),
                                                       std::string(*category), std::string(*tags)});
                            return true;
                        }, finalize_error);
                    if (!ok || items.size() != 3 || !link.pg_select_conn->error_msg.empty())
                        co_return 0;
                    std::sort(items.begin(), items.end(), [](const auto &left, const auto &right)
                    {
                        return left.id < right.id;
                    });
                    value_digest digest;
                    digest.number(items.size());
                    for (const auto &item : items)
                    {
                        digest.number(static_cast<std::uint64_t>(item.id));
                        digest.text(item.name);
                        digest.text(item.category);
                        digest.number(static_cast<std::uint64_t>(item.price));
                        digest.number(static_cast<std::uint64_t>(item.quantity));
                        digest.number(item.active ? 1 : 0);
                        digest.text(item.tags);
                        digest.number(static_cast<std::uint64_t>(item.rating_score));
                        digest.number(static_cast<std::uint64_t>(item.rating_count));
                    }
                    co_return digest.value;
                };
                const std::uint64_t cold_items_digest = co_await collect_items();
                const std::uint64_t warm_items_digest = co_await collect_items();

                struct fortune_value
                {
                    std::int64_t id;
                    std::string message;
                };
                std::vector<fortune_value> fortunes;
                orm::pg_prepared_weak_ptr fortunes_preferred;
                auto collect_fortunes = [&]() -> asio::awaitable<std::uint64_t>
                {
                    fortunes.clear();
                    const unsigned int rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, "SELECT id,message FROM fortune", no_params,
                        fortunes_preferred, raw, fortunes_preferred);
                    fortunes.push_back(fortune_value{
                        0, "Additional fortune added at request time."});
                    bool ok = rows > 0 && raw.consume(
                        [&](std::size_t, const std::vector<orm::col_value_variant> &values,
                            const std::vector<std::string> &)
                        {
                            const auto *id = std::get_if<std::int64_t>(&values[0]);
                            const auto *message = std::get_if<std::string_view>(&values[1]);
                            if (values.size() != 2 || !id || !message)
                                return false;
                            fortunes.push_back(fortune_value{*id, std::string(*message)});
                            return true;
                        }, finalize_error);
                    if (!ok || fortunes.size() != rows + 1 ||
                        !link.pg_select_conn->error_msg.empty())
                        co_return 0;
                    std::sort(fortunes.begin(), fortunes.end(), [](const auto &left, const auto &right)
                    {
                        if (left.message != right.message)
                            return left.message < right.message;
                        return left.id < right.id;
                    });
                    value_digest digest;
                    digest.number(fortunes.size());
                    for (const auto &fortune : fortunes)
                    {
                        digest.number(static_cast<std::uint64_t>(fortune.id));
                        digest.text(fortune.message);
                    }
                    co_return digest.value;
                };
                const std::uint64_t cold_fortunes_digest = co_await collect_fortunes();
                const std::uint64_t warm_fortunes_digest = co_await collect_fortunes();
                if (cold_items_digest == 0 || cold_items_digest != warm_items_digest ||
                    cold_fortunes_digest == 0 || cold_fortunes_digest != warm_fortunes_digest)
                {
                    std::printf("FAIL controller_data_values cold_warm_mismatch err=%s\n",
                                finalize_error.c_str());
                    ++failures;
                }
                else
                {
                    std::printf("PASS controller_data_values cold_warm_exact=1\n");
                }
                std::printf("INFO correctness_digests items=%016llx fortunes=%016llx\n",
                            static_cast<unsigned long long>(cold_items_digest),
                            static_cast<unsigned long long>(cold_fortunes_digest));
            }

            orm::pg_prepared_weak_ptr error_preferred;
            unsigned int error_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, "SELECT nope FROM _wire_missing_table", no_params,
                error_preferred, raw, error_preferred);
            if (error_rows != 0 || link.pg_select_conn->error_msg.empty() ||
                link.pg_select_conn->isclose)
            {
                std::printf("FAIL raw_error_drain err=%s\n",
                            link.pg_select_conn->error_msg.c_str());
                ++failures;
            }
            else
            {
                std::printf("PASS raw_error_drain err=%s\n",
                            link.pg_select_conn->error_msg.c_str());
            }

            orm::pg_prepared_weak_ptr param_preferred;
            const std::string param_sql = "SELECT $1::int";
            unsigned int param_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, param_sql, {http::obj_val(1)}, param_preferred, raw,
                param_preferred);
            const unsigned int bad_param_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, param_sql, {http::obj_val("not-an-int")},
                param_preferred, raw, param_preferred);
            const bool bad_param_had_error = !link.pg_select_conn->error_msg.empty();
            param_rows += co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, param_sql, {http::obj_val(2)}, param_preferred, raw,
                param_preferred);
            if (param_rows != 2 || bad_param_rows != 0 || !bad_param_had_error ||
                !link.pg_select_conn->error_msg.empty() || link.pg_select_conn->isclose)
            {
                std::printf("FAIL raw_warm_error_reuse rows=%u bad=%u err=%s\n", param_rows,
                            bad_param_rows, link.pg_select_conn->error_msg.c_str());
                ++failures;
            }
            else
            {
                std::printf("PASS raw_warm_error_reuse rows=2 bad=0\n");
            }

            {
                orm::pg_prepared_weak_ptr stale_preferred;
                const std::string stale_sql = "SELECT 271828";
                const unsigned int stale_rows = co_await orm::pg_async_fetch_prepared_wire(
                    *link.pg_select_conn, cache, stale_sql, no_params, stale_preferred, raw,
                    stale_preferred);
                auto stale_entry = cache.find(stale_sql);
                if (stale_rows != 1 || !stale_entry)
                {
                    std::printf("FAIL raw_missing_statement_setup rows=%u err=%s\n", stale_rows,
                                link.pg_select_conn->error_msg.c_str());
                    ++failures;
                }
                else
                {
                    orm::pg_prepared_weak_ptr deallocate_preferred;
                    co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache,
                        "DEALLOCATE " + stale_entry->meta.stmt_name, no_params,
                        deallocate_preferred, raw, deallocate_preferred);
                    const auto before_stale = link.pg_select_conn->query_num;
                    const unsigned int stale_error_rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, stale_sql, no_params, stale_preferred, raw,
                        stale_preferred);
                    const auto stale_writes =
                        link.pg_select_conn->query_num - before_stale;
                    const bool stale_had_error = !link.pg_select_conn->error_msg.empty();
                    const unsigned int recovered_rows = co_await orm::pg_async_fetch_prepared_wire(
                        *link.pg_select_conn, cache, stale_sql, no_params, stale_preferred, raw,
                        stale_preferred);
                    if (stale_error_rows != 0 || !stale_had_error || stale_writes != 1 ||
                        recovered_rows != 1 || !link.pg_select_conn->error_msg.empty() ||
                        link.pg_select_conn->isclose)
                    {
                        std::printf("FAIL raw_missing_statement_recovery bad=%u writes=%llu rows=%u err=%s\n",
                                    stale_error_rows,
                                    static_cast<unsigned long long>(stale_writes),
                                    recovered_rows, link.pg_select_conn->error_msg.c_str());
                        ++failures;
                    }
                    else
                    {
                        std::printf("PASS raw_missing_statement_no_retry_then_recovery writes=1\n");
                    }
                }
            }

            {
                orm::db_conn wrapper("pg");
                orm::pg_prepared_weak_ptr wrapper_preferred;
                orm::pg_prepared_weak_ptr wrapper_used;
                orm::pg_wire_result wrapper_raw;
                const std::string wrapper_sql = "SELECT g, g * 2 FROM generate_series(1, 3) AS g";
                unsigned int wrapper_rows = co_await wrapper.async_query_prepared_wire_all(
                    wrapper_sql, no_params, wrapper_preferred, wrapper_raw, wrapper_used);
                auto first_owner = wrapper_used.lock() ? wrapper_used.lock()->owner.lock() : nullptr;
                const bool first_released = first_owner && first_owner->pooled_ &&
                    first_owner->pg_select_use_state() == orm::pg_conn_base::pg_select_state::idle &&
                    !wrapper.pg_select_conn;
                wrapper_preferred = wrapper_used;
                wrapper_rows += co_await wrapper.async_query_prepared_wire_all(
                    wrapper_sql, no_params, wrapper_preferred, wrapper_raw, wrapper_used);
                auto second_owner = wrapper_used.lock() ? wrapper_used.lock()->owner.lock() : nullptr;
                std::size_t decoded = 0;
                bool decode_ok = wrapper_raw.consume([&](std::size_t, const std::vector<orm::col_value_variant> &values,
                                                         const std::vector<std::string> &)
                {
                    ++decoded;
                    return values.size() == 2 && std::get<std::int64_t>(values[0]) ==
                                                   static_cast<std::int64_t>(decoded) &&
                           std::get<std::int64_t>(values[1]) == static_cast<std::int64_t>(decoded * 2);
                }, finalize_error);
                if (wrapper_rows != 6 || !first_released || first_owner != second_owner ||
                    !decode_ok || decoded != 3 || wrapper_raw.row_count() != 0 || !wrapper.error_msg.empty())
                {
                    std::printf("FAIL wire_wrapper rows=%u released=%d affine=%d decoded=%zu err=%s\n",
                                wrapper_rows, first_released, first_owner == second_owner, decoded,
                                wrapper.error_msg.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS wire_wrapper rows=6 released_before_finalize=1 affine=1 decoded=3\n");

                wrapper_rows = co_await wrapper.async_query_prepared_wire_all(
                    "SELECT nope FROM _wire_missing_table", no_params, wrapper_preferred,
                    wrapper_raw, wrapper_used);
                if (wrapper_rows != 0 || !wrapper.iserror || wrapper.error_msg.empty() ||
                    wrapper.pg_select_conn || !wrapper_raw.nodes.empty())
                {
                    std::printf("FAIL wire_wrapper_error err=%s\n", wrapper.error_msg.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS wire_wrapper_error_drained_and_released\n");
                wrapper.clear();
            }

            {
                orm::db_conn abnormal("pg");
                auto abnormal_conn = co_await abnormal.conn_obj->async_get_pg_select_conn();
                {
                    orm::db_conn::pg_wire_use_guard guard(&abnormal, abnormal_conn, false);
                }
                bool abnormal_queued = false;
                for (const auto &slot : abnormal.conn_obj->slots)
                {
                    for (const auto &idle : slot->pg_select_pool)
                        abnormal_queued = abnormal_queued || idle == abnormal_conn;
                }
                if (!abnormal_conn->isclose || abnormal_queued)
                {
                    std::printf("FAIL abnormal_guard_close_and_drop closed=%d queued=%d\n",
                                abnormal_conn->isclose, abnormal_queued);
                    ++failures;
                }
                else
                    std::printf("PASS abnormal_guard_close_and_drop\n");
            }

            {
                auto cancel_link = std::make_shared<orm::db_conn>("pg");
                auto cancel_out = std::make_shared<orm::pg_wire_result>();
                orm::pg_prepared_weak_ptr cancel_preferred;
                orm::pg_prepared_weak_ptr cancel_used;
                unsigned int warm_rows = co_await cancel_link->async_query_prepared_wire_all(
                    "SELECT 42", no_params, cancel_preferred, *cancel_out, cancel_used);
                auto cancel_owner = cancel_used.lock() ? cancel_used.lock()->owner.lock() : nullptr;
                cancel_preferred = cancel_used;
                asio::cancellation_signal cancel_signal;
                asio::steady_timer cancel_timer(*ioc);
                cancel_timer.expires_after(std::chrono::milliseconds(100));
                cancel_timer.async_wait([&](const asio::error_code &ec)
                {
                    if (!ec)
                        cancel_signal.emit(asio::cancellation_type::terminal);
                });
                auto cancelled_query = asio::co_spawn(
                    *ioc,
                    [cancel_link, cancel_out, &no_params, &cancel_preferred, &cancel_used]() -> asio::awaitable<void>
                    {
                        co_await cancel_link->async_query_prepared_wire_all(
                            "SELECT pg_sleep(10)", no_params, cancel_preferred, *cancel_out, cancel_used);
                    },
                    asio::bind_cancellation_slot(cancel_signal.slot(), asio::use_future));
                asio::steady_timer cancel_delay(*ioc);
                cancel_delay.expires_after(std::chrono::milliseconds(200));
                co_await cancel_delay.async_wait(asio::use_awaitable);
                cancelled_query.get();
                bool cancel_queued = false;
                for (const auto &slot : cancel_link->conn_obj->slots)
                {
                    for (const auto &idle : slot->pg_select_pool)
                        cancel_queued = cancel_queued || idle == cancel_owner;
                }
                if (warm_rows != 1 || !cancel_owner || !cancel_owner->isclose || cancel_queued ||
                    cancel_out->nodes.empty() == false)
                {
                    std::printf("FAIL cancellation_close_and_drop closed=%d queued=%d bytes=%zu\n",
                                cancel_owner && cancel_owner->isclose, cancel_queued, cancel_out->byte_count());
                    ++failures;
                }
                else
                    std::printf("PASS cancellation_close_and_drop\n");

                orm::db_conn after_cancel("pg");
                orm::pg_prepared_weak_ptr after_preferred;
                orm::pg_prepared_weak_ptr after_used;
                orm::pg_wire_result after_out;
                if (co_await after_cancel.async_query_prepared_wire_all(
                        "SELECT 42", no_params, after_preferred, after_out, after_used) != 1 ||
                    !after_out.ready || after_cancel.iserror)
                {
                    std::printf("FAIL cancellation_pool_reuse err=%s\n", after_cancel.error_msg.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS cancellation_pool_reuse\n");
            }

            {
                orm::db_conn transaction("pg");
                transaction.lock_conn(true);
                orm::pg_prepared_weak_ptr transaction_preferred;
                orm::pg_prepared_weak_ptr transaction_used;
                orm::pg_wire_result transaction_out;
                co_await transaction.async_query_prepared_wire_all(
                    "BEGIN", no_params, transaction_preferred, transaction_out, transaction_used);
                const bool began = transaction.pg_select_conn && transaction.pg_select_conn->in_transaction();
                co_await transaction.async_query_prepared_wire_all(
                    "SELECT * FROM _wire_missing_table", no_params,
                    transaction_used, transaction_out, transaction_used);
                const bool error_keeps_transaction = transaction.iserror &&
                    transaction.pg_select_conn && transaction.pg_select_conn->in_transaction();
                transaction.iserror = false;
                transaction.error_msg.clear();
                co_await transaction.async_query_prepared_wire_all(
                    "ROLLBACK", no_params, transaction_used, transaction_out, transaction_used);
                if (!began || !error_keeps_transaction || !transaction.pg_select_conn ||
                    transaction.pg_select_conn->in_transaction() || transaction.iserror)
                {
                    std::printf("FAIL transaction_status began=%d error_in_tx=%d err=%s\n",
                                began, error_keeps_transaction, transaction.error_msg.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS transaction_status_begin_error_rollback\n");
                transaction.lock_conn(false);
                transaction.conn_obj->back_pg_select_conn(std::move(transaction.pg_select_conn));
            }

            {
                auto pool = orm::get_orm_conn_pool_obj()["pg"];
                auto open_transaction = co_await pool->async_get_pg_select_conn();
                open_transaction->set_wire_transaction_status('T');
                pool->back_pg_select_conn(open_transaction);
                auto reused = co_await pool->async_get_pg_select_conn();
                if (open_transaction->isclose == false || reused.get() == open_transaction.get() ||
                    reused->in_transaction())
                {
                    std::printf("FAIL pool_rejects_open_transaction closed=%d same=%d in_tx=%d\n",
                                open_transaction->isclose, reused.get() == open_transaction.get(),
                                reused->in_transaction());
                    ++failures;
                }
                else
                    std::printf("PASS pool_rejects_open_transaction\n");
                pool->back_pg_select_conn(std::move(reused));
            }

            {
                auto pool = orm::get_orm_conn_pool_obj()["pg"];
                auto open_transaction = co_await pool->async_get_pg_select_conn();
                pool->back_pg_select_conn(open_transaction);
                if (!open_transaction->try_reserve_pg_select())
                {
                    std::printf("FAIL reserved_transaction_setup\n");
                    ++failures;
                }
                else
                {
                    open_transaction->set_wire_transaction_status('T');
                    pool->release_pg_select_reservation(open_transaction);
                    auto reused = co_await pool->async_get_pg_select_conn();
                    if (!open_transaction->isclose || reused.get() == open_transaction.get() ||
                        reused->in_transaction())
                    {
                        std::printf("FAIL reserved_pool_rejects_open_transaction closed=%d same=%d in_tx=%d\n",
                                    open_transaction->isclose, reused.get() == open_transaction.get(),
                                    reused->in_transaction());
                        ++failures;
                    }
                    else
                        std::printf("PASS reserved_pool_rejects_open_transaction\n");
                    pool->back_pg_select_conn(std::move(reused));
                }
            }

            {
                orm::db_conn reserved_link("pg");
                auto reserved_conn = co_await reserved_link.conn_obj->async_get_pg_select_conn();
                reserved_link.conn_obj->back_pg_select_conn(reserved_conn);
                if (!reserved_conn->try_reserve_pg_select())
                {
                    std::printf("FAIL reserved_waiter_setup\n");
                    ++failures;
                }
                else
                {
                    asio::steady_timer wake_delay(*ioc);
                    auto waiter = std::make_shared<orm::orm_conn_waiter>(wake_delay.get_executor());
                    std::atomic_bool waiter_woke{false};
                    waiter->timer.expires_after(std::chrono::hours(1));
                    waiter->timer.async_wait([&, waiter](const asio::error_code &)
                    {
                        waiter_woke.store(true);
                    });
                    auto &slot = reserved_link.conn_obj->slots[reserved_conn->conn_link->slot_index];
                    {
                        std::lock_guard<std::mutex> lock(slot->select_mutex);
                        waiter->it = slot->select_waiters.insert(slot->select_waiters.end(), waiter);
                        waiter->listed = true;
                    }
                    reserved_conn->isclose = true;
                    reserved_link.conn_obj->release_pg_select_reservation(reserved_conn);
                    wake_delay.expires_after(std::chrono::milliseconds(10));
                    co_await wake_delay.async_wait(asio::use_awaitable);
                    bool still_queued = false;
                    for (const auto &idle : slot->pg_select_pool)
                        still_queued = still_queued || idle == reserved_conn;
                    if (!waiter_woke.load() || still_queued)
                    {
                        std::printf("FAIL closed_reservation_wakes_waiter woke=%d queued=%d\n",
                                    waiter_woke.load(), still_queued);
                        ++failures;
                    }
                    else
                        std::printf("PASS closed_reservation_wakes_waiter\n");
                }
            }

            orm::pg_result_set old;
            constexpr int old_rounds = 5;
            std::size_t old_total = 0;
            bool old_ok = true;
            const auto old_begin = std::chrono::steady_clock::now();
            for (int i = 0; i < old_rounds; ++i)
            {
                unsigned int rows = co_await link.async_query_prepared_all(bench_sql, no_params, old);
                old_total += old.data.size();
                if (rows != 2000 || old.row_count() != 2000 || !link.error_msg.empty())
                    old_ok = false;
            }
            const auto old_end = std::chrono::steady_clock::now();
            if (!old_ok)
            {
                std::printf("FAIL old_collector err=%s\n", link.error_msg.c_str());
                ++failures;
            }
            else
            {
                const double seconds = std::chrono::duration<double>(old_end - old_begin).count();
                std::printf("PASS old_collector rounds=%d total=%.2f MiB throughput=%.2f MiB/s %.0f rows/s\n",
                            old_rounds, megabytes(old_total), megabytes(old_total) / seconds,
                            2000.0 * old_rounds / seconds);
            }

            const double cold_ms =
                std::chrono::duration<double, std::milli>(raw_cold_end - raw_begin).count();
            std::printf("INFO raw_cold_ms=%.2f raw_nodes=%zu prepared_cache=%zu\n", cold_ms,
                        bench_bytes / orm::wire::node_bytes + 1, cache.size());

            link.lock_conn(false);
            if (link.pg_select_conn)
                link.conn_obj->back_pg_select_conn(std::move(link.pg_select_conn));
            co_return;
        },
        [&](std::exception_ptr error)
        {
            completed = true;
            try
            {
                if (error)
                    std::rethrow_exception(error);
            }
            catch (const std::exception &exception)
            {
                std::printf("FAIL probe_exception: %s\n", exception.what());
                ++failures;
            }
            catch (...)
            {
                std::printf("FAIL probe_unknown_exception\n");
                ++failures;
            }
        });
    ioc->run();
    if (!completed)
    {
        std::printf("FAIL probe_coroutine_incomplete\n");
        ++failures;
    }
    orm::init_orm_conn_pool_release();
    std::printf(failures ? "WIRE_PROBE FAIL %d\n" : "WIRE_PROBE ALL PASS\n", failures);
    return failures ? 1 : 0;
}
