#include "metrics.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <new>
#include <numeric>
#include <ratio>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <asio/io_context.hpp>
#include <zlib.h>
#include "client_context.h"
#include "common/cost_define.h"
#include "http_rpcclient.h"
#include "httppeer.h"
#include "rpc_parse.h"

#ifdef _WIN32
#include <malloc.h>
#include <windows.h>
#else
#include <cerrno>
#include <time.h>
#endif

namespace
{
thread_local rpcbench::Alloc *active = nullptr;

void *record(void *ptr, std::size_t size)
{
    if (!ptr)
        throw std::bad_alloc();
    if (active)
    {
        ++active->calls;
        active->bytes += size;
    }
    return ptr;
}

struct CountScope
{
    explicit CountScope(rpcbench::Alloc &out) { rpcbench::count_allocations(&out); }
    ~CountScope() { rpcbench::count_allocations(nullptr); }
};
}// namespace

void *operator new(std::size_t size) { return record(std::malloc(size == 0 ? 1 : size), size); }
void *operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void *ptr) noexcept { std::free(ptr); }
void operator delete[](void *ptr) noexcept { std::free(ptr); }
void operator delete(void *ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void *ptr, std::size_t) noexcept { std::free(ptr); }

void *operator new(std::size_t size, std::align_val_t align)
{
    const auto alignment = (std::max)(sizeof(void *), static_cast<std::size_t>(align));
    const auto n         = size == 0 ? 1 : size;
#ifdef _WIN32
    return record(_aligned_malloc(n, alignment), size);
#else
    void *ptr = nullptr;
    if (posix_memalign(&ptr, alignment, n) != 0)
        throw std::bad_alloc();
    return record(ptr, size);
#endif
}
void *operator new[](std::size_t size, std::align_val_t align) { return ::operator new(size, align); }
void operator delete(void *ptr, std::align_val_t) noexcept
{
#ifdef _WIN32
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}
void operator delete[](void *ptr, std::align_val_t align) noexcept { ::operator delete(ptr, align); }
void operator delete(void *ptr, std::size_t, std::align_val_t align) noexcept { ::operator delete(ptr, align); }
void operator delete[](void *ptr, std::size_t, std::align_val_t align) noexcept { ::operator delete(ptr, align); }

namespace rpcbench
{
void count_allocations(Alloc *out) { active = out; }

double cpu_ms()
{
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "GetProcessTimes");
    auto ticks = [](FILETIME t)
    { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double>(ticks(kernel) + ticks(user)) / 10000.0;
#else
    timespec t{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t) != 0)
        throw std::system_error(errno, std::generic_category(), "clock_gettime(CLOCK_PROCESS_CPUTIME_ID)");
    return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
#endif
}

int parser_bench(std::size_t bytes, unsigned count)
{
    using Clock = std::chrono::steady_clock;
    if (count == 0 || bytes > CONST_RPC_BODY_MEM_LIMIT)
        throw std::invalid_argument("parse requires a positive count and an in-memory RPC body");
    http::get_client_context_obj(std::make_shared<asio::io_context>());

    http::rpc_parse response;
    response.peer     = std::make_shared<http::httppeer>();
    auto &peer        = *response.peer;
    peer.status_code  = 200;
    peer.content_type = "application/octet-stream";
    peer.output.resize(bytes);
    for (std::size_t i = 0; i < bytes; ++i)
        peer.output[i] = static_cast<char>((i * 255) ^ (i >> 8) ^ (i >> 16));
    response.build_header();
    if (response.iserror)
        throw std::runtime_error("rpc_parse::build_header failed");

    // 与服务端两次写入对应：首片为完整响应头，正文按原客户端 2048 字节读上限分片。
    const auto *header             = reinterpret_cast<const unsigned char *>(response.send_content.data());
    const auto *body               = reinterpret_cast<const unsigned char *>(peer.output.data());
    constexpr std::size_t fragment = 2048;
    bool passed                    = true;
    for (bool reserve : {false, true})
    {
        // 新客户端避免上一帧的容量影响下一帧；整批计时含换对象和校验，单次计时与分配只包围解析。
        auto client = std::make_shared<http::rpc_client>();
        std::vector<double> samples(count);
        Alloc alloc;
        unsigned ok            = 0;
        const double cpu_start = cpu_ms();
        const auto start       = Clock::now();
        for (unsigned i = 0; i < count; ++i)
        {
            if (i != 0)
                client = std::make_shared<http::rpc_client>();
            auto &page       = client->page;
            const auto begin = Clock::now();
            {
                CountScope scope(alloc);
                client->process(header, static_cast<unsigned>(response.send_content.size()));
                if (reserve && !client->iserror && client->isbody && !client->isfinish && !page.ischunked &&
                    page.page_size > 0 && page.page_size <= CONST_RPC_BODY_MEM_LIMIT)
                    page.content.reserve(static_cast<std::size_t>(page.page_size));
                for (std::size_t pos = 0; pos < bytes && !client->iserror && !client->isfinish; pos += fragment)
                {
                    client->offsetnum = 0;
                    client->process_append(body + pos, static_cast<unsigned>((std::min)(fragment, bytes - pos)));
                }
            }
            const auto elapsed = Clock::now() - begin;
            if (!client->iserror && client->isfinish && !page.ischunked && !page.isfile && page.status_code == 200 &&
                page.content_type == peer.content_type && page.page_size == bytes && page.content_length == bytes &&
                page.content == peer.output)
                samples[ok++] = std::chrono::duration<double, std::micro>(elapsed).count();
        }
        const double wall = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        const double cpu  = cpu_ms() - cpu_start;
        samples.resize(ok);
        const double mean = ok ? std::accumulate(samples.begin(), samples.end(), 0.0) / ok : 0.0;
        std::sort(samples.begin(), samples.end());
        auto percentile = [&](unsigned p)
        { return ok ? samples[(samples.size() * p - 1) / 100] : 0.0; };
        // 每帧已逐字节比对；在计时区外对最后一帧计算 CRC，便于交叉核对两臂输出。
        const auto &last    = client->page.content;
        const auto checksum = crc32(0, reinterpret_cast<const Bytef *>(last.data()), static_cast<uInt>(last.size()));
        std::cout << "{\"phase\":\"parse\",\"mode\":\"" << (reserve ? "reserve" : "current") << "\",\"bytes\":" << bytes
                  << ",\"workers\":1,\"connections\":0,\"attempts\":" << count << ",\"ok\":" << ok << ",\"samples\":" << ok
                  << ",\"errors\":" << count - ok << ",\"error_rate\":" << static_cast<double>(count - ok) / count
                  << ",\"rps\":" << (wall > 0 ? ok * 1000.0 / wall : 0.0) << ",\"cpu_ms\":" << cpu << ",\"wall_ms\":" << wall
                  << ",\"parse_us\":" << mean << ",\"p50_us\":" << percentile(50) << ",\"p95_us\":" << percentile(95)
                  << ",\"p99_us\":" << percentile(99) << ",\"allocs\":" << alloc.calls << ",\"alloc_bytes\":" << alloc.bytes
                  << ",\"checksum\":" << checksum << "}\n";
        if (ok != count)
            passed = false;
    }
    return passed ? 0 : 1;
}
}// namespace rpcbench
