/**
 *  @copyright copyright 2026, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file http rpc client.cpp
 *  @date 2026-05-10
 *
 *  http rpc client file
 *
 *
 */
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include "http_rpcclient.h"
#include "client_context.h"

namespace http
{
namespace
{
using tcp = asio::ip::tcp;

// 去掉 header name / value 里的 CR / LF —— 防止出站 RPC 请求头被注入。
std::string strip_crlf(std::string s)
{
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c)
                           { return c == '\r' || c == '\n'; }),
            s.end());
    return s;
}

// connect 也检查字段宽度，但不编码请求，更不拷贝正文。
void encode_request(const rpc_client &client, std::string *header)
{
    const std::string_view type = client.content_type.empty() ? std::string_view("text/html") : std::string_view(client.content_type);
    const auto size             = client.content.size();
    if (client.host.size() > 0xffff || type.size() > 0xffff)
        throw std::length_error("RPC HOST or type exceeds 16-bit length");
    if (size > 0xffffffffffULL)
        throw std::length_error("RPC body exceeds 40-bit length");

    const unsigned int width = size <= 0xffff ? 2 : size <= 0xffffffff ? 4 :
                                                                         5;
    // 请求行和空行共 6 字节，HOST、size、type 各有 4 字节键和 4 字节分隔/长度。
    std::size_t bytes = 6 + 3 * 8 + client.url.size() + client.host.size() + width + type.size();
    for (const auto &param : client.parameter)
    {
        if (param.value.size() > 0xffff)
            throw std::length_error("RPC parameter exceeds 16-bit length");
        bytes += param.name.size() + 4 + param.value.size();
    }
    if (!header)
        return;

    header->clear();
    header->reserve(bytes);
    auto integer = [header](unsigned long long value, unsigned int n)
    {
        while (n > 0)
            header->push_back(static_cast<char>(value >> (8 * --n)));
    };
    auto field = [&](std::string_view name, std::string_view value)
    {
        header->append(name).push_back(' ');
        integer(value.size(), 2);
        header->append(value).push_back('\n');
    };

    header->append("rpc ").append(client.url).push_back('\n');
    field("HOST", client.host);
    header->append("size ");
    integer(width, 2);
    integer(size, width);
    header->push_back('\n');
    field("type", type);
    for (const auto &param : client.parameter)
        field(param.name, param.value);
    header->push_back('\n');
}

void close_sockets(rpc_client &client)
{
    asio::error_code ignored;
    if (client.sslsock)
        client.sslsock->next_layer().close(ignored);
    if (client.sock)
        client.sock->close(ignored);
}

struct io_guard
{
    std::atomic_flag &lock;
    bool held;
    io_guard(rpc_client &client, std::atomic_flag &flag) : lock(flag), held(!flag.test_and_set())
    {
        if (!held)
        {
            client.error_msg = "RPC stream is already in use";
            client.iserror   = true;
            client.isfinish  = false;
        }
    }
    ~io_guard()
    {
        if (held)
            lock.clear();
    }
};
}// namespace

rpc_client::rpc_client() : uprawfile(nullptr, std::fclose), strand_(asio::make_strand(*(get_client_context_obj().ioc))) {}

rpc_client::~rpc_client()
{
    std::free(data);
}

void rpc_client::reset()
{
    parameter.clear();
    content_type.clear();
    content.clear();
    reset_response();
}

void rpc_client::set_header(std::string_view name, std::string_view value)
{
    parameter.push_back({strip_crlf(std::string(name)), strip_crlf(std::string(value))});
}

void rpc_client::set_host(std::string_view name)
{
    host = name;
}

void rpc_client::set_url(std::string_view name)
{
    const bool tls = name.starts_with("https://");
    if (!tls && !name.starts_with("http://"))
    {
        url = name;
        return;
    }

    isssl = tls;
    port  = 0;
    name.remove_prefix(tls ? 8 : 7);
    const auto slash     = name.find('/');
    const auto authority = name.substr(0, slash);
    const auto colon     = authority.find(':');
    host                 = authority.substr(0, colon);
    if (colon != std::string_view::npos)
    {
        const auto text   = authority.substr(colon + 1);
        const auto end    = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, port);
        if (parsed.ec != std::errc{} || parsed.ptr != end || port > 65535)
            host.clear();
    }
    url = slash == std::string_view::npos ? std::string_view("/") : name.substr(slash);
}

