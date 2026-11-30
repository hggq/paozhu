#include "pg_conn.h"
#include "pg_prepared_cache.h"
#include "pg_wire_collect.h"
#include "pg_wire_result.h"
#include "wire_buffer_pool.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <string_view>
#include <stdexcept>
#include <thread>
#include <variant>
#include <vector>

namespace
{

int failures = 0;

void check(bool condition, const char *name)
{
    std::printf("%s %s\n", condition ? "PASS" : "FAIL", name);
    if (!condition)
        ++failures;
}

void append_u16(std::string &out, std::uint16_t value)
{
    out.push_back(static_cast<char>(value >> 8));
    out.push_back(static_cast<char>(value));
}

void append_u32(std::string &out, std::uint32_t value)
{
    out.push_back(static_cast<char>(value >> 24));
    out.push_back(static_cast<char>(value >> 16));
    out.push_back(static_cast<char>(value >> 8));
    out.push_back(static_cast<char>(value));
}

std::string frame(char type, std::string_view payload)
{
    std::string out;
    out.push_back(type);
    append_u32(out, static_cast<std::uint32_t>(payload.size() + 4));
    out.append(payload);
    return out;
}

void append_bytes(orm::wire::wire_node_chain &chain, std::string_view bytes)
{
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        chain.ensure_tail();
        auto *tail = chain.tail();
        const std::size_t count = std::min(bytes.size() - offset,
                                           orm::wire::node_bytes - tail->used);
        std::memcpy(tail->bytes.data() + tail->used, bytes.data() + offset, count);
        chain.commit(count);
        offset += count;
    }
}

void test_pg_select_state_machine()
{
    auto conn = std::make_shared<orm::pg_conn_base>(nullptr);
    check(conn->try_reserve_pg_select() && !conn->mark_pg_select_borrowed(),
          "pg_select_reservation_blocks_borrow");
    conn->mark_pg_select_handoff();
    check(!conn->try_reserve_pg_select() && conn->mark_pg_select_handoff_borrowed(),
          "pg_select_handoff_blocks_affinity");
    conn->mark_pg_select_handoff();
    conn->mark_pg_select_idle();
    check(conn->try_reserve_pg_select(), "pg_select_idle_allows_affinity");
}

void test_pool()
{
    orm::wire::wire_buffer_pool pool(4);
    std::vector<std::unique_ptr<orm::wire::wire_node>> nodes;
    for (int i = 0; i < 4; ++i)
        nodes.push_back(pool.acquire());
    auto overflow = pool.acquire();
    auto *first_node = nodes.front().get();
    check(nodes.size() == 4 && overflow != nullptr, "pool_acquire_overflow_allocates");

    for (auto &node : nodes)
        pool.release(std::move(node));
    pool.release(std::move(overflow));

    nodes.clear();
    for (int i = 0; i < 4; ++i)
        nodes.push_back(pool.acquire());
    bool all_non_null = true;
    for (auto &node : nodes)
        all_non_null = all_non_null && node != nullptr;
    check(all_non_null && nodes.front().get() == first_node,
          "pool_release_reuses_slots");

    for (auto &node : nodes)
        pool.release(std::move(node));
    nodes.clear();
    for (int i = 0; i < 4; ++i)
        nodes.push_back(pool.acquire());
    check(nodes.front() && nodes.front().get() == first_node,
          "pool_repeated_release_reuses_initial_slots");
}

void test_pool_concurrent()
{
    orm::wire::wire_buffer_pool pool(8);
    std::atomic<bool> ok{true};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
    {
        threads.emplace_back([&]
        {
            for (int i = 0; i < 5000; ++i)
            {
                auto node = pool.acquire();
                if (!node)
                    ok = false;
                node->bytes[0] = static_cast<std::uint8_t>(i);
                pool.release(std::move(node));
            }
        });
    }
    for (auto &thread : threads)
        thread.join();
    check(ok.load(), "pool_concurrent_acquire_release");
}

