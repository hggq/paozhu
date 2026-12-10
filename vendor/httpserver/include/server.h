#pragma once
#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <asio.hpp>
#include <asio/ssl.hpp>
#include <asio/io_context.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

#include <cstdlib>
#include <fstream>
#include <algorithm>
// #include <sys/types.h>
// #include <sys/stat.h>

// #ifndef _MSC_VER
// #include <sys/fcntl.h>
// #include <unistd.h>
// #endif

// #ifndef _WIN32
// #include <sys/wait.h>
// #endif

// #ifdef WIN32
// #define stat _stat
// #endif

#include <array>
#include <iostream>
#include <ctime>
#include <map>
#include <map>
#include <thread>
#include <mutex>
#include <filesystem>
#include <future>
#include <functional>
#include <stdexcept>

#include "zlib.h"
#include "terminal_color.h"
#include "http_socket.h"
#include "client_session.h"
#include "mqtt_frame.h"
#include "mqtt_session.h"
#include "mqtt_api.h"
#ifdef ENABLE_REDIS_CLIENT
#include "redis_subpub.h"
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
#include "ws_subpub_reg.h"
#endif
#ifdef ENABLE_SOCKETS_CLIENT
#include "http_socket_client.h"
#include "sock_subpub_reg.h"
#endif
#ifdef ENABLE_MQTT_CLIENT
#include "mqtt_subpub_reg.h"
#endif
#include "http2_parse.h"
#include "func.h"
#include "threadpool.h"
#include "httppeer.h"
#include "http2_flow.h"
#include "http1_send_queue_pool.h"
#include "orm_conn_pool.h"
// namespace this_coro = asio::this_coro;

namespace http
{

namespace fs = std::filesystem;
struct http2_compress_job;
class httpserver
{
  public:
    httpserver() {}
    asio::awaitable<void> clientpeerfun(std::shared_ptr<client_session>, bool isssl);
    asio::awaitable<unsigned int> client_http1_loop(bool isssl, unsigned int readnum, std::shared_ptr<client_session>);
    asio::awaitable<unsigned int> client_http2_loop(unsigned int offset, unsigned int readnum,
                                                    std::shared_ptr<client_session>,
                                                    std::shared_ptr<http2parse>);
    // HTTP/2 统一入口（明文直连 / TLS ALPN h2 / h2c 升级三条路径共用）：补读并校验 24 字节连接前言、
    // 必要时追加 h2c 首帧，再初始化 HTTP/2 发送设施、启动 ring_client_http2_send_loop、回 SETTINGS，最后进入 client_http2_loop。
    // 返回 3 表示进入失败（连接已不可用）。
    //
    // Unified HTTP/2 entry shared by all three paths (cleartext direct / TLS ALPN h2 / h2c upgrade):
    // read and verify the 24-byte connection preface, append the h2c first frame if needed,
    // then initialize the HTTP/2 send facilities, start ring_client_http2_send_loop, reply SETTINGS,
    // and finally enter client_http2_loop. Returns 3 on enter failure (connection no longer usable).
    asio::awaitable<unsigned int> client_h2_enter(std::shared_ptr<client_session>, unsigned int &readnum, std::string_view h2c_first_request);
    // 记录首包阶段的错误日志（客户端 ip/port + 已读到的原始字节）。
    // Log an error snapshot at the first-packet stage (client ip/port + raw bytes already read).
    void log_client_first_error(std::shared_ptr<client_session>, unsigned int readnum);
    asio::awaitable<unsigned int> client_websocket_loop(std::shared_ptr<httppeer>, std::shared_ptr<websocket_t>, std::shared_ptr<client_session>);
    asio::awaitable<unsigned int> client_rpc_loop(unsigned int readnum, std::shared_ptr<client_session>);
    asio::awaitable<unsigned int> client_tcp_loop(unsigned int readnum, std::shared_ptr<client_session>);
    asio::awaitable<unsigned int> client_mqtt_loop(unsigned int readnum, std::shared_ptr<client_session>);
    asio::awaitable<void> handle_mqtt_subscribe(std::shared_ptr<http::mqtt_session>,
                                                std::shared_ptr<http::mqtt_api>,
                                                const http::mqtt_session::packet &,
                                                std::function<void(http::mqtt_reason)>);
    asio::awaitable<void> handle_mqtt_publish(std::shared_ptr<http::mqtt_session>,
                                              std::shared_ptr<http::mqtt_api>,
                                              const http::mqtt_session::packet &,
                                              std::function<void(http::mqtt_reason)>);

