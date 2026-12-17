#ifndef STATIC_MEM_CACHE_HPP
#define STATIC_MEM_CACHE_HPP

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <utility>
#include <vector>
#include <zlib.h>

// 内部依赖：brotli 编码器和 server 全局变量访问，都是 vendor 内头，
// 加在这里让 try_compressed 的 inline 实现能直接用。
// Internal deps: brotli encoder and server global state access — both
// vendor-local headers, included here so the try_compressed inline body
// can call them without a separate .cpp.
#include "https_brotli.h"
#include "server_localvar.h"

namespace http
{

// 静态文件进内存缓存（L1）的单文件大小上限：运行期由 serverconfig 的
// static_cache_file_size(KB) 注入，缺键 512K 保持旧行为，解析期钳在 [512K, 8192K]。
// 只决定是否进内存缓存；落盘压缩的上限仍是 send_compress 里原有的 16M。
inline std::size_t STATIC_MEM_MAX_FILE_SIZE = 512 * 1024;
// 运行期由 serverconfig 注入默认值 1024/512
inline std::size_t STATIC_MEM_MAX_ENTRIES   = 1024;
// 本地表硬上限（线程私有环形 LRU）
inline std::size_t STATIC_MEM_LOCAL_MAX_ENTRIES = 512;
inline constexpr std::uint64_t STATIC_MEM_GHOST_CREDIT_MAX = 5;

// 框架侧实现（server.cpp）：把压缩正文写入 temp/statichtml 的 L2 缓存目录。
// 业务预热只传源文件路径、路由 stat 和正文；缓存目录、分桶与文件名由框架负责。
bool static_mem_cache_write_compressed(const std::string &abs_path, const struct stat &st,
                                       const std::string &body, bool want_br);

inline std::int64_t mem_st_mtime_sec(const struct stat &st)
{
#if defined(__APPLE__)
    return static_cast<std::int64_t>(st.st_mtimespec.tv_sec);
#elif defined(_WIN32)
    return static_cast<std::int64_t>(st.st_mtime);
#else
    return static_cast<std::int64_t>(st.st_mtim.tv_sec);
#endif
}

inline std::int64_t mem_st_mtime_nsec(const struct stat &st)
{
#if defined(__APPLE__)
    return static_cast<std::int64_t>(st.st_mtimespec.tv_nsec);
#elif defined(_WIN32)
    return 0;
#else
    return static_cast<std::int64_t>(st.st_mtim.tv_nsec);
#endif
}

// Windows CRT 没有 POSIX S_ISREG 宏，用等价的 _S_IFREG 掩码定义
inline bool mem_st_isreg(const struct stat &st)
{
#if defined(_WIN32)
    return (st.st_mode & _S_IFMT) == _S_IFREG;
#else
    return S_ISREG(st.st_mode) != 0;
#endif
}

// 条目发布后不可变：任何更新都是新条目整体替换 map 槽，
// 发送方持有旧指针继续发完，不受换表影响。
struct static_mem_entry
{
    std::shared_ptr<const std::string> raw;
    std::shared_ptr<const std::string> br_body;
    std::shared_ptr<const std::string> gzip_body;
    std::int64_t  mtime_sec  = 0;
    std::int64_t  mtime_nsec = 0;
    std::uint64_t file_size  = 0;
    unsigned int  add_time   = 0;
    std::uint64_t add_order  = 0;   // 全局发布序号，淘汰游标依据（复活条目可被豁免跳过）
    unsigned char hot_credit = 0;   // 复活级数，决定 add_order 豁免量

