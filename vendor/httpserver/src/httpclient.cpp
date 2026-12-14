/**
 *  @copyright copyright 2022, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file httpclient.cpp
 *  @date 2022-05-15
 *
 *  http client supper http(s) file
 *
 *
 */
#include <algorithm>
#include <filesystem>
#include <sstream>
#include <ctime>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <random>
#include <sys/stat.h>
#include <cstdlib>
#include "http_socket.h"
#include "request.h"
#include "httpclient.h"
#include "http2_pool.h"
#include "http2_wire.h"
#include "urlcode.h"
#include "md5.h"
#include "zlib.h"
#include "http_mime.h"
#include "datetime.h"
#include "gzip.h"
#include "client_context.h"
#include "terminal_color.h"
#include "func.h"
#include "cost_define.h"
#include "atomic_guard.h"

namespace http
{
client::client() : strand_(asio::make_strand(*(get_client_context_obj().ioc))), rawfile(nullptr, std::fclose) {};
client::client(std::string_view url) : _url(url), strand_(asio::make_strand(*(get_client_context_obj().ioc))), rawfile(nullptr, std::fclose)
{
    requesttype = 0;
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
};
client::~client()
{
    if (isssl)
    {
        if (sslsock)
        {
            // sslsock->shutdown(ec);
            // if (sslsock->lowest_layer().is_open())
            // {
            //     sslsock->lowest_layer().close();
            // }
            if (sslsock->lowest_layer().is_open())
            {
                sslsock->lowest_layer().cancel(ec);
                sslsock->lowest_layer().close(ec);
            }
            sslsock.reset();
        }
    }
    else
    {
        if (sock && sock->is_open())
        {
            sock->close(ec);
            sock.reset();
        }
    }
}

void client::close_connect()
{
    std::lock_guard<std::mutex> lk(lock_close);
    if (isssl)
    {
        if (sslsock)
        {
            // sslsock->shutdown(ec);
            // if (sslsock->lowest_layer().is_open())
            // {
            //     sslsock->lowest_layer().close();
            // }
            if (sslsock->lowest_layer().is_open())
            {
                sslsock->lowest_layer().cancel(ec);
                sslsock->lowest_layer().close(ec);
            }
            sslsock.reset();
        }
    }
    else
    {
        if (sock && sock->is_open())
        {
            sock->close(ec);
            sock.reset();
        }
    }
}

client &client::requst_clear()
{
    senddata.clear();
    header.clear();
    postdata.clear();
    iserror = 0;
    return *this;
}
client &client::clear()
{
    senddata.clear();
    header.clear();
    postdata.clear();
    query_.clear();
    path.clear();
    host.clear();
    port.clear();
    iserror       = 0;
    headerfinish  = 0;
    timeout_count = 0;
    machnum       = 0;
    response_header.clear();
    page.code     = 0;
    page.length   = 0;
    page.issse    = false;
    page.istxt    = false;
    page.isjson   = false;
    page.chunked  = false;
    page.keeplive = false;
    page.encode   = 0x00;

    page.content.clear();
    page.codemessage.clear();
    page.cookie.clear();

    page.file.name.clear();
    page.file.filename.clear();
    page.file.tempfile.clear();
    page.file.type.clear();
    page.file.size  = 0;
    page.file.error = 0;
    page.padd       = 0;
    page.json.clear();
    sse_buffer.clear();
    close_connect();
    return *this;
}
client &client::get(std::string_view url, unsigned int time_out_num)
{
    requesttype = 0;
    exptime     = time_out_num;
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    return *this;
}

void client::query(std::string_view url)
{
    requesttype = 2;
    // senddata.clear();
    // header.clear();
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
}

client &client::get(std::string_view url)
{
    requesttype = 0;
    // senddata.clear();
    // header.clear();
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}
client &client::get(std::string_view url, http::obj_val param)
{
    requesttype = 0;
    // senddata.clear();
    // header.clear();
    parameter = std::move(param);
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}
client &client::post(std::string_view url)
{
    requesttype = 1;
    // senddata.clear();
    // header.clear();
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}
client &client::post(std::string_view url, http::obj_val param)
{
    requesttype = 1;
    // senddata.clear();
    parameter = std::move(param);
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}

client &client::get_json(std::string_view url)
{
    requesttype = 0;
    parsetojson = 1;
    // header.clear();
    // senddata.clear();
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}
client &client::get_json(std::string_view url, http::obj_val param)
{
    requesttype = 0;
    parsetojson = 1;
    // header.clear();
    // senddata.clear();
    parameter = std::move(param);
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}

client &client::post_json(std::string_view url)
{
    // header.clear();
    // senddata.clear();
    requesttype            = 1;
    parsetojson            = 1;
    header["Content-Type"] = "application/json";
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}
client &client::post_json(std::string_view url, http::obj_val param)
{
    // header.clear();
    // senddata.clear();
    requesttype            = 1;
    header["Content-Type"] = "application/json";

    parsetojson = 1;
    parameter   = std::move(param);
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}

client &client::del(std::string_view url)
{
    // 3 = DELETE；>0 这一族由 send() 决定要不要 buildcontent()，正文与 POST 同一条路。
    requesttype = 3;
    if (url.length() > 0)
    {
        _url = url;
        parse();
    }
    else if (_url.length() > 0)
    {
        parse();
    }
    return *this;
}

client &client::send()
{

    if (requesttype > 0)
    {
        buildcontent();
        buildheader();
    }
    else
    {
        buildheader();
    }

    if (scheme == "https")
    {
        send_ssl_data();
    }
    else
    {
        send_data();
    }

    return *this;
}

asio::awaitable<void> client::async_send()
{
    senddata.clear();
    if (requesttype > 0)
    {
        buildcontent();
    }
    buildheader();
    if (http2_only || (scheme == "https" && !http1_only && !sslsock))
    {
        co_await async_negotiate();
    }
    else if (scheme == "https")
    {
        co_await async_send_ssl_data();
    }
    else
    {
        co_await async_send_data();
    }

    co_return;
}

namespace
{
// Translate the final request, including changes made by onrequest.
h2::fields request_fields(std::string_view message, const std::string &scheme)
{
    const auto method_end = message.find(' ');
    const auto line_end = message.find("\r\n");
    const auto path_end = message.rfind(' ', line_end);
    if (line_end == message.npos || method_end == message.npos || method_end == 0 || path_end <= method_end + 1 ||
        message.substr(path_end, line_end - path_end) != " HTTP/1.1")
        throw asio::system_error(asio::error::invalid_argument);

    h2::fields out{{":method", std::string(message.substr(0, method_end))},
                   {":scheme", scheme}, {":authority", {}},
                   {":path", std::string(message.substr(method_end + 1, path_end - method_end - 1))}};
    message.remove_prefix(line_end + 2);
    std::vector<std::string> excluded;
    while (!message.starts_with("\r\n"))
    {
        auto end = message.find("\r\n");
        auto colon = message.find(':');
        if (end == message.npos || colon == 0 || colon >= end)
            throw asio::system_error(asio::error::invalid_argument);
        std::string name(message.substr(0, colon));
        auto value = message.substr(colon + 1, end - colon - 1);
        message.remove_prefix(end + 2);
        for (auto &c : name)
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
        if (name == "host")
            out[2].second = value;
        else if (name == "connection")
        {
            std::string token;
            for (auto c : value)
            {
                if (c == ',')
                {
                    if (!token.empty()) excluded.push_back(token);
                    token.clear();
                }
                else if (c != ' ' && c != '\t')
                    token.push_back(c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c);
            }
            if (!token.empty()) excluded.push_back(std::move(token));
        }
        else if (name != "keep-alive" && name != "proxy-connection" && name != "upgrade" &&
                 name != "transfer-encoding" && name != "http2-settings" &&
                 (name != "te" || str_casecmp(value, "trailers")))
            out.emplace_back(std::move(name), value);
    }
    if (out[2].second.empty() || message.size() != 2 || scheme.empty() ||
        !h2::valid_field("host", out[2].second) || !h2::valid_field("path", out[3].second) ||
        out[3].second.front() != '/' || out[3].second.find(' ') != message.npos ||
        out[0].second.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'*+-.^_`|~") != message.npos)
        throw asio::system_error(asio::error::invalid_argument);
    for (const auto &token : excluded)
        std::erase_if(out, [&](const auto &field) { return field.first.front() != ':' && field.first == token; });
    return out;
}

// Each part consists of its prebuilt bytes, an optional file, and (for
// multipart uploads) CRLF. Never read more file data than the stream can send.
struct upload_cursor
{
    const client &owner;
    std::list<upload_file>::const_iterator part = owner.senddata.begin();
    unsigned long long offset = 0;
    std::unique_ptr<std::FILE, int (*)(FILE *)> file{nullptr, std::fclose};

    std::string read(std::size_t limit)
    {
        std::string data;
        while (part != owner.senddata.end() && data.size() < limit)
        {
            const auto prefix = part->tempfile.size();
            const auto bytes = part->error == 1 || part->error == 2 ? part->size : 0;
            if (offset < prefix)
            {
                auto n = (std::min)(prefix - static_cast<std::size_t>(offset), limit - data.size());
                data.append(part->tempfile, static_cast<std::size_t>(offset), n);
                offset += n;
            }
            else if (offset < prefix + bytes)
            {
                if (!file) file.reset(std::fopen(part->filename.c_str(), "rb"));
                auto n = static_cast<std::size_t>((std::min<unsigned long long>)(prefix + bytes - offset, limit - data.size()));
                auto pos = data.size();
                data.resize(pos + n);
                if (!file || std::fread(data.data() + pos, 1, n, file.get()) != n)
                    throw asio::system_error(std::make_error_code(std::errc::io_error));
                offset += n;
                if (owner.upload_process) owner.upload_process(offset - prefix, bytes);
            }
            else if (part->error == 1 && offset < prefix + bytes + 2)
            {
                data.push_back(offset == prefix + bytes ? '\r' : '\n');
                ++offset;
            }
            else
            {
                file.reset();
                offset = 0;
                ++part;
            }
        }
        return data;
    }
};
}

asio::awaitable<void> client::async_negotiate()
{
    auto lifetime = weak_from_this().lock();
    ec.clear();
    error_msg.clear();
    iserror = headerfinish = readoffset = 0;
    page = page_t{};
    response_header.clear();
    sse_buffer.clear();
    rawfile.reset();
    try
    {
        auto req = std::make_shared<h2::request>();
        req->host = host;
        req->port = port;
        req->tls = scheme == "https";
        req->ca_file = load_verify_file;
        req->cert_file = use_certificate_file;
        req->key_file = use_private_key_file;
        req->require_h2 = http2_only;
        req->isolated = http2_independent;
        req->max_connections = http2_max_connections;
        req->max_streams = http2_max_streams;
        req->stop = http2_stop;
        if (exptime) req->timeout = std::chrono::seconds(exptime);
        if (timeout_total && (!exptime || timeout_total < exptime))
            req->timeout = std::chrono::seconds(timeout_total);
        req->headers = request_fields(request, scheme);
        unsigned long long bytes = 0;
        for (const auto &part : senddata)
        {
            bytes += part.tempfile.size();
            if (part.error == 1 || part.error == 2) bytes += part.size;
            if (part.error == 1) bytes += 2;
        }
        bool have_length = false;
        for (std::size_t i = 4; i < req->headers.size(); ++i)
        {
            const auto &[name, value] = req->headers[i];
            if (!h2::valid_field(name, value))
                throw asio::system_error(asio::error::invalid_argument);
            if (name == "content-length")
            {
                if (have_length || value != std::to_string(bytes))
                    throw asio::system_error(asio::error::invalid_argument);
                have_length = true;
            }
        }
        if (!senddata.empty() && !have_length)
            req->headers.emplace_back("content-length", std::to_string(bytes));
        req->replayable = http2_retry && files.empty();
        upload_cursor upload{*this};
        if (!senddata.empty())
        {
            req->read_body = [&upload](std::size_t limit) { return upload.read(limit); };
            req->rewind_body = [&upload] {
                upload.part = upload.owner.senddata.begin();
                upload.offset = 0;
                upload.file.reset();
            };
        }
        bool headers_only = false;
        req->on_headers = [this, &headers_only](unsigned status, const h2::fields &fields) {
            page.code = status;
            response_header = "HTTP/2 " + std::to_string(status) + "\r\n";
            for (const auto &[name, value] : fields)
            {
                if (name == ":status") continue;
                response_header.append(name).append(": ").append(value).append("\r\n");
                if (name == "set-cookie") respcookieprocess(value);
                else
                {
                    page.header[name] = value;
                    responseheader(name, value);
                }
            }
            if (page.file.type.empty()) page.istxt = true;
            response_header.append("\r\n");
            headerfinish = 1;
            if (onheader && onheader(response_header.data(), static_cast<unsigned>(response_header.size()), status))
            {
                headers_only = true;
                throw asio::system_error(asio::error::operation_aborted);
            }
        };
        req->on_data = [this](std::string_view chunk) -> asio::awaitable<void> {
            page.length += chunk.size();
            const auto n = static_cast<unsigned>(chunk.size());
            readoffset = 0;
            if (page.issse)
            {
                while (!chunk.empty())
                {
                    auto end = chunk.find('\n');
                    auto line = chunk.substr(0, end == chunk.npos ? end : end + 1);
                    if (line.size() > http2_max_buffer - sse_buffer.size())
                        throw asio::system_error(asio::error::message_size);
                    sse_buffer.append(line);
                    chunk.remove_prefix(line.size());
                    if (sse_buffer.ends_with("\n\n") || sse_buffer.ends_with("\n\r\n"))
                    {
                        if (async_on_sse_event) co_await async_parse_sse_event();
                        else parse_sse_event();
                        sse_buffer.clear();
                    }
                }
            }
            else if (page.istxt)
            {
                if (chunk.size() > http2_max_buffer - page.content.size())
                    throw asio::system_error(asio::error::message_size);
                page.content.append(chunk);
            }
            else
            {
                respreadtofile(chunk.data(), n);
                if (!rawfile || std::ferror(rawfile.get()))
                    throw asio::system_error(std::make_error_code(std::errc::io_error));
                if (download_process) download_process(page.length, page.file.size);
            }
        };
        co_await h2::async_send(req);
        if (req->fallback)
        {
            sslsock = std::move(req->fallback);
            co_await async_send_ssl_data();
            close_connect();
            co_return;
        }
        if (req->ec && !headers_only) throw asio::system_error(req->ec);
        if (rawfile && std::fflush(rawfile.get()) != 0)
            throw asio::system_error(std::make_error_code(std::errc::io_error));
        if (page.istxt && !page.issse && page.encode == 'g' && !headers_only)
        {
            std::string decoded;
            if (!uncompress(page.content, decoded, http2_max_buffer))
                throw asio::system_error(asio::error::invalid_argument);
            page.content = std::move(decoded);
        }
        page.encode = 0;
        finishprocess();
        page.isend = true;
        if (onload) onload(page.content, lifetime);
        co_return;
    }
    catch (const asio::system_error &e)
    {
        ec = e.code();
        error_msg = e.what();
    }
    catch (const std::exception &e)
    {
        ec = asio::error::fault;
        error_msg = e.what();
    }
    rawfile.reset();
    page.code = 0;
    iserror = ec == asio::error::timed_out ? 2 : 3;
}

asio::awaitable<bool> client::async_init_http_sock()
{
    error_msg.clear();
    asio::ip::tcp::resolver resolver(strand_);

    sock                           = std::make_shared<asio::ip::tcp::socket>(strand_);
    constexpr auto tuple_awaitable = asio::as_tuple(asio::use_awaitable);
    auto endpoints                 = co_await resolver.async_resolve(host, port, asio::use_awaitable);

    // 必须 ++iter 再试下一个地址：少了这一步同一个地址会被无限重试，
    // 而且重试不经过任何超时检查点（iswait_exit 只在读写循环里查），timeout() 形同失效。
    // 同步孪生走 asio::connect(endpoints, ec)，本来就是"逐个试到成功为止"，这里与它对齐。
    for (auto iter = endpoints.cbegin(); iter != endpoints.cend();)
    {
        std::tie(ec) = co_await sock->async_connect(*iter, tuple_awaitable);
        if (ec)
        {
            ++iter;
            continue;
        }
        break;
    }

    if (ec)
    {
        //error_msg = "Unable to connect";
        error_msg = ec.message();
        DEBUG_LOG("%s", error_msg.c_str());
        co_return false;
    }
    co_return true;
}
asio::awaitable<bool> client::async_init_https_sock()
{
    error_msg.clear();
    ssl_context = std::make_shared<asio::ssl::context>(asio::ssl::context::sslv23);
    sslsock     = std::make_shared<asio::ssl::stream<asio::ip::tcp::socket>>(strand_, *ssl_context);

    ssl_context->set_default_verify_paths();

    asio::ip::tcp::resolver resolver(strand_);

    SSL_set_tlsext_host_name(sslsock->native_handle(), host.c_str());

    constexpr auto tuple_awaitable = asio::as_tuple(asio::use_awaitable);
    auto endpoints                 = co_await resolver.async_resolve(host, port, asio::use_awaitable);

    for (auto iter = endpoints.cbegin(); iter != endpoints.cend();)
    {
        std::tie(ec) = co_await sslsock->lowest_layer().async_connect(*iter, tuple_awaitable);
        if (ec)
        {
            ++iter;
            continue;
        }
        break;
    }

    // 连接失败时 lowest_layer 已被 asio 关掉。下面 set_option 用的是会抛出的重载，
    // 在关闭的 socket 上会抛 asio::system_error —— 那样"网关连不上"就从一次失败请求
    // 变成协程线程上的未捕获异常。与 async_init_http_sock 的失败出口保持一致。
    if (ec)
    {
        error_msg = host + " async_connect error! ";
        DEBUG_LOG("%s", error_msg.c_str());
        co_return false;
    }

    sslsock->lowest_layer().set_option(asio::ip::tcp::no_delay(true));

    ssl_context->set_verify_mode(asio::ssl::verify_peer);
    ssl_context->set_verify_callback(asio::ssl::host_name_verification(host));

    // 双向证书(mTLS)：微信支付退款等接口需要携带商户证书
    if (!use_certificate_file.empty())
    {
        asio::error_code cert_ec;
        ssl_context->use_certificate_file(use_certificate_file, asio::ssl::context::pem, cert_ec);
        if (cert_ec)
        {
            error_msg = use_certificate_file + " use_certificate_file error! ";
            DEBUG_LOG("%s", error_msg.c_str());
            co_return false;
        }
    }
    if (!use_private_key_file.empty())
    {
        asio::error_code key_ec;
        ssl_context->use_private_key_file(use_private_key_file, asio::ssl::context::pem, key_ec);
        if (key_ec)
        {
            error_msg = use_private_key_file + " use_private_key_file error! ";
            DEBUG_LOG("%s", error_msg.c_str());
            co_return false;
        }
    }

    //sslsock->handshake(asio::ssl::stream_base::client, ec);
    std::tie(ec) = co_await sslsock->async_handshake(asio::ssl::stream_base::client, tuple_awaitable);
    if (ec)
    {
        error_msg = host + " handshake error! ";
        DEBUG_LOG("%s", error_msg.c_str());
        co_return false;
    }
    co_return true;
}

bool client::init_http_sock()
{
    error_msg.clear();
    //client_context &temp_io_context = get_client_context_obj();
    sock = std::make_shared<asio::ip::tcp::socket>(strand_);
    asio::ip::tcp::resolver resolver(strand_);
    auto endpoints = resolver.resolve(host, port);
    //socket->connect(endpoints, ec);
    asio::connect(*sock, endpoints, ec);
    //asio::ip::tcp::resolver::query checkquery(host, port);
    // asio::ip::tcp::resolver::iterator iter = resolver.resolve(checkquery);
    // asio::ip::tcp::resolver::iterator end;
    // asio::ip::tcp::endpoint endpoint;
    // if (iter == end)
    // {
    //     error_msg = "resolver " + host + port;
    //     DEBUG_LOG("%s", error_msg.c_str());
    //     return false;
    // }
    // while (iter != end)
    // {
    //     endpoint = *iter++;
    //     // at here  maybe under code
    //     sock->connect(endpoint, ec);
    //     if (ec)
    //     {
    //         continue;
    //     }
    // }
    // asio::error_code ec;

    if (ec)
    {
        //error_msg = "Unable to connect";
        error_msg = ec.message();
        DEBUG_LOG("%s", error_msg.c_str());
        return false;
    }
    return true;
}

template<class Stream>
static void arm_http1_timeout(client &request, asio::steady_timer &deadline, const std::shared_ptr<Stream> &stream)
{
    if (!request.exptime) return;
    request.exptime = (std::min)(request.exptime, 90u);
    request.set_timeout(request.exptime);
    if (auto owner = request.weak_from_this().lock())
    {
        client_context &ctx = get_client_context_obj();
        ctx.add_timeout_list(ctx.timeout_lists, owner);
    }
    else
    {
        deadline.expires_after(std::chrono::seconds(request.exptime));
        deadline.async_wait([weak = std::weak_ptr<Stream>(stream)](asio::error_code error) {
            if (!error)
                if (auto socket = weak.lock()) socket->lowest_layer().cancel(error);
        });
    }
}

asio::awaitable<void> client::async_send_data()
{
    try
    {
        headerfinish  = 0;
        timeout_count = 0;
        machnum       = 0;
        response_header.clear();
        page.code     = 0;
        page.length   = 0;
        page.issse    = false;
        page.istxt    = false;
        page.isjson   = false;
        page.chunked  = false;
        page.keeplive = false;
        page.encode   = 0x00;

        page.content.clear();
        page.codemessage.clear();
        page.cookie.clear();

        page.file.name.clear();
        page.file.filename.clear();
        page.file.tempfile.clear();
        page.file.type.clear();
        page.file.size  = 0;
        page.file.error = 0;
        page.padd       = 0;
        page.json.clear();
        sse_buffer.clear();

        if (!sock)
        {
            bool isinit = co_await async_init_http_sock();
            if (!isinit)
            {
                co_return;
            }
        }

        asio::steady_timer deadline(co_await asio::this_coro::executor);
        arm_http1_timeout(*this, deadline, sock);
        co_await asio::async_write(*sock, asio::buffer(request), asio::use_awaitable);

        timeout_total = timeid() + timeout_total;
        char read_data[2051];
        std::int64_t n;
        if (requesttype > 0)
        {
            for (auto &p : senddata)
            {
                switch (p.error)
                {
                case 0:
                    co_await asio::async_write(*sock, asio::buffer(p.tempfile), asio::use_awaitable);
                    break;
                case 3:
                    co_await asio::async_write(*sock, asio::buffer(p.tempfile), asio::use_awaitable);
                    break;
                case 1:
                {
                    std::int64_t readnum = 0;
                    co_await asio::async_write(*sock, asio::buffer(p.tempfile), asio::use_awaitable);
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        co_await asio::async_write(*sock, asio::buffer(read_data, 2), asio::use_awaitable);
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        if (readnum >= n)
                        {
                            read_data[nread] = 0x0D;
                            nread += 1;
                            read_data[nread] = 0x0A;
                            nread += 1;
                        }
                        co_await asio::async_write(*sock, asio::buffer(read_data, nread), asio::use_awaitable);
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        co_return;
                    }
                    // fclose(fp);
                }
                break;
                case 2:
                {
                    std::int64_t readnum = 0;
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        co_await asio::async_write(*sock, asio::buffer(read_data, 2), asio::use_awaitable);
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        co_await asio::async_write(*sock, asio::buffer(read_data, nread), asio::use_awaitable);
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }

                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        co_return;
                    }
                    // fclose(fp);
                }
                break;
                }
            }
        }