    // 同步业务钩子交给业务线程池（clientrunpool）跑的收口：钩子在池线程执行，续体回到本连接的协程，
    // 所以协议报文的先后次序照旧。抛出与"池没接单"都算业务没给出结论——bool 钩子按否决处理
    // （fail-closed），void 钩子只记日志，两种都不踢连接。
    asio::awaitable<bool> co_sync_hook_bool(const char *, std::function<bool()>, const std::shared_ptr<client_session> &);
    asio::awaitable<void> co_sync_hook_void(const char *, std::function<void()>, const std::shared_ptr<client_session> &);
    // socket 的 on_close 三条出口收敛成的唯一提交点；协程版业务直接走 async_on_close。
    asio::awaitable<void> co_socket_on_close(const std::shared_ptr<socket_api> &,
                                             const std::shared_ptr<client_session> &);
    // socket 入站（同步钩子那一档）唯一的投递点：片进这条连接自己的接收队列，队列满就停读歇拍
    // 等它退下去（一片不丢），然后投一条任务给业务线程池、立刻返回。
    // 返回 false 表示这条连接不能再收了：歇满上限（已置 isclose 并写过日志）或会话已读错，
    // 调用方直接走关闭路径。
    asio::awaitable<bool> co_socket_inbound_push(const std::shared_ptr<socket_api> &,
                                                 const std::shared_ptr<client_session> &,
                                                 socket_data_list_t &&);

    unsigned int make_h2c_header(std::shared_ptr<httppeer> peer, std::shared_ptr<client_session>, std::string &log_item);
    asio::awaitable<void>
        sslhandshake(std::shared_ptr<client_session>);

    // PHP 处理：找 php_root_document 里的 .php 文件 / 重写规则。
    // 返回 true → 已设 compress=10/linktype，调用方走 fastcgi；
    // 返回 false → 没找到，调用方发 404。不查路由表、不碰磁盘静态文件判断。
    bool check_php_dispatch(std::shared_ptr<httppeer>);

    // void http2pool(int threadid);
    asio::awaitable<void> http2_fastcgi(std::shared_ptr<httppeer>);
    asio::awaitable<void> http2loop(std::shared_ptr<httppeer>);
    asio::awaitable<void> http2_send_response(std::shared_ptr<httppeer> peer);

    asio::awaitable<void> http2_co_send_file(std::shared_ptr<httppeer> peer);
    asio::awaitable<void> http2_co_send_304(std::shared_ptr<httppeer> peer, const std::string &etag, const std::string &content_type);
    // l2_already_missed：调用方已确认 L2 不存在/不可用；L2 存在但超内存上限时传 false，
    // 以便本函数走 fp 流式命中。默认 false 是新调用点的保守选择。
    template <typename JobT>
    asio::awaitable<void> http2_co_send_compress(std::shared_ptr<httppeer> peer, JobT &job,
                                                 bool l2_already_missed = false);

    // HTTP/2 各发送路径共用的正文压缩与请求状态清理函数。
    void http2_compress_output(std::shared_ptr<httppeer> &peer, std::string &out_content, unsigned long long &out_len);
    void clear_peer_data(std::shared_ptr<httppeer> &peer);

    // 取一个可跨连接复用的 httppeer。最后一个引用放开时走 reset_for_reuse() 回同槽，
    // 池满或置了 no_repool 丢弃旗则在锁外销毁。http1 / rpc / HTTP/2 连接级各取一个，
    // HTTP/2 每条流经本连接池 acquire_peer_from_pool 兜底调用这里。
    // ioc_index 决定从 peer_pool_slots[ioc_index] 取，回收时 deleter 闭包放回同槽。
    static std::shared_ptr<httppeer> acquire_peer(unsigned int ioc_index);
#ifdef BENCHMARK
    static constexpr std::size_t PEER_POOL_MAX = 8192;
#else
    static constexpr std::size_t PEER_POOL_MAX = 1024;
#endif
    // 每 io_context 一个槽：acquire_peer 按 ioc_index 取槽内池，
    // per_ioc_thread_num=1 时槽内天然串行无竞争，>1 时每槽一把锁竞争面缩小 N 倍。
    struct PeerPoolSlot {
        std::mutex mu;
        std::vector<std::shared_ptr<httppeer>> pool;
        // 进程退出时置真：静态槽析构会逐个释放元素并触发回收 deleter，
        // deleter 若照旧 push_back 就是在往正在析构的 vector 里塞对象（UB）。
        // 置真后 deleter 只销毁不回池。
        std::atomic<bool> closed{false};
    };
    static std::vector<std::unique_ptr<PeerPoolSlot>> peer_pool_slots;