    bool match_version(const struct stat &st) const
    {
        return file_size  == static_cast<std::uint64_t>(st.st_size)
            && mtime_sec  == mem_st_mtime_sec(st)
            && mtime_nsec == mem_st_mtime_nsec(st);
    }
};

inline std::shared_mutex static_mem_mtx;
inline std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_cache_map;
inline std::uint64_t static_mem_add_order = 0;
// 历史删除游标：本地表改发布序环形 LRU 后已无读端，先注释保留痕迹。
// inline std::atomic<std::uint64_t> static_mem_evict_cursor{0};
inline thread_local std::vector<std::uint64_t> static_mem_evict_orders;  // nth_element 写锁内复用

// 淘汰留痕（ghost）：path -> 复活级数 + 版本戳。
// 同版本复活 = 热度信号，在 store_raw 里兑现为 add_order 豁免；改版按冷文件处理。
struct static_mem_ghost_rec
{
    std::uint64_t credit     = 0;
    std::int64_t  mtime_sec  = 0;
    std::int64_t  mtime_nsec = 0;
    std::uint64_t file_size  = 0;
};
inline std::unordered_map<std::string, static_mem_ghost_rec> static_mem_ghost_map;
inline std::deque<std::string> static_mem_ghost_ring;  // 与 map 同生同灭（消费/溢出同步删）

// 淘汰条目留痕：信用 +1（封顶 MAX），版本戳写死。
inline void static_mem_ghost_record(const std::string &path, const static_mem_entry &gone)
{
    const std::size_t ghost_cap = STATIC_MEM_MAX_ENTRIES / 2;
    if (ghost_cap == 0)
        return;

    static_mem_ghost_rec rec;
    rec.credit     = std::min<std::uint64_t>(gone.hot_credit + 1, STATIC_MEM_GHOST_CREDIT_MAX);
    rec.mtime_sec  = gone.mtime_sec;
    rec.mtime_nsec = gone.mtime_nsec;
    rec.file_size  = gone.file_size;

    auto it = static_mem_ghost_map.find(path);
    if (it == static_mem_ghost_map.end())
    {
        static_mem_ghost_ring.push_back(path);
        if (static_mem_ghost_ring.size() > ghost_cap)
        {
            static_mem_ghost_map.erase(static_mem_ghost_ring.front());  // 同生同灭：pop 同步删 map
            static_mem_ghost_ring.pop_front();
        }
        static_mem_ghost_map.emplace(path, rec);
    }
    else
    {
        // 活痕按设计应在 store_raw 复活时被消费；这里防御性保留并刷新环位，
        // 否则未来若有新路径漏消费，旧环位会按 path 提前删掉这条更新的痕。
        it->second = rec;
        auto rit = std::find(static_mem_ghost_ring.begin(), static_mem_ghost_ring.end(), path);
        if (rit != static_mem_ghost_ring.end())
            static_mem_ghost_ring.erase(rit);
        static_mem_ghost_ring.push_back(path);
        if (static_mem_ghost_ring.size() > ghost_cap)
        {
            static_mem_ghost_map.erase(static_mem_ghost_ring.front());
            static_mem_ghost_ring.pop_front();
        }
    }
}

// 超限淘汰：收集 add_order → nth_element 找第 need 小的名次 → 单遍删 order <= target。
// 固定两遍，杜绝旧 while 在豁免密集时的空扫尖刺。
inline void static_mem_evict_oldest_if_over_limit()
{
    const std::size_t total = static_mem_cache_map.size();
    if (total <= STATIC_MEM_MAX_ENTRIES)
        return;
    const std::size_t need = total - STATIC_MEM_MAX_ENTRIES;

    // 收集全表 add_order 到 thread_local 复用的缓冲区
    auto &orders = static_mem_evict_orders;
    orders.clear();
    orders.reserve(total);
    for (const auto &kv : static_mem_cache_map)
        orders.push_back(kv.second->add_order);

    // nth_element 定点找第 need 小的，O(N)
    std::nth_element(orders.begin(), orders.begin() + (need - 1), orders.end());
    const std::uint64_t target = orders[need - 1];
    // 历史删除游标已无读端：本地表用环形 LRU，淘汰只用本轮 target。
    // static_mem_evict_cursor.store(target, std::memory_order_release);

    // 单遍淘汰，被踢条目先留 ghost 痕再从 map 擦除
    for (auto it = static_mem_cache_map.begin(); it != static_mem_cache_map.end(); )
    {
        if (it->second->add_order <= target)
        {
            static_mem_ghost_record(it->first, *it->second);
            it = static_mem_cache_map.erase(it);
        }
        else
            ++it;
    }
}

// 每线程热点表：稳态命中完全无锁。
inline thread_local std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_local_map;
// 发布序环形 LRU（代际号判位）：同指针 republish 是常态（lookup 回落命中重发布、
// attach_both 槽复用），用代际号判位而非指针判等，避免旧环位弹出时误杀活条目。
inline thread_local std::unordered_map<std::string, std::uint64_t> static_mem_local_gen;
inline thread_local std::deque<std::pair<std::string, std::uint64_t>> static_mem_local_ring;
inline thread_local std::uint64_t static_mem_local_gen_seq = 0;

inline void static_mem_local_publish(const std::string &path, const std::shared_ptr<const static_mem_entry> &entry)
{
    auto &lm = static_mem_local_map;
    auto &gen = static_mem_local_gen;
    auto &ring = static_mem_local_ring;

    // map 写入 + 新代际号登记 + 环尾入队
    lm[path] = entry;
    const std::uint64_t g = ++static_mem_local_gen_seq;
    gen[path] = g;
    ring.emplace_back(path, g);

    // 超硬上限从环头弹，代际号仍匹配才真删（旧环位自动作废）
    while (ring.size() > STATIC_MEM_LOCAL_MAX_ENTRIES)
    {
        const auto &[old_path, old_gen] = ring.front();
        auto git = gen.find(old_path);
        if (git != gen.end() && git->second == old_gen)
        {
            gen.erase(git);
            lm.erase(old_path);
        }
        ring.pop_front();
    }
}

inline std::shared_ptr<const static_mem_entry> static_mem_lookup(const std::string &path, const struct stat &st)
{
    // L1：线程私有表，零锁零拷贝
    auto &lm = static_mem_local_map;
    auto lit = lm.find(path);
    if (lit != lm.end())
    {
        if (lit->second->match_version(st))
            return lit->second;
        lm.erase(lit);
        static_mem_local_gen.erase(path);   // 与 gen 表同步摘除，不留残影
    }

    // L2：全局表 shared_lock，命中后 republish 回 L1
    std::shared_ptr<const static_mem_entry> hit;
    {
        std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it != static_mem_cache_map.end() && it->second->match_version(st))
            hit = it->second;
    }
    if (hit)
        static_mem_local_publish(path, hit);
    return hit;
}

