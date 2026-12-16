/**
 *  @copyright copyright 2022, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file http2_parse.cpp
 *  @date 2022-10-12
 *
 *  http2 protocol parse file
 *
 *
 */
#include <iostream>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <sstream>
#include <algorithm>
#include <sstream>
#include <map>
#include <list>
#include <filesystem>

#include <string_view>
#include <vector>
#include <cmath>
#include <thread>
#include <chrono>
#include <cstring>
#include <limits>

#include "http2_frame.h"
#include "http2_parse.h"
#include "client_session.h"
#include "http2_huffman.h"
#include "server.h"

#include "terminal_color.h"
#include "debug_log.h"
#include "server_localvar.h"
#include "urlcode.h"
#include "request.h"
#include "func.h"
#include "cost_define.h"
#ifndef WIN32
#include <unistd.h>
#endif

// Windows 头文件把 DELETE 定义成宏，会干扰 HEAD_METHOD::DELETE 的写法。
// Windows headers define DELETE as a macro; it breaks HEAD_METHOD::DELETE.
#ifdef DELETE
#undef DELETE
#endif

#ifdef WIN32
#define stat _stat
#endif

namespace http
{
// 连接级错误：直接 GOAWAY 断连（RFC 9113 §5.4.1）。
// 例：在 idle / 偶数 / 未知流上收到 DATA（PROTOCOL_ERROR）。
void http2parse::set_conn_error(unsigned int code, unsigned int h2)
{
    error           = code;
    error_is_conn   = true;
    error_stream_id = 0;
    h2_error_code   = h2;
}

// 流级错误：只 RST_STREAM 重置该流，保留连接（RFC 9113 §5.4.2）。
// 例：在已 open / half-closed 的流上又收到 DATA（STREAM_CLOSED）。
void http2parse::set_stream_error(unsigned int code, unsigned int sid, unsigned int h2)
{
    error           = code;
    error_is_conn   = false;
    error_stream_id = sid;
    h2_error_code   = h2;
}

void http2parse::setsession(std::shared_ptr<client_session> peer_sock) { peer_session = peer_sock; }

// multipart 的 boundary 归一化：去引号、限长。
// 与 HTTP/1 (http_parse.cpp 的 boundary_normalize) 保持完全一致的口径。
// 但 HTTP/2 的 getcontenttype 当时漏了，这里补上，避免两边再次分叉。
// 放在匿名 namespace 里，既不影响其他翻译单元，也能在 unity 构建下与 HTTP/1 的同名函数共存。
namespace
{
bool http2_boundary_normalize(std::string &out, std::string_view raw)
{
    if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"')
    {
        raw.remove_prefix(1);
        raw.remove_suffix(1);
    }
    if (raw.empty() || raw.size() > 72)
    {
        return false;
    }
    out.assign(raw);
    return true;
}

// HPACK 整数续位解析（RFC 7541 §5.1）
// 调用方已读出前缀 initial_value (= first_byte & prefix_mask)，begin 已指向续位字节位置
// 若 initial_value != prefix_mask → 无前缀续位，直接成功（out_result=initial_value）
// 否则循环读续位字节直到遇到无续位位 或 溢出 或 越界
// 返回 true 成功；失败时 err_code 写入 error_out，begin 前进位置不确定
// h2_error_out 同步写成 COMPRESSION_ERROR(0x9)：整数解不出来是 HPACK 压缩会话的错，
// 不是 §8.1 的语义错，GOAWAY 带 0x1 会让对端按协议违例去处理，重发策略判错方向。
static bool hpack_int_decode(std::string_view data, unsigned int &begin, unsigned int initial_value, int prefix_bits, unsigned int &out_result, unsigned int &error_out, unsigned int &h2_error_out, int err_code)
{
    unsigned int prefix_mask = (1u << prefix_bits) - 1;
    if (initial_value != prefix_mask)
    {
        out_result = initial_value;
        return true;
    }

    unsigned long long acc   = initial_value;
    unsigned long long shift = 0;

    while (true)
    {
        if (begin >= data.size())
        {
            error_out    = err_code;
            h2_error_out = 0x9;
            return false;
        }
        unsigned char b = (unsigned char)data[begin];

        if (shift > 56)
        {
            error_out    = err_code;
            h2_error_out = 0x9;
            return false;
        }

        acc += (unsigned long long)(b & 0x7F) * (1ULL << shift);
        shift += 7;
        begin += 1;

        if ((b & 0x80) == 0)
        {
            break;
        }
    }

    if (acc > 0xFFFFFFFFULL)
    {
        error_out    = err_code;
        h2_error_out = 0x9;
        return false;
    }
    out_result = (unsigned int)acc;
    return true;
}
}// namespace

void http2parse::clsoesend()
{
    for (auto iter = http_data.begin(); iter != http_data.end();)
    {
        if (iter->second->issend && !iter->second->h2s().stream_is_dead)
        {
            try
            {
                iter->second->isclose = true;
                iter->second->clsoesend();
            }
            catch (const std::exception &e)
            {
                DEBUG_LOG("http2parse user_code_handler_call error");
            }
        }
        iter++;
    }
}

void http2parse::readheaders(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    auto iter = http2_header_recvs.find(temp_pack_data.stream_id);
    // 保留位掩码按帧型取，不能共用一张：HEADERS 的合法位是 END_STREAM(0x01)/END_HEADERS(0x04)/
    // PADDED(0x08)/PRIORITY(0x20)，保留面 0xD2；CONTINUATION 只允许 END_HEADERS，保留面 0xFB。
    // 用 0xD2 判 CONTINUATION 时，它带 END_STREAM/PADDED/PRIORITY 会被当成合法帧收下。
    unsigned char reserved_mask = (temp_pack_data.frame_type == 0x09) ? 0xFB : 0xD2;
    if ((temp_pack_data.flags & reserved_mask) != 0)
    {
        //非头部内容
        error = 40015;
        return;
    }

    // ---- 流合法性校验（RFC 9113 §5.1.1 / §6.10 / §8.1）----
    // 必须校验流 id：不校验时客户端可以用偶数 id、0、以及已用过的 id 反复开新流，
    // 只要只发 HEADERS 不结束 body，就不会计入 server.cpp 的 steam_count，
    // http_data / http_post_data / http2_header_recvs 会被无上限撑大。
    // 但「id 不比最大值大」不等于重复开流：同一条还在收请求体的流上再来一枚
    // HEADERS 是合法的 trailers（§8.1），按新流判就是拿连接级 GOAWAY 杀合法请求。
    bool is_trailer_block = false;
    if (iter == http2_header_recvs.end())
    {
        if (temp_pack_data.frame_type != 0x01)
        {
            // CONTINUATION 必须紧跟在 HEADERS 之后，不能凭空出现
            error = 40008;
            return;
        }
        if (temp_pack_data.stream_id == 0 || (temp_pack_data.stream_id & 0x1) == 0)
        {
            // 客户端发起的流必须是奇数；流 0 只能用于连接级帧
            error = 40006;
            return;
        }
        auto live_iter = http_data.find(temp_pack_data.stream_id);
        if (live_iter != http_data.end() && !live_iter->second->h2s().stream_is_dead &&
            !live_iter->second->isfinish)
        {
            // 这条流的本端状态是 open（头块已解完、请求体未收尾）——本帧是 trailers。
            // §8.1 要求承载 trailers 的 HEADERS 置 END_STREAM：本端正是靠它给请求体收尾，
            // 没置等于这一侧永远说不完，但违例只涉及这条流，按 §5.4.2 走流级。
            if ((temp_pack_data.flags & HTTP2_HEADER_END_STREAM) == 0)
            {
                set_stream_error(40223, temp_pack_data.stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                return;
            }
            is_trailer_block = true;
        }
        if (!is_trailer_block)
        {
            if (temp_pack_data.stream_id <= max_client_stream_id)
            {
                // 新流的 id 必须严格递增，重复或倒退的 id 属于协议错误
                error = 40006;
                return;
            }
            // 卡闸用 http_data_weak 里 lock() 非空数（真正存活流数），
            // 避免 process() 连续 parse 多 HEADERS 帧时 http_data 累积到 CONST_HTTP2_MAX_STREAMS
            unsigned int live_streams = 0;
            for (auto &wit : http_data_weak)
                if (wit.second.lock())
                    live_streams++;
            if (live_streams >= CONST_HTTP2_MAX_STREAMS || http2_header_recvs.size() >= CONST_HTTP2_PENDING_HEADER_BLOCKS)
            {
                // 「body 未结束的流」和「头部块未结束的流」都必须计数
                error = 40010;
                return;
            }
            max_client_stream_id = temp_pack_data.stream_id;
        }
        // trailers 不占新流额度，也不推进 max_client_stream_id：这条流已在 http_data 里
        // 计过一次，每条已开流最多挂一个未完成的块，撑大的量由上面那条 http_data 判定兜住。
    }

    if (iter == http2_header_recvs.end())
    {
        HTTP2_HEADER_FRAME_T temp;
        temp.length     = temp_pack_data.length;
        temp.frame_type = temp_pack_data.frame_type;

        // 1 位位域装不下 0x04/0x08/0x20 这种掩码原值（截进去就剩 0），必须归一化成 0/1。
        // CONTINUATION 不带 END_STREAM/PADDED/PRIORITY，只有 END_HEADERS，所以下面追加
        // 续帧时只覆盖 END_HEADERS 这一个位。
        temp.flags.END_STREAM  = (temp_pack_data.flags & HTTP2_HEADER_END_STREAM) ? 1 : 0;
        temp.flags.END_HEADERS = (temp_pack_data.flags & HTTP2_HEADER_END_HEADERS) ? 1 : 0;
        temp.flags.PADDED      = (temp_pack_data.flags & HTTP2_HEADER_PADDED) ? 1 : 0;
        temp.flags.PRIORITY    = (temp_pack_data.flags & HTTP2_HEADER_PRIORITY) ? 1 : 0;

        temp.stream_id   = temp_pack_data.stream_id;
        temp.is_trailers = is_trailer_block;

        // RFC 9113 §4.1 + §6.2：Pad Length 与 Padding 只属于起始 HEADERS 帧，
        // CONTINUATION 的 payload 全部是压缩头块片段。所以必须在「手里还是完整一帧」时
        // 把首帧前缀（Pad Length、Priority）和这一帧尾部的填充切掉，content 里只留 HPACK。
        // 等合并完再按尾部偏移切除，切掉的是最后一枚 CONTINUATION 的正文，而首帧的填充
        // 字节被留在块中间当成 HPACK——整块错位，本端自己报 COMPRESSION_ERROR 断连。
        unsigned int first_off = 0;
        unsigned int first_pad = 0;
        if (temp.flags.PADDED)
        {
            if (temp_pack_data.payload.size() == 0)
            {
                error = 40013;
                return;
            }
            first_pad = static_cast<unsigned char>(temp_pack_data.payload[0]);
            first_off = 1;
        }
        if (temp.flags.PRIORITY)
        {
            if (temp_pack_data.payload.size() < first_off + 5)
            {
                error = 40019;
                return;
            }
            temp.stream_dependency = (static_cast<unsigned int>(static_cast<unsigned char>(temp_pack_data.payload[first_off])) << 24) |
                                     (static_cast<unsigned int>(static_cast<unsigned char>(temp_pack_data.payload[first_off + 1])) << 16) |
                                     (static_cast<unsigned int>(static_cast<unsigned char>(temp_pack_data.payload[first_off + 2])) << 8) |
                                     static_cast<unsigned char>(temp_pack_data.payload[first_off + 3]);
            temp.stream_dependency &= 0x7FFFFFFFu;
            temp.priority_weight = static_cast<unsigned char>(temp_pack_data.payload[first_off + 4]);
            temp.priority_self_dependency = temp.stream_dependency == temp.stream_id;
            first_off += 5;
        }
        // 参照系是本帧自身长度（不是合并块）：有前缀时 header block fragment 至少留 1 字节，
        // 填充超过本帧即畸形帧。无前缀（未带 PADDED/PRIORITY）时不判，空 payload 交给
        // 后面的伪头校验按缺 :method 处理，与改动前一致。
        if (first_off > 0 && first_off + first_pad >= temp_pack_data.payload.size())
        {
            error = 40019;
            return;
        }
        temp.content.assign(temp_pack_data.payload.data() + first_off,
                            temp_pack_data.payload.size() - first_off - first_pad);

        http2_header_recvs.insert_or_assign(temp_pack_data.stream_id, std::move(temp));
        iter = http2_header_recvs.find(temp_pack_data.stream_id);
    }
    else
    {
        if (iter->second.flags.END_HEADERS > 0)
        {
            error = 40008;
            return;
        }
        // pending header-block cap on the CONTINUATION path too: an attacker can hold
        // HEADERS without END_HEADERS and keep pumping CONTINUATION forever, so we must
        // cap the total pending count on every frame, not just the initial HEADERS.
        if (http2_header_recvs.size() >= CONST_HTTP2_PENDING_HEADER_BLOCKS)
        {
            error = 40010;
            return;
        }
        iter->second.content.append(temp_pack_data.payload);
    }

    if (iter->second.content.size() > CONST_HTTP_HEADER_BODY_SIZE)
    {
        //two check header payload size
        error = 40014;
        return;
    }

    // 只有 END_HEADERS 会随当前帧变化：首帧没结束、续帧结束。
    iter->second.flags.END_HEADERS = (temp_pack_data.flags & HTTP2_HEADER_END_HEADERS) ? 1 : 0;

    if (iter->second.flags.END_HEADERS == 0)
    {
        //未结束
        header_block_pending = true;
        return;
    }

    // 首帧的 Pad Length / Priority / Padding 已在存入时切掉，这里拿到的就是完整 HPACK 块。

    if (iter->second.is_trailers)
    {
        unsigned int trailer_sid = iter->second.stream_id;
        const bool priority_self_dependency = iter->second.priority_self_dependency;
        std::string trailer_block;
        trailer_block.swap(iter->second.content);
        http2_header_recvs.erase(iter);
        header_block_pending = false;

        // 本端不消费 trailer 字段值，但不能跳过解码：动态表必须跟着对端的编码器走。
        // 名值落进一个用完即弃的 peer 里丢掉（header_process 见 h2_trailer_block 即返回，
        // 不碰这条流真正的请求对象，业务看到的头表和改前一样）。
        auto trailer_peer = std::make_shared<httppeer>();
        trailer_peer->stream_id = trailer_sid;
        trailer_peer->httpv     = 2;
        if (priority_self_dependency)
        {
            set_stream_error(40237, trailer_sid, 0x1);
        }
        h2_trailer_block = true;
        hpack_block_process(trailer_block, trailer_peer);
        h2_trailer_block = false;

        if (error != 0)
        {
            // 连接级由调用方 GOAWAY，流级由调用方 RST + cleanup_stream；
            // 半截 trailer 不会再有后续帧能补完，块条目上面已回收。
            return;
        }

        // §8.1：本帧带 END_STREAM，客户端这一侧到此说完。收尾口径逐条对齐
        // DATA(END_STREAM) 那条路径（readpostdata 末尾）：content-length 比对、
        // 正文收集状态与窗口记账回收、置 isfinish、进派发队列。
        // 少了这一段，只靠 trailers 结束的请求（gRPC 一类）永远不派发。
        auto live_iter = http_data.find(trailer_sid);
        if (live_iter != http_data.end() && !live_iter->second->h2s().stream_is_dead)
        {
            auto post_iter = http_post_data.find(trailer_sid);
            if (post_iter != http_post_data.end())
            {
                // 正文收集器还欠一次「最后一包」：urlencoded 只在 islast_pack 时才把攒下的
                // 名值对切进 post，json 才 from_json，multipart 才 reset_uploadfile。
                // 收尾既已在 trailers 上发生，就要在这里补这一刀，否则只靠 trailers 结束的
                // 请求业务读到的 post/json 是空的。
                // content 是上一枚 DATA 的窗口视图，必须先清空——case 1/3/4 会把它再 append
                // 一次进 rawcontent，不清空就把最后一个正文分片重复一遍。
                post_iter->second.content = std::string_view();
                post_data_process(post_iter->second, 1);
                if (error != 0)
                {
                    return;
                }
                if (live_iter->second->ishas_content_length &&
                    post_iter->second.exp_length != live_iter->second->content_length)
                {
                    set_stream_error(40202, trailer_sid, 0x1);// 0x1 = PROTOCOL_ERROR
                    return;
                }
                http_post_data.erase(post_iter);
            }
            live_iter->second->isfinish = true;
            stream_list.emplace(trailer_sid);
        }
        return;
    }

    auto steam_httppeer = acquire_peer_from_pool();
    if (!http_data.emplace(iter->second.stream_id, steam_httppeer).second)
    {
        // 同一流 id 已经建过请求对象：emplace 会静默失败，新 peer 变成没人应答的孤儿，
        // 而 http_data 里留着旧的。这里直接判协议错误（正常情况下前面的递增校验已拦住）。
        error = 40006;
        return;
    }
    steam_httppeer->content_length = 0;
    steam_httppeer->stream_id      = iter->second.stream_id;
    steam_httppeer->httpv          = 2;
    steam_httppeer->begin_request_headers();
    steam_httppeer->socket_session = peer_session;
    steam_httppeer->h2s().send_window.store(peer_session->remote_initial_window_size.load(std::memory_order_relaxed),
                                              std::memory_order_relaxed);
    steam_httppeer->h2s().recv_window = CONST_HTTP2_LOCAL_INITIAL_WINDOW;
    // isssl 的唯一事实来源是 socket（h1 侧也是从 socket 取值）。它原先由 :scheme 的头值反推，
    // 于是明文连接上对端发索引 7（:scheme https）就能把 is_ssl() 伪造成 true，TLS 连接上发索引 6
    // 又把真连接写成 false；而字面量形式的 :scheme 压根不落到那行，同一个请求两种编码两个答案。
    steam_httppeer->isssl = peer_session->isssl;

    if (iter->second.priority_self_dependency)
    {
        set_stream_error(40237, steam_httppeer->stream_id, 0x1);
    }
    headers_parse(iter->second, steam_httppeer);

    // 站点上传限额（upload_max_size）判的是头块里声明的 Content-Length，头块解完就已经够条件判，
    // 不必等正文——超限的请求一帧正文都不该收（h1 也在头完成处调同一个 check_upload_limit()）。
    // 这是站点策略违例，不是协议违例，所以只作废这一条流，连接照常复用；
    // headers_parse 已经报错时（error 非 0）不接管：错误分流得先走，不能一边断连一边回页面。
    // 没声明 Content-Length 的请求这里判不了（body 长度未知），留给正文收尾那条比对。
    if (error == 0 && steam_httppeer->ishas_content_length &&
        is_body_method(steam_httppeer->method))
    {
        unsigned int limit_status = steam_httppeer->check_upload_limit();
        if (limit_status > 0)
        {
            steam_httppeer->reject_status = limit_status;
            steam_httppeer->isfinish      = true;
            // 超限请求立即回包并回收流，不保留状态丢弃正文到 END_STREAM，避免攻击者持续上传耗尽带宽和连接窗口。
            // 响应结束后的 DATA 按已关闭流返回 RST_STREAM(STREAM_CLOSED)，促使客户端停发。
            // 正文收集状态也必须撤掉，否则后续 DATA 会被误当 body 并触发 content-length 连接级错误。
            http_post_data.erase(steam_httppeer->stream_id);
            // HEADERS 自带 END_STREAM 的 POST 没有正文，headers_parse 已经就地派发过一次。
            if (!iter->second.flags.END_STREAM)
            {
                stream_list.emplace(steam_httppeer->stream_id);
            }
        }
    }
    // isuse_fastcgi() 已删除：路由预查挪到 loop 里，php 处理挪到 server 新方法
    http2_header_recvs.erase(iter);
    header_block_pending = false;
}
void http2parse::hpack_block_process(std::string_view header_data, std::shared_ptr<httppeer> steam_httppeer)
{
    // 本块里第一个落定的流级错误码，0 表示还没出现。流级错误可能由调用方在解块前置入，
    // 因此这里不能假设进入时 error 必为 0。
    unsigned int stream_error_in_block = 0;
    bool header_representation_seen = false;
    // HPACK 解码出的 header representation 条数。每条 headertypeX（indexed / literal with
    // indexing / literal without indexing / literal never indexed）都计数一次；Dynamic Table
    // Size Update 不计数。超过 CONST_HTTP2_MAX_HEADER_LIST_ITEMS 时断连（COMPRESSION_ERROR）。
    // Count of HPACK-decoded header representations. Every headertypeX (indexed / literal with
    // indexing / literal without indexing / literal never indexed) counts as one; Dynamic Table
    // Size Updates do not. Over CONST_HTTP2_MAX_HEADER_LIST_ITEMS → connection-level abort.
    unsigned int decoded_items = 0;
    for (unsigned int h_begin = 0; h_begin < (unsigned int)header_data.size(); h_begin++)
    {
        unsigned char c = header_data[h_begin];

        if (c & 0x80)
        {
            header_representation_seen = true;
            headertype1(c, header_data, h_begin, steam_httppeer);
        }
        else if ((c & 0xC0) == 0x40)
        {
            header_representation_seen = true;
            headertype2(c, header_data, h_begin, steam_httppeer);
        }
        else if ((c & 0xF0) == 0x10)
        {
            header_representation_seen = true;
            headertype3(c, header_data, h_begin, steam_httppeer);
        }
        else if ((c & 0xF0) == 0)
        {
            header_representation_seen = true;
            headertype4(c, header_data, h_begin, steam_httppeer);
        }
        else if ((c & 0xE0) == 0x20)
        {
            // RFC 7541 §4.2：Dynamic Table Size Update 只能出现在头块开头。
            if (header_representation_seen)
            {
                hpack_fail(40238);
                return;
            }
            dynamic_table_size_update(c, header_data, h_begin, steam_httppeer);
        }
        else
        {
            // 未知首字节前缀是 HPACK 成帧违例，连接级。这里显式定级而不只写 error：
            // 本块前面可能已经落着一条流级错误（error_is_conn 已经是 false），裸赋值
            // 会把连接级伪装成流级，只 RST 一条流，连接带着解不动的动态表继续收后续块。
            set_conn_error(40205, h2_error_code);
            return;
        }

        // 每个 headertypeX（非 Dynamic Table Size Update）计一条。超限立即断连，
        // 防止 HPACK bomb：16KB HPACK 编码可解出上万条 header，每条进 std::map
        // 红黑树节点分配会导致 OOM。
        // Every headertypeX (not Dynamic Table Size Update) counts one. Over the cap →
        // immediate connection abort. Guards against HPACK bombs: 16KB of encoded indexes
        // decode to tens of thousands of headers, each triggering a std::map node allocation.
        if ((c & 0xE0) != 0x20)
        {
            ++decoded_items;
            if (decoded_items > CONST_HTTP2_MAX_HEADER_LIST_ITEMS)
            {
                set_conn_error(40206, 0x9); // COMPRESSION_ERROR
                return;
            }
        }

        // 连接级错误（HPACK 压缩失败、成帧违例）必须立刻弃块；流级错误只打死本流，
        // 本块剩下的字节还要继续解：动态表由对端编码器同步推进，此处一 return 就等于
        // 本端表落后 N 条（含 Dynamic Table Size Update 一起丢），同连接后续每个头块
        // 都会按错位的名/值解出来——那条连接上明明合法的请求会被解坏，比 GOAWAY 严重得多。
        // 流级站点由 header_process 顶部的守卫跳过存储，解字节的部分照常走完。
        // Only a connection-level error may abandon the rest of the block. A stream-level
        // error must keep decoding: the dynamic table advances in lockstep with the peer's
        // encoder, so bailing out here leaves this end behind by every entry (and the
        // Dynamic Table Size Update) still in the block, and each later header block on the
        // connection then decodes misaligned names and values.
        if (error > 0)
        {
            if (error_is_conn)
            {
                return;
            }
            if (stream_error_in_block == 0)
            {
                stream_error_in_block = error;
            }
            else if (error != stream_error_in_block)
            {
                // 块里换了一个错误码：header_process 已经短路，剩下能报错的只有
                // hpack_int_decode 和 Dynamic Table Size Update 这些 HPACK 站点，它们
                // 一律是连接级压缩错误。不显式定级就会沿用先前的流级标记，GOAWAY 变成
                // RST，连接在错位动态表上继续解后面每个流的头块。
                set_conn_error(error, h2_error_code);
                return;
            }
        }
    }
}
void http2parse::headers_parse(const HTTP2_HEADER_FRAME_T &header_block_obj, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int header_stream_id = steam_httppeer->stream_id;
    hpack_block_process(header_block_obj.content, steam_httppeer);
    if (error > 0)
    {
        return;
    }

    // CORS：OPTIONS 预检的 ACAO 由 send_cors_domain() 按白名单判定输出，
    // 普通请求的 ACAO 在解析到 origin 头那一刻就判定了（头名长度 6 的 'o' 分支），
    // 这里请求头虽已解完，但不再需要任何 CORS 处理

    // ---- RFC 7540/9113 §8.1.2.3 请求伪头跨头块校验（headertypeX 全跑完才知道）----
    // 必须在 method 分派之前：POST/QUERY + END_STREAM 分支要在这里 return，
    // 放在分派之后那条分支就绕过了整块校验，非法请求会先进业务再被重置。
    // 重复伪头 → PROTOCOL_ERROR（h2spec 8.1.2.3 #5/#6/#7）
    if (steam_httppeer->h2_method_dup ||
        steam_httppeer->h2_scheme_dup ||
        steam_httppeer->h2_path_dup)
    {
        set_stream_error(40025, header_stream_id, 0x1);
        return;
    }
    // :method / :scheme / :path 缺失 → PROTOCOL_ERROR（h2spec 8.1.2.3 #2/#3/#4）
    // CONNECT 允许没有 :path 和 :scheme（RFC 9113 §8.5），但我们不处理 CONNECT，
    // 所以一律要求这三个伪头必须各出现一次。
    if (!steam_httppeer->h2_method_seen ||
        !steam_httppeer->h2_scheme_seen ||
        !steam_httppeer->h2_path_seen)
    {
        set_stream_error(40025, header_stream_id, 0x1);
        return;
    }
    // :path 空值 → PROTOCOL_ERROR（h2spec 8.1.2.3 #1）
    // :path 不能是空串（CONNECT 除外，但我们不处理 CONNECT）
    if (steam_httppeer->urlpath.empty())
    {
        set_stream_error(40025, header_stream_id, 0x1);
        return;
    }
    // RFC 9113 §8.3.1：:authority 与 host 一个都没有 → 畸形请求。
    // 与 h1 侧 40235 同口径：缺归属信息时 peer->host 为空，find_host_index() 把这条流落到
    // 0 号站点（默认站点），多站点部署下等于把请求送进错误的虚拟主机。
    // CONNECT 可以不带这两者（RFC 9113 §8.5），但本框架不处理 CONNECT，与上面三个伪头一样一律要求。
    // 空值不在这里管：host_header_set() 在置 seen 位之前就把它按 40171 拦下了。
    // 畸形请求按 §8.1.1 是流级错误：只重置这一条流，同连接其它在途流不受影响，
    // 否则一条畸形请求就能用 GOAWAY 打掉整条连接上的全部请求。
    // A request with neither :authority nor Host is malformed (RFC 9113 §8.3.1): peer->host
    // stays empty and find_host_index() dispatches it to site 0, the default vhost. CONNECT
    // may omit both (§8.5), but CONNECT is not served here, so the rule stays unconditional.
    // Empty values are not handled here — host_header_set() rejects them with 40171 before
    // it sets the seen flags. Stream-scoped per §8.1.1: one malformed request must not take
    // down every other in-flight stream on the connection with a GOAWAY.
    if (!steam_httppeer->h2_authority_seen && !steam_httppeer->h2_host_seen)
    {
        set_stream_error(40181, header_stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
        return;
    }

    // END_STREAM 已到但声明了非零 content-length、且一帧 DATA 都没有：长度不符，
    // 不能把空 body 当完整请求派发。不区分方法：GET/PUT/HEAD 等非 body 方法同样适用。
    // 流级错误，同连接上其它在途流不受影响。
    // END_STREAM arrived with a declared non-zero content-length and no DATA frame:
    // a length mismatch, never dispatch an empty body. Method-agnostic: GET/PUT/HEAD
    // and other non-body methods are covered too. Stream-scoped.
    if (header_block_obj.flags.END_STREAM && steam_httppeer->ishas_content_length &&
        steam_httppeer->content_length != 0)
    {
        set_stream_error(40227, header_stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
        return;
    }

    // 超过对外承诺的并发流上限（SETTINGS_MAX_CONCURRENT_STREAMS）：
    // 只重置触发上限的这一条流，连接和同连接其它在途流保留（RFC 9113 §5.1.2）。
    // 头块已经解完，HPACK 动态表与对端保持同步，可以安全地只 RST_STREAM。
    // Over the advertised concurrent stream limit: reset only this stream and keep the
    // connection (RFC 9113 §5.1.2). The header block is fully decoded here, so the HPACK
    // dynamic table stays in sync and a stream-level reset is safe.
    {
        // 同一读批次内尚未派发的流在 http_data，已派发的流在 http_data_weak；两者都计入，
        // 且当前流已经插入 http_data，因此总数包含本条新流，上限判断必须是 > 而不是 >=。
        if (http_data.size() + http_data_weak.size() > CONST_HTTP2_MAX_CONCURRENT_STREAMS)
        {
            // 已把 END_STREAM/RST 按序交给 HTTP/2 发送协程的流不再占并发名额。
            unsigned int live_streams = 0;
            for (const auto &entry : http_data)
            {
                if (!entry.second->h2s().completion_done && !entry.second->h2s().stream_is_dead &&
                    !entry.second->h2s().end_stream_queued.load(std::memory_order_acquire))
                {
                    live_streams++;
                }
            }
            for (auto &weak_peer : http_data_weak)
            {
                if (http_data.find(weak_peer.first) != http_data.end()) continue;
                auto peer = weak_peer.second.lock();
                if (peer && !peer->h2s().completion_done && !peer->h2s().stream_is_dead &&
                    !peer->h2s().rst_sent &&
                    !peer->h2s().end_stream_queued.load(std::memory_order_acquire))
                {
                    live_streams++;
                }
            }
            if (live_streams > CONST_HTTP2_MAX_CONCURRENT_STREAMS)
            {
                set_stream_error(40236, header_stream_id, 0x7);// 0x7 = REFUSED_STREAM
                return;
            }
        }
    }

    if (steam_httppeer->h2_authority_seen && steam_httppeer->h2_host_seen)
    {
        const auto authority = steam_httppeer->header.find(":authority");
        const auto host      = steam_httppeer->header.find("host");
        if (authority != steam_httppeer->header.end() &&
            host != steam_httppeer->header.end() &&
            authority->second != host->second)
        {
            set_conn_error(40173, 0x1);
            return;
        }
    }

    if (is_body_method(steam_httppeer->method))
    {
        DEBUG_LOG("http2 post client: %s %ud", steam_httppeer->url.c_str(), header_stream_id);
        // HEADERS 自带 END_STREAM：客户端这一侧已发完，流进入 half-closed(remote)，
        // 请求体长度就是 0。必须在这里就地派发，而且**绝不能**建 http_post_data：
        // 建了就等于对外宣布"本流还在收请求体"，随后到达的 DATA 会被当成 body 收下并
        // 再触发一次派发，同一个流回两份响应（RFC 9113 §5.1 要求此时回
        // RST_STREAM(STREAM_CLOSED)，h2spec 6.1.2 判失败）；只发 HEADERS(END_STREAM)
        // 的 POST 也会一直等一个永远不会来的 DATA 而静默挂死。
        if (header_block_obj.flags.END_STREAM)
        {
            // content-type 头回调可能已为本流建过收集条目（body 方法判定在先）：
            // 空 body 的 POST 没有后续 DATA 会收掉它，而提前到达的杂散 DATA 会因
            // "条目已存在"走 body 收集路径，绕过 data 帧处 isfinish 的 STREAM_CLOSED
            // 守卫（h2spec 6.1.2），同一 stream_id 回两份响应。就地撤掉。
            http_post_data.erase(header_stream_id);
            steam_httppeer->isfinish = true;
            stream_list.emplace(header_stream_id);
            return;
        }

        // 这里不再重置/授予接收窗口：
        //  * 新流的流级额度已由本端广告的 SETTINGS_INITIAL_WINDOW_SIZE 给出，
        //    不需要（也不应该）再补一次；
        //  * 每来一个 POST/QUERY 就把整条连接的接收记账重置成窗口目标值、并发出
        //    「连接级 + 流级」两个 WINDOW_UPDATE 的话：既抹掉其他流已消费的额度（并发 POST
        //    会静默挂死），又把对端连接窗口每请求顶高 16MB（约 129 次后超 2^31-1，
        //    对端必须按 FLOW_CONTROL_ERROR 断连）。

        auto iter = http_post_data.find(header_stream_id);
        if (iter == http_post_data.end())
        {
            HTTP2_POST_DATA_T temp_p;
            temp_p.peer      = steam_httppeer;
            temp_p.stream_id = header_stream_id;
            http_post_data.insert_or_assign(steam_httppeer->stream_id, std::move(temp_p));
        }
    }
    else
    {
        DEBUG_LOG("http2 get client: %s", steam_httppeer->url.c_str());
        steam_httppeer->isfinish = true;
        stream_list.emplace(header_stream_id);
    }
}
void http2parse::cookie_process([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    DEBUG_LOG("cookie_process:%s:%s", header_name.c_str(), header_value.c_str());
    unsigned int i = 0, linesize = static_cast<unsigned int>(header_value.size());
    std::string buffer_key;
    std::string buffer_value;

    // 空 cookie 头忽略，不在 header 里留空的 "cookie" 键，否则 FastCGI 会多带一个空 HTTP_COOKIE
    if (header_value.empty())
    {
        return;
    }
    // 多个 cookie 头合并进 header["cookie"]，先到的在前、以 "; " 连接
    if (!steam_httppeer->header["cookie"].empty())
    {
        steam_httppeer->header["cookie"].append("; ");
    }
    steam_httppeer->header["cookie"].append(header_value);

    for (; i < linesize; i++)
    {
        if (header_value[i] == 0x3D)
        {
            buffer_key = http::url_decode(buffer_value.data(), buffer_value.length());
            // Safe filtering allowed: A-Z a-z 0-9 _-
            std::string safe_key;
            safe_key.reserve(buffer_key.size());
            for (unsigned char c : buffer_key)
            {
                if ((c >= 'A' && c <= 'Z') ||
                    (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') ||
                    c == '_' || c == '-')
                {
                    safe_key.push_back(static_cast<char>(c));
                }
            }
            buffer_key.swap(safe_key);
            buffer_value.clear();
            continue;
        }
        if (header_value[i] == 0x3B)
        {
            buffer_value = http::url_decode(buffer_value.data(), buffer_value.length());
            // cookie 条数闸门：HTTP/2 每个 cookie header 调用一次 cookie_process，
            // 但 peer->cookie 是跨 header 的共享 map，直接 size() 即可覆盖全路径。
            // Cookie pair cap. HTTP/2 calls cookie_process once per cookie header, but
            // peer->cookie is a shared map across all headers; size() covers the full path.
            if (steam_httppeer->cookie.size() >= CONST_HTTP_COOKIE_COUNT_MAX)
            {
                error = 40157;
                return;
            }
            if (buffer_key.size() > 48)
            {
                error = 40157;
                return;
            }
            if (buffer_key.empty())
            {
                error = 40157;
                return;
            }
            steam_httppeer->cookie[buffer_key] = buffer_value;
            buffer_key.clear();
            buffer_value.clear();
            continue;
        }
        if (header_value[i] == 0x20)
        {
            continue;
        }
        buffer_value.push_back(header_value[i]);
    }
    if (buffer_value.size() > 0)
    {
        buffer_value = http::url_decode(buffer_value.data(),
                                        buffer_value.length());
        // cookie 条数闸门：循环结束后最后一对同样检查。
        // Cookie pair cap for the last pair after the loop ends.
        if (steam_httppeer->cookie.size() >= CONST_HTTP_COOKIE_COUNT_MAX)
        {
            error = 40158;
            return;
        }
        if (buffer_key.size() > 48)
        {
            error = 40158;
            return;
        }
        if (buffer_key.empty())
        {
            error = 40158;
            return;
        }
        steam_httppeer->cookie[buffer_key] = buffer_value;
    }
    else
    {
        if (buffer_key.size() > 48)
        {
            error = 40159;
            return;
        }
        if (buffer_key.size() > 0)
        {
            steam_httppeer->cookie[buffer_key] = "";
        }
        buffer_key.clear();
    }
}
void http2parse::path_process([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    DEBUG_LOG("path_process:%s:%s", header_name.c_str(), header_value.c_str());
    if (header_value.empty())
    {
        steam_httppeer->url.clear();
        steam_httppeer->urlpath.clear();
        steam_httppeer->querystring = {};
        steam_httppeer->pathinfos.clear();
        set_stream_error(40025, steam_httppeer->stream_id, 0x1);
        return;
    }

    auto decode_hex = [](unsigned char c, unsigned char invalid) -> unsigned char
    {
        if (c >= 'A' && c <= 'Z') return static_cast<unsigned char>(c - 'A' + 10);
        if (c >= 'a' && c <= 'z') return static_cast<unsigned char>(c - 'a' + 10);
        if (c >= '0' && c <= '9') return static_cast<unsigned char>(c - '0');
        return invalid;
    };

    steam_httppeer->url.assign(header_value);
    steam_httppeer->querystring = {};
    steam_httppeer->urlpath = "/";
    steam_httppeer->pathinfos.clear();
    steam_httppeer->urlpath.reserve(header_value.size() + 1);
    std::size_t query_pos = header_value.size();
    std::size_t seg_content = 1;
    std::size_t seg_decoded = 1;
    bool path_valid = true;
    bool add_separator = false;
    bool seg_nonempty = false;

    std::size_t path_pos = !header_value.empty() && header_value[0] == '/' ? 1 : 0;
    for (; path_pos < header_value.size(); ++path_pos)
    {
        const unsigned char c = static_cast<unsigned char>(header_value[path_pos]);
        if (c < 0x20 || c == 0x7f)
        {
            steam_httppeer->url.clear();
            steam_httppeer->urlpath.clear();
            steam_httppeer->querystring = {};
            steam_httppeer->pathinfos.clear();
            set_stream_error(40025, steam_httppeer->stream_id, 0x1);
            return;
        }
        if (c == '?')
        {
            query_pos = path_pos;
            break;
        }
        if (c == '/')
        {
            if (seg_nonempty)
            {
                const std::size_t seg_start = seg_decoded;
                if (path_valid)
                {
                    const std::size_t seg_size = steam_httppeer->urlpath.size() - seg_decoded;
                    if (seg_size > 255)
                    {
                        path_valid = false;
                    }
                    else if (seg_size == 1 && steam_httppeer->urlpath[seg_decoded] == '.')
                    {
                        steam_httppeer->urlpath.resize(seg_content);
                    }
                    else if (seg_size == 2 && steam_httppeer->urlpath[seg_decoded] == '.' &&
                             steam_httppeer->urlpath[seg_decoded + 1] == '.')
                    {
                        // '..' 折叠弹掉上一段；内联 emit 的段必须同步弹出，
                        // 否则残留段的 view 指向被复用字节，段名会错位
                        if (!steam_httppeer->pathinfos.empty())
                        {
                            steam_httppeer->pathinfos.pop_back();
                        }
                        steam_httppeer->urlpath.resize(seg_content);
                        std::size_t slash = steam_httppeer->urlpath.size();
                        while (slash > 0 && steam_httppeer->urlpath[slash - 1] != '/')
                        {
                            --slash;
                        }
                        if (slash > 1)
                        {
                            --slash;
                        }
                        steam_httppeer->urlpath.resize(slash);
                    }
                }
                seg_decoded = steam_httppeer->urlpath.size();
                // resize 后 segment 仍非空 → 合入 pathinfos
                if (path_valid && seg_decoded > seg_start)
                {
                    steam_httppeer->pathinfos.emplace_back(steam_httppeer->urlpath.data() + seg_start,
                                                           seg_decoded - seg_start);
                }
            }
            seg_content = steam_httppeer->urlpath.size();
            seg_decoded = steam_httppeer->urlpath.size();
            add_separator = true;
            seg_nonempty = false;
            continue;
        }

        if (add_separator && path_valid && steam_httppeer->urlpath.back() != '/')
        {
            steam_httppeer->urlpath.push_back('/');
            seg_decoded = steam_httppeer->urlpath.size();
        }
        add_separator = false;
        seg_nonempty = true;
        char decoded = static_cast<char>(c);
        if (c == '%' && path_pos + 2 < header_value.size())
        {
            const unsigned char first = static_cast<unsigned char>(header_value[path_pos + 1]);
            const unsigned char second = static_cast<unsigned char>(header_value[path_pos + 2]);
            const bool valid_hex =
                ((first >= '0' && first <= '9') || (first >= 'A' && first <= 'F') ||
                 (first >= 'a' && first <= 'f')) &&
                ((second >= '0' && second <= '9') || (second >= 'A' && second <= 'F') ||
                 (second >= 'a' && second <= 'f'));
            if (valid_hex)
            {
                decoded = static_cast<char>((decode_hex(first, 0x00) << 4) |
                                            decode_hex(second, 0x00));
                path_pos += 2;
                const unsigned char u = static_cast<unsigned char>(decoded);
                if (u == 0 || u == '/' || u == '\\' || u < 0x20 || u == 0x7f)
                {
                    path_valid = false;
                    continue;
                }
            }
        }
        else if (c == '\\')
        {
            path_valid = false;
            continue;
        }
        if (!path_valid)
            continue;
        steam_httppeer->urlpath.push_back(decoded);
    }
    if (seg_nonempty)
    {
        const std::size_t seg_start = seg_decoded;
        if (path_valid)
        {
            const std::size_t seg_size = steam_httppeer->urlpath.size() - seg_decoded;
            if (seg_size > 255)
            {
                path_valid = false;
            }
            else if (seg_size == 1 && steam_httppeer->urlpath[seg_decoded] == '.')
            {
                steam_httppeer->urlpath.resize(seg_content);
            }
            else if (seg_size == 2 && steam_httppeer->urlpath[seg_decoded] == '.' &&
                     steam_httppeer->urlpath[seg_decoded + 1] == '.')
            {
                if (!steam_httppeer->pathinfos.empty())
                {
                    steam_httppeer->pathinfos.pop_back();
                }
                steam_httppeer->urlpath.resize(seg_content);
                std::size_t slash = steam_httppeer->urlpath.size();
                while (slash > 0 && steam_httppeer->urlpath[slash - 1] != '/')
                {
                    --slash;
                }
                if (slash > 1)
                {
                    --slash;
                }
                steam_httppeer->urlpath.resize(slash);
            }
        }
        seg_decoded = steam_httppeer->urlpath.size();
        if (path_valid && seg_decoded > seg_start)
        {
            steam_httppeer->pathinfos.emplace_back(steam_httppeer->urlpath.data() + seg_start,
                                                   seg_decoded - seg_start);
        }
    }
    if (path_valid && !steam_httppeer->pathinfos.empty())
    {
        const auto &last = steam_httppeer->pathinfos.back();
        bool has_dot = false;
        for (char c : last)
        {
            if (c == '.')
            {
                has_dot = true;
                break;
            }
        }
        steam_httppeer->isfile = has_dot;
#ifdef ENABLE_FASTCGI
        if (last.size() > 4 && last[last.size() - 1] == 'p' && last[last.size() - 2] == 'h' &&
            last[last.size() - 3] == 'p' && last[last.size() - 4] == '.')
        {
            steam_httppeer->compress = 10;
        }
#endif
    }
    if (!path_valid)
    {
        steam_httppeer->url.clear();
        steam_httppeer->urlpath.clear();
        steam_httppeer->querystring = {};
        steam_httppeer->pathinfos.clear();
        error = 40095;
    }

    if (query_pos == header_value.size())
    {
        if (!path_valid)
        {
            steam_httppeer->url.clear();
            steam_httppeer->urlpath.clear();
            steam_httppeer->querystring = {};
            steam_httppeer->pathinfos.clear();
            error = 40095;
        }
        return;
    }

    std::string decoded_key;
    std::string decoded_value;
    std::size_t token_begin = query_pos + 1;
    std::size_t value_begin = std::string::npos;
    bool saw_separator       = false;
    unsigned int query_error = 0;

    for (std::size_t pos = query_pos + 1; pos < header_value.size(); ++pos)
    {
        const unsigned char c = static_cast<unsigned char>(header_value[pos]);
        if (c < 0x20 || c == 0x7f)
        {
            steam_httppeer->url.clear();
            steam_httppeer->urlpath.clear();
            steam_httppeer->querystring = {};
            steam_httppeer->pathinfos.clear();
            set_stream_error(40025, steam_httppeer->stream_id, 0x1);
            return;
        }

        if (!path_valid || query_error != 0)
        {
            continue;
        }

        if (c == '=' && value_begin == std::string::npos)
        {
            if (pos - token_begin > 73)
            {
                query_error = 40174;
                continue;
            }
            value_begin  = pos + 1;
            saw_separator = true;
            continue;
        }
        if (c == '&')
        {
            if (value_begin == std::string::npos && pos - token_begin > 73)
            {
                query_error = 40174;
                continue;
            }
            if (decoded_key.size() > 48)
            {
                query_error = 40173;
                continue;
            }
            procssparamter(decoded_key,
                           value_begin == std::string::npos ? std::string_view{}
                                                            : std::string_view(decoded_value),
                           steam_httppeer);
            saw_separator = true;
            decoded_key.clear();
            decoded_value.clear();
            value_begin = std::string::npos;
            while (pos + 1 < header_value.size() && header_value[pos + 1] == '&')
            {
                ++pos;
            }
            token_begin = pos + 1;
            continue;
        }

        char decoded = static_cast<char>(c);
        if (c == '%' && pos + 2 < header_value.size() && header_value[pos + 1] != '%')
        {
            const unsigned char first  = static_cast<unsigned char>(header_value[pos + 1]);
            const unsigned char second = static_cast<unsigned char>(header_value[pos + 2]);
            if (first < 0x20 || first == 0x7f || second < 0x20 || second == 0x7f)
            {
                steam_httppeer->url.clear();
                steam_httppeer->urlpath.clear();
                steam_httppeer->querystring = {};
                steam_httppeer->pathinfos.clear();
                set_stream_error(40025, steam_httppeer->stream_id, 0x1);
                return;
            }
            const bool in_value = value_begin != std::string::npos;
            const bool crosses_token = first == '&' || second == '&' ||
                                      (!in_value && (first == '=' || second == '='));
            if (!crosses_token)
            {
                decoded = static_cast<char>(decode_hex(first, 0x00) * 16 +
                                            decode_hex(second, 0x20));
                pos += 2;
            }
        }
        else if (c == '+')
        {
            decoded = ' ';
        }

        if (value_begin == std::string::npos)
        {
            decoded_key.push_back(decoded);
        }
        else
        {
            decoded_value.push_back(decoded);
        }
    }

    if (!path_valid)
    {
        return;
    }

    steam_httppeer->querystring = std::string_view(steam_httppeer->url).substr(query_pos + 1);
    if (query_error == 0)
    {
        if (value_begin == std::string::npos && header_value.size() - token_begin > 73)
        {
            query_error = 40174;
        }
        else if (value_begin != std::string::npos)
        {
            if (decoded_key.size() > 48)
            {
                query_error = 40175;
            }
            else
            {
                procssparamter(decoded_key, decoded_value, steam_httppeer);
            }
        }
        else if (saw_separator)
        {
            if (decoded_key.size() > 48)
            {
                query_error = 40176;
            }
            else
            {
                procssparamter(decoded_key, "", steam_httppeer);
            }
        }
        else if (token_begin < header_value.size())
        {
            if (decoded_key.size() > 48)
            {
                query_error = 40177;
            }
            else
            {
                procssparamter(decoded_key, "", steam_httppeer);
            }
        }
    }
    if (query_error != 0)
    {
        steam_httppeer->url.clear();
        steam_httppeer->urlpath.clear();
        steam_httppeer->querystring = {};
        steam_httppeer->pathinfos.clear();
        error = query_error;
    }
}
void http2parse::procssparamter(std::string_view buffer_key, std::string_view buffer_value, std::shared_ptr<httppeer> steam_httppeer)
{
    bool isgroup = true;
    if (buffer_key.empty())
    {
        // 空 key 存进 get 以后谁也取不到（?=b、?a=1& 都会走到这里），直接丢弃
        return;
    }
    if (buffer_key.length() > 72)
    {
        set_stream_error(40011, steam_httppeer->stream_id, 0x1);
        return;
    }

    for (size_t j = 0; j < buffer_key.length(); j++)
    {
        if (buffer_key[j] == '[')
        {
            isgroup = false;
        }
    }

    if (isgroup)
    {
        steam_httppeer->get[buffer_key] = buffer_value;
        return;
    }

    isgroup = true;
    std::string objname;
    for (size_t j = 0; j < buffer_key.length(); j++)
    {
        if (buffer_key[j] == '[')
        {
            std::string key1name;
            unsigned int n = j;
            n++;
            bool ishaskey  = false;
            bool ishaskey2 = false;
            for (; n < buffer_key.length(); n++)
            {
                if (buffer_key[n] == ']')
                {
                    ishaskey = true;
                    n++;
                    break;
                }
                else if (buffer_key[n] == '[')
                {

                    break;
                }
                if (buffer_key[n] != 0x22)
                {
                    key1name.push_back(buffer_key[n]);
                }
            }

            // [ 后没找到对应的 ] — 畸形 key: a[ / a[b[ / a[bc 等
            if (!ishaskey)
            {
                error = 40007;
                return;
            }

            std::string key2name;
            if (ishaskey)
            {

                unsigned int m = n;
                if (n < buffer_key.length())
                {
                    if (buffer_key[m] == '[')
                    {
                        m += 1;
                        for (; m < buffer_key.length(); m++)
                        {
                            if (buffer_key[m] == ']')
                            {
                                ishaskey2 = true;
                                m++;
                                break;
                            }
                            else if (buffer_key[m] == '[')
                            {

                                break;
                            }
                            if (buffer_key[m] != 0x22)
                            {
                                key2name.push_back(buffer_key[m]);
                            }
                        }

                        if (ishaskey2 && m == buffer_key.length())
                        {
                        }
                        else
                        {
                            ishaskey2 = false;
                        }
                    }
                }

                if (ishaskey2)
                {
                    // 双数组
                    if (key1name.empty())
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40095;
                                return;
                            }

                            steam_httppeer->get[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->get[objname].size());
                            key1name         = std::to_string(iii);
                            steam_httppeer->get[objname][key1name].set_object();

                            iii      = steam_httppeer->get[objname][key1name].size();
                            key2name = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp = buffer_value;

                            steam_httppeer->get[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {
                            if (objname.size() > 48)
                            {
                                error = 40096;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40097;
                                return;
                            }

                            steam_httppeer->get[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->get[objname].size());
                            key1name         = std::to_string(iii);
                            steam_httppeer->get[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp = buffer_value;

                            steam_httppeer->get[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    else
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40098;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40099;
                                return;
                            }

                            steam_httppeer->get[objname].set_object();
                            steam_httppeer->get[objname][key1name].set_object();
                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->get[objname][key1name].size());
                            key2name         = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp = buffer_value;

                            steam_httppeer->get[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {
                            if (objname.size() > 48)
                            {
                                error = 40100;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40101;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40102;
                                return;
                            }
                            steam_httppeer->get[objname].set_object();
                            steam_httppeer->get[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp = buffer_value;

                            steam_httppeer->get[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    j       = m;
                    isgroup = false;
                }
                else if (n == buffer_key.length())
                {
                    // 只有一个
                    if (key1name.empty())
                    {
                        if (objname.size() > 48)
                        {
                            error = 40103;
                            return;
                        }

                        steam_httppeer->get[objname].set_object();
                        unsigned int iii = static_cast<unsigned int>(steam_httppeer->get[objname].size());
                        key1name         = std::to_string(iii);

                        http::obj_val objtemp;
                        objtemp = buffer_value;

                        steam_httppeer->get[objname].push(key1name, std::move(objtemp));
                    }
                    else
                    {
                        if (objname.size() > 48)
                        {
                            error = 40104;
                            return;
                        }
                        if (key1name.size() > 48)
                        {
                            error = 40105;
                            return;
                        }

                        steam_httppeer->get[objname].set_object();

                        http::obj_val objtemp;
                        objtemp = buffer_value;
                        steam_httppeer->get[objname].push(key1name, std::move(objtemp));
                    }
                    j       = n;
                    isgroup = false;
                }
                else if (buffer_key[n] != '[')
                {
                    // 解析完一级 key 后既不是二级 [ 也不是行尾 — 畸形 key: a[]x] / a[b]c 等
                    error = 40007;
                    return;
                }
                // else buffer_key[n] == '[' — 进入第二级 key 解析 (保持原逻辑)
            }
            if (isgroup)
            {
                objname.push_back(buffer_key[j]);
            }
        }
        else
        {
            objname.push_back(buffer_key[j]);
        }
    }
    if (isgroup)
    {
        steam_httppeer->get[buffer_key] = buffer_value;
    }
}
void http2parse::range_process([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    DEBUG_LOG("range_process:%s:%s", header_name.c_str(), header_value.c_str());
    // 语法不合法时按 RFC 9110 §14.2 忽略该头：本端没有「单条请求头错误」通道，
    // 走 error 会把整条连接按协议错误断开（403 + GOAWAY），比忽略严重得多。
    parse_range_header(header_value, steam_httppeer->state);
}

bool http2parse::header_host_process(const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    bool ishasport = false;
    steam_httppeer->host.clear();
    // 空值既不是主机名也不是 IP（RFC 9110 §7.2）
    // An empty value is neither a host name nor an IP literal (RFC 9110 §7.2)
    if (header_value.empty())
    {
        set_conn_error(40171, 0x1);
        return false;
    }
    // 注意：这里必须是 unsigned int。用 unsigned char 做下标时，header_value 长度超过 255
    // 后会从 255 回绕到 0，循环永远不结束，host 字符串被无上限 push_back（远程死循环 + 内存耗尽）。
    unsigned int i = 0;
    for (; i < header_value.size(); i++)
    {
        if (header_value[i] == 0x3A)
        {
            ishasport = true;
            i++;
            break;
        }
        else if (header_value[i] >= '0' && header_value[i] <= '9')
        {
            steam_httppeer->host.push_back(header_value[i]);
        }
        else if (header_value[i] >= 'a' && header_value[i] <= 'z')
        {
            steam_httppeer->host.push_back(header_value[i]);
        }
        else if (header_value[i] >= 'A' && header_value[i] <= 'Z')
        {
            steam_httppeer->host.push_back(header_value[i] + 32);
        }
        else if (header_value[i] == '.' || header_value[i] == '-')
        {
            steam_httppeer->host.push_back(header_value[i]);
        }
        else if (header_value[i] == '[')
        {
            if (steam_httppeer->host.size() > 0)
            {
                set_conn_error(40160, 0x1);
                return false;
            }

            i++;
            bool ipv6closed = false;
            for (; i < header_value.size(); i++)
            {
                if (header_value[i] >= '0' && header_value[i] <= '9')
                {
                    steam_httppeer->host.push_back(header_value[i]);
                }
                else if (header_value[i] >= 'a' && header_value[i] <= 'f')
                {
                    steam_httppeer->host.push_back(header_value[i]);
                }
                else if (header_value[i] >= 'A' && header_value[i] <= 'F')
                {
                    steam_httppeer->host.push_back(header_value[i] + 32);
                }
                else if (header_value[i] == ':')
                {
                    steam_httppeer->host.push_back(header_value[i]);
                }
                else if (header_value[i] == ']')
                {
                    ipv6closed = true;
                    i++;
                    // ']' 之后只能是结尾或 ":端口"，不能再跟其他字符
                    // After ']' only end-of-value or ":port" is allowed
                    if (i < header_value.size())
                    {
                        if (header_value[i] == 0x3A)
                        {
                            ishasport = true;
                            i++;
                        }
                        else
                        {
                            set_conn_error(40161, 0x1);
                            return false;
                        }
                    }
                    break;
                }
                else
                {
                    set_conn_error(40161, 0x1);
                    return false;
                }
            }
            if (!ipv6closed)
            {
                set_conn_error(40161, 0x1);// IPv6 字面量缺少 ']'
                return false;
            }
            // 内层循环退出时 i 已经越过 ']' 和它的 ":": 要么指向结尾，要么指向首位端口数字。
            // 外层循环不能再自增一步，否则端口数字会被当成主机名字节拼进 host（"[::1]:8080"
            // 解成 "::1080"、端口丢成 0，请求落到默认站点），末尾那段端口判据也会看到空尾巴
            // 而把合法 authority 拒掉。
            break;
        }
        else
        {
            set_conn_error(40162, 0x1);
            return false;
        }
    }

    // 只有端口没有主机（":80"）、或 IPv6 括号内为空，都不是合法 authority
    // A port without a host (":80") or empty IPv6 brackets are not a valid authority
    if (steam_httppeer->host.empty())
    {
        set_conn_error(40171, 0x1);
        return false;
    }

    unsigned int port_temp = 0;
    if (ishasport)
    {
        // 端口只能是十进制数字，冒号后为空或混入其他字符都按非法 authority 处理
        // The port must be decimal digits; empty or trailing junk makes the authority invalid
        if (i >= header_value.size())
        {
            set_conn_error(40172, 0x1);
            return false;
        }
        for (; i < header_value.size(); i++)
        {
            if (header_value[i] >= '0' && header_value[i] <= '9')
            {
                port_temp = port_temp * 10 + (header_value[i] - '0');
                if (port_temp > 65535)
                {
                    set_conn_error(40172, 0x1);
                    return false;
                }
            }
            else
            {
                set_conn_error(40172, 0x1);
                return false;
            }
        }
    }
    // state.port = port;
    steam_httppeer->state.port = port_temp;
    return true;
}

bool http2parse::host_header_set(std::string &header_value, std::shared_ptr<httppeer> steam_httppeer, bool is_authority)
{
    if (header_value.size() > CONST_HTTP2_HOST_MAX_SIZE)
    {
        set_conn_error(40163, 0x1);
        return false;
    }
    if (!header_host_process(header_value, steam_httppeer))
    {
        return false;
    }

    if (is_authority)
    {
        // 同一请求只能有一个 :authority（RFC 9113 §8.3.1）
        // A request carries at most one :authority (RFC 9113 §8.3.1)
        if (steam_httppeer->h2_authority_seen)
        {
            set_conn_error(40173, 0x1);
            return false;
        }
        steam_httppeer->h2_authority_seen = true;
        // 只有 :authority、没有 Host 时恢复旧 header["host"] 别名；
        // 若 Host 先到，真实 Host 头已进 header map；若 Host 后到，它会覆盖这条别名。
        if (!steam_httppeer->h2_host_seen)
        {
            steam_httppeer->header.insert_or_assign("host", header_value);
        }
    }
    else
    {
        if (steam_httppeer->h2_host_seen)
        {
            set_conn_error(40173, 0x1);
            return false;
        }
        steam_httppeer->h2_host_seen = true;
    }
    steam_httppeer->find_host_index();
    return true;
}

// :method 的取值换成方法编号。三条编码路径（静态表索引 2、索引 3、字面量头名）共用这一张表。
// 表里没有的方法名（例如 PATCH）落 UNKNOW：请求不进业务，由派发处回 501。
static unsigned char h2_method_from_text(std::string_view method_text)
{
    if (str_casecmp(method_text, "GET"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::GET);
    }
    if (str_casecmp(method_text, "POST"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::POST);
    }
    if (str_casecmp(method_text, "HEAD"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::HEAD);
    }
    if (str_casecmp(method_text, "OPTIONS"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::OPTIONS);
    }
    if (str_casecmp(method_text, "QUERY"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::QUERY);
    }
    if (str_casecmp(method_text, "PUT"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::PUT);
    }
    if (str_casecmp(method_text, "DELETE"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::DELETE);
    }
    if (str_casecmp(method_text, "TRACE"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::TRACE);
    }
    if (str_casecmp(method_text, "CONNECT"))
    {
        return static_cast<unsigned char>(HEAD_METHOD::CONNECT);
    }
    return static_cast<unsigned char>(HEAD_METHOD::UNKNOW);
}

void http2parse::header_process(std::string header_name, std::string header_value, int table_num, std::shared_ptr<httppeer> steam_httppeer)
{
    // 本块已有一条错误在等分发（流级）：剩下的字段照常解码以推进动态表，但不再校验、
    // 不再往这条流上写任何东西，也不让后面的站点覆盖第一条错误码。
    // An error is already latched for this block: keep letting the callers decode (the
    // dynamic table must advance) but validate and store nothing further, and never let a
    // later field overwrite the first diagnostic code.
    if (error > 0)
    {
        return;
    }

    DEBUG_LOG("header:%s:%s|%d", header_name.c_str(), header_value.c_str(), table_num);

    // ⓪ 空头名 → PROTOCOL_ERROR。h1 侧空 field-name 直接 400（http_parse.cpp 的 40003），
    // h2 若不判，同一条畸形报文在两端就不是一个结果；空名还会以 "" 为键落进 header 表。
    if (header_name.empty())
    {
        set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
        return;
    }

    // ---- RFC 7540 §8.1.2 单元素头合规校验（每条头一解码完立刻能判，不跨状态）----
    // All static-table entries (table_num > 0) are HPACK-defined lowercase headers,
    // so these guards apply universally — a tainted encoder would have to use the
    // literal-insert paths (table_num == 0) to smuggle them in.
    //
    // ① 普通头名在共享 token 表基础上额外拒绝大写；伪头跳过 token 语法。
    if (header_name[0] == ':')
    {
        for (unsigned char c : header_name)
        {
            if ((c >= 'A' && c <= 'Z') || c < 0x20 || c == 0x7F)
            {
                set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
                return;
            }
        }
    }
    else
    {
        for (unsigned char c : header_name)
        {
            if ((c >= 'A' && c <= 'Z') || !http::field_name_chars[c])
            {
                set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
                return;
            }
        }
    }
    for (unsigned char c : header_value)
    {
        if (c < 0x20 || c == 0x7F)
        {
            set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
            return;
        }
    }
    // ①d 头名长度上限用 http_header.h 里那个共享常量：原先只有字面量路径（else 分支）
    // 判 48，静态表路径不判，而长度该是多少与这条头从哪条路径来无关。提到这里后
    // 两条路径一视同仁（静态表那 61 个名字最长不过 35 字节，碰不到这条）。
    if (header_name.size() > http::field_name_max_length)
    {
        DEBUG_LOG("H2 HEADER NAME TOO LONG: sid=%u name_len=%zu", steam_httppeer->stream_id, header_name.size());
        set_conn_error(40164, 0x1);// 头名过长
        return;
    }
    // ①e trailers 块里不得出现任何伪头字段（RFC 9113 §8.1）。放在 ② 之前：
    // ② 只认得「请求伪头」白名单，让 :method 混过去、却把 :status 报成 40025，
    // 同一个违例（trailer 带伪头）会因名字选没选进白名单而分成两档错误。
    if (h2_trailer_block && header_name[0] == ':')
    {
        set_stream_error(40222, steam_httppeer->stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
        return;
    }
    // ② 响应伪头（:status）出现在请求里、未知伪头 → PROTOCOL_ERROR（h2spec 8.1.2.1 #1/#2）
    // Pseudo-headers are request-only (:method/:scheme/:path/:authority / response-only :status).
    if (header_name[0] == ':')
    {
        bool known = false;
        switch (header_name.size())
        {
        case 5:
            known = header_name == ":path";
            break;
        case 7:
            known = header_name == ":method" || header_name == ":scheme";
            break;
        case 9:
            known = header_name == ":protocol";
            break;
        case 10:
            known = header_name == ":authority";
            break;
        }
        if (!known)
        {
            set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR — 未知伪头 / 响应伪头 :status
            return;
        }
    }
    // ③ 连接层头（RFC 7540 §8.1.2.2）— HTTP/1.1 专用，HTTP/2 必须拆帧走不同机制
    // Connection-specific headers are HTTP/1.1 only; HTTP/2 has distinct frames.
    bool forbidden_hop_by_hop = false;
    switch (header_name[0])
    {
    case 'c':
        forbidden_hop_by_hop = header_name == "connection";
        break;
    case 'k':
        forbidden_hop_by_hop = header_name == "keep-alive";
        break;
    case 'p':
        forbidden_hop_by_hop = header_name == "proxy-connection";
        break;
    case 't':
        // RFC 7540 §8.1.2.2 permits TE only when its value is "trailers".
        forbidden_hop_by_hop = header_name == "transfer-encoding" ||
                               (header_name == "te" && header_value != "trailers");
        break;
    case 'u':
        forbidden_hop_by_hop = header_name == "upgrade";
        break;
    }
    if (forbidden_hop_by_hop)
    {
        set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
        return;
    }

    // ---- trailers 字段：只校验，不落地 ----
    // 上面 ⓪~③ 的单字段合规校验（空名/小写/控制字符/token 名/名长/伪头白名单/连接层头）
    // 对 trailer 字段同样成立，所以照常跑完；到这里本端要的信息已经拿完了。
    // trailer 值不进任何请求对象（本框架不消费 trailer，业务看到的头表与改造前一致），
    // 动态表由调用方 headertype2/3/4 推进，与本处返回无关。
    if (h2_trailer_block)
    {
        return;
    }

    // cookie 不在这里入表：多个 cookie 头由 cookie_process() 以 "; " 合并进 header["cookie"]，
    // 与历史口径一致（直接 insert 会让后到的 cookie 头覆盖先到的）。
    if (header_name != "cookie")
    {
        steam_httppeer->header.insert_or_assign(header_name, header_value);
    }

    // ---- RFC 7540 §8.1.2 跨状态计数（单元素校验已过，这里只计状态）----
    // 伪头在普通头之后出现 → PROTOCOL_ERROR（h2spec 8.1.2.1 #4）
    // Pseudo-headers MUST precede any regular header field.
    if (!header_name.empty() && header_name[0] == ':')
    {
        if (steam_httppeer->h2_regular_seen)
        {
            set_stream_error(40025, steam_httppeer->stream_id, 0x1);// PROTOCOL_ERROR
            return;
        }
        if (header_name == ":method")
        {
            if (steam_httppeer->h2_method_seen)
                steam_httppeer->h2_method_dup = true;
            else
                steam_httppeer->h2_method_seen = true;
        }
        else if (header_name == ":scheme")
        {
            if (steam_httppeer->h2_scheme_seen)
                steam_httppeer->h2_scheme_dup = true;
            else
                steam_httppeer->h2_scheme_seen = true;
        }
        else if (header_name == ":path")
        {
            if (steam_httppeer->h2_path_seen)
                steam_httppeer->h2_path_dup = true;
            else
                steam_httppeer->h2_path_seen = true;
        }
    }
    else
    {
        steam_httppeer->h2_regular_seen = true;
    }

    if (table_num > 0)
    {

        switch (table_num)
        {
        case 1:
            if (!host_header_set(header_value, steam_httppeer, true))
            {
                return;
            }
            //block_steam_httppeer->host                 = header_value;
            break;
        case 2:
        case 3:
            steam_httppeer->method = h2_method_from_text(header_value);
            steam_httppeer->iscors = (steam_httppeer->method == static_cast<unsigned char>(HEAD_METHOD::OPTIONS));
            break;
        case 4:
        case 5:
            // 空 :path 属于 malformed request（RFC 9113 §8.1.2.3），按 §8.1.1 只作废本流。
            // 动态表不会因此错位：本函数 return 之后 hpack_block_process 仍把本块剩下的字节
            // 解完，动态表照旧跟对端编码器同步推进，只有存储与校验被 header_process 顶部守卫短路。
            // An empty :path is a malformed request (§8.1.2.3); §8.1.1 scopes it to this stream.
            // The dynamic table stays aligned because hpack_block_process keeps decoding the rest
            // of the block — only storing and validating are short-circuited.
            if (header_value.empty())
            {
                set_stream_error(40186, steam_httppeer->stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                return;
            }
            path_process(header_name, header_value, steam_httppeer);
            break;
        case 6:
        case 7:
            // :scheme 只记账，不推导 isssl：这条连接是不是 TLS 只有 socket 知道。
            // 用头值反推的话，明文连接上对端发索引 7 就能把 is_ssl() 写成 true，
            // TLS 连接上发索引 6 又把它写成 false，路由和 secure cookie 都跟着错。
            break;
        case 16:
            getacceptencoding(header_name, header_value, steam_httppeer);
            break;
        case 17:
            getacceptlanguage(header_name, header_value, steam_httppeer);
            break;
        case 19:
            getaccept(header_name, header_value, steam_httppeer);
            break;
        case 20:
            break;
        case 23:
            break;
        case 28:
        {
            unsigned long long temp_cl = 0;
            if (!str2uint64_strict(header_value, temp_cl) || temp_cl > CONST_HTTP_BODY_POST_SIZE)
            {
                error = 40187;
                return;
            }
            // 重复 content-length 必须一致：不一致按协议错误拒绝，不能用后值覆盖前值；
            // 值相同视为幂等，放行。
            // Duplicate content-length must agree; a mismatch is a protocol error, never
            // last-value-wins. An identical repeat is idempotent and accepted.
            if (steam_httppeer->ishas_content_length && steam_httppeer->content_length != temp_cl)
            {
                set_stream_error(40228, steam_httppeer->stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                return;
            }
            steam_httppeer->content_length       = temp_cl;
            steam_httppeer->ishas_content_length = true;
            break;
        }
        case 31:
            getcontenttype(header_name, header_value, steam_httppeer);
            break;
        case 32:
            cookie_process(header_name, header_value, steam_httppeer);
            break;
        case 38:
            // 静态表 38 = "host"
            if (!host_header_set(header_value, steam_httppeer, false))
            {
                return;
            }
            break;
        case 41:
            getifnonematch(header_name, header_value, steam_httppeer);
            break;
        case 48:
            break;
        case 49:
            break;
        case 50:
            range_process(header_name, header_value, steam_httppeer);
            break;
        case 51:
            break;
        case 58:
            break;
        case 61:
            break;
        }
    }
    else
    {
        switch (header_name.size())
        {
        case 4:
            // 普通头形式的 host 与静态表 38 走同一套校验，不能直接当普通头存原值
            // A literal "host" field follows the same checks as static-table entry 38
            if (header_name == "host")
            {
                if (!host_header_set(header_value, steam_httppeer, false))
                {
                    return;
                }
            }
            break;
        case 5:
            if (str_casecmp(header_name, ":path"))
            {
                // 空 :path：与静态表索引 4/5 同一规则（RFC 9113 §8.1.2.3，按 §8.1.1 流级）
                // Empty :path — same rule as static-table index 4/5, stream-scoped per §8.1.1.
                if (header_value.empty())
                {
                    set_stream_error(40186, steam_httppeer->stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                    return;
                }
                path_process(header_name, header_value, steam_httppeer);
            }
            else if (str_casecmp(header_name, "range"))
            {
                range_process(header_name, header_value, steam_httppeer);
            }
            break;
        case 6:
            switch (header_name[0])
            {
            case 'c':
            case 'C':
                if (str_casecmp(header_name, "Cookie"))
                {
                    cookie_process(header_name, header_value, steam_httppeer);
                }
                break;
            case 'a':
            case 'A':
                if (str_casecmp(header_name, "Accept"))
                {
                    getaccept(header_name, header_value, steam_httppeer);
                }
                break;
            case 'o':
            case 'O':
                if (str_casecmp(header_name, "origin"))
                {
                    // 同 h1：跨域请求才走到这里，Origin 值就在手边直接判定。
                    // :authority 按规范必在普通头之前；万一违序或整单没带，host 为空，
                    // cors_origin_process() 在 h2 下不挂起，直接按路由回落的站点当场判定
                    steam_httppeer->cors_origin_process(header_value);
                }
                break;
            }
            break;
        case 7:
            if (str_casecmp(header_name, ":method"))
            {
                steam_httppeer->method = h2_method_from_text(header_value);
                steam_httppeer->iscors = (steam_httppeer->method == static_cast<unsigned char>(HEAD_METHOD::OPTIONS));
            }
            break;
        case 10:
            // 字面量形式的 :authority 与静态表 1 走同一套校验：重复 authority 在写入
            // peer->host 之前拦下；与 host 的一致性在头块 finalize 后统一校验。
            if (str_casecmp(header_name, ":authority"))
            {
                if (!host_header_set(header_value, steam_httppeer, true))
                {
                    return;
                }
            }
            break;
        case 12:
            if (str_casecmp(header_name, "Content-Type"))
            {
                getcontenttype(header_name, header_value, steam_httppeer);
            }
            break;
        case 13:
            if (str_casecmp(header_name, "if-none-match"))
            {
                getifnonematch(header_name, header_value, steam_httppeer);
            }
            break;

        case 14:
            if (str_casecmp(header_name, "Content-Length"))
            {
                unsigned long long temp_cl = 0;
                if (!str2uint64_strict(header_value, temp_cl) || temp_cl > CONST_HTTP_BODY_POST_SIZE)
                {
                    error = 40187;
                    return;
                }
                // 重复 content-length 必须一致：不一致按协议错误拒绝，不能用后值覆盖前值；
                // 值相同视为幂等，放行。
                // Duplicate content-length must agree; a mismatch is a protocol error, never
                // last-value-wins. An identical repeat is idempotent and accepted.
                if (steam_httppeer->ishas_content_length && steam_httppeer->content_length != temp_cl)
                {
                    set_stream_error(40228, steam_httppeer->stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                    return;
                }
                steam_httppeer->content_length       = temp_cl;
                steam_httppeer->ishas_content_length = true;
            }
            break;
        case 15:
            if (header_name[7] == 'e' || header_name[7] == 'E')
            {
                if (str_casecmp(header_name, "accept-encoding"))
                {
                    getacceptencoding(header_name, header_value, steam_httppeer);
                    break;
                }
            }
            else if (header_name[7] == 'L' || header_name[7] == 'l')
            {
                if (str_casecmp(header_name, "Accept-Language"))
                {
                    getacceptlanguage(header_name, header_value, steam_httppeer);
                    break;
                }
            }

            if (str_casecmp(header_name, "Accept-Encoding"))
            {
                getacceptencoding(header_name, header_value, steam_httppeer);
            }
            if (str_casecmp(header_name, "Accept-Language"))
            {
                getacceptlanguage(header_name, header_value, steam_httppeer);
            }

            break;
        }
    }
}

void http2parse::getacceptlanguage([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int i                            = 0;
    for (; i < header_value.size(); i++)
    {
        if (header_value[i] == 0x2C)
        {
            break;
        }
        steam_httppeer->state.language[i] = header_value[i];
        if (i > 6)
        {
            break;
        }
    }
    for (; i < 8; i++)
    {
        steam_httppeer->state.language[i] = 0x00;
    }
}
void http2parse::getacceptencoding([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    parse_accept_encoding(header_value, steam_httppeer->state);
}
void http2parse::getifnonematch([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int i                          = 0;
    steam_httppeer->etag.clear();
    if (header_value.size() < 2)
    {
        return;
    }
    if (header_value[i] == 'W' || header_value[i] == 'w')
    {
        if (header_value[i + 1] == 0x2F)
        {
            i += 2;
        }
    }
    for (; i < header_value.size(); i++)
    {
        if (header_value[i] != 0x22)
        {
            steam_httppeer->etag.push_back(header_value[i]);
        }
    }
}

void http2parse::callposttype(const std::string &buffer_value, std::shared_ptr<httppeer> steam_httppeer, HTTP2_POST_DATA_T &pd)
{
    switch (buffer_value.size())
    {
    case 33:
        if (str_casecmp(buffer_value, "application/x-www-form-urlencoded"))
        {
            steam_httppeer->content_type = "application/x-www-form-urlencoded";
            pd.posttype                  = 1;
            steam_httppeer->posttype     = 1;
            return;
        }
        break;
    case 24:
        if (str_casecmp(buffer_value, "application/octet-stream"))
        {
            steam_httppeer->content_type = "application/octet-stream";
            pd.posttype                  = 5;
            steam_httppeer->posttype     = 5;
            return;
        }
        break;
    case 19:
        if (str_casecmp(buffer_value, "multipart/form-data"))
        {
            steam_httppeer->content_type = "multipart/form-data";
            // 同步设置两个 posttype：callposttype 早期只写 peer->posttype，
            // body 处理（L4589）却看 pd.posttype，漏了会导致空 boundary 绕过 40099 检查
            pd.posttype                  = 2;
            steam_httppeer->posttype     = 2;
            return;
        }
        break;
    case 20:
        if (str_casecmp(buffer_value, "application/xslt+xml"))
        {
            steam_httppeer->content_type = "application/xslt+xml";
            pd.posttype                  = 4;
            steam_httppeer->posttype     = 4;
            return;
        }
        break;
    case 16:
        if (str_casecmp(buffer_value, "application/json"))
        {
            steam_httppeer->content_type = "application/json";
            pd.posttype                  = 3;
            steam_httppeer->posttype     = 3;
            return;
        }
        break;
    case 15:
        if (str_casecmp(buffer_value, "application/xml"))
        {
            steam_httppeer->content_type = "application/xml";
            pd.posttype                  = 4;
            steam_httppeer->posttype     = 4;
            return;
        }
        break;
    case 8:
        if (str_casecmp(buffer_value, "text/xml"))
        {
            steam_httppeer->content_type = "text/xml";
            pd.posttype                  = 4;
            steam_httppeer->posttype     = 4;
            return;
        }
        break;
    case 6:
        if (str_casecmp(buffer_value, "binary"))
        {
            steam_httppeer->content_type = "binary";
            // 与 h1 一致：binary 归入 raw（posttype 5），不再产生 6
            pd.posttype                  = 5;
            steam_httppeer->posttype     = 5;
            return;
        }
        break;
    default:
        // 与 h1 的 default 对齐：未识别 media type 归入 raw（posttype 5）
        steam_httppeer->content_type = "raw";
        pd.posttype                  = 5;
        steam_httppeer->posttype     = 5;
        return;
    }
    // 长度命中某个 case 但字符串不等：同样归入 raw（posttype 5）
    steam_httppeer->content_type = "raw";
    pd.posttype                  = 5;
    steam_httppeer->posttype     = 5;
    return;
}

void http2parse::getcontenttype([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int i = 0, linesize = static_cast<unsigned int>(header_value.size());
    std::string buffer_value;
    unsigned char statetemp = 0;
    // media type 只允许识别一次：第一个分号之前，或整段没有分号时的末尾。
    // charset / boundary 之外的后续参数段必须跳过，否则会二次调用 callposttype，
    // 把已判定的 multipart/json 覆盖成 raw。
    bool media_type_done = false;
    // 建条目闸门：只有"本流确实要收 body"才值得持一份 peer 强引用收集条目。
    // :method 是伪头，RFC 9113 §8.1 要求伪头全部先于普通头，乱序的头块在
    // header_field_process 的 40025 检查就整条流作废——所以这里读到的 method 已可信。
    // 非 body 方法（GET/HEAD/DELETE 一类）带 content-type 只把 media type 落进
    // peer->content_type/posttype（与 h1 同口径），不再建条目：过去的无条件 insert
    // 让每个这样的流白白挂着一份强引用直到流回收，且 POST+HEADERS(END_STREAM) 的
    // 空 body 流也会因此留下条目，让后到的杂散 DATA 走"条目已存在"的收集路径，
    // 绕过 5720 的 STREAM_CLOSED 守卫（h2spec 6.1.2）。
    auto iter              = http_post_data.find(steam_httppeer->stream_id);
    bool have_entry        = (iter != http_post_data.end());
    HTTP2_POST_DATA_T scratch;
    if (!have_entry && is_body_method(steam_httppeer->method))
    {
        HTTP2_POST_DATA_T temp_p;
        temp_p.peer      = steam_httppeer;
        temp_p.stream_id = steam_httppeer->stream_id;
        http_post_data.insert_or_assign(steam_httppeer->stream_id, std::move(temp_p));
        iter       = http_post_data.find(steam_httppeer->stream_id);
        have_entry = (iter != http_post_data.end());
        if (!have_entry)
        {
            return;
        }
    }
    // 无条目路径借一份即用即弃的收集结构走同一状态机：callposttype 写的 peer 侧字段
    // （content_type/posttype）不受影响，charset/boundary 落在随函数析构的匿名结构上。
    HTTP2_POST_DATA_T &pd = have_entry ? iter->second : scratch;

    for (; i < linesize; i++)
    {
        if (header_value[i] == 0x3B)
        {

            if (statetemp == 0)
            {
                // RFC 9110 §8.3.1：media type 之后可以跟任意参数，框架只认 charset / boundary。
                // 未知参数段不能当新的 media type 再喂给 callposttype：它的 default 分支
                // 会把 content_type 写成 "raw"、pd.posttype 写成 5、peer->posttype 写成 5；
                // post_data_process 的 case 5/default 走 raw 落盘路径，正文不会被丢掉。
                if (!media_type_done)
                {
                    callposttype(buffer_value, steam_httppeer, pd);
                    media_type_done = true;
                }
            }
            else if (statetemp == 1)
            {
                pd.chartset = buffer_value;
                statetemp   = 0;
            }
            else if (statetemp == 2)
            {
                if (!http2_boundary_normalize(pd.boundary, buffer_value))
                {
                    error = 40099;
                    return;
                }
                statetemp = 0;
            }
            /////////////////////
            buffer_value.clear();
            continue;
        }
        if (header_value[i] == 0x3D)
        {
            if (str_casecmp(buffer_value, "charset"))
            {
                buffer_value.clear();
                statetemp = 1;
                continue;
            }
            else if (str_casecmp(buffer_value, "boundary"))
            {
                buffer_value.clear();
                statetemp = 2;
                continue;
            }
        }
        if (header_value[i] == 0x20)
        {
            continue;
        }
        buffer_value.push_back(header_value[i]);
    }
    // Content-Type 扫描结束；boundary 参数声明了但值为空也视为非法
    if (statetemp == 2)
    {
        if (!http2_boundary_normalize(pd.boundary, buffer_value))
        {
            error = 40099;
            return;
        }
    }
    else if (buffer_value.size() > 0)
    {
        if (statetemp == 1)
        {
            pd.chartset = buffer_value;
        }
        else if (!media_type_done)
        {
            // 整段没有分号（如 "application/json"）时才在这里识别 media type；
            // 已经识别过的尾部是未知参数段，直接忽略。
            callposttype(buffer_value, steam_httppeer, pd);
        }
    }
}
void http2parse::getaccept([[maybe_unused]] const std::string &header_name, const std::string &header_value, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int i = 0, linesize = static_cast<unsigned int>(header_value.size());
    std::string buffer_value;

    for (; i < linesize; i++)
    {
        if (header_value[i] == 0x2C || header_value[i] == 0x3B)
        {
            switch (buffer_value.length())
            {
            case 16:
                if (str_casecmp(buffer_value, "application/json"))
                {
                    steam_httppeer->state.accept_json = true;
                }
                break;
            case 15:
                if (str_casecmp(buffer_value, "application/xml"))
                {
                    steam_httppeer->state.accept_xml = true;
                }
                break;
            case 9:
                if (str_casecmp(buffer_value, "text/json"))
                {
                    steam_httppeer->state.accept_json = true;
                }
                break;
            case 8:
                if (str_casecmp(buffer_value, "text/xml"))
                {
                    steam_httppeer->state.accept_xml = true;
                }
                break;
            case 10:
                // 只看 [6..9] 会被 application/xxxavif 等 10 字节串误命中, 必须确认前缀是 image/
                if (str_casecmp(buffer_value, "image/avif"))
                {
                    steam_httppeer->state.avif = true;
                }
                else if (str_casecmp(buffer_value, "image/webp"))
                {
                    steam_httppeer->state.webp = true;
                }
                break;
            default:;
            }
            buffer_value.clear();
            continue;
        }
        if (header_value[i] == 0x20)
        {
            continue;
        }
        buffer_value.push_back(header_value[i]);
    }
    if (buffer_value.size() > 0)
    {
        switch (buffer_value.length())
        {
        case 10:
            // 只看 [6..9] 会被 application/xxxavif 等 10 字节串误命中, 必须确认前缀是 image/
            if (str_casecmp(buffer_value, "image/avif"))
            {
                steam_httppeer->state.avif = true;
            }
            else if (str_casecmp(buffer_value, "image/webp"))
            {
                steam_httppeer->state.webp = true;
            }
            break;
        case 16:
            if (str_casecmp(buffer_value, "application/json"))
            {
                steam_httppeer->state.accept_json = true;
            }
            break;
        case 15:
            if (str_casecmp(buffer_value, "application/xml"))
            {
                steam_httppeer->state.accept_xml = true;
            }
            break;
        case 9:
            if (str_casecmp(buffer_value, "text/json"))
            {
                steam_httppeer->state.accept_json = true;
            }
            break;
        case 8:
            if (str_casecmp(buffer_value, "text/xml"))
            {
                steam_httppeer->state.accept_xml = true;
            }
            break;
        default:;
        }
    }
}

// RFC 7541 §4.1：动态表总大小不得超过 dynamic_table_max_size，从尾部逐条逐出直至回到上限；
// 每次增量插入（headertype2）和显式 Size Update 后都要调。
// dynamic_table_size 是这张表的增量记账（每条 name+value+32），只有两处插入的 += 和这里的 -=
// 在动它。新增变更点（清空整表、原地改已存条目）必须同笔记这个数：记多了会提前逐出，对端还在
// 引用的索引落到 empty 上按 COMPRESSION_ERROR 断流；记少了会逐出不足，内存越过上限且无人报错。
void http2parse::evict_dynamic_table()
{
    while (!dynamic_lists.empty() && dynamic_table_size > dynamic_table_max_size)
    {
        const auto &back = dynamic_lists.back();
        dynamic_table_size -= (unsigned int)(back.first.size() + back.second.size()) + 32;
        dynamic_lists.pop_back();
    }
}

void http2parse::dynamic_table_size_update(unsigned char c,
                                           std::string_view header_data,
                                           unsigned int &begin,
                                           std::shared_ptr<httppeer> steam_httppeer)
{
    (void)steam_httppeer;
    // RFC 7541 §6.3 : Dynamic Table Size Update，首字节 001xxxxx，5 位前缀
    unsigned int new_size = c & 0x1F;
    begin += 1;
    if (!hpack_int_decode(header_data, begin, new_size, 5, new_size, error, h2_error_code, 40160))
    {
        return;
    }
    // 子解析器统一把 begin 停在「最后一个已消费字节」上，由 headers_parse 的 h_begin++ 再前进一步；
    // 这里不退这一次，紧随其后的头字段首字节就会被当成整数尾巴跳掉，整个头块从此错位。
    begin -= 1;
    // 新尺寸不得超过本端解码表广告的上限；setting_data.header_table_size 是对端给自己
    // 解码表设的值，拿它当上限等于让对端单方面抬高本端内存上限
    if (new_size > CONST_HTTP2_DYNAMIC_TABLE_MAX_SIZE)
    {
        hpack_fail(40209);
        return;
    }
    dynamic_table_max_size = new_size;

    // 按 RFC 7541 §4.1 逐出尾部条目，直至不超新上限
    evict_dynamic_table();
}

void http2parse::headertype1(unsigned char c,
                             std::string_view header_data,
                             unsigned int &begin,
                             std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int a = c & 0x7F;
    // std::string name_key;
    // std::string value;
    begin += 1;
    if (!hpack_int_decode(header_data, begin, a, 7, a, error, h2_error_code, 40198))
    {
        return;
    }
    begin -= 1;

    // RFC 7541 §6.1：索引头字段表示里索引 0 是非法值（"Index 0 is not used"），
    // 必须按 HPACK 解压缩失败处理成连接级 COMPRESSION_ERROR(0x9)，不能落到静态表 [0]
    // 的 ":empty" 哨兵、再靠 header_process 的未知伪头检查误判成 PROTOCOL_ERROR(0x1)。
    if (a == 0)
    {
        hpack_fail(40201);
        return;
    }

    if (a < 62)
    {
        // 静态表条目和字面量条目必须走同一个 header_process：RFC 7540 §8.1.2 的大写头名、伪头白名单、
        // 连接层头、伪头顺序与重复计数全在那里面。内联一份精简副本就会漏掉这些检测，
        // 还会让同一个请求的两条编码路径给出不同形状。
        header_process(http2_header_static_table[a].key, http2_header_static_table[a].value, a, steam_httppeer);
    }
    else
    {
        a -= 62;
        if (a >= dynamic_lists.size())
        {
            hpack_fail(40196);
            return;
        }
        unsigned int j = 0;
        for (const auto &hinfo : dynamic_lists)
        {
            if (j == a)
            {
                header_process(hinfo.first, hinfo.second, 0, steam_httppeer);
                // name有可能缓存起来了 header name maybe cache to dynamic table
                break;
            }
            j++;
        }
    }
}
void http2parse::headertype2(unsigned char c, std::string_view header_data, unsigned int &begin, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int a;
    unsigned int item_length;
    unsigned char field_state = 0;
    bool ishuffman_value      = false;
    std::string name_key;
    std::string value;

    a = c & 0x3f;
    if (a == 0)
    {
        begin += 1;
        if (begin >= header_data.size())
        {
            hpack_fail(40128);
            return;
        }
        item_length = header_data[begin] & 0x7F;

        ishuffman_value = false;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40129))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40178);
            return;
        }

        if (ishuffman_value)
        {
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, name_key, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            name_key.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;
        if (begin >= header_data.size())
        {
            hpack_fail(40131);
            return;
        }
        // huffman
        ishuffman_value = false;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40132))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40179);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;

        header_process(name_key, value, 0, steam_httppeer);
        dynamic_table_size += (unsigned int)(name_key.size() + value.size()) + 32;
        dynamic_lists.push_front({name_key, std::move(value)});

        begin -= 1;
        evict_dynamic_table();
    }
    else
    {
        a = header_data[begin] & 0x3F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, a, 6, a, error, h2_error_code, 40134))
        {
            return;
        }
        begin -= 1;
        if (a < 62)
        {
            name_key = http2_header_static_table[a].key;
            c        = static_cast<unsigned char>(a);
        }
        else
        {
            c = 0;
            a -= 62;
            if (a >= dynamic_lists.size())
            {
                hpack_fail(40197);
                return;
            }
            unsigned int j = 0;
            for (const auto &hinfo : dynamic_lists)
            {
                if (j == a)
                {
                    name_key = hinfo.first;
                    break;
                }
                j++;
            }
        }

        begin += 1;
        if (begin >= header_data.size())
        {
            hpack_fail(40135);
            return;
        }
        ishuffman_value = false;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }
        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40136))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40180);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;

        header_process(name_key, value, c, steam_httppeer);
        dynamic_table_size += (unsigned int)(name_key.size() + value.size()) + 32;
        dynamic_lists.push_front({name_key, std::move(value)});

        begin -= 1;
        evict_dynamic_table();
    }
}
void http2parse::headertype3(unsigned char c, std::string_view header_data, unsigned int &begin, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int a;
    unsigned int item_length;
    unsigned char field_state = 0;
    bool ishuffman_value      = false;
    std::string name_key;
    std::string value;

    a = c & 0x0F;
    if (a == 0)
    {
        begin += 1;
        if (begin >= header_data.size())
        {
            hpack_fail(40138);
            return;
        }
        item_length = header_data[begin] & 0x7F;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40139))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40183);
            return;
        }
        if (ishuffman_value)
        {
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, name_key, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            name_key.append((char *)&header_data[begin], item_length);
        }

        begin           = begin + item_length;
        ishuffman_value = false;
        if (begin >= header_data.size())
        {
            hpack_fail(40140);
            return;
        }
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40141))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40184);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }
        begin = begin + item_length;

        header_process(name_key, value, 0, steam_httppeer);
        begin -= 1;
    }
    else
    {
        a = header_data[begin] & 0x0F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, a, 4, a, error, h2_error_code, 40143))
        {
            return;
        }
        if (a < 62)
        {
            name_key = http2_header_static_table[a].key;
            c        = static_cast<unsigned char>(a);
        }
        else
        {
            c = 0;
            a -= 62;
            if (a >= dynamic_lists.size())
            {
                hpack_fail(40197);
                return;
            }
            unsigned int j = 0;
            for (const auto &hinfo : dynamic_lists)
            {
                if (j == a)
                {
                    name_key = hinfo.first;
                    break;
                }
                j++;
            }
        }

        if (begin >= header_data.size())
        {
            hpack_fail(40144);
            return;
        }
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }
        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40145))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40185);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;
        header_process(name_key, value, c, steam_httppeer);
        begin -= 1;
    }
}
void http2parse::headertype4(unsigned char c, std::string_view header_data, unsigned int &begin, std::shared_ptr<httppeer> steam_httppeer)
{
    unsigned int a;
    unsigned int item_length;
    unsigned char field_state = 0;
    bool ishuffman_value      = false;
    std::string name_key;
    std::string value;
    a = c & 0x0F;
    if (a == 0)
    {

        begin += 1;
        if (begin >= header_data.size())
        {
            hpack_fail(40147);
            return;
        }

        item_length = header_data[begin] & 0x7F;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40148))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40190);
            return;
        }

        if (ishuffman_value)
        {
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, name_key, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            name_key.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;
        if (begin >= header_data.size())
        {
            hpack_fail(40149);
            return;
        }
        ishuffman_value = false;
        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40150))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40191);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;
        header_process(name_key, value, 0, steam_httppeer);
        begin -= 1;
    }
    else
    {
        a = header_data[begin] & 0x0F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, a, 4, a, error, h2_error_code, 40152))
        {
            return;
        }
        begin -= 1;
        if (a < 62)
        {
            name_key = http2_header_static_table[a].key;
            c        = static_cast<unsigned char>(a);
        }
        else
        {
            c = 0;
            a -= 62;
            if (a >= dynamic_lists.size())
            {
                hpack_fail(40197);
                return;
            }
            unsigned int j = 0;
            for (const auto &hinfo : dynamic_lists)
            {
                if (j == a)
                {
                    name_key = hinfo.first;
                    break;
                }
                j++;
            }
        }

        begin += 1;
        ishuffman_value = false;
        if (begin >= header_data.size())
        {
            hpack_fail(40153);
            return;
        }

        if (header_data[begin] & 0x80)
        {
            ishuffman_value = true;
        }

        item_length = header_data[begin] & 0x7F;
        begin += 1;
        if (!hpack_int_decode(header_data, begin, item_length, 7, item_length, error, h2_error_code, 40154))
        {
            return;
        }
        if (item_length > header_data.size() - begin)
        {
            hpack_fail(40156);
            return;
        }

        if (ishuffman_value)
        {
            field_state = 0;
            // 解码失败按压缩错误处理；尾部 0xFF 填充合法。
            // A decode failure is a compression error; trailing 0xFF padding is valid.
            if (http_huffman_decode(&field_state, (unsigned char *)&header_data[begin], item_length, value, 1) != HUFFMAN_OK)
            {
                hpack_fail(40224);
                return;
            }
        }
        else
        {
            value.append((char *)&header_data[begin], item_length);
        }

        begin = begin + item_length;

        header_process(name_key, value, c, steam_httppeer);
        begin -= 1;
    }
}

