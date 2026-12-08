#ifndef STATIC_MEM_CACHE_HPP
#define STATIC_MEM_CACHE_HPP

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <shared_mutex>
#include <string>
#include <sys/stat.h>
#include <unordered_map>

namespace http
{

inline constexpr std::size_t STATIC_MEM_MAX_FILE_SIZE = 512 * 1024;
// 两个条目上限由 serverconfig 在 run() 启动期赋值，之后运行期只读；
// 默认值仅保证未走 run() 的独立使用（单测等）仍有合理容量。
inline std::size_t STATIC_MEM_MAX_ENTRIES   = 1024;
// 全局表每次超限把删除游标往前推的序号数。
inline constexpr std::uint64_t STATIC_MEM_EVICT_STEP  = 10;
// 本地表容量：条目真身都在全局 map，清本地表不丢数据，下次查表即回填；
// 上限只为约束单线程在极端混流下钉住的（可能已被全局淘汰的）旧条目体量。
inline std::size_t STATIC_MEM_LOCAL_MAX_ENTRIES = 1024;
// 本地热点表钉住时间更长：淘汰阈值取本线程最新 add_order 往前退 30 个序号，
// 单次最多淘汰 30 条，剩下的等下次发布再删。
inline constexpr std::uint64_t STATIC_MEM_LOCAL_EVICT_STEP = 30;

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

// 条目发布后不可变：正文都是 shared_ptr<const std::string>，任何更新（补挂压缩体、
// 版本变化）都是新建条目整体替换 map 槽位。发送方拿着旧指针继续发完，不受换表影响，
// 这是缓存从 thread_local 收敛成全局一份的前提。
struct static_mem_entry
{
    std::shared_ptr<const std::string> raw;
    std::shared_ptr<const std::string> br_body;
    std::shared_ptr<const std::string> gzip_body;
    std::int64_t  mtime_sec  = 0;
    std::int64_t  mtime_nsec = 0;
    std::uint64_t file_size  = 0;
    unsigned int  add_time   = 0;
    // 单调递增的发布序号：既是同秒 add_time 并列时的稳定次序，也是删除游标推进的依据。
    std::uint64_t add_order  = 0;