inline std::shared_ptr<const static_mem_entry> static_mem_store_raw(const std::string &path, const struct stat &st, std::string content)
{
    auto entry      = std::make_shared<static_mem_entry>();
    entry->raw      = std::make_shared<const std::string>(std::move(content));
    entry->mtime_sec   = mem_st_mtime_sec(st);
    entry->mtime_nsec  = mem_st_mtime_nsec(st);
    entry->file_size   = static_cast<std::uint64_t>(st.st_size);
    entry->add_time    = http::timeid();

    std::shared_ptr<const static_mem_entry> pub(entry);
    std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
    entry->add_order = ++static_mem_add_order;

    // Ghost 复活兑现：痕在 + 版本戳一致 ⇒ 热度信号，豁免 add_order 前跳
    auto git = static_mem_ghost_map.find(path);
    if (git != static_mem_ghost_map.end())
    {
        const static_mem_ghost_rec rec = git->second;
        static_mem_ghost_map.erase(git);
        // 痕消费即摘环（环-map 同生同灭，防止残留位 pop 时误杀新痕）
        auto rfit = std::find(static_mem_ghost_ring.begin(),
                              static_mem_ghost_ring.end(), path);
        if (rfit != static_mem_ghost_ring.end())
            static_mem_ghost_ring.erase(rfit);
        if (rec.credit > 0 && rec.file_size == entry->file_size &&
            rec.mtime_sec == entry->mtime_sec && rec.mtime_nsec == entry->mtime_nsec)
        {
            entry->hot_credit = static_cast<unsigned char>(rec.credit);
            entry->add_order += (STATIC_MEM_MAX_ENTRIES / 10) * rec.credit;
        }
    }

    // 发布 + 超限淘汰 + 解锁
    static_mem_cache_map[path] = pub;
    static_mem_evict_oldest_if_over_limit();
    lk.unlock();

    // L1 备忘（本线程下次请求零锁命中）
    static_mem_local_publish(path, pub);
    return pub;
}

// 单 codec 压缩体发布：基于当前可见条目复制一份、挂上新正文、整体替换。
// 快照失效则不进缓存、直接返回独立正文；同 codec 已被其他线程发布过就复用那份。
inline std::shared_ptr<const std::string> static_mem_attach_br(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, std::string br)
{
    std::shared_ptr<const static_mem_entry> fresh;
    std::shared_ptr<const std::string> body;
    {
        std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        // 快照失效：不进缓存，返回独立正文
        if (it == static_mem_cache_map.end() || !it->second->match_version(st))
            return std::make_shared<const std::string>(std::move(br));
        if (it->second->br_body)
        {
            // 他线程已发布 br：复用那份
            entry = it->second;
            body  = it->second->br_body;
            fresh = it->second;
        }
        else
        {
            // 复制旧条目 → 挂 br_body → 整体替换 map 槽
            auto next     = std::make_shared<static_mem_entry>(*it->second);
            body          = std::make_shared<const std::string>(std::move(br));
            next->br_body = body;
            fresh         = std::shared_ptr<const static_mem_entry>(next);
            static_mem_cache_map[path] = fresh;
            entry = fresh;
        }
    }
    static_mem_local_publish(path, fresh);
    return body;
}

