#include <algorithm>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <latch>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <asio.hpp>
#include "client_context.h"
#include "http_rpcclient.h"
#include "metrics.h"
#include "prototype.h"

namespace
{
using Clock = std::chrono::steady_clock;
using rpcbench::Alloc;
using rpcbench::Stages;
constexpr std::string_view content_type = "application/octet-stream";

enum class Path
{
    sync,
    async,
    concat,
    gather
};
struct Mode
{
    std::string_view name;
    Path path;
    bool reuse;
};
constexpr Mode modes[] = {{"fresh", Path::sync, false}, {"reuse", Path::sync, true}, {"async", Path::async, false}, {"async-reuse", Path::async, true}, {"proto-new", Path::concat, false}, {"proto-reuse", Path::concat, true}, {"proto-gather", Path::gather, true}};

struct Options
{
    std::string_view url;
    Mode mode;
    std::size_t bytes;
    unsigned workers;
    bool checkpoints;
};

template <typename T>
bool number(std::string_view text, T &value)
{
    const char *end   = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

bool valid_target(std::string_view url)
{
    constexpr std::string_view path = "/rpc_bench_echo";
    if (!url.starts_with("http://") && !url.starts_with("https://"))
        return false;
    url.remove_prefix(url.find("://") + 3);
    if (!url.ends_with(path))
        return false;
    url.remove_suffix(path.size());
    const auto colon = url.find(':');
    const auto host  = url.substr(0, colon);
    if (colon == std::string_view::npos || (host != "127.0.0.1" && host != "localhost"))
        return false;
    std::uint16_t port;
    return number(url.substr(colon + 1), port) && port != 0;
}

struct Sample
{
    double us          = 0;
    std::uint16_t port = 0;// Only a verified echo has a nonzero port.
};

struct Phase
{
    std::string_view name;
    std::uint64_t first_id;
    std::vector<Sample> samples;
    std::vector<Stages> stages;
    std::once_flag first_error;
};

bool matches_file(const std::string &path, std::string_view expected)
{
    std::ifstream input(path, std::ios::binary);
    char block[16384];
    while (!expected.empty())
    {
        const auto n = (std::min)(expected.size(), sizeof(block));
        if (!input.read(block, static_cast<std::streamsize>(n)) || expected.substr(0, n) != std::string_view(block, n))
            return false;
        expected.remove_prefix(n);
    }
    return input.peek() == std::char_traits<char>::eof() && input.eof() && !input.bad();
}

struct Worker
{
    const Options &options;
    unsigned slot;
    std::shared_ptr<http::rpc_client> client;
    std::string body;
    std::string rid;
    Clock::time_point started;

    Worker(const Options &options, unsigned slot) : options(options), slot(slot), body(options.bytes, '\0')
    {
        for (std::size_t i = 0; i < body.size(); ++i)
            body[i] = static_cast<char>(i);
        if (body.size() >= 2)
        {
            body[body.size() - 2] = '\0';
            body.back()           = static_cast<char>(0xff);
        }
    }

    void begin(std::uint64_t id)
    {
        rid          = std::to_string(id);
        const auto n = (std::min)(rid.size(), body.size());
        rid.copy(body.data(), n, rid.size() - n);
        started = Clock::now();
        if (!client)
        {
            client = std::make_shared<http::rpc_client>();
            client->set_url(options.url);
        }
        client->parameter.clear();
        client->set_header("rid", rid);
        client->content_type = content_type;
        client->content      = body;
    }

    const char *verify(std::uint16_t &port) const
    {
        const auto &page = client->page;
        if (client->iserror || !client->isfinish)
            return "incomplete response";
        if (page.status_code != 200 || page.content_type != content_type)
            return "status or content type";
        bool matched = false;
        for (const auto &header : page.header)
        {
            if (header.name == "x-rid")
            {
                if (matched || header.value != rid)
                    return "duplicate or stale x-rid";
                matched = true;
            }
            else if (header.name == "x-port")
            {
                if (port || !number(header.value, port) || !port)
                    return "duplicate or invalid x-port";
            }
        }
        if (!matched || !port)
            return "missing x-rid or x-port";
        if (page.page_size != body.size() || !(page.isfile ? matches_file(page.tempfile, body) : page.content == body))
            return "body mismatch";
        return nullptr;
    }

    void finish(Phase &phase, std::size_t index, const char *exception = nullptr)
    {
        auto &sample      = phase.samples[index];
        const auto &page  = client->page;
        const char *error = exception ? exception : verify(sample.port);
        if (page.isfile && client->isfinish && std::remove(page.tempfile.c_str()) != 0 && !error)
            error = "cannot remove response file";
        if (error)
        {
            sample.port = 0;
            std::call_once(phase.first_error, [&]
                           {
                std::cerr << options.mode.name << ' ' << phase.name << " worker=" << slot << " rid=" << rid << ": " << error
                          << " status=" << page.status_code << " type=" << page.content_type << " size=" << page.page_size;
                for (const auto &header : page.header)
                    if (header.name == "x-rid" || header.name == "x-port")
                        std::cerr << ' ' << header.name << '=' << header.value;
                std::cerr << ' ' << client->error_msg << '\n'; });
        }
        // Do not repair a stale but complete page by replacing the reuse client.
        if (!options.mode.reuse || exception || client->iserror || !client->isfinish)
            client.reset();
        sample.us = std::chrono::duration<double, std::micro>(Clock::now() - started).count();
    }

    void run(Phase &phase)
    {
        for (std::size_t i = slot; i < phase.samples.size(); i += options.workers)
        {
            begin(phase.first_id + i);
            try
            {
                if (phase.stages.empty())
                    client->send();
                else
                    rpcbench::exchange(*client, options.mode.path == Path::gather, phase.stages[i]);
            }
            catch (const std::exception &e)
            {
                finish(phase, i, e.what());
                continue;
            }
            finish(phase, i);
        }
    }

    asio::awaitable<void> run_async(Phase &phase)
    {
        for (std::size_t i = slot; i < phase.samples.size(); i += options.workers)
        {
            begin(phase.first_id + i);
            try
            {
                co_await client->async_send();
            }
            catch (const std::exception &e)
            {
                finish(phase, i, e.what());
                continue;
            }
            finish(phase, i);
        }
    }
};

void checkpoint()
{
    if (std::cin.get() != '\n')
        throw std::runtime_error("expected RPC_BENCH_PHASES acknowledgement");
}

bool report(const Options &options, Phase &phase, double cpu, double wall, const std::vector<Alloc> &allocations)
{
    auto &samples       = phase.samples;
    const auto attempts = samples.size();
    std::bitset<65536> ports;
    Stages total{};
    for (std::size_t i = 0; i < attempts; ++i)
    {
        if (!samples[i].port)
            continue;
        ports.set(samples[i].port);
        if (!phase.stages.empty())
        {
            const auto &s = phase.stages[i];
            total.dns_us += s.dns_us;
            total.tcp_us += s.tcp_us;
            total.tls_init_us += s.tls_init_us;
            total.tls_us += s.tls_us;
            total.encode_us += s.encode_us;
            total.write_us += s.write_us;
            total.read_us += s.read_us;
            total.parse_us += s.parse_us;
            total.copy_bytes += s.copy_bytes;
            total.copy_us += s.copy_us;
        }
    }
    Alloc alloc{};
    for (const auto &a : allocations)
    {
        alloc.calls += a.calls;
        alloc.bytes += a.bytes;
    }
    std::erase_if(samples, [](const Sample &s)
                  { return !s.port; });
    std::sort(samples.begin(), samples.end(), [](const Sample &a, const Sample &b)
              { return a.us < b.us; });
    const auto ok     = samples.size();
    const auto errors = attempts - ok;
    std::cout << std::setprecision(10) << "{\"phase\":\"" << phase.name << "\",\"mode\":\"" << options.mode.name
              << "\",\"bytes\":" << options.bytes << ",\"workers\":" << options.workers << ",\"attempts\":" << attempts
              << ",\"ok\":" << ok << ",\"errors\":" << errors << ",\"error_rate\":" << static_cast<double>(errors) / attempts
              << ",\"samples\":" << ok << ",\"rps\":" << ok * 1000.0 / wall << ",\"cpu_ms\":" << cpu << ",\"wall_ms\":" << wall
              << ",\"connections\":" << ports.count() << ",\"allocs\":" << alloc.calls << ",\"alloc_bytes\":" << alloc.bytes
              << ",\"alloc_scope\":\"worker_threads\"";
    for (unsigned percentile : {50u, 95u, 99u})
    {
        std::cout << ",\"p" << percentile << "_us\":";
        if (ok)
            std::cout << samples[(ok * percentile - 1) / 100].us;
        else
            std::cout << "null";
    }
    if (!phase.stages.empty())
    {
        auto mean = [ok](std::string_view name, double value)
        {
            std::cout << ",\"" << name << "\":";
            if (ok)
                std::cout << value / ok;
            else
                std::cout << "null";
        };
        mean("dns_us", total.dns_us);
        mean("tcp_us", total.tcp_us);
        mean("tls_init_us", total.tls_init_us);
        mean("tls_us", total.tls_us);
        mean("encode_us", total.encode_us);
        mean("write_us", total.write_us);
        mean("read_us", total.read_us);
        mean("parse_us", total.parse_us);
        mean("copy_bytes", static_cast<double>(total.copy_bytes));
        mean("copy_us", total.copy_us);
    }
    std::cout << "}\n"
              << std::flush;
    if (options.checkpoints)
        checkpoint();
    return !errors;
}

bool run_phase(const Options &options, asio::io_context &io, std::vector<Worker> &workers, std::string_view name, std::uint64_t first_id, unsigned count)
{
    const auto path      = options.mode.path;
    const bool prototype = path == Path::concat || path == Path::gather;
    Phase phase{name, first_id, std::vector<Sample>(count), std::vector<Stages>(prototype ? count : 0), {}};
    std::once_flag failed;
    std::exception_ptr fatal;
    auto on_finish = [&](std::exception_ptr error)
    {
        if (error)
            std::call_once(failed, [&]
                           { fatal = error; });
    };
    if (path == Path::async)
    {
        if (io.stopped())
            io.restart();
        for (auto &worker : workers)
            asio::co_spawn(io, worker.run_async(phase), on_finish);
    }

    std::vector<Alloc> allocations(options.workers);
    std::latch ready(options.workers), start(1), done(options.workers);
    bool cancelled = false;
    std::vector<std::jthread> threads;
    threads.reserve(options.workers);
    try
    {
        for (unsigned i = 0; i < options.workers; ++i)
        {
            threads.emplace_back([&, i]
                                 {
                Alloc local{};
                ready.count_down();
                start.wait();
                if (cancelled)
                    return;
                // A coroutine can resume on another runner. Count on each physical thread,
                // not across co_await; resolver helper threads are outside this scope.
                rpcbench::count_allocations(&local);
                try
                {
                    if (path == Path::async)
                        io.run();
                    else
                        workers[i].run(phase);
                }
                catch (...)
                {
                    on_finish(std::current_exception());
                }
                rpcbench::count_allocations(nullptr);
                allocations[i] = local;
                done.count_down(); });
        }
        ready.wait();
        if (options.checkpoints && name != "warmup")
        {
            std::cout << "{\"phase\":\"begin-" << name << "\"}\n"
                      << std::flush;
            checkpoint();
        }
    }
    catch (...)
    {
        cancelled = true;
        start.count_down();
        throw;
    }
    const auto cpu_start = rpcbench::cpu_ms();
    const auto begin     = Clock::now();
    start.count_down();
    done.wait();
    const double wall = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    const double cpu  = rpcbench::cpu_ms() - cpu_start;
    if (fatal)
        std::rethrow_exception(fatal);
    if (name == "warmup")
        return std::all_of(phase.samples.begin(), phase.samples.end(), [](const Sample &s)
                           { return s.port != 0; });
    return report(options, phase, cpu, wall, allocations);
}

int benchmark(const Options &options, unsigned count, unsigned warmup)
{
    auto io = std::make_shared<asio::io_context>();
    http::get_client_context_obj(io);
    std::vector<Worker> workers;
    workers.reserve(options.workers);
    for (unsigned i = 0; i < options.workers; ++i)
        workers.emplace_back(options, i);
    const std::uint64_t after_cold = 1ULL + options.workers;
    const bool cold                = run_phase(options, *io, workers, "cold", 1, options.workers);
    const bool warmed              = warmup == 0 || run_phase(options, *io, workers, "warmup", after_cold, warmup);
    const bool steady              = run_phase(options, *io, workers, "steady", after_cold + warmup, count);
    return cold && warmed && steady ? 0 : 1;
}
}// namespace

int main(int argc, char **argv)
try
{
    std::size_t bytes;
    unsigned workers, count, warmup;
    if (argc == 4 && std::string_view(argv[1]) == "parse" && number(argv[2], bytes) && number(argv[3], count) && count)
        return rpcbench::parser_bench(bytes, count);
    if (argc == 7 && valid_target(argv[1]) && number(argv[3], bytes) && number(argv[4], workers) && workers &&
        number(argv[5], count) && count && number(argv[6], warmup))
    {
        const auto *flag       = std::getenv("RPC_BENCH_PHASES");
        const bool checkpoints = flag && std::string_view(flag) == "1";
        for (const auto &mode : modes)
            if (mode.name == argv[2])
                return benchmark({argv[1], mode, bytes, workers, checkpoints}, count, warmup);
    }
    std::cerr << "usage: rpc_bench http[s]://HOST:PORT/rpc_bench_echo MODE BYTES WORKERS COUNT WARMUP"
                 " | rpc_bench parse BYTES COUNT (HOST: 127.0.0.1 or localhost)\n";
    return 2;
}
catch (const std::exception &e)
{
    std::cerr << "rpc_bench: " << e.what() << '\n';
    return 1;
}
