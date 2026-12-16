#ifndef HTTP_PEER_H
#define HTTP_PEER_H

#include <asio/co_spawn.hpp>
#include <asio/detached.hpp>
#include <asio/io_context.hpp>

#include <sys/stat.h>
#include <cstring>
#include <iostream>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <sstream>
#include <algorithm>
#include <sstream>
#include <map>
#include <memory>
#include <list>
#include <unordered_map>
#include <filesystem>
#include <functional>
#include <string_view>
#include <array>
#include <type_traits>
#include <concepts>
#include <vector>
#include <cmath>
#include <thread>
#include <atomic>
#include <chrono>
#include <initializer_list>

#include "request.h"
#include "client_session.h"

namespace http
{
template <typename T>
concept VALNUM_T = std::is_floating_point_v<T> || std::is_integral_v<T>;

class httppeer : public std::enable_shared_from_this<httppeer>
{
  public:
    unsigned char get_fileinfo();
    void send_files(std::string);
    void status(unsigned int);
    unsigned int get_status();
    // 304/204/1xx 无消息体（RFC 9110 §15.4.5 / §15.3.5 / §15.2）：send_make_* 家族据此
    // 跳过正文与收尾帧；h2 改由 HEADERS 直接带 END_STREAM 收尾，不再补空 DATA。
    bool is_bodyless_status() const
    {
        return status_code == 304 || status_code == 204 || (status_code >= 100 && status_code < 200);
    }
    void type(const std::string &);
    void length(unsigned long long);
    void scheme(unsigned char);
    std::shared_ptr<httppeer> get_ptr();
    // index_headers=false：不查/不插编码器动态表（流式 send_writer 路径不持喂入锁，
    // 编码顺序无法与上线顺序对齐，必须保持不插表表示）。默认 true 的调用发生在
    // 发送协程的喂入锁临界区内，动态表变更序与 HEADERS 上线序一致。
    std::string make_http2_header(unsigned char flag_code = 0, bool index_headers = true);
    std::string make_http1_header();
    void set_header(const std::string &, const std::string &);
    std::string get_header(std::string_view);
    void begin_request_headers();
    // 追加式写 Vary（逗号列表）：Vary 是"多值声明"，覆盖式 set_header 会把别处已经声明的
    // 那几项冲掉（CORS 的 Origin 与业务的 Accept-Language 互相吃掉），合并时按 token 去重
    void add_vary(std::string_view values);
    void get_cookie(const std::string &);

    void flush_out();

    void set_cookie(std::string key,
                    std::string val,
                    long long exptime      = 0,
                    std::string path       = "",
                    std::string domain     = "",
                    bool secure            = false,
                    bool httponly          = true,
                    std::string issamesite = "");
    // 会话 cookie 的 SameSite：站点配了 cors_credentials 且当前是 HTTPS 时给 "None"，其余情况空串（不发该属性）
    std::string session_samesite();
    bool is_ssl();
    std::list<std::string> cookietoheader();
    std::string get_hosturl();
    std::string get_sitepath();
    unsigned long long get_siteid();
    unsigned long long get_groupid();
    std::string get_theme();
    std::string get_themeurl();
    void theme_view(const std::string &a);

    // 路由预查：带点的 URL 先落盘查一次（盘上那个文件还在、没过期就一次表都不查，让位静态文件），
    // 然后两段查表（原样名 + 扩展名剥离再查）。
    // 返回 >=0 是命中的 handler 下标（交给 router::co_resolve 直接进链），
    // <0 是未命中或让位磁盘；查找过程不修改 url/urlpath/pathinfos。
    int prefetch_routing();
    void goto_url(const std::string &url, unsigned char second = 0, const std::string &msg = "");
    bool isset_type();

    void parse_session();
    void save_session();
    void clear_session();
    std::string get_session_id();
    void set_session_id(const std::string &a);
    void parse_session_file(const std::string &sessionfile_id);
    void parse_session_memory(const std::string &sessionfile_id);
    void save_session_memory(const std::string &sessionfile);
    void save_session_file(const std::string &sessionfile);

