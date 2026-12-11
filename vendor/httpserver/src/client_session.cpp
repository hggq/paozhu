#include "http_socket.h"
#include "http2_frame.h"
#include "client_session.h"
#include "http2_parse.h"
#include "terminal_color.h"
#include "http2_define.h"
#include "http2_huffman.h"
#include "https_brotli.h"
#include "unicode.h"
#include "directory_fun.h"
#include "http_header.h"
#include "clientdatacache.h"
#include "send_ring_queue.h"
#include "http2_sender_count_guard.h"
#include "debug_log.h"
#include "base64.h"
#include "server.h"
#include "datetime.h"
#include <algorithm>
#include <cassert>
#include <limits>

namespace http
{

// Build RFC 7540 Section 3.2.1 HTTP2-Settings header value.
// Payload must match the SETTINGS frame sent by co_send_setting().
static std::string make_h2c_switch101_response()
{
    // SETTINGS frame payload used in co_send_setting():
    // SETTINGS_MAX_CONCURRENT_STREAMS = 100
    // SETTINGS_INITIAL_WINDOW_SIZE    = 16777215
    const unsigned char settings_payload[] = {
        0x00,
        0x03,
        0x00,
        0x00,
        0x00,
        0x64,
        0x00,
        0x04,
        0x00,
        0xFF,
        0xFF,
        0xFF};

    std::string settings_value = http::base64_encode(
        reinterpret_cast<const char *>(settings_payload),
        sizeof(settings_payload),
        1);

    std::string response = "HTTP/1.1 101 Switching Protocols\r\n";
    response.append("Connection: Upgrade\r\n");
    response.append("Upgrade: h2c\r\n");
    response.append("HTTP2-Settings: ");
    response.append(settings_value);
    response.append("\r\n\r\n");
    return response;
}

client_session::client_session(asio::io_context &io_context, unsigned int idx) : strand_(asio::make_strand(io_context)), ioc_index(idx)
{
    auto &cc    = get_client_data_cache();
    _cache_data = cc.get_data_ptr();
}

client_session::~client_session()
{
    isclose = true;
    if (isssl)
    {
        if (sslsocket && sslsocket->lowest_layer().is_open())
        {
            sslsocket->lowest_layer().cancel(ec);
            sslsocket->lowest_layer().close(ec);
        }
    }
    else
    {
        if (socket && socket->is_open())
        {
            socket->cancel(ec);
            socket->close(ec);
        }
    }

    if (_cache_data != nullptr)
    {
        auto &cc = get_client_data_cache();
        cc.back_data_ptr(_cache_data);
    }

    if (send_ring_queue)
    {
        auto &cc = get_send_ring_pool();
        cc.back_cache_ptr(std::move(send_ring_queue));
        send_ring_queue = nullptr;
    }
    http2_cancel_all_pending_peers(false);
}
// read_some 已搬入 client_session.h 类内定义：省跨 TU 调用与 shared_from_this 的原子操作；
// 实测 Apple clang 的 HALO 并不并 asio awaitable 帧，h1/h2 热路径改在 server.cpp 页内直读。
asio::awaitable<bool> client_session::read_first(unsigned int &readnum)
{
    auto self = shared_from_this();
    try
    {
        if (isclose || iserror)
        {
            co_return true;
        }
        if (isssl)
        {
            readnum = co_await sslsocket->async_read_some(asio::buffer(_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, ec));
        }
        else
        {
            readnum = co_await socket->async_read_some(asio::buffer(_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, ec));
        }

        if (ec)
        {
            DEBUG_LOG("read_some exception %s", ec.message().c_str());
            for (readnum = 0; readnum < 128; readnum++)
            {
                if (ec.message()[readnum] == 0x00)
                {
                    break;
                }
                _cache_data[readnum] = ec.message()[readnum];
            }
            isclose = true;
            iserror = true;
            co_return true;
        }
        if (readnum == 0)
        {
            // 无错误却读回 0 字节，只可能是对端已关闭
            // Zero bytes without error only means the peer has closed.
            isclose = true;
            iserror = true;
            co_return true;
        }
        if (isclose || iserror)
        {
            co_return true;
        }
        co_return false;
    }
    catch (const std::exception &e)
    {

        for (readnum = 0; readnum < 128; readnum++)
        {
            if (e.what()[readnum] == 0x00)
            {
                break;
            }
            _cache_data[readnum] = e.what()[readnum];
        }
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
    co_return false;
}

asio::awaitable<bool> client_session::read_at_least(unsigned int need, unsigned int &readnum, unsigned int limit)
{
    auto self = shared_from_this();
    try
    {
        if (limit > CACHE_DATA_LENGTH)
        {
            limit = CACHE_DATA_LENGTH;
        }
        if (need > limit)
        {
            need = limit;
        }
        if (readnum >= need)
        {
            co_return false;
        }

        // readnum 每轮至少推进 1 字节，最多迭代 CACHE_DATA_LENGTH 次，不会空转
        while (readnum < need)
        {
            if (isclose || iserror)
            {
                co_return true;
            }

            std::size_t got = 0;
            if (isssl)
            {
                if (sslsocket == nullptr || !sslsocket->lowest_layer().is_open())
                {
                    isclose = true;
                    co_return true;
                }
                got = co_await sslsocket->async_read_some(asio::buffer(_cache_data + readnum, limit - readnum), asio::redirect_error(asio::use_awaitable, ec));
            }
            else
            {
                if (socket == nullptr || !socket->is_open())
                {
                    isclose = true;
                    co_return true;
                }
                got = co_await socket->async_read_some(asio::buffer(_cache_data + readnum, limit - readnum), asio::redirect_error(asio::use_awaitable, ec));
            }

            if (ec)
            {
                DEBUG_LOG("read_at_least exception %s", ec.message().c_str());
                isclose = true;
                iserror = true;
                co_return true;
            }
            if (got == 0)
            {
                // 无错误却读回 0 字节，只可能是对端已关闭
                isclose = true;
                iserror = true;
                co_return true;
            }
            readnum += static_cast<unsigned int>(got);
        }
        co_return false;
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("read_at_least std::exception %s", e.what());
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
}

asio::awaitable<bool> client_session::read_socket(unsigned int &readnum, std::string &log_item)
{
    auto self = shared_from_this();
    try
    {
        if (isclose || iserror)
        {
            co_return true;
        }
        log_item.resize(4096);
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                readnum = co_await sslsocket->async_read_some(asio::buffer(log_item), asio::redirect_error(asio::use_awaitable, ec));
            }
            else
            {
                isclose = true;
            }
        }
        else
        {
            if (socket->is_open())
            {
                readnum = co_await socket->async_read_some(asio::buffer(log_item), asio::redirect_error(asio::use_awaitable, ec));
            }
            else
            {
                isclose = true;
            }
        }

        if (ec)
        {
            DEBUG_LOG("read_some exception %s", ec.message().c_str());
            log_item.append(ec.message());
            isclose = true;
            iserror = true;
            co_return true;
        }
        if (isclose || iserror)
        {
            co_return true;
        }
        log_item.resize(readnum);
        co_return false;
    }
    catch (const std::exception &e)
    {
        log_item.append(e.what());
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
        co_return true;
    }
    co_return false;
}

std::shared_ptr<client_session> client_session::get_ptr() { return shared_from_this(); }

unsigned int client_session::send_writer(const std::string &msg, const std::shared_ptr<httppeer> &peer)
{
    if (isclose)
    {
        return 0;
    }
    if (httpv == 2)
    {
        return http2_send_content_frame(msg, peer);
    }
    try
    {
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = asio::write(*sslsocket, asio::buffer(msg));
            }
            else
            {
                isclose = true;
                return 0;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = asio::write(*socket, asio::buffer(msg));
            }
            else
            {
                isclose = true;
                return 0;
            }
        }
        return n;
    }
    catch (std::exception &)
    {
        isclose = true;
        iserror = true;
        cancel();
        return 0;
    }
}

unsigned int client_session::send_writer(std::string_view msg, const std::shared_ptr<httppeer> &peer)
{
    if (isclose)
    {
        return 0;
    }
    if (httpv == 2)
    {
        return http2_send_content_frame(msg, peer);
    }
    try
    {
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = asio::write(*sslsocket, asio::buffer(msg));
            }
            else
            {
                isclose = true;
                return 0;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = asio::write(*socket, asio::buffer(msg));
            }
            else
            {
                isclose = true;
                return 0;
            }
        }
        return n;
    }
    catch (std::exception &)
    {
        isclose = true;
        iserror = true;
        cancel();
        return 0;
    }
}

bool client_session::isopensocket()
{

    try
    {
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                return true;
            }
            else
            {
                return false;
            }
        }
        else
        {
            if (socket->is_open())
            {
                return true;
            }
            else
            {
                return false;
            }
        }
    }
    catch (std::exception &)
    {
        return false;
    }
}

