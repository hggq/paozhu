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

inline std::shared_ptr<const static_mem_entry> static_mem_lookup(const std::string &path, const struct stat &st)
{
    std::shared_lock<std::shared_mutex> lk(static_mem_mtx);
    auto it = static_mem_cache_map.find(path);
    if (it == static_mem_cache_map.end() || !it->second->match_version(st))
        return nullptr;
    return it->second;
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
    return pub;
}

// 压缩体发布：基于当前可见条目复制一份、挂上新正文、整体替换。快照已失效（版本变化/
// 被淘汰）则不进缓存；同 codec 已被别的线程发布过就直接复用那份，丢弃本次产物（同源同
// 版本，字节一致）。无论哪种情况都返回可零拷贝发送的正文指针。
inline std::shared_ptr<const std::string> static_mem_attach_br(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, std::string br)
{
    std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
    auto it = static_mem_cache_map.find(path);
    if (it == static_mem_cache_map.end() || !it->second->match_version(st))
    {
        lk.unlock();
        return std::make_shared<const std::string>(std::move(br));
    }
    if (it->second->br_body)
        return it->second->br_body;
    auto next     = std::make_shared<static_mem_entry>(*it->second);
    auto body     = std::make_shared<const std::string>(std::move(br));
    next->br_body = body;
    std::shared_ptr<const static_mem_entry> pub(next);
    static_mem_cache_map[path] = pub;
    entry = pub;
    return body;
}

inline std::shared_ptr<const std::string> static_mem_attach_gzip(std::shared_ptr<const static_mem_entry> &entry, const std::string &path, const struct stat &st, std::string gzip)
{
    std::unique_lock<std::shared_mutex> lk(static_mem_mtx);
    auto it = static_mem_cache_map.find(path);
    if (it == static_mem_cache_map.end() || !it->second->match_version(st))
    {
        lk.unlock();
        return std::make_shared<const std::string>(std::move(gzip));
    }
    if (it->second->gzip_body)
        return it->second->gzip_body;
    auto next        = std::make_shared<static_mem_entry>(*it->second);
    auto body        = std::make_shared<const std::string>(std::move(gzip));
    next->gzip_body  = body;
    std::shared_ptr<const static_mem_entry> pub(next);
    static_mem_cache_map[path] = pub;
    entry = pub;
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