    asio::awaitable<void> http2_send_file_range(std::shared_ptr<httppeer> peer);

    void add_error_lists(const std::string &);
    asio::awaitable<void> http1_fastcgi(std::shared_ptr<httppeer>);
    asio::awaitable<void> http1loop(std::shared_ptr<httppeer>, std::shared_ptr<client_session>);


    // H2 专属：控制/流式帧优先 + peer 轮转 gather + dead 复查 + WU 补发
    asio::awaitable<void> ring_client_http2_send_loop(std::shared_ptr<client_session> peer_session,
                                                     std::shared_ptr<http2parse> parser);
    // 共用：WS / MQTT client / Socket client —— 单环顺序写
    asio::awaitable<void> ring_client_send_loop(std::shared_ptr<client_session> peer_session);
    // HTTP/1 peer 队列的唯一 writer：一次写一个 peer 的完整 output。
    asio::awaitable<void> ring_send_http1_loop(std::shared_ptr<client_session> peer_session);

    // MQTT 全局分发协程：扫 mqtt_sessions 清单，把有挂起帧的会话按 FIFO 回灌发送环。
    // 全部排空即退出并置 mqtt_sender_need_spawn，由 websocket_loop 每秒拍重新 spawn。
    //
    // MQTT global dispatch coroutine: scans the mqtt_sessions roster and FIFO-refills the
    // send ring of every session that has pending frames. Exits when everything is drained,
    // sets mqtt_sender_need_spawn, and gets respawned every second by websocket_loop.
    asio::awaitable<void> mqtt_send_loop();
#ifdef ENABLE_REDIS_CLIENT
    asio::awaitable<void> async_redis_subpub_loop(
        std::shared_ptr<pz::redis::redis_subpub_client> client);
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
    asio::awaitable<void> async_ws_subpub_loop(
        std::shared_ptr<http::ws_subpub_client> client);
#endif
#ifdef ENABLE_SOCKETS_CLIENT
    asio::awaitable<void> async_sock_subpub_loop(
        std::shared_ptr<http::sock_subpub_client> client);
#endif
#ifdef ENABLE_MQTT_CLIENT
    asio::awaitable<void> async_mqtt_subpub_loop(
        std::shared_ptr<http::mqtt_subpub_client> client);
#endif

    void websocket_loop(int myid);
    asio::awaitable<void> clientpeerstop(std::shared_ptr<client_session> peer_session);
    asio::awaitable<void> orm_connect_clear(std::shared_ptr<orm::orm_conn_pool> peer_connect);

    bool start_accept_pool(unsigned int accept_num);
    void request_stop();
    void stop_accept_pool();
    void setupAcceptor(asio::ip::tcp::acceptor &acceptor,
                       unsigned short port, bool ipv6, const char *tag);
    asio::ssl::context make_ssl_context();
    asio::awaitable<void> acceptHttpLoop(std::shared_ptr<asio::ip::tcp::acceptor> acceptor);
    asio::awaitable<void> acceptHttpsLoop(std::shared_ptr<asio::ip::tcp::acceptor> acceptor);
    asio::io_context &pick_session_io_context();
    asio::awaitable<void> acceptDispatch(std::shared_ptr<client_session> peer_session, bool isssl);
    void ratelimiter();

