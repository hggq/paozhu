#include "http2client.h"
#include "http2_pool.h"
#include "client_context.h"
#include "frames.hpp"
#include <asio/experimental/awaitable_operators.hpp>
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

    awaitable<void> live()
    {
        bool success = true;
        for (bool sync : {true, false})
        {
            http::client c;
            c.set_ssl_verify_file(ca);
            c.get(origin, 15);
            if (sync) c.send();
            else co_await c.async_send();
            auto alpn = c.alpn_protocol();
            auto version = c.negotiated_protocol();
            std::cout << (sync ? "sync" : "async") << " GET " << origin
                      << " ALPN=" << (alpn == http::protocol::h2 ? "h2" : alpn == http::protocol::http1 ? "http/1.1" : "none")
                      << " HTTP=" << (version == http::protocol::h2 ? "2" : version == http::protocol::http1 ? "1.1" : "none")
                      << " status=" << c.get_status() << " bytes=" << c.ref_body().size()
                      << " body=" << c.ref_body().substr(0, 120) << std::endl;
            if (c.ec || version != (alpn == http::protocol::h2 ? http::protocol::h2 : http::protocol::http1) ||
                c.get_status() != 200 || c.ref_body().empty())
            {
                if (c.ec) std::cerr << c.ec.message() << " " << c.error_msg << std::endl;
                success = false;
            }
        }
        if (!success) throw std::runtime_error("live interoperability failed");
    }

    awaitable<void> fetch(std::string path)
    {
        auto client = std::make_shared<http::client>();
        if (mode == "h1") client->use_http1();
        if (mode == "isolated" || mode == "shared" || mode == "check") client->use_h2();
        client->http2_independent = mode == "isolated";
        client->set_ssl_verify_file(ca);
        client->get(origin + path);
        co_await client->async_send();
        auto expected = mode == "h1" || mode == "fallback" || mode == "noalpn" ? http::protocol::http1 : http::protocol::h2;
        auto alpn = mode == "noalpn" ? http::protocol::none : expected;
        if (client->alpn_protocol() != alpn || client->negotiated_protocol() != expected ||
            client->get_status() != 200 || client->ref_body() != path)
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

    awaitable<void> negotiate()
    {
        const auto alpn = mode == "noalpn" ? http::protocol::none : http::protocol::http1;
        for (auto policy : {&http::client::use_http2_first, &http::client::use_http1_first,
                            &http::client::use_http1, &http::client::use_h2})
        {
            http::client c;
            (c.*policy)().set_ssl_verify_file(ca);
            bool connected = co_await c.async_connect(origin);
            if (policy == &http::client::use_h2)
            {
                if (connected || !c.ec || c.negotiated_protocol() != http::protocol::none)
                    throw std::runtime_error("forced HTTP/2 accepted HTTP/1.1");
                continue;
            }
            if (!connected || c.alpn_protocol() != alpn || c.negotiated_protocol() != http::protocol::http1)
                throw std::runtime_error("expected HTTP/1.1: " + c.error_msg);
            c.get(origin + "/fallback");
            co_await c.async_send();
            if (c.alpn_protocol() != alpn || c.get_status() != 200 || c.page.content != "/fallback")
                throw std::runtime_error("explicit HTTP/1.1: " + c.error_msg);
        }
    }

    awaitable<void> pinned()
    {
        using namespace asio::experimental::awaitable_operators;
        http::client c;
        if (mode == "clear") c.use_h2c();
        else if (mode == "dropped") c.use_h2();
        else c.use_http1_first();
        c.set_ssl_verify_file(ca);
        if (!(co_await c.async_connect(origin)) || c.negotiated_protocol() != http::protocol::h2 ||
            c.alpn_protocol() != (mode == "clear" ? http::protocol::none : http::protocol::h2))
            throw std::runtime_error("expected explicit HTTP/2: " + c.error_msg);

        auto user = c.create_stream();
        auto order = c.create_stream();
        auto product = c.create_stream();
        user.get("/user").set_header("x-item", "red");
        order.post("/order").set_header("x-item", "blue").set_body(std::string("order=17"));
        product.get("/product").set_header("x-item", "green");
        co_await (user.async_send() && order.async_send() && product.async_send());
        if (user.ec || user.page.code != 200 || user.page.header.at("x-item") != "red" || user.page.content != "/user" ||
            order.ec || order.page.code != 201 || order.page.header.at("x-item") != "blue" || order.page.content != "order=17" ||
            product.ec || product.page.code != 200 || product.page.header.at("x-item") != "green" || product.page.content != "/product")
            throw std::runtime_error("stream response mismatch");

        if (mode == "clear") co_return;
        if (mode == "pinned")
        {
            auto upload = c.create_stream();
            auto small = c.create_stream();
            upload.post("/file").add_file("file", ca + ".bin");
            small.get("/small");
            co_await (upload.async_send() && small.async_send());
            if (upload.ec || upload.page.content != "/file" || small.ec || small.page.content != "/small")
                throw std::runtime_error("concurrent upload failed: " + upload.error_msg + small.error_msg);

            auto a = c.create_stream();
            auto b = c.create_stream();
            asio::steady_timer ready(co_await asio::this_coro::executor, steady_clock::time_point::max());
            asio::steady_timer reset_seen(ready.get_executor(), steady_clock::time_point::max());
            int headers = 0;
            a.get("/hold/a").onheader = b.get("/hold/b").onheader = [&](const char *, unsigned, unsigned) {
                if (++headers == 2) ready.expires_at(steady_clock::now());
                return false;
            };
            std::vector<std::string> events;
            b.request().async_on_sse_event = [&](std::string &data, std::shared_ptr<http::client>) -> awaitable<void> {
                events.push_back(data);
                reset_seen.expires_at(steady_clock::now());
                co_return;
            };
            auto wait_for_slot = [&]() -> awaitable<void> {
                co_await ready.async_wait(asio::as_tuple(asio::use_awaitable));
                auto queued = c.create_stream();
                queued.get("/expired").timeout(1);
                co_await queued.async_send();
                if (queued.ec != asio::error::timed_out)
                    throw std::runtime_error("queued timeout: " + queued.error_msg);
                a.cancel();
                co_await reset_seen.async_wait(asio::as_tuple(asio::use_awaitable));
                auto resumed = c.create_stream();
                resumed.get("/resume");
                co_await resumed.async_send();
                if (resumed.ec || resumed.page.content != "/resume")
                    throw std::runtime_error("stream slot did not reopen: " + resumed.ec.message() +
                                             " HTTP " + std::to_string(resumed.page.code) + " " + resumed.page.content);
            };
            co_await (a.async_send() && b.async_send() && wait_for_slot());
            if (a.ec != asio::error::operation_aborted || b.ec ||
                events != std::vector<std::string>{"data: reset", "data: resumed"})
                throw std::runtime_error("cancel affected another stream");
        }

        auto last = c.create_stream();
        last.get(mode == "dropped" ? "/close" : "/goaway");
        co_await last.async_send();
        if (mode == "dropped" ? !last.ec : last.ec || last.page.content != "/goaway")
            throw std::runtime_error("unexpected retiring stream outcome");
        auto retired = c.create_stream();
        retired.get("/retired");
        co_await retired.async_send();
        if (!retired.ec) throw std::runtime_error("retired connection accepted a stream");
    }

    awaitable<void> execute(size_t concurrency, size_t count)
    {
        if (mode == "live")
            co_await live();
        else if (mode == "frames")
            co_await test_frames(origin);
        else if (mode == "pinned" || mode == "clear" || mode == "dropped")
            co_await pinned();
        else if (mode == "fallback" || mode == "noalpn" || mode == "auto")
        {
            auto version = mode == "auto" ? http::protocol::h2 : http::protocol::http1;
            auto alpn = mode == "noalpn" ? http::protocol::none : version;
            for (bool explicit_connect : {false, true})
            {
                http::client c;
                c.set_ssl_verify_file(ca);
                if (explicit_connect && (!c.connect(origin) || c.alpn_protocol() != alpn || c.negotiated_protocol() != version))
                    throw std::runtime_error("sync connect: " + c.error_msg);
                c.get(origin + "/fallback").send();
                if (c.ec || c.alpn_protocol() != alpn || c.negotiated_protocol() != version ||
                    c.get_status() != 200 || c.ref_body() != "/fallback")
                    throw std::runtime_error("sync request: " + c.error_msg);
            }
            co_await fetch("/fallback");
            if (mode == "auto") co_return;
            co_await expect("/fallback", "", true);
            co_await negotiate();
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
    bool live = (argc == 2 || argc == 3) && std::string_view(argv[1]) == "live";
    if (!live && argc != 6)
        throw std::invalid_argument("driver mode origin ca.pem concurrency steady_requests | driver live [ca.pem]");
    run test = live ? run{"live", "https://www.paozhu.net/", argc == 3 ? argv[2] : ""}
                    : run{argv[1], argv[2], argv[3]};
    auto concurrency = live ? 1UL : std::stoul(argv[4]), count = live ? 1UL : std::stoul(argv[5]);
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