void http2parse::readsetting(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    // unsigned int j = readoffset;
    if (temp_pack_data.flags & 0x01)
    {
        // RFC 9113 §6.5：带 ACK 的 SETTINGS 帧载荷必须为空，非 0 是 FRAME_SIZE_ERROR
        if (!temp_pack_data.payload.empty())
        {
            set_conn_error(40053, 0x6);
            return;
        }
        DEBUG_LOG("readsetting fackback");
        return;
    }

    unsigned short ident_type;
    unsigned int ident_value;

    for (size_t n = 0; n < temp_pack_data.payload.size(); n += 6)
    {
        if ((n + 5) >= temp_pack_data.payload.size())
        {
            break;
        }
        ident_type = temp_pack_data.payload[n];
        ident_type = ident_type << 8 | (unsigned char)temp_pack_data.payload[n + 1];

        ident_value = temp_pack_data.payload[n + 2];
        ident_value = ident_value << 8 | (unsigned char)temp_pack_data.payload[n + 3];
        ident_value = ident_value << 8 | (unsigned char)temp_pack_data.payload[n + 4];
        ident_value = ident_value << 8 | (unsigned char)temp_pack_data.payload[n + 5];

        switch (ident_type)
        {
        case HTTP2_SETTINGS_HEADER_TABLE_SIZE:
            // 记账，不参与本端解码：本端 HPACK 动态表上限是固定常量
            // CONST_HTTP2_DYNAMIC_TABLE_MAX_SIZE，对端想在头块里发 Dynamic Table Size
            // Update 抬高也会被拒（见 dynamic_table_size_update）。
            // RFC 9113 §6.5.2 给这项留了任意 32 位取值，没有 MUST-error 区间，
            // 所以哪怕广告 4GB 也是合法 SETTINGS，不报错也不放宽本端上限。
            setting_data.header_table_size = ident_value;
            // 这是对端解码表的上限，约束本端 HPACK 编码器（响应头方向）：
            // 缩小则逐出并置 Size Update 信号，下一个动态表头块开头补发（RFC 7541 §4.2）。
            // 解析与编码同在连接 strand 上，无竞态。
            // RFC 7541 §4.2 允许编码器选用比广告值更小的上限：取 min(广告值, 本地 cap)，
            // 对端广告 4GB 也不能把每连接编码表撑大；实际选用值变化时照常发 Size Update。
            peer_session->hpack_enc.set_max_size(
                ident_value < CONST_HTTP2_ENCODER_TABLE_CAP ? ident_value : CONST_HTTP2_ENCODER_TABLE_CAP);
            break;

        case HTTP2_SETTINGS_ENABLE_PUSH:
            if (ident_value > 1)
            {
                // RFC 9113 §6.5.2: 只允许 0/1，其他值 MUST 视为 PROTOCOL_ERROR
                error = 40037;
                return;
            }
            // 本端不发起 PUSH_PROMISE，所以这个开关只记录不生效；
            // 将来接 push 时要先读它，否则会对禁止 push 的对端发出违例帧。
            setting_data.enable_push = ident_value;
            break;

        case HTTP2_SETTINGS_MAX_CONCURRENT_STREAM:
            // 这是对端「愿意同时接多少条流」，约束的是本端主动开流；本端作为服务端
            // 不发起流，所以只记录不生效。入站并发流另有本端自己的闸门
            // CONST_HTTP2_MAX_STREAMS（readheaders() 开头那条 http_data.size() 判定），
            // 与本值无关。RFC 9113 §6.5.2 明文：0 值 SHOULD NOT be treated as special，
            // 这项也没有任何 MUST-error 取值，把 0 判成协议错误属于互操作回退。
            setting_data.max_concurrent_streams = ident_value;
            break;

        case HTTP2_SETTINGS_INITIAL_WINDOW_SIZE:
        {
            if (ident_value > CONST_HTTP2_MAX_WINDOW)
            {
                // RFC 9113 §6.5.2: 超过 2^31-1 必须按 FLOW_CONTROL_ERROR 处理。
                // 不校验的话客户端报 0xFFFFFFFF 就能把发送窗口直接顶到 4G。
                set_conn_error(40018, 0x3);// FLOW_CONTROL_ERROR
                return;
            }
            setting_data.initial_window_size = ident_value;
            if (!peer_session->http2_apply_initial_window_size(ident_value, *this))
            {
                set_conn_error(40036, 0x3);
                return;
            }
            break;
        }

        case HTTP2_SETTINGS_MAX_FRAME_SIZE:
            if (ident_value < 16384 || ident_value > 16777215)
            {
                // RFC 9113 §6.5.2: 合法范围 [2^14, 2^24-1]
                error = 40216;
                return;
            }
            setting_data.max_frame_size = ident_value;
            // 发送分片要按对端上限封顶，所以这个值必须镜像到连接上（发送侧读得到）。
            peer_session->remote_max_frame_size.store(ident_value);
            break;

        case HTTP2_SETTINGS_MAX_HEADER_LIST_SIZE:
            // RFC 9113 §6.5.2 写明这是 advisory：只告知，取值任意，没有 MUST-error。
            // 它描述的是对端的接收限额，约束本端主动发的请求；本端不发起流，所以没有
            // 作用面。入站头块用的是本端自己那两道 CONST_HTTP_HEADER_BODY_SIZE 上限
            // （单帧长度 + 累积头块长度），不受这个广告值放宽或收紧。
            setting_data.max_heaer_list_size = ident_value;
            break;

        default:
            // RFC 9113 §6.5.2: 未知标识 MUST 忽略，不能当成协议错误
            break;
        }
    }

    peer_session->send_recv_setting();
}
void http2parse::readpriority(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    const unsigned int dependency = (static_cast<unsigned int>(temp_pack_data.payload[0]) << 24) |
                                    (static_cast<unsigned int>(temp_pack_data.payload[1]) << 16) |
                                    (static_cast<unsigned int>(temp_pack_data.payload[2]) << 8) |
                                    static_cast<unsigned int>(temp_pack_data.payload[3]);
    if ((dependency & 0x7FFFFFFFu) == temp_pack_data.stream_id)
    {
        set_stream_error(40237, temp_pack_data.stream_id, 0x1);
    }
}

