#pragma once

#include <cstddef>
#include <cstdint>

namespace rpcbench
{
struct Alloc
{
    std::uint64_t calls = 0;
    std::uint64_t bytes = 0;
};

// 成功的全局 C++ new/new[]（含对齐版本）调用及请求字节，不是堆占用或净增量。
// 只累加本线程，不含直接 malloc、其他线程或服务端；传 nullptr 停止计数。
void count_allocations(Alloc *out);
// 整个进程自启动以来的用户态 + 内核态 CPU 时间，单位毫秒。
double cpu_ms();
int parser_bench(std::size_t bytes, unsigned count);
}// namespace rpcbench
