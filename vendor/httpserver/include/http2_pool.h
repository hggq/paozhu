#pragma once

#include <asio.hpp>
#include <asio/ssl.hpp>
#include <chrono>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace http
{
enum class protocol { none, http1, h2 };
enum class protocol_policy { h2, http2_first, h2c, http1_first, http1 };
}

namespace http::h2
{
struct session;
using fields = std::vector<std::pair<std::string, std::string>>;
using tls_stream = asio::ssl::stream<asio::ip::tcp::socket>;

struct request
{
    std::string host, port, ca_file, cert_file, key_file;
    protocol_policy policy = protocol_policy::http2_first;
    bool tls = true, isolated = false, replayable = false;
    std::size_t max_connections = 2, max_streams = 100;
    std::chrono::milliseconds timeout{30000}, idle_timeout{30000};
    std::stop_token stop;

    fields headers;
    std::function<std::string(std::size_t)> read_body;
    std::function<void()> rewind_body;
    std::function<void(unsigned, const fields &)> on_headers;
    std::function<asio::awaitable<void>(std::string_view)> on_data;

    asio::error_code ec;
    protocol alpn = protocol::none;
    bool negotiated_h2 = false;
    std::shared_ptr<tls_stream> fallback;
    std::shared_ptr<asio::ip::tcp::socket> plain_fallback;
    // Transport completion. The second argument is true only for known unprocessed streams.
    std::function<void(asio::error_code, bool)> complete;
};

asio::awaitable<std::shared_ptr<session>> async_connect(std::shared_ptr<request>);
asio::awaitable<void> async_send(std::shared_ptr<request>, std::shared_ptr<session> pinned = {});
// Post retirement of idle transports before letting a short-lived context drain.
void close_idle(asio::execution_context &);
}