inline std::shared_ptr<const std::string> static_mem_attach_gzip(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, std::string gzip)
{
    std::shared_ptr<const static_mem_entry> fresh;
    std::shared_ptr<const std::string> body;
    {
        std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it == static_mem_cache_map.end() || !it->second->match_version(st))
            return std::make_shared<const std::string>(std::move(gzip));
        if (it->second->gzip_body)
        {
            entry = it->second;
            body  = it->second->gzip_body;
            fresh = it->second;
        }
        else
        {
            auto next       = std::make_shared<static_mem_entry>(*it->second);
            body            = std::make_shared<const std::string>(std::move(gzip));
            next->gzip_body = body;
            fresh           = std::shared_ptr<const static_mem_entry>(next);
            static_mem_cache_map[path] = fresh;
            entry = fresh;
        }
    }
    static_mem_local_publish(path, fresh);
    return body;
}

// 双压合并发布：一次写锁补齐两个 codec 槽，取代 attach_br + attach_gzip 的两轮锁。
inline void static_mem_attach_both(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st,
    std::string *br, std::string *gzip,
    std::shared_ptr<const std::string> &br_body, std::shared_ptr<const std::string> &gzip_body)
{
    if (!br && !gzip)
        return;
    std::shared_ptr<static_mem_entry> pub;   // 可变指针，发布时隐式转 const 入表
    {
        std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        // 快照失效：不进缓存，两个正文独立成体照发
        if (it == static_mem_cache_map.end() || !it->second->match_version(st))
        {
            if (br)   br_body   = std::make_shared<const std::string>(std::move(*br));
            if (gzip) gzip_body = std::make_shared<const std::string>(std::move(*gzip));
            return;
        }
        auto cur = it->second;

        // br 槽处理：已被其他线程发布 → 复用；未挂 → 复制旧条目补齐
        if (br)
        {
            if (cur->br_body)
                br_body = cur->br_body;
            else
            {
                if (!pub)
                    pub = std::make_shared<static_mem_entry>(*cur);
                br_body      = std::make_shared<const std::string>(std::move(*br));
                pub->br_body = br_body;
            }
        }
        // gzip 槽处理同上
        if (gzip)
        {
            if (cur->gzip_body)
                gzip_body = cur->gzip_body;
            else
            {
                if (!pub)
                    pub = std::make_shared<static_mem_entry>(*cur);
                gzip_body      = std::make_shared<const std::string>(std::move(*gzip));
                pub->gzip_body = gzip_body;
            }
        }

        if (pub)
        {
            static_mem_cache_map[path] = pub;
            entry = pub;
        }
        else
            entry = cur;   // 双槽都已在：同步本地引用
    }
    static_mem_local_publish(path, entry);
}

// 读文件：st_io 是可写引用——读后发现改版时就地刷新为新 stat 再返回 false，
// 调用方元数据（etag/Content-Length）随之自洽。
inline bool static_mem_read_file(const std::string &path, struct stat &st_io, std::string &out)
{
    // 进内存缓存前的统一大小门槛：运行期值（static_cache_file_size，默认 512K）。
    if (static_cast<std::size_t>(st_io.st_size) > STATIC_MEM_MAX_FILE_SIZE)
        return false;

    std::FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp)
        return false;

    out.resize(static_cast<std::size_t>(st_io.st_size));
    std::size_t nread = std::fread(out.data(), 1, out.size(), fp);
    std::fclose(fp);
    if (nread != out.size())
    {
        out.clear();
        return false;
    }

    // 读后二次校验：期间文件被替换则放弃本次读取，刷新 st_io 供调用方回退
    struct stat after {};
    if (::stat(path.c_str(), &after) == 0 &&
        (after.st_size != st_io.st_size ||
         mem_st_mtime_sec(after) != mem_st_mtime_sec(st_io) ||
         mem_st_mtime_nsec(after) != mem_st_mtime_nsec(st_io)))
    {
        out.clear();
        st_io = after;
        return false;
    }
    return true;
}