std::string row_description()
{
    std::string payload;
    append_u16(payload, 1);
    payload.append("id");
    payload.push_back('\0');
    append_u32(payload, 0);
    append_u16(payload, 0);
    append_u32(payload, 23);
    append_u16(payload, 4);
    append_u32(payload, -1);
    append_u16(payload, 1);
    return frame('T', payload);
}

std::string data_row(std::int32_t value)
{
    std::string payload;
    append_u16(payload, 1);
    append_u32(payload, 4);
    append_u32(payload, static_cast<std::uint32_t>(value));
    return frame('D', payload);
}

struct wire_column
{
    const char *name;
    std::uint32_t oid;
    std::uint16_t format;
};

std::string typed_row_description(const std::vector<wire_column> &columns)
{
    std::string payload;
    append_u16(payload, static_cast<std::uint16_t>(columns.size()));
    for (const auto &column : columns)
    {
        payload.append(column.name);
        payload.push_back('\0');
        append_u32(payload, 0);
        append_u16(payload, 0);
        append_u32(payload, column.oid);
        append_u16(payload, column.format == 0 ? -1 : 4);
        append_u32(payload, -1);
        append_u16(payload, column.format);
    }
    return frame('T', payload);
}

void append_data_field(std::string &payload, std::string_view value, bool is_null = false)
{
    append_u32(payload, is_null ? 0xFFFFFFFFu : static_cast<std::uint32_t>(value.size()));
    if (!is_null)
        payload.append(value);
}

std::string typed_data_row(const std::vector<std::string_view> &values, std::size_t null_column)
{
    std::string payload;
    append_u16(payload, static_cast<std::uint16_t>(values.size()));
    for (std::size_t i = 0; i < values.size(); ++i)
        append_data_field(payload, values[i], i == null_column);
    return frame('D', payload);
}