void http2parse::readgoaway(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    DEBUG_LOG("readgoaway %zu", temp_pack_data.payload.size());

    if (temp_pack_data.stream_id != 0)
    {
        error = 40044;
        return;
    }
    // GOAWAY 载荷至少 8 字节（last_stream_id + error_code）；不足按帧长错误断连。
    // A GOAWAY payload must be at least 8 bytes; shorter is a frame size error.
    if (temp_pack_data.payload.size() < 8)
    {
        set_conn_error(40225, 0x6);// 0x6 = FRAME_SIZE_ERROR
        return;
    }
    if (temp_pack_data.flags != 0)
    {
        error = 40203;
        return;
    }

    peer_session->isgoway = true;
}

static bool h2_send_window_can_grow(std::int64_t total_window,
                                    std::uint64_t sent_bytes,
                                    unsigned int increment)
{
    if (total_window < 0) return true;
    if (total_window > std::numeric_limits<std::int64_t>::max() -
                           static_cast<std::int64_t>(increment))
        return false;
    const auto granted = static_cast<std::uint64_t>(total_window);
    const auto max_increment = static_cast<unsigned int>(CONST_HTTP2_MAX_WINDOW);
    if (granted >= sent_bytes)
        return granted - sent_bytes <= max_increment - increment;
    return true;
}