    bool match_version(const struct stat &st) const
    {
        return file_size  == static_cast<std::uint64_t>(st.st_size)
            && mtime_sec  == mem_st_mtime_sec(st)
            && mtime_nsec == mem_st_mtime_nsec(st);
    }
};

inline std::shared_mutex static_mem_mtx;
inline std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_cache_map;
// 仅在 static_mem_mtx 的写锁下递增，与条目一起复制，压缩体补挂不会刷新加入顺序。
inline std::uint64_t static_mem_add_order = 0;
// 历史删除游标：已淘汰到的 add_order 水位，写在 static_mem_mtx 下，
// 本地热点表无锁读取，所以用 atomic。
inline std::atomic<std::uint64_t> static_mem_evict_cursor{0};

// 调用方须持有 static_mem_mtx 写锁。超限就把删除游标固定往前推
// STATIC_MEM_EVICT_STEP，然后单遍删掉 add_order <= 游标的条目；
// 有空洞导致没删够时，下一轮继续推进，直到回到上限内。
inline void static_mem_evict_oldest_if_over_limit()
{
    while (static_mem_cache_map.size() > STATIC_MEM_MAX_ENTRIES)
    {
        if (static_mem_evict_cursor >= static_mem_add_order)
            break;

        static_mem_evict_cursor += STATIC_MEM_EVICT_STEP;
        for (auto it = static_mem_cache_map.begin(); it != static_mem_cache_map.end(); )
        {
            if (it->second->add_order <= static_mem_evict_cursor)
                it = static_mem_cache_map.erase(it);
            else
                ++it;
        }
    }
}

// 每线程热点表：稳态命中完全无锁。条目发布后不可变，版本校验只用路由那次 stat
// 的结果（match_version 纯整数比较），所以 thread_local 钉住的 shared_ptr 不需要
// 与任何人同步；只有本线程没见过该文件/已发布的 codec、或文件改版时，才回落拿
// 一次 shared_lock 查全局表。回落路径与加备忘之前的版本等价，不会更差。
inline thread_local std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_local_map;
// 本线程见到的最新 add_order；淘汰阈值由它往前减 LOCAL_STEP 得到。
inline thread_local std::uint64_t static_mem_local_evict_cursor = 0;

inline void static_mem_local_publish(const std::string &path, const std::shared_ptr<const static_mem_entry> &entry)
{
    auto &lm = static_mem_local_map;
    if (entry->add_order > static_mem_local_evict_cursor)
        static_mem_local_evict_cursor = entry->add_order;

    if (lm.size() >= STATIC_MEM_LOCAL_MAX_ENTRIES)
    {
        const std::uint64_t threshold = static_mem_local_evict_cursor > STATIC_MEM_LOCAL_EVICT_STEP
            ? static_mem_local_evict_cursor - STATIC_MEM_LOCAL_EVICT_STEP
            : 0;
        // 只淘汰全局已经淘汰的条目：本地阈值不能超过全局删除水位，
        // 否则本地删掉后每次都要回落全局查。
        // 但 global_cursor==0 表示全局尚未淘汰过任何条目，此时必须用 threshold
        // 淘汰本地——add_order 从 1 起，<=0 永远不成立，本地表会因此卡死无法淘汰。
        // Only evict entries the global table has already evicted, so the next
        // lookup falls back to L1 instead of missing outright. But when
        // global_cursor==0 the global has never evicted anything — we must fall
        // through to threshold, otherwise add_order (starting at 1) never satisfies
        // add_order<=0 and the local table wedges itself full forever.
        // acquire 保证读到发布过的最新 cursor；relaxed 可能看到过期值导致 limit 偏小、
        // 淘汰效率变差甚至重现卡死（和 global_cursor==0 时 add_order<=0 永不成立同类问题）。
        // Acquire to see the latest published cursor. Relaxed load can land on a stale
        // value, under-shoot limit and degrade eviction efficiency or even recreate the
        // add_order<=0 deadlock path we fixed above.
        const std::uint64_t global_cursor = static_mem_evict_cursor.load(std::memory_order_acquire);
        const std::uint64_t limit = (global_cursor == 0 || threshold < global_cursor) ? threshold : global_cursor;
        std::size_t evicted = 0;
        for (auto it = lm.begin(); it != lm.end() && evicted < STATIC_MEM_LOCAL_EVICT_STEP; )
        {
            if (it->second->add_order <= limit)
            {
                it = lm.erase(it);
                ++evicted;
            }
            else
                ++it;
        }
    }
    lm[path] = entry;
}

inline std::shared_ptr<const static_mem_entry> static_mem_lookup(const std::string &path, const struct stat &st)
{
    auto &lm = static_mem_local_map;
    auto lit = lm.find(path);
    if (lit != lm.end())
    {
        if (lit->second->match_version(st))
            return lit->second;
        lm.erase(lit);
    }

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
    static_mem_cache_map[path] = pub;
    static_mem_evict_oldest_if_over_limit();
    lk.unlock();
    static_mem_local_publish(path, pub);
    return pub;
}

// 压缩体发布：基于当前可见条目复制一份、挂上新正文、整体替换。快照已失效（版本变化/
// 被淘汰）则不进缓存；同 codec 已被别的线程发布过就直接复用那份，丢弃本次产物（同源同
// 版本，字节一致）。无论哪种情况都返回可零拷贝发送的正文指针。
inline std::shared_ptr<const std::string> static_mem_attach_br(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, std::string br)
{
    std::shared_ptr<const static_mem_entry> fresh;
    std::shared_ptr<const std::string> body;
    {
        std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
        auto it = static_mem_cache_map.find(path);
        if (it == static_mem_cache_map.end() || !it->second->match_version(st))
            return std::make_shared<const std::string>(std::move(br));
        if (it->second->br_body)
        {
            // 本线程拿的是挂 br 之前的旧快照：把已发布条目同步进本地引用和本线程
            // 热点表，下一请求直接免锁命中，不再走压缩回落。
            entry = it->second;
            body  = it->second->br_body;
            fresh = it->second;
        }
        else
        {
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

inline bool static_mem_read_file(const std::string &path, const struct stat &pre_st, std::string &out)
{
    if (static_cast<std::size_t>(pre_st.st_size) > STATIC_MEM_MAX_FILE_SIZE)
        return false;

    std::FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp)
        return false;

    out.resize(static_cast<std::size_t>(pre_st.st_size));
    std::size_t nread = std::fread(out.data(), 1, out.size(), fp);
    std::fclose(fp);

    if (nread != out.size())
    {
        out.clear();
        return false;
    }

    struct stat after {};
    if (::stat(path.c_str(), &after) == 0 &&
        (after.st_size != pre_st.st_size ||
         mem_st_mtime_sec(after) != mem_st_mtime_sec(pre_st) ||
         mem_st_mtime_nsec(after) != mem_st_mtime_nsec(pre_st)))
    {
        out.clear();
        return false;
    }

    return true;
}

// gzip_static 语义的短路快路：需要压缩时先探源文件旁边的预压缩兄弟文件
// （<source>.br / <source>.gz），存在就整体读入挂进对应 codec 的 L1 槽并返回正文
// 指针；不存在（或超过内存体上限）返回 nullptr，调用方回退 L2 压缩缓存/进程内
// 压缩路径。
// 版本戳记沿用源文件 stat：兄弟文件随源一起更新，与源之间不单独校验（nginx
// gzip_static 同一约定）。兄弟文件只在槽未命中时被 stat 一次，热路径仍零额外
// syscall。源文件没有 L1 条目（大文件）时 attach 未命中缓存，返回已读正文但
// 不备忘——每次请求从磁盘重读，属可接受的回退。
inline std::shared_ptr<const std::string> static_mem_load_sibling(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, bool want_br)
{
    // 高并发收口：c=1024 冷启动时同文件的 N 个请求会在槽未命中的同一刻全部来探
    // 兄弟文件。先拿读锁查一次全局表的同 codec 槽——已有线程发布过就直接复用那份，
    // 不再重复读盘、也不再重复镜像写 L2，把冷启动的重复读盘/写盘从 O(N) 收敛到 O(1)。
    // Concurrency funnel: under a c=1024 cold burst every request for the same file probes
    // the sibling while the slot is still empty. A shared-lock peek at the global slot lets
    // everyone after the first publisher reuse it instead of re-reading disk and re-mirroring.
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

    const std::string sib_path = want_br ? path + ".br" : path + ".gz";
    struct stat sib_st {};
    if (::stat(sib_path.c_str(), &sib_st) != 0 || !mem_st_isreg(sib_st) ||
        sib_st.st_size <= 0 ||
        static_cast<std::size_t>(sib_st.st_size) > STATIC_MEM_MAX_FILE_SIZE)
        return nullptr;

    std::string body;
    if (!static_mem_read_file(sib_path, sib_st, body))
        return nullptr;

    return want_br ? static_mem_attach_br(entry, path, st, std::move(body))
                   : static_mem_attach_gzip(entry, path, st, std::move(body));
}

} // namespace http
#endif