void test_cold_warm_exact_value_decoding()
{
    const std::vector<wire_column> text_columns = {
        {"int4", 23, 0},     {"int2", 21, 0},   {"int8", 20, 0},
        {"bool", 16, 0},     {"oid", 26, 0},    {"float4", 700, 0},
        {"float8", 701, 0},  {"text", 25, 0},   {"numeric", 1700, 0},
        {"date", 1082, 0},   {"time", 1083, 0}, {"timetz", 1266, 0},
        {"timestamp", 1114, 0}, {"timestamptz", 1184, 0}, {"nullable", 23, 0}};
    const std::vector<wire_column> binary_columns = {
        {"int4", 23, 1},     {"int2", 21, 1},   {"int8", 20, 1},
        {"bool", 16, 1},     {"oid", 26, 1},    {"float4", 700, 1},
        {"float8", 701, 1},  {"text", 25, 0},   {"numeric", 1700, 1},
        {"date", 1082, 1},   {"time", 1083, 1}, {"timetz", 1266, 1},
        {"timestamp", 1114, 1}, {"timestamptz", 1184, 1}, {"nullable", 23, 1}};

    std::string int4_binary;
    append_u32(int4_binary, static_cast<std::uint32_t>(-12345));
    std::string int2_binary;
    append_u16(int2_binary, static_cast<std::uint16_t>(-123));
    std::string int8_binary;
    append_u32(int8_binary, 0xFFFFFFFFu);
    append_u32(int8_binary, 0xFFFFFFF7u);
    std::string float4_binary;
    append_u32(float4_binary, 0x3FC00000u);
    std::string float8_binary;
    append_u32(float8_binary, 0xC0020000u);
    append_u32(float8_binary, 0);
    std::string numeric_binary;
    append_u16(numeric_binary, 2);
    append_u16(numeric_binary, 0);
    append_u16(numeric_binary, 0);
    append_u16(numeric_binary, 4);
    append_u16(numeric_binary, 1234);
    append_u16(numeric_binary, 5678);
    std::string date_binary;
    append_u32(date_binary, 1);
    std::string time_binary;
    append_u32(time_binary, 0);
    append_u32(time_binary, 3723123456u);
    std::string timetz_binary = time_binary;
    append_u32(timetz_binary, 0);
    std::string timestamp_binary;
    append_u32(timestamp_binary, 0);
    append_u32(timestamp_binary, static_cast<std::uint32_t>(97445123456ULL));
    std::string oid_binary;
    append_u32(oid_binary, 123);

    const std::vector<std::string_view> text_values = {
        "-12345", "-123", "-9223372036854775808", "true", "4294967295", "1.5", "-2.25",
        "{\"a\":1}", "1234.5678", "2000-01-02", "01:02:03.123456", "01:02:03.123456+00",
        "2000-01-02 03:04:05.123456", "2000-01-02 03:04:05.123456+00", ""};
    const std::vector<std::string_view> binary_values = {
        int4_binary, int2_binary, int8_binary, std::string_view("\1", 1), oid_binary,
        float4_binary, float8_binary, "{\"a\":1}", numeric_binary, date_binary, time_binary,
        timetz_binary, timestamp_binary, timestamp_binary, ""};

    bool formats_ok = true;
    for (int round = 0; round < 2; ++round)
    {
        orm::pg_wire_result result;
        const bool warm = round == 1;
        const auto &columns = warm ? binary_columns : text_columns;
        const auto &encoded = warm ? binary_values : text_values;
        if (warm)
        {
            for (const auto &column : columns)
            {
                result.col_names.emplace_back(column.name);
                result.col_oids.push_back(column.oid);
                result.col_formats.push_back(column.format);
            }
        }
        std::string stream;
        if (!warm)
            stream = typed_row_description(columns);
        stream += typed_data_row(encoded, encoded.size() - 1);
        stream += frame('C', std::string_view("SELECT 1\0", 9));
        stream += frame('Z', "I");
        append_bytes(result.nodes, stream);

        std::string error;
        std::size_t callbacks = 0;
        bool values_ok = result.consume(
            [&](std::size_t, const std::vector<orm::col_value_variant> &values,
                const std::vector<std::string> &)
            {
                ++callbacks;
                if (values.size() != 15)
                    return false;
                const auto equal_int = [&](std::size_t index, std::int64_t expected)
                {
                    const auto *value = std::get_if<std::int64_t>(&values[index]);
                    return value && *value == expected;
                };
                const auto equal_text = [&](std::size_t index, std::string_view expected)
                {
                    const auto *value = std::get_if<std::string_view>(&values[index]);
                    return value && *value == expected;
                };
                const auto *float4 = std::get_if<double>(&values[5]);
                const auto *float8 = std::get_if<double>(&values[6]);
                const auto *oid = std::get_if<std::uint64_t>(&values[4]);
                return equal_int(0, -12345) && equal_int(1, -123) &&
                       equal_int(2, -9223372036854775807LL - 1) && equal_int(3, 1) && oid &&
                       *oid == 4294967295ULL && float4 && *float4 == 1.5 && float8 &&
                       *float8 == -2.25 && equal_text(7, "{\"a\":1}") &&
                       equal_text(8, "1234.5678") && equal_text(9, "2000-01-02") &&
                       equal_text(10, "01:02:03.123456") &&
                       equal_text(11, "01:02:03.123456+00") &&
                       equal_text(12, "2000-01-02 03:04:05.123456") &&
                       equal_text(13, "2000-01-02 03:04:05.123456+00") &&
                       std::holds_alternative<std::monostate>(values[14]);
            }, error);
        for (std::size_t i = 0; i < columns.size(); ++i)
            formats_ok = formats_ok && result.col_formats[i] == columns[i].format;
        values_ok = values_ok && callbacks == 1 && error.empty() && result.nodes.empty();
        check(values_ok, warm ? "wire_warm_binary_exact_values" : "wire_cold_text_exact_values");
    }
    check(formats_ok, "wire_cold_warm_formats_preserved");
}

