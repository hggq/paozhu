#ifndef __HTTP2_PARSE_H
#define __HTTP2_PARSE_H

#include <asio.hpp>
#include <asio/ssl.hpp>
#include <asio/co_spawn.hpp>
#include <asio/detached.hpp>
#include <asio/io_context.hpp>

#include <iostream>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <sstream>
#include <algorithm>
#include <ctime>
#include <sstream>
#include <map>
#include <list>
#include <filesystem>
#include <atomic>
#include <string_view>

#include <vector>
#include <cmath>
#include <cctype>
#include <thread>
#include <chrono>
#include <cstring>

#include "cost_define.h"
#include "http2_frame.h"
#include "client_session.h"
#include "httppeer.h"

#ifdef WIN32
#define stat _stat
#endif

namespace http
{

union HTTP2_HEADER_FLAG
{
    struct
    {
        unsigned char e1 : 1;
        unsigned char e2 : 1;
        unsigned char END_STREAM : 1;
        unsigned char e3 : 1;
        unsigned char END_HEADERS : 1;
        unsigned char PADDED : 1;
        unsigned char e4 : 1;
        unsigned char PRIORITY : 1;
    };
    char value;
};

//0x01
struct HTTP2_HEADER_FRAME_T
{
    unsigned int length      = 0;
    unsigned char frame_type = 0;
    struct
    {
        unsigned char e1 : 1;
        unsigned char e2 : 1;
        unsigned char END_STREAM : 1;
        unsigned char e3 : 1;
        unsigned char END_HEADERS : 1;
        unsigned char PADDED : 1;
        unsigned char e4 : 1;
        unsigned char PRIORITY : 1;

    } flags;
    unsigned int stream_id         = 0;
    // 本块是某条已在收请求体的流上的第二个头块，即 trailers（RFC 9113 §8.1）。
    // 它只解 HPACK（动态表必须跟着对端走）并给请求体收尾，不建请求对象。
    bool is_trailers             = false;
    bool priority_self_dependency = false;
    unsigned int stream_dependency = 0;
    unsigned char priority_weight  = 0;
    std::string content;
};

//0x00
struct HTTP2_DATA_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    struct
    {
        unsigned char e1 : 1;
        unsigned char e2 : 1;
        unsigned char e3 : 1;
        unsigned char e4 : 1;
        unsigned char e5 : 1;
        unsigned char PADDED : 1;
        unsigned char e6 : 1;
        unsigned char END_STREAM : 1;
    } flags;
    unsigned int stream_id;
    unsigned char padded_length;
    std::string content;
};

//0x03
struct HTTP2_RST_STREAM_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    unsigned char flags;
    unsigned int stream_id;
    unsigned int error_code;
};

//0x04
struct HTTP2_SETTING_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    struct
    {
        unsigned char e1 : 1;
        unsigned char e2 : 1;
        unsigned char e3 : 1;
        unsigned char e4 : 1;
        unsigned char e5 : 1;
        unsigned char PADDED : 1;
        unsigned char e6 : 1;
        unsigned char END_STREAM : 1;
    } flags;
    unsigned int stream_id;
    std::string content;
};

//0x05
struct HTTP2_PUSH_PROMISE_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    struct
    {
        unsigned char e1 : 1;
        unsigned char e2 : 1;
        unsigned char e3 : 1;
        unsigned char e4 : 1;
        unsigned char PADDED : 1;
        unsigned char END_HEADERS : 1;
        unsigned char e6 : 1;
        unsigned char e7 : 1;
    } flags;
    unsigned int stream_id;
    unsigned char padded_length;
    std::string content;
};
//0x06
struct HTTP2_PING_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    unsigned char flags;
    unsigned int stream_id;
    unsigned char data;
};
//0x07
struct HTTP2_GOWAY_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    unsigned char flags;
    unsigned int stream_id;
    unsigned int last_stream_id;
    unsigned int error_code;
    std::string content;
};