asio::awaitable<bool> client_session::co_send_switch101()
{
    if (isclose)
    {
        co_return false;
    }
    try
    {
        // h2c upgrade: httpv is already flipped to 2, but this 101 still goes
        // over the same socket. Drain any queued HTTP/1 responses first so the
        // 101 cannot be inserted into an earlier response body.
        if (!http2_send_queue.empty())
        {
            co_await h1_wait_send_queue_empty();
        }
        if (isclose.load(std::memory_order_acquire))
        {
            co_return false;
        }
        std::string tempswitch = make_h2c_switch101_response();

        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                co_await asio::async_write(*sslsocket, asio::buffer(tempswitch), asio::use_awaitable);
            }
            else
            {
                isclose = true;
                co_return false;
            }
        }
        else
        {
            if (socket->is_open())
            {
                co_await asio::async_write(*socket, asio::buffer(tempswitch), asio::use_awaitable);
            }
            else
            {
                isclose = true;
                co_return false;
            }
        }
        co_return true;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
    }
    co_return false;
}

asio::awaitable<void> client_session::co_send_setting()
{
    // 本端发给对端的 SETTINGS：MAX_CONCURRENT_STREAMS(0x03)=CONST_HTTP2_MAX_CONCURRENT_STREAMS，
    // INITIAL_WINDOW_SIZE(0x04)=0xFFFFFF。
    // 承诺值和入站执行同源：超过承诺的流按流级 REFUSED_STREAM 拒绝（http2_parse.cpp），
    // CONST_HTTP2_MAX_STREAMS=2048 只是头部块未完成等异常路径的连接级兜底。
    unsigned char _recvack[] = {0x00, 0x00, 0x0C, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, CONST_HTTP2_MAX_CONCURRENT_STREAMS, 0x00, 0x04, 0x00, 0xFF, 0xFF, 0xFF};
    if (push_control_frame(_recvack, 21))
    {
        wake_ring_consumer();
    }
    co_return;
}

asio::awaitable<bool> client_session::flush_http2_send_queue(bool include_cleanup)
{
    // 有界排空：等控制帧链表和待发送 peer 列表同时空，活跃写入也计入未排空状态。
    // 消费者协程是唯一 socket 写者。
    auto drained = [this, include_cleanup]()
    {
        {
            std::lock_guard<std::mutex> lock{http2_send_control_frame_mutex};
            if (!http2_send_control_frame_list.empty()) return false;
        }
        if (http2_control_write_active.load(std::memory_order_acquire))
            return false;
        return !(include_cleanup ? http2_has_pending_peers() : http2_has_queued_peers());
    };
    // 空链表快路径：绝大多数响应到这里已经排空，省掉每响应一次 timer 构造。
    if (drained())
    {
        co_return true;
    }
    // strand_ 本身作 timer 的 executor：到期回调仍在本连接 strand 串行域内跑，
    // 不能用 strand_.context()——那是 execution_context，没有 get_executor，编不过。
    asio::steady_timer drain_timer(strand_);
    // 2 秒上限、20 毫秒粒度：本地发送队列排空通常在毫秒级；客户端停读时不无限拖住 teardown。
    for (unsigned int tick = 0; tick < 100; tick++)
    {
        // 消费者遇 isclose/iserror 会退出，环再无人排空；
        // socket 已被关同理。这几种情况立刻放弃等待，不空转满 2 秒。
        if (isclose || iserror)
        {
            co_return false;
        }
        bool sock_open = isssl ? (sslsocket && sslsocket->lowest_layer().is_open()) : (socket && socket->is_open());
        if (!sock_open)
        {
            co_return false;
        }
        if (drained())
        {
            co_return true;
        }
        drain_timer.expires_after(std::chrono::milliseconds(20));
        co_await drain_timer.async_wait(asio::use_awaitable);
    }
    // 超时仍未排空：调用方无法确认握手 SETTINGS 已经写出，不能继续进入业务帧处理。
    co_return drained();
}