    // 60 秒流量窗口：分桶按调用线程各存一份，返回最近约 60 秒的连接增量（计数源是全局 total_count）
    unsigned int update_minute_count(unsigned int sp_time);
    // 入口按负载插值算当前放行率：has_save_link_count → [new_wait_num, accept_wait_num] 百分比 → [num1, num2]
    void compute_rate_from_load(unsigned int has_save_link_count);
    // 被限速连接入队：同时进跟踪表 + 限速队列，通知 ratelimiter
    void enqueue_rate_limited(std::shared_ptr<client_session> peer);
    // 只在 run() 的单线程启动阶段调用一次：accept 线程与 ratelimiter 无锁读这些参数，
    // 不能等到 httpwatch 线程里才装载/校正。
    void init_rate_limit_config();

    asio::awaitable<void> http1_send_status_content(std::shared_ptr<httppeer> peer, unsigned int status_code, const std::string &bodycontent);
    asio::awaitable<bool> http1_static_file_authority(std::shared_ptr<httppeer> peer);

    asio::awaitable<void> http2_send_status_content(std::shared_ptr<httppeer> peer, unsigned int status_code, const std::string &bodycontent);
    asio::awaitable<bool> http2_static_file_authority(std::shared_ptr<httppeer> peer);

    // ---- HTTP/2 内部发送原语（原为 file-scope static，改成成员以消除 get_server_app()）----
    // Abort one stream: mark dead + RST(CANCEL), discard any queued DATA.
    asio::awaitable<void> http2_abort_stream(std::shared_ptr<httppeer> &peer, unsigned int sid);
    // File pull producer: own the handle, read the first chunk, then enqueue the peer.
    // 返回 true = peer 已移交发送环，调用方不得再读写它（清场与回池由环的出队点负责）；
    // 返回 false = 未入队，peer 仍归调用方，由协程末尾的 send_queued 检查兜底释放。
    asio::awaitable<bool> http2_send_file(std::shared_ptr<httppeer> peer,
                                          std::unique_ptr<std::FILE, int (*)(std::FILE *)> fp,
                                          unsigned long long offset, unsigned long long total);
    asio::awaitable<void> http2_refill_peer_file(std::shared_ptr<httppeer> peer,
                                                std::shared_ptr<client_session> peer_session);

    // 集中处理 HTTP/2 解析期错误：连接级→GOAWAY 断连（返回 true，调用方 break）；
    // 流级→RST_STREAM 重置该流（入控制帧链表）、cleanup、清错；旧由主循环末尾
    // 统一唤醒发送协程（返回 false，连接继续复用）。解析器只需 set_conn_error/set_stream_error 置位，
    // 错误分流与收发细节全部收敛于此，业务帧处理代码无需关心 GOAWAY/RST 差异。
    asio::awaitable<bool> http2_handle_parse_error(http2parse &h2, std::shared_ptr<client_session> sess);

    // CORS 预检自动回复：按站点白名单判定 Allow-Origin，补上 Allow-Methods 等预检专用头，
    // 并发送 200 空响应（解析期 cors_origin_process() 设的 ACAO/Vary 会先被清掉再重设）。
    //
    // Automatic CORS preflight reply: decide Allow-Origin from the site whitelist, emit
    // Allow-Methods and other preflight-only headers, then reply 200 with an empty body.
    // Note: ACAO/Vary set during parsing by cors_origin_process() are cleared first and then re-set.
    asio::awaitable<void> send_cors_domain(std::shared_ptr<httppeer> peer);

    // 旧同步派单通路，无调用点（流程说明见 server.cpp 同位置注释）；活的通路是下一行 fastcgi。
    // asio::awaitable<size_t> co_user_task(std::shared_ptr<httppeer> peer, asio::use_awaitable_t<> h = {});
    asio::awaitable<size_t> co_user_fastcgi_task(std::shared_ptr<httppeer> peer, asio::use_awaitable_t<> h = {});
    asio::awaitable<size_t> co_client_session_task(std::shared_ptr<client_session> peer, asio::use_awaitable_t<> h = {});

    void add_runsocketthread();
    int checkhttp2(std::shared_ptr<client_session> peer_session);
    asio::awaitable<void> http1_send_bad_request(unsigned int, std::shared_ptr<client_session>);
    asio::awaitable<void> http1_send_method_not_allowed(std::shared_ptr<client_session>);
    // 方法名不在框架认得的表里（例如 PATCH）→ 501 + Connection: close
    asio::awaitable<void> http1_send_not_implemented(std::shared_ptr<client_session>);
    // RFC 9110 §15.5.17：不可满足的 Range → 416 + Content-Range: bytes */<complete-length>
    asio::awaitable<void> http1_send_range_not_satisfiable(std::shared_ptr<client_session>, unsigned long long);
    asio::awaitable<void> http1_send_bad_server(std::shared_ptr<httppeer>, std::shared_ptr<client_session>);