        // unsigned long long totalsize;
        // rawfile = NULL;

        while (true)
        {
            memset(read_data, 0x00, 2048);
            std::size_t read_len = 2048;
            if (page.file.size > page.content.size())
            {
                unsigned long long remain = page.file.size - page.content.size();
                if (remain < 2048)
                {
                    read_len = static_cast<std::size_t>(remain);
                }
            }
            n = co_await sock->async_read_some(asio::buffer(read_data, read_len), asio::use_awaitable);
            read_data[2048] = 0x00;
            if (n == 0)
            {
                break;
            }
            if (async_on_sse_event != nullptr)
            {
                // 协程版 SSE 解析
                readoffset = 0;
                if (co_await async_process(read_data, n))
                    break;
            }
            else
            {
                // 使用原有的同步 process() 处理（非SSE或同步回调）
                readoffset = 0;
                if (process(read_data, n))
                    break;
            }

            if (page.file.size > 0 && (page.file.size == page.content.size()))
            {
                break;
            }
            if (exptime > 0)
            {
                if (iswait_exit)
                {
                    iswait_exit = false;
                    reset_connect_timeout();
                    if (timeout_total > 0)
                    {
                        if (timeout_count > timeout_total)
                        {
                            page.code = 0;
                            iserror   = 2;
                            error_msg = "time out";
                            close_connect();
                            break;
                        }
                    }
                }
            }
        }
        finishprocess();
        if (onload != nullptr)
        {
            onload(page.content, weak_from_this().lock());
        }
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        page.code = 0;
        iserror   = 3;
    }

    co_return;
}