    void view(const std::string &a);
    void view(const std::string &a, obj_val &b);
    std::string fetchview(const std::string &a);
    std::string fetchview(const std::string &a, obj_val &b);
    void send(const std::string &a);
    httppeer &out(std::string);
    httppeer &out(const std::string &a);

    httppeer &operator<<(obj_val &a);
    httppeer &operator<<(std::string &&a);
    httppeer &operator<<(std::string &a);
    httppeer &operator<<(std::string_view a);
    httppeer &operator<<(char a);
    httppeer &operator<<(unsigned char a);
    httppeer &operator<<(const char *a);
    httppeer &operator<<(const std::string &a);
    httppeer &operator<<(unsigned int a);
    httppeer &operator<<(int a);
    httppeer &operator<<(unsigned long long a);
    httppeer &operator<<(unsigned long a);
    httppeer &operator<<(long long a);
    httppeer &operator<<(float a);
    httppeer &operator<<(double a);

    template <typename T>
    httppeer &operator<<(VALNUM_T auto a);

    template <typename T>
    httppeer &operator<<(T a);
    template <typename T>
    httppeer &operator<<(T *a);

    httppeer &get_peer();
    void out_json(obj_val &a);
    void out_json();
    void json_type();

    // 业务手动指定跨域响应头（一般不用，自动判定见 cors_origin_process）：
    //   name      写入 Access-Control-Allow-Origin
    //   header_v  写入 Access-Control-Allow-Headers，留空按 "*" 放行全部请求头
    // 三个头统一走 set_header()，h2 下会自动落到 HPACK 静态表的索引槽
    void cors_domain(const std::string &name, const std::string &header_v = "");
    // 手动回一份预检响应头（Allow-Methods / Max-Age，可选 Allow-Headers）：
    // 自动预检走 httpserver::send_cors_domain()，业务一般无需自己调；
    // header_v 非空时追加 Access-Control-Allow-Headers，即本接口要放行的请求头列表
    // Allow-Methods 的内容不再由代码固定：取自本站点配置项 cors_allow_methods
    //（缺省 POST, GET, OPTIONS, QUERY），与 send_cors_domain() 校验
    // Access-Control-Request-Method 用的是同一份名单，加方法改配置即可
    void cors_method(const std::string &header_v = "");
    // —— 任务编排栈（执行顺序语义，推荐业务使用）——
    // 模型：一个"待办栈"，handler 返回 "" 时框架弹栈顶执行。
    //   push_next(name)  → name 是"下一个要跑的"，后压的先跑（插队到栈顶）
    //   push_last(name)  → name 排到最后跑，等价于压栈底（顺序拆解的默认推荐）
    //   push_steps({..}) → 批量 push_last，声明顺序即执行顺序
    //   pop_flow()       → 框架内部弹栈用，业务一般不调
    // 顺序直觉：
    //   push_next(A); push_next(B);   // 执行顺序: B, A
    //   push_last(A); push_last(B);   // 执行顺序: A, B
    // 跳转/@exit 协议：return "" 弹栈继续；return "@exit" 终止不弹；return "名字" 直接跳转。
    void push_next(const std::string &name);// 栈顶（后压先出）
    void push_last(const std::string &name);// 栈底（先压先出）
    void push_steps(std::initializer_list<const char *> names);
    std::string pop_flow();
    // 登记间隔任务：建一条 timeloop_entry_t（见 timeloop_entry.h）直接进 httpserver::clientlooptasks 表（拿
    // clientlooptasks_mutex 按 hash(taskname + url) 去重），并给本连接的 timeloop_pinned 加一。
    // 返回 1 = 已入表；返回 0 = 没登记上，两种：本连接还没绑 session，或同一条任务已由别的连接握着
    // （这时本 peer 的旧登记原样保留，不会被摘成"没有任务"）。登记口就在这一句，不再等 handler 返回
    // "@timeloop" 之后由路由链补一步——那一跳曾要求 peer 跨两次调用携带任务状态，是这组字段长在
    // peer 上的唯一原因。
    // "@timeloop" 现在只剩"结束责任链、不出正文"这一层语义。
    // 任务体之后在业务池线程上跑，拿到的就是这一个 peer：契约是只读快照、只写调度字段
    // （add_timeloop_count / clear_timeloop_task），别读写请求态——调度字段现在在 entry 上，
    // 任务名与站点快照同样是登记那一刻的副本，请求路径改不到它们。
    // 生命周期跟着这条连接：每秒的拍见到登记时那条 client_session 已析构或已 isclose，就把这条
    // 任务摘掉并放开对 peer 的强引用（否则一条没人清的任务会把整条 client_session 永久 pin 住）。
    // 要进程级长跑的后台活别借 peer 当载体，直接挂服务端自己的帧循环。
    unsigned char add_timeloop_task(const std::string &, unsigned int);
    // 下面三个只在任务体里调有意义：按 peer 在 clientlooptasks 里找回自己那条 entry（锁内线性扫，
    // n = 登记中的任务总数，不在每拍热路径上）。扫不到就是没登记或已被摘，一律按 no-op 处理。
    void clear_timeloop_task();
    unsigned int get_timeloop_count();
    void add_timeloop_count(unsigned int a = 1);
    void clsoesend();
    void clear();
    // 跨连接复用前的复位。clear() 是同一连接内的逐请求复位；换一条连接时残留的连接级痕迹、
    // 以及只被写 true 的伪头校验标记都必须一起清掉。间隔任务的状态不在本对象上（见
    // timeloop_entry.h），所以这两格都不必再为它做破例处理。
    void reset_for_reuse();
    bool find_host_index();
    // 解析到 Origin 请求头时立即调用（http_parse / http2_parse 头名长度 6 的首字符分支）：
    // 按本站点 cors_domain 白名单判断该 Origin 是否放行，命中就把 Access-Control-Allow-Origin
    // 直接设进响应头，不落成员变量；没有 Origin 的请求完全不进 CORS 代码路径。
    // 注：OPTIONS 预检的 Allow-Origin 不由本函数决定，而是 send_cors_domain() 重新按
    //     cors_allow_origin() 输出（预检可能因 Request-Method 校验失败而不带 ACAO）。
    void cors_origin_process(std::string_view request_origin);
    // 判定本体：按 host_index 所指站点的白名单算出 ACAO 并写进响应头，不看 host 是否已解析。
    // 只由 cors_origin_process() 和 h1 的挂起补判调用。
    void cors_origin_allow(std::string_view request_origin);
    unsigned int check_upload_limit();
    // 按累计已收正文判站点上传限额；chunked 没有 Content-Length 可用
    // Site upload limit by accumulated body size; chunked has no Content-Length
    unsigned int check_upload_limit_size(unsigned long long size);