    asio::awaitable<void> http1_send_file_header(std::shared_ptr<httppeer> peer,
                                                 std::shared_ptr<client_session> peer_session,
                                                 std::shared_ptr<http1_send_data_t> sq_ob);
    asio::awaitable<void> http1_co_send_304(std::shared_ptr<httppeer> peer,
                                            std::shared_ptr<client_session> peer_session,
                                            std::shared_ptr<http1_send_data_t> sq_ob);

    asio::awaitable<void> http1_send_file(std::shared_ptr<httppeer> peer,
                                          std::shared_ptr<client_session> peer_session);

    // 静态响应的两个入队出口（phase 2）：都先试 H1 peer 发送队列，入队被拒说明连接
    // 已在收尾，才回退同步写。内存体走 http1_send_static_response，文件体走
    // http1_send_static_file_body（头进 peer->output，句柄移交给 peer->h1file）。
    asio::awaitable<void> http1_send_static_response(std::shared_ptr<httppeer> peer,
                                                     std::shared_ptr<client_session> peer_session,
                                                     std::string &payload);
    asio::awaitable<void> http1_send_static_file_body(std::shared_ptr<httppeer> peer,
                                                      std::shared_ptr<client_session> peer_session,
                                                      std::shared_ptr<http1_send_data_t> sq_ob);

    asio::awaitable<void> http1_send_file_range(std::shared_ptr<httppeer> peer,
                                                std::shared_ptr<client_session> peer_session);

    void set_thread_priority(std::thread &thread, int priority);
    void run(const std::string &);

    void add_nullptrlog(const std::string &logstrb);
    void httpwatch();

    // httpwatch sub-methods
    // 启动期关键路径：必须先建 ORM 连接池，再安装 RBAC guard 并预热，最后才允许 accept。
    // Throws std::runtime_error on DB / warmup failure so the process exits non-zero.
    void startup_orm_init(const std::vector<std::shared_ptr<asio::io_context>> &http_iocs,
                          std::string &orm_log_file);
    void httpwatch_init_paths(std::string &currentpath, std::string &error_path, std::string &traffic_switch_file, std::string &restart_file, std::string &restart_ssl_file, std::string &orm_log_file);
    void httpwatch_parse_reboot_cron(unsigned char &cron_type, unsigned char &cron_day, unsigned char &cron_hour);
    void httpwatch_parse_clean_cron(unsigned int &clean_cron_min, unsigned int &clean_cron_time_ago);
    // 解析 [default] temp_clean_time（temp_path 临时文件存活秒数）。
    // Parse [default] temp_clean_time — TTL in seconds for temp files under temp_path.
    void httpwatch_parse_temp_clean(unsigned int &temp_live_time);
    void httpwatch_parse_links_restart(unsigned int &restart_process_num,
                                       int &restart_process_time_start,
                                       int &restart_process_time_end);
    void httpwatch_adjust_thread_pool(unsigned int &updatetimetemp);
    void httpwatch_memory_monitor(unsigned int mysqlpool_time);
    void httpwatch_flush_access_log(const std::string &access_path);
    void httpwatch_flush_error_log(const std::string &error_path);
    void httpwatch_mysql_pool_maintenance(unsigned int &mysqlpool_time, const std::tm *now, unsigned int old_total_count);
    void httpwatch_check_cron_reboot(unsigned char cron_type, unsigned char cron_day, unsigned char cron_hour, const std::tm *now);
    void httpwatch_clear_timeout_sessions(unsigned int clean_cron_min, unsigned int clean_cron_time_ago);
    // 回收 temp_path 下框架自己的请求落盘临时文件（pzraw_/pzup_）与遗留孤儿文件。
    // Reap framework-owned temp files under temp_path (pzraw_/pzup_) and lingering orphan files.
    void httpwatch_clear_temp_files(unsigned int temp_live_time);
    // 回收 <temp_path>/statichtml 下的静态压缩缓存（httpwatch_clear_temp_files 扫不到它）。
    // Reap the static compression cache under <temp_path>/statichtml, which
    // httpwatch_clear_temp_files cannot reach (it is non-recursive).
    void httpwatch_clear_static_cache(unsigned int age_limit);