// client_context 持 timeout_mutex 调用。第一拍发布过期标记，第二拍才回收连接。
bool expire_rpc(rpc_client &client, unsigned int now)
{
    if (!client.timed_out_.load())
    {
        const auto deadline = client.get_timeout();
        if (deadline && deadline < now)
            client.timed_out_.store(true);
        return false;
    }
    if (client.timeout_socket_)
    {
        // 两端空闲后才可直接 close。后来进入的 prepare / begin_raw 会先看到过期，
        // 与显式关闭一样，触碰套接字前必须经 stop_timeout 等待同一把锁。
        if (!client.socket_read_lock.test() && !client.socket_write_lock_.test())
        {
            close_sockets(client);
            return true;
        }

        // 在途操作只用原生句柄唤醒，保留登记给操作方清理或下一拍空闲回收。
        const auto &handle = *client.timeout_socket_;
        ::shutdown(handle, asio::socket_base::shutdown_both);
#ifdef _WIN32
        // shutdown 禁止新的读写，另行取消已提交的重叠 I/O。
        ::CancelIoEx(reinterpret_cast<HANDLE>(static_cast<SOCKET>(handle)), nullptr);
#endif
    }
    return false;
}

void rpc_client::arm_timeout()
{
    if (!exptime)
        return;
    if (timeout_registered_)
    {
        // 新事务续期和上一拍的过期判定互斥；已经标记的流不能再发出请求。
        std::lock_guard lock(get_client_context_obj().timeout_mutex);
        if (timed_out_.load())
            throw std::runtime_error("RPC timeout");
        reset_timeout();
        return;
    }

    reset_timeout();
    if (sslsock)
        timeout_socket_ = sslsock->next_layer().native_handle();
    else if (sock)
        timeout_socket_ = sock->native_handle();
    auto &context = get_client_context_obj();
    context.add_timeout_list(context.rpc_timeout_lists, shared_from_this());
    timeout_registered_ = true;
}

void rpc_client::stop_timeout()
{
    if (timeout_registered_)
    {
        auto &context = get_client_context_obj();
        context.remove_timeout_list(context.rpc_timeout_lists, shared_from_this());
        timeout_registered_ = false;
    }
    timeout_socket_.reset();
    timeout_end.store(0);
    iswait_exit = timed_out_.exchange(false);
}

void rpc_client::close_connect()
{
    stop_timeout();
    close_sockets(*this);
    sslsock.reset();
    sock.reset();
    ssl_context.reset();
    isclose = true;
    mode_   = stream_mode::idle;
}

void rpc_client::fail()
{
    close_connect();
    uprawfile.reset();
    isfinish = false;
    iserror  = true;
    if (iswait_exit)
    {
        ec        = asio::error::timed_out;
        error_msg = "RPC timeout";
    }
    else if (error_msg.empty())
        error_msg = "Incomplete RPC response";
}

bool rpc_client::has_extra_data()
{
    if (!sslsock)
        return sock->available() > 0;

    auto *ssl = sslsock->native_handle();
    if (SSL_pending(ssl) > 0)
        return true;
    // 未处理的 TLS 记录也可能只是控制消息，不据此否定当前响应。
    // 但在已收帧的流上发下一条请求前，不能把这些记录认作新响应。
    return mode_ == stream_mode::replied &&
           (SSL_has_pending(ssl) || BIO_ctrl_pending(SSL_get_rbio(ssl)) || sslsock->next_layer().available());
}

rpc_client::buffers rpc_client::prepare(operation op, bool tls, std::string_view wire)
{
    const bool discard = iserror || iswait_exit || isclose || mode_ == stream_mode::raw || mode_ == stream_mode::framed;
    reset_response();
    ec.clear();
    isssl = tls;
    if (!port)
        port = tls ? 443 : 80;
    if (host.empty())
        throw std::invalid_argument("Invalid RPC host or port");
    if (op != operation::encoded)
        encode_request(*this, op == operation::send ? &request_header_ : nullptr);

    if (timeout_registered_ && !exptime)
        stop_timeout();
    if (sock || sslsock)
    {
        // 裸读写不提供 RPC 帧边界。只有显式建连或完整事务留下的同源流才可继续。
        if (discard || iswait_exit || timed_out_.load() || connected_host_ != host || connected_port_ != port ||
            (tls ? !sslsock || !sslsock->next_layer().is_open() : !sock || !sock->is_open()) || has_extra_data())
            close_connect();
    }
    isclose     = false;
    iswait_exit = false;
    mode_       = stream_mode::framed;
    if (exptime > 30)
        exptime = 30;
    if (op == operation::connect)
    {
        arm_timeout();
        return {};
    }
    if (op == operation::encoded)
        return {asio::buffer(wire), asio::const_buffer{}};
    return {asio::buffer(request_header_), asio::buffer(content)};
}