asio::awaitable<void> client_session::async_send_goway(unsigned int last_stream_id, unsigned int error_code)
{
    unsigned char fr[17] = {0x00, 0x00, 0x08, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    fr[9]                = (last_stream_id >> 24) & 0x7F;
    fr[10]               = (last_stream_id >> 16) & 0xFF;
    fr[11]               = (last_stream_id >> 8) & 0xFF;
    fr[12]               = last_stream_id & 0xFF;
    fr[13]               = (error_code >> 24) & 0xFF;
    fr[14]               = (error_code >> 16) & 0xFF;
    fr[15]               = (error_code >> 8) & 0xFF;
    fr[16]               = error_code & 0xFF;
    // 先等在途响应写出再投 GOAWAY；flush 自带 2 秒预算，排不空也继续通知对端收尾。
    co_await flush_http2_send_queue();
    if (!isclose.load(std::memory_order_relaxed) && !iserror.load(std::memory_order_relaxed) &&
        push_control_frame(fr, sizeof(fr)))
    {
        wake_ring_consumer();
        // 调用方随后会 cancel()，必须等 GOAWAY 真正写出或达到排空预算。
        if (!co_await flush_http2_send_queue(false))
        {
            DEBUG_LOG("http2 goaway flush timeout last_sid=%u err=%u", last_stream_id, error_code);
        }
    }
    // 关闭冲刷：置 closing + 撤掉全部 pending peer，发送生产者在循环边界静音退出。
    http2_closing.store(true, std::memory_order_relaxed);
    http2_cancel_all_pending_peers(true);
    co_return;
}

void client_session::send_recv_setting()
{
    unsigned char _recvack[] = {0x00, 0x00, 0x00, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00};
    if (push_control_frame(_recvack, 9))
    {
        wake_ring_consumer();
    }
}

bool client_session::push_window_update_conn(unsigned int up_num)
{
    // 单帧：stream id = 0（连接级）。RFC 9113 §6.9.2：连接级窗口初值恒为 65535，
    // 且只能通过本帧改变，SETTINGS_INITIAL_WINDOW_SIZE 对它无效。
    // 增量必须是「本端真实消费掉的字节数」——每次整笔重发整个窗口目标值的话，
    // 对端连接窗口会线性增长并顶穿 2^31-1，对端只能按 FLOW_CONTROL_ERROR 断连。
    unsigned char _recvack[] = {0x00, 0x00, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    _recvack[12]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[11]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[10]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[9]              = up_num & 0xFF;

    if (!push_control_frame(_recvack, 13))
        return false;
    wake_ring_consumer();
    return true;
}

bool client_session::push_window_update_stream(unsigned int stmid, unsigned int up_num)
{
    // 单帧：stream id = stmid（流级）。只影响这一条流，不得顺带改动连接级窗口。
    unsigned char _recvack[] = {0x00, 0x00, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    _recvack[12]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[11]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[10]             = up_num & 0xFF;
    up_num                   = up_num >> 8;
    _recvack[9]              = up_num & 0xFF;

    _recvack[8] = stmid & 0xFF;
    stmid       = stmid >> 8;
    _recvack[7] = stmid & 0xFF;
    stmid       = stmid >> 8;
    _recvack[6] = stmid & 0xFF;
    stmid       = stmid >> 8;
    // RFC 9113 §6.1：流标识符最高位是保留位，发送时必须为 0
    _recvack[5] = stmid & 0x7F;

    if (!push_control_frame(_recvack, 13))
        return false;
    wake_ring_consumer();
    return true;
}

void client_session::grant_conn_window(unsigned int up_num)
{
    if (up_num == 0) return;
    push_window_update_conn(up_num);
}

bool client_session::push_rst_stream(unsigned int sid, unsigned int code,
                                     const std::shared_ptr<httppeer> &peer)
{
    if (sid == 0 || isclose.load(std::memory_order_relaxed) ||
        http2_closing.load(std::memory_order_relaxed)) return false;
    unsigned char frame[13] = {0x00, 0x00, 0x04, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    frame[5]  = static_cast<unsigned char>((sid >> 24) & 0x7F);
    frame[6]  = static_cast<unsigned char>((sid >> 16) & 0xFF);
    frame[7]  = static_cast<unsigned char>((sid >> 8) & 0xFF);
    frame[8]  = static_cast<unsigned char>(sid & 0xFF);
    frame[9]  = static_cast<unsigned char>((code >> 24) & 0xFF);
    frame[10] = static_cast<unsigned char>((code >> 16) & 0xFF);
    frame[11] = static_cast<unsigned char>((code >> 8) & 0xFF);
    frame[12] = static_cast<unsigned char>(code & 0xFF);
    if (!push_control_frame(frame, sizeof(frame), peer))
        return false;
    wake_ring_consumer();
    return true;
}

unsigned int client_session::send_writer(const unsigned char *buffer, unsigned int buffersize,
                                         const std::shared_ptr<httppeer> &peer)
{
    if (isclose)
    {
        return 0;
    }
    if (httpv == 2)
    {
        return http2_send_content_frame(std::string_view(reinterpret_cast<const char *>(buffer), buffersize), peer);
    }

    try
    {
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = asio::write(*sslsocket, asio::buffer(buffer, buffersize));
            }
            else
            {
                return 0;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = asio::write(*socket, asio::buffer(buffer, buffersize));
            }
            else
            {
                return 0;
            }
        }
        return n;
    }
    catch (std::exception &)
    {
        isclose = true;
        iserror = true;
        cancel();
        return 0;
    }
}

bool client_session::http2_send_queue_add(std::shared_ptr<httppeer> peer)
{
    if (!peer || peer->h2s().send_queued || peer->h2s().completion_done || peer->h2s().stream_is_dead ||
        peer->h2s().rst_pending || peer->isclose.load(std::memory_order_relaxed) ||
        isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        return false;

    // 先入队再置旗：push_back 抛异常时 peer 不在环里，响应协程末尾的移交判定
    // 才能看到 send_queued == false 并把它放回池子。同 strand 上没有别的协程能插进来。
    httppeer *queued = peer.get();
    http2_send_queue.push_back(std::move(peer));
    queued->h2s().send_queued = true;
    wake_ring_consumer();
    return true;
}

void client_session::wake_ring_consumer()
{
    // 有挂起的续体就投到 strand 上，不就地执行——调用方可能正持着 send_mutex，
    // 而消费者醒来第一件事就是再拿这把锁，inline 唤醒会自锁。
    // 槽空即无人等：入环/入链/WINDOW_UPDATE 每处都可以无条件调用，不需要额外旗标。
    std::unique_lock lk(wake_ring_consumer_mutex);
    if (user_code_handler_call.empty()) return;
    auto handle = std::move(user_code_handler_call.front());
    user_code_handler_call.pop_front();
    lk.unlock();
    asio::post(strand_,
               [handle = std::move(handle)]() mutable
               {
                   handle(1);
               });
}

bool client_session::plain_ring_needs_wake()
{
    // 只看原子量，不碰 send_mutex：兜底一拍补的是"发布与取续体之间丢掉的那一次唤醒"，
    // 读到偏旧的相等值，下一拍或下一次入环的无条件唤醒照样修正。
    const send_ring_cache *q = send_ring_queue.get();
    if (q != nullptr &&
        q->head_.load(std::memory_order_acquire) != q->tail_.load(std::memory_order_acquire))
    {
        return true;
    }
    // 关闭态下消费者醒来才会退出循环；半关闭一定先置过 isclose（见 async_stop），所以不单查。
    return isclose.load(std::memory_order_acquire) || iserror.load(std::memory_order_acquire);
}

void client_session::http2_mark_peer_rst(const std::shared_ptr<httppeer> &peer, unsigned int error_code)
{
    if (!peer) return;
    auto &state = peer->h2s();
    if (state.completion_done || state.rst_sent || state.rst_pending) return;
    state.rst_pending = true;
    state.rst_error_code = error_code;
    peer->is_rst_stream.store(true, std::memory_order_release);
    if (push_rst_stream(peer->stream_id, error_code, peer))
    {
        state.rst_sent = true;
        state.rst_pending = false;
    }
    else if (!isclose.load(std::memory_order_relaxed) && !http2_closing.load(std::memory_order_relaxed))
    {
        // RST 重试独立于正常 DATA 队列，死流因此不会再次成为可运行 peer。
        // 捕获 sid 快照防止 2 秒内 peer 退役-回池-被新流复用后误杀新流；
        // peer 可能经全局池挂到别的连接且分得相同 sid，身份判据须同时核 socket_session。
        const unsigned int sid = peer->stream_id;
        ++http2_rst_retry_count;
        try
        {
            asio::co_spawn(strand_,
                [self = shared_from_this(), peer, sid]() mutable -> asio::awaitable<void>
                {
                    auto &retry_state = peer->h2s();
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    asio::steady_timer timer(co_await asio::this_coro::executor);
                    try
                    {
                        // peer 身份未易主（同连接同流）才继续重试
                        while (retry_state.rst_pending && !retry_state.rst_sent &&
                               !retry_state.completion_done &&
                               peer->stream_id == sid &&
                               peer->socket_session.get() == self.get() &&
                               peer->is_rst_stream.load(std::memory_order_acquire) &&
                               !self->isclose.load(std::memory_order_relaxed) &&
                               !self->http2_closing.load(std::memory_order_relaxed))
                        {
                            if (self->push_rst_stream(sid, retry_state.rst_error_code, peer))
                            {
                                retry_state.rst_sent = true;
                                break;
                            }
                            if (std::chrono::steady_clock::now() >= deadline) break;
                            timer.expires_after(std::chrono::milliseconds(1));
                            auto [wait_ec] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
                            (void)wait_ec;
                        }
                    }
                    catch (...)
                    {
                    }
                    // peer 已被复用（同连接换流或经全局池换连接）：h2s().reset() 已清零，
                    // 不能对新流做 rst_pending 清位或 complete_active_peer
                    if (peer->stream_id == sid && peer->socket_session.get() == self.get())
                    {
                        retry_state.rst_pending = false;
                        if (!retry_state.in_batch)
                            self->http2_complete_active_peer(peer, false);
                    }
                    --self->http2_rst_retry_count;
                },
                asio::detached);
        }
        catch (...)
        {
            state.rst_pending = false;
            --http2_rst_retry_count;
        }
    }
    else state.rst_pending = false;
    wake_ring_consumer();
}

bool client_session::http2_begin_peer_refill(const std::shared_ptr<httppeer> &peer)
{
    auto &state = peer->h2s();
    if (state.refill_pending || state.refill_running || state.stream_is_dead || state.rst_pending ||
        state.completion_done || peer->isclose.load(std::memory_order_relaxed)) return false;
    state.refill_pending = true;
    return true;
}

void client_session::http2_finish_peer_refill(const std::shared_ptr<httppeer> &peer, bool ready)
{
    auto &state = peer->h2s();
    state.refill_pending = false;
    state.refill_running = false;
    if (ready && !state.stream_is_dead && !state.rst_pending && !state.completion_done &&
        !peer->isclose.load(std::memory_order_relaxed) &&
        !isclose.load(std::memory_order_relaxed) && !http2_closing.load(std::memory_order_relaxed))
    {
        wake_ring_consumer();
    }
}

void client_session::http2_complete_active_peer(const std::shared_ptr<httppeer> &peer, bool success)
{
    auto &state = peer->h2s();
    {
        // 保留锁：保护 http2_send_reserved 的 load + fetch_sub 原子归还序列
        // Retain lock: protects the atomic refund sequence (load + fetch_sub on http2_send_reserved).
        std::lock_guard<std::mutex> lock(h2_send_window_mutex);
        if (state.completion_done) return;
        // exchange 而非 load + store(0)：h2_reserve_credit 先 CAS 会话级、后 CAS 流级，
        // exchange 能读到的流级预留必已计入会话级，按其实际值归还即可。exchange 之后才
        // 落地的预留两级同额，由发送方 commit/cancel 自行冲账。load 后 store(0) 会把
        // 交错进来的新预留在流级抹掉、会话级却留着，会话窗口按差额永久漏额度。
        const auto peer_reserved = state.send_reserved.exchange(0, std::memory_order_relaxed);
        const auto reserved_now  = http2_send_reserved.load(std::memory_order_relaxed);
        if (peer_reserved > reserved_now)
        {
            // 归还量超出会话预留总额：这份预留已被别的路径冲过，钳制只防无符号回绕
            DEBUG_LOG("http2 complete peer %u refund %llu over session reserved %llu",
                      peer->stream_id,
                      static_cast<unsigned long long>(peer_reserved),
                      static_cast<unsigned long long>(reserved_now));
        }
        const auto refund = std::min<unsigned long long>(peer_reserved, reserved_now);
        if (refund != 0)
            http2_send_reserved.fetch_sub(refund, std::memory_order_relaxed);
        state.in_batch = false;
        state.completion_done = true;
        peer->isfinish = success;
    }
}

void client_session::http2_cancel_all_pending_peers(bool wake)
{
    while (!http2_send_queue.empty())
    {
        auto it = http2_send_queue.begin();
        auto peer = *it;
        http2_send_queue.erase(it);
        peer->h2s().send_queued = false;
        http2_complete_active_peer(peer, false);
    }
    if (wake) wake_ring_consumer();
}

bool client_session::http2_has_pending_peers()
{
    return !http2_send_queue.empty() ||
           http2_rst_retry_count.load(std::memory_order_acquire) > 0 ||
           http2_control_cleanup_count.load(std::memory_order_acquire) > 0;
}

bool client_session::http2_has_queued_peers()
{
    return !http2_send_queue.empty() || http2_rst_retry_count.load(std::memory_order_acquire) > 0;
}

// HTTP/2 消费者唯一挂起点，照 co_client_session_task 的续体槽模式做：登记先于复查。
// 生产者的"发布 → wake_ring_consumer"与本函数的"登记 → 复查"都串行过
// wake_ring_consumer_mutex：唤醒早于登记时，锁序把它的发布同步到复查之前，复查必见事件；
// 唤醒晚于登记时，它直接取走刚登记的续体。两条路都封死，
// 不再需要 steady_timer 兜底 tick（之前每轮挂起建定时器、入队再取消，空闲 2ms 一拍，
// HTTP/2 开销被定时器翻倍）。入队与窗口事件只发生在连接 strand 上，从批量扫描判空到
// 这里没有挂起点，插不进别的协程；且全流停等时队列恒非空，拿它当复查判据会空转，故不查。
asio::awaitable<void> client_session::http2_wait_send_event()
{
    auto self = shared_from_this();
    auto initiate = [](asio::detail::awaitable_handler<asio::any_io_executor, size_t> &&handler,
                       std::shared_ptr<client_session> in_session) mutable
    {
        {
            std::unique_lock lk(in_session->wake_ring_consumer_mutex);
            in_session->user_code_handler_call.push_back(std::move(handler));
        }
        bool has_event = in_session->http2_control_frames_ready.load(std::memory_order_acquire) ||
                         in_session->http2_rst_retry_count.load(std::memory_order_acquire) > 0 ||
                         in_session->http2_control_cleanup_count.load(std::memory_order_acquire) > 0 ||
                         in_session->http2_closing.load(std::memory_order_acquire) ||
                         in_session->isclose.load(std::memory_order_acquire) ||
                         in_session->iserror.load(std::memory_order_acquire);
        if (has_event)
        {
            in_session->wake_ring_consumer();
        }
    };
    asio::use_awaitable_t<> token;
    co_await asio::async_initiate<asio::use_awaitable_t<>, void(size_t)>(initiate, token, self);
    co_return;
}

asio::awaitable<size_t> client_session::h1_wait_send_queue_empty(asio::use_awaitable_t<> h)
{
    // 一直等到 peer 队列为空（或连接收尾）。writer 每出队一个 peer 就 wake 一次，
    // 因此这里必须循环重挂；只等一次会把「写完一条」误当成「全部写完」，随后
    // keepalive=false 的同步写提前落盘、clientpeerfun 的 stop() 把队尾整段丢掉。
    while (!http2_send_queue.empty() &&
           !http2_closing.load(std::memory_order_acquire) &&
           !isclose.load(std::memory_order_acquire) &&
           !iserror.load(std::memory_order_acquire))
    {
        auto self = shared_from_this();
        auto initiate = [](asio::detail::awaitable_handler<asio::any_io_executor, size_t> &&handler,
                           std::shared_ptr<client_session> in_session) mutable
        {
            {
                std::unique_lock lk(in_session->wake_ring_consumer_mutex);
                in_session->user_code_handler_call.push_back(std::move(handler));
            }
            // 只有队列非空才走到这里；writer 此刻正在写、不会同时挂在同一个续体槽，
            // 所以关闭旗导致的 self-wake 只会取走刚登记的 handler。入队/出队都在
            // 连接 strand 上，从上面的判空到登记之间没有挂起点，不会丢唤醒。
            bool ready = in_session->http2_closing.load(std::memory_order_acquire) ||
                         in_session->isclose.load(std::memory_order_acquire) ||
                         in_session->iserror.load(std::memory_order_acquire);
            if (ready)
            {
                in_session->wake_ring_consumer();
            }
        };
        co_await asio::async_initiate<asio::use_awaitable_t<>, void(size_t)>(initiate, h, self);
    }
    co_return http2_send_queue.size();
}

static std::int64_t h2_window_remaining(std::int64_t total_window, std::uint64_t sent_bytes)
{
    if (total_window <= 0) return total_window;
    const auto granted = static_cast<std::uint64_t>(total_window);
    if (granted >= sent_bytes)
    {
        const auto remaining = granted - sent_bytes;
        return remaining > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
                   ? std::numeric_limits<std::int64_t>::max()
                   : static_cast<std::int64_t>(remaining);
    }
    const auto deficit = sent_bytes - granted;
    if (deficit > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        return std::numeric_limits<std::int64_t>::min();
    return -static_cast<std::int64_t>(deficit);
}

static std::int64_t h2_window_visible(std::int64_t total_window,
                                      std::uint64_t sent_bytes,
                                      std::uint64_t reserved)
{
    const auto remaining = h2_window_remaining(total_window, sent_bytes);
    if (remaining <= 0) return 0;
    const auto available = static_cast<std::uint64_t>(remaining);
    if (available <= reserved) return 0;
    return static_cast<std::int64_t>(available - reserved);
}

// 两级（会话 + 流）额度预留的 CAS 重试。同步流式发送（send_body/send_chunk）会在
// ThreadPool 线程上与发送环并发，check-then-reserve 不能只靠 fetch_add——双写者各按
// 陈旧 available 全额预留会超窗，对端按 FLOW_CONTROL_ERROR 复位。CAS 保证每级预留总量
// 不超过可见额度；预留不足只回退重试（少订安全），绝不多订。
// Two-level CAS reservation: pool-thread streaming sends run concurrently with the
// ring loop, so check-then-reserve must be a compare-exchange retry, never a plain
// load + fetch_add. Under-booking is safe (retry later); over-booking breaks flow control.
unsigned long long client_session::h2_reserve_credit(const std::shared_ptr<httppeer> &peer,
                                                     unsigned long long want)
{
    unsigned long long got = 0;
    auto cur = http2_send_reserved.load(std::memory_order_relaxed);
    for (;;)
    {
        const auto conn_available = h2_window_visible(http2_send_window.load(std::memory_order_relaxed),
                                                      http2_send_totoal_bytes.load(std::memory_order_relaxed),
                                                      cur);
        got = conn_available > 0 ? std::min<unsigned long long>(want, static_cast<unsigned long long>(conn_available)) : 0;
        if (got == 0) return 0;
        const auto next = cur + got;
        if (http2_send_reserved.compare_exchange_weak(cur, next, std::memory_order_relaxed))
            break;
    }
    unsigned long long stream_got = 0;
    auto scur = peer->h2s().send_reserved.load(std::memory_order_relaxed);
    for (;;)
    {
        // completion_done 与 http2_send_queue_add 的入口闸对齐：成功路径 complete(true)
        // 只置 completion_done 不置 stream_is_dead，池线程若不查它，complete 之后仍可
        // 预留出无人提交/归还的会话级额度（exchange 已跑完，后续 complete 短路）。
        const auto stream_available = (peer->h2s().stream_is_dead ||
                                       peer->h2s().completion_done.load(std::memory_order_relaxed))
                                          ? 0
                                          : h2_window_visible(peer->h2s().send_window.load(std::memory_order_relaxed),
                                                              peer->h2s().send_totoal_bytes.load(std::memory_order_relaxed),
                                                              scur);
        stream_got = stream_available > 0 ? std::min<unsigned long long>(got, static_cast<unsigned long long>(stream_available)) : 0;
        if (stream_got == 0) break;
        const auto next = scur + stream_got;
        if (peer->h2s().send_reserved.compare_exchange_weak(scur, next, std::memory_order_relaxed))
        {
            if (stream_got != got)
                http2_send_reserved.fetch_sub(got - stream_got, std::memory_order_relaxed);
            return stream_got;
        }
    }
    // 流级不够或流已死：把会话级预留原样退回。
    http2_send_reserved.fetch_sub(got, std::memory_order_relaxed);
    return 0;
}

void client_session::h2_refund_session_reserved(unsigned long long amount)
{
    const auto reserved_now = http2_send_reserved.load(std::memory_order_relaxed);
    if (amount > reserved_now)
    {
        // 冲账大于会话预留总额：口径已经对不上，钳制只防无符号回绕
        DEBUG_LOG("http2 refund credit %llu over session reserved %llu",
                  static_cast<unsigned long long>(amount),
                  static_cast<unsigned long long>(reserved_now));
    }
    http2_send_reserved.fetch_sub(std::min<unsigned long long>(amount, reserved_now),
                                  std::memory_order_relaxed);
}

void client_session::h2_commit_send_credit(const std::shared_ptr<httppeer> &peer, unsigned long long written)
{
    if (!peer || written == 0) return;
    // strand 内串行 + atomic；total 必须先于 reserved 释放：
    // 提交瞬态只能让 visible 显得偏小（保守），不能让 strand 外的
    // 同步流式预留（h2_reserve_credit CAS 路径）读到虚增额度。
    http2_send_totoal_bytes.fetch_add(written, std::memory_order_relaxed);
    peer->h2s().send_totoal_bytes.fetch_add(written, std::memory_order_relaxed);
    const auto peer_reserved = peer->h2s().send_reserved.load(std::memory_order_relaxed);
    const auto stream_reserved = std::min<std::uint64_t>(peer_reserved, written);
    if (stream_reserved != written)
    {
        // 写出量超出该 peer 自己的预留：这段字节没在它账上足额预留过
        DEBUG_LOG("http2 commit credit peer %u reserved %llu < written %llu",
                  peer->stream_id,
                  static_cast<unsigned long long>(peer_reserved),
                  static_cast<unsigned long long>(written));
    }
    peer->h2s().send_reserved.fetch_sub(stream_reserved, std::memory_order_relaxed);
    h2_refund_session_reserved(stream_reserved);
}

bool client_session::http2_apply_initial_window_size(unsigned int size, const http2parse &parser)
{
    std::lock_guard<std::mutex> lock(h2_send_window_mutex);
    const auto old_size = remote_initial_window_size.load(std::memory_order_relaxed);
    const auto delta = static_cast<std::int64_t>(size) - static_cast<std::int64_t>(old_size);
    if (delta != 0)
    {
        // RFC 9113 §6.9.2: SETTINGS_INITIAL_WINDOW_SIZE 减小可使流窗口变负，发送方
        // 在新 WINDOW_UPDATE 前停发该流 DATA 即可，无须升级为连接级错误。
        // Delete negative-window rejection per RFC 9113 §6.9.2: reducing
        // INITIAL_WINDOW_SIZE may push a stream window below zero; the sender simply
        // stops emitting DATA on that stream until WINDOW_UPDATE catches up.
        auto valid = [delta](httppeer *peer) {
            const auto remaining = h2_window_remaining(peer->h2s().send_window.load(std::memory_order_relaxed),
                                                       peer->h2s().send_totoal_bytes.load(std::memory_order_relaxed));
            // 仅保留上限校验：delta > 0 时 remaining + delta 不得超 CONST_HTTP2_MAX_WINDOW。
            // Keep only the upper-bound check: when delta > 0, remaining + delta must stay within MAX_WINDOW.
            return !(delta > 0 && remaining > CONST_HTTP2_MAX_WINDOW - delta);
        };
        for (auto &item : parser.http_data)
            if (!item.second->h2s().stream_is_dead && !valid(item.second.get())) return false;
        for (auto &item : parser.http_data_weak)
            if (auto peer = item.second.lock(); peer && !peer->h2s().stream_is_dead && !valid(peer.get())) return false;

        auto apply = [delta](httppeer *peer) {
            if (!peer->h2s().stream_is_dead) peer->h2s().send_window.fetch_add(delta, std::memory_order_relaxed);
        };
        for (auto &item : parser.http_data) apply(item.second.get());
        for (auto &item : parser.http_data_weak)
            if (auto peer = item.second.lock()) apply(peer.get());
    }
    remote_initial_window_size.store(size, std::memory_order_relaxed);
    wake_ring_consumer();
    return true;
}

bool client_session::push_control_frame(const unsigned char *fr, unsigned int n,
                                        const std::shared_ptr<httppeer> &peer)
{
    if (!fr || n == 0 || isclose.load(std::memory_order_relaxed) ||
        iserror.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        return false;
    h2_control_frame_t item;
    item.stream_peer = peer;
    item.content.assign(fr, fr + n);
    std::lock_guard<std::mutex> lock{http2_send_control_frame_mutex};
    if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        return false;
    // 控制帧队列闸门：超过 CONST_HTTP2_CONTROL_QUEUE_MAX 说明对端在 flood
    // （PING/SETTINGS/RST 等被无脑 ACK 导致积压）。置 http2_closing 让连接
    // 后续走 GOAWAY 断连，防止 OOM。
    // Control frame queue cap: exceeding CONST_HTTP2_CONTROL_QUEUE_MAX means peer is flooding
    // (unbounded PING/SETTINGS/RST ACK backlog). Flag http2_closing so the connection
    // proceeds to GOAWAY and closes, preventing OOM.
    if (http2_send_control_frame_list.size() >= CONST_HTTP2_CONTROL_QUEUE_MAX) {
        http2_closing.store(true, std::memory_order_release);
        http2_control_frames_ready.store(true, std::memory_order_release);
        return false;
    }
    http2_send_control_frame_list.push_back(std::move(item));
    http2_control_frames_ready.store(true, std::memory_order_release);
    return true;
}

// ---- HTTP/2 控制帧与 httppeer 同步流式帧链表 ----
// 流式 DATA 分片并预留窗口后入链表，HEADERS 帧链整块入链表；发送协程优先消费控制帧。

static unsigned int h2_frame_sid(std::string_view f)
{
    return (static_cast<unsigned int>(static_cast<unsigned char>(f[5]) & 0x7F) << 24) |
           (static_cast<unsigned int>(static_cast<unsigned char>(f[6])) << 16) |
           (static_cast<unsigned int>(static_cast<unsigned char>(f[7])) << 8) |
           static_cast<unsigned int>(static_cast<unsigned char>(f[8]));
}
static unsigned int h2_frame_payload_len(std::string_view f)
{
    return (static_cast<unsigned int>(static_cast<unsigned char>(f[0])) << 16) |
           (static_cast<unsigned int>(static_cast<unsigned char>(f[1])) << 8) |
           static_cast<unsigned int>(static_cast<unsigned char>(f[2]));
}
void h2_write_data_header(char *header, unsigned int sid, unsigned char flags, unsigned int len)
{
    header[0] = static_cast<char>((len >> 16) & 0xFF);
    header[1] = static_cast<char>((len >> 8) & 0xFF);
    header[2] = static_cast<char>(len & 0xFF);
    header[3] = 0x00;
    header[4] = static_cast<char>(flags);
    header[5] = static_cast<char>((sid >> 24) & 0x7F);
    header[6] = static_cast<char>((sid >> 16) & 0xFF);
    header[7] = static_cast<char>((sid >> 8) & 0xFF);
    header[8] = static_cast<char>(sid & 0xFF);
}
std::string h2_make_data_chunk(unsigned int sid, unsigned char flags, const char *payload, unsigned int len)
{
    std::string chunk;
    chunk.resize(9 + static_cast<size_t>(len));
    h2_write_data_header(chunk.data(), sid, flags, len);
    if (len > 0)
        std::memcpy(&chunk[9], payload, len);
    return chunk;
}

void client_session::http2_mark_stream_dead(const std::shared_ptr<httppeer> &peer)
{
    if (!peer) return;
    auto &state = peer->h2s();
    if (!state.stream_is_dead)
    {
        state.stream_is_dead = true;
        // 对齐 release_peer_to_pool 的置位条件：仅当本 peer 有控制帧待清且
        // 尚未置位时才累加计数，避免与 release_peer_to_pool 先后触发时
        // http2_control_cleanup_count 被 ++ 两次但只 -- 一次的不对称泄漏。
        if (!state.control_cleanup_pending &&
            peer->h2s().control_frames_pending.load(std::memory_order_acquire) != 0)
        {
            state.control_cleanup_pending = true;
            ++http2_control_cleanup_count;
        }
        peer->isclose.store(true, std::memory_order_release);
    }
    if (!state.in_batch && !state.rst_pending)
        http2_complete_active_peer(peer, false);
    wake_ring_consumer();
}

void client_session::http2_content_stream_failed(const std::shared_ptr<httppeer> &peer, bool rst)
{
    if (!peer) return;
    if (rst && !isclose.load(std::memory_order_relaxed) && !http2_closing.load(std::memory_order_relaxed))
        http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_CANCEL);
    http2_mark_stream_dead(peer);
}

static void h2_content_fail(client_session *sess, const std::shared_ptr<httppeer> &peer, bool rst)
{
    auto self = sess->shared_from_this();
    asio::post(sess->strand_, [self = std::move(self), peer, rst]() mutable
    {
        self->http2_content_stream_failed(peer, rst);
    });
}

// 裸内容帧入链表，一次尝试：owned 非空时拷贝其存储，否则直接拷贝调用方帧头。
// 流已死 / 连接已关返回 false；链表不做容量判断。
bool client_session::http2_try_push_content_raw(std::string_view frame, std::string *owned,
                                                const std::shared_ptr<httppeer> &peer)
{
    if (!peer || frame.size() < 9 || isclose.load(std::memory_order_relaxed) ||
        http2_closing.load(std::memory_order_relaxed) || peer->h2s().stream_is_dead)
        return false;
    h2_control_frame_t item;
    item.stream_peer = peer;
    if (owned)
        item.content.assign(owned->begin(), owned->end());
    else
        item.content.assign(frame.begin(), frame.end());
    peer->h2s().control_frames_pending.fetch_add(1, std::memory_order_release);
    try
    {
        std::lock_guard<std::mutex> lock{http2_send_control_frame_mutex};
        if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed) ||
            peer->h2s().stream_is_dead)
        {
            peer->h2s().control_frames_pending.fetch_sub(1, std::memory_order_release);
            return false;
        }
        http2_send_control_frame_list.push_back(std::move(item));
        http2_control_frames_ready.store(true, std::memory_order_release);
    }
    catch (...)
    {
        peer->h2s().control_frames_pending.fetch_sub(1, std::memory_order_release);
        throw;
    }
    wake_ring_consumer();
    return true;
}

bool client_session::http2_push_content_raw_sync(std::string &&frame, const std::shared_ptr<httppeer> &peer)
{
    return http2_try_push_content_raw(frame, &frame, peer);
}

bool client_session::http2_push_content_raw_sync(const char *frame, unsigned int frame_size,
                                                 const std::shared_ptr<httppeer> &peer)
{
    return http2_try_push_content_raw(std::string_view(frame, frame_size), nullptr, peer);
}
asio::awaitable<bool> client_session::http2_push_content_raw(std::string frame,
                                                              std::shared_ptr<httppeer> peer)
{
    co_return http2_try_push_content_raw(frame, &frame, peer);
}

asio::awaitable<bool> client_session::http2_push_content_raw(const char *frame, unsigned int frame_size,
                                                              std::shared_ptr<httppeer> peer)
{
    co_return http2_try_push_content_raw(std::string_view(frame, frame_size), nullptr, peer);
}

unsigned int client_session::http2_send_content_frame(std::string_view frame,
                                                       const std::shared_ptr<httppeer> &peer)
{
    // 自保活：sync 路径入控制帧链表期间若 peer 引用断链，session 不能析构。
    // Self-preserve: keep session alive during sync control-frame enqueue loops.
    auto self = shared_from_this();
    if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        return 0;
    if (frame.size() < 9)
        return 0;
    const unsigned int sid         = h2_frame_sid(frame);
    const unsigned char ftype      = static_cast<unsigned char>(frame[3]);
    const unsigned char fflags     = static_cast<unsigned char>(frame[4]);
    const unsigned int payload_len = h2_frame_payload_len(frame);

    // HEADERS 帧链：整块入控制帧链表，不做窗口记账。
    if (ftype != 0x00)
    {
        if (!peer || peer->stream_id != sid) return 0;
        if (peer->h2s().stream_is_dead)
            return 0;
        std::string headers_frame(frame);
        if (http2_push_content_raw_sync(std::move(headers_frame), peer))
        {
            peer->h2s().headers_sent.store(true, std::memory_order_release);
            if (fflags & 0x01) peer->h2s().end_stream_queued.store(true, std::memory_order_release);
            return static_cast<unsigned int>(frame.size());
        }
        if (!peer->h2s().stream_is_dead && !isclose.load(std::memory_order_relaxed) &&
            !http2_closing.load(std::memory_order_relaxed))
            h2_content_fail(this, peer, true);
        return 0;
    }
    // DATA（含零长 END_STREAM）：payload 直入，拆片/窗口记账在 payload 函数里。
    if (frame.size() - 9 != payload_len)
        return 0;
    const auto accepted = http2_send_data_payload(peer, frame.substr(9), fflags);
    return peer && accepted == payload_len && !peer->h2s().stream_is_dead
               ? static_cast<unsigned int>(frame.size())
               : 0;
}

unsigned int client_session::http2_send_data_payload(const std::shared_ptr<httppeer> &peer,
                                                     std::string_view payload, unsigned char end_flags)
{
    if (!peer) return 0;
    const unsigned int sid = peer->stream_id;
    // 失败收尾只更新锁保护状态，session 由调用方保持存活。
    auto self = shared_from_this();
    if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        return 0;

    // 零长 DATA（END_STREAM 收尾）：不占窗口额度，整帧入链表。
    if (payload.empty())
    {
        if (peer->h2s().stream_is_dead)
            return 0;
        char header[9];
        h2_write_data_header(header, sid, end_flags, 0);
        if (!http2_push_content_raw_sync(header, sizeof(header), peer))
        {
            if (!peer->h2s().stream_is_dead && !isclose.load(std::memory_order_relaxed) &&
                !http2_closing.load(std::memory_order_relaxed))
                h2_content_fail(this, peer, true);
            return 0;
        }
        if (end_flags & 0x01) peer->h2s().end_stream_queued.store(true, std::memory_order_release);
        return 0;
    }

    // 内部用 64 位累加避免 >4GB 回绕，返回处按函数签名收窄。
    unsigned long long accepted = 0;
    size_t off            = 0;
    while (off < payload.size())
    {
        if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed) ||
            peer->h2s().stream_is_dead || peer->h2s().completion_done.load(std::memory_order_relaxed))
            return static_cast<unsigned int>(accepted);
        const unsigned int cap =
            std::min(remote_max_frame_size.load(), static_cast<unsigned int>(CONST_HTTP2_SEND_FRAME_BUF));
        const size_t want      = std::min(payload.size() - off, static_cast<size_t>(cap));
        unsigned long long got = 0;
        if (!peer->h2s().stream_is_dead)
        {
            // CAS 两级预留：本函数可从 ThreadPool 线程进入，与发送环并发（见 h2_reserve_credit）
            got = h2_reserve_credit(peer, want);
        }
        // 非阻塞：窗口不够就把已收字节数还给调用方，由它决定稍后再发；停等只在 ring loop。
        if (got == 0)
            return static_cast<unsigned int>(accepted);
        const bool last   = (off + got >= payload.size());
        std::string chunk = h2_make_data_chunk(sid, last ? end_flags : static_cast<unsigned char>(end_flags & ~0x01), payload.data() + off, static_cast<unsigned int>(got));
        if (!http2_push_content_raw_sync(std::move(chunk), peer))
        {
            const bool gone = peer->h2s().stream_is_dead || isclose.load(std::memory_order_relaxed) ||
                              http2_closing.load(std::memory_order_relaxed);
            if (!gone)
                h2_content_fail(this, peer, true);
            return static_cast<unsigned int>(accepted);
        }
        off += static_cast<size_t>(got);
        accepted += got;
        if (last && (end_flags & 0x01))
            peer->h2s().end_stream_queued.store(true, std::memory_order_release);
        time_limit.store(timeid() + 16);
    }
    return static_cast<unsigned int>(accepted);
}