    void httpwatch_check_deadlock(unsigned char &plan_http1_exit, unsigned char &plan_http2_exit, unsigned int &old_ten_total_count, unsigned int old_total_count);
    void httpwatch_check_restart_threshold(unsigned int restart_process_num,
                                           int restart_process_time_start,
                                           int restart_process_time_end,
                                           const std::tm *now,
                                           unsigned int old_total_count);

    void acme_task();
    void acme_update();
    void save_traffic_arrays();
    void stop();
    asio::io_context &get_ctx();
    ~httpserver()
    {
        std::printf("~httpserver\n");
        isstop = true;
        websocketcondition.notify_all();
        stop_accept_pool();
        io_context->stop();

        for (unsigned int i = 0; i < runthreads.size(); ++i)
        {
            if (runthreads[i].joinable())
            {
                runthreads[i].join();
            }
        }
        // run() 正常收尾时已经 join 过 websocket 线程，这里 joinable 为 false 会直接跳过；
        // 但 run() 中途抛异常被 catch 吞掉、或 stop() 没走完时，这些线程仍是 joinable，
        // 不 join 就等到 vector 析构，std::thread 析构对 joinable 线程会 std::terminate。
        for (unsigned int i = 0; i < websocketthreads.size(); ++i)
        {
            if (websocketthreads[i].joinable())
            {
                websocketthreads[i].join();
            }
        }
        // 每槽里的 peer 在线程都 join 完之后、其它成员析构之前放掉。
        // 先 swap 出来再销毁：~httppeer 可能再释放一个 peer，攥着同一把非递归 mutex 会死锁。
        // 先置各槽 closed 旗：clear() 触发每个元素的回收 deleter，见旗只销毁不回池——
        // 否则对象会被塞回正在析构的 vector。
        for (auto &slot : peer_pool_slots)
        {
            slot->closed.store(true);
            std::vector<std::shared_ptr<httppeer>> pool_drain;
            {
                std::lock_guard<std::mutex> lock(slot->mu);
                pool_drain.swap(slot->pool);
            }
            pool_drain.clear();
        }
        peer_pool_slots.clear();
    }

