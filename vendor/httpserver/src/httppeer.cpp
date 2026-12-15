/**
 *  @copyright copyright 2022, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file httppeer.cpp
 *  @date 2022-11-12
 *
 *  http client peer file
 *
 *
 */
#include <cassert>
#include <cctype>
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
#include <concepts>
#include <string_view>
#include <type_traits>
#include <vector>
#include <cmath>
#include <thread>
#include <chrono>
#include "pz_fileio.h"

#ifdef WIN32
#define stat _stat
// Windows CRT 没有 POSIX S_ISREG 宏，用等价的 _S_IFREG 掩码定义
#ifndef S_ISREG
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#endif
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif
#include "cost_define.h"
#include "request.h"
#include "datetime.h"
#include "session_id.h"
#include "client_session.h"
#include "viewso_param.h"
#include "httppeer.h"
#include "timeloop_entry.h"
#include "router.h"
#include "serverconfig.h"
#include "server.h"
#include "http2_frame.h"
#include "http2_huffman.h"
#include "terminal_color.h"

#ifdef ENABLE_VIEWSO
#include "loadviewso.h"
#include "http_so_common_api.h"
#endif
#include "viewmethold_reg.h"
#include "debug_log.h"
#include "server_localvar.h"
#include "pzcache.h"
#include "func.h"