client &client::send_data()
{
    try
    {
        headerfinish  = 0;
        timeout_count = 0;
        machnum       = 0;
        response_header.clear();
        page.code     = 0;
        page.length   = 0;
        page.issse    = false;
        page.istxt    = false;
        page.isjson   = false;
        page.chunked  = false;
        page.keeplive = false;
        page.encode   = 0x00;

        page.content.clear();
        page.codemessage.clear();
        page.cookie.clear();

        page.file.name.clear();
        page.file.filename.clear();
        page.file.tempfile.clear();
        page.file.type.clear();
        page.file.size  = 0;
        page.file.error = 0;
        page.padd       = 0;
        page.json.clear();
        sse_buffer.clear();

        //asio::io_context clientio_context(1);
        //client_context &temp_io_context = get_client_context_obj();
        // asio::signal_set signals(temp_io_context, SIGINT, SIGTERM);
        // signals.async_wait([&](auto, auto)
        //                    { clientio_context.stop(); });

        // std::shared_ptr<httpclient_t> clientpeer = std::make_shared<httpclient_t>();

        // sock = std::make_shared<asio::ip::tcp::socket>(temp_io_context.ioc);

        // //asio::ip::tcp::socket socket(temp_io_context.ioc);
        // asio::ip::tcp::resolver resolver(temp_io_context.ioc);

        // asio::ip::tcp::resolver::query checkquery(host, port);
        // asio::ip::tcp::resolver::iterator iter = resolver.resolve(checkquery);
        // asio::ip::tcp::resolver::iterator end;
        // asio::ip::tcp::endpoint endpoint;
        // while (iter != end)
        // {
        //     endpoint = *iter++;
        //     // at here  maybe under code
        // }
        // // asio::error_code ec;
        // sock->connect(endpoint, ec);
        // if (ec)
        // {
        //     std::cerr << "Unable to connect:  \r\n";
        //     return *this;
        // }
        if (!sock)
        {
            if (!init_http_sock())
            {
                return *this;
            }
        }

        if (exptime > 90)
        {
            exptime = 90;
        }
        if (exptime > 0)
        {
            set_timeout(exptime);
            client_context &temp_io_context = get_client_context_obj();
            try
            {
                temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
            }
            catch (const std::exception &e)
            {
                DEBUG_LOG("Exception: %s", e.what());
                error_msg = e.what();
            }
        }
        sock->write_some(asio::buffer(request));

        timeout_total = timeid() + timeout_total;
        char read_data[2051];
        std::int64_t n;
        if (requesttype > 0)
        {
            for (auto &p : senddata)
            {
                switch (p.error)
                {
                case 0: sock->write_some(asio::buffer(p.tempfile)); break;
                case 3: sock->write_some(asio::buffer(p.tempfile)); break;
                case 1:
                {
                    std::int64_t readnum = 0;
                    sock->write_some(asio::buffer(p.tempfile));
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        asio::write(*sock, asio::buffer(read_data, 2));
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        if (readnum >= n)
                        {
                            read_data[nread] = 0x0D;
                            nread += 1;
                            read_data[nread] = 0x0A;
                            nread += 1;
                        }
                        asio::write(*sock, asio::buffer(read_data, nread));
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        return *this;
                    }
                    // fclose(fp);
                }
                break;
                case 2:
                {
                    std::int64_t readnum = 0;
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        asio::write(*sock, asio::buffer(read_data, 2));
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        asio::write(*sock, asio::buffer(read_data, nread));
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        return *this;
                    }
                    // fclose(fp);
                }
                break;
                }
            }
        }

        // unsigned long long totalsize;
        // rawfile = NULL;

        while (true)
        {
            memset(read_data, 0x00, 2048);
            std::size_t read_len = 2048;
            if (page.file.size > page.content.size())
            {
                unsigned long long remain = page.file.size - page.content.size();
                if (remain < 2048)
                {
                    read_len = static_cast<std::size_t>(remain);
                }
            }
            n = sock->read_some(asio::buffer(read_data, read_len), ec);
            read_data[2048] = 0x00;
            if (ec || n == 0)
            {
                if (iswait_exit)
                {
                    page.code = 0;
                    iserror   = 2;
                    error_msg = "time out";
                }
                else if (ec && ec != asio::error::eof)
                {
                    page.code = 0;
                    iserror   = 2;
                    error_msg = ec.message();
                    close_connect();
                }
                break;
            }
            readoffset = 0;
            if (process(read_data, n))
            {
                break;
            }
            if (page.file.size > 0 && (page.file.size == page.content.size()))
            {
                break;
            }
            if (exptime > 0)
            {
                if (iswait_exit)
                {
                    iswait_exit = false;
                    reset_connect_timeout();
                    if (timeout_total > 0)
                    {
                        if (timeout_count > timeout_total)
                        {
                            page.code = 0;
                            iserror   = 2;
                            error_msg = "time out";
                            close_connect();
                            break;
                        }
                    }
                }
            }
        }
        finishprocess();
        DEBUG_LOG(" http finishprocess: %zu", page.content.size());
    }
    catch (std::exception &e)
    {
        // std::printf("Exception: %s\n", e.what());
        //std::cerr << "Exception:  " << e.what() << "\r\n";
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        page.code = 0;
        iserror   = 3;
    }

    return *this;
}

bool client::init_https_sock()
{
    error_msg.clear();
    //client_context &temp_io_context = get_client_context_obj();
    //asio::ssl::context ssl_context(asio::ssl::context::sslv23);
    ssl_context = std::make_shared<asio::ssl::context>(asio::ssl::context::sslv23);
    //std::shared_ptr<httpclient_t> clientpeer = std::make_shared<httpclient_t>();
    sslsock = std::make_shared<asio::ssl::stream<asio::ip::tcp::socket>>(strand_, *ssl_context);

    //asio::ssl::stream<asio::ip::tcp::socket> socket(temp_io_context.ioc, ssl_context);
    ssl_context->set_default_verify_paths();
    asio::ip::tcp::resolver resolver(strand_);
    asio::error_code dns_ec;
    auto endpoints = resolver.resolve(host, port, dns_ec);
    if (dns_ec)
    {
        error_msg = host + " resolve error! " + dns_ec.message();
        DEBUG_LOG("%s", error_msg.c_str());
        return false;
    }

    SSL_set_tlsext_host_name(sslsock->native_handle(), host.c_str());

    asio::connect(sslsock->lowest_layer(), endpoints, ec);
    if (ec)
    {
        error_msg = host + " connect error! ";
        DEBUG_LOG("%s", error_msg.c_str());
        close_connect();
        return false;
    }

    sslsock->lowest_layer().set_option(asio::ip::tcp::no_delay(true));

    ssl_context->set_verify_mode(asio::ssl::verify_peer);
    ssl_context->set_verify_callback(asio::ssl::host_name_verification(host));

    // 双向证书(mTLS)：微信支付退款等接口需要携带商户证书
    if (!use_certificate_file.empty())
    {
        asio::error_code cert_ec;
        ssl_context->use_certificate_file(use_certificate_file, asio::ssl::context::pem, cert_ec);
        if (cert_ec)
        {
            error_msg = use_certificate_file + " use_certificate_file error! ";
            DEBUG_LOG("%s", error_msg.c_str());
            close_connect();
            return false;
        }
    }
    if (!use_private_key_file.empty())
    {
        asio::error_code key_ec;
        ssl_context->use_private_key_file(use_private_key_file, asio::ssl::context::pem, key_ec);
        if (key_ec)
        {
            error_msg = use_private_key_file + " use_private_key_file error! ";
            DEBUG_LOG("%s", error_msg.c_str());
            close_connect();
            return false;
        }
    }

    sslsock->handshake(asio::ssl::stream_base::client, ec);

    if (ec)
    {
        error_msg = host + " handshake error! ";
        DEBUG_LOG("%s", error_msg.c_str());
        close_connect();
        return false;
    }
    return true;
}