  public:
    // httpheader begin
    unsigned char runhands_num = 4;
    // io_context 由 shared_ptr 持有：ORM pool、client_context 这些活到退出期的对象
    // 还要拿它关连接，谁需要就各自持一份所有权。0 是 asio concurrency_hint 的默认值。
    std::shared_ptr<asio::io_context> io_context = std::make_shared<asio::io_context>(0);
    // io_contexts 个数 = run 线程组数（一个 ioc 一组线程）：可用 CPU 受 cothreadnum 限制，
    // 再保底 4，最后受 ioc_thread_num 硬上限约束。
    // io_contexts[0] 就是上面的兼容成员 io_context：框架自身的定时循环、同步取连接、
    // client_context 都留在它上面。ORM 启动时注入并共用这一组 ioc。
    std::vector<std::shared_ptr<asio::io_context>> io_contexts;
    // 所有 HTTP/HTTPS 监听协程共用，避免各自从 0 开始造成会话倾斜。
    std::atomic_size_t accept_session_ioc_cursor{0};
    std::vector<std::unique_ptr<asio::io_context>> accept_iocs_;
    std::vector<std::thread> accept_threads_;
    std::vector<asio::executor_work_guard<asio::io_context::executor_type>> accept_works_;
    std::mutex accept_pool_mutex;
    std::condition_variable accept_stopped_condition;
    std::size_t accept_loop_count = 0;
    bool accept_pool_closed = false;
    std::once_flag accept_pool_stop_once;
    std::once_flag server_stop_once;
    std::mutex stop_mutex;
    std::condition_variable stop_condition;
    std::vector<std::thread> runthreads;
    std::vector<std::thread> websocketthreads;
    std::list<std::weak_ptr<websockets_api>> websockettasks;
    std::list<std::weak_ptr<socket_api>> sockettasks;
    unsigned int socket_broadcast(unsigned int groupid, std::string_view payload);
    std::list<std::weak_ptr<mqtt_api>> mqtttasks;
#ifdef ENABLE_REDIS_CLIENT
    std::list<std::weak_ptr<pz::redis::redis_subpub_client>> redis_subpub_tasks;
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
    std::list<std::weak_ptr<http::ws_subpub_client>> ws_subpub_tasks;
#endif
#ifdef ENABLE_SOCKETS_CLIENT
    std::list<std::weak_ptr<http::sock_subpub_client>> sockets_clients;
#endif
#ifdef ENABLE_MQTT_CLIENT
    std::list<std::weak_ptr<http::mqtt_subpub_client>> mqtt_clients;
#endif
    // MQTT 会话注册清单（client_mqtt_loop 建会话后登记，expired 由分发协程剪除）；
    // size() 兼作在线 MQTT 连接数的诊断计数。
    //
    // MQTT session registry (client_mqtt_loop registers on session creation; the dispatch
    // coroutine prunes expired ones). size() doubles as a diagnostic read of online MQTT connections.
    std::mutex mqtt_sessions_mutex;
    std::vector<std::weak_ptr<mqtt_session>> mqtt_sessions;
    // true ⟺ 全局分发协程不在跑；websocket_loop 每秒拍 exchange(false) 认领并 spawn。
    // true ⟺ the global dispatch coroutine is not running; websocket_loop exchanges(false)
    // every second to claim and respawn it.
    std::atomic_bool mqtt_sender_need_spawn = true;
    std::list<std::pair<std::size_t, std::shared_ptr<httppeer>>> clientlooptasks;
    // 保护 clientlooptasks：tick 线程（websocket_loop）遍历/erase 与业务线程
    // （controller/src/serverwatch.cpp 的 frametasks_timeloop 经路由登记）push_back 并发访问，
    // 无锁会令 std::list 迭代器失效（UB，可崩）。与 mqtt_sessions_mutex 同理。
    std::mutex clientlooptasks_mutex;
    // 间隔任务被跳过的拍数（同一条 peer 还在跑，这一拍不重复投）。跳拍是有意的，
    // 但它对业务不可见，没计数的话就只剩"某条任务好像慢了几拍"这一种说法。
    std::atomic_uint clientloop_skipped{0};
    // 每秒拍扫过间隔任务表多少次。跳拍计数只在"抢旗失败"那一支涨，扫不到表它就是 0，
    // 于是"表里没有任务"和"这一拍根本没走到这儿"两种情况从这两个计数上看长得一样。
    std::atomic_uint clientloop_ticks{0};

    std::string traffic_arrays;

    // 这几个标志由关闭/限流路径写、被多个分发线程与协程读，必须是原子的。
    // 裸 bool 在这里是 data race（UB），编译器有权把 while (isstop == false) 优化成死循环。
    //
    // These flags are written by the close/rate-limit paths and read by multiple dispatch
    // threads and coroutines — they must be atomic. A plain bool here is a data race (UB);
    // the compiler is free to hoist 'while (isstop == false)' into an infinite loop.
    std::atomic_bool isstop             = false;
    std::atomic_bool stop_requested     = false;
    std::atomic_bool runtime_ready      = false;
    std::atomic_bool istraffic          = false;
    std::atomic_bool hard_kill_old_link = false;
    std::atomic_bool rate_limit_status  = false;
    bool server_ip6_listen              = false;
    bool static_file_enable             = false;
    // 压缩发送总开关（server.conf [default] send_compress_enable，缺键=开启）：
    // 0/f/F 时在 http1loop / http2loop 入口（路由预查之前）清掉 peer->state.br/gzip，
    // 整条请求链路（含静态 L1 codec 槽/源旁兄弟/L2/进程内压缩）只发原文。
    bool send_compress_enable           = true;
    // run() 启动时取一次 pid，给 L2 压缩缓存的临时文件名加跨进程区分；
    // 避免多个进程共用 temp_path 时都从 .tmp0 开始写同一个临时文件。
    unsigned int process_id             = 0;
    // run() 中随 process_id 一次性生成，已含尾部分隔符 '_'，L2 临时文件名直接拼接。
    std::string process_id_str          = "0_";