void test_prepared_cache()
{
    auto owner = std::make_shared<orm::pg_conn_base>(nullptr);
    orm::pg_prepared_cache cache(owner, 2);
    orm::pg_prepared_weak_ptr weak;

    auto missed = cache.resolve("SELECT 1", weak, cache.session_generation());
    check(!missed.entry, "prepared_cache_miss");

    auto first = cache.create("SELECT 1");
    weak = cache.handle_for(first);
    auto preferred = cache.resolve("SELECT 1", weak, cache.session_generation());
    check(preferred.entry == first && preferred.used_preferred,
          "prepared_cache_preferred_handle");

    auto second = cache.create("SELECT 2");
    auto third = cache.create("SELECT 3");
    check(cache.size() == 2 && cache.find("SELECT 1") == nullptr,
          "prepared_cache_lru_eviction");

    cache.reset_session();
    auto current = cache.create("SELECT current");
    auto stale_fallback = cache.resolve("SELECT current", weak, cache.session_generation() - 1);
    check(!stale_fallback.entry, "prepared_cache_fallback_rejects_stale_generation");
    auto current_fallback = cache.resolve("SELECT current", weak, cache.session_generation());
    check(current_fallback.entry == current && !current_fallback.used_preferred,
          "prepared_cache_fallback_accepts_current_generation");
    auto stale = cache.resolve("SELECT 2", cache.handle_for(second), cache.session_generation() - 1);
    check(!stale.entry, "prepared_cache_session_generation");
}

void test_wire_sqlstate_policy()
{
    check(orm::pg_wire_result::sqlstate_needs_reparse("42P01") &&
              orm::pg_wire_result::sqlstate_needs_reparse("42703") &&
              orm::pg_wire_result::sqlstate_needs_reparse("42804"),
          "wire_sqlstate_replan_errors");

    check(!orm::pg_wire_result::sqlstate_needs_reparse("42601") &&
              !orm::pg_wire_result::sqlstate_needs_reparse("42P07") &&
              !orm::pg_wire_result::sqlstate_needs_reparse("0A000") &&
              !orm::pg_wire_result::sqlstate_needs_reparse("26000") &&
              !orm::pg_wire_result::sqlstate_needs_reparse("22P02"),
          "wire_sqlstate_deterministic_errors_not_retried");

    check(orm::pg_wire_result::sqlstate_is_connection_failure("") &&
              orm::pg_wire_result::sqlstate_is_connection_failure("08006") &&
              orm::pg_wire_result::sqlstate_is_connection_failure("08P01") &&
              !orm::pg_wire_result::sqlstate_is_connection_failure("42601"),
          "wire_sqlstate_connection_failures_close");
}

void test_cross_node_row()
{
    orm::pg_wire_result result;
    std::string stream = row_description();
    const std::size_t notice_size = 8190 - 10 - stream.size();
    stream += frame('N', std::string(notice_size, 'x'));
    const std::string row = data_row(42);
    stream += row;
    stream += frame('C', std::string_view("SELECT 1\0", 9));
    stream += frame('Z', "I");

    append_bytes(result.nodes, std::string_view(stream).substr(0, 8190));
    append_bytes(result.nodes, std::string_view(stream).substr(8190));

    std::string error;
    check(result.finalize(error), "wire_cross_node_finalize_ready");
    check(result.row_count() == 1, "wire_cross_node_row_count");
    check(!result.overflow.empty(), "wire_cross_node_uses_overflow");
    check(result.row_payload(0) == std::string_view(row).substr(5), "wire_cross_node_payload");
    check(error.empty(), "wire_cross_node_no_protocol_error");
}

void test_error_drains_to_ready()
{
    orm::pg_wire_result result;
    std::string error_payload;
    error_payload.push_back('S');
    error_payload.append("ERROR");
    error_payload.push_back('\0');
    error_payload.push_back('C');
    error_payload.append("42P01");
    error_payload.push_back('\0');
    error_payload.push_back('M');
    error_payload.append("relation missing");
    error_payload.push_back('\0');
    error_payload.push_back('\0');

    std::string stream = frame('E', error_payload);
    stream += frame('Z', "I");
    append_bytes(result.nodes, stream);

    std::string error;
    check(result.finalize(error), "wire_error_reaches_ready");
    check(result.ready && result.error_message == "relation missing" && result.sqlstate == "42P01",
          "wire_error_fields");
}