asio::awaitable<void> client::async_send_ssl_data()
{
    // ssl请求
    try
    {
        headerfinish  = 0;
        timeout_count = 0;
        machnum       = 0;
        response_header.clear();
        page.code     = 0;
        page.length   = 0;
        page.issse    = false;
        page.istxt    = false;
        page.isjson   = false;
        page.chunked  = false;
        page.keeplive = false;
        page.encode   = 0x00;

        page.content.clear();
        page.codemessage.clear();
        page.cookie.clear();

        page.file.name.clear();
        page.file.filename.clear();
        page.file.tempfile.clear();
        page.file.type.clear();
        page.file.size  = 0;
        page.file.error = 0;
        page.padd       = 0;
        page.json.clear();
        sse_buffer.clear();

        if (!sslsock)
        {
            error_msg.clear();
            //auto executor = co_await asio::this_coro::executor;
            ssl_context = std::make_shared<asio::ssl::context>(asio::ssl::context::sslv23);
            ssl_context->set_default_verify_paths();
            if (!load_verify_file.empty()) ssl_context->load_verify_file(load_verify_file);
            ssl_context->set_verify_mode(asio::ssl::verify_peer);
            ssl_context->set_verify_callback(asio::ssl::host_name_verification(host));

            // 双向证书(mTLS)：微信支付 V2 退款 / V3 全部接口需要携带商户证书与私钥完成双向 TLS 握手
            if (!use_certificate_file.empty())
            {
                asio::error_code cert_ec;
                ssl_context->use_certificate_file(use_certificate_file, asio::ssl::context::pem, cert_ec);
                if (cert_ec)
                {
                    error_msg = use_certificate_file + " use_certificate_file error! ";
                    DEBUG_LOG("%s", error_msg.c_str());
                    co_return;
                }
            }
            if (!use_private_key_file.empty())
            {
                asio::error_code key_ec;
                ssl_context->use_private_key_file(use_private_key_file, asio::ssl::context::pem, key_ec);
                if (key_ec)
                {
                    error_msg = use_private_key_file + " use_private_key_file error! ";
                    DEBUG_LOG("%s", error_msg.c_str());
                    co_return;
                }
            }

            sslsock = std::make_shared<asio::ssl::stream<asio::ip::tcp::socket>>(strand_, *ssl_context);
            asio::ip::tcp::resolver resolver(strand_);
            // asio::ip::tcp::resolver::iterator iter = co_await resolver.async_resolve(host, port, asio::use_awaitable);
            // asio::ip::tcp::resolver::iterator end;
            // asio::ip::tcp::endpoint endpoint;

            SSL_set_tlsext_host_name(sslsock->native_handle(), host.c_str());

            constexpr auto tuple_awaitable = asio::as_tuple(asio::use_awaitable);
            auto endpoints                 = co_await resolver.async_resolve(host, port, asio::use_awaitable);
            for (auto iter = endpoints.cbegin(); iter != endpoints.cend();)
            {
                std::tie(ec) = co_await sslsock->lowest_layer().async_connect(*iter, tuple_awaitable);
                if (ec)
                {
                    ++iter;
                    continue;
                }
                break;
            }
            if (ec)
            {
                error_msg = host + " async_connect error! ";
                DEBUG_LOG("%s", error_msg.c_str());
                co_return;
            }
            // while (iter != end)
            // {
            //     endpoint     = *iter++;
            //     std::tie(ec) = co_await sslsock->lowest_layer().async_connect(endpoint, tuple_awaitable);
            //     if (ec)
            //     {
            //         continue;
            //     }
            //     else
            //     {
            //         break;
            //     }
            // }

            sslsock->lowest_layer().set_option(asio::ip::tcp::no_delay(true));

            std::tie(ec) = co_await sslsock->async_handshake(asio::ssl::stream_base::client, tuple_awaitable);
            if (ec)
            {
                error_msg = host + " handshake error! ";
                DEBUG_LOG("%s", error_msg.c_str());
                co_return;
            }
        }
        asio::steady_timer deadline(co_await asio::this_coro::executor);
        arm_http1_timeout(*this, deadline, sslsock);

        std::int64_t n;

        n = co_await asio::async_write(*sslsock, asio::buffer(request), asio::use_awaitable);

        timeout_total = timeid() + timeout_total;
        char read_data[2051];
        if (requesttype > 0)
        {
            for (auto &p : senddata)
            {

                switch (p.error)
                {
                case 0:
                    co_await asio::async_write(*sslsock, asio::buffer(p.tempfile), asio::use_awaitable);
                    break;
                case 3:
                    co_await asio::async_write(*sslsock, asio::buffer(p.tempfile), asio::use_awaitable);
                    break;
                case 1:
                {
                    std::int64_t readnum = 0;
                    co_await asio::async_write(*sslsock, asio::buffer(p.tempfile), asio::use_awaitable);
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        co_await asio::async_write(*sslsock, asio::buffer(read_data, 2), asio::use_awaitable);
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        if (readnum >= n)
                        {
                            read_data[nread] = 0x0D;
                            nread += 1;
                            read_data[nread] = 0x0A;
                            nread += 1;
                        }
                        co_await asio::async_write(*sslsock, asio::buffer(read_data, nread), asio::use_awaitable);
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        co_return;
                    }
                    // fclose(fp);
                }
                break;
                case 2:
                {
                    std::int64_t readnum = 0;
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        co_await asio::async_write(*sslsock, asio::buffer(read_data, 2), asio::use_awaitable);
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        co_await asio::async_write(*sslsock, asio::buffer(read_data, nread), asio::use_awaitable);
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        co_return;
                    }
                    // fclose(fp);
                }
                break;
                }
            }
        }

        DEBUG_LOG("while async_read_some: %s", host.c_str());

        while (true)
        {
            memset(read_data, 0x00, 2048);
            std::size_t read_len = 2048;
            if (page.file.size > page.content.size())
            {
                unsigned long long remain = page.file.size - page.content.size();
                if (remain < 2048)
                {
                    read_len = static_cast<std::size_t>(remain);
                }
            }
            n = co_await sslsock->async_read_some(asio::buffer(read_data, read_len), asio::use_awaitable);
            read_data[2048] = 0x00;
            if (n == 0)
            {
                break;
            }

            if (async_on_sse_event != nullptr)
            {

                // 协程版 SSE 解析
                readoffset = 0;
                if (co_await async_process(read_data, n))
                    break;
            }
            else
            {
                // 使用原有的同步 process() 处理（非SSE或同步回调）
                readoffset = 0;
                if (process(read_data, n))
                    break;
            }

            // readoffset = 0;
            // if (process(read_data, n))
            // {
            //     break;
            // }
            if (page.file.size > 0 && (page.file.size == page.content.size()))
            {
                break;
            }

            if (exptime > 0)
            {
                if (iswait_exit)
                {
                    iswait_exit = false;
                    reset_connect_timeout();
                    if (timeout_total > 0)
                    {
                        if (timeout_count > timeout_total)
                        {
                            page.code = 0;
                            iserror   = 2;
                            error_msg = "time out";
                            close_connect();
                            break;
                        }
                    }
                }
            }
        }
        finishprocess();
        if (onload != nullptr)
        {
            onload(page.content, weak_from_this().lock());
        }
        co_return;
    }
    catch (std::exception &e)
    {
        //std::printf("Exception: %s\n", e.what());
        DEBUG_LOG("Exception co ssl: %s", e.what());
        error_msg = std::string(e.what());
        page.code = 0;
        iserror   = 3;
    }
    co_return;
}
client &client::send_ssl_data()
{
    // ssl请求
    try
    {
        headerfinish  = 0;
        timeout_count = 0;
        machnum       = 0;
        response_header.clear();
        page.code     = 0;
        page.length   = 0;
        page.issse    = false;
        page.istxt    = false;
        page.isjson   = false;
        page.chunked  = false;
        page.keeplive = false;
        page.encode   = 0x00;

        page.content.clear();
        page.codemessage.clear();
        page.cookie.clear();

        page.file.name.clear();
        page.file.filename.clear();
        page.file.tempfile.clear();
        page.file.type.clear();
        page.file.size  = 0;
        page.file.error = 0;
        page.padd       = 0;
        page.json.clear();
        sse_buffer.clear();

        //asio::io_context io_context;
        // client_context &temp_io_context = get_client_context_obj();
        // asio::ssl::context ssl_context(asio::ssl::context::sslv23);

        // //std::shared_ptr<httpclient_t> clientpeer = std::make_shared<httpclient_t>();
        // sslsock = std::make_shared<asio::ssl::stream<asio::ip::tcp::socket>>(temp_io_context.ioc, ssl_context);

        // //asio::ssl::stream<asio::ip::tcp::socket> socket(temp_io_context.ioc, ssl_context);
        // ssl_context.set_default_verify_paths();
        // asio::ip::tcp::resolver resolver(temp_io_context.ioc);
        // auto endpoints = resolver.resolve(host.c_str(), port);

        // SSL_set_tlsext_host_name(sslsock->native_handle(), host.c_str());

        // asio::connect(sslsock->lowest_layer(), endpoints);
        // sslsock->lowest_layer().set_option(asio::ip::tcp::no_delay(true));

        // ssl_context.set_verify_mode(asio::ssl::verify_peer);
        // ssl_context.set_verify_callback(asio::ssl::host_name_verification(host));

        // sslsock->handshake(asio::ssl::stream_base::client, ec);

        // if (ec)
        // {
        //     return *this;
        // }
        if (!sslsock)
        {
            if (!init_https_sock())
            {
                return *this;
            }
        }
        if (exptime > 90)
        {
            exptime = 90;
        }
        if (exptime > 0)
        {
            set_timeout(exptime);
            client_context &temp_io_context = get_client_context_obj();
            try
            {
                temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
            }
            catch (const std::exception &e)
            {
                error_msg = e.what();
            }
        }

        std::int64_t n;
        n = sslsock->write_some(asio::buffer(request));

        timeout_total = timeid() + timeout_total;
        char read_data[2051];
        if (requesttype > 0)
        {
            for (auto &p : senddata)
            {

                switch (p.error)
                {
                case 0: sslsock->write_some(asio::buffer(p.tempfile)); break;
                case 3: sslsock->write_some(asio::buffer(p.tempfile)); break;
                case 1:
                {
                    std::int64_t readnum = 0;
                    sslsock->write_some(asio::buffer(p.tempfile));
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        asio::write(*sslsock, asio::buffer(read_data, 2));
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        if (readnum >= n)
                        {
                            read_data[nread] = 0x0D;
                            nread += 1;
                            read_data[nread] = 0x0A;
                            nread += 1;
                        }
                        asio::write(*sslsock, asio::buffer(read_data, nread));
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }
                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        return *this;
                    }
                    // fclose(fp);
                }
                break;
                case 2:
                {
                    std::int64_t readnum = 0;
                    // FILE *fp = fopen(p.filename.c_str(), "rb");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(p.filename.c_str(), "rb"), std::fclose);
                    if (!fp)
                    {
                        read_data[0] = 0x0D;
                        read_data[1] = 0x0A;
                        asio::write(*sslsock, asio::buffer(read_data, 2));
                        break;
                    }

                    fseek(fp.get(), 0, SEEK_END);
                    n = ftell(fp.get());
                    fseek(fp.get(), 0, SEEK_SET);

                    read_data[2048] = 0x00;
                    while (readnum < n)
                    {
                        auto nread = fread(read_data, 1, 2048, fp.get());
                        readnum += nread;
                        asio::write(*sslsock, asio::buffer(read_data, nread));
                        if (upload_process != nullptr)
                        {
                            upload_process(readnum, n);
                        }

                        if (exptime > 0)
                        {
                            if (iswait_exit)
                            {
                                iswait_exit = false;
                                reset_connect_timeout();
                                if (timeout_total > 0)
                                {
                                    if (timeout_count > timeout_total)
                                    {
                                        page.code = 0;
                                        iserror   = 2;
                                        error_msg = "time out";
                                        close_connect();
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if (iserror > 0)
                    {
                        return *this;
                    }
                    // fclose(fp);
                }
                break;
                }
            }
        }
        DEBUG_LOG("while ssl_read_some: %s", host.c_str());

        while (true)
        {
            memset(read_data, 0x00, 2048);
            std::size_t read_len = 2048;
            if (page.file.size > page.content.size())
            {
                unsigned long long remain = page.file.size - page.content.size();
                if (remain < 2048)
                {
                    read_len = static_cast<std::size_t>(remain);
                }
            }
            n = sslsock->read_some(asio::buffer(read_data, read_len), ec);
            read_data[2048] = 0x00;
            if (ec || n == 0)
            {
                if (iswait_exit)
                {
                    page.code = 0;
                    iserror   = 2;
                    error_msg = "time out";
                }
                else if (ec && ec != asio::error::eof)
                {
                    page.code = 0;
                    iserror   = 2;
                    error_msg = ec.message();
                    close_connect();
                }
                break;
            }
            readoffset = 0;
            if (process(read_data, n))
            {
                break;
            }
            if (page.file.size > 0 && (page.file.size == page.content.size()))
            {
                break;
            }
            if (exptime > 0)
            {
                if (iswait_exit)
                {
                    iswait_exit = false;
                    reset_connect_timeout();
                    if (timeout_total > 0)
                    {
                        if (timeout_count > timeout_total)
                        {
                            page.code = 0;
                            iserror   = 2;
                            error_msg = "time out";
                            close_connect();
                            break;
                        }
                    }
                }
            }
        }
        finishprocess();
        DEBUG_LOG("ssl_finishprocess %zu", page.content.size());
        return *this;
    }
    catch (std::exception &e)
    {
        //std::printf("Exception: %s\n", e.what());
        DEBUG_LOG("Exception ssl: %s", e.what());
        error_msg = e.what();
        page.code = 0;
        iserror   = 3;
    }

    return *this;
}
void client::processcode()
{
    std::string key, value;
    unsigned int code = 0;
    unsigned int j    = 0;
    for (; j < contentline.size(); j++)
    {
        if (contentline[j] == 0x20)
        {
            break;
        }
        value.push_back(contentline[j]);
    }
    if (value[0] != 'H' && value[0] != 'h')
    {
        page.code = 0;
        iserror   = 1;

        return;
    }

    j++;
    for (; j < contentline.size(); j++)
    {
        if (contentline[j] != 0x20)
        {
            break;
        }
    }
    value.clear();
    for (; j < contentline.size(); j++)
    {
        if (contentline[j] == 0x20)
        {
            break;
        }
        if (contentline[j] >= '0' && contentline[j] <= '9')
        {
            code = code * 10 + (contentline[j] - '0');
        }
        if (code > 1000)
        {
            iserror = 1;
            return;
        }
    }
    page.code = code;
    if (code == 0)
    {
        iserror = 1;
        return;
    }

    for (; j < contentline.size(); j++)
    {
        if (contentline[j] != 0x20)
        {
            break;
        }
    }
    for (; j < contentline.size(); j++)
    {
        page.codemessage.push_back(contentline[j]);
    }
}

bool client::parse_header_fields(const std::string &line_temp)
{
    if (page.code == 0)
    {
        processcode();
        if (page.code == 0)
        {
            iserror = 1;
            return false;
        }
    }
    else
    {
        std::string key, value;
        unsigned int k = 0;
        for (; k < line_temp.size(); k++)
        {
            if (line_temp[k] != 0x20)
            {
                break;
            }
        }

        for (; k < line_temp.size(); k++)
        {
            if (line_temp[k] == ':')
            {
                break;
            }
            key.push_back(line_temp[k]);
        }

        if (key.size() > 0)
        {
            if (key.back() == 0x20)
            {
                key.pop_back();
            }
        }

        for (; k < line_temp.size(); k++)
        {
            if (line_temp[k] != 0x20 && line_temp[k] != ':')
            {
                break;
            }
        }

        for (; k < line_temp.size(); k++)
        {
            value.push_back(line_temp[k]);
        }

        if (value.size() > 0)
        {
            if (value.back() == 0x20)
            {
                value.pop_back();
            }
        }

        if (key.size() > 0)
        {
            if (key.size() == 10 && str_casecmp(key, "Set-Cookie"))
            {
                respcookieprocess(value);
            }
            else
            {
                page.header[key] = value;
                responseheader(key, value);
            }
        }
    }
    return true;
}

void client::readheaderline(const char *buffer, unsigned int buffersize)
{
    unsigned int i = readoffset;

    if (contentline.size() > 0)
    {
        // contentline 有残留: 上一次 readheaderline() 时 buffer 耗尽,
        // 截断在某 header 行中间, 或刚读到 \r 没读到 \n.
        // 这里继续 push 直到凑齐完整的 CRLF, 覆盖所有跨包场景.
        bool line_done = false;
        for (; i < buffersize; i++)
        {
            if (buffer[i] == '\r')
            {
                unsigned int j = i;
                j++;
                if (j < buffersize)
                {
                    if (buffer[j] == '\n')
                    {
                        line_done  = true;
                        readoffset = j + 1;
                        i          = j;
                        break;
                    }
                    iserror    = 1;
                    readoffset = buffersize;
                    return;
                }
                readoffset = buffersize;
                return;
            }
            contentline.push_back(buffer[i]);
        }
        if (!line_done)
        {
            readoffset = i;
            return;
        }

        if (contentline.size() == 0)
        {
            headerfinish = 1;
            return;
        }
        page.rawheader.append(contentline);
        page.rawheader.append("\r\n");
        if (!parse_header_fields(contentline))
        {
            iserror    = 1;
            readoffset = buffersize;
            return;
        }
        contentline.clear();
        // 关键: 更新 i 为 readoffset 当前值, 否则下面 for 循环从旧 i 重扫
        i = readoffset;
    }

    for (; i < buffersize; i++)
    {
        if (buffer[i] == '\r')
        {
            unsigned int j = i;
            j++;
            if (j < buffersize)
            {
                if (buffer[j] == '\n')
                {
                    i = j;
                    if (contentline.size() == 0)
                    {
                        //如果是头部结束需要下一位，不让头部信息到body
                        i++;
                        readoffset   = i;
                        headerfinish = 1;
                        return;
                    }
                    page.rawheader.append(contentline);
                    page.rawheader.append("\r\n");
                    if (!parse_header_fields(contentline))
                    {
                        iserror    = 1;
                        readoffset = buffersize;
                        return;
                    }
                    contentline.clear();
                    //下一行
                    continue;
                }
                else
                {
                    //必须是\r\n
                    iserror    = 1;
                    readoffset = buffersize;
                    return;
                }
            }
            else
            {
                //跨包
                readoffset = buffersize;
                return;
            }
        }
        contentline.push_back(buffer[i]);
    }
    readoffset = i;
}

void client::respcookieprocess(std::string_view str)
{
    // Set-Cookie: name=aabb; expires=Mon, 28-Mar-2022 12:10:55 GMT; Max-Age=3600; path=/; domain=localhost; secure;
    // HttpOnly
    std::string name, value;
    for (unsigned int i = 0; i < str.length(); i++)
    {
        if (str[i] == '=')
        {
            name = value;

            value.clear();
            continue;
        }
        if (str[i] == ';')
        {

            break;
        }
        value.push_back(str[i]);
    }
    if (name.size() > 0)
    {
        name  = url_decode(name.data(), name.size());
        value = url_decode(value.data(), value.size());
        page.cookie.set(name, value);
    }
}
void client::respattachmentprocess(std::string_view str)
{
    // Content-Disposition: attachment; filename="filename.jpg"
    std::string name, value;
    unsigned int i = 0;
    for (; i < str.length(); i++)
    {
        if (str[i] == 0x20)
        {
            continue;
        }
        break;
    }
    for (; i < str.length(); i++)
    {
        if (str[i] == '=')
        {
            if (value.size() > 0 && value.back() == 0x20)
            {
                value.pop_back();
            }

            if (str_casecmp(value, "filename"))
            {
                name = value;
                i++;
                for (; i < str.length(); i++)
                {
                    if (str[i] == 0x20)
                    {
                        continue;
                    }
                    break;
                }
                value.clear();
                break;
            }
            value.clear();
            continue;
        }

        if (str[i] == ';')
        {
            if (str_casecmp(value, "attachment"))
            {
                page.istxt = false;
            }
            value.clear();
            for (; i < str.length(); i++)
            {
                if (str[i + 1] == 0x20)
                {
                    continue;
                }
                break;
            }
            continue;
        }
        value.push_back(str[i]);
    }

    if (str_casecmp(name, "filename"))
    {
        page.istxt = false;
        page.file.filename.clear();

        for (; i < str.length(); i++)
        {
            if (str[i] == 0x22 || str[i] == 0x27)
            {
                continue;
            }
            break;
        }

        for (; i < str.length(); i++)
        {
            //" ' / ; char is end of filename
            if (str[i] == 0x22 || str[i] == 0x27 || str[i] == 0x2F || str[i] == 0x3B)
            {
                break;
            }
            page.file.filename.push_back(str[i]);
        }
    }

    if (value.size() > 0 && str_casecmp(value, "attachment"))
    {
        page.istxt = false;
    }
}
void client::respcontenttypeprocess(std::string_view str)
{
    // text/html; charset=UTF-8 //application/xhtml+xml, application/json, application/xml
    std::string name, value;
    for (unsigned int i = 0; i < str.length(); i++)
    {
        if (str[i] == '=')
        {
            name = value;

            value.clear();
            continue;
        }

        if (str[i] == ';')
        {
            if (name.empty())
            {
                page.file.type = value;
            }
            value.clear();
            continue;
        }
        value.push_back(str[i]);
    }
    if (name.empty())
    {
        if (page.file.type.empty())
        {
            page.file.type = value;
        }
    }
    switch (page.file.type.size())
    {
    case 22:
        if (page.file.type == "application/javascript")
        {
            page.istxt = true;
        }
        break;
    case 21:
        if (page.file.type == "application/xhtml+xml")
        {
            page.istxt = true;
        }
        break;
    case 17:
        if (page.file.type == "text/event-stream")
        {
            page.istxt = true;
            page.issse = true;
        }
        break;
    case 16:
        if (page.file.type == "application/json")
        {
            page.istxt  = true;
            page.isjson = true;
        }
        break;
    case 15:
        if (page.file.type == "application/xml")
        {
            page.istxt = true;
            page.isxml = true;
        }
        break;
    case 10:
        if (page.file.type == "text/plain")
        {
            page.istxt = true;
        }
        break;
    case 9:
        if (page.file.type == "text/html")
        {
            page.istxt = true;
        }
        break;
    case 8:
        if (page.file.type == "text/css")
        {
            page.istxt = true;
        }
        else if (page.file.type == "text/xml")
        {
            page.istxt = true;
            page.isxml = true;
        }
        break;
    case 7:
        if (page.file.type == "text/js")
        {
            page.istxt = true;
        }
        break;
    }
    if (page.istxt == false)
    {
        if (page.file.filename.empty())
        {
            std::string::size_type lastpos = path.find_last_of(0x2F);
            if (lastpos != std::string::npos)
            {
                page.file.filename = path.substr(lastpos + 1);
                if (page.file.filename.size() > 120)
                {
                    page.file.filename.resize(120);
                }
            }
        }
    }
}
void client::responseheader(std::string_view key, std::string_view value)
{
    // content-encoding
    switch (key.size())
    {
    case 19:

        if (str_casecmp(key, "Content-Disposition"))
        {
            respattachmentprocess(value);
        }
        break;
    case 17:
        if (str_casecmp(key, "Transfer-Encoding"))
        {
            std::string temp_str;
            for (unsigned int k = 0; k < value.size(); k++)
            {
                if (value[k] == ',')
                {
                    if (str_casecmp(temp_str, "chunked"))
                    {
                        page.chunked = true;
                    }
                    else if (str_casecmp(temp_str, "gzip"))
                    {
                        page.encode = 'g';
                    }
                    else if (str_casecmp(temp_str, "zstd"))
                    {
                        page.encode = 'z';
                    }
                    else if (str_casecmp(temp_str, "deflate"))
                    {
                        page.encode = 'd';
                    }
                    temp_str.clear();
                    continue;
                }
                else if (value[k] == ' ')
                {
                    continue;
                }
                temp_str.push_back(value[k]);
            }
            if (temp_str.size() > 0)
            {
                if (str_casecmp(temp_str, "chunked"))
                {
                    page.chunked = true;
                }
                else if (str_casecmp(temp_str, "gzip"))
                {
                    page.encode = 'g';
                }
                else if (str_casecmp(temp_str, "zstd"))
                {
                    page.encode = 'z';
                }
                else if (str_casecmp(temp_str, "deflate"))
                {
                    page.encode = 'd';
                }
            }
        }
        break;
    case 16:

        if (str_casecmp(key, "Content-Encoding"))
        {
            switch (value.size())
            {
            case 2:
                if (value[0] == 'b')
                {
                    // page.br=true;
                    page.encode = 'b';
                }

                break;
            case 4:
                if (value[0] == 'g')
                {
                    //  page.gzip=true;
                    page.encode = 'g';
                }
                else if (value[0] == 'z')
                {
                    //  page.zstd=true;
                    page.encode = 'z';
                }
                break;
            case 7:
                if (value[0] == 'd')
                {
                    //     page.deflate=true;
                    page.encode = 'd';
                }

                break;
            default:;
            }
        }
        break;
    case 14:
        if (str_casecmp(key, "Content-Length"))
        {
            try
            {
                page.file.size = std::stoull(std::string(value));
            }
            catch (...)
            {
                page.file.size = 0;
            }
        }
        break;
    case 12:
        if (str_casecmp(key, "Content-Type"))
        {
            respcontenttypeprocess(value);
        }
        break;
    case 10:
        if (str_casecmp(key, "Connection"))
        {
            // Keep-Alive
            if (value[0] == 'K' || value[0] == 'k')
            {
                //    if(value[1]=='e'&&value[2]=='e'){
                page.keeplive = true;
                //     }
            }
            else
            {
                page.keeplive = false;
            }
        }
        break;
    }
}
unsigned int client::get_length() { return page.file.size; }
unsigned int client::get_status() { return page.code; }
std::string client::get_status_msg() { return page.codemessage; }
std::string client::get_header() { return response_header; }
std::string client::get_tempfile() { return page.file.tempfile; }
std::map<std::string, std::string> client::get_headers() { return page.header; }
std::string client::get_type() { return page.file.type; }
client &client::add_post(std::string_view key, std::string_view value)
{
    postdata.emplace_back(key, value);
    return *this;
}
client &client::set_body(std::string_view value)
{
    page.content = value;
    return *this;
}
client &client::set_body(const std::string &value)
{
    page.content = value;
    return *this;
}
client &client::set_body(std::string &&value)
{
    page.content = std::move(value);
    return *this;
}
std::string client::get_body()
{
    if (page.istxt)
    {
        return page.content;
    }
    else
    {
        // FILE *ffp = fopen(page.file.tempfile.c_str(), "rb");
        std::unique_ptr<std::FILE, int (*)(FILE *)> ffp(fopen(page.file.tempfile.c_str(), "rb"), std::fclose);
        if (!ffp)
        {
            return "";
        }
        fseek(ffp.get(), 0, SEEK_END);
        long fsize = ftell(ffp.get());
        fseek(ffp.get(), 0, SEEK_SET);

        if (fsize < 0 || fsize > CONST_HTTP_BODY_POST_SIZE)
        {
            return "";
        }
        unsigned int nsize = static_cast<unsigned int>(fsize);

        page.content.resize(nsize);

        unsigned int nread = fread(&page.content[0], 1, nsize, ffp.get());
        page.content.resize(nread);
        // fclose(ffp);
    }
    return page.content;
}
const std::string &client::ref_body()
{
    if (page.istxt)
    {
        return page.content;
    }
    else
    {
        // FILE *ffp = fopen(page.file.tempfile.c_str(), "rb");
        std::unique_ptr<std::FILE, int (*)(FILE *)> ffp(fopen(page.file.tempfile.c_str(), "rb"), std::fclose);
        if (!ffp)
        {
            return page.content;
        }
        fseek(ffp.get(), 0, SEEK_END);
        long fsize = ftell(ffp.get());
        fseek(ffp.get(), 0, SEEK_SET);

        if (fsize < 0 || fsize > CONST_HTTP_BODY_POST_SIZE)
        {
            return page.content;
        }
        unsigned int nsize = static_cast<unsigned int>(fsize);

        page.content.resize(nsize);

        unsigned int nread = fread(&page.content[0], 1, nsize, ffp.get());
        page.content.resize(nread);
        // fclose(ffp);
    }
    return page.content;
}

http::cookie client::get_cookie() { return page.cookie; }
std::string &client::get_cookie(const std::string &cookie_key) { return page.cookie[cookie_key]; }
http::obj_val client::json() { return page.json; }
void client::respreadtocontent(const char *buffer, unsigned int buffersize)
{
    unsigned int i = readoffset;
    // unsigned int offset = buffersize - i;
    if (!page.chunked)
    {
        for (; i < buffersize; i++)
        {
            page.content.push_back(buffer[i]);
        }
        return;
    }

    while (i < buffersize)
    {
        // 首先处理跨包状态（page.padd != 0）
        if (page.padd == 3)
        {
            // chunk 数据后的 CRLF 分隔符跨包：等待消费 \n
            if (i < buffersize && buffer[i] == 0x0D)
            {
                i++;
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                    page.padd = 0;
                }
                else
                {
                    iserror = 1;
                    return;
                }
            }
            else if (i < buffersize && buffer[i] == 0x0A)
            {
                // 只有 \n，没有 \r（某些 HTTP 实现会这样）
                i++;
                page.padd = 0;
            }
            else if (i >= buffersize)
            {
                readoffset = i;
                return;
            }
            else
            {
                iserror = 1;
                return;
            }
            if (page.padd != 0)
            {
                readoffset = i;
                return;
            }
        }

        if (page.padd == 2)
        {
            // chunk size 后的 CRLF 跨包
            if (i < buffersize && buffer[i] == 0x0D)
            {
                i++;
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                    page.padd = 0;
                }
                else
                {
                    iserror = 1;
                    return;
                }
            }
            else if (i >= buffersize)
            {
                readoffset = i;
                return;
            }
            else
            {
                iserror = 1;
                return;
            }
            continue;
        }

        if (page.padd == 1)
        {
            // chunk size 后的 CRLF 跨包：等待消费 \n
            if (i < buffersize && buffer[i] == 0x0A)
            {
                i++;
                page.padd = 0;
            }
            else if (i >= buffersize)
            {
                readoffset = i;
                return;
            }
            else
            {
                iserror = 1;
                return;
            }
            continue;
        }

        // padd==4 必须优先于 page.length==0 检查（因为 padd==4 时 page.length 存储的是部分解析值，可能为 0）
        if (page.padd == 4)
        {
            // size 行跨包续接：继续解析十六进制字符
            bool size_complete = false;
            unsigned int n     = (unsigned int)page.length;
            for (; i < buffersize; i++)
            {
                if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                {
                    size_complete = true;
                    break;
                }
                if (buffer[i] >= '0' && buffer[i] <= '9')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - '0');
                }
                else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - 'A') + 10;
                }
                else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - 'a') + 10;
                }
            }
            page.length = n;

            if (!size_complete)
            {
                // 仍然不完整
                readoffset = i;
                return;
            }

            page.padd = 0;

            if (page.length == 0)
            {
                //尾部了
                page.file.size = page.content.size();
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        continue;
                    }
                    break;
                }
                readoffset = i;
                return;
            }

            //后面必须是\r\n
            if (i < buffersize && buffer[i] == 0x0D)
            {
                i++;
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                    }
                    page.padd = 1;
                    break;
                }
            }
            else
            {
                if (i < buffersize)
                {
                    iserror = 1;
                    break;
                }
                page.padd = 2;
                break;
            }
        }
        else if (page.length == 0)
        {
            //是尾部或一个块开始
            unsigned int n     = 0;
            bool size_complete = false;
            for (; i < buffersize; i++)
            {
                if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                {
                    size_complete = true;
                    break;
                }
                if (buffer[i] >= '0' && buffer[i] <= '9')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - '0');
                }
                else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - 'A') + 10;
                }
                else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                {
                    n = n << 4;
                    n = n + (unsigned char)(buffer[i] - 'a') + 10;
                }
            }
            page.length = n;

            if (!size_complete)
            {
                // size 行跨包：未读到 CRLF
                page.padd  = 4;
                readoffset = i;
                return;
            }

            if (page.length == 0)
            {
                //尾部了
                page.file.size = page.content.size();
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        continue;
                    }
                    break;
                }
                readoffset = i;
                return;
            }

            //后面必须是\r\n
            if (i < buffersize && buffer[i] == 0x0D)
            {
                i++;
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                    }
                    page.padd = 1;
                    break;
                }
            }
            else
            {
                if (i < buffersize)
                {
                    iserror = 1;
                    break;
                }
                page.padd = 2;
                break;
            }
        }

        if (page.padd == 2)
        {
            //跨包
            if (i < buffersize && buffer[i] == 0x0D)
            {
                i++;
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else
                {
                    iserror = 1;
                    return;
                }
            }
            else
            {
                iserror = 1;
                return;
            }
            page.padd = 0;
        }
        else if (page.padd == 1)
        {
            //跨包
            if (i < buffersize && buffer[i] == 0x0A)
            {
                i++;
            }
            else
            {
                iserror = 1;
                return;
            }
            page.padd = 0;
        }

        if (page.length > 0)
        {
            for (; i < buffersize; i++)
            {
                page.content.push_back(buffer[i]);
                page.length--;
                if (page.length == 0)
                {
                    break;
                }
            }
            // break 跳过了 for 循环的 i++，需要手动推进到数据之后的位置
            if (page.length == 0 && i < buffersize)
            {
                i++;
            }

            // 消费 chunk 数据后的 \r\n 分隔符
            // HTTP chunked 格式: <size>\r\n<data>\r\n
            if (page.length == 0)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        page.padd = 3;
                    }
                }
                else if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else if (i >= buffersize)
                {
                    page.padd = 3;
                }
            }
        }
        else
        {
            //防止死循环
            i++;
        }
    }
    readoffset = i;
}