//0x08
struct HTTP2_WINDOW_UPDATE_FRAME_T
{
    unsigned int length;
    unsigned char frame_type;
    unsigned char flags;
    unsigned int stream_id;
    unsigned int window_size_increment;
};

//data pack
struct HTTP2_PACK_DATA_T
{
    unsigned char frame_type = 0;
    unsigned char flags      = 0;
    unsigned int length      = 0;
    unsigned int stream_id   = 0;
    std::string subpad;
    std::string payload;
};

struct HTTP2_POST_DATA_T
{
    bool isfile                   = false;
    bool end_stream               = false;
    unsigned char posttype        = 0;
    unsigned char mach_pos        = 0;
    unsigned int stream_id        = 0;
    unsigned int field_offset     = 0;
    unsigned int post_field_count = 0; // per-stream post-form entries parsed, hashdos defense
    unsigned long long exp_length = 0;//需要的长度
    unsigned long long cur_length = 0;//当前长度
    std::string_view content;
    std::string chartset;
    std::string mimetype;
    std::string boundary;
    std::string pre_content;//为匹配剩余的字节
    std::string filename;
    std::string field_name;//post name;
    std::string field_item;//post value
    std::string temp_filename;
    std::unique_ptr<std::FILE, int (*)(FILE *)> fp;
    std::shared_ptr<httppeer> peer;

    // 终止 boundary 的 "boundary--" 两个 '-' 跨帧时，挂起闭合判定（同 h1 HTTP_POST_DATA_T）。
    bool boundary_hit_waiting_closing = false;
    unsigned char closing_dashes_seen  = 0;
    // multipart 已完整闭合（与 peer->isfinish 解耦，后者仍由 END_STREAM 置位）。
    bool multipart_closed             = false;
    // posttype 5 是否已 spill 到磁盘（小 body 留 peer->rawcontent）
    bool raw_spilled                  = false;
    // posttype==3 是否由「无 Content-Type 的首字节嗅探」置位（同 h1 httpparse::json_sniffed）：
    // 猜错时按 raw 回落，不 RST 流；CT 显式声明 application/json 仍走 40170。
    bool json_sniffed                 = false;

    HTTP2_POST_DATA_T() : fp(nullptr, std::fclose) {};
};

class http2parse
{

  public:
    http2parse()
    {
    }

    ~http2parse();

    // ---- 本连接 httppeer 热池 ----
    // acquire: 先试 idle，空了走全局 acquire_peer()（返回的 shared_ptr 自带回收 deleter）。
    // release: reset_for_reuse 后放回 idle；在途定时器/fastcgi 回调未清的置 no_repool 销毁；池满的经 deleter 转全局池。
    // 析构时 idle 里的 peer 经 deleter 自动回全局池。
    // 全部访问在 strand 上（readheaders / cleanup_stream / process 都串行），无锁。
    static constexpr unsigned int CONST_HTTP2_PEER_POOL_MAX = 32;
    struct peer_pool_t
    {
        std::vector<std::shared_ptr<httppeer>> idle;
        unsigned int acquire_total = 0;
        unsigned int release_total = 0;
        unsigned int discard_total = 0;
    };
    peer_pool_t peer_pool;