void http2parse::readwinupdate(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    DEBUG_LOG("readwinupdate %zu", temp_pack_data.payload.size());

    // RFC 9113 §6.9：WINDOW_UPDATE 的载荷恰好 4 字节，其他长度是 FRAME_SIZE_ERROR。
    // 只判 < 4 时，多出来的字节会被静默忽略（分帧按帧头声明的 length 精确消费，
    // 不会造成后续帧错位，但该报错的不报）。
    if (temp_pack_data.payload.size() != 4)
    {
        error = 40012;
        return;
    }

    unsigned char temp_n  = 0;
    temp_n                = temp_pack_data.payload[0] & 0x7F;
    uint32_t ident_stream = temp_n;
    ident_stream          = ident_stream << 8;

    temp_n       = temp_pack_data.payload[1];
    ident_stream = ident_stream + temp_n;
    ident_stream = ident_stream << 8;

    temp_n       = temp_pack_data.payload[2];
    ident_stream = ident_stream + temp_n;
    ident_stream = ident_stream << 8;

    temp_n       = temp_pack_data.payload[3];
    ident_stream = ident_stream + temp_n;

    // 增量为 0 不在此处判：RFC 9113 §6.9.1 把它分成两级——连接窗口是连接级错误、
    // 流窗口是流级错误，必须等按 stream_id 分流之后各自报错。
    // ident_stream 实际上是 window_size_increment（4 字节载荷），帧头里的
    // 流 id 在 temp_pack_data.stream_id。按 stream_id 路由到连接级或流级发送窗口，
    // 两套记账各自独立做上溢校验。
    DEBUG_LOG("window_update stream_id=%u inc=%u", temp_pack_data.stream_id, ident_stream);

    if (temp_pack_data.stream_id == 0)
    {
        // 连接级发送窗口：只受 stream id = 0 的 WINDOW_UPDATE 影响。
        if (ident_stream == 0)
        {
            // RFC 9113 §6.9.1：连接窗口的 0 增量是连接级 PROTOCOL_ERROR。
            set_conn_error(40218, 0x1);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(peer_session->h2_send_window_mutex);
            if (!h2_send_window_can_grow(peer_session->http2_send_window.load(std::memory_order_relaxed),
                                         peer_session->http2_send_totoal_bytes.load(std::memory_order_relaxed),
                                         ident_stream))
            {
                set_conn_error(40036, 0x3);
                return;
            }
            peer_session->http2_send_window.fetch_add(static_cast<std::int64_t>(ident_stream),
                                                       std::memory_order_relaxed);
        }
        // 连接级发送窗口抬升：只唤醒 ring loop，由它逐流重查两级窗口。
        peer_session->wake_ring_consumer();
    }
    else
    {
        // 流级发送窗口：只受对应流的 WINDOW_UPDATE 影响。
        const unsigned int wu_sid = temp_pack_data.stream_id;

        // 三道门，任一不过就丢弃这一帧：
        //  ① 偶数流 id 留给服务端发起的流，本实现不开 push，收到即非法；
        //  ② 大于本连接已见过的最大客户端流 id，说明这条流还没 OPEN；
        //  ③ 本端根本没见过这条流，或它已经结束/被撤销：普通增量静默丢弃，
        //     0 增量与必然溢出的增量仍按流级错误报 RST（见下面分支）。
        // 只丢弃、不创建状态：陌生流不能写入 peer 或发送窗口账本。
        // http_data（readheaders 收 HEADERS 时 emplace，分发时 extract 走）与
        // http_data_weak（分发末尾登记，响应结束后随 shared_ptr 释放而失效）并集，
        // 恰好覆盖「HEADERS 已收下」到「响应发完」整段。单用后者会在
        // 「同一批字节里 HEADERS 之后紧跟 WINDOW_UPDATE」处漏掉——那时 weak 还没写。
        // 也不能只靠 ②：对端发一个 HEADERS 把 max_client_stream_id 抬到 99 万，
        // 就能凭 ② 放行 50 万个陌生流 id。
        // 也不能对上面没通过检查、被丢弃的流回 RST_STREAM：本端没有流状态机，分不清 idle 与 closed，
        // 对 closed 流发 RST 是我们自己新造出来的协议违规（RFC 9113 §5.1 只允许
        // 对 half-closed 之外的流发 RST，且对 closed 流的一切帧都该忽略）。
        if (!http2_wu_stream_id_ok(wu_sid, max_client_stream_id))
        {
            // RFC 9113 §5.1：idle 流（从未 OPEN 过，即 id 大于本连接见过的最大客户端流 id，
            // 或偶数/id=0 这类本端不应收到的流 id）上的 WINDOW_UPDATE 是连接级错误 PROTOCOL_ERROR。
            // 已 OPEN 但已关闭的流（sid <= max_client_stream_id 且本端不再认得）走下面 ③：
            // 普通增量按 RFC 允许的"对关闭流忽略"，非法增量按流级错误报 RST。
            set_conn_error(40213, 0x1);
            return;
        }
        auto peer = find_stream(wu_sid);
        if (!peer || peer->h2s().stream_is_dead)
        {
            // 已结束/已被撤销的流：普通增量的 WU 按 RFC 9113 §5.1 允许忽略（静默丢弃），
            // 不发 RST 也避免对 closed 流自造违规。但增量本身非法的帧必须照报流级错误
            //（h2spec 6.9/2、6.9.1/3）：0 增量 → PROTOCOL_ERROR；单次增量超过
            //「本端承诺的初始窗口（0xFFFFFF）起算」的最大合法值 → FLOW_CONTROL_ERROR。
            if (ident_stream == 0)
            {
                set_stream_error(40218, wu_sid, 0x1);// 0x1 = PROTOCOL_ERROR
                return;
            }
            if (ident_stream > CONST_HTTP2_MAX_WINDOW - CONST_HTTP2_LOCAL_INITIAL_WINDOW)
            {
                set_stream_error(40221, wu_sid, CONST_HTTP2_STREAM_ERROR_FLOW_CONTROL);
                return;
            }
            winupdate_dropped++;
            return;
        }
        if (ident_stream == 0)
        {
            // RFC 9113 §6.9.1：流窗口的 0 增量只重置这条流，不带走连接上其它在途的流。
            // 放在存活判定之后：idle 流仍按 §5.1 走连接级 40213，已关闭的流按上面分支报流级错误。
            set_stream_error(40218, wu_sid, 0x1);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(peer_session->h2_send_window_mutex);
            if (!h2_send_window_can_grow(peer->h2s().send_window.load(std::memory_order_relaxed),
                                         peer->h2s().send_totoal_bytes.load(std::memory_order_relaxed),
                                         ident_stream))
            {
                set_stream_error(40221, wu_sid, CONST_HTTP2_STREAM_ERROR_FLOW_CONTROL);
                return;
            }
            peer->h2s().send_window.fetch_add(static_cast<std::int64_t>(ident_stream), std::memory_order_relaxed);
        }
        // 流级窗口抬升：只唤醒 ring loop，由它重查该流额度。
        peer_session->wake_ring_consumer();
    }
    // 注意：本函数只影响「发送」窗口。本端接收侧另有 conn_recv_window_num /
    // 对端 WINDOW_UPDATE 只影响发送窗口，不修改本端接收记账。
}
//
void http2parse::readping(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    // 带 ACK 的 PING 是对端对我们 PING 的响应，不需要再回包（RFC 9113 §6.7）
    // An ACK PING answers a PING we sent and does not require a response (RFC 9113 §6.7)
    if ((temp_pack_data.flags & 0x01) > 0)
    {
        return;
    }

    unsigned char _recvack[] =
        {0x00, 0x00, 0x08, 0x06, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    unsigned int i = 0;
    for (; i < temp_pack_data.payload.size(); i++)
    {
        if (i < 8)
        {
            _recvack[i + 9] = temp_pack_data.payload[i];
        }
    }
    if (peer_session->push_control_frame(_recvack, 17))
    {
        peer_session->wake_ring_consumer();
    }
    DEBUG_LOG("need ack ping");
}
void http2parse::readrst_stream(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    DEBUG_LOG("readrst_stream %u ", temp_pack_data.stream_id);
    // RFC 9113 §5.1：idle 流（id 为 0、偶数、或大于本连接见过的最大客户端流 id）上的
    // RST_STREAM 是连接级错误 PROTOCOL_ERROR。已 OPEN 但之后关闭的流收到 RST_STREAM 是允许的，
    // 走下面的正常清理（无操作）即可，不要误判成连接错误。
    if (temp_pack_data.stream_id == 0 || (temp_pack_data.stream_id & 0x1) == 0 ||
        temp_pack_data.stream_id > max_client_stream_id)
    {
        set_conn_error(40214, 0x1);
        return;
    }
    // connection means the peer is opening then immediately cancelling streams
    // to exhaust CPU. Once the count exceeds 250, flag an error so the caller
    // sends GOAWAY and closes the connection.
    if (rst_stream_count < 255)
    {
        rst_stream_count++;
    }
    if (rst_stream_count > 250)
    {
        // Rapid Reset 防护触发：连接级错误，GOAWAY 断连。显式 set_conn_error 保证
        // error_is_conn=true 且 GOAWAY 带出 PROTOCOL_ERROR(0x1)，不依赖默认值。
        set_conn_error(40220, 0x1);
    }
    // 撤销一条流 = 这条流的全部状态都不再需要，回收口径只有一处（cleanup_stream）。
    // 自己写一遍子集会漏掉 http_data / http_post_data / stream_list：业务控制器照样被
    // spawn（对端已经取消的请求仍然落库），而收 body 中途被撤销的流会一直占着临时文件和 FILE 句柄。
    cleanup_stream(temp_pack_data.stream_id);
}

// RST_STREAM / 流级错误后回收该流的全部状态：
void http2parse::consume_conn_window(unsigned int bytes)
{
    if (!conn_recv_window_raised)
    {
        // 首次消费 DATA 时才抬升连接窗口，避免 SETTINGS 阶段主动发出与请求无关的 WINDOW_UPDATE。
        conn_recv_window_raised = true;
        peer_session->grant_conn_window(CONST_HTTP2_WINDOW_UPDATE_STEP);
        conn_recv_window_num = CONST_HTTP2_LOCAL_INITIAL_WINDOW;
    }
    if (bytes >= conn_recv_window_num)
    {
        // 超窗口的帧不能把无符号计数绕回大数：按全收记账，补量正好把窗口恢复到水位。
        conn_recv_window_num = 0;
    }
    else
    {
        conn_recv_window_num -= bytes;
    }
    if (conn_recv_window_num < CONST_HTTP2_WINDOW_UPDATE_THRESHOLD)
    {
        // 增量正好等于本端已消费掉的量
        peer_session->grant_conn_window(CONST_HTTP2_LOCAL_INITIAL_WINDOW - conn_recv_window_num);
        conn_recv_window_num     = CONST_HTTP2_LOCAL_INITIAL_WINDOW;
    }
}

// 清掉 http_data / http_post_data / 接收窗口 / 发送窗口 / 弱引用 / 未解完的头部块，
// 并从待派发队列移除，避免状态随请求数无限增长，也防止流还在 stream_list
// 里被 spawn 成孤儿。readrst_stream 也走这里，两处回收口径是同一份代码。
bool http2parse::cleanup_stream(unsigned int sid, bool send_rst, unsigned int rst_code)
{
    std::shared_ptr<httppeer> temp_peer;
    auto data_it = http_data.find(sid);
    if (data_it != http_data.end())
        temp_peer = data_it->second;
    http_data.erase(sid);
    http_post_data.erase(sid);
    // 头部块解到一半就被撤销的流：这一块永远不会再完成，留着条目就是留着预算。
    // 正常解完的路径已经在 readheaders 末尾 erase 过，这里是空操作。
    http2_header_recvs.erase(sid);

    if (!stream_list.empty())
    {
        std::queue<unsigned int> tmp;
        while (!stream_list.empty())
        {
            unsigned int s = stream_list.front();
            stream_list.pop();
            if (s != sid)
            {
                tmp.push(s);
            }
        }
        stream_list.swap(tmp);
    }

    if (!temp_peer)
    {
        auto wit = http_data_weak.find(sid);
        if (wit != http_data_weak.end())
        {
            // 这条流被 RST 或已关闭：先 lock 取值、再 erase、最后写 isclose。
            // erase 会使 wit 失效，失效后再解引用就是 UB，所以 lock 必须排在 erase 前。
            // 时序目标不变：弱表条目存在说明该 peer 还没走过 release_peer_to_pool
            //（它第一步就 erase），lock 复活的不可能是池化复用对象；sid 又严格递增永不复用，
            // 写入目标一定是本流自己的 peer。
            temp_peer = wit->second.lock();
            http_data_weak.erase(wit);
        }
    }
    const bool send_active = temp_peer &&
        (temp_peer->h2s().send_queued || temp_peer->h2s().in_batch ||
         temp_peer->h2s().refill_pending || temp_peer->h2s().refill_running ||
         (temp_peer->h2s().rst_pending && !temp_peer->h2s().rst_sent));
    if (temp_peer)
    {
        // 客户端 RST 只关闭本端发送；服务端 RST 由 http2_mark_peer_rst() 原子认领 isclose。
        if (!send_rst)
        {
            temp_peer->isclose = true;
            temp_peer->is_rst_stream.store(false, std::memory_order_release);
        }
    }
    bool rst_queued = true;
    if (send_rst)
    {
        if (temp_peer)
        {
            peer_session->http2_mark_peer_rst(temp_peer, rst_code);
            rst_queued = send_active || temp_peer->h2s().rst_sent || temp_peer->h2s().rst_pending;
            if (!rst_queued && temp_peer->h2s().completion_done &&
                !temp_peer->h2s().rst_sent && !temp_peer->h2s().rst_pending)
            {
                rst_queued = peer_session->push_rst_stream(sid, rst_code);
            }
        }
        else
        {
            // 没有 peer 的流级错误仍须回 RST；直接入控制帧链表，发送协程只负责写出。
            rst_queued = peer_session->push_rst_stream(sid, rst_code);
        }
    }
    // 标记控制帧链表中该流的残留 DATA/HEADERS；发送协程消费 RST 或链表排空后释放索引。
    if (temp_peer) peer_session->http2_mark_stream_dead(temp_peer);
    if (temp_peer && temp_peer->h2s().control_cleanup_pending)
    {
        http_data_weak.erase(sid);
        http_data[sid] = temp_peer;
    }
    else if (temp_peer && (send_active || temp_peer->h2s().rst_pending))
        http_data_weak.insert_or_assign(sid, temp_peer);
    else
        http_data_weak.erase(sid);
    return rst_queued;
}

void http2parse::clear_error()
{
    error           = 0;
    error_is_conn   = true;
    error_stream_id = 0;
    h2_error_code   = 0x1;
}

void http2parse::readrawfileformdata(HTTP2_POST_DATA_T &temp_post_data, unsigned char islast_pack)
{
    if (!temp_post_data.fp)
    {
        server_loaclvar &localvar = get_server_global_var();

        temp_post_data.filename   = "rawcontent";
        temp_post_data.field_name = "rawcontent";

        // 落盘名统一由 make_http_temp_raw_name() 生成：文件名带 pzraw_ 前缀，
        // 该前缀是 httpwatch 周期清理时识别「框架自己的临时文件」的唯一依据，
        // 不要在此自行拼接文件名，否则文件会长期留在 temp_path 里。
        temp_post_data.temp_filename = localvar.temp_path;
        temp_post_data.temp_filename.append(http::make_http_temp_raw_name());

        std::unique_ptr<std::FILE, int (*)(FILE *)> fpa(std::fopen(temp_post_data.temp_filename.c_str(), "wb"), std::fclose);
        if (fpa)
        {
            temp_post_data.fp = std::move(fpa);
        }
        else
        {
            error = 40167;
            return;
        }
        temp_post_data.peer->files["rawcontent"].set_object();
        temp_post_data.peer->files["rawcontent"]["filename"] = temp_post_data.filename;
        temp_post_data.peer->files["rawcontent"]["name"]     = temp_post_data.field_name;
        temp_post_data.peer->files["rawcontent"]["tempfile"] = temp_post_data.temp_filename;
        temp_post_data.peer->files["rawcontent"]["type"]     = temp_post_data.mimetype;
        temp_post_data.peer->files["rawcontent"]["size"]     = temp_post_data.cur_length;
        temp_post_data.peer->files["rawcontent"]["error"]    = 0;

        // 内存快路径已累积的前缀先刷盘，spill 后业务统一从 tempfile 读
        if (!temp_post_data.peer->rawcontent.empty())
        {
            size_t pn = fwrite(temp_post_data.peer->rawcontent.data(), 1,
                               temp_post_data.peer->rawcontent.size(), temp_post_data.fp.get());
            if (pn != temp_post_data.peer->rawcontent.size())
            {
                temp_post_data.fp.reset();
                error = 40168;
                return;
            }
            temp_post_data.peer->rawcontent.clear();
        }
        temp_post_data.raw_spilled = true;
    }

    if (temp_post_data.fp == nullptr)
    {
        return;
    }
    if (temp_post_data.fp)
    {
        temp_post_data.cur_length += temp_post_data.content.size();
        size_t n = fwrite(temp_post_data.content.data(), 1, temp_post_data.content.size(), temp_post_data.fp.get());
        if (n != temp_post_data.content.size())
        {
            temp_post_data.fp.reset();
            error = 40168;
        }
    }

    if (islast_pack > 0)
    {
        temp_post_data.fp.reset();
        temp_post_data.peer->files["rawcontent"]["size"] = temp_post_data.cur_length;
    }
}

void http2parse::post_form_to_postfield(std::string_view form_post_name, std::string_view form_post_value, std::shared_ptr<httppeer> steam_httppeer)
{
    // 连接级滑窗: 每次 ++count（纯整数零开销），超过阈值才调 time(nullptr) 对比窗口。
    // http2parse per-connection，多 stream 共享计数器；窗口内撞到 8192 → GOAWAY(40207)；
    // 窗口早过了 → 归零重来，不误伤长时间但稀疏的长连接。peer->post.size() 是 obj_val
    // 顶层 key 数，foo[a][b][c]=val 深层嵌套完全绕过。
    // Per-connection sliding-window: count++ every call (pure integer), only call time()
    // when threshold is crossed. http2parse is per-connection so all streams share it;
    // inside window → GOAWAY; elapsed → reset and retry. peer->post.size() counts only
    // top-level obj_val keys, nested foo[a][b][c]=val fully bypasses it.
    if (begin_postfield_time == 0)
        begin_postfield_time = time(nullptr);
    if (++post_field_count > CONST_HTTP_POST_FIELD_COUNT_PARSE)
    {
        time_t now = time(nullptr);
        if ((now - begin_postfield_time) <= CONST_HTTP_POST_FIELD_WINDOW_SEC)
        {
            error = 40207;
            return;
        }
        // 窗口过期，归零重来
        post_field_count = 1;
        begin_postfield_time = now;
    }

    bool isgroup = true;
    if (form_post_name.length() > 72)
    {
        error = 40207;
        return;
    }

    for (size_t j = 0; j < form_post_name.length(); j++)
    {
        if (form_post_name[j] == '[')
        {
            isgroup = false;
        }
    }

    if (isgroup)
    {
        steam_httppeer->post[form_post_name] = form_post_value;
        return;
    }

    isgroup = true;
    std::string objname;
    for (size_t j = 0; j < form_post_name.length(); j++)
    {
        if (form_post_name[j] == '[')
        {
            std::string key1name;
            unsigned int n = j;
            n++;
            bool ishaskey  = false;
            bool ishaskey2 = false;
            for (; n < form_post_name.length(); n++)
            {
                if (form_post_name[n] == ']')
                {
                    ishaskey = true;
                    n++;
                    break;
                }
                else if (form_post_name[n] == '[')
                {

                    break;
                }
                if (form_post_name[n] != 0x22)
                {
                    key1name.push_back(form_post_name[n]);
                }
            }

            std::string key2name;
            if (ishaskey)
            {

                unsigned int m = n;
                if (n < form_post_name.length())
                {
                    if (form_post_name[m] == '[')
                    {
                        m += 1;
                        for (; m < form_post_name.length(); m++)
                        {
                            if (form_post_name[m] == ']')
                            {
                                ishaskey2 = true;
                                m++;
                                break;
                            }
                            else if (form_post_name[m] == '[')
                            {

                                break;
                            }
                            if (form_post_name[m] != 0x22)
                            {
                                key2name.push_back(form_post_name[m]);
                            }
                        }

                        if (ishaskey2 && m == form_post_name.length())
                        {
                        }
                        else
                        {
                            ishaskey2 = false;
                        }
                    }
                }

                if (ishaskey2)
                {
                    // 双数组
                    if (key1name.empty())
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40106;
                                return;
                            }

                            steam_httppeer->post[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->post[objname].size());
                            key1name         = std::to_string(iii);
                            steam_httppeer->post[objname][key1name].set_object();

                            iii      = steam_httppeer->post[objname][key1name].size();
                            key2name = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp = form_post_value;

                            steam_httppeer->post[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {
                            if (objname.size() > 48)
                            {
                                error = 40107;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40108;
                                return;
                            }

                            steam_httppeer->post[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->post[objname].size());
                            key1name         = std::to_string(iii);
                            steam_httppeer->post[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp = form_post_value;

                            steam_httppeer->post[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    else
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40109;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40110;
                                return;
                            }

                            steam_httppeer->post[objname].set_object();
                            steam_httppeer->post[objname][key1name].set_object();

                            unsigned int iii = static_cast<unsigned int>(steam_httppeer->post[objname][key1name].size());
                            key2name         = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp = form_post_value;

                            steam_httppeer->post[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {

                            if (objname.size() > 48)
                            {
                                error = 40111;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40112;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40113;
                                return;
                            }

                            steam_httppeer->post[objname].set_object();
                            steam_httppeer->post[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp = form_post_value;

                            steam_httppeer->post[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    j       = m;
                    isgroup = false;
                }
                else if (n == form_post_name.length())
                {
                    // 只有一个
                    if (key1name.empty())
                    {
                        if (objname.size() > 48)
                        {
                            error = 40114;
                            return;
                        }

                        steam_httppeer->post[objname].set_object();
                        unsigned int iii = static_cast<unsigned int>(steam_httppeer->post[objname].size());
                        key1name         = std::to_string(iii);

                        http::obj_val objtemp;
                        objtemp = form_post_value;

                        steam_httppeer->post[objname].push(key1name, std::move(objtemp));
                    }
                    else
                    {
                        if (objname.size() > 48)
                        {
                            error = 40115;
                            return;
                        }
                        if (key1name.size() > 48)
                        {
                            error = 40116;
                            return;
                        }
                        steam_httppeer->post[objname].set_object();

                        http::obj_val objtemp;
                        objtemp = form_post_value;

                        steam_httppeer->post[objname].push(key1name, std::move(objtemp));
                    }
                    j       = n;
                    isgroup = false;
                }
                else
                {

                    // 没有数组
                }
            }
            if (isgroup)
            {
                objname.push_back(form_post_name[j]);
            }
        }
        else
        {
            objname.push_back(form_post_name[j]);
        }
    }
    if (isgroup)
    {
        steam_httppeer->post[form_post_name] = form_post_value;
    }
}

void http2parse::multipart_post_file_field(HTTP2_POST_DATA_T &temp_post_data)
{
    std::string objname;
    bool isgroup = true;

    for (size_t j = 0; j < temp_post_data.field_name.length(); j++)
    {
        if (temp_post_data.field_name[j] == '[')
        {
            std::string key1name;
            unsigned int n = j;
            n++;
            bool ishaskey  = false;
            bool ishaskey2 = false;
            for (; n < temp_post_data.field_name.length(); n++)
            {
                if (temp_post_data.field_name[n] == ']')
                {
                    ishaskey = true;
                    n++;
                    break;
                }
                else if (temp_post_data.field_name[n] == '[')
                {

                    break;
                }
                if (temp_post_data.field_name[n] != 0x22)
                {
                    key1name.push_back(temp_post_data.field_name[n]);
                }
            }

            std::string key2name;
            if (ishaskey)
            {

                unsigned int m = n;
                if (n < temp_post_data.field_name.length())
                {
                    if (temp_post_data.field_name[m] == '[')
                    {
                        m += 1;
                        for (; m < temp_post_data.field_name.length(); m++)
                        {
                            if (temp_post_data.field_name[m] == ']')
                            {
                                ishaskey2 = true;
                                m++;
                                break;
                            }
                            else if (temp_post_data.field_name[m] == '[')
                            {

                                break;
                            }
                            if (temp_post_data.field_name[m] != 0x22)
                            {
                                key2name.push_back(temp_post_data.field_name[m]);
                            }
                        }

                        if (ishaskey2 && m == temp_post_data.field_name.length())
                        {
                        }
                        else
                        {
                            ishaskey2 = false;
                        }
                    }
                }

                if (ishaskey2)
                {
                    // 双数组
                    if (key1name.empty())
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40117;
                                return;
                            }

                            temp_post_data.peer->files[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(temp_post_data.peer->files[objname].size());
                            key1name         = std::to_string(iii);
                            temp_post_data.peer->files[objname][key1name].set_object();

                            iii      = temp_post_data.peer->files[objname][key1name].size();
                            key2name = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp.set_object();
                            objtemp["filename"] = safe_filename(temp_post_data.filename);
                            objtemp["name"]     = temp_post_data.field_name;
                            objtemp["tempfile"] = temp_post_data.temp_filename;
                            objtemp["type"]     = temp_post_data.mimetype;
                            objtemp["size"]     = temp_post_data.cur_length;
                            objtemp["error"]    = 0;

                            temp_post_data.peer->files[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {
                            if (objname.size() > 48)
                            {
                                error = 40118;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40119;
                                return;
                            }

                            temp_post_data.peer->files[objname].set_object();
                            unsigned int iii = static_cast<unsigned int>(temp_post_data.peer->files[objname].size());
                            key1name         = std::to_string(iii);
                            temp_post_data.peer->files[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp.set_object();
                            objtemp["filename"] = safe_filename(temp_post_data.filename);
                            objtemp["name"]     = temp_post_data.field_name;
                            objtemp["tempfile"] = temp_post_data.temp_filename;
                            objtemp["type"]     = temp_post_data.mimetype;
                            objtemp["size"]     = temp_post_data.cur_length;
                            objtemp["error"]    = 0;

                            temp_post_data.peer->files[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    else
                    {
                        if (key2name.empty())
                        {
                            if (objname.size() > 48)
                            {
                                error = 40120;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40121;
                                return;
                            }

                            temp_post_data.peer->files[objname].set_object();
                            temp_post_data.peer->files[objname][key1name].set_object();

                            unsigned iii = temp_post_data.peer->files[objname][key1name].size();
                            key2name     = std::to_string(iii);

                            http::obj_val objtemp;
                            objtemp.set_object();
                            objtemp["filename"] = safe_filename(temp_post_data.filename);
                            objtemp["name"]     = temp_post_data.field_name;
                            objtemp["tempfile"] = temp_post_data.temp_filename;
                            objtemp["type"]     = temp_post_data.mimetype;
                            objtemp["size"]     = temp_post_data.cur_length;
                            objtemp["error"]    = 0;

                            temp_post_data.peer->files[objname][key1name].push(key2name, std::move(objtemp));
                        }
                        else
                        {

                            if (objname.size() > 48)
                            {
                                error = 40122;
                                return;
                            }
                            if (key1name.size() > 48)
                            {
                                error = 40123;
                                return;
                            }
                            if (key2name.size() > 48)
                            {
                                error = 40124;
                                return;
                            }

                            temp_post_data.peer->files[objname].set_object();
                            temp_post_data.peer->files[objname][key1name].set_object();

                            http::obj_val objtemp;
                            objtemp.set_object();
                            objtemp["filename"] = safe_filename(temp_post_data.filename);
                            objtemp["name"]     = temp_post_data.field_name;
                            objtemp["tempfile"] = temp_post_data.temp_filename;
                            objtemp["type"]     = temp_post_data.mimetype;
                            objtemp["size"]     = temp_post_data.cur_length;
                            objtemp["error"]    = 0;

                            temp_post_data.peer->files[objname][key1name].push(key2name, std::move(objtemp));
                        }
                    }
                    j       = m;
                    isgroup = false;
                }
                else if (n == temp_post_data.field_name.length())
                {
                    // 只有一个
                    if (key1name.empty())
                    {
                        if (objname.size() > 48)
                        {
                            error = 40125;
                            return;
                        }

                        temp_post_data.peer->files[objname].set_object();
                        unsigned iii = temp_post_data.peer->files[objname].size();
                        key1name     = std::to_string(iii);

                        http::obj_val objtemp;
                        objtemp.set_object();
                        objtemp["filename"] = safe_filename(temp_post_data.filename);
                        objtemp["name"]     = temp_post_data.field_name;
                        objtemp["tempfile"] = temp_post_data.temp_filename;
                        objtemp["type"]     = temp_post_data.mimetype;
                        objtemp["size"]     = temp_post_data.cur_length;
                        objtemp["error"]    = 0;

                        temp_post_data.peer->files[objname].push(key1name, std::move(objtemp));
                    }
                    else
                    {
                        if (objname.size() > 48)
                        {
                            error = 40126;
                            return;
                        }
                        if (key1name.size() > 48)
                        {
                            error = 40127;
                            return;
                        }
                        temp_post_data.peer->files[objname].set_object();

                        http::obj_val objtemp;
                        objtemp.set_object();
                        objtemp["filename"] = safe_filename(temp_post_data.filename);
                        objtemp["name"]     = temp_post_data.field_name;
                        objtemp["tempfile"] = temp_post_data.temp_filename;
                        objtemp["type"]     = temp_post_data.mimetype;
                        objtemp["size"]     = temp_post_data.cur_length;
                        objtemp["error"]    = 0;

                        temp_post_data.peer->files[objname].push(key1name, std::move(objtemp));
                    }
                    j       = n;
                    isgroup = false;
                }
                else
                {

                    // not array
                }
            }
            if (isgroup)
            {
                objname.push_back(temp_post_data.field_name[j]);
            }
        }
        else
        {
            objname.push_back(temp_post_data.field_name[j]);
        }
    }
    if (isgroup)
    {
        temp_post_data.peer->files[temp_post_data.field_name].set_object();
        temp_post_data.peer->files[temp_post_data.field_name]["filename"] = safe_filename(temp_post_data.filename);
        temp_post_data.peer->files[temp_post_data.field_name]["name"]     = temp_post_data.field_name;
        temp_post_data.peer->files[temp_post_data.field_name]["tempfile"] = temp_post_data.temp_filename;
        temp_post_data.peer->files[temp_post_data.field_name]["type"]     = temp_post_data.mimetype;
        temp_post_data.peer->files[temp_post_data.field_name]["size"]     = temp_post_data.cur_length;
        temp_post_data.peer->files[temp_post_data.field_name]["error"]    = 0;
    }
}

void http2parse::post_www_form_urlencoded(HTTP2_POST_DATA_T &temp_post_data)
{
    std::string decoded_key;
    std::string decoded_value;
    const std::string_view form(temp_post_data.peer->rawcontent);
    std::size_t token_begin = 0;
    std::size_t value_begin = std::string_view::npos;
    bool saw_separator      = false;
    for (std::size_t pos = 0; pos < form.size(); ++pos)
    {
        if (form[pos] == '=' && value_begin == std::string_view::npos)
        {
            if (pos - token_begin > 73)
            {
                set_stream_error(40197, temp_post_data.stream_id, 0x1);
                return;
            }
            decoded_key   = http::url_decode(form.data() + token_begin, pos - token_begin);
            value_begin   = pos + 1;
            saw_separator = true;
        }
        else if (form[pos] == '&')
        {
            const std::size_t token_end = pos;
            if (value_begin == std::string_view::npos && token_end - token_begin > 73)
            {
                set_stream_error(40197, temp_post_data.stream_id, 0x1);
                return;
            }
            if (value_begin == std::string_view::npos)
            {
                decoded_key   = http::url_decode(form.data() + token_begin, token_end - token_begin);
                decoded_value.clear();
            }
            else
            {
                decoded_value = http::url_decode(form.data() + value_begin, token_end - value_begin);
            }
            if (decoded_key.size() > 72)
            {
                set_stream_error(40196, temp_post_data.stream_id, 0x1);
                return;
            }
            if (!decoded_key.empty())
            {
                post_form_to_postfield(decoded_key, decoded_value, temp_post_data.peer);
            }
            saw_separator = true;
            token_begin   = pos + 1;
            value_begin   = std::string_view::npos;
        }
    }
    if (value_begin == std::string_view::npos && form.size() - token_begin > 73)
    {
        set_stream_error(40197, temp_post_data.stream_id, 0x1);
        return;
    }
    if (value_begin != std::string_view::npos)
    {
        decoded_value = http::url_decode(form.data() + value_begin, form.size() - value_begin);
        if (decoded_key.size() > 72)
        {
            set_stream_error(40198, temp_post_data.stream_id, 0x1);
            return;
        }
        if (!decoded_key.empty())
        {
            post_form_to_postfield(decoded_key, decoded_value, temp_post_data.peer);
        }
    }
    else if (saw_separator)
    {
        decoded_key   = http::url_decode(form.data() + token_begin, form.size() - token_begin);
        decoded_value.clear();
        if (decoded_key.size() > 72)
        {
            set_stream_error(40199, temp_post_data.stream_id, 0x1);
            return;
        }
        if (!decoded_key.empty())
        {
            post_form_to_postfield(decoded_key, decoded_value, temp_post_data.peer);
        }
    }
    else if (token_begin < form.size())
    {
        decoded_key   = http::url_decode(form.data() + token_begin, form.size() - token_begin);
        decoded_value.clear();
        if (decoded_key.size() > 72)
        {
            set_stream_error(40200, temp_post_data.stream_id, 0x1);
            return;
        }
        if (!decoded_key.empty())
        {
            post_form_to_postfield(decoded_key, decoded_value, temp_post_data.peer);
        }
    }
}

//大文件正文中途落盘时，先把 field_item 末尾两个字节留在内存里。
//分隔符前面必定是 CRLF，这两个字节一旦写进文件，下一帧的 "--" 就回看不到：
//回看全空会把它们当成正文（文件末尾多出两个字节），只看见 LF 那半个又会把
//真分隔符判成普通数据吞进文件里，后面的字段一起丢掉。
static std::string take_delim_crlf_tail(std::string &field_item)
{
    if (field_item.size() < 2)
    {
        return std::string();
    }
    std::string carry = field_item.substr(field_item.size() - 2, 2);
    field_item.resize(field_item.size() - 2);
    return carry;
}

// 串比较（忽略大小写），长度由 a 决定，b 是字面量。
static bool head_ci_equal(std::string_view a, const char *b)
{
    for (size_t i = 0; i < a.size(); i++)
    {
        if (b[i] == '\0')
        {
            return false;
        }
        char c = a[i];
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c + 32);
        }
        if (c != b[i])
        {
            return false;
        }
    }
    return b[a.size()] == '\0';
}

// 判断 field_item 开头这一段是不是"声明了 filename 的 part 头"。
// 走字节顺序必须和 post_multipart_itemcontent 的头解析一致（参数名上限 72、
// name 值上限 512、名字与 '=' 之间不许有空格），否则判真之后正式解析会半路报错。
// 只看传进来的这一段，超出即判否；判否什么都不做，交给正常解析。
// 128：与 h1 (http_parse.cpp) 同名分支同宽，改动需两边同步。
static bool head_is_file_part(std::string_view head)
{
    size_t i = 0;
    while (i < head.size() && (head[i] == '\r' || head[i] == '\n' || head[i] == '-'))
    {
        i++;
    }

    // Content-Disposition 允许不在第一行：逐行扫到头区结束（空行），
    // 找到后把 head 收窄到该行，后续参数解析的边界就只到行尾，不会跨头。
    bool found = false;
    while (i < head.size())
    {
        size_t line_begin = i;
        while (i < head.size() && head[i] != '\r' && head[i] != '\n')
        {
            i++;
        }
        size_t line_end = i;
        if (line_end == line_begin)
        {
            break;
        }

        size_t colon = line_begin;
        while (colon < line_end && head[colon] != ':')
        {
            colon++;
        }
        if (colon < line_end && (colon - line_begin) <= 72
            && head_ci_equal(head.substr(line_begin, colon - line_begin), "Content-Disposition"))
        {
            head  = head.substr(line_begin, line_end - line_begin);
            i     = colon - line_begin + 1;
            found = true;
            break;
        }
        if (i < head.size() && head[i] == '\r')
        {
            i++;
        }
        if (i < head.size() && head[i] == '\n')
        {
            i++;
        }
    }
    if (!found)
    {
        return false;
    }

    size_t begin = i;
    while (i < head.size() && head[i] != ';')
    {
        i++;
    }
    if (i >= head.size())
    {
        return false;
    }
    i++;
    while (i < head.size() && head[i] == ' ')
    {
        i++;
    }

    begin = i;
    while (i < head.size() && head[i] != '=')
    {
        i++;
    }
    if (i >= head.size() || (i - begin) > 72 || !head_ci_equal(head.substr(begin, i - begin), "name"))
    {
        return false;
    }
    i++;

    while (i < head.size() && (head[i] == ' ' || head[i] == '"' || head[i] == '='))
    {
        i++;
    }
    begin = i;
    while (i < head.size() && head[i] != '"')
    {
        i++;
    }
    if (i >= head.size() || (i - begin) > 512)
    {
        return false;
    }
    i++;

    while (i < head.size() && head[i] == ' ')
    {
        i++;
    }
    if (i >= head.size() || head[i] != ';')
    {
        return false;
    }
    i++;
    while (i < head.size() && head[i] == ' ')
    {
        i++;
    }

    begin = i;
    while (i < head.size() && head[i] != '=')
    {
        i++;
    }
    if (i >= head.size() || (i - begin) > 72)
    {
        return false;
    }
    return head_ci_equal(head.substr(begin, i - begin), "filename");
}

void http2parse::post_multipart_itemcontent_append(HTTP2_POST_DATA_T &temp_post_data)
{
    //only process upload file
    if (temp_post_data.temp_filename.size() > 0)
    {
        if (temp_post_data.fp)
        {
            if (temp_post_data.field_item.size() == 0)
            {
                return;
            }
            temp_post_data.cur_length += temp_post_data.field_item.size();
            size_t n = fwrite(&temp_post_data.field_item[0], 1, temp_post_data.field_item.size(), temp_post_data.fp.get());
            if (n != temp_post_data.field_item.size())
            {
                error = 40038;
                temp_post_data.fp.reset();
                std::remove(temp_post_data.temp_filename.c_str());// 再删除孤儿文件
                temp_post_data.field_item.clear();
                return;
            }
            temp_post_data.field_item.clear();
            return;
        }
    }
}
void http2parse::post_multipart_itemcontent(HTTP2_POST_DATA_T &temp_post_data, bool isfilefull)
{
    if (temp_post_data.field_item.size() == 0)
    {
        return;
    }

    unsigned int pos_m = 0;
    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] == '\r' || temp_post_data.field_item[pos_m] == '\n' || temp_post_data.field_item[pos_m] == '-')
        {
            continue;
        }
        break;
    }
    // part 头区一次扫完：定位 Content-Disposition（允许不在第一行），只认 Content-Type
    // 收 mimetype，其余头行整行丢弃（RFC 7578 §4.8）。上限：单行 128 字节、
    // CD + 16 个额外头、头区总计 1 KB；超限报 40059，走流级 RST_STREAM。
    std::string keyname_field;
    unsigned int cd_value_pos = 0;// CD 值起点（':' 之后），供下面参数解析复用
    unsigned int cd_line_end   = 0;// CD 行尾（'\r' 的位置），参数解析不得越界
    bool         cd_found      = false;

    {
        unsigned int header_count = 0;
        unsigned int header_bytes = 0;
        for (;;)
        {
            keyname_field.clear();
            bool is_closed        = false;
            unsigned int line_end = pos_m;
            while (pos_m < temp_post_data.field_item.size())
            {
                if (temp_post_data.field_item[pos_m] == '\r')
                {
                    line_end = pos_m;
                    pos_m++;
                    if (pos_m < temp_post_data.field_item.size() && temp_post_data.field_item[pos_m] == '\n')
                    {
                        pos_m++;
                    }
                    is_closed = true;
                    break;
                }
                keyname_field.push_back(temp_post_data.field_item[pos_m]);
                pos_m++;
                if (keyname_field.size() > 128)
                {
                    set_stream_error(40059, temp_post_data.stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
                    return;
                }
            }
            // 空行 = part 头结束；越界未闭合则按当前位置进正文（与旧行为一致）
            if (keyname_field.empty() || !is_closed)
            {
                break;
            }
            header_bytes += static_cast<unsigned int>(keyname_field.size()) + 2;
            if (header_bytes > 1024 || ++header_count > 17)
            {
                set_stream_error(40059, temp_post_data.stream_id, 0x1);
                return;
            }
            unsigned int name_end = 0;
            for (; name_end < keyname_field.size(); name_end++)
            {
                if (keyname_field[name_end] == ':')
                {
                    break;
                }
            }
            if (name_end < keyname_field.size())
            {
                std::string_view name(keyname_field.data(), name_end);
                if (str_casecmp(name, "Content-Disposition"))
                {
                    if (name_end > 72)
                    {
                        error = 40045;
                        return;
                    }
                    if (!cd_found)
                    {
                        cd_line_end  = line_end;
                        cd_value_pos = line_end - static_cast<unsigned int>(keyname_field.size()) + name_end + 1;
                        cd_found     = true;
                    }
                }
                else if (str_casecmp(name, "Content-Type"))
                {
                    unsigned int i = name_end + 1;
                    for (; i < keyname_field.size(); i++)
                    {
                        if (keyname_field[i] != ' ')
                        {
                            break;
                        }
                    }
                    for (; i < keyname_field.size(); i++)
                    {
                        temp_post_data.mimetype.push_back(keyname_field[i]);
                    }
                }
            }
        }
    }

    unsigned int body_pos = pos_m;
    if (!cd_found)
    {
        // 有意严格策略：不含 Content-Disposition 的 part 直接 40026 拒绝。
        // 首个 boundary 之前若带 preamble，也会走到这里被拒绝；RFC 2046 §5.1.1
        // 要求忽略 preamble，此偏差已知且为有意保留（不为此放宽）。
        set_stream_error(40026, temp_post_data.stream_id, 0x1);
        return;
    }
    pos_m = cd_value_pos;

    for (; pos_m < cd_line_end; pos_m++)
    {
        if (temp_post_data.field_item[pos_m] == ';')
        {
            pos_m++;
            break;
        }
    }
    if (pos_m >= cd_line_end)
    {
        error = 40204;
        return;
    }

    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] != ' ')
        {
            break;
        }
    }
    keyname_field.clear();
    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] == '=')
        {
            pos_m++;
            break;
        }
        keyname_field.push_back(temp_post_data.field_item[pos_m]);
        if (keyname_field.size() > 72)
        {
            error = 40027;
            return;
        }
    }
    if (!str_casecmp(keyname_field, "name"))
    {
        error = 40204;
        return;
    }
    //fieldname
    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] == ' ' || temp_post_data.field_item[pos_m] == '"')
        {
            continue;
        }
        else if (temp_post_data.field_item[pos_m] == '=')
        {
            continue;
        }
        break;
    }

    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] == '"')
        {
            pos_m++;
            break;
        }
        temp_post_data.field_name.push_back(temp_post_data.field_item[pos_m]);
        if (temp_post_data.field_name.size() > 512)
        {
            error = 40028;
            return;
        }
    }

    //filename
    for (; pos_m < temp_post_data.field_item.size(); pos_m++)
    {
        if (temp_post_data.field_item[pos_m] != ' ')
        {
            break;
        }
    }
    if (pos_m >= temp_post_data.field_item.size())
    {
        error = 40029;
        return;
    }

    if (temp_post_data.field_item[pos_m] == ';')
    {
        temp_post_data.isfile = true;
        pos_m++;
        keyname_field.clear();
        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] != ' ')
            {
                break;
            }
        }

        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] == '=')
            {
                pos_m++;
                break;
            }
            keyname_field.push_back(temp_post_data.field_item[pos_m]);
            // 72：与 h1 (http_parse.cpp) 同名分支同值，改动需两边同步
            if (keyname_field.size() > 72)
            {
                error = 40030;
                return;
            }
        }

        if (!str_casecmp(keyname_field, "filename"))
        {
            error = 40031;
            return;
        }

        if (pos_m >= temp_post_data.field_item.size())
        {
            error = 40032;
            return;
        }

        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] != ' ')
            {
                break;
            }
        }

        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] == '"')
            {
                pos_m++;
                break;
            }
        }

        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] == '"')
            {
                pos_m++;
                break;
            }
            temp_post_data.filename.push_back(temp_post_data.field_item[pos_m]);
            if (temp_post_data.filename.size() > 512)
            {
                error = 40217;
                return;
            }
        }
        for (; pos_m < temp_post_data.field_item.size(); pos_m++)
        {
            if (temp_post_data.field_item[pos_m] == '\r')
            {
                pos_m++;
                if (pos_m < temp_post_data.field_item.size())
                {
                    if (temp_post_data.field_item[pos_m] == '\n')
                    {
                        pos_m++;
                    }
                }
                break;
            }
        }
    }
    else
    {
        if (temp_post_data.field_item[pos_m] == '\r')
        {
            pos_m++;
            if (pos_m < temp_post_data.field_item.size())
            {
                if (temp_post_data.field_item[pos_m] == '\n')
                {
                    pos_m++;
                }
            }
        }
    }
    pos_m = body_pos;

    std::string_view keyvalue_field(&temp_post_data.field_item[pos_m], temp_post_data.field_item.size() - pos_m);
    if (temp_post_data.isfile)
    {
        server_loaclvar &localvar    = get_server_global_var();
        temp_post_data.temp_filename = localvar.temp_path;
        if (temp_post_data.temp_filename.size() > 0 && temp_post_data.temp_filename.back() != '/')
        {
            temp_post_data.temp_filename.push_back('/');
        }

        temp_post_data.temp_filename = temp_post_data.temp_filename + http::make_http_temp_upload_name(temp_post_data.peer->content_length);
        std::unique_ptr<std::FILE, int (*)(FILE *)> fpa(std::fopen(temp_post_data.temp_filename.c_str(), "wb"), std::fclose);
        if (fpa)
        {
            temp_post_data.fp         = std::move(fpa);
            temp_post_data.cur_length = keyvalue_field.size();
            size_t n                  = fwrite(&keyvalue_field[0], 1, keyvalue_field.size(), temp_post_data.fp.get());
            if (n != keyvalue_field.size())
            {
                error = 40219;
                temp_post_data.fp.reset();
                std::remove(temp_post_data.temp_filename.c_str());// 再删除孤儿文件
                return;
            }
        }
        else
        {
            // 同 h1 的 40226：落不了盘就没有这个文件，别让下面把 size=0 和不存在的路径写进 files。
            // 临时目录不可写是本机部署问题，不是这条流的协议违例，只作废这一条流，不 GOAWAY。
            set_stream_error(40226, temp_post_data.stream_id, 0x2);// 0x2 = INTERNAL_ERROR
            return;
        }
        if (isfilefull)
        {
            multipart_post_file_field(temp_post_data);
            temp_post_data.isfile = false;
            temp_post_data.temp_filename.clear();
            temp_post_data.field_name.clear();
            temp_post_data.filename.clear();
            temp_post_data.fp.reset();
        }
    }
    else if (isfilefull)
    {
        // 只有整段读完（isfilefull）才当作文本域写入；中途探测时这一段还不完整，
        // 写进去会截断，剩下的字节又没人接，所以这里宁可不写。
        post_form_to_postfield(temp_post_data.field_name, keyvalue_field, temp_post_data.peer);
    }
}
void http2parse::reset_uploadfile(HTTP2_POST_DATA_T &temp_post_data)
{
    if (temp_post_data.temp_filename.size() > 0)
    {
        if (temp_post_data.fp)
        {
            post_multipart_itemcontent_append(temp_post_data);
            multipart_post_file_field(temp_post_data);
        }
    }
    temp_post_data.isfile = false;
    temp_post_data.temp_filename.clear();
    temp_post_data.field_name.clear();
    temp_post_data.filename.clear();
    temp_post_data.fp.reset();
}
void http2parse::post_multipart_formdata(HTTP2_POST_DATA_T &temp_post_data, [[maybe_unused]] unsigned char islast_pack)
{
    unsigned int pos_m = temp_post_data.field_offset;

    //看 "--" 前面第 dist 个字节是不是 want：1 是，0 不是，-1 看不见。
    //这两个字节可能还在本帧的段里，也可能已经进了 field_item（段起点之前），
    //再往前（跨帧、或大文件已刷盘）就取不到，只能按 -1 处理。
    auto prev_is = [&](unsigned int dist, char want) -> int
    {
        unsigned int seg = pos_m - temp_post_data.field_offset;
        if (dist <= seg)
        {
            return (temp_post_data.content[pos_m - dist] == want) ? 1 : 0;
        }
        unsigned int back = dist - seg;
        if (temp_post_data.field_item.size() < back)
        {
            return -1;
        }
        return (temp_post_data.field_item[temp_post_data.field_item.size() - back] == want) ? 1 : 0;
    };
    //跨帧那几条支路里 "--" 存在 pre_content 中，前面的字节只剩 field_item 尾部
    auto tail_is = [&](unsigned int back, char want) -> int
    {
        if (temp_post_data.field_item.size() < back)
        {
            return -1;
        }
        return (temp_post_data.field_item[temp_post_data.field_item.size() - back] == want) ? 1 : 0;
    };

    //处理上次剩余的
    if (temp_post_data.pre_content.size() > 0)
    {
        if (temp_post_data.pre_content.size() == 1)
        {
            bool isnotmatch = true;
            bool isrunout   = false;
            if (temp_post_data.content[pos_m] == '-')
            {
                //说明已经命中两个，接着直接匹配boundary
                pos_m++;
                unsigned int i = 0;
                for (; i < temp_post_data.boundary.size(); i++)
                {
                    if (pos_m >= temp_post_data.content.size())
                    {
                        isrunout = true;
                        break;
                    }
                    if (temp_post_data.content[pos_m] != temp_post_data.boundary[i])
                    {
                        pos_m = temp_post_data.field_offset;
                        break;
                    }
                    pos_m++;
                }
                if (i == temp_post_data.boundary.size())
                {
                    isnotmatch = false;
                }
            }
            //横线前面有 LF 但没有 CR（tail_cr!=1，含 0 和 -1）或明确不是换行（tail_lf=0）时置为假匹配
            if (!isnotmatch && (tail_is(1, '\n') == 0 || (tail_is(1, '\n') == 1 && tail_is(2, '\r') != 1)))
            {
                isnotmatch = true;
            }
            if (isrunout)
            {
                //本帧在边界文本中间用完了：横线连同已经对上的部分先留在 pre_content，
                //下一帧接着比，不能就地丢掉这些字节。
                temp_post_data.pre_content.append(
                    temp_post_data.content.substr(temp_post_data.field_offset, pos_m - temp_post_data.field_offset));
                temp_post_data.field_offset = temp_post_data.content.size();
                return;
            }
            //说明是假匹配
            temp_post_data.pre_content.clear();
            if (isnotmatch)
            {
                temp_post_data.field_item.push_back('-');
                //重新开始当作没有发生过
                pos_m = temp_post_data.field_offset;
            }
            else
            {
                temp_post_data.field_offset = pos_m;
                if (tail_is(1, '\n') == 1 && tail_is(2, '\r') == 1 && temp_post_data.field_item.size() > 1)
                {
                    temp_post_data.field_item.resize(temp_post_data.field_item.size() - 2);
                }
                reset_uploadfile(temp_post_data);
                post_multipart_itemcontent(temp_post_data, true);
                temp_post_data.field_item.clear();

                // 挂起状态清理：pre_content 路径命中 boundary 文本后，闭合判定从头开始
                temp_post_data.boundary_hit_waiting_closing = false;
                temp_post_data.closing_dashes_seen = 0;

                if ((pos_m + 1) < temp_post_data.content.size())
                {
                    if (temp_post_data.content[pos_m] == '-' && temp_post_data.content[pos_m + 1] == '-')
                    {
                        // 终止 boundary：boundary-- 完整落在同一帧
                        temp_post_data.field_offset = pos_m + 2;
                        temp_post_data.multipart_closed = true;
                    }
                    else if (temp_post_data.content[pos_m] == '\r' && temp_post_data.content[pos_m + 1] == '\n')
                    {
                        // 普通 part 结束：与新路径口径一致
                        temp_post_data.field_offset = pos_m + 2;
                    }
                    // 缓冲够判定闭合但既不是 '--' 也不是 CRLF：无动作，下一轮自然扫描
                }
                else if (pos_m < temp_post_data.content.size())
                {
                    // 缓冲只剩 1 字节，可能是闭合的第一个 '-'
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = (temp_post_data.content[pos_m] == '-') ? 1 : 0;
                    temp_post_data.field_offset = pos_m + 1;
                }
                else
                {
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = 0;
                    temp_post_data.field_offset = pos_m;
                }
                return;
            }
        }
        else if (temp_post_data.pre_content.size() == 2)
        {
            bool isnotmatch = true;
            bool isrunout   = false;
            unsigned int i  = 0;
            for (; i < temp_post_data.boundary.size(); i++)
            {
                if (pos_m >= temp_post_data.content.size())
                {
                    isrunout = true;
                    break;
                }
                if (temp_post_data.content[pos_m] != temp_post_data.boundary[i])
                {
                    pos_m = temp_post_data.field_offset;
                    break;
                }
                pos_m++;
            }
            if (i == temp_post_data.boundary.size())
            {
                isnotmatch = false;
            }
            //横线前面有 LF 但没有 CR（tail_cr!=1，含 0 和 -1）或明确不是换行（tail_lf=0）时置为假匹配
            if (!isnotmatch && (tail_is(1, '\n') == 0 || (tail_is(1, '\n') == 1 && tail_is(2, '\r') != 1)))
            {
                isnotmatch = true;
            }
            if (isrunout)
            {
                //本帧在边界文本中间用完了：已经对上的部分先留在 pre_content，下一帧接着比
                temp_post_data.pre_content.append(
                    temp_post_data.content.substr(temp_post_data.field_offset, pos_m - temp_post_data.field_offset));
                temp_post_data.field_offset = temp_post_data.content.size();
                return;
            }

            //说明是假匹配
            temp_post_data.pre_content.clear();
            if (isnotmatch)
            {
                //需要恢复2个
                temp_post_data.field_item.push_back('-');
                temp_post_data.field_item.push_back('-');
                //重新开始当作没有发生过
                pos_m = temp_post_data.field_offset;
            }
            else
            {
                temp_post_data.field_offset = pos_m;
                if (tail_is(1, '\n') == 1 && tail_is(2, '\r') == 1 && temp_post_data.field_item.size() > 1)
                {
                    temp_post_data.field_item.resize(temp_post_data.field_item.size() - 2);
                }
                reset_uploadfile(temp_post_data);
                post_multipart_itemcontent(temp_post_data, true);
                temp_post_data.field_item.clear();

                // 挂起状态清理：pre_content 路径命中 boundary 文本后，闭合判定从头开始
                temp_post_data.boundary_hit_waiting_closing = false;
                temp_post_data.closing_dashes_seen = 0;

                if ((pos_m + 1) < temp_post_data.content.size())
                {
                    if (temp_post_data.content[pos_m] == '-' && temp_post_data.content[pos_m + 1] == '-')
                    {
                        // 终止 boundary：boundary-- 完整落在同一帧
                        temp_post_data.field_offset = pos_m + 2;
                        temp_post_data.multipart_closed = true;
                    }
                    else if (temp_post_data.content[pos_m] == '\r' && temp_post_data.content[pos_m + 1] == '\n')
                    {
                        // 普通 part 结束：与新路径口径一致
                        temp_post_data.field_offset = pos_m + 2;
                    }
                }
                else if (pos_m < temp_post_data.content.size())
                {
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = (temp_post_data.content[pos_m] == '-') ? 1 : 0;
                    temp_post_data.field_offset = pos_m + 1;
                }
                else
                {
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = 0;
                    temp_post_data.field_offset = pos_m;
                }
                return;
            }
        }
        else
        {
            //3个字符，进入boundary 匹配
            bool isnotmatch = true;
            bool isrunout   = false;

            //pre_content 里 "--" 后面那几个字节已经和 boundary 对上了，从剩下的接着比
            unsigned int i = static_cast<unsigned int>(temp_post_data.pre_content.size() - 2);
            for (; i < temp_post_data.boundary.size(); i++)
            {
                if (pos_m >= temp_post_data.content.size())
                {
                    isrunout = true;
                    break;
                }
                if (temp_post_data.content[pos_m] != temp_post_data.boundary[i])
                {
                    pos_m = temp_post_data.field_offset;
                    break;
                }
                pos_m++;
            }
            if (i == temp_post_data.boundary.size())
            {
                isnotmatch = false;
            }
            //横线前面有 LF 但没有 CR（tail_cr!=1，含 0 和 -1）或明确不是换行（tail_lf=0）时置为假匹配
            if (!isnotmatch && (tail_is(1, '\n') == 0 || (tail_is(1, '\n') == 1 && tail_is(2, '\r') != 1)))
            {
                isnotmatch = true;
            }
            if (isrunout)
            {
                //本帧在边界文本中间用完了：已经对上的部分先留在 pre_content，下一帧接着比
                temp_post_data.pre_content.append(
                    temp_post_data.content.substr(temp_post_data.field_offset, pos_m - temp_post_data.field_offset));
                temp_post_data.field_offset = temp_post_data.content.size();
                return;
            }

            //说明是假匹配
            if (isnotmatch)
            {
                //恢复所有temp_post_data.pre_content
                temp_post_data.field_item.append(temp_post_data.pre_content);
                //重新开始当作没有发生过
                pos_m = temp_post_data.field_offset;
                temp_post_data.pre_content.clear();
            }
            else
            {
                temp_post_data.pre_content.clear();
                temp_post_data.field_offset = pos_m;

                if (tail_is(1, '\n') == 1 && tail_is(2, '\r') == 1 && temp_post_data.field_item.size() > 1)
                {
                    temp_post_data.field_item.resize(temp_post_data.field_item.size() - 2);
                }
                reset_uploadfile(temp_post_data);
                post_multipart_itemcontent(temp_post_data, true);
                temp_post_data.field_item.clear();

                // 挂起状态清理：pre_content 路径命中 boundary 文本后，闭合判定从头开始
                temp_post_data.boundary_hit_waiting_closing = false;
                temp_post_data.closing_dashes_seen = 0;

                if ((pos_m + 1) < temp_post_data.content.size())
                {
                    if (temp_post_data.content[pos_m] == '-' && temp_post_data.content[pos_m + 1] == '-')
                    {
                        // 终止 boundary：boundary-- 完整落在同一帧
                        temp_post_data.field_offset = pos_m + 2;
                        temp_post_data.multipart_closed = true;
                    }
                    else if (temp_post_data.content[pos_m] == '\r' && temp_post_data.content[pos_m + 1] == '\n')
                    {
                        // 普通 part 结束：与新路径口径一致
                        temp_post_data.field_offset = pos_m + 2;
                    }
                }
                else if (pos_m < temp_post_data.content.size())
                {
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = (temp_post_data.content[pos_m] == '-') ? 1 : 0;
                    temp_post_data.field_offset = pos_m + 1;
                }
                else
                {
                    temp_post_data.boundary_hit_waiting_closing = true;
                    temp_post_data.closing_dashes_seen = 0;
                    temp_post_data.field_offset = pos_m;
                }
                return;
            }
        }
    }

    temp_post_data.pre_content.clear();
    // 新帧到来，若上一帧挂起了闭合判定，先检查跨帧续上
    if (temp_post_data.boundary_hit_waiting_closing)
    {
        for (; pos_m < temp_post_data.content.size() && temp_post_data.closing_dashes_seen < 2; pos_m++)
        {
            if (temp_post_data.content[pos_m] != '-')
            {
                // 不是 '-'：挂起状态失效，恢复正常扫描
                temp_post_data.boundary_hit_waiting_closing = false;
                temp_post_data.closing_dashes_seen = 0;
                break;
            }
            temp_post_data.closing_dashes_seen++;
        }
        if (temp_post_data.closing_dashes_seen >= 2)
        {
            temp_post_data.multipart_closed = true;
            temp_post_data.field_offset = pos_m;
            temp_post_data.boundary_hit_waiting_closing = false;
            temp_post_data.closing_dashes_seen = 0;
            return;
        }
        if (temp_post_data.boundary_hit_waiting_closing && pos_m >= temp_post_data.content.size())
        {
            temp_post_data.field_offset = pos_m; // = content.size()
            return;
        }
        // 挂起失效，fall through 到主扫描循环
    }

    for (; pos_m < temp_post_data.content.size(); pos_m++)
    {
        if (temp_post_data.content[pos_m] == '-')
        {
            unsigned int j = pos_m;
            j++;
            if (j < temp_post_data.content.size())
            {
                if (temp_post_data.content[j] == '-')
                {
                    j++;
                    if (j < temp_post_data.content.size())
                    {
                        // 分隔符的 '--' 前面必须是 CRLF 或整体不可见（body 开头、跨帧、大文件刷盘）。
                        // 明确有 LF 但没有 CR（dash_lf=1, dash_cr!=1，含 0 和 -1）拒绝；
                        // 明确都不是（dash_lf=0）也拒绝。
                        // 整体不可见（dash_lf=-1）时放行——第一个 boundary 就是 body 开头。
                        int dash_lf = prev_is(1, '\n');
                        int dash_cr = prev_is(2, '\r');
                        if (dash_lf == 0 || (dash_lf == 1 && dash_cr != 1))
                        {
                            continue;// 普通数据，继续扫描，后续 append 会把它并回 field_item
                        }

                        //主要是检查是否匹配或最后
                        unsigned int i = 0;
                        for (; i < temp_post_data.boundary.size();)
                        {
                            if (temp_post_data.content[j] != temp_post_data.boundary[i])
                            {
                                break;
                            }
                            j++;
                            i++;
                            if (j >= temp_post_data.content.size())
                            {
                                break;
                            }
                        }
                        if (i == temp_post_data.boundary.size())
                        {
                            temp_post_data.field_item.append(&temp_post_data.content[temp_post_data.field_offset], pos_m - temp_post_data.field_offset);

                            // 确认前面是 CRLF 才剥掉这两个字节
                            if (dash_lf == 1 && dash_cr == 1 && temp_post_data.field_item.size() > 1)
                            {
                                temp_post_data.field_item.resize(temp_post_data.field_item.size() - 2);
                            }
                            reset_uploadfile(temp_post_data);
                            post_multipart_itemcontent(temp_post_data, true);
                            temp_post_data.field_offset = j;
                            temp_post_data.field_item.clear();

                            // 挂起状态清理：新路径命中 boundary 文本后，闭合判定从头开始
                            temp_post_data.boundary_hit_waiting_closing = false;
                            temp_post_data.closing_dashes_seen = 0;

                            if (j + 1 < temp_post_data.content.size())
                            {
                                if (temp_post_data.content[j] == '-' && temp_post_data.content[j + 1] == '-')
                                {
                                    // 终止 boundary：boundary-- 完整落在同一帧
                                    temp_post_data.field_offset = j + 2;
                                    temp_post_data.multipart_closed = true;
                                }
                                else if (temp_post_data.content[j] == '\r' && temp_post_data.content[j + 1] == '\n')
                                {
                                    // 普通 part 结束：与 pre_content 路径口径一致
                                    temp_post_data.field_offset = j + 2;
                                }
                            }
                            else if (j < temp_post_data.content.size())
                            {
                                // 缓冲只剩 1 字节，可能是闭合的第一个 '-'
                                temp_post_data.boundary_hit_waiting_closing = true;
                                temp_post_data.closing_dashes_seen = (temp_post_data.content[j] == '-') ? 1 : 0;
                                temp_post_data.field_offset = j + 1;
                            }
                            else
                            {
                                temp_post_data.boundary_hit_waiting_closing = true;
                                temp_post_data.closing_dashes_seen = 0;
                                temp_post_data.field_offset = j;
                            }

                            return;
                        }
                        if (j >= temp_post_data.content.size())
                        {
                            //例外已经到头了
                            //让进入下一轮
                            temp_post_data.pre_content.append(&temp_post_data.content[pos_m], temp_post_data.content.size() - pos_m);
                            temp_post_data.field_item.append(&temp_post_data.content[temp_post_data.field_offset], pos_m - temp_post_data.field_offset);
                            temp_post_data.field_offset = temp_post_data.content.size();
                            return;
                        }
                    }
                    else
                    {
                        temp_post_data.pre_content.push_back('-');
                        temp_post_data.pre_content.push_back('-');
                        temp_post_data.field_item.append(&temp_post_data.content[temp_post_data.field_offset], pos_m - temp_post_data.field_offset);
                        temp_post_data.field_offset = temp_post_data.content.size();
                        return;
                    }
                }
            }
            else
            {
                temp_post_data.pre_content.push_back('-');
                temp_post_data.field_item.append(&temp_post_data.content[temp_post_data.field_offset], pos_m - temp_post_data.field_offset);
                temp_post_data.field_offset = temp_post_data.content.size();
                return;
            }
        }
    }
    temp_post_data.field_item.append(&temp_post_data.content[temp_post_data.field_offset], pos_m - temp_post_data.field_offset);
    temp_post_data.field_offset = pos_m;
}