    // 常规发送（Content-Length）：先发 header，再发 body，最后 end 结束
    // 使用前须先调 peer->length(file_size) 设置 Content-Length
    void send_make_header();
    void send_make_body(std::string_view data);
    void send_make_end();
    asio::awaitable<void> async_send_make_header();
    asio::awaitable<void> async_send_make_body(std::string_view data);
    asio::awaitable<void> async_send_make_end();

    // 流式发送（chunked transfer）：先发 header，再逐块发 body，最后 end 结束
    void send_chunk_header();
    void send_chunk_body(std::string_view data);
    void send_chunk_end();
    asio::awaitable<void> async_send_chunk_header();
    asio::awaitable<void> async_send_chunk_body(std::string_view data);
    asio::awaitable<void> async_send_chunk_end();

    // SSE 流式输出
    asio::awaitable<void> async_make_sse_header();
    asio::awaitable<void> async_make_sse_body(std::string_view data);
    asio::awaitable<void> async_make_sse_end();
    void make_sse_header();
    void make_sse_body(std::string_view data);
    void make_sse_end();
    // ---- 流级发送状态自管 ----
    // send_loop 和 refiller 协程通过这些方法改 h2send 内部状态，
    // 不在外部裸写字段。封装语义（一个方法 = 一组字段的原子变迁），
    // 便于以后加断言或扩展。
    void enter_send_batch();
    void leave_send_batch();
    // 消费一枚控制帧链表条目：写出、丢弃、异常补清都走这一处递减。
    void consume_control_frame();
    void mark_refill_running();
    void clear_control_cleanup_pending();