namespace http
{

// — v6 router —
std::vector<reg_methold_mid_t> _handlers;
std::vector<SiteSlot> _slots;
std::map<unsigned int, std::vector<std::string>> _urlpath_map;
std::map<std::string, unsigned int> _site_to_slot;
unsigned int _route_reg_dropped = 0;
unsigned int _route_reg_dup     = 0;

// — v6 helper —
// router 自己分配 slot_id，serverconfig 只管 host_toint（真实请求域名 → host_index）
// 初始化顺序：init_path() 先读 conf → router_init_sites() 再分配 slot
// alias_domain 语义：多个真实域名（mainhost）统一归属到一个注册标识，不受域名影响
// 因此 slot_id 按 alias_domain（有就用 alias_domain，没就用 mainhost）做唯一分组分配
void router_init_sites()
{
    auto &cfg = getserversysconfig();

    // 0 号 slot 固定是全局兜底
    _site_to_slot.clear();
    _site_to_slot[""]  = 0;
    _site_to_slot["*"] = 0;

    // 先收集所有 "site key"（alias_domain 优先，没有用 mainhost）
    // 按出现顺序去重，第一个 key 固定 slot 1
    std::vector<std::string> unique_keys;
    unique_keys.reserve(cfg.sitehostinfos.size());
    for (auto const &info : cfg.sitehostinfos)
    {
        std::string key = info.alias_domain.empty() ? info.mainhost : info.alias_domain;
        if (key.empty())
            continue;
        if (_site_to_slot.find(key) == _site_to_slot.end())
        {
            unsigned int slot  = unique_keys.size() + 1;// 从 1 开始，0 留给全局
            _site_to_slot[key] = slot;
            unique_keys.push_back(key);
        }
    }

    _slots.resize(unique_keys.size() + 1);// slot 0 (global) + unique_keys

    // 把 slot_id 写回每个 host_index 对应的 sitehostinfo
    for (unsigned int i = 0; i < cfg.sitehostinfos.size(); ++i)
    {
        auto const &info             = cfg.sitehostinfos[i];
        std::string key              = info.alias_domain.empty() ? info.mainhost : info.alias_domain;
        auto it                      = _site_to_slot.find(key);
        cfg.sitehostinfos[i].slot_id = (it != _site_to_slot.end()) ? it->second : 0;
    }
}

// 未知 site 返回 -1，由 reg_add 决定丢弃：静默落进 slot 0 会把只有某个站点配的
// 路由暴露给所有 vhost，还会顶掉同名全局路由
int site_to_slot(const std::string &site)
{
    if (site.empty())
        return 0;
    auto it = _site_to_slot.find(site);
    if (it != _site_to_slot.end())
        return static_cast<int>(it->second);
    return -1;
}

// 注册表的键一律以 '/' 开头。@urlpath 生成口已经强制前置（autopickmethod.cpp 的二次规范化），
// 手写 REG_* 口没有；而 URL 面查表按原样匹配、不给请求路径补斜杠（见 router::lookup_exact 的注释），
// 所以漏一个斜杠的那条注册打不到，只会静默 404。两个入口（reg_add 写表、reg_urlpath 按键回查）
// 必须走同一个规范化，否则混着写的时候参数名表会挂不上。
// 空串原样留着：请求 "/" 组装出的 urlpath 就是空串，注册 "" 是给站点根用的。
static std::string norm_route_key(const std::string &path)
{
    if (path.empty() || path[0] == '/')
        return path;
    return "/" + path;
}

unsigned int reg_add(const std::string &site, const std::string &path, reg_methold_mid_t &&entry)
{
    std::string key = norm_route_key(path);
    int slot        = site_to_slot(site);
    if (slot < 0 || static_cast<size_t>(slot) >= _slots.size())
    {
        ++_route_reg_dropped;
        // stderr 而不是 DEBUG_LOG：这条是「你 conf 里没有这个站点段」的部署诊断，
        // Release 也要看得见，且 stdout 重定向到文件时是块缓冲，启动期这几行会压在缓冲区里
        fprintf(stderr, "[ROUTE-WARN] reg site not in conf, route dropped:site=%s path=%s\n", site.c_str(), key.c_str());
        return (unsigned int)-1;
    }
    unsigned int idx = (unsigned int)_handlers.size();
    auto &tbl        = _slots[static_cast<size_t>(slot)].path_map;
    auto ins         = tbl.emplace(key, idx);
    if (!ins.second)
    {
        // 重名：先 emplace 探测、失败就不 push —— 这样不会产生「挂在 _handlers 里却没任何
        // path_map 指向」的孤儿 entry（handler 数 > 注册路由数，排查时误读为「有路由没挂上」）。
        ++_route_reg_dup;
        fprintf(stderr, "[ROUTE-WARN] duplicate route name kept first:slot=%d path=%s\n", slot, key.c_str());
        return ins.first->second;
    }
    _handlers.push_back(std::move(entry));
    _handlers.back().registered_path = key;
    return idx;
}

// 同名路径的重复注册只留下第一条 handler（见 reg_add），但两条注解的参数名表都会走到这里：
// 后一份属于被丢弃的那条注解，覆盖进去就让存活的 handler 按错名字填参，所以只认第一次
static void set_urlpath_once(unsigned int idx, std::vector<std::string> &&names, const std::string &site, const std::string &path)
{
    auto ins = _urlpath_map.emplace(idx, std::move(names));
    if (!ins.second)
    {
        fprintf(stderr, "[ROUTE-WARN] duplicate urlpath name table kept first:idx=%u site=%s path=%s\n", idx, site.c_str(), path.c_str());
    }
}

void reg_urlpath(unsigned int idx, std::vector<std::string> names)
{
    if (names.empty())
        return;
    set_urlpath_once(idx, std::move(names), "", "");
}
void reg_urlpath(const std::string &site, const std::string &path, std::vector<std::string> names)
{
    if (names.empty())
        return;
    // 与 reg_add 同一个规范化：这里按 path 文本回查刚写进去的键，两边拼写不一致就静默挂不上参数名表
    std::string key = norm_route_key(path);
    int slot        = site_to_slot(site);
    if (slot < 0 || static_cast<size_t>(slot) >= _slots.size())
        return;// reg_add 已为这条报过警

    auto &tbl = _slots[static_cast<size_t>(slot)].path_map;
    auto it   = tbl.find(key);
    if (it == tbl.end() && slot != 0)
    {
        auto &global = _slots[0].path_map;
        auto git     = global.find(key);
        if (git != global.end())
            set_urlpath_once(git->second, std::move(names), site, key);
        return;
    }
    if (it != tbl.end())
        set_urlpath_once(it->second, std::move(names), site, key);
}
void make_404_content(std::shared_ptr<httppeer> peer)
{
    peer->output = "<h3>404 Not Found</h3>";
    peer->output.append("<hr /><p>File: " + peer->urlpath + " </p>");
    peer->status(404);
    peer->type("text/html; charset=utf-8");
}
void httppeer::clear_timeloop_task()
{
    // 先摘认领旗再清间隔：worker 弹出这条时看认领旗，置 0 就连已入队的那一拍也不跑了；
    // interval 归 0 让下一秒的 tick 把这条从表里擦掉、放开对 peer 的强引用（entry 析构顺带
    // 放开本连接的 timeloop_pinned）。调度状态在登记项上，按 peer 找回自己那一条。
    httpserver &app = get_server_app();
    std::lock_guard<std::mutex> clientlooptasks_lk(app.clientlooptasks_mutex);
    for (auto &task : app.clientlooptasks)
    {
        if (task->peer.get() != this)
        {
            continue;
        }
        task->armed.store(0);
        task->interval.store(0);
    }
}
unsigned int httppeer::get_timeloop_count()
{
    httpserver &app = get_server_app();
    std::lock_guard<std::mutex> clientlooptasks_lk(app.clientlooptasks_mutex);
    for (auto &task : app.clientlooptasks)
    {
        if (task->peer.get() == this)
        {
            return task->count.load();
        }
    }
    return 0;
}
void httppeer::add_timeloop_count(unsigned int a)
{
    httpserver &app = get_server_app();
    std::lock_guard<std::mutex> clientlooptasks_lk(app.clientlooptasks_mutex);
    for (auto &task : app.clientlooptasks)
    {
        if (task->peer.get() != this)
        {
            continue;
        }
        // a == 0 表示业务自己收尾：count 归 0 后下一秒的 tick 就把这条摘掉。
        if (a == 0)
        {
            task->count.store(0);
        }
        else
        {
            task->count.fetch_add(1);
        }
    }
}
unsigned char httppeer::add_timeloop_task(const std::string &path_method, unsigned int count_id)
{
    if (!socket_session)
    {
        // 任务的生命周期跟着连接走（tick 靠登记时那条 client_session 判生死），连接都还没绑上就
        // 没有可以挂的东西：登记不了，也比建出一条永远没人摘的entry。
        DEBUG_LOG("timeloop enqueue skipped, no socket_session");
        return 0;
    }
    std::string temptaskhash = path_method;
    temptaskhash.append(url);
    std::size_t temp_name_id = std::hash<std::string>{}(temptaskhash);

    httpserver &app = get_server_app();
    // 出锁再放：erase 掉的 entry 要是正好握着最后一份 peer 强引用，析构（deleter 里的
    // reset_for_reuse + peer_pool 槽锁、协程帧回收）就不能在 clientlooptasks_mutex 里跑。
    std::vector<std::shared_ptr<timeloop_entry_t>> replaced;
    bool isintask = false;
    {
        std::lock_guard<std::mutex> clientlooptasks_lk(app.clientlooptasks_mutex);
        // 冲突先判、后动手：别的连接已经握着同一条任务（同 taskname + 同 url）时，这次登记不成立。
        // 这一步必须排在摘旧 entry 前面——旧写法一边扫一边摘，撞上冲突时旧任务已删、新任务又没入表，
        // 这条 peer 反而一条任务都不剩，函数还回"已登记"。
        for (auto &task : app.clientlooptasks)
        {
            if (task->id == temp_name_id && task->peer.get() != this)
            {
                isintask = true;
                break;
            }
        }
        if (!isintask)
        {
            // 一个 peer 只留一条任务：改登记就整条换掉，跟过去"peer 上只有一组调度字段"的语义一致。
            // 旧写法在同一条 peer 上二次登记会留下两条 entry 共用一份 peer 字段，早那条于是拿着新任务名
            // 去查表——这里换成整条替换，不留那种串味。同 id 但握在自己手上也照样换（刷新间隔），
            // 所以上面只挡别人握着的那条。
            for (auto iter = app.clientlooptasks.begin(); iter != app.clientlooptasks.end();)
            {
                if ((*iter)->peer.get() == this)
                {
                    replaced.push_back(*iter);
                    iter = app.clientlooptasks.erase(iter);
                }
                else
                {
                    ++iter;
                }
            }
            auto task = std::make_shared<timeloop_entry_t>();
            task->id = temp_name_id;
            task->peer = shared_from_this();
            // 连接快照：tick 判生死用它，不去读 peer->socket_session——那个成员由会话 strand 写。
            task->sess = socket_session;
            // 任务名不写进 pathinfos：那是解析器每个请求重填的路由段表（见头文件里的说明）
            task->taskname = path_method;
            // 站点快照：池线程查表用这一份，不再读每请求重填的 peer->host_index（见头文件说明）
            task->slot = host_index;
            task->interval.store(count_id);
            task->count.store(1);
            task->armed.store(1);
            // 加计数与入表同步：HTTP/2 的 release_peer_to_pool 按这条连接的计数禁池。
            task->pinned_held = true;
            socket_session->timeloop_pinned.fetch_add(1, std::memory_order_relaxed);
            app.clientlooptasks.push_back(task);
        }
    }
    if (isintask)
    {
        // 同一条任务已由别的连接登记在跑：本 peer 的旧登记原样保留，没换成新名字就是这次冲突的代价。
        DEBUG_LOG("timeloop task already registered:%s", path_method.c_str());
        return 0;
    }
    app.websocketcondition.notify_one();
    DEBUG_LOG("timeloop task queued:%s every:%u", path_method.c_str(), count_id);
    return 1;
}
void httppeer::send(const std::string &a)
{
    if (httpv == 2)
    {
        return;
    }
    if (socket_session)
    {
        socket_session->send_writer(a);
    }
}
void httppeer::flush_out()
{
    // current empty chunk out
    send_header["Transfer-Encoding"] = "chunked";
    ischunked                        = true;
    if (httpv == 2)
    {
        return;
    }
    if (socket_session)
    {
        return;
    }
}
void httppeer::parse_session_file(const std::string &sessionfile)
{
    std::string root_path, temp_session_file;
    server_loaclvar &localvar = get_server_global_var();
    root_path                 = localvar.temp_path;
    if (root_path.size() > 0 && root_path.back() != '/')
    {
        root_path.push_back('/');
    }
    //sessionfile.append("_sess");
    for (unsigned int i = 0; i < sessionfile.size(); i++)
    {
        if (sessionfile[i] > 0x2F && sessionfile[i] < 0x3A)
        {
            root_path.push_back(sessionfile[i]);
        }
        else if (sessionfile[i] > 0x40 && sessionfile[i] < 0x5B)
        {
            root_path.push_back(sessionfile[i]);
        }
        else if (sessionfile[i] > 0x60 && sessionfile[i] < 0x7B)
        {
            root_path.push_back(sessionfile[i]);
        }
        else if (sessionfile[i] == '-')
        {
            root_path.push_back(sessionfile[i]);
        }
        else if (sessionfile[i] == '_')
        {
            root_path.push_back(sessionfile[i]);
        }
    }
    //root_path.append(sessionfile);
    root_path.append("_sess");

    struct stat sessfileinfo;
    unsigned long long tempsesstime = 0;
    unsigned long long vistsesstime = 0;
    memset(&sessfileinfo, 0, sizeof(sessfileinfo));
    if (stat(root_path.c_str(), &sessfileinfo) == 0)
    {
        if (sessfileinfo.st_mode & S_IFREG)
        {
            tempsesstime = sessfileinfo.st_mtime;
            vistsesstime = sessfileinfo.st_atime;
        }
    }

    unsigned long long reseetime = timeid();

    if (reseetime > (vistsesstime + 5400))
    {
        temp_session_file = cookie.get(COOKIE_SESSION_NAME);
        // cookie.set(COOKIE_SESSION_NAME, sessionfile, 7200, "/", host);
        // send_cookie.set(COOKIE_SESSION_NAME, sessionfile, 7200, "/", host);
        set_cookie(COOKIE_SESSION_NAME, temp_session_file, 30000, host, "/", false, true, session_samesite());
    }

    if (tempsesstime > 0 && tempsesstime == sessionfile_time)
    {
        return;
    }
    // 读端同样防符号链接 + O_CLOEXEC
    // Read side also blocks symlinks and closes on exec.
#ifdef _WIN32
    fd_handle fd(pz_fd_open(root_path.c_str(), O_RDONLY | PZ_O_BINARY));
#else
    fd_handle fd(pz_fd_open(root_path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | PZ_O_BINARY));
#endif
    if (!fd)
    {
        return;
    }

#ifdef _WIN32
    // 抢不到锁就本次不读, sessionfile_time 不推进, 下一次请求重试
    auto native_handle = (HANDLE)_get_osfhandle(fd);
    if (!LockFile(native_handle, 0, 0, 0, MAXDWORD))
    {
        return;
    }
#else
    struct flock lock = {};
    lock.l_type       = F_RDLCK;
    lock.l_whence     = 0;
    lock.l_start      = 0;
    lock.l_len        = 0;
    lock.l_pid        = 0;

    if (fcntl(fd, F_SETLKW, &lock) == -1)
    {
        return;
    }
#endif

    std::int64_t filelen = pz_fd_seek(fd, 0, SEEK_END);
    if (filelen > 0)
    {
        temp_session_file.clear();
        temp_session_file.resize(static_cast<std::size_t>(filelen));
        pz_fd_seek(fd, 0, SEEK_SET);
        int readsize = -1;
#ifdef _WIN32
        readsize = pz_fd_read(fd, temp_session_file.data(), static_cast<unsigned int>(filelen));
#else
        ssize_t n_read = pz_fd_read(fd, temp_session_file.data(), static_cast<std::size_t>(filelen));
        readsize       = static_cast<int>(n_read);
#endif
        if (readsize > 0)
        {
            temp_session_file.resize(readsize);
            // session 文件内容损坏时不得抛出异常, 否则会中断整个请求连接
            try
            {
                session.from_json(temp_session_file);
            }
            catch (...)
            {
                session.clear();
            }
        }
    }

#ifdef _WIN32
    UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
    lock.l_type = F_UNLCK;
    fcntl(fd, F_SETLKW, &lock);
#endif

    sessionfile_time = tempsesstime;
}
void httppeer::parse_session_memory(const std::string &sessionfile_id)
{
    http::pzcache<http::obj_val> &temp_cache = http::pzcache<http::obj_val>::conn();
    temp_cache.update(sessionfile_id, 30000);
    try
    {
        session = temp_cache.get(sessionfile_id);
    }
    catch (const char *e)
    {
        session.clear();
    }
}
std::string httppeer::get_session_id()
{
    if (cookie.check(COOKIE_SESSION_NAME))
    {
        return cookie.get(COOKIE_SESSION_NAME);
    }
    return "";
}
void httppeer::set_session_id(const std::string &a)
{
    // cookie.set(COOKIE_SESSION_NAME, a, 7200, "/", host);
    // send_cookie.set(COOKIE_SESSION_NAME, a, timeid() + 7200 * 12, "/", host);
    set_cookie(COOKIE_SESSION_NAME, a, (timeid() + 7200 * 12), host, "/", false, true, session_samesite());
    parse_session();
}
void httppeer::parse_session()
{
    if (cookie.empty())
    {
        return;
    }
    if (cookie.check(COOKIE_SESSION_NAME))
    {
        std::string sessionfile = cookie.get(COOKIE_SESSION_NAME);
        if (sessionfile.empty())
        {
            return;
        }
        //
        // for (unsigned int i = 0; i < sessionfile.size(); i++)
        // {
        //     if (sessionfile[i] == '/')
        //     {
        //         // cookie.set(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, "/", host);
        //         // send_cookie.set(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, "/", host);
        //         set_cookie(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, host, "/");
        //         return;
        //     }
        // }
        // 会话读失败只退化成“没有会话”：抛出去会落到请求帧的兜底上，
        // HTTP/1 变 500、HTTP/2 只发 GOAWAY 不给正文
        try
        {
            server_loaclvar &localvar = get_server_global_var();
            switch (localvar.session_type)
            {
            case 0: parse_session_file(sessionfile); break;
            case 1: parse_session_memory(sessionfile); break;
            default: parse_session_file(sessionfile); break;
            }
        }
        catch (...)
        {
            session.clear();
        }
    }
}
void httppeer::save_session()
{
    server_loaclvar &localvar = get_server_global_var();
    std::string sessionfile;
    if (cookie.check(COOKIE_SESSION_NAME))
    {
        sessionfile = cookie.get(COOKIE_SESSION_NAME);
    }

    if (sessionfile.size() > 0)
    {
        unsigned int j = 0;
        for (unsigned int i = 0; i < sessionfile.size(); i++)
        {
            // Safe filtering allowed: A-Z a-z 0-9 _-
            unsigned char c = sessionfile[i];
            if ((c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') ||
                c == '_' || c == '-')
            {
                sessionfile[j] = sessionfile[i];
                j++;
            }
        }

        if (j > 0)
        {
            sessionfile.resize(j);
        }
        else
        {
            sessionfile.clear();
        }
    }

    // cookie 带了 sessionfile，但服务器端会话可能已经不在了：
    // evict 淘汰 / TTL 过期被 remove_exptime 清掉 → 旧 cookie 是孤儿，
    // 再 save 会把它复活。这种情况丢弃旧 ID，生成新的 + 覆盖 cookie。
    // Cookie carries a sessionfile but the server-side entry may be gone
    // (evicted / TTL-expired). An orphan cookie revived on save defeats the
    // cap — drop the stale ID, generate a fresh one and overwrite the cookie.
    if (!sessionfile.empty())
    {
        bool session_alive = false;
        if (localvar.session_type == 1)
        {
            pzcache<obj_val> &temp_cache = pzcache<obj_val>::conn();
            int chk = temp_cache.check(sessionfile);
            session_alive = (chk >= 0); // >=0 表示永久(0) 或剩余 >0
        }
        else
        {
            // 文件会话：stat + 检查过期（mtime 与 TTL 比较）
            std::string fullpath = localvar.temp_path;
            fullpath.append(sessionfile);
            fullpath.append("_sess");
            struct stat st = {};
            if (stat(fullpath.c_str(), &st) == 0 && S_ISREG(st.st_mode))
            {
                unsigned int mtime = static_cast<unsigned int>(st.st_mtime);
                if (http::timeid() - mtime < 30000)
                {
                    session_alive = true;
                }
            }
        }
        if (!session_alive)
        {
            // 服务端没这个会话了，清掉让下面走生成新 ID 分支
            // Server-side session gone — fall through to fresh-ID generation
            sessionfile.clear();
        }
    }

    if (sessionfile.empty())
    {
        // sessionfile =
        //     client_ip + std::to_string(client_port) + std::to_string(rand_range(1000, 9999)) + std::to_string(timeid()) + std::to_string(rand_range(1000, 9999));
        // sessionfile = std::to_string(std::hash<std::string>{}(sessionfile));
        // cookie.set(COOKIE_SESSION_NAME, sessionfile, 7200, "/", host);
        // send_cookie.set(COOKIE_SESSION_NAME, sessionfile, 7200, "/", host);
        sessionfile.append(std::to_string(client_port));
        sessionfile.append(get_rand_session_id());
        set_cookie(COOKIE_SESSION_NAME, sessionfile, 30000, host, "/", false, true, session_samesite());
    }
    if (localvar.session_type == 1)
    {
        save_session_memory(sessionfile);
    }
    else
    {
        save_session_file(sessionfile);
    }
}
void httppeer::save_session_memory(const std::string &sessionfile)
{
    pzcache<obj_val> &temp_cache = pzcache<obj_val>::conn();
    temp_cache.save(sessionfile, session, 30000, true);
}
void httppeer::save_session_file(const std::string &sessionfile)
{

    std::string root_path, temp_session_file;
    // serverconfig &sysconfigpath = getserversysconfig();
    server_loaclvar &localvar = get_server_global_var();
    root_path                 = localvar.temp_path;

    // sessionfile.append("_sess");
    root_path.append(sessionfile);
    root_path.append("_sess");
    // 不用 O_TRUNC: 抢不到锁时旧 session 必须还活着, 等下次保存
    // 权限 0600（只所有者可读写）+ 非 Windows 加 O_NOFOLLOW（防 temp_path 里被放符号链接重定向）
    // + O_CLOEXEC（exec 子进程时自动关闭，防文件描述符泄漏）。
    // 0600 perms + O_NOFOLLOW (Unix only, blocks symlink redirect) + O_CLOEXEC (auto-close on exec).
#ifdef _WIN32
    fd_handle fd(pz_fd_open(root_path.c_str(), O_RDWR | O_CREAT | PZ_O_BINARY, 0600));
#else
    fd_handle fd(pz_fd_open(root_path.c_str(),
                            O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | PZ_O_BINARY,
                            0600));
#endif
    if (!fd)
    {
        return;
    }

#ifdef _WIN32
    // 抢不到锁就本次不写, sessionfile_time 不推进, 下一次 save_session() 重试
    auto native_handle = (HANDLE)_get_osfhandle(fd);
    if (!LockFile(native_handle, 0, 0, 0, MAXDWORD))
    {
        return;
    }
#else
    struct flock lock = {};
    lock.l_type       = F_WRLCK;
    lock.l_whence     = 0;
    lock.l_start      = 0;
    lock.l_len        = 0;
    lock.l_pid        = 0;

    if (fcntl(fd, F_SETLKW, &lock) == -1)
    {
        return;
    }
#endif

    // 拿到锁之后才截断
    if (pz_fd_trunc(fd, 0) != 0)
    {
        DEBUG_LOG("save session file truncate failed %s", root_path.c_str());
#ifdef _WIN32
        UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
        lock.l_type = F_UNLCK;
        fcntl(fd, F_SETLKW, &lock);
#endif
        return;
    }

    temp_session_file = session.to_json();

#ifdef _WIN32
    int n_write = pz_fd_write(fd, temp_session_file.data(), static_cast<unsigned int>(temp_session_file.size()));
#else
    ssize_t n_write = pz_fd_write(fd, temp_session_file.data(), temp_session_file.size());
#endif
    if (n_write < 0 || static_cast<std::size_t>(n_write) != temp_session_file.size())
    {
        DEBUG_LOG("save session file write failed %s", root_path.c_str());
    }

#ifdef _WIN32
    UnlockFile(native_handle, 0, 0, 0, MAXDWORD);
#else
    lock.l_type = F_UNLCK;
    fcntl(fd, F_SETLKW, &lock);
#endif

    sessionfile_time = timeid();
}
void httppeer::clear_session()
{
    // serverconfig &sysconfigpath = getserversysconfig();
    if (cookie.check(COOKIE_SESSION_NAME))
    {
        std::string root_path;
        server_loaclvar &localvar = get_server_global_var();
        root_path                 = localvar.temp_path;

        std::string sessionfile = cookie.get(COOKIE_SESSION_NAME);
        if (sessionfile.size() > 0)
        {
            unsigned int j = 0;
            for (unsigned int i = 0; i < sessionfile.size(); i++)
            {
                // Safe filtering allowed: A-Z a-z 0-9 _-
                unsigned char c = sessionfile[i];
                if ((c >= 'A' && c <= 'Z') ||
                    (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') ||
                    c == '_' || c == '-')
                {
                    sessionfile[j] = sessionfile[i];
                    j++;
                }
            }

            if (j > 0)
            {
                sessionfile.resize(j);
            }
            else
            {
                sessionfile.clear();
            }
        }

        if (sessionfile.empty())
        {
            return;
        }
        if (localvar.session_type == 1)
        {
            pzcache<obj_val> &temp_cache = pzcache<obj_val>::conn();
            temp_cache.remove(sessionfile);
            return;
        }

        sessionfile.append("_sess");
        root_path.append(sessionfile);

        struct stat sessfileinfo;
        // unsigned long long tempsesstime = 0;
        memset(&sessfileinfo, 0, sizeof(sessfileinfo));
        if (stat(root_path.c_str(), &sessfileinfo) == 0)
        {

            if (sessfileinfo.st_mode & S_IFREG)
            {
                remove(root_path.c_str());
                sessionfile_time = 0;
                session.clear();
                // cookie.set(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, "/", host);
                // send_cookie.set(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, "/", host);
                set_cookie(COOKIE_SESSION_NAME, sessionfile, timeid() - 7200, host, "/", false, true, session_samesite());
            }
        }
        else
        {
            return;
        }
    }
}
std::string httppeer::get_sitepath() { return getserversysconfig().getsitewwwpath(host_index); }
unsigned long long httppeer::get_siteid()
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return 0;
    }
    return sysconfigpath.sitehostinfos[host_index].siteid;
}
unsigned long long httppeer::get_groupid()
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return 0;
    }
    return sysconfigpath.sitehostinfos[host_index].groupid;
}
std::string httppeer::get_theme()
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return "";
    }
    return sysconfigpath.sitehostinfos[host_index].themes;
}
std::string httppeer::get_themeurl()
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return "";
    }
    return sysconfigpath.sitehostinfos[host_index].themes_url;
}
void httppeer::theme_view(const std::string &a)
{
    std::string view_name;
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        view_name = a;
    }
    else
    {
        if (sysconfigpath.sitehostinfos[host_index].themes.size() > 0)
        {
            view_name = sysconfigpath.sitehostinfos[host_index].themes;
            view_name.push_back('/');
        }

        view_name.append(a);
    }

    struct view_param tempvp(get, post, cookie, session);
    if (!isso)
    {
        try
        {
            VIEW_REG &viewreg = get_viewmetholdreg();
            auto viter        = viewreg.find(view_name);
            if (viter != viewreg.end())
            {
                output.append(viter->second(tempvp, val));
                return;
            }
            output.append("Not Found View ");
            output.append(view_name);
        }
        catch (const std::exception &e)
        {
            output.append(std::string(e.what()));
            return;
        }
    }
    return;
}
bool httppeer::is_ssl()
{
    if (isssl)
    {
        return true;
    }
    else
    {
        return false;
    }
}
std::string httppeer::get_hosturl()
{
    std::string tempurl;
    if (isssl)
    {
        tempurl.append("https://");
    }
    else
    {
        tempurl.append("http://");
    }
    tempurl.append(host);
    if (isssl)
    {
        if (server_port != 443)
        {
            tempurl.push_back(':');
            tempurl.append(std::to_string(server_port));
        }
    }
    else
    {
        if (server_port != 80)
        {
            tempurl.push_back(':');
            tempurl.append(std::to_string(server_port));
        }
    }
    return tempurl;
}
// 站点上传限额检查，host_index 守卫与 get_siteid/get_theme 等站点访问点统一
// site upload limit check; host_index guard aligns with other site accessors
unsigned int httppeer::check_upload_limit()
{
    return check_upload_limit_size(content_length);
}
// 按累计已收正文判站点上传限额；chunked 请求没有 Content-Length，只能按解码总量判
// Site upload limit by accumulated body size; chunked requests have no Content-Length
unsigned int httppeer::check_upload_limit_size(unsigned long long size)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return 0;
    }
    auto const &site = sysconfigpath.sitehostinfos[host_index];
    if (site.is_limit_upload && size > site.upload_max_size)
    {
        DEBUG_LOG("upload file size limit %lld", size);
        return 403;
    }
    return 0;
}
void httppeer::cors_origin_process(std::string_view request_origin)
{
    // host 还没解析到时按协议分流：
    //   h1：HTTP/1 不保证头顺序，Origin 早于 Host 是合法的，此刻 host_index 仍是回落值，
    //        按它判定会拿错站点白名单，所以只挂标记，由 getheaderhost() 补判。
    //   h2：RFC 7540 要求伪头排在普通头之前，走到这里要么客户端违序、要么整单没带
    //       :authority，两种情况路由都按回落的默认站点（index 0）走，CORS 跟着同一口径当场判定。
    if (host.empty() && httpv != 2)
    {
        cors_origin_pending = true;
        return;
    }
    cors_origin_allow(request_origin);
}
void httppeer::cors_origin_allow(std::string_view request_origin)
{
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index >= sysconfigpath.sitehostinfos.size())
    {
        return;
    }
    auto &site_info          = sysconfigpath.sitehostinfos[host_index];
    std::string allow_origin = site_info.cors_allow_origin(request_origin);
    if (allow_origin.empty())
    {
        return;
    }
    // 解析期就把响应头设好：请求期不再做任何 CORS 判断，也没有临时变量要传
    set_header("Access-Control-Allow-Origin", allow_origin);
    // Expose-Headers 是实际响应头，告诉浏览器哪些响应头可被 JS 读取，
    // 只在普通跨域请求命中白名单时输出，预检响应里不带。
    // 取值来自站点配置 cors_expose_headers，不再无条件 "*"：
    // 通配会把服务端所有响应头（含内部用的）都暴露给页面 JS，未配置就不发这个头，
    // 业务确实需要时再配置或自己 set_header()。
    // 注：未配置 cors_domain 的站点是默认拒绝（allow_origin 为空，上面直接 return，一个 CORS 头都不发），
    //     哪些站点没配已在 loadserversconfig() 末尾点名告警一次，
    //     此处不再每请求 fprintf + fflush（那是同步写 stderr 的热路径）
    if (site_info.cors_expose_headers.size() > 0)
    {
        set_header("Access-Control-Expose-Headers", site_info.cors_expose_headers);
    }
    // 白名单命中时取值来自请求 Origin，必须声明 Vary；
    // '*' 是常量、不随请求变化，加了反而会让 CDN 把同一份缓存按 Origin 拆成多份
    if (allow_origin != "*")
    {
        add_vary("Origin");
        // 凭证与"回显具体 Origin"是绑定的：ACAO "*" 配 Allow-Credentials 会被浏览器硬拒，
        // 所以只在命中白名单这一支发，站点开关是 cors_credentials（默认关）
        if (site_info.cors_credentials)
        {
            set_header("Access-Control-Allow-Credentials", "true");
        }
    }
}