asio::awaitable<unsigned int> client_session::async_http2_send_content_frame(
    std::string_view frame, std::shared_ptr<httppeer> peer)
{
    auto self = shared_from_this();
    http2_sender_count_guard count_guard(this);
    if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        co_return 0;
    if (frame.size() < 9)
        co_return 0;
    const unsigned int sid         = h2_frame_sid(frame);
    const unsigned char ftype      = static_cast<unsigned char>(frame[3]);
    const unsigned char fflags     = static_cast<unsigned char>(frame[4]);
    const unsigned int payload_len = h2_frame_payload_len(frame);

    if (ftype != 0x00)
    {
        if (!peer || peer->stream_id != sid) co_return 0;
        if (peer->h2s().stream_is_dead)
            co_return 0;
        if (co_await http2_push_content_raw(std::string(frame), peer))
        {
            peer->h2s().headers_sent.store(true, std::memory_order_release);
            if (fflags & 0x01) peer->h2s().end_stream_queued.store(true, std::memory_order_release);
            co_return static_cast<unsigned int>(frame.size());
        }
        if (!peer->h2s().stream_is_dead && !isclose.load(std::memory_order_relaxed) &&
            !http2_closing.load(std::memory_order_relaxed))
            http2_content_stream_failed(peer, true);
        co_return 0;
    }
    if (frame.size() - 9 != payload_len)
        co_return 0;
    const auto accepted = co_await async_http2_send_data_payload(peer, frame.substr(9), fflags);
    co_return peer && accepted == payload_len && !peer->h2s().stream_is_dead
                   ? static_cast<unsigned int>(frame.size())
                   : 0;
}

