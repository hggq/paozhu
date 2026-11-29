#include <asio.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "orm_query.h"
#include "pg_prepared_cache.h"
#include "pg_wire_collect.h"
#include "pg_wire_result.h"

namespace
{

constexpr const char *bench_sql =
    "SELECT g, payload FROM _wire_stress ORDER BY g";

double megabytes(std::size_t bytes)
{
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

bool wait_count(const std::atomic<int> &counter, int expected, int timeout_seconds)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout_seconds);
    while (counter.load(std::memory_order_acquire) < expected)
    {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

}// namespace

int main(int argc, char **argv)
{
    const std::string conf = argc > 1 ? argv[1] : "conf/orm.conf";
    const int threads = argc > 2 ? std::atoi(argv[2]) : 8;
    const int rounds = argc > 3 ? std::atoi(argv[3]) : 20;
    const std::string mode = argc > 4 ? argv[4] : "wire";
    if (threads < 1 || threads > 64 || rounds < 1 ||
        (mode != "wire" && mode != "wrapper" && mode != "old"))
    {
        std::printf("usage: %s [conf] [threads=8] [rounds=20] [wire|wrapper|old]\n", argv[0]);
        return 2;
    }

    orm::init_orm_conn_pool(conf, static_cast<unsigned int>(threads),
                            static_cast<unsigned int>(threads));
    auto &pools = orm::get_orm_conn_pool_obj();
    auto pool = pools["pg"];
    if (!pool || pool->slots.size() < static_cast<std::size_t>(threads))
    {
        std::printf("SETUP_FAIL pg slots=%zu wanted=%d\n", pool ? pool->slots.size() : 0, threads);
        orm::init_orm_conn_pool_release();
        return 2;
    }

    int failures = 0;
    {
        orm::db_conn setup("pg");
        setup.exec_edit_query("DROP TABLE IF EXISTS _wire_stress", {});
        setup.exec_edit_query(
            "CREATE TABLE _wire_stress (g INT PRIMARY KEY, payload TEXT NOT NULL)", {});
        setup.exec_edit_query(
            "INSERT INTO _wire_stress SELECT g, repeat(md5(g::text), 80) "
            "FROM generate_series(1, 2000) AS g",
            {});
        if (setup.iserror || !setup.error_msg.empty())
        {
            std::printf("SETUP_FAIL %s\n", setup.error_msg.c_str());
            ++failures;
        }
    }
    if (failures)
    {
        orm::init_orm_conn_pool_release();
        return 1;
    }

    std::atomic<int> ready{0};
    std::atomic<int> done{0};
    std::atomic<bool> start{false};
    std::atomic<bool> ok{true};
    std::atomic<std::size_t> total_bytes{0};
    std::atomic<std::size_t> total_rows{0};
    std::atomic<int> failed_workers{0};

    for (int i = 0; i < threads; ++i)
    {
        asio::co_spawn(
            *pool->slots[i]->io_context,
            [&, i, ready_signaled = false]() mutable -> asio::awaitable<void>
            {
                try
                {
                    if (mode == "wrapper")
                    {
                        orm::db_conn link("pg");
                        orm::pg_prepared_weak_ptr preferred;
                        orm::pg_wire_result raw;
                        const std::vector<http::obj_val> no_params;
                        unsigned int count = co_await link.async_query_prepared_wire_all(
                            bench_sql, no_params, preferred, raw, preferred);
                        if (count != 2000 || raw.row_count() != 2000 || link.iserror)
                        {
                            ok = false;
                            ++failed_workers;
                        }
                        ready_signaled = true;
                        ready.fetch_add(1, std::memory_order_release);
                        while (!start.load(std::memory_order_acquire))
                            std::this_thread::yield();
                        std::size_t worker_bytes = 0;
                        std::size_t worker_rows = 0;
                        for (int round = 0; round < rounds; ++round)
                        {
                            count = co_await link.async_query_prepared_wire_all(
                                bench_sql, no_params, preferred, raw, preferred);
                            worker_bytes += raw.byte_count();
                            worker_rows += count;
                            if (count != 2000 || raw.row_count() != 2000 || link.iserror)
                            {
                                ok = false;
                                ++failed_workers;
                                break;
                            }
                        }
                        total_bytes.fetch_add(worker_bytes, std::memory_order_relaxed);
                        total_rows.fetch_add(worker_rows, std::memory_order_relaxed);
                        done.fetch_add(1, std::memory_order_release);
                        co_return;
                    }

                    orm::db_conn link("pg");
                    link.lock_conn(true);
                    link.pg_select_conn = co_await link.conn_obj->async_get_pg_select_conn();
                    if (!link.pg_select_conn || link.pg_select_conn->isclose)
                    {
                        ok = false;
                        ++failed_workers;
                        ready_signaled = true;
                        ready.fetch_add(1, std::memory_order_release);
                        done.fetch_add(1, std::memory_order_release);
                        co_return;
                    }

                    const std::vector<http::obj_val> no_params;
                    std::size_t worker_bytes = 0;
                    std::size_t worker_rows = 0;
                    if (mode == "wire")
                    {
                        orm::pg_prepared_cache cache(link.pg_select_conn);
                        orm::pg_prepared_weak_ptr preferred;
                        orm::pg_wire_result raw;
                        unsigned int count = co_await orm::pg_async_fetch_prepared_wire(
                            *link.pg_select_conn, cache, bench_sql, no_params, preferred, raw,
                            preferred);
                        if (count != 2000 || !raw.ready)
                        {
                            ok = false;
                            ++failed_workers;
                        }
                        ready_signaled = true;
                        ready.fetch_add(1, std::memory_order_release);
                        while (!start.load(std::memory_order_acquire))
                            std::this_thread::yield();
                        for (int round = 0; round < rounds; ++round)
                        {
                            count = co_await orm::pg_async_fetch_prepared_wire(
                                *link.pg_select_conn, cache, bench_sql, no_params, preferred, raw,
                                preferred);
                            worker_bytes += raw.byte_count();
                            worker_rows += count;
                            if (count != 2000 || !raw.ready)
                            {
                                ok = false;
                                ++failed_workers;
                                break;
                            }
                        }
                    }
                    else
                    {
                        orm::pg_result_set old;
                        unsigned int count = co_await link.async_query_prepared_all(
                            bench_sql, no_params, old);
                        if (count != 2000 || old.row_count() != 2000)
                        {
                            ok = false;
                            ++failed_workers;
                        }
                        ready_signaled = true;
                        ready.fetch_add(1, std::memory_order_release);
                        while (!start.load(std::memory_order_acquire))
                            std::this_thread::yield();
                        for (int round = 0; round < rounds; ++round)
                        {
                            count = co_await link.async_query_prepared_all(
                                bench_sql, no_params, old);
                            worker_bytes += old.data.size();
                            worker_rows += count;
                            if (count != 2000 || old.row_count() != 2000 ||
                                !link.error_msg.empty())
                            {
                                ok = false;
                                ++failed_workers;
                                break;
                            }
                        }
                    }

                    total_bytes.fetch_add(worker_bytes, std::memory_order_relaxed);
                    total_rows.fetch_add(worker_rows, std::memory_order_relaxed);
                    link.lock_conn(false);
                    if (link.pg_select_conn)
                        link.conn_obj->back_pg_select_conn(std::move(link.pg_select_conn));
                }
                catch (const std::exception &error)
                {
                    std::fprintf(stderr, "worker %d exception: %s\n", i, error.what());
                    ok = false;
                    ++failed_workers;
                    if (!ready_signaled)
                        ready.fetch_add(1, std::memory_order_release);
                }
                done.fetch_add(1, std::memory_order_release);
                co_return;
            },
            asio::detached);
    }

    if (!wait_count(ready, threads, 60))
    {
        std::printf("FAIL workers_not_ready ready=%d\n", ready.load());
        start.store(true, std::memory_order_release);
        orm::init_orm_conn_pool_release();
        return 1;
    }

    const auto begin = std::chrono::steady_clock::now();
    start.store(true, std::memory_order_release);
    if (!wait_count(done, threads, 600))
    {
        std::printf("FAIL workers_not_done done=%d\n", done.load());
        orm::init_orm_conn_pool_release();
        return 1;
    }
    const auto end = std::chrono::steady_clock::now();

    {
        orm::db_conn setup("pg");
        setup.exec_edit_query("DROP TABLE IF EXISTS _wire_stress", {});
    }
    orm::init_orm_conn_pool_release();

    const double seconds = std::chrono::duration<double>(end - begin).count();
    const std::size_t bytes = total_bytes.load();
    const std::size_t rows = total_rows.load();
    std::printf("%s threads=%d rounds=%d total=%.2f MiB rows=%zu elapsed=%.3fs "
                "throughput=%.2f MiB/s %.0f rows/s avg_latency_ms=%.2f "
                "per_worker_query_ms=%.2f failures=%d\n",
                mode.c_str(), threads, rounds, megabytes(bytes), rows, seconds,
                megabytes(bytes) / seconds, static_cast<double>(rows) / seconds,
                seconds * 1000.0 * threads / rounds, seconds * 1000.0 / rounds,
                failed_workers.load());
    return ok.load() && failed_workers.load() == 0 ? 0 : 1;
}