bool httppeer::find_host_index()
{
    serverconfig &sysconfigpath = getserversysconfig();
    auto hiter                  = sysconfigpath.host_toint.find(host);
    bool found                  = false;
    if (hiter != sysconfigpath.host_toint.end())
    {
        host_index = hiter->second;
        if (host_index >= sysconfigpath.sitehostinfos.size())
        {
            host_index = 0;
        }
        else
        {
            found = true;
        }
    }
    else
    {
        // 未命中：回落到 index 0（default 站点），避免 keep-alive 复用时沿用
        // 上一个请求的 host_index 导致站点配置（CORS 白名单、sitepath 等）串用
        host_index = 0;
    }
    // 本函数只负责定位 host_index。Origin 早于 Host 到达时 cors_origin_process() 会挂起，
    // 由 h1 的 getheaderhost() 在 host_index 确定后补判（h2 的 :authority 必在普通头之前，
    // 挂起分支带 httpv 守卫，h2 走的是当场判定）。
    return found;
}
// stat_is_regfile 已移到 httppeer.h inline 公共函数 — moved to httppeer.h

// html 缓存过期判定，界值只写这一份（prefetch_routing 的落盘检查和 get_fileinfo 共用）：
// 开关 usehtmlcache + TTL 下限 10 秒（防 0/1 秒把每个请求都打回动态链）。
// 两个值按站读：站点段没写就继承 [default]（serverconfig.cpp 的 tempinfo_default）。
static bool html_cache_expired(const struct stat &st, const site_host_info_t &site)
{
    return site.is_usehtmlcache && site.usehtmlcachetime > 10 &&
           site.usehtmlcachetime < (timeid() - (unsigned long)st.st_mtime);
}

// 路由预查：带点的 URL 先落盘查一次，再两段查表（原样名 → 去掉扩展名的同名）。
// 命中返回 handler 下标（>=0），loop 带着它直接进动态链，不必再把同一个 key 查第二遍；
// 未命中、或盘上那个文件还在有效期内（让位静态文件）都返回 -1。
// 命中返回 handler 下标，查找过程不修改 url/urlpath/pathinfos。
int httppeer::prefetch_routing()
{
    // 每一次预查都先清掉上一请求留下的那份 stat（keep-alive 复用同一个 peer）
    prefetch_statfile.clear();
    // 与 prefetch_statfile 同节奏复位：route_exact_checked 只在下面「确实查过原样精确表并确认未命中」
    // 的分支才置 true；空 pathinfos / 先落盘命中 这两个提前返回的出口都保持 false，
    // 让 resolve_idx 仍走完整查找（那两条出口本来就没做过表查找）。
    route_exact_checked = false;
    // 空 pathinfos（urlpath 就是 "/"）让位磁盘：wwwpath 下有没有 index.html 由 get_fileinfo() 判，
    // 磁盘没有才由动态链尾巴按注册名 "home" 命中；这里提前命中等于把站点首页换成路由
    if (pathinfos.empty())
    {
        return -1;
    }

    // 第一道：带点的 URL 先看盘。文件还在有效期内就一次表都不查，直接让位 get_fileinfo() 发文件；
    // 已过期或盘上没有（含目录）才继续查表，命中的注册名走动态链重生成。
    // sitepath 为空（连 [default] 都没写静态根）时无盘可查;
    // 不背这次 stat：注册路由直接赢。
#ifdef DISK_FILE_FIRST
    serverconfig &sysconfigpath = getserversysconfig();
    site_host_info_t *siteinfo =
        host_index < sysconfigpath.sitehostinfos.size() ? &sysconfigpath.sitehostinfos[host_index] : nullptr;
    if (isfile && siteinfo != nullptr && siteinfo->is_usehtmlcache && !sitepath.empty())
    {
        std::string diskfile = sitepath;
        if (diskfile.back() != '/')
        {
            diskfile.push_back('/');
        }
        // urlpath 就是 '/' + join(pathinfos,"/")，所以去头斜杠接在 sitepath 后面 == sendfilename
        diskfile.append(urlpath, 1, std::string::npos);

        memset(&fileinfo, 0, sizeof(fileinfo));
        if (stat(diskfile.c_str(), &fileinfo) == 0 && (fileinfo.st_mode & S_IFREG) &&
            !html_cache_expired(fileinfo, *siteinfo))
        {
            prefetch_statfile = diskfile;
            return -1;
        }
    }
#endif

    int idx = get_router().lookup_key_in_slots(urlpath, host_index);
    // 置位前已经做过「原样精确」查表：lookup_key_in_slots 内部就是 本域名 slot → 全局 slot 0 的两级回落
    // （与 resolve_idx 里被跳过的 lookup_exact 完全等价），返回 -1 即"两级都没命中"这一条布尔事实，
    // 不需要区分落在哪一级——resolve_idx 据此跳过一次重复的两级精确查即可；命中（idx>=0）由 known_idx
    // 早退接管，不会走到跳过分支。正确性依赖两者始终等价，若要给 lookup_exact 加第三级 slot 需同步处理。
    route_exact_checked = true;
    if (idx >= 0)
    {
        return idx;
    }
    if (!isfile)
    {
        return -1;
    }

    return get_router().lookup_stripped_key_in_slots(urlpath, host_index);
}

namespace
{
void prepend_route_segment(httppeer &peer, std::string_view segment)
{
    std::string rewritten;
    rewritten.reserve(segment.size() + 1 + peer.urlpath.size());
    if (!segment.empty())
    {
        if (segment.front() != '/')
            rewritten.push_back('/');
        rewritten.append(segment);
    }

    const std::size_t suffix_begin = !rewritten.empty() && rewritten.back() == '/' &&
                                             !peer.urlpath.empty() && peer.urlpath.front() == '/'
                                         ? 1
                                         : 0;
    // urlpath 已解码，直接拼接可避免把 %252F 形成的字面量 %2F 再解码一次。
    rewritten.append(peer.urlpath, suffix_begin, std::string::npos);
    peer.pathinfos.clear();
    peer.urlpath.swap(rewritten);

    std::size_t begin = 1;
    for (std::size_t i = 1; i <= peer.urlpath.size(); ++i)
    {
        if (i == peer.urlpath.size() || peer.urlpath[i] == '/')
        {
            if (i > begin)
                peer.pathinfos.emplace_back(peer.urlpath.data() + begin, i - begin);
            begin = i + 1;
        }
    }
}
}

