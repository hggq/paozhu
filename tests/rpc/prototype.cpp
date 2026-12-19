#include "prototype.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <ratio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <asio.hpp>
#include <asio/ssl.hpp>
#include <openssl/ssl.h>
#include "client_context.h"
#include "http_rpcclient.h"

namespace rpcbench
{
namespace
{
using Clock = std::chrono::steady_clock;
using Tcp   = asio::ip::tcp;

double elapsed_us(Clock::time_point start)
{
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}
}// namespace

void exchange(http::rpc_client &client, bool gather, Stages &out)
{
    try
    {
        const bool fresh = client.isssl ? !client.sslsock : !client.sock;
        if (client.iserror || client.iswait_exit || (!fresh && !client.isfinish))
        {
            throw std::runtime_error("RPC connection is not reusable");
        }
        if (!fresh)
        {
            client.page             = {};
            client.isbody           = false;
            client.isfinish         = false;
            client.cur_process_type = 0;
            client.val_size         = 0;
            client.kv_num           = 0;
            client.kv_bytes         = 0;
            client.chunk_head_high  = false;
            client.chunk_head_byte  = 0;
            client.read_key.clear();
            client.read_value.clear();
            client.error_msg.clear();
        }
        // The original parser sets content_size on a size field, including an explicit zero.
        client.content_size = -1;

        auto start = Clock::now();
        std::string request;
        auto integer = [&](std::uint64_t value, unsigned width)
        {
            while (width > 0)
            {
                --width;
                request.push_back(static_cast<char>(value >> (8 * width)));
            }
        };
        auto field = [&](std::string_view name, std::string_view value)
        {
            if (value.size() > 0xffff)
            {
                throw std::length_error("RPC field exceeds 16-bit length");
            }
            request.append(name);
            request.push_back(' ');
            integer(value.size(), 2);
            request.append(value);
            request.push_back('\n');
        };
        request.append("rpc ");
        request.append(client.url);
        request.push_back('\n');
        field("HOST", client.host);
        const auto size = client.content.size();
        if (size > 0xffffffffffULL)
        {
            throw std::length_error("RPC body exceeds 40-bit length");
        }
        const unsigned width = size <= 0xffff ? 2 : size <= 0xffffffff ? 4 :
                                                                         5;
        request.append("size ");
        integer(width, 2);
        integer(size, width);
        request.push_back('\n');
        field("type", client.content_type.empty() ? std::string_view("text/html") : std::string_view(client.content_type));
        for (const auto &param : client.parameter)
        {
            field(param.name, param.value);
        }
        request.push_back('\n');
        const auto header_size = request.size();
        out.encode_us          = elapsed_us(start);
        if (!gather && size != 0)
        {
            start = Clock::now();
            request.append(client.content);
            out.copy_us    = elapsed_us(start);
            out.copy_bytes = request.size() - header_size;
        }

        if (fresh)
        {
            if (client.port == 0)
            {
                client.port = client.isssl ? 443 : 80;
            }
            if (client.isssl)
            {
                start              = Clock::now();
                client.ssl_context = std::make_shared<asio::ssl::context>(asio::ssl::context::sslv23);
                client.sslsock     = std::make_shared<asio::ssl::stream<Tcp::socket>>(client.strand_, *client.ssl_context);
                client.ssl_context->set_default_verify_paths();
                out.tls_init_us = elapsed_us(start);
            }
            else
            {
                client.sock = std::make_shared<Tcp::socket>(client.strand_);
            }
            Tcp::resolver resolver(client.strand_);
            const auto service = std::to_string(client.port);
            start              = Clock::now();
            auto endpoints     = resolver.resolve(client.host, service);
            out.dns_us         = elapsed_us(start);
            if (client.isssl)
            {
                start = Clock::now();
                if (SSL_set_tlsext_host_name(client.sslsock->native_handle(), client.host.c_str()) != 1)
                {
                    throw std::runtime_error("RPC TLS SNI setup failed");
                }
                out.tls_init_us += elapsed_us(start);
            }
            auto &socket = client.isssl ? client.sslsock->next_layer() : *client.sock;
            start        = Clock::now();
            asio::connect(socket, endpoints);
            out.tcp_us = elapsed_us(start);
            if (client.isssl)
            {
                socket.set_option(Tcp::no_delay(true));
                start = Clock::now();
                client.ssl_context->set_verify_mode(asio::ssl::verify_peer);
                client.ssl_context->set_verify_callback(asio::ssl::host_name_verification(client.host));
                out.tls_init_us += elapsed_us(start);
                start = Clock::now();
                client.sslsock->handshake(asio::ssl::stream_base::client);
                out.tls_us = elapsed_us(start);
            }
            if (client.timeout() > 0)
            {
                if (client.timeout() > 30)
                {
                    client.timeout(30);
                }
                client.reset_timeout();
                auto &context = http::get_client_context_obj();
                context.add_timeout_list(context.rpc_timeout_lists, client.shared_from_this());
            }
        }

        auto transfer = [&](auto &stream)
        {
            start              = Clock::now();
            const auto written = gather ? asio::write(stream, std::array<asio::const_buffer, 2>{asio::buffer(request), asio::buffer(client.content)}) : asio::write(stream, asio::buffer(request));
            out.write_us       = elapsed_us(start);
            if (written != header_size + size)
            {
                throw std::runtime_error("Incomplete RPC write");
            }

            unsigned char buffer[2048];
            bool first = true;
            do
            {
                if (client.timeout() > 0)
                {
                    client.reset_timeout();
                }
                start        = Clock::now();
                const auto n = static_cast<unsigned>(stream.read_some(asio::buffer(buffer)));
                out.read_us += elapsed_us(start);
                if (n == 0)
                {
                    throw std::runtime_error("Incomplete RPC response");
                }
                start            = Clock::now();
                client.offsetnum = 0;
                if (first)
                {
                    client.process(buffer, n);
                    first = false;
                }
                else
                {
                    client.process_append(buffer, n);
                }
                out.parse_us += elapsed_us(start);
                if (client.iserror)
                {
                    throw std::runtime_error(client.error_msg.empty() ? "Invalid RPC response" : client.error_msg);
                }
                if (client.isfinish && client.offsetnum != n)
                {
                    throw std::runtime_error("Trailing data after RPC response");
                }
            } while (!client.isfinish);
        };
        if (client.isssl)
        {
            transfer(*client.sslsock);
        }
        else
        {
            transfer(*client.sock);
        }
        if (client.page.ischunked == (client.content_size >= 0))
        {
            throw std::runtime_error("Ambiguous RPC response length");
        }
        start            = Clock::now();
        const bool extra = client.isssl ? SSL_pending(client.sslsock->native_handle()) > 0 : client.sock->available() > 0;
        out.read_us += elapsed_us(start);
        if (extra)
        {
            throw std::runtime_error("Unexpected buffered data after RPC response");
        }
    }
    catch (const std::exception &error)
    {
        client.iserror  = true;
        client.isfinish = false;
        client.close_connect();
        client.error_msg = error.what();
        throw;
    }
}
}// namespace rpcbench