tcp::socket &rpc_client::create_socket()
{
    if (!isssl)
    {
        sock = std::make_shared<tcp::socket>(strand_);
        return *sock;
    }
    ssl_context = std::make_shared<asio::ssl::context>(asio::ssl::context::sslv23);
    sslsock     = std::make_shared<asio::ssl::stream<tcp::socket>>(strand_, *ssl_context);
    ssl_context->set_default_verify_paths();
    SSL_set_tlsext_host_name(sslsock->native_handle(), host.c_str());
    return sslsock->next_layer();
}

void rpc_client::connected(tcp::socket &socket)
{
    connected_host_ = host;
    connected_port_ = port;
    if (timeout_registered_)
    {
        // 显式 connect 在解析前登记；Asio 尝试不同端点时可能更换句柄，成功后才能发布。
        std::lock_guard lock(get_client_context_obj().timeout_mutex);
        if (timed_out_.load())
            throw std::runtime_error("RPC connect timeout");
        timeout_socket_ = socket.native_handle();
    }
    if (isssl)
    {
        socket.set_option(tcp::no_delay(true));
        ssl_context->set_verify_mode(asio::ssl::verify_peer);
        ssl_context->set_verify_callback(asio::ssl::host_name_verification(host));
    }
}

// 整个请求独占读写两端。所有异常退出（包括协程帧被销毁）都放弃流，不重发请求。
struct rpc_client::transaction
{
    rpc_client &client;
    io_guard reader;
    io_guard writer;
    bool first    = true;
    bool complete = false;

    explicit transaction(rpc_client &peer) : client(peer), reader(peer, peer.socket_read_lock), writer(peer, peer.socket_write_lock_) {}
    bool held() const { return reader.held && writer.held; }
    ~transaction()
    {
        if (held() && !complete)
            client.fail();
    }

    void written(const buffers &request, std::size_t n)
    {
        if (!n || n != asio::buffer_size(request))
            throw std::runtime_error("Incomplete RPC write");
    }

    bool consume(const unsigned char *buffer, unsigned int n)
    {
        if (!n)
            throw std::runtime_error("Empty RPC read");
        if (first)
        {
            first = false;
            client.process(buffer, n);
        }
        else
            client.process_append(buffer, n);

        if (client.iserror || client.isclose || client.timed_out_.load())
            return false;
        if (client.offsetnum != n)
            throw std::runtime_error("Unexpected bytes after RPC response");
        return !client.isfinish;
    }

    bool finish(operation op)
    {
        if (client.iserror || client.isclose || client.timed_out_.load())
            return false;
        if (op != operation::connect)
        {
            if (!client.isfinish)
                return false;
            if (client.has_extra_data())
                throw std::runtime_error("Unexpected buffered RPC response");
        }
        client.mode_ = op == operation::connect ? stream_mode::idle : stream_mode::replied;
        complete     = true;
        return true;
    }
};