    // 各 accept_ioc 的 HTTP/HTTPS acceptor，建好监听后登记，stop_accept_pool() 负责唤醒挂起的 async_accept() 并关掉它。
    // 存 shared_ptr 而不是裸 fd：fd 号在 ::close 之后会被别的线程立刻复用，
    // 再由 stop() 关一次就打到了新 socket；而且只有拿到对象才谈得上下面的 cancel()。
    //
    // Acceptor per listener thread, registered after listen setup. stop() wakes blocked accept()
    // and closes them. Storing shared_ptr, not raw fd: after ::close the fd number is reused
    // immediately by another thread — a second close from stop() would hit the new socket.
    // Also, cancel() can only be called on the object itself.
    std::mutex acceptors_mutex;
    std::vector<std::shared_ptr<asio::ip::tcp::acceptor>> acceptors;

    std::atomic_uint total_count        = 0;
    std::atomic_uint live_link_count    = 0;
    std::atomic_uint http2_minute_count = 0;

    std::atomic_uint total_http2_count = 0;
    // 全进程活跃 h2 发送协程数，状态页用；入口加、出口减（RAII）。
    std::atomic_uint http2_active_senders_total = 0;
    std::atomic_uint total_http1_count = 0;

    std::atomic_uint rate_limit_new_wait_num    = 300;// 开始限速的负载阈值
    std::atomic_uint rate_limit_accept_wait_num = 600;// 最严限速的负载阈值（插值上界）

    std::atomic_uint rate_limit_second_num1     = 20;// 低负载放行率 20/s
    std::atomic_uint rate_limit_second_num2     = 5; // 高负载放行率 5/s
    std::atomic_uint rate_limit_second_time_num = 20;// 当前放行率，入口按负载插值
    std::atomic_uint rate_queue_count           = 0; // 限速队列当前长度（无锁读取用）
    std::atomic_uint rate_limited_count         = 0; // 累计被限速次数
    std::atomic_uint rate_expired_count         = 0; // 累计"放行时 16 秒接机租约已过期"的次数：这些连接已被或即将被 httpwatch 收割

    std::condition_variable rate_limit_condition;
    std::mutex rate_limit_mutex;

    std::mutex socket_session_lists_mutex;
    std::list<std::weak_ptr<client_session>> socket_session_lists;
    std::list<std::shared_ptr<client_session>> socket_session_wait_rate;//如果限速了放入限速线程入站

    std::mutex wait_clear_mutex;
    std::list<std::string> access_loglist;
    std::list<std::string> error_loglist;
    std::mutex log_mutex;

    // 初始线程数按本进程可用 CPU（亲和性 + cgroup 配额）取，和 ioc 数同源；
    // 池会按队列积压 addthread() 扩容，不会因为初始值小而卡住。
    ThreadPool clientrunpool{available_cpu_count() + 2};

    // std::mutex http2_task_mutex;
    // std::list<struct http2sendblock_t> http2send_tasks;

    std::mutex websocket_task_mutex;
    std::mutex socket_task_mutex;
    std::mutex mqtt_task_mutex;
#ifdef ENABLE_REDIS_CLIENT
    std::mutex redis_subpub_task_mutex;
#endif
#ifdef ENABLE_WEBSOCKETS_CLIENT
    std::mutex ws_subpub_task_mutex;
#endif
#ifdef ENABLE_SOCKETS_CLIENT
    std::mutex sockets_clients_mutex;
#endif
#ifdef ENABLE_MQTT_CLIENT
    std::mutex mqtt_clients_mutex;
#endif
    std::condition_variable websocketcondition;

    const unsigned char magicstr[24] = {0x50, 0x52, 0x49, 0x20, 0x2A, 0x20, 0x48, 0x54, 0x54, 0x50, 0x2F, 0x32, 0x2E, 0x30, 0x0D, 0x0A, 0x0D, 0x0A, 0x53, 0x4D, 0x0D, 0x0A, 0x0D, 0x0A};
};
httpserver &get_server_app();
// 这个声明一直没有对应定义（定义在 server.cpp 里是 (keyname, peer) 两参数的，已随旧登记口注释掉），
// 也无人调用；间隔任务的实际登记口是路由 frametasks_timeloop（注册点在 controller/src/serverwatch.cpp）。
// 留在这儿只会引人误用。
// void add_server_timetask(std::shared_ptr<httppeer>);
}// namespace http
#endif
