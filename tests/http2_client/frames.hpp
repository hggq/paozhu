#pragma once

#include <asio/experimental/awaitable_operators.hpp>

inline asio::awaitable<void> test_frames(const std::string &origin)
{
    using namespace asio::experimental::awaitable_operators;
    http::client client;
    client.use_h2c();
    if (!co_await client.async_connect(origin))
        throw std::runtime_error("h2c connect failed: " + client.error_msg);

    auto large = client.create_stream();
    auto small = client.create_stream();
    large.post("/large").set_body(std::string(131072, 'L'));
    small.post("/small").set_body(std::string(32768, 'S'));
    co_await (large.async_send() && small.async_send());
    if (large.ec || small.ec || large.page.content != "large" || small.page.content != "small")
        throw std::runtime_error("flow-controlled upload failed");

    auto events = client.create_stream();
    events.get("/events");
    std::vector<std::string> received;
    events.request().async_on_sse_event = [&](std::string &data, std::shared_ptr<http::client>) -> asio::awaitable<void> {
        if (received.empty())
        {
            auto other = client.create_stream();
            other.get("/release");
            co_await other.async_send();
            if (other.ec || other.page.content != "release")
                throw std::runtime_error("unrelated response blocked");
        }
        received.push_back(data);
    };
    co_await events.async_send();
    std::vector<std::string> expected(4, "data: " + std::string(16376, 'x'));
    expected.back().pop_back();
    if (events.ec || received != expected)
        throw std::runtime_error("SSE consumer lost data");

    auto blocked = client.create_stream();
    blocked.post("/cancel").set_body(std::string("blocked"));
    auto cancel = [&]() -> asio::awaitable<void> {
        auto gate = client.create_stream();
        gate.get("/gate");
        co_await gate.async_send();
        blocked.cancel();
        if (gate.ec || gate.page.content != "cancel")
            throw std::runtime_error("cancel trigger failed");
    };
    co_await (blocked.async_send() && cancel());
    if (blocked.ec != asio::error::operation_aborted)
        throw std::runtime_error("blocked upload was not cancelled");

    auto last = client.create_stream();
    last.get("/done");
    co_await last.async_send();
    if (last.ec || last.page.content != "done")
        throw std::runtime_error("connection lost after cancellation");
}