// 读入内存的压缩体（≤STATIC_MEM_MAX_FILE_SIZE，默认 512K）O(1) 完整性校验。框架写入是 tmp+rename 原子落盘且校验
// fwrite 返回值，稳定的截断文件只能来自外部篡改 / 磁盘损坏。
// gzip 尾部有 8 字节 trailer：CRC32 + ISIZE（原始长度 mod 2^32），比对末 4 字节与
// 源长即可截断检测，不需解压；
// brotli 流没有总长字段和校验和，截断只能全量解码才发现，命中路径代价不值，
// br 此处放弃校验——上层按 miss 走压缩回退，rename 覆盖 L2 自愈。
inline bool static_cache_compressed_body_intact(const std::string &body, bool is_br,
                                                std::uint64_t source_len)
{
    if (is_br)
        return true;
    if (body.size() < 18)  // 空正文 gzip = 10B header + 8B trailer
        return false;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(body.data());
    if (p[0] != 0x1f || p[1] != 0x8b)
        return false;
    const std::uint32_t isize =
        static_cast<std::uint32_t>(p[body.size() - 4]) |
        (static_cast<std::uint32_t>(p[body.size() - 3]) << 8) |
        (static_cast<std::uint32_t>(p[body.size() - 2]) << 16) |
        (static_cast<std::uint32_t>(p[body.size() - 1]) << 24);
    return isize == static_cast<std::uint32_t>(source_len & 0xffffffffull);
}

// ==== 热身版（arena hotcachestaticfile）：只查源旁 <path>.br/.gz ====
// 运维预压产物，跑分热身场景下源旁兄弟文件是唯一来源。
// Warm-up version: source-side <path>.br/.gz only. Ops pre-compressed only.
inline std::shared_ptr<const std::string> static_mem_load_sibling(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st, bool want_br)
{
    // 并发收口：冷启动时同文件 N 个请求在槽未命中的同一刻来探兄弟文件，
    // 先拿读锁查全局表——已有线程发布过就复用那份，把重复读盘收敛到 O(1)。
    if (entry)
    {
        std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it != static_mem_cache_map.end() && it->second->match_version(st))
        {
            auto slot = want_br ? it->second->br_body : it->second->gzip_body;
            if (slot)
            {
                entry = it->second;
                lk.unlock();
                static_mem_local_publish(path, entry);
                return slot;
            }
        }
    }

    // 源旁兄弟文件
    const std::string sib_path = want_br ? path + ".br" : path + ".gz";
    struct stat sib_st {};
    if (::stat(sib_path.c_str(), &sib_st) == 0 && mem_st_isreg(sib_st) &&
        sib_st.st_size > 0 &&
        static_cast<std::size_t>(sib_st.st_size) <= STATIC_MEM_MAX_FILE_SIZE)
    {
        std::string body;
        if (static_mem_read_file(sib_path, sib_st, body) &&
            static_cache_compressed_body_intact(body, want_br,
                                                static_cast<std::uint64_t>(st.st_size)))
            return want_br ? static_mem_attach_br(entry, path, st, std::move(body))
                           : static_mem_attach_gzip(entry, path, st, std::move(body));
    }
    return nullptr;
}

// 预热合并探测：一次探源旁两个兄弟文件（<path>.br + <path>.gz），读齐后一次 attach_both。
inline bool static_mem_load_sibling_both(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st,
    std::shared_ptr<const std::string> *br_body = nullptr,
    std::shared_ptr<const std::string> *gzip_body = nullptr)
{
    if (entry)
    {
        std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it != static_mem_cache_map.end() && it->second->match_version(st) &&
            it->second->br_body && it->second->gzip_body)
        {
            entry = it->second;
            if (br_body)   *br_body   = it->second->br_body;
            if (gzip_body) *gzip_body = it->second->gzip_body;
            lk.unlock();
            static_mem_local_publish(path, entry);
            return true;
        }
    }

    std::string br_in, gz_in;
    std::string *bp = nullptr, *gp = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        const bool want_br = (i == 0);
        const std::string sib_path = want_br ? path + ".br" : path + ".gz";
        struct stat sib_st {};
        if (::stat(sib_path.c_str(), &sib_st) != 0 || !mem_st_isreg(sib_st) ||
            sib_st.st_size <= 0 ||
            static_cast<std::size_t>(sib_st.st_size) > STATIC_MEM_MAX_FILE_SIZE)
            continue;
        std::string &slot = want_br ? br_in : gz_in;
        if (!static_mem_read_file(sib_path, sib_st, slot))
            continue;
        if (!static_cache_compressed_body_intact(slot, want_br,
                                                 static_cast<std::uint64_t>(st.st_size)))
            continue;
        if (want_br) bp = &br_in;
        else         gp = &gz_in;
    }
    if (!bp && !gp)
        return false;

    std::shared_ptr<const std::string> br_out, gz_out;
    static_mem_attach_both(entry, path, st, bp, gp, br_out, gz_out);
    if (br_body)   *br_body   = br_out;
    if (gzip_body) *gzip_body = gz_out;
    return true;
}