unsigned char httppeer::get_fileinfo()
{
    serverconfig &sysconfigpath = getserversysconfig();
    // 越界守卫：host_index 来自 find_host_index()，正常永远 < size；但 conf 一个站点段都没有
    // （sitehostinfos 为空）时它回落的 0 也是越界。先判一下，越界直接报"非文件"，让请求走
    // 动态链 / 404，而不是解引用一个不存在的 vector 元素（下面的 977 行对 sitehostinfos[0]
    // 的访问另有 !empty() 守卫，这里不重复）。
    if (host_index >= sysconfigpath.sitehostinfos.size())
        return 0;
    auto &hostinfo = sysconfigpath.sitehostinfos[host_index];

    //host 段没写 wwwpath 时 sitepath 是空的，跟着 default 站走；
    //留空会拼出 "/xxx" 这种绝对路径，直接 stat 到文件系统根上
    if (sitepath.empty() && !sysconfigpath.sitehostinfos.empty())
    {
        sitepath = sysconfigpath.sitehostinfos[0].wwwpath;
    }
    //default 段也没有静态根：这条 URL 不在磁盘上判，交回动态链（home → 404 → 框架 404）
    if (sitepath.empty())
    {
        sendfiletype = 0;
        return sendfiletype;
    }

    //full static file path: sitepath + url paths
    sendfilename = sitepath;
    if (sendfilename.size() == 0 || sendfilename.back() != '/')
    {
        sendfilename.push_back('/');
    }
    // 根路径没有可拼接的段；其余路径直接使用已规范化的 urlpath。
    if (!pathinfos.empty() && urlpath.size() > 1)
    {
        sendfilename.append(urlpath, 1, std::string::npos);
    }

    // 预查「先落盘」那次已经 stat 过同一个文件，fileinfo 就是它的结果；那次已经用同一个
    // html_cache_expired 判过没过期，所以这里直接当普通文件成立，不必 stat 也不必重判第二遍
    bool already_stat = !prefetch_statfile.empty() && prefetch_statfile == sendfilename;
    if (!already_stat)
    {
        memset(&fileinfo, 0, sizeof(fileinfo));
    }
    sendfiletype = already_stat ? 1 : 0;
    if (!already_stat && stat(sendfilename.c_str(), &fileinfo) == 0)
    {
        if (fileinfo.st_mode & S_IFDIR)
        {
            //directory, try default index file
            sendfiletype             = 2;
            unsigned int nowpathsize = sendfilename.size();
            if (sendfilename.size() > 0 && sendfilename.back() != '/')
            {
                sendfilename.push_back('/');
            }
            sendfilename.append(hostinfo.document_index.empty() ? "index.html" : hostinfo.document_index);
            memset(&fileinfo, 0, sizeof(fileinfo));
            if (stat(sendfilename.c_str(), &fileinfo) == 0)
            {
                if (fileinfo.st_mode & S_IFREG)
                {
                    sendfiletype = 1;
                }
            }
            if (sendfiletype == 2)
            {
                sendfilename.resize(nowpathsize);
            }
        }
        else if (fileinfo.st_mode & S_IFREG)
        {
            sendfiletype = 1;
            // use cahce html ,modulepath same urlpath
            // sample: /module/method/202204/22333.html
            // 段数门槛 >3 是这条「路由注册在父路径、生成文件在深路径」形状的专属门禁（剥名那组
            // 同名对已由 prefetch_routing 的同一份过期判定处理）；界值见 html_cache_expired。
            // 扩展名只认小写 ".html"：这条机制管的就是生成的 html 缓存页，深路径放的其他文件
            // （jpg/css/js/字体…）没有注册名能接，判过期等于把盘上有、动态没人接的文件打成 404。
            // 大小写不同（.HTML）算没命中，往"发文件"那侧回落，方向是安全的。
            // pathinfos.size() > 3 必须先判：段表为空时 back() 是越界读，size 判断要放在最前
            if (pathinfos.size() > 3 && pathinfos.back().size() > 5 &&
                pathinfos.back().compare(pathinfos.back().size() - 5, 5, ".html") == 0 &&
                html_cache_expired(fileinfo, hostinfo))
            {
                //cache html expired, use urlpath function
                sendfiletype = 3;
            }
        }
    }
    if (sendfiletype == 0 && hostinfo.isrewrite)
    {
        if (hostinfo.rewrite404 == 1)
        {
            //static 404 rewrite, check multi 404 rewrite
            if (hostinfo.action_404_lists.size() > 0 && pathinfos.size() > 0)
            {
                for (unsigned int k = 0; k < hostinfo.action_404_lists.size(); k++)
                {
                    if (pathinfos[0].size() <= hostinfo.action_404_lists[k].size() && str_cmp_pre(hostinfo.action_404_lists[k], pathinfos[0], pathinfos[0].size()))
                    {
                        sendfilename = sitepath;
                        sendfilename.append(hostinfo.action_404_lists[k]);
                        memset(&fileinfo, 0, sizeof(fileinfo));
                        if (stat(sendfilename.c_str(), &fileinfo) == 0)
                        {
                            if (fileinfo.st_mode & S_IFREG)
                            {
                                sendfiletype = 1;
                                return sendfiletype;
                            }
                        }
                    }
                }
            }
            sendfilename = sitepath;
            if (hostinfo.rewrite_404_action.size() > 0)
            {
                sendfilename.append(hostinfo.rewrite_404_action);
                memset(&fileinfo, 0, sizeof(fileinfo));
                if (stat(sendfilename.c_str(), &fileinfo) == 0)
                {
                    if (fileinfo.st_mode & S_IFREG)
                    {
                        sendfiletype = 1;
                    }
                }
            }
        }
        else if (hostinfo.rewrite404 == 2)
        {
            //dynamic method, use urlpath function
            if (hostinfo.action_404_lists.size() > 0 && pathinfos.size() > 0)
            {
                for (unsigned int k = 0; k < hostinfo.action_404_lists.size(); k++)
                {
                    if (pathinfos[0].size() > 2 && hostinfo.action_404_lists[k].size() > 2 && str_cmp_pre(hostinfo.action_404_lists[k], pathinfos[0], 3))
                    {
                        if (pathinfos.size() < 20)
                        {
                            prepend_route_segment(*this, hostinfo.action_404_lists[k]);
                            sendfiletype = 3;
                            return sendfiletype;
                        }
                    }
                }
            }

            if (hostinfo.rewrite_404_action.size() > 0)
            {
                if (pathinfos.size() < 20)
                {
                    prepend_route_segment(*this, hostinfo.rewrite_404_action);
                    sendfiletype = 3;
                }
            }
        }
    }
    return sendfiletype;
}
std::shared_ptr<httppeer> httppeer::get_ptr() { return shared_from_this(); }
void httppeer::send_files(std::string filename)
{
    if (filename.size() > 0)
    {
    }
    // socket_session->send_data("hello world!");
}
unsigned int httppeer::get_status() { return status_code; }
void httppeer::status(unsigned int http_code) { status_code = http_code; }
void httppeer::type(const std::string &a) { content_type = a; }
bool httppeer::isset_type() { return content_type.size() > 0 ? true : false; }
// 去掉 header name / value 里的 CR / LF —— HTTP header 行禁止出现控制字符，
// 用替换（erase）而非拒绝：业务偶尔把含换行的脏数据塞进 header，静默清理比丢整个 header 更安全。
static inline std::string strip_crlf(std::string s)
{
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c)
                           { return c == '\r' || c == '\n'; }),
            s.end());
    return s;
}

void httppeer::set_header(const std::string &a, const std::string &v)
{
    std::string safe_a = strip_crlf(a);
    std::string safe_v = strip_crlf(v);
    if (httpv == 2)
    {
        std::string temp = safe_a;
        std::transform(temp.begin(), temp.end(), temp.begin(), ::tolower);
        // 只读查找：operator[] 对不存在的头名会隐式插入 {name, 0}——表无界增长，
        // 且多条连接线程并发插入同一个 std::map 是数据竞争。表本身已改 const（http2_frame.h）。
        auto code_it = http2_header_codes_table.find(temp);
        if (code_it != http2_header_codes_table.end() && code_it->second > 0)
        {
            http2_send_header[code_it->second] = safe_v;
        }
        else
        {
            send_header[temp] = safe_v;
        }
    }
    else
    {
        send_header[safe_a] = safe_v;
    }
}

// 追加式写 Vary：Vary 一行里是多个字段名，覆盖式 set_header 会让 CORS 声明的 Origin 与
// 业务/压缩声明的字段互相吃掉。这里保留已有文本，只把缺的字段补到行尾；
// 字段名按 RFC 9110 大小写不敏感，所以比对用小写，写出沿用传入的原样拼写
void httppeer::add_vary(std::string_view values)
{
    // 读回响应里已有的 Vary：h2 命中 HPACK 静态表时它落在索引槽，不在 send_header
    std::string merged;
    if (httpv == 2)
    {
        auto slot = http2_send_header.find(HTTP2_CODE_vary);
        if (slot != http2_send_header.end())
        {
            merged = slot->second;
        }
    }
    else
    {
        auto iter = send_header.find("Vary");
        if (iter != send_header.end())
        {
            merged = iter->second;
        }
    }

    std::vector<std::string> have;
    auto collect = [&have](std::string_view list)
    {
        std::size_t pos = 0;
        while (pos < list.size())
        {
            std::size_t comma = list.find(',', pos);
            if (comma == std::string_view::npos)
            {
                comma = list.size();
            }
            std::string_view item = list.substr(pos, comma - pos);
            while (!item.empty() && (item.front() == ' ' || item.front() == '\t'))
            {
                item.remove_prefix(1);
            }
            while (!item.empty() && (item.back() == ' ' || item.back() == '\t'))
            {
                item.remove_suffix(1);
            }
            if (!item.empty())
            {
                std::string key(item);
                std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                have.emplace_back(std::move(key));
            }
            pos = comma + 1;
        }
    };
    collect(merged);

    std::size_t pos = 0;
    while (pos < values.size())
    {
        std::size_t comma = values.find(',', pos);
        if (comma == std::string_view::npos)
        {
            comma = values.size();
        }
        std::string_view item = values.substr(pos, comma - pos);
        while (!item.empty() && (item.front() == ' ' || item.front() == '\t'))
        {
            item.remove_prefix(1);
        }
        while (!item.empty() && (item.back() == ' ' || item.back() == '\t'))
        {
            item.remove_suffix(1);
        }
        if (!item.empty())
        {
            std::string key(item);
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);
            if (std::find(have.begin(), have.end(), key) == have.end())
            {
                if (!merged.empty())
                {
                    merged.append(", ");
                }
                merged.append(item);
                have.emplace_back(std::move(key));
            }
        }
        pos = comma + 1;
    }

    if (!merged.empty())
    {
        set_header("Vary", merged);
    }
}

void httppeer::begin_request_headers()
{
    header.clear();
}

std::string httppeer::get_header(std::string_view key_name)
{
    std::string key;
    key.resize(key_name.size());
    std::transform(key_name.begin(), key_name.end(), key.begin(),
                   [](unsigned char c)
                   { return static_cast<char>(std::tolower(c)); });
    auto iter = header.find(key);
    if (iter != header.end())
    {
        return iter->second;
    }
    return "";
}

void httppeer::set_cookie(std::string key,
                          std::string value,
                          long long exptime,
                          std::string domain,
                          std::string path,
                          bool secure,
                          bool httponly,
                          std::string issamesite)
{
    // HTTPS 下所有 Cookie 强制 Secure：OWASP 推荐；
    // 明文 HTTP 不动（开发环境的 Cookie 不能被 Secure 打掉）。
    // Force Secure for every cookie over HTTPS (OWASP recommendation);
    // leave plain HTTP untouched so dev-cookies don't get dropped.
    if (is_ssl())
    {
        secure = true;
    }
    // SameSite=None 必须与 Secure 成对出现：只带 None 的 Set-Cookie 会被浏览器直接丢掉，
    // 所以这里替调用方补上 Secure（属性表也存补过的值，别出现两处属性不一致）
    if (!issamesite.empty() && (issamesite[0] == 'N' || issamesite[0] == 'n'))
    {
        secure = true;
    }
    // 去掉 CRLF：key/value 虽过了 url_encode（已把 \r\n 编码成 %0D%0A），但 domain/path 是裸写，
    // 统一 strip 兜底。
    key    = strip_crlf(std::move(key));
    value  = strip_crlf(std::move(value));
    domain = strip_crlf(std::move(domain));
    path   = strip_crlf(std::move(path));
    cookie.set(key, value, exptime, domain, path, secure, httponly, issamesite);
    //send_cookie.set(key, val, exptime, domain, path, secure, httponly, issamesite);

    std::string temph;
    temph.append(url_encode(key.data(), key.size()));
    temph.push_back('=');
    temph.append(url_encode(value.data(), value.size()));

    if (exptime > 0 && exptime < 63072000)
    {
        exptime = timeid() + exptime;
    }

    if (exptime > 0)
    {
        temph.append("; Expires=");
        temph.append(header_gmttime((unsigned long long)exptime));
    }

    if (domain.size() > 1)
    {
        temph.append("; Domain=");
        temph.append(domain);
    }

    if (path.size() > 0)
    {
        temph.append("; Path=");
        temph.append(path);
    }

    if (secure)
    {
        temph.append("; Secure");
    }

    if (httponly)
    {
        temph.append("; HttpOnly");
    }
    if (!issamesite.empty())
    {
        switch (issamesite[0])
        {
        case 'L':
        case 'l': temph.append("; SameSite=Lax"); break;
        case 'S':
        case 's': temph.append("; SameSite=Strict"); break;
        case 'N':
        case 'n': temph.append("; SameSite=None"); break;
        }
    }

    send_cookie_lists.emplace_back(temph);
}

