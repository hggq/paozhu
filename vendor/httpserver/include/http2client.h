#pragma once

#include "httpclient.h"

namespace http
{
struct http2response
{
    unsigned status = 0;
    std::string body;
    std::map<std::string, std::string> headers;
    http::cookie cookie;
    upload_file file;
    http::obj_val json;
    std::string error_msg;
    asio::error_code ec;
};

// Each instance owns one mutable request. Concurrent requests use separate
// instances and share their HTTP/2 transport through the executor's pool.
class http2client
{
  public:
    client &request() { return *request_; }

    asio::awaitable<http2response> get(std::string_view url)
    {
        request_->get(url);
        return async_send();
    }

    asio::awaitable<http2response> async_send()
    {
        if (request_->scheme == "https")
            request_->use_h2();
        else
            request_->use_h2c();
        return send(request_);
    }

  private:
    static asio::awaitable<http2response> send(std::shared_ptr<client> req)
    {
        co_await req->async_send();
        auto &page = req->page;
        co_return http2response{page.code, std::move(page.content), std::move(page.header),
                                std::move(page.cookie), std::move(page.file), std::move(page.json),
                                std::move(req->error_msg), req->ec};
    }
    std::shared_ptr<client> request_ = std::make_shared<client>();
};
}