// ==== 业务专用入口：源旁优先，命中后顺手镜像进框架 L2 ====
// 与框架 runtime 版（L2 优先）刻意相反：业务手动缓存以运维放在源目录旁的
// <path>.br/.gz 为准，读到即挂 L1 并写一份进 temp/statichtml；写盘细节仍由框架负责。
inline std::shared_ptr<const std::string> static_mem_load_sibling_business(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st, bool want_br)
{
    std::shared_ptr<const std::string> body = static_mem_load_sibling(entry, path, st, want_br);
    if (body)
        static_mem_cache_write_compressed(path, st, *body, want_br);
    return body;
}

inline bool static_mem_load_sibling_business_both(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st)
{
    std::shared_ptr<const std::string> br_out, gzip_out;
    if (!static_mem_load_sibling_both(entry, path, st, &br_out, &gzip_out))
        return false;

    // 返回值表示“找到并挂载了压缩体”，不表示 L2 镜像是否写成：
    // 写盘失败只影响持久化，不影响本次预热命中。
    bool hit = false;
    if (br_out)
    {
        hit = true;
        static_mem_cache_write_compressed(path, st, *br_out, true);
    }
    if (gzip_out)
    {
        hit = true;
        static_mem_cache_write_compressed(path, st, *gzip_out, false);
    }
    return hit;
}

// 预热一站式入口：保留旧名字，语义即业务源旁优先 + L2 镜像；返回是否命中源旁压缩体。
inline bool static_mem_warmup_compressed_both(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st)
{
    return static_mem_load_sibling_business_both(entry, path, st);
}

// ==== 运行时版（server HTTP1/HTTP2）：框架默认 L2 优先，源旁兜底 ====
// 调用方已先查源文件（raw L1）。这里按 L1 codec 槽 → L2 temp/statichtml →
// 源旁 .br/.gz 的顺序找压缩体，最后才回退进程内压缩。两个来源都挂 L1 codec 槽。
// Runtime version: L2 disk cache (temp/statichtml) first, then source-side.
inline std::shared_ptr<const std::string> static_mem_load_sibling_runtime(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st, bool want_br,
    const std::string &l2_sibling_path,
    bool *l2_existed_but_too_big = nullptr)
{
    // 并发收口（同热身版）
    if (entry)
    {
        std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it != static_mem_cache_map.end() && it->second->match_version(st))
        {
            auto slot = want_br ? it->second->br_body : it->second->gzip_body;
            if (slot)
            {
                entry = it->second;
                lk.unlock();
                static_mem_local_publish(path, entry);
                return slot;
            }
        }
    }

    // 来源 1：框架默认 L2 磁盘缓存 temp/statichtml/<hash>.<size>_<mtime>.[br|gzip]
    // 超过内存上限的 L2 文件不读进 L1（交给 compress 的 fp 流式命中），但要通过
    // l2_existed_but_too_big 告诉调用方：它不是“不存在”，compress 不能跳过 exists。
    if (!l2_sibling_path.empty())
    {
        struct stat l2_st {};
        if (::stat(l2_sibling_path.c_str(), &l2_st) == 0 && mem_st_isreg(l2_st) &&
            l2_st.st_size > 0)
        {
            if (static_cast<std::size_t>(l2_st.st_size) <= STATIC_MEM_MAX_FILE_SIZE)
            {
                std::string body;
                if (static_mem_read_file(l2_sibling_path, l2_st, body) &&
                    static_cache_compressed_body_intact(body, want_br,
                                                        static_cast<std::uint64_t>(st.st_size)))
                    return want_br ? static_mem_attach_br(entry, path, st, std::move(body))
                                   : static_mem_attach_gzip(entry, path, st, std::move(body));
            }
            else if (l2_existed_but_too_big)
                *l2_existed_but_too_big = true;
        }
    }

    // 来源 2：源旁兄弟文件（L2 miss 后再查，运维预压产物兜底）。
    // 只吃 ≤STATIC_MEM_MAX_FILE_SIZE 的压缩体属框架设计（用户裁定 2026-12-10）：
    // 更大的源旁预压产物刻意忽略，回退进程内压缩落 L2 后由流式路命中，一次代价。
    const std::string sib_path = want_br ? path + ".br" : path + ".gz";
    struct stat sib_st {};
    if (::stat(sib_path.c_str(), &sib_st) == 0 && mem_st_isreg(sib_st) &&
        sib_st.st_size > 0 &&
        static_cast<std::size_t>(sib_st.st_size) <= STATIC_MEM_MAX_FILE_SIZE)
    {
        std::string body;
        if (static_mem_read_file(sib_path, sib_st, body) &&
            static_cache_compressed_body_intact(body, want_br,
                                                static_cast<std::uint64_t>(st.st_size)))
            return want_br ? static_mem_attach_br(entry, path, st, std::move(body))
                           : static_mem_attach_gzip(entry, path, st, std::move(body));
    }
    return nullptr;
}