asio::awaitable<unsigned int> client_session::async_http2_send_data_payload(
    std::shared_ptr<httppeer> peer, std::string_view payload, unsigned char end_flags)
{
    if (!peer) co_return 0;
    const unsigned int sid = peer->stream_id;
    auto self = shared_from_this();
    http2_sender_count_guard count_guard(this);
    if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed))
        co_return 0;

    if (payload.empty())
    {
        if (peer->h2s().stream_is_dead)
            co_return 0;
        char header[9];
        h2_write_data_header(header, sid, end_flags, 0);
        if (co_await http2_push_content_raw(header, sizeof(header), peer))
        {
            if (end_flags & 0x01) peer->h2s().end_stream_queued.store(true, std::memory_order_release);
            co_return 0;
        }
        if (!peer->h2s().stream_is_dead && !isclose.load(std::memory_order_relaxed) &&
            !http2_closing.load(std::memory_order_relaxed))
            http2_content_stream_failed(peer, true);
        co_return 0;
    }

    // 内部用 64 位累加避免 >4GB 回绕，返回处按函数签名收窄。
    unsigned long long accepted = 0;
    size_t off            = 0;
    auto stall_deadline   = std::chrono::steady_clock::now() + std::chrono::seconds(CONST_HTTP2_WINDOW_STALL_TIMEOUT);
    while (off < payload.size())
    {
        if (isclose.load(std::memory_order_relaxed) || http2_closing.load(std::memory_order_relaxed) ||
            peer->h2s().stream_is_dead || peer->h2s().completion_done.load(std::memory_order_relaxed))
            co_return static_cast<unsigned int>(accepted);
        const unsigned int cap =
            std::min(remote_max_frame_size.load(), static_cast<unsigned int>(CONST_HTTP2_SEND_FRAME_BUF));
        const size_t want      = std::min(payload.size() - off, static_cast<size_t>(cap));
        unsigned long long got = 0;
        if (!peer->h2s().stream_is_dead)
        {
            // CAS 两级预留：与 ThreadPool 线程上的同步预留并发（见 h2_reserve_credit）
            got = h2_reserve_credit(peer, want);
        }
        if (got == 0)
        {
            if (std::chrono::steady_clock::now() >= stall_deadline)
            {
                http2_content_stream_failed(peer, true);
                co_return static_cast<unsigned int>(accepted);
            }
            asio::steady_timer retry(co_await asio::this_coro::executor);
            retry.expires_after(std::chrono::milliseconds(1));
            co_await retry.async_wait(asio::use_awaitable);
            continue;
        }
        const bool last   = (off + got >= payload.size());
        std::string chunk = h2_make_data_chunk(sid, last ? end_flags : static_cast<unsigned char>(end_flags & ~0x01), payload.data() + off, static_cast<unsigned int>(got));
        if (!co_await http2_push_content_raw(std::move(chunk), peer))
        {
            const bool gone = peer->h2s().stream_is_dead || isclose.load(std::memory_order_relaxed) ||
                              http2_closing.load(std::memory_order_relaxed);
            http2_content_stream_failed(peer, !gone);
            co_return static_cast<unsigned int>(accepted);
        }
        off += static_cast<size_t>(got);
        accepted += got;
        if (last && (end_flags & 0x01))
            peer->h2s().end_stream_queued.store(true, std::memory_order_release);
        stall_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(CONST_HTTP2_WINDOW_STALL_TIMEOUT);
        time_limit.store(timeid() + 16);
    }
    co_return static_cast<unsigned int>(accepted);
}

