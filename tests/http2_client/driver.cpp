#include "http2client.h"
#include "http2_pool.h"
#include "client_context.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stop_token>
#ifdef _WIN32
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

namespace
{
using namespace std::chrono;
using asio::awaitable;

struct usage
{
    double cpu_ms;
    uint64_t peak_rss_bytes;
};

usage process_usage()
{
#ifdef _WIN32
    FILETIME creation, exit_time, kernel, user;
    PROCESS_MEMORY_COUNTERS memory{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit_time, &kernel, &user) ||
        !GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
        throw std::runtime_error("cannot read process counters");
    auto ticks = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
    return {(ticks(kernel) + ticks(user)) / 10000.0, memory.PeakWorkingSetSize};
#else
    rusage data{};
    if (getrusage(RUSAGE_SELF, &data) != 0)
        throw std::runtime_error("getrusage failed");
    auto ms = [](timeval t) { return t.tv_sec * 1000.0 + t.tv_usec / 1000.0; };
    uint64_t peak = data.ru_maxrss;
#ifndef __APPLE__
    peak *= 1024;
#endif
    return {ms(data.ru_utime) + ms(data.ru_stime), peak};
#endif
}

struct run
{
    std::string mode, origin, ca;

    awaitable<void> fetch(std::string path)
    {
        auto client = std::make_shared<http::client>();
        client->http1_only = mode == "h1";
        client->http2_only = mode == "isolated" || mode == "shared";
        client->http2_independent = mode == "isolated";
        client->set_ssl_verify_file(ca);
        client->get(origin + path);
        co_await client->async_send();
        if (client->get_status() != 200 || client->ref_body() != path)
            throw std::runtime_error(path + " HTTP " + std::to_string(client->get_status()) + " " + client->error_msg);
    }

    awaitable<void> expect(std::string path, std::string expected, bool failure = false)
    {
        http::http2client h;
        auto &c = h.request();
        c.set_ssl_verify_file(ca);
        std::stop_source stop;
        asio::steady_timer cancel(co_await asio::this_coro::executor);
        std::vector<std::string> events;
        if (path == "/upload" || path == "/window")
            c.post(origin + path).set_body(expected);
        else
            c.get(origin + path);
        if (path == "/large" && failure)
            c.http2_max_buffer = 1024;
        if (path == "/stall")
        {
            if (expected == "timeout")
                c.timeout(1);
            else
            {
                c.http2_stop = stop.get_token();
                cancel.expires_after(100ms);
                cancel.async_wait([stop](asio::error_code ec) mutable { if (!ec) stop.request_stop(); });
            }
        }
        if (path == "/events")
            c.async_on_sse_event = [&](std::string &data, std::shared_ptr<http::client>) -> awaitable<void> {
                co_await asio::post(asio::use_awaitable);
                events.push_back(data);
            };
        auto result = co_await h.async_send();
        if (failure)
        {
            if (!result.ec || (path == "/stall" && result.ec != (expected == "timeout" ? asio::error::timed_out : asio::error::operation_aborted)))
                throw std::runtime_error(path + " unexpected result: " + result.ec.message());
        }
        else if (result.ec || result.status != 200 || result.body != expected)
            throw std::runtime_error(path + " HTTP " + std::to_string(result.status) + " " + result.error_msg);
        if (path == "/events" && events != std::vector<std::string>{"data: one", "data: two"})
            throw std::runtime_error("SSE delivery mismatch");
    }

