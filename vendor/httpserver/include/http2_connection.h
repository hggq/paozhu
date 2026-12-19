#pragma once

#include "http2_pool.h"
#include "http2_wire.h"
#include <array>
#include <deque>
#include <map>
#include <optional>

namespace http::h2
{
// All entry points and socket completions run on the origin's strand.
class connection : public std::enable_shared_from_this<connection>
{
  public:
    connection(asio::any_io_executor, std::shared_ptr<asio::ip::tcp::socket>,
               std::shared_ptr<tls_stream>, std::function<void()>, std::size_t max_streams);
    void start();
    void submit(std::shared_ptr<request>);
    void cancel(std::shared_ptr<request>);
    void close();
    std::size_t capacity() const;
    std::size_t active() const { return streams.size(); }
    bool draining() const { return retiring || stopped; }
    bool ready() const { return configured; }
    asio::error_code error() const { return failure; }

  private:
    enum class phase { pending, awaiting_headers, informational, receiving, received, failed };
    struct stream
    {
        std::shared_ptr<request> req;
        phase state = phase::pending;
        bool sending = false, consuming = false, no_body = false;
        std::int64_t send_window = 0, recv_window = 65535;
        std::uint32_t consumed = 0;
        std::optional<std::uint64_t> upload_remaining, remaining;
        std::deque<std::string> chunks;
        asio::cancellation_signal interrupt;
        asio::error_code failure;
    };

    asio::any_io_executor executor;
    std::shared_ptr<asio::ip::tcp::socket> socket;
    std::shared_ptr<tls_stream> tls;
    std::function<void()> changed;
    std::size_t local_limit;
    std::uint32_t peer_limit = 0xffffffffu, next_id = 1, last_opened = 0, last_accepted = 0x7fffffffu;
    std::int64_t initial_window = 65535, send_window = 65535, recv_window = 65535;
    std::uint32_t consumed = 0;
    bool configured = false, acknowledged = false, retiring = false, stopped = false;
    asio::error_code failure;
    std::map<std::uint32_t, stream> streams;
    std::uint32_t last_upload = 0;
    encoder encode_table;
    decoder decode_table;
    std::uint32_t continuation = 0;
    bool headers_end_stream = false;
    std::string header_block;
    std::array<char, 32768> input;
    std::size_t buffered = 0;
    bool reading = false, writing = false;
    std::chrono::milliseconds shutdown_timeout{};
    std::optional<asio::steady_timer> closing;
    std::string control, output;

    void read();
    void receive(std::size_t);
    void handle(frame_header, std::string_view);
    void settings(std::string_view);
    void response_headers(std::uint32_t);
    void data(std::uint32_t, std::string_view, std::uint32_t, bool);
    void end_response(std::uint32_t);
    void start_consumer(std::uint32_t);
    asio::awaitable<void> consume(std::uint32_t);
    void credit_connection(std::size_t);
    void credit(std::uint32_t, std::size_t);
    void schedule_write();
    void write();
    void open_streams();
    void upload();
    void reset(std::uint32_t, std::uint32_t, asio::error_code = {});
    void finish(std::uint32_t, asio::error_code = {}, bool unprocessed = false);
    void protocol_error(std::uint32_t);
    void shutdown_tls();
    void shutdown(asio::error_code);
};
}
