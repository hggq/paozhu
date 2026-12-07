#ifndef STATIC_MEM_CACHE_HPP
#define STATIC_MEM_CACHE_HPP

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
inline constexpr std::size_t STATIC_MEM_MAX_ENTRIES   = 8192;
// 本地表容量：条目真身都在全局 map，清本地表不丢数据，下次查表即回填；
// 上限只为约束单线程在极端混流下钉住的（可能已被全局淘汰的）旧条目体量。
inline constexpr std::size_t STATIC_MEM_LOCAL_MAX_ENTRIES = 1024;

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

    bool match_version(const struct stat &st) const
    {
        return file_size  == static_cast<std::uint64_t>(st.st_size)
            && mtime_sec  == mem_st_mtime_sec(st)
            && mtime_nsec == mem_st_mtime_nsec(st);
    }
};

inline std::shared_mutex static_mem_mtx;
inline std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_cache_map;

// 每线程热点表：稳态命中完全无锁。条目发布后不可变，版本校验只用路由那次 stat
// 的结果（match_version 纯整数比较），所以 thread_local 钉住的 shared_ptr 不需要
// 与任何人同步；只有本线程没见过该文件/已发布的 codec、或文件改版时，才回落拿
// 一次 shared_lock 查全局表。回落路径与加备忘之前的版本等价，不会更差。
inline thread_local std::unordered_map<std::string, std::shared_ptr<const static_mem_entry>> static_mem_local_map;

inline void static_mem_local_publish(const std::string &path, const std::shared_ptr<const static_mem_entry> &entry)
{
    auto &lm = static_mem_local_map;
    if (lm.size() >= STATIC_MEM_LOCAL_MAX_ENTRIES)
        lm.clear();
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

    std::shared_ptr<const static_mem_entry> pub(entry);
    std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
    if (static_mem_cache_map.size() >= STATIC_MEM_MAX_ENTRIES)
        static_mem_cache_map.clear();
    static_mem_cache_map[path] = pub;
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

} // namespace http
#endif
