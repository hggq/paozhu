#include <asio.hpp>
#include "http2_frame.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <mutex>
#include <thread>
#include <unordered_map>

using namespace std::chrono;
using asio::ip::tcp;

template<class F>
void measure(const char *name, F run)
{
    std::array<double, 7> times;
    size_t result = 0;
    for (auto &t : times)
    {
        auto start = steady_clock::now();
        result = run();
        t = duration<double, std::milli>(steady_clock::now() - start).count();
        std::cout.flush();
    }
    std::sort(times.begin(), times.end());
    std::cout << name << " ms=" << times[3] << " result=" << result << std::endl;
}

template<class Map>
size_t streams()
{
    Map live;
    size_t total = 0;
    for (unsigned base = 1; base < 200001; base += 200)
    {
        for (unsigned i = 0; i < 100; ++i)
            live.emplace(base + i * 2, i);
        for (unsigned i = 0; i < 800; ++i)
            total += live.at(base + (i * 73 % 100) * 2);
        for (unsigned i = 0; i < 100; ++i)
            live.erase(base + i * 2);
    }
    return total;
}

size_t encode(bool dynamic, bool reuse)
{
    http::hpack_enc_table table;
    std::string block;
    size_t total = 0;
    for (size_t i = 0; i < 50000; ++i)
    {
        if (reuse)
            block.clear();
        else
            std::string().swap(block);
        for (auto &[key, value] : {std::pair{"user-agent", "Paozhu HTTP client"},
                                   std::pair{"accept", "application/json"}})
            http::make_http2_headers_item3(block, std::string(key), std::string(value), dynamic ? &table : nullptr);
        total += block.size();
    }
    return total;
}

size_t send_frames(unsigned batch, bool gather)
{
    asio::io_context ctx;
    tcp::acceptor listener(ctx, {asio::ip::address_v4::loopback(), 0});
    tcp::socket sender(ctx);
    sender.connect(listener.local_endpoint());
    sender.set_option(tcp::no_delay(true));
    auto receiver = listener.accept();
    std::string frame(137, 'x');
    std::vector<asio::const_buffer> frames(batch, asio::buffer(frame));
    constexpr unsigned count = 8192;
    size_t received = 0;
    std::jthread reader([&] {
        std::array<char, 65536> buf;
        while (received < count * frame.size())
            received += receiver.read_some(asio::buffer(buf));
    });
    std::string packed;
    for (unsigned i = 0; i < count; i += batch)
    {
        if (gather)
            asio::write(sender, frames);
        else
        {
            packed.clear();
            for (unsigned j = 0; j < batch; ++j)
                packed += frame;
            asio::write(sender, asio::buffer(packed));
        }
    }
    reader.join();
    return received;
}

asio::awaitable<void> resume(asio::any_io_executor ex, size_t &count)
{
    for (; count < 50000; ++count)
        co_await asio::post(ex, asio::use_awaitable);
}

size_t schedule(bool cross)
{
    asio::io_context ctx;
    auto first = asio::make_strand(ctx);
    size_t count = 0;
    asio::co_spawn(first, resume(cross ? asio::make_strand(ctx) : first, count), asio::detached);
    ctx.run();
    return count;
}

size_t registry(unsigned shards)
{
    struct bucket
    {
        std::mutex guard;
        std::unordered_map<unsigned, std::weak_ptr<unsigned>> entries;
    };
    std::array<bucket, 16> buckets;
    std::array<std::shared_ptr<unsigned>, 32> origins;
    for (unsigned i = 0; i < origins.size(); ++i)
    {
        origins[i] = std::make_shared<unsigned>(i);
        buckets[i % shards].entries[i] = origins[i];
    }
    std::array<size_t, 4> counts{};
    std::array<std::jthread, 4> workers;
    for (unsigned i = 0; i < workers.size(); ++i)
        workers[i] = std::jthread([&, i] {
            size_t sum = 0;
            for (unsigned j = 0; j < 50000; ++j)
            {
                unsigned key = (i + j) % origins.size();
                auto &b = buckets[key % shards];
                std::lock_guard lock(b.guard);
                sum += *b.entries.at(key).lock();
            }
            counts[i] = sum;
        });
    size_t result = 0;
    for (unsigned i = 0; i < workers.size(); ++i)
    {
        workers[i].join();
        result += counts[i];
    }
    return result;
}

int main()
{
    measure("registry1", [] { return registry(1); });
    measure("registry4", [] { return registry(4); });
    measure("registry16", [] { return registry(16); });
    measure("map", streams<std::map<unsigned, unsigned>>);
    measure("unordered_map", streams<std::unordered_map<unsigned, unsigned>>);
    measure("literal", [] { return encode(false, false); });
    measure("literal_reuse", [] { return encode(false, true); });
    measure("indexed", [] { return encode(true, false); });
    measure("indexed_reuse", [] { return encode(true, true); });
    measure("single", [] { return send_frames(1, true); });
    measure("packed8", [] { return send_frames(8, false); });
    measure("gather8", [] { return send_frames(8, true); });
    measure("same_strand", [] { return schedule(false); });
    measure("cross_strand", [] { return schedule(true); });

    for (unsigned quota : {1u, 4u, 64u})
    {
        std::array<unsigned, 32> pending;
        pending.fill(1);
        pending.front() = 64;
        unsigned sent = 0, last_small = 0;
        while (sent < 95)
            for (auto &remaining : pending)
            {
                auto n = std::min(quota, remaining);
                remaining -= n;
                sent += n;
                if (n && &remaining != &pending.front())
                    last_small = sent;
            }
        std::cout << "quota=" << quota << " last_small=" << last_small << '\n';
    }
    for (unsigned threshold : {1u, 32768u})
    {
        unsigned consumed = 0, updates = 0, minimum = 65535;
        for (unsigned i = 0; i < 1024; ++i)
        {
            consumed += 16384;
            minimum = std::min(minimum, 65535 - consumed);
            if (consumed >= threshold)
            {
                ++updates;
                consumed = 0;
            }
        }
        std::cout << "threshold=" << threshold << " updates=" << updates << " minimum=" << minimum << '\n';
    }
}
