#include <datetime.h>
#include <array>
#include <string>
#include <zlib.h>
#include <functional>
#include <cstring>
#include <mutex>
#include <unordered_set>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include "version.h"
#include "terminal_color.h"
#include "cost_define.h"
#include "atomic_count.h"
#include "sendqueue.h"
#include "http_socket.h"
#include "client_session.h"
#include "mqtt_frame.h"
#include "mqtt_session.h"
#include "mqtt_broker.h"
#include "mqtt_api.h"
#include "mqtt_method_reg.hpp"
#include "http2_parse.h"
#include "http_mime.h"
#include "http2_define.h"
#include "http_domain.h"
#include "server.h"
#include "pool_step.h"
#include "http2_huffman.h"
#include "http_parse.h"
#include "serverconfig.h"
#include "httppeer.h"
#include "router.h"
#include "pzcache.h"
#include "http2_flow.h"
#include "directory_fun.h"
#include "https_brotli.h"
#include "gzip.h"
#include "http1_send_queue_pool.h"
#include "static_mem_cache.hpp"
#include "http2_sender_count_guard.h"
#include "unicode.h"
#include "httphook.h"
#include "func.h"

#include <cerrno>
#include <stdexcept>
#include <filesystem>
#include <optional>

#include "orm_conn_pool.h"
#include "orm_connect_mar.h"

#include "autocontrolmethod.hpp"
#include "reghttpmethod.hpp"
#include "reghttpmethod_pre.hpp"
#include "resident_stop.h"
#include "regviewmethod.hpp"
#include "autorestfulpaths.hpp"
#include "client_context.h"
#ifdef ENABLE_REDIS
#include "pzredis_config.h"
#include "redis_pool.h"
#endif
#ifdef ENABLE_REDIS_CLIENT
#include "redis_subpub_reg.h"
#include "redis_regmethod.hpp"
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
#include "websockets_config.h"
#include "ws_subpub_reg.h"
#include "ws_client_regmethod.hpp"
#endif
#ifdef ENABLE_SOCKETS_CLIENT
#include "sockets_config.h"
#include "sock_subpub_reg.h"
#include "sock_client_regmethod.hpp"
#endif
#ifdef ENABLE_MQTT_CLIENT
#include "mqtt_config.h"
#include "mqtt_subpub_reg.h"
#include "mqtt_client_regmethod.hpp"
#endif
#include "fastcgi.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif
#include "pz_fileio.h"

#include <openssl/ssl.h>
#include "server_localvar.h"
#include "debug_log.h"
#include "websockets_callback.h"
#include "websockets_method_reg.hpp"
#include "ws_handshake.h"
#include "ws_parser.h"

#include "rpc_parse.h"
#include "sockets_method_reg.hpp"
#include "get_rss_memory.h"

#include "acme_config.h"
#include "acme_client.h"
#include "acme_crypto.hpp"
#include "acme_run.h"

namespace fs = std::filesystem;

namespace http
{

httpserver &get_server_app()
{
    static httpserver instance;
    return instance;
}

// 间隔任务的实际登记口是路由 frametasks_timeloop（注册点在 controller/src/serverwatch.cpp，
// router 按名字找它）：它自己往 clientlooptasks 里 push，
// 帧循环按 timeloop_num 拍数把它转交 clientrunpool.addclient()（linktype==7 → timetasks_run）。
// 这个自由函数没有调用点，注释掉以免被当成入口误用。
// void add_server_timetask(std::size_t keyname, std::shared_ptr<httppeer> peer)
// {
//     get_server_app().clientlooptasks.push_back({keyname, peer});
// }

// HEAD 响应在 HEADERS 上直接结束流：没有正文，后续不会也不应该再补 DATA/END_STREAM。
// Head responses end the stream on HEADERS: there is no body, and nothing may append
// DATA/END_STREAM afterwards.
// 撤流：先摘正常发送队列，再由独立 RST 路径决定控制帧重试和完成通知。
asio::awaitable<void> httpserver::http2_abort_stream(std::shared_ptr<httppeer> &peer, unsigned int /*sid*/)
{
    auto &sess = peer->socket_session;
    sess->http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_CANCEL);
    sess->http2_mark_stream_dead(peer);
    co_return;
}

// 大文件 Range 定位：fseek 的 long 在 Windows 上只有 32 位，>2GB 会定位错。
static int pz_fseek64(std::FILE *fp, unsigned long long pos)
{
#ifdef _WIN32
    return _fseeki64(fp, static_cast<__int64>(pos), SEEK_SET);
#else
    return fseeko(fp, static_cast<off_t>(pos), SEEK_SET);
#endif
}
static constexpr auto CONST_HTTP2_FILE_FAST_READ_INTERVAL = std::chrono::microseconds(200);

static unsigned int http2_control_frame_stream_id(std::string_view frame)
{
    return (static_cast<unsigned int>(static_cast<unsigned char>(frame[5]) & 0x7F) << 24) |
           (static_cast<unsigned int>(static_cast<unsigned char>(frame[6])) << 16) |
           (static_cast<unsigned int>(static_cast<unsigned char>(frame[7])) << 8) |
           static_cast<unsigned char>(frame[8]);
}

// 一枚控制帧链表条目实际占用多少连接窗口额度。预留只在 DATA 帧的 payload 上发生（流式的
// async_http2_send_data_payload 与发送环 batch 预留两处），HEADERS 帧走
// async_http2_send_content_frame 的非 DATA 分支直接入链表，从不占额度，所以这里只对 0x00 计费。
static unsigned long long http2_frame_reserved_credit(std::string_view frame)
{
    if (frame.size() < 9 || static_cast<unsigned char>(frame[3]) != 0x00)
        return 0;
    return (static_cast<unsigned long long>(static_cast<unsigned char>(frame[0])) << 16) |
           (static_cast<unsigned long long>(static_cast<unsigned char>(frame[1])) << 8) |
           static_cast<unsigned char>(frame[2]);
}

constexpr std::size_t H2_BATCH_MAX = H2_BATCH_MAX_SIZE;
 
// 本轮被拉进控制帧批次的 peer：pending 递减、写出冲账、异常补清都走这同一组栈上状态。
struct h2_control_batch
{
    std::array<std::shared_ptr<httppeer>, H2_BATCH_MAX> peers{};
    std::array<unsigned long long, H2_BATCH_MAX> written{};
    std::array<bool, H2_BATCH_MAX> pending_counted{};
    // 本轮被丢弃的控制帧仍占着会话窗口额度，攒起来在链表锁放开后一次性冲账。
    unsigned long long drop_credit = 0;

    // 每轮收集开始时清计数；peers 由写出分支或 abandon 清空。
    void restart()
    {
        written.fill(0);
        pending_counted.fill(false);
        drop_credit = 0;
    }

    // 已 enter_send_batch 却没走到成功路径递减/退批的 peer 的补清；pending_counted
    // 防与成功路径重复。正常退出时 peers 已清空，这里退化为空转。
    void abandon(client_session &peer_session)
    {
        for (std::size_t i = 0; i < peers.size(); ++i)
        {
            const auto &peer = peers[i];
            if (!peer || !peer->h2s().in_batch) continue;
            if (!pending_counted[i]) peer->consume_control_frame();
            peer->leave_send_batch();
            peer_session.http2_complete_active_peer(peer, false);
        }
        peers.fill({});
    }
};

// 帧预算按 peer 均摊，向上取整到偶数枚；out[i] 为第 i 个 peer 的帧配额。
static void h2_distribute_frames(std::size_t n_peers, unsigned int budget, unsigned char out[])
{
    unsigned int remaining = budget;
    for (std::size_t i = 0; i < n_peers; ++i)
    {
        const unsigned int remaining_peers = static_cast<unsigned int>(n_peers - i);
        unsigned int frames = (remaining + remaining_peers - 1) / remaining_peers;
        if ((frames & 1U) != 0) ++frames;
        // 奇偶钳制在 budget 为奇数时会让 frames 超出 remaining，无钳制则 unsigned 回绕；
        // 当前调用方（H2_BATCH_MAX*2）恒为偶数，这里只兜底不变量被改坏的情况。
        if (frames > remaining) frames = remaining;
        out[i] = static_cast<unsigned char>(frames);
        remaining -= frames;
    }
}

// 按 9 字节帧头里的 3 字节大端长度逐帧步进，数出一段拼接 blob 的帧数。
static unsigned int h2_count_frames(std::string_view blob)
{
    unsigned int frames = 0;
    std::size_t offset = 0;
    // blob 由 9 字节帧头 + 长度的完整帧拼成；不足一个帧头的尾部直接丢弃，
    // 不读 offset+1/+2，防止截断 blob 越界。
    while (offset + 9 <= blob.size())
    {
        const auto length = (static_cast<std::size_t>(static_cast<unsigned char>(blob[offset])) << 16) |
                            (static_cast<std::size_t>(static_cast<unsigned char>(blob[offset + 1])) << 8) |
                            static_cast<std::size_t>(static_cast<unsigned char>(blob[offset + 2]));
        offset += 9 + length;
        ++frames;
    }
    return frames;
}

static bool http2_clear_control_stream_indexes(const std::shared_ptr<client_session> &peer_session,
                                              const std::shared_ptr<http2parse> &parser)
{
    if (!parser || peer_session->http2_control_cleanup_count.load(std::memory_order_acquire) == 0)
        return false;
    {
        std::lock_guard<std::mutex> control_lock(peer_session->http2_send_control_frame_mutex);
        if (!peer_session->http2_send_control_frame_list.empty() ||
            peer_session->http2_control_write_active.load(std::memory_order_acquire)) return false;
    }
    bool cleaned = false;
    for (auto it = parser->http_data.begin(); it != parser->http_data.end();)
    {
        const auto &peer = it->second;
        if (peer->h2s().control_cleanup_pending &&
            peer->h2s().control_frames_pending.load(std::memory_order_acquire) == 0)
        {
            peer->clear_control_cleanup_pending();
            assert(peer_session->http2_control_cleanup_count.load(std::memory_order_relaxed) > 0);
            --peer_session->http2_control_cleanup_count;
            it = parser->http_data.erase(it);
            cleaned = true;
        }
        else ++it;
    }
    for (auto it = parser->http_data_weak.begin(); it != parser->http_data_weak.end();)
    {
        auto peer = it->second.lock();
        if (!peer)
        {
            // 池复用架构下正常流完成已由 release_peer_to_pool 主动 erase weak 条目；
            // 这里仅兜底异常丢弃场景，极少触发。
            it = parser->http_data_weak.erase(it);
            cleaned = true;
            continue;
        }
        if (peer->h2s().control_cleanup_pending &&
            peer->h2s().control_frames_pending.load(std::memory_order_acquire) == 0)
        {
            peer->clear_control_cleanup_pending();
            assert(peer_session->http2_control_cleanup_count.load(std::memory_order_relaxed) > 0);
            --peer_session->http2_control_cleanup_count;
            it = parser->http_data_weak.erase(it);
            cleaned = true;
        }
        else ++it;
    }
    return cleaned;
}

// 死流索引清扫的统一时机判断：本轮没拉到帧（idle）就立即清并归零计数；干到活的轮每
// 10 轮清一次。返回 true = 确实清掉了条目。
static bool http2_sweep_control_indexes(const std::shared_ptr<client_session> &peer_session,
                                        const std::shared_ptr<http2parse> &parser,
                                        unsigned int &cleanup_tick, bool idle)
{
    if (!idle && ++cleanup_tick < 10) return false;
    cleanup_tick = 0;
    return http2_clear_control_stream_indexes(peer_session, parser);
}

static void http2_shutdown_control_frames(const std::shared_ptr<client_session> &peer_session,
                                const std::shared_ptr<http2parse> &parser)
{
    peer_session->http2_closing.store(true, std::memory_order_release);
    peer_session->isclose.store(true, std::memory_order_release);
    // complete 要拿窗口锁，链表锁内不嵌套调用；收账后出锁统一做
    std::vector<std::shared_ptr<httppeer>> dead_peers;
    std::unique_lock<std::mutex> control_lock(peer_session->http2_send_control_frame_mutex);
    while (!peer_session->http2_send_control_frame_list.empty())
    {
        auto it = peer_session->http2_send_control_frame_list.begin();
        auto peer = it->stream_peer.lock();
        const auto frame_view = std::string_view(
            reinterpret_cast<const char *>(it->content.data()), it->content.size());
        const unsigned int frame_stream_id = frame_view.size() >= 9
            ? http2_control_frame_stream_id(frame_view) : 0;
        const bool stream_frame = frame_stream_id != 0 &&
            (static_cast<unsigned char>(frame_view[3]) == 0x00 ||
             static_cast<unsigned char>(frame_view[3]) == 0x01);
        if (peer && (peer->socket_session.get() != peer_session.get() ||
                     peer->stream_id != frame_stream_id))
        {
            if (stream_frame) peer->consume_control_frame();
            peer_session->http2_send_control_frame_list.erase(it);
            continue;
        }
        if (peer && stream_frame)
        {
            peer->consume_control_frame();
            dead_peers.push_back(peer);
        }
        peer_session->http2_send_control_frame_list.erase(it);
    }
    peer_session->http2_control_write_active.store(false, std::memory_order_release);
    peer_session->http2_control_frames_ready.store(false, std::memory_order_release);
    control_lock.unlock();
    for (const auto &dead_peer : dead_peers)
        peer_session->http2_complete_active_peer(dead_peer, false);
    http2_clear_control_stream_indexes(peer_session, parser);
}

// 补读作业经 co_pool_run_bool 丢到协程线程池执行，不在连接 strand 上，所以它能碰的状态是
// 刻意收窄到两样：peer 的原子 isclose，和 peer->output 这一块缓冲区。发送环靠
// refill_pending/refill_running 跳过正在补读的 peer（下面 ring 循环里的 state.refill_running
// 判断）才把 output 的所有权让出来，这份独占只覆盖 output 一个字段：h2send 的
// refill_running / refill_pending / in_batch / send_pos / send_reserved 都是 strand 独占状态，
// 在这里读写就是和 ring 协程数据竞争；它们的复位统一在
// http2_refill_peer_file 协程（跑在 strand 上）里由 http2_finish_peer_refill 完成。
struct h2_file_read_job
{
    std::FILE *fp;
    unsigned long long offset;
    std::size_t want;

    bool operator()(std::shared_ptr<httppeer> &task_peer) const
    {
        if (task_peer->isclose.load(std::memory_order_relaxed)) return false;
        auto &out = task_peer->output;
        out.resize(want);
        if (pz_fseek64(fp, offset) != 0) return false;
        std::size_t done = 0;
        while (done < out.size())
        {
            const auto n = std::fread(out.data() + done, 1, out.size() - done, fp);
            if (n == 0) break;
            done += n;
        }
        return done == out.size();
    }
};

asio::awaitable<void> httpserver::http2_refill_peer_file(std::shared_ptr<httppeer> peer,
                                                         std::shared_ptr<client_session> peer_session)
{
    bool ready = false;
    try
    {
        auto &file = *peer->h2file;
        const auto read_now = std::chrono::steady_clock::now();
        if (file.last_read_time.time_since_epoch().count() != 0 &&
            read_now - file.last_read_time < CONST_HTTP2_FILE_FAST_READ_INTERVAL)
            file.read_size = std::min(httppeer::h2_file_state_t::MAX_READ_SIZE, file.read_size * 2);
        const auto offset = file.offset;
        const auto file_remaining = file.remaining;
        const auto want = static_cast<std::size_t>(std::min<unsigned long long>(file_remaining, file.read_size));
        auto step = co_await co_pool_run_bool(h2_file_read_job{file.fp.get(), offset, want}, peer);
        if (!step.rejected && !step.eptr && step.value &&
            !peer->isclose.load(std::memory_order_relaxed) &&
            !peer_session->isclose.load(std::memory_order_relaxed) &&
            !peer_session->http2_closing.load(std::memory_order_relaxed))
        {
            file.offset += want;
            file.remaining -= want;
            file.last_read_time = std::chrono::steady_clock::now();
            peer->h2s().send_pos = 0;
            if (file.remaining == 0) peer->h2file.reset();
            ready = true;
        }
    }
    catch (...)
    {
    }
    if (!ready)
    {
        peer->h2file.reset();
        if (!peer->isclose.load(std::memory_order_relaxed))
            peer_session->http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_CANCEL);
        peer_session->http2_mark_stream_dead(peer);
    }
    peer_session->http2_finish_peer_refill(peer, ready);
    co_return;
}

asio::awaitable<void> httpserver::http2_send_response(std::shared_ptr<httppeer> peer)
{
    if (peer->get_status() < 100)
        peer->status(200);
    if (!peer->isset_type())
        peer->type("text/html; charset=utf-8");

    const bool head = peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD);
    unsigned long long clen = 0;
    if (head)
    {
        peer->compress = 0;
        peer->length(peer->output.size());
        peer->h2s().is_send_type = httppeer::h2send_state_t::src_out;
    }
    else if (peer->compress == 0)
    {
        http2_compress_output(peer, peer->h2s().send_content, clen);
        peer->h2s().is_send_type = peer->h2s().send_content.empty()
                                       ? httppeer::h2send_state_t::src_out
                                       : httppeer::h2send_state_t::src_content;
    }
    else
    {
        peer->length(peer->h2s().body_ref ? peer->h2s().body_ref->size() : peer->output.size());
        peer->h2s().is_send_type = peer->h2s().body_ref ? httppeer::h2send_state_t::src_body_ref
                                                        : httppeer::h2send_state_t::src_out;
    }

    auto sess = peer->socket_session;
    if (!sess)
        co_return;
    if (peer->h2s().headers_sent.load(std::memory_order_acquire) &&
        peer->output.empty() && peer->h2s().send_content.empty() &&
        !peer->h2s().body_ref && !peer->h2file)
    {
        co_await sess->async_http2_send_data_payload(peer, std::string_view(), HTTP2_DATA_END_STREAM);
    }
    else
    {
        // 入队即移交：清场与回池由发送环的出队点负责（见 ring_client_http2_send_loop）
        sess->http2_send_queue_add(peer);
    }
}

// 文件/Range：peer 接管文件句柄，首块读入 output 后注册；当前块发完后异步补读下一块。
asio::awaitable<bool> httpserver::http2_send_file(std::shared_ptr<httppeer> peer,
                                                       std::unique_ptr<std::FILE, int (*)(std::FILE *)> fp,
                                                       unsigned long long offset, unsigned long long total)
{
    auto sess = peer->socket_session;
    std::FILE *rawfp = fp.get();
    if (peer->isclose.load(std::memory_order_relaxed) || peer->h2s().stream_is_dead ||
        peer->h2s().rst_pending || sess->isclose.load(std::memory_order_relaxed) ||
        sess->http2_closing.load(std::memory_order_relaxed))
        co_return false;
    if (total > std::numeric_limits<unsigned long long>::max() - offset)
    {
        co_await http2_abort_stream(peer, peer->stream_id);
        co_return false;
    }
    const unsigned long long first_size = std::min<unsigned long long>(total, httppeer::h2_file_state_t::INITIAL_READ_SIZE);
    peer->output.resize(static_cast<std::size_t>(first_size));
    auto step = co_await co_pool_run_bool(
        h2_file_read_job{rawfp, offset, static_cast<std::size_t>(first_size)}, peer);
    if (step.rejected || step.eptr || !step.value)
    {
        peer->output.clear();
        co_await http2_abort_stream(peer, peer->stream_id);
        co_return false;
    }
    if (peer->isclose.load(std::memory_order_relaxed) || sess->isclose.load(std::memory_order_relaxed) ||
        sess->http2_closing.load(std::memory_order_relaxed))
        co_return false;

    peer->h2file.reset();
    const bool headers_sent = peer->h2s().headers_sent.load(std::memory_order_acquire);
    const auto send_window = peer->h2s().send_window.load(std::memory_order_relaxed);
    const auto send_totoal_bytes = peer->h2s().send_totoal_bytes.load(std::memory_order_relaxed);
    const auto send_reserved = peer->h2s().send_reserved.load(std::memory_order_relaxed);
    peer->h2s().reset();
    peer->h2s().headers_sent.store(headers_sent, std::memory_order_release);
    peer->h2s().send_window.store(send_window, std::memory_order_relaxed);
    peer->h2s().send_totoal_bytes.store(send_totoal_bytes, std::memory_order_relaxed);
    peer->h2s().send_reserved.store(send_reserved, std::memory_order_relaxed);
    peer->h2file = std::make_unique<httppeer::h2_file_state_t>(std::move(fp));
    peer->h2file->offset    = offset + first_size;
    peer->h2file->remaining = total - first_size;
    peer->h2file->last_read_time = std::chrono::steady_clock::now();
    if (peer->h2file->remaining == 0)
        peer->h2file.reset();

    http2_sender_count_guard count_guard(sess.get());
    if (peer->isclose.load(std::memory_order_relaxed) || peer->h2s().stream_is_dead ||
        peer->h2s().rst_pending || sess->isclose.load(std::memory_order_relaxed) ||
        sess->http2_closing.load(std::memory_order_relaxed))
        co_return false;
    if (peer->h2s().headers_sent.load(std::memory_order_acquire) && peer->output.empty() && !peer->h2file)
    {
        co_await sess->async_http2_send_data_payload(peer, std::string_view(), HTTP2_DATA_END_STREAM);
        co_return !peer->isclose.load(std::memory_order_relaxed) && !peer->h2s().stream_is_dead;
    }
    co_return sess->http2_send_queue_add(peer);
}

asio::awaitable<void> httpserver::http2_send_file_range(std::shared_ptr<httppeer> peer)
{
    // 调用方保证 method == GET 且 rangebytes 为真（见 http2loop 的静态文件分派）。
    // HEAD 走 http2_co_send_file，按完整实体回响应头，不进入本函数。
    // Range：归一化后交给 http2_send_file。
    std::unique_ptr<std::FILE, int (*)(FILE *)> fp(std::fopen(peer->sendfilename.c_str(), "rb"), std::fclose);
    DEBUG_LOG("%s", peer->sendfilename.c_str());
    const unsigned long long filesize = static_cast<unsigned long long>(peer->fileinfo.st_size);
    if (!fp)
    {
        std::string body = "<h3>500 Internal Server Error</h3>";
        body.append("<hr /><p>File: " + http::html_encode(peer->urlpath) + " Access is denied!</p>");
        co_await http2_send_status_content(peer, 500, body);
        co_return;
    }

    std::string file_ext = get_fileext(peer->sendfilename);
    std::string content_type;
    if (file_ext.size() > 0)
    {
        auto mime_iter = mime_map.find(file_ext);
        if (mime_iter != mime_map.end())
            content_type = mime_iter->second;
    }
    if (content_type.size() == 0)
        content_type = (filesize > 204800) ? "application/octet-stream" : "text/plain";

    // 后缀范围 bytes=-N 先归一化成绝对范围，再统一做合法性判断。
    // 不能用 "rangebegin > 0 / rangeend > 0" 反推是否给过端点：bytes=0-0 与 bytes=-N 都会读错。
    if (peer->state.rangebytes && peer->state.range_suffix)
    {
        unsigned long long suffix_len = peer->state.rangeend;
        if (suffix_len > filesize)
            suffix_len = filesize;
        peer->state.rangebegin    = filesize - suffix_len;
        peer->state.rangeend      = (filesize > 0) ? (filesize - 1) : 0;
        peer->state.range_has_end = true;
    }

    // 末端越界不算不可满足：RFC 9110 §14.1.2 要求按 length-1 收敛后回 206；
    // 只有起点越界和终点早于起点才回 416（带 Content-Range: bytes */len）。
    if (peer->state.rangebegin >= filesize ||
        (peer->state.range_has_end && peer->state.rangeend < peer->state.rangebegin))
    {
        peer->set_header("content-range", "bytes */" + std::to_string(filesize));
        co_await http2_send_status_content(peer, 416, "client range request error!");
        co_return;
    }

    unsigned long long offset = 0;
    unsigned long long bound  = filesize;//  exclusive
    unsigned int statecode    = 200;
    if (peer->state.rangebytes)
    {
        offset    = peer->state.rangebegin;
        statecode = 206;
    }
    if (peer->state.range_has_end)
    {
        // 末端越界按 RFC 9110 §14.1.2 收敛到最后一个字节（门槛含等号）。
        if (peer->state.rangeend >= filesize)
            peer->state.rangeend = filesize - 1;
        bound     = peer->state.rangeend + 1;
        statecode = 206;
    }
    const unsigned long long total = bound - offset;

    peer->status(statecode);
    peer->length(total);
    peer->type(content_type);
    const std::string etag = make_header_etag(filesize, peer->fileinfo.st_mtime + peer->url.size());
    if (statecode == 206)
    {
        peer->set_header("content-range",
                         "bytes " + std::to_string(offset) + "-" + std::to_string(bound - 1) + "/" + std::to_string(filesize));
    }
    else
    {
        peer->set_header("accept-ranges", "bytes");
    }
    DEBUG_LOG("start send file range");
    peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
    peer->set_header("etag", etag);
    co_await http2_send_file(peer, std::move(fp), offset, total);
    co_return;
}

asio::awaitable<void> httpserver::http2_co_send_304(std::shared_ptr<httppeer> peer, const std::string &etag, const std::string &content_type)
{
    // 304 无正文，END_STREAM 在 HEADERS 上（make_http2_header 对 304 不写 CL）。
    // L1 压缩命中路进这里时 compress 已被置 1/2，而头生成器不看状态码，必须清掉，
    // 否则 304 会带 Content-Encoding（RFC 9110 §15.4.5 禁止）。
    peer->compress = 0;
    peer->status(304);
    peer->length(0);
    peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
    peer->set_header("etag", etag);
    peer->type(content_type);
    peer->output.clear();
    peer->h2s().is_send_type = httppeer::h2send_state_t::src_out;
    auto sess = peer->socket_session;
    if (!sess || !sess->http2_send_queue_add(peer))
        co_return;
}

namespace
{
// 双 codec 变体的姊妹缓存路径：主变体 ".br" ↔ ".gzip" 互换。
// Sibling L2 path for the other codec: ".br" <-> ".gzip".
inline std::string static_cache_sibling_name(const std::string &main_name, unsigned char main_type)
{
    if (main_type == 17 && main_name.size() >= 3 && main_name.compare(main_name.size() - 3, 3, ".br") == 0)
        return main_name.substr(0, main_name.size() - 3) + ".gzip";
    if (main_type == 16 && main_name.size() >= 5 && main_name.compare(main_name.size() - 5, 5, ".gzip") == 0)
        return main_name.substr(0, main_name.size() - 5) + ".br";
    return std::string();
}

// 压缩缓存落盘：临时文件 + rename，0600 —— 并发首访不会读到半截或 0 字节文件；
// 写坏或 rename 失败只丢自己的临时文件，已存在的缓存留着不动（同源文件同 ETag，
// 谁先到内容都一样）。目录是 0700（见 http2_co_send_compress 里的 fs::permissions），
// 文件再收成 0600：原文件即便是 0600 的私有资源，压缩副本也不该变成全局可读。
// Persist a compressed cache body: temp file + rename at 0600, so a concurrent first-hit
// never reads a truncated or 0-byte file. On failure drop only our temp file and leave an
// existing cache untouched (same source + same ETag ⇒ identical content either way). The
// dirs are 0700 (see fs::permissions in http2_co_send_compress); tighten the file to 0600
// as well so a private 0600 original is not republished world-readable.
inline void static_cache_write_file(const std::string &final_path, const std::string &body)
{
    if (final_path.empty() || body.empty())
    {
        return;
    }
    static std::atomic<unsigned long> tmp_seq{0};
    // pid + 进程内序号：多个 paozhu 进程共用 temp_path 时不会抢同一个 .tmpN。
    std::string cache_tmp = final_path + ".tmp" +
                            get_server_app().process_id_str +
                            std::to_string(tmp_seq.fetch_add(1));
    std::FILE *wfp        = std::fopen(cache_tmp.c_str(), "wb");
    if (!wfp)
    {
        return;
    }
    std::error_code perm_ec;
    fs::permissions(cache_tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, perm_ec);
    bool ok = std::fwrite(body.data(), 1, body.size(), wfp) == body.size();
    ok      = (std::fclose(wfp) == 0) && ok;
    std::error_code ec;
    if (ok)
    {
        fs::rename(cache_tmp, final_path, ec);
    }
    if (!ok || ec)
    {
        std::error_code rm_ec;
        fs::remove(cache_tmp, rm_ec);
    }
}

// 命中续龄：把 mtime 推到“现在”，让回收只清冷条目；超过半个年龄才写一次，
// 避免每个请求都做元数据写。空路径（姊妹文件算不出来时）直接跳过。
// Refresh-on-hit: move mtime to "now" so the sweeper only collects cold entries, writing
// at most once per half age. An empty path (no derivable sibling) is a no-op.
inline void static_cache_touch_file(const std::string &path)
{
    if (path.empty())
    {
        return;
    }
    std::error_code touch_ec;
    fs::file_time_type cache_time = fs::last_write_time(path, touch_ec);
    if (!touch_ec &&
        cache_time + std::chrono::seconds(CONST_HTTP_STATIC_CACHE_REFRESH_AGE) <
            fs::file_time_type::clock::now())
    {
        fs::last_write_time(path, fs::file_time_type::clock::now(), touch_ec);
    }
}

// L2 压缩缓存路径：纯文件系统语义键（hash(abs_path) + stat 版本戳），
// 与 HTTP 协议层 etag 解耦。热身入口和运行时请求都能用文件路径直接算出。
// HTTP 响应头里的 etag 保持不变（浏览器缓存契约），只改磁盘缓存命名。
// L2 cache key: filesystem-semantics only — hash(abs_path) + stat version.
// Decoupled from HTTP-layer etag; both warm-up and runtime compute from file path.
inline std::string static_cache_l2_path(
    const std::string &temp_path,
    const std::string &abs_path, const struct stat &st, bool want_br)
{
    std::string name = temp_path;
    if (!name.empty() && name.back() != '/')
        name.push_back('/');
    name.append("statichtml/");
    const std::string path_hash = to_hexstring(std::hash<std::string>{}(abs_path));
    name.push_back(path_hash[0]);   // 首字符一级分桶，避免单目录文件过多
    name.push_back('/');
    name.append(path_hash);
    name.push_back('.');
    name.append(std::to_string(st.st_size));
    name.push_back('_');
    name.append(std::to_string(static_cast<long long>(st.st_mtime)));
    name.append(want_br ? ".br" : ".gzip");
    return name;
}

// 预压缩兄弟文件命中时顺带镜像落盘：源旁 <src>.br / <src>.gz 与压缩缓存正文逐字节
// 相同，落进 L2 后 L1 槽被清或重启后的请求即可走既有 L2 命中路径（超大正文还能按
// fp 流式发），续龄与回收规则也一并覆盖。用纯文件系统语义键（hash(path) + stat
// 版本戳），与 http2_co_send_compress 同一套路径生成；L2 已存在就不再写。
// When a pre-compressed sibling is loaded, mirror it into the L2 cache too: the bytes are
// identical to what in-process compression would produce, so after an L1 slot clear (or a
// restart) later requests take the existing L2 hit path, and the refresh/reap rules cover
// them. Same key layout as http2_co_send_compress; skipped when L2 already holds the entry.
inline void static_cache_mirror_sibling(const std::shared_ptr<httppeer> &peer, const std::string &body, bool want_br)
{
    server_loaclvar &static_server_var = get_server_global_var();
    if (!static_server_var.static_file_compress_cache || static_server_var.temp_path.empty() || body.empty())
        return;
    std::string name = static_cache_l2_path(
        static_server_var.temp_path, peer->sendfilename, peer->fileinfo, want_br);
    std::error_code ec;
    fs::path parent = fs::path(name).parent_path();
    if (!fs::exists(parent, ec))
    {
        fs::create_directories(parent, ec);
        fs::permissions(parent, fs::perms::owner_all, fs::perm_options::replace, ec);
    }
    if (fs::exists(name, ec))
        return;
    static_cache_write_file(name, body);
}

// 首访压缩 single-flight：键为 L2 目标路径（已含 codec 区分），同一时刻同一路径
// 只放一个协程进压缩段，其余并发请求本次按原文回退、下一请求即命中落盘缓存。
// 只挂在 miss 路径上，稳态命中（L1/cache_ok）完全不触碰这把锁。
// 析构在 co_return / 异常展开时都会执行，槽位不残留。
inline std::mutex h2_compress_inflight_mtx;
inline std::unordered_set<std::string> h2_compress_inflight;
struct h2_compress_inflight_guard
{
    std::string key;
    explicit h2_compress_inflight_guard(std::string k) : key(std::move(k)) {}
    h2_compress_inflight_guard(const h2_compress_inflight_guard &) = delete;
    h2_compress_inflight_guard &operator=(const h2_compress_inflight_guard &) = delete;
    ~h2_compress_inflight_guard()
    {
        std::lock_guard<std::mutex> lk(h2_compress_inflight_mtx);
        h2_compress_inflight.erase(key);
    }
};
} // namespace

// 框架侧 L2 压缩缓存写入口（声明见 static_mem_cache.hpp）。
// 给预热/运维入口用：业务层只交源文件路径、路由 stat 和压缩正文，
// temp/statichtml 的分桶路径、存在性检查和 0600 原子写都留在框架内。
bool static_mem_cache_write_compressed(const std::string &abs_path, const struct stat &st,
                                       const std::string &body, bool want_br)
{
    server_loaclvar &static_server_var = get_server_global_var();
    if (!static_server_var.static_file_compress_cache || static_server_var.temp_path.empty() || body.empty())
        return false;

    const std::string name = static_cache_l2_path(static_server_var.temp_path, abs_path, st, want_br);
    std::error_code ec;
    fs::path parent = fs::path(name).parent_path();
    if (!fs::exists(parent, ec))
    {
        fs::create_directories(parent, ec);
        fs::permissions(parent, fs::perms::owner_all, fs::perm_options::replace, ec);
    }
    if (fs::exists(name, ec))
        return true;
    static_cache_write_file(name, body);
    return true;
}

// 压缩缓存作业的字段载体，只服务 http2_co_send_compress。
struct http2_compress_job
{
    std::shared_ptr<httppeer> peer;
    std::string file_name;
    std::string file_ext;
    std::string content_type;
    std::string etag;
    std::string content;
    // 双压变体：主 codec 之外的另一种压缩结果（16 gzip / 17 br，0 表示没有），
    // 仅小文件首访时由 http2_co_send_compress 填充；大文件（fp 流源）不做双压。
    // Dual-codec sibling body produced on small-file first-hit (16 gzip / 17 br, 0 = absent).
    std::string alt_content;
    unsigned char alt_type = 0;
    // 静态缓存原始体引用：非空即代表正文已在内存，压缩直接读它，省一次源文拷贝。
    std::shared_ptr<const std::string> src_raw;
    unsigned long long content_length = 0;
    std::unique_ptr<std::FILE, int (*)(FILE *)> fp{nullptr, std::fclose};
    unsigned char type = 0;
};
template <typename JobT>
asio::awaitable<void> httpserver::http2_co_send_compress(std::shared_ptr<httppeer> peer, JobT &job,
                                                         bool l2_already_missed)
{

    server_loaclvar &static_server_var = get_server_global_var();
    // static_file_compress_cache 只管 L2 磁盘落盘（temp/statichtml 读写）：关闭时
    // 照样压成 br/gzip 发送，只是不落盘——超过 static_cache_file_size 或 L1 关闭的请求会每请求重压。
    // 压缩发送总开关是 send_compress_enable（server.h 成员），在 h1/h2 loop 入口
    // （prefetch_routing 之前）清掉 state.br/gzip，所有 "需要压缩" 判定自然短路，这里不会被调到。
    // L2 disk cache switch: compression still happens and is sent; only persistence
    // (and the fp-streaming hit that needs the file on disk) is skipped.
    const bool l2_disk = static_server_var.static_file_compress_cache &&
        !static_server_var.temp_path.empty();

    // L2 磁盘缓存路径：纯文件系统语义键（hash(abs_path) + stat 版本戳），
    // 与 HTTP etag 解耦。热身入口和运行时请求都能用文件路径直接算出同一个键。
    // L2 disk cache path: filesystem-semantics key (hash(abs_path) + stat version).
    // Decoupled from HTTP etag; warm-up and runtime compute the same key from file path.
    const bool want_br = peer->state.br;
    peer->compress = want_br ? 2 : (peer->state.gzip ? 1 : 0);
    if (l2_disk)
    {
        job.file_name = static_cache_l2_path(
            static_server_var.temp_path, peer->sendfilename, peer->fileinfo, want_br);
    }
    // 缓存目录缺失/只读/无权限时不能把异常抛出协程：整段用 error_code 重载，
    // 失败就当没有缓存，压缩结果照样在内存里发出去，只是不落盘。
    // Create all intermediate dirs with 0700 (compressed copies of possibly 0600 private files).
    std::error_code cache_ec;
    fs::path paths;
    if (l2_disk)
    {
        fs::path cache_dir = fs::path(job.file_name).parent_path();
        if (!fs::exists(cache_dir, cache_ec))
        {
            fs::create_directories(cache_dir, cache_ec);
            fs::permissions(cache_dir, fs::perms::owner_all, fs::perm_options::replace, cache_ec);
        }
        paths = job.file_name;
    }

    // 命中成功会把 content_length 覆盖成“压缩后缓存文件的长度”，先存源文件长度。
    // A hit overwrites content_length with the cached (compressed) size below; keep the
    // source length now — the refresh threshold is about recompression cost, not cache size.
    const unsigned long long source_length = job.content_length;

    bool cache_ok = false;
    // 调用方已按 L1 codec → L2 → 源旁查过；只有“L2 确认不存在或不可用”才跳过
    // 这里的 exists。L2 存在但超过内存上限时调用方会传 false，让下面的 fp 流式命中
    // 继续生效。路径仍要算出来供压缩结果落盘。
    if (l2_disk && !l2_already_missed && fs::exists(paths, cache_ec))
    {
        // If a compressed cache file already exists, return directly.
        std::unique_ptr<std::FILE, int (*)(FILE *)> fp(std::fopen(job.file_name.c_str(), "rb"), std::fclose);
        if (fp)
        {
            fseek(fp.get(), 0, SEEK_END);
            long long file_length = ftell(fp.get());
            fseek(fp.get(), 0, SEEK_SET);
            // 0 字节与 ftell 失败都当坏缓存：历史上"压缩失败仍写缓存"会留下 0 字节文件，
            // 判 file_length < 0 会把它当有效缓存永久命中（Content-Encoding 配 0 字节正文）。
            // Treat 0 bytes and ftell failure alike: past "compressed anyway on failure" runs
            // left 0-byte files behind, and the old `file_length < 0` test accepted them as a
            // valid cache that gets hit forever (Content-Encoding with a 0-byte body).
            if (file_length > 0)
            {
                job.content_length = static_cast<unsigned long long>(file_length);
                if (static_cast<std::size_t>(file_length) <= STATIC_MEM_MAX_FILE_SIZE)
                {
                    job.content.resize(static_cast<std::size_t>(file_length));
                    std::size_t nread = std::fread(job.content.data(), 1, static_cast<std::size_t>(file_length), fp.get());
                    if (nread == static_cast<std::size_t>(file_length) &&
                        static_cache_compressed_body_intact(job.content, peer->state.br, source_length))
                    {
                        job.type = peer->state.br ? 17 : 16;
                        cache_ok = true;
                    }
                    else
                    {
                        // 短读或正文校验失败 = L2 缓存文件已损坏（并发覆盖 / 崩溃残留 / 外部截断 / 磁盘坏块）。
                        // 删掉坏缓存让它落到下面的正常压缩分支重新生成。
                        // 注意：局部 fp 是 L2 文件句柄，不能赋给 job.fp（job.fp 是调用方
                        // 传进来的源文件句柄）。还原 content_length 让重压/回退都用源文件语义。
                        // Short read = corrupted L2 cache; delete and fall through to recompress.
                        // Local fp is the L2 file — do NOT overwrite job.fp (which is the source
                        // handle from the caller). Restore content_length so recompression/fallback
                        // operate on the real source semantics.
                        // 不变量：源数据必在 job.fp 或 job.src_raw（两个调用点保证），
                        // 这里的 content 只是压缩产物，清掉不会丢源。
                        // Invariant: source always lives in job.fp or job.src_raw (guaranteed by
                        // both call sites); content here is only compressed output, safe to clear.
                        job.content.clear();
                        job.content_length = source_length;
                        std::error_code ec;
                        fs::remove(paths, ec);
                        // L2 的 fp 是局部 unique_ptr，出作用域自动 fclose；job.fp 保持源句柄不变
                    }
                }
                else
                {
                    job.fp   = std::move(fp);
                    cache_ok = true;
                }
            }
            else
            {
                std::error_code ec;
                fs::remove(paths, ec);
            }
        }
        else
        {
            // 缓存存在但打不开：同样删掉，落到下面的压缩分支重新生成。
            // Cache exists but cannot be opened: remove it too and regenerate below.
            std::error_code ec;
            fs::remove(paths, ec);
        }
    }
    if (cache_ok)
    {
        // 大文件压缩代价高：命中时把 mtime 推到“现在”，让回收只清冷条目。
        // 只在超过半个年龄时写一次，避免每个请求都做元数据写。
        // Large files are expensive to recompress: on a hit, move mtime to "now" so the
        // sweeper only collects cold entries. Write at most once per half age, never per hit.
        if (source_length >= CONST_HTTP_STATIC_CACHE_REFRESH_MIN_SIZE)
        {
            static_cache_touch_file(job.file_name);
            // 姊妹变体随主文件一起续龄：否则主文件被反复命中留着、姊妹文件先被扫掉，
            // 另一种 codec 的后续请求还得重读 L2 磁盘或重新压一次。
            // The sibling ages with the main file; otherwise the sweeper collects it first
            // and the other codec must re-read L2 or recompress on its next request.
            static_cache_touch_file(static_cache_sibling_name(job.file_name, job.type));
        }
        co_return;
    }
    {
        // Streaming compression: read and compress chunks so the whole file never loads into memory.
        if (job.content_length > 16877216)
        {
            peer->compress = 0;
            co_return;
        }
        // single-flight 键：正常用 L2 路径（天然含源文件+版本戳）；不落盘时
        // job.file_name 为空，退化到「源路径 + codec」，否则空键会把不同文件的压缩
        // 互相误伤成"已有在压"。
        std::string inflight_key = job.file_name;
        if (inflight_key.empty())
        {
            inflight_key = peer->sendfilename;
            inflight_key += (peer->compress == 2) ? "\x01br" : "\x01gz";
        }
        {
            std::lock_guard<std::mutex> inflight_lk(h2_compress_inflight_mtx);
            if (!h2_compress_inflight.emplace(inflight_key).second)
            {
                // 同目标已有协程在压：本次按原文回退，等它压完/落盘后走缓存命中
                peer->compress = 0;
                co_return;
            }
        }
        const h2_compress_inflight_guard inflight_guard(std::move(inflight_key));

        long long file_size = static_cast<long long>(job.content_length);
        std::shared_ptr<const std::string> src_raw = job.src_raw;
        if (!src_raw && !job.fp.get() && !job.content.empty())
            src_raw = std::make_shared<const std::string>(std::move(job.content));
        job.content.clear();

        if (peer->compress == 2)
        {
            // brotli 失败（含产生空结果）一律回退原文：绝不能把空/半截结果写进缓存。
            // Any brotli failure (including an empty result) falls back to the original:
            // never persist an empty or truncated result.
            // 压缩是 CPU 密集段，投业务池跑，不在 strand 上停住同连接的解析与其他流。
            auto cstep = co_await co_pool_run_step(
                [fp = job.fp.get(), file_size, src_raw]() -> std::string
            {
                std::string out;
                if (src_raw)
                {
                    if (!brotli_encode(*src_raw, out) || out.empty())
                        return std::string();
                }
                else
                {
                    if (!brotli_encode_file(fp, file_size, out) || out.empty())
                        return std::string();
                }
                return out; });
            if (cstep.rejected || cstep.eptr || cstep.ret.empty())
            {
                job.content.clear();
                peer->compress = 0;
                if (job.fp.get())
                    fseek(job.fp.get(), 0, SEEK_SET);
                else if (src_raw)
                    job.content = *src_raw;
                co_return;
            }
            job.content        = std::move(cstep.ret);
            job.content_length = job.content.size();
            job.type           = 17;
        }
        else if (peer->compress == 1)
        {
            auto cstep = co_await co_pool_run_step(
                [fp = job.fp.get(), file_size, src_raw]() -> std::string
            {
                std::string out;
                if (src_raw)
                {
                    if (compress(src_raw->data(), src_raw->size(), out, Z_DEFAULT_COMPRESSION) != Z_OK || out.empty())
                        return std::string();
                }
                else
                {
                    if (compress_file(fp, file_size, out, Z_DEFAULT_COMPRESSION) != Z_OK || out.empty())
                        return std::string();
                }
                return out; });
            if (cstep.rejected || cstep.eptr || cstep.ret.empty())
            {
                job.content.clear();
                peer->compress = 0;
                if (job.fp.get())
                    fseek(job.fp.get(), 0, SEEK_SET);
                else if (src_raw)
                    job.content = *src_raw;
                co_return;
            }
            job.content        = std::move(cstep.ret);
            job.content_length = job.content.size();
            job.type           = 16;
        }

        // 压缩结果落盘（临时文件 + rename，见 static_cache_write_file）。
        // 双压：主变体成功后顺手把另一种 codec 也压出来，首次请求同时预热两种 codec
        // 的 L1（小文件挂内存）+ L2（落磁盘 xxx.br/.gzip），后续不同 Accept-Encoding 的
        // 请求直接命中，不再各跑一次 co_pool_run_step。
        // 只在小文件（src_raw 在内存）+ 磁盘上另一种 L2 不存在时才做：大文件（fp 流源）
        // 不做双压，额外压缩耗时太长且超过 L1 上限，mem_entry 也不会被创建。
        // Dual compression: once the main variant succeeds, also compress the sibling codec
        // so the first request warms up both codecs' L1 (small files, in-memory) + L2 (disk
        // xxx.br/.gzip). Subsequent requests with different Accept-Encoding hit cache directly
        // without another co_pool_run_step. Only for small files with src_raw in memory and
        // the sibling L2 absent — large files (fp source) skip dual-compress; compressing them
        // again costs too much and their bodies exceed the L1 cap anyway.
        if (job.type == 16 || job.type == 17)
        {
            if (job.src_raw)
            {
                // 磁盘上另一种 L2 已存在则跳过，避免重复压缩；不落盘时没有姊妹文件可查，
                // 直接双压（另一种 codec 至少能挂进 L1）。
                std::error_code sib_ec;
                const std::string sib_name = l2_disk
                    ? static_cache_sibling_name(job.file_name, job.type) : std::string();
                if (!l2_disk || (!sib_name.empty() && !fs::exists(sib_name, sib_ec)))
                {
                    const bool alt_br = (job.type == 16);
                    auto astep = co_await co_pool_run_step(
                        [src_raw = job.src_raw, alt_br]() -> std::string
                    {
                        std::string out;
                        if (alt_br)
                        {
                            if (!brotli_encode(*src_raw, out) || out.empty())
                                return std::string();
                        }
                        else if (compress(src_raw->data(), src_raw->size(), out, Z_DEFAULT_COMPRESSION) != Z_OK || out.empty())
                        {
                            return std::string();
                        }
                        return out; });
                    if (!astep.rejected && !astep.eptr && !astep.ret.empty())
                    {
                        job.alt_content = std::move(astep.ret);
                        job.alt_type    = alt_br ? 17 : 16;
                    }
                }
            }
        }

        // 压缩结果落盘（仅 l2_disk 开启）；姊妹文件不存在才写（另一个首次请求可能抢先落了盘，
        // 同源同 ETag 意味着内容一致）。关闭落盘时压缩体只在内存/L1 里发，不碰 temp。
        // Persist compressed bodies only when L2 disk caching is on.
        if (l2_disk && (job.type == 16 || job.type == 17))
        {
            static_cache_write_file(job.file_name, job.content);
            if (job.alt_type != 0)
            {
                std::error_code sib_ec;
                const std::string sib_name = static_cache_sibling_name(job.file_name, job.type);
                if (!sib_name.empty() && !fs::exists(sib_name, sib_ec))
                {
                    static_cache_write_file(sib_name, job.alt_content);
                }
            }
        }
    }
    // 转成了内存型（16/17）就不再读盘：源文件句柄在这里放掉，否则它会一路挂到对象回池，
    // 压缩响应并发高时等于每请求多占一个 fd。304 那一支已经在 http2_co_send_304 里
    // fp.reset()，这里补上压缩这一支。
    // Once it became in-memory (16/17) nothing reads the file again: release the handle here,
    // or it lingers until the object is recycled — one extra fd per in-flight compressed
    // response. The 304 branch already resets it in http2_co_send_304; this covers compression.
    if (job.type == 16 || job.type == 17)
    {
        job.fp.reset();
    }
    co_return;
}

asio::awaitable<void> httpserver::http2_co_send_file(std::shared_ptr<httppeer> peer)
{
    std::shared_ptr<const static_mem_entry> mem_entry;
    // static_file_enable 控制内存静态缓存（L1 raw/codec）：
    // 关闭时大文件仍可命中 L2 压缩缓存或源旁兄弟文件，但 mem_entry 保持为空、原文走 fopen。
    // 默认关闭（无配置键时为 false），shipped server.conf 已设为 1 开启。
    // 源文件进 L1 的资格由 static_cache_file_size 注入（[512K, 8M]，默认 512K）；
    // 落盘压缩上限仍是 send_compress 里的 16M。
    const bool is_small_file = static_file_enable && peer->fileinfo.st_size > 0 &&
        static_cast<std::size_t>(peer->fileinfo.st_size) <= STATIC_MEM_MAX_FILE_SIZE;
    if (is_small_file)
    {
        mem_entry = static_mem_lookup(peer->sendfilename, peer->fileinfo);
        if (!mem_entry)
        {
            std::string file_content;
            if (static_mem_read_file(peer->sendfilename, peer->fileinfo, file_content))
                mem_entry = static_mem_store_raw(peer->sendfilename, peer->fileinfo, std::move(file_content));
        }
    }

    const unsigned long long file_length = static_cast<unsigned long long>(peer->fileinfo.st_size);
    std::string file_ext = get_fileext(peer->sendfilename);
    std::string content_type;
    if (file_ext.size() > 0)
    {
        auto mime_iter = mime_map.find(file_ext);
        if (mime_iter != mime_map.end())
            content_type = mime_iter->second;
    }
    if (content_type.size() == 0)
        content_type = (file_length > 204800) ? "application/octet-stream" : "text/plain";

    const std::string etag = make_header_etag(file_length, peer->fileinfo.st_mtime + peer->url.size());

    // Level 1 compressed hit: zero file I/O，正文指针直接交给发送环，省一次拷贝
    if (mem_entry && peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD) &&
        (peer->state.br || peer->state.gzip) &&
        file_ext.size() > 0 && mime_compress.contains(file_ext))
    {
        std::shared_ptr<const std::string> l1_body;
        if (peer->state.br && mem_entry->br_body)
        { peer->compress = 2; l1_body = mem_entry->br_body; }
        else if (peer->state.gzip && mem_entry->gzip_body)
        { peer->compress = 1; l1_body = mem_entry->gzip_body; }

        if (l1_body)
        {
            DEBUG_LOG("http2 send cache file: %s",peer->sendfilename.c_str());

            if (peer->etag == etag)
            {
                co_await http2_co_send_304(peer, etag, content_type);
                co_return;
            }
            peer->status(200);
            peer->type(content_type);
            peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
            peer->set_header("etag", etag);
            peer->length(l1_body->size());
            peer->h2s().body_ref  = std::move(l1_body);
            peer->h2s().is_send_type = httppeer::h2send_state_t::src_body_ref;
            auto sess = peer->socket_session;
            if (sess)
                sess->http2_send_queue_add(peer);
            co_return;
        }
    }

    if (peer->etag == etag)
    {
        co_await http2_co_send_304(peer, etag, content_type);
        co_return;
    }

    // HEAD
    if (peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
    {
        peer->compress = 0;
        peer->status(200);
        peer->length(file_length);
        peer->type(content_type);
        peer->output.clear();
        peer->h2s().is_send_type = httppeer::h2send_state_t::src_out;
        auto sess = peer->socket_session;
        if (sess)
            sess->http2_send_queue_add(peer);
        co_return;
    }

    // Level 1 raw hit, no compression needed or compression skipped
    if (mem_entry && mem_entry->raw && !((peer->state.gzip || peer->state.br) &&
        file_length > 0 && file_length < 16877216 &&
        file_ext.size() > 0 && mime_compress.contains(file_ext) && etag.size() > 0))
    {
        peer->status(200);
        peer->length(file_length);
        peer->type(content_type);
        if (peer->compress == 0)
            peer->set_header("accept-ranges", "bytes");
        peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
        peer->set_header("etag", etag);
        peer->h2s().body_ref = mem_entry->raw;
        peer->h2s().is_send_type = httppeer::h2send_state_t::src_body_ref;
        auto sess = peer->socket_session;
        if (sess)
            sess->http2_send_queue_add(peer);
        co_return;
    }

    std::unique_ptr<std::FILE, int (*)(FILE *)> fp{nullptr, std::fclose};
    if (!mem_entry)
    {
        fp.reset(std::fopen(peer->sendfilename.c_str(), "rb"));
        if (!fp)
        {
            std::string body = "<h3>500 Internal Server Error</h3>";
            body.append("<hr /><p>File: " + http::html_encode(peer->urlpath) + " Access is denied!</p>");
            co_await http2_send_status_content(peer, 500, body);
            co_return;
        }
        DEBUG_LOG("%s", peer->sendfilename.c_str());
    }

    // 压缩分支
    if ((peer->state.gzip || peer->state.br) &&
        file_length > 0 && file_length < 16877216 && file_ext.size() > 0 && mime_compress.contains(file_ext) && etag.size() > 0)
    {
        // 先探源文件旁边的预压缩兄弟文件（<src>.br / <src>.gz）；miss 追加查 L2 磁盘缓存
        // （temp/statichtml 下进程内压缩产出，进程重启后仍在）。两个来源都挂进 L1 codec 槽。
        const bool want_br = peer->state.br;
        std::string l2_path;
        {
            const std::string &tp = get_server_global_var().temp_path;
            if (!tp.empty() && get_server_global_var().static_file_compress_cache)
                l2_path = static_cache_l2_path(tp, peer->sendfilename, peer->fileinfo, want_br);
        }
        bool l2_existed_but_too_big = false;
        auto sib_body = static_mem_load_sibling_runtime(mem_entry, peer->sendfilename, peer->fileinfo,
                                                        want_br, l2_path, &l2_existed_but_too_big);
        if (sib_body)
        {
            // 读进来的兄弟压缩体同样落一份 L2 磁盘缓存。
            // The loaded sibling body is mirrored into the L2 disk cache as well.
            static_cache_mirror_sibling(peer, *sib_body, want_br);
            peer->compress = want_br ? 2 : 1;
            peer->status(200);
            peer->type(content_type);
            peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
            peer->set_header("etag", etag);
            peer->length(sib_body->size());
            peer->h2s().body_ref = std::move(sib_body);
            peer->h2s().is_send_type = httppeer::h2send_state_t::src_body_ref;
            auto sess = peer->socket_session;
            if (sess)
                sess->http2_send_queue_add(peer);
            co_return;
        }

        http2_compress_job job;
        job.peer           = peer;
        job.content_length = file_length;
        job.file_ext       = file_ext;
        job.content_type   = content_type;
        job.etag           = etag;
        if (mem_entry)
            job.src_raw = mem_entry->raw;
        else
            job.fp.reset(fp.release());
        // runtime 已按 L1 codec → L2 → 源旁查过；只有“L2 确实不存在/不可用”才跳过
        // compress 里的 exists。L2 存在但超过内存上限时仍要进去走 fp 流式命中。
        co_await http2_co_send_compress(peer, job, !l2_existed_but_too_big);

        std::shared_ptr<const std::string> cached_body;
        if (mem_entry)
        {
            // 主副两个压缩体合并为一次 attach_both——单写锁、至多一次
            // 条目拷贝、单次本地发布，取代两轮 attach 的两次锁与两代条目。
            // 主体 move 交接（失配/复用时任一分支都经出参拿回所有权）；
            // 副体 copy，job.alt_content 保持不动的原语义。
            std::string alt_copy;
            std::string *bp = nullptr, *gp = nullptr;
            if (job.type == 17)
                bp = &job.content;
            else if (job.type == 16)
                gp = &job.content;
            if (job.alt_type == 17 && bp == nullptr)
            {
                alt_copy = job.alt_content;
                bp = &alt_copy;
            }
            else if (job.alt_type == 16 && gp == nullptr)
            {
                alt_copy = job.alt_content;
                gp = &alt_copy;
            }
            std::shared_ptr<const std::string> br_body, gzip_body;
            static_mem_attach_both(mem_entry, peer->sendfilename, peer->fileinfo, bp, gp, br_body, gzip_body);
            cached_body = (job.type == 17)   ? std::move(br_body)
                        : (job.type == 16)   ? std::move(gzip_body)
                                             : nullptr;
        }

        peer->status(200);
        peer->type(content_type);
        if (peer->compress == 0)
            peer->set_header("accept-ranges", "bytes");
        peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
        peer->set_header("etag", etag);

        if (cached_body)
        {
            peer->h2s().body_ref = std::move(cached_body);
            peer->h2s().is_send_type = httppeer::h2send_state_t::src_body_ref;
            peer->length(peer->h2s().body_ref->size());
            auto sess = peer->socket_session;
            if (sess)
                sess->http2_send_queue_add(peer);
        }
        else if (job.type == 16 || job.type == 17)
        {
            peer->output = std::move(job.content);
            co_await http2_send_response(peer);
        }
        else if (mem_entry && !job.fp.get())
        {
            // 压缩失败回退原文：直接用缓存里的 raw，省掉 co_send_compress 里那份拷贝
            peer->h2s().body_ref = mem_entry->raw;
            peer->h2s().is_send_type = httppeer::h2send_state_t::src_body_ref;
            peer->length(peer->h2s().body_ref->size());
            auto sess = peer->socket_session;
            if (sess)
                sess->http2_send_queue_add(peer);
        }
        else
        {
            peer->length(job.content_length);
            co_await http2_send_file(peer, std::move(job.fp), 0, job.content_length);
        }
        co_return;
    }

    // 普通文件（非小文件或 Level 1 未命中）
    peer->status(200);
    peer->length(file_length);
    peer->type(content_type);
    if (peer->compress == 0)
        peer->set_header("accept-ranges", "bytes");
    peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
    peer->set_header("etag", etag);
    co_await http2_send_file(peer, std::move(fp), 0, file_length);
    co_return;
}

asio::awaitable<void> httpserver::http2_send_status_content(std::shared_ptr<httppeer> peer, unsigned int status_code, const std::string &bodycontent)
{
    peer->compress = 0;
    peer->status(status_code);
    peer->length(bodycontent.size());
    peer->type("text/html; charset=utf-8");
    const bool head = peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD);
    peer->output = head ? std::string() : bodycontent;
    peer->h2s().is_send_type = httppeer::h2send_state_t::src_out;
    auto sess = peer->socket_session;
    if (!sess || !sess->http2_send_queue_add(peer))
        co_return;
}

// 集中处理 HTTP/2 解析期错误。返回 true 表示连接应被拆除（已 GOAWAY）。
asio::awaitable<bool> httpserver::http2_handle_parse_error(http2parse &h2, std::shared_ptr<client_session> sess)
{
    if (h2.error == 0)
        co_return false;

    if (h2.error_is_conn)
    {
        // 连接级错误（RFC 9113 §5.4.1）：GOAWAY 断连，不带正文。
        // GOAWAY 入控制帧链表由消费者串行写出，客户端看错误码判断断连原因。
        // RFC 9113 §6.8：last_stream_id 是对端判断「哪些流可以安全重发」的唯一依据，
        // 报 0 等于谎称一条流都没处理过，已应答的 POST 会被重发；错误码同理要带出去。
        co_await sess->async_send_goway(h2.max_client_stream_id, h2.h2_error_code);
        co_return true;
    }

    // 流级错误（RFC 9113 §5.4.2）：只 RST_STREAM 重置该流，保留连接。
    // 先回收（置 dead、cancel 停等、收窗口），阻止出错的流继续发帧；
    // RST 入控制帧链表由消费者写出——解析循环不能在这里等写锁，否则单条流的
    // 协议错误会停住整条连接的 DATA/WU/SETTINGS 解析。
    const unsigned int err_sid  = h2.error_stream_id;
    const unsigned int err_code = h2.h2_error_code;
    if (!h2.cleanup_stream(err_sid, true, err_code))
        co_return true;// 无法入队：连接已关闭或流状态不接受控制帧，交给上层拆除
    h2.clear_error();
    co_return false;
}

asio::awaitable<void> httpserver::send_cors_domain(std::shared_ptr<httppeer> peer)
{
    // OPTIONS preflight: emit capability headers, decide Allow-Origin from whitelist,
    // reply 200 with an empty body — no business handler invoked.
    // Allow-Origin for regular requests is decided by cors_origin_process() during parsing.
    peer->cors_method();
    peer->status(200);
    peer->length(0);
    // OPTIONS 响应需要带 Allow，列出服务端支持的方法，与 405 响应保持同一份清单。
    // OPTIONS responses must advertise the supported methods in Allow, same list as 405.
    peer->set_header("Allow", std::string(http_supported_methods_text));

    // Strip headers that cors_origin_process() may have set during parsing; preflight
    // must emit its own set according to the spec:
    //   ACAO:     may be omitted if Origin whitelist or Request-Method checks fail
    //   Vary:     only emitted when whitelist matches (echoes the specific origin);
    //             must not linger when preflight fails
    //   Expose-Headers: response-only header, preflight must not carry it
    // h1 headers live in peer->send_header (set_header() preserves case for h1, so we
    // clear both cases); h2 ACAO and Vary hit HPACK static table entries and are stored
    // by index in http2_send_header rather than send_header — erase by slot, otherwise
    // an ACAO set during parsing still leaks out when preflight fails.
    peer->send_header.erase("Access-Control-Allow-Origin");
    peer->send_header.erase("access-control-allow-origin");
    peer->send_header.erase("Vary");
    peer->send_header.erase("vary");
    peer->send_header.erase("Access-Control-Expose-Headers");
    peer->send_header.erase("access-control-expose-headers");
    // 这个头名不在 HPACK 静态表里，h2 走 send_header 的字面量分支，不用按槽号擦
    peer->send_header.erase("Access-Control-Allow-Credentials");
    peer->send_header.erase("access-control-allow-credentials");
    peer->http2_send_header.erase(HTTP2_CODE_access_control_allow_origin);// 20
    peer->http2_send_header.erase(HTTP2_CODE_vary);                       // 59

    // Allow-Origin — same policy as regular requests, via cors_allow_origin():
    //   explicit cors_domain = "*" → "*"
    //   whitelist match             → echo the request Origin as-is
    //   no match / site has no whitelist → omit ACAO (preflight fails; default deny).
    std::string req_origin = peer->get_header("origin");
    std::string allow_origin;
    bool site_credentials = false;
    // Method list and credentials flag both come from this site's config; hold the
    // pointer so we don't re-lookup below.
    const site_host_info_t *site_cors = nullptr;
    {
        serverconfig &sysconfigpath = getserversysconfig();
        if (peer->host_index < sysconfigpath.sitehostinfos.size())
        {
            site_cors        = &sysconfigpath.sitehostinfos[peer->host_index];
            allow_origin     = site_cors->cors_allow_origin(req_origin);
            site_credentials = site_cors->cors_credentials;
        }
    }
    // Validate Access-Control-Request-Method; preflight fails if it's not allowed.
    // （仍回 200 但不带 ACAO，浏览器自然拒绝）
    // The list shares the same source as the Allow-Methods response header (site config
    // cors_allow_methods); str_casecmp is case-insensitive.
    if (site_cors != nullptr && !allow_origin.empty())
    {
        std::string req_method = peer->get_header("access-control-request-method");
        if (!req_method.empty())
        {
            bool method_allowed = false;
            for (auto &allow_method_item : site_cors->cors_allow_methods)
            {
                if (str_casecmp(req_method, allow_method_item))
                {
                    method_allowed = true;
                    break;
                }
            }
            if (!method_allowed)
            {
                allow_origin.clear();
            }
        }
    }
    if (!allow_origin.empty())
    {
        peer->set_header("Access-Control-Allow-Origin", allow_origin);
        // Credentialed cross-origin requires Allow-Credentials on both preflight and the
        // actual response; browsers won't send credentials without the preflight header.
        // Emit it under the same conditions as the response: site enables cors_credentials
        // and ACAO echoes a specific Origin (not "*").
        if (site_credentials && allow_origin != "*")
        {
            peer->set_header("Access-Control-Allow-Credentials", "true");
        }
    }

    // Allow-Headers: browsers send Access-Control-Request-Headers whenever they include
    // non-safelisted request headers (Content-Type: application/json, x-requested-with,
    // etc.). We must echo the request to Allow-Headers or the preflight is blocked.
    // If the request has none (purely safelisted headers), reply "*" as fallback.
    // Request header names are lowercased during parsing (http_parse.cpp); get_header()
    // also looks up lowercased keys — consistent between h1 and h2.
    std::string req_headers_view = peer->get_header("access-control-request-headers");
    if (!req_headers_view.empty())
    {
        peer->set_header("Access-Control-Allow-Headers", std::string(req_headers_view));
    }
    else
    {
        peer->set_header("Access-Control-Allow-Headers", "*");
    }

    // Vary: the preflight response is shaped by three request headers; omitting the
    // declaration lets intermediate caches / CDNs mis-serve it —
    //   Origin                          → which ACAO value we echo
    //   Access-Control-Request-Method   → whether ACAO is emitted at all (preflight
    //                                       fails if method is not allowed)
    //   Access-Control-Request-Headers  → which Allow-Headers we echo
    // Only emit when whitelist matches (allow_origin non-empty): on preflight failure
    // we shouldn't advertise these capabilities anyway, consistent with "no ACAO on
    // failure". When ACAO is the literal "*" (cors_domain explicitly set), skip the
    // Origin Vary entry.
    if (!allow_origin.empty())
    {
        if (allow_origin == "*")
        {
            peer->add_vary("Access-Control-Request-Method, Access-Control-Request-Headers");
        }
        else
        {
            peer->add_vary("Origin, Access-Control-Request-Method, Access-Control-Request-Headers");
        }
    }

    if (peer->httpv == 2)
    {
        // 预检响应空正文，END_STREAM 在 HEADERS 上。
        peer->compress = 0;
        peer->output.clear();
        peer->h2s().is_send_type = httppeer::h2send_state_t::src_out;
        auto sess = peer->socket_session;
        if (sess)
            sess->http2_send_queue_add(peer);
    }
    else
    {
        std::string htmlcontent = peer->make_http1_header();
        htmlcontent.append("\r\n");
        co_await peer->socket_session->async_send_writer(htmlcontent);
    }
    co_return;
}
void httpserver::http2_compress_output(std::shared_ptr<httppeer> &peer, std::string &out_content, unsigned long long &out_len)
{
    if (peer->state.gzip || peer->state.br)
    {
        if (str_casecmp(peer->content_type, "text/html; charset=utf-8") ||
            str_casecmp(peer->content_type, "application/json") ||
            str_casecmp(peer->content_type, "text/html") ||
            str_casecmp(peer->content_type, "application/json; charset=utf-8"))
        {
            if (peer->output.size() > 100)
            {
                if (peer->state.br)
                {
                    // 动态输出每请求重压一次；是否走快速档由调用方按
                    // PAOZHU_BROTLI_DYNAMIC_QUALITY 决定：定义则 brotli_encode_dynamic
                    // （level 见 common/cost_define.h，默认 q1/lgwin20），未定义则回退
                    // 通用 brotli_encode（库默认 q11）。静态资源仍走 brotli_encode_file()。
#ifdef PAOZHU_BROTLI_DYNAMIC_QUALITY
                    if (brotli_encode_dynamic(peer->output, out_content))
#else
                    if (brotli_encode(peer->output, out_content))
#endif
                    {
                        peer->compress = 2;
                    }
                    else
                    {
                        out_content.clear();
                    }
                }
                else if (peer->state.gzip)
                {
                    if (compress(peer->output.data(),
                                 peer->output.size(),
                                 out_content,
                                 Z_DEFAULT_COMPRESSION) == Z_OK)
                    {
                        peer->compress = 1;
                    }
                }
            }
        }
    }

    if (peer->compress > 0)
    {
        out_len = out_content.size();
        peer->length(out_content.size());
    }
    else
    {
        out_len = peer->output.size();
        peer->length(peer->output.size());
    }
}
std::vector<std::unique_ptr<httpserver::PeerPoolSlot>> httpserver::peer_pool_slots;

std::shared_ptr<httppeer> httpserver::acquire_peer(unsigned int ioc_index)
{
    // run() 尚未填槽（测试代码/静态对象提前取 peer）：没有池可用，直接造裸对象。
    if (ioc_index >= peer_pool_slots.size())
    {
        return std::shared_ptr<httppeer>(new httppeer());
    }
    auto &slot = peer_pool_slots[ioc_index];
    {
        std::lock_guard<std::mutex> lock(slot->mu);
        if (!slot->pool.empty())
        {
            auto p = std::move(slot->pool.back());
            slot->pool.pop_back();
            // 池里取出的对象自带回收 deleter，直接传出去
            return p;
        }
    }
    return std::shared_ptr<httppeer>(new httppeer(), [ioc_index](httppeer *p)
                                     {
                                         // hold 先接管所有权，且声明在锁的外层：复位和销毁都可能析构协程帧、
                                         // 帧里再释放一个 peer，攥着同一把非递归 mutex 会死锁。
                                         std::shared_ptr<httppeer> hold(p);
                                         // ~httpserver 已 clear() 槽、外部引用此刻才放掉：
                                         // 空 vector 取下标是 UB，size()==0 还会除零，只销毁不回池。
                                         if (ioc_index >= peer_pool_slots.size())
                                         {
                                             return;
                                         }
                                         // 丢弃旗先读再复位：置真说明还有在途定时器/fastcgi 回调，
                                         // 这种对象绝不能进池被新请求继承，只销毁。
                                         bool discard = hold->no_repool;
                                         hold->reset_for_reuse();
                                         auto &target_slot = peer_pool_slots[ioc_index];
                                         if (!discard && !target_slot->closed.load())
                                         {
                                             std::lock_guard<std::mutex> lock(target_slot->mu);
                                             if (target_slot->pool.size() < PEER_POOL_MAX / peer_pool_slots.size())
                                             {
                                                 target_slot->pool.push_back(std::move(hold));
                                             }
                                         }
                                         // 走到这里 hold 还非空就是丢弃或池满（或 push_back 抛了），在锁外销毁。
                                     });
}

void httpserver::clear_peer_data(std::shared_ptr<httppeer> &peer)
{
    peer->output.clear();
    // 容量没过阈值就留着下个请求接着用，keep-alive 上省掉一次重新分配
    if (peer->output.capacity() > CONST_PEER_BUFFER_SHRINK_SIZE)
    {
        peer->output.shrink_to_fit();
    }
    peer->get.clear();
    peer->post.clear();
    peer->files.clear();
    peer->json.clear();
    peer->rawcontent.clear();
    if (peer->rawcontent.capacity() > CONST_PEER_BUFFER_SHRINK_SIZE)
    {
        peer->rawcontent.shrink_to_fit();
    }
    peer->val.clear();
    peer->cookie.clear();
    peer->session.clear();
}
asio::awaitable<bool> httpserver::http2_static_file_authority(std::shared_ptr<httppeer> peer)
{
    serverconfig &sysconfigpath = getserversysconfig();
    unsigned int p_s            = static_cast<unsigned int>(sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists.size());
    std::string htmlcontent;
    DEBUG_LOG("static_pre_lists:%zu", sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists.size());
    // all static files
    if (p_s == 0)
    {
        htmlcontent = co_await get_router().co_call_regfun(peer, sysconfigpath.sitehostinfos[peer->host_index].static_pre_method);
        if (htmlcontent.size() == 0)
        {
            co_return true;
        }
        else
        {
            peer->status(403);
            peer->compress = 0;
            co_await http2_send_response(peer);
            co_return false;
        }
    }
    unsigned int j = static_cast<unsigned int>(peer->urlpath.size());
    DEBUG_LOG("sendfilename:%s", peer->urlpath.c_str());
    for (size_t i = 0; i < p_s; i++)
    {
        unsigned int k = static_cast<unsigned int>(sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i].size());
        if (k > j)
        {
            // 前缀比 urlpath 长，不可能匹配，跳过继续
            // prefix longer than urlpath can never match; skip to the next one
            continue;
        }
        if (k > 0)
        {
            unsigned int n = 0;
            for (; n < k; n++)
            {
                if (sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i][n] != peer->urlpath[n + 1])
                {
                    break;
                }
            }
            DEBUG_LOG("check list %u %u", n, k);
            if (n == k)
            {
                DEBUG_LOG("static_pre_lists: %zu %s", i, sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i].c_str());
                // match pre urlpath
                htmlcontent = co_await get_router().co_call_regfun(peer, sysconfigpath.sitehostinfos[peer->host_index].static_pre_method);
                if (htmlcontent.size() == 0)
                {
                    co_return true;
                }
                else
                {
                    peer->status(403);
                    peer->compress = 0;
                    co_await http2_send_response(peer);
                    co_return false;
                }
            }
        }
    }
    DEBUG_LOG("not authority");
    co_return true;
}

// — PHP 文件查找：从原 isuse_fastcgi 里拆出来，只做 php_root_document + rewrite_php_lists 检查，
//    不查路由表（路由预查已在 loop 里完成）、不碰 wwwpath 静态文件判断（wwwpath 里有文件/目录直接走磁盘）。
//    返回 true → 已设 compress=10/linktype，调用方走 fastcgi；false → 没找到，发 404 —
bool httpserver::check_php_dispatch(std::shared_ptr<httppeer> peer)
{
    serverconfig &sysconfigpath = getserversysconfig();
    auto &hostinfo              = sysconfigpath.sitehostinfos[peer->host_index];

    peer->compress = 0;
    peer->linktype = 0;
    peer->output.clear();
    peer->sendfilename.clear();

    if (hostinfo.isuse_php != 1)
    {
        return false;
    }

    DEBUG_LOG("check php file");
    if (peer->pathinfos.empty())
    {
        // no url path: if default index not exist try index.php in php root document
        if (stat_is_regfile(hostinfo.wwwpath + hostinfo.document_index))
        {
            return false;
        }
        if (!hostinfo.php_root_document.empty() &&
            stat_is_regfile(hostinfo.php_root_document + "index.php"))
        {
            // 命中根路径 index.php 回退：fastcgi 侧 linktype==12 已硬编码 index.php，直接走 fastcgi
            peer->compress = 10;
            peer->linktype = 12;
            return true;
        }
        return false;
    }

    for (unsigned int i = 0; i < peer->pathinfos.size(); i++)
    {
        if (!peer->sendfilename.empty())
        {
            peer->sendfilename.append("/");
        }
        peer->sendfilename.append(peer->pathinfos[i]);
        auto const &seg = peer->pathinfos[i];
        if (seg.size() > 4 && seg[seg.size() - 1] == 'p' && seg[seg.size() - 2] == 'h' &&
            seg[seg.size() - 3] == 'p' && seg[seg.size() - 4] == '.')
        {
            // xxx.php exist in php root document
            if (stat_is_regfile(hostinfo.php_root_document + peer->sendfilename))
            {
                peer->compress = 10;
                peer->linktype = (i == 0) ? 10 : (50 + i);
                DEBUG_LOG("is php file %s", peer->sendfilename.c_str());
                return true;
            }
        }
    }

    DEBUG_LOG("check urlpath reg %s", peer->sendfilename.c_str());
    // whole url path exist in wwwpath: static file or directory → 不走 php
    struct stat sessfileinfo;
    std::string tempac = hostinfo.wwwpath + peer->sendfilename;
    memset(&sessfileinfo, 0, sizeof(sessfileinfo));
    if (stat(tempac.c_str(), &sessfileinfo) == 0)
    {
        if (sessfileinfo.st_mode & S_IFREG)
        {
            return false;// wwwpath 里有同名静态文件
        }
        else if (sessfileinfo.st_mode & S_IFDIR)
        {
            // directory, try index.php in php root document
            if (stat_is_regfile(hostinfo.php_root_document + peer->sendfilename + "/index.php"))
            {
                peer->compress = 10;
                peer->linktype = 15;
                peer->sendfilename.append("/index.php");
                return true;
            }
            return false;
        }
    }

    DEBUG_LOG("rewrite_php_lists: %zu", hostinfo.rewrite_php_lists.size());
    // url path not exist in wwwpath, check php rewrite rules
    if (!hostinfo.rewrite_php_lists.empty())
    {
        unsigned int i = 0;
        if (hostinfo.rewrite_php_lists[0].first.empty())
        {
            // empty prefix, default rewrite entry
            if (stat_is_regfile(hostinfo.php_root_document + hostinfo.rewrite_php_lists[0].second))
            {
                peer->compress = 10;
                peer->linktype = 19;
                return true;
            }
            i = 1;
        }
        for (; i < hostinfo.rewrite_php_lists.size(); i++)
        {
            auto const &rewrite_pre = hostinfo.rewrite_php_lists[i].first;
            if (rewrite_pre.size() <= peer->sendfilename.size() &&
                peer->sendfilename.compare(0, rewrite_pre.size(), rewrite_pre) == 0)
            {
                peer->compress = 10;
                peer->linktype = 20 + i;
                return true;
            }
        }
    }
    return false;
}

asio::awaitable<void> httpserver::http2_fastcgi(std::shared_ptr<httppeer> peer)
{
    DEBUG_LOG("http2_fastcgi in");
    peer->parse_session();
    peer->status(200);
    peer->content_type.clear();
    peer->etag.clear();

    co_await co_user_fastcgi_task(peer);

    peer->compress = 0;
    DEBUG_LOG("htttp2 php out");
    co_await http2_send_response(peer);
    co_return;
}
asio::awaitable<void> httpserver::http2loop(std::shared_ptr<httppeer> peer)
{
    bool mark_internal_error = false;
    try
    {
        if (peer->isclose.load(std::memory_order_relaxed))
            co_return;

        // send_compress_enable=0：压缩发送总开关，请求头解析完的最早收口点清掉标志，
        // 之后路由预查 / 静态三层缓存 / 动态链路看到的全是「客户端不支持压缩」状态。
        // 语义与 http1loop 同处一致。
        if (!send_compress_enable)
        {
            peer->state.br = false;
            peer->state.gzip = false;
        }

        serverconfig &sysconfigpath = getserversysconfig();

        // sitepath 必须在预查之前定好：带点 URL 的「先落盘」要用它拼出盘上那个文件
        peer->sitepath = sysconfigpath.getsitewwwpath(peer->host_index);

        // 路由预查：带点 URL 先落盘，然后两段查表；>=0 是命中的 handler 下标
        int routeidx = peer->prefetch_routing();

        // compress==10 是解析阶段的轻量 php 后缀标记；真正要不要走 fastcgi：
        // 先排除注解路由已命中（routeidx>=0 优先），再查 hostinfo.isuse_php 和 php_root_document
#ifdef ENABLE_FASTCGI
        if (peer->compress == 10 && routeidx < 0)
        {
            if (peer->host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[peer->host_index].isuse_php != 1)
            {
                // 本站没开 php 支持，请求 .php → 直接 404，不走动态链
                peer->compress = 0;
            }
            else if (!check_php_dispatch(peer))
            {
                // 开了 php 但找不到对应 .php 文件 → 清零 compress，走正常磁盘/动态链流程
                peer->compress = 0;
            }
            else
            {
                // check_php_dispatch 已设好 compress/linktype/sendfilename，直接走 fastcgi
                co_await http2_fastcgi(peer);
                co_return;
            }
        }
#endif
        // 注解路由命中 → 直接进动态链
        unsigned char sendtype = 0;
        if (routeidx >= 0)
        {
            // 跳过 get_fileinfo，直接进 router 动态链
        }
        else if (!peer->sitepath.empty())
        {
            sendtype = peer->get_fileinfo();
        }
        DEBUG_LOG("http2loop:%s regfun:%d sendtype:%d", peer->sendfilename.c_str(), routeidx, sendtype);
        if (sendtype == 1)
        {
            const bool is_static_pre = peer->host_index < sysconfigpath.sitehostinfos.size() &&
                                       sysconfigpath.sitehostinfos[peer->host_index].is_static_pre;
            DEBUG_LOG("is_static_pre:%d", is_static_pre ? 1 : 0);
            if (is_static_pre)
            {
                // 防盗链钩子读 client.session
                peer->parse_session();
                if ((co_await http2_static_file_authority(peer)))
                {
                    peer->output.clear();
                }
                else
                {
                    co_return;
                }
            }

            // RFC 9110 §14.2：只有 GET 定义了 range handling，HEAD 必须忽略 Range。
            // 少了这层门禁，HEAD + Range 会走进 Range 函数拿 206 + Content-Range。
            // RFC 9110 §14.2: only GET defines range handling; HEAD MUST ignore Range.
            // Without this gate, HEAD + Range enters the range path and answers 206 + Content-Range.
            if (peer->state.rangebytes && peer->method == static_cast<unsigned char>(HEAD_METHOD::GET))
            {
                co_await http2_send_file_range(peer);
                co_return;
            }
            else
            {
                co_await http2_co_send_file(peer);
                co_return;
            }
        }
        else if (sendtype == 2 && peer->host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[peer->host_index].is_show_directory)
        {
            peer->parse_session();
            peer->output = displaydirectory(peer->sendfilename,
                                            peer->urlpath,
                                            peer->get["sort"].as_string(),
                                            sysconfigpath.configpath);
            peer->status(200);
            peer->type("text/html; charset=utf-8");
            peer->compress = 0;

            DEBUG_LOG("htttp2 displaydirectory out");
            co_await http2_send_response(peer);
            co_return;
        }
        else
        {
            DEBUG_LOG("htttp2 pool in %u", peer->stream_id);
            peer->parse_session();
            peer->status(200);
            peer->content_type.clear();
            peer->linktype = 0;
            peer->compress = 0;
            peer->etag.clear();

            DEBUG_LOG("---  htttp2 co handle --------");

            co_await get_router().co_resolve(peer, routeidx);

            if (peer->ischunked)
            {
                // chunked 由 handler 自己负责发送，本协程直接返回。
                co_return;
            }

            DEBUG_LOG("http2_send_content");
            co_await http2_send_response(peer);
            co_return;
        }
    }
    catch (const std::exception &e)
    {
        add_error_lists("http2loop exception: " + std::string(e.what()) + " url: " + peer->urlpath + "\n");
        mark_internal_error = true;
    }
    catch (...)
    {
        // throw int / "text" 这类非 std::exception 的抛出上面那一支接不住。这一路是
        // co_spawn(..., asio::detached) 起的，异常传上去会被那个空完成的 handler 直接丢掉：
        // 这条流既没有响应也没有 RST，客户端只能挂到超时，线上连一条线索都没有
        add_error_lists("http2loop unknown exception url: " + peer->urlpath + "\n");
        mark_internal_error = true;
    }
    if (mark_internal_error)
    {
        DEBUG_LOG("http2loop exception activate_rst_stream");
        // 单流异常不能 GOAWAY 整条连接：async_send_goway 末尾会置 http2_closing，
        // 同连接其它在途流的发送协程全部被静音退出。用 RST_STREAM 只杀这条流，
        // 连接保留，错误码 0x02 (INTERNAL_ERROR) 就是为此定义的。
        if (auto sess = peer->socket_session;
            sess && !sess->isclose.load(std::memory_order_relaxed) &&
            !sess->http2_closing.load(std::memory_order_relaxed))
        {
            // RST 控制帧独立重试，不把死流放回正常发送队列。
            sess->http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_INTERNAL);
            sess->http2_mark_stream_dead(peer);
        }
    }
    co_return;
}

asio::awaitable<void> httpserver::http1_send_file_header([[maybe_unused]] std::shared_ptr<httppeer> peer,
                                                         [[maybe_unused]] std::shared_ptr<client_session> peer_session,
                                                         std::shared_ptr<http1_send_data_t> sq_obj)
{
    peer->status(200);
    peer->length(sq_obj->content_length);
    peer->type(sq_obj->content_type);
    if (peer->compress == 0)
    {
        peer->set_header("accept-ranges", "bytes");
    }
    DEBUG_LOG("start send file");
    peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));

    peer->set_header("etag", sq_obj->etag);

    sq_obj->header = peer->make_http1_header();
    sq_obj->header.append("\r\n");
    // 只建不发：调用方决定头单独出（HEAD/零长度）还是与首块正文 gather 一次出。
    co_return;
}
asio::awaitable<void> httpserver::http1_co_send_304(std::shared_ptr<httppeer> peer, std::shared_ptr<client_session> peer_session, std::shared_ptr<http1_send_data_t> send_file_obj)
{

    DEBUG_LOG("http1_send_file:status 304");
    // 同 h2：L1 命中路已置 compress，304 不得声明载荷编码
    peer->compress = 0;
    peer->status(304);
    peer->length(0);
    peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
    peer->set_header("etag", send_file_obj->etag);
    peer->type(send_file_obj->content_type);
    send_file_obj->content.clear();
    send_file_obj->content = peer->make_http1_header();
    send_file_obj->content.append("\r\n");
    co_await peer_session->async_send_writer(send_file_obj->content);

    co_return;
}
asio::awaitable<void> httpserver::http1_send_file(std::shared_ptr<httppeer> peer,
                                                  std::shared_ptr<client_session> peer_session)
{

    http1_send_queue_pool &send_queue_obj = get_http1_send_queue_pool();
    auto send_file_obj               = send_queue_obj.get_cache_ptr();

    std::shared_ptr<const static_mem_entry> mem_entry;
    std::shared_ptr<const std::string> cached_body;
    // static_file_enable 控制内存静态缓存（L1 raw/codec）：
    // 关闭时大文件仍可命中 L2 压缩缓存或源旁兄弟文件，但 mem_entry 保持为空、原文走 fopen。
    // 默认关闭（无配置键时为 false），shipped server.conf 已设为 1 开启。
    // 源文件进 L1 的资格由 static_cache_file_size 注入（[512K, 8M]，默认 512K）；
    // 落盘压缩上限仍是 send_compress 里的 16M。
    const bool is_small_file = static_file_enable && peer->fileinfo.st_size > 0 &&
        static_cast<std::size_t>(peer->fileinfo.st_size) <= STATIC_MEM_MAX_FILE_SIZE;
    if (is_small_file)
    {
        mem_entry = static_mem_lookup(peer->sendfilename, peer->fileinfo);
        if (!mem_entry)
        {
            std::string file_content;
            if (static_mem_read_file(peer->sendfilename, peer->fileinfo, file_content))
                mem_entry = static_mem_store_raw(peer->sendfilename, peer->fileinfo, std::move(file_content));
        }
    }

    // Level 1 compressed hit: zero file I/O, early return
    if (mem_entry && peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD) &&
        (peer->state.br || peer->state.gzip))
    {
        std::string fext = get_fileext(peer->sendfilename);
        if (fext.size() > 0 && mime_compress.contains(fext))
        {
            std::shared_ptr<const std::string> l1_body;
            if (peer->state.br && mem_entry->br_body)
            { peer->compress = 2; l1_body = mem_entry->br_body; }
            else if (peer->state.gzip && mem_entry->gzip_body)
            { peer->compress = 1; l1_body = mem_entry->gzip_body; }

            if (l1_body)
            {
                send_file_obj->peer           = peer;
                send_file_obj->file_ext       = fext;
                send_file_obj->content_type.clear();
                if (auto mime_iter = mime_map.find(fext); mime_iter != mime_map.end())
                    send_file_obj->content_type = mime_iter->second;
                if (send_file_obj->content_type.empty())
                    send_file_obj->content_type = "application/octet-stream";

                send_file_obj->etag = make_header_etag(mem_entry->file_size, peer->fileinfo.st_mtime + peer->url.size());
                if (peer->etag == send_file_obj->etag)
                {
                    co_await http1_co_send_304(peer, peer_session, send_file_obj);
                    send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                    co_return;
                }

                if (peer->compress == 2)
                    send_file_obj->type = 17;
                else
                    send_file_obj->type = 16;
                send_file_obj->content_length = l1_body->size();

                co_await http1_send_file_header(peer, peer_session, send_file_obj);
                co_await peer_session->async_send_writer(send_file_obj->header, *l1_body);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }
        }
    }

    // 抛出时也归还池对象
    try
    {
        if (!mem_entry)
            send_file_obj->fp.reset(std::fopen(peer->sendfilename.c_str(), "rb"));

        DEBUG_LOG("news http1_send_file %s", peer->sendfilename.c_str());

        // 长度取路由那次 stat 的结果（etag 用的 st_mtime 也来自同一次）：能进到这里说明
        // sendfiletype==1，而它的每条落点都 stat 过同一个 sendfilename 并确认了 S_IFREG。
        long long file_length = static_cast<long long>(peer->fileinfo.st_size);
        if (send_file_obj->fp.get() || mem_entry)
        {
            send_file_obj->peer           = peer;
            send_file_obj->type           = 1;
            send_file_obj->content_length = static_cast<unsigned long long>(file_length);

            send_file_obj->file_ext = get_fileext(peer->sendfilename);

            send_file_obj->content_type.clear();

            if (send_file_obj->file_ext.size() > 0)
            {
                auto mime_iter = mime_map.find(send_file_obj->file_ext);

                if (mime_iter != mime_map.end())
                {
                    send_file_obj->content_type = mime_iter->second;
                }
            }

            if (send_file_obj->content_type.size() == 0)
            {
                if (send_file_obj->content_length > 204800)
                {
                    send_file_obj->content_type = "application/octet-stream";
                }
                else
                {
                    send_file_obj->content_type = "text/plain";
                }
            }

            // etag cache
            send_file_obj->etag = make_header_etag(send_file_obj->content_length, peer->fileinfo.st_mtime + peer->url.size());
            if (peer->etag == send_file_obj->etag)
            {
                co_await http1_co_send_304(peer, peer_session, send_file_obj);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }

            // HEAD：不压缩、不出 body，只回带正确 Content-Length 的响应头（RFC 9110 §9.3.2）
            if (peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
            {
                // 防止沿用上次请求的压缩标记，让响应头误带 Content-Encoding
                peer->compress = 0;
            }
            else
            {
                // compress
                if (peer->state.gzip || peer->state.br)
                {
                    if (send_file_obj->content_length > 0 && send_file_obj->content_length < 16877216 && send_file_obj->file_ext.size() > 0 && mime_compress.contains(send_file_obj->file_ext))
                    {
                        if (send_file_obj->etag.size() > 0)
                        {
                            // 先探源旁预压缩兄弟文件（<src>.br / <src>.gz）；miss 追加查 L2 磁盘缓存
                            // （temp/statichtml 下进程内压缩产出，进程重启后仍在）。两个来源都挂 L1 槽。
                            const bool want_br = peer->state.br;
                            std::string l2_path;
                            {
                                const std::string &tp = get_server_global_var().temp_path;
                                if (!tp.empty() && get_server_global_var().static_file_compress_cache)
                                    l2_path = static_cache_l2_path(
                                        tp, peer->sendfilename, peer->fileinfo, want_br);
                            }
                            bool l2_existed_but_too_big = false;
                            auto sib_body = static_mem_load_sibling_runtime(mem_entry, peer->sendfilename,
                                                                            peer->fileinfo, want_br, l2_path,
                                                                            &l2_existed_but_too_big);
                            if (sib_body)
                            {
                                // 读进来的兄弟压缩体同样落一份 L2 磁盘缓存。
                                static_cache_mirror_sibling(peer, *sib_body, want_br);
                                peer->compress = want_br ? 2 : 1;
                                send_file_obj->type = want_br ? 17 : 16;
                                send_file_obj->content_length = sib_body->size();
                                cached_body = std::move(sib_body);
                            }
                            else
                            {
                                if (mem_entry)
                                    send_file_obj->src_raw = mem_entry->raw;
                                // L2 存在但超过内存上限时不能跳过 exists，否则每请求都会重压。
                                co_await http2_co_send_compress(peer, *send_file_obj,
                                                                !l2_existed_but_too_big);
                                // 同 h2 路径，双压体一次 attach_both 合并发布。
                                if (mem_entry)
                                {
                                    std::string alt_copy;
                                    std::string *bp = nullptr, *gp = nullptr;
                                    if (send_file_obj->type == 17)
                                        bp = &send_file_obj->content;
                                    else if (send_file_obj->type == 16)
                                        gp = &send_file_obj->content;
                                    if (send_file_obj->alt_type == 17 && bp == nullptr)
                                    {
                                        alt_copy = send_file_obj->alt_content;
                                        bp = &alt_copy;
                                    }
                                    else if (send_file_obj->alt_type == 16 && gp == nullptr)
                                    {
                                        alt_copy = send_file_obj->alt_content;
                                        gp = &alt_copy;
                                    }
                                    std::shared_ptr<const std::string> br_body, gzip_body;
                                    static_mem_attach_both(mem_entry, peer->sendfilename, peer->fileinfo, bp, gp, br_body, gzip_body);
                                    cached_body = (send_file_obj->type == 17) ? std::move(br_body)
                                                : (send_file_obj->type == 16) ? std::move(gzip_body)
                                                                              : nullptr;
                                }
                            }
                        }
                    }
                }
            }

            co_await http1_send_file_header(peer, peer_session, send_file_obj);
            // HEAD：头已带正确 Content-Length，不写 body 直接归还槽位
            if (send_file_obj->content_length == 0 || peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
            {
                co_await peer_session->async_send_writer(send_file_obj->header);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }

            if (send_file_obj->type == 1 && mem_entry && mem_entry->raw && !send_file_obj->fp.get() && send_file_obj->current_num == 0)
            {
                co_await peer_session->async_send_writer(send_file_obj->header, *mem_entry->raw);
            }
            else if (send_file_obj->type == 1)
            {
                try
                {
                    unsigned long long readnum = 0;
                    // content_length is the absolute value "range end + 1"; readnum is bytes already
                    // read this call (starts from 0). Must subtract current_num (always 0 for
                    // non-range requests). Do not use the raw absolute value as the upper bound:
                    // Range: bytes=500-599 would read 600 bytes → advertise 100 but actually send
                    // 500, violating the request range and leaking file content.
                    unsigned long long need_send_num = send_file_obj->content_length - send_file_obj->current_num;
                    while (readnum < need_send_num)
                    {
                        // Per-read size must also cap at the remaining bytes — otherwise the
                        // final fread reads a full chunk and overshoots.
                        unsigned int want_num = CONST_HTTP1_FILE_CHUNK_BYTES;
                        if ((need_send_num - readnum) < (unsigned long long)want_num)
                        {
                            want_num = (unsigned int)(need_send_num - readnum);
                        }
                        send_file_obj->content.resize(want_num);
                        if (!send_file_obj->fp.get())
                        {
                            if (readnum == 0)
                            {
                                co_await http1_send_bad_server(peer, peer_session);
                            }
                            peer_session->isclose = true;
                            peer->isclose         = true;
                            peer->state.keepalive = false;
                            break;
                        }
                        unsigned int nread = fread(&send_file_obj->content[0], 1, want_num, send_file_obj->fp.get());
                        if (nread == 0)
                        {
                            ERROR_LOG("static file read failed: %s readnum=%llu need_send_num=%llu want_num=%u ferror=%d feof=%d errno=%d", peer->sendfilename.c_str(), readnum, need_send_num, want_num, ferror(send_file_obj->fp.get()), feof(send_file_obj->fp.get()), errno);
                            // 头还没承诺长度：回 500 再断连，比静默断连可诊断（对齐 h2 撤流 RST）；
                            // 中途失败（readnum>0）200+半截正文已上线，只能断连，不能追加 500。
                            if (readnum == 0)
                            {
                                co_await http1_send_bad_server(peer, peer_session);
                            }
                            peer_session->isclose = true;
                            peer->isclose         = true;
                            peer->state.keepalive = false;
                            break;
                        }
                        send_file_obj->content.resize(nread);
                        // 首块与头 gather 一次写出；读失败时头还没承诺长度，直接断连即可。
                        if (readnum == 0)
                        {
                            co_await peer_session->async_send_writer(send_file_obj->header, send_file_obj->content);
                        }
                        else
                        {
                            co_await peer_session->async_send_writer(send_file_obj->content);
                        }
                        readnum += nread;
                        if (peer_session->isclose)
                        {
                            break;
                        }
                        // 每块（64 KB）刷新一次：6.2 KB/s 的慢下载约 10s 一块，
                        // 对 httpwatch 的 now-60s idle 阈值留足余量。
                        peer_session->time_limit.store(timeid());
                    }
                    send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                    co_return;
                }
                catch (std::exception &e)
                {
                    DEBUG_LOG("http1_send_file exception");
                }

                co_await http1_send_bad_server(peer, peer_session);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }
            else
            {
                // 内存压缩体（type 16/17）：头与正文一次 gather 写出；L1 命中时直接发缓存指针
                if (cached_body)
                    co_await peer_session->async_send_writer(send_file_obj->header, *cached_body);
                else
                    co_await peer_session->async_send_writer(send_file_obj->header, send_file_obj->content);
            }
        }
        else
        {
            co_await http1_send_bad_server(peer, peer_session);
        }
        send_file_obj->content.clear();
        send_queue_obj.back_cache_ptr(std::move(send_file_obj));
    }
    catch (...)
    {
        if (send_file_obj)
        {
            send_queue_obj.back_cache_ptr(send_file_obj);
        }
        throw;
    }
    co_return;
}

asio::awaitable<void> httpserver::http1_send_file_range(std::shared_ptr<httppeer> peer,
                                                        std::shared_ptr<client_session> peer_session)
{

    // 调用方保证 method == GET 且 rangebytes 为真（见 http1loop 的静态文件分派）。
    // HEAD 走 http1_send_file，按完整实体回响应头，不进入本函数。
    http1_send_queue_pool &send_queue_obj = get_http1_send_queue_pool();
    auto send_file_obj               = send_queue_obj.get_cache_ptr();
    // 抛出时也归还池对象
    try
    {
        send_file_obj->fp.reset(std::fopen(peer->sendfilename.c_str(), "rb"));

        DEBUG_LOG("news http1_send_file_range %s", peer->sendfilename.c_str());

        // 长度取路由那次 stat 的结果（etag 用的 st_mtime 也来自同一次）：能进到这里说明
        // sendfiletype==1，而它的每条落点都 stat 过同一个 sendfilename 并确认了 S_IFREG。
        long long file_length = static_cast<long long>(peer->fileinfo.st_size);
        if (send_file_obj->fp.get())
        {
            send_file_obj->peer           = peer;
            send_file_obj->type           = 1;
            send_file_obj->content_length = static_cast<unsigned long long>(file_length);

            send_file_obj->file_ext = get_fileext(peer->sendfilename);

            send_file_obj->content_type.clear();

            if (send_file_obj->file_ext.size() > 0)
            {
                auto mime_iter = mime_map.find(send_file_obj->file_ext);

                if (mime_iter != mime_map.end())
                {
                    send_file_obj->content_type = mime_iter->second;
                }
            }

            if (send_file_obj->content_type.size() == 0)
            {
                if (send_file_obj->content_length > 204800)
                {
                    send_file_obj->content_type = "application/octet-stream";
                }
                else
                {
                    send_file_obj->content_type = "text/plain";
                }
            }

            unsigned long long filesize = send_file_obj->content_length;
            // 后缀范围 bytes=-N 先归一化成绝对范围，再统一做合法性判断。
            // 不能用 "rangebegin > 0 / rangeend > 0" 反推是否给过端点：bytes=0-0 与 bytes=-N 都会读错。
            if (peer->state.rangebytes && peer->state.range_suffix)
            {
                unsigned long long suffix_len = peer->state.rangeend;
                if (suffix_len > filesize)
                {
                    suffix_len = filesize;
                }
                peer->state.rangebegin    = filesize - suffix_len;
                peer->state.rangeend      = (filesize > 0) ? (filesize - 1) : 0;
                peer->state.range_has_end = true;
            }

            // 末端越界不算不可满足：RFC 9110 §14.1.2 要求按 length-1 收敛后回 206，
            // 交给下面 range_has_end 的收敛块处理；只有起点越界和终点早于起点才回 416。
            if (peer->state.rangebegin >= filesize ||
                (peer->state.range_has_end && peer->state.rangeend < peer->state.rangebegin))
            {
                // RFC 9110 §15.5.17：不可满足的 Range 应回 416 + Content-Range: bytes */len
                // （http1_send_bad_request 只会回 400）。
                // 响应头是 Connection: close，这里同步关掉 keep-alive，
                // 避免外层循环继续按长连接等待下一个请求。
                peer->state.keepalive = false;
                co_await http1_send_range_not_satisfiable(peer_session, filesize);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }

            unsigned int statecode = 200;
            if (peer->state.rangebytes)
            {
                send_file_obj->current_num = peer->state.rangebegin;
                statecode                  = 206;
                fseek(send_file_obj->fp.get(), (long long)send_file_obj->current_num, SEEK_SET);
            }
            if (peer->state.range_has_end)
            {
                // 末端越界按 RFC 9110 §14.1.2 收敛到最后一个字节：门槛必须含等号，
                // 只拦 rangeend > filesize 时 rangeend == filesize 声明长度会多出 1 字节
                if (peer->state.rangeend >= filesize)
                {
                    peer->state.rangeend = filesize - 1;
                }
                send_file_obj->content_length = peer->state.rangeend + 1;
                statecode                     = 206;
            }

            peer->status(statecode);
            peer->length(send_file_obj->content_length - send_file_obj->current_num);
            peer->type(send_file_obj->content_type);

            send_file_obj->etag = make_header_etag(filesize, peer->fileinfo.st_mtime + peer->url.size());

            if (statecode == 206)
            {
                peer->set_header("content-range",
                                 "bytes " + std::to_string(send_file_obj->current_num) + "-" + std::to_string(send_file_obj->content_length - 1) + "/" +
                                     std::to_string(filesize));
            }
            else
            {
                peer->set_header("accept-ranges", "bytes");
            }
            DEBUG_LOG("start http1 send file range");
            peer->set_header("last-modified", header_gmttime(peer->fileinfo.st_mtime));
            peer->set_header("etag", send_file_obj->etag);
            send_file_obj->header = peer->make_http1_header();
            send_file_obj->header.append("\r\n");

            // 防御：零长度区间不写正文（分派处的 416 门禁已排除该情况，保留为不变量检查）
            if (send_file_obj->content_length == send_file_obj->current_num)
            {
                co_await peer_session->async_send_writer(send_file_obj->header);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }

            if (send_file_obj->type == 1)
            {
                try
                {
                    unsigned long long readnum = 0;
                    // content_length is the absolute value "range end + 1"; readnum is bytes already
                    // read this call (starts from 0). Must subtract current_num (always 0 for
                    // non-range requests). Do not use the raw absolute value as the upper bound:
                    // Range: bytes=500-599 would read 600 bytes → advertise 100 but actually send
                    // 500, violating the request range and leaking file content.
                    unsigned long long need_send_num = send_file_obj->content_length - send_file_obj->current_num;
                    while (readnum < need_send_num)
                    {
                        // Per-read size must also cap at the remaining bytes — otherwise the
                        // final fread reads a full chunk and overshoots.
                        unsigned int want_num = CONST_HTTP1_FILE_CHUNK_BYTES;
                        if ((need_send_num - readnum) < (unsigned long long)want_num)
                        {
                            want_num = (unsigned int)(need_send_num - readnum);
                        }
                        send_file_obj->content.resize(want_num);
                        if (!send_file_obj->fp.get())
                        {
                            if (readnum == 0)
                            {
                                co_await http1_send_bad_server(peer, peer_session);
                            }
                            peer_session->isclose = true;
                            peer->isclose         = true;
                            peer->state.keepalive = false;
                            break;
                        }
                        unsigned int nread = fread(&send_file_obj->content[0], 1, want_num, send_file_obj->fp.get());
                        if (nread == 0)
                        {
                            ERROR_LOG("static file read failed: %s readnum=%llu need_send_num=%llu want_num=%u ferror=%d feof=%d errno=%d", peer->sendfilename.c_str(), readnum, need_send_num, want_num, ferror(send_file_obj->fp.get()), feof(send_file_obj->fp.get()), errno);
                            // 头还没承诺长度：回 500 再断连，比静默断连可诊断（对齐 h2 撤流 RST）；
                            // 中途失败（readnum>0）200+半截正文已上线，只能断连，不能追加 500。
                            if (readnum == 0)
                            {
                                co_await http1_send_bad_server(peer, peer_session);
                            }
                            peer_session->isclose = true;
                            peer->isclose         = true;
                            peer->state.keepalive = false;
                            break;
                        }
                        send_file_obj->content.resize(nread);
                        // 首块与头 gather 一次写出；读失败时头还没承诺长度，直接断连即可。
                        if (readnum == 0)
                        {
                            co_await peer_session->async_send_writer(send_file_obj->header, send_file_obj->content);
                        }
                        else
                        {
                            co_await peer_session->async_send_writer(send_file_obj->content);
                        }
                        readnum += nread;
                        if (peer_session->isclose)
                        {
                            break;
                        }
                        // 每块（64 KB）刷新一次：6.2 KB/s 的慢下载约 10s 一块，
                        // 对 httpwatch 的 now-60s idle 阈值留足余量。
                        peer_session->time_limit.store(timeid());
                    }
                    send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                    co_return;
                }
                catch (std::exception &e)
                {
                    DEBUG_LOG("http1_send_file exception");
                }

                co_await http1_send_bad_server(peer, peer_session);
                send_queue_obj.back_cache_ptr(std::move(send_file_obj));
                co_return;
            }
        }
        else
        {
            co_await http1_send_bad_server(peer, peer_session);
        }
        send_queue_obj.back_cache_ptr(std::move(send_file_obj));
    }
    catch (...)
    {
        if (send_file_obj)
        {
            send_queue_obj.back_cache_ptr(send_file_obj);
        }
        throw;
    }
    co_return;
}

asio::awaitable<void> httpserver::http1_send_status_content(std::shared_ptr<httppeer> peer, unsigned int status_code, const std::string &bodycontent)
{
    peer->status(status_code);
    peer->type("text/html; charset=utf-8");
    peer->length(bodycontent.size());
    std::string htmlcontent = peer->make_http1_header();
    htmlcontent.append("\r\n");
    // HEAD：Content-Length 保留 GET 会发的长度，但正文不写
    if (peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD))
    {
        htmlcontent.append(bodycontent);
    }
    co_await peer->socket_session->async_send_writer(htmlcontent);
    co_return;
}
asio::awaitable<bool> httpserver::http1_static_file_authority(std::shared_ptr<httppeer> peer)
{
    serverconfig &sysconfigpath = getserversysconfig();
    unsigned int p_s            = static_cast<unsigned int>(sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists.size());
    std::string htmlcontent;
    DEBUG_LOG("static_pre_lists:%zu", sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists.size());
    // all static files
    if (p_s == 0)
    {
        htmlcontent = co_await get_router().co_call_regfun(peer, sysconfigpath.sitehostinfos[peer->host_index].static_pre_method);
        if (htmlcontent.size() == 0)
        {
            co_return true;
        }
        else
        {
            htmlcontent.append(peer->output);
            co_await http1_send_status_content(peer, 403, htmlcontent);
            co_return false;
        }
    }
    unsigned int j = static_cast<unsigned int>(peer->urlpath.size());
    DEBUG_LOG("sendfilename:%s", peer->urlpath.c_str());
    for (size_t i = 0; i < p_s; i++)
    {
        unsigned int k = static_cast<unsigned int>(sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i].size());
        if (k > j)
        {
            // 前缀比 urlpath 长，不可能匹配，跳过继续
            // prefix longer than urlpath can never match; skip to the next one
            continue;
        }
        if (k > 0)
        {
            unsigned int n = 0;
            for (; n < k; n++)
            {
                if (sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i][n] != peer->urlpath[n + 1])
                {
                    break;
                }
            }
            DEBUG_LOG("check list %u %u", n, k);
            if (n == k)
            {
                DEBUG_LOG("static_pre_lists: %zu %s", i, sysconfigpath.sitehostinfos[peer->host_index].static_pre_lists[i].c_str());
                // match pre urlpath
                htmlcontent = co_await get_router().co_call_regfun(peer, sysconfigpath.sitehostinfos[peer->host_index].static_pre_method);
                if (htmlcontent.size() == 0)
                {
                    co_return true;
                }
                else
                {
                    htmlcontent.append(peer->output);
                    co_await http1_send_status_content(peer, 403, htmlcontent);
                    co_return false;
                }
            }
        }
    }
    DEBUG_LOG("not authority");
    co_return true;
}

void httpserver::add_error_lists(const std::string &log_item)
{
    std::unique_lock<std::mutex> lock(log_mutex);
    error_loglist.emplace_back(log_item);
    lock.unlock();
}
// 旧的同步业务派单通路（无调用点，整块保留备查）：
//   协程里 co_await co_user_task(peer) → 把 awaitable 的 handler 存进 peer->user_code_handler_call，
//   再把整个 peer 投进 clientrunpool 的 clienttasks；协程就地挂起（帧在堆上，不占 io 线程），
//   业务线程 pop 到它以后用 router::resolve 把整条链同步跑完，跑完取 handler 用
//   asio::dispatch(*io_context, handler(1)) 唤醒。
// 两个洞：池 isclose_add/isstop 时 addclient 不入队也不调 handler，协程永久挂起（peer 与 h2 stream
// 不回收）；一整条链只占一格任务，步与步之间回不到 io 池。现在由 router::co_resolve 逐步派单
// （协程线程池唤醒），业务线程跑完那一步就回队列取下一格。
// 注意：co_user_fastcgi_task 仍然活着（http1_fastcgi / http2_fastcgi 用它挂 handler 到
// user_code_handler_call，由 fastcgi::send_exit 唤醒），别一起当死码处理。
// asio::awaitable<size_t> httpserver::co_user_task(std::shared_ptr<httppeer> peer, asio::use_awaitable_t<> h)
// {
//     auto initiate = [self = this](asio::detail::awaitable_handler<asio::any_io_executor, size_t> &&handler,
//                                   std::shared_ptr<httppeer> in_peer) mutable
//     {
//         in_peer->user_code_handler_call.push_back(std::move(handler));
//         self->clientrunpool.addclient(in_peer);
//     };
//     return asio::async_initiate<asio::use_awaitable_t<>, void(size_t)>(initiate, h, peer);
// }
asio::awaitable<size_t> httpserver::co_client_session_task(std::shared_ptr<client_session> peer_session, asio::use_awaitable_t<> h)
{
    auto initiate = [](asio::detail::awaitable_handler<asio::any_io_executor, size_t> &&handler,
                       std::shared_ptr<client_session> in_session) mutable
    {
        {
            std::unique_lock lk(in_session->wake_ring_consumer_mutex);
            in_session->user_code_handler_call.push_back(std::move(handler));
        }
        // 登记先于复查，post_write 的"发布帧"与"取续体"同在 send_mutex 临界区：
        // 它先入环则这里看到非空、立刻自唤；它后入环则它那边取得刚登记的续体。
        // 两条路都封死了，不需要超时兜底。关闭判据一起复查，否则 stop 先到会把续体留到这。
        bool has_item = false;
        if (in_session->send_ring_queue)
        {
            std::unique_lock lk(in_session->send_ring_queue->send_mutex);
            has_item = in_session->send_ring_queue->head_.load(std::memory_order_acquire) !=
                           in_session->send_ring_queue->tail_.load(std::memory_order_acquire) ||
                       !in_session->http2_send_queue.empty() ||
                       in_session->http2_closing.load(std::memory_order_acquire) ||
                       in_session->half_close || in_session->isclose || in_session->iserror;
        }
        else
        {
            // H1 复用 http2_send_queue，且不分配普通字节环。
            has_item = !in_session->http2_send_queue.empty() ||
                       in_session->http2_closing.load(std::memory_order_acquire) ||
                       in_session->half_close || in_session->isclose || in_session->iserror;
        }
        if (has_item)
        {
            in_session->wake_ring_consumer();
        }
    };
    return asio::async_initiate<asio::use_awaitable_t<>, void(size_t)>(initiate, h, peer_session);
}

asio::awaitable<size_t> httpserver::co_user_fastcgi_task(std::shared_ptr<httppeer> peer, asio::use_awaitable_t<> h)
{
    auto initiate = [self = this](asio::detail::awaitable_handler<asio::any_io_executor, size_t> &&handler,
                                  std::shared_ptr<httppeer> in_peer) mutable
    {
        serverconfig &sysconfigpath = getserversysconfig();
        in_peer->user_code_handler_call.push_back(std::move(handler));
        std::shared_ptr<http::fastcgi> fcgi = std::make_shared<http::fastcgi>();
        fcgi->peer_ptr                      = in_peer;
        fcgi->host                          = sysconfigpath.sitehostinfos[in_peer->host_index].fastcgi_host;// "127.0.0.1";
        fcgi->port                          = sysconfigpath.sitehostinfos[in_peer->host_index].fastcgi_port;// 9000
        fcgi->add_error_msg                 = std::bind(&httpserver::add_error_lists, self, std::placeholders::_1);
        fcgi->server_ioc                    = self->io_context.get();
        client_context &fcgi_content        = get_client_context_obj();

        fcgi_content.add_fastcgi_task(fcgi);
    };
    return asio::async_initiate<asio::use_awaitable_t<>, void(size_t)>(initiate, h, peer);
}
asio::awaitable<void> httpserver::http1_fastcgi(std::shared_ptr<httppeer> peer)
{
    DEBUG_LOG("http1_fastcgi php in");
    peer->parse_session();
    peer->status(200);
    peer->content_type.clear();
    peer->etag.clear();

    co_await co_user_fastcgi_task(peer);

    if (peer->get_status() < 100)
    {
        peer->status(200);
    }
    if (!peer->isset_type())
    {
        peer->type("text/html; charset=utf-8");
    }
    DEBUG_LOG("http1_fastcgi php out");
    peer->compress = 0;
    // HEAD：只发头；Content-Length 仍是 GET 会发的长度
    if (peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
    {
        peer->length(peer->output.size());
        std::string htmlcontent = peer->make_http1_header();
        htmlcontent.append("\r\n");
        co_await peer->socket_session->async_send_writer(htmlcontent);
        clear_peer_data(peer);
        co_return;
    }
    if (peer->state.gzip)
    {
        if (str_casecmp(peer->content_type, "text/html; charset=utf-8") ||
            str_casecmp(peer->content_type, "application/json") ||
            str_casecmp(peer->content_type, "text/html") ||
            str_casecmp(peer->content_type, "application/json; charset=utf-8"))
        {
            if (peer->output.size() > 100)
            {
                std::string tempcompress;
                if (compress(peer->output.data(), peer->output.size(), tempcompress, Z_DEFAULT_COMPRESSION) == Z_OK)
                {
                    // peer->output   = tempcompress;
                    peer->compress = 1;
                    peer->length(tempcompress.size());
                    peer->output = peer->make_http1_header();
                    peer->output.append("\r\n");
                    peer->output.append(tempcompress);
                    co_await peer->socket_session->async_send_writer(peer->output);
                    co_return;
                }
            }
        }
    }
    peer->length(peer->output.size());
    std::string htmlcontent = peer->make_http1_header();
    htmlcontent.append("\r\n");
    htmlcontent.append(peer->output);
    co_await peer->socket_session->async_send_writer(htmlcontent);
    clear_peer_data(peer);
    co_return;
}
asio::awaitable<void> httpserver::http1loop(std::shared_ptr<httppeer> peer,
                                            std::shared_ptr<client_session> peer_session)
{
    if (peer->socket_session == nullptr)
    {
        peer->socket_session = peer_session->get_ptr();
    }

    // 字节一旦写向客户端就只能断连：这时再补一段 500，客户端会把它当成上一段响应的正文
    bool wrotetoclient = false;
    bool catched       = false;
    std::string excepttext;
    try
    {
        // send_compress_enable=0：最早收口点清压缩标志，见 http2loop 同处注释
        if (!send_compress_enable)
        {
            peer->state.br = false;
            peer->state.gzip = false;
        }

        serverconfig &sysconfigpath = getserversysconfig();

        // sitepath 必须在预查之前定好：带点 URL 的「先落盘」要用它拼出盘上那个文件
        peer->sitepath = sysconfigpath.getsitewwwpath(peer->host_index);

        // 路由预查：带点 URL 先落盘，然后两段查表；>=0 是命中的 handler 下标
        int routeidx = peer->prefetch_routing();

        // compress==10 是解析阶段的轻量 php 后缀标记；真正要不要走 fastcgi：
        // 先排除注解路由已命中（routeidx>=0 优先），再查 hostinfo.isuse_php 和 php_root_document
#ifdef ENABLE_FASTCGI
        if (peer->compress == 10 && routeidx < 0)
        {
            if (peer->host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[peer->host_index].isuse_php != 1)
            {
                // 本站没开 php 支持，请求 .php → 直接 404
                peer->compress = 0;
            }
            else if (!check_php_dispatch(peer))
            {
                // 开了 php 但找不到对应 .php 文件 → 清零 compress，走正常磁盘/动态链流程
                peer->compress = 0;
            }
            else
            {
                // check_php_dispatch 已设好 compress/linktype/sendfilename，直接走 fastcgi
                wrotetoclient = true;
                co_await http1_fastcgi(peer);
                co_return;
            }
        }
#endif

        // 注解路由命中 → 直接进动态链
        unsigned char sendtype = 0;
        if (routeidx >= 0)
        {
            // 跳过 get_fileinfo，直接进 router 动态链
        }
        else if (!peer->sitepath.empty())
        {
            sendtype = peer->get_fileinfo();
        }

        DEBUG_LOG("http1loop:%s regfun:%d sendtype:%d", peer->sendfilename.c_str(), routeidx, sendtype);
        if (sendtype == 1)
        {
            if (peer->host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[peer->host_index].is_static_pre)
            {
                // 防盗链钩子读 client.session
                peer->parse_session();
                // 防盗链不通过时它自己把 403 写出去了，所以从这里开始算「已经发过字节」
                wrotetoclient = true;
                if ((co_await http1_static_file_authority(peer)))
                {
                    peer->output.clear();
                }
                else
                {
                    co_return;
                }
            }

            // 同 http2loop：RFC 9110 §14.2，Range 只对 GET 有意义。
            // Same as http2loop: RFC 9110 §14.2 — Range only applies to GET.
            if (peer->state.rangebytes && peer->method == static_cast<unsigned char>(HEAD_METHOD::GET))
            {
                wrotetoclient = true;
                co_await http1_send_file_range(peer, peer_session);
            }
            else
            {
                wrotetoclient = true;
                co_await http1_send_file(peer, peer_session);
            }
            co_return;
        }
        else if (sendtype == 2 && peer->host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[peer->host_index].is_show_directory)
        {
            peer->parse_session();
            peer->output = displaydirectory(peer->sendfilename,
                                            peer->urlpath,
                                            peer->get["sort"].as_string(),
                                            sysconfigpath.configpath);
            peer->status(200);
            peer->type("text/html; charset=utf-8");
            peer->compress = 0;
            // HEAD 不做压缩（没有 body 可压），否则 Content-Encoding 与正文对不上
            if (peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD) && (peer->state.gzip || peer->state.br))
            {
                if (str_casecmp(peer->content_type, "text/html; charset=utf-8") ||
                    str_casecmp(peer->content_type, "application/json") ||
                    str_casecmp(peer->content_type, "text/html") ||
                    str_casecmp(peer->content_type, "application/json; charset=utf-8"))
                {
                    if (peer->output.size() > 100)
                    {
                        std::string tempcompress;
                        bool compressed_ok = false;
                        if (peer->state.br)
                        {
                            // 动态输出是否走快速档由调用方按 PAOZHU_BROTLI_DYNAMIC_QUALITY
                            // 决定（定义→brotli_encode_dynamic，未定义→通用 brotli_encode）。
                            // Caller picks the tier via PAOZHU_BROTLI_DYNAMIC_QUALITY.
#ifdef PAOZHU_BROTLI_DYNAMIC_QUALITY
                            compressed_ok = brotli_encode_dynamic(peer->output, tempcompress);
#else
                            compressed_ok = brotli_encode(peer->output, tempcompress);
#endif
                            if (compressed_ok)
                            {
                                peer->compress = 2;
                            }
                        }
                        else if (peer->state.gzip && compress(peer->output.data(), peer->output.size(), tempcompress, Z_DEFAULT_COMPRESSION) == Z_OK)
                        {
                            // peer->output   = tempcompress;
                            peer->compress = 1;
                            compressed_ok  = true;
                        }

                        if (compressed_ok)
                        {
                            peer->length(tempcompress.size());
                            peer->output = peer->make_http1_header();
                            peer->output.append("\r\n");
                            peer->output.append(tempcompress);
                            wrotetoclient = true;
                            co_await peer_session->async_send_writer(peer->output);
                            clear_peer_data(peer);
                            co_return;
                        }
                        // 压缩失败：回退为不压缩，避免响应头声明了 Content-Encoding 而内容未压缩
                        peer->compress = 0;
                    }
                }
            }
            peer->length(peer->output.size());
            std::string htmlcontent = peer->make_http1_header();
            htmlcontent.append("\r\n");
            wrotetoclient = true;
            if (peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
            {
                // HEAD：头已带 Content-Length，不写 body（RFC 9110 §9.3.2）
                co_await peer_session->async_send_writer(htmlcontent);
            }
            else
            {
                htmlcontent.append(peer->output);
                co_await peer_session->async_send_writer(htmlcontent);
            }
            clear_peer_data(peer);
            co_return;
        }
        else
        {
            DEBUG_LOG("---  http1 dynamic --------");
            peer->linktype = 0;
            peer->parse_session();
            peer->compress = 0;
            peer->status(200);
            peer->content_type.clear();
            peer->etag.clear();
            peer->output.clear();

            DEBUG_LOG("---  http1 co handle %s--------", peer->sendfilename.c_str());

            // — v6: 链的执行统一在 router::co_resolve —
            // sync pre/regfun → ThreadPool，coro → 就地 co_await
            co_await get_router().co_resolve(peer, routeidx);

            if (peer->ischunked)
            {
                co_return;
            }

            if (peer->get_status() < 100)
            {
                peer->status(200);
            }
            // 默认 Content-Type 在链跑完之后、由 isset_type() 把关补：co_resolve 期间 content_type
            // 保持"未设置"，业务 handler 内部可用 isset_type() 判断自己有没有设过类型；没设才落到 text/html。
            if (!peer->isset_type())
            {
                peer->type("text/html; charset=utf-8");
            }

            // HEAD 不做压缩：没有 body 可压；压了 content_length 与正文对不上（RFC 9110 §9.3.2）
            if (peer->compress == 0 && peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD) && (peer->state.gzip || peer->state.br))
            {
                if (str_casecmp(peer->content_type, "text/html; charset=utf-8") ||
                    str_casecmp(peer->content_type, "application/json") ||
                    str_casecmp(peer->content_type, "text/html") ||
                    str_casecmp(peer->content_type, "application/json; charset=utf-8"))
                {
                    if (peer->output.size() > 100)
                    {
                        std::string tempcompress;
                        bool compressed_ok = false;
                        if (peer->state.br)
                        {
                            // 动态输出是否走快速档由调用方按 PAOZHU_BROTLI_DYNAMIC_QUALITY
                            // 决定（定义→brotli_encode_dynamic，未定义→通用 brotli_encode）。
                            // Caller picks the tier via PAOZHU_BROTLI_DYNAMIC_QUALITY.
#ifdef PAOZHU_BROTLI_DYNAMIC_QUALITY
                            compressed_ok = brotli_encode_dynamic(peer->output, tempcompress);
#else
                            compressed_ok = brotli_encode(peer->output, tempcompress);
#endif
                            if (compressed_ok)
                            {
                                peer->compress = 2;
                            }
                        }
                        else if (peer->state.gzip && compress(peer->output.data(), peer->output.size(), tempcompress, Z_DEFAULT_COMPRESSION) == Z_OK)
                        {
                            // peer->output   = tempcompress;
                            peer->compress = 1;
                            compressed_ok  = true;
                        }

                        if (compressed_ok)
                        {
                            peer->length(tempcompress.size());
                            std::string htmlcontent = peer->make_http1_header();
                            htmlcontent.append("\r\n");
                            wrotetoclient = true;

                            if (!peer_session->isssl)
                            {
                                auto *sock = peer_session->socket.get();
                                auto total = htmlcontent.size() + tempcompress.size();
                                if (sock != nullptr && total <= HTTP1_OPTIMISTIC_WRITE_LIMIT && sock->is_open())
                                {
                                    // write_some 需要非阻塞 socket，accept 出的 socket 是阻塞模式
                                    // fcntl 失败则不进快路，落回发送环，避免 sync_send 的 poll_write(-1) 停摆
                                    asio::error_code ec;
                                    if (!sock->non_blocking())
                                    {
                                        sock->non_blocking(true, ec);
                                    }
                                    if (!ec)
                                    {
                                        // 头 + 体两段交给一次 writev：既不 memcpy 拼合并缓冲
                                        // （那块 char[4096] 压在协程帧上，每条在途响应都占着），
                                        // 也比分两次 write_some 少一次系统调用。
                                        const std::size_t hsz = htmlcontent.size();
                                        const std::size_t bsz = tempcompress.size();
                                        std::size_t hn = sock->write_some(
                                            std::array<asio::const_buffer, 2>{
                                                asio::const_buffer(htmlcontent.data(), hsz),
                                                asio::const_buffer(tempcompress.data(), bsz)},
                                            ec);
                                        if (hn > 0)
                                        {
                                            // writev 按序列顺序填充，一个偏移就定得出两段各自还剩多少；
                                            // 零长度段 asio 会跳过（实测 write_some / async_write 都正常），
                                            // 所以补发只有一条形状，不必分"停在头里"和"越过头界"。
                                            if (hn < hsz + bsz)
                                            {
                                                const std::size_t hoff = hn < hsz ? hn : hsz;
                                                const std::size_t boff = hn - hoff;
                                                co_await asio::async_write(*sock,
                                                    std::array<asio::const_buffer, 2>{
                                                        asio::const_buffer(htmlcontent.data() + hoff, hsz - hoff),
                                                        asio::const_buffer(tempcompress.data() + boff, bsz - boff)},
                                                    asio::use_awaitable);
                                            }
                                            DEBUG_LOG("---  http1 compress fast-path --------");
                                            clear_peer_data(peer);
                                            co_return;
                                        }
                                        // hn == 0：一个字节都没进内核（含 would_block），整段落回发送环
                                    }
                                }
                            }

                            co_await peer_session->async_send_writer(htmlcontent, tempcompress);
                            DEBUG_LOG("---  http1 compress send --------");
                            clear_peer_data(peer);
                            co_return;
                        }
                        // 压缩失败：回退为不压缩，避免响应头声明了 Content-Encoding 而内容未压缩
                        peer->compress = 0;
                    }
                }
            }
            peer->length(peer->output.size());
            std::string htmlcontent = peer->make_http1_header();
            htmlcontent.append("\r\n");
            wrotetoclient = true;
            // 普通动态响应走 peer 级 H1 发送队列：这里只负责把完整响应
            // 拼进 peer->output 并入队，socket 写出交给唯一 writer。
            // Connection: close 仍走同步路径，避免请求循环先退出时丢尾部。
            if (peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD))
            {
                // HEAD：只写头，不带 body（RFC 9110 §9.3.2）
                peer->output = std::move(htmlcontent);
            }
            else
            {
                htmlcontent.append(peer->output);
                peer->output = std::move(htmlcontent);
            }
            // 队列空 = writer 没有在途响应（出队发生在 async_write 完成之后），本协程
            // 此刻独占 socket。小响应先试一次非阻塞 write_some，整笔进内核就不入队，
            // 保留 main 的 baseline 快路；没写完/写不进就回落到队列或同步 async_write。
            // 参考 websocket/MQTT 共用 send loop 的同一段快路。普通档也走这里 ——
            // 否则串行 keepalive 的每条响应都要多一次入队/唤醒，实测会掉约 9%。
            if (!peer_session->isssl && peer_session->http2_send_queue.empty() &&
                peer->output.size() <= HTTP1_OPTIMISTIC_WRITE_LIMIT)
            {
                auto *sock = peer_session->socket.get();
                if (sock != nullptr && sock->is_open())
                {
                    asio::error_code ec;
                    if (!sock->non_blocking())
                    {
                        sock->non_blocking(true, ec);
                    }
                    if (!ec)
                    {
                        std::size_t written = sock->write_some(
                            asio::const_buffer(peer->output.data(), peer->output.size()), ec);
                        if (written == peer->output.size())
                        {
                            DEBUG_LOG("---  http1 output fast-path --------");
                            clear_peer_data(peer);
                            co_return;
                        }
                        if (written > 0)
                        {
                            co_await asio::async_write(
                                *sock,
                                asio::const_buffer(peer->output.data() + written,
                                                   peer->output.size() - written),
                                asio::use_awaitable);
                            DEBUG_LOG("---  http1 output fast-path --------");
                            clear_peer_data(peer);
                            co_return;
                        }
                    }
                }
            }
            if (peer->state.keepalive && peer_session->h1_send_queue_add(peer))
            {
                // writer 只在第一次真正入队时启动：baseline / Connection: close
                // 的响应直接写出、从不入队，也就不再为它们 co_spawn 一个协程。
                if (!peer_session->h1_send_writer_started)
                {
                    peer_session->h1_send_writer_started = true;
                    asio::co_spawn(peer_session->strand_, ring_send_http1_loop(peer_session), asio::detached);
                }
                co_return;
            }
            co_await peer_session->async_send_writer(peer->output);
            DEBUG_LOG("---  http1 output send --------");
            clear_peer_data(peer);
        }
        co_return;
    }
    catch (const std::exception &e)
    {
        catched    = true;
        excepttext = e.what();
    }
    catch (...)
    {
        // throw int / "text" 这类非 std::exception 的抛出上一支接不住
        catched    = true;
        excepttext = "unknown exception";
    }
    if (catched)
    {
        // 抛出原因只进错误日志：回给客户端的是固定文案的 500，内部异常文本不外泄
        add_error_lists("http1loop exception: " + excepttext + " url: " + peer->urlpath + "\n");
        // 一个字节都没发过才补 500；否则只能把连接关掉，让客户端按「响应不完整」处理
        if (!wrotetoclient && !peer->ischunked)
        {
            co_await http1_send_bad_server(peer, peer_session);
        }
        peer->state.keepalive = false;
    }
    co_return;
}
asio::awaitable<void> httpserver::http1_send_bad_server(std::shared_ptr<httppeer> peer,
                                                        std::shared_ptr<client_session> peer_session)
{
    std::string str       = "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/html; charset=utf-8\r\nConnection: "
                            "close\r\nContent-Length: ";
    std::string stfilecom = "<h3>500 Internal Server Error</h3>";
    // 正文是 text/html，urlpath 由客户端控制，必须先转义
    // (body is text/html and urlpath is client-controlled — escape it first)
    stfilecom.append("<hr /><p>File: " + http::html_encode(peer->urlpath) + " Access is denied!</p>");
    str.append(std::to_string(stfilecom.size()));
    str.append("\r\n\r\n");
    str.append(stfilecom);
    // peer_session->send_data(str);
    co_await peer_session->async_send_writer(str);
    co_return;
}
asio::awaitable<void> httpserver::http1_send_bad_request(unsigned int error_code, std::shared_ptr<client_session> peer_session)
{
    // error_code 通常是解析器内部诊断码（形如 40095）；站点上传限额返回的 403 本身就是 HTTP 状态码。
    std::string status_text = (error_code == 403) ? "403 Forbidden" : "400 Bad Request";
    std::string stfilecom   = "<h3>" + status_text + "</h3>";
    stfilecom.append("<hr /><p>Error Code: " + std::to_string(error_code) + "</p>");
    std::string str = "HTTP/1.1 " + status_text +
                      "\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: ";
    str.append(std::to_string(stfilecom.size()));
    str.append("\r\n\r\n");
    str.append(stfilecom);
    // peer_session->send_data(str);
    co_await peer_session->async_send_writer(str);
    co_return;
}

asio::awaitable<void> httpserver::http1_send_range_not_satisfiable(std::shared_ptr<client_session> peer_session, unsigned long long file_size)
{
    // RFC 9110 §15.5.17：416 且必须带 Content-Range: bytes */<complete-length>，
    // 让客户端知道该资源的真实长度，从而重新发起合法的 Range。
    // RFC 9110 §15.5.17: 416 MUST carry Content-Range: bytes */<complete-length> so the
    // client learns the real resource length and can retry with a satisfiable range.
    std::string body = "<h3>416 Range Not Satisfiable</h3>";
    std::string str  = "HTTP/1.1 416 Range Not Satisfiable\r\n"
                       "Content-Type: text/html; charset=utf-8\r\n"
                       "Content-Range: bytes */" +
                      std::to_string(file_size) + "\r\n"
                                                  "Connection: close\r\nContent-Length: " +
                      std::to_string(body.size()) +
                      "\r\n\r\n" + body;
    co_await peer_session->async_send_writer(str);
    co_return;
}
asio::awaitable<void> httpserver::http1_send_method_not_allowed(std::shared_ptr<client_session> peer_session)
{
    // H3 补齐：PUT/DELETE/TRACE/CONNECT 属于有意不支持的方法，统一回 405 + Connection: close，
    // 这样声明了 body 的请求不会留下「未消费的字节」被下一轮当成新请求解析。
    std::string stfilecom = "<h3>405 Method Not Allowed</h3><hr /><p>Allow: ";
    stfilecom.append(http_supported_methods_text.data(), http_supported_methods_text.size());
    stfilecom.append("</p>");
    std::string str = "HTTP/1.1 405 Method Not Allowed\r\nAllow: ";
    str.append(http_supported_methods_text.data(), http_supported_methods_text.size());
    str.append("\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: ");
    str.append(std::to_string(stfilecom.size()));
    str.append("\r\n\r\n");
    str.append(stfilecom);
    co_await peer_session->async_send_writer(str);
    co_return;
}
asio::awaitable<void> httpserver::http1_send_not_implemented(std::shared_ptr<client_session> peer_session)
{
    // 方法名不在框架认得的表里（例如 PATCH）：回 501 + Connection: close，请求不进业务。
    // 这里必须关连接：这类方法的正文没人消费，留下的字节下一轮会被当成新请求解析。
    // 状态行手写，不走 httppeer::make_http1_header()，所以与状态码文案表无关。
    std::string stfilecom = "<h3>501 Not Implemented</h3>";
    std::string str       = "HTTP/1.1 501 Not Implemented\r\n"
                            "Content-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: ";
    str.append(std::to_string(stfilecom.size()));
    str.append("\r\n\r\n");
    str.append(stfilecom);
    co_await peer_session->async_send_writer(str);
    co_return;
}

int httpserver::checkhttp2(std::shared_ptr<client_session> peer_session)
{
    if (peer_session->_cache_data[0] == 0x50 && peer_session->_cache_data[1] == 0x52 &&
        peer_session->_cache_data[2] == 0x49 && peer_session->_cache_data[3] == 0x20 &&
        peer_session->_cache_data[4] == 0x2A && peer_session->_cache_data[5] == 0x20)
    {
        peer_session->httpv = 2;
        return 2;
    }
    else if (peer_session->_cache_data[0] == 'r' && peer_session->_cache_data[1] == 'p' &&
             peer_session->_cache_data[2] == 'c' && peer_session->_cache_data[3] == 0x20)
    {
        //rpc
        peer_session->httpv = 7;
        return 7;
    }
    else if (peer_session->_cache_data[0] == 't' && peer_session->_cache_data[1] == 'c' &&
             peer_session->_cache_data[2] == 'p' && peer_session->_cache_data[3] == 0x20)
    {
        //tcp
        peer_session->httpv = 8;
        return 8;
    }
    else if (peer_session->_cache_data[0] == 0x10)
    {
        //mqtt CONNECT fixed header: 0x10 = type 1 << 4, no flags
        peer_session->httpv = 9;
        return 9;
    }
    else
    {
        peer_session->httpv = 1;
        return 1;
    }
}
void httpserver::add_nullptrlog(const std::string &logstrb)
{
    std::string log_item;
    log_item.append("cache data malloc empty for empty peer_session->_cache_data ");
    log_item.push_back(0x20);
    log_item.append(logstrb);
    log_item.push_back('\n');
    std::unique_lock<std::mutex> lock(log_mutex);
    error_loglist.emplace_back(log_item);
    lock.unlock();
}

bool client_session::h1_send_queue_add(std::shared_ptr<httppeer> peer)
{
    // 只在连接 strand 上调用；http1loop 已经填好 peer->output。
    // 复用 HTTP/2 的发送队列和入队闸：连接只可能是 H1 或 H2，消费者不会混用。
    return http2_send_queue_add(std::move(peer));
}

void client_session::h1_stop_send_writer()
{
    // 升级为 WebSocket / h2c 后 socket 换由另一个 writer 负责。H1 writer
    // 必须退出，否则它仍挂在共享的 http2_send_queue 上，会抢走 H2 peer
    // 并按 H1 的写法直接写 peer->output。
    h1_send_writer_stop.store(true, std::memory_order_release);
    wake_ring_consumer();
}

#ifdef BENCHMARK
// write_some 只写出一部分时，从 const_buffer 序列头部丢掉已发送的字节，
// 剩余部分继续 async_write。序列就地修改，调用方随后丢弃即可。
static void h1_consume_sent_buffers(std::vector<asio::const_buffer> &bufs, std::size_t n)
{
    std::size_t drop = 0;
    while (drop < bufs.size() && n >= bufs[drop].size())
    {
        n -= bufs[drop].size();
        ++drop;
    }
    if (drop != 0)
    {
        bufs.erase(bufs.begin(), bufs.begin() + static_cast<std::vector<asio::const_buffer>::difference_type>(drop));
    }
    if (n != 0 && !bufs.empty())
    {
        bufs.front() = asio::const_buffer(
            static_cast<const unsigned char *>(bufs.front().data()) + n,
            bufs.front().size() - n);
    }
}
#endif

// TLS 合批上限：一次 SSL_write 的连续缓冲最大 1 MiB。超过这个数的
// 已完成响应留到下一轮，避免为一次写拷贝过多、长时间占住连接 strand。
static constexpr std::size_t H1_TLS_WRITE_BATCH_LIMIT = 1024 * 1024;

// HTTP/1 peer 队列的唯一 writer。生产者在 http1loop 里把完整的
// peer->output 拼好并 h1_send_queue_add()，这里把队首所有已完成的响应
// 收进同一个缓冲区序列，用一次 async_write（writev）写出，写完后统一
// clear_peer_data()；shared_ptr 离开作用域时由 peer 池的 deleter 回池。
// 队列为空仍等价于 writer 空闲：出队发生在写完之后，keepalive=false /
// 升级 101 的排空等待不会与在途写交叉。
namespace
{
// HTTP/1 peer 队列的 writer 主体。TLS 与明文的打包方式不同：
// - IsTls=true：队首连续完成的响应拼成一个连续缓冲，一次 SSL_write；
// - IsTls=false：各响应正文收进 const_buffer 序列，一次 writev。
// 入口按 isssl 实例化成两个独立循环，热路径里不再每轮判断 isssl。
template <bool IsTls>
asio::awaitable<void> h1_peer_send_loop(httpserver &srv, std::shared_ptr<client_session> peer_session)
{
    std::vector<std::shared_ptr<httppeer>> batch;
    [[maybe_unused]] std::vector<asio::const_buffer> bufs;
    // TLS 合批的连续缓冲：跨轮复用容量，避免每批重新分配。
    [[maybe_unused]] std::vector<unsigned char> tls_batch;
    try
    {
        while (!srv.isstop)
        {
            // 升级后停止：队列里已排的 H1 响应先写完（升级前的 101 也等过
            // 排空，正常到这里队列已空），之后不再消费 queue 上的 H2 peer。
            if (peer_session->h1_send_writer_stop.load(std::memory_order_acquire) &&
                peer_session->http2_send_queue.empty())
            {
                break;
            }
            if (peer_session->http2_send_queue.empty())
            {
                if (peer_session->http2_closing.load(std::memory_order_acquire) ||
                    peer_session->isclose.load(std::memory_order_acquire) ||
                    peer_session->iserror.load(std::memory_order_acquire))
                {
                    break;
                }
                co_await srv.co_client_session_task(peer_session);
                continue;
            }

            auto peer = peer_session->http2_send_queue.front();
            if (!peer)
            {
                peer_session->http2_send_queue.pop_front();
                // 出队即唤醒 keepalive=false 的排空等待者。
                peer_session->wake_ring_consumer();
                continue;
            }
            if (peer->h2s().completion_done)
            {
                peer_session->http2_send_queue.pop_front();
                srv.clear_peer_data(peer);
                peer->h2s().send_queued = false;
                peer_session->wake_ring_consumer();
                continue;
            }
            if (peer->output.empty())
            {
                peer_session->http2_send_queue.pop_front();
                srv.clear_peer_data(peer);
                peer->h2s().send_queued = false;
                peer_session->wake_ring_consumer();
                continue;
            }

            // 队列里只有这一条响应时保持原来的单条路径，不建批处理结构：
            // pipeline=1 的 keepalive 基准（HttpArena baseline 口径）与合批前
            // 同开销，合批只为两条以上的突发服务。
            if (peer_session->http2_send_queue.size() == 1)
            {
                bool fast_done = false;
#ifdef BENCHMARK
                if constexpr (!IsTls)
                {
                    auto *sock = peer_session->socket.get();
                    if (sock != nullptr && peer->output.size() <= HTTP1_OPTIMISTIC_WRITE_LIMIT && sock->is_open())
                    {
                        asio::error_code ec;
                        if (!sock->non_blocking())
                        {
                            sock->non_blocking(true, ec);
                        }
                        if (!ec)
                        {
                            std::size_t written = sock->write_some(
                                asio::const_buffer(peer->output.data(), peer->output.size()), ec);
                            if (written == peer->output.size())
                            {
                                fast_done = true;
                            }
                            else if (written > 0)
                            {
                                co_await asio::async_write(
                                    *sock,
                                    asio::const_buffer(peer->output.data() + written,
                                                       peer->output.size() - written),
                                    asio::use_awaitable);
                                fast_done = true;
                            }
                        }
                    }
                }
#endif
                if (!fast_done)
                {
                    if constexpr (IsTls)
                    {
                        co_await asio::async_write(*peer_session->sslsocket,
                                                   asio::const_buffer(peer->output.data(), peer->output.size()),
                                                   asio::use_awaitable);
                    }
                    else
                    {
                        co_await asio::async_write(*peer_session->socket,
                                                   asio::const_buffer(peer->output.data(), peer->output.size()),
                                                   asio::use_awaitable);
                    }
                }
                // 写等待期间 async_stop() 可能已经 cancel 掉整个队列，按身份摘除。
                peer_session->http2_send_queue.remove(peer);
                srv.clear_peer_data(peer);
                peer->h2s().send_queued = false;
                peer_session->wake_ring_consumer();
                continue;
            }

            // 把队首连续的“已完成”响应一次收走：peer->output 在入队时已经
            // 拼好，bufs 只引用各自的正文，不拷贝。遇到未完成/已取消的条目
            // 就停在它前面，下一轮先处理它，响应顺序不变。
            batch.clear();
            bufs.clear();
            std::size_t batch_bytes = 0;
            for (auto &queued_peer : peer_session->http2_send_queue)
            {
                if (!queued_peer || queued_peer->h2s().completion_done || queued_peer->output.empty())
                {
                    break;
                }
                // TLS 只发一个连续缓冲：加上这条会超过合批上限就停在这里，
                // 剩余响应下一轮再写；单条响应本身超过上限时仍然整条发送。
                if constexpr (IsTls)
                {
                    if (!batch.empty() &&
                        batch_bytes + queued_peer->output.size() > H1_TLS_WRITE_BATCH_LIMIT)
                    {
                        break;
                    }
                }
                if constexpr (!IsTls)
                {
                    bufs.emplace_back(queued_peer->output.data(), queued_peer->output.size());
                }
                batch_bytes += queued_peer->output.size();
                batch.emplace_back(queued_peer);
            }

            bool fast_done = false;
#ifdef BENCHMARK
            if constexpr (!IsTls)
            {
                auto *sock = peer_session->socket.get();
                if (sock != nullptr && batch_bytes <= HTTP1_OPTIMISTIC_WRITE_LIMIT && sock->is_open())
                {
                    asio::error_code ec;
                    if (!sock->non_blocking())
                    {
                        sock->non_blocking(true, ec);
                    }
                    if (!ec)
                    {
                        // 合批走 writev：头 + 各响应正文一次交给内核。只写出一部分时
                        // 把已发送的字节从序列头部丢掉，剩下的继续 async_write。
                        std::size_t written = sock->write_some(bufs, ec);
                        if (written == batch_bytes)
                        {
                            fast_done = true;
                        }
                        else if (written > 0)
                        {
                            h1_consume_sent_buffers(bufs, written);
                            co_await asio::async_write(*sock, bufs, asio::use_awaitable);
                            fast_done = true;
                        }
                    }
                }
            }
#endif
            if (!fast_done)
            {
                if constexpr (IsTls)
                {
                    if (batch.size() == 1)
                    {
                        // 队列里只有这一条完成、后面还有未完成条目：直接用它自己的
                        // 正文，不为一条响应再拷贝一次。
                        co_await asio::async_write(*peer_session->sslsocket,
                                                   asio::const_buffer(batch.front()->output.data(),
                                                                      batch.front()->output.size()),
                                                   asio::use_awaitable);
                    }
                    else
                    {
                        // ssl::stream::async_write_some 会把 buffer 序列线性化到
                        // 8 KB 栈缓冲后逐段 SSL_write；这里先拼成一个连续缓冲，
                        // 一次 SSL_write 后由 TLS 层按 16 KB 记录切分。
                        tls_batch.clear();
                        if (tls_batch.capacity() < batch_bytes)
                        {
                            tls_batch.reserve(batch_bytes);
                        }
                        for (auto &queued_peer : batch)
                        {
                            tls_batch.insert(tls_batch.end(), queued_peer->output.begin(),
                                             queued_peer->output.end());
                        }
                        co_await asio::async_write(*peer_session->sslsocket,
                                                   asio::buffer(tls_batch.data(), tls_batch.size()),
                                                   asio::use_awaitable);
                    }
                }
                else
                {
                    co_await asio::async_write(*peer_session->socket, bufs, asio::use_awaitable);
                }
            }

            // 写等待期间 async_stop() 可能已经 cancel 掉整个队列（它按 H2 的
            // http2_cancel_all_pending_peers 口径清空 http2_send_queue），所以不能
            // 假设 front 还是刚写完的 peer：按身份摘除，找不到说明已被 cancel 收走。
            // During the write await async_stop() may have drained the shared queue;
            // erase each peer by identity instead of popping the new front.
            for (auto &done_peer : batch)
            {
                if (!peer_session->http2_send_queue.empty() &&
                    peer_session->http2_send_queue.front() == done_peer)
                {
                    peer_session->http2_send_queue.pop_front();
                }
                else
                {
                    peer_session->http2_send_queue.remove(done_peer);
                }
                srv.clear_peer_data(done_peer);
                done_peer->h2s().send_queued = false;
            }
            // 一批出队后唤醒一次即可：等待者按队列是否为空循环重挂。
            peer_session->wake_ring_consumer();
        }
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("ring_send_http1_loop exception %s", e.what());
        peer_session->http2_closing.store(true, std::memory_order_release);
        peer_session->isclose = true;
        peer_session->iserror = true;
        // 队列无人再排空：唤醒 keepalive=false 的等待者，别让它等到连接超时。
        peer_session->wake_ring_consumer();
    }
    catch (...)
    {
        peer_session->http2_closing.store(true, std::memory_order_release);
        peer_session->isclose = true;
        peer_session->iserror = true;
        peer_session->wake_ring_consumer();
    }

    // 收尾：队列里剩余的 peer 全部清场回池，不能让连接销毁时还攥着引用。
    while (!peer_session->http2_send_queue.empty())
    {
        auto peer = peer_session->http2_send_queue.front();
        peer_session->http2_send_queue.pop_front();
        if (peer)
        {
            srv.clear_peer_data(peer);
            peer->h2s().send_queued = false;
        }
    }
    DEBUG_LOG("ring_send_http1_loop exit ");
    co_return;
}
} // namespace

asio::awaitable<void> httpserver::ring_send_http1_loop(std::shared_ptr<client_session> peer_session)
{
    if (peer_session->isssl)
    {
        co_await h1_peer_send_loop<true>(*this, std::move(peer_session));
    }
    else
    {
        co_await h1_peer_send_loop<false>(*this, std::move(peer_session));
    }
}

// WebSocket、MQTT client 和 Socket client 共用的发送循环。
// 从普通协议共用发送环按 FIFO 取头，写入后前移 head_；
// 不执行 HTTP/2 的控制帧优先、peer 轮转、死流复查和窗口补量。
asio::awaitable<void> httpserver::ring_client_send_loop(std::shared_ptr<client_session> peer_session)
{
    // 一条连接一段连续暂存缓冲：每轮只做 clear+append，容量按实际批次自己长上去。
    // 不预 reserve：连接多数时候只发几十上百字节，先占 16 KiB 会把空闲连接的内存抬起来。
    std::vector<unsigned char> sendbuf;
    try
    {
        while (isstop == false && !peer_session->iserror.load(std::memory_order_acquire))
        {
            bool ring_empty = false;
            {
                std::unique_lock lk(peer_session->send_ring_queue->send_mutex);
                ring_empty = peer_session->send_ring_queue->head_.load(std::memory_order_acquire) ==
                             peer_session->send_ring_queue->tail_.load(std::memory_order_acquire);
                if (ring_empty && peer_session->half_close)
                {
                    DEBUG_LOG(" send_loop full close ");
                    peer_session->isclose = true;
                    break;
                }
                if (ring_empty && peer_session->isclose)
                {
                    DEBUG_LOG("ring_client_send_loop peer_session isclose ");
                    break;
                }
            }
            if (ring_empty)
            {
                // 空环即要挂起 = 连接进入空闲：把突发留下的巨容量还给分配器。
                // 每轮只做 clear()，size 归零但 capacity 不退，一次 1 MB 批写就让这条
                // 连接常驻 1 MB 到断开，与上面"空闲连接不预占内存"的意图相反。
                // 放在挂起点而不是每批之后：还在连着发就不必反复 free + 重新长上去。
                if (sendbuf.capacity() > SEND_BUF_RELEASE_LIMIT)
                {
                    std::vector<unsigned char>().swap(sendbuf);
                }
                co_await co_client_session_task(peer_session);
            }
            if (isstop) break;

            // 批量合并发送：醒来后一次把环里现存的帧全部拷进连续缓冲，槽位当场归还，不等 socket 写完。
            // 不设帧数配额——环容量（32 槽，最多 31 帧）就是天然上限。
            for (;;)
            {
                // 关闭只在空环分支处理；非空环继续排空，避免外层无 await 忙循环。
                if (isstop || peer_session->iserror.load(std::memory_order_acquire))
                    break;

                send_ring_cache *q = peer_session->send_ring_queue.get();
                unsigned char upto = 0;
                unsigned long long sent_bytes = 0;
                {
                    std::unique_lock lk(q->send_mutex);
                    unsigned char h = q->head_.load(std::memory_order_acquire);
                    unsigned char t = q->tail_.load(std::memory_order_acquire);
                    if (h == t)
                        break;
                    // 从 head_ 连续拷到 tail_，全部一次带走
                    // （head_/tail_ 是 unsigned char，capacity_ 是 2 的幂且 <= 255，
                    // 用 capacity_-1 做掩码即可循环下标）
                    sendbuf.clear();
                    unsigned char i = h;
                    do
                    {
                        const std::string &slot = q->data[i];
                        sendbuf.insert(sendbuf.end(),
                                       reinterpret_cast<const unsigned char *>(slot.data()),
                                       reinterpret_cast<const unsigned char *>(slot.data()) + slot.size());
                        sent_bytes += slot.size();
                        i = (i + 1) & (q->capacity_ - 1);
                    } while (i != t);
                    upto = t;
                    // 出环即扣减：bytes 计的是"还在环里排队"的字节，帧已经拷进消费者自己的
                    // 连续缓冲，就不该再占闸口。扣在 async_write 之后等于让已经离环的字节在
                    // 整个发送期间（对端慢、TCP 窗口关时是毫秒级）继续占用 1 MiB 额度，
                    // 生产者这段时间进不了环，环排空后就再也填不上。
                    // 扣减与 head_ 发布在同一个临界区：生产者锁内读 head_ 决定成败，
                    // 锁外的字节预检只可能读到偏高的旧值，偏保守，下一帧即修正。
                    unsigned long long left = q->bytes.load(std::memory_order_relaxed);
                    if (left >= sent_bytes)
                        q->bytes.fetch_sub(sent_bytes, std::memory_order_relaxed);
                    else
                        q->bytes.store(0, std::memory_order_relaxed);
                    q->head_.store(upto, std::memory_order_release);
                }

                if (sendbuf.empty())
                {
                    // 环里的槽全是空帧：一个字节都不必写。回到环头，真空了就由外层挂起。
                    // 不拿 0 长度缓冲去 async_write——SSL 支会走一次 SSL_write(0)，可能推出空记录。
                    continue;
                }

                if (peer_session->isssl)
                    co_await asio::async_write(*peer_session->sslsocket,
                                               asio::const_buffer(sendbuf.data(), sendbuf.size()),
                                               asio::use_awaitable);
                else
                {
                    auto *sock = peer_session->socket.get();
                    std::size_t need = sendbuf.size();
                    std::size_t off = 0;

                    // 与 http1 输出快路同形：小批先试一次非阻塞 write_some，内核缓冲接得下
                    // 就省掉一次协程挂起 + 反应器往返。本协程是 plain 会话唯一的写者，
                    // 此刻不存在在途 async_write，所以同步写不会与异步写交错。
                    if (sock != nullptr && need > 0 && need <= HTTP1_OPTIMISTIC_WRITE_LIMIT && sock->is_open())
                    {
                        asio::error_code ec;
                        // accept 出来的 socket 是阻塞模式；改不动就不进快路，免得 sync 写停摆
                        if (!sock->non_blocking())
                        {
                            sock->non_blocking(true, ec);
                        }
                        if (!ec)
                        {
                            std::size_t written = sock->write_some(asio::const_buffer(sendbuf.data(), need), ec);
                            // would_block 时 written 为 0，整段交给下面的 async_write
                            if (!ec)
                            {
                                off = written;
                            }
                        }
                    }

                    if (off < need)
                    {
                        co_await asio::async_write(*sock,
                                                   asio::const_buffer(sendbuf.data() + off, need - off),
                                                   asio::use_awaitable);
                    }
                }
            }
        }
        co_return;
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("ring_client_send_loop std::exception %s", e.what());
        peer_session->iserror = true;
        peer_session->isclose = true;
        // 消费者异常退出即进入关闭态：置 closing 并撤掉所有 pending peer，
        // 与 H2 消费者和 async_stop() 的收尾保持一致。
        // 注意：plain 会话（WS/MQTT/Socket）的生产者只有 post_write() 一条出站
        // 路径，环满/积压过闸时立即返回 false、由调用方计入 dropped，不存在
        // 「停等环空位、睡满预算」的生产者；plain 会话没有 pending peer，这里
        // 只是幂等的关闭语义（isclose/iserror 才是 plain 生产者检查的退出标志）。
        // 不使用 H2 版的 head_ 兜底前移——plain 环槽是固定 std::array，池回收时
        // reset() 会清 head_/tail_/bytes，而前移会把没写成功的帧伪装成已发送。
        peer_session->http2_closing.store(true, std::memory_order_relaxed);
        peer_session->http2_cancel_all_pending_peers(true);
    }
    DEBUG_LOG("ring_client_send_loop exit ");
    co_return;
}

static std::int64_t http2_send_window_visible(std::int64_t total_window,
                                              std::uint64_t sent_bytes,
                                              std::uint64_t reserved)
{
    if (total_window <= 0) return 0;
    const auto granted = static_cast<std::uint64_t>(total_window);
    if (sent_bytes > granted) return 0;
    const auto remaining = granted - sent_bytes;
    if (reserved > remaining) return 0;
    const auto available = remaining - reserved;
    return available > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
               ? std::numeric_limits<std::int64_t>::max()
               : static_cast<std::int64_t>(available);
}

// HTTP/2 唯一发送协程：优先写控制帧链表中的控制帧和同步流式帧，否则拉取可运行 peer，
// 构造 HEADERS 和一批 DATA。HEADERS 的 HPACK 编码在本协程内完成，动态表
// 变更顺序与帧上线顺序一致。
asio::awaitable<void> httpserver::ring_client_http2_send_loop(std::shared_ptr<client_session> peer_session,
                                                             std::shared_ptr<http2parse> parser)
{
    std::array<std::shared_ptr<httppeer>, H2_BATCH_MAX> batch{};
    std::array<unsigned long long, H2_BATCH_MAX> batch_reserved{};
    // 本轮出队的 peer 先收到这里，等 batch 快照放开后再统一清场回池
    std::vector<std::shared_ptr<httppeer>> retired;
    h2_control_batch ctrl;
    std::size_t batch_size = 0;
    unsigned int cleanup_tick = 0;
    try
    {
        while (!isstop && !peer_session->isclose.load(std::memory_order_acquire) &&
               !peer_session->iserror.load(std::memory_order_acquire))
        {
            if (peer_session->http2_control_frames_ready.load(std::memory_order_acquire))
            {
                std::unique_lock<std::mutex> control_lock(peer_session->http2_send_control_frame_mutex);
                constexpr std::size_t CONTROL_BATCH_MAX = H2_BATCH_MAX;
                std::vector<unsigned char> temp_send_fr;
                // complete 要拿窗口锁，链表锁内不嵌套调用；这里收账，出锁统一做
                std::vector<std::shared_ptr<httppeer>> control_dead_peers;
                std::size_t control_peer_count = 0;
                ctrl.restart();
                if (!peer_session->http2_send_control_frame_list.empty())
                {
                    while (control_peer_count < CONTROL_BATCH_MAX &&
                           !peer_session->http2_send_control_frame_list.empty())
                    {
                        auto it = peer_session->http2_send_control_frame_list.begin();
                        auto peer = it->stream_peer.lock();
                        const auto frame_view = std::string_view(
                            reinterpret_cast<const char *>(it->content.data()), it->content.size());
                        const unsigned int frame_stream_id = frame_view.size() >= 9
                            ? http2_control_frame_stream_id(frame_view) : 0;
                        const bool stream_frame = frame_stream_id != 0 &&
                            (static_cast<unsigned char>(frame_view[3]) == 0x00 ||
                             static_cast<unsigned char>(frame_view[3]) == 0x01);
                        if (!peer && stream_frame)
                        {
                            // peer 已析构：它那份 send_reserved 跟着对象一起没了，永远等不到
                            // http2_complete_active_peer 或下面的写出提交来冲账。这枚帧的预留留在
                            // 会话额度里就是永久泄漏，可见窗口被削掉一截，后面的流只能撞停等。
                            ctrl.drop_credit += http2_frame_reserved_credit(frame_view);
                            peer_session->http2_send_control_frame_list.erase(it);
                            continue;
                        }
                        // 身份校验只作用于 DATA/HEADERS（stream_frame）：这两类帧的字节是
                        // 为特定 peer 排的，peer 换流/换连接后必须作废。RST_STREAM 是自包含帧
                        //（载荷带旧 sid），推入时 peer 可能还活着，消费时 peer 可能已回池 reset
                        //（stream_id=0 / socket_session 清空）或被新流复用——照写旧 sid 的 RST
                        // 仍然正确（对端按流 id 认领），误删会让 closed-stream 违规只剩
                        // WINDOW_UPDATE 先出线（h2spec 5.1/5、6.1/2）。
                        if (stream_frame && peer &&
                            (peer->socket_session.get() != peer_session.get() ||
                             peer->stream_id != frame_stream_id))
                        {
                            peer->consume_control_frame();
                            // peer 已经属于另一条流/另一条连接：能走到身份不符，说明它经过了
                            // reset_for_reuse（clear() → h2s().reset() 把 send_reserved 归零），
                            // 本帧那份预留早就不在它账上了。所以只冲会话额度，不动 peer——
                            // 动了就是拿别人的额度替这笔旧账买单。
                            ctrl.drop_credit += http2_frame_reserved_credit(frame_view);
                            peer_session->http2_send_control_frame_list.erase(it);
                            continue;
                        }
                        if (stream_frame)
                        {
                            assert(peer);
                            if (peer->h2s().stream_is_dead)
                            {
                                peer->consume_control_frame();
                                control_dead_peers.push_back(peer);
                                peer_session->http2_send_control_frame_list.erase(it);
                                continue;
                            }
                            peer->enter_send_batch();
                            ctrl.peers[control_peer_count] = peer;
                            ctrl.written[control_peer_count] = http2_frame_reserved_credit(frame_view);
                        }
                        temp_send_fr.insert(temp_send_fr.end(), it->content.begin(), it->content.end());
                        peer_session->http2_send_control_frame_list.erase(it);
                        ++control_peer_count;
                    }
                }
                peer_session->http2_control_frames_ready.store(
                    !peer_session->http2_send_control_frame_list.empty(), std::memory_order_release);
                control_lock.unlock();
                // complete 内部拿窗口锁：统一放在链表锁放开之后（同一 strand 步内，无挂起点，
                // 延后这半拍对协程外的观察者不可见）。重复条目靠 completion_done 短路幂等。
                for (const auto &dead_peer : control_dead_peers)
                    peer_session->http2_complete_active_peer(dead_peer, false);
                if (ctrl.drop_credit != 0)
                {
                    // 丢弃帧的预留按会话钳制归还，与写出冲账共用同一 helper。
                    peer_session->h2_refund_session_reserved(ctrl.drop_credit);
                    ctrl.drop_credit = 0;
                }
                if (!temp_send_fr.empty())
                {
                    peer_session->http2_control_write_active.store(true, std::memory_order_release);
                    if (peer_session->isssl)
                        co_await asio::async_write(*peer_session->sslsocket, asio::buffer(temp_send_fr), asio::use_awaitable);
                    else
                        co_await asio::async_write(*peer_session->socket, asio::buffer(temp_send_fr), asio::use_awaitable);
                    peer_session->http2_control_write_active.store(false, std::memory_order_release);
                    for (std::size_t i = 0; i < control_peer_count; ++i)
                    {
                        const auto &peer = ctrl.peers[i];
                        if (!peer) continue;
                        peer->consume_control_frame();
                        ctrl.pending_counted[i] = true;
                    }
                    for (std::size_t i = 0; i < control_peer_count; ++i)
                        peer_session->h2_commit_send_credit(ctrl.peers[i], ctrl.written[i]);
                    for (std::size_t i = 0; i < control_peer_count; ++i)
                    {
                        const auto &peer = ctrl.peers[i];
                        if (!peer || !peer->h2s().in_batch) continue;
                        peer->leave_send_batch();
                        if (peer->h2s().stream_is_dead || peer_session->isclose.load(std::memory_order_relaxed) ||
                            peer_session->http2_closing.load(std::memory_order_relaxed))
                        {
                            peer_session->http2_complete_active_peer(peer, false);
                        }
                    }
                    ctrl.peers.fill({});
                    ctrl.written.fill(0);
                }
            }

            batch_size = 0;
            batch_reserved.fill(0);
            // atomic load 各字段，无需锁保护遍历窗口；值可能陈旧，下轮重算即可
            // Atomic loads for window checks; stale values are harmless, next iteration rechecks.
            for (auto it = peer_session->http2_send_queue.begin();
                 it != peer_session->http2_send_queue.end() && batch_size < batch.size(); ++it)
            {
                auto &peer = *it;
                auto &state = peer->h2s();
                if (state.refill_pending || state.refill_running) continue;
                const auto content_size = state.is_send_type == httppeer::h2send_state_t::src_content
                    ? state.send_content.size()
                    : (state.is_send_type == httppeer::h2send_state_t::src_body_ref
                           ? state.body_ref->size()
                           : peer->output.size());
                const bool sendable = !state.stream_is_dead && !state.rst_pending &&
                                      !state.completion_done && !peer->isclose.load(std::memory_order_relaxed);
                const bool needs_data = sendable && state.headers_sent.load(std::memory_order_acquire) &&
                                        state.send_pos < content_size &&
                                        peer->method != static_cast<unsigned char>(HEAD_METHOD::HEAD);
                if (needs_data)
                {
                    const auto conn_available = http2_send_window_visible(
                        peer_session->http2_send_window.load(std::memory_order_relaxed),
                        peer_session->http2_send_totoal_bytes.load(std::memory_order_relaxed),
                        peer_session->http2_send_reserved.load(std::memory_order_relaxed));
                    const auto stream_available = http2_send_window_visible(
                        state.send_window.load(std::memory_order_relaxed),
                        state.send_totoal_bytes.load(std::memory_order_relaxed),
                        state.send_reserved.load(std::memory_order_relaxed));
                    if (conn_available <= 0 || stream_available <= 0)
                        continue;
                }
                batch[batch_size] = peer;
                ++batch_size;
            }
            bool cleaned_this_iteration = false;
            if (batch_size != 0)
                cleaned_this_iteration = http2_sweep_control_indexes(peer_session, parser, cleanup_tick, false);
            if (batch_size == 0)
            {
                if (http2_sweep_control_indexes(peer_session, parser, cleanup_tick, true)) continue;
                if (peer_session->http2_closing.load(std::memory_order_acquire)) break;
                co_await peer_session->http2_wait_send_event();
                continue;
            }

            unsigned char avg_send_fr_num[H2_BATCH_MAX]{};
            h2_distribute_frames(batch_size, H2_BATCH_MAX * 2, avg_send_fr_num);

            std::vector<unsigned char> temp_send_fr;
            for (std::size_t i = 0; i < batch_size; ++i)
            {
                const auto &peer = batch[i];
                auto &state = peer->h2s();
                if (state.stream_is_dead || state.rst_pending || state.completion_done ||
                    peer->isclose.load(std::memory_order_relaxed))
                {
                    state.in_batch = false;
                    peer_session->http2_complete_active_peer(peer, false);
                    continue;
                }
                if (state.refill_pending || state.refill_running)
                {
                    state.in_batch = false;
                    continue;
                }

                state.in_batch = true;
                batch_reserved[i] = 0;
                const std::string_view content = state.is_send_type == httppeer::h2send_state_t::src_content
                                                     ? std::string_view(state.send_content)
                                                     : (state.is_send_type == httppeer::h2send_state_t::src_body_ref
                                                            ? std::string_view(*state.body_ref)
                                                            : std::string_view(peer->output));
                const bool has_more_file = peer->h2file && peer->h2file->remaining > 0;
                const bool head = peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD);
                const bool end_on_headers = head ||
                                            (state.send_pos >= content.size() && !has_more_file);
                unsigned int used_frames = 0;

                if (!state.headers_sent.load(std::memory_order_acquire))
                {
                    const std::string headers = peer->make_http2_header(
                        end_on_headers ? HTTP2_HEADER_END_STREAM : 0x00);
                    temp_send_fr.insert(temp_send_fr.end(), headers.begin(), headers.end());
                    used_frames = h2_count_frames(headers);
                    state.headers_sent.store(true, std::memory_order_release);
                }

                if (!end_on_headers)
                {
                    const auto offset = static_cast<std::size_t>(state.send_pos);
                    const auto frame_cap = std::min<std::uint64_t>(
                        peer_session->remote_max_frame_size.load(std::memory_order_relaxed),
                        content.size() - offset);
                    const unsigned int data_frame_budget =
                        used_frames < avg_send_fr_num[i] ? avg_send_fr_num[i] - used_frames : 0;
                    std::uint64_t reserved_budget = 0;
                    if (data_frame_budget != 0 && frame_cap != 0)
                    {
                        // 会话额度与 ThreadPool 同步正文的 CAS 预留共用计数，这里走同一个
                        // 两级 CAS helper，不能再 check-then-reserve。
                        // Same two-level CAS helper as pool-thread payloads: a plain
                        // load + fetch_add here would double-book the shared counters.
                        const auto want = std::min<std::uint64_t>(
                            content.size() - offset, frame_cap * data_frame_budget);
                        reserved_budget = peer_session->h2_reserve_credit(peer, want);
                    }
                    while (reserved_budget != 0 && state.send_pos < content.size() &&
                           used_frames < avg_send_fr_num[i])
                    {
                        const auto frame_offset = static_cast<std::size_t>(state.send_pos);
                        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(
                            frame_cap, std::min<std::uint64_t>(content.size() - frame_offset, reserved_budget)));
                        const bool last = frame_offset + count == content.size() && !has_more_file;
                        const std::string data_frame = h2_make_data_chunk(
                            peer->stream_id, last ? HTTP2_DATA_END_STREAM : 0x00,
                            content.data() + frame_offset, static_cast<unsigned int>(count));
                        temp_send_fr.insert(temp_send_fr.end(), data_frame.begin(), data_frame.end());
                        state.send_pos += count;
                        reserved_budget -= count;
                        batch_reserved[i] += count;
                        ++used_frames;
                    }
                }
            }

            if (!temp_send_fr.empty())
            {
                if (peer_session->isssl)
                    co_await asio::async_write(*peer_session->sslsocket, asio::buffer(temp_send_fr), asio::use_awaitable);
                else
                    co_await asio::async_write(*peer_session->socket, asio::buffer(temp_send_fr), asio::use_awaitable);
            }

            // strand 内提交；会话/流预留可与 ThreadPool 同步流式预留（CAS 循环）并发，
            // 与 ctrl 提交共用 h2_commit_send_credit：先加 total、后放 reserved。
            for (std::size_t i = 0; i < batch_size; ++i)
                peer_session->h2_commit_send_credit(batch[i], batch_reserved[i]);

            for (std::size_t i = 0; i < batch_size; ++i)
            {
                const auto &peer = batch[i];
                auto &state = peer->h2s();
                if (state.completion_done)
                    continue;
                if (!state.in_batch) continue;
                state.in_batch = false;
                const std::string_view content = state.is_send_type == httppeer::h2send_state_t::src_content
                                                     ? std::string_view(state.send_content)
                                                     : (state.is_send_type == httppeer::h2send_state_t::src_body_ref
                                                            ? std::string_view(*state.body_ref)
                                                            : std::string_view(peer->output));
                const bool head = peer->method == static_cast<unsigned char>(HEAD_METHOD::HEAD);
                if (head || state.send_pos >= content.size())
                {
                    if (peer->h2file && peer->h2file->remaining > 0)
                    {
                        if (peer_session->http2_begin_peer_refill(peer))
                        {
                            peer->mark_refill_running();
                            try
                            {
                                asio::co_spawn(peer_session->strand_,
                                              http2_refill_peer_file(peer, peer_session),
                                              asio::detached);
                            }
                            catch (...)
                            {
                                peer->h2file.reset();
                                if (!peer->isclose.load(std::memory_order_relaxed))
                                    peer_session->http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_CANCEL);
                                peer_session->http2_mark_stream_dead(peer);
                                peer_session->http2_finish_peer_refill(peer, false);
                            }
                        }
                        else
                        {
                            // begin_refill 失败：与下方 co_spawn 抛异常路径保持一致，
                            // 发 RST + 标死，避免客户端看到流永不终止、一直等 DATA。
                            // Keep semantics aligned with the co_spawn catch branch
                            // below; the client must see a terminal signal (RST) rather
                            // than a silent hang.
                            peer->h2file.reset();
                            if (!peer->isclose.load(std::memory_order_relaxed))
                                peer_session->http2_mark_peer_rst(peer, CONST_HTTP2_STREAM_ERROR_CANCEL);
                            peer_session->http2_mark_stream_dead(peer);
                            peer_session->http2_complete_active_peer(peer, false);
                        }
                    }
                    else
                    {
                        peer_session->http2_complete_active_peer(peer, true);
                    }
                }
            }
            for (auto it = peer_session->http2_send_queue.begin();
                 it != peer_session->http2_send_queue.end();)
            {
                if ((*it)->h2s().completion_done)
                {
                    (*it)->h2s().send_queued = false;
                    retired.push_back(std::move(*it));
                    it = peer_session->http2_send_queue.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            batch.fill({});
            // 出队即收尾：响应协程入队后就返回，peer 的清场与回池挪到这一点。
            // 必须排在 batch.fill({}) 之后——batch 还攥着这一批 peer 的强引用，
            // 提前放回 idle 会让下一条流取到仍在结算快照里的对象。
            for (auto &retired_peer : retired)
            {
                const unsigned int retired_sid = retired_peer->stream_id;
                clear_peer_data(retired_peer);
                if (parser) parser->release_peer_to_pool(retired_sid, std::move(retired_peer));
            }
            retired.clear();
            if (temp_send_fr.empty())
            {
                if (cleaned_this_iteration ||
                    http2_sweep_control_indexes(peer_session, parser, cleanup_tick, true)) continue;
                co_await peer_session->http2_wait_send_event();
            }
        }
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("ring_client_http2_send_loop std::exception %s", e.what());
        peer_session->iserror.store(true, std::memory_order_release);
        peer_session->isclose.store(true, std::memory_order_release);
        peer_session->cancel();
    }
    catch (...)
    {
        peer_session->iserror.store(true, std::memory_order_release);
        peer_session->isclose.store(true, std::memory_order_release);
        peer_session->cancel();
    }

    // 写出抛异常跳到这里时，已 enter_send_batch 的 peer 还挂着 in_batch、pending 未减
    //（成功路径的 leave/fetch_sub 在写之后）。链表锁已随循环作用域析构，这里补减、退批并
    // 冲账（pending_counted 防与成功路径重复），下方 shutdown/cancel 再清余队。
    ctrl.abandon(*peer_session);
    http2_shutdown_control_frames(peer_session, parser);
    peer_session->http2_cancel_all_pending_peers(false);
    co_return;
}

asio::awaitable<void> httpserver::clientpeerstop(std::shared_ptr<client_session> peer_session)
{
    std::string temp_log_stop;
    temp_log_stop = "-- begin async_stop -- " + peer_session->client_ip + " ";
    //temp_log_stop = co_await peer_session->async_stop();
    temp_log_stop.append(co_await peer_session->async_stop());
    std::unique_lock<std::mutex> lockb(log_mutex);
    error_loglist.emplace_back(temp_log_stop);
    lockb.unlock();
    co_return;
}
asio::awaitable<void> httpserver::orm_connect_clear(std::shared_ptr<orm::orm_conn_pool> peer_connect)
{
    co_await peer_connect->clear_edit_conn_2hour();
    co_await peer_connect->clear_select_conn_2hour();
    co_return;
}

unsigned int httpserver::make_h2c_header(std::shared_ptr<httppeer> peer, std::shared_ptr<client_session> peer_session, std::string &log_item)
{
    const static unsigned char pre_fix_char[] = {0x00, 0x00, 0x00, 0x01, 0x05, 0x00, 0x00, 0x00, 0x01, 0x82, 0x86, 0x44};
    std::memcpy(peer_session->_cache_data, pre_fix_char, sizeof(pre_fix_char));

    // 升级请求只搬三项：:path（url 含 query 串）、:authority（host）、User-Agent；
    // 方法固定 GET，帧头带 END_STREAM，body 与其它请求头（含 Cookie）不搬。
    // 所以依赖 Cookie/会话或需要 POST body 的接口在 h2c 升级请求上拿不到数据。
    // _cache_data 是 malloc(CACHE_DATA_LENGTH) 的连接池缓冲：逐字节写入而不做边界判断，
    // 会被 url / host / User-Agent（各自可达 16KB）冲出去，帧长度也不能截断成 8 位。
    // 这里三个字段都是 HPACK 7 位长度前缀的字符串(≤127)，先算总需求长度，
    // 单字段超长或超出缓冲一律返回 0（调用方按握手失败关连接）。
    const std::string user_agent = peer->get_header("User-Agent");

    if (peer->url.size() > 127 || peer->host.size() > 127 || user_agent.size() > 127)
    {
        return 0;
    }

    unsigned int need = 13 + static_cast<unsigned int>(peer->url.size()) + 1 +
                        static_cast<unsigned int>(peer->host.size()) + 1;
    if (user_agent.size() > 0)
    {
        need += 2 + static_cast<unsigned int>(user_agent.size());
    }
    if (need + 1 > CACHE_DATA_LENGTH)
    {
        return 0;
    }

    unsigned int i                = 13;
    peer_session->_cache_data[12] = static_cast<unsigned char>(peer->url.size());
    if (peer->url.size() > 0)
    {
        std::memcpy(peer_session->_cache_data + i, peer->url.data(), peer->url.size());
        i += static_cast<unsigned int>(peer->url.size());
    }
    peer_session->_cache_data[i] = 0x41;
    i++;
    peer_session->_cache_data[i] = static_cast<unsigned char>(peer->host.size());
    i++;
    if (peer->host.size() > 0)
    {
        std::memcpy(peer_session->_cache_data + i, peer->host.data(), peer->host.size());
        i += static_cast<unsigned int>(peer->host.size());
    }

    if (user_agent.size() > 0)
    {
        peer_session->_cache_data[i] = 0x7A;
        i++;
        peer_session->_cache_data[i] = static_cast<unsigned char>(user_agent.size());
        i++;
        std::memcpy(peer_session->_cache_data + i, user_agent.data(), user_agent.size());
        i += static_cast<unsigned int>(user_agent.size());
    }

    // 帧长度字段是 3 字节大端；只写最低字节的话 payload > 255 时长度就错了
    unsigned int payload         = i - 9;
    peer_session->_cache_data[0] = static_cast<unsigned char>((payload >> 16) & 0xFF);
    peer_session->_cache_data[1] = static_cast<unsigned char>((payload >> 8) & 0xFF);
    peer_session->_cache_data[2] = static_cast<unsigned char>(payload & 0xFF);

    log_item = user_agent;
    return i;
}

asio::awaitable<unsigned int> httpserver::client_http1_loop(bool isssl, unsigned int readnum, std::shared_ptr<client_session> peer_session)
{
    try
    {
        std::shared_ptr<httppeer> peer = acquire_peer(peer_session->ioc_index);
        // 连接入口和每个「已入队」请求之后都用同一套端点绑定；CORS/回包前
        // peer->socket_session 必须已经指向当前连接。
        auto bind_h1_peer = [&](std::shared_ptr<httppeer> &item) {
            item->socket_session = peer_session;
            if (log_enable)
            {
                item->client_ip = peer_session->getremoteip();
                // 四个端点字段在连接入口绑一次。getlocalip()/getlocalport() 要查 socket，
                // 不能放进每请求的分支；池化复用后也不能靠「server_port 还是 0」来判断该不该绑。
                item->server_ip   = peer_session->getlocalip();
                item->client_port = peer_session->getremoteport();
                item->server_port = peer_session->getlocalport();
            }
            item->httpv = 1;
        };
        bind_h1_peer(peer);
        peer_session->time_limit.store(timeid());
        std::unique_ptr<httpparse> http1pre = std::make_unique<httpparse>();

        std::string log_item;
        // 读取点（访问日志、keepalive 上限）都在 #ifndef BENCHMARK 里，压测档只自增不使用。
        // Reads live under #ifndef BENCHMARK; the benchmark build only increments it.
        [[maybe_unused]] unsigned int single_link_count = 1;
        http1pre->setpeer(peer);
        peer_session->httpv = 1;
        // H1 writer 不再在连接入口无条件启动：WebSocket / h2c 升级连接
        // 不需要它，启动后反而会和升级后的 writer 抢同一个 queue。
        // 启动点移到 http1loop（只有非升级请求才会走到）。

        for (;;)
        {
            log_item.clear();
            if (readnum == 0)
            {
                // 页内直读（回到历史形状）：包装协程 read_some 每请求会多物化一帧
                // （实测 Apple clang 的 HALO 不并 asio awaitable 帧），再多一跳续体交接；
                // 这里让循环帧直接挂在单次 socket 读上，全程唯一的 park/wake 就是那一次 epoll。
                // 异常落到循环外层 try/catch 的 stop()，比旧包装的 cancel()+_cache_data 写入收口更强。
                bool is_error = false;
                if (peer_session->isclose || peer_session->iserror)
                {
                    is_error = true;
                }
                else if (peer_session->isssl)
                {
                    if (peer_session->sslsocket->lowest_layer().is_open())
                    {
                        readnum = co_await peer_session->sslsocket->async_read_some(asio::buffer(peer_session->_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, peer_session->ec));
                    }
                    else
                    {
                        peer_session->isclose = true;
                        is_error            = true;
                    }
                }
                else
                {
                    if (peer_session->socket->is_open())
                    {
                        readnum = co_await peer_session->socket->async_read_some(asio::buffer(peer_session->_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, peer_session->ec));
                    }
                    else
                    {
                        peer_session->isclose = true;
                        is_error            = true;
                    }
                }
                if (!is_error && peer_session->ec)
                {
                    DEBUG_LOG("read_some exception %s", peer_session->ec.message().c_str());
                    log_item.append(peer_session->ec.message());
                    peer_session->isclose = true;
                    peer_session->iserror = true;
                    is_error              = true;
                }
                else if (!is_error && (peer_session->isclose || peer_session->iserror))
                {
                    is_error = true;
                }
                if (is_error)
                {
if(log_enable){
                    log_item.push_back(0x20);
                    log_item.append(peer_session->client_ip);
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer_session->client_port));

                    log_item.push_back('\n');
                    std::unique_lock<std::mutex> lock(log_mutex);
                    error_loglist.emplace_back(log_item);
                    lock.unlock();
}
                    peer_session->stop();
                    co_return 3;
                }
            }
            http1pre->process(peer_session->_cache_data, readnum);
            if (http1pre->method_not_allowed)
            {
                // 有意不支持的方法（PUT/DELETE/TRACE/CONNECT）回 405 并关闭连接，
                // 不再复用连接，避免未消费的 body 被当成下一个请求解析。
                co_await http1_send_method_not_allowed(peer_session);
                co_return 3;
            }
            if (http1pre->method_unknown)
            {
                // 方法名认不出来（例如 PATCH）：回 501，请求不进业务。和 405 一样必须关连接，
                // 因为这类方法的正文没人消费，剩下的字节下一轮会被当成新请求解析。
                co_await http1_send_not_implemented(peer_session);
                co_return 3;
            }
            if (http1pre->error > 0)
            {
                co_await http1_send_bad_request(http1pre->error, peer_session);
                co_return 3;
            }
            if (http1pre->isfinish_header && http1pre->expect_continue && !http1pre->continue_sent &&
                peer->state.version == 0x11 && !http1pre->getfinish() &&
                (peer->content_length > 0 || http1pre->request_chunked))
            {
                // 头块已通过校验、正文尚未到齐：先回 100，客户端才会开始发 body。
                // 只回一次；校验失败的请求在上面已经 return，不会收到 100。
                // Headers passed validation but the body is not complete yet: reply 100 first
                // so the client starts sending. Sent once; rejected requests never get it.
                http1pre->continue_sent = true;
                std::string cont        = "HTTP/1.1 100 Continue\r\n\r\n";
                co_await peer_session->async_send_writer(cont);
            }
            if (readnum == 0)
            {
                // 0 字节且无错误等价于对端关闭，不能再拿未解析的 peer 派发请求
                co_return 3;
            }
            if (http1pre->getfinish())
            {
                peer->isssl = isssl ? true : false;

                if (peer->state.h2c)
                {
                    peer_session->httpv = 2;
                    peer->httpv         = 2;
                    peer->isfinish      = true;
                    peer->issend        = false;
                    peer->stream_id     = 1;
                    peer->isssl         = isssl ? true : false;

                    // make_h2c_header 从缓冲区开头写首帧，升级请求之后同包到达的字节会被覆盖丢弃，
                    // 所以连接前言必须在收到 101 之后另起一包送来。
                    // The first frame is written from the head of the buffer, so preface bytes that
                    // share the upgrade packet are dropped; the client must send them after the 101.

                    // 先构造 H2 首帧、成功后再回 101：构造失败时直接收口，
                    // 避免 101 已发出却没有 H2 帧、客户端在已升级状态永久等帧。
                    // Build the first H2 frame before replying 101; on failure close right away
                    // instead of leaving a bogus upgraded state with no frames.
                    unsigned int first_frame_len = make_h2c_header(peer, peer_session, log_item);
                    if (first_frame_len == 0)
                    {
                        co_return 3;
                    }

                    if (!co_await peer_session->co_send_switch101())
                    {
                        co_return 3;
                    }

                    // 101 已写出且 H1 队列已排空：H1 writer 到此为止，后面
                    // stream 1 的响应由 HTTP/2 发送协程负责。
                    peer_session->h1_stop_send_writer();
                    co_return first_frame_len;
                }
#ifdef BLOCK_HOST_ENABLE
                if (hook_host_http1(peer))
                {
                    co_return 3;
                }
#endif
                if (peer->state.websocket)
                {
                    if (peer->pathinfos.size() == 0)
                    {
                        log_item = ws::make_error(404);
                        co_await peer_session->async_send_writer(log_item);
                        co_return 3;
                    }

                    // 握手校验：state.websocket 由 Upgrade: websocket 置位，
                    // websocket 对象在 Sec-WebSocket-Key/Version 头解析时创建。
                    if (http1pre->websocket == nullptr ||
                        !ws::validate(*http1pre->websocket, peer->state.websocket, peer->state.upgradeconnection, peer->method))
                    {
                        log_item = ws::make_error(400);
                        co_await peer_session->async_send_writer(log_item);
                        co_return 3;
                    }

                    auto ws = std::shared_ptr<websocket_t>(std::move(http1pre->websocket));

                    ws->gzip    = peer->state.gzip;
                    ws->zstd    = peer->state.zstd;
                    ws->deflate = peer->state.deflate;
                    ws->br      = peer->state.br;

                    co_await client_websocket_loop(peer, ws, peer_session);
                    co_return 3;
                }

                if(log_enable)
                {
                    log_item.clear();
                    log_item.append(peer->client_ip);
                    log_item.push_back(0x20);
                    log_item.append(get_date("%Y-%m-%d %X"));
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(single_link_count));
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer->server_port));
                    log_item.push_back(0x20);
                    log_item.append("H1");
                    log_item.push_back(0x20);
                    log_item.append(peer->host);
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer->method));
                    log_item.push_back(0x20);
                    log_item.append(peer->url);
                    log_item.push_back('\n');
                    std::unique_lock<std::mutex> lock(log_mutex);
                    access_loglist.emplace_back(log_item);
                    lock.unlock();
                }


                // Connection: close 的响应在 http1loop / send_cors_domain 里同步写出，
                // 不进 peer 队列；先把前面 pipeline 请求留在队列里的响应排空，否则同步
                // 写会和 writer 的写交叉，响应顺序也乱。
                // A Connection: close response is written synchronously; drain any earlier
                // pipelined responses first so the direct write cannot interleave with the
                // queue writer.
                if (peer->state.keepalive == false && !peer_session->http2_send_queue.empty())
                {
                    co_await peer_session->h1_wait_send_queue_empty();
                }

                // 普通请求的 CORS 响应头已在解析阶段设好（解析到 Origin 头时按白名单判定）；
                // OPTIONS 预检不进业务：由 send_cors_domain() 重新按白名单输出预检头
                if (peer->iscors)
                {
                    co_await send_cors_domain(peer);
                }
                else
                {
                    co_await http1loop(peer, peer_session);
                }
                DEBUG_LOG("http1loop end");
                if (peer->state.keepalive == false)
                {
                    // 只有前面还有 pipeline 响应时才需要等 writer；队列空时直接返回，
                    // 避免和 writer 的 co_client_session_task 占同一个续体槽导致双方互等。
                    if (!peer_session->http2_send_queue.empty())
                    {
                        co_await peer_session->h1_wait_send_queue_empty();
                    }
                    co_return 3;
                }

if(http_watch_enable)
{                
                // 一条连接累计应答到这么多请求就关连接；压测档不启用，
                // 否则单连接打满会周期性断连、压测数据不可比。
                // single_link_count 初值是 1、在本轮应答完之后才自增，所以这里到 N 就是第 N 条。
                if (single_link_count >= CONST_HTTP1_KEEPALIVE_MAX_REQUESTS)
                {
                    co_return 3;
                }
                single_link_count++;
}
                // clear() 会把 readoffset 归零，先记下本次解析真正吃掉的字节数
                unsigned int consumed = http1pre->readoffset;
                const bool queued = peer->h2s().send_queued;
                http1pre->clear();
                if (queued)
                {
                    // 这个 peer 已经交给 H1 writer，不能在请求循环里 clear()；
                    // 换一个干净 peer 继续解析下一条 pipeline 请求。
                    peer.reset();
                    peer = acquire_peer(peer_session->ioc_index);
                    bind_h1_peer(peer);
                    http1pre->setpeer(peer);
                }
                else
                {
                    peer->clear();
                }
                peer_session->time_limit.store(timeid());
                
                // 同一个包里没被吃掉的字节，是本条连接的下一条请求：read_some 固定从下标 0
                // 写，不搬到头部就被覆盖，那条请求既不响应也不报错、连接一直挂着。
                // 搬过去后下一轮的 if (readnum == 0) 不成立，先解析这段残留，解析完再决定读不读。
                if (readnum > consumed)
                {
                    readnum -= consumed;
                    std::memmove(peer_session->_cache_data, peer_session->_cache_data + consumed, readnum);
                }
                else
                {
                    readnum = 0;
                }
            }
            else
            {
                // 请求还没收完：这一轮交给解析器的字节它全吞下了（头块找不到 CRLF 时
                // readoffset 推到 buffersize，body 按可用长度推进），清零让下一次 read_some 从 0 续写。
                readnum = 0;
            }
        }
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client exit exception");
        peer_session->stop();
    }
    catch (...)
    {
        peer_session->stop();
    }
    co_return 3;
}

asio::awaitable<unsigned int> httpserver::client_http2_loop(unsigned int offsetnum, unsigned int readnum,
                                                           std::shared_ptr<client_session> peer_session,
                                                           std::shared_ptr<http2parse> http2pre)
{
    try
    {
        DEBUG_LOG("client_http2_loop");
        std::shared_ptr<httppeer> peer = acquire_peer(peer_session->ioc_index);
        peer_session->time_limit.store(timeid());
if(log_enable)
{
        peer->client_ip = peer_session->getremoteip();
}
        
        // 这个 peer 只用于连接级错误时的提示响应。必须绑定 socket_session：
        // 发送侧第一步就查 socket_session 是否为空，未绑定会直接把作业回收，
        // 403 正文永远发不出去（只剩 GOAWAY）。
        peer->socket_session = peer_session;

        peer_session->httpv = 2;
        peer->httpv         = 2;

        unsigned int error_state = 0;
        // 同上：只有访问日志在 #ifndef BENCHMARK 里读它。
        // Same as the h1 loop: only the access log reads it, under #ifndef BENCHMARK.
        [[maybe_unused]] unsigned int single_link_count = 0;
        // 本条连接上已上报过的「丢弃 WINDOW_UPDATE」计数，用于只在数字变化时写日志行。
        unsigned int logged_winupdate_dropped = 0;
        std::string log_item;
        for (;;)
        {
            log_item.clear();
            if (readnum == 0)
            {
                // 页内直读，同 client_http1_loop：循环帧直接挂 socket 读，
                // 省掉 read_some 包装协程帧与一跳续体交接；异常由本函数外层 try/catch 收口。
                bool is_error = false;
                if (peer_session->isclose || peer_session->iserror)
                {
                    is_error = true;
                }
                else if (peer_session->isssl)
                {
                    if (peer_session->sslsocket->lowest_layer().is_open())
                    {
                        readnum = co_await peer_session->sslsocket->async_read_some(asio::buffer(peer_session->_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, peer_session->ec));
                    }
                    else
                    {
                        peer_session->isclose = true;
                        is_error            = true;
                    }
                }
                else
                {
                    if (peer_session->socket->is_open())
                    {
                        readnum = co_await peer_session->socket->async_read_some(asio::buffer(peer_session->_cache_data, CACHE_DATA_LENGTH), asio::redirect_error(asio::use_awaitable, peer_session->ec));
                    }
                    else
                    {
                        peer_session->isclose = true;
                        is_error            = true;
                    }
                }
                if (!is_error && peer_session->ec)
                {
                    DEBUG_LOG("read_some exception %s", peer_session->ec.message().c_str());
                    log_item.append(peer_session->ec.message());
                    peer_session->isclose = true;
                    peer_session->iserror = true;
                    is_error              = true;
                }
                else if (!is_error && (peer_session->isclose || peer_session->iserror))
                {
                    is_error = true;
                }
                if (is_error)
                {
                    if(log_enable)
                    {
                        log_item.push_back(0x20);
                        log_item.append(peer_session->client_ip);
                        log_item.push_back(0x20);
                        log_item.append(std::to_string(peer_session->client_port));

                        log_item.push_back('\n');
                        std::unique_lock<std::mutex> lock(log_mutex);
                        error_loglist.emplace_back(log_item);
                        lock.unlock();
                    }
                    break;
                }
                offsetnum = 0;
            }

            // 只前移真正消费掉的长度：流级错误时 process() 停在坏帧末尾，
            // 其后已经读进来的其它流帧要留给下一轮，不能跟着这一帧一起作废
            offsetnum += http2pre->process(&peer_session->_cache_data[offsetnum], readnum - offsetnum);
            // 落在陌生/已结束流上的 WINDOW_UPDATE 只丢不报，没有这条输出就完全不可观测
            // （要点是"丢掉的帧不能变成永久条目"）。攒批上报：坏帧可以按字节
            // 洪水，日志不能跟着一起洪水。
            if (http2pre->winupdate_dropped > logged_winupdate_dropped)
            {
                logged_winupdate_dropped     = http2pre->winupdate_dropped;
if(log_enable)
{
                log_item.clear();
                log_item.append("http2 window_update dropped ");
                log_item.append(std::to_string(http2pre->winupdate_dropped));
                log_item.append(" queued_peers ");
                log_item.append(std::to_string(peer_session->http2_send_queue.size()));
                log_item.append(" max_sid ");
                log_item.append(std::to_string(http2pre->max_client_stream_id));
                log_item.push_back('\n');
                {
                    std::lock_guard<std::mutex> lock(log_mutex);
                    error_loglist.emplace_back(log_item);
                }
}
            }
            if (peer_session->isgoway)
            {
                DEBUG_LOG("http2pre goway %d;", http2pre->error);
                break;
            }
            if (http2pre->error > 0 && !http2pre->error_is_conn)
            {
                DEBUG_LOG("http2 error:%d;", http2pre->error);
                // 流级错误先 RST + cleanup_stream，避免同一请求同时进入业务派发。
                if (co_await http2_handle_parse_error(*http2pre, peer_session))
                {
                    break;
                }
            }
            peer_session->time_limit.store(timeid());
            while (!http2pre->stream_list.empty())
            {
                unsigned int block_steamid = http2pre->stream_list.front();
                http2pre->stream_list.pop();

                auto node = http2pre->http_data.extract(block_steamid);
                if (node.empty())
                    continue;

                auto stream_ptr = std::move(node.mapped());

                if (stream_ptr->socket_session == nullptr)
                    stream_ptr->socket_session = peer_session;

#ifdef BLOCK_HOST_ENABLE
                if (hook_host_http2(stream_ptr))
                {
                    error_state = 1;
                    break;
                }
#endif

if(log_enable)
{
                if (stream_ptr->server_port == 0)
                {
                    stream_ptr->server_ip   = peer_session->getlocalip();
                    stream_ptr->client_ip   = peer_session->getremoteip();
                    stream_ptr->client_port = peer_session->getremoteport();
                    stream_ptr->server_port = peer_session->getlocalport();
                }
}
                // 同 h1：OPTIONS 预检不进业务，由 send_cors_domain() 输出预检头；
                // 只捕 sp 即可，响应头挂在 peer 自己的容器里，协程持有 sp 就不会悬垂
                if (stream_ptr->iscors)
                {
                    asio::co_spawn(peer_session->strand_, [this, peer_session, h2 = http2pre, sp = stream_ptr]() -> asio::awaitable<void>
                                   {
                                       const unsigned int sid = sp->stream_id;
                                       try
                                       {
                                           co_await send_cors_domain(sp);
                                       }
                                       catch (...)
                                       {
                                           // 取消/异常半途收尾；归还照常走汇合点，不绕过在途检查
                                           DEBUG_LOG("http2 cors preflight aborted stream %u", sid);
                                       }
                                       // 移交判定必须在协程末尾同步做：已入队的 peer 由发送环出队点收尾。
                                       // 放进 post 里再读，看到的 send_queued 可能属于回收后的下一条流。
                                       if (!sp->h2s().send_queued)
                                       {
                                           asio::post(peer_session->strand_,
                                                      [h2, sid, p = std::move(sp)]() mutable {
                                                          h2->release_peer_to_pool(sid, std::move(p));
                                                      });
                                       }
                                   },
                                   asio::detached);
                }
                else if (stream_ptr->reject_status > 0)
                {
                    // 站点上传限额：头块解完就回 403，不保留该流持续丢弃正文，避免无用上传消耗带宽和连接窗口。
                    // 响应完成后流被回收，后续 DATA 由解析器按已关闭流回复 RST_STREAM(STREAM_CLOSED)。
                    std::string limit_body = "<h3>" + std::to_string(stream_ptr->reject_status) + " upload size limit</h3>";
                    asio::co_spawn(peer_session->strand_, [this, peer_session, h2 = http2pre, sp = stream_ptr, body = std::move(limit_body)]() -> asio::awaitable<void>
                                   {
                                       const unsigned int sid = sp->stream_id;
                                       try
                                       {
                                           co_await http2_send_status_content(sp, sp->reject_status, body);
                                       }
                                       catch (...)
                                       {
                                           DEBUG_LOG("http2 reject status aborted stream %u", sid);
                                       }
                                       // 移交判定必须在协程末尾同步做：已入队的 peer 由发送环出队点收尾。
                                       // 放进 post 里再读，看到的 send_queued 可能属于回收后的下一条流。
                                       if (!sp->h2s().send_queued)
                                       {
                                           asio::post(peer_session->strand_,
                                                      [h2, sid, p = std::move(sp)]() mutable {
                                                          h2->release_peer_to_pool(sid, std::move(p));
                                                      });
                                       }
                                   },
                                   asio::detached);
                }
                else if (is_unsupported_method(stream_ptr->method))
                {
                    // 与 h1 的 method_not_allowed 同一口径：这四个方法框架有意不支持，
                    // 直接回 405，不进业务控制器（h1 走 http1_send_method_not_allowed）
                    stream_ptr->set_header("Allow", std::string(http_supported_methods_text));
                    asio::co_spawn(peer_session->strand_, [this, peer_session, h2 = http2pre, sp = stream_ptr]() -> asio::awaitable<void>
                                   {
                                       const unsigned int sid = sp->stream_id;
                                       try
                                       {
                                           co_await http2_send_status_content(sp, 405, "<h3>405 Method Not Allowed</h3>");
                                       }
                                       catch (...)
                                       {
                                           DEBUG_LOG("http2 405 send aborted stream %u", sid);
                                       }
                                       // 移交判定必须在协程末尾同步做：已入队的 peer 由发送环出队点收尾。
                                       // 放进 post 里再读，看到的 send_queued 可能属于回收后的下一条流。
                                       if (!sp->h2s().send_queued)
                                       {
                                           asio::post(peer_session->strand_,
                                                      [h2, sid, p = std::move(sp)]() mutable {
                                                          h2->release_peer_to_pool(sid, std::move(p));
                                                      });
                                       }
                                   },
                                   asio::detached);
                }
                else if (stream_ptr->method == static_cast<unsigned char>(HEAD_METHOD::UNKNOW))
                {
                    // 方法名不在框架认得的表里（例如 PATCH）：回 501，同样不进业务控制器。
                    // h1 侧对同一个请求走 http1_send_not_implemented，并且必须关连接
                    //（正文没人消费）；这里帧是自定界的，只作废这一条流。
                    asio::co_spawn(peer_session->strand_, [this, peer_session, h2 = http2pre, sp = stream_ptr]() -> asio::awaitable<void>
                                   {
                                       const unsigned int sid = sp->stream_id;
                                       try
                                       {
                                           co_await http2_send_status_content(sp, 501, "<h3>501 Not Implemented</h3>");
                                       }
                                       catch (...)
                                       {
                                           DEBUG_LOG("http2 501 send aborted stream %u", sid);
                                       }
                                       // 移交判定必须在协程末尾同步做：已入队的 peer 由发送环出队点收尾。
                                       // 放进 post 里再读，看到的 send_queued 可能属于回收后的下一条流。
                                       if (!sp->h2s().send_queued)
                                       {
                                           asio::post(peer_session->strand_,
                                                      [h2, sid, p = std::move(sp)]() mutable {
                                                          h2->release_peer_to_pool(sid, std::move(p));
                                                      });
                                       }
                                   },
                                   asio::detached);
                }
                else
                {
                    asio::co_spawn(peer_session->strand_, [this, peer_session, h2 = http2pre, sp = stream_ptr]() -> asio::awaitable<void>
                                   {
                                       const unsigned int sid = sp->stream_id;
                                       try
                                       {
                                           co_await http2loop(sp);
                                       }
                                       catch (...)
                                       {
                                           // 客户端断连时 async_write 抛 operation_aborted；不接住
                                           // 这一步的 sp 只能由 deleter 直接回全局池，
                                           // 绕过本连接池的在途定时器检查。
                                           DEBUG_LOG("http2loop aborted stream %u", sid);
                                       }
                                       // 移交判定必须在协程末尾同步做：已入队的 peer 由发送环出队点收尾。
                                       // 放进 post 里再读，看到的 send_queued 可能属于回收后的下一条流。
                                       if (!sp->h2s().send_queued)
                                       {
                                           asio::post(peer_session->strand_,
                                                      [h2, sid, p = std::move(sp)]() mutable {
                                                          h2->release_peer_to_pool(sid, std::move(p));
                                                      });
                                       }
                                   },
                                   asio::detached);
                }

                single_link_count++;
                http2pre->steam_count += 1;

if(log_enable)
{
                log_item.clear();
                log_item.append(stream_ptr->client_ip);
                log_item.push_back(0x20);
                log_item.append(get_date("%Y-%m-%d %X"));
                log_item.push_back(0x20);
                log_item.append(std::to_string(single_link_count));
                log_item.push_back(0x20);
                log_item.append(std::to_string(stream_ptr->server_port));
                log_item.push_back(0x20);
                log_item.append("H2");
                log_item.push_back(0x20);
                log_item.append(stream_ptr->host);
                log_item.push_back(0x20);
                log_item.append(std::to_string(stream_ptr->method));
                log_item.push_back(0x20);
                log_item.append(stream_ptr->url);
                log_item.push_back('\n');
                {
                    std::unique_lock<std::mutex> lock(log_mutex);
                    access_loglist.emplace_back(log_item);
                }
}
                // 登记这条流的 peer 弱引用（与 http2parse HEADERS emplace 处同步，幂等覆盖）。
                http2pre->http_data_weak.insert_or_assign(block_steamid, stream_ptr);
            }

            // 同一批字节可能先完整收下 HEADERS，再遇到连接级坏帧。先提交已受理请求，
            // 再处理连接错误；GOAWAY 只排空已入队帧，不等待业务协程。
            if (http2pre->error > 0 && http2pre->error_is_conn)
            {
                DEBUG_LOG("http2 error:%d;", http2pre->error);
                if (co_await http2_handle_parse_error(*http2pre, peer_session))
                {
                    break;
                }
            }

            if (error_state > 0)
            {
                // last_stream_id 必须报「最后受理的流」：传 0 等于谎称一条都没处理，
                // 客户端把在途流全部作废，随后真实的响应就成了迟到帧。
                // 与 http2_handle_parse_error 的连接级路径同理。
                co_await peer_session->async_send_goway(http2pre->max_client_stream_id, 0);
                break;
            }

if(http_watch_enable)
{
            if (http2pre->steam_count > CONST_HTTP2_MAX_STREAMS)
            {
                DEBUG_LOG("client http2 > 2024 stream close ");
                // 同上：本连接已经受理过流，GOAWAY 要带真实水位。
                co_await peer_session->async_send_goway(http2pre->max_client_stream_id, 0);
                break;
            }
}
            // 只有整块读完才允许下一轮 read_some 覆盖 _cache_data（它从下标 0 写，
            // 未解析的尾部一旦被覆盖就永久丢帧）；留着尾巴就接着从 offsetnum 解。
            if (offsetnum >= readnum)
            {
                readnum   = 0;
                offsetnum = 0;
            }
        }
        peer_session->wake_ring_consumer();
        http2pre->clsoesend();
        co_await peer_session->async_stop(true);
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client exit exception");
        peer_session->stop();
    }
    catch (...)
    {
        peer_session->stop();
    }
    co_return 0;
}

// 首包阶段的错误日志：记录客户端 ip/port 与已读到的原始字节。
// 原先在 clientpeerfun 里重复了两遍，收敛到这里。
void httpserver::log_client_first_error(std::shared_ptr<client_session> peer_session, unsigned int readnum)
{
    if(log_enable)
    {    
        std::string log_item;
        log_item.push_back(0x20);
        log_item.append(peer_session->client_ip);
        log_item.push_back(0x20);
        log_item.append(std::to_string(peer_session->client_port));
        log_item.push_back(0x20);

        if (readnum < 128)
        {
            for (size_t i = 0; i < readnum; i++)
            {
                log_item.push_back(peer_session->_cache_data[i]);
            }
        }

        log_item.push_back('\n');
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(log_item);
        lock.unlock();
    }
    else
    {
        (void)peer_session;
        (void)readnum;    
    }
}

// HTTP/2 统一入口。
// 收敛前两条路径各写一遍「校验前言 → 初始化发送设施 → 回 SETTINGS → 进解析循环」，
// 且对首包字节数的处理互不一致（直连分支无上限、h2c 分支额外限制 readnum > 256），
// 而 read_first/read_some 都是单次 async_read_some、不保证读满：
//   - readnum < 24 直接断连 → preface 被 TCP 拆包就误杀合法客户端
//   - h2c 的 readnum > 256  → 客户端把 preface+SETTINGS+HEADERS 一次发出就断连，
//                             且 256 小于 make_h2c_header 的合法返回上界 398
// 这里统一改为「补读前言 + 按缓冲区实际余量限流」，不再按首包大小判生死。
asio::awaitable<unsigned int> httpserver::client_h2_enter(std::shared_ptr<client_session> peer_session,
                                                          unsigned int &readnum,
                                                          std::string_view h2c_first_request)
{
    // 缓冲区尾部要留给 h2c 首帧，读入上限相应收缩（放不下 24 字节前言则直接失败）
    if (h2c_first_request.size() >= CACHE_DATA_LENGTH)
    {
        co_return 3;
    }
    unsigned int limit = CACHE_DATA_LENGTH - static_cast<unsigned int>(h2c_first_request.size());
    if (limit < 24)
    {
        co_return 3;
    }

    // 连接前言固定 24 字节（RFC 9113 §3.4），TCP 拆包时补读而不是直接断连
    if (co_await peer_session->read_at_least(24, readnum, limit))
    {
        log_client_first_error(peer_session, readnum);
        co_return 3;
    }

    auto http2pre = std::make_shared<http2parse>();
    http2pre->setsession(peer_session);
    peer_session->httpv = 2;
    asio::co_spawn(peer_session->strand_,
                   ring_client_http2_send_loop(peer_session, http2pre), asio::detached);

    for (size_t i = 0; i < 24; i++)
    {
        if (peer_session->_cache_data[i] != magicstr[i])
        {
            co_await peer_session->co_send_setting();
            co_await peer_session->async_send_goway(0, 0x1);
            co_return 3;
        }
    }

    // h2c：用于升级的 HTTP/1 请求即 stream 1，把转换出的首帧追加在前言数据之后，
    // 让解析器按「客户端前言 → 服务端构造的首帧」顺序消费
    if (h2c_first_request.empty() == false)
    {
        if (static_cast<unsigned int>(h2c_first_request.size()) > CACHE_DATA_LENGTH - readnum)
        {
            co_await peer_session->co_send_setting();
            co_await peer_session->async_send_goway(0, 0x1);
            co_return 3;
        }
        std::memcpy(peer_session->_cache_data + readnum, h2c_first_request.data(), h2c_first_request.size());
        readnum += static_cast<unsigned int>(h2c_first_request.size());
    }

    co_await peer_session->co_send_setting();

    co_return co_await client_http2_loop(24, readnum, peer_session, http2pre);
}

// 环满时给 Close 帧有界重试机会；仍失败则调用方继续走排空并关闭连接。
static asio::awaitable<bool> ws_send_close_bounded(std::shared_ptr<client_session> peer_session, unsigned short code)
{
    asio::steady_timer timer(peer_session->strand_);
    for (size_t i = 0; i < 100; ++i)
    {
        if (ws::post_send_close(*peer_session, code))
        {
            co_return true;
        }
        if (peer_session->isclose || peer_session->iserror)
        {
            co_return false;
        }
        if (i + 1 < 100)
        {
            timer.expires_after(std::chrono::milliseconds(20));
            co_await timer.async_wait(asio::use_awaitable);
        }
    }
    DEBUG_LOG("websocket close frame dropped: ring remained full or over byte limit");
    co_return false;
}

// 关闭前等发送环排空，再 stop()。
// 否则 Close 帧刚入环就关 socket，最后一帧会丢失。最多等约 2 秒，出错立即放弃。
static asio::awaitable<void> ws_drain_ring_then_stop(std::shared_ptr<client_session> peer_session)
{
    if (peer_session->send_ring_queue)
    {
        asio::steady_timer timer(peer_session->strand_);
        for (size_t i = 0; i < 100 && !peer_session->iserror; ++i)
        {
            if (peer_session->send_ring_queue->head_.load(std::memory_order_acquire) ==
                peer_session->send_ring_queue->tail_.load(std::memory_order_acquire))
            {
                break;
            }
            timer.expires_after(std::chrono::milliseconds(20));
            co_await timer.async_wait(asio::use_awaitable);
        }
    }
    peer_session->stop();
    co_return;
}

// 退出前回收业务从未取走的落盘消息：只清 content_list 中残留的 isfile 项，
// 业务已 pop 走的（含读后的删除责任）不碰。与线程池 pop 靠 content_list_mutex 互斥。
static void ws_cleanup_spilled_files(const std::shared_ptr<websockets_api> &websockets)
{
    if (!websockets)
        return;
    std::unique_lock<std::mutex> lock(websockets->content_list_mutex);
    for (auto iter = websockets->content_list.begin(); iter != websockets->content_list.end();)
    {
        if (iter->isfile)
        {
            std::remove(iter->value.c_str());
            iter = websockets->content_list.erase(iter);
        }
        else
        {
            ++iter;
        }
    }
}

// 入站派发水位：等本连接退到 LOW 水位，最多 CONST_WEBSOCKET_QUEUE_STALL_MAX_MS（每 20ms 一轮）。
// 返回 true = 已退到水位下，调用方可以重新入队/派发。
// 暂停 async_read 就是背压本身：每轮只喂 4096B 给解析器，停在这里时未读字节留在内核缓冲，
// 压力退回对端的 TCP 窗口，不丢消息也不断连。代价边界：本连接的控制帧（close/ping）与这条
// 读协程同一条循环，等待期间一并延迟，上界就是那个 2 秒，远小于既有 8s 心跳周期。
// 出错或业务置 isclose 立刻放弃等待。
static asio::awaitable<bool> ws_wait_ingress_low_water(const std::shared_ptr<websockets_api> &websockets,
                                                       const std::shared_ptr<client_session> &peer_session,
                                                       bool is_coroutine_mode)
{
    asio::steady_timer timer(peer_session->strand_);
    unsigned long long waited_ms = 0;
    while (waited_ms < CONST_WEBSOCKET_QUEUE_STALL_MAX_MS &&
           !peer_session->iserror && !websockets->isclose)
    {
        bool still_over = false;
        if (is_coroutine_mode)
        {
            still_over = websockets->inflight_dispatch.load(std::memory_order_acquire) >=
                             CONST_WEBSOCKET_QUEUE_LOW_ITEMS ||
                         websockets->inflight_bytes.load(std::memory_order_acquire) >=
                             CONST_WEBSOCKET_QUEUE_LOW_BYTES;
        }
        else
        {
            still_over = websockets->queue_items() >= CONST_WEBSOCKET_QUEUE_LOW_ITEMS ||
                         websockets->queue_bytes() >= CONST_WEBSOCKET_QUEUE_LOW_BYTES;
        }
        if (!still_over)
        {
            co_return true;
        }
        timer.expires_after(std::chrono::milliseconds(20));
        co_await timer.async_wait(asio::use_awaitable);
        waited_ms += 20;
    }
    co_return false;
}

// 协程模式没有在途上限，尺子是在途 async_onmessage 的条数与载荷字节。
// reserve 在派发前（拒了就不 spawn）；release 挂在协程帧的局部对象上，
// 业务提前 return、异常展开、协程被取消三条出口都会走到。
struct ws_inflight_release
{
    std::shared_ptr<websockets_api> ws;
    unsigned long long bytes;
    ~ws_inflight_release()
    {
        ws->inflight_dispatch.fetch_sub(1, std::memory_order_acq_rel);
        ws->inflight_bytes.fetch_sub(bytes, std::memory_order_acq_rel);
    }
};

// 条数是主尺子，判定和占位必须在同一次 CAS 里完成：先 load 再 fetch_add 是 check-then-act，
// 两个占位者可以各自看着界内、然后一起加上去。字节尺子仍然只能"看一眼再加"——两个原子量没法
// 比在同一次 CAS 里，残差上界就是一条在途消息（落盘消息的 value 是临时文件路径，量的是路径长度）。
static bool ws_inflight_reserve(websockets_api &websockets, unsigned long long bytes)
{
    unsigned long long items = websockets.inflight_dispatch.load(std::memory_order_acquire);
    for (;;)
    {
        if (items >= CONST_WEBSOCKET_QUEUE_HIGH_ITEMS ||
            websockets.inflight_bytes.load(std::memory_order_acquire) >= CONST_WEBSOCKET_QUEUE_HIGH_BYTES)
        {
            return false;
        }
        if (websockets.inflight_dispatch.compare_exchange_weak(items, items + 1, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            break;
        }
    }
    websockets.inflight_bytes.fetch_add(bytes, std::memory_order_acq_rel);
    return true;
}

static asio::awaitable<void> ws_dispatch_onmessage_co(std::shared_ptr<websockets_api> websockets,
                                                      websockets_data_list_t msg)
{
    // bytes 必须在 msg 被 move 进业务之前取（落盘消息的 value 是临时文件路径，这里量的是路径长度，
    // 与 queue_bytes() 同口径——大消息的体量由条数尺子兜住）
    ws_inflight_release release_guard{websockets, msg.value.size()};
    co_await websockets->async_onmessage(std::move(msg));
    co_return;
}

asio::awaitable<unsigned int> httpserver::client_websocket_loop(std::shared_ptr<httppeer> peer, std::shared_ptr<websocket_t> ws, std::shared_ptr<client_session> peer_session)
{
    std::shared_ptr<websockets_api> websockets;
    try
    {
        std::string log_item;
        WEBSOCKET_REG &wsreg = get_websocket_reg();

        unsigned int window_update_num   = 0;
        unsigned int has_send_update_num = 0;

        if (peer->pathinfos.size() > 1)
        {
            for (size_t i = 0; i < peer->pathinfos[1].size(); i++)
            {
                if (peer->pathinfos[1][i] >= '0' && peer->pathinfos[1][i] <= '9')
                {
                    window_update_num = window_update_num * 10 + (peer->pathinfos[1][i] - '0');
                }
                if (window_update_num > 0xFFFFFFFE)
                {
                    peer_session->stop();
                    co_return 0;
                }
            }
        }
        if (peer->pathinfos.size() > 2)
        {
            for (size_t i = 0; i < peer->pathinfos[2].size(); i++)
            {
                if (peer->pathinfos[2][i] >= '0' && peer->pathinfos[2][i] <= '9')
                {
                    has_send_update_num = has_send_update_num * 10 + (peer->pathinfos[2][i] - '0');
                }
                if (has_send_update_num > 0xFFFFFFFE)
                {
                    peer_session->stop();
                    co_return 0;
                }
            }
        }

        if (peer->pathinfos.empty())
        {
            peer_session->stop();
            co_return 0;
        }

        auto wsiter = wsreg.find(peer->pathinfos[0]);
        if (wsiter == wsreg.end())
        {
            // 路由未注册：101 尚未发出，仍是 HTTP 阶段，回 404 再断
            log_item = ws::make_error(404);
            co_await peer_session->async_send_writer(log_item);
            peer_session->stop();
            co_return 0;
        }

        websockets = wsiter->second(window_update_num, has_send_update_num);
        // 工厂是开放的 std::function 注册表：内置工厂全部 make_shared 无条件非空，
        // 但业务自定义工厂可能按参数返回 nullptr。空指针解引用是 SIGSEGV，外层
        // catch 抓不到，必须在解引用前挡住。此时 101 尚未发出，按未注册路由同
        // 样回 404 再断。URL 路径段传入的两个 unsigned int 只是对象成员，不会
        // 让内置工厂返回空——判空针对的是第三方工厂，不是远程可控参数。
        if (!websockets)
        {
            DEBUG_LOG("websocket factory returned null for path %.*s", static_cast<int>(peer->pathinfos[0].size()), peer->pathinfos[0].data());
            log_item = ws::make_error(404);
            co_await peer_session->async_send_writer(log_item);
            peer_session->stop();
            co_return 0;
        }
        websockets->session_sock = peer_session;
        websockets->url          = peer->url;

        // 分配发送环，消费者协程作为唯一写者，避免并发写同一 socket。
        // WS 启动时分配独立发送环，消费者走 ring_client_send_loop。
        bool need_start_ring = false;
        if (!peer_session->send_ring_queue)
        {
            auto &ring_pool                = get_send_ring_pool();
            peer_session->send_ring_queue = ring_pool.get_cache_ptr();
            need_start_ring                = true;
        }

        // 101 响应作为环中首帧入环，确保先握手再发数据。
        // 对端 offer 含 permessage-deflate 时协商（双 no-context，每消息独立流）；
        // 未协商时 RSV≠0 的帧仍由 ws_parser 按 1002 拒绝。
        bool ws_deflate_ext = ws->permessagedeflate && !ws->perframedeflate && !ws->deflateframe;
        log_item            = ws::make_101(ws->key, ws_deflate_ext);
        // The plain WS send ring starts a second writer. Drain the H1 peer queue
        // first, otherwise a pipelined HTTP/1 response still in flight would be
        // interleaved with the 101.
        if (!peer_session->http2_send_queue.empty())
        {
            co_await peer_session->h1_wait_send_queue_empty();
        }
        // 101 之后的 socket 归 WS 环；H1 writer 退出，不能再碰这个 socket。
        peer_session->h1_stop_send_writer();
        if (!peer_session->post_write(log_item))
        {
            // 环满或连接已关闭，101 发不出去，放弃握手
            DEBUG_LOG("websocket 101 post_write failed ");
            peer_session->stop();
            co_return 0;
        }

        // 101 入环后再启动消费者，保证 101 是首帧。
        if (need_start_ring)
        {
            asio::co_spawn(peer_session->strand_,
                           ring_client_send_loop(peer_session),
                           asio::detached);
        }

        // 有定时器的连接加入定时队列，放在 101 入环之后保证 FIFO。
        // 开了服务端 ping 保活时所有连接都要进表——保活是框架职责，跟业务要不要 run_loop 无关。
        if (websockets->durtime > 0 || CONST_WEBSOCKET_PING_INTERVAL > 0)
        {
            std::lock_guard<std::mutex> lk(websocket_task_mutex);
            websockettasks.emplace_back(websockets);
            websocketcondition.notify_one();
        }

        if (websockets->is_coroutine())
        {
            co_await websockets->async_onopen();
        }
        else
        {
            websockets->onopen();
        }

        websockets->host                  = peer->host;
        if (peer->get.is_object())
        {
            for (auto &[key, value] : peer->get.as_object())
            {
                websockets_api_data_t temp;
                temp.name  = key;
                temp.value = value.to_string();
                websockets->header.push_back(temp);
            }
        }

        for (auto iter = peer->cookie.begin(); iter != peer->cookie.end(); iter++)
        {
            websockets_api_data_t temp;
            temp.name  = iter->first;
            temp.value = iter->second;
            websockets->header.push_back(temp);
        }

        unsigned int readnum               = 0;
        unsigned long long total_recv_data = 0;
        // 本连接累计丢过多少条入站消息（越水位丢最新一条、线程池拒单取回都算），收尾时一行日志
        unsigned long long ws_ingress_dropped = 0;
        ws::ws_parser ws_in_parser;
        // 入站限额来自编译期常量（common/cost_define.h）
        static_assert(CONST_WEBSOCKET_SPILL_THRESHOLD < CONST_WEBSOCKET_MAX_FRAME_SIZE &&
                          CONST_WEBSOCKET_MAX_FRAME_SIZE <= CONST_WEBSOCKET_MAX_MESSAGE_SIZE,
                      "ws limits invariant: spill < max_frame <= max_message");
        static_assert(ws::kDefaultMaxFramePayload == CONST_WEBSOCKET_MAX_FRAME_SIZE &&
                          ws::kDefaultMaxMessagePayload == CONST_WEBSOCKET_MAX_MESSAGE_SIZE &&
                          ws::kDefaultSpillThreshold == CONST_WEBSOCKET_SPILL_THRESHOLD,
                      "cost_define.h and ws_wire.h default limits drifted");
        ws_in_parser.set_limits(CONST_WEBSOCKET_MAX_FRAME_SIZE,
                                CONST_WEBSOCKET_MAX_MESSAGE_SIZE,
                                CONST_WEBSOCKET_SPILL_THRESHOLD);
        peer_session->ws_deflate = ws_deflate_ext;
        ws_in_parser.set_deflate_ext(ws_deflate_ext);

        // 丢掉一条入站消息的收尾：落盘的文件顺手 unlink，本连接计数加一，按 1/256 节流记一行日志。
        // 越水位丢弃和线程池拒单取回都走这里，保证"消息要么在队列里等着业务来取，要么进了这个计数"。
        auto drop_ingress_message = [&](websockets_data_list_t &dropped, [[maybe_unused]] const char *cause)
        {
            if (dropped.isfile && !dropped.value.empty())
            {
                std::remove(dropped.value.c_str());
            }
            ws_ingress_dropped += 1;
            if (ws_ingress_dropped != 1 && ws_ingress_dropped % 256 != 0)
            {
                return;
            }
if(log_enable)
{
            log_item.clear();
            log_item.append(peer_session->client_ip);
            log_item.push_back(0x20);
            log_item.append(std::to_string(peer_session->client_port));
            log_item.append(" websocket ingress ");
            log_item.append(cause);
            log_item.append(std::to_string(ws_ingress_dropped));
            log_item.append(" messages");
            log_item.push_back('\n');
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back(log_item);
            lock.unlock();
}
        };

        for (;;)
        {
            log_item.clear();
            readnum       = 0;
            bool is_error = co_await peer_session->read_some(readnum, log_item);
            if (is_error)
            {
if(log_enable)
{
                log_item.push_back(0x20);
                log_item.append(peer_session->client_ip);
                log_item.push_back(0x20);
                log_item.append(std::to_string(peer_session->client_port));

                log_item.push_back('\n');
                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back(log_item);
                lock.unlock();
}
                //save error log
                peer_session->stop();
                if (websockets->is_coroutine())
                {
                    co_await websockets->async_onclose();
                }
                else
                {
                    websockets->onclose();
                }
                ws_cleanup_spilled_files(websockets);
                co_return 3;
            }

            // 入站解析
            if (!ws_in_parser.feed(
                    reinterpret_cast<unsigned char *>(peer_session->_cache_data),
                    readnum))
            {
                // 协议错误：回对应 Close 码（1002/1007/1009/1011）后等环排空再关
                co_await ws_send_close_bounded(peer_session, ws_in_parser.error_code());
                if (websockets->is_coroutine())
                {
                    co_await websockets->async_onclose();
                }
                else
                {
                    websockets->onclose();
                }
                ws_cleanup_spilled_files(websockets);
                co_await ws_drain_ring_then_stop(peer_session);
                co_return 3;
            }

            total_recv_data += readnum;
            if (total_recv_data > CONST_WEBSOCKET_POST_DATA_SIZE)
            {
                // data too large (>4G)
                DEBUG_LOG("websockets big data");
if(log_enable)
{
                log_item.clear();
                log_item.append(peer_session->client_ip);
                log_item.push_back(0x20);
                log_item.append(std::to_string(peer_session->client_port));
                log_item.append(" websocket data big 4G ");
                log_item.push_back('\n');
                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back(log_item);
                lock.unlock();
}
                // 数据量超限：回 Close(1009) 后等环排空再关
                co_await ws_send_close_bounded(peer_session, 1009);
                if (websockets->is_coroutine())
                {
                    co_await websockets->async_onclose();
                }
                else
                {
                    websockets->onclose();
                }
                ws_cleanup_spilled_files(websockets);
                co_await ws_drain_ring_then_stop(peer_session);
                co_return 3;
            }

            // 按解析顺序处理控制帧和数据消息，确保 Close 前的消息先于关闭握手交付。
            while (!websockets->isclose && (ws_in_parser.has_control() || ws_in_parser.has_message()))
            {
                if (ws_in_parser.next_is_control())
                {
                    auto ctrl = ws_in_parser.pop_control();
                    if (ctrl.op == ws::opcode::close)
                    {
                        // 解析器已校验关闭载荷；空载荷回 1000，否则回显状态码。
                        unsigned short echo_code = 1000;
                        if (ctrl.payload.size() >= 2)
                        {
                            echo_code = static_cast<unsigned short>(
                                (static_cast<unsigned char>(ctrl.payload[0]) << 8) |
                                static_cast<unsigned char>(ctrl.payload[1]));
                        }
                        co_await ws_send_close_bounded(peer_session, echo_code);
                        websockets->isclose = true;
                        if (websockets->is_coroutine())
                        {
                            co_await websockets->async_onclose();
                        }
                        else
                        {
                            websockets->onclose();
                        }
                        DEBUG_LOG("websockets close");
                        break;
                    }
                    else if (ctrl.op == ws::opcode::ping)
                    {
                        // 旧钩子名字沿用至今：收到 ping 时调它，业务迁到 onping 后再删
                        websockets->onpong();
                        websockets->onping(ctrl.payload);
                        // Pong 走环，与业务 send 统一出口；入环失败不能继续假装连接健康。
                        if (!ws::post_send_pong(*peer_session, ctrl.payload))
                        {
                            DEBUG_LOG("websocket pong frame dropped: closing connection");
                            websockets->isclose = true;
                        }
                    }
                    else if (ctrl.op == ws::opcode::pong)
                    {
                        // 收到我方 ping 的回应。存活记账不依赖这个钩子：读循环底部按收到的字节刷新
                        websockets->onpong(ctrl.payload);
                    }
                    continue;
                }

                websockets_data_list_t ws_temp_data = ws_in_parser.pop_message();
                bool is_co_mode                     = websockets->is_coroutine();
                bool delivered                      = false;

                if (is_co_mode)
                {
                    delivered = ws_inflight_reserve(*websockets, ws_temp_data.value.size());
                }
                else
                {
                    // push 在水位上返回 false 时不移动 msg，同一条可以拿回来重试
                    delivered = websockets->push(std::move(ws_temp_data));
                }

                if (!delivered)
                {
                    // 越水位：暂停 async_read 做背压，等它退到 LOW 水位再重试
                    if (co_await ws_wait_ingress_low_water(websockets, peer_session, is_co_mode))
                    {
                        delivered = is_co_mode ? ws_inflight_reserve(*websockets, ws_temp_data.value.size()) : websockets->push(std::move(ws_temp_data));
                    }
                    // 单次等待超时也补一枪：wait 的 LOW 闸门和 reserve 的 HIGH 闸门之间
                    // 有一段灰区，wait 超时那一刻 inflight 可能刚巧从 HIGH 退到中间，
                    // 不重试直接丢会不必要地多出一条 dropped 计数。
                    if (!delivered)
                    {
                        delivered = is_co_mode ? ws_inflight_reserve(*websockets, ws_temp_data.value.size()) : websockets->push(std::move(ws_temp_data));
                    }
                }

                if (delivered)
                {
                    if (is_co_mode)
                    {
                        // 异步处理，支持双工收发；在途计数由 ws_dispatch_onmessage_co 成对释放
                        asio::co_spawn(peer_session->strand_,
                                       ws_dispatch_onmessage_co(websockets, std::move(ws_temp_data)),
                                       asio::detached);
                    }
                    else
                    {
                        // 双工：投完立刻回去继续收帧，不等业务钩子（seqid 已经带在消息里，
                        // 要排序是业务的事）。钩子抛异常由 run_conn_task 收口并记日志。
                        if (!post_conn_step("ws.onmessage", [ws = websockets]()
                                            { ws->onmessage(); }))
                        {
                            // 线程池没接单（关池那几秒、以及测试钩子两条路）：这条消息没人来取了，
                            // 从队尾拿回来按丢弃记账，队列里不留无人认领的消息。
                            // 队尾不是这一条说明业务已经把它取走，那就只记账、不动别人的消息。
                            websockets_data_list_t take_back;
                            bool got_back = false;
                            {
                                std::lock_guard<std::mutex> lock(websockets->content_list_mutex);
                                if (!websockets->content_list.empty() &&
                                    websockets->content_list.back().seqid == ws_temp_data.seqid)
                                {
                                    take_back = std::move(websockets->content_list.back());
                                    websockets->content_list.pop_back();
                                    got_back = true;
                                }
                            }
                            // got_back=false 时 ws_temp_data 已被 push 搬空，这里只会加一条丢弃计数：
                            // 那条消息已被业务取走，落盘文件的删除责任随之归业务，不再由框架 unlink。
                            drop_ingress_message(got_back ? take_back : ws_temp_data, "pool reject, dropped ");
                        }
                    }
                }
                else
                {
                    // 有界等待（CONST_WEBSOCKET_QUEUE_STALL_MAX_MS）后水位仍堵着：丢最新一条并计数，
                    // 默认不断连。落盘消息的 unlink 在收尾里做，丢一条漏一个临时文件（R3 同族）。
                    drop_ingress_message(ws_temp_data, "queue over watermark, dropped ");
                }
            }

            // 每收到一批入站字节就把回收期限往前推（pong 也算），上限见 CONST_WEBSOCKET_IDLE_LIMIT
            unsigned int rx_now = timeid();// 同一批入站只取一次时刻，两处刷新共用这份快照
            peer_session->time_limit.store(rx_now + CONST_WEBSOCKET_IDLE_LIMIT);
            // 同时刷 pong 存活判定的观测点：与 time_limit 同拍，避免"time_limit 被 run_loop 续期
            // 但其实没有真实入站"的口径偏差（run_loop 续期业务心跳不算真实对端存活）。
            // Both refresh points in the same batch — keeps pong-timeout immune to run_loop
            // synthetic heartbeats that extend time_limit without real inbound bytes.
            // 放在 websockets_api（per-WS-conn）上，避免 client_session（HTTP/1/2/WS 共用）膨胀。
            // Lives on websockets_api (per-WS-conn) to keep client_session lean.
            websockets->ws_last_rx_seen.store(rx_now, std::memory_order_relaxed);
            if (websockets->isclose)
            {
                if (ws_ingress_dropped > 0)
                {
if(log_enable)
{
                    log_item.clear();
                    log_item.append(peer_session->client_ip);
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer_session->client_port));
                    log_item.append(" websocket ingress dropped total ");
                    log_item.append(std::to_string(ws_ingress_dropped));
                    log_item.append(" on close");
                    log_item.push_back('\n');
                    std::unique_lock<std::mutex> lock(log_mutex);
                    error_loglist.emplace_back(log_item);
                    lock.unlock();
}
                }
                ws_cleanup_spilled_files(websockets);
                // 等 Close 帧出环后再关，避免握手丢失
                co_await ws_drain_ring_then_stop(peer_session);
                co_return 0;
            }
        }
        peer_session->stop();
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client exit exception");
        ws_cleanup_spilled_files(websockets);
        peer_session->stop();
    }
    catch (...)
    {
        ws_cleanup_spilled_files(websockets);
        peer_session->stop();
    }
    co_return 0;
}

asio::awaitable<unsigned int> httpserver::client_rpc_loop(unsigned int readnum, std::shared_ptr<client_session> peer_session)
{
    std::shared_ptr<httppeer> peer = acquire_peer(peer_session->ioc_index);
    std::shared_ptr<rpc_parse> rpc = std::make_shared<rpc_parse>();

    peer->socket_session = peer_session->shared_from_this();
    rpc->peer            = peer;
    std::string log_item;
    try
    {
        for (;;)
        {
            log_item.clear();
            if (readnum == 0)
            {
                bool is_error = co_await peer_session->read_some(readnum, log_item);
                if (is_error)
                {
if(log_enable)
{
                    log_item.push_back(0x20);
                    log_item.append(peer_session->client_ip);
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer_session->client_port));

                    log_item.push_back('\n');
                    std::unique_lock<std::mutex> lock(log_mutex);
                    error_loglist.emplace_back(log_item);
                    lock.unlock();
}
                    peer_session->stop();
                    co_return 3;
                }
            }

            if (rpc->isbegin)
            {
                rpc->process_append(peer_session->_cache_data, readnum);
            }
            else
            {
                rpc->process(peer_session->_cache_data, readnum);
            }

            if (rpc->iserror)
            {
                rpc->async_send_error();
                co_await peer_session->async_send_writer(rpc->send_content);
                co_return 3;
            }

            if (rpc->isfinish)
            {
                DEBUG_LOG("---  rpc co handle --------");
                // 对齐 http1 dynamic：解析会话、设置默认响应状态
                peer->linktype = 0;
                peer->parse_session();
                peer->status(200);
                peer->content_type.clear();
                // clear_peer_data() 不清 send_header，httppeer::clear() 又不在 RPC 链路上，
                // 不在此清掉则上一个请求的自定响应头会跟着同连接的后续所有请求
                peer->send_header.clear();
                peer->etag.clear();
                peer->output.clear();

                // — v6: 链的执行统一在 router::co_resolve —
                co_await get_router().co_resolve(peer);

                if (!rpc->is_send)
                {
                    if (peer->get_status() < 100)
                    {
                        peer->status(200);
                    }
                    if (!peer->isset_type())
                    {
                        peer->type("text/html; charset=utf-8");
                    }

                    rpc->build_header();
                    if (rpc->iserror)
                    {
                        rpc->async_send_error();
                        co_await peer_session->async_send_writer(rpc->send_content);
                        clear_peer_data(peer);
                        rpc->reset();
                        co_return 3;
                    }

                    co_await peer_session->async_send_writer(rpc->send_content);
                    if (peer->output.size() > 0)
                    {
                        co_await peer_session->async_send_writer(peer->output);
                    }
                }

                // 请求间清理 peer 数据，准备下一个请求
                clear_peer_data(peer);
                const unsigned int used = rpc->offsetnum;// reset() 会清 offsetnum，必须先取
                rpc->reset();

                // 同一 TCP 段里还带着下一条请求（流水线）：未消费字节前移到缓冲头，
                // 下一轮 readnum != 0 会跳过 read_some，直接 process() 解析它。
                // _cache_data 是 CACHE_DATA_LENGTH 的池缓冲，left <= CACHE_DATA_LENGTH 一定放得下。
                if (used < readnum)
                {
                    unsigned int left = readnum - used;
                    std::memmove(peer_session->_cache_data,
                                 peer_session->_cache_data + used,
                                 left);
                    readnum = left;
                    if (readnum < 4)
                    {
                        // process() 要求首包至少 4 字节 "rpc "；不足就补读，别误杀合法流水线
                        bool bad = co_await peer_session->read_at_least(4, readnum, CACHE_DATA_LENGTH);
                        if (bad)
                        {
                            peer_session->stop();
                            co_return 3;
                        }
                    }
                    continue;// 跳过末尾的 readnum = 0
                }
            }

            readnum = 0;
        }
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client exit exception");
        peer_session->stop();
    }
    catch (...)
    {
        peer_session->stop();
    }
    co_return 0;
}

// 同步钩子没给出结论（抛出 / 池没接单）时的日志形状：本文件里几条投池通路共用。
static std::string hook_fail_log(const char *what, const std::exception_ptr &eptr, bool rejected, const std::shared_ptr<client_session> &peer_session)
{
    std::string log_item(what);
    log_item.push_back(0x20);
    log_item += eptr ? exception_text(eptr) : (rejected ? "thread pool rejected" : "no result");
    if (peer_session)
    {
        log_item.push_back(0x20);
        log_item.append(peer_session->client_ip);
        log_item.push_back(0x20);
        log_item.append(std::to_string(peer_session->client_port));
    }
    log_item.push_back('\n');
    return log_item;
}

// 三套常驻出站客户端（redis_subpub / ws_subpub / sock_subpub）钩子失败的日志说明：这些连接
// 没有 client_session，只有投递用的 tag。抛出与"池没接单"都必须留一条生产可见的日志，
// 否则消息在无声中消失，线上没有任何线索可查。
static void resident_hook_failed(const char *what, const std::exception_ptr &eptr, bool rejected)
{
    get_server_app().add_error_lists(hook_fail_log(what, eptr, rejected, nullptr));
}

// 协程钩子的收口，和 co_sync_hook_void 对称：抛出留在协程里接住并记录失败原因。
// 放出去会一路撞到 co_spawn(..., asio::detached) 的默认 handler —— 它接到异常什么都不做，
// 既不重抛也不留日志，这条消息就此无声消失，线上没有任何线索可查；
// 而这三条循环是常驻的，一次业务抛出不能带走服务。
[[maybe_unused]] static asio::awaitable<void>
co_resident_hook_void(const char *what, asio::awaitable<void> hook)
{
    try
    {
        co_await std::move(hook);
    }
    catch (...)
    {
        resident_hook_failed(what, std::current_exception(), false);
    }
    co_return;
}

// 同步业务钩子交给业务线程池（clientrunpool）跑的两种收口：钩子在池线程执行，续体回到本连接
// 的协程，所以协议报文的先后次序照旧；抛出与"池没接单"都算业务没给出结论——bool 钩子按否决
// 处理（fail-closed），void 钩子只记日志，两种都不踢连接：钩子异常不该比业务返回 false
// 造成更大的破坏。
asio::awaitable<bool> httpserver::co_sync_hook_bool(const char *what, std::function<bool()> fn, const std::shared_ptr<client_session> &peer_session)
{
    auto out = co_await co_pool_run_bool(std::move(fn), asio::use_awaitable);
    if (!out.eptr && !out.rejected)
        co_return out.value;

    add_error_lists(hook_fail_log(what, out.eptr, out.rejected, peer_session));
    co_return false;
}

// 协程版 bool 钩子的同款收口：抛出照样按否决处理，和上面那句对称。
// 不接住的话异常会一路撞到本连接的会话协程（client_mqtt_loop 外层的 catch），整条连接被拆掉
// —— 比业务老实回 false 的破坏大得多，而同步版走的是线程池收口，两支本来该同果。
[[maybe_unused]] static asio::awaitable<bool>
co_async_hook_bool(const char *what, asio::awaitable<bool> hook, const std::shared_ptr<client_session> &peer_session)
{
    bool value = false;
    try
    {
        value = co_await std::move(hook);
    }
    catch (...)
    {
        get_server_app().add_error_lists(hook_fail_log(what, std::current_exception(), false, peer_session));
        value = false;
    }
    co_return value;
}

asio::awaitable<void> httpserver::co_sync_hook_void(const char *what, std::function<void()> fn, const std::shared_ptr<client_session> &peer_session)
{
    auto out = co_await co_pool_run_void(std::move(fn), asio::use_awaitable);
    if (!out.eptr && !out.rejected)
        co_return;

    add_error_lists(hook_fail_log(what, out.eptr, out.rejected, peer_session));
}

// socket 的 on_close 有三条出口（握手后业务立刻置 isclose、读错、报文循环里看到 isclose），
// 收敛成这一个提交点。await 到钩子跑完才返回：投完就走的写法要让任务捕
// shared_ptr<socket_api>，而它持有 session_sock，会话对象会被任务续命到协程退出之后。
asio::awaitable<void> httpserver::co_socket_on_close(const std::shared_ptr<socket_api> &sock_temp,
                                                     const std::shared_ptr<client_session> &peer_session)
{
    if (sock_temp->isco)
    {
        co_await sock_temp->async_on_close();
        co_return;
    }
    co_await co_sync_hook_void("socket on_close",
                               std::function<void()>([h = sock_temp]
                                                     { h->on_close(); }),
                               peer_session);
}

static void socket_pump_inbound(const std::shared_ptr<socket_api> &sock_temp);

// 业务线程池上的一次派发出站：取队头一片，交给同步钩子，然后把单飞门开回来。
// 开门之后如果队列还有存货，就自己再投一条接着跑 —— 这样一次投递能把积压一路排干，
// 不必等读环下一次进队才想起来唤人。
static void socket_run_inbound_one(const std::shared_ptr<socket_api> &sock_temp)
{
    socket_data_list_t msg;
    if (!sock_temp->isclose && sock_temp->pop_front(msg) && !sock_temp->isclose)
    {
        // 这一片已经从队头取走了，钩子抛异常就把它吞在手里：接住它、记一条日志，
        // 让下面那把单飞门照常开回来。不接的话异常由池在外面 catch，门永远不开，
        // 这条连接的入站从此不再派发（读环还会照常攒到水位，最后歇满阈值关连接）。
        try
        {
            sock_temp->on_message(std::move(msg));
        }
        catch (...)
        {
            get_server_app().add_error_lists(
                hook_fail_log("socket on_message", std::current_exception(), false, sock_temp->session_sock));
        }
    }
    sock_temp->inbound_running.clear(std::memory_order_release);
    if (!sock_temp->isclose && sock_temp->queue_items() > 0)
    {
        socket_pump_inbound(sock_temp);
    }
}

// 队列里有一片、并且这条连接当前没有任务在跑，就投一条；否则直接返回（已经有人在跑了）。
// 那把门是"每连接单飞"：一次 read 拿到的是字节流的一片，没有帧边界，
// 两片同时落在业务手里就会把这条流咬乱，所以同一时刻只允许一个任务处理这一连接的入站。
static void socket_pump_inbound(const std::shared_ptr<socket_api> &sock_temp)
{
    if (sock_temp->isclose)
    {
        return;
    }
    if (sock_temp->inbound_running.test_and_set(std::memory_order_acq_rel))
    {
        return;
    }
    if (!post_conn_step("socket.onmessage", [sock = sock_temp]
                        { socket_run_inbound_one(sock); }))
    {
        // 池没接单，这条任务不会被执行，也不会有人去开门；门不开回来，这条连接的入站从此不再派发。
        sock_temp->inbound_running.clear(std::memory_order_release);
    }
}

// 读环侧唯一的入站投递：入队 → 满了就停读歇拍等队列退下去 → 抢到门就投一条任务 → 立刻返回。
// 返回 false 表示这条连接不能再收了：要么歇满 CONST_SOCKET_QUEUE_STALL_GIVEUP_MS 还是进不了队
// （一片没丢，改成关这条连接退出，已经写过一条日志），要么会话读错 / 业务已经置 isclose。
asio::awaitable<bool> httpserver::co_socket_inbound_push(const std::shared_ptr<socket_api> &sock_temp,
                                                         const std::shared_ptr<client_session> &peer_session,
                                                         socket_data_list_t &&item)
{
    // 到达时刻就在入队这一刻：钩子在业务线程池上可能排在后面很久才跑，
    // 业务拿这个时间值能算出自己这一片等了多久。
    item.arrived_ms = static_cast<unsigned long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());

    // 直接绑到这条连接的 strand，不依赖协程当前 executor——
    // 如果以后有人换个 executor 调进来，timer 也不会跑错线程。
    asio::steady_timer timer(peer_session->strand_);
    std::string log_item;

    unsigned int tick_ms = CONST_SOCKET_QUEUE_STALL_MS;
    // 停多久拿时钟量，不按拍累加：每拍只是"最多睡这么久"的上界，真睡了多久还含调度开销，
    // 而且决策点那一拍根本还没睡——按累加算，日志里的时长会比实际多报一整拍。
    const auto stall_begin = std::chrono::steady_clock::now();

    // push 在水位上返回 false 时不移动 item，所以每一轮重试拿的都是同一片，一片不丢。
    while (!sock_temp->push(std::move(item)))
    {
        unsigned long long stalled = static_cast<unsigned long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - stall_begin)
                .count());
        if (stalled >= CONST_SOCKET_QUEUE_STALL_GIVEUP_MS ||
            peer_session->iserror || sock_temp->isclose)
        {
            if (stalled >= CONST_SOCKET_QUEUE_STALL_GIVEUP_MS && !sock_temp->isclose)
            {
                sock_temp->isclose    = true;
                peer_session->isclose = true;

                log_item.clear();
                log_item.append(peer_session->client_ip);
                log_item.push_back(0x20);
                log_item.append(std::to_string(peer_session->client_port));
                log_item.append(" socket inbound queue still full after stalling ");
                log_item.append(std::to_string(stalled));
                log_item.append(" ms, closing this connection");
                log_item.push_back('\n');
                add_error_lists(log_item);
            }
            co_return false;
        }

        timer.expires_after(std::chrono::milliseconds(tick_ms));
        co_await timer.async_wait(asio::use_awaitable);

        // 下一拍的间隔：200/400/800/1000 各一轮，之后固定 2 秒循环检查队列有没有退下去。
        if (tick_ms < CONST_SOCKET_QUEUE_STALL_TOP_MS)
        {
            tick_ms *= 2;
            if (tick_ms > CONST_SOCKET_QUEUE_STALL_TOP_MS)
            {
                tick_ms = CONST_SOCKET_QUEUE_STALL_TOP_MS;
            }
        }
        else if (tick_ms == CONST_SOCKET_QUEUE_STALL_TOP_MS)
        {
            tick_ms = CONST_SOCKET_QUEUE_STALL_LOOP_MS;
        }
    }

    socket_pump_inbound(sock_temp);
    co_return true;
}

// 原生 socket 发送环的启动次数（全局累计）。一条连接只在还没有环时启动一次消费者协程，
// 所以它应当和"tcp ring close"的行数一致：多出来就是同一条连接上有了两个写者。
static std::atomic<unsigned long long> tcp_ring_spawn_num = 0;

// 连接关闭时把这条连接的出站账落一行：refuse= 发送环拒过的片数（就是
// send_ring_overflow_count，环满和积压过闸都算它，原生 socket 这条支路唯一会动的一个），
// spawn= 此刻的全局启动累计。没建过环的连接（握手之前就错掉的）不落这一行。
static void tcp_ring_close_log(const std::shared_ptr<client_session> &peer_session)
{
    if (!peer_session->send_ring_queue)
    {
        return;
    }
    std::string ring_log;
    ring_log.append("tcp ring close ");
    ring_log.append(peer_session->client_ip);
    ring_log.push_back(0x20);
    ring_log.append(std::to_string(peer_session->client_port));
    ring_log.append(" refuse=");
    ring_log.append(std::to_string(peer_session->send_ring_overflow_count.load(std::memory_order_relaxed)));
    ring_log.append(" spawn=");
    ring_log.append(std::to_string(tcp_ring_spawn_num.load(std::memory_order_relaxed)));
    ring_log.push_back('\n');
    get_server_app().add_error_lists(ring_log);
}

asio::awaitable<unsigned int> httpserver::client_tcp_loop(unsigned int readnum, std::shared_ptr<client_session> peer_session)
{
    std::string log_item;
    unsigned long long socket_seq_id = 0;

    if (readnum < 4)
    {
        peer_session->isclose = true;
        co_return 0;
    }

    if (!(peer_session->_cache_data[0] == 't' && peer_session->_cache_data[1] == 'c' && peer_session->_cache_data[2] == 'p' && peer_session->_cache_data[3] == 0x20))
    {
        peer_session->isclose = true;
        co_return 0;
    }

    HTTP_SOCKET_REG &hsock = get_http_socket_reg();

    // 累积请求行：tcp name[/myid[/groupid]][?query]\n
    // 路径与握手都可能跨多个 TCP 包，统一在 req_buf 里累积。
    std::string req_buf;
    req_buf.append((char *)peer_session->_cache_data, readnum);
    if (req_buf.size() > CONST_TCP_HANDSHAKE_MAX)
    {
        peer_session->isclose = true;
        co_return 0;
    }

    // 阶段一：扫描路径终止符（\n ? 或空格），可能需要读更多包
    std::size_t path_end = std::string::npos;
    while (path_end == std::string::npos)
    {
        for (std::size_t i = 4; i < req_buf.size(); i++)
        {
            char c = req_buf[i];
            if (c == 0x0A || c == '?' || c == 0x20)
            {
                path_end = i;
                break;
            }
        }
        if (path_end == std::string::npos)
        {
            unsigned int rn = 0;
            std::string more;
            peer_session->time_limit.store(timeid());
            bool is_error = co_await peer_session->read_socket(rn, more);
            if (is_error)
            {
                peer_session->isclose = true;
                co_return 0;
            }
            req_buf.append(more);
            if (req_buf.size() > CONST_TCP_HANDSHAKE_MAX)
            {
                peer_session->isclose = true;
                co_return 0;
            }
        }
    }

    // 解析路径段 [4, path_end)：name 或 name/myid 或 name/myid/groupid
    std::string name;
    unsigned int myid = 0, groupid = 0;
    {
        unsigned char seg = 0;// 0=name, 1=myid, 2=groupid
        std::string seg_buf;
        for (std::size_t i = 4; i < path_end; i++)
        {
            char c = req_buf[i];
            if (c == '/')
            {
                // 名字本身可以写成 "/name"（和 HTTP 路径同一个习惯）：段首的空名字不算
                // 分隔符，不然 "/name" 会被切成"空名字 + myid=name"，谁都对不上。
                if (seg == 0 && seg_buf.empty())
                {
                    continue;
                }
                if (seg == 0)
                {
                    name = seg_buf;
                }
                else if (seg == 1)
                {
                    myid = 0;
                    for (char d : seg_buf)
                        if (d >= '0' && d <= '9')
                            myid = myid * 10 + (d - '0');
                }
                seg_buf.clear();
                seg++;
                continue;
            }
            seg_buf.push_back(c);
        }
        if (seg == 0)
            name = seg_buf;
        else if (seg == 1)
        {
            myid = 0;
            for (char d : seg_buf)
                if (d >= '0' && d <= '9')
                    myid = myid * 10 + (d - '0');
        }
        else if (seg == 2)
        {
            groupid = 0;
            for (char d : seg_buf)
                if (d >= '0' && d <= '9')
                    groupid = groupid * 10 + (d - '0');
        }
    }

    if (name.size() < 2 || name.size() > 36)
    {
        peer_session->isclose = true;
        co_return 0;
    }

    // 注册表里的键在启动时统一补过前导 '/'（见 _inithttpsocketmethodregto 之后那段），
    // 握手侧不管写成 name 还是 /name，切出来的都是裸名字，这里补上 '/' 就是唯一的查找键。
    std::string sock_name;
    sock_name.push_back('/');
    sock_name += name;

    auto iter_s = hsock.find(sock_name);
    if (iter_s != hsock.end())
    {
        peer_session->httpv = 8;

        // 发送环 + 唯一写者协程：从这一刻起这条连接的出站数据都从环里串行出去。
        // 已经有环就不重复启动 —— 同一条连接上派两个写者，两帧的字节会交错。
        if (!peer_session->send_ring_queue)
        {
            auto &ring_pool                = get_send_ring_pool();
            peer_session->send_ring_queue = ring_pool.get_cache_ptr();
            tcp_ring_spawn_num.fetch_add(1, std::memory_order_relaxed);
            asio::co_spawn(peer_session->strand_,
                           ring_client_send_loop(peer_session),
                           asio::detached);
        }

        std::shared_ptr<socket_api> sock_temp = iter_s->second(myid, groupid, peer_session);

        sock_temp->url = name;
        {
            std::lock_guard<std::mutex> lk(socket_task_mutex);
            sockettasks.push_back(sock_temp);
        }

        if (sock_temp->isco)
        {
            co_await sock_temp->async_on_open();
        }
        else
        {
            // 同步 on_open 下业务线程池。await 到跑完：业务在这一步置 isclose 来否决本连接，
            // 而循环要到握手之后才读它，投完就走等于把"可否决"变成竞态。
            co_await co_sync_hook_void("socket on_open",
                                       std::function<void()>([h = sock_temp]
                                                             { h->on_open(); }),
                                       peer_session);
        }

        // 阶段二：握手 [?query]\n\n 或空格分隔，剩余是 body
        // 从 path_end 继续，req_buf 可能已含部分 body
        bool handshake_done     = false;
        std::size_t body_offset = 0;
        while (!handshake_done)
        {
            if (path_end < req_buf.size())
            {
                char sep = req_buf[path_end];
                if (sep == '?')
                {
                    // 有 query：解析到第一个 '\n'，再等第二个 '\n' 组成 \n\n
                    std::size_t nl = req_buf.find('\n', path_end);
                    if (nl != std::string::npos)
                    {
                        // 解析 query 字符串（? 之后、\n 之前）
                        std::string key, val;
                        bool in_val = false;
                        for (std::size_t i = path_end + 1; i < nl; i++)
                        {
                            char c = req_buf[i];
                            if (c == '=')
                            {
                                in_val = true;
                            }
                            else if (c == '&')
                            {
                                if (!key.empty())
                                {
                                    sock_temp->header.push_back({key, val});
                                }
                                key.clear();
                                val.clear();
                                in_val = false;
                            }
                            else if (in_val)
                            {
                                val.push_back(c);
                            }
                            else
                            {
                                key.push_back(c);
                            }
                        }
                        if (!key.empty())
                        {
                            sock_temp->header.push_back({key, val});
                        }

                        // 检查 \n\n
                        if (nl + 1 < req_buf.size() && req_buf[nl + 1] == '\n')
                        {
                            body_offset    = nl + 2;
                            handshake_done = true;
                        }
                    }
                }
                else if (sep == '\n')
                {
                    // 无 query：\n\n 分隔
                    if (path_end + 1 < req_buf.size() && req_buf[path_end + 1] == '\n')
                    {
                        body_offset    = path_end + 2;
                        handshake_done = true;
                    }
                }
                else if (sep == ' ')
                {
                    // 无 query：空格分隔
                    body_offset    = path_end + 1;
                    handshake_done = true;
                }
                else
                {
                    // 非法握手：on_open 可能已经投过东西，但握手没成，不必等环排空，
                    // stop() 会把挂在环上的消费者唤醒让它退出。
                    peer_session->isclose = true;
                    tcp_ring_close_log(peer_session);
                    peer_session->stop();
                    co_return 0;
                }
            }

            if (!handshake_done)
            {
                unsigned int rn = 0;
                std::string more;
                peer_session->time_limit.store(timeid());
                bool is_error = co_await peer_session->read_socket(rn, more);
                if (is_error)
                {
                    peer_session->isclose = true;
                    tcp_ring_close_log(peer_session);
                    peer_session->stop();
                    co_return 0;
                }
                req_buf.append(more);
                if (req_buf.size() > CONST_TCP_HANDSHAKE_MAX)
                {
                    peer_session->isclose = true;
                    tcp_ring_close_log(peer_session);
                    peer_session->stop();
                    co_return 0;
                }
            }
        }

        // 握手完成，把剩余 body 直接交给业务
        if (body_offset < req_buf.size())
        {
            if (sock_temp->issyncmsg)
            {
                socket_data_list_t rest;
                rest.seqid = socket_seq_id++;
                rest.value = req_buf.substr(body_offset);
                if (!co_await co_socket_inbound_push(sock_temp, peer_session, std::move(rest)))
                {
                    peer_session->isclose = true;
                    co_await co_socket_on_close(sock_temp, peer_session);
                    tcp_ring_close_log(peer_session);
                    co_await ws_drain_ring_then_stop(peer_session);
                    co_return 0;
                }
            }
            else
            {
                co_await sock_temp->async_on_message(req_buf.substr(body_offset));
            }
        }

        if (sock_temp->isclose)
        {
            peer_session->isclose = true;
            co_await co_socket_on_close(sock_temp, peer_session);
            tcp_ring_close_log(peer_session);
            co_await ws_drain_ring_then_stop(peer_session);
            co_return 0;
        }

        for (;;)
        {
            peer_session->time_limit.store(timeid());
            log_item        = {};
            unsigned int rn = 0;
            bool is_error   = co_await peer_session->read_socket(rn, log_item);

            if (is_error)
            {
                log_item.push_back(0x20);
                log_item.append(peer_session->client_ip);
                log_item.push_back(0x20);
                log_item.append(std::to_string(peer_session->client_port));

                log_item.push_back('\n');
                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back(log_item);
                lock.unlock();

                sock_temp->isclose = true;
                co_await co_socket_on_close(sock_temp, peer_session);

                tcp_ring_close_log(peer_session);
                co_await ws_drain_ring_then_stop(peer_session);
                co_return 3;
            }
            //Error handling here
            if (sock_temp->isclose)
            {
                co_await co_socket_on_close(sock_temp, peer_session);
                break;
            }

            if (sock_temp->issyncmsg)
            {
                // 投完就走：这一片进接收队列后读环立刻回去收下一片，钩子在业务线程池上跑。
                // 返回 false 意味着队列歇满 5 分钟还满（或会话已读错），这一片没丢，
                // 改走关闭路径 —— 循环里下一个 isclose 检查在"再读一片"之后，等不到。
                socket_data_list_t piece;
                piece.seqid = socket_seq_id++;
                piece.value = std::move(log_item);
                if (!co_await co_socket_inbound_push(sock_temp, peer_session, std::move(piece)))
                {
                    peer_session->isclose = true;
                    co_await co_socket_on_close(sock_temp, peer_session);
                    break;
                }
            }
            else
            {
                co_await sock_temp->async_on_message(log_item);
            }
        }

        // 两条 break 都落到这里：业务置了 isclose，或者入站歇满阈值不再收。
        // 先关掉入环（isclose 之后 post_write 一律拒），再等环排空、最后 stop()，
        // 否则在途数据会跟着 socket 一起被丢掉，消费者协程也醒不过来。
        peer_session->isclose = true;
        tcp_ring_close_log(peer_session);
        co_await ws_drain_ring_then_stop(peer_session);
    }
    else
    {
        peer_session->isclose = true;
        co_return 0;
    }

    co_return 0;
}

// ====== MQTT 5 Will 延迟发布（will_delay_interval，§3.2.2.26.3 / §4.3.3）======
// 客户端在 CONNECT 属性里声明的延迟秒数；不声明（0）就在断连时立刻发遗嘱。
// 下面这两个计数是这条支路的在途量与丢弃量。
static std::atomic<unsigned long long> mqtt_will_delay_pending = 0;
static std::atomic<unsigned long long> mqtt_will_delay_dropped = 0;

// 认领一个在途名额：判定和占位必须在同一次 CAS 里完成，先 load 再 fetch_add 是
// check-then-act，两个同时断开的连接可以各自看着界内、然后一起加上去。
// 返回 false = 名额已满，调用方丢弃这条遗嘱并计数（丢最新 + 计数，不断连，与 ws 入站水位同口径）。
static bool mqtt_will_delay_acquire()
{
    unsigned long long cur = mqtt_will_delay_pending.load(std::memory_order_acquire);
    for (;;)
    {
        if (cur >= CONST_MQTT_WILL_DELAY_MAX_PENDING)
        {
            return false;
        }
        if (mqtt_will_delay_pending.compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            return true;
        }
    }
}

// 等满 delay_sec 再发这条遗嘱。它只带 client_id 和遗嘱的副本，不带会话：
// 挂 shared_ptr 等于把整条会话（读缓冲 + inflight 表）按住最长一小时，那正是这里要封顶的东西。
static asio::awaitable<void> mqtt_publish_delayed_will(std::string client_id,
                                                       mqtt_will_message will,
                                                       unsigned long long delay_sec)
{
    // 三条退出路径（定时器出错、被接管跳过、正常发布）都要还名额，所以用析构守卫
    struct slot_guard
    {
        ~slot_guard()
        {
            mqtt_will_delay_pending.fetch_sub(1, std::memory_order_acq_rel);
        }
    } slot;

    asio::steady_timer timer(co_await asio::this_coro::executor);
    timer.expires_after(std::chrono::seconds(delay_sec));
    try
    {
        co_await timer.async_wait();
    }
    catch (...)
    {
        // co_spawn(..., asio::detached) 的默认 handler 会把异常抛回 io_context 所在线程，
        // 那等于把整个服务打停，所以这里必须接住
        co_return;
    }

    // 取消条件：到期时这个 client_id 已被别的会话占着 ⇒ 客户端在延迟窗口内重连过，遗嘱作废
    // （MQTT 5 §4.3.3）。调度之后本会话就 cleanup() 把自己从索引摘掉了，所以"没被接管"的正常
    // 到期在这里读到的是空指针 —— 不能反过来写成"find_client 等于本会话才发"，那样每条都发不出去。
    // 已知边界：窗口内"重连、又断开"会把索引腾空，于是这条旧遗嘱仍会发出去。要修它得给
    // client_id 加一个"已被接管过"的世代号，本框架没有可恢复会话状态，暂不处理。
    if (mqtt_broker::instance().find_client(client_id))
    {
        co_return;
    }

    mqtt_publish_info pub;
    pub.topic.assign(will.topic);
    pub.payload = std::make_shared<std::string>(will.payload);
    pub.qos     = will.qos;
    pub.retain  = will.retain;
    // received_at 取"真正发出去的那一刻"：沿用断开时的读数会把整段延迟算进消息在服务端的停留时间，
    // 转发时 Message Expiry 的剩余寿命就被多扣了一截（§3.3.2.3.3）
    pub.received_at = mqtt_detail::now_monotonic_sec();
    // exclude = nullptr：这条连接早没了，不需要"不回投给自己"的过滤
    mqtt_api::publish_to_broker(pub, nullptr);
    co_return;
}

asio::awaitable<unsigned int> httpserver::client_mqtt_loop(unsigned int readnum, std::shared_ptr<client_session> peer_session)
{
    peer_session->httpv = 9;

    std::shared_ptr<http::mqtt_session> sess;
    std::shared_ptr<http::mqtt_api> handler;
    bool clean_disconnect = false;// 收到 Clean DISCONNECT 帧 → 不发布 Will
    bool established      = false;// CONNECT 握手成功并建立会话后才允许发布 Will

    // 内层协程 + 外层 try/catch：所有退出路径统一 cleanup + on_disconnect
    auto session_body = [&]() -> asio::awaitable<void>
    {
        using namespace http;

        // readnum = 嗅探阶段预读量，作为会话初始读缓冲。
        sess = std::make_shared<mqtt_session>(peer_session, peer_session->_cache_data, readnum);
        sess->init();
        sess->touch_activity();

        // 发送环：从对象池分配 + 启动专用消费者协程。
        // CONNACK 起所有出站报文都走 mqtt_session::write → post_write → 环。
        if (!peer_session->send_ring_queue)
        {
            auto &ring_pool                = get_send_ring_pool();
            peer_session->send_ring_queue = ring_pool.get_cache_ptr();
            asio::co_spawn(peer_session->strand_,
                           ring_client_send_loop(peer_session),
                           asio::detached);
        }

        // 会话注册清单：全局分发协程（mqtt_send_loop）据此回灌挂起帧；
        // 不主动注销，weak expired 由巡检剪除
        {
            std::lock_guard<std::mutex> list_lk(mqtt_sessions_mutex);
            mqtt_sessions.emplace_back(sess);
        }

        // 断开辅助：发 DISCONNECT + 标记关闭
        auto drop_with_reason = [&](mqtt_reason rc)
        {
            sess->write(make_disconnect(rc));
            peer_session->isclose = true;
        };

        // --- CONNECT 握手 ---
        auto first = co_await sess->read_packet();
        if (!first)
        {
            co_return;
        }
        if (first->type != mqtt_packet_type::CONNECT)
        {
            // 首帧必须是 CONNECT
            drop_with_reason(mqtt_reason::protocol_error);
            co_return;
        }

        mqtt_client_info info;
        mqtt_reason reject = mqtt_reason::success;
        if (!parse_connect(first->body_data(), first->body_size(), info, reject))
        {
            mqtt_connack_props props;
            props.reason_string = "CONNECT rejected";
            sess->write(make_connack(false, reject, props, false));
            peer_session->isclose = true;
            co_return;
        }

        if (!parse_client_id(info.client_id, info))
        {
            mqtt_connack_props props;
            props.reason_string = "client id format invalid";
            sess->write(make_connack(false, mqtt_reason::client_identifier_not_valid, props, true));
            peer_session->isclose = true;
            co_return;
        }

        MQTT_REG &mqtt_reg = get_mqtt_reg();
        auto iter          = mqtt_reg.find(info.reg_key);
        if (iter == mqtt_reg.end())
        {
            mqtt_connack_props props;
            props.reason_string = "reg_key not registered";
            sess->write(make_connack(false, mqtt_reason::not_authorized, props, true));
            peer_session->isclose = true;
            co_return;
        }

        auto new_handler = iter->second(info, sess);
        if (!new_handler)
        {
            mqtt_connack_props props;
            sess->write(make_connack(false, mqtt_reason::server_unavailable, props, true));
            peer_session->isclose = true;
            co_return;
        }

        // 业务认证：协程版走 async_on_auth，同步版交给业务线程池，两条都不占协程线程
        bool authed = new_handler->is_coroutine() ? co_await new_handler->async_on_auth() : co_await co_sync_hook_bool("mqtt on_auth", std::function<bool()>([h = new_handler]
                                                                                                                                                             { return h->on_auth(); }),
                                                                                                                       peer_session);
        if (!authed)
        {
            mqtt_connack_props props;
            props.reason_string = "auth rejected";
            sess->write(make_connack(false, mqtt_reason::not_authorized, props, true));
            peer_session->isclose = true;
            co_return;
        }

        // 同 ClientID 踢旧连接
        auto old_session = mqtt_broker::instance().register_client(info.client_id, sess);
        if (old_session && old_session != sess)
        {
            // 先标记再关：旧 loop 的统一清理段据此跳过 Will 发布。客户端本人还活着（只是换了条
            // TCP），发旧遗嘱会向订阅者谎报掉线；写在 DISCONNECT 之前，让"标记没赶上"的窗口
            // 只剩旧 loop 已经进到 Will 那一行的极端情况。
            old_session->mark_taken_over();
            old_session->write(make_disconnect(mqtt_reason::session_taken_over));
            old_session->cleanup();
            old_session->transport()->isclose = true;
        }

        sess->set_client_info(info);

        // --- CONNACK ---
        // CONNACK 三个入站方向属性宣告的是"服务端自己的策略"，与客户端 CONNECT 宣告值无关：
        //   receive_maximum      = 服务端能并发接收的 QoS>0 数
        //   maximum_packet_size  = 服务端入站单帧上限
        //   topic_alias_maximum  = 服务端接受的入站别名上限
        // （客户端宣告值只用于约束服务端出站方向，见 mqtt_session::deliver）
        mqtt_connack_props cprops;
        cprops.receive_maximum     = MQTT_DEFAULT_RECEIVE_MAXIMUM;
        cprops.maximum_qos         = MQTT_DEFAULT_MAXIMUM_QOS;
        cprops.maximum_packet_size = static_cast<uint32_t>(MQTT_MAX_PACKET_SIZE);
        cprops.topic_alias_maximum = MQTT_DEFAULT_TOPIC_ALIAS_MAX;
        // 入站拆帧上限 = 服务端策略，不再跟随客户端宣告值
        sess->set_max_inbound_packet(MQTT_MAX_PACKET_SIZE);
        sess->set_server_topic_alias_max(MQTT_DEFAULT_TOPIC_ALIAS_MAX);
        sess->write(make_connack(false, mqtt_reason::success, cprops, true));

        handler = new_handler;
        // CONNACK 已经发出，会话算建立：从这一刻起非正常断连才发布 Will，
        // 建会话之前失败（工厂、auth、踢旧）那条路径上对端还没登记过遗嘱，不该发。
        established = true;
        if (handler->is_coroutine())
        {
            co_await handler->async_on_connect();
        }
        else
        {
            co_await co_sync_hook_void(
                "mqtt on_connect",
                std::function<void()>([h = handler]
                                      { h->on_connect(); }),
                peer_session);
        }
        // 定时 tick 登记（websocket_loop 的 mqtttasks 段扫描）；
        // 须在 on_connect 之后：业务在 on_connect 里置 loop_num，先登记会以 0 被摘除
        {
            std::lock_guard<std::mutex> lk(mqtt_task_mutex);
            mqtttasks.emplace_back(handler);
        }

        // --- 报文循环 ---
        for (;;)
        {
            if (peer_session->isclose || sess->is_closed())
            {
                co_return;
            }

            auto pkt = co_await sess->read_packet();
            if (!pkt)
            {
                // 读异常
                co_return;
            }
            sess->touch_activity();// 刷新活跃时间

            switch (pkt->type)
            {
            case mqtt_packet_type::PINGREQ:
                sess->write(make_pingresp());
                break;

            case mqtt_packet_type::DISCONNECT:
                clean_disconnect = true;// 干净断连：按 MQTT5 §3.1.2.5 不发布 Will
                co_return;

            case mqtt_packet_type::SUBSCRIBE:
                co_await handle_mqtt_subscribe(sess, handler, *pkt, drop_with_reason);
                break;

            case mqtt_packet_type::UNSUBSCRIBE:
            {
                uint16_t packet_id = 0;
                std::vector<mqtt_unsubscribe_entry> entries;
                if (!parse_unsubscribe(pkt->body_data(), pkt->body_size(), packet_id, entries))
                {
                    drop_with_reason(mqtt_reason::malformed_packet);
                    co_return;
                }
                std::vector<mqtt_reason> codes;
                codes.reserve(entries.size());
                for (auto &e : entries)
                {
                    // 语义非法的 filter（空串 / 通配符位置错误 / $share 形态错）：
                    // 逐条回 0x8F，不落库、也不触发业务退订回调（MQTT 5 §3.11.3）
                    if (!e.valid)
                    {
                        codes.push_back(mqtt_reason::topic_filter_invalid);
                        continue;
                    }
                    mqtt_broker::instance().unsubscribe(e.topic, sess);
                    // 退订通知：协程版业务走 async_on_unsubscribe，同步版交给业务线程池
                    if (handler->is_coroutine())
                        co_await handler->async_on_unsubscribe(e.topic);
                    else
                        co_await co_sync_hook_void(
                            "mqtt on_unsubscribe",
                            std::function<void()>([h = handler, t = e.topic]
                                                  { h->on_unsubscribe(t); }),
                            peer_session);
                    codes.push_back(mqtt_reason::success);
                }
                sess->write(make_unsuback(packet_id, codes));
            }
            break;

            case mqtt_packet_type::PUBLISH:
                co_await handle_mqtt_publish(sess, handler, *pkt, drop_with_reason);
                break;

            case mqtt_packet_type::PUBACK:
            case mqtt_packet_type::PUBREC:
            case mqtt_packet_type::PUBCOMP:
            {
                uint16_t pid   = 0;
                mqtt_reason rc = mqtt_reason::success;
                bool has_pid   = false;
                if (parse_ack(pkt->type, pkt->body_data(), pkt->body_size(), pid, rc, has_pid) && has_pid)
                {
                    sess->ack_outgoing(pkt->type, pid, rc);
                }
                else
                {
                    drop_with_reason(mqtt_reason::malformed_packet);
                    co_return;
                }
            }
            break;

            case mqtt_packet_type::PUBREL:
            {
                uint16_t pid   = 0;
                mqtt_reason rc = mqtt_reason::success;
                bool has_pid   = false;
                if (!parse_ack(pkt->type, pkt->body_data(), pkt->body_size(), pid, rc, has_pid) || !has_pid)
                {
                    drop_with_reason(mqtt_reason::malformed_packet);
                    co_return;
                }
                auto pending = sess->take_inbound_qos2(pid);
                bool applied = true;
                if (pending)
                {
                    // QoS 2 最终投递 + retained 落库（返回 false = 落库被配额拒绝）
                    applied = mqtt_api::publish_to_broker(*pending, sess);
                }
                // PUBCOMP 放在投递之后：retained 落库被配额拒绝时回 0x97
                sess->write(make_pubcomp(pid, applied ? mqtt_reason::success : mqtt_reason::quota_exceeded));
            }
            break;

            case mqtt_packet_type::AUTH:
                // 跳过增强认证
                break;

            default:
                // 未支持的 packet type → 协议错误
                drop_with_reason(mqtt_reason::protocol_error);
                co_return;
            }

            // 读循环检查点：本轮若有报文入环且消费者挂起，顺带唤醒清积压。
            // 续灌挂起队列：收到帧 = 对端刚消费/确认过报文，它的发送环多半腾了槽。
            // 环腾槽本身没有通知分发协程的通道，这一拍就是 QoS1/2 的回灌事件源。
            sess->flush_pending();
            if (peer_session->plain_ring_needs_wake())
            {
                peer_session->wake_ring_consumer();
            }
        }
    };

    try
    {
        co_await session_body();
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client_mqtt_loop exception: %s", e.what());
    }
    catch (...)
    {
        DEBUG_LOG("client_mqtt_loop unknown exception");
    }

    // --- 统一清理 ---
    if (sess)
    {
        // 异常/网络断连（非 Clean DISCONNECT、且会话已建立）时发布 Will（MQTT 5 §3.1.2.5）。
        // 被同 ClientID 的新 CONNECT 接管（is_taken_over）也跳过：客户端还活着，只是换了条 TCP。
        const auto &wi = sess->client_info().will;
        if (wi.has && !clean_disconnect && established && !sess->is_taken_over())
        {
            // will_delay_interval>0 就把发布推迟到客户端声明的秒数（超上限按上限，不丢弃），
            // 窗口内该 client_id 被新会话占着则取消；0 则立即发布。
            unsigned long long delay = wi.will_delay_interval;
            if (delay > CONST_MQTT_WILL_DELAY_MAX_SEC)
            {
                delay = CONST_MQTT_WILL_DELAY_MAX_SEC;
            }
            if (delay == 0)
            {
                mqtt_publish_info pub;
                pub.topic.assign(wi.topic);
                pub.payload     = std::make_shared<std::string>(wi.payload);
                pub.qos         = wi.qos;
                pub.retain      = wi.retain;
                pub.received_at = mqtt_detail::now_monotonic_sec();
                mqtt_api::publish_to_broker(pub, sess);
            }
            else if (mqtt_will_delay_acquire())
            {
                // 不挂在这条连接的 strand 上：peer_session 的会话协程已经要退出了，
                // 定时器只需要 io_context 活着，遗嘱是全局广播，与这条 TCP 无关。
                asio::co_spawn(*this->io_context,
                               mqtt_publish_delayed_will(sess->client_id(), wi, delay),
                               asio::detached);
            }
            else
            {
                // 在途定时器已满：丢这一条遗嘱并计数，不断连（与 ws 入站水位同口径）
                unsigned long long dropped =
                    mqtt_will_delay_dropped.fetch_add(1, std::memory_order_acq_rel) + 1;
                if (dropped == 1 || dropped % 256 == 0)
                {
if(log_enable)
{
                    std::string log_item;
                    log_item.append(peer_session->client_ip);
                    log_item.push_back(0x20);
                    log_item.append(std::to_string(peer_session->client_port));
                    log_item.append(" mqtt will delay queue full, dropped ");
                    log_item.append(std::to_string(dropped));
                    log_item.append(" wills");
                    log_item.push_back('\n');
                    std::unique_lock<std::mutex> lock(log_mutex);
                    error_loglist.emplace_back(log_item);
                    lock.unlock();
}
                }
            }
        }
        sess->cleanup();
    }
    if (handler)
    {
        try
        {
            // 断开回调必达：协程版业务走 async_on_disconnect，同步版交给业务线程池
            if (handler->is_coroutine())
                co_await handler->async_on_disconnect();
            else
                co_await co_sync_hook_void(
                    "mqtt on_disconnect",
                    std::function<void()>([h = handler]
                                          { h->on_disconnect(); }),
                    peer_session);
        }
        catch (...)
        {
        }
    }
    peer_session->isclose = true;
    co_await ws_drain_ring_then_stop(peer_session);
    co_return 0;
}

// MQTT 全局分发协程：扫 mqtt_sessions 注册清单，把有挂起帧的会话按 FIFO 回灌
// 发送环（绝不在调用线程 sleep；本协程跑在 io_context 上）。
// 运行协议（httpserver 的 mqtt_sender_need_spawn）：
//   * true ⟺ 协程不在跑；websocket_loop 每秒拍 exchange(false) 认领并 spawn，防双跑。
//   * 每轮之间固定歇 200ms：这条挂起队列不追求"立刻发完"，让出 CPU 由各连接的
//     消费者协程自己把发送环写空，回来再灌下一轮（≤环容量/轮）；
//     与 http2 环消费者同族——那边"攒一批再抽干"，间隔由环的空/满决定；挂起帧的
//     QoS0 读者不 ack、没有任何对端事件可依，所以把同一间隔写成显式 200ms；
//   * 有货却一格都灌不动（各连接环都满）→ 退出置标志，交给下一拍 respawn；
//   * 全空 → 先置标志、再复查清单（Dekker），仍无活才退出——封死与 enqueue_pending
//     之间的丢唤醒窗口。
asio::awaitable<void> httpserver::mqtt_send_loop()
{
    auto execut = co_await asio::this_coro::executor;
    asio::steady_timer timer(execut);
    while (true)
    {
        // 锁序红线：mqtt_sessions_mutex 内绝不取会话 out_mu_（deliver 方向相反）——
        // 持锁只拷快照 + 剪 expired，判定与 flush 全部离锁做
        std::vector<std::weak_ptr<http::mqtt_session>> snapshot;
        {
            std::lock_guard<std::mutex> list_lk(mqtt_sessions_mutex);
            std::erase_if(mqtt_sessions,
                          [](const std::weak_ptr<http::mqtt_session> &w)
                          { return w.expired(); });
            snapshot = mqtt_sessions;
        }
        bool any_pending = false;
        size_t moved     = 0;
        for (auto &w : snapshot)
        {
            auto sess = w.lock();
            if (!sess || !sess->has_pending())
                continue;
            any_pending = true;
            moved += sess->flush_pending();
        }
        if (!any_pending)
        {
            mqtt_sender_need_spawn.store(true);// 置标志后复查（Dekker 防丢）
            std::vector<std::weak_ptr<http::mqtt_session>> recheck;
            {
                std::lock_guard<std::mutex> list_lk(mqtt_sessions_mutex);
                recheck = mqtt_sessions;
            }
            bool still_empty = true;
            for (auto &w : recheck)
            {
                auto sess = w.lock();
                if (sess && sess->has_pending())
                {
                    still_empty = false;
                    break;
                }
            }
            if (still_empty)
                co_return;
            // 复查期间又有货：收回标志续跑。用 CAS 而非裸 store——若 ① 置 true 后
            // websocket_loop 那拍已经 exchange 走并 spawn 了新协程，这里 CAS 失败，
            // 本协程直接退出，避免两个 mqtt_send_loop 同时跑
            bool expect = true;
            if (!mqtt_sender_need_spawn.compare_exchange_strong(expect, false))
                co_return;
            continue;
        }
        if (moved == 0)
        {
            // 有货却一格都灌不动（各连接发送环都满）：不在协程内等槽，
            // 退出置标志交给下一拍 respawn
            mqtt_sender_need_spawn.store(true);
            co_return;
        }
        // 灌进过货也要歇一拍：这条队列不追求"立刻发完"，200ms 把 CPU 整段让出去
        // （各连接的消费者协程在此期间自己把环写空），回来再扫下一轮
        timer.expires_after(std::chrono::milliseconds(200));
        co_await timer.async_wait(asio::use_awaitable);
    }
}

// SUBSCRIBE: 订阅 + SUBACK + Retained 投递
asio::awaitable<void> httpserver::handle_mqtt_subscribe(std::shared_ptr<http::mqtt_session> sess,
                                                        std::shared_ptr<http::mqtt_api> handler,
                                                        const http::mqtt_session::packet &pkt,
                                                        std::function<void(http::mqtt_reason)> drop)
{
    using namespace http;

    uint16_t packet_id = 0;
    std::vector<mqtt_subscribe_entry> entries;
    if (!parse_subscribe(pkt.body_data(), pkt.body_size(), packet_id, entries))
    {
        drop(mqtt_reason::malformed_packet);
        co_return;
    }

    auto info = sess->client_info();
    std::vector<mqtt_reason> codes;
    codes.reserve(entries.size());

    for (auto &e : entries)
    {
        // 订阅选项非法（QoS=3 / Retain Handling=3 / 保留位非 0）：该 filter 回 0x8F，
        // 不得降级授予（原实现 min(qos,2) 会把 QoS=3 静默变成 QoS=2）。
        if (!e.valid)
        {
            codes.push_back(mqtt_reason::topic_filter_invalid);
            continue;
        }

        uint8_t granted_qos = std::min<uint8_t>(e.options.qos, MQTT_DEFAULT_MAXIMUM_QOS);

        bool allowed = handler->is_coroutine() ? co_await co_async_hook_bool("mqtt async_on_can_subscribe", handler->async_on_can_subscribe(e.topic, granted_qos), sess->transport()) : co_await co_sync_hook_bool("mqtt on_can_subscribe", std::function<bool()>([h = handler, t = e.topic, q = granted_qos]
                                                                                                                                                                                                                                                                  { return h->on_can_subscribe(t, q); }),
                                                                                                                                                                                                                   sess->transport());
        if (!allowed)
        {
            codes.push_back(mqtt_reason::not_authorized);
            continue;
        }

        auto sub_ret = mqtt_broker::instance().subscribe(
            info.reg_key,
            info.group,
            info.device,
            e.topic,
            granted_qos,
            e.options.no_local,
            e.options.retain_as_published,
            e.options.retain_handling,
            sess);

        if (sub_ret == mqtt_subscribe_result::rejected_filter)
        {
            codes.push_back(mqtt_reason::topic_filter_invalid);
            continue;
        }
        if (sub_ret == mqtt_subscribe_result::rejected_quota)
        {
            // 会话级 / 全局订阅数配额：回 0x97，不落库、不投 retained
            codes.push_back(mqtt_reason::quota_exceeded);
            continue;
        }

        if (handler->is_coroutine())
        {
            co_await handler->async_on_subscribe(e.topic, granted_qos);
        }
        else
        {
            co_await co_sync_hook_void(
                "mqtt on_subscribe",
                std::function<void()>([h = handler, t = e.topic, q = granted_qos]
                                      { h->on_subscribe(t, q); }),
                sess->transport());
        }

        switch (granted_qos)
        {
        case 0: codes.push_back(mqtt_reason::success); break;
        case 1: codes.push_back(mqtt_reason::granted_qos1); break;
        default: codes.push_back(mqtt_reason::granted_qos2); break;
        }

        // Retain Handling（MQTT 5 §3.8.3.1）：0=总是投递；1=仅当该订阅此前不存在；2=从不投递。
        // 原实现只判了 !=2，等于把 1 当成 0，客户端每次重订阅都会被 retained 洪水冲一遍。
        bool send_retained = (e.options.retain_handling == 0) ||
                             (e.options.retain_handling == 1 &&
                              sub_ret == mqtt_subscribe_result::added);
        if (send_retained)
        {
            const uint64_t now_sec = mqtt_detail::now_monotonic_sec();
            auto retained_list     = mqtt_broker::instance().match_retained(e.topic, now_sec);
            for (auto &rm : retained_list)
            {
                // 属性要还原成「出站 PUBLISH 属性」（剩余寿命递减 + 丢弃方向相关字段），
                // 否则入库时存的 content_type / user_properties 等全部丢失。
                // 返回 false = 该条滞留期间已过 Message Expiry → 不再投递。
                mqtt_publish_props rprops;
                if (!rm.to_publish_props(rprops, now_sec))
                    continue;
                sess->deliver(rm.topic, rm.payload, std::min<uint8_t>(rm.qos, granted_qos), true, rprops);
            }
        }
    }

    sess->write(make_suback(packet_id, codes));
    co_return;
}

// PUBLISH: 业务回调 + QoS 流程 + broker 转发
asio::awaitable<void> httpserver::handle_mqtt_publish(std::shared_ptr<http::mqtt_session> sess,
                                                      std::shared_ptr<http::mqtt_api> handler,
                                                      const http::mqtt_session::packet &pkt,
                                                      std::function<void(http::mqtt_reason)> drop)
{
    using namespace http;

    mqtt_publish_info pub;
    if (!parse_publish(pkt.fixed, pkt.body_data(), pkt.body_size(), pub))
    {
        drop(mqtt_reason::malformed_packet);
        co_return;
    }

    // Topic Alias 解析
    if (!sess->resolve_inbound_alias(pub))
    {
        drop(mqtt_reason::topic_alias_invalid);
        co_return;
    }
    if (!is_valid_topic_name(pub.topic))
    {
        drop(mqtt_reason::topic_name_invalid);
        co_return;
    }

    bool allowed = handler->is_coroutine() ? co_await co_async_hook_bool("mqtt async_on_can_publish", handler->async_on_can_publish(pub.topic, *pub.payload, pub.qos), sess->transport()) : co_await co_sync_hook_bool("mqtt on_can_publish", std::function<bool()>([h = handler, t = pub.topic, p = std::string(*pub.payload), q = pub.qos]
                                                                                                                                                                                                                                                                    { return h->on_can_publish(t, p, q); }),
                                                                                                                                                                                                                       sess->transport());
    if (!allowed)
    {
        // QoS 握手照常回完，只是不转发也不写 retained：不回 ACK 只会让客户端一直重发
        if (pub.qos == 1)
            sess->write(make_puback(pub.packet_id, mqtt_reason::not_authorized));
        else if (pub.qos == 2)
            sess->write(make_pubrec(pub.packet_id, mqtt_reason::not_authorized));
        co_return;
    }

    if (handler->is_coroutine())
    {
        co_await handler->async_on_message(pub.topic, *pub.payload, pub.qos);
    }
    else
    {
        // await：转发与 ACK 排在这一步之后，投完就走会让 echo 落后于原消息
        co_await co_sync_hook_void(
            "mqtt on_message",
            std::function<void()>([h = handler,
                                   t = pub.topic,
                                   p = std::string(*pub.payload),
                                   q = pub.qos]
                                  { h->on_message(t, p, q); }),
            sess->transport());
    }

    if (pub.qos == 0)
    {
        // QoS 0 无 ACK：retained 落库结果无处可报，由 publish_impl 内部处理
        mqtt_api::publish_to_broker(pub, sess);
    }
    else if (pub.qos == 1)
    {
        // PUBACK 放在转发之后：retained 落库被配额拒绝时回 0x97（此前是静默丢弃却回 success）
        bool applied = mqtt_api::publish_to_broker(pub, sess);
        sess->write(make_puback(pub.packet_id, applied ? mqtt_reason::success : mqtt_reason::quota_exceeded));
    }
    else// QoS 2 等 PUBREL 后转发（含 retained 落库）
    {
        if (!sess->store_inbound_qos2(pub.packet_id, pub))
        {
            sess->write(make_pubrec(pub.packet_id, mqtt_reason::quota_exceeded));
            co_return;
        }
        sess->write(make_pubrec(pub.packet_id, mqtt_reason::success));
    }
    // retained 落库统一由 publish_impl 完成：QoS0/1 在上面这次转发里，
    // QoS2 在 PUBREL 的最终投递里。原先这里再写一次会造成「QoS2 在 PUBLISH 阶段
    // 就提前落库 + 双重写入」。
    co_return;
}

asio::awaitable<void> httpserver::clientpeerfun(std::shared_ptr<client_session> peer_session, bool isssl)
{
    try
    {
        if (isssl == false)
        {
            total_http1_count--;
        }

        // 握手阶段就失败的连接不计入流量：很多异常连接止步于 TLS 握手，不算真实业务负载
        total_count++;

#ifdef BLOCK_IP_ENABLE        
        if (check_blockip(peer_session))
        {
            peer_session->stop();
            co_return;
        }
#endif

        if (peer_session->_cache_data == nullptr)
        {
            peer_session->stop();
            co_return;
        }
if(rate_limit_status)
{
        atomic_count live_count_guard(live_link_count);
}
        unsigned int readnum = 0, client_type_num = 0;

        bool is_error = co_await peer_session->read_first(readnum);
        if (is_error)
        {
            log_client_first_error(peer_session, readnum);
            co_return;
        }

        // 首段可能被 TCP 拆成 <6 字节先到达（小 MTU / 代理分段），不能当作错误请求，
        // 用 read_at_least 继续补读到协议嗅探所需的 6 字节；对端已关闭或出错则按 is_error 收口。
        // readnum >= 6 时 read_at_least 直接返回 false（no-op），正常路径零开销。
        if (readnum > 0 && readnum < 6)
        {
            is_error = co_await peer_session->read_at_least(6, readnum, 4096);
            if (is_error)
            {
                log_client_first_error(peer_session, readnum);
                co_return;
            }
        }

        if (isssl && peer_session->httpv == 2)
        {
            if (co_await client_h2_enter(peer_session, readnum, std::string_view{}) == 3)
            {
                co_await peer_session->async_stop(true);
            }
            co_return;
        }

        // 协议判定至少需要 6 字节（checkhttp2 读 _cache_data[0..5]）。
        // 原为 readnum > 6，恰好 6 字节时会被误判成 HTTP/1 错误请求并回 400。
        if (readnum >= 6)
        {
            client_type_num = checkhttp2(peer_session);

            if (client_type_num == 1)
            {
                client_type_num = co_await client_http1_loop(isssl, readnum, peer_session);
                if (client_type_num > 9)
                {
                    // h2c 升级：http1_loop 已回 101，此处 client_type_num 是
                    // make_h2c_header 写出的 stream 1 首帧长度（合法 15~398）；
                    // 首帧构造失败时 http1_loop 不会发 101，直接以 3 落进下面的 ==3 分支。
                    // 门槛不能写成 >256：URL/Host/UA 较长的合法升级会被误杀。
                    std::string request_content;
                    request_content.resize(client_type_num);

                    for (size_t i = 0; i < client_type_num; i++)
                    {
                        request_content[i] = peer_session->_cache_data[i];
                    }

                    // 升级请求同包带到的前言字节已被首帧覆盖，这里按 0 已读进入，
                    // 前言由 client_h2_enter 从套接字补读。
                    readnum = 0;
                    if (co_await client_h2_enter(peer_session, readnum, request_content) == 3)
                    {
                        co_await peer_session->async_stop(true);
                    }
                    co_return;
                }
                else if (client_type_num == 3)
                {
                    // h1 loop 的契约是「返回 3 == 本连接不再复用」：响应字节已在 loop 里
                    // co_await 到 async_send_writer 写完，这里关连接不会吞正文。
                    // 重复调用安全：stop() 靠 socket->is_open() 兜住，已关就是空操作。
                    peer_session->stop();
                    co_return;
                }
                else
                {
                    // client_http1_loop 的契约是「3 或首帧长度」：3 走上面的分支，
                    // 首帧长度走 >9，这里正常不可达；留着只是返回值形状将来被改动时
                    // 兜底关连接，不把没收口的连接悬着。
                    peer_session->stop();
                    co_return;
                }
            }
            else if (client_type_num == 2)
            {
                // 明文 H2C 直连（PRI * HTTP/2.0 前言）或 TLS ALPN 协商出的 h2。
                // H2C cleartext (PRI * HTTP/2.0 preface) or h2 via TLS ALPN.
                // 与 h2c 共用同一入口，前言校验与补读都在里面完成
                DEBUG_LOG("peer_session co_send_setting");
                if (co_await client_h2_enter(peer_session, readnum, std::string_view{}) == 3)
                {
                    co_await peer_session->async_stop(true);
                }
                co_return;
            }
            else if (client_type_num == 7)
            {
                co_await client_rpc_loop(readnum, peer_session);
                co_return;
            }
            else if (client_type_num == 8)
            {
                co_await client_tcp_loop(readnum, peer_session);
                co_return;
            }
            else if (client_type_num == 9)
            {
                co_await client_mqtt_loop(readnum, peer_session);
                co_return;
            }
        }
        else if (readnum > 0)
        {
            // 首包不足 6 字节时不能静默断连（TCP 拆包会把合法请求切成小段），
            // 明确回 400 后关闭连接。
            co_await http1_send_bad_request(400, peer_session);
        }
        co_return;
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("client exit exception");
        peer_session->stop();
    }
    catch (...)
    {
        peer_session->stop();
    }
    co_return;
}

void httpserver::websocket_loop(int fps)
{

    using namespace std::chrono;
    using dsec                = duration<double>;
    auto invFpsLimit          = duration_cast<system_clock::duration>(dsec{1. / 4.1});
    auto m_BeginFrame         = system_clock::now();
    auto m_EndFrame           = m_BeginFrame + invFpsLimit;
    auto prev_time_in_seconds = time_point_cast<seconds>(m_BeginFrame);
    fps                       = 0;
    std::string log_item;
    // unsigned frame_count_per_second = 0;
    orm::orm_connect_mar_t &watch_conn = orm::get_orm_connect_mar();

    for (;;)
    {
        auto time_in_seconds = time_point_cast<seconds>(system_clock::now());
        //++frame_count_per_second;
        if (time_in_seconds > prev_time_in_seconds)
        {

            // frame_count_per_second = 0;
            prev_time_in_seconds = time_in_seconds;
            ++fps;

            // 锁内摘取快照、锁外执行。持锁调业务钩子会自死锁
            // （业务在 run_loop 里还会 emplace_back 到 websockettasks）。
            std::vector<std::pair<std::shared_ptr<websockets_api>, bool>> tick_items;
            {
                std::lock_guard<std::mutex> lk(websocket_task_mutex);
                for (auto iter = websockettasks.begin(); iter != websockettasks.end();)
                {
                    std::shared_ptr<websockets_api> peer = iter->lock();
                    if (!peer || peer->isclose ||
                        (peer->session_sock && peer->session_sock->isclose))
                    {
                        iter = websockettasks.erase(iter);
                        continue;
                    }
                    bool need_run = (peer->loop_num > 0) && (peer->durtime > 0) && (fps % peer->durtime == 0);
                    tick_items.emplace_back(peer, need_run);
                    // 连接还活着就留在表里：保活 ping 要覆盖每一条，
                    // 不能因为业务把 loop_num 减到 0 就把这条连的框架职责一起停掉。
                    ++iter;
                }
            }

            // 锁外执行：run_loop / co_spawn / 环唤醒
            for (auto &item : tick_items)
            {
                auto &peer = item.first;
                try
                {
                    if (peer->session_sock && peer->session_sock->plain_ring_needs_wake())
                    {
                        peer->session_sock->wake_ring_consumer();
                    }
                    // 保活 ping：空闲连接自己不会产生入站字节，服务端发 ping，对端回的 pong
                    // 就是那条入站活动（读循环拿它刷新回收期限）。周期 0 = 关闭。
                    if (CONST_WEBSOCKET_PING_INTERVAL > 0 && peer->session_sock)
                    {
                        unsigned int &next_ping = peer->ws_next_ping;
                        if (next_ping == 0)
                        {
                            next_ping = timeid() + CONST_WEBSOCKET_PING_INTERVAL;
                        }
                        else if (timeid() >= next_ping)
                        {
                            peer->send_ping();
                            next_ping = timeid() + CONST_WEBSOCKET_PING_INTERVAL;
                        }
                        // pong 超时撤连：连续 N * INTERVAL 秒无任何真实入站（含 pong），
                        // 视为对端静默挂掉（半开/NAT 过期/移动切换）。主动发 close(1011) 让对端
                        // 尽早收到；同时把 next_ping 置到 MAX，留在定时表里也永远不再发 ping，
                        // 等 httpwatch 扫到 isclose 自然收走。
                        // Pong-timeout drop: N * INTERVAL seconds without real inbound (pong counts)
                        // ⇒ peer silently down. Send close(1011) + pin next_ping to MAX so we stop
                        // pinging this slot; httpwatch picks up isclose and drains the session.
                        // 观测点放在 websockets_api（per-WS-conn），避免 client_session 膨胀。
                        // Observation point lives on websockets_api (per-WS-conn), not the shared
                        // HTTP/1/2/WS client_session skeleton.
                        constexpr unsigned int kPongTimeoutSec = CONST_WEBSOCKET_PING_INTERVAL * 3;
                        unsigned int last_rx                   = peer->ws_last_rx_seen.load(
                            std::memory_order_relaxed);
                        if (last_rx != 0 && timeid() - last_rx > kPongTimeoutSec)
                        {
if(log_enable)
{
                            log_item.clear();
                            log_item.append(peer->session_sock->client_ip);
                            log_item.push_back(0x20);
                            log_item.append(std::to_string(peer->session_sock->client_port));
                            log_item.append(" websocket pong timeout(");
                            log_item.append(std::to_string(kPongTimeoutSec));
                            log_item.append("s), closing 1011");
                            log_item.push_back('\n');
                            std::unique_lock<std::mutex> lock(log_mutex);
                            error_loglist.emplace_back(log_item);
                            lock.unlock();
}
                            if (!ws::post_send_close(*peer->session_sock, 1011))
                            {
                                DEBUG_LOG("websocket keepalive close frame dropped");
                            }
                            peer->session_sock->isclose.store(true);
                            peer->ws_next_ping = ~0U;
                        }
                    }
                    if (item.second && peer->session_sock)
                    {
                        if (peer->is_loop_coroutine())
                        {
                            asio::co_spawn(peer->session_sock->strand_, peer->async_run_loop(), asio::detached);
                        }
                        else
                        {
                            peer->run_loop();
                        }
                    }
                }
                catch (...)
                {
                    // 业务钩子异常不影响其他连接
                }
            }

            // MQTT 全局分发协程 respawn：exchange(false) 认领成功者负责 co_spawn。
            // 协程自己排空/灌不动退出前置回 true，最坏 1 拍（1s）后接手。
            if (mqtt_sender_need_spawn.exchange(false))
            {
                asio::co_spawn(*this->io_context, mqtt_send_loop(), asio::detached);
            }

            // 锁内摘快照、剔死项，锁外唤醒/执行业务钩子——持锁调 run_loop /
            // 业务回调可能重入 mqtt_task_mutex 自死锁（与 websockettasks 同款处理）。
            struct mqtt_tick_item
            {
                std::shared_ptr<mqtt_api> peer;
                std::shared_ptr<client_session> trans;
                bool need_tick = false;
            };
            std::vector<mqtt_tick_item> mqtt_ticks;
            {
                std::lock_guard<std::mutex> lk(mqtt_task_mutex);
                for (auto iter = mqtttasks.begin(); iter != mqtttasks.end();)
                {
                    std::shared_ptr<mqtt_api> peer = iter->lock();
                    if (!peer)
                    {
                        iter = mqtttasks.erase(iter);
                        continue;
                    }
                    auto trans = peer->transport();
                    if (!trans || trans->isclose)
                    {
                        iter = mqtttasks.erase(iter);
                        continue;
                    }
                    // loop_num==0：本轮做最后一次兜底唤醒后剔除（沿用原实现的顺序：waitup 先于 erase）
                    bool dying     = (peer->loop_num == 0);
                    bool need_tick = (!dying) && (peer->durtime > 0) && (fps % peer->durtime == 0);
                    mqtt_ticks.push_back(mqtt_tick_item{peer, trans, need_tick});
                    if (dying)
                    {
                        iter = mqtttasks.erase(iter);
                    }
                    else
                    {
                        ++iter;
                    }
                }
            }

            for (auto &item : mqtt_ticks)
            {
                try
                {
                    // 发送环兜底唤醒（丢唤醒的最后一道防线）
                    if (item.trans->plain_ring_needs_wake())
                    {
                        item.trans->wake_ring_consumer();
                    }
                    if (item.need_tick)
                    {
                        if (item.peer->isloopco)
                        {
                            asio::co_spawn(item.trans->strand_, item.peer->async_run_loop(), asio::detached);
                        }
                        else
                        {
                            item.peer->run_loop();
                        }
                    }
                }
                catch (...)
                {
                    // 业务钩子异常不影响其他连接
                }
            }

#ifdef ENABLE_REDIS_CLIENT

            // ===== Redis pubsub tick 扫描 =====
            struct redis_tick_item
            {
                std::shared_ptr<pz::redis::redis_subpub_client> peer;
                bool need_tick = false;
            };
            std::vector<redis_tick_item> redis_ticks;
            std::vector<std::shared_ptr<pz::redis::redis_subpub_client>> redis_retire;
            {
                std::lock_guard<std::mutex> lk(redis_subpub_task_mutex);
                for (auto iter = redis_subpub_tasks.begin(); iter != redis_subpub_tasks.end();)
                {
                    auto peer = iter->lock();
                    if (!peer || peer->isclose || peer->loop_num == 0)
                    {
                        // 业务可以直接写 isclose（那面旗就是这么设计的），写了就得收摊：
                        // 只摘登记条目的话 pump 继续读、继续给一个已宣告收摊的客户端派消息。
                        // loop_num==0 是 tick 预算用完，订阅按语义留着，那一支不收摊。
                        if (peer && peer->isclose)
                            redis_retire.push_back(peer);
                        iter = redis_subpub_tasks.erase(iter);
                        continue;
                    }
                    bool need_tick = (peer->durtime > 0) && (fps % peer->durtime == 0);
                    redis_ticks.push_back(redis_tick_item{peer, need_tick});
                    ++iter;
                }
            }
            // 锁外收摊：stop() 要拿订阅句柄的锁并投递停止动作，别握着登记表的锁跑别人的代码
            for (auto &peer : redis_retire)
            {
                peer->stop();
            }
            for (auto &item : redis_ticks)
            {
                if (!item.need_tick)
                {
                    continue;
                }
                auto peer = item.peer;
                try
                {
                    // redis 这一路只有 is_coroutine_ 一个旗。
                    if (peer->is_coroutine_)
                    {
                        asio::co_spawn(*this->io_context, [peer]() -> asio::awaitable<void>
                                       {
                                try
                                {
                                    co_await peer->async_run_loop();
                                }
                                catch (...)
                                {
                                    resident_hook_failed("redis_subpub.async_run_loop",
                                                         std::current_exception(), false);
                                }
                                co_return; },
                                       asio::detached);
                    }
                    else if (!post_conn_step("redis_subpub.run_loop", [peer]
                                             {
                                 try
                                 {
                                     peer->run_loop();
                                 }
                                 catch (...)
                                 {
                                     resident_hook_failed("redis_subpub.run_loop",
                                                          std::current_exception(), false);
                                 } }))
                    {
                        // 池没接单：这一拍的心跳整条丢掉，丢弃已经在计数里记了，这里只补一条日志说明原因
                        resident_hook_failed("redis_subpub.run_loop", nullptr, true);
                    }
                }
                catch (...)
                {
                    resident_hook_failed("redis_subpub.run_loop spawn", std::current_exception(), false);
                }
            }
#endif

#ifdef ENABLE_WEBSOCKETS_CLIENT
            // ===== WebSocket 长连接 tick 扫描（完全镜像 Redis pubsub 段）=====
            struct ws_tick_item
            {
                std::shared_ptr<http::ws_subpub_client> peer;
                bool need_tick = false;
            };
            std::vector<ws_tick_item> ws_ticks;
            std::vector<std::shared_ptr<http::ws_subpub_client>> ws_retire;
            {
                std::lock_guard<std::mutex> lk(ws_subpub_task_mutex);
                for (auto iter = ws_subpub_tasks.begin(); iter != ws_subpub_tasks.end();)
                {
                    auto peer = iter->lock();
                    if (!peer || peer->isclose || peer->loop_num == 0)
                    {
                        // 业务置了 isclose 就得真的收摊：只把条目从登记表摘掉，常驻 pump 还
                        // parked 在途读上，fd 和协程帧一起留下。loop_num==0 只是这一路 tick
                        // 的预算用完，连接按语义还要留着，所以那一支不收摊。
                        if (peer && peer->isclose)
                            ws_retire.push_back(peer);
                        iter = ws_subpub_tasks.erase(iter);
                        continue;
                    }
                    bool need_tick = (peer->durtime > 0) && (fps % peer->durtime == 0);
                    ws_ticks.push_back(ws_tick_item{peer, need_tick});
                    ++iter;
                }
            }
            // 锁外收摊：stop() 要拿连接自己的锁并动这条 socket，别握着登记表的锁跑别人的代码
            for (auto &peer : ws_retire)
            {
                peer->stop();
            }
            for (auto &item : ws_ticks)
            {
                if (!item.need_tick)
                {
                    continue;
                }
                auto peer = item.peer;
                try
                {
                    if (peer->is_loop_co_)
                    {
                        asio::co_spawn(*this->io_context, [peer]() -> asio::awaitable<void>
                                       {
                                try
                                {
                                    co_await peer->async_run_loop();
                                }
                                catch (...)
                                {
                                    resident_hook_failed("ws_subpub.async_run_loop",
                                                         std::current_exception(), false);
                                }
                                co_return; },
                                       asio::detached);
                    }
                    else if (!post_conn_step("ws_subpub.run_loop", [peer]
                                             {
                                 try
                                 {
                                     peer->run_loop();
                                 }
                                 catch (...)
                                 {
                                     resident_hook_failed("ws_subpub.run_loop",
                                                          std::current_exception(), false);
                                 } }))
                    {
                        resident_hook_failed("ws_subpub.run_loop", nullptr, true);
                    }
                }
                catch (...)
                {
                    resident_hook_failed("ws_subpub.run_loop spawn", std::current_exception(), false);
                }
            }
#endif

#ifdef ENABLE_SOCKETS_CLIENT
            // ===== Socket 长连接 tick 扫描 =====
            struct sock_tick_item
            {
                std::shared_ptr<http::sock_subpub_client> peer;
                bool need_tick = false;
            };
            std::vector<sock_tick_item> sock_ticks;
            std::vector<std::shared_ptr<http::sock_subpub_client>> sock_retire;
            {
                std::lock_guard<std::mutex> lk(this->sockets_clients_mutex);
                for (auto iter = this->sockets_clients.begin(); iter != this->sockets_clients.end();)
                {
                    auto peer = iter->lock();
                    if (!peer || peer->isclose || peer->loop_num == 0)
                    {
                        // 同 ws 侧：isclose 只摘登记条目收不了摊，pump 还 parked 在途读上；
                        // loop_num==0 只是 tick 预算用完，连接按语义留着，那一支不收摊。
                        if (peer && peer->isclose)
                            sock_retire.push_back(peer);
                        iter = this->sockets_clients.erase(iter);
                        continue;
                    }
                    bool need_tick = (peer->durtime > 0) && (fps % peer->durtime == 0);
                    sock_ticks.push_back(sock_tick_item{peer, need_tick});
                    ++iter;
                }
            }
            // 锁外收摊：stop() 要拿连接自己的锁并动这条 socket，别握着登记表的锁跑别人的代码
            for (auto &peer : sock_retire)
            {
                peer->stop();
            }
            for (auto &item : sock_ticks)
            {
                if (!item.need_tick)
                {
                    continue;
                }
                auto peer = item.peer;
                try
                {
                    if (peer->is_loop_co_)
                    {
                        asio::co_spawn(*this->io_context, [peer]() -> asio::awaitable<void>
                                       {
                                try
                                {
                                    co_await peer->async_run_loop();
                                }
                                catch (...)
                                {
                                    resident_hook_failed("sock_subpub.async_run_loop",
                                                         std::current_exception(), false);
                                }
                                co_return; },
                                       asio::detached);
                    }
                    else if (!post_conn_step("sock_subpub.run_loop", [peer]
                                             {
                                 try
                                 {
                                     peer->run_loop();
                                 }
                                 catch (...)
                                 {
                                     resident_hook_failed("sock_subpub.run_loop",
                                                          std::current_exception(), false);
                                 } }))
                    {
                        resident_hook_failed("sock_subpub.run_loop", nullptr, true);
                    }
                }
                catch (...)
                {
                    resident_hook_failed("sock_subpub.run_loop spawn", std::current_exception(), false);
                }
            }
#endif

#ifdef ENABLE_MQTT_CLIENT
            // ===== MQTT 长连接 tick 扫描（出站 broker 客户端） =====
            struct mqtt_client_tick_item
            {
                std::shared_ptr<http::mqtt_subpub_client> peer;
                bool need_tick = false;
            };
            std::vector<mqtt_client_tick_item> mqtt_client_ticks;
            std::vector<std::shared_ptr<http::mqtt_subpub_client>> mqtt_client_retire;
            {
                std::lock_guard<std::mutex> lk(this->mqtt_clients_mutex);
                for (auto iter = this->mqtt_clients.begin(); iter != this->mqtt_clients.end();)
                {
                    auto peer = iter->lock();
                    if (!peer || peer->isclose || peer->loop_num == 0)
                    {
                        // 同 ws/sock：isclose 只摘登记条目收不了摊；loop_num==0 是 tick 预算
                        // 用完，连接按语义留着，那一支不收摊。
                        if (peer && peer->isclose)
                            mqtt_client_retire.push_back(peer);
                        iter = this->mqtt_clients.erase(iter);
                        continue;
                    }
                    bool need_tick = (peer->durtime > 0) && (fps % peer->durtime == 0);
                    mqtt_client_ticks.push_back(mqtt_client_tick_item{peer, need_tick});
                    ++iter;
                }
            }
            // 锁外收摊：stop() 要拿连接自己的锁，别握着登记表的锁跑别人的代码
            for (auto &peer : mqtt_client_retire)
            {
                peer->stop();
            }
            for (auto &item : mqtt_client_ticks)
            {
                if (!item.need_tick)
                {
                    continue;
                }
                auto peer = item.peer;
                try
                {
                    if (peer->is_loop_co_)
                    {
                        asio::co_spawn(*this->io_context, [peer]() -> asio::awaitable<void>
                                       {
                                try
                                {
                                    co_await peer->async_run_loop();
                                }
                                catch (...)
                                {
                                    resident_hook_failed("mqtt_subpub.async_run_loop",
                                                         std::current_exception(), false);
                                }
                                co_return; },
                                       asio::detached);
                    }
                    else if (!post_conn_step("mqtt_subpub.run_loop", [peer]
                                             {
                                 try
                                 {
                                     peer->run_loop();
                                 }
                                 catch (...)
                                 {
                                     resident_hook_failed("mqtt_subpub.run_loop",
                                                          std::current_exception(), false);
                                 } }))
                    {
                        resident_hook_failed("mqtt_subpub.run_loop", nullptr, true);
                    }
                }
                catch (...)
                {
                    resident_hook_failed("mqtt_subpub.run_loop spawn", std::current_exception(), false);
                }
            }
#endif

            // 锁内摘快照（连同该擦除的节点一起擦掉），锁外再投递给业务线程池。
            // addclient() 自己握着 clientrunpool 的 queue_mutex，攥着 clientlooptasks_mutex
            // 去拿它，等于给这两把锁定了先后顺序；而 frametasks_timeloop 那条登记口拿的是
            // 后一把，哪天有路径反过来先拿 queue_mutex，就是互相等死。
            // 和 sockettasks / websockettasks 同一把锁同一形状：锁里只碰表，不跑别人的代码。
            std::vector<std::shared_ptr<httppeer>> clientloop_drops;
            {
                std::lock_guard<std::mutex> clientlooptasks_lk(this->clientlooptasks_mutex);
                this->clientloop_ticks += 1;
                for (auto iter = clientlooptasks.begin(); iter != clientlooptasks.end();)
                {
                    auto &task = iter->second;
                    if (task->timeloop_num > 0 && (fps % task->timeloop_num) == 0)
                    {
                        // 单飞门：这条 peer 的上一拍还在池线程里跑就不投了，本次整条跳过（不积压），
                        // 下一拍再抢。比自己的间隔还慢的间隔任务因此始终只有一个执行者。
                        bool not_running = false;
                        if (task->timeloop_inflight.compare_exchange_strong(not_running, true))
                        {
                            clientloop_drops.push_back(task);
                        }
                        else
                        {
                            this->clientloop_skipped += 1;
                        }
                    }

                    if (task->timecount_num == 0 || task->timeloop_num == 0)
                    {
                        iter = clientlooptasks.erase(iter);
                    }
                    else
                    {
                        ++iter;
                    }
                }
            }
            for (auto &task : clientloop_drops)
            {
                try
                {
                    // 旗是这里抢的；池线程只要把这一条任务从 clienttasks 里弹出来就会放它
                    // （threadpool.cpp 取货循环的 flag_guard），没进队列就没人弹，所以入队失败要就地收回这一条。
                    if (!clientrunpool.addclient(task))
                    {
                        task->timeloop_inflight.store(false);
                        resident_hook_failed("clientlooptasks.addclient", nullptr, true);
                    }
                }
                catch (...)
                {
                    // 一条投递失败不影响同拍的其他间隔任务；这一拍这一条整条丢掉，必须留下日志
                    task->timeloop_inflight.store(false);
                    resident_hook_failed("clientlooptasks.addclient", std::current_exception(), false);
                }
            }

            // 锁内摘快照、剔死项，锁外执行业务钩子——run_loop 里业务可能再登记
            // sockettasks，持锁调用会重入 socket_task_mutex 自死锁（同 websockettasks）。
            struct socket_tick_item
            {
                std::shared_ptr<socket_api> peer;
                std::shared_ptr<client_session> sess;
                bool need_tick = false;
            };
            std::vector<socket_tick_item> socket_ticks;
            {
                std::lock_guard<std::mutex> lk(socket_task_mutex);
                for (auto iter = sockettasks.begin(); iter != sockettasks.end();)
                {
                    std::shared_ptr<socket_api> peer = iter->lock();
                    if (!peer || peer->isclose || !peer->session_sock ||
                        peer->session_sock->isclose || peer->timeloop_num == 0)
                    {
                        iter = sockettasks.erase(iter);
                        continue;
                    }
                    bool need_tick = (fps % peer->timeloop_num == 0);
                    socket_ticks.push_back(socket_tick_item{peer, peer->session_sock, need_tick});
                    ++iter;
                }
            }

            for (auto &item : socket_ticks)
            {
                try
                {
                    if (item.need_tick)
                    {
                        if (item.peer->isloopco)
                        {
                            asio::co_spawn(item.sess->strand_, item.peer->async_run_loop(), asio::detached);
                        }
                        else
                        {
                            item.peer->run_loop();
                        }
                    }
                }
                catch (...)
                {
                    // 业务钩子异常不影响其他连接
                }
            }
            // if (fps % 13 == 0)
            // {
            //     unsigned int session_num = 0;

            //     std::unique_lock lk(wait_clear_mutex);
            //     session_num = socket_session_wait_clear.size();
            //     lk.unlock();

            //     if (session_num > 0)
            //     {
            //         log_item.clear();
            //         log_item.append("-- clear sock num ");
            //         log_item.append(std::to_string(session_num));
            //         log_item.append(" --\n");
            //         std::unique_lock<std::mutex> lock(log_mutex);
            //         error_loglist.emplace_back(log_item);
            //         lock.unlock();

            //         for (size_t i = 0; i < 100; i++)
            //         {
            //             std::unique_lock lk(wait_clear_mutex);
            //             if (socket_session_wait_clear.size() > 0)
            //             {
            //                 auto p_sock_session = std::move(socket_session_wait_clear.front());
            //                 socket_session_wait_clear.pop_front();
            //                 lk.unlock();
            //                 //p_sock_session->stop();
            //                 asio::co_spawn(*this->io_context, clientpeerstop(p_sock_session), asio::detached);
            //             }
            //             else
            //             {
            //                 lk.unlock();
            //                 break;
            //             }

            //             DEBUG_LOG("socket_session_wait_clear stop");
            //         }
            //     }
            // }

            if (fps > 31536000)
            {
                fps = 1;
            }

            if (fps % 1024 == 0)
            {
                log_item.clear();
                log_item.append("-- loop websocket is live ");
                log_item.append(std::to_string(fps));
                log_item.append(" --\n");
                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back(log_item);
                lock.unlock();
            }

            if (fps % 320 == 0)
            {
                watch_conn.clear_connect();
            }

            // MQTT broker 失效订阅/client 记录定期清理（每 300 秒）。
            // 原先在 publish() 每消息 O(N) 扫描，改到此处避免阻塞发布热路径。
            if (fps % 300 == 0)
            {
                mqtt_broker::instance().prune_expired();
            }

            if ((fps % 256) == 0)
            {
                http1_send_queue_pool &send_queue_obj = get_http1_send_queue_pool();
                if (send_queue_obj.queue_list.size() > rate_limit_accept_wait_num.load())
                {
                    send_queue_obj.fix_queue_list(rate_limit_accept_wait_num.load());
                }
                // 定期清理 ring queue 缓存池，避免无限增长
                send_ring_pool &ring_queue_obj = get_send_ring_pool();
                ring_queue_obj.fix_queue_list();
            }
        }
        std::this_thread::sleep_until(m_EndFrame);
        m_BeginFrame = m_EndFrame;
        m_EndFrame   = m_BeginFrame + invFpsLimit;
        if (isstop)
        {
            break;
        }
    }
}
asio::awaitable<void>
httpserver::sslhandshake(std::shared_ptr<client_session> peer_session)
{
    try
    {
        total_http2_count--;
        if (check_pressl_blockip(peer_session))
        {
            co_return;
        }
        unsigned int next_proto_len    = 0;
        constexpr auto tuple_awaitable = asio::as_tuple(asio::use_awaitable);
        asio::error_code ec_error;

        std::tie(ec_error) = co_await peer_session->sslsocket->async_handshake(asio::ssl::stream_base::server, tuple_awaitable);
        if (ec_error)
        {
if(log_enable)
{
            next_proto_len = peer_session->client_ip.size();
            peer_session->client_ip.append(" ");
            peer_session->client_ip.append(ec_error.message());
            peer_session->client_ip.append(" sslhandshake ec_error\n");
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back(peer_session->client_ip);
            lock.unlock();
            peer_session->client_ip.resize(next_proto_len);
            next_proto_len = 0;
            DEBUG_LOG(" handshake ec_error ! %s\n", ec_error.message().c_str());
}
            co_return;
        }

        DEBUG_LOG("https accept ok!");
        const unsigned char *for_next_proto = nullptr;
        next_proto_len                      = 0;
        SSL_get0_alpn_selected(peer_session->sslsocket->native_handle(), &for_next_proto, &next_proto_len);
        if (next_proto_len > 1)
        {
            if (for_next_proto[0] == 'h' && for_next_proto[1] == '2')
            {
                DEBUG_LOG(" h2 ");
                peer_session->httpv = 2;
            }
        }

        asio::co_spawn(peer_session->strand_, [peer_session, this]() mutable
                       { return clientpeerfun(peer_session, true); },
                       asio::detached);
        co_return;
    }
    catch (std::exception &e)
    {
if(log_enable)
{
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::string(e.what()) + " " + peer_session->getremoteip() + "\n");
        lock.unlock();
        DEBUG_LOG(" handshake ec_error ! %s\n", e.what());
}
        co_return;
    }
    catch (...)
    {
        co_return;
    }
    co_return;
}

#ifdef ENABLE_REDIS_CLIENT
asio::awaitable<void> httpserver::async_redis_subpub_loop(
    std::shared_ptr<pz::redis::redis_subpub_client> client)
{
    auto &io_ctx = *this->io_context;
    // 指数退避重连：3s → 6s → 9s → 12s（封顶），连接成功后重置 3s
    int retry_sec = 3;
    auto backoff  = [&retry_sec]() -> std::chrono::seconds
    {
        auto v = std::chrono::seconds(retry_sec);
        if (retry_sec < 12)
            retry_sec += 3;// 下次 +3s，封顶 12s
        return v;
    };
    while (!client->isclose)
    {
        auto sub = std::make_shared<pz::redis::redis_subscriber>(io_ctx);
        client->set_active_sub(sub);
        client->sub_state_.store(pz::redis::subscriber_state::connecting);

        auto sec = pz::redis::get_redis_pool().section(client->section_name());
        if (!sec)
        {
            auto wait = backoff();
            fprintf(stderr, "[redis_subpub] %s: no section -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }
        auto cfg       = sec->take_config();
        client->io_ctx = &io_ctx;// 让业务回调里能 co_spawn
        if (!co_await sub->async_start(cfg))
        {
            // 断连回调丢业务池（同步版），异步版在本协程 co_await
            if (client->is_coroutine_)
                co_await co_resident_hook_void("redis_subpub.async_on_disconnect", client->async_on_disconnect());
            else
                co_await co_sync_hook_void("redis_subpub.on_disconnect(start fail)", [client]
                                           { client->on_disconnect(); },
                                           nullptr);
            auto wait = backoff();
            fprintf(stderr, "[redis_subpub] %s: async_start fail -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }

        // pump 消息回调：pump 在 io_context worker 上触发
        //   同步版 → post_conn_step 丢业务线程池（投了就走）
        //   异步版 → co_spawn 到 io_context，业务协程里 co_await async_on_message
        // subscribe/psubscribe 在 sub 的 strand 上执行。
        for (auto &ch : client->channels())
        {
            if (client->isclose)
                break;
            co_await asio::co_spawn(sub->strand(), [&]() -> asio::awaitable<bool>
                                    { co_return co_await sub->async_subscribe(
                                          {ch},
                                          [client, &io_ctx](const std::string &c, const std::string &p)
                                          {
                                              // 收摊后 pump 可能还在读这一轮：宣告收摊就不该再叫业务钩子
                                              if (client->isclose)
                                                  return;
                                              if (client->is_coroutine_)
                                              {
                                                  asio::co_spawn(io_ctx, [client, c, p]() -> asio::awaitable<void>
                                                                 {
                                                                        try
                                                                        {
                                                                            co_await client->async_on_message(c, p);
                                                                        }
                                                                        catch (...)
                                                                        {
                                                                            resident_hook_failed("redis_subpub.async_on_message",
                                                                                                    std::current_exception(), false);
                                                                        }
                                                                        co_return; },
                                                                 asio::detached);
                                              }
                                              else if (!post_conn_step("redis_pubsub.on_message",
                                                                       [client, c, p]
                                                                       {
                                                                           try
                                                                           {
                                                                               client->on_message(c, p);
                                                                           }
                                                                           catch (...)
                                                                           {
                                                                               resident_hook_failed("redis_pubsub.on_message",
                                                                                                    std::current_exception(),
                                                                                                    false);
                                                                           }
                                                                       }))
                                              {
                                                  resident_hook_failed("redis_pubsub.on_message", nullptr, true);
                                              }
                                          }); },
                                    asio::use_awaitable);
        }
        for (auto &pat : client->patterns())
        {
            if (client->isclose)
                break;
            co_await asio::co_spawn(sub->strand(), [&]() -> asio::awaitable<bool>
                                    { co_return co_await sub->async_psubscribe(
                                          pat,
                                          [client, &io_ctx](const std::string &pt,
                                                            const std::string &c,
                                                            const std::string &p)
                                          {
                                              // 同 channel 回调：收摊后 pump 可能还在读这一轮
                                              if (client->isclose)
                                                  return;
                                              if (client->is_coroutine_)
                                              {
                                                  asio::co_spawn(
                                                      io_ctx,
                                                      [client, pt, c, p]() -> asio::awaitable<void>
                                                      {
                                        try
                                        {
                                            co_await client->async_on_pmessage(pt, c, p);
                                        }
                                        catch (...)
                                        {
                                            resident_hook_failed("redis_subpub.async_on_pmessage",
                                                                 std::current_exception(), false);
                                        }
                                        co_return; },
                                                      asio::detached);
                                              }
                                              else if (!post_conn_step(
                                                           "redis_pubsub.on_pmessage",
                                                           [client, pt, c, p]
                                                           {
                                                               try
                                                               {
                                                                   client->on_pmessage(pt, c, p);
                                                               }
                                                               catch (...)
                                                               {
                                                                   resident_hook_failed("redis_pubsub.on_pmessage",
                                                                                        std::current_exception(),
                                                                                        false);
                                                               }
                                                           }))
                                              {
                                                  resident_hook_failed("redis_pubsub.on_pmessage", nullptr, true);
                                              }
                                          }); },
                                    asio::use_awaitable);
        }

        if (client->isclose)
        {
            // 收摊也要把订阅句柄停掉并交回：只 break 的话 pump 还在读，
            // 一个已宣告收摊的客户端会继续被派发消息，订阅对象和 fd 都不释放。
            sub->stop();
            client->set_active_sub(nullptr);
            break;
        }
        client->sub_state_.store(pz::redis::subscriber_state::subscribed);
        retry_sec = 3;// ✅ 连上了 → 重置退避
        fprintf(stderr, "[redis_subpub] %s: subscribed OK, retry reset to 3s\n", client->section_name().c_str());
        if (client->is_coroutine_)
            co_await co_resident_hook_void("redis_subpub.async_on_subscribe_ok", client->async_on_subscribe_ok());
        else
            co_await co_sync_hook_void("redis_subpub.on_subscribe_ok", [client]
                                       { client->on_subscribe_ok(); },
                                       nullptr);

        // 等 pump 退出（200ms 轮询 state 或业务置 isclose）
        while (sub->state() != pz::redis::subscriber_state::stopped && !client->isclose)
        {
            asio::steady_timer t(io_ctx, std::chrono::milliseconds(200));
            co_await t.async_wait(asio::use_awaitable);
        }
        client->sub_state_.store(pz::redis::subscriber_state::stopped);
        if (!client->isclose)
        {
            if (client->is_coroutine_)
                co_await co_resident_hook_void("redis_subpub.async_on_disconnect", client->async_on_disconnect());
            else
                co_await co_sync_hook_void("redis_subpub.on_disconnect", [client]
                                           { client->on_disconnect(); },
                                           nullptr);
        }
        // 钩子跑完再交回订阅句柄：断连回调里业务还能读这一轮的订阅者
        sub->stop();
        client->set_active_sub(nullptr);
        if (client->isclose)
            break;
        auto wait = backoff();
        fprintf(stderr, "[redis_subpub] %s: pump exit -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
        asio::steady_timer t(io_ctx, wait);
        co_await t.async_wait(asio::use_awaitable);
    }
    client->sub_state_.store(pz::redis::subscriber_state::stopped);
    co_return;
}
#endif

#ifdef ENABLE_WEBSOCKETS_CLIENT
asio::awaitable<void> httpserver::async_ws_subpub_loop(
    std::shared_ptr<http::ws_subpub_client> client)
{
    auto &io_ctx  = *this->io_context;
    int retry_sec = 3;
    auto backoff  = [&retry_sec]() -> std::chrono::seconds
    {
        auto v = std::chrono::seconds(retry_sec);
        if (retry_sec < 12)
            retry_sec += 3;
        return v;
    };

    while (!client->isclose)
    {
        // 1. 取配置
        auto sec = http::get_websockets_config().get(client->section_name());
        if (!sec)
        {
            auto wait = backoff();
            fprintf(stderr, "[ws_subpub] %s: no section -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }
        auto &cfg = *sec;

        // 2. 创建 websocket_client
        auto ws = std::make_shared<http::websocket_client>();
        ws->set_host(cfg.host);
        ws->set_port(cfg.port);
        ws->set_url(cfg.url);
        ws->strand_ = asio::make_strand(io_ctx);
        ws->timeout(cfg.timeout_sec);
        // 常驻连接交给看护线程的 dur 托管分支：dur_time_loop_fun 非空且 durtime > 0 时，
        // 看护线程那一拍只发心跳、不做超时检查。
        // 不这么写的话，pump 正 parked 在读上、链路空闲到期限就被在看护线程上 close_connect()。
        // 注：看护线程 1 拍 = 250ms，这里的 durtime 是它的拍数；业务侧 durtime 是 1s 一拍，两者不同单位。
        ws->durtime           = client->durtime > 0 ? client->durtime : 8;
        ws->dur_time_loop_fun = [](std::shared_ptr<http::websocket_client> s)
        { s->reset_timeout(); };
        // 自定义 header（格式: "Key1: Val1\r\nKey2: Val2" 或 "Key1: Val1;Key2: Val2"）
        // 配置层 header
        if (!cfg.header.empty())
            ws->add_headers(cfg.header);
        // 业务侧 virtual add_headers() 返回的字符串
        auto biz_hdrs = client->add_headers();
        if (!biz_hdrs.empty())
            ws->add_headers(biz_hdrs);
        // 业务侧构造时 add_header()/add_headers() 灌的 vector（最高优先级）
        for (auto &[n, v] : client->user_headers_)
            ws->set_header(n, v);
        client->io_ctx = &io_ctx;

        // 3. async_connect + handshake
        if (!co_await ws->async_connect())
        {
            auto wait = backoff();
            fprintf(stderr, "[ws_subpub] %s: async_connect fail err='%s' -> wait %lld\n", client->section_name().c_str(), ws->error_msg.c_str(), (long long)wait.count());
            if (client->is_coroutine_)
                co_await co_resident_hook_void("ws_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("ws_subpub.on_close(connect fail)", [client]
                                           { client->on_close(); },
                                           nullptr);
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }

        // 连上了才把连接交给业务：async_connect 里还在 reset()/重建 sock，
        // 提前赋值等于让业务线程和这条协程同时读写同一个 shared_ptr 和半个连接对象。
        client->set_conn(ws);

        retry_sec = 3;
        fprintf(stderr, "[ws_subpub] %s: connected %s:%u%s\n", client->section_name().c_str(), cfg.host.c_str(), cfg.port, cfg.url.c_str());

        // 4. on_open
        if (client->is_coroutine_)
            co_await co_resident_hook_void("ws_subpub.async_on_open", client->async_on_open());
        else
            co_await co_sync_hook_void("ws_subpub.on_open", [client]
                                       { client->on_open(); },
                                       nullptr);

        // 5. pump async_text_read / async_data_read 循环
        //    async_text_read() 完成时返回消息首帧 opcode，错误/EOF 返回 0；
        //    存活判定看 iserror（ready_state 是历史字段，全树没有人写过非 0）
        while (!client->isclose && !ws->iserror)
        {
            std::string buf;
            auto n = co_await ws->async_text_read();
            if (n == 0)
                break;// 对端关了

            bool is_binary = (ws->recv_data.opcode == 0x02);// RFC 6455 opcode 2 = binary
            auto payload   = std::move(ws->recv_data.content);

            if (client->is_coroutine_)
            {
                asio::co_spawn(io_ctx, [client, payload = std::move(payload), is_binary]() -> asio::awaitable<void>
                               {
                        try
                        {
                            co_await client->async_on_message(payload, is_binary);
                        }
                        catch (...)
                        {
                            resident_hook_failed("ws_subpub.async_on_message",
                                                 std::current_exception(), false);
                        }
                        co_return; },
                               asio::detached);
            }
            else if (!post_conn_step("ws_subpub.on_message",
                                     [client, payload = std::move(payload), is_binary]
                                     {
                                         try
                                         {
                                             client->on_message(payload, is_binary);
                                         }
                                         catch (...)
                                         {
                                             resident_hook_failed("ws_subpub.on_message",
                                                                  std::current_exception(),
                                                                  false);
                                         }
                                     }))
            {
                // 池没接单：这一帧整条丢掉（threadpool 里已经计数），业务侧完全看不出少了一条
                resident_hook_failed("ws_subpub.on_message", nullptr, true);
            }
        }

        // 6. 断连 → 钩子（还能读这一轮连接）→ 清 → backoff → 重连
        if (!client->isclose)
        {
            if (client->is_coroutine_)
                co_await co_resident_hook_void("ws_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("ws_subpub.on_close", [client]
                                           { client->on_close(); },
                                           nullptr);
        }
        // 先关连接再交回句柄，对齐 sock / mqtt 侧的收摊顺序：只清槽位的话这一轮的
        // websocket_client 要等出了循环、析构函数里才关，中间还隔着一轮退避。
        ws->close_connect();
        client->set_conn(nullptr);
        if (client->isclose)
            break;
        auto wait = backoff();
        fprintf(stderr, "[ws_subpub] %s: pump exit -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
        asio::steady_timer t(io_ctx, wait);
        co_await t.async_wait(asio::use_awaitable);
    }
    co_return;
}
#endif

#ifdef ENABLE_SOCKETS_CLIENT
asio::awaitable<void> httpserver::async_sock_subpub_loop(
    std::shared_ptr<http::sock_subpub_client> client)
{
    auto &io_ctx  = *this->io_context;
    int retry_sec = 3;
    auto backoff  = [&retry_sec]() -> std::chrono::seconds
    {
        auto v = std::chrono::seconds(retry_sec);
        if (retry_sec < 12)
            retry_sec += 3;
        return v;
    };

    while (!client->isclose)
    {
        // 1. 取配置
        auto sec = http::get_sockets_config().get(client->section_name());
        if (!sec)
        {
            auto wait = backoff();
            fprintf(stderr, "[sock_subpub] %s: no section -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }
        auto &cfg = *sec;

        // 2. 创建 socket_client（裸 TCP）
        auto sock = std::make_shared<http::socket_client>();
        sock->set_host(cfg.host);
        sock->set_port(cfg.port);
        sock->set_url(cfg.url);
        sock->timeout(cfg.timeout_sec);
        // 同 ws 侧：看护线程 1 拍 = 250ms，业务侧 durtime 是 1s 一拍，单位不同但都只做"拍频分频"。
        // 裸 TCP 的 socket 列表没有 timeout==0 豁免，不托管心跳就一定被 idle-kill。
        sock->durtime           = client->durtime > 0 ? client->durtime : 8;
        sock->dur_time_loop_fun = [](std::shared_ptr<http::socket_client> s)
        { s->reset_timeout(); };
        client->io_ctx = &io_ctx;

        // 3. async_tcp_connect（裸 TCP，发 "tcp url\n\n"，不走 HTTP header）
        //    注: socket_client::set_header() 仅在 async_connect()（HTTP 模式）里用
        //        async_tcp_connect() 是纯 TCP，不发 HTTP header，所以跳过 header 注入
        if (!co_await sock->async_tcp_connect())
        {
            auto wait = backoff();
            fprintf(stderr, "[sock_subpub] %s: async_tcp_connect fail err='%s' -> wait %lld\n", client->section_name().c_str(), sock->error_msg.c_str(), (long long)wait.count());
            if (client->is_coroutine_)
                co_await co_resident_hook_void("sock_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("sock_subpub.on_close(connect fail)", [client]
                                           { client->on_close(); },
                                           nullptr);
            sock->close_connect();
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }

        // 连上了才交给业务，理由同 ws 侧（async_tcp_connect 还在动 sock 成员）
        client->set_conn(sock);

        retry_sec = 3;
        fprintf(stderr, "[sock_subpub] %s: connected %s:%u%s (bare TCP)\n", client->section_name().c_str(), cfg.host.c_str(), cfg.port, cfg.url.c_str());

        // 4. on_open
        if (client->is_coroutine_)
            co_await co_resident_hook_void("sock_subpub.async_on_open", client->async_on_open());
        else
            co_await co_sync_hook_void("sock_subpub.on_open", [client]
                                       { client->on_open(); },
                                       nullptr);

        // 5. pump async_read 循环（裸 TCP 原始字节，无 frame）
        std::string read_buf(4096, '\0');
        while (!client->isclose && !sock->iserror)
        {
            auto n = co_await sock->async_read(read_buf);
            if (n == 0)
                break;// 对端关了
            auto payload = std::string_view(read_buf.data(), n);

            if (client->is_coroutine_)
            {
                asio::co_spawn(io_ctx, [client, payload = std::string(payload)]() -> asio::awaitable<void>
                               {
                        try
                        {
                            co_await client->async_on_message(payload);
                        }
                        catch (...)
                        {
                            resident_hook_failed("sock_subpub.async_on_message",
                                                 std::current_exception(), false);
                        }
                        co_return; },
                               asio::detached);
            }
            else if (!post_conn_step("sock_subpub.on_message",
                                     [client, payload = std::string(payload)]
                                     {
                                         try
                                         {
                                             client->on_message(payload);
                                         }
                                         catch (...)
                                         {
                                             resident_hook_failed("sock_subpub.on_message",
                                                                  std::current_exception(),
                                                                  false);
                                         }
                                     }))
            {
                resident_hook_failed("sock_subpub.on_message", nullptr, true);
            }
        }

        // 6. 断连 → 钩子（还能读这一轮连接）→ 关 → 清 → backoff → 重连
        if (!client->isclose)
        {
            if (client->is_coroutine_)
                co_await co_resident_hook_void("sock_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("sock_subpub.on_close", [client]
                                           { client->on_close(); },
                                           nullptr);
        }
        sock->close_connect();
        client->set_conn(nullptr);
        if (client->isclose)
            break;
        auto wait = backoff();
        fprintf(stderr, "[sock_subpub] %s: pump exit -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
        asio::steady_timer t(io_ctx, wait);
        co_await t.async_wait(asio::use_awaitable);
    }
    co_return;
}
#endif

#ifdef ENABLE_MQTT_CLIENT
asio::awaitable<void> httpserver::async_mqtt_subpub_loop(
    std::shared_ptr<http::mqtt_subpub_client> client)
{
    auto &io_ctx  = *this->io_context;
    int retry_sec = 3;
    auto backoff  = [&retry_sec]() -> std::chrono::seconds
    {
        auto v = std::chrono::seconds(retry_sec);
        if (retry_sec < 12)
            retry_sec += 3;
        return v;
    };

    while (!client->isclose)
    {
        // 1. 取配置
        auto sec = http::get_mqtt_config().get(client->section_name());
        if (!sec)
        {
            auto wait = backoff();
            fprintf(stderr, "[mqtt_subpub] %s: no section -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }
        auto &cfg = *sec;

        // 2. 创建 mqtt_client（出站 broker 连接）
        auto mqc         = std::make_shared<http::mqtt_client>(io_ctx, io_ctx);
        mqc->server_ioc_ = &io_ctx;
        mqc->timeout(cfg.timeout_sec);
        mqc->set_host(cfg.host);
        mqc->set_port(cfg.port);

        // 构造 CONNECT 参数
        http::mqtt_client_config_t mqtt_cfg;
        mqtt_cfg.client_id = cfg.clientid.empty() ? "mqtt_subpub_client" : cfg.clientid;
        mqtt_cfg.username  = cfg.username;
        mqtt_cfg.password  = cfg.password;
        mqtt_cfg.keepalive = cfg.keepalive;
        mqc->set_config(mqtt_cfg);

        client->io_ctx = &io_ctx;

        // 3. 注册回调：mqtt_client 收 PUBLISH 时派发业务钩子
        auto self               = client;
        mqc->async_run_loop_fun = [self, &io_ctx]([[maybe_unused]] std::shared_ptr<http::mqtt_client> s,
                                                  const http::mqtt_recv_packet_t &pkt)
            -> asio::awaitable<void>
        {
            if (self->isclose)
                co_return;
            if (self->is_coroutine_)
            {
                asio::co_spawn(io_ctx, [self, topic = pkt.topic, payload = pkt.payload, qos = pkt.qos]() -> asio::awaitable<void>
                               {
                        try
                        {
                            co_await self->async_on_message(topic, payload, qos);
                        }
                        catch (...)
                        {
                            resident_hook_failed("mqtt_subpub.async_on_message",
                                                 std::current_exception(), false);
                        }
                        co_return; },
                               asio::detached);
            }
            else if (!post_conn_step("mqtt_subpub.on_message",
                                     [self, topic = pkt.topic, payload = pkt.payload, qos = pkt.qos]
                                     {
                                         try
                                         {
                                             self->on_message(topic, payload, qos);
                                         }
                                         catch (...)
                                         {
                                             resident_hook_failed("mqtt_subpub.on_message",
                                                                  std::current_exception(),
                                                                  false);
                                         }
                                     }))
            {
                resident_hook_failed("mqtt_subpub.on_message", nullptr, true);
            }
            co_return;
        };

        // 4. async_tcp_connect + async_mqtt_connect（发 CONNECT → 等 CONNACK → 启 run_loop）
        if (!co_await mqc->async_tcp_connect())
        {
            auto wait = backoff();
            fprintf(stderr, "[mqtt_subpub] %s: async_tcp_connect fail err='%s' -> wait %lld\n", client->section_name().c_str(), mqc->error_msg.c_str(), (long long)wait.count());
            if (client->is_coroutine_)
                co_await co_resident_hook_void("mqtt_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("mqtt_subpub.on_close(connect fail)", [client]
                                           { client->on_close(); },
                                           nullptr);
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }
        if (!co_await mqc->async_mqtt_connect())
        {
            auto wait = backoff();
            fprintf(stderr, "[mqtt_subpub] %s: async_mqtt_connect fail err='%s' -> wait %lld\n", client->section_name().c_str(), mqc->error_msg.c_str(), (long long)wait.count());
            if (client->is_coroutine_)
                co_await co_resident_hook_void("mqtt_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("mqtt_subpub.on_close(connect fail)", [client]
                                           { client->on_close(); },
                                           nullptr);
            mqc->close_connect();
            asio::steady_timer t(io_ctx, wait);
            co_await t.async_wait(asio::use_awaitable);
            continue;
        }

        // 连上了才交给业务，理由同 ws/sock 侧
        client->set_conn(mqc);

        retry_sec = 3;
        fprintf(stderr, "[mqtt_subpub] %s: connected %s:%u (clientid=%s)\n", client->section_name().c_str(), cfg.host.c_str(), cfg.port, mqtt_cfg.client_id.c_str());

        // 5. on_open（业务可在此 subscribe）
        if (client->is_coroutine_)
            co_await co_resident_hook_void("mqtt_subpub.async_on_open", client->async_on_open());
        else
            co_await co_sync_hook_void("mqtt_subpub.on_open", [client]
                                       { client->on_open(); },
                                       nullptr);

        // 6. 等待连接断开：mqtt_client 的 run_loop 在 strand_ 上持续读包，
        //    我们在这里只需要周期性检查 iserror / connected_。
        //    run_loop_alive_ 是 atomic，断链时会置 false。
        while (!client->isclose && !mqc->iserror && mqc->run_loop_alive_)
        {
            asio::steady_timer t(io_ctx, std::chrono::milliseconds(500));
            co_await t.async_wait(asio::use_awaitable);
        }

        // 7. 断连 → 钩子 → 关 → 清 → backoff → 重连
        if (!client->isclose)
        {
            if (client->is_coroutine_)
                co_await co_resident_hook_void("mqtt_subpub.async_on_close", client->async_on_close());
            else
                co_await co_sync_hook_void("mqtt_subpub.on_close", [client]
                                           { client->on_close(); },
                                           nullptr);
        }
        mqc->close_connect();
        client->set_conn(nullptr);
        if (client->isclose)
            break;
        auto wait = backoff();
        fprintf(stderr, "[mqtt_subpub] %s: disconnected -> wait %lld\n", client->section_name().c_str(), (long long)wait.count());
        asio::steady_timer t(io_ctx, wait);
        co_await t.async_wait(asio::use_awaitable);
    }
    co_return;
}
#endif

// ========== 限速入口辅助函数 ==========
// 60 秒流量窗口：返回"最近约 60 秒进来多少连接"。分桶是每条调用线程各自一份（业务
// worker 各一份），格子只有一个所有者，所以不需要锁也不需要原子访问；桶里拍的是全局 total_count，
// 因此两份窗口量的是同一股总流量，不会各自只看到自己那个端口。
// 桶按 秒 % 60 寻址，每桶记该秒拍到的快照；基线取"下一个要被覆盖的桶"（当前桶正在写，不能用）。
// 秒级粒度，差一秒不影响判定：限速本来就是平滑放行，不是精确配额。
unsigned int httpserver::update_minute_count(unsigned int sp_time)
{
    unsigned int now_total = total_count.load(std::memory_order_relaxed);

    static thread_local unsigned int win_sec[60]   = {};// 桶里记录的秒值，0 表示这个桶从没写过
    static thread_local unsigned int win_total[60] = {};// 该秒的 total_count 快照
    static thread_local unsigned int win_last_sec  = 0; // 上一次采样到第几秒，用来找需要补写的空桶

    unsigned int last = win_last_sec;
    if (last != sp_time)
    {
        // 空秒补的是"这一次拍到的快照"：这条线程自己的秒里 total_count 不会变，但对面端口在那些
        // 空秒里接进来的连接已经算进 now_total 了 ⇒ 补出来的基线偏新，算出的 cnt 偏小（偏松）。
        // 这条线程密到每秒都接得到时，补的就是精确值。
        // last == 0 说明这条线程还没采样过，只写当前这一格，不能从秒值 0 一路补过来
        unsigned int from = (last == 0) ? sp_time : last + 1;
        if (sp_time - from > 59)
        {
            from = sp_time - 59;// 长时间空闲或时钟跳变：整个环 60 桶全刷成当前快照，更早的秒本来就该出窗
        }
        for (unsigned int s = from; s <= sp_time; ++s)
        {
            unsigned int i = s % 60;
            win_total[i]   = now_total;
            win_sec[i]     = s;
        }
        win_last_sec = sp_time;
    }

    unsigned int oldidx  = (sp_time + 1) % 60;
    unsigned int old_sec = win_sec[oldidx];

    unsigned int base;
    if (old_sec != 0)
    {
        // 这一格的秒值只可能由本线程自己写进去，必然落在 [sp_time-59, sp_time] 里，不用再判范围
        base = win_total[oldidx];
    }
    else
    {
        // 走到这里说明这一格从没写过（进程刚起来，或这条线程刚接第一两条），这时算的是自启动累计，
        // 所以启动阶段正好放行 rate_limit_new_wait_num 个连接，之后才开始排队。
        base = 0;
    }

    // 时钟回拨会让 now_total 不大于 base，直接算 0（= 放行）
    unsigned int has_save_link_count = (now_total > base) ? (now_total - base) : 0;
    http2_minute_count.store(has_save_link_count, std::memory_order_relaxed);
    return has_save_link_count;
}

// 按当前负载百分比算放行率：has_save_link_count ∈ [lo=300, hi=600] → pct ∈ [0,100] → rate ∈ [num1=20, num2=5]
// 线性从Level1到Level2递减
void httpserver::compute_rate_from_load(unsigned int has_save_link_count)
{
    unsigned int lo   = rate_limit_new_wait_num.load();
    unsigned int hi   = rate_limit_accept_wait_num.load();
    unsigned int span = (hi > lo) ? (hi - lo) : 1;
    unsigned int pct  = (has_save_link_count > hi) ? 100 : (has_save_link_count > lo) ? (uint64_t)(has_save_link_count - lo) * 100 / span :
                                                                                        0;
    unsigned int num1 = rate_limit_second_num1.load();
    unsigned int num2 = rate_limit_second_num2.load();
    unsigned int r    = num1 - (num1 - num2) * pct / 100;
    rate_limit_second_time_num.store(r);
}

// 被限速连接入队：跟踪表 + 限速队列 + 叫醒 ratelimiter
void httpserver::enqueue_rate_limited(std::shared_ptr<client_session> peer)
{
    std::unique_lock<std::mutex> lk(socket_session_lists_mutex);
    socket_session_lists.push_back(std::weak_ptr<client_session>(peer));
    socket_session_wait_rate.push_back(peer);
    lk.unlock();
    rate_queue_count.fetch_add(1, std::memory_order_relaxed);
    rate_limited_count.fetch_add(1, std::memory_order_relaxed);
    rate_limit_condition.notify_one();
}

// ========== 限速线程 ==========
// 双层循环：外循环 5s wait_for（省电），内循环 200ms slot 高频放行
void httpserver::ratelimiter()
{
    unsigned int per_sec_passed  = 0;
    unsigned int per_slot_passed = 0;
    unsigned int pass_per_slot   = 0;
    unsigned int total_passed_5s = 0;
    unsigned int slot_frac_acc   = 0;// 整数累积，单位 1/1000

    auto last_sec_tp  = std::chrono::steady_clock::now();
    auto last_log_tp  = last_sec_tp;
    auto last_slot_tp = last_sec_tp;

    std::unique_lock<std::mutex> lk(rate_limit_mutex);

    unsigned int limited_base = rate_limited_count.load(std::memory_order_relaxed);
    unsigned int expired_base = rate_expired_count.load(std::memory_order_relaxed);

    // 队列排空之后不再有这一拍，所以统计块放内循环里：风暴持续期间照样 5 秒一条。
    // force=true 用于排空那一刻收尾，把这一批放行数记掉。
    auto flush_rate_log = [&](bool force)
    {
        auto now = std::chrono::steady_clock::now();
        if (!force && now - last_log_tp < std::chrono::seconds(5))
        {
            return;
        }
        last_log_tp = now;

        unsigned int qsz;
        {
            std::unique_lock<std::mutex> lk2(socket_session_lists_mutex);
            qsz = (unsigned int)socket_session_wait_rate.size();
        }
        unsigned int limited_now   = rate_limited_count.load(std::memory_order_relaxed);
        unsigned int limited_delta = limited_now - limited_base;
        limited_base               = limited_now;
        unsigned int expired_now   = rate_expired_count.load(std::memory_order_relaxed);
        unsigned int expired_delta = expired_now - expired_base;
        expired_base               = expired_now;

        if (qsz > 0 || total_passed_5s > 0 || limited_delta > 0)
        {
            std::string logtemp = "ratelimiter: queue=";
            logtemp.append(std::to_string(qsz));
            logtemp.append(" passed_5s=");
            logtemp.append(std::to_string(total_passed_5s));
            logtemp.append(" limited_5s=");
            logtemp.append(std::to_string(limited_delta));
            logtemp.append(" expired_5s=");
            logtemp.append(std::to_string(expired_delta));
            logtemp.append(" rate=");
            logtemp.append(std::to_string(rate_limit_second_time_num.load()));
            logtemp.append("\n");
            std::unique_lock<std::mutex> lk3(log_mutex);
            error_loglist.emplace_back(logtemp);
            lk3.unlock();
        }
        total_passed_5s = 0;
    };

    while (!isstop)
    {
        rate_limit_condition.wait_for(lk, std::chrono::seconds(5), [this]
                                      { return isstop || rate_queue_count.load(std::memory_order_relaxed) > 0; });
        if (isstop)
            break;

        // ===== 内循环：200ms slot 放行，队空回外循环 =====
        while (!isstop)
        {
            auto inow = std::chrono::steady_clock::now();

            if (inow - last_slot_tp >= std::chrono::milliseconds(200))
            {
                auto elapsed_ms = (unsigned int)std::chrono::duration_cast<std::chrono::milliseconds>(
                                      inow - last_slot_tp)
                                      .count();
                last_slot_tp    = inow;
                per_slot_passed = 0;

                if (inow - last_sec_tp >= std::chrono::seconds(1))
                {
                    last_sec_tp    = inow;
                    per_sec_passed = 0;
                }

                // 整数累积：按实际流逝时间加 rate*elapsed_ms，够 1000 放 1 个
                unsigned int cur_rate = rate_limit_second_time_num.load();
                slot_frac_acc += cur_rate * elapsed_ms;
                pass_per_slot = slot_frac_acc / 1000;
                slot_frac_acc %= 1000;
            }

            bool did_pass = false;
            while (per_slot_passed < pass_per_slot &&
                   per_sec_passed < rate_limit_second_time_num.load())
            {
                std::shared_ptr<client_session> peer = nullptr;
                {
                    std::unique_lock<std::mutex> lk2(socket_session_lists_mutex);
                    if (socket_session_wait_rate.empty())
                        break;
                    peer = std::move(socket_session_wait_rate.front());
                    socket_session_wait_rate.pop_front();
                }
                if (!peer)
                    break;
                rate_queue_count.fetch_sub(1, std::memory_order_relaxed);

                // 排队期间没人刷新 time_limit（accept 时设的是 16 秒租约），过期只记一笔账，放行行为不变。
                // 真正关掉它的是 httpwatch 的 idle 清扫：够格时刻 = 租约到期 + clean_cron_time_ago + 60，
                // 未配 clean_cron 时那项为 0（即 accept 后 76 秒）。这条清扫约 305 秒一趟，每趟只扫名单
                // 里一段随机区间，所以实际关闭通常晚于够格时刻；hard_kill_old_link 会在那同一趟里补一次
                // 180 秒全量走查，内存超 75% 另有约 10 秒一趟的 180 秒全量走查（不经随机区间）。
                // Queued peers get no time_limit refresh (accept sets a 16s lease); an expired one is only
                // counted here and still co_spawns. httpwatch's idle sweep is what closes it, eligible at
                // lease + clean_cron_time_ago + 60 — that term is 0 when clean_cron is unset, i.e. 76s
                // after accept. That sweep runs about every 305s and each pass covers only a random slice
                // of the list, so closing usually lags eligibility; hard_kill_old_link adds a full 180s
                // walk to that same pass, and memory over 75% runs its own full 180s walk every ~10s.
                if (peer->time_limit.load() < timeid())
                {
                    rate_expired_count.fetch_add(1, std::memory_order_relaxed);
                }

                if (peer->isssl)
                    asio::co_spawn(peer->strand_, [peer, this]() mutable
                                   { return sslhandshake(peer); },
                                   asio::detached);
                else
                    asio::co_spawn(peer->strand_, [peer, this]() mutable
                                   { return clientpeerfun(peer, false); },
                                   asio::detached);

                per_slot_passed++;
                per_sec_passed++;
                total_passed_5s++;
                did_pass = true;
            }

            bool queue_empty = false;
            {
                std::unique_lock<std::mutex> lk2(socket_session_lists_mutex);
                queue_empty = socket_session_wait_rate.empty();
            }
            if (queue_empty)
            {
                flush_rate_log(true);
                break;
            }
            flush_rate_log(false);

            if (!did_pass)
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
}
namespace
{
struct accept_count_guard
{
    explicit accept_count_guard(std::atomic_uint &count) : count_(count)
    {
        count_.fetch_add(1, std::memory_order_relaxed);
    }
    ~accept_count_guard()
    {
        if (active_)
        {
            count_.fetch_sub(1, std::memory_order_relaxed);
        }
    }
    void release() { active_ = false; }
    accept_count_guard(const accept_count_guard &) = delete;
    accept_count_guard &operator=(const accept_count_guard &) = delete;

  private:
    std::atomic_uint &count_;
    bool active_ = true;
};
} // namespace

void httpserver::setupAcceptor(asio::ip::tcp::acceptor &acceptor,
                               unsigned short port, bool ipv6, const char *tag)
{
    asio::error_code ec;
    asio::ip::tcp::endpoint endpoint;
    if (ipv6)
    {
        endpoint = asio::ip::tcp::endpoint(asio::ip::tcp::v6(), port);
        acceptor.open(endpoint.protocol(), ec);
        if (!ec)
            acceptor.set_option(asio::ip::v6_only(false), ec);
    }
    else
    {
        endpoint = asio::ip::tcp::endpoint(asio::ip::tcp::v4(), port);
        acceptor.open(endpoint.protocol(), ec);
    }

    auto fail = [&]()
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::string("acceptor listen ") + tag + " error " + ec.message());
        lock.unlock();
        DEBUG_LOG("Acceptor listen %s error:%s", tag, ec.message().c_str());
        std::exit(1);
    };
    if (ec)
        fail();

    acceptor.set_option(asio::ip::tcp::acceptor::reuse_address(true), ec);
    if (ec)
        fail();
    acceptor.set_option(asio::ip::tcp::no_delay(true), ec);
    if (ec)
        fail();
#if (defined(unix) || defined(__unix) || defined(__unix__) || defined(__APPLE__)) && !defined(__CYGWIN__)
    typedef asio::detail::socket_option::boolean<SOL_SOCKET, SO_REUSEPORT> reuse_port;
    acceptor.set_option(reuse_port(true), ec);
    if (ec)
        fail();
#endif

    acceptor.bind(endpoint, ec);
    if (!ec)
        acceptor.listen(asio::socket_base::max_listen_connections, ec);
    if (ec)
        fail();
}

asio::ssl::context httpserver::make_ssl_context()
{
    serverconfig &sysconfigpath = getserversysconfig();
    asio::ssl::context context_(asio::ssl::context::sslv23);
    context_.set_options(asio::ssl::context::default_workarounds | asio::ssl::context::no_sslv2 |
                         asio::ssl::context::single_dh_use);
    context_.set_password_callback(std::bind(get_password));

    SSL_CTX_set_mode(context_.native_handle(), SSL_MODE_AUTO_RETRY);
    try
    {
        context_.use_certificate_chain_file(sysconfigpath.ssl_chain_file());
        context_.use_private_key_file(sysconfigpath.ssl_key_file(), asio::ssl::context::pem);
        context_.use_tmp_dh_file(sysconfigpath.ssl_dh_file());
        context_.use_certificate_file(sysconfigpath.ssl_chain_crt_file(), asio::ssl::context::pem);
    }
    catch (std::exception &e)
    {
        DEBUG_LOG("Chain file error:%s", e.what());
    }
    SSL_CTX_set_tlsext_servername_callback(context_.native_handle(), serverNameCallback);

    auto ssl_opts = (SSL_OP_ALL & ~SSL_OP_DONT_INSERT_EMPTY_FRAGMENTS) | SSL_OP_NO_SSLv2 | SSL_OP_NO_SSLv3 |
                    SSL_OP_NO_COMPRESSION | SSL_OP_NO_SESSION_RESUMPTION_ON_RENEGOTIATION |
                    SSL_OP_SINGLE_ECDH_USE | SSL_OP_NO_TICKET | SSL_OP_CIPHER_SERVER_PREFERENCE;
    SSL_CTX_set_options(context_.native_handle(), ssl_opts);
    SSL_CTX_set_mode(context_.native_handle(), SSL_MODE_RELEASE_BUFFERS);

    if (SSL_CTX_set_cipher_list(context_.native_handle(), DEFAULT_CIPHER_LIST) == 0)
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(ERR_error_string(ERR_get_error(), nullptr));
    }

    const char *protos = HTTP2_H2_ALPN HTTP1_NPN;
    SSL_CTX_set_alpn_protos(context_.native_handle(),
                            (const unsigned char *)protos,
                            sizeof(HTTP2_H2_ALPN HTTP1_NPN) - 1);
    SSL_CTX_set_next_protos_advertised_cb(context_.native_handle(), next_proto_cb, (void *)HTTP2_H2H1_STR);
    unsigned long long temp_domain = 0;
    SSL_CTX_set_alpn_select_cb(context_.native_handle(), alpn_cb, (void *)temp_domain);
    sysconfigpath.enable_ocsp_stapling(context_.native_handle());
    return context_;
}

asio::awaitable<void> httpserver::acceptDispatch(
    std::shared_ptr<client_session> peer_session, bool isssl)
{
    try
    {
        if (isstop || peer_session->isclose)
            co_return;

        if (isssl)
            peer_session->sslsocket->lowest_layer().set_option(asio::ip::tcp::no_delay(true));
        else
            peer_session->socket->set_option(asio::ip::tcp::no_delay(true));

if(log_enable)
{
        // 压测档没有任何读取点：访问日志、限流、错误归属都在 #ifndef BENCHMARK 内，
        // 这里每连接付一次 getpeername + inet_ntop + string 分配却没人消费。
        peer_session->getremoteip();
        if (peer_session->isclose)
            co_return;
        peer_session->getremoteport();
        if (peer_session->isclose)
            co_return;
}

        peer_session->time_begin = timeid();
        accept_count_guard count_guard(isssl ? total_http2_count : total_http1_count);

if(rate_limit_status)
{
        unsigned int has_save_link_count = update_minute_count(peer_session->time_begin);
        if (has_save_link_count > rate_limit_new_wait_num.load() &&
            live_link_count.load() > rate_limit_new_wait_num.load())
        {
            compute_rate_from_load(has_save_link_count);
            enqueue_rate_limited(peer_session);
            count_guard.release();
            co_return;
        }

        {
            std::lock_guard<std::mutex> lock(socket_session_lists_mutex);
            socket_session_lists.push_back(peer_session);
        }
}

        count_guard.release();
        if (isssl)
            co_await sslhandshake(peer_session);
        else
            co_await clientpeerfun(peer_session, false);
    }
    catch (const std::exception &e)
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::string("acceptDispatch: ") + e.what() + "\n");
    }
    catch (...)
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back("acceptDispatch unknown exception\n");
    }
}

asio::io_context &httpserver::pick_session_io_context()
{
    const std::size_t index = accept_session_ioc_cursor.fetch_add(1, std::memory_order_relaxed);
    return *io_contexts[index % io_contexts.size()];
}

asio::awaitable<void> httpserver::acceptHttpLoop(
    std::shared_ptr<asio::ip::tcp::acceptor> acceptor)
{
    unsigned int error_count            = 0;
    unsigned int clear_error_count_time = 0;
    unsigned int storm_pause            = 0;
    unsigned int storm_last_pause       = 0;

    for (;;)
    {
        bool need_backoff = false;
        if (isstop)
            co_return;
        try
        {
            auto idx = accept_session_ioc_cursor.fetch_add(1, std::memory_order_relaxed);
            auto slot = idx % io_contexts.size();
            auto &session_ioc = *io_contexts[slot];
            auto peer_session = std::make_shared<client_session>(session_ioc, slot);

            asio::error_code ec;
            auto accepted = co_await acceptor->async_accept(
                peer_session->strand_, asio::redirect_error(asio::use_awaitable, ec));
            if (ec)
            {
                if (isstop || ec == asio::error::operation_aborted || ec == asio::error::bad_descriptor)
                    co_return;

                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back("http async_accept error " + ec.message() + " " +
                                           std::to_string(error_count) + "\n");
                if ((error_count % 6) > 4)
                    hard_kill_old_link = true;
                error_count++;
                if (error_count > 128)
                {
                    hard_kill_old_link = true;
                    if (storm_pause == 0)
                    {
                        if (storm_last_pause >= 30)
                            request_stop();
                        else if (storm_last_pause == 0)
                            storm_pause = 10;
                        else if (storm_last_pause == 10)
                            storm_pause = 20;
                        else
                            storm_pause = 30;
                    }
                }
                if ((clear_error_count_time + CONST_ERROR_COUNT_TIME) < timeid())
                {
                    clear_error_count_time = timeid();
                    error_count = 0;
                }
                need_backoff = true;
            }
            else
            {
                if (isstop)
                    co_return;
                peer_session->socket = std::make_unique<asio::ip::tcp::socket>(std::move(accepted));
                peer_session->isssl = false;
                peer_session->time_limit.store(timeid() + 16);
                asio::co_spawn(peer_session->strand_, acceptDispatch(peer_session, false), asio::detached);
                error_count = 0;
                storm_pause = 0;
                storm_last_pause = 0;
            }
        }
        catch (const std::exception &e)
        {
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back(std::string(e.what()) + " http accept exception\n");
            need_backoff = true;
        }
        catch (...)
        {
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back("http accept catch\n");
            need_backoff = true;
        }
        if (isstop)
            co_return;
        if (need_backoff)
        {
            asio::error_code ignored;
            asio::steady_timer backoff(acceptor->get_executor(),
                                       std::chrono::seconds(storm_pause ? storm_pause : 2));
            co_await backoff.async_wait(asio::redirect_error(asio::use_awaitable, ignored));
            if (storm_pause > 0)
            {
                storm_last_pause = storm_pause;
                storm_pause = 0;
            }
        }
    }
}

asio::awaitable<void> httpserver::acceptHttpsLoop(
    std::shared_ptr<asio::ip::tcp::acceptor> acceptor)
{
    std::unique_ptr<asio::ssl::context> ssl_ctx;
    try
    {
        ssl_ctx = std::make_unique<asio::ssl::context>(make_ssl_context());
    }
    catch (const std::exception &e)
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::string("https ssl context error: ") + e.what() + "\n");
        co_return;
    }
    catch (...)
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back("https ssl context unknown exception\n");
        co_return;
    }

    unsigned int error_count            = 0;
    unsigned int clear_error_count_time = 0;
    unsigned int storm_pause            = 0;
    unsigned int storm_last_pause       = 0;

    for (;;)
    {
        bool need_backoff = false;
        if (isstop)
            co_return;
        try
        {
            auto idx = accept_session_ioc_cursor.fetch_add(1, std::memory_order_relaxed);
            auto slot = idx % io_contexts.size();
            auto &session_ioc = *io_contexts[slot];
            auto peer_session = std::make_shared<client_session>(session_ioc, slot);

            asio::error_code ec;
            auto accepted = co_await acceptor->async_accept(
                peer_session->strand_, asio::redirect_error(asio::use_awaitable, ec));
            if (ec)
            {
                if (isstop || ec == asio::error::operation_aborted || ec == asio::error::bad_descriptor)
                    co_return;

                std::unique_lock<std::mutex> lock(log_mutex);
                error_loglist.emplace_back("https async_accept error " + ec.message() + " " +
                                           std::to_string(error_count) + "\n");
                if ((error_count % 6) > 4)
                    hard_kill_old_link = true;
                error_count++;
                if (error_count > 128)
                {
                    hard_kill_old_link = true;
                    if (storm_pause == 0)
                    {
                        if (storm_last_pause >= 30)
                            request_stop();
                        else if (storm_last_pause == 0)
                            storm_pause = 10;
                        else if (storm_last_pause == 10)
                            storm_pause = 20;
                        else
                            storm_pause = 30;
                    }
                }
                if ((clear_error_count_time + CONST_ERROR_COUNT_TIME) < timeid())
                {
                    clear_error_count_time = timeid();
                    error_count = 0;
                }
                need_backoff = true;
            }
            else
            {
                if (isstop)
                    co_return;
                asio::ip::tcp::socket peer_socket(std::move(accepted));
                peer_session->sslsocket =
                    std::make_unique<asio::ssl::stream<asio::ip::tcp::socket>>(
                        std::move(peer_socket), *ssl_ctx);
                peer_session->isssl = true;
                peer_session->time_limit.store(timeid() + 16);
                asio::co_spawn(peer_session->strand_, acceptDispatch(peer_session, true), asio::detached);
                error_count = 0;
                storm_pause = 0;
                storm_last_pause = 0;
            }
        }
        catch (const std::exception &e)
        {
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back(std::string(e.what()) + " https accept exception\n");
            need_backoff = true;
        }
        catch (...)
        {
            std::unique_lock<std::mutex> lock(log_mutex);
            error_loglist.emplace_back("https accept catch\n");
            need_backoff = true;
        }
        if (isstop)
            co_return;
        if (need_backoff)
        {
            asio::error_code ignored;
            asio::steady_timer backoff(acceptor->get_executor(),
                                       std::chrono::seconds(storm_pause ? storm_pause : 2));
            co_await backoff.async_wait(asio::redirect_error(asio::use_awaitable, ignored));
            if (storm_pause > 0)
            {
                storm_last_pause = storm_pause;
                storm_pause = 0;
            }
        }
    }
}

void httpserver::request_stop()
{
    stop_requested.store(true, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(stop_mutex);
    isstop = true;
    stop_condition.notify_all();
}

bool httpserver::start_accept_pool(unsigned int accept_num)
{
    // 0 表示自动：用 available_cpu_count()（已考虑 affinity / cgroup 配额，保底 1）。
    // 0 means auto: use available_cpu_count() (affinity & cgroup aware, min 1).
    if (accept_num == 0)
    {
        accept_num = available_cpu_count();
    }

    std::unique_lock<std::mutex> lock(accept_pool_mutex);
    if (accept_pool_closed || stop_requested.load(std::memory_order_relaxed))
        return false;

    accept_session_ioc_cursor.store(0, std::memory_order_relaxed);

    try
    {
 
        // 压测首批连接前移走对象构造与复位成本；正式模式仍按需创建。
        // 按槽分别预热：每槽各预热 prewarm_count / slot_count 个，让它们自然析构进槽。
        {
            constexpr std::size_t prewarm_count = 1024;
            const std::size_t slot_count = peer_pool_slots.size();
            // run() 尚未填槽时 acquire_peer 只会造裸对象并立刻销毁，跳过预热。
            if (slot_count > 0)
            {
                const std::size_t per_slot = prewarm_count / slot_count;
                for (std::size_t si = 0; si < slot_count; ++si)
                {
                    std::vector<std::shared_ptr<httppeer>> prewarmed;
                    prewarmed.reserve(per_slot);
                    for (std::size_t i = 0; i < per_slot; ++i)
                    {
                        prewarmed.push_back(acquire_peer(static_cast<unsigned int>(si)));
                    }
                }
            }
        }
 

        struct accept_listener_t
        {
            std::shared_ptr<asio::ip::tcp::acceptor> acceptor;
            asio::io_context *ioc;
            bool isssl;
        };

        serverconfig &sysconfigpath = getserversysconfig();
        accept_iocs_.reserve(accept_num);
        accept_works_.reserve(accept_num);
        accept_threads_.reserve(accept_num);
        accept_loop_count = 0;
        std::vector<accept_listener_t> listeners;
        listeners.reserve(accept_num * (sysconfigpath.http_port.size() + sysconfigpath.https_port.size()));

        for (unsigned int i = 0; i < accept_num; ++i)
        {
            auto accept_ioc = std::make_unique<asio::io_context>(1);
            accept_works_.emplace_back(accept_ioc->get_executor());

            for (unsigned short port : sysconfigpath.http_port)
            {
                auto acceptor = std::make_shared<asio::ip::tcp::acceptor>(*accept_ioc);
                setupAcceptor(*acceptor, port, server_ip6_listen, "http");
                {
                    std::lock_guard<std::mutex> acceptor_lock(acceptors_mutex);
                    acceptors.push_back(acceptor);
                }
                listeners.push_back({acceptor, accept_ioc.get(), false});
            }
            for (unsigned short port : sysconfigpath.https_port)
            {
                auto acceptor = std::make_shared<asio::ip::tcp::acceptor>(*accept_ioc);
                setupAcceptor(*acceptor, port, server_ip6_listen, "https");
                {
                    std::lock_guard<std::mutex> acceptor_lock(acceptors_mutex);
                    acceptors.push_back(acceptor);
                }
                listeners.push_back({acceptor, accept_ioc.get(), true});
            }
            accept_iocs_.push_back(std::move(accept_ioc));
        }

        for (auto &accept_ioc : accept_iocs_)
        {
            accept_threads_.emplace_back([this, ioc = accept_ioc.get()]()
                                         {
#ifdef __APPLE__
                                             pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
                                             for (;;)
                                             {
                                                 try
                                                 {
                                                     ioc->run();
                                                 }
                                                 catch (...)
                                                 {
                                                 }
                                                 if (isstop)
                                                     break;
                                             }
                                         });
        }
#if defined(_WIN32)
        for (auto &thread : accept_threads_)
            set_thread_priority(thread, THREAD_PRIORITY_HIGHEST);
#else
        for (auto &thread : accept_threads_)
            set_thread_priority(thread, 90);
#endif

        auto spawn_loop = [this](asio::io_context &ioc, asio::awaitable<void> loop)
        {
            asio::co_spawn(ioc, std::move(loop), [this](std::exception_ptr ep)
                           {
                               if (ep)
                               {
                                   try
                                   {
                                       std::rethrow_exception(ep);
                                   }
                                   catch (const std::exception &e)
                                   {
                                       std::unique_lock<std::mutex> error_log_lock(log_mutex);
                                       error_loglist.emplace_back(std::string("accept loop error: ") + e.what());
                                   }
                                   catch (...)
                                   {
                                       std::unique_lock<std::mutex> error_log_lock(log_mutex);
                                       error_loglist.emplace_back("accept loop unknown exception");
                                   }
                               }
                               std::lock_guard<std::mutex> accept_state_lock(accept_pool_mutex);
                               accept_loop_count--;
                               accept_stopped_condition.notify_all();
                           });
        };

        for (const auto &listener : listeners)
        {
            if (listener.isssl)
                spawn_loop(*listener.ioc, acceptHttpsLoop(listener.acceptor));
            else
                spawn_loop(*listener.ioc, acceptHttpLoop(listener.acceptor));
            accept_loop_count++;
        }
    }
    catch (const std::exception &e)
    {
        lock.unlock();
        request_stop();
        std::unique_lock<std::mutex> log_lock(log_mutex);
        error_loglist.emplace_back(std::string("start accept pool error: ") + e.what());
        log_lock.unlock();
        stop_accept_pool();
        return false;
    }
    catch (...)
    {
        lock.unlock();
        request_stop();
        std::unique_lock<std::mutex> log_lock(log_mutex);
        error_loglist.emplace_back("start accept pool unknown exception");
        log_lock.unlock();
        stop_accept_pool();
        return false;
    }
    return true;
}

void httpserver::stop_accept_pool()
{
    std::call_once(accept_pool_stop_once, [this]()
                   {
        std::vector<std::shared_ptr<asio::ip::tcp::acceptor>> stopping_acceptors;
        {
            std::unique_lock<std::mutex> lock(accept_pool_mutex);
            accept_pool_closed = true;
            request_stop();
            {
                std::lock_guard<std::mutex> acceptor_lock(acceptors_mutex);
                stopping_acceptors.swap(acceptors);
            }
            for (auto &acceptor : stopping_acceptors)
            {
                asio::post(acceptor->get_executor(), [acceptor]()
                           {
                    asio::error_code ec;
                    acceptor->cancel(ec);
                    acceptor->close(ec);
                });
            }
            accept_works_.clear();
            accept_stopped_condition.wait(lock, [this]() { return accept_loop_count == 0; });
        }

        for (auto &thread : accept_threads_)
        {
            if (thread.joinable())
                thread.join();
        }
        stopping_acceptors.clear();

        std::lock_guard<std::mutex> lock(accept_pool_mutex);
        accept_threads_.clear();
        accept_iocs_.clear();
    });
}

void httpserver::add_runsocketthread()
{
    runthreads.emplace_back(
        [self = this]()
        {
            std::unique_lock<std::mutex> lock(self->log_mutex);
            self->error_loglist.emplace_back(" add socket thread ");
            lock.unlock();

            self->io_context->run();
        });
}

// ==================== httpwatch sub-methods ====================

// 启动顺序（DB → accept）：在起任何工作/监听线程之前同步执行。
// 失败直接抛出，由 run() 重新抛给 main，进程以非零码退出，不带病进入 accept。
// RBAC 判定钩子不在这里装：vendor 不引用应用侧的 libs/rbac，
// 装钩子是业务入口的活（startup/main_dev.cpp、startup/main_daemon.cpp）。
void httpserver::startup_orm_init(const std::vector<std::shared_ptr<asio::io_context>> &http_iocs,
                                  std::string &orm_log_file)
{
    serverconfig &sysconfigpath = getserversysconfig();
    std::string ormconf         = sysconfigpath.configpath;
    if (!ormconf.empty() && ormconf.back() != '/')
    {
        ormconf.push_back('/');
    }
    ormconf.append("orm.conf");

    // orm.conf 不存在：跳过 ORM 初始化，server 照常启动
    if (!std::filesystem::exists(ormconf))
    {
        std::string skip_log = "-- orm.conf not found, skip orm init\n";
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::move(skip_log));
        return;
    }

    try
    {
        auto ioc_index = std::make_shared<std::unordered_map<const asio::execution_context *, unsigned int>>();
        ioc_index->reserve(http_iocs.size());
        for (unsigned int i = 0; i < http_iocs.size(); ++i)
        {
            ioc_index->emplace(static_cast<const asio::execution_context *>(http_iocs[i].get()), i);
        }
        orm_log_file = orm::init_orm_conn_pool(http_iocs, ioc_index, ormconf);
        orm_log_file.append("-- orm shares http ioc=" + std::to_string(http_iocs.size()) + "\n");
    }
    catch (const char *e)
    {
        // 初始化失败不退出：记错误日志，跳过 ORM，server 照常启动。
        std::string msg = std::string("[ORM-ERROR] orm init failed: ") + e + " (skip, server continues)\n";
        fprintf(stderr, "%s", msg.c_str());
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::move(msg));
        return;
    }
    catch (const std::exception &e)
    {
        std::string msg = std::string("[ORM-ERROR] orm init failed: ") + e.what() + " (skip, server continues)\n";
        fprintf(stderr, "%s", msg.c_str());
        std::unique_lock<std::mutex> lock(log_mutex);
        error_loglist.emplace_back(std::move(msg));
        return;
    }

    // BENCHMARK 档 httpwatch 不把 error_loglist 落盘，错误与警告行直接打 stderr，启动即可见。
    // In BENCHMARK builds httpwatch never flushes error_loglist, so echo both error and warning lines to stderr.
    {
        size_t pos = 0;
        while (pos < orm_log_file.size())
        {
            size_t eol = orm_log_file.find('\n', pos);
            if (eol == std::string::npos)
            {
                eol = orm_log_file.size();
            }
            std::string_view line(orm_log_file.data() + pos, eol - pos);
            if (line.find("[ORM-ERROR]") != std::string_view::npos ||
                line.find("[ORM-WARN]") != std::string_view::npos)
            {
                fprintf(stderr, "%.*s\n", static_cast<int>(line.size()), line.data());
            }
            pos = eol + 1;
        }
    }
    {
        std::unique_lock<std::mutex> lock(log_mutex);
        if (!orm_log_file.empty())
        {
            error_loglist.emplace_back(orm_log_file);
        }
    }
    orm_log_file.clear();
}

void httpserver::httpwatch_init_paths(std::string &currentpath, std::string &error_path, std::string &traffic_switch_file, std::string &restart_file, std::string &restart_ssl_file, std::string &orm_log_file)
{
    // ORM init 已前移到 run() 的 startup_orm_init()，这里不再重复初始化。

    server_loaclvar &static_server_var = get_server_global_var();
    currentpath                        = static_server_var.log_path;

    if (currentpath.size() > 0 && currentpath.back() != '/')
    {
        currentpath.push_back('/');
    }
    error_path          = currentpath;
    traffic_switch_file = currentpath;
    restart_file        = currentpath;
    restart_ssl_file    = currentpath;
    orm_log_file        = currentpath;

    currentpath.append("access.log");
    error_path.append("error.log");
    traffic_switch_file.append("traffic_switch_file");
    restart_file.append("restart_server");
    restart_ssl_file.append("restart_ssl_config");
    orm_log_file.append("orm_debug.log");
}

// 限速参数必须在单线程启动阶段装载：acceptDispatch() 的 accept 后处理与
// ratelimiter() 都会无锁读这些 atomic，不能留到 httpwatch 线程里再做初始化，
// 否则早期连接会按类内默认值而不是 server.conf 的配置限速，甚至踩到未校正的
// num2 > num1（compute_rate_from_load 的 unsigned 减法会回绕成巨大放行率）。
void httpserver::init_rate_limit_config()
{
    serverconfig &sysconfigpath = getserversysconfig();

    rate_limit_new_wait_num    = sysconfigpath.rate_limit_new_wait_num;
    rate_limit_accept_wait_num = sysconfigpath.rate_limit_accept_wait_num;
    rate_limit_second_num1     = sysconfigpath.rate_limit_second_num1;
    rate_limit_second_num2     = sysconfigpath.rate_limit_second_num2;

    // 负载插值走 unsigned 的 (num1 - num2)，num2 必须严格低于 num1，否则回绕成巨大的放行率
    if (rate_limit_second_num2 >= rate_limit_second_num1)
    {
        rate_limit_second_num2 = rate_limit_second_num1 - 1;
    }

    if (rate_limit_second_num2 < 1)
    {
        rate_limit_second_num2 = 1;
    }

    // hi 必须严格高于 lo，否则 load 插值 span 退化为 1，中间档位丢失（只剩最松/最严两档跳变）。
    // serverconfig.cpp 只在两个阈值都显式配置时才做这个校正（那边抬到 lo*2）；只配了
    // rate_limit_new_wait_num 而没配 accept 时，accept 会停在默认值 600，这里补最后一道。
    // 这个值还被池化发送对象的定期回收（fix_queue_list）用作阈值：
    // 抬高它，会多留一些池化对象（只占内存，回收的是可复用对象本身，不动在途数据）。
    // hi must strictly exceed lo; otherwise the load-interp span collapses to 1 and only the
    // loosest / strictest tiers remain (a binary jump). serverconfig.cpp only applies this
    // correction when both thresholds are configured explicitly; when only new_wait_num is
    // configured, accept stays at its default 600 — this is the last line of defence.
    // The periodic pooled-object trim (fix_queue_list) reuses this same value as its
    // threshold: raising it keeps more pooled objects (memory only — never data in flight).
    if (rate_limit_accept_wait_num <= rate_limit_new_wait_num)
    {
        // 与 serverconfig.cpp 的补救一致：抬到 lo*2，保住真实的插值区间。
        // Same remedy as serverconfig.cpp: raise to lo*2 so the interpolation span stays real.
        rate_limit_accept_wait_num = rate_limit_new_wait_num * 2;
    }
}

void httpserver::httpwatch_parse_reboot_cron(unsigned char &cron_type, unsigned char &cron_day, unsigned char &cron_hour)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value["default"]["reboot_cron"].size() > 1)
    {
        if (sysconfigpath.map_value["default"]["reboot_cron"][0] == 'M' || sysconfigpath.map_value["default"]["reboot_cron"][0] == 'm')
        {
            cron_type = 'm';
        }
        else if (sysconfigpath.map_value["default"]["reboot_cron"][0] == 'D' || sysconfigpath.map_value["default"]["reboot_cron"][0] == 'd')
        {
            cron_type = 'd';
        }
        else if (sysconfigpath.map_value["default"]["reboot_cron"][0] == 'W' || sysconfigpath.map_value["default"]["reboot_cron"][0] == 'w')
        {
            cron_type = 'w';
        }
        else if (sysconfigpath.map_value["default"]["reboot_cron"][0] == 'S' || sysconfigpath.map_value["default"]["reboot_cron"][0] == 's')
        {
            cron_type = 's';
        }
        if (cron_type != 0x00)
        {
            for (size_t i = 1; i < sysconfigpath.map_value["default"]["reboot_cron"].size(); ++i)
            {
                if (sysconfigpath.map_value["default"]["reboot_cron"][i] >= '0' && sysconfigpath.map_value["default"]["reboot_cron"][i] <= '9')
                {
                    cron_day = cron_day * 10 + (sysconfigpath.map_value["default"]["reboot_cron"][i] - '0');
                }
                else
                {
                    if (sysconfigpath.map_value["default"]["reboot_cron"][i] == 'H' || sysconfigpath.map_value["default"]["reboot_cron"][i] == 'h')
                    {
                        for (size_t j = i + 1; j < sysconfigpath.map_value["default"]["reboot_cron"].size(); ++j)
                        {
                            if (sysconfigpath.map_value["default"]["reboot_cron"][j] >= '0' && sysconfigpath.map_value["default"]["reboot_cron"][j] <= '9')
                            {
                                cron_hour = cron_hour * 10 + (sysconfigpath.map_value["default"]["reboot_cron"][j] - '0');
                            }
                            else
                            {
                                break;
                            }
                        }
                    }
                    break;
                }
            }
            if (cron_day == 0)
            {
                cron_day = 1;
            }

            if (cron_type == 'w')
            {
                cron_day = cron_day % 8;
            }
            else if (cron_type == 's')
            {
                cron_day = cron_day % 32;
            }
            else if (cron_type == 'm')
            {
                cron_day = cron_day % 32;
            }
        }
    }
}

void httpserver::httpwatch_parse_clean_cron(unsigned int &clean_cron_min, unsigned int &clean_cron_time_ago)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value["default"]["clean_cron"].size() > 3)
    {
        clean_cron_min = 0;
        if (sysconfigpath.map_value["default"]["clean_cron"][0] == 'M' || sysconfigpath.map_value["default"]["clean_cron"][0] == 'm')
        {
            for (size_t i = 1; i < sysconfigpath.map_value["default"]["clean_cron"].size(); ++i)
            {
                if (sysconfigpath.map_value["default"]["clean_cron"][i] >= '0' && sysconfigpath.map_value["default"]["clean_cron"][i] <= '9')
                {
                    clean_cron_min = clean_cron_min * 10 + (sysconfigpath.map_value["default"]["clean_cron"][i] - '0');
                }
                else
                {
                    if (sysconfigpath.map_value["default"]["clean_cron"][i] == 'T' || sysconfigpath.map_value["default"]["clean_cron"][i] == 't')
                    {
                        for (size_t j = i + 1; j < sysconfigpath.map_value["default"]["clean_cron"].size(); ++j)
                        {
                            if (sysconfigpath.map_value["default"]["clean_cron"][j] >= '0' && sysconfigpath.map_value["default"]["clean_cron"][j] <= '9')
                            {
                                clean_cron_time_ago = clean_cron_time_ago * 10 + (sysconfigpath.map_value["default"]["clean_cron"][j] - '0');
                            }
                            else
                            {
                                break;
                            }
                        }
                    }
                    break;
                }
            }
            clean_cron_min = clean_cron_min * 60;
            if (clean_cron_min < 300)
            {
                clean_cron_min = 300;
            }

            clean_cron_min = clean_cron_min / 5;

            if (clean_cron_time_ago < 320)
            {
                clean_cron_time_ago = 320;
            }
            if (clean_cron_time_ago > 604800)
            {
                clean_cron_time_ago = 604800;
            }
        }
    }
}

void httpserver::httpwatch_parse_temp_clean(unsigned int &temp_live_time)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value["default"]["temp_clean_time"].size() > 0)
    {
        unsigned long long temp_value = 0;
        if (http::str2uint64_strict(sysconfigpath.map_value["default"]["temp_clean_time"], temp_value, 10))
        {
            if (temp_value < 60)
            {
                temp_value = 60;
            }
            if (temp_value > 604800)
            {
                temp_value = 604800;
            }
            temp_live_time = static_cast<unsigned int>(temp_value);
        }
    }
}

void httpserver::httpwatch_parse_links_restart(unsigned int &restart_process_num,
                                               int &restart_process_time_start,
                                               int &restart_process_time_end)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value["default"]["links_restart_process"].size() > 3)
    {
        if (sysconfigpath.map_value["default"]["links_restart_process"][0] == 'N' || sysconfigpath.map_value["default"]["links_restart_process"][0] == 'n')
        {
            for (size_t i = 1; i < sysconfigpath.map_value["default"]["links_restart_process"].size(); ++i)
            {
                if (sysconfigpath.map_value["default"]["links_restart_process"][i] >= '0' && sysconfigpath.map_value["default"]["links_restart_process"][i] <= '9')
                {
                    restart_process_num = restart_process_num * 10 + (sysconfigpath.map_value["default"]["links_restart_process"][i] - '0');
                }
                else
                {
                    if (sysconfigpath.map_value["default"]["links_restart_process"][i] == 'T' || sysconfigpath.map_value["default"]["links_restart_process"][i] == 't')
                    {
                        i++;
                        if (i < sysconfigpath.map_value["default"]["links_restart_process"].size())
                        {
                            if (sysconfigpath.map_value["default"]["links_restart_process"][i] == 's' || sysconfigpath.map_value["default"]["links_restart_process"][i] == 'S')
                            {
                                for (i = i + 1; i < sysconfigpath.map_value["default"]["links_restart_process"].size(); i++)
                                {
                                    if (sysconfigpath.map_value["default"]["links_restart_process"][i] >= '0' && sysconfigpath.map_value["default"]["links_restart_process"][i] <= '9')
                                    {
                                        restart_process_time_start = restart_process_time_start * 10 + (sysconfigpath.map_value["default"]["links_restart_process"][i] - '0');
                                    }
                                    else
                                    {
                                        break;
                                    }
                                }
                            }
                        }
                        if (i < sysconfigpath.map_value["default"]["links_restart_process"].size())
                        {
                            if (sysconfigpath.map_value["default"]["links_restart_process"][i] == 'T' || sysconfigpath.map_value["default"]["links_restart_process"][i] == 't')
                            {
                                i++;
                                if (i < sysconfigpath.map_value["default"]["links_restart_process"].size())
                                {
                                    if (sysconfigpath.map_value["default"]["links_restart_process"][i] == 'E' || sysconfigpath.map_value["default"]["links_restart_process"][i] == 'e')
                                    {
                                        for (i = i + 1; i < sysconfigpath.map_value["default"]["links_restart_process"].size(); i++)
                                        {
                                            if (sysconfigpath.map_value["default"]["links_restart_process"][i] >= '0' && sysconfigpath.map_value["default"]["links_restart_process"][i] <= '9')
                                            {
                                                restart_process_time_end = restart_process_time_end * 10 + (sysconfigpath.map_value["default"]["links_restart_process"][i] - '0');
                                            }
                                            else
                                            {
                                                break;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    break;
                }
            }
            restart_process_time_start = restart_process_time_start % 24;
            restart_process_time_end   = restart_process_time_end % 24;

            if (restart_process_num < 10000)
            {
                if (restart_process_num > 0)
                {
                    restart_process_num = 10000;
                }
            }
        }
    }
}

void httpserver::httpwatch_adjust_thread_pool(unsigned int &updatetimetemp)
{
    if (clientrunpool.gettasknum() > 1)
    {
        DEBUG_LOG("add thread:%d", clientrunpool.gettasknum());
        clientrunpool.addthread(3);
        updatetimetemp = 0;
    }
    else if (clientrunpool.getlivenum() < 32)
    {
        DEBUG_LOG("fix thread:%d", clientrunpool.getlivenum());
        updatetimetemp += 1;
        if (updatetimetemp % 19 == 0)
        {
            clientrunpool.fixthread();
            updatetimetemp = 0;
        }
    }
}

void httpserver::httpwatch_memory_monitor(unsigned int mysqlpool_time)
{
    if ((mysqlpool_time % 2) == 0)
    {
        unsigned long long self_rss_num    = get_rss_kb();
        unsigned long long total_memory_kb = get_total_memory_kb();

        DEBUG_LOG("memory info:total:%llu process:%llu, live:%d", total_memory_kb, self_rss_num, live_link_count.load());
        if (self_rss_num > (total_memory_kb / 2))
        {
            std::string temp_l = "-- memory info -- time:";
            temp_l.append(get_date("%Y-%m-%d %X"));
            temp_l.append(" total:");
            temp_l.append(std::to_string(total_memory_kb));
            temp_l.append(" process:");
            temp_l.append(std::to_string(self_rss_num));
            temp_l.append(" live:");
            temp_l.append(std::to_string(live_link_count.load()));
            temp_l.append("\n");

            std::unique_lock<std::mutex> logmilock(log_mutex);
            error_loglist.push_back(temp_l);
            logmilock.unlock();
        }

        if (total_memory_kb > 100)
        {
            if (self_rss_num > ((total_memory_kb / 100) * 75))
            {
                unsigned int nowtimeid = timeid() - 180;
                std::unique_lock<std::mutex> lock_sock_c(socket_session_lists_mutex);

                for (auto iter = socket_session_lists.begin(); iter != socket_session_lists.end();)
                {
                    std::shared_ptr<client_session> p_session = iter->lock();
                    if (p_session)
                    {
                        if (p_session->time_limit.load() < nowtimeid)
                        {
                            DEBUG_LOG("clear nowtimeid pre session");
                            asio::co_spawn(p_session->strand_, clientpeerstop(p_session), asio::detached);
                            if (p_session->half_close)
                            {
                                socket_session_lists.erase(iter++);
                            }
                            else
                            {
                                ++iter;
                            }
                        }
                        else
                        {
                            ++iter;
                        }
                    }
                    else
                    {
                        socket_session_lists.erase(iter++);
                    }
                }
                lock_sock_c.unlock();
            }
        }
    }
}

// 完整写出缓冲区, 处理 EINTR 与短写; 返回实际写出字节数(全部写出 == size)
static std::size_t pz_write_all(int fd, const char *data, std::size_t size)
{
    std::size_t off = 0;
    while (off < size)
    {
#ifdef _WIN32
        // _write 的长度参数是 unsigned int, 单次最多写 2GB-1
        std::size_t remain = size - off;
        if (remain > 0x7FFFFFFFu)
        {
            remain = 0x7FFFFFFFu;
        }
        int n = pz_fd_write(fd, data + off, static_cast<unsigned int>(remain));
#else
        ssize_t n = pz_fd_write(fd, data + off, size - off);
#endif
        if (n < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            break;
        }
        if (n == 0)
        {
            break;
        }
        off += static_cast<std::size_t>(n);
    }
    return off;
}

// 把日志列表整体追加写出; 任一写入失败时, 把当前及剩余条目放回全局队列,
// 下一轮 flush 重试, 避免短写/失败导致日志被静默丢弃
static void pz_flush_loglist(int fd, std::list<std::string> &global, std::mutex &m)
{
    std::list<std::string> flush;
    {
        std::lock_guard<std::mutex> lk(m);
        flush.swap(global);
    }
    for (auto it = flush.begin(); it != flush.end(); ++it)
    {
        if (it->empty())
        {
            continue;
        }
        if (pz_write_all(fd, it->data(), it->size()) != it->size())
        {
            std::lock_guard<std::mutex> lk(m);
            global.splice(global.end(), flush, it, flush.end());
            break;
        }
    }
}

void httpserver::httpwatch_flush_access_log(const std::string &access_path)
{
    {
        std::lock_guard<std::mutex> logchecklock(log_mutex);
        if (access_loglist.empty())
        {
            return;
        }
    }
    fd_handle fd(pz_fd_open(access_path.c_str(), O_WRONLY | O_CREAT | O_APPEND | PZ_O_BINARY, 0666));
    if (!fd)
    {
        return;
    }

#ifdef _WIN32
    // 锁 [0, 4GB) 覆盖 O_APPEND 的追加区间, 与 POSIX 的 SEEK_END/l_len=0 等价
    auto native_handle = (HANDLE)_get_osfhandle(fd);
    if (!LockFile(native_handle, 0, 0, 0, MAXDWORD))
    {
        return;
    }
#else
    struct flock lockstr = {};
    lockstr.l_type       = F_WRLCK;
    lockstr.l_whence     = SEEK_END;
    lockstr.l_start      = 0;
    lockstr.l_len        = 0;
    lockstr.l_pid        = 0;

    if (fcntl(fd, F_SETLK, &lockstr) == -1)
    {
        return;
    }
#endif

    pz_flush_loglist(fd, access_loglist, log_mutex);

#ifdef _WIN32
    UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
    lockstr.l_type = F_UNLCK;
    fcntl(fd, F_SETLK, &lockstr);
#endif
}

void httpserver::httpwatch_flush_error_log(const std::string &error_path)
{
    {
        std::lock_guard<std::mutex> logchecklock(log_mutex);
        if (error_loglist.empty())
        {
            return;
        }
    }
    fd_handle fd(pz_fd_open(error_path.c_str(), O_WRONLY | O_CREAT | O_APPEND | PZ_O_BINARY, 0666));
    if (!fd)
    {
        return;
    }

#ifdef _WIN32
    auto native_handle = (HANDLE)_get_osfhandle(fd);
    if (!LockFile(native_handle, 0, 0, 0, MAXDWORD))
    {
        return;
    }
#else
    struct flock lockstr = {};
    lockstr.l_type       = F_WRLCK;
    lockstr.l_whence     = SEEK_END;
    lockstr.l_start      = 0;
    lockstr.l_len        = 0;
    lockstr.l_pid        = 0;

    if (fcntl(fd, F_SETLK, &lockstr) == -1)
    {
        return;
    }
#endif

    pz_flush_loglist(fd, error_loglist, log_mutex);

#ifdef _WIN32
    UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
    lockstr.l_type = F_UNLCK;
    fcntl(fd, F_SETLK, &lockstr);
#endif
}

void httpserver::httpwatch_mysql_pool_maintenance(unsigned int &mysqlpool_time, const std::tm *now, unsigned int old_total_count)
{
    // Clear idle connections at 2am when traffic is low
    if (now->tm_min == 2 && now->tm_sec < 9)
    {
        if (total_count.load() == old_total_count)
        {
            std::map<std::string, std::shared_ptr<orm::orm_conn_pool>> &mysqldbpoolglobal = orm::get_orm_conn_pool_obj();
            for (auto iter = mysqldbpoolglobal.begin(); iter != mysqldbpoolglobal.end(); iter++)
            {
                iter->second->clear_select_conn();
                DEBUG_LOG("mysql pool clearpoool ");
            }
        }
    }

    // Force clear every 2 days at 3am
    if (now->tm_hour < 3 && mysqlpool_time > 172800)
    {
        std::map<std::string, std::shared_ptr<orm::orm_conn_pool>> &mysqldbpoolglobal = orm::get_orm_conn_pool_obj();
        for (auto iter = mysqldbpoolglobal.begin(); iter != mysqldbpoolglobal.end(); iter++)
        {
            iter->second->clear_select_conn();
            DEBUG_LOG("mysql pool clearpoool ");
        }
        mysqlpool_time = 1;
    }
}

void httpserver::httpwatch_check_cron_reboot(unsigned char cron_type, unsigned char cron_day, unsigned char cron_hour, const std::tm *now)
{
    if (cron_type > 0 && cron_day > 0 && cron_hour > 0 && now->tm_min < 3)
    {
        bool should_stop = false;
        if (cron_type == 'd')
        {
            if ((now->tm_yday + 1) % cron_day == 0)
            {
                if (cron_hour > 0 && now->tm_hour == cron_hour)
                {
                    should_stop = true;
                }
            }
        }
        else if (cron_type == 'm')
        {
            if (now->tm_mday == cron_day)
            {
                if (cron_hour > 0 && now->tm_hour == cron_hour)
                {
                    should_stop = true;
                }
            }
        }
        else if (cron_type == 'w')
        {
            if (cron_day == 7 && 0 == now->tm_wday)
            {
                if (cron_hour > 0 && now->tm_hour == cron_hour)
                {
                    should_stop = true;
                }
            }
            else if (now->tm_wday == cron_day)
            {
                if (cron_hour > 0 && now->tm_hour == cron_hour)
                {
                    should_stop = true;
                }
            }
        }
        else if (cron_type == 's')
        {
            if (now->tm_mon == 0 || now->tm_mon == 3 || now->tm_mon == 6 || now->tm_mon == 9)
            {
                if (now->tm_mday == cron_day)
                {
                    if (cron_hour > 0 && now->tm_hour == cron_hour)
                    {
                        should_stop = true;
                    }
                }
            }
        }
        if (should_stop)
        {
            std::string logstr = "--- server restart ";
            logstr.append(std::to_string(now->tm_mon + 1));
            logstr.push_back('-');
            logstr.append(std::to_string(now->tm_mday));
            logstr.push_back(0x20);
            logstr.append(std::to_string(now->tm_hour));
            logstr.push_back(0x20);
            logstr.push_back(cron_type);
            logstr.append(std::to_string(cron_day));
            logstr.push_back('h');
            logstr.append(std::to_string(cron_hour));
            logstr.append(" ---\n");
            DEBUG_LOG("exit now:%s", logstr.c_str());
            std::unique_lock<std::mutex> logvlock(log_mutex);
            for (size_t i = 0; i < 10; i++)
            {
                error_loglist.push_back(logstr);
            }
            logvlock.unlock();
            request_stop();
        }
    }
}

void httpserver::httpwatch_clear_timeout_sessions(unsigned int clean_cron_min, unsigned int clean_cron_time_ago)
{
    unsigned int nowtimeid         = timeid();
    unsigned int erase_count_num   = 0;
    unsigned int ok_count_num      = 0;
    unsigned int session_count_num = 0;
    unsigned int hard_kill_8hours  = nowtimeid - CONST_HARD_KILL_TIME;
    nowtimeid                      = nowtimeid - clean_cron_time_ago - 60;

    std::unique_lock<std::mutex> lock_sock(socket_session_lists_mutex);
    session_count_num = static_cast<unsigned int>(socket_session_lists.size());
    lock_sock.unlock();

    unsigned int remove_linknum = session_count_num / 10;
    if (remove_linknum < 300)
    {
        remove_linknum = 300;
    }

    unsigned int offset_remove = session_count_num / remove_linknum;

    if (offset_remove < 5)
    {
        offset_remove = 4;
    }

    offset_remove = rand_range(0, offset_remove);

    unsigned int jc = 0;
    unsigned int bc = 0;
    if (offset_remove == 0)
    {
        offset_remove = remove_linknum;
        jc            = 0;
    }
    else
    {
        offset_remove = offset_remove * remove_linknum;
        if (offset_remove > remove_linknum)
        {
            jc = offset_remove - remove_linknum;
        }
        else
        {
            jc = 0;
        }
    }
    // double remove num;
    offset_remove = offset_remove + remove_linknum;

    std::unique_lock<std::mutex> lock_sock_b(socket_session_lists_mutex);
    for (auto iter = socket_session_lists.begin(); iter != socket_session_lists.end();)
    {
        bc++;
        if (bc > offset_remove)
        {
            break;
        }
        if (bc < jc)
        {
            ++iter;
            continue;
        }

        std::shared_ptr<client_session> p_session = iter->lock();
        if (p_session)
        {
            if (p_session->time_limit.load() < nowtimeid)
            {
                asio::co_spawn(p_session->strand_, clientpeerstop(p_session), asio::detached);
                DEBUG_LOG("socket_session_wait_clear asio::co_spawn");
                if (p_session->half_close)
                {
                    socket_session_lists.erase(iter++);
                }
                else
                {
                    ++iter;
                }
                erase_count_num++;
                continue;
            }

            if (p_session->time_begin < hard_kill_8hours)
            {
                asio::co_spawn(p_session->strand_, clientpeerstop(p_session), asio::detached);
                DEBUG_LOG("socket_session_wait_clear asio::co_spawn");
                if (p_session->half_close)
                {
                    socket_session_lists.erase(iter++);
                }
                else
                {
                    ++iter;
                }
                erase_count_num++;
            }
            else
            {
                ++iter;
            }
        }
        else
        {
            socket_session_lists.erase(iter++);
            ok_count_num++;
        }
    }
    lock_sock_b.unlock();

    if (hard_kill_old_link)
    {
        nowtimeid = timeid() - 180;
        std::unique_lock<std::mutex> lock_sock_c(socket_session_lists_mutex);

        for (auto iter = socket_session_lists.begin(); iter != socket_session_lists.end();)
        {
            std::shared_ptr<client_session> p_session = iter->lock();
            if (p_session)
            {
                if (p_session->time_limit.load() < nowtimeid)
                {
                    DEBUG_LOG("clear nowtimeid pre session");
                    asio::co_spawn(p_session->strand_, clientpeerstop(p_session), asio::detached);
                    if (p_session->half_close)
                    {
                        socket_session_lists.erase(iter++);
                        erase_count_num++;
                    }
                    else
                    {
                        ++iter;
                    }
                }
                else
                {
                    ++iter;
                }
            }
            else
            {
                socket_session_lists.erase(iter++);
                ok_count_num++;
            }
        }
        lock_sock_c.unlock();
    }

    hard_kill_old_link = false;

    std::string error_msg_loop;
    error_msg_loop.clear();
    error_msg_loop = "-- clear sock L:";
    error_msg_loop.append(std::to_string(total_count.load()));
    error_msg_loop.append(" t:");
    error_msg_loop.append(std::to_string(session_count_num));
    error_msg_loop.append(" O:");
    error_msg_loop.append(std::to_string(ok_count_num));
    error_msg_loop.append(" E:");
    error_msg_loop.append(std::to_string(erase_count_num));

    error_msg_loop.append(" P:");
    error_msg_loop.append(std::to_string(clean_cron_min * 5));

    error_msg_loop.append(" G:");
    error_msg_loop.append(std::to_string(clean_cron_time_ago));

    http1_send_queue_pool &send_queue_obj = get_http1_send_queue_pool();
    error_msg_loop.append(" C:");
    error_msg_loop.append(std::to_string(send_queue_obj.queue_list.size()));
    error_msg_loop.append(" M:");
    error_msg_loop.append(std::to_string(http2_minute_count.load()));
    error_msg_loop.append(" L:");
    error_msg_loop.append(std::to_string(live_link_count.load()));

    unsigned long long self_rss_num    = get_rss_kb();
    unsigned long long total_memory_kb = get_total_memory_kb();
    error_msg_loop.append(" TOTAL:");
    error_msg_loop.append(std::to_string(total_memory_kb));
    error_msg_loop.append(" SELF:");
    error_msg_loop.append(std::to_string(self_rss_num));

    error_msg_loop.append(" --\n");
    std::unique_lock<std::mutex> logvvlock(log_mutex);
    error_loglist.push_back(error_msg_loop);
    logvvlock.unlock();

    //clear mysql connect
    std::map<std::string, std::shared_ptr<orm::orm_conn_pool>> &mysqldbpoolglobal = orm::get_orm_conn_pool_obj();
    // 框架自己的周期任务固定落在 io_contexts[0]，不参与 accept 轮流。
    std::shared_ptr<asio::io_context> clear_ioc = io_context;
    if (clear_ioc)
    {
        for (auto iter = mysqldbpoolglobal.begin(); iter != mysqldbpoolglobal.end(); iter++)
        {
            // clear_*_2hour 内部逐槽 co_spawn 到各槽自己的 ioc，这里只需按池投递一次。
            asio::co_spawn(*clear_ioc, orm_connect_clear(iter->second), asio::detached);
            DEBUG_LOG("mysql connect clear 1024q or 2hour ");
        }
    }
}

// 请求落盘临时文件（rawcontent/tempraw 与 multipart 上传件）过去由业务自行清理，
// Temp files (rawcontent/tempraw and multipart uploads) used to be cleaned up by business code;
// 未被消费的文件（未知 Content-Type、进程异常退出、业务漏删）会永久留在 temp_path。
// unconsumed ones (unknown Content-Type, crash, business forgot to delete) linger forever in temp_path.
// 这里由 httpwatch 统一回收，回收条件 = 命名命中框架前缀白名单(见 http::is_http_temp_filename) 且 mtime 超存活期。
// httpwatch now handles it universally: framework-prefix whitelist (http::is_http_temp_filename) + mtime past TTL.
// 只删普通文件、非递归，statichtml 等子目录（压缩缓存）与业务文件不会被误伤。
// Only regular files, non-recursive — statichtml (compression cache) and business files are safe.
void httpserver::httpwatch_clear_temp_files(unsigned int temp_live_time)
{
    server_loaclvar &static_server_var = get_server_global_var();
    const std::string &temp_path       = static_server_var.temp_path;
    if (temp_path.empty())
    {
        return;
    }
    if (temp_live_time < 60)
    {
        temp_live_time = CONST_HTTP_TEMP_FILE_LIVE_TIME;
    }

    std::error_code errcode;
    fs::path dirpath(temp_path);
    if (!fs::is_directory(dirpath, errcode))
    {
        return;
    }

    // 用 file_time_type 自己的时钟做阈值，避免与 time_t 换算带来的平台/时区差异
    fs::file_time_type now_time   = fs::file_time_type::clock::now();
    fs::file_time_type live_limit = now_time - std::chrono::seconds(temp_live_time);

    unsigned int scan_num           = 0;
    unsigned int remove_num         = 0;
    unsigned long long remove_bytes = 0;

    // 非递归：static_html 等子目录（压缩缓存）不参与，避免误删缓存
    fs::directory_iterator iter(dirpath, fs::directory_options::skip_permission_denied, errcode);
    if (errcode)
    {
        return;
    }

    for (const fs::directory_entry &entry : iter)
    {
        scan_num++;
        errcode.clear();
        // 只处理普通文件：目录（如 statichtml）、符号链接、FIFO 一律跳过
        if (!entry.is_regular_file(errcode) || errcode)
        {
            continue;
        }
        if (!http::is_http_temp_filename(entry.path().filename().string()))
        {
            continue;
        }
        fs::file_time_type mtime = fs::last_write_time(entry.path(), errcode);
        if (errcode)
        {
            continue;
        }
        if (mtime > live_limit)
        {
            // 还在存活期内：业务可能正在读取/rename，本轮不删
            continue;
        }
        unsigned long long file_size = 0;
        errcode.clear();
        file_size = entry.file_size(errcode);
        if (errcode)
        {
            file_size = 0;
        }
        errcode.clear();
        if (fs::remove(entry.path(), errcode))
        {
            remove_num++;
            remove_bytes += file_size;
        }
    }

    if (remove_num > 0)
    {
        std::string error_msg_loop = "-- clear temp files:";
        error_msg_loop.append(std::to_string(remove_num));
        error_msg_loop.append(" scan:");
        error_msg_loop.append(std::to_string(scan_num));
        error_msg_loop.append(" bytes:");
        error_msg_loop.append(std::to_string(remove_bytes));
        error_msg_loop.append(" live:");
        error_msg_loop.append(std::to_string(temp_live_time));
        error_msg_loop.append(" --\n");
        std::unique_lock<std::mutex> logvvlock(log_mutex);
        error_loglist.push_back(error_msg_loop);
    }
}

void httpserver::httpwatch_clear_static_cache(unsigned int age_limit)
{
    server_loaclvar &static_server_var = get_server_global_var();
    const std::string &temp_path       = static_server_var.temp_path;
    if (temp_path.empty())
    {
        return;
    }

    std::error_code errcode;
    fs::path root = fs::path(temp_path) / "statichtml";
    if (!fs::is_directory(root, errcode))
    {
        return;
    }

    fs::file_time_type expire_before = fs::file_time_type::clock::now() - std::chrono::seconds(age_limit);
    unsigned int remove_num          = 0;

    // 两级目录：<root>/<path_hash[0]>/<path_hash>.<size>_<mtime>[.br|.gzip]
    // Two levels: <root>/<etag[0]>/<etag>.<hash>[.br|.gzip]
    for (const fs::directory_entry &level1 :
         fs::directory_iterator(root, fs::directory_options::skip_permission_denied, errcode))
    {
        errcode.clear();
        if (!level1.is_directory(errcode) || errcode)
        {
            continue;
        }
        for (const fs::directory_entry &file :
             fs::directory_iterator(level1.path(), fs::directory_options::skip_permission_denied, errcode))
        {
            errcode.clear();
            if (!file.is_regular_file(errcode) || errcode)
            {
                continue;
            }
            fs::file_time_type mtime = fs::last_write_time(file.path(), errcode);
            if (errcode || mtime > expire_before)
            {
                continue;
            }
            errcode.clear();
            // POSIX 下删除打开中的文件是安全的（持有 fd 的发送协程仍读到旧 inode）；
            // Windows 删不掉时 fs::remove 返回 false，跳过留待下一轮。
            // On POSIX, unlinking an open file is safe (the sender holding the fd still reads
            // the old inode). On Windows fs::remove fails and we simply retry next round.
            if (fs::remove(file.path(), errcode))
            {
                remove_num++;
            }
        }
    }

    if (remove_num > 0)
    {
        std::string error_msg_loop = "-- clear static cache:";
        error_msg_loop.append(std::to_string(remove_num));
        error_msg_loop.append(" older-than:");
        error_msg_loop.append(std::to_string(age_limit));
        error_msg_loop.append(" --\n");
        std::unique_lock<std::mutex> logvvlock(log_mutex);
        error_loglist.push_back(error_msg_loop);
    }
}

void httpserver::httpwatch_check_deadlock(unsigned char &plan_http1_exit, unsigned char &plan_http2_exit, unsigned int &old_ten_total_count, unsigned int old_total_count)
{
    std::string error_msg_loop;
    // HTTP/2 deadlock detection
    if (total_http2_count.load() > 4)
    {
        error_msg_loop.clear();
        error_msg_loop.append("-- total_http2_count ");
        error_msg_loop.append(std::to_string(total_http2_count.load()));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(old_ten_total_count));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(total_count.load()));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(plan_http2_exit));
        error_msg_loop.append(" --\n");

        if (plan_http2_exit == 0)
        {
            old_ten_total_count = old_total_count;
        }

        plan_http2_exit++;
        if (plan_http2_exit > 2)
        {
            std::unique_lock<std::mutex> logh2lock(log_mutex);
            error_loglist.push_back(error_msg_loop);
            logh2lock.unlock();
            if (old_ten_total_count == total_count.load())
            {
                request_stop();
            }
            else
            {
                plan_http2_exit = 0;
            }
        }
    }
    else
    {
        if (plan_http2_exit > 0)
        {
            plan_http2_exit = 0;
        }
    }

    // HTTP/1 deadlock detection
    if (total_http1_count.load() > 4)
    {
        error_msg_loop.clear();
        error_msg_loop.append("-- total_http2_count ");
        error_msg_loop.append(std::to_string(total_http1_count.load()));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(old_ten_total_count));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(total_count.load()));
        error_msg_loop.append(" - ");
        error_msg_loop.append(std::to_string(plan_http2_exit));
        error_msg_loop.append(" --\n");

        if (plan_http1_exit == 0)
        {
            old_ten_total_count = old_total_count;
        }

        plan_http1_exit++;
        if (plan_http1_exit > 2)
        {
            std::unique_lock<std::mutex> logh1lock(log_mutex);
            error_loglist.push_back(error_msg_loop);
            logh1lock.unlock();

            if (old_ten_total_count == total_count.load())
            {
                request_stop();
            }
            else
            {
                plan_http1_exit = 0;
            }
        }
    }
    else
    {
        if (plan_http1_exit > 0)
        {
            plan_http1_exit = 0;
        }
    }
}

void httpserver::httpwatch_check_restart_threshold(unsigned int restart_process_num,
                                                   int restart_process_time_start,
                                                   int restart_process_time_end,
                                                   const std::tm *now,
                                                   unsigned int old_total_count)
{
    // Check every 5 seconds for over threshold
    if (now != nullptr && now->tm_hour < restart_process_time_end && now->tm_hour > restart_process_time_start)
    {
        if (restart_process_num > 0)
        {
            if (old_total_count > restart_process_num && total_count.load() == old_total_count)
            {
                std::unique_lock<std::mutex> logrblock(log_mutex);
                error_loglist.push_back("--restart_process_time_start--\n");
                logrblock.unlock();
                request_stop();
            }
        }
    }
}

// OCSP 刷新一次只跑一个线程：上一轮还没跑完就跳过本轮触发，避免刷新线程堆积
static std::atomic<bool> ocsp_refresh_running = false;

void httpserver::httpwatch()
{
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
    serverconfig &sysconfigpath = getserversysconfig();

    // 1. Startup log
    {
        std::unique_lock<std::mutex> loglock(log_mutex);
        error_loglist.push_back("------------begin-----------");
        error_loglist.push_back(get_date("%Y-%m-%d %X\n"));
    }

    // 2. Initialize paths and configuration
    std::string currentpath, error_path, traffic_switch_file;
    std::string restart_file, restart_ssl_file, orm_log_file;
    httpwatch_init_paths(currentpath, error_path, traffic_switch_file, restart_file, restart_ssl_file, orm_log_file);

    // 3. Parse cron configurations
    unsigned char cron_type = 0, cron_day = 0, cron_hour = 0;
    unsigned int clean_cron_min = 60, clean_cron_time_ago = 0;
    unsigned int restart_process_num = 0;
    int restart_process_time_start = 0, restart_process_time_end = 0;
    unsigned int temp_live_time = CONST_HTTP_TEMP_FILE_LIVE_TIME;

    httpwatch_parse_reboot_cron(cron_type, cron_day, cron_hour);
    httpwatch_parse_clean_cron(clean_cron_min, clean_cron_time_ago);
    httpwatch_parse_temp_clean(temp_live_time);
    httpwatch_parse_links_restart(restart_process_num,
                                  restart_process_time_start,
                                  restart_process_time_end);

    // 4. Main loop variables
    unsigned int updatetimetemp      = 0;
    unsigned int mysqlpool_time      = 1;
    unsigned int old_total_count     = 0;
    unsigned int old_ten_total_count = 0;
    unsigned char plan_http1_exit    = 0x00;
    unsigned char plan_http2_exit    = 0x00;
    bool is_clear_sock               = false;
    bool is_run_acme                 = false;
    // 下次清扫 temp_path 落盘临时文件的时刻（秒）。按墙钟计，不受主循环 5 秒/拍漂移影响。
    unsigned int temp_clean_next_time = timeid() + temp_live_time;
    int acme_every_day_time           = sysconfigpath.acme_every_day_time;
    int acme_every_day_time_reset     = 1;
    int ocsp_interval_time            = sysconfigpath.ocsp_interval_time;

    if (ocsp_interval_time < 3600)
    {
        ocsp_interval_time = 3600;
    }
    if (acme_every_day_time < 2)
    {
        acme_every_day_time = 2;
    }
    if (acme_every_day_time > 23)
    {
        acme_every_day_time = 23;
    }
    acme_every_day_time_reset = acme_every_day_time - 1;

    DEBUG_LOG("httpwatch run");


if(!http_watch_enable)
{
    //压力测试时候关闭异常检测，以免把压力测试流量当异常然后自杀进程。
    for (;;)
    {
        std::this_thread::sleep_for(std::chrono::seconds(10));
        if (isstop)
        {
            return;
        }
        DEBUG_LOG("httpwatch run");
    }
}

    // 5. Main event loop
    for (;;)
    {
        try
        {
            std::this_thread::sleep_for(std::chrono::seconds(5));

            // Thread pool adjustment
            httpwatch_adjust_thread_pool(updatetimetemp);

            // Memory monitoring
            httpwatch_memory_monitor(mysqlpool_time);

            // Collect thread pool errors
            if (clientrunpool.error_message.size() > 0)
            {
                std::unique_lock<std::mutex> logthoollock(log_mutex);
                error_loglist.push_back(clientrunpool.error_message);
                logthoollock.unlock();
                clientrunpool.error_message.clear();
            }

            DEBUG_LOG("pool thread tasknum:%d %d", clientrunpool.gettasknum(), clientrunpool.getlivenum());

#ifdef DEBUG
            clientrunpool.printthreads(false);
#endif

            // Flush logs
            httpwatch_flush_access_log(currentpath);
            httpwatch_flush_error_log(error_path);

            std::time_t t = std::time(nullptr);
            std::tm now_buf{};
#ifdef _WIN32
            bool time_ok = (localtime_s(&now_buf, &t) == 0);
#else
            bool time_ok = (localtime_r(&t, &now_buf) != nullptr);
#endif
            // 取不到本地时间（time_t 越界）时 now 置空，下面按小时/按分钟判定的几处整段跳过。
            // 失败时 now_buf 是全零的合法 tm，拿它去比小时会按 1900-01-01 00:00 误触发证书申请或定时重启。
            std::tm *now = time_ok ? &now_buf : nullptr;

            // MySQL pool maintenance
            if (now != nullptr)
            {
                httpwatch_mysql_pool_maintenance(mysqlpool_time, now, old_total_count);
            }

            // ACME task trigger
            if (now != nullptr && now->tm_hour == acme_every_day_time && is_run_acme)
            {
                is_run_acme = false;
                std::thread t_acme(&httpserver::acme_task, this);
                t_acme.detach();
            }
            if (now != nullptr && now->tm_hour == acme_every_day_time_reset)
            {
                is_run_acme = true;
            }

            // OCSP Stapling refresh
            if (mysqlpool_time % ocsp_interval_time == 9)
            {
                bool expect_idle = false;
                if (ocsp_refresh_running.compare_exchange_strong(expect_idle, true))
                {
                    std::thread t_ocsp([]()
                                       {
                                           refresh_all_ocsp_staples();
                                           ocsp_refresh_running.store(false); });
                    t_ocsp.detach();
                }
                else
                {
                    DEBUG_LOG("ocsp refresh still running, skip this round");
                }
            }

            // 会话 pzcache 过期回收：每 5 分钟一轮。
            // 会话存储无独立 sweep 线程，框架层兜底清 TTL 到期项；
            // 配合 save() 里的容量上限强制淘汰，两条防线一起防止匿名造会话撑爆内存。
            // Session pzcache expired-entry sweep every 5 min. Session storage has no
            // independent sweep thread — the framework tier must reclaim TTL-expired items.
            // Paired with the hard cap + forced eviction in save(), two defenses together
            // prevent anonymous DoS from growing memory unbounded.
            if (mysqlpool_time % 60 == 0)
            {
                http::pzcache<http::obj_val>::conn().remove_exptime();
            }

            mysqlpool_time += 1;
            DEBUG_LOG("clear mysql poll time:%d,client live:%d", mysqlpool_time, total_count.load());
            DEBUG_LOG("cron type:%c day:%d,hour:%d min:%d", cron_type, cron_day, cron_hour, now != nullptr ? now->tm_min : -1);

            // Cron reboot check (only after 40 cycles and within first 3 minutes)
            if (mysqlpool_time > 40 && now != nullptr)
            {
                httpwatch_check_cron_reboot(cron_type, cron_day, cron_hour, now);
            }

            // Clear timeout sessions
            if (mysqlpool_time % (clean_cron_min + 1) == 0)
            {
                is_clear_sock = true;
            }
            if (is_clear_sock)
            {
                httpwatch_clear_timeout_sessions(clean_cron_min, clean_cron_time_ago);
                is_clear_sock = false;
            }

            // 每 temp_live_time（默认 24 小时）清扫一次 temp_path，
            // 只删框架自己产生、且修改时间超过 temp_live_time 的落盘临时文件（pzraw_/pzup_）
            if (timeid() >= temp_clean_next_time)
            {
                temp_clean_next_time = timeid() + temp_live_time;
                httpwatch_clear_temp_files(temp_live_time);
                // 压缩缓存是另一个周期（默认 7 天），且必须递归进 statichtml 子树。
                // The compression cache has its own period (default 7d) and must recurse
                // into the statichtml subtree.
                httpwatch_clear_static_cache(CONST_HTTP_STATIC_CACHE_AGE_LIMIT);
            }

            // Watch status log
            if (mysqlpool_time % 128 == 0)
            {
                std::string error_msg_loop;
                error_msg_loop = "-- watch ";
                error_msg_loop.append(std::to_string(total_count.load()));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(total_http2_count.load()));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(total_http1_count.load()));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(get_date("%Y-%m-%d %X", static_cast<unsigned int>(t)));

                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(restart_process_num));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(restart_process_time_start));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(restart_process_time_end));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(mysqlpool_time));
                error_msg_loop.push_back(0x20);
                error_msg_loop.append(std::to_string(clean_cron_min));

                error_msg_loop.append(" --\n");
                std::unique_lock<std::mutex> logwlock(log_mutex);
                error_loglist.push_back(error_msg_loop);
                logwlock.unlock();
            }

            // ORM query log save
            if (mysqlpool_time % (CONST_ORM_QUERY_LOG_TIME + 1) == 0)
            {
                orm::orm_connect_mar_t &watch_conn = orm::get_orm_connect_mar();
                watch_conn.save_log(orm_log_file);
            }

            // Traffic statistics and restart file detection
            if (mysqlpool_time % 4 == 0)
            {
                if (istraffic)
                {
                    save_traffic_arrays();
                }

                if (fs::exists(traffic_switch_file))
                {
                    istraffic = true;
                }
                else
                {
                    istraffic = false;
                }
            }
            if (mysqlpool_time % 13 == 0)
            {
                if (fs::exists(restart_file))
                {
                    request_stop();
                    if (remove(restart_file.c_str()) == 0)
                    {
                        DEBUG_LOG(" -- remove restart_file -- ");
                    }
                }
            }
            if (mysqlpool_time % 13 == 0)
            {
                if (fs::exists(restart_ssl_file))
                {
                    DEBUG_LOG(" -- clearctx-- ");
                    sysconfigpath.clearctx();
                    if (remove(restart_ssl_file.c_str()) == 0)
                    {
                        DEBUG_LOG(" -- remove restart_ssl_file -- ");
                    }
                }
            }

            // Deadlock detection
            httpwatch_check_deadlock(plan_http1_exit, plan_http2_exit, old_ten_total_count, old_total_count);

            // Restart threshold check
            httpwatch_check_restart_threshold(restart_process_num,
                                              restart_process_time_start,
                                              restart_process_time_end,
                                              now,
                                              old_total_count);

            old_total_count = total_count.load();
        }
        catch (std::exception &e)
        {
            DEBUG_LOG("frame thread:%s", e.what());
        }
        if (isstop)
        {
            DEBUG_LOG("std::abort");
            break;
        }
    }
    DEBUG_LOG("httpwatch exit");
    // 看护线程自己退出说明框架内部坏了，宁可 abort 让 supervisor 重新拉起；
    // stop() 之后的收摊不算坏，那时 isstop 已置位，返回让 run() join 掉本线程
    if (!isstop)
    {
        std::terminate();
    }
}
void httpserver::acme_task()
{
    serverconfig &sysconfigpath        = getserversysconfig();
    unsigned int site_num              = static_cast<unsigned int>(sysconfigpath.sitehostinfos.size());
    server_loaclvar &static_server_var = get_server_global_var();
    std::this_thread::sleep_for(std::chrono::seconds(12));
    //--begin save acme log --
    std::string domain_log = static_server_var.log_path;
    if (domain_log.size() > 0 && domain_log.back() != '/')
    {
        domain_log.push_back('/');
    }
    domain_log.append("acme_log");

    bool is_success = std::filesystem::create_directories(domain_log);
    if (is_success)
    {
        fs::permissions(domain_log,
                        fs::perms::owner_all | fs::perms::group_all | fs::perms::others_read,
                        fs::perm_options::add);
    }
    domain_log.append("/acme");

    std::ofstream out_acme_log(domain_log, std::ios::app);
    if (out_acme_log.is_open())
    {
        out_acme_log << " begin acme task :" << get_date("%Y-%m-%d %X", timeid()) << "\n";
        out_acme_log.close();
    }
    //--end save acme log --

    site_num = site_num / 10;
    if (site_num < 5)
    {
        site_num = sysconfigpath.acme_every_num;
        if (site_num < 1)
        {
            site_num = 1;
        }
    }
    if (site_num > 30)
    {
        site_num = 30;
    }

    for (size_t i = 0; i < site_num; i++)
    {
        acme_update();
        std::this_thread::sleep_for(std::chrono::seconds(10));
    }

    std::string fullchain_target;
    fullchain_target = static_server_var.log_path;

    if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
    {
        fullchain_target.push_back('/');
    }
    fullchain_target.append("restart_ssl_config");

    std::ofstream outFile(fullchain_target, std::ios::trunc);
    if (outFile.is_open())
    {
        outFile << site_num;
        outFile.close();
    }
}
void httpserver::acme_update()
{
    serverconfig &sysconfigpath        = getserversysconfig();
    server_loaclvar &static_server_var = get_server_global_var();

    std::string acme_path;
    std::string conf_path;
    std::string webroot;
    std::vector<std::string> domains;
    std::string primary_domain;
    std::string domain;
    std::string error_message;
    conf_path = static_server_var.config_path;

    if (!std::filesystem::exists(conf_path))
    {
        //--begin save acme log --
        std::string domain_log = static_server_var.log_path;
        if (domain_log.size() > 0 && domain_log.back() != '/')
        {
            domain_log.push_back('/');
        }
        domain_log.append("acme_log");

        bool is_success = std::filesystem::create_directories(domain_log);
        if (is_success)
        {
            fs::permissions(domain_log,
                            fs::perms::owner_all | fs::perms::group_all | fs::perms::others_read,
                            fs::perm_options::add);
        }
        domain_log.append("/acme");

        std::ofstream out_acme_log(domain_log, std::ios::app);
        if (out_acme_log.is_open())
        {
            out_acme_log << "--[acme] The conf_path directory does not exist:" << conf_path << "--\n";
            out_acme_log.close();
        }
        //--end save acme log --
        return;
    }

    if (conf_path.size() > 0 && conf_path.back() != '/')
    {
        conf_path.push_back('/');
    }
    std::string acme_conf_file = conf_path + "acme.conf";
    acme_run acme;
    try
    {
        // 设置配置路径
        acme.set_acme_config_path(conf_path);
        {
            std::string domain_log = static_server_var.log_path;
            if (domain_log.size() > 0 && domain_log.back() != '/')
            {
                domain_log.push_back('/');
            }
            domain_log.append("acme_log");
            domain_log.append("/acme");
            std::ofstream out_acme_log(domain_log, std::ios::app);
            if (out_acme_log.is_open())
            {
                out_acme_log << "set_acme_config_path:" << acme_conf_file << "--\n";
                out_acme_log.close();
            }
        }

        if (!acme.load_acme_config(acme_conf_file))
        {
            //--begin save acme log --
            std::string domain_log = static_server_var.log_path;
            if (domain_log.size() > 0 && domain_log.back() != '/')
            {
                domain_log.push_back('/');
            }
            domain_log.append("acme_log");

            bool is_success = std::filesystem::create_directories(domain_log);
            if (is_success)
            {
                fs::permissions(domain_log,
                                fs::perms::owner_all | fs::perms::group_all | fs::perms::others_read,
                                fs::perm_options::add);
            }
            domain_log.append("/acme");

            std::ofstream out_acme_log(domain_log, std::ios::app);
            if (out_acme_log.is_open())
            {
                out_acme_log << "--[acme] Unable to load configuration file:" << acme_conf_file << "--\n";
                out_acme_log.close();
            }
            //--end save acme log --
            return;
        }

        // 检查邮箱
        if (acme.email.empty())
        {
            //--begin save acme log --
            std::string domain_log = static_server_var.log_path;
            if (domain_log.size() > 0 && domain_log.back() != '/')
            {
                domain_log.push_back('/');
            }
            domain_log.append("acme_log");

            bool is_success = std::filesystem::create_directories(domain_log);
            if (is_success)
            {
                fs::permissions(domain_log,
                                fs::perms::owner_all | fs::perms::group_all | fs::perms::others_read,
                                fs::perm_options::add);
            }
            domain_log.append("/acme");

            std::ofstream out_acme_log(domain_log, std::ios::app);
            if (out_acme_log.is_open())
            {
                out_acme_log << "--[acme] email is empty:" << acme_conf_file << "--\n";
                out_acme_log.close();
            }
            //--end save acme log --
            return;
        }

        for (size_t domain_num = 0; domain_num < sysconfigpath.sitehostinfos.size(); domain_num++)
        {
            if (!sysconfigpath.sitehostinfos[domain_num].is_acme)
            {
                //is not auto get ssl
                continue;
            }
            domains.clear();
            domain  = sysconfigpath.sitehostinfos[domain_num].mainhost;
            webroot = sysconfigpath.sitehostinfos[domain_num].wwwpath;
            if (domain.size() > 5 && domain[0] == 'w' && domain[1] == 'w' && domain[2] == 'w' && domain[3] == '.')
            {
                primary_domain = domain.substr(4);
                domains.push_back(primary_domain);
                domains.push_back(domain);
            }
            else
            {
                primary_domain = domain;
                domains.push_back(primary_domain);
                size_t pos_n           = domain.size() - 1;
                unsigned int dou_count = 0;

                //测试有几个点
                for (size_t k = 0; k < domain.size(); k++)
                {
                    if (domain[k] == '.')
                    {
                        dou_count++;
                    }
                }

                if (dou_count == 1)
                {
                    //可以加上www.一起申请
                    std::string wwwdomain = "www." + domain;
                    domains.push_back(wwwdomain);
                    domain = wwwdomain;
                }
                else if (dou_count == 2)
                {
                    //查看倒数第二个是不是　com net org gov edu
                    std::string subdomain;
                    pos_n = domain.size() - 1;
                    for (size_t k = pos_n; k > 0; k--)
                    {
                        if (domain[k] == '.')
                        {
                            auto nn = k;
                            k--;
                            subdomain.clear();

                            for (; k > 0; k--)
                            {
                                if (domain[k] == '.')
                                {
                                    //回退一个
                                    k++;
                                    break;
                                }
                            }
                            if (k < nn)
                            {
                                for (; k < nn; k++)
                                {
                                    subdomain.push_back(domain[k]);
                                }
                            }
                            if (subdomain == "com" || subdomain == "net" || subdomain == "org" || subdomain == "gov" || subdomain == "edu")
                            {
                                std::string wwwdomain = "www." + domain;
                                domains.push_back(wwwdomain);
                                domain = wwwdomain;
                            }
                            break;
                        }
                    }
                }
            }
            //介绍域名检查
            //输出cert证书目录
            acme.output_dir = acme.acme_path + "/" + primary_domain;
            if (!std::filesystem::exists(acme.acme_path))
            {
                bool is_success = std::filesystem::create_directories(acme.acme_path);
                if (is_success)
                {
                    fs::permissions(acme.acme_path,
                                    fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                                    fs::perm_options::replace);
                }
            }

            if (!std::filesystem::exists(acme.acme_path))
            {
                error_message = error_message + "--[acme] The acme_path directory does not exist:" + acme.acme_path + "--\n";
                //--begin save acme log --
                std::string domain_log = static_server_var.log_path;
                if (domain_log.size() > 0 && domain_log.back() != '/')
                {
                    domain_log.push_back('/');
                }
                domain_log.append("acme_log");

                bool is_success = std::filesystem::create_directories(domain_log);
                if (is_success)
                {
                    fs::permissions(domain_log,
                                    fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                                    fs::perm_options::replace);
                }
                domain_log.append("/acme");

                std::ofstream out_acme_log(domain_log, std::ios::app);
                if (out_acme_log.is_open())
                {
                    out_acme_log << error_message;
                    out_acme_log.close();
                }
                //--end save acme log --
                return;
            }
            // 创建输出目录
            bool is_success = std::filesystem::create_directories(acme.output_dir);
            if (is_success)
            {
                fs::permissions(acme.output_dir,
                                fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                                fs::perm_options::replace);
            }

            acme.set_webroot(webroot);
            acme.domains = domains;

            cert_validity_t cv = acme.check_domain_cert_pem(primary_domain);

            std::ostringstream oss;
            oss << "--[acme] webroot: " << webroot << "\n";
            oss << "--[acme] domain: " << primary_domain << "\n";
            if (!cv.is_expired)
            {
                oss << "--[acme] days remain: " << cv.days_remaining << " save path:" << acme.output_dir << "\n";
                if (cv.days_remaining > acme.days_remain)
                {
                    oss << "\nThe certificate is still within its validity period (days remain " << cv.days_remaining << " day)\n";
                    error_message.append(oss.str());
                    continue;
                }
                oss << "The certificate is about to expire, starting the reapplication process ..\n";
            }
            else
            {
                oss << "--[acme] The certificate does not exist or has expired. Initiating application ..\n";
            }

            bool ok = acme.run();

            if (ok)
            {
                oss << "--[acme] Certificate application successful!\n";
            }
            else
            {
                oss << "--[acme] failed!\n";
                oss << acme.message_debug;
                error_message = oss.str();

                //--begin save acme log --
                std::string domain_log = static_server_var.log_path;
                if (domain_log.size() > 0 && domain_log.back() != '/')
                {
                    domain_log.push_back('/');
                }
                domain_log.append("acme_log");

                is_success = std::filesystem::create_directories(domain_log);
                if (is_success)
                {
                    fs::permissions(domain_log,
                                    fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                                    fs::perm_options::replace);
                }
                domain_log.append("/");
                domain_log.append(primary_domain);

                std::ofstream out_acme_log(domain_log, std::ios::app);
                if (out_acme_log.is_open())
                {
                    out_acme_log << acme.message_debug;
                    out_acme_log.close();
                    error_message.append("--[acme] save acme log ok\n");
                }
                else
                {
                    error_message.append("--[acme] save acme log faild\n");
                }
                //--end save acme log --
                break;
            }

            error_message = oss.str();
            oss.str("");

            //--begin save acme log --
            std::string domain_log = static_server_var.log_path;
            if (domain_log.size() > 0 && domain_log.back() != '/')
            {
                domain_log.push_back('/');
            }
            domain_log.append("acme_log");

            is_success = std::filesystem::create_directories(domain_log);
            if (is_success)
            {
                fs::permissions(domain_log,
                                fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                                fs::perm_options::replace);
            }
            domain_log.append("/");
            domain_log.append(primary_domain);

            std::ofstream out_acme_log(domain_log, std::ios::app);
            if (out_acme_log.is_open())
            {
                out_acme_log << acme.message_debug;
                out_acme_log.close();
                error_message.append("--[acme] save acme log ok\n");
            }
            else
            {
                error_message.append("--[acme] save acme log faild\n");
            }
            //--end save acme log --

            try
            {
                // 如果目标已存在则覆盖（注意：copy_file 默认不会覆盖，需指定选项）

                std::string fullchain = acme.output_dir;
                if (fullchain.size() > 0 && fullchain.back() != '/')
                {
                    fullchain.push_back('/');
                }
                fullchain.append("fullchain.pem");
                std::string fullchain_target = conf_path;
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append(primary_domain);
                fullchain_target.append(".pem");

                std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                //项目目录也复制一份
                fullchain_target = dir_name(static_server_var.log_path);
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append("conf");
                if (std::filesystem::exists(fullchain_target))
                {
                    fullchain_target.append("/");
                    fullchain_target.append(primary_domain);
                    fullchain_target.append(".pem");
                    std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                }

                //privkey.pem
                fullchain = acme.output_dir;
                if (fullchain.size() > 0 && fullchain.back() != '/')
                {
                    fullchain.push_back('/');
                }
                fullchain.append("privkey.pem");

                fullchain_target = conf_path;
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append(primary_domain);
                fullchain_target.append(".key");

                std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                //项目目录也复制一份
                fullchain_target = dir_name(static_server_var.log_path);
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append("conf");
                if (std::filesystem::exists(fullchain_target))
                {
                    fullchain_target.append("/");
                    fullchain_target.append(primary_domain);
                    fullchain_target.append(".key");
                    std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                }

                //cert.pem
                fullchain = acme.output_dir;
                if (fullchain.size() > 0 && fullchain.back() != '/')
                {
                    fullchain.push_back('/');
                }
                fullchain.append("cert.pem");

                fullchain_target = conf_path;
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append(primary_domain);
                fullchain_target.append(".crt");

                std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                //项目目录也复制一份
                fullchain_target = dir_name(static_server_var.log_path);
                if (fullchain_target.size() > 0 && fullchain_target.back() != '/')
                {
                    fullchain_target.push_back('/');
                }
                fullchain_target.append("conf");
                if (std::filesystem::exists(fullchain_target))
                {
                    fullchain_target.append("/");
                    fullchain_target.append(primary_domain);
                    fullchain_target.append(".crt");
                    std::filesystem::copy_file(fullchain, fullchain_target, fs::copy_options::overwrite_existing);
                }

                break;
            }
            catch (const fs::filesystem_error &e)
            {
                error_message.append("--[acme] filesystem_error ");
                error_message.append(e.what());
                error_message.append("\n");
            }
            std::this_thread::sleep_for(std::chrono::seconds(3));

            break;
        }
    }
    catch (const std::exception &e)
    {
        error_message.append("--[acme] exception ");
        error_message.append(e.what());
        error_message.append("\n");
    }

    //--begin save acme log --
    std::string domain_log = static_server_var.log_path;
    if (domain_log.size() > 0 && domain_log.back() != '/')
    {
        domain_log.push_back('/');
    }
    domain_log.append("acme_log");

    bool is_success = std::filesystem::create_directories(domain_log);
    if (is_success)
    {
        fs::permissions(domain_log,
                        fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all,
                        fs::perm_options::replace);
    }
    domain_log.append("/acme");

    std::ofstream out_acme_log(domain_log, std::ios::app);
    if (out_acme_log.is_open())
    {
        out_acme_log << error_message;
        out_acme_log.close();
    }
    //--end save acme log --
}

void httpserver::save_traffic_arrays()
{
    server_loaclvar &static_server_var = get_server_global_var();
    std::string currentpath            = static_server_var.log_path;

    if (currentpath.size() > 0 && currentpath.back() != '/')
    {
        currentpath.push_back('/');
    }
    currentpath.append("traffic.log");

    if (!traffic_arrays.empty())
    {
        fd_handle fd(pz_fd_open(currentpath.c_str(), O_WRONLY | O_CREAT | O_APPEND | PZ_O_BINARY, 0666));
        if (!fd)
        {
            return;
        }

#ifdef _WIN32
        auto native_handle = (HANDLE)_get_osfhandle(fd);
        if (!LockFile(native_handle, 0, 0, 0, MAXDWORD))
        {
            return;
        }
#else
        struct flock lockstr = {};
        lockstr.l_type       = F_WRLCK;
        lockstr.l_whence     = SEEK_END;
        lockstr.l_start      = 0;
        lockstr.l_len        = 0;
        lockstr.l_pid        = 0;

        if (fcntl(fd, F_SETLK, &lockstr) == -1)
        {
            return;
        }
#endif
        std::unique_lock<std::mutex> loglock(log_mutex);
        std::size_t n_write = pz_write_all(fd, traffic_arrays.data(), traffic_arrays.size());
        if (n_write == traffic_arrays.size())
        {
            traffic_arrays.clear();
        }
        loglock.unlock();

#ifdef _WIN32
        UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
        lockstr.l_type = F_UNLCK;
        fcntl(fd, F_SETLK, &lockstr);
#endif
    }
}

void httpserver::set_thread_priority(std::thread &thread, int priority)
{
    auto native_handle = thread.native_handle();

#ifdef _WIN32
    SetThreadPriority(native_handle, priority);
#elif defined(__APPLE__)
    // macOS: pthread_set_qos_class_self_np only affects the calling thread,
    // so QoS is set inside each thread entry function instead.
    (void)native_handle;
    (void)priority;
#else
    // Linux/POSIX: try SCHED_RR with given priority, fallback to SCHED_OTHER
    struct sched_param sch;
    sch.sched_priority = priority;
    if (pthread_setschedparam(native_handle, SCHED_RR, &sch) != 0)
    {
        // Fallback: no permission or unsupported, reset to SCHED_OTHER priority 0
        sch.sched_priority = 0;
        pthread_setschedparam(native_handle, SCHED_OTHER, &sch);
    }
#endif
}

// 常驻出站客户端的按段软开关：conf 里该段 enable = 0 ⇒ 进程起来时不 spawn 这条重连循环。
// 键缺失或值为空都算 1——现有 conf 全都没写过它，默认必须维持今天"每条都启动"的行为。
// 真值拼写与各模块配置层里的 parse_bool 一致（1/true/True/TRUE/On/ON），其余写法按 0 处理，
// 所以跳过那行日志把原文一起打出来：写成 enable = yes 时能一眼看出是被这个开关关掉的。
[[maybe_unused]] static bool resident_client_enabled(const char *log_tag, const std::string &reg_name, const std::string &section, const std::string &enable_raw)
{
    if (enable_raw.empty() || enable_raw == "1" || enable_raw == "true" || enable_raw == "True" ||
        enable_raw == "TRUE" || enable_raw == "On" || enable_raw == "ON")
        return true;
    fprintf(stderr, "[%s] skip '%s' sec=%s enable=%s\n", log_tag, reg_name.c_str(), section.c_str(), enable_raw.c_str());
    return false;
}

void httpserver::run(const std::string &sysconfpath)
{
    bool startup_ready = false;
    try
    {
        isstop = stop_requested.load();

#ifdef _WIN32
        process_id = static_cast<unsigned int>(::_getpid());
#else
        process_id = static_cast<unsigned int>(::getpid());
#endif
        process_id_str = std::to_string(process_id) + "_";

        // get_client_context_obj 是"首个调用者定型"的单例（默认参数 nullptr）。
        // 必须在任何 acceptor / worker 线程以及配置加载里的无参调用之前，用真 io_context
        // 把它构造出来；否则先到的调用会把 ioc 永久钉成 nullptr，后续 make_strand(*ioc)
        // 会在第一个用到出站客户端的请求上崩掉。这个顺序不能靠 sleep 兜。
        get_client_context_obj(io_context);

        serverconfig &sysconfigpath = getserversysconfig();
        // 命令行显式路径由 init_path 优先解析；为空时走 cwd/系统默认探测链。
        // main_dev 已预置 configfile 且 sysconfpath 是同一目录时，init_path 会
        // 再次解析该目录，结果一致。
        sysconfigpath.init_path(sysconfpath);

        if (sysconfigpath.configfile.empty())
        {
            LOG_ERROR << " specify server.conf fullpath,example: ./xxx_run /etc/paozhu/server.conf " << LOG_END;
            std::this_thread::sleep_for(std::chrono::seconds(3));
            return;
        }

        // 静态文件内存缓存上限：serverconfig 已保证 global >=512 且 local <= global。
        // 必须在任何请求线程/acceptor 启动前装载，之后运行期只读。
        STATIC_MEM_MAX_ENTRIES      = sysconfigpath.static_file_cache_numtotal;
        STATIC_MEM_LOCAL_MAX_ENTRIES = sysconfigpath.static_file_threadcachenum;
        // 静态文件进内存缓存（L1）的单文件上限：server.conf [default]
        // static_cache_file_size(KB)，缺键 512K 保持旧行为，解析期已钳在 [512, 8192]。
        STATIC_MEM_MAX_FILE_SIZE = sysconfigpath.static_cache_file_size * 1024;
        // 内存缓存总开关：server.conf [default] static_file_enable=1 开启
        static_file_enable = sysconfigpath.static_file_enable;
        // 压缩发送总开关：server.conf [default] send_compress_enable，缺键=开启，0/f/F=关闭
        send_compress_enable = sysconfigpath.send_compress_enable;
        // 请求日志开关：server.conf [default] log_enable，缺键=关闭
        log_enable = sysconfigpath.log_enable;
        // httpwatch 定时任务开关：server.conf [default] http_watch_open，缺键=开启
        http_watch_enable = sysconfigpath.http_watch_enable;

        // — v6 router 初始化 —
        router_init_sites();
        _initauto_all_httputils();
        _inithttpmethodregto();
        _inithttpmethodregto_pre();
        // 常驻客户端停机自检页默认不挂，server.conf [default] resident_client_show = 1 才注册
        if (sysconfigpath.resident_client_show)
        {
            reg_resident_stop_route();
        }
        // conf 解析期注册表还是空的，钩子名的存在性只能在这里补验
        get_router().validate_site_hooks();

#ifdef ENABLE_REDIS
        // 用当前 server.conf 全路径推导同目录下的 redis.conf。
        // client_context 已在 run() 顶部用真 io_context 构造，这里仍显式传自己的 io_context，
        // 不依赖任何"首次调用者"语义。
        if (!pz::redis::load_redis_config(*io_context, sysconfigpath.configfile))
        {
            std::cerr << "[redis] redis.conf load failed or missing, redis disabled" << std::endl;
        }
#endif

#ifdef ENABLE_WEBSOCKETS_CLIENT
        http::load_websockets_config(sysconfigpath.configfile);
#endif

#ifdef ENABLE_SOCKETS_CLIENT
        http::load_sockets_config(sysconfigpath.configfile);
#endif

#ifdef ENABLE_MQTT_CLIENT
        http::load_mqtt_config(sysconfigpath.configfile);
#endif

        server_ip6_listen                  = sysconfigpath.ip6_enable;
        server_loaclvar &static_server_var = get_server_global_var();

        debug_log::instance().setDebug(!static_server_var.deamon_enable);
        debug_log::instance().setLogfile(static_server_var.log_path);

        rate_limit_status = static_server_var.rate_limit_status;
        // 限速阈值由 accept 线程和 ratelimiter 无锁读取，必须在起线程之前装载并校正完毕。
        init_rate_limit_config();

#ifdef DEBUG
        static_server_var.show_visitinfo = true;
#endif

        sendqueue &send_cache = get_sendqueue();
        send_cache.inti_sendqueue(512);
        auto &link_cache = get_client_data_cache();
        link_cache.inti_sendqueue(1024);

        VIEW_REG &viewreg = get_viewmetholdreg();
        _initview_method_regto(viewreg);

        WEBSOCKET_REG &wsreg = get_websocket_reg();
        _initwebsocketmethodregto(wsreg);

        HTTP_SOCKET_REG &hsock = get_http_socket_reg();

        _inithttpsocketmethodregto(hsock);

        // 注册键统一成带前导 '/' 的形状（和 HTTP 路径、握手串一个习惯）：
        // sockets_method_reg.hpp 里写 "mytestsocket" 还是 "/mytestsocket" 都一样，
        // 裸 TCP 握手侧只需要拼一次 '/' 就能查到（client_tcp_loop）。
        for (auto hsock_iter = hsock.begin(); hsock_iter != hsock.end();)
        {
            if (!hsock_iter->first.empty() && hsock_iter->first.front() == '/')
            {
                ++hsock_iter;
                continue;
            }
            std::string slashed_key = "/" + hsock_iter->first;
            if (hsock.count(slashed_key) > 0)
            {
                ++hsock_iter;
                continue;
            }
            hsock.emplace(slashed_key, std::move(hsock_iter->second));
            hsock_iter = hsock.erase(hsock_iter);
        }

        // 本进程可用的 CPU 数：亲和性 + cgroup 配额，语义对齐 Rust 的
        // available_parallelism()。hardware_concurrency() 在 cpuset 容器里返回
        // 宿主核数，按它起 ioc 会成倍超配。
        total_count = available_cpu_count();

        // cothreadnum 是核数以下的可选上限（配低可降 p99）；0 = 不限制
        const unsigned int co_cap = sysconfigpath.get_co_thread_num();
        if (co_cap > 0 && co_cap < total_count)
        {
            total_count = co_cap;
        }

        if (total_count < 4)
        {
            total_count = 4;
        }
        if (total_count > sysconfigpath.ioc_thread_num)
        {
            total_count = sysconfigpath.ioc_thread_num;
        }
        if (total_count < 1)
        {
            total_count = 1;
        }

        // DB 初始化在起任何工作/监听线程之前完成；失败的 tag 跳过，server 照常启动。
        // RBAC 判定钩子由业务入口在 run() 之前装好，这里不涉及。
        //
        // HTTP 侧一个 ioc 一组 run 线程，个数由上面的公式定。
        // ORM 在起线程前注入这组 ioc，连接、waiter 与业务续体共用执行域。
        io_contexts.clear();
        io_contexts.emplace_back(io_context);

        for (std::size_t i = 1; i < total_count; ++i)
        {
            io_contexts.emplace_back(std::make_shared<asio::io_context>(0));
        }

        {
            std::string startup_orm_log;
            startup_orm_init(io_contexts, startup_orm_log);
        }

        // peer_pool 按 io_contexts 分槽：每个 ioc 一个 PeerPoolSlot
        peer_pool_slots.clear();
        peer_pool_slots.reserve(io_contexts.size());
        for (std::size_t i = 0; i < io_contexts.size(); ++i)
        {
            peer_pool_slots.emplace_back(std::make_unique<PeerPoolSlot>());
        }

        startup_ready = true;

        // 每个 ioc 一份 work_guard：少了它该 ioc 的 run() 立刻返回，
        // 落在它上面的业务协程、门闩退避定时器与框架定时循环都不会再推进。
        std::vector<asio::executor_work_guard<asio::io_context::executor_type>> workers;
        workers.reserve(io_contexts.size());
        for (auto &one_ioc : io_contexts)
        {
            workers.emplace_back(one_ioc->get_executor());
        }

        // 到场计数栅栏：每条 run 线程进 ioc->run() 前报到一次，端口开放前等到全员到场，
        // 用确定性判定替代原来的固定启动 sleep。
        unsigned int runthreads_arrived = 0;
        std::mutex arrived_mu;
        std::condition_variable arrived_cv;
        for (std::size_t i = 0; i < io_contexts.size(); ++i)
        {
            unsigned int per_ioc_num = sysconfigpath.per_ioc_thread_num;

            if (per_ioc_num < 1)
            {
                per_ioc_num = 1;
            }
            for (std::size_t j = 0; j < per_ioc_num; ++j)
            {
                runthreads.emplace_back(
                    [ioc = io_contexts[i], this, &runthreads_arrived, &arrived_mu, &arrived_cv]()
                    {
                        {
                            std::lock_guard<std::mutex> lock(arrived_mu);
                            ++runthreads_arrived;
                        }
                        arrived_cv.notify_all();
#ifdef DEBUG
                        std::ostringstream oss;
                        oss << std::this_thread::get_id();
                        std::string tempthread = oss.str();
                        DEBUG_LOG("frame thread:%s", tempthread.c_str());
#endif
                        for (;;)
                        {
                            try
                            {
                                ioc->run();
                            }
                            catch (...)
                            {
                            }
                            if (isstop)
                                break;
                        }
                    });
            }
        }
        // 期望数在这里快照：httpwatch 之后会增删 runthreads，栅栏只等本批 ioc run 线程。
        const unsigned int runthreads_expected = static_cast<unsigned int>(runthreads.size());
#ifdef ENABLE_REDIS
        // 这批线程就是 redis 协程路跑在上面的人手，池的线程数统计照它来（跑在线程上，不由池自己管）。
        pz::redis::get_redis_pool().set_worker_count(static_cast<unsigned int>(runthreads.size()));
#endif
        total_count              = 0;
        clientrunpool.io_context = io_context.get();
        // 共享状态（限速阈值、client_context 单例）已在上面单线程阶段就绪，
        // 这几条线程谁先跑起来都不影响正确性，无需 sleep 做顺序兜底。
        std::thread httpwatch(std::bind(&httpserver::httpwatch, this));
        std::thread ratelimiter(std::bind(&httpserver::ratelimiter, this));

        // 优先级设置提前到 sleep 之前：httpwatch 从启动起就跑在高优先级，
        // 而不是等这 100ms 过去才提优先级（那段窗口内它按默认优先级运行）。
        // macOS 由各线程入口函数里的 QoS 负责，set_thread_priority 在该平台是空操作。
#if !defined(_WIN32)
        if(http_watch_enable)
        {
            set_thread_priority(httpwatch, 50);
        }
#endif

        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        {
            client_context &client_context = get_client_context_obj();
            client_context.run();
        }

        for (int i = 0; i < 1; ++i)
        {
            websocketthreads.emplace_back(std::bind(&httpserver::websocket_loop, this, i));
        }

#ifdef ENABLE_REDIS_CLIENT
        http::_initredissubpubregto(pz::redis::get_redis_subpub_reg());
        fprintf(stderr, "[redis_subpub] init: registered %zu clients\n", pz::redis::get_redis_subpub_reg().size());
        for (auto &[_name, factory] : pz::redis::get_redis_subpub_reg())
        {
            auto client = factory();
            if (!client)
                continue;
            if (!resident_client_enabled("redis_subpub", _name, client->section_name(), pz::redis::get_redis_config().raw_field(client->section_name(), "enable")))
                continue;
            asio::co_spawn(*this->io_context,
                           this->async_redis_subpub_loop(client),
                           asio::detached);

            {
                std::lock_guard<std::mutex> lk(this->redis_subpub_task_mutex);
                this->redis_subpub_tasks.push_back(client);
            }
        }
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
        http::_initwssubpubregto(http::get_ws_subpub_reg());
        fprintf(stderr, "[ws_subpub] init: registered %zu clients\n", http::get_ws_subpub_reg().size());
        for (auto &[_name, factory] : http::get_ws_subpub_reg())
        {
            auto client = factory();
            if (!client)
                continue;
            if (!resident_client_enabled("ws_subpub", _name, client->section_name(), http::get_websockets_config().raw_field(client->section_name(), "enable")))
                continue;
            asio::co_spawn(*this->io_context,
                           this->async_ws_subpub_loop(client),
                           asio::detached);
            {
                std::lock_guard<std::mutex> lk(this->ws_subpub_task_mutex);
                this->ws_subpub_tasks.push_back(client);
            }
        }
#endif
#ifdef ENABLE_SOCKETS_CLIENT
        http::_initsockssubpubregto(http::get_sock_subpub_reg());
        fprintf(stderr, "[sock_subpub] init: registered %zu clients\n", http::get_sock_subpub_reg().size());
        for (auto &[_name, factory] : http::get_sock_subpub_reg())
        {
            auto client = factory();
            if (!client)
                continue;
            if (!resident_client_enabled("sock_subpub", _name, client->section_name(), http::get_sockets_config().raw_field(client->section_name(), "enable")))
                continue;
            fprintf(stderr, "[sock_subpub] spawning loop for '%s' sec=%s\n", _name.c_str(), client->section_name().c_str());
            asio::co_spawn(*this->io_context,
                           this->async_sock_subpub_loop(client),
                           asio::detached);
            {
                std::lock_guard<std::mutex> lk(this->sockets_clients_mutex);
                this->sockets_clients.push_back(client);
            }
        }
#endif
#ifdef ENABLE_MQTT_CLIENT
        http::_initmqttsubpubregto(http::get_mqtt_subpub_reg());
        fprintf(stderr, "[mqtt_subpub] init: registered %zu clients\n", http::get_mqtt_subpub_reg().size());
        for (auto &[_name, factory] : http::get_mqtt_subpub_reg())
        {
            auto client = factory();
            if (!client)
                continue;
            if (!resident_client_enabled("mqtt_subpub", _name, client->section_name(), http::get_mqtt_config().raw_field(client->section_name(), "enable")))
                continue;
            fprintf(stderr, "[mqtt_subpub] spawning loop for '%s' sec=%s\n", _name.c_str(), client->section_name().c_str());
            asio::co_spawn(*this->io_context,
                           this->async_mqtt_subpub_loop(client),
                           asio::detached);
            {
                std::lock_guard<std::mutex> lk(this->mqtt_clients_mutex);
                this->mqtt_clients.push_back(client);
            }
        }
#endif

        // 端口开放前等 run 线程全员到场（替代原 150ms 固定 sleep）：
        // 线程启动是毫秒级，5s 上限纯兜底——超时不拦启动，只留痕。
        {
            std::unique_lock<std::mutex> arrived_lock(arrived_mu);
            if (!arrived_cv.wait_for(arrived_lock, std::chrono::seconds(5),
                                     [&]() { return runthreads_arrived >= runthreads_expected || isstop.load(); }))
            {
                std::cerr << "paozhu warn: only " << runthreads_arrived << "/" << runthreads_expected
                          << " frame threads reported within 5s" << std::endl;
            }
        }

        runtime_ready.store(true, std::memory_order_relaxed);
        if (start_accept_pool(sysconfigpath.socket_accept_num))
        {
            std::unique_lock<std::mutex> stop_lock(stop_mutex);
            stop_condition.wait(stop_lock, [this]() { return isstop.load(); });
        }
        stop();

        for (int i = 0; i < 1; ++i)
        {
            if (websocketthreads[i].joinable())
            {
                websocketthreads[i].join();
            }
        }
        // httpwatch 是这里的局部 thread：析构 joinable 的 std::thread 会直接 std::terminate，
        // 所以 stop() 之后必须 join 它（它按 isstop 退出，见 httpwatch() 主循环）。
        // 放在 join runthreads 之前：httpwatch 会增删 runthreads，先收口再收线程池。
        if (httpwatch.joinable())
        {
            httpwatch.join();
        }
        for (size_t i = 0; i < runthreads.size(); ++i)
        {
            if (runthreads[i].joinable())
            {
                runthreads[i].join();
            }
        }
        if (ratelimiter.joinable())
        {
            ratelimiter.join();
        }
        std::list<std::shared_ptr<client_session>> abandoned_rate_sessions;
        {
            std::lock_guard<std::mutex> lock(socket_session_lists_mutex);
            abandoned_rate_sessions.swap(socket_session_wait_rate);
        }
        rate_queue_count.store(0, std::memory_order_relaxed);
        for (const auto &peer : abandoned_rate_sessions)
        {
            if (peer->isssl)
                total_http2_count.fetch_sub(1, std::memory_order_relaxed);
            else
                total_http1_count.fetch_sub(1, std::memory_order_relaxed);
        }
        abandoned_rate_sessions.clear();
    }
    catch (std::exception &e)
    {
        LOG_ERROR << " httpserver Exception " << e.what() << LOG_END;
        if (!startup_ready)
        {
            std::cerr << "paozhu startup failed: " << e.what() << std::endl;
            throw;
        }
    }
    DEBUG_LOG("httpserver exit!");
}
asio::io_context &httpserver::get_ctx()
{
    return *io_context;
}
void httpserver::stop()
{
    if (!runtime_ready.load(std::memory_order_relaxed))
    {
        request_stop();
        return;
    }
    std::call_once(server_stop_once, [this]()
                   {
                       // ORM 先收：关空闲连接，再停 HTTP ioc。共用模式下 orm_io_host().stop() 是空操作。
                       std::string orm_stop_log = orm::init_orm_conn_pool_release();
                       if (!orm_stop_log.empty())
                       {
                           std::unique_lock<std::mutex> lock(log_mutex);
                           error_loglist.emplace_back(orm_stop_log);
                       }

                       request_stop();
                       rate_limit_condition.notify_all();// 叫醒 ratelimiter 检查 isstop
                       stop_accept_pool();
                       client_context &client_context = get_client_context_obj();
                       client_context.stop();
                       websocketcondition.notify_all();
                       clientrunpool.stop();
#ifdef ENABLE_REDIS
                       // 现在共用框架 io_context，进程退出时 io_context.stop() 自然收掉所有协程，无需单独 stop redis pool
#endif
                       // 每个 ioc 都要停：工作线程的 run() 靠这个返回，漏一个那条槽上的协程就不散场。
                       for (auto &one_ioc : io_contexts)
                       {
                           one_ioc->stop();
                       }
                       io_context->stop();
                       DEBUG_LOG("httpserver stop!");
                       {
                           std::unique_lock<std::mutex> lock(log_mutex);
                           error_loglist.emplace_back("-- httpserver stopped\n");
                       }
                   });
}

unsigned int http::httpserver::socket_broadcast(unsigned int groupid, std::string_view payload)
{
    // 把同组 peer 先摘到本地 vector，锁里只做 shared_ptr 搬运，不调 send()
    std::vector<std::shared_ptr<socket_api>> targets;
    {
        std::lock_guard<std::mutex> lk(socket_task_mutex);
        for (auto &w : sockettasks)
        {
            auto p = w.lock();
            if (p && !p->isclose && p->session_sock && !p->session_sock->isclose &&
                p->groupid == groupid)
            {
                targets.push_back(p);
            }
        }
    }
    // 在锁外调 send()（send 会 post_write，而 socket_task_mutex 不允许重入）。
    // 返回成功 send 的 peer 数。
    unsigned int sent = 0;
    for (auto &p : targets)
    {
        if (p->send(payload))
        {
            ++sent;
        }
    }
    return sent;
}
}// namespace http