// ==== 运行时双 codec API（当前无调用方，保留）====
// 框架请求路径目前按 Accept-Encoding 每次只取一个 codec，走单 codec 版
// static_mem_load_sibling_runtime()。本函数保留为未来批量双栈预热/诊断接口：
// 顺序与单 codec 版一致（L1 双槽 → L2 → 源旁），超过 STATIC_MEM_MAX_FILE_SIZE
// 的 L2 文件不读入内存；若调用方随后进入 http2_co_send_compress()，请使用默认的
// l2_already_missed=false，让大 L2 的 fp 流式命中仍然生效；也可用新增的
// l2_existed_but_too_big 出参显式传给 compress 的取反值。
inline bool static_mem_load_sibling_both_runtime(
    std::shared_ptr<const static_mem_entry> &entry,
    const std::string &path, const struct stat &st,
    const std::string &l2_br_path, const std::string &l2_gz_path,
    bool *l2_existed_but_too_big = nullptr)
{
    if (entry)
    {
        std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it != static_mem_cache_map.end() && it->second->match_version(st) &&
            it->second->br_body && it->second->gzip_body)
        {
            entry = it->second;
            lk.unlock();
            static_mem_local_publish(path, entry);
            return true;
        }
    }

    std::string br_in, gz_in;
    std::string *bp = nullptr, *gp = nullptr;
    for (int i = 0; i < 2; ++i)
    {
        const bool want_br = (i == 0);
        std::string &slot = want_br ? br_in : gz_in;
        const std::string &l2_path = want_br ? l2_br_path : l2_gz_path;

        bool found = false;
        // 来源 1：框架默认 L2（超过内存上限的不读入，交给调用方 fp 流式命中）
        if (!l2_path.empty())
        {
            struct stat l2_st {};
            if (::stat(l2_path.c_str(), &l2_st) == 0 && mem_st_isreg(l2_st) &&
                l2_st.st_size > 0)
            {
                if (static_cast<std::size_t>(l2_st.st_size) <= STATIC_MEM_MAX_FILE_SIZE)
                {
                    if (static_mem_read_file(l2_path, l2_st, slot) &&
                        static_cache_compressed_body_intact(slot, want_br,
                                                            static_cast<std::uint64_t>(st.st_size)))
                        found = true;
                }
                else if (l2_existed_but_too_big)
                    *l2_existed_but_too_big = true;
            }
        }
        // 来源 2：源旁兄弟文件（L2 miss 时兜底）
        if (!found)
        {
            const std::string sib_path = want_br ? path + ".br" : path + ".gz";
            struct stat sib_st {};
            if (::stat(sib_path.c_str(), &sib_st) == 0 && mem_st_isreg(sib_st) &&
                sib_st.st_size > 0 &&
                static_cast<std::size_t>(sib_st.st_size) <= STATIC_MEM_MAX_FILE_SIZE)
            {
                if (static_mem_read_file(sib_path, sib_st, slot) &&
                    static_cache_compressed_body_intact(slot, want_br,
                                                        static_cast<std::uint64_t>(st.st_size)))
                    found = true;
            }
        }
        if (found)
            want_br ? (bp = &br_in) : (gp = &gz_in);
    }
    if (!bp && !gp)
        return false;

    std::shared_ptr<const std::string> br_out, gz_out;
    static_mem_attach_both(entry, path, st, bp, gp, br_out, gz_out);
    return true;
}