void test_consume_releases_nodes()
{
    orm::pg_wire_result result;
    std::string stream = row_description();
    stream += data_row(42);
    stream += frame('C', std::string_view("SELECT 1\0", 9));
    stream += frame('Z', "I");
    append_bytes(result.nodes, stream);

    std::string error;
    std::size_t callbacks = 0;
    const bool ok = result.consume([&](std::size_t, const std::vector<orm::col_value_variant> &values,
                                      const std::vector<std::string> &)
    {
        ++callbacks;
        return values.size() == 1 && std::get<std::int64_t>(values[0]) == 42;
    }, error);
    check(ok && callbacks == 1 && result.nodes.empty(), "wire_consume_decodes_and_releases");
}

void test_consume_early_stop_and_exception_release()
{
    for (int mode = 0; mode < 2; ++mode)
    {
        orm::pg_wire_result result;
        std::string stream = row_description() + data_row(1) + data_row(2) + frame('Z', "I");
        append_bytes(result.nodes, stream);
        std::string error;
        bool ok = true;
        try
        {
            ok = result.consume([&](std::size_t, const std::vector<orm::col_value_variant> &,
                                    const std::vector<std::string> &)
            {
                if (mode == 0)
                    return false;
                throw std::runtime_error("callback failure");
            }, error);
        }
        catch (const std::runtime_error &)
        {
            if (mode != 1)
                ok = false;
        }
        check(ok && result.nodes.empty(), mode == 0 ? "wire_consume_early_stop_releases"
                                                    : "wire_consume_exception_releases");
    }
}

void test_consume_decode_failure_releases()
{
    orm::pg_wire_result result;
    std::string malformed;
    append_u16(malformed, 0);
    std::string stream = row_description() + frame('D', malformed) + frame('Z', "I");
    append_bytes(result.nodes, stream);
    std::string error;
    const bool ok = result.consume([](std::size_t, const std::vector<orm::col_value_variant> &,
                                      const std::vector<std::string> &) { return true; }, error);
    check(!ok && !error.empty() && result.nodes.empty(), "wire_consume_decode_failure_releases");
}

void test_consume_rejects_incomplete_finalize()
{
    orm::pg_wire_result result;
    append_bytes(result.nodes, row_description() + data_row(42));
    std::string error;
    check(!result.finalize(error) && result.finalized && !result.ready,
          "wire_incomplete_finalize_rejects");
    std::size_t callbacks = 0;
    const bool ok = result.consume([&](std::size_t, const std::vector<orm::col_value_variant> &,
                                      const std::vector<std::string> &)
    {
        ++callbacks;
        return true;
    }, error);
    check(!ok && callbacks == 0 && !error.empty() && result.nodes.empty(),
          "wire_consume_rejects_incomplete_finalize");
}

