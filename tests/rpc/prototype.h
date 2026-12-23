#ifndef PAOZHU_RPC_BENCH_PROTOTYPE_H
#define PAOZHU_RPC_BENCH_PROTOTYPE_H

#include <cstdint>

namespace http
{
class rpc_client;
}

namespace rpcbench
{
struct Stages
{
    double dns_us            = 0;// resolver.resolve, including numeric addresses and local names
    double tcp_us            = 0;
    double tls_init_us       = 0;
    double tls_us            = 0;
    double encode_us         = 0;// Header only; the body append is measured separately.
    double write_us          = 0;
    double read_us           = 0;
    double parse_us          = 0;
    double copy_us           = 0;
    std::uint64_t copy_bytes = 0;
};

void exchange(http::rpc_client &client, bool gather, Stages &out);
}// namespace rpcbench
#endif