// 目录预压缩入口：递归扫描指定目录下的普通文件，逐个处理：
//   1. 先查同目录源旁兄弟文件 <abs>.br / <abs>.gz（运维预压产物优先）
//   2. 兄弟不存在 → 进程内现压 gzip + brotli
//   3. 无论哪种来源，压缩正文落进 temp/statichtml L2 磁盘缓存
// 全程不挂 L1 内存缓存，只做磁盘预热。
// Pre-compress directory: walk dir, for each regular file:
//   1. Prefer source-side siblings (<abs>.br / <abs>.gz) if present
//   2. Fall back to in-process gzip + brotli compression
//   3. Write result into temp/statichtml L2 disk cache
// No L1 memory entries are created — disk warm-up only.
// 返回值：成功处理的文件数；目录不存在 / L2 开关关闭时返回 0。
inline std::size_t try_compressed(const std::string &dir)
{
    namespace fs = std::filesystem;
    server_loaclvar &static_server_var = get_server_global_var();
    if (!static_server_var.static_file_compress_cache || static_server_var.temp_path.empty())
        return 0;

    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
        return 0;

    std::size_t count = 0;
    fs::recursive_directory_iterator it(
        dir, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec))
    {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;

        const std::string abs_path = it->path().string();
        // 跳过已经是压缩产物的 .br / .gz 自身，避免把压缩文件再压一遍。
        if (abs_path.size() >= 3 && abs_path.compare(abs_path.size() - 3, 3, ".br") == 0) continue;
        if (abs_path.size() >= 4 && abs_path.compare(abs_path.size() - 4, 4, ".gz") == 0) continue;

        struct stat st {};
        if (::stat(abs_path.c_str(), &st) != 0 || !mem_st_isreg(st) || st.st_size <= 0)
            continue;

        // 读源文件（预热入口，允许大文件一次性进内存）
        std::string raw;
        if (!static_mem_read_file(abs_path, st, raw)) continue;

        // ==== gzip：先查源旁兄弟，没有才现压 ====
        {
            std::string gz_body;
            const std::string sib_gz = abs_path + ".gz";
            struct stat sib_st {};
            if (::stat(sib_gz.c_str(), &sib_st) == 0 && mem_st_isreg(sib_st) && sib_st.st_size > 0)
            {
                std::string sib_raw;
                if (static_mem_read_file(sib_gz, sib_st, sib_raw) &&
                    static_cache_compressed_body_intact(sib_raw, false,
                                                        static_cast<std::uint64_t>(st.st_size)))
                    gz_body = std::move(sib_raw);
            }
            if (gz_body.empty())
            {
                uLongf dest_size = compressBound(raw.size());
                gz_body.resize(dest_size);
                // ::compress2: zlib 全局作用域，避开项目 gzip.h 里的同名 helper；
                // 预压缩离线一次性执行，入口直接取最高档 9，落盘体积最小。
                if (::compress2(reinterpret_cast<Bytef *>(gz_body.data()), &dest_size,
                                reinterpret_cast<const Bytef *>(raw.data()),
                                static_cast<uLong>(raw.size()), 9) != Z_OK)
                    gz_body.clear();
                else
                    gz_body.resize(dest_size);
            }
            if (!gz_body.empty())
                static_mem_cache_write_compressed(abs_path, st, gz_body, false);
        }

        // ==== brotli：先查源旁兄弟，没有才现压 ====
        {
            std::string br_body;
            const std::string sib_br = abs_path + ".br";
            struct stat sib_st {};
            if (::stat(sib_br.c_str(), &sib_st) == 0 && mem_st_isreg(sib_st) && sib_st.st_size > 0)
            {
                std::string sib_raw;
                if (static_mem_read_file(sib_br, sib_st, sib_raw) &&
                    static_cache_compressed_body_intact(sib_raw, true,
                                                        static_cast<std::uint64_t>(st.st_size)))
                    br_body = std::move(sib_raw);
            }
            if (br_body.empty())
                // 预压缩入口固定最高档 11（brotli_encode 缺省参数跟随跑分档，这里不随）
                brotli_encode(raw, br_body, 11);
            if (!br_body.empty())
                static_mem_cache_write_compressed(abs_path, st, br_body, true);
        }

        ++count;
    }
    return count;
}

} // namespace http
#endif