// HTTP/1 直写路径（静态文件、压缩动态、CORS、FastCGI、chunked 等）与
// ring_send_http1_loop() 共用同一 socket。HTTP/1 响应必须按请求顺序落盘：
// 若队列里有先前请求的响应在排，直写必须等它排空，否则会把后一条响应
// 插到前一条的正文字节中间（实测 8 MiB 文件在 64 KiB 边界被整条动态响应切开）。
// A direct H1 write must wait for the peer queue to drain: the queue writer owns
// the socket until the last queued response is fully written.
static asio::awaitable<void> h1_wait_direct_write_turn(client_session *session)
{
    if (session->httpv != 1 || session->http2_send_queue.empty())
    {
        co_return;
    }
    if (session->isclose.load(std::memory_order_acquire) ||
        session->iserror.load(std::memory_order_acquire) ||
        session->http2_closing.load(std::memory_order_acquire))
    {
        co_return;
    }
    co_await session->h1_wait_send_queue_empty();
    co_return;
}

asio::awaitable<unsigned int> client_session::async_send_writer(const unsigned char *buffer, unsigned int buffersize,
                                                                 std::shared_ptr<httppeer> peer)
{
    auto self = shared_from_this();
    if (isclose)
    {
        co_return 0;
    }
    if (httpv == 2)
    {
        co_return co_await async_http2_send_content_frame(
            std::string_view(reinterpret_cast<const char *>(buffer), buffersize), peer);
    }
    try
    {
        if (buffersize == 0)
        {
            co_return 0;
        }
        co_await h1_wait_direct_write_turn(this);
        if (isclose)
        {
            co_return 0;
        }
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = co_await asio::async_write(*sslsocket, asio::buffer(buffer, buffersize), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = co_await asio::async_write(*socket, asio::buffer(buffer, buffersize), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        co_return n;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
    }
    co_return 0;
}

asio::awaitable<unsigned int> client_session::async_send_writer(std::string_view msg,
                                                                 std::shared_ptr<httppeer> peer)
{
    auto self = shared_from_this();
    if (isclose)
    {
        co_return 0;
    }
    if (httpv == 2)
    {
        co_return co_await async_http2_send_content_frame(msg, peer);
    }
    try
    {
        if (msg.size() == 0)
        {
            co_return 0;
        }
        co_await h1_wait_direct_write_turn(this);
        if (isclose)
        {
            co_return 0;
        }
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = co_await asio::async_write(*sslsocket, asio::buffer(msg), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = co_await asio::async_write(*socket, asio::buffer(msg), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        co_return n;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
    }
    co_return 0;
}

asio::awaitable<unsigned int> client_session::async_send_writer(std::string_view head, std::string_view body)
{
    auto self = shared_from_this();
    if (isclose)
    {
        co_return 0;
    }
    try
    {
        if (head.size() == 0 && body.size() == 0)
        {
            co_return 0;
        }
        co_await h1_wait_direct_write_turn(this);
        if (isclose)
        {
            co_return 0;
        }
        std::array<asio::const_buffer, 2> bufs{asio::buffer(head), asio::buffer(body)};
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = co_await asio::async_write(*sslsocket, bufs, asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = co_await asio::async_write(*socket, bufs, asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        co_return n;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
    }
    co_return 0;
}

asio::awaitable<unsigned int> client_session::async_send_writer(const std::string &msg,
                                                                 std::shared_ptr<httppeer> peer)
{
    auto self = shared_from_this();
    if (isclose)
    {
        co_return 0;
    }
    if (httpv == 2)
    {
        co_return co_await async_http2_send_content_frame(msg, peer);
    }
    try
    {
        if (msg.size() == 0)
        {
            co_return 0;
        }
        co_await h1_wait_direct_write_turn(this);
        if (isclose)
        {
            co_return 0;
        }
        unsigned int n = 0;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                n = co_await asio::async_write(*sslsocket, asio::buffer(msg), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        else
        {
            if (socket->is_open())
            {
                n = co_await asio::async_write(*socket, asio::buffer(msg), asio::use_awaitable);
            }
            else
            {
                isclose = true;
            }
        }
        co_return n;
    }
    catch (...)
    {
        isclose = true;
        iserror = true;
        cancel();
    }
    co_return 0;
}

void client_session::cancel()
{
    if (isssl)
    {
        sslsocket->lowest_layer().cancel(ec);
    }
    else
    {
        socket->cancel(ec);
    }
    isclose = true;
    // 挂起中的消费者不看 socket 事件，只被入环/关闭唤醒；置完旗必须补一枪。
    wake_ring_consumer();
}

void client_session::half_stop()
{
    if (iserror)
    {
        isclose = true;
        wake_ring_consumer();
    }
}
static void drain_transport_input(asio::ip::tcp::socket::lowest_layer_type &socket)
{
    asio::error_code ec;
    socket.non_blocking(true, ec);
    if (ec)
    {
        return;
    }
    std::array<unsigned char, 4096> buffer{};
    for (unsigned int i = 0; i < 16; ++i)
    {
        const int bytes = ::recv(socket.native_handle(), reinterpret_cast<char *>(buffer.data()),
                                 static_cast<int>(buffer.size()), 0);
        if (bytes <= 0)
        {
            break;
        }
    }
}

asio::awaitable<std::string> client_session::async_stop(bool graceful)
{
    DEBUG_LOG("socket async_stop");
    std::string temp_msg;
    isclose = true;
    http2_closing.store(true, std::memory_order_relaxed);
    http2_cancel_all_pending_peers(false);
    // 唤醒挂起中的发送消费者协程，让它看到 isclose 后退出
    wake_ring_consumer();
    try
    {
        asio::error_code ec_a;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec_a);
                if (ec_a)
                {
                    temp_msg = temp_msg + ec_a.message();
                }

                if (!half_close && !graceful)
                {
                    half_close = true;
                    temp_msg   = temp_msg + " SSL_Shutdown next time";
                    temp_msg.append("\n");
                    co_return temp_msg;
                }

                asio::error_code shutdown_ec;
                try
                {
                    co_await sslsocket->async_shutdown(asio::redirect_error(asio::use_awaitable, shutdown_ec));
                }
                catch (...)
                {
                }

                if (shutdown_ec)
                {
                    temp_msg = temp_msg + " SSL_Shutdown_Error: " + shutdown_ec.message();
                }
                else
                {
                    temp_msg = temp_msg + " SSL_Shutdown end time";
                }
                if (graceful)
                {
                    drain_transport_input(sslsocket->lowest_layer());
                }
                sslsocket->lowest_layer().close(ec_a);
                if (ec_a)
                {
                    temp_msg = temp_msg + ec_a.message();
                }
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec_a);
                if (ec_a)
                {
                    temp_msg = temp_msg + ec_a.message();
                }
                if (graceful)
                {
                    asio::error_code shutdown_ec;
                    socket->shutdown(asio::ip::tcp::socket::shutdown_send, shutdown_ec);
                    drain_transport_input(*socket);
                }
                socket->close(ec_a);
                if (ec_a)
                {
                    temp_msg = temp_msg + ec_a.message();
                }
            }
        }
    }
    catch (const std::system_error &e)
    {
        iserror  = true;
        temp_msg = temp_msg + e.what();
    }
    catch (std::exception &e)
    {
        temp_msg = temp_msg + e.what();
        iserror  = true;
    }
    catch (...)
    {
        DEBUG_LOG("socket exp ");
        temp_msg = temp_msg + " exception ";
        iserror  = true;
    }
    temp_msg.append("\n");
    co_return temp_msg;
}

void client_session::stop()
{
    DEBUG_LOG("socket stop");
    isclose = true;
    // 先置原子旗让各生产者退出；随后立即取消并关闭 socket，属于中止语义。
    // HTTP/2 响应协程最迟 10 秒预算到即见旗退出。
    http2_closing.store(true, std::memory_order_relaxed);
    // 唤醒挂起中的发送消费者协程，让它看到 isclose 后退出
    wake_ring_consumer();
    try
    {
        asio::error_code ec_b;
        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec_b);
                sslsocket->lowest_layer().close(ec_b);
            }
            if (ec_b)
            {
                iserror = true;
                return;
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec_b);
                socket->close(ec_b);
            }
            if (ec_b)
            {
                iserror = true;
                return;
            }
        }
    }
    catch (const std::system_error &e)
    {
        iserror = true;
    }
    catch (std::exception &e)
    {
        iserror = true;
    }
    catch (...)
    {
        DEBUG_LOG("socket exp ");
        iserror = true;
    }
}

