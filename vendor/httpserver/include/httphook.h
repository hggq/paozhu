#ifndef PROJECT_FUNC_H
#define PROJECT_FUNC_H

#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <memory>
#include <string_view>
#include "httppeer.h"
#include "asio.hpp"

namespace http
{
extern std::map<std::string, bool> _block_ip_tables;
extern std::map<std::string, bool> _block_host_tables;

extern std::map<std::string, bool> _passport_ip_tables;
extern std::map<std::string, bool> _passport_host_tables;

bool check_blockip(std::shared_ptr<client_session> peer_session);
bool check_pressl_blockip(std::shared_ptr<client_session> peer_session);
bool hook_host_http1(std::shared_ptr<httppeer> peer);
bool hook_host_http2(std::shared_ptr<httppeer> peer);

// host_log：把本条请求写入 cms.sitelog（协程版，调用方用 co_spawn 挂到 strand 上）
// Per-request URL visit log into cms.sitelog; coroutine, caller co_spawns it.
asio::awaitable<void> hook_host_log(std::shared_ptr<httppeer> peer, std::string_view host, unsigned int host_index = 0);
}// namespace http
#endif