    awaitable<void> batch(size_t concurrency, size_t count, std::string phase)
    {
        auto executor = co_await asio::this_coro::executor;
        asio::steady_timer done(executor, steady_clock::time_point::max());
        std::vector<double> times(count);
        size_t active = std::min(concurrency, count), next = 0, success = 0;
        std::exception_ptr error;
        auto worker = [&]() -> awaitable<void> {
            while (next < count)
            {
                auto id = next++;
                auto start = steady_clock::now();
                try
                {
                    if (mode == "paozhu")
                        co_await expect("/plaintext", "Hello, World!");
                    else if (phase.empty())
                    {
                        auto path = "/echo/" + std::to_string(id);
                        http::http2client h;
                        h.request().set_ssl_verify_file(ca);
                        auto result = co_await h.get(origin + path);
                        if (result.ec || result.status != 200 || result.body != path)
                            throw std::runtime_error(path + " " + result.error_msg);
                    }
                    else
                        co_await fetch("/bench/" + std::to_string(id));
                    ++success;
                }
                catch (...)
                {
                    if (!error) error = std::current_exception();
                }
                times[id] = duration<double, std::milli>(steady_clock::now() - start).count();
            }
        };
        auto before = process_usage();
        auto start = steady_clock::now();
        auto workers = active;
        for (size_t i = 0; i < workers; ++i)
            asio::co_spawn(executor, worker(), [&](std::exception_ptr e) {
                if (e && !error) error = e;
                if (--active == 0) done.expires_at(steady_clock::now());
            });
        co_await done.async_wait(asio::as_tuple(asio::use_awaitable));
        auto seconds = duration<double>(steady_clock::now() - start).count();
        auto after = process_usage();
        if (!phase.empty())
        {
            std::sort(times.begin(), times.end());
            auto percentile = [&](size_t p) { return times[(count * p - 1) / 100]; };
            std::cout << "{\"phase\":\"" << phase << "\",\"requests\":" << count
                      << ",\"success\":" << success << ",\"rps\":" << success / seconds
                      << ",\"p50_ms\":" << percentile(50) << ",\"p95_ms\":" << percentile(95)
                      << ",\"p99_ms\":" << percentile(99) << ",\"cpu_ms\":" << after.cpu_ms - before.cpu_ms
                      << ",\"peak_rss_bytes\":" << after.peak_rss_bytes << "}" << std::endl;
        }
        if (error) std::rethrow_exception(error);
    }

    awaitable<void> execute(size_t concurrency, size_t count)
    {
        if (mode == "fallback")
        {
            co_await fetch("/fallback");
            co_await expect("/fallback", "", true);
        }
        else if (mode == "check" || mode == "cap" || mode == "paozhu")
        {
            co_await batch(8, 8, "");
            if (mode != "check") co_return;
            co_await fetch("/unified");
            co_await expect("/window", std::string(65535, 'a'));
            co_await expect("/upload", std::string(256 * 1024, 'a'));
            co_await expect("/events", "");
            co_await expect("/large", std::string(256 * 1024, 'b'));
            co_await expect("/large", "", true);
            co_await expect("/reset", "", true);
            co_await expect("/refused", "/refused");
            co_await expect("/stall", "cancel", true);
            co_await expect("/stall", "timeout", true);
            co_await expect("/goaway", "/goaway");
            co_await expect("/fresh", "/fresh");
            co_await expect("/close", "", true);
            co_await expect("/recover", "/recover");
        }
        else if (mode == "h1" || mode == "isolated" || mode == "shared")
        {
            co_await batch(concurrency, concurrency, "cold");
            if (std::cin.get() == EOF) throw std::runtime_error("benchmark controller disconnected");
            co_await batch(concurrency, count, "steady");
        }
        else
            throw std::invalid_argument("unknown mode");
    }
};
}

int main(int argc, char **argv)
try
{
    if (argc != 6)
        throw std::invalid_argument("driver mode origin ca.pem concurrency steady_requests");
    run test{argv[1], argv[2], argv[3]};
    auto concurrency = std::stoul(argv[4]), count = std::stoul(argv[5]);
    if (!concurrency || !count) throw std::invalid_argument("counts must be positive");
    auto ctx = std::make_shared<asio::io_context>();
    http::get_client_context_obj(ctx);
    asio::co_spawn(*ctx, test.execute(concurrency, count), [&](std::exception_ptr e) {
        http::h2::close_idle(*ctx);
        if (e) std::rethrow_exception(e);
    });
    ctx->run();
    return 0;
}
catch (const std::exception &e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