    // ---- 流级接收窗口自管 ----
    void grant_recv_window(unsigned int up_num);
    // 扣流级接收窗口，返回 true = 扣完后低于阈值、需要补量。
    bool consume_recv_window(unsigned int bytes);

  public:
    std::string host;
    std::string url;
    std::string urlpath;
    std::string_view querystring;

    std::string content_type;
    std::string etag;

    std::string chartset;
    std::string rawcontent;
    std::map<std::string, std::string> header;
    http::obj_val get;
    http::obj_val post;
    http::obj_val files;
    http::obj_val json;
    http::obj_val val;
    http::obj_val session;
    http::cookie cookie;

    std::vector<std::string_view> pathinfos;

    bool issendheader = false;
    bool ischunked    = false;
    bool isfinish     = false;
    // 流响应是否已收尾。发送线程在最后一帧入控制帧链表后置真，连接级读协程遍历挂着的流时会读它
    // （http2parse::clsoesend）。和 isclose 一样是跨线程读写，所以放成原子：
    // 普通 bool 时读侧可能永远看不到置位，也可能读到写一半的状态。
    std::atomic<bool> issend{false};
    // 每流关闭标志：由读协程（连接级解析）置位以中止「已派发到 http2loop 的流」的出站响应，
    // 发送线程按它丢弃该流已入队的响应。置位和读取可以同时发生（流级 RST_STREAM 就走读协程），
    // 所以这一位必须是原子。
    std::atomic<bool> isclose{false};
    // 仅由服务端主动撤流时置位；客户端发来的 RST_STREAM 只置 isclose，不回显 RST。
    std::atomic<bool> is_rst_stream{false};
    bool isssl     = false;
    bool keepalive = true;
    bool isso      = false;
    bool iscors    = false;
    bool isfile    = false;

    // 仅 HTTP/1 用：Origin 早于 Host 到达时挂起判定，头块 finalize 后补判。
    bool cors_origin_pending  = false;
    bool ishas_content_length = false;

    // 仅 HTTP/1 chunked multipart：终止块到了但没见到闭合 boundary，尾段按既有口径丢弃。
    // 这里只做诊断标记，不改状态码；业务可据此自行决定是否拒收。
    // HTTP/1 chunked multipart only: terminal chunk reached without a closing boundary, so the
    // trailing part was dropped. Diagnostic flag only (no status change); handlers may reject.
    bool multipart_truncated = false;