std::string client_session::getremoteip()
{
    if (client_ip.size() > 2)
    {
        return client_ip;
    }
    if (iserror)
    {
        return "";
    }
    asio::ip::tcp::endpoint ep;
    if (isssl)
    {
        ep = sslsocket->lowest_layer().remote_endpoint(ec);
    }
    else
    {
        ep = socket->remote_endpoint(ec);
    }
    if (ec)
    {
        iserror   = true;
        isclose   = true;
        client_ip = ec.message();

        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec);
                sslsocket->lowest_layer().close(ec);
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec);
                socket->close(ec);
            }
        }

        return "";
    }
    // getpeername 只取一次：同一次调用已经把端口带回来了，别再发一遍。
    if (client_port <= 1)
    {
        client_port = ep.port();
    }
    asio::ip::address addr = ep.address();
    if (addr.is_v6())
    {
        auto v6_addr = addr.to_v6();
        if (v6_addr.is_v4_mapped())
        {
            client_ip = asio::ip::make_address_v4(asio::ip::v4_mapped, v6_addr).to_string();
        }
        else
        {
            client_ip = v6_addr.to_string();
        }
    }
    else if (addr.is_v4())
    {
        client_ip = addr.to_v4().to_string();
    }

    return client_ip;
}

unsigned int client_session::getremoteport()
{
    if (client_port > 1)
    {
        return client_port;
    }
    if (iserror)
    {
        return 0;
    }
    asio::ip::tcp::endpoint ep;
    if (isssl)
    {
        ep = sslsocket->lowest_layer().remote_endpoint(ec);
    }
    else
    {
        ep = socket->remote_endpoint(ec);
    }

    if (ec)
    {
        iserror   = true;
        isclose   = true;
        client_ip = ec.message();

        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec);
                sslsocket->lowest_layer().close(ec);
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec);
                socket->close(ec);
            }
        }

        return 0;
    }
    client_port = ep.port();
    return client_port;
}