// 会话 cookie 的 SameSite 取值：默认 Lax（OWASP 推荐，防 CSRF）；
// 站点开了 cors_credentials（准备接带凭证的跨域请求）就必须给 None，
// 否则浏览器按缺省的 Lax 处理，跨站 XHR 压根不会带这个 cookie，ACAO 与 Allow-Credentials 说得再对也没用。
// 只在这一支给 None，且要求当前是 HTTPS：明文收到的 Secure cookie 浏览器会直接丢弃，
// 本地 http 开发环境的登录态会被这个改动弄坏。明文 HTTP 仍返回 ""（不发 SameSite 属性），
// 让浏览器按旧版默认行为（不限制）走，避免开发环境 Cookie 丢失。
// Session SameSite policy: default Lax (OWASP recommended, CSRF-resistant).
// cors_credentials → None (only makes sense over HTTPS — HTTP dev keeps "" so browser defaults).
std::string httppeer::session_samesite()
{
    if (!is_ssl())
    {
        return "";
    }
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index < sysconfigpath.sitehostinfos.size() && sysconfigpath.sitehostinfos[host_index].cors_credentials)
    {
        return "None";
    }
    return "Lax";
}

std::list<std::string> httppeer::cookietoheader()
{
    // std::string temph;
    // for (auto &iter : send_cookie)
    // {
    //     temph.clear();
    //     std::string key        = iter.first;
    //     std::string domain     = send_cookie.getDomain(key);
    //     std::string domainpath = send_cookie.getPath(key);
    //     unsigned long timeexp  = send_cookie.getExpires(key);
    //     unsigned char issecure = send_cookie.getSecure(key);
    //     unsigned char isonly   = send_cookie.getHttponly(key);

    //     std::string samesite = send_cookie.getSamesite(key);

    //     temph.append(url_encode(iter.first.data(), iter.first.size()));
    //     temph.push_back('=');
    //     temph.append(url_encode(iter.second.data(), iter.second.size()));

    //     if (timeexp > 0 && timeexp < 63072000)
    //     {
    //         timeexp = timeid() + timeexp;
    //     }

    //     key.clear();
    //     if (timeexp > 0)
    //     {
    //         key = get_gmttime((unsigned long long)timeexp);
    //         temph.append("; Expires=");
    //         temph.append(key);
    //     }

    //     if (domain.size() > 1)
    //     {
    //         temph.append("; Domain=");
    //         temph.append(domain);
    //     }

    //     if (domainpath.size() > 0)
    //     {
    //         temph.append("; Path=");
    //         temph.append(domainpath);
    //     }

    //     if (issecure > 0)
    //     {
    //         temph.append("; Secure");
    //     }

    //     if (isonly > 0)
    //     {
    //         temph.append("; HttpOnly");
    //     }
    //     if (!samesite.empty())
    //     {
    //         switch (samesite[0])
    //         {
    //         case 'L':
    //         case 'l': temph.append("; SameSite=Lax"); break;
    //         case 'S':
    //         case 's': temph.append("; SameSite=Strict"); break;
    //         }
    //     }

    //     send_cookie_lists.emplace_back(temph);
    // }
    return send_cookie_lists;
}
void httppeer::scheme(unsigned char code) { isssl = (code == 1) ? 1 : 0; }
void httppeer::length(unsigned long long num) { content_length = num; isset_length = true; }
std::string httppeer::make_http1_header()
{
    std::string http1header;
    http1header.append("HTTP/1.1 ");
    http1header.append(std::to_string(status_code));
    http1header.push_back(' ');
    http1header.append(http_status_reason(status_code));
    http1header.append("\r\n");

    http1header.append("Date: ");
    http_header_get_gmttime(0, http1header);
    http1header.append("\r\n");

    if (ischunked)
    {
        http1header.append("Transfer-Encoding: chunked\r\n");
    }
    // 304/204/1xx 不得带 Content-Length：RFC 9110 §8.6 要求 304 若带 CL，其值必须等于
    // 同一请求 200 响应的实体长度，而本端 304 一律 length(0)，对非空文件是明确违规。
    // 204 与 1xx 按定义无正文，同样不该带。
    // No Content-Length on 304/204/1xx: RFC 9110 §8.6 requires a 304's Content-Length (if
    // present) to equal the entity length of the 200 response; we always send length(0).
    // 204 and 1xx are bodyless by definition.
    else if (status_code != 304 && status_code != 204 && !(status_code >= 100 && status_code < 200))
    {
        http1header.append("Content-Length: ");
        http1header.append(std::to_string(content_length));
        http1header.append("\r\n");
    }
    if (compress == 1)
    {
        http1header.append("Content-Encoding: ");
        http1header.append("gzip");
        http1header.append("\r\n");
        // 合并 Vary：压缩固定声明 Accept-Encoding，若 send_header 里还有 Vary: Origin
        // 则合并为一行，避免同一响应出现两个 Vary 头
        std::string vary_val = "Accept-Encoding";
        auto vary_iter       = send_header.find("Vary");
        if (vary_iter != send_header.end())
        {
            vary_val.append(", ");
            vary_val.append(vary_iter->second);
            send_header.erase(vary_iter);
        }
        http1header.append("Vary: ");
        http1header.append(vary_val);
        http1header.append("\r\n");
    }
    else if (compress == 2)
    {
        http1header.append("Content-Encoding: ");
        http1header.append("br");
        http1header.append("\r\n");
        std::string vary_val = "Accept-Encoding";
        auto vary_iter       = send_header.find("Vary");
        if (vary_iter != send_header.end())
        {
            vary_val.append(", ");
            vary_val.append(vary_iter->second);
            send_header.erase(vary_iter);
        }
        http1header.append("Vary: ");
        http1header.append(vary_val);
        http1header.append("\r\n");
    }
    if (content_type.size() > 0)
    {
        http1header.append("Content-Type: ");
        http1header.append(content_type);
        http1header.append("\r\n");
    }

    if (keepalive)
    {
        http1header.append("Connection: Keep-Alive\r\n");
    }
    else
    {
        http1header.append("Connection: close\r\n");
    }

    if (send_header.size() > 0)
    {
        for (auto [first, second] : send_header)
        {
            http1header.append(first);
            http1header.append(": ");
            http1header.append(second);
            http1header.append("\r\n");
        }
    }
    //std::list<std::string> cookielist = cookietoheader();

    if (send_cookie_lists.size() > 0)
    {
        for (auto iter = send_cookie_lists.begin(); iter != send_cookie_lists.end(); iter++)
        {
            http1header.append("Set-Cookie: ");
            http1header.append(*iter);
            http1header.append("\r\n");
        }
    }
    http1header.append("Server: Paozhu\r\n");

    // 安全响应头：默认追加，emit_security_headers = false 时跳过（业务显式 opt-out）。
    // Security response headers. Skipped when emit_security_headers is set false by business code.
    if (emit_security_headers)
    {
        http1header.append("X-Content-Type-Options: nosniff\r\n");
        http1header.append("Referrer-Policy: strict-origin-when-cross-origin\r\n");
        if (is_ssl())
        {
            http1header.append("Strict-Transport-Security: max-age=31536000\r\n");
        }
    }

    return http1header;
}
// RFC 7541 §7.1：凭证类头的值不进动态表（CRIME 类压缩侧信道）。set-cookie 在下方
// 单独走 item4，这里兜住业务经 set_header / http2_send_header 塞进来的同类敏感头。
static bool h2_never_indexed_name(const std::string &name)
{
    std::string lower;
    lower.reserve(name.size());
    for (char c : name)
    {
        lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c);
    }
    return lower == "authorization" || lower == "proxy-authorization" || lower == "cookie" || lower == "set-cookie";
}
static bool h2_never_indexed_code(unsigned char code)
{
    return code == HTTP2_CODE_authorization || code == HTTP2_CODE_cookie ||
           code == HTTP2_CODE_proxy_authorization || code == HTTP2_CODE_set_cookie;
}
std::string httppeer::make_http2_header(unsigned char flag_code, bool index_headers)
{
    std::string http2header;

    http2header.resize(9);
    http2header[3]        = 0x01;
    unsigned int streamid = stream_id;
    http2header[8]        = streamid & 0xFF;
    streamid              = streamid >> 8;
    http2header[7]        = streamid & 0xFF;
    streamid              = streamid >> 8;
    http2header[6]        = streamid & 0xFF;
    streamid              = streamid >> 8;
    http2header[5]        = streamid & 0x7F;

    hpack_enc_table *enc = nullptr;
#ifdef PAOZHU_HPACK_ENCODER_DYNAMIC_TABLE
    if (index_headers && socket_session)
    {
        enc = &socket_session->hpack_enc;
        // RFC 7541 §4.2：上限变化后的第一个动态表头块必须以 Size Update 开头。
        // 缩了又抬时发两个（先最紧值再当前值）：解码器要镜像最紧值那次逐出。
        // 不插表的流式头块不消费该信号（它们不引用动态表），信号保证先于任何
        // 变化后的动态引用到达对端。
        if (enc->size_update_pending)
        {
            auto put_update = [&](unsigned int v)
            {
                if (v < 31)
                {
                    http2header.push_back(static_cast<char>(0x20 | v));
                }
                else
                {
                    http2header.push_back(0x3F);
                    v -= 31;
                    while (v >= 128)
                    {
                        http2header.push_back(static_cast<char>((v & 0x7F) | 0x80));
                        v >>= 7;
                    }
                    http2header.push_back(static_cast<char>(v));
                }
            };
            put_update(enc->pending_size_update);
            if (enc->max_size != enc->pending_size_update)
                put_update(enc->max_size);
            enc->size_update_pending = false;
        }
    }
#else
    (void)index_headers;
#endif

    make_http2_headers_static(http2header, status_code);
    std::string h2date;
    h2date.reserve(29);
    http_header_get_gmttime(0, h2date);
    make_http2_headers_item3(http2header, "date", h2date, enc);
    set_http2_headers_flag(http2header, HTTP2_HEADER_END_HEADERS | flag_code);
    // 同 make_http1_header()：chunked/SSE（ischunked）正文长度未知，不写 Content-Length；
    // 写了 0 会让对端把后续 DATA 判成 PROTOCOL_ERROR（RFC 9113 §8.1 长度必须吻合）。
    // 304/204/1xx 也不写（RFC 9110 §8.6）。
    // Same as make_http1_header(): no Content-Length on chunked/SSE (unknown length; a 0
    // makes peers reject later DATA as PROTOCOL_ERROR) nor on 304/204/1xx.
    if (!ischunked && status_code != 304 && status_code != 204 && !(status_code >= 100 && status_code < 200))
    {
        make_http2_headers_item3(http2header, HTTP2_CODE_content_length, content_length, enc);
    }
    make_http2_headers_item3(http2header, HTTP2_CODE_content_type, content_type, enc);

    if (compress == 1)
    {
        make_http2_headers_item3(http2header, HTTP2_CODE_content_encoding, "gzip", enc);
    }
    else if (compress == 2)
    {
        make_http2_headers_item3(http2header, HTTP2_CODE_content_encoding, "br", enc);
    }
    if (http2_send_header.size() > 0)
    {
        for (auto [first, second] : http2_send_header)
        {
            if (h2_never_indexed_code((unsigned char)first))
                make_http2_headers_item4(http2header, (unsigned char)first, second);
            else
                make_http2_headers_item3(http2header, (unsigned char)first, second, enc);
        }
    }
    make_http2_headers_item3(http2header, "server", "Paozhu", enc);
    if (send_header.size() > 0)
    {
        for (auto [first, second] : send_header)
        {
            if (h2_never_indexed_name(first))
                make_http2_headers_item4(http2header, first, second);
            else
                make_http2_headers_item3(http2header, first, second, enc);
        }
    }
    //std::list<std::string> cookielist = cookietoheader();
    if (send_cookie_lists.size() > 0)
    {
        for (auto iter = send_cookie_lists.begin(); iter != send_cookie_lists.end(); iter++)
        {
            // set-cookie 走 never indexed（0001xxxx）：敏感值不进动态表。
            make_http2_headers_item4(http2header, HTTP2_CODE_set_cookie, *iter);
            //cookielist.pop_front();
        }
    }

    // 安全响应头：同 HTTP/1，默认追加，emit_security_headers = false 时跳过。
    // Security response headers, same as HTTP/1: skipped when opt-out.
    if (emit_security_headers)
    {
        make_http2_headers_item3(http2header, "x-content-type-options", "nosniff", enc);
        make_http2_headers_item3(http2header, "referrer-policy", "strict-origin-when-cross-origin", enc);
        if (is_ssl())
        {
            make_http2_headers_item3(http2header, "strict-transport-security", "max-age=31536000", enc);
        }
    }

    set_http2_headers_size(http2header, (unsigned int)http2header.size() - 9);
    // 头块长度受对端 SETTINGS_MAX_FRAME_SIZE 约束（RFC 9113 §4.2/§6.5.2）：超了就必须切成
    // HEADERS + CONTINUATION 链，否则对端按 FRAME_SIZE_ERROR 断连。没收到 SETTINGS 时
    // 用该设置项的默认值 16384。
    unsigned int max_frame_size = 16384;
    if (socket_session)
    {
        max_frame_size = socket_session->remote_max_frame_size.load();
    }
    http2_split_headers(http2header, max_frame_size);
    DEBUG_LOG("make_http2_header end");
    return http2header;
}
// meta refresh redirect with scheme allowlist + HTML escape.
// 保留历史上的延迟跳转（second）和提示文字（msg），同时对 gourl 做 scheme
// 白名单校验（拒绝 javascript:/data: 等），对 gourl 和 msg 都做 html_escape
// 转义（防属性注入和标签注入）。
// Meta-refresh redirect with scheme allowlist + HTML escape: keeps the old-style
// delay (second) and visible message (msg), while guarding the URL with a scheme
// allowlist and escaping both gourl/msg before concatenation.
void httppeer::goto_url(const std::string &gourl, unsigned char second, const std::string &msg)
{
    std::string safe_url = strip_crlf(gourl);

    // scheme / 路径白名单校验，只接受：
    //   - 以 / 开头的站内相对路径
    //   - http:// 或 https://
    // 拒绝 javascript:, data:, file:, //（协议相对 URL，仍有钓鱼风险）等。
    // Allowlist only: site-relative paths, http://, https://.
    bool ok = false;
    if (!safe_url.empty())
    {
        if (safe_url[0] == '/')
        {
            ok = true;
        }
        else if (str_casecmp_pre(safe_url, "http://") ||
                 str_casecmp_pre(safe_url, "https://"))
        {
            ok = true;
        }
    }

    if (!ok)
    {
        // 非法 URL，回首页兜底，别让浏览器跳去危险地方
        safe_url = "/";
    }

    // gourl 写进 meta refresh 的 content="...url=X" 属性值里，html_escape
    // 转义掉 " < > & 等字符，防属性逃逸注入。msg 写进 <h3> 标签体里，同样转义。
    // Both gourl (attribute) and msg (tag body) are HTML-escaped before concat.
    std::string escaped_url = html_escape(safe_url);
    std::string escaped_msg = html_escape(msg);

    output.append("<!DOCTYPE html><html><head><meta http-equiv=\"refresh\" content=\"");
    output.append(std::to_string(second));
    output.append(";url=");
    output.append(escaped_url);
    output.append("\"></head><body>");
    if (!escaped_msg.empty())
    {
        output.append("<div style=\"margin-top:20px;margin-left:auto;margin-right:auto;width:60%\"><h3>");
        output.append(escaped_msg);
        output.append("</h3></div>");
    }
    output.append("</body></html>");
}