    unsigned char posttype   = 0;
    unsigned char compress   = 0;
    // 语义化访问器：posttype=3 代表 Content-Type: application/json
    // 替代直接写 peer->posttype == 3 的魔数比较
    bool is_postjson() const { return posttype == 3; }
    unsigned int host_index  = 0;
    unsigned int stream_id   = 0;
    // 默认 200：业务未显式 status() 时即按 200 回，clear() 也复位到 200。
    // 这是「默认值」而非「无条件覆盖」——业务设过的 404/500 等保持不变。
    unsigned int status_code = 200;
    // 默认追加安全响应头（X-Content-Type-Options / Referrer-Policy / HSTS）。
    // 业务设为 false 时不追加。理由同函数内注释：默认追加零 CPU 开销，显式 opt-out。
    // Append security response headers by default (X-Content-Type-Options / Referrer-Policy / HSTS).
    // Set to false to opt out. Rationale in make_http1_header() / make_http2_header() comments.
#ifdef EMIT_SECURITY_HEADER
    bool emit_security_headers = true;
#else
    bool emit_security_headers = false;
#endif
    unsigned int mask_code   = 0;//本次请求注册函数掩码，可以存放权限等，方便业务代码与pre hook通信;
    // 仅 HTTP/2 用：站点上传限额在头块阶段就判掉这条请求时，这里存要回的状态码（0 = 不拒）。
    // 非 0 即代表「正文一帧都不收」：读循环按它直接派发状态页，解析器按它丢弃后到的 DATA。
    unsigned int reject_status = 0;
    // 间隔任务（timetask）的调度字段、任务名与站点快照都不在这里：那条通路是极少数连接才用的，
    // 而这个对象是按连接、按 HTTP/2 流批量分配的（一条 h2 连接最多同时握 33 个 peer），
    // 六个成员实测让 sizeof(httppeer) 从 1472 涨到 1520。状态全部搬进登记项 timeloop_entry_t
    // （见 timeloop_entry.h），"这条连接的 peer 不能回池"那一笔痕迹挪到 client_session::timeloop_pinned，
    // 每连接 4 字节而不是每流 48 字节。下面的四个 API 签名不变，实现改为按 peer 找回自己的 entry。
    // 池化回收的丢弃旗：HTTP/2 本连接池 release 时若还有在途定时器/fastcgi 回调就置真，
    // acquire_peer 的 deleter 见真只销毁、不回全局池，防止残留状态被新请求继承。
    // reset_for_reuse 会清掉它，对象下一世可正常回池。
    // Pool-return discard flag: set by the h2 per-connection release when in-flight
    // timers or fastcgi callbacks remain; the deleter then destroys instead of re-pooling.
    bool no_repool            = false;
    unsigned int request_time = 0;
    //unsigned int time_limit             = 0;
    unsigned long long content_length   = 0;
    // 响应侧 length() 是否被调用过的三态旗标，send_make_* 家族据此选形：
    // 未设 → 头生成时转 chunked 语义（h1 写 TE: chunked 并逐块成帧；h2 只省略 CL）。
    // 先写 CL: 0 再补正文是 wire 违规（RFC 9110 长度必须吻合 / h2 判 PROTOCOL_ERROR）。
    // 勿与请求侧的 ishas_content_length 混用。
    bool isset_length                   = false;
    unsigned long long sessionfile_time = 0;
    unsigned long long upload_length    = 0;

    //std::atomic_uint time_limit  = 0;
    struct headstate_t state;

    //cookie send_cookie;
    std::list<std::string> send_cookie_lists;
    std::map<std::string, std::string> send_header;
    std::map<unsigned char, std::string> http2_send_header;

    struct stat fileinfo;
    std::string output;
    // HTTP/2 文件发送状态由 peer 独占；补读协程使用其中的文件偏移、剩余长度和读取进度。
    struct h2_file_state_t
    {
        static constexpr std::size_t INITIAL_READ_SIZE = 64 * 1024;
        static constexpr std::size_t MAX_READ_SIZE     = 512 * 1024;
        using file_handle_t                            = std::unique_ptr<std::FILE, int (*)(std::FILE *)>;

        file_handle_t fp;
        unsigned long long offset    = 0;
        unsigned long long remaining = 0;
        std::size_t read_size        = INITIAL_READ_SIZE;
        std::chrono::steady_clock::time_point last_read_time{};