void client::respreadtofile(const char *buffer, unsigned int buffersize)
{

    unsigned int i      = readoffset;
    unsigned int offset = 0;

    if (i >= buffersize)
    {
        i = buffersize;
    }
    offset = buffersize - i;
    if (offset > buffersize)
    {
        offset = 0;
    }
    if (!rawfile)
    {
        static std::atomic<unsigned long long> sequence{0};
        auto tetime = std::chrono::system_clock::now().time_since_epoch().count();
        auto randnum = sequence.fetch_add(1, std::memory_order_relaxed);

        page.file.tempfile = "c" + std::to_string(tetime) + "_" + std::to_string(randnum);
        page.file.tempfile.append("_t");

        struct stat s;
        std::string tempfilename;
        if (temppath.empty())
        {
            temppath = "./temp";
        }
        if (stat(temppath.c_str(), &s) == 0)
        {

            if (s.st_mode & S_IFDIR)
            {
                if (temppath.back() == '/')
                {
                    tempfilename = temppath;
                    tempfilename.append(page.file.tempfile);
                    page.file.tempfile = tempfilename;
                }
                else
                {
                    tempfilename = temppath;
                    tempfilename.push_back('/');
                    tempfilename.append(page.file.tempfile);
                    page.file.tempfile = tempfilename;
                }
            }
        }

        // rawfile = fopen(page.file.tempfile.c_str(), "wb");
        rawfile.reset(fopen(page.file.tempfile.c_str(), "wb"));
    }
    if (i < buffersize && rawfile)
    {
        fwrite(&buffer[i], offset, 1, rawfile.get());
    }
}
void client::respread_sse(const char *buffer, unsigned int buffersize)
{
    unsigned int i = readoffset;

    while (i < buffersize)
    {
        if (page.chunked)
        {
            // chunked 传输编码：先解码 chunk 再解析 SSE
            if (page.length == 0 && page.padd != 4)
            {
                // 解析 chunk 大小
                unsigned int n     = 0;
                bool size_complete = false;
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        size_complete = true;
                        break;
                    }
                    if (buffer[i] >= '0' && buffer[i] <= '9')
                        n = (n << 4) + (buffer[i] - '0');
                    else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                        n = (n << 4) + (buffer[i] - 'A') + 10;
                    else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                        n = (n << 4) + (buffer[i] - 'a') + 10;
                }
                page.length = n;

                if (!size_complete)
                {
                    page.padd  = 4;
                    readoffset = i;
                    return;
                }

                if (page.length == 0)
                {
                    // chunk 结束
                    for (; i < buffersize; i++)
                    {
                        if (buffer[i] != 0x0D && buffer[i] != 0x0A)
                            break;
                    }
                    readoffset = i;
                    return;
                }

                // 跳过 chunk 大小后的 \r\n（处理跨包）
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        if (i < buffersize)
                        {
                            iserror = 1;
                        }
                        page.padd = 1;
                        break;
                    }
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                        break;
                    }
                    page.padd = 2;
                    break;
                }
            }
            else if (page.padd == 4)
            {
                // size 行跨包续接
                bool size_complete = false;
                unsigned int n     = (unsigned int)page.length;
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        size_complete = true;
                        break;
                    }
                    if (buffer[i] >= '0' && buffer[i] <= '9')
                        n = (n << 4) + (buffer[i] - '0');
                    else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                        n = (n << 4) + (buffer[i] - 'A') + 10;
                    else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                        n = (n << 4) + (buffer[i] - 'a') + 10;
                }
                page.length = n;

                if (!size_complete)
                {
                    readoffset = i;
                    return;
                }

                page.padd = 0;

                if (page.length == 0)
                {
                    // chunk 结束
                    for (; i < buffersize; i++)
                    {
                        if (buffer[i] != 0x0D && buffer[i] != 0x0A)
                            break;
                    }
                    readoffset = i;
                    return;
                }

                // 跳过 chunk 大小后的 \r\n
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        if (i < buffersize)
                        {
                            iserror = 1;
                        }
                        page.padd = 1;
                        break;
                    }
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                        break;
                    }
                    page.padd = 2;
                    break;
                }
            }

            // 跨包处理：补齐上次未读完的 \r\n
            if (page.padd == 2)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        iserror = 1;
                        return;
                    }
                }
                else
                {
                    iserror = 1;
                    return;
                }
                page.padd = 0;
            }
            else if (page.padd == 1)
            {
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else
                {
                    iserror = 1;
                    return;
                }
                page.padd = 0;
            }

            // 读取 chunk 数据
            if (page.length > 0)
            {
                for (; i < buffersize && page.length > 0; i++, page.length--)
                {
                    sse_buffer.push_back(buffer[i]);

                    if (sse_buffer.size() >= 2 &&
                        sse_buffer[sse_buffer.size() - 2] == '\n' &&
                        sse_buffer[sse_buffer.size() - 1] == '\n')
                    {
                        parse_sse_event();
                        sse_buffer.clear();
                    }
                }
            }
            else
            {
                // 防止死循环
                i++;
            }

            // chunk 数据读完后跳过尾部 \r\n
            if (page.length == 0)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        page.padd = 3;
                    }
                }
                else if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else if (i >= buffersize)
                {
                    page.padd = 3;
                }
            }

            // 处理跨包：chunk 数据后的 \r\n 在下一缓冲区
            if (page.padd == 3)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                        page.padd = 0;
                    }
                }
                else if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                    page.padd = 0;
                }
                else if (i >= buffersize)
                {
                    readoffset = i;
                    return;
                }
                else
                {
                    iserror = 1;
                    return;
                }
            }
        }
        else
        {
            // 非 chunked：直接累积
            for (; i < buffersize; i++)
            {
                sse_buffer.push_back(buffer[i]);

                if (sse_buffer.size() >= 2 &&
                    sse_buffer[sse_buffer.size() - 2] == '\n' &&
                    sse_buffer[sse_buffer.size() - 1] == '\n')
                {
                    parse_sse_event();
                    sse_buffer.clear();
                }
            }
        }
    }
    readoffset = i;
}

