#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <memory>
#include <string_view>
#include <regex>
#include "httppeer.h"
#include "client_session.h"
#include "httphook.h"
#include "serverconfig.h"
#include "datetime.h"
#include "orm.h"

namespace
{
// 列宽按表定义裁剪，超长截断不报错
std::string clip_str(std::string_view in, std::size_t max)
{
    if (in.size() <= max)
        return std::string(in);
    return std::string(in.substr(0, max));
}

// URL decode：referer 里的关键词常被 percent-encode
std::string url_decode(std::string_view in)
{
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); i++)
    {
        char c = in[i];
        if (c == '%' && i + 2 < in.size())
        {
            auto hexval = [](char h) -> int
            {
                if (h >= '0' && h <= '9') return h - '0';
                if (h >= 'a' && h <= 'f') return h - 'a' + 10;
                if (h >= 'A' && h <= 'F') return h - 'A' + 10;
                return -1;
            };
            int hi = hexval(in[i + 1]);
            int lo = hexval(in[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out.push_back(static_cast<char>(hi * 16 + lo));
                i += 2;
                continue;
            }
        }
        else if (c == '+')
        {
            out.push_back(' ');
            continue;
        }
        out.push_back(c);
    }
    return out;
}

// 从 query string 里取参数值（未 decode）
std::string_view query_param(std::string_view query, std::string_view key)
{
    std::size_t pos = 0;
    while (pos < query.size())
    {
        std::size_t amp = query.find('&', pos);
        if (amp == std::string_view::npos)
            amp = query.size();
        std::string_view kv = query.substr(pos, amp - pos);
        std::size_t eq     = kv.find('=');
        if (eq != std::string_view::npos && kv.substr(0, eq) == key)
            return kv.substr(eq + 1);
        pos = amp + 1;
    }
    return {};
}

// 从 referer 解析搜索引擎来源 + 关键词
// 命中：hostsource=搜索引擎 host，keywords=搜索词；未命中：都空
void parse_search_referer(std::string_view referer, std::string &hostsource, std::string &keywords)
{
    hostsource.clear();
    keywords.clear();
    if (referer.empty())
        return;

    // 拆出协议+host+query
    static const std::regex url_re(R"(^https?://([^/?#]+)([^?#]*)?(\?([^#]*))?)", std::regex::icase);
    std::match_results<std::string_view::iterator> m;
    if (!std::regex_match(referer.begin(), referer.end(), m, url_re))
        return;

    std::string host = m[1].str();
    std::string qs   = m[4].str();

    // host 命中规则：(host 正则, 关键词参数名)
    static const std::pair<std::regex, const char *> engines[] = {
        {std::regex(R"(^(www\.)?baidu\.com$)", std::regex::icase), "wd"},
        {std::regex(R"(^(www\.)?baidu\.com\.cn$)", std::regex::icase), "wd"},
        {std::regex(R"(^(www\.)?google\.[a-z.]+$)", std::regex::icase), "q"},
        {std::regex(R"(^([\w-]+\.)*bing\.com$)", std::regex::icase), "q"},
        {std::regex(R"(^(www\.)?sogou\.com$)", std::regex::icase), "query"},
        {std::regex(R"(^(www\.)?so\.com$)", std::regex::icase), "q"},
        {std::regex(R"(^(www\.)?so\.360\.cn$)", std::regex::icase), "q"},
        {std::regex(R"(^(www\.)?yandex\.[a-z.]+$)", std::regex::icase), "text"},
    };

    for (auto &[host_re, key] : engines)
    {
        if (std::regex_match(host.begin(), host.end(), host_re))
        {
            std::string_view kw = query_param(qs, key);
            if (!kw.empty())
            {
                hostsource = std::string(host);
                keywords   = url_decode(kw);
                return;
            }
        }
    }
}
}// namespace

namespace http
{
asio::awaitable<void> hook_host_log(std::shared_ptr<httppeer> peer, std::string_view host, unsigned int host_index)
{
    // 调用方（server.cpp h1/h2 挂接点）已做过双开关判断，这里直接落库。
    // HTTPv：h2 peer 上过 hpack 解码器才会置 h2_method_seen，h1 恒 false。
    unsigned char httpv = peer->h2_method_seen ? 2 : 1;

    orm::cms::Sitelog log;
    auto &d = log.data;

    d.logid        = 0;// 自增，async_insert 看到 0 会绑 NULL
    d.userid       = static_cast<unsigned int>(getserversysconfig().sitehostinfos[host_index].siteid);// siteid → userid
    d.memberid     = 0;
    d.ipport       = peer->client_port;
    d.httpv        = httpv;
    d.seqnum       = 0;
    d.ipaddress    = clip_str(peer->client_ip, 60);
    d.visittime    = (peer->socket_session != nullptr) ? peer->socket_session->time_begin : timeid();
    d.dateid       = 0;
    d.useragent    = clip_str(peer->header["user-agent"], 512);
    d.referer      = clip_str(peer->header["referer"], 512);
    d.cururl       = clip_str(peer->url, 512);
    d.hostname     = clip_str(peer->host, 60);

    // 搜索引擎解析：命中把 hostsource=搜索引擎 host，keywords=搜索词
    parse_search_referer(d.referer, d.hostsource, d.keywords);
    d.hostsource = clip_str(d.hostsource, 60);
    d.keywords   = clip_str(d.keywords, 128);

    d.derefererurl = "";
    d.deurl        = "";

    try
    {
        auto [effect, lastid] = co_await log.async_exec_insert();
        if (effect == static_cast<unsigned int>(-1))
        {
            // 写库失败静默降级：DEBUG_LOG 一行，主请求不受影响
            DEBUG_LOG("host_log async_insert fail: %s", log.error_msg.c_str());
        }
    }
    catch (const std::exception &e)
    {
        // co_spawn(detached) 模式下异常会被吞掉，这里兜底记一行
        DEBUG_LOG("host_log async_insert exception: %s", e.what());
    }
    co_return;
}
}// namespace http