        explicit h2_file_state_t(file_handle_t handle) : fp(std::move(handle)) {}
    };
    std::unique_ptr<h2_file_state_t> h2file;
    // 每个 HTTP/2 流独立保存发送进度；完成通知和补读状态随流创建、随清理复位。
    // HTTP/2 的全部每流状态（发送窗口账、控制帧计数、尾帧旗标、接收窗口）合并进同一块
    // 内置成员：h1 快路后面也要复用这块（发送进度、补读旗标），内联后每条 peer 出池即有，
    // 不再有懒分配分支；h2 的几组跨线程写者（strand、发送环、ThreadPool 正文）同块相邻，
    // 比散在 httppeer 各处更聚拢。
    struct h2send_state_t
    {
        // send_window / send_totoal_bytes 只在连接 strand 上写（解析、发送环提交）；
        // send_reserved 有多个写者（strand 发送环 + ThreadPool 上的同步正文），
        // 预留一律走 CAS（见 h2_reserve_credit），提交侧 total 先加、reserved 后放。
        // send_window/send_totoal_bytes are written on the connection strand only;
        // send_reserved has strand and ThreadPool writers, so reservations use CAS and
        // commits add total before releasing reserved.
        std::atomic<std::int64_t> send_window{0};
        std::atomic<std::uint64_t> send_totoal_bytes{0};
        std::atomic<std::uint64_t> send_reserved{0};
        std::uint64_t send_pos = 0;            // 当前正文偏移，补读后归零
        std::string send_content;
        // 正文来源判别字节：三源互斥，读方按它选源，不再靠 is_send_content/body_ref
        // 两字段的优先级隐式拼状态——残留字段没被选中就是死数据，不会劫持下一次发送。
        enum : unsigned char
        {
            src_out      = 0,  // 发 peer->output
            src_content  = 10, // 发 send_content（压缩后的控制器输出）
            src_body_ref = 20  // 发 body_ref（静态缓存零拷贝正文）
        };
        unsigned char is_send_type = src_out;
        // 静态缓存正文的零拷贝引用：指向全局 static_mem_cache 发布的 shared_ptr 正文。
        // 数据由这个指针独立钉住，peer 在发送环里跨轮存活期间，缓存条目换版/清表都不
        // 影响在途响应；出环回池（reset）时随指针一同归还。
        std::shared_ptr<const std::string> body_ref;
        std::atomic<bool> headers_sent           = false;
        bool refill_pending         = false;
        bool refill_running         = false;
        std::atomic<bool> stream_is_dead         = false;
        bool control_cleanup_pending = false;
        bool rst_pending            = false;
        bool rst_sent               = false;
        unsigned int rst_error_code = 0;
        // strand 写（complete 在 h2_send_window_mutex 下置位，reset 复位）；池线程在
        // h2_reserve_credit / 正文循环里读它作为完成闸（与 http2_send_queue_add 对齐），
        // 所以必须是 atomic。relaxed 即可：闸只收窄竞态窗口，账目闭环靠 exchange。
        std::atomic<bool> completion_done        = false;
        bool send_queued            = false;
        bool in_batch               = false;
        // 已交回本连接池 idle：入队即移交后同一 peer 有两个归还点，靠它挡住第二次归还。
        bool pool_returned          = false;
        // 尾帧按序入控制帧链表即释放并发名额，不等 socket 写完成回调。
        std::atomic<unsigned int> control_frames_pending{0};
        std::atomic<bool> end_stream_queued{false};
        // 每流剩余接收额度，初值 CONST_HTTP2_LOCAL_INITIAL_WINDOW（见 grant/consume 自管方法）。
        unsigned int recv_window = 0;
        void reset();
    };
    h2send_state_t h2send;
    // 块的唯一入口：内置成员，对象与块同生共死，析构即一起释放——不再有「peer 已销毁、
    // 块还被人 pin 着」的两段生命周期。发送环消费者与 ThreadPool 写者经残留 weak_ptr
    // 访问「已回池复用」的 peer 时读到的就是复位后的账本（见 ring_client_http2_send_loop
    // 的身份校验分支）；clear()/reset_for_reuse() 只复位字段。
    h2send_state_t & h2s() { return h2send; }
    std::string sitepath;
    std::string sendfilename;
    // 路由预查「先落盘」那一步 stat 过的文件路径：get_fileinfo() 拼出的 sendfilename 与它相同时
    // 直接复用 fileinfo，同一条带点 URL 不在一次请求里 stat 第二遍
    std::string prefetch_statfile;
    // 路由预查（prefetch_routing）已经对当前 urlpath 做过「原样精确」那一次查表并确认未命中时置 true；
    // 剥扩展名那一次在不在其后都做数（!isfile、末段无点、点在最前这三个出口只查了一次就返回 -1，同样带 true）。
    // co_resolve → resolve_idx 据此跳过重复的那次 lookup_exact，省一次 hash 查找；rpc / 同步链没跑预查，
    // 由 co_resolve 在消费时复位成 false，保证它们仍走完整查找。
    bool route_exact_checked = false;
    // 编排栈不常用，所以做成智能指针懒分配：没压过栈的请求，链尾只付一次指针判空
    std::unique_ptr<std::list<std::string>> flow_method;
    unsigned char sendfiletype;
    unsigned char linktype;
    unsigned char method;
    unsigned char httpv;

    std::string server_ip;
    std::string client_ip;
    unsigned int client_port;
    unsigned int server_port;

    std::shared_ptr<client_session> socket_session = nullptr;

