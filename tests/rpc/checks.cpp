#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <exception>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif
#include <asio.hpp>
#include "datetime.h"
#include "http_rpcclient.h"
#include "httppeer.h"
#include "client_context.h"
#include "rpc_parse.h"

namespace
{
using Client                      = http::rpc_client;
constexpr std::string_view octets = "application/octet-stream";
constexpr std::string_view route  = "/rpc_bench_echo";

void require(bool ok, std::string_view message)
{
    if (!ok)
        throw std::runtime_error(std::string(message));
}

std::string binary(std::string_view rid, std::size_t padding = 0)
{
    std::string body(rid);
    body.append(padding, 'b');
    body.append("\0\xff\n", 3);
    return body;
}

const std::string &header(const Client &client, std::string_view key)
{
    for (const auto &field : client.page.header)
        if (field.name == key)
            return field.value;
    throw std::runtime_error("missing response header: " + std::string(key));
}

void response(const Client &client, std::string_view body, bool chunked = false)
{
    const auto &page = client.page;
    if (client.iserror || !client.isfinish)
        throw std::runtime_error("incomplete RPC response: " + client.error_msg);
    require(page.status_code == 200 && page.content_type == octets, "unexpected RPC status or type");
    require(page.ischunked == chunked && (chunked || page.page_size == body.size()) &&
                page.content_length == body.size() && page.content == body,
            "wrong framing, length or binary content");
}

unsigned echo(const Client &client, std::string_view rid, std::string_view body)
{
    response(client, body);
    require(client.page.header.size() == 2 && header(client, "x-rid") == rid, "stale or missing request ID");
    const auto &text = header(client, "x-port");
    unsigned port    = 0;
    const auto end   = text.data() + text.size();
    const auto value = std::from_chars(text.data(), end, port);
    require(value.ec == std::errc{} && value.ptr == end && port > 0 && port <= 65535, "bad peer port");
    return port;
}

void prepare(Client &client, std::string_view rid, std::string_view body)
{
    client.parameter.clear();
    client.set_header("rid", rid);
    client.content_type = octets;
    client.content      = body;
}

// The short wire fixtures use two-byte big-endian sizes, independently of the production encoder.
std::string u16(std::size_t n)
{
    return {static_cast<char>(n >> 8), static_cast<char>(n & 255)};
}

std::string field(std::string_view name, std::string_view value)
{
    return std::string(name) + ' ' + u16(value.size()) + std::string(value) + '\n';
}

std::string request(std::string_view rid, std::string_view body, std::string_view query = {})
{
    std::string wire = "rpc ";
    wire.append(route).append(query).push_back('\n');
    wire += field("HOST", "127.0.0.1") + field("size", u16(body.size())) + field("type", octets);
    if (!rid.empty())
        wire += field("rid", rid);
    wire.push_back('\n');
    wire.append(body);
    return wire;
}

template <class Parser>
void feed(Parser &parser, bool first, const unsigned char *data, std::size_t n)
{
    parser.offsetnum = 0;
    if (first)
        parser.process(data, static_cast<unsigned>(n));
    else
        parser.process_append(data, static_cast<unsigned>(n));
}

// Try every two-piece split, no split, then a byte at a time. The server dispatcher
// supplies the request parser with at least "rpc "; response prefixes have no such guarantee.
template <class Parser, class Check>
void splits(std::string frame, std::string_view next, Check check)
{
    constexpr bool incoming      = std::is_same_v<Parser, http::rpc_parse>;
    constexpr std::size_t prefix = incoming ? 4 : 1;
    const auto end               = frame.size();
    frame.append(next);
    for (std::size_t cut = 0; cut <= end; ++cut)
    {
        if (cut && cut < prefix)
            continue;
        Parser parser;
        if constexpr (incoming)
            parser.peer = std::make_shared<http::httppeer>();
        std::size_t pos = 0;
        auto consume    = [&](std::size_t until)
        {
            const auto count = (until == end ? frame.size() : until) - pos;
            feed(parser, pos == 0, reinterpret_cast<const unsigned char *>(frame.data() + pos), count);
            if (parser.iserror || parser.isfinish != (until == end) || parser.offsetnum != until - pos)
                throw std::runtime_error(std::string(incoming ? "request" : "response") +
                                         " framing at split " + std::to_string(cut) + ", byte " + std::to_string(until));
            pos = until;
        };
        if (cut == end)
        {
            consume(prefix);
            while (pos + 1 < end)
                consume(pos + 1);
        }
        else if (cut)
            consume(cut);
        consume(end);
        check(parser);
    }
}

void check_parsers()
{
    const auto body = binary("101", 257);
    const auto next = request("102", {});
    splits<http::rpc_parse>(request("101", body, "?tag=one&seq=2"), next, [&](const http::rpc_parse &parser)
                            {
        auto &peer = *parser.peer;
        require(peer.host == "127.0.0.1" && peer.url == "/rpc_bench_echo?tag=one&seq=2" &&
                    peer.get["tag"].to_string_view() == "one" && peer.get["seq"].to_string_view() == "2" &&
                    peer.post["rid"].to_string_view() == "101" && peer.post["type"].to_string_view() == octets &&
                    peer.content_length == body.size() && peer.rawcontent == body,
                "split request lost target, fields or body"); });
    splits<http::rpc_parse>(next, request("103", binary("103")), [](const http::rpc_parse &parser)
                            { require(parser.peer->post["rid"].to_string_view() == "102" && parser.peer->content_length == 0 &&
                                          parser.peer->rawcontent.empty(),
                                      "empty request consumed the following frame"); });

    const auto fields = field("type", octets) + field("x-rid", "101") + '\n';
    const auto empty  = "rpc 200 \n" + field("size", u16(0)) + field("type", octets) + '\n';
    const auto fixed  = "rpc 200 OK\n" + field("size", u16(body.size())) + fields + body;
    const auto chunks = "rpc 200 OK\n" + field("chunk", "plan") + fields + u16(257) + body.substr(0, 257) +
                        u16(body.size() - 257) + body.substr(257) + u16(0);
    for (bool chunked : {false, true})
        splits<Client>(chunked ? chunks : fixed, empty, [&](const Client &parser)
                       {
            response(parser, body, chunked);
            require(parser.page.status_msg == "OK" && parser.page.header.size() == 1 &&
                        header(parser, "x-rid") == "101", "split response lost status or fields"); });
    splits<Client>(empty, fixed, [](const Client &parser)
                   {
        response(parser, {});
        require(parser.page.status_msg.empty() && parser.page.header.empty(), "empty response consumed next frame"); });
}

template <class Inspect>
auto inspect_socket(const Client &client, Inspect inspect)
{
    std::lock_guard lock(http::get_client_context_obj().timeout_mutex);
    require(client.sslsock || client.sock, "no TCP socket after successful RPC operation");
    return inspect(client.sslsock ? client.sslsock->next_layer() : *client.sock);
}

bool socket_open(const asio::ip::tcp::socket::native_handle_type &handle)
{
    // Serialize the OS query with closesocket, without touching the client's Asio objects.
    std::lock_guard lock(http::get_client_context_obj().timeout_mutex);
    int type = 0;
#ifdef _WIN32
    int size = sizeof(type);
#else
    socklen_t size = sizeof(type);
#endif
    if (::getsockopt(handle, SOL_SOCKET, SO_TYPE, reinterpret_cast<char *>(&type), &size) == 0)
    {
        require(type == SOCK_STREAM, "expected a TCP socket");
        return true;
    }
#ifdef _WIN32
    const auto error = ::WSAGetLastError();
    if (error == WSAENOTSOCK)
        return false;
#else
    const auto error = errno;
    if (error == EBADF)
        return false;
#endif
    throw std::system_error(error, std::system_category(), "getsockopt(SO_TYPE)");
}

asio::awaitable<void> check_calls(std::string_view url)
{
    auto client = std::make_shared<Client>();
    client->set_url(url);
    client->timeout(1);
    unsigned port = 0;
    for (unsigned i = 0; i < 6; ++i)
    {
        const auto rid  = std::to_string(201 + i);
        const auto body = i % 3 == 1 ? std::string{} : binary(rid, i % 3 == 2 ? 65537 : 0);
        prepare(*client, rid, body);
        if (i < 3)
            client->send();
        else
            co_await client->async_send();
        const unsigned observed = echo(*client, rid, body);
        if (!port)
            port = observed;
        require(port == observed, "serial calls did not reuse the connection");
    }

    const std::string origin(url.substr(0, url.size() - route.size()));
    client->set_url(origin + "/test_rpc_binary");
    prepare(*client, "207", binary("207"));
    client->send();
    response(*client, std::string_view("\0\1\2\3\4\5\xff", 7));
    require(client->page.header.size() == 1 && header(*client, "x-trace-id") == "bin-001", "missing trace header");
    client->set_url(origin + "/test_rpc_binary_echo");
    const auto body = binary("208");
    prepare(*client, "208", body);
    co_await client->async_send();
    response(*client, body);
    require(client->page.header.empty(), "trace header leaked to the next route");
    client->set_url(url);
    prepare(*client, "209", {});
    client->send();
    require(echo(*client, "209", {}) == port, "path change replaced the connection");

    const auto handle = inspect_socket(*client, [](auto &socket)
                                       { return socket.native_handle(); });
    require(socket_open(handle), "RPC socket already closed before idle timeout");
    // Allow for the one-second timeout, whole-second rounding and two four-second scans.
    const auto idle_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
    asio::steady_timer poll(co_await asio::this_coro::executor);
    do
    {
        require(std::chrono::steady_clock::now() < idle_deadline, "idle RPC socket handle still open");
        poll.expires_after(std::chrono::milliseconds(100));
        co_await poll.async_wait(asio::use_awaitable);
    } while (socket_open(handle));

    const auto resumed = binary("210");
    prepare(*client, "210", resumed);
    co_await client->async_send();
    const auto resumed_port = echo(*client, "210", resumed);
    const auto reused       = binary("211");
    prepare(*client, "211", reused);
    client->send();
    require(echo(*client, "211", reused) == resumed_port, "new connection not reused after idle timeout");

    std::weak_ptr<Client> lifetime = client;
    client.reset();
    // A concurrent scan may still own the client briefly after locking its weak_ptr.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!lifetime.expired() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    require(lifetime.expired(), "completed client still retained");

    client = std::make_shared<Client>();
    require(co_await client->async_connect(url, 5), "explicit async RPC connect failed");
    port             = inspect_socket(*client, [](auto &socket)
                                      { return socket.local_endpoint().port(); });
    const auto first = binary("212");
    prepare(*client, "212", first);
    co_await client->async_send();
    require(echo(*client, "212", first) == port, "async_send replaced the explicit connection");
    prepare(*client, "213", {});
    client->send();
    require(echo(*client, "213", {}) == port, "send replaced the async connection");
}

void check_server(std::string_view url)
{
    auto socket = std::make_shared<Client>();
    require(socket->connect(url, 5), "explicit RPC connect failed");
    const auto first = binary("301");
    prepare(*socket, "301", first);
    socket->send();
    const auto port = echo(*socket, "301", first);

    std::array<unsigned char, 2048> buffer;
    std::span<const unsigned char> left;
    auto receive = [&](std::string_view rid, std::string_view body)
    {
        Client reply;
        bool begin = true;
        while (!reply.isfinish)
        {
            if (left.empty())
            {
                const auto n = socket->read(buffer.data(), static_cast<unsigned>(buffer.size()));
                require(n != 0, "connection closed during multi-frame response");
                left = std::span(buffer.data(), n);
            }
            feed(reply, begin, left.data(), left.size());
            require(!reply.iserror && reply.offsetnum > 0 && reply.offsetnum <= left.size(), "bad frame boundary");
            left  = left.subspan(reply.offsetnum);
            begin = false;
        }
        if (rid.empty())
            require(reply.page.status_code == 400 && reply.page.header.empty() && reply.page.content.empty(),
                    "request without rid inherited data from its predecessor");
        else
            require(echo(reply, rid, body) == port, "unexpected connection change");
    };
    const auto second = binary("302");
    const auto batch  = request("302", second) + request("303", {}) + request({}, {});
    require(socket->write(batch) == batch.size(), "multi-frame write failed");
    receive("302", second);
    receive("303", {});
    receive({}, {});
    for (unsigned split = 1; split <= 3; ++split)
    {
        const auto rid  = std::to_string(303 + split);
        const auto body = binary(rid);
        const auto wire = request(rid, body);
        const std::string_view frame(wire);
        require(socket->write(frame.substr(0, split)) == split, "prefix write failed");
        // Separate TCP writes (and TLS records); never assert TCP packetization or elapsed time.
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        require(socket->write(frame.substr(split)) == frame.size() - split, "suffix write failed");
        receive(rid, body);
    }
}

asio::awaitable<void> check_fault(std::string_view url, std::string_view kind)
{
    constexpr std::array<std::string_view, 7> kinds{"delay", "timeout", "drop", "disconnect", "extra", "ambiguous", "timeout-sync"};
    const auto found = std::find(kinds.begin(), kinds.end(), kind);
    require(found != kinds.end(), "unknown proxy fault");
    const auto base    = 400 + 10 * (found - kinds.begin());
    const bool timeout = kind == "timeout" || kind == "timeout-sync";
    auto client        = std::make_shared<Client>();
    client->set_url(url);
    if (timeout || kind == "delay")
        client->timeout(1);
    auto rid  = std::to_string(base + 1);
    auto body = binary(rid);
    prepare(*client, rid, body);
    client->send();
    const auto port = echo(*client, rid, body);

    rid  = std::to_string(base + 2);
    body = binary(rid);
    prepare(*client, rid, body);
    if (kind == "disconnect" || kind == "extra" || kind == "timeout-sync")
        client->send();
    else
        co_await client->async_send();
    if (kind == "delay" || (kind == "extra" && !client->iserror))
        require(echo(*client, rid, body) == port, "fault applied to the wrong connection");
    else
        require(client->iserror, "incomplete or unframed response accepted");
    if (timeout)
        require(!client->isfinish && client->ec == asio::error::timed_out, "RPC read did not end with a timeout");

    rid  = std::to_string(base + 3);
    body = binary(rid);
    prepare(*client, rid, body);
    client->send();
    if (client->iserror && kind != "delay")
    {
        // A terminal client may refuse a new operation. Never retry its request ID.
        client = std::make_shared<Client>();
        client->set_url(url);
        rid  = std::to_string(base + 4);
        body = binary(rid);
        prepare(*client, rid, body);
        client->send();
    }
    require((echo(*client, rid, body) == port) == (kind == "delay"), "incorrect reuse after proxy fault");
}
}// namespace

int main(int argc, char **argv)
{
    try
    {
        require(argc == 2 || (argc == 4 && std::string_view(argv[2]) == "fault"), "rpc_checks URL [fault KIND]");
        const std::string_view url(argv[1]);
        require(url.ends_with(route), "expected /rpc_bench_echo URL");
        auto io = std::make_shared<asio::io_context>();
        http::get_client_context_obj(io);
        if (argc == 2)
            check_parsers();
        auto result = asio::co_spawn(*io, argc == 2 ? check_calls(url) : check_fault(url, argv[3]), asio::use_future);
        io->run();
        result.get();
        if (argc == 2)
            check_server(url);
        std::cout << "RPC checks passed: " << (argc == 2 ? argv[1] : argv[3]) << '\n';
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "RPC checks failed: " << error.what() << '\n';
        return 1;
    }
}
