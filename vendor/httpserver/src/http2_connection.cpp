#include "http2_connection.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <exception>
#include <system_error>

namespace http::h2
{
namespace
{
constexpr std::size_t frame_size = 16384;
enum frame_type : std::uint8_t
{
    data_type, headers_type, priority, rst, settings_type, push, ping, goaway, update, continuation_type
};
enum reason : std::uint32_t
{
    protocol = 1, internal = 2, flow = 3, closed = 5, size_error = 6, refused = 7,
    cancelled = 8, compression = 9, excessive = 11
};

struct category final : std::error_category
{
    explicit category(const char *label) : label(label) {}
    const char *label;
    const char *name() const noexcept override { return label; }
    std::string message(int code) const override { return std::string(label) + " error " + std::to_string(code); }
};
const category connection_error("http2.connection"), stream_error("http2.stream");

asio::error_code callback_error()
{
    try { throw; }
    catch (const std::system_error &e) { return e.code(); }
    catch (...) { return asio::error::fault; }
}
}

connection::connection(asio::any_io_executor ex, std::shared_ptr<asio::ip::tcp::socket> plain,
                       std::shared_ptr<tls_stream> secure, std::function<void()> notify, std::size_t limit)
    : executor(ex), socket(std::move(plain)), tls(std::move(secure)), changed(std::move(notify)), local_limit(limit)
{
}

void connection::start()
{
    control = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    // Disable server push and advertise the decoder's 64 KiB header list budget.
    control += frame(settings_type, 0, 0, std::string_view("\0\2\0\0\0\0\0\6\0\1\0\0", 12));
    // Reserve one receive window per local stream so a suspended consumer
    // cannot exhaust the credit needed by its siblings.
    const auto windows = (std::min<std::size_t>)(local_limit, 0x7fffffffu / 65535u);
    if (windows > 1)
    {
        auto extra = static_cast<std::uint32_t>((windows - 1) * 65535u);
        control += frame(update, 0, 0, u32(extra));
        recv_window += extra;
    }
    schedule_write();
    read();
}

std::size_t connection::capacity() const
{
    const auto limit = (std::min<std::size_t>)(local_limit, peer_limit);
    return configured && !draining() && limit > active() ? limit - active() : 0;
}

void connection::submit(std::shared_ptr<request> req)
{
    streams[next_id].req = std::move(req);
    next_id += 2;
    if (next_id > 0x7fffffffu)
    {
        retiring = true;
        changed();
    }
    schedule_write();
}

void connection::cancel(std::shared_ptr<request> req)
{
    for (auto &[id, s] : streams)
        if (s.req == req)
            return reset(id, cancelled, asio::error::operation_aborted);
}

void connection::close()
{
    if (stopped || closing)
        return;
    // A peer that sent GOAWAY may stop reading after its final response.
    // Only initiate a new close exchange when retiring a reusable connection.
    if (tls && !retiring && streams.empty() && !failure && shutdown_timeout.count() > 0)
    {
        retiring = true;
        closing.emplace(executor, shutdown_timeout);
        closing->async_wait([self = shared_from_this()](asio::error_code ec) {
            if (!ec)
                self->shutdown(asio::error::timed_out);
        });
        control += frame(goaway, 0, 0, u32(0) + u32(0));
        schedule_write();
        return;
    }
    shutdown(asio::error::operation_aborted);
}

void connection::shutdown_tls()
{
    // Drain queued writes and let the outstanding read unwind before SSL_shutdown.
    if (reading)
    {
        asio::error_code ec;
        tls->next_layer().cancel(ec);
        if (ec)
            shutdown(ec);
        return;
    }
    tls->async_shutdown(asio::bind_executor(executor, [self = shared_from_this()](asio::error_code ec) {
        self->shutdown(ec);
    }));
}

void connection::shutdown(asio::error_code ec)
{
    if (stopped)
        return;
    stopped = true;
    if (closing)
        closing->cancel();
    failure = ec;
    asio::error_code ignored;
    (tls ? tls->next_layer() : *socket).close(ignored);
    for (auto it = streams.begin(); it != streams.end();)
    {
        const auto &[id, s] = *it++;
        if (s.state != phase::received || ec == asio::error::operation_aborted)
            finish(id, ec, s.state == phase::pending);
    }
    changed();
}

void connection::protocol_error(std::uint32_t code)
{
    failure = {static_cast<int>(code), connection_error};
    retiring = true;
    control = frame(goaway, 0, 0, u32(0) + u32(code));
    schedule_write();
    changed();
}

void connection::reset(std::uint32_t id, std::uint32_t code, asio::error_code ec)
{
    auto it = streams.find(id);
    if (it == streams.end() || it->second.state == phase::failed)
        return;
    if (!stopped && !failure && it->second.state != phase::pending)
    {
        control += frame(rst, 0, id, u32(code));
        schedule_write();
    }
    if (!ec)
        ec = {static_cast<int>(code), stream_error};
    finish(id, ec);
}

void connection::finish(std::uint32_t id, asio::error_code ec, bool unprocessed)
{
    auto it = streams.find(id);
    auto &s = it->second;
    if (s.consuming)
    {
        // A suspended consumer still borrows its current chunk and the caller's state.
        if (s.state != phase::failed)
        {
            s.state = phase::failed;
            s.failure = ec;
            s.interrupt.emit(asio::cancellation_type::all);
        }
        return;
    }
    for (const auto &chunk : s.chunks)
        credit_connection(chunk.size());
    auto req = std::move(s.req);
    streams.erase(it);
    shutdown_timeout = !ec && streams.empty() ? req->idle_timeout : std::chrono::milliseconds{};
    req->complete(ec, unprocessed);
    if (!stopped)
    {
        schedule_write();
        changed();
    }
}

void connection::schedule_write()
{
    if (!writing && !stopped)
    {
        writing = true;
        asio::post(executor, [self = shared_from_this()] { self->write(); });
    }
}

void connection::write()
{
    if (stopped)
        return;
    output.clear();
    output.swap(control);
    const bool fatal = !!failure;
    if (!fatal)
    {
        open_streams();
        upload();
    }
    if (output.empty())
    {
        writing = false;
        if (!control.empty())
            schedule_write();
        else if (closing)
            shutdown_tls();
        else if (retiring && streams.empty())
            close();
        return;
    }
    auto done = asio::bind_executor(executor, [self = shared_from_this(), fatal](asio::error_code ec, std::size_t) {
        if (fatal || ec)
            return self->shutdown(self->failure ? self->failure : ec);
        self->write();
        self->read();
    });
    if (tls)
        asio::async_write(*tls, asio::buffer(output), std::move(done));
    else
        asio::async_write(*socket, asio::buffer(output), std::move(done));
}

void connection::open_streams()
{
    auto first = streams.upper_bound(last_opened);
    if (first == streams.end())
        return;
    auto opened = static_cast<std::size_t>(std::distance(streams.begin(), first));
    for (unsigned count = 0; count < 8 && first != streams.end() && opened < peer_limit && output.size() < frame_size; ++count)
    {
        auto &[id, s] = *first++;
        ++opened;
        last_opened = id;
        s.state = phase::awaiting_headers;
        s.send_window = initial_window;
        for (auto &[name, value] : s.req->headers)
            if (name == ":method")
                s.no_body = value == "HEAD";
            else if (name == "content-length")
                std::from_chars(value.data(), value.data() + value.size(), s.upload_remaining.emplace());
        s.sending = s.req->read_body && s.upload_remaining != 0;
        // Commit encoder mutations and the entire CONTINUATION chain together.
        const auto block = encode_table.encode(s.req->headers);
        std::string_view remaining(block);
        std::uint8_t type = headers_type, flags = s.sending ? 0 : 1;
        do
        {
            auto part = remaining.substr(0, frame_size);
            remaining.remove_prefix(part.size());
            output += frame(type, flags | (remaining.empty() ? 4 : 0), id, part);
            type = continuation_type;
            flags = 0;
        } while (!remaining.empty());
    }
}

void connection::upload()
{
    auto it = streams.upper_bound(last_upload);
    for (auto count = active(); count && output.size() < frame_size && send_window > 0; --count)
    {
        if (it == streams.end())
            it = streams.begin();
        const auto id = it->first;
        auto &s = it++->second;
        if (!s.sending || s.send_window <= 0 || s.state == phase::failed)
            continue;
        // Keep one fair scheduling quantum even if the peer permits larger frames.
        auto n = static_cast<std::size_t>((std::min)({send_window, s.send_window, std::int64_t(frame_size)}));
        if (s.upload_remaining && *s.upload_remaining < n)
            n = static_cast<std::size_t>(*s.upload_remaining);
        std::string chunk;
        try { chunk = s.req->read_body(n); }
        catch (...)
        {
            reset(id, internal, callback_error());
            continue;
        }
        if (chunk.size() > n || (s.upload_remaining && (chunk.empty() || chunk.size() > *s.upload_remaining)))
        {
            reset(id, internal, asio::error::message_size);
            continue;
        }
        last_upload = id;
        if (s.upload_remaining)
            *s.upload_remaining -= chunk.size();
        s.sending = !chunk.empty() && s.upload_remaining != 0;
        send_window -= static_cast<std::int64_t>(chunk.size());
        s.send_window -= static_cast<std::int64_t>(chunk.size());
        output += frame(data_type, s.sending ? 0 : 1, id, chunk);
    }
}

void connection::read()
{
    if (reading || stopped || closing || failure || control.size() >= frame_size)
        return;
    reading = true;
    auto buffer = asio::buffer(input.data() + buffered, input.size() - buffered);
    auto done = asio::bind_executor(executor, [self = shared_from_this()](asio::error_code ec, std::size_t n) {
        self->reading = false;
        if (self->closing)
        {
            if (!self->writing && !self->stopped)
                self->shutdown_tls();
            return;
        }
        if (ec)
            return self->shutdown(ec);
        self->receive(n);
    });
    if (tls)
        tls->async_read_some(buffer, std::move(done));
    else
        socket->async_read_some(buffer, std::move(done));
}

void connection::receive(std::size_t n)
{
    buffered += n;
    auto bytes = std::string_view(input.data(), buffered);
    while (bytes.size() >= 9 && !stopped && !failure)
    {
        auto h = parse_frame(bytes.data());
        if (h.length > frame_size)
            return protocol_error(size_error);
        if (bytes.size() < 9 + h.length)
            break;
        handle(h, bytes.substr(9, h.length));
        bytes.remove_prefix(9 + h.length);
    }
    buffered = bytes.size();
    if (buffered)
        std::memmove(input.data(), bytes.data(), buffered);
    read();
}

void connection::settings(std::string_view bytes)
{
    while (!bytes.empty())
    {
        const auto key = static_cast<std::uint16_t>(read32(bytes.data()) >> 16);
        const auto value = read32(bytes.data() + 2);
        bytes.remove_prefix(6);
        if (const auto code = setting_error(key, value))
            return protocol_error(code);
        switch (key)
        {
        case HTTP2_SETTINGS_HEADER_TABLE_SIZE:
            encode_table.resize(value);
            break;
        case HTTP2_SETTINGS_MAX_CONCURRENT_STREAM:
            peer_limit = value;
            break;
        case HTTP2_SETTINGS_INITIAL_WINDOW_SIZE:
            for (auto &[id, s] : streams)
                if (s.sending)
                {
                    s.send_window += value - initial_window;
                    if (s.send_window > 0x7fffffff)
                        return protocol_error(flow);
                }
            initial_window = value;
            break;
        // All outgoing frames fit even the smallest peer MAX_FRAME_SIZE.
        }
    }
    configured = true;
    control += frame(settings_type, 1, 0);
    schedule_write();
    changed();
}

void connection::handle(frame_header h, std::string_view bytes)
{
    const auto id = h.sid;
    if (!configured && (h.type != settings_type || (h.flags & 1)))
        return protocol_error(protocol);
    if (continuation && (h.type != continuation_type || id != continuation))
        return protocol_error(protocol);
    switch (h.type)
    {
    case settings_type:
        if (id)
            return protocol_error(protocol);
        if (h.length % 6 || ((h.flags & 1) && h.length))
            return protocol_error(size_error);
        if (!(h.flags & 1))
            return settings(bytes);
        if (acknowledged)
            return protocol_error(protocol);
        acknowledged = true;
        return;
    case push:
        return protocol_error(protocol);
    case ping:
        if (id)
            return protocol_error(protocol);
        if (bytes.size() != 8)
            return protocol_error(size_error);
        if (!(h.flags & 1))
        {
            control += frame(ping, 1, 0, bytes);
            schedule_write();
        }
        return;
    case goaway:
    {
        if (id)
            return protocol_error(protocol);
        if (bytes.size() < 8)
            return protocol_error(size_error);
        auto last = read32(bytes.data()) & 0x7fffffffu;
        if (last > last_accepted)
            return protocol_error(protocol);
        last_accepted = last;
        retiring = true;
        const auto code = read32(bytes.data() + 4);
        for (auto it = streams.upper_bound((std::min)(last, last_opened)); it != streams.end();)
        {
            auto &[sid, s] = *it++;
            if (s.state != phase::received)
                finish(sid, {static_cast<int>(code ? code : refused), connection_error},
                       s.state == phase::pending || s.state == phase::awaiting_headers);
        }
        changed();
        schedule_write();
        return;
    }
    case priority:
        if (!id)
            return protocol_error(protocol);
        if (h.length != 5)
            return reset(id, size_error);
        return;
    case update:
    case rst:
        if (h.length != 4)
            return protocol_error(size_error);
        if (!id && h.type == update)
        {
            auto increment = read32(bytes.data()) & 0x7fffffffu;
            if (!increment || !can_grow(send_window, increment))
                return protocol_error(increment ? flow : protocol);
            send_window += increment;
            return schedule_write();
        }
        break;
    case data_type:
    case headers_type:
    case continuation_type:
        break;
    default:
        return;
    }
    if (!(id & 1) || id > last_opened)
        return protocol_error(protocol);
    if (h.type == update || h.type == rst)
    {
        auto it = streams.find(id);
        if (it == streams.end() || it->second.state == phase::failed)
            return;
        auto &s = it->second;
        const auto value = read32(bytes.data());
        if (h.type == rst)
        {
            if (s.state == phase::received && !value)
                return;
            return finish(id, {static_cast<int>(value ? value : closed), stream_error},
                          value == refused && s.state == phase::awaiting_headers);
        }
        const auto increment = value & 0x7fffffffu;
        if (!increment || !can_grow(s.send_window, increment))
            return reset(id, increment ? flow : protocol);
        s.send_window += increment;
        return schedule_write();
    }
    if (h.type == continuation_type)
    {
        if (!continuation)
            return protocol_error(protocol);
    }
    else
    {
        if (h.flags & 8)
        {
            if (bytes.empty() || static_cast<unsigned char>(bytes.front()) >= bytes.size())
                return protocol_error(protocol);
            bytes.remove_suffix(static_cast<unsigned char>(bytes.front()));
            bytes.remove_prefix(1);
        }
        if (h.type == data_type)
            return data(id, bytes, h.length, h.flags & 1);
        if (h.flags & 32)
        {
            if (bytes.size() < 5)
                return protocol_error(size_error);
            bytes.remove_prefix(5);
        }
        headers_end_stream = h.flags & 1;
    }
    if (header_block.size() + bytes.size() > 65536)
        return protocol_error(excessive);
    header_block.append(bytes);
    continuation = (h.flags & 4) ? 0 : id;
    if (!continuation)
        response_headers(id);
}

void connection::response_headers(std::uint32_t id)
{
    // Decode even after local cancellation to keep the shared dynamic table in sync.
    fields decoded;
    if (!decode_table.decode(header_block, decoded))
        return protocol_error(compression);
    header_block.clear();
    auto it = streams.find(id);
    if (it == streams.end() || it->second.state == phase::failed)
        return;
    auto &s = it->second;
    if (s.state == phase::received)
        return reset(id, closed);
    const bool trailer = s.state == phase::receiving;
    unsigned status = 0;
    std::optional<std::uint64_t> length;
    for (const auto &[name, value] : decoded)
    {
        if (name == ":status" && !trailer && !status)
        {
            auto parsed = std::from_chars(value.data(), value.data() + value.size(), status);
            if (value.size() != 3 || parsed.ptr != value.data() + 3 || status < 100 || status == 101 || status > 599)
                return reset(id, protocol);
            continue;
        }
        if ((!trailer && !status) || !valid_field(name, value) || name == "te")
            return reset(id, protocol);
        if (name == "content-length")
        {
            std::uint64_t n;
            const auto end = value.data() + value.size();
            auto parsed = std::from_chars(value.data(), end, n);
            if (trailer || length || parsed.ec != std::errc{} || parsed.ptr != end || status < 200 || status == 204)
                return reset(id, protocol);
            length = n;
        }
    }
    if (trailer)
        return headers_end_stream ? end_response(id) : reset(id, protocol);
    if (!status || (status < 200 && headers_end_stream))
        return reset(id, protocol);
    if (status < 200)
    {
        s.state = phase::informational;
        return;
    }
    s.state = phase::receiving;
    s.no_body = s.no_body || status == 204 || status == 304;
    if (!s.no_body)
        s.remaining = length;
    try { s.req->on_headers(status, decoded); }
    catch (...) { return reset(id, cancelled, callback_error()); }
    if (headers_end_stream)
        end_response(id);
}

void connection::end_response(std::uint32_t id)
{
    auto &s = streams.at(id);
    if (s.remaining.value_or(0))
        return reset(id, protocol);
    s.state = phase::received;
    if (s.sending)
    {
        s.sending = false;
        control += frame(rst, 0, id, u32(0));
        schedule_write();
    }
    if (!s.consuming)
        finish(id);
}

void connection::credit_connection(std::size_t n)
{
    consumed += static_cast<std::uint32_t>(n);
    if (consumed >= 32768 && !stopped && !failure)
    {
        control += frame(update, 0, 0, u32(consumed));
        recv_window += consumed;
        consumed = 0;
        schedule_write();
    }
}

void connection::credit(std::uint32_t id, std::size_t n)
{
    credit_connection(n);
    auto &s = streams.at(id);
    s.consumed += static_cast<std::uint32_t>(n);
    if (s.consumed >= 32768 && s.state == phase::receiving && !stopped && !failure)
    {
        control += frame(update, 0, id, u32(s.consumed));
        s.recv_window += s.consumed;
        s.consumed = 0;
        schedule_write();
    }
}

void connection::data(std::uint32_t id, std::string_view bytes, std::uint32_t length, bool end)
{
    recv_window -= length;
    if (recv_window < 0)
        return protocol_error(flow);
    auto it = streams.find(id);
    if (it == streams.end() || it->second.state == phase::failed)
        return credit_connection(length);
    auto &s = it->second;
    s.recv_window -= length;
    if (s.state != phase::receiving || (s.no_body && !bytes.empty()) ||
        s.recv_window < 0 || (s.remaining && *s.remaining < bytes.size()))
    {
        credit_connection(length);
        return reset(id, s.state == phase::received ? closed : s.recv_window < 0 ? flow : protocol);
    }
    if (s.remaining)
        *s.remaining -= bytes.size();
    credit(id, length - bytes.size());
    if (!bytes.empty())
    {
        s.chunks.emplace_back(bytes);
        if (!s.consuming)
            start_consumer(id);
    }
    if (end)
        end_response(id);
}

void connection::start_consumer(std::uint32_t id)
{
    auto &s = streams.at(id);
    s.consuming = true;
    asio::co_spawn(executor, consume(id), asio::bind_cancellation_slot(s.interrupt.slot(),
        [self = shared_from_this(), id](std::exception_ptr error) {
            auto &state = self->streams.at(id);
            state.consuming = false;
            if (state.state == phase::failed)
                return self->finish(id, state.failure);
            if (error)
            {
                try { std::rethrow_exception(error); }
                catch (...) { return self->reset(id, cancelled, callback_error()); }
            }
            if (!state.chunks.empty())
                return self->start_consumer(id);
            if (state.state == phase::received)
                self->finish(id);
        }));
}

asio::awaitable<void> connection::consume(std::uint32_t id)
{
    auto &s = streams.at(id);
    while (!s.chunks.empty() && s.state != phase::failed)
    {
        co_await s.req->on_data(s.chunks.front());
        credit(id, s.chunks.front().size());
        s.chunks.pop_front();
    }
}
}