    std::list<asio::detail::awaitable_handler<asio::any_io_executor, size_t>> user_code_handler_call;
    std::mutex pop_user_handleer_mutex;
    // 等待滑动窗口
    // std::atomic_bool window_update_bool = false;
    // std::list<std::future<int>> window_update_results;
    // std::promise<int> window_update_promise;

    // ---- RFC 7540 §8.1.2 伪头跨状态校验标记（HTTP/2 头解析完即置 true 后不再写）----
    // Pseudo-header tracking — set during header parsing, never touched after dispatch.
    bool h2_method_seen    = false;// :method 至少出现过一次
    bool h2_method_dup     = false;// :method 重复出现过（h2spec 8.1.2.3 #5）
    bool h2_scheme_seen    = false;// :scheme 至少出现过一次
    bool h2_scheme_dup     = false;// :scheme 重复出现过（h2spec 8.1.2.3 #6）
    bool h2_path_seen      = false;// :path 至少出现过一次
    bool h2_path_dup       = false;// :path 重复出现过（h2spec 8.1.2.3 #7）
    bool h2_authority_seen = false;// :authority 至少出现过一次（RFC 9113 §8.3.1）
    bool h2_host_seen      = false;// 普通 host 头至少出现过一次
    bool h2_regular_seen   = false;// 是否已出现普通头（伪头顺序校验 h2spec 8.1.2.1 #4）