bool rpc_client::exchange(operation op, bool tls, std::string_view wire)
{
    transaction call(*this);
    if (!call.held())
        return false;
    try
    {
        const auto request = prepare(op, tls, wire);
        if (!sock && !sslsock)
        {
            auto &socket = create_socket();
            tcp::resolver resolver(strand_);
            asio::connect(socket, resolver.resolve(host, std::to_string(port)));
            connected(socket);
            if (tls)
                sslsock->handshake(asio::ssl::stream_base::client);
        }
        if (op != operation::connect)
        {
            arm_timeout();
            call.written(request, tls ? asio::write(*sslsock, request) : asio::write(*sock, request));

            unsigned char input[2048];
            unsigned int n;
            do
            {
                if (exptime)
                    reset_timeout();
                auto block = asio::buffer(input);
                n          = static_cast<unsigned int>(tls ? sslsock->read_some(block) : sock->read_some(block));
            } while (call.consume(input, n));
        }
        return call.finish(op);
    }
    catch (const asio::system_error &e)
    {
        ec        = e.code();
        error_msg = e.what();
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    return false;
}

asio::awaitable<bool> rpc_client::async_exchange(operation op, bool tls, std::string_view wire)
{
    auto self = weak_from_this().lock();
    transaction call(*this);
    if (!call.held())
        co_return false;
    try
    {
        const auto request = prepare(op, tls, wire);
        const bool fresh   = !sock && !sslsock;
        if (fresh)
            create_socket();
        // close_connect 可取消在途操作；Asio（尤其 TLS）在取消完成前仍引用流。
        auto plain  = sock;
        auto secure = sslsock;
        if (fresh)
        {
            auto &socket = tls ? secure->next_layer() : *plain;
            tcp::resolver resolver(strand_);
            auto endpoints = co_await resolver.async_resolve(host, std::to_string(port), asio::use_awaitable);
            if (isclose)
                co_return false;
            co_await asio::async_connect(socket, endpoints, asio::use_awaitable);
            if (isclose)
                co_return false;
            connected(socket);
            if (tls)
                co_await secure->async_handshake(asio::ssl::stream_base::client, asio::use_awaitable);
        }
        if (op != operation::connect && !isclose)
        {
            arm_timeout();
            std::size_t n;
            if (tls)
                n = co_await asio::async_write(*secure, request, asio::use_awaitable);
            else
                n = co_await asio::async_write(*plain, request, asio::use_awaitable);
            if (isclose)
                co_return false;
            call.written(request, n);

            unsigned char input[2048];
            do
            {
                if (exptime)
                    reset_timeout();
                auto block = asio::buffer(input);
                if (tls)
                    n = co_await secure->async_read_some(block, asio::use_awaitable);
                else
                    n = co_await plain->async_read_some(block, asio::use_awaitable);
            } while (call.consume(input, static_cast<unsigned int>(n)));
        }
        co_return call.finish(op);
    }
    catch (const asio::system_error &e)
    {
        ec        = e.code();
        error_msg = e.what();
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    co_return false;
}

void rpc_client::send()
{
    exchange(operation::send, isssl);
}

asio::awaitable<void> rpc_client::async_send()
{
    co_await async_exchange(operation::send, isssl);
}

void rpc_client::send_data(std::string_view send_content)
{
    exchange(operation::encoded, false, send_content);
}

void rpc_client::ssl_send_data(std::string_view send_content)
{
    exchange(operation::encoded, true, send_content);
}

asio::awaitable<void> rpc_client::async_send_data(std::string_view send_content)
{
    co_await async_exchange(operation::encoded, false, send_content);
}

asio::awaitable<void> rpc_client::async_ssl_send_data(std::string_view send_content)
{
    co_await async_exchange(operation::encoded, true, send_content);
}

bool rpc_client::connect(std::string_view rpcurl, unsigned int time_out_num)
{
    set_url(rpcurl);
    timeout(time_out_num);
    return connect();
}

bool rpc_client::connect()
{
    return exchange(operation::connect, isssl);
}

asio::awaitable<bool> rpc_client::async_connect(std::string_view rpcurl, unsigned int time_out_num)
{
    set_url(rpcurl);
    timeout(time_out_num);
    co_return co_await async_connect();
}

asio::awaitable<bool> rpc_client::async_connect()
{
    return async_exchange(operation::connect, isssl);
}

bool rpc_client::init_http_sock()
{
    return exchange(operation::connect, false);
}

bool rpc_client::init_https_sock()
{
    return exchange(operation::connect, true);
}

asio::awaitable<bool> rpc_client::async_init_http_sock()
{
    return async_exchange(operation::connect, false);
}

asio::awaitable<bool> rpc_client::async_init_https_sock()
{
    return async_exchange(operation::connect, true);
}

bool rpc_client::begin_raw()
{
    if (iserror || isclose)
        return false;
    if (mode_ == stream_mode::framed || (isssl ? !sslsock : !sock))
    {
        error_msg = "RPC stream is not available for raw I/O";
        iserror   = true;
        return false;
    }
    mode_ = stream_mode::raw;
    if (timeout_registered_ && !exptime)
        stop_timeout();
    if (iswait_exit || timed_out_.load())
    {
        fail();
        return false;
    }
    if (timeout_registered_)
        reset_timeout();
    else if (exptime)
    {
        try
        {
            arm_timeout();
        }
        catch (const std::exception &e)
        {
            error_msg = e.what();
            fail();
            return false;
        }
    }
    return true;
}

void rpc_client::run_loop()
{
    auto self = shared_from_this();
    io_guard reader(*this, socket_read_lock);
    if (!reader.held)
        return;
    if (!data)
    {
        data = static_cast<unsigned char *>(std::malloc(512));
        if (!data)
        {
            error_msg = "read buffer alloc failed";
            fail();
            return;
        }
    }

    try
    {
        while (begin_raw())
        {
            auto block   = asio::buffer(data, 512);
            const auto n = static_cast<unsigned int>(isssl ? sslsock->read_some(block) : sock->read_some(block));
            if (!n || timed_out_.load())
            {
                fail();
                return;
            }
            if (run_loop_fun)
                run_loop_fun(self, n);
            else if (async_run_loop_fun)
                asio::co_spawn(strand_, [self, n]
                               { return self->async_run_loop_fun(self, n); },
                               asio::detached);
            else
                return;
        }
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
        fail();
    }
}

asio::awaitable<void> rpc_client::async_run_loop()
{
    auto self = shared_from_this();
    io_guard reader(*this, socket_read_lock);
    if (!reader.held)
        co_return;
    if (!data)
    {
        data = static_cast<unsigned char *>(std::malloc(512));
        if (!data)
        {
            error_msg = "read buffer alloc failed";
            fail();
            co_return;
        }
    }

    try
    {
        auto plain  = sock;
        auto secure = sslsock;
        while (begin_raw())
        {
            auto block = asio::buffer(data, 512);
            unsigned int n;
            if (isssl)
                n = static_cast<unsigned int>(co_await secure->async_read_some(block, asio::use_awaitable));
            else
                n = static_cast<unsigned int>(co_await plain->async_read_some(block, asio::use_awaitable));
            if (!n || isclose || timed_out_.load())
            {
                fail();
                co_return;
            }
            if (run_loop_fun)
                run_loop_fun(self, n);
            else if (async_run_loop_fun)
                co_await async_run_loop_fun(self, n);
            else
                co_return;
        }
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
        fail();
    }
}

unsigned int rpc_client::read(unsigned char *buffer_data, unsigned int buffersize)
{
    io_guard reader(*this, socket_read_lock);
    if (!reader.held || !begin_raw())
        return 0;
    try
    {
        auto block   = asio::buffer(buffer_data, buffersize);
        const auto n = isssl ? sslsock->read_some(block) : sock->read_some(block);
        if (!timed_out_.load() && (n || !buffersize))
            return static_cast<unsigned int>(n);
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    fail();
    return 0;
}

unsigned int rpc_client::read(std::string &buffer_data)
{
    const auto size = (std::min<std::size_t>)(buffer_data.size(), (std::numeric_limits<unsigned int>::max)());
    return read(reinterpret_cast<unsigned char *>(buffer_data.data()), static_cast<unsigned int>(size));
}

asio::awaitable<unsigned int> rpc_client::async_read(unsigned char *buffer_data, unsigned int buffersize)
{
    auto self = weak_from_this().lock();
    io_guard reader(*this, socket_read_lock);
    if (!reader.held || !begin_raw())
        co_return 0;
    try
    {
        auto block  = asio::buffer(buffer_data, buffersize);
        auto plain  = sock;
        auto secure = sslsock;
        std::size_t n;
        if (isssl)
            n = co_await secure->async_read_some(block, asio::use_awaitable);
        else
            n = co_await plain->async_read_some(block, asio::use_awaitable);
        if (!isclose && !timed_out_.load() && (n || !buffersize))
            co_return static_cast<unsigned int>(n);
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    fail();
    co_return 0;
}

asio::awaitable<unsigned int> rpc_client::async_read(std::string &buffer_data)
{
    const auto size = (std::min<std::size_t>)(buffer_data.size(), (std::numeric_limits<unsigned int>::max)());
    return async_read(reinterpret_cast<unsigned char *>(buffer_data.data()), static_cast<unsigned int>(size));
}

unsigned int rpc_client::write(unsigned char *data_out, unsigned int buffersize)
{
    return write(std::string_view(reinterpret_cast<char *>(data_out), buffersize));
}

unsigned int rpc_client::write(std::string_view value)
{
    io_guard writer(*this, socket_write_lock_);
    if (!writer.held || !begin_raw())
        return 0;
    try
    {
        const auto n = isssl ? asio::write(*sslsock, asio::buffer(value)) : asio::write(*sock, asio::buffer(value));
        if (!timed_out_.load() && n == value.size())
            return static_cast<unsigned int>(n);
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    fail();
    return 0;
}

asio::awaitable<unsigned int> rpc_client::async_write(unsigned char *data_out, unsigned int buffersize)
{
    return async_write(std::string_view(reinterpret_cast<char *>(data_out), buffersize));
}

asio::awaitable<unsigned int> rpc_client::async_write(std::string_view value)
{
    auto self = weak_from_this().lock();
    io_guard writer(*this, socket_write_lock_);
    if (!writer.held || !begin_raw())
        co_return 0;
    try
    {
        auto plain  = sock;
        auto secure = sslsock;
        std::size_t n;
        if (isssl)
            n = co_await asio::async_write(*secure, asio::buffer(value), asio::use_awaitable);
        else
            n = co_await asio::async_write(*plain, asio::buffer(value), asio::use_awaitable);
        if (!isclose && !timed_out_.load() && n == value.size())
            co_return static_cast<unsigned int>(n);
    }
    catch (const std::exception &e)
    {
        error_msg = e.what();
    }
    fail();
    co_return 0;
}

}// namespace http