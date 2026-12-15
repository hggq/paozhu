#include "httppeer.h"
#include "testhello.h"
namespace http
{
//@urlpath(null,hello)
asio::awaitable<std::string> testhello(std::shared_ptr<httppeer> peer)
{
    peer->output = "Hello, world!";
    co_return "";
}

//@urlpath(null,hellobusy)
// this on stress test
std::string testhellobusy(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << " Hello world! 🧨 Paozhu c++ web framework ";
    std::this_thread::sleep_for(std::chrono::seconds(5));// ab -n 60 -c 30 http://127.0.0.1/hellobusy
    return "";
}

//@urlpath(null,delay/:ms)
asio::awaitable<std::string> arena_delay(std::shared_ptr<httppeer> peer)
{
    long long ms = peer->get["ms"].to_int();
    if (ms < 0) ms = 0;
    if (ms > 5000) ms = 5000;

    if (ms > 0)
    {
        auto executor       = co_await asio::this_coro::executor;
        asio::steady_timer timer(executor);
        timer.expires_after(std::chrono::milliseconds(ms));
        co_await timer.async_wait(asio::use_awaitable);
    }

    peer->type("text/plain");
    peer->output = peer->get["ms"].to_string();
    co_return "";
}


}// namespace http