  private:
    bool h2_send_data_payload(std::string_view data);
};

// — 间隔任务的登记项 timeloop_entry_t 见 timeloop_entry.h —
// 它原先是 httppeer 的六个成员，本轮整组搬进表项对象：peer 上不再留任何调度状态，本头也不需要
// 那个类型的定义。add_timeloop_task() 建它并入 httpserver::clientlooptasks，业务侧只通过下面三个
// peer 方法间接摸它。
// — v6 router —
enum class fn_kind : uint8_t
{
    none = 0,
    sync = 1,
    coro = 2
};

struct reg_methold_mid_t
{
    fn_kind pre_kind = fn_kind::none;
    std::function<std::string(std::shared_ptr<httppeer>)> pre;
    std::function<asio::awaitable<std::string>(std::shared_ptr<httppeer>)> co_pre;
    fn_kind reg_kind = fn_kind::none;
    std::function<std::string(std::shared_ptr<httppeer>)> regfun;
    std::function<asio::awaitable<std::string>(std::shared_ptr<httppeer>)> co_regfun;
    // 路由的显示名称，来自注解 //@urlpath(pre,handler):title(名称)；没写为空串
    // route display name from the :title() annotation suffix; empty when the suffix is absent
    std::string registered_path;
    std::string title;
    // 注册条目自带的业务掩码：派发时按条目写进 httppeer::mask_code，pre 和 handler 都能读
    // 注解格式 //@urlpath(pre,handler):数字 提取，无冒号默认 0
    // business mask code; the router copies it to httppeer::mask_code before calling pre/regfun
    unsigned int mask_code  = 0;
    unsigned char rate_time = 0;//0 默认不限，1到255秒
    unsigned char rate_num  = 0;//0 表示不限，1到255，rate_time的单位，ratelimit(20,5) 20秒每ip 5次 登陆
};

struct SiteSlot
{
    std::map<std::string, unsigned int, std::less<>> path_map;// path → handler idx
};

// v6 全局变量
extern std::vector<reg_methold_mid_t> _handlers;
extern std::vector<SiteSlot> _slots;
extern std::map<unsigned int, std::vector<std::string>> _urlpath_map;
extern std::map<std::string, unsigned int> _site_to_slot;
// 注册面记账：site 不在 conf 里被丢弃的条数 / 同名注册保留首次而丢弃的条数
extern unsigned int _route_reg_dropped;
extern unsigned int _route_reg_dup;

// v6 helper（httppeer.cpp 实现）
void router_init_sites();
// 未知 site 返回 -1：注册面据此丢弃，不落全局 slot
int site_to_slot(const std::string &site);
// 放置一条注册并做 site/same-name 门禁，返回该 path 实际生效的 handler idx；整条被丢弃返回 (unsigned)-1
unsigned int reg_add(const std::string &site, const std::string &path, reg_methold_mid_t &&entry);
void reg_urlpath(unsigned int idx, std::vector<std::string> names);
void reg_urlpath(const std::string &site, const std::string &path, std::vector<std::string> names);
void make_404_content(std::shared_ptr<httppeer> peer);

// v6 注册：唯一底层函数 reg_raw，pre/reg 各自独立指定 fn_kind
// 同步函数传 pre_sync / reg_sync（另一个传 nullptr）；协程函数传 co_pre / co_reg（另一个传 nullptr）
// autopickmethod 根据注解类型自动组合；手写注册也直接调这个
// mask_code 默认 0；注解 //@urlpath(...):maskcode(n) 由 autopickmethod 生成器填充
// ratelimit(time,num) 注解的两个参数分别写进 rate_time / rate_num
// title 取注解 //@urlpath(...):title(名称) 里的名称，写注册表时第 10 个实参传进来；手写注册可省略
// mask_code defaults to 0; annotation //@urlpath(...):maskcode(n) is filled in by autopickmethod
// the two ratelimit(time,num) args land in rate_time / rate_num
// the :title(name) suffix lands in title as the 10th arg; hand-written registrations may omit it
inline unsigned int reg_raw(
    const std::string &site, const std::string &path, std::function<std::string(std::shared_ptr<httppeer>)> pre_sync, std::function<asio::awaitable<std::string>(std::shared_ptr<httppeer>)> co_pre, std::function<std::string(std::shared_ptr<httppeer>)> reg_sync, std::function<asio::awaitable<std::string>(std::shared_ptr<httppeer>)> co_reg, unsigned int mask_code = 0, unsigned char rate_time = 0, unsigned char rate_num = 0, const std::string &title = "")
{
    reg_methold_mid_t e;
    if (pre_sync)
    {
        e.pre_kind = fn_kind::sync;
        e.pre      = std::move(pre_sync);
    }
    else if (co_pre)
    {
        e.pre_kind = fn_kind::coro;
        e.co_pre   = std::move(co_pre);
    }
    else
    {
        e.pre_kind = fn_kind::none;
    }

    if (reg_sync)
    {
        e.reg_kind = fn_kind::sync;
        e.regfun   = std::move(reg_sync);
    }
    else if (co_reg)
    {
        e.reg_kind  = fn_kind::coro;
        e.co_regfun = std::move(co_reg);
    }

    e.mask_code = mask_code;
    e.rate_time = rate_time;
    e.rate_num  = rate_num;
    e.title     = title;

    return reg_add(site, path, std::move(e));
}

// — 便捷宏（autopickmethod 不用，手写注册可用）—
#define REG_SYNC_SYNC(site, path, pre, reg) http::reg_raw(site, path, pre, nullptr, reg, nullptr)
#define REG_SYNC_CORO(site, path, pre, reg) http::reg_raw(site, path, pre, nullptr, nullptr, reg)
#define REG_CORO_SYNC(site, path, pre, reg) http::reg_raw(site, path, nullptr, pre, reg, nullptr)
#define REG_CORO_CORO(site, path, pre, reg) http::reg_raw(site, path, nullptr, pre, nullptr, reg)

// 链上 pre/regfun 返回值的 @ 前缀控制码常量（用户侧直接 return kFlowOk 即可）
// Frame control codes for pre/regfun return values, @-prefixed for self-document
inline constexpr std::string_view kFlowOk       = "@ok";
inline constexpr std::string_view kFlowExit     = "@exit";
inline constexpr std::string_view kFlowTimeloop = "@timeloop";

// 公共工具函数：判断路径是否为普通文件 — shared util: check if path is a regular file
inline bool stat_is_regfile(const std::string &filepath)
{
    struct stat tempfileinfo;
    memset(&tempfileinfo, 0, sizeof(tempfileinfo));
    if (stat(filepath.c_str(), &tempfileinfo) == 0)
    {
        return (tempfileinfo.st_mode & S_IFREG) != 0;
    }
    return false;
}
}// namespace http
#endif