void http2parse::post_data_process(HTTP2_POST_DATA_T &temp_post_data, unsigned char islast_pack)
{
#ifdef ENABLE_FASTCGI
    if (temp_post_data.peer->compress == 10)
    {
        //ready output to php
        if (temp_post_data.peer->content_length < CONST_PHP_BODY_POST_SIZE)
        {
            if (temp_post_data.peer->output.size() < temp_post_data.peer->content_length)
            {
                temp_post_data.peer->output.append(temp_post_data.content);
            }
        }
        else
        {
            error = 40172;
            return;
        }
    }
    else
#endif
    {
        if (temp_post_data.posttype == 0)
        {
            if (temp_post_data.content.size() > 0)
            {
                char first = temp_post_data.content[0];
                if (first == '-')
                {
                    // 没有 boundary 还按 multipart 解，正文里每个 "--" 都会被当成分隔符；
                    // 退回原始正文分支，body 原样落盘给业务自己读。
                    if (!temp_post_data.boundary.empty())
                    {
                        temp_post_data.posttype = 2;// multipart
                    }
                    else
                    {
                        temp_post_data.posttype = 5;// fallback: raw
                    }
                }
                else if (first == '{' || first == '[')
                {
                    temp_post_data.posttype   = 3;// json
                    temp_post_data.json_sniffed = true;// 无 CT 的猜测，非客户端声明
                }
                else if (first == '<')
                {
                    temp_post_data.posttype = 4;// xml
                }
                else
                {
                    temp_post_data.posttype = 5;// fallback: raw
                }
            }
        }

        switch (temp_post_data.posttype)
        {
        case 1:
            // x-www-form-urlencoded
            temp_post_data.peer->rawcontent.append(temp_post_data.content);
            if (temp_post_data.peer->rawcontent.size() > CONST_HTTP_JSON_POST_SIZE)
            {
                error = 40166;
                return;
            }
            if (islast_pack)
            {
                post_www_form_urlencoded(temp_post_data);
            }
            if (error > 0)
            {
                return;
            }
            break;
        case 2:
            // multipart/form-data
            // 无 boundary：匹配循环会把任意 '--' 当成分隔符，必须显式报错。
            if (temp_post_data.boundary.empty())
            {
                error = 40099;
                return;
            }
            // multipart 已闭合：终止 boundary 之后的字节都是 epilogue（RFC 2046 §5.1.1）。
            // 每帧进入本函数都会把 field_offset 重置为 0，必须在入口拦住，否则下一帧会被当成新 part 重扫。
            if (temp_post_data.multipart_closed)
            {
                temp_post_data.field_offset = temp_post_data.content.size();
                break;
            }
            temp_post_data.field_offset = 0;
            for (; temp_post_data.field_offset < temp_post_data.content.size();)
            {
                post_multipart_formdata(temp_post_data, islast_pack);
                if (error > 0)
                {
                    break;
                }
                if (temp_post_data.multipart_closed)
                {
                    // 终止 boundary 之后的字节是 epilogue，RFC 2046 §5.1.1 要求忽略
                    temp_post_data.field_offset = temp_post_data.content.size();
                    break;
                }
            }

            if (islast_pack)
            {
                reset_uploadfile(temp_post_data);
            }
            else
            {
                // 3145728（3MB）：与 h1 (http_parse.cpp) 同名分支同值，改动需两边同步。
                // 这个界远大于 part 头可能占的字节，所以跨过它时头部必定已经收全。
                if (temp_post_data.isfile && temp_post_data.field_item.size() > 3145728)
                {
                    //及时消化掉大文件中间内容，尽快保存到文件
                    if (temp_post_data.fp)
                    {
                        std::string carry = take_delim_crlf_tail(temp_post_data.field_item);
                        post_multipart_itemcontent_append(temp_post_data);
                        temp_post_data.field_item = std::move(carry);
                    }
                }
                else if (temp_post_data.field_item.size() > 3145728)
                {
                    if (!temp_post_data.isfile)
                    {
                        // 头还没被认出来就攒过了阈值：先看头部是否声明 filename，
                        // 判真才转成文件流式落盘；判否什么都不动，等正常解析。
                        std::string_view check_head = std::string_view(temp_post_data.field_item.data(),
                                                                       std::min<size_t>(temp_post_data.field_item.size(), 128));
                        if (head_is_file_part(check_head))
                        {
                            reset_uploadfile(temp_post_data);
                            std::string carry = take_delim_crlf_tail(temp_post_data.field_item);
                            post_multipart_itemcontent(temp_post_data, false);
                            if (temp_post_data.isfile)
                            {
                                temp_post_data.field_item = std::move(carry);
                            }
                            else
                            {
                                // 正式解析没认成文件，把摘掉的尾部放回，一段字节都不丢
                                temp_post_data.field_item.append(carry);
                            }
                        }
                    }
                }
            }

            if (error > 0)
            {
                return;
            }
            break;
        case 3:
            // json
            temp_post_data.peer->rawcontent.append(temp_post_data.content);
            if (temp_post_data.peer->rawcontent.size() > CONST_HTTP_JSON_POST_SIZE)
            {
                if (!temp_post_data.json_sniffed)
                {
                    error = 40170;
                    return;
                }
                // 无 CT 嗅探猜出的 JSON 超内存上限：猜错不是协议错误，降为 raw 落盘。
                // 先回退本段 append，再交给 readrawfileformdata 刷内存前缀并续写本段。
                temp_post_data.peer->json.clear();
                temp_post_data.peer->rawcontent.resize(
                    temp_post_data.peer->rawcontent.size() - temp_post_data.content.size());
                temp_post_data.json_sniffed = false;
                temp_post_data.posttype     = 5;
                readrawfileformdata(temp_post_data, islast_pack);
                return;
            }
            // 本段留在内存：照 case 5 口径逐段记 cur_length。溢出回落后
            // readrawfileformdata 以 cur_length 为已落盘前缀记账，漏记会少算文件 size。
            temp_post_data.cur_length += temp_post_data.content.size();
            if (islast_pack)
            {
                try
                {
                    temp_post_data.peer->json.from_json(temp_post_data.peer->rawcontent);
                }
                catch (...)
                {
                    // 畸形 / 超长 JSON 会抛 json_parse_error；必须就地消化，
                    // 否则异常沿协程栈上抛会丢弃甚至崩溃该流处理协程（同 HTTP/1 的 DoS 向量）。
                    // 复用 40170（HTTP/2 侧 JSON 体积错误）作为解析失败的统一出口。
                    // 出口只到这一条流：正文是不是合法 JSON 是这条流自己的事，
                    // 不是连接级协议违例，不能 GOAWAY 带走同连接上其它在途流。
                    // RST 用 PROTOCOL_ERROR(0x1)：正文不是合法 JSON 属于这条流的报文错误。
                    if (!temp_post_data.json_sniffed)
                    {
                        set_stream_error(40170, temp_post_data.stream_id, 0x1);
                        return;
                    }
                    // 无 CT 的嗅探只是启发式，猜错不 RST 流：rawcontent 已是完整原始
                    // body，按 case 5 内存分支口径收尾交还业务。cur_length 已在入口
                    // 逐段记满本段，这里不再补加；size 直接取 rawcontent.size()。
                    temp_post_data.json_sniffed = false;
                    temp_post_data.posttype     = 5;
                    temp_post_data.peer->json.clear();
                    temp_post_data.peer->files["rawcontent"].set_object();
                    temp_post_data.peer->files["rawcontent"]["size"] =
                        temp_post_data.peer->rawcontent.size();
                }
            }
            break;
        case 4:
            //xml
            temp_post_data.peer->rawcontent.append(temp_post_data.content);
            if (temp_post_data.peer->rawcontent.size() > CONST_HTTP_JSON_POST_SIZE)
            {
                error = 40171;
                return;
            }
            break;
        case 5:
        case 6:// 防御：映射表已不再产生 6，保留以防旧值/外部赋值
        case 7:// 防御：映射表已不再产生 7，保留以防旧值/外部赋值
        default:// 未来新增 media type 漏配时的兜底：走 raw，避免正文静默丢弃
            // octet-stream / binary / 未识别 media type：小 body 留内存，超阈值 spill
            if (!temp_post_data.raw_spilled &&
                temp_post_data.peer->rawcontent.size() + temp_post_data.content.size() <= CONST_HTTP_RAW_POST_SIZE)
            {
                temp_post_data.peer->rawcontent.append(temp_post_data.content);
                temp_post_data.cur_length += temp_post_data.content.size();
                if (islast_pack)
                {
                    temp_post_data.peer->files["rawcontent"].set_object();
                    temp_post_data.peer->files["rawcontent"]["size"] = temp_post_data.peer->rawcontent.size();
                }
            }
            else
            {
                readrawfileformdata(temp_post_data, islast_pack);
            }
            break;
        }
    }
}
void http2parse::readpostdata(const HTTP2_PACK_DATA_T &temp_pack_data)
{
    if ((temp_pack_data.flags & 0xF6) != 0)
    {
        //非数据部分：非法 flags 帧已到达，连接窗口仍按整帧长度记满
        consume_conn_window(temp_pack_data.length);
        error = 40042;
        return;
    }

    unsigned char last_pack    = temp_pack_data.flags & HTTP2_DATA_END_STREAM;
    unsigned int header_offset = 0, padded_length = 0;
    if ((temp_pack_data.flags & HTTP2_DATA_PADDED) > 0)
    {
        if (temp_pack_data.payload.size() == 0)
        {
            // PADDED 但无 payload：整帧已到达，连接窗口按整帧长度记满
            consume_conn_window(temp_pack_data.length);
            error = 40041;
            return;
        }
        padded_length = temp_pack_data.payload[header_offset];
        header_offset++;
    }

    unsigned int new_size_num = header_offset + padded_length;
    auto iter                 = http_data.find(temp_pack_data.stream_id);
    if (iter == http_data.end())
    {
        // 流不在 http_data 里，分两种身份，不能一律按"陌生流"处理：
        // ① 本连接从未见过的流（流 0、偶数流、或 id 大于已开过的最大流 id）：
        //    RFC 9113 §5.1 规定 idle 上收到 DATA 是连接错误 PROTOCOL_ERROR，保持 GOAWAY 行为。
        // ② 见过但已派发/结束的流：http_data 在派发时已被 extract 掉，等响应发完这条流对
        //    客户端就是 closed。此时再来 DATA 是流错误 STREAM_CLOSED，按 ① 把它 GOAWAY 掉整条
        //    连接属于误伤（h2spec 6.1.2 / 5.1.x 期望 RST_STREAM(STREAM_CLOSED)，连接关闭只是勉强放过）；
        //    而且单纯 GOAWAY 还容易被当成"连接级错误"，与 RFC 5.4.2 的"流级错误"要求不符。
        if (temp_pack_data.stream_id == 0 || (temp_pack_data.stream_id & 0x1) == 0 ||
            temp_pack_data.stream_id > max_client_stream_id)
        {
            set_conn_error(40215, 0x1);// 0x1 = PROTOCOL_ERROR
        }
        else
        {
            // 先入队 RST_STREAM，再补连接窗口，避免 closed-stream 错误先发出 WINDOW_UPDATE。
            set_stream_error(40211, temp_pack_data.stream_id, 0x5);// 0x5 = STREAM_CLOSED
            if (cleanup_stream(temp_pack_data.stream_id, true, 0x5))
            {
                consume_conn_window(temp_pack_data.length);
            }
            clear_error();
        }
        return;
    }

    if (iter->second->h2s().stream_is_dead)
    {
        set_stream_error(40211, temp_pack_data.stream_id, 0x5);// 0x5 = STREAM_CLOSED
        if (cleanup_stream(temp_pack_data.stream_id, true, 0x5))
        {
            consume_conn_window(temp_pack_data.length);
        }
        clear_error();
        return;
    }

    // 这里只覆盖响应尚未完成、流状态仍在的短暂窗口：正文丢弃，不落盘、不重复响应。
    // 不长期保留被拒流排空正文；流回收后的 DATA 按 closed-stream 分支重置，避免持续接收攻击流量。
    // 丢弃不等于可以不记账：连接级窗口的扣减与补量照正常路径走一遍，只跳过越限判定。
    // 「直接原额发 WINDOW_UPDATE」是错的——本端计数没扣就补量，等于每丢一帧就把对端的
    // 连接窗口往上顶一截，攒久了超 2^31-1，对端必须按 FLOW_CONTROL_ERROR 断连。
    // 流级窗口不碰：这条流已经答完，额度没有后续复用者。
    if (iter->second->reject_status > 0)
    {
        consume_conn_window(temp_pack_data.length);
        return;
    }

    auto post_iter = http_post_data.find(temp_pack_data.stream_id);
    if (post_iter == http_post_data.end())
    {
        // 该流还没建过 http_post_data：
        //  * 正常 POST/QUERY（HEADERS 未带 END_STREAM，isfinish=false）：首个 body DATA 到达，
        //    按 body 收集逻辑建 http_post_data。
        //  * 但 HEADERS 已带 END_STREAM（isfinish=true）说明请求体为空、客户端此侧已发完，
        //    流已进入 half-closed(remote)/closed。此时再来 DATA 是 RFC 9113 §5.1 规定的
        //    流错误 STREAM_CLOSED，绝不能当成 body 收下——否则会和已派发的请求重复响应
        //    （h2spec 6.1.2 / 5.1.x 失败），也违背了"流级错误"的语义。
        if (iter->second->isfinish)
        {
            // 先入队 RST_STREAM，再补连接窗口，保持错误帧在补量帧之前。
            set_stream_error(40211, temp_pack_data.stream_id, 0x5);// 0x5 = STREAM_CLOSED
            if (cleanup_stream(temp_pack_data.stream_id, true, 0x5))
            {
                consume_conn_window(temp_pack_data.length);
            }
            clear_error();
            return;
        }
        HTTP2_POST_DATA_T temp_p;
        temp_p.peer = iter->second;

        temp_p.stream_id = temp_pack_data.stream_id;
        // 头段已判定的 media type 同步进条目：body 收集（post_data_process）看的是
        // pd.posttype，而条目现在只在真正收 body 时才建，不再由头解析预置。
        temp_p.posttype = iter->second->posttype;
        http_post_data.insert_or_assign(temp_pack_data.stream_id, std::move(temp_p));
        post_iter = http_post_data.find(temp_pack_data.stream_id);
        if (post_iter == http_post_data.end())
        {
            error = 40024;
            return;
        }
    }

    // DATA 帧的 padding（1 字节 pad length + N 字节填充）要占 flow-control 额度，
    // 但不属于正文。若用整个 payload.size() 累加 exp_length，
    // 客户端一旦使用 PADDED，exp_length 必然大于 content-length，收尾时误报 40202。
    unsigned int content_bytes = static_cast<unsigned int>(temp_pack_data.payload.size());
    if (new_size_num > 0)
    {
        // RFC 9113 §6.1：Pad Length 字段为 0（即"带 PADDED 标志但零填充"或"只有填充、
        // 正文为空"）是合法帧，payload 恰好等于 header_offset + padded_length。
        // 用 >= 会误杀这类合法空 DATA 帧，必须严格大于才算填充越界。
        if (new_size_num > temp_pack_data.payload.size())
        {
            // padding 越界：整帧已到达，连接窗口按整帧长度记满
            consume_conn_window(temp_pack_data.length);
            error = 40206;
            return;
        }
        new_size_num = temp_pack_data.payload.size() - new_size_num;
        if (header_offset > temp_pack_data.payload.size() || new_size_num > (temp_pack_data.payload.size() - header_offset))
        {
            // padding 解析越界：整帧已到达，连接窗口按整帧长度记满
            consume_conn_window(temp_pack_data.length);
            error = 40023;
            return;
        }
        content_bytes             = new_size_num;
        post_iter->second.content = std::string_view(temp_pack_data.payload.data() + header_offset, new_size_num);
    }
    else
    {
        post_iter->second.content = std::string_view(temp_pack_data.payload.data(), temp_pack_data.payload.size());
    }

    // 正文上限的判定要用 fc_bytes 给连接窗口记账，所以这行上移到判定之前。
    unsigned int fc_bytes = temp_pack_data.length;

    post_iter->second.exp_length += content_bytes;
    if (post_iter->second.exp_length > CONST_HTTP_BODY_POST_SIZE)
    {
        // 一条流吃超了本站点的正文上限，只该停这一条流：同一连接上别的在途流
        // 不该跟着被 GOAWAY 带走。正文上限本身（CONST_HTTP_BODY_POST_SIZE）不变。
        consume_conn_window(fc_bytes);
        set_stream_error(40009, temp_pack_data.stream_id, CONST_HTTP2_STREAM_ERROR_ENHANCE_YOUR_CALM);
        return;
    }

    // 未声明 Content-Length 的 body 按 DATA 累计量判站点限额；声明过的已在头块阶段判过。
    if (!iter->second->ishas_content_length && is_body_method(iter->second->method))
    {
        unsigned int site_rc = iter->second->check_upload_limit_size(post_iter->second.exp_length);
        if (site_rc > 0)
        {
            consume_conn_window(fc_bytes);
            set_stream_error(site_rc, temp_pack_data.stream_id, CONST_HTTP2_STREAM_ERROR_ENHANCE_YOUR_CALM);
            return;
        }
    }

    // RFC 9113 §6.1（DATA）："The entire DATA frame payload is included in flow control,
    // including the Pad Length and Padding fields if present." temp_pack_data.length 正是这个口径。
    // 连接级与流级必须各自独立扣减、各自独立补量，
    // 不能用「全局计数越线」去决定该补给哪一条流。

    // RFC 9113 §6.9 / §6.9.1：两级窗口被穿透的错误归属不同，必须分开判、分开报。
    //  * 连接级窗口是整条连接共享的额度，超界是连接级 FLOW_CONTROL_ERROR，
    //    MUST 走 GOAWAY（§5.4.1）；只 RST 一条流等于放过了对整条连接的违规，
    //    h2spec 6.9.1 的连接级判定只认 GOAWAY / 断连。
    //  * 单条流的窗口超界才是流级错误（§5.4.2），RST_STREAM(FLOW_CONTROL_ERROR)
    //    作废这一条流，同连接其它在途流继续复用。
    // 窗口不够时不能截断继续——对端可以发一个超大 PADDED 帧一次穿透本端背压
    // （窗口被砍到 0 再补回，但正文已被正常处理）。
    // 先判连接级：GOAWAY 后连接立刻拆除，不必为这条流新建窗口记账条目；
    // 也不要再 consume_conn_window() 补量——刚判定对端流控违规就给它抬连接窗口，
    // 语义相反，GOAWAY 之前多发的这帧 WINDOW_UPDATE 也毫无用处。
    if (fc_bytes > conn_recv_window_num)
    {
        set_conn_error(40234, 0x3);// 0x3 = FLOW_CONTROL_ERROR（连接级 → GOAWAY）
        return;
    }

    auto *peer = iter->second.get();
    if (fc_bytes > peer->h2s().recv_window)
    {
        consume_conn_window(fc_bytes);
        set_stream_error(40210, temp_pack_data.stream_id, 0x3);
        return;
    }
    consume_conn_window(fc_bytes);
    if (peer->consume_recv_window(fc_bytes))
    {
        peer->grant_recv_window(CONST_HTTP2_LOCAL_INITIAL_WINDOW - peer->h2s().recv_window);
        peer->h2s().recv_window = CONST_HTTP2_LOCAL_INITIAL_WINDOW;
    }

    bool is_last_pack = last_pack;

    post_data_process(post_iter->second, is_last_pack);
    // content 指向 pack_data.payload，该缓冲在本帧处理完后会被 clear()；
    // 解析已完成，立即清掉成员里的短期视图，避免后续路径误用。
    post_iter->second.content = {};

    // post_data_process 内部会置 error：JSON 体积超限、from_json 抛异常（流级 RST）、
    // multipart / urlencoded 解析失败等。无论连接级还是流级，出错的流都不能再进
    // 派发队列：主循环先处理 error（GOAWAY 或 RST + cleanup_stream），这里若继续
    // isfinish=true + stream_list.emplace，等于把同一条流同时交给 RST 和业务派发，
    // 两条错误路径的收尾口径也不一致。
    if (error > 0)
    {
        return;
    }

    if (is_last_pack)
    {
        if (iter->second->ishas_content_length && post_iter->second.exp_length != iter->second->content_length)
        {
            set_stream_error(40202, temp_pack_data.stream_id, 0x1);// 0x1 = PROTOCOL_ERROR
            return;
        }

        http_post_data.erase(post_iter);
        iter->second->isfinish = true;
        stream_list.emplace(temp_pack_data.stream_id);
    }
}