httppeer &httppeer::operator<<(obj_val &a)
{
    output.append(a.to_string());
    return *this;
}
httppeer &httppeer::operator<<(const std::string &a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::operator<<(std::string &&a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::operator<<(std::string &a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::operator<<(std::string_view a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::operator<<(char a)
{
    output.push_back(a);
    return *this;
}
httppeer &httppeer::operator<<(unsigned char a)
{
    output.push_back(a);
    return *this;
}
httppeer &httppeer::operator<<(const char *a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::operator<<(unsigned int a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(int a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(unsigned long long a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(unsigned long a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(long long a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(float a)
{
    output.append(std::to_string(a));
    return *this;
}
httppeer &httppeer::operator<<(double a)
{
    output.append(std::to_string(a));
    return *this;
}
template <typename T>
httppeer &httppeer::operator<<(VALNUM_T auto a)
{
    output.append(std::to_string(a));
    return *this;
}

template <typename T>
httppeer &httppeer::operator<<(T a)
{
    output.append(a.to_string());
    return *this;
}
template <typename T>
httppeer &httppeer::operator<<(T *a)
{
    output.append(a->to_string());
    return *this;
}

httppeer &httppeer::get_peer() { return *this; }
httppeer &httppeer::out(std::string a)
{
    output.append(a);
    return *this;
}
httppeer &httppeer::out(const std::string &a)
{
    output.append(a);
    return *this;
}

void httppeer::view(const std::string &a)
{
    struct view_param tempvp(get, post, cookie, session);
    if (!isso)
    {
        try
        {
            VIEW_REG &viewreg = get_viewmetholdreg();
            auto viter        = viewreg.find(a);
            if (viter != viewreg.end())
            {
                output.append(viter->second(tempvp, val));
                return;
            }
            output.append("Not Found View ");
            output.append(a);
        }
        catch (const std::exception &e)
        {
            output.append(std::string(e.what()));
            return;
        }
    }
#ifdef ENABLE_VIEWSO
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value.find(host) != sysconfigpath.map_value.end())
    {
        if (sysconfigpath.map_value[host].find("viewsopath") != sysconfigpath.map_value[host].end())
        {
            tempvp.viewsopath = sysconfigpath.map_value[host]["viewsopath"];
        }
    }
    if (tempvp.viewsopath.empty())
    {
        tempvp.viewsopath = sysconfigpath.map_value["default"]["viewsopath"];
    }
    if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
    {
        tempvp.viewsopath.push_back('/');
    }

    std::string tempp = tempvp.viewsopath;
    tempp.append(a);
    try
    {
        if (isso)
        {
            if (clientapi::get().map_value.find(host) != clientapi::get().map_value.end())
            {
                if (clientapi::get().map_value[host].find("viewsopath") != clientapi::get().map_value[host].end())
                {
                    tempvp.viewsopath = clientapi::get().map_value[host]["viewsopath"];
                }
            }
            if (tempvp.viewsopath.empty())
            {
                tempvp.viewsopath = clientapi::get().map_value["default"]["viewsopath"];
            }
            if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
            {
                tempvp.viewsopath.push_back('/');
            }
            tempp = tempvp.viewsopath;
            tempp.append(a);
            output.append(clientapi::get().api_loadview(tempp)(tempvp, val));
        }
        else
        {
            output.append(loadviewso(tempp)(tempvp, val));
        }
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
    }
#endif
    return;
}
void httppeer::view(const std::string &a, obj_val &b)
{
    struct view_param tempvp(get, post, cookie, session);
    if (!isso)
    {
        try
        {
            VIEW_REG &viewreg = get_viewmetholdreg();
            auto viter        = viewreg.find(a);
            if (viter != viewreg.end())
            {
                output.append(viter->second(tempvp, b));
                return;
            }
            output.append("Not Found View ");
            output.append(a);
        }
        catch (const std::exception &e)
        {
            output.append(std::string(e.what()));
            return;
        }
    }
#ifdef ENABLE_VIEWSO
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value.find(host) != sysconfigpath.map_value.end())
    {
        if (sysconfigpath.map_value[host].find("viewsopath") != sysconfigpath.map_value[host].end())
        {
            tempvp.viewsopath = sysconfigpath.map_value[host]["viewsopath"];
        }
    }
    if (tempvp.viewsopath.empty())
    {
        tempvp.viewsopath = sysconfigpath.map_value["default"]["viewsopath"];
    }
    if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
    {
        tempvp.viewsopath.push_back('/');
    }
    std::string tempp = tempvp.viewsopath;
    tempp.append(a);
    try
    {
        if (isso)
        {
            if (clientapi::get().map_value.find(host) != clientapi::get().map_value.end())
            {
                if (clientapi::get().map_value[host].find("viewsopath") != clientapi::get().map_value[host].end())
                {
                    tempvp.viewsopath = clientapi::get().map_value[host]["viewsopath"];
                }
            }
            if (tempvp.viewsopath.empty())
            {
                tempvp.viewsopath = clientapi::get().map_value["default"]["viewsopath"];
            }
            if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
            {
                tempvp.viewsopath.push_back('/');
            }
            tempp = tempvp.viewsopath;
            tempp.append(a);
            output.append(clientapi::get().api_loadview(tempp)(tempvp, b));
        }
        else
        {
            output.append(loadviewso(tempp)(tempvp, b));
        }
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
    }
#endif
    return;
}
std::string httppeer::fetchview(const std::string &a)
{
    struct view_param tempvp(get, post, cookie, session);
    if (!isso)
    {
        try
        {
            VIEW_REG &viewreg = get_viewmetholdreg();
            auto viter        = viewreg.find(a);
            if (viter != viewreg.end())
            {
                return viter->second(tempvp, val);
            }
            output.append("Not Found View ");
            output.append(a);
        }
        catch (const std::exception &e)
        {
            output.append(std::string(e.what()));
            return "";
        }
    }
#ifdef ENABLE_VIEWSO
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value.find(host) != sysconfigpath.map_value.end())
    {
        if (sysconfigpath.map_value[host].find("viewsopath") != sysconfigpath.map_value[host].end())
        {
            tempvp.viewsopath = sysconfigpath.map_value[host]["viewsopath"];
        }
    }
    if (tempvp.viewsopath.empty())
    {
        tempvp.viewsopath = sysconfigpath.map_value["default"]["viewsopath"];
    }
    if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
    {
        tempvp.viewsopath.push_back('/');
    }
    std::string tempp = tempvp.viewsopath;
    tempp.append(a);
    try
    {

        if (isso)
        {
            if (clientapi::get().map_value.find(host) != clientapi::get().map_value.end())
            {
                if (clientapi::get().map_value[host].find("viewsopath") != clientapi::get().map_value[host].end())
                {
                    tempvp.viewsopath = clientapi::get().map_value[host]["viewsopath"];
                }
            }
            if (tempvp.viewsopath.empty())
            {
                tempvp.viewsopath = clientapi::get().map_value["default"]["viewsopath"];
            }
            if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
            {
                tempvp.viewsopath.push_back('/');
            }
            tempp = tempvp.viewsopath;
            tempp.append(a);
            return (clientapi::get().api_loadview(tempp)(tempvp, val));
        }
        else
        {

            return loadviewso(tempp)(tempvp, val);
        }
    }
    catch (const std::exception &e)
    {
        return "";
    }
#endif
    return "";
}
std::string httppeer::fetchview(const std::string &a, obj_val &b)
{
    struct view_param tempvp(get, post, cookie, session);
    if (!isso)
    {
        try
        {
            VIEW_REG &viewreg = get_viewmetholdreg();
            auto viter        = viewreg.find(a);
            if (viter != viewreg.end())
            {
                return viter->second(tempvp, b);
            }
            output.append("Not Found View ");
            output.append(a);
        }
        catch (const std::exception &e)
        {
            output.append(std::string(e.what()));
            return "";
        }
    }
#ifdef ENABLE_VIEWSO
    serverconfig &sysconfigpath = getserversysconfig();
    if (sysconfigpath.map_value.find(host) != sysconfigpath.map_value.end())
    {
        if (sysconfigpath.map_value[host].find("viewsopath") != sysconfigpath.map_value[host].end())
        {
            tempvp.viewsopath = sysconfigpath.map_value[host]["viewsopath"];
        }
    }
    if (tempvp.viewsopath.empty())
    {
        tempvp.viewsopath = sysconfigpath.map_value["default"]["viewsopath"];
    }
    if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
    {
        tempvp.viewsopath.push_back('/');
    }
    std::string tempp = tempvp.viewsopath;
    tempp.append(a);
    try
    {
        if (isso)
        {
            if (clientapi::get().map_value.find(host) != clientapi::get().map_value.end())
            {
                if (clientapi::get().map_value[host].find("viewsopath") != clientapi::get().map_value[host].end())
                {
                    tempvp.viewsopath = clientapi::get().map_value[host]["viewsopath"];
                }
            }
            if (tempvp.viewsopath.empty())
            {
                tempvp.viewsopath = clientapi::get().map_value["default"]["viewsopath"];
            }
            if (tempvp.viewsopath.size() > 0 && tempvp.viewsopath.back() != '/')
            {
                tempvp.viewsopath.push_back('/');
            }
            tempp = tempvp.viewsopath;
            tempp.append(a);
            return (clientapi::get().api_loadview(tempp)(tempvp, b));
        }
        else
        {
            return loadviewso(tempp)(tempvp, b);
        }
    }
    catch (const std::exception &e)
    {
        return "";
    }
#endif
    return "";
}
void httppeer::out_json(obj_val &a)
{
    content_type = "application/json";
    output       = a.to_json();
}
void httppeer::out_json()
{
    content_type = "application/json";
    if (output.size() < 1)
    {
        output = val.to_json();
    }
}
void httppeer::json_type() { content_type = "application/json"; }
void httppeer::cors_domain(const std::string &name, const std::string &header_v)
{
    // 三个响应头统一交给 set_header() 写：h1 原样落 send_header；h2 命中 HPACK 静态表的
    // （ACAO 落索引槽 20、Vary 落索引槽 59）写 http2_send_header，其余落 send_header。
    // 自己拼容器名就会绕过这张表：send_header["vary"] 与解析期 cors_origin_process()
    // 经 set_header("Vary") 写的索引槽 59 各算一处 —— 响应里会出现两条 Vary。
    set_header("Access-Control-Allow-Origin", name);
    // header_v 为空按放行全部请求头处理，默认发 "*"
    set_header("Access-Control-Allow-Headers", header_v.size() > 0 ? header_v : "*");
    // ACAO 取值依赖请求 Origin，必须声明 Vary，否则会被缓存/CDN 串用
    add_vary("Origin");
}
void httppeer::cors_method(const std::string &header_v)
{
    // 预检响应头：Allow-Methods 按站点配置，Max-Age 缓存预检结果。
    // Expose-Headers 属实际响应头，不在预检里输出，改由普通请求的 cors_origin_process() 设置。
    // Allow-Methods 的值取自本站点的 cors_allow_methods，与 send_cors_domain() 校验
    // Access-Control-Request-Method 用的是同一份列表，改配置两处一起变
    std::string allow_methods;
    serverconfig &sysconfigpath = getserversysconfig();
    if (host_index < sysconfigpath.sitehostinfos.size())
    {
        for (auto &method_item : sysconfigpath.sitehostinfos[host_index].cors_allow_methods)
        {
            if (!allow_methods.empty())
            {
                allow_methods.append(", ");
            }
            allow_methods.append(method_item);
        }
    }
    // header_v 是业务要放行的请求头列表（apicrudtest 里写的是 "origin, x-requested-with"）：
    // 预检响应必须回 Allow-Headers 浏览器才会放行，之前这个入参被实现丢在一边，
    // 控制器里那几处 cors_method("origin, x-requested-with") 等于没生效
    if (header_v.size() > 0)
    {
        set_header("Access-Control-Allow-Headers", header_v);
    }
    // 站点把列表配空＝一个方法都不放行，这时发一条空的 Allow-Methods 没有意义，
    // 预检也会在 send_cors_domain() 用同一份名单校验时被判失败
    if (!allow_methods.empty())
    {
        if (httpv == 2)
        {
            send_header["access-control-max-age"]       = "86400";
            send_header["access-control-allow-methods"] = allow_methods;
        }
        else
        {
            send_header["Access-Control-Max-Age"]       = "86400";
            send_header["Access-Control-Allow-Methods"] = allow_methods;
        }
    }
}
void httppeer::push_next(const std::string &name)
{
    if (!flow_method)
    {
        flow_method = std::make_unique<std::list<std::string>>();
    }
    flow_method->push_back(name);// 栈顶：后压先出
}
void httppeer::push_last(const std::string &name)
{
    if (!flow_method)
    {
        flow_method = std::make_unique<std::list<std::string>>();
    }
    flow_method->push_front(name);// 栈底：先压先出（顺序拆解默认推荐）
}
void httppeer::push_steps(std::initializer_list<const char *> names)
{
    for (auto n : names)
        push_last(n);// 声明顺序即执行顺序
}
std::string httppeer::pop_flow()
{
    if (!flow_method)
    {
        return "";
    }
    if (flow_method->empty())
    {
        return "";
    }
    std::string tempmethod = flow_method->back();
    flow_method->pop_back();
    return tempmethod;
}
void httppeer::clsoesend()
{
    try
    {
        std::unique_lock<std::mutex> lock(pop_user_handleer_mutex);
        if (user_code_handler_call.size() > 0)
        {
            asio::dispatch(socket_session->strand_,
                           [handler = std::move(user_code_handler_call.front())]() mutable -> void
                           {
                               /////////////
                               handler(0);
                               //////////
                           });
            user_code_handler_call.pop_front();
            DEBUG_LOG("httppeer user_code_handler_call return");
        }
    }
    catch (const std::exception &e)
    {
        DEBUG_LOG("httppeer user_code_handler_call error");
    }
}

// ---- 流级接收窗口自管 ----
// Per-stream receive window self-management.
void httppeer::grant_recv_window(unsigned int up_num)
{
    if (up_num == 0) return;
    if (h2s().stream_is_dead || isclose.load(std::memory_order_relaxed)) return;
    auto *sess = socket_session.get();
    if (!sess) return;
    sess->push_window_update_stream(stream_id, up_num);
}

bool httppeer::consume_recv_window(unsigned int bytes)
{
    if (bytes == 0) return false;
    h2s().recv_window -= bytes;
    return h2s().recv_window < CONST_HTTP2_WINDOW_UPDATE_THRESHOLD;
}

// ---- 流级发送状态自管 ----
void httppeer::enter_send_batch()              { h2s().in_batch = true; }
void httppeer::leave_send_batch()             { h2s().in_batch = false; }
void httppeer::consume_control_frame()
{
    assert(h2s().control_frames_pending.load(std::memory_order_acquire) > 0);
    h2s().control_frames_pending.fetch_sub(1, std::memory_order_release);
}
void httppeer::mark_refill_running()          { h2s().refill_running = true; }
void httppeer::clear_control_cleanup_pending()   { h2s().control_cleanup_pending = false; }

void httppeer::h2send_state_t::reset()
{
    assert(!send_queued && !in_batch && !refill_pending && !refill_running && !control_cleanup_pending);
    send_window.store(0, std::memory_order_relaxed);
    send_totoal_bytes.store(0, std::memory_order_relaxed);
    send_reserved.store(0, std::memory_order_relaxed);
    send_pos = 0;
    send_content.clear();
    is_send_type = src_out;
    body_ref.reset();
    headers_sent.store(false, std::memory_order_release);
    refill_pending = false;
    refill_running = false;
    stream_is_dead.store(false, std::memory_order_release);
    control_cleanup_pending = false;
    rst_pending = false;
    rst_sent = false;
    rst_error_code = 0;
    completion_done = false;
    send_queued = false;
    in_batch = false;
    pool_returned = false;
    // control_frames_pending / end_stream_queued / recv_window 不在这里清：正文回退
    // （http2_send_file 重启）也走本函数，账本与收窗属于流级而非一次发送。
    // 它们由 clear()（尾帧旗标、收窗）与 reset_for_reuse()（控制帧计数）各自复位。
}

bool httppeer::h2_send_data_payload(std::string_view data)
{
    auto sess = socket_session;
    if (!sess) return false;
    std::size_t off = 0;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(CONST_HTTP2_WINDOW_STALL_TIMEOUT);
    while (off < data.size())
    {
        if (sess->isclose.load(std::memory_order_relaxed) || sess->http2_closing.load(std::memory_order_relaxed) ||
            h2s().stream_is_dead || h2s().completion_done.load(std::memory_order_relaxed))
            return false;
        const auto amount = std::min<std::size_t>(data.size() - off, 4U * 1024U * 1024U);
        const auto accepted = sess->http2_send_data_payload(shared_from_this(), data.substr(off, amount), 0x00);
        if (accepted == 0)
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                auto self = sess;
                asio::post(sess->strand_, [self = std::move(self), peer = shared_from_this()]() mutable
                {
                    self->http2_content_stream_failed(peer, true);
                });
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        off += accepted;
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(CONST_HTTP2_WINDOW_STALL_TIMEOUT);
    }
    return true;
}

void httppeer::clear()
{
    host.clear();
    ;
    querystring = {};
    pathinfos.clear();
    url.clear();
    ;
    urlpath.clear();
    ;

    content_type.clear();
    ;
    etag.clear();
    ;

    chartset.clear();
    rawcontent.clear();
    header.clear();
    get.clear();
    post.clear();
    files.clear();
    json.clear();
    val.clear();
    cookie.clear();

    issendheader = false;
    ischunked    = false;
    isfinish     = false;
    issend       = false;
    isclose      = false;
    is_rst_stream = false;
    keepalive    = true;
    isso         = false;
    iscors       = false;
    // 必须清：挂起标记只有 h1 的 getheaderhost() 会消费，头块中途报错弃单时走不到那里，
    // 残留到下一个请求会把上一个 Origin 的白名单判定结果串到新请求上
    cors_origin_pending = false;
    // host_index 同步复位：未配置域名的请求 find_host_index() 会回落到 0，
    // 这里再兜底一次，防止 keep-alive 复用上一请求的站点配置
    host_index = 0;

    posttype = 0;
    compress = 0;

    stream_id   = 0;
    status_code = 200;// 复位到默认 200（与声明处一致），keep-alive 下一请求不带上一条的状态
    // 间隔任务的调度字段、任务名与站点快照都不在本对象上（见 timeloop_entry_t），
    // 这一格不需要再为挂着的任务做破例——keep-alive 的逐请求复位本来就碰不到它们。
    request_time = 0;
    //unsigned int time_limit             = 0;
    content_length = 0;
    // 响应侧的 length() 三态同样逐请求清零，keep-alive 下一条请求重新判定。
    isset_length = false;
    // chunked 请求会回填 content_length 并置位，这里必须一起复位，
    // 否则 keep-alive 的下一条请求会继承"有 Content-Length"的旧状态。
    // Chunked requests backfill content_length and set this flag; reset it here or the
    // next keep-alive request inherits a stale "has Content-Length" state.
    ishas_content_length = false;
    // chunked multipart 截断标志同样逐请求清零，否则 keep-alive 下一条请求会继承上一条的诊断状态。
    // Reset the truncation flag per request too, or the next keep-alive request inherits it.
    multipart_truncated = false;
    sessionfile_time     = 0;
    upload_length    = 0;
    mask_code        = 0;

    state.gzip              = false;
    state.deflate           = false;
    state.br                = false;
    state.avif              = false;
    state.webp              = false;
    state.zstd              = false;
    state.keepalive         = false;
    state.websocket         = false;
    state.upgradeconnection = false;
    state.rangebytes        = false;
    state.range_suffix      = false;
    state.range_has_end     = false;
    state.language[0]       = {0};
    state.version           = 0;
    state.port              = 0;
    state.ifmodifiedsince   = 0;
    state.rangebegin        = 0;
    state.rangeend          = 0;

    session.clear();

    //cookie send_cookie;
    send_cookie_lists.clear();
    send_header.clear();
    http2_send_header.clear();

    output.clear();
    // 释放文件所有权并清空发送进度，避免池化复用时继承上一个 HTTP/2 流的状态。
    // 块是内置成员，h1 peer 也照走这条复位（reset 对全默认字段是幂等的）；在途访问者
    // 仍可能经残留 weak_ptr 复用 peer 摸到这本账，所以只复位字段、对象随 peer 同生命周期。
    h2file.reset();
    h2send.reset();
    h2send.end_stream_queued.store(false, std::memory_order_release);
    h2send.recv_window = 0;
    sitepath.clear();
    sendfilename.clear();

    sendfiletype = 0;
    // linktype 逐请求复位。间隔任务的认领旗在登记项 timeloop_entry_t 上，不在本对象任何字段里，
    // php/fastcgi 分流改写 linktype 不会碰到任务；过去借 linktype==7 当认领旗的那段已彻底移除。
    linktype = 0;
    method = 0;
    httpv  = 0;
    // 两个 parser 都只在「段表非空」时给 isfile 赋值（http_parse.cpp:603、http2_parse.cpp:486），
    // 所以空段表请求（"/"）会沿用上一请求的取值。keep-alive 复用同一个 peer 时，
    // 这条链是 "/" → prefetch_routing 在 pathinfos.empty() 处提前 return，恰好读不到它才没出事。
    // 在这里复位，把「靠调用顺序才正确」换成「字段本身可信」：段表为空就是没有末段，
    // 也就不是文件型 URL，false 是它该有的值。
    isfile = false;

    // 路由预查留下的两份请求态跟着复位。prefetch_routing 入口也清一次，这里是第二道：
    // 一个「不进预查也能被读到」的字段，可信度不该建立在调用顺序上（同上面 isfile 那条理由）。
    prefetch_statfile.clear();
    route_exact_checked = false;

    user_code_handler_call.clear();
    flow_method.reset();
}

void httppeer::reset_for_reuse()
{
    clear();

    // 池里驻留的对象不属于任何一条连接，容量不该跟着上一条请求的大正文一直留着。
    // 阈值与 clear_peer_data() 同一把；keep-alive 内的 clear() 不收缩。
    if (output.capacity() > CONST_PEER_BUFFER_SHRINK_SIZE)
    {
        output.shrink_to_fit();
    }
    if (rawcontent.capacity() > CONST_PEER_BUFFER_SHRINK_SIZE)
    {
        rawcontent.shrink_to_fit();
    }

    // 这些标记在头解析里只被写 true，原先靠每条流新建对象的值初始化拿到 false。
    h2_method_seen    = false;
    h2_method_dup     = false;
    h2_scheme_seen    = false;
    h2_scheme_dup     = false;
    h2_path_seen      = false;
    h2_path_dup       = false;
    h2_authority_seen = false;
    h2_host_seen      = false;
    h2_regular_seen   = false;

    state.h2c               = false;
    state.accept_json       = false;
    state.accept_xml        = false;
    state.accept_html       = false;
    state.ifunmodifiedsince = 0;

    isssl         = false;
    reject_status = 0;

    client_ip.clear();
    server_ip.clear();
    client_port = 0;
    server_port = 0;

    // 间隔任务的状态整组在登记项 timeloop_entry_t 上，本对象上一个成员都没有，
    // 所以这里没有需要跟着清算的残留——entry 随表析构，peer 只被它强引用着（那正是禁池的原因）。
    linktype = 0;

    socket_session = nullptr;
    // 控制帧计数属于流级账本，clear()/发送重启都不碰它，只在彻底交回全局池时清算。
    assert(h2send.control_frames_pending.load(std::memory_order_acquire) == 0);
    h2send.control_frames_pending.store(0, std::memory_order_release);

    // 丢弃旗随复位一起清掉：本对象下一世允许正常回池
    no_repool = false;

    // struct stat 没有默认 reset，显式清零避免上一请求的 etag/mtime 泄漏到新响应
    memset(&fileinfo, 0, sizeof(fileinfo));
}

range_parse_t parse_range_header(std::string_view header_value, headstate_t &state)
{
    // 按 RFC 7233 解析首个 range 体（多段 range 只取首段）。
    // 语法不合法时清掉 rangebytes：h1 侧调用点会把它转成 400，h2 侧没有单条头
    // 错误通道，只能按「忽略该头」处理，留着 rangebytes 会发出没有 Content-Range 的 206。
    unsigned int j        = 0;
    unsigned int linesize = header_value.size();
    std::string buffer_value;
    for (; j < linesize; j++)
    {
        if (header_value[j] == 0x20)
        {
            continue;
        }
        if (header_value[j] == 0x3D)
        {
            j++;
            break;
        }
        buffer_value.push_back(header_value[j]);
    }
    if (!str_casecmp(buffer_value, "bytes"))
    {
        return range_parse_t::not_bytes;// 非 bytes 单位，忽略该头
    }

    auto parse_number = [&](unsigned long long &out) -> bool
    {
        // 位数上限必须每个数独立计：放在 lambda 外会变成"起点+终点合计 14 位"，
        // 于是 bytes=10485760-20971519（8+8 位）这种常见的 10 MB 以上分段请求被判语法错误。
        // The digit cap must be per-number: declaring it outside the lambda makes it
        // "start+end together ≤ 14 digits", so a common 8+8 digit range like
        // bytes=10485760-20971519 is rejected as a syntax error.
        unsigned int digits = 0;
        bool any            = false;
        for (; j < linesize; j++)
        {
            if (header_value[j] < 0x30 || header_value[j] > 0x39)
            {
                break;
            }
            if ((++digits) > 14)
            {
                return false;
            }
            out = out * 10 + static_cast<unsigned long long>(header_value[j] - 0x30);
            any = true;
        }
        return any;
    };

    // 单元循环只吞掉了 '=' 之前的空白；'=' 之后与 '-' 两侧同样是 OWS，一并容忍，
    // 否则 "bytes = 0-999" 会从「忽略该头」变成「语法不合法」，反而把 h1 打回 400。
    auto skip_ows = [&]()
    {
        while (j < linesize && header_value[j] == 0x20)
        {
            j++;
        }
    };

    state.rangebytes = true;
    skip_ows();
    if (j < linesize && header_value[j] == 0x2D)
    {
        // "bytes=-N"：取末尾 N 字节，N 暂存 rangeend，由 server 侧换算成绝对范围
        j++;
        skip_ows();
        if (!parse_number(state.rangeend))
        {
            state.rangebytes = false;
            return range_parse_t::syntax_error;
        }
        state.range_suffix  = true;
        state.range_has_end = true;
        return range_parse_t::applied;
    }

    if (!parse_number(state.rangebegin))
    {
        state.rangebytes = false;
        return range_parse_t::syntax_error;
    }
    skip_ows();
    if (j < linesize && header_value[j] == 0x2D)
    {
        j++;
        skip_ows();
        if (j < linesize && header_value[j] >= 0x30 && header_value[j] <= 0x39)
        {
            if (!parse_number(state.rangeend))
            {
                state.rangebytes = false;
                return range_parse_t::syntax_error;
            }
            state.range_has_end = true;
        }
    }
    return range_parse_t::applied;
}

// ---------------- 常规发送（Content-Length） ----------------
void httppeer::send_make_header()
{
    if (!isset_type())
    {
        type("application/octet-stream");
    }
    set_header("Cache-Control", "no-cache");
    // 未设 length() 时头生成即转 chunked 语义：h1 写 TE: chunked，正文由 send_make_body
    // 逐块成帧；h2 只省略 CL（线上不出现 chunked 成帧，流由 END_STREAM 收尾）。
    // 兜底方向对"后面其实没有正文"的调用同样安全：h1 收一个零长终止块，h2 空 DATA 即结束。
    // 304/204/1xx 无正文，排除在外（镜像 make_http1_header 的 CL 排除表）：给它们写
    // TE: chunked 再补终止块等于给无正文响应灌了消息体（RFC 9110 §15.4.5 / 9112 §6.1）。
    const bool bodyless = is_bodyless_status();
    if (!isset_length && !bodyless)
    {
        ischunked = true;
    }

    std::string header_str;
    if (httpv == 2)
    {
        // 无正文状态：END_STREAM 直接落 HEADERS，流就此收尾；后续 body/end 一律跳过，
        // 不再补空 DATA（END_STREAM 之后再发 DATA 会被对端判 PROTOCOL_ERROR）。
        header_str = make_http2_header(bodyless ? HTTP2_HEADER_END_STREAM : 0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        socket_session->send_writer(header_str, shared_from_this());
    }
}

void httppeer::send_make_body(std::string_view data)
{
    // 304/204/1xx 无消息体：业务即便误调正文也一律不发（h2 流已在 HEADERS 收尾）。
    if (is_bodyless_status())
    {
        return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            h2_send_data_payload(data);
        }
    }
    else if (ischunked)
    {
        // fallback：send_make_header 未见到 length()，头已声明 chunked，正文必须逐块成帧
        if (data.empty())
        {
            return;
        }
        if (socket_session)
        {
            std::string chunk;
            chunk.reserve(data.size() + 16);
            std::ostringstream ss;
            ss << std::hex << data.size();
            chunk.append(ss.str());
            chunk.append("\r\n");
            chunk.append(data);
            chunk.append("\r\n");
            socket_session->send_writer(chunk);
        }
    }
    else
    {
        if (socket_session)
        {
            socket_session->send_writer(data);
        }
    }
}

void httppeer::send_make_end()
{
    // 无正文状态：h2 流已在 HEADERS 带 END_STREAM 收尾，h1 无终止块可写，直接跳过；
    // 仍置 ischunked = true 让 server.cpp 短路返回，不再补任何帧。
    if (is_bodyless_status())
    {
        ischunked = true;
        return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            socket_session->http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else if (ischunked)
    {
        // fallback 模式补零长终止块
        if (socket_session)
        {
            socket_session->send_writer(std::string_view("0\r\n\r\n"));
        }
    }
    // HTTP/1.1: Content-Length 模式下，浏览器按长度读取完毕自动结束，无需额外操作
    // 发完后置 ischunked = true，让 server.cpp 那边直接返回
    ischunked = true;
}

asio::awaitable<void> httppeer::async_send_make_header()
{
    if (!isset_type())
    {
        type("application/octet-stream");
    }
    set_header("Cache-Control", "no-cache");
    // 同 send_make_header()：未设 length() 即转 chunked 语义；304/204/1xx 无正文，排除。
    const bool bodyless = is_bodyless_status();
    if (!isset_length && !bodyless)
    {
        ischunked = true;
    }

    std::string header_str;
    if (httpv == 2)
    {
        // 无正文状态：END_STREAM 落 HEADERS，后续 body/end 跳过，不补空 DATA。
        header_str = make_http2_header(bodyless ? HTTP2_HEADER_END_STREAM : 0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        co_await socket_session->async_send_writer(header_str, shared_from_this());
    }
    co_return;
}

asio::awaitable<void> httppeer::async_send_make_body(std::string_view data)
{
    // 304/204/1xx 无消息体：误调正文也一律不发（h2 流已在 HEADERS 收尾）。
    if (is_bodyless_status())
    {
        co_return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), data, 0x00);
        }
    }
    else if (ischunked)
    {
        // fallback：头已声明 chunked，正文逐块成帧
        if (data.empty())
        {
            co_return;
        }
        if (socket_session)
        {
            std::string chunk;
            chunk.reserve(data.size() + 16);
            std::ostringstream ss;
            ss << std::hex << data.size();
            chunk.append(ss.str());
            chunk.append("\r\n");
            chunk.append(data);
            chunk.append("\r\n");
            co_await socket_session->async_send_writer(chunk);
        }
    }
    else
    {
        if (socket_session)
        {
            co_await socket_session->async_send_writer(data);
        }
    }
    co_return;
}

asio::awaitable<void> httppeer::async_send_make_end()
{
    // 无正文状态：h2 流已在 HEADERS 收尾，h1 无终止块，跳过；仍置 ischunked 短路返回。
    if (is_bodyless_status())
    {
        ischunked = true;
        co_return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else if (ischunked)
    {
        // fallback 模式补零长终止块
        if (socket_session)
        {
            co_await socket_session->async_send_writer(std::string_view("0\r\n\r\n"));
        }
    }
    ischunked = true;
    co_return;
}

// ---------------- 流式发送（chunked transfer） ----------------
void httppeer::send_chunk_header()
{
    if (!isset_type())
    {
        type("application/octet-stream");
    }
    set_header("Cache-Control", "no-cache");
    ischunked = true;

    std::string header_str;
    if (httpv == 2)
    {
        header_str = make_http2_header(0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        socket_session->send_writer(header_str, shared_from_this());
    }
    ischunked = false;
}

void httppeer::send_chunk_body(std::string_view data)
{
    if (data.empty())
    {
        return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            h2_send_data_payload(data);
        }
    }
    else
    {
        std::string chunk;
        chunk.reserve(data.size() + 16);
        std::ostringstream ss;
        ss << std::hex << data.size();
        chunk.append(ss.str());
        chunk.append("\r\n");
        chunk.append(data);
        chunk.append("\r\n");

        if (socket_session)
        {
            socket_session->send_writer(chunk);
        }
    }
}

void httppeer::send_chunk_end()
{
    if (httpv == 2)
    {
        if (socket_session)
        {
            socket_session->http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else
    {
        if (socket_session)
        {
            socket_session->send_writer(std::string_view("0\r\n\r\n"));
        }
    }
    ischunked = true;
}

asio::awaitable<void> httppeer::async_send_chunk_header()
{
    if (!isset_type())
    {
        type("application/octet-stream");
    }
    set_header("Cache-Control", "no-cache");
    ischunked = true;

    std::string header_str;
    if (httpv == 2)
    {
        header_str = make_http2_header(0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        co_await socket_session->async_send_writer(header_str, shared_from_this());
    }
    ischunked = false;
    co_return;
}

asio::awaitable<void> httppeer::async_send_chunk_body(std::string_view data)
{
    if (data.empty())
    {
        co_return;
    }
    if (httpv == 2)
    {
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), data, 0x00);
        }
    }
    else
    {
        std::string chunk;
        chunk.reserve(data.size() + 16);
        std::ostringstream ss;
        ss << std::hex << data.size();
        chunk.append(ss.str());
        chunk.append("\r\n");
        chunk.append(data);
        chunk.append("\r\n");

        if (socket_session)
        {
            co_await socket_session->async_send_writer(chunk);
        }
    }
    co_return;
}

asio::awaitable<void> httppeer::async_send_chunk_end()
{
    if (httpv == 2)
    {
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else
    {
        if (socket_session)
        {
            co_await socket_session->async_send_writer(std::string_view("0\r\n\r\n"));
        }
    }
    ischunked = true;
    co_return;
}

asio::awaitable<void> httppeer::async_make_sse_header()
{
    type("text/event-stream");
    set_header("Cache-Control", "no-cache");
    set_header("Last-Modified", header_gmttime((unsigned long long)fileinfo.st_mtime));
    if (!etag.empty())
    {
        set_header("ETag", etag);
    }
    ischunked = true;
    // Transfer-Encoding: chunked 和 Connection 由 make_http1_header 根据 ischunked/keepalive 自动添加

    std::string header_str;
    if (httpv == 2)
    {
        header_str = make_http2_header(0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        co_await socket_session->async_send_writer(header_str, shared_from_this());
    }
    co_return;
}

void httppeer::make_sse_header()
{
    type("text/event-stream");
    set_header("Cache-Control", "no-cache");
    set_header("Last-Modified", header_gmttime((unsigned long long)fileinfo.st_mtime));
    if (!etag.empty())
    {
        set_header("ETag", etag);
    }
    ischunked = true;

    std::string header_str;
    if (httpv == 2)
    {
        header_str = make_http2_header(0, false);
    }
    else
    {
        header_str = make_http1_header();
        header_str.append("\r\n");
    }

    if (socket_session)
    {
        socket_session->send_writer(header_str, shared_from_this());
    }
}

asio::awaitable<void> httppeer::async_make_sse_body(std::string_view data)
{
    std::string sse_data;
    sse_data.reserve(data.size() + 8);
    sse_data.append("data: ");
    sse_data.append(data);
    sse_data.append("\n\n");

    if (httpv == 2)
    {
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), sse_data, 0x00);
        }
    }
    else
    {
        std::string chunk;
        chunk.reserve(sse_data.size() + 16);
        std::ostringstream ss;
        ss << std::hex << sse_data.size();
        chunk.append(ss.str());
        chunk.append("\r\n");
        chunk.append(sse_data);
        chunk.append("\r\n");

        if (socket_session)
        {
            co_await socket_session->async_send_writer(chunk);
        }
    }
    co_return;
}

void httppeer::make_sse_body(std::string_view data)
{
    std::string sse_data;
    sse_data.reserve(data.size() + 8);
    sse_data.append("data: ");
    sse_data.append(data);
    sse_data.append("\n\n");

    if (httpv == 2)
    {
        if (socket_session)
        {
            h2_send_data_payload(sse_data);
        }
    }
    else
    {
        std::string chunk;
        chunk.reserve(sse_data.size() + 16);
        std::ostringstream ss;
        ss << std::hex << sse_data.size();
        chunk.append(ss.str());
        chunk.append("\r\n");
        chunk.append(sse_data);
        chunk.append("\r\n");

        if (socket_session)
        {
            socket_session->send_writer(chunk);
        }
    }
}

asio::awaitable<void> httppeer::async_make_sse_end()
{
    if (httpv == 2)
    {
        // 发送空 DATA 帧，END_STREAM 标志
        if (socket_session)
        {
            co_await socket_session->async_http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else
    {
        // HTTP/1.1 chunked 结束标记
        if (socket_session)
        {
            co_await socket_session->async_send_writer(std::string_view("0\r\n\r\n"));
        }
    }
    co_return;
}

void httppeer::make_sse_end()
{
    if (httpv == 2)
    {
        if (socket_session)
        {
            socket_session->http2_send_data_payload(shared_from_this(), std::string_view(), HTTP2_DATA_END_STREAM);
        }
    }
    else
    {
        if (socket_session)
        {
            socket_session->send_writer(std::string_view("0\r\n\r\n"));
        }
    }
}

}// namespace http