void test_async_frames_after_ready()
{
    std::string notification;
    append_u32(notification, 42);
    notification.append("channel\0payload\0", 16);
    const std::string stream =
        frame('Z', "I") + frame('A', notification) +
        frame('S', std::string_view("application_name\0wire_probe\0", 28)) +
        frame('N', std::string_view("SNOTICE\0C00000\0Mhello\0\0", 23));
    orm::pg_frame_scanner scanner;
    std::string error;
    unsigned int controls = 0;
    auto handler = [&](char type, std::string_view payload, std::string &frame_error)
    {
        ++controls;
        if (type != 'Z' || payload != "I")
        {
            frame_error = "unexpected control frame";
            return false;
        }
        return true;
    };

    check(scanner.feed(reinterpret_cast<const std::uint8_t *>(stream.data()), stream.size(),
                       error, handler) &&
              scanner.done() && scanner.result_bytes() == 6 && controls == 1 && error.empty(),
          "wire_async_frames_same_read");

    const std::string leading_stream = stream.substr(6) + frame('Z', "I");
    orm::pg_frame_scanner leading_scanner;
    controls = 0;
    check(leading_scanner.feed(reinterpret_cast<const std::uint8_t *>(leading_stream.data()),
                               leading_stream.size(), error, handler) &&
              leading_scanner.done() && leading_scanner.result_bytes() == leading_stream.size() &&
              controls == 1 && error.empty(),
          "wire_async_frames_before_ready");

    orm::pg_wire_result leading_result;
    append_bytes(leading_result.nodes, leading_stream);
    check(leading_result.finalize(error) && leading_result.ready &&
              leading_result.transaction_status == 'I' && error.empty(),
          "wire_async_prefix_finalize");

    orm::pg_frame_scanner split_scanner;
    bool split_ok = true;
    for (unsigned char byte : stream)
    {
        if (!split_scanner.feed(&byte, 1, error, handler))
        {
            split_ok = false;
            break;
        }
    }
    check(split_ok && split_scanner.done() && split_scanner.result_bytes() == 6,
          "wire_async_frames_split_reads");

    orm::pg_frame_scanner partial_scanner;
    const std::size_t split_at = 6 + 5 + 2;
    bool partial_ok = partial_scanner.feed(
        reinterpret_cast<const std::uint8_t *>(stream.data()), split_at, error, handler);
    partial_ok = partial_ok && !partial_scanner.done() && partial_scanner.result_bytes() == 6;
    partial_ok = partial_ok && partial_scanner.feed(
        reinterpret_cast<const std::uint8_t *>(stream.data() + split_at), stream.size() - split_at,
        error, handler);
    check(partial_ok && partial_scanner.done(), "wire_async_frame_completes_before_return");

    const std::string unexpected = frame('Z', "I") + frame('D', "bad");
    orm::pg_frame_scanner unexpected_scanner;
    check(!unexpected_scanner.feed(reinterpret_cast<const std::uint8_t *>(unexpected.data()),
                                   unexpected.size(), error, handler) &&
              !unexpected_scanner.done() && !error.empty(),
          "wire_async_unknown_frame_rejected");

    const std::string malformed = frame('Z', "I") + frame('A', "bad");
    orm::pg_frame_scanner malformed_scanner;
    check(!malformed_scanner.feed(reinterpret_cast<const std::uint8_t *>(malformed.data()),
                                  malformed.size(), error, handler) &&
              !error.empty(),
          "wire_async_malformed_notification_rejected");

    const std::string malformed_status =
        frame('Z', "I") + frame('S', std::string_view("name\0value\0extra\0", 17));
    orm::pg_frame_scanner status_scanner;
    check(!status_scanner.feed(
              reinterpret_cast<const std::uint8_t *>(malformed_status.data()),
              malformed_status.size(), error, handler) &&
              !error.empty(),
          "wire_async_malformed_parameter_status_rejected");

    const std::string malformed_leading =
        frame('S', std::string_view("name\0value\0extra\0", 17)) + frame('Z', "I");
    orm::pg_frame_scanner leading_status_scanner;
    check(!leading_status_scanner.feed(
              reinterpret_cast<const std::uint8_t *>(malformed_leading.data()),
              malformed_leading.size(), error, handler) &&
              !error.empty(),
          "wire_async_malformed_leading_parameter_status_rejected");

    const std::string invalid_ready = frame('Z', "X");
    orm::pg_frame_scanner ready_scanner;
    check(!ready_scanner.feed(reinterpret_cast<const std::uint8_t *>(invalid_ready.data()),
                              invalid_ready.size(), error, handler) &&
              !ready_scanner.done() && !error.empty(),
          "wire_invalid_ready_status_rejected");
}

void test_trailing_byte_rejected()
{
    orm::pg_wire_result result;
    std::string stream = frame('Z', "I");
    stream.push_back('x');
    append_bytes(result.nodes, stream);

    std::string error;
    check(!result.finalize(error) && error == "bytes after ReadyForQuery",
          "wire_trailing_byte_rejected");
}

}// namespace

int main()
{
    test_pg_select_state_machine();
    test_pool();
    test_pool_concurrent();
    test_prepared_cache();
    test_wire_sqlstate_policy();
    test_cross_node_row();
    test_error_drains_to_ready();
    test_consume_releases_nodes();
    test_cold_warm_exact_value_decoding();
    test_consume_early_stop_and_exception_release();
    test_consume_decode_failure_releases();
    test_consume_rejects_incomplete_finalize();
    test_async_frames_after_ready();
    test_trailing_byte_rejected();
    std::printf("wire_buffer_pool failures=%d\n", failures);
    return failures == 0 ? 0 : 1;
}
