#include "pg_conn.h"
#include "pg_prepared_cache.h"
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
    auto stale = cache.resolve("SELECT 2", cache.handle_for(second), cache.session_generation() - 1);
    check(!stale.entry, "prepared_cache_session_generation");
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
    test_cross_node_row();
    test_error_drains_to_ready();
    test_consume_releases_nodes();
    test_consume_early_stop_and_exception_release();
    test_consume_decode_failure_releases();
    test_consume_rejects_incomplete_finalize();
    test_trailing_byte_rejected();
    std::printf("wire_buffer_pool failures=%d\n", failures);
    return failures == 0 ? 0 : 1;
}