asio::awaitable<void> client::async_respread_sse(const char *buffer, unsigned int buffersize)
{
    unsigned int i = readoffset;

    while (i < buffersize)
    {
        if (page.chunked)
        {
            // chunked 传输编码：先解码 chunk 再解析 SSE
            if (page.length == 0 && page.padd != 4)
            {
                // 解析 chunk 大小
                unsigned int n     = 0;
                bool size_complete = false;
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        size_complete = true;
                        break;
                    }
                    if (buffer[i] >= '0' && buffer[i] <= '9')
                        n = (n << 4) + (buffer[i] - '0');
                    else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                        n = (n << 4) + (buffer[i] - 'A') + 10;
                    else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                        n = (n << 4) + (buffer[i] - 'a') + 10;
                }
                page.length = n;

                if (!size_complete)
                {
                    page.padd  = 4;
                    readoffset = i;
                    co_return;
                }

                if (page.length == 0)
                {
                    // chunk 结束
                    for (; i < buffersize; i++)
                    {
                        if (buffer[i] != 0x0D && buffer[i] != 0x0A)
                            break;
                    }
                    readoffset = i;
                    co_return;
                }

                // 跳过 chunk 大小后的 \r\n（处理跨包）
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        if (i < buffersize)
                        {
                            iserror = 1;
                        }
                        page.padd = 1;
                        break;
                    }
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                        break;
                    }
                    page.padd = 2;
                    break;
                }
            }
            else if (page.padd == 4)
            {
                // size 行跨包续接
                bool size_complete = false;
                unsigned int n     = (unsigned int)page.length;
                for (; i < buffersize; i++)
                {
                    if (buffer[i] == 0x0D || buffer[i] == 0x0A)
                    {
                        size_complete = true;
                        break;
                    }
                    if (buffer[i] >= '0' && buffer[i] <= '9')
                        n = (n << 4) + (buffer[i] - '0');
                    else if (buffer[i] >= 'A' && buffer[i] <= 'F')
                        n = (n << 4) + (buffer[i] - 'A') + 10;
                    else if (buffer[i] >= 'a' && buffer[i] <= 'f')
                        n = (n << 4) + (buffer[i] - 'a') + 10;
                }
                page.length = n;

                if (!size_complete)
                {
                    readoffset = i;
                    co_return;
                }

                page.padd = 0;

                if (page.length == 0)
                {
                    // chunk 结束
                    for (; i < buffersize; i++)
                    {
                        if (buffer[i] != 0x0D && buffer[i] != 0x0A)
                            break;
                    }
                    readoffset = i;
                    co_return;
                }

                // 跳过 chunk 大小后的 \r\n
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        if (i < buffersize)
                        {
                            iserror = 1;
                        }
                        page.padd = 1;
                        break;
                    }
                }
                else
                {
                    if (i < buffersize)
                    {
                        iserror = 1;
                        break;
                    }
                    page.padd = 2;
                    break;
                }
            }

            // 跨包处理：补齐上次未读完的 \r\n
            if (page.padd == 2)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        iserror = 1;
                        co_return;
                    }
                }
                else
                {
                    iserror = 1;
                    co_return;
                }
                page.padd = 0;
            }
            else if (page.padd == 1)
            {
                if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else
                {
                    iserror = 1;
                    co_return;
                }
                page.padd = 0;
            }

            // 读取 chunk 数据
            if (page.length > 0)
            {
                for (; i < buffersize && page.length > 0; i++, page.length--)
                {
                    sse_buffer.push_back(buffer[i]);

                    if (sse_buffer.size() >= 2 &&
                        sse_buffer[sse_buffer.size() - 2] == '\n' &&
                        sse_buffer[sse_buffer.size() - 1] == '\n')
                    {
                        co_await async_parse_sse_event();
                        sse_buffer.clear();
                    }
                }
            }
            else
            {
                // 防止死循环
                i++;
            }

            // chunk 数据读完后跳过尾部 \r\n
            if (page.length == 0)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                    }
                    else
                    {
                        page.padd = 3;
                    }
                }
                else if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                }
                else if (i >= buffersize)
                {
                    page.padd = 3;
                }
            }

            // 处理跨包：chunk 数据后的 \r\n 在下一缓冲区
            if (page.padd == 3)
            {
                if (i < buffersize && buffer[i] == 0x0D)
                {
                    i++;
                    if (i < buffersize && buffer[i] == 0x0A)
                    {
                        i++;
                        page.padd = 0;
                    }
                }
                else if (i < buffersize && buffer[i] == 0x0A)
                {
                    i++;
                    page.padd = 0;
                }
                else if (i >= buffersize)
                {
                    readoffset = i;
                    co_return;
                }
                else
                {
                    iserror = 1;
                    co_return;
                }
            }
        }
        else
        {
            // 非 chunked：直接累积
            for (; i < buffersize; i++)
            {
                sse_buffer.push_back(buffer[i]);

                if (sse_buffer.size() >= 2 &&
                    sse_buffer[sse_buffer.size() - 2] == '\n' &&
                    sse_buffer[sse_buffer.size() - 1] == '\n')
                {
                    co_await async_parse_sse_event();
                    sse_buffer.clear();
                }
            }
        }
    }
    readoffset = i;
    co_return;
}

asio::awaitable<void> client::async_parse_sse_event()
{
    if (sse_buffer.size() > 5 && str_casecmp(sse_buffer.substr(0, 5), "data:"))
    {
        // 去掉尾部的 \n\n（SSE 事件边界分隔符）
        std::string data_str = sse_buffer;
        while (!data_str.empty() && (data_str.back() == '\n' || data_str.back() == '\r'))
        {
            data_str.pop_back();
        }
        if (async_on_sse_event)
        {
            co_await async_on_sse_event(data_str, weak_from_this().lock());
        }
    }
    co_return;
}

void client::parse_sse_event()
{
    if (sse_buffer.size() > 5 && str_casecmp(sse_buffer.substr(0, 5), "data:"))
    {
        // 去掉尾部的 \n\n（SSE 事件边界分隔符）
        std::string data_str = sse_buffer;
        while (!data_str.empty() && (data_str.back() == '\n' || data_str.back() == '\r'))
        {
            data_str.pop_back();
        }
        if (on_sse_event)
        {
            on_sse_event(data_str, weak_from_this().lock());
        }
    }
}

void client::finishprocess()
{
    if (rawfile)
    {
        rawfile.reset(nullptr);
        // fclose(rawfile);
        // rawfile = NULL;
    }
    // SSE 模式不进行 gzip 解压和 JSON 全量解析
    if (page.issse)
    {
        return;
    }
    if (page.encode == 'g')
    {
        std::string content;
        uncompress(page.content, content);
        page.content = std::move(content);
    }
    if (page.isjson || parsetojson == 1)
    {
        // 响应来自第三方服务器, 畸形/超大 JSON 会抛 json_parse_error;
        // 就地消化, 否则异常沿调用方协程栈上抛
        try
        {
            page.json.from_json(page.content);
            if (parsetojson == 1)
                page.isjson = true;
        }
        catch (const std::exception &)
        {
            page.json.clear();
            page.isjson = false;
        }
    }
}
bool client::process(const char *buffer, unsigned int buffersize)
{
    if (readoffset >= buffersize)
    {
        return true;
    }
    if (iserror > 0)
    {
        return true;
    }
    if (headerfinish == 0)
    {
        for (; readoffset < buffersize;)
        {
            readheaderline(buffer, buffersize);
            if (iserror > 0)
            {
                break;
            }
            if (headerfinish == 1)
            {
                page.length = 0;
                if (onheader != nullptr)
                {
                    if (onheader(buffer, readoffset, page.code))
                    {
                        return true;
                    }
                }
                break;
            }
        }
    }
    if (headerfinish == 1 && iserror == 0 && readoffset < buffersize)
    {
        // type length chunked
        if (page.issse)
        {
            respread_sse(buffer, buffersize);
        }
        else if (page.istxt)
        {
            respreadtocontent(buffer, buffersize);
        }
        else
        {
            page.length = page.length + (buffersize - readoffset);
            respreadtofile(buffer, buffersize);
            if (download_process != nullptr)
            {
                download_process(page.length, page.file.size);
            }
        }
    }
    return false;
}