std::string client_session::getlocalip()
{
    if (iserror)
    {
        return "";
    }

    asio::ip::tcp::endpoint ep;
    if (isssl)
    {
        ep = sslsocket->lowest_layer().local_endpoint(ec);
    }
    else
    {
        ep = socket->local_endpoint(ec);
    }
    if (ec)
    {
        iserror = true;
        isclose = true;

        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec);
                sslsocket->lowest_layer().close(ec);
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec);
                socket->close(ec);
            }
        }

        return "";
    }

    return ep.address().to_string();
}

unsigned int client_session::getlocalport()
{
    unsigned int server_port = 0;
    if (iserror)
    {
        return 0;
    }

    asio::ip::tcp::endpoint ep;
    if (isssl)
    {
        ep = sslsocket->lowest_layer().local_endpoint(ec);
    }
    else
    {
        ep = socket->local_endpoint(ec);
    }

    if (ec)
    {
        iserror = true;
        isclose = true;

        if (isssl)
        {
            if (sslsocket->lowest_layer().is_open())
            {
                sslsocket->lowest_layer().cancel(ec);
                sslsocket->lowest_layer().close(ec);
            }
        }
        else
        {
            if (socket->is_open())
            {
                socket->cancel(ec);
                socket->close(ec);
            }
        }

        return 0;
    }
    server_port = ep.port();
    return server_port;
}

bool client_session::post_write(std::string_view msg)
{
    if (isclose || iserror || !send_ring_queue)
    {
        return false;
    }
    if (msg.size() > std::numeric_limits<unsigned int>::max())
    {
        return false;
    }

    auto *q = send_ring_queue.get();
    const unsigned long long size = static_cast<unsigned long long>(msg.size());
    unsigned long long backlog = q->bytes.load(std::memory_order_relaxed);
    for (;;)
    {
        if (backlog > 0 && (backlog > SEND_RING_BYTE_LIMIT ||
                            size > SEND_RING_BYTE_LIMIT - backlog))
        {
            send_ring_overflow_count.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (q->bytes.compare_exchange_weak(backlog, backlog + size,
                                           std::memory_order_release,
                                           std::memory_order_relaxed))
        {
            break;
        }
    }

    // 先记账再入环：帧一旦发布到环上，消费者就可能写完并做减法；若在 push 之后才累加，
    // 消费者读到的旧值会让这一帧的字节永久留在 bytes 里，累计过闸后本连接再也写不出去。
    // 关闭复查与发布共用 send_mutex：消费者若已决定在空环时退出，就不能再随后发布成功。
    // 关闭复查、帧发布、取续体三件事在同一个临界区里做完：
    // 消费者那边是"先登记续体、再复查环空"，所以它后登记则这里取得续体，
    // 它先复查则这里刚发布的帧会被它看到——入环唤醒不需要内存序推理，也不会丢。
    // 锁内只 post 不 inline 执行，消费者醒来再拿这把锁才不会自锁。
    {
        std::unique_lock lk(q->send_mutex);
        if (isclose || iserror)
        {
            lk.unlock();
            q->bytes.fetch_sub(size, std::memory_order_relaxed);
            return false;
        }
        if (!q->push_locked(reinterpret_cast<const unsigned char *>(msg.data()),
                            static_cast<unsigned int>(size)))
        {
            lk.unlock();
            q->bytes.fetch_sub(size, std::memory_order_relaxed);
            send_ring_overflow_count.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        wake_ring_consumer();
    }
    return true;
}

bool client_session::post_write(const unsigned char *buf, std::size_t len)
{
    if (isclose || iserror || !buf || len > std::numeric_limits<unsigned int>::max())
        return false;
    return post_write(std::string_view(reinterpret_cast<const char *>(buf), len));
}

}// namespace http