void http2parse::process_pack()
{
    // RFC 9113 §6.10：头部块进行中收到非 CONTINUATION(0x09) 帧，属连接级 PROTOCOL_ERROR 必须 GOAWAY。
    // 单标志位零开销：正常分发路径仅一条 bool 比较，罕见的多流交错 pending 时可能提前断连。
    if (header_block_pending && pack_data.frame_type != 0x09)
    {
        set_conn_error(40036, 0x1);
        return;
    }

    // RFC 9113 §4.2 帧定长：长度与帧类型不匹配属于连接级错误 FRAME_SIZE_ERROR(0x6)，
    // 必须 GOAWAY；合并到分发 switch，省一次跳转表查找。
    switch (pack_data.frame_type)
    {
    case 0x00:
        // DATA（长度可变）
        // RFC 9113 §4.2.2 / §4.2.3：帧 payload 不得超过本端愿意接受的最大帧大小。
        // 本实现不主动下发 SETTINGS_MAX_FRAME_SIZE，按 RFC 默认上限 2^14 = 16384 执行
        // （不能用 setting_data.max_frame_size——它会被对端 SETTINGS 覆盖成对端上限，
        // 那样对端就能把我们的接受上限抬高成 DoS 入口）。超界属连接级 FRAME_SIZE_ERROR。
        if (pack_data.length > 16384)
        {
            set_conn_error(40050, 0x6);
            return;
        }
        readpostdata(pack_data);
        break;
    case 0x01:
        // HEADERS（长度可变）
        // 同上：帧 payload 不得超过本端接受上限（默认 16384），否则连接级 FRAME_SIZE_ERROR。
        if (pack_data.length > 16384)
        {
            set_conn_error(40051, 0x6);
            return;
        }
        readheaders(pack_data);
        break;
    case 0x02:// PRIORITY 固定 5 字节
        // RFC 9113 §6.3：PRIORITY 必须关联一条流，stream_id 为 0 是连接级 PROTOCOL_ERROR。
        if (pack_data.stream_id == 0)
        {
            set_conn_error(40047, 0x1);
            return;
        }
        if (pack_data.length != 5)
        {
            set_conn_error(40030, 0x6);
            return;
        }
        readpriority(pack_data);
        break;
    case 0x03:// RST_STREAM 固定 4 字节
        if (pack_data.length != 4)
        {
            set_conn_error(40031, 0x6);
            return;
        }
        readrst_stream(pack_data);
        break;
    case 0x04:// SETTINGS 长度须为 6 的倍数
        // RFC 9113 §6.5.1：SETTINGS 只作用于连接，stream_id 非 0 是连接级 PROTOCOL_ERROR。
        if (pack_data.stream_id != 0)
        {
            set_conn_error(40048, 0x1);
            return;
        }
        if (pack_data.length % 6 != 0)
        {
            set_conn_error(40032, 0x6);
            return;
        }
        readsetting(pack_data);
        break;
    case 0x05:
        error = 40016;
        return;
    case 0x06:// PING 固定 8 字节
        // RFC 9113 §6.7：PING 不关联任何流，stream_id 非 0 是连接级 PROTOCOL_ERROR。
        if (pack_data.stream_id != 0)
        {
            set_conn_error(40049, 0x1);
            return;
        }
        if (pack_data.length != 8)
        {
            set_conn_error(40033, 0x6);
            return;
        }
        readping(pack_data);
        break;
    case 0x07:
        // GOAWAY（长度可变）
        readgoaway(pack_data);
        break;
    case 0x08:// WINDOW_UPDATE 固定 4 字节
        if (pack_data.length != 4)
        {
            set_conn_error(40034, 0x6);
            return;
        }
        readwinupdate(pack_data);
        break;
    case 0x09:
        // CONTINUATION（长度可变）
        readheaders(pack_data);
        break;
    default:
        // RFC 9113 §4.1：未知帧类型必须忽略。
        break;
    }
}