asio::awaitable<bool> client::async_process(const char *buffer, unsigned int buffersize)
{
    if (readoffset >= buffersize)
    {
        co_return true;
    }
    if (iserror > 0)
    {
        co_return true;
    }
    if (headerfinish == 0)
    {
        for (; readoffset < buffersize;)
        {
            readheaderline(buffer, buffersize);
            if (iserror > 0)
            {
                break;
            }
            if (headerfinish == 1)
            {
                page.length = 0;
                if (onheader != nullptr)
                {
                    if (onheader(buffer, readoffset, page.code))
                    {
                        co_return true;
                    }
                }
                break;
            }
        }
    }
    if (headerfinish == 1 && iserror == 0 && readoffset < buffersize)
    {
        // type length chunked
        if (page.issse)
        {
            co_await async_respread_sse(buffer, buffersize);
            if (page.isend)
            {
                co_return true;
            }
        }
        else if (page.istxt)
        {
            respreadtocontent(buffer, buffersize);
        }
        else
        {
            page.length = page.length + (buffersize - readoffset);
            respreadtofile(buffer, buffersize);
            if (download_process != nullptr)
            {
                download_process(page.length, page.file.size);
            }
        }
    }
    co_return false;
}

client &client::data_type(std::string str)
{

    if (str.empty())
    {
        parsetojson = 1;
    }
    else
    {
        if (str == "json")
        {
            parsetojson = 1;
        }
    }
    return *this;
}
client &client::post_type(std::string str)
{

    if (str.empty())
    {
        header["Content-Type"] = "application/x-www-form-urlencoded";
    }
    else
    {
        header["Content-Type"] = str;
    }
    return *this;
}
client &client::save(std::string path_file)
{

    // fix prepath safe path
    if (path_file.empty())
    {
        path_file.append("./");
        if (page.file.filename.empty())
        {
            unsigned long long tetime = time((time_t *)NULL);
            page.file.filename        = std::to_string(tetime);
        }
        else
        {
            path_file.append(page.file.filename);
        }
    }

    struct stat s_f;
    if (stat(path_file.c_str(), &s_f) == 0)
    {

        if (s_f.st_mode & S_IFDIR)
        {
            if (path_file.back() == '/')
            {
                path_file.append(page.file.filename);
            }
            else
            {
                path_file.push_back('/');
                path_file.append(page.file.filename);
            }
        }
    }
    if (page.file.tempfile.size() > 0 && page.file.tempfile.size() < 138)
    {
        rename(page.file.tempfile.c_str(), path_file.c_str());
    }

    return *this;
}

// 去掉 header name / value 里的 CR / LF —— 防止业务把用户输入塞进出站请求头时，
// 攻击者用换行注入第二个 header。
static inline std::string strip_crlf(std::string s)
{
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return c == '\r' || c == '\n'; }), s.end());
    return s;
}

client &client::set_header(std::string key, std::string value)
{
    header[strip_crlf(std::move(key))] = strip_crlf(std::move(value));
    return *this;
}
client &client::add_header(std::string key, std::string value)
{
    header[strip_crlf(std::move(key))] = strip_crlf(std::move(value));
    return *this;
}
client &client::add_header(std::string vvalue)
{
    // 原实现把 0x0D('\r') 当 header 行分隔符、0x0A 跳过：攻击者传 "X: a\rY: b" 会在解析阶段
    // 就被 \r 切成两个 header。必须在解析前先清掉 \r/\n，落盘处 strip 才拦得住。
    vvalue = strip_crlf(std::move(vvalue));
    std::string key;
    std::string value;

    for (unsigned int j = 0; j < vvalue.size(); j++)
    {
        if (vvalue[j] == ':')
        {
            key = value;
            value.clear();
        }
        else
        {
            value.push_back(vvalue[j]);
        }
    }

    if (key.size() > 0 && value.size() > 0)
    {
        header[strip_crlf(std::move(key))] = strip_crlf(std::move(value));
    }

    return *this;
}
bool client::parse()
{
    if (_url.length() == 0)
    {
        return false;
    }
    unsigned int i = 0;
    for (; i < _url.length(); i++)
    {
        if (_url[i] != 0x20)
        {
            break;
        }
    }
    scheme.clear();
    host.clear();
    port.clear();
    path.clear();
    query_.clear();

    if (_url[i] == 'h' && _url[i + 1] == 't' && _url[i + 2] == 't' && _url[i + 3] == 'p' && _url[i + 4] == ':')
    {
        scheme = "http";
        isssl  = false;
        i += 5;
    }
    if (_url[i] == 'h' && _url[i + 1] == 't' && _url[i + 2] == 't' && _url[i + 3] == 'p' && _url[i + 4] == 's' &&
        _url[i + 5] == ':')
    {
        scheme = "https";
        isssl  = true;
        i += 6;
    }
    if (scheme.empty())
    {
        scheme = "http";
        isssl  = false;
    }
    for (; i < _url.length(); i++)
    {
        if (_url[i] == 0x2F)
        {
            continue;
        }
        else
        {
            break;
        }
    }

    for (; i < _url.length(); i++)
    {
        if (_url[i] == 0x2F || _url[i] == 0x3A || _url[i] == 0x3F)
        {

            break;
        }
        host.push_back(_url[i]);
    }

    if (_url[i] == 0x3A)
    {
        i++;
        for (; i < _url.length(); i++)
        {
            if (_url[i] == 0x2F)
            {
                break;
            }
            port.push_back(_url[i]);
        }
    }

    if (_url[i] == 0x3F)
    {
        path = "/";
        i++;
        for (; i < _url.length(); i++)
        {
            query_.push_back(_url[i]);
        }
    }
    else if (_url[i] != 0x2F)
    {
        path = "/";
    }
    else
    {
        for (; i < _url.length(); i++)
        {
            if (_url[i] == 0x3F)
            {
                break;
            }
            path.push_back(_url[i]);
        }

        if (_url[i] == 0x3F)
        {
            i++;
            for (; i < _url.length(); i++)
            {
                query_.push_back(_url[i]);
            }
        }
    }
    if (port.empty())
    {
        if (scheme == "https")
        {
            port = "443";
        }
        else
        {
            port = "80";
        }
    }

    transform(host.begin(), host.end(), host.begin(), ::tolower);
    return true;
}

client &client::build_query(const std::map<std::string, std::string> &param)
{
    bool isfirst = true;
    std::string tempport;
    for (auto [first, second] : param)
    {
        if (isfirst)
        {
            isfirst = false;
            if (query_.size() > 0)
            {
                query_.push_back('&');
            }
        }
        else
        {
            query_.push_back('&');
        }
        {
            tempport = url_encode(first.data(), first.size());
            query_.append(tempport);
            tempport = url_encode(second.data(), second.size());
            query_.push_back('=');
            query_.append(tempport);
        }
    }
    return *this;
}

client &client::build_query(http::obj_val param)
{
    bool isfirst = true;
    std::string tempport;
    for (auto &[first, second] : param.as_object())
    {
        if (isfirst)
        {
            isfirst = false;
            if (query_.size() > 0)
            {
                query_.push_back('&');
            }
        }
        else
        {
            query_.push_back('&');
        }
        if (!second.is_array())
        {
            tempport = first;
            tempport = url_encode(tempport.data(), tempport.size());
            query_.append(tempport);
            tempport = second.to_string();
            tempport = url_encode(tempport.data(), tempport.size());
            query_.push_back('=');

            query_.append(tempport);
        }
    }
    return *this;
}

client &client::build_query(const std::string &a)
{
    query_.append(url_encode(a.data(), a.size()));
    return *this;
}

std::string client::get_query()
{
    return query_;
}

