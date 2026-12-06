#ifndef STATIC_MEM_CACHE_HPP
#define STATIC_MEM_CACHE_HPP

#include <cstdint>
#include <cstdio>
#include <memory>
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

struct static_mem_entry
{
    std::string raw;
    std::string br_body;
    std::string gzip_body;
    bool has_br   = false;
    bool has_gzip = false;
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

inline thread_local std::unordered_map<std::string, std::shared_ptr<static_mem_entry>> static_mem_cache_map;

inline std::shared_ptr<static_mem_entry> static_mem_lookup(const std::string &path, const struct stat &st)
{
    auto it = static_mem_cache_map.find(path);
    if (it == static_mem_cache_map.end())
        return nullptr;
    if (!it->second->match_version(st))
    {
        static_mem_cache_map.erase(it);
        return nullptr;
    }
    return it->second;
}

inline std::shared_ptr<static_mem_entry> static_mem_store_raw(const std::string &path, const struct stat &st, std::string content)
{
    auto entry = std::make_shared<static_mem_entry>();
    entry->raw         = std::move(content);
    entry->mtime_sec   = mem_st_mtime_sec(st);
    entry->mtime_nsec  = mem_st_mtime_nsec(st);
    entry->file_size   = static_cast<std::uint64_t>(st.st_size);

    if (static_mem_cache_map.size() >= STATIC_MEM_MAX_ENTRIES)
        static_mem_cache_map.clear();

    static_mem_cache_map[path] = entry;
    return entry;
}

inline void static_mem_attach_br(std::shared_ptr<static_mem_entry> &entry, std::string br)
{
    entry->br_body = std::move(br);
    entry->has_br  = true;
}

inline void static_mem_attach_gzip(std::shared_ptr<static_mem_entry> &entry, std::string gzip)
{
    entry->gzip_body = std::move(gzip);
    entry->has_gzip  = true;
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