void http2parse::read_pack_data(const unsigned char *buffer, unsigned int buffersize)
{
    if (pack_data.length == 0)
    {
        // 帧头不足 9 字节：把「还缺的字节」攒进 subpad。
        // 不能把本包剩余字节无条件塞进 subpad 而不看它已有多少：
        // 客户端按 1 字节/包发送时 subpad 会无上限增长；一旦 subpad > 9，
        // 下面只解析前 9 字节、多出来的字节被静默丢弃，后续帧头/载荷整体错位。
        if ((readoffset + 9) > buffersize && pack_data.subpad.size() < 9)
        {
            unsigned int need = static_cast<unsigned int>(9 - pack_data.subpad.size());
            for (; readoffset < buffersize && need > 0; readoffset++, need--)
            {
                pack_data.subpad.push_back(buffer[readoffset]);
            }
            if (pack_data.subpad.size() < 9)
            {
                // 帧头还没凑齐，等下一次读
                return;
            }
        }

        unsigned int j = 0;

        if (pack_data.subpad.size() > 0)
        {
            j = pack_data.subpad.size();
            for (; j < 9; j++)
            {
                // 读之前先判边界：正常流程到不了这里（截断已由上方攒包逻辑拦住），
                // 仅作后续重构改坏攒包逻辑时的保险
                // Check before reading: unreachable in normal flow (truncation is
                // handled above), kept as a guard against future refactor breaks.
                if (readoffset >= buffersize)
                {
                    error = 40005;
                    return;
                }
                pack_data.subpad.push_back(buffer[readoffset]);
                readoffset++;
            }
            j                = 0;
            pack_data.length = (unsigned char)pack_data.subpad[j++];
            pack_data.length = (pack_data.length << 8) | (unsigned char)pack_data.subpad[j++];
            pack_data.length = (pack_data.length << 8) | (unsigned char)pack_data.subpad[j++];

            pack_data.frame_type = pack_data.subpad[j++];
            pack_data.flags      = pack_data.subpad[j++];

            // RFC 9113 §4.1：最高位是保留位，接收方必须忽略。
            pack_data.stream_id = pack_data.subpad[j++] & 0x7F;
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)pack_data.subpad[j++];
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)pack_data.subpad[j++];
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)pack_data.subpad[j++];
            j                   = readoffset;
        }
        else
        {
            j = readoffset;
            if ((j + 5) > buffersize)
            {
                error = 40003;
                return;
            }

            pack_data.length = buffer[j++];
            pack_data.length = (pack_data.length << 8) | (unsigned char)buffer[j++];
            pack_data.length = (pack_data.length << 8) | (unsigned char)buffer[j++];

            pack_data.frame_type = buffer[j++];
            pack_data.flags      = buffer[j++];

            // RFC 9113 §4.1：最高位是保留位，接收方必须忽略。
            if ((j + 4) > buffersize)
            {
                error = 40004;
                return;
            }

            pack_data.stream_id = buffer[j++] & 0x7F;
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)buffer[j++];
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)buffer[j++];
            pack_data.stream_id = (pack_data.stream_id << 8) | (unsigned char)buffer[j++];
        }

        // 任何帧（含 DATA）按帧头声明的 length 当场拒绝，不必等 payload 逐字节灌满。
        // 帧类型与长度不匹配属连接级 FRAME_SIZE_ERROR(0x6)，不是 PROTOCOL_ERROR——
        // 对端按协议违例处理会重试，方向就错了。
        // 本端从不广告 SETTINGS_MAX_FRAME_SIZE，对端合法的单帧上限就是 RFC 默认 16384；
        // 正文总量另有 CONST_HTTP_BODY_POST_SIZE 在流控层管，与这道帧头闸门无关。
        // 将来若广告 MAX_FRAME_SIZE，这里的界要同步换成广告值。
        if (pack_data.length > CONST_HTTP_HEADER_BODY_SIZE)
        {
            set_conn_error(40001, 0x6);
            readoffset = buffersize;
            return;
        }

        for (; j < buffersize; j++)
        {
            if (pack_data.payload.size() < pack_data.length)
            {
                pack_data.payload.push_back(buffer[j]);
            }
            else
            {
                break;
            }
        }
        readoffset = j;
    }
    else
    {
        unsigned int j = readoffset;
        for (; j < buffersize; j++)
        {
            if (pack_data.payload.size() < pack_data.length)
            {
                pack_data.payload.push_back(buffer[j]);
            }
            else
            {
                break;
            }
        }
        readoffset = j;
    }

    // 帧长度已在上面按帧头声明的 length 验过一轮，这里的 payload 不可能超过它，
    // 不再重复检查一次。

    if (pack_data.payload.size() >= pack_data.length)
    {
        //每次收完整的包
        process_pack();
        pack_data.length     = 0;
        pack_data.frame_type = 0;
        pack_data.flags      = 0;
        pack_data.stream_id  = 0;
        pack_data.payload.clear();
        pack_data.subpad.clear();
    }
}