void client::buildheader()
{
    sendcontent.str("");
    request.clear();
    std::string tempport;
    if (requesttype == 0)
    {
        request.append("GET ");
        request.append(path);
        if (!query_.empty())
        {
            request.push_back('?');
            request.append(query_);
        }
        request.append(" HTTP/1.1\r\n");
    }
    else
    {
        if (requesttype == 3)
        {
            request.append("DELETE ");
        }
        else if (requesttype > 1)
        {
            request.append("QUERY ");
        }
        else
        {
            request.append("POST ");
        }
        request.append(path);
        if (query_.empty())
        {
            request.append(" HTTP/1.1\r\n");
        }
        else
        {
            request.append("?");
            request.append(query_);
            request.append(" HTTP/1.1\r\n");
        }
    }

    request.append("Host: ");
    request.append(host);

    tempport = port;
    if (!port.empty())
    {
        if (scheme == "https")
        {

            if (port == "443")
            {
                tempport.clear();
            }
        }
        else
        {
            if (port == "80")
            {
                tempport.clear();
            }
        }
    }

    if (tempport.empty())
    {
        request.append("\r\n");
    }
    else
    {
        request.push_back(':');
        request.append(tempport);
        request.append("\r\n");
    }

    if (header.isset("User-Agent") || header.isset("user-agent"))
    {

        request.append("User-Agent: ");
        request.append(header["User-Agent"].as_string());
        request.append("\r\n");

        header.unset("User-Agent");
    }
    else
    {
        request.append("User-Agent: httpclient\r\n");
    }

    if (!header.isset("Accept") && !header.isset("accept"))
    {
        header["Accept"] = "text/html, application/xhtml+xml, application/json, application/xml;q=0.9, */*;q=0.8";
    }

    for (auto &[first, second] : header.as_object())
    {
        if (!second.is_array())
        {
            request.append(strip_crlf(first));
            request.append(": ");
            request.append(strip_crlf(second.to_string()));
            request.append("\r\n");
        }
    }
    if (!header.isset("Connection"))
    {
        request.append("Connection: close\r\n");
    }
    if (cookie.size() > 0)
    {
        request.append("Cookie: ");
        unsigned ci = 0;
        for (auto &[first, second] : cookie)
        {
            if (ci > 0)
            {
                request.append(";");
            }
            request.append(url_encode(first.data(), first.size()));
            request.append("=");
            request.append(url_encode(second.data(), second.size()));
            ci++;
        }
        request.append("\r\n");
    }

    request.append("\r\n");
    if (onrequest != nullptr)
    {
        onrequest(request);
    }
}
client &client::add_cookie(const std::string &k, const std::string &v)
{
    cookie[k] = v;
    return *this;
}
client &client::add_file(std::string filename)
{
    std::string key = "upfile[]";
    assign_file(std::move(key), std::move(filename));
    return *this;
}
client &client::add_file(std::string key, std::string filename)
{
    assign_file(std::move(key), std::move(filename));
    return *this;
}
void client::assign_file(std::string key, std::string filename)
{
    upload_file temp;
    temp.name     = key;
    temp.filename = filename;

    std::string::size_type found = filename.find_last_of('.');
    std::string extfile;
    if (found != std::string::npos)
    {
        extfile = filename.substr(found + 1);
        transform(extfile.begin(), extfile.end(), extfile.begin(), ::tolower);

        temp.type = mime_map[extfile];
        if (temp.type.empty())
        {
            temp.type = "application/octet-stream";
        }
    }
    else
    {
        temp.type = "application/octet-stream";
    }

    // FILE *f = fopen(filename.c_str(), "rb");
    std::unique_ptr<std::FILE, int (*)(FILE *)> f(fopen(filename.c_str(), "rb"), std::fclose);
    if (f)
    {
        temp.size = std::filesystem::file_size(filename);

        // fclose(f);
    }
    else
    {
        temp.size = 0;
    }

    files.emplace_back(std::move(temp));
    header["Content-Type"] = "multipart/form-data";
}
void client::buildcontent()
{

    if (!header.isset("Content-Type"))
    {
        if (files.size() == 0)
        {
            contenttype            = "application/x-www-form-urlencoded";
            header["Content-Type"] = "application/x-www-form-urlencoded";
        }
        else
        {
            contenttype = "multipart/form-data";
        }
    }
    else
    {
        contenttype = header["Content-Type"].as_string();
    }

    if (contenttype == "multipart/form-data")
    {
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<> dis(1000000, 1999999);
        unsigned int rdnum         = dis(gen);
        unsigned long long randnum = rdnum * 1000000;
        rdnum                      = dis(gen);
        randnum                    = randnum + rdnum;
        rdnum                      = time((time_t *)NULL);

        boundary = "----------paozhuhttpclient" + std::to_string(randnum) + std::to_string(rdnum);

        header["Content-Type"] = "multipart/form-data; boundary=" + boundary;
    }

    unsigned int beginpos      = 0;
    unsigned long long contentlength = 0;
    upload_file ptemp;
    // FILE *fp;
    if (str_casecmp(contenttype, "application/x-www-form-urlencoded"))
    {
        beginpos      = 0;
        contentlength = 0;
        ptemp.error   = 3;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();

        if (postdata.size() > 0)
        {
            for (auto &[first, second] : postdata)
            {
                if (beginpos > 0)
                {
                    ptemp.tempfile.push_back('&');
                }
                ptemp.tempfile.append(url_encode(first.data(), first.size()));
                ptemp.tempfile.push_back('=');
                ptemp.tempfile.append(url_encode(second.data(), second.size()));
                beginpos++;
            }
        }
        else
        {
            if (page.content.size() > 0)
            {
                ptemp.tempfile.append(page.content);
            }
        }
        contentlength = ptemp.tempfile.size();
        senddata.push_back(ptemp);
    }
    else if (str_casecmp(contenttype, "multipart/form-data"))
    {
        beginpos      = 0;
        contentlength = 0;
        ptemp.error   = 0;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();
        for (auto &[first, second] : postdata)
        {
            ptemp.error = 0;
            ptemp.tempfile.clear();
            ptemp.filename.clear();
            ptemp.name.clear();
            ptemp.size = 0;
            ptemp.type.clear();
            ptemp.tempfile.append("--");
            ptemp.tempfile.append(boundary);
            ptemp.tempfile.append("\r\n");

            ptemp.tempfile.append("Content-Disposition: form-data; name=\"");
            ptemp.tempfile.append(first);
            ptemp.tempfile.append("\"\r\n\r\n");

            ptemp.tempfile.append(second);
            ptemp.tempfile.append("\r\n");
            contentlength += ptemp.tempfile.size();
            senddata.push_back(ptemp);
        }

        if (files.size() > 0)
        {
            for (auto finfo : files)
            {
                ptemp.error = 0;
                ptemp.tempfile.clear();
                ptemp.filename.clear();
                ptemp.name.clear();
                ptemp.size = 0;
                ptemp.type.clear();
                if (finfo.size > 16384)
                {
                    ptemp.error    = 1;
                    ptemp.filename = finfo.filename;
                    ptemp.name     = finfo.name;
                    ptemp.size     = finfo.size;
                    ptemp.type     = finfo.type;

                    ptemp.tempfile.append("--");
                    ptemp.tempfile.append(boundary);
                    ptemp.tempfile.append("\r\n");

                    ptemp.tempfile.append("Content-Disposition: form-data; name=\"");
                    ptemp.tempfile.append(finfo.name);
                    ptemp.tempfile.append("\"; filename=\"");
                    ptemp.tempfile.append(finfo.filename);
                    ptemp.tempfile.append("\"\r\nContent-Type: ");
                    ptemp.tempfile.append(finfo.type);
                    ptemp.tempfile.append("\r\n\r\n");
                    contentlength += ptemp.tempfile.size() + finfo.size + 2;
                }
                else
                {
                    ptemp.error    = 0;
                    ptemp.filename = finfo.filename;
                    ptemp.name     = finfo.name;
                    ptemp.size     = finfo.size;
                    ptemp.type     = finfo.type;

                    ptemp.tempfile.append("--");
                    ptemp.tempfile.append(boundary);
                    ptemp.tempfile.append("\r\n");

                    ptemp.tempfile.append("Content-Disposition: form-data; name=\"");
                    ptemp.tempfile.append(finfo.name);
                    ptemp.tempfile.append("\"; filename=\"");
                    ptemp.tempfile.append(finfo.filename);
                    ptemp.tempfile.append("\"\r\nContent-Type: ");
                    ptemp.tempfile.append(finfo.type);
                    ptemp.tempfile.append("\r\n\r\n");
                    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(finfo.filename.c_str(), "rb"), std::fclose);
                    if (fp)
                    {
                        unsigned int n = ptemp.tempfile.size();
                        ptemp.tempfile.resize(n + ptemp.size);
                        n = fread(&ptemp.tempfile[n], 1, ptemp.size, fp.get());

                        // fclose(fp);
                    }
                    ptemp.tempfile.append("\r\n");
                    contentlength += ptemp.tempfile.size();
                }
                senddata.push_back(ptemp);
            }
        }

        ptemp.error = 0;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();

        ptemp.tempfile.append("--");
        ptemp.tempfile.append(boundary);
        ptemp.tempfile.append("--");
        ptemp.size = ptemp.tempfile.size();
        contentlength += ptemp.size;
        senddata.push_back(ptemp);
    }
    else if (str_casecmp(contenttype, "application/octet-stream"))
    {
        if (files.size() > 0)
        {
            ptemp.error = 0;
            ptemp.tempfile.clear();
            ptemp.filename.clear();
            ptemp.name.clear();
            ptemp.size = 0;
            ptemp.type.clear();

            ptemp.size = files.front().size;
            if (ptemp.size < 32768)
            {
                // fp = fopen(files.front().filename.c_str(), "rb");
                std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(files.front().filename.c_str(), "rb"), std::fclose);
                if (fp)
                {
                    ptemp.tempfile.resize(ptemp.size);
                    unsigned int n = fread(&ptemp.tempfile[0], 1, ptemp.size, fp.get());
                    ptemp.tempfile.resize(n);
                    // fclose(fp);
                }

                contentlength = ptemp.tempfile.size();
            }
            else
            {
                ptemp.error    = 2;
                ptemp.filename = files.front().filename;
                contentlength  = ptemp.size;
            }
            senddata.push_back(ptemp);
        }
        else
        {
            if (page.content.size() > 0)
            {
                ptemp.error = 0;
                ptemp.tempfile.clear();
                ptemp.filename.clear();
                ptemp.name.clear();
                ptemp.size = 0;
                ptemp.type.clear();

                ptemp.size     = page.content.size();
                ptemp.tempfile = page.content;
                contentlength  = page.content.size();
                senddata.push_back(ptemp);
            }
        }
    }
    else if (str_casecmp(contenttype, "application/json"))
    {
        ptemp.error = 0;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();

        ptemp.size     = page.content.size();
        ptemp.tempfile = page.content;
        contentlength  = page.content.size();
        senddata.push_back(ptemp);
    }
    else if (str_casecmp(contenttype, "application/xml"))
    {
        ptemp.error = 0;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();

        ptemp.size     = page.content.size();
        ptemp.tempfile = page.content;
        contentlength  = page.content.size();
        senddata.push_back(ptemp);
    }
    else if (str_casecmp(contenttype, "text/xml"))
    {
        ptemp.error = 0;
        ptemp.tempfile.clear();
        ptemp.filename.clear();
        ptemp.name.clear();
        ptemp.size = 0;
        ptemp.type.clear();

        ptemp.size     = page.content.size();
        ptemp.tempfile = page.content;
        contentlength  = page.content.size();
        senddata.push_back(ptemp);
    }
    else
    {
        if (files.size() > 0)
        {
            ptemp.error = 0;
            ptemp.tempfile.clear();
            ptemp.filename.clear();
            ptemp.name.clear();
            ptemp.size = 0;
            ptemp.type.clear();

            ptemp.size = files.front().size;
            if (ptemp.size < 32768)
            {
                // fp = fopen(files.front().filename.c_str(), "rb");
                std::unique_ptr<std::FILE, int (*)(FILE *)> fp(fopen(files.front().filename.c_str(), "rb"), std::fclose);
                if (fp)
                {
                    ptemp.tempfile.resize(ptemp.size);
                    unsigned int n = fread(&ptemp.tempfile[0], 1, ptemp.size, fp.get());
                    ptemp.tempfile.resize(n);
                    // fclose(fp);
                }
                contentlength = ptemp.tempfile.size();
            }
            else
            {
                ptemp.error    = 2;
                ptemp.filename = files.front().filename;
                contentlength  = ptemp.size;
            }
            senddata.push_back(ptemp);
        }
        else
        {
            ptemp.error = 0;
            ptemp.tempfile.clear();
            ptemp.filename.clear();
            ptemp.name.clear();
            ptemp.size = 0;
            ptemp.type.clear();

            ptemp.size     = page.content.size();
            ptemp.tempfile = page.content;
            contentlength  = page.content.size();
            senddata.push_back(ptemp);
        }
    }
    header["Content-Length"] = contentlength;
}

bool client::connect(std::string_view url, unsigned int time_out_num)
{
    requesttype = 0;
    if (url.length() < 3)
    {
        iserror   = true;
        error_msg = "url to short";
        return false;
    }
    exptime = time_out_num;
    _url    = url;
    parse();

    buildheader();

    if (exptime > 90)
    {
        exptime = 90;
    }

    if (exptime > 0)
    {
        set_timeout(exptime);
        client_context &temp_io_context = get_client_context_obj();
        try
        {
            temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
        }
        catch (const std::exception &e)
        {
            DEBUG_LOG("Exception: %s", e.what());
            error_msg = e.what();
            return false;
        }
    }

    if (scheme == "https")
    {
        return init_https_sock();
    }
    else
    {
        return init_http_sock();
    }

    return false;
}
bool client::connect()
{
    requesttype = 0;
    if (_url.length() < 3)
    {
        iserror   = true;
        error_msg = "url to short";
        return false;
    }

    buildheader();

    if (exptime > 90)
    {
        exptime = 90;
    }

    if (exptime > 0)
    {
        set_timeout(exptime);
        client_context &temp_io_context = get_client_context_obj();
        try
        {
            temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
        }
        catch (const std::exception &e)
        {
            DEBUG_LOG("Exception: %s", e.what());
            error_msg = e.what();
            return false;
        }
    }

    if (scheme == "https")
    {
        return init_https_sock();
    }
    else
    {
        return init_http_sock();
    }

    return false;
}
asio::awaitable<bool> client::async_connect(std::string_view url, unsigned int time_out_num)
{
    requesttype = 0;
    if (url.length() < 3)
    {
        iserror   = true;
        error_msg = "url to short";
        co_return false;
    }
    exptime = time_out_num;
    _url    = url;
    parse();

    buildheader();

    if (exptime > 90)
    {
        exptime = 90;
    }

    if (exptime > 0)
    {
        set_timeout(exptime);
        client_context &temp_io_context = get_client_context_obj();
        try
        {
            temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
        }
        catch (const std::exception &e)
        {
            DEBUG_LOG("Exception: %s", e.what());
            error_msg = e.what();
            co_return false;
        }
    }

    if (scheme == "https")
    {
        co_return co_await async_init_https_sock();
    }
    else
    {
        co_return co_await async_init_http_sock();
    }
    co_return false;
}
asio::awaitable<bool> client::async_connect()
{
    requesttype = 0;
    if (_url.length() < 3)
    {
        iserror   = true;
        error_msg = "url to short";
        co_return false;
    }

    buildheader();

    if (exptime > 90)
    {
        exptime = 90;
    }

    if (exptime > 0)
    {
        set_timeout(exptime);
        client_context &temp_io_context = get_client_context_obj();
        try
        {
            temp_io_context.add_timeout_list(temp_io_context.timeout_lists, shared_from_this());
        }
        catch (const std::exception &e)
        {
            DEBUG_LOG("Exception: %s", e.what());
            error_msg = e.what();
            co_return false;
        }
    }

    if (scheme == "https")
    {
        co_return co_await async_init_https_sock();
    }
    else
    {
        co_return co_await async_init_http_sock();
    }

    co_return false;
}

asio::awaitable<unsigned int> client::async_read(unsigned char *buffer_data, unsigned int buffersize)
{
    if (socket_read_lock.test_and_set())
    {
        error_msg = "Other socket read is set";
        iserror   = true;
        co_return 0;
    }
    atomic_guard guard{socket_read_lock};
    if (iserror)
    {
        co_return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = co_await sslsock->async_read_some(asio::buffer(buffer_data, buffersize), asio::use_awaitable);
        }
        else
        {
            n = co_await sock->async_read_some(asio::buffer(buffer_data, buffersize), asio::use_awaitable);
        }
        co_return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }
    socket_read_lock.clear();
    co_return 0;
}

asio::awaitable<unsigned int> client::async_read(std::string &buffer_data)
{
    if (socket_read_lock.test_and_set())
    {
        error_msg = "Other socket read is set";
        iserror   = true;
        co_return 0;
    }
    atomic_guard guard{socket_read_lock};
    if (iserror)
    {
        co_return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = co_await sslsock->async_read_some(asio::buffer(buffer_data), asio::use_awaitable);
        }
        else
        {
            n = co_await sock->async_read_some(asio::buffer(buffer_data), asio::use_awaitable);
        }
        co_return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }
    co_return 0;
}

asio::awaitable<unsigned int> client::async_write(unsigned char *send_data_p, unsigned int buffersize)
{

    if (iserror)
    {
        co_return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = co_await asio::async_write(*sslsock, asio::buffer(send_data_p, buffersize), asio::use_awaitable);
        }
        else
        {
            n = co_await asio::async_write(*sock, asio::buffer(send_data_p, buffersize), asio::use_awaitable);
        }
        co_return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }

    co_return 0;
}

asio::awaitable<unsigned int> client::async_write(std::string_view value)
{
    if (iserror)
    {
        co_return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }

    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = co_await asio::async_write(*sslsock, asio::buffer(value), asio::use_awaitable);
        }
        else
        {
            n = co_await asio::async_write(*sock, asio::buffer(value), asio::use_awaitable);
        }
        co_return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }

    co_return 0;
}

unsigned int client::write(unsigned char *send_data_p, unsigned int buffersize)
{
    if (iserror)
    {
        return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = asio::write(*sslsock, asio::buffer(send_data_p, buffersize));
        }
        else
        {
            n = asio::write(*sock, asio::buffer(send_data_p, buffersize));
        }
        return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }

    return 0;
}

unsigned int client::write(std::string_view value)
{
    if (iserror)
    {
        return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }

    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = asio::write(*sslsock, asio::buffer(value));
        }
        else
        {
            n = asio::write(*sock, asio::buffer(value));
        }
        return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }

    return 0;
}

unsigned int client::read(unsigned char *buffer_data, unsigned int buffersize)
{
    if (socket_read_lock.test_and_set())
    {
        error_msg = "Other socket read is set";
        iserror   = true;
        return 0;
    }
    atomic_guard guard{socket_read_lock};
    if (iserror)
    {
        return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = sslsock->read_some(asio::buffer(buffer_data, buffersize));
        }
        else
        {
            n = sock->read_some(asio::buffer(buffer_data, buffersize));
        }
        return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }
    return 0;
}

unsigned int client::read(std::string &buffer_data)
{
    if (socket_read_lock.test_and_set())
    {
        error_msg = "Other socket read is set";
        iserror   = true;
        return 0;
    }
    atomic_guard guard{socket_read_lock};
    if (iserror)
    {
        return 0;
    }
    if (exptime > 0)
    {
        reset_timeout();
    }
    unsigned int n = 0;
    try
    {
        if (isssl)
        {
            n = sslsock->read_some(asio::buffer(buffer_data));
        }
        else
        {
            n = sock->read_some(asio::buffer(buffer_data));
        }
        return n;
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Exception: %s", e.what());
        error_msg = e.what();
        iserror   = true;
    }
    return 0;
}

}// namespace http