    std::shared_ptr<httppeer> acquire_peer_from_pool();
    void release_peer_to_pool(unsigned int sid, std::shared_ptr<httppeer> p);
    static std::string str_tolower(std::string_view str)
    {
        std::string result;
        result.resize(str.size());
        std::transform(str.begin(), str.end(), result.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return result;
    }
    void setsession(std::shared_ptr<client_session>);
    std::shared_ptr<httppeer> find_stream(unsigned int sid)
    {
        auto it = http_data.find(sid);
        if (it != http_data.end()) return it->second;
        auto wit = http_data_weak.find(sid);
        return wit == http_data_weak.end() ? nullptr : wit->second.lock();
    }
    void readheaders(const HTTP2_PACK_DATA_T &temp_pack_data);
    // void setstaticheader(const unsigned char, unsigned int, unsigned int);
    void readsetting(const HTTP2_PACK_DATA_T &temp_pack_data);
    void readpriority(const HTTP2_PACK_DATA_T &temp_pack_data);
    void readpostdata(const HTTP2_PACK_DATA_T &temp_pack_data);
    void reset_uploadfile(HTTP2_POST_DATA_T &temp_pack_data);
    void post_data_process(HTTP2_POST_DATA_T &temp_pack_data, unsigned char islast_pack);
    void multipart_post_file_field(HTTP2_POST_DATA_T &temp_post_data);
    void post_form_to_postfield(std::string_view form_post_name, std::string_view form_post_value, std::shared_ptr<httppeer> steam_httppeer);
    void post_www_form_urlencoded(HTTP2_POST_DATA_T &temp_post_data);
    void post_multipart_formdata(HTTP2_POST_DATA_T &temp_post_data, unsigned char islast_pack);
    void post_multipart_itemcontent_append(HTTP2_POST_DATA_T &temp_post_data);
    void post_multipart_itemcontent(HTTP2_POST_DATA_T &temp_post_data, bool);
    void readrawfileformdata(HTTP2_POST_DATA_T &temp_pack_data, unsigned char islast_pack);
    void readgoaway(const HTTP2_PACK_DATA_T &temp_pack_data);
    void readping(const HTTP2_PACK_DATA_T &temp_pack_data);
    void readrst_stream(const HTTP2_PACK_DATA_T &temp_pack_data);
    void readwinupdate(const HTTP2_PACK_DATA_T &temp_pack_data);

    void headertype1(unsigned char c, std::string_view buffer, unsigned int &begin, std::shared_ptr<httppeer>);
    void headertype2(unsigned char c, std::string_view buffer, unsigned int &begin, std::shared_ptr<httppeer>);
    void headertype3(unsigned char c, std::string_view buffer, unsigned int &begin, std::shared_ptr<httppeer>);
    void headertype4(unsigned char c, std::string_view buffer, unsigned int &begin, std::shared_ptr<httppeer>);
    void dynamic_table_size_update(unsigned char c, std::string_view buffer, unsigned int &begin, std::shared_ptr<httppeer>);
    // 逐条解完一个头块（RFC 7541 §6.1~6.3 的 5 种表示），推进动态表并把每个字段交给
    // header_process。请求头块与 trailers 块共用这一条循环：跳过它等于让本端解码表
    // 和对端编码器失步，下一个头块就会从错位处开始解。
    void hpack_block_process(std::string_view header_data, std::shared_ptr<httppeer>);
    // RFC 7541 §4.1：按字节逐出动态表尾部条目，直至 dynamic_table_size <= dynamic_table_max_size。
    // 每次增量插入（headertype2）和显式 Size Update（dynamic_table_size_update）都要调。
    void evict_dynamic_table();

  public:
    void headers_parse(const HTTP2_HEADER_FRAME_T &, std::shared_ptr<httppeer>);
    // 返回本次真正消费掉的字节数（出错时停在坏帧末尾），调用方据此保留未解析的尾部
    unsigned int process(const unsigned char *buffer, unsigned int buffersize);
    // 置连接级错误（默认走 GOAWAY 断连）
    void set_conn_error(unsigned int code, unsigned int h2 = 0x1);
    // 置流级错误（随 RST_STREAM 重置该流，保留连接）；sid 为出错流 id
    void set_stream_error(unsigned int code, unsigned int sid, unsigned int h2 = 0x1);
    // HPACK（RFC 7541）解码层失败：内部编码坏了、索引越界、整数/字符串长度解不出来，
    // 错误码必须是 COMPRESSION_ERROR(0x9)；头字段本身的违例（RFC 7540 §8.1.2）不走这里，仍是 PROTOCOL_ERROR。
    void hpack_fail(unsigned int code)
    {
        error           = code;
        h2_error_code   = 0x9;
        error_is_conn   = true;
        error_stream_id = 0;
    }
    // RST_STREAM 后回收该流的全部状态，避免 http_data/http_post_data/窗口记账随请求数无限增长，
    // 也防止流还在 stream_list 队列时被 spawn 成孤儿。send_rst 仅由服务端流级错误置位；
    // 客户端发来的 RST_STREAM 必须保持 false，不能回显 RST。
    bool cleanup_stream(unsigned int sid, bool send_rst = false,
                        unsigned int rst_code = CONST_HTTP2_STREAM_ERROR_CANCEL);
    // 复位错误状态到默认值（error=0、连接级、无流、PROTOCOL_ERROR）。
    // 流级错误处理完一轮后调用，便于主循环继续复用本解析器处理后续帧。
    void clear_error();
    void data_process();
    bool header_host_process(const std::string &header_value, std::shared_ptr<httppeer>);
    // 校验并落地 Host/:authority：长度、语法、重复与两侧一致性
    // Validate and store Host/:authority: length, syntax, duplicates, and cross-check
    bool host_header_set(std::string &header_value, std::shared_ptr<httppeer>, bool is_authority);
    void getacceptencoding(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void header_process(std::string header_name, std::string header_value, int, std::shared_ptr<httppeer>);
    void cookie_process(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void getacceptlanguage(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void range_process(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void path_process(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void getaccept(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void getcontenttype(const std::string &, const std::string &, std::shared_ptr<httppeer>);
    void getifnonematch(const std::string &, const std::string &, std::shared_ptr<httppeer>);

    void callposttype(const std::string &header_value, std::shared_ptr<httppeer>, HTTP2_POST_DATA_T &pd);
    void clsoesend();
    void procssparamter(std::string_view buffer_key, std::string_view buffer_value, std::shared_ptr<httppeer> steam_httppeer);
    void process_pack();
    void read_pack_data(const unsigned char *buffer, unsigned int buffersize);
    // 收到的字节按实从本端接收窗口扣掉；扣到阈值以下就把这一笔补量记下来投递。
    // 扣减是饱和的（不小于 0），给「收下了但正文不要」的出口用。
    void consume_conn_window(unsigned int bytes);

  public:
    unsigned int error      = 0;
    // 连接级错误对应的 HTTP/2 错误码，随 GOAWAY 带出；默认 PROTOCOL_ERROR(0x1)。
    // 各类校验在置 error 时同时设置它（如 FRAME_SIZE_ERROR=0x6），否则 GOAWAY 会发成 NO_ERROR(0)。
    unsigned int h2_error_code = 0x1;
    // 流级错误归属：出错流 id（连接级为 0）+ 是否连接级。
    // 默认 error_is_conn=true，即所有未显式改用 set_stream_error() 的 error 站点仍走 GOAWAY 断连，
    // 保证「没改到的站点」行为不变，只有逐站改写的请求级校验才会降级为 RST_STREAM。
    unsigned int error_stream_id = 0;
    bool        error_is_conn    = true;
    unsigned int readoffset = 0;

    // 头部块是否进行中：某流 HEADERS/CONTINUATION 尚未 END_HEADERS 时为真。
    // 用于 RFC 9113 §6.10：进行中收到非 CONTINUATION 帧即连接级 PROTOCOL_ERROR。
    // 单标志位：正常分发路径仅一条 bool 比较，零开销；罕见的多流交错 pending 时可能提前断连。
    bool header_block_pending = false;

    // 正在解的头块是 trailers（RFC 9113 §8.1）：header_process 据此拒绝伪头字段并把字段值丢弃。
    // 只在 readheaders 解某一块期间为真，不跨帧、不跨连接。
    bool h2_trailer_block = false;

    // 整个连接累计进入 post_form_to_postfield 的次数；超 CONST_HTTP_POST_FIELD_COUNT_PARSE(8192) 断连接。
    // peer->post 是 obj_val 嵌套容器，peer->post.size() 只统计顶层 key，深层 foo[a][b][c]=val 绕过；
    // 这个计数器在解析层精确统计所有进入条目，防 hashdos 嵌套键放大攻击。
    // Connection-wide post_form_to_postfield entry counter. Hard cap at
    // CONST_HTTP_POST_FIELD_COUNT_PARSE. peer->post.size() counts only top-level obj_val keys;
    // nested foo[a][b][c]=val bypass it entirely. This counter at parse time is the precise
    // defense against hashdos-style nested-key amplification.
    unsigned int post_field_count = 0;
    // 滑动窗口起点: 20 分钟内累计到 8192 触发 GOAWAY；窗口过了还没到阈值就归零重来。
    // 0 表示计数器还没启动过，第一次进入 post_form_to_postfield 时设为当前时间。
    time_t begin_postfield_time = 0;

    unsigned int steam_count = 0;
    unsigned int isfinsish   = 0;

    // Rapid Reset(CVE-2023-44487) protection: count RST_STREAM frames per connection.
    // When it exceeds the threshold the connection is closed via GOAWAY.
    unsigned char rst_stream_count = 0;

    struct http2_setting_t setting_data;

    //std::vector<std::pair<std::string, std::string>> header_lists;
    std::list<std::pair<std::string, std::string>> dynamic_lists;
    unsigned int dynamic_table_max_size = CONST_HTTP2_DYNAMIC_TABLE_MAX_SIZE;
    // dynamic_lists 当前占用字节数（每条 name+value+32），随插入与逐出同步增减，
    // 让逐出不必每次重算全表。
    unsigned int dynamic_table_size = 0;
    // struct http2_goaway_t goaway_data;
    // unsigned long long content_length;
    std::atomic_bool task_in               = false;
    std::shared_ptr<client_session> peer_session;

    // ---- 本端接收窗口记账（RFC 9113 §6.9）----
    // 单靠一个全局计数器不行：HEADERS 时无条件重置、DATA 扣减不分流、补窗口
    // 却整笔补给「恰好让全局计数越线的那一条流」。两个 POST 并发时，后到的 HEADERS
    // 会把前一条流已消费的额度抹掉，导致前一条流再也不会被补窗口，对端发完自身
    // 窗口后停发，服务端 http_post_data 永远等不到 last_pack（静默挂死）。
    // 记账拆成「连接级 + 每流」两套独立：
    //   conn_recv_window_num  连接级剩余额度，目标是 CONST_HTTP2_LOCAL_INITIAL_WINDOW
    //   httppeer::h2send 块内 recv_window  每流剩余额度与待补量，初值为 CONST_HTTP2_LOCAL_INITIAL_WINDOW
    unsigned int conn_recv_window_num = CONST_HTTP2_LOCAL_INITIAL_WINDOW;
    // 连接级窗口是否已从 RFC 初值 65535 抬到目标水位；延迟到首次消费 DATA 时抬升。
    // 连接级窗口只能用 stream id = 0 的 WINDOW_UPDATE 改变，且只抬升一次。
    bool conn_recv_window_raised = false;

    // 客户端已使用过的最大流 id。RFC 9113 §5.1.1 要求客户端新开的流 id 必须
    // 严格递增（客户端只能使用奇数流 id），否则必须按协议错误处理。
    unsigned int max_client_stream_id = 0;
    // 落在「未知 / 已结束」流上的 WINDOW_UPDATE 被丢弃的次数。远程对端可以随意给
    // 任意流 id 发 WINDOW_UPDATE，本端没有流状态机，只能拿「本连接见过的最大客户端
    // 流 id + 该流是否还活着」近似判定；计数用来排查「窗口给了却不发」。
    unsigned int winupdate_dropped = 0;

    std::map<unsigned int, std::shared_ptr<httppeer>> http_data;
    std::map<unsigned int, std::weak_ptr<httppeer>> http_data_weak;
    std::map<unsigned int, HTTP2_POST_DATA_T> http_post_data;

    //new data
    std::map<unsigned int, HTTP2_HEADER_FRAME_T> http2_header_recvs;
    std::map<unsigned int, HTTP2_DATA_FRAME_T> http2_data_recvs;
    struct HTTP2_PACK_DATA_T pack_data;

    std::queue<unsigned int> stream_list;

    std::atomic<bool> http2_loop_in = false;
};
}// namespace http
#endif