unsigned int http2parse::process(const unsigned char *buffer, unsigned int buffersize)
{
    if (error > 0)
    {
        return 0;
    }
    readoffset = 0;
    for (; readoffset < buffersize;)
    {
        read_pack_data(buffer, buffersize);
        if (error > 0)
        {
            break;
        }
    }
    // 出错时停在坏帧末尾：其后已读进来的帧要靠这个返回值交给调用方续着解
    return readoffset;
}

http2parse::~http2parse()
{
    // 连接关闭时，本连接池里残留的 idle peer 交回全局池。
    // clear() 释放每个 shared_ptr 时触发 acquire_peer 的回收 deleter：
    // reset_for_reuse + 回全局池，池满则销毁——与 h1/rpc 走的是同一条回收路径。
    // 析构天然在最后一个 post(strand_, release_peer_to_pool) 执行完后才触发——
    // 每个 post lambda 都按值捕获 shared_ptr<http2parse>，把引用计数撑到 lambda 跑完。
    // 所以能进到这里的 idle peer 都已经过 release_peer_to_pool → reset_for_reuse，
    // socket_session/issend/isclose 全清了，不会吊着连接。
    // 先清在途流的 peer 强引用，再还池：http_data / http_post_data 持着 shared_ptr 时，
    // idle 归还 deleter 看到的不是最后一个持有者，回池路径整体空转，peer 被吊到
    // 成员析构才销毁。正常收尾（cleanup_stream）已把两张表摘空，这里只兜半途夭折的流。
    http_post_data.clear();
    http_data.clear();
    peer_pool.idle.clear();
}

std::shared_ptr<httppeer> http2parse::acquire_peer_from_pool()
{
    peer_pool.acquire_total++;
    if (!peer_pool.idle.empty())
    {
        auto p = std::move(peer_pool.idle.back());
        peer_pool.idle.pop_back();
        // pool_returned 表示「此刻停在池里」，不是对象的永久属性：归还点在 reset_for_reuse
        // 之后才置真，取出时必须清掉，否则本流的归还被身份闸门挡掉，peer 在控制帧还挂在
        // 链表上时就被销毁，尾部若干 DATA 帧静默丢失（无 RST、无 GOAWAY）。
        p->h2s().pool_returned = false;
        return p;
    }
    // 本连接池空了，兜底走全局 acquire_peer。返回的 shared_ptr 自带回收 deleter，
    // 之后无论经本连接池 release 还是被丢弃，最终都走 deleter 决定回池还是销毁。
    return httpserver::acquire_peer(peer_session->ioc_index);
}

void http2parse::release_peer_to_pool(unsigned int sid, std::shared_ptr<httppeer> p)
{
    // 归还点有两个：发送环出队点与响应协程末尾（入队即移交后二者可能都跑到）。
    // 重复归还等于把同一个 peer 插两次进 idle，下一条流就会和旧流共用一个对象，
    // 所以在这里按身份挡一次：已交回池子（pool_returned）或 stream_id 已被
    // reset_for_reuse 归零/改成新流的 id，说明本次移交的已经不是这条流的持有者。
    if (p->h2s().pool_returned || p->stream_id != sid)
    {
        DEBUG_LOG("http2 release skipped stream %u peer %u", sid, p->stream_id);
        return;
    }
    bool control_cleanup_pending = p->h2s().control_cleanup_pending;
    if (!control_cleanup_pending && p->socket_session &&
        p->h2s().control_frames_pending.load(std::memory_order_acquire) != 0)
    {
        control_cleanup_pending = true;
        p->h2s().control_cleanup_pending = true;
        ++p->socket_session->http2_control_cleanup_count;
        p->socket_session->wake_ring_consumer();
    }
    // 复用现有强索引持有 peer，直到发送协程写完该 sid 的控制帧残留。
    if (control_cleanup_pending)
    {
        http_data_weak.erase(sid);
        http_data[sid] = p;
    }
    else
        http_data_weak.erase(sid);

    // 2) 禁止入池检查——reset_for_reuse 里没有这些检查，必须在这里前置。
    //    置 no_repool 后出作用域销毁：deleter 见真只销毁、不回全局池，
    //    防止在途定时器/fastcgi 回调的残留状态被新请求继承。
    if (p->socket_session && p->h2s().send_queued && !p->h2s().in_batch &&
        !p->h2s().refill_pending && !p->h2s().refill_running)
        p->socket_session->http2_complete_active_peer(p, false);
    // 间隔任务的登记表握着这条连接的 peer 的强引用，之后还会在业务池线程上拿它跑任务体；
    // 回池等于把同一个对象交给新流，任务就在别的请求上跑了。判据是连接级的
    // client_session::timeloop_pinned（登记时 +1、entry 析构时 -1），不再读 peer 上的调度字段——
    // 那些字段已经整组搬进 timeloop_entry_t，peer 上一个都不留。
    // 代价是过度 pin：这条连接上任一登记中的任务会让它所有 peer 用完即销毁，但任务本就与连接同生死。
    // 原来的另一半判据 timeloop_inflight 不必再单列：登记还在就等于 pinned，在不在跑不影响结论。
    if (p->socket_session && p->socket_session->timeloop_pinned.load() != 0)
    {

        peer_pool.discard_total++;
        p->no_repool = true;
        // 补读作业在线程池里拿着裸 FILE*，h2file 只能在 refill_running 结束后由 peer 析构关掉。
        if (!p->h2s().refill_running)
            p->h2file.reset();
        return;
    }
    // user_code_handler_call 是 fastcgi 回调队列，不能让新请求继承。
    // release 时机在协程跑完之后，队列此时应已为空——还非空说明 handler 还在跑。
    if (!p->user_code_handler_call.empty())
    {
        peer_pool.discard_total++;
        p->no_repool = true;
        if (!p->h2s().refill_running)
            p->h2file.reset();
        return;
    }

    if (p->h2s().send_queued || p->h2s().in_batch || p->h2s().refill_pending ||
        p->h2s().refill_running ||
        p->h2s().rst_pending)
    {
        peer_pool.discard_total++;
        p->no_repool = true;
        return;
    }
    if (control_cleanup_pending) return;
    // 3) reset_for_reuse——清 socket_session 等所有应清零字段
    p->reset_for_reuse();

    // 4) 本连接池上限——满则出作用域，deleter 把它转交全局池兜底
    if (peer_pool.idle.size() >= CONST_HTTP2_PEER_POOL_MAX)
    {
        peer_pool.discard_total++;
        return;
    }
    peer_pool.release_total++;
    p->h2s().pool_returned = true;
    peer_pool.idle.push_back(std::move(p));
}
}// namespace http
