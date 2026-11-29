#include <asio.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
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

}// namespace

int main(int argc, char **argv)
{
    const std::string conf = argc > 1 ? argv[1] : "conf/orm.conf";
    auto ioc = std::make_shared<asio::io_context>();
    orm::init_orm_conn_pool(ioc, conf);
    if (!orm::get_orm_conn_pool_obj()["pg"])
    {
        std::printf("SETUP_FAIL no [pg] pool\n");
        return 2;
    }

    int failures = 0;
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

            orm::pg_prepared_weak_ptr binary_preferred;
            const std::string binary_sql =
                "SELECT g, g * 2 FROM generate_series(1, 3) AS g";
            unsigned int binary_rows = co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, binary_sql, no_params, binary_preferred, raw,
                binary_preferred);
            binary_rows += co_await orm::pg_async_fetch_prepared_wire(
                *link.pg_select_conn, cache, binary_sql, no_params, binary_preferred, raw,
                binary_preferred);
            const bool binary_finalized = raw.finalize(finalize_error);
            if (binary_rows != 6 || !binary_finalized || raw.row_count() != 3 || raw.col_formats.size() != 2 ||
                raw.col_formats[0] != 1 || raw.col_formats[1] != 1)
            {
                std::printf("FAIL raw_binary_warm rows=%u formats=%zu err=%s\n", binary_rows,
                            raw.col_formats.size(), link.pg_select_conn->error_msg.c_str());
                ++failures;
            }
            else
            {
                std::printf("PASS raw_binary_warm rows=3 formats=binary\n");
            }

            {
                orm::pg_prepared_weak_ptr types_preferred;
                const std::string types_sql =
                    "SELECT true, 1234.5678::numeric(18,4), DATE '2000-01-02', "
                    "TIME '01:02:03.123456', TIMETZ '01:02:03.123456+00', "
                    "TIMESTAMP '2000-01-02 03:04:05.123456', "
                    "TIMESTAMPTZ '2000-01-02 03:04:05.123456+00', 123::oid";
                const unsigned int type_rows = co_await orm::pg_async_fetch_prepared_wire(
                    *link.pg_select_conn, cache, types_sql, no_params, types_preferred, raw,
                    types_preferred);
                std::size_t type_callbacks = 0;
                bool types_ok = raw.consume([&](std::size_t, const std::vector<orm::col_value_variant> &values,
                                                const std::vector<std::string> &)
                {
                    ++type_callbacks;
                    if (values.size() != 8)
                        return false;
                    const std::string_view expected[] = {"1234.5678", "2000-01-02", "01:02:03.123456",
                                                         "01:02:03.123456+00", "2000-01-02 03:04:05.123456",
                                                         "2000-01-02 03:04:05.123456"};
                    if (std::get<std::int64_t>(values[0]) != 1 ||
                        std::get<std::uint64_t>(values[7]) != 123)
                        return false;
                    for (std::size_t i = 0; i < 6; ++i)
                        if (std::get<std::string_view>(values[i + 1]) != expected[i])
                            return false;
                    return true;
                }, finalize_error);
                if (type_rows != 1 || !types_ok || type_callbacks != 1)
                {
                    std::printf("FAIL raw_binary_types rows=%u callbacks=%zu err=%s\n", type_rows,
                                type_callbacks, finalize_error.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS raw_binary_types numeric_date_time_timestamp_oid\n");
            }

            {
                orm::pg_prepared_weak_ptr edge_preferred;
                const std::string edge_sql =
                    "SELECT '-0.00120'::numeric, '0.000'::numeric, '1e10'::numeric(20,0), "
                    "'NaN'::numeric, 'Infinity'::numeric, '-Infinity'::numeric, "
                    "TIMESTAMP '1969-12-31 23:59:59.999999', "
                    "TIMETZ '23:02:03-05:30', NULL::int";
                const unsigned int edge_rows = co_await orm::pg_async_fetch_prepared_wire(
                    *link.pg_select_conn, cache, edge_sql, no_params, edge_preferred, raw,
                    edge_preferred);
                bool edge_ok = raw.consume([&](std::size_t, const std::vector<orm::col_value_variant> &values,
                                               const std::vector<std::string> &)
                {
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
                if (edge_rows != 1 || !edge_ok)
                {
                    std::printf("FAIL raw_binary_edges rows=%u err=%s\n", edge_rows,
                                finalize_error.c_str());
                    ++failures;
                }
                else
                    std::printf("PASS raw_binary_edges numeric_special_preepoch_timetz_null\n");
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
        asio::detached);
    ioc->run();
    orm::init_orm_conn_pool_release();
    std::printf(failures ? "WIRE_PROBE FAIL %d\n" : "WIRE_PROBE ALL PASS\n", failures);
    return failures ? 1 : 0;
}
