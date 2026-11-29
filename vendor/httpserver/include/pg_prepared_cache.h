#ifndef PAOZHU_PG_PREPARED_CACHE_H
#define PAOZHU_PG_PREPARED_CACHE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace orm
{

class pg_conn_base;

struct pg_prepared_meta
{
    std::string stmt_name;
    std::vector<std::uint32_t> col_oids;
    std::vector<std::uint16_t> col_formats;
    std::vector<std::uint16_t> request_formats;
    std::vector<std::string> col_names;
    bool has_metadata = false;
    bool needs_reparse = false;
    std::uint64_t lru_seq = 0;
};

struct pg_prepared_entry;

struct pg_prepared_handle
{
    std::weak_ptr<pg_prepared_entry> entry;
    std::weak_ptr<pg_conn_base> owner;
    std::string sql;
    std::uint64_t entry_id = 0;
    std::uint64_t session_generation = 0;
};

using pg_prepared_ptr = std::shared_ptr<pg_prepared_handle>;
using pg_prepared_weak_ptr = std::weak_ptr<pg_prepared_handle>;

struct pg_prepared_entry
{
    explicit pg_prepared_entry(std::string sql_value) : sql(std::move(sql_value)) {}

    std::string sql;
    pg_prepared_meta meta;
    pg_prepared_ptr handle;
};

struct pg_prepared_lookup
{
    std::shared_ptr<pg_prepared_entry> entry;
    bool used_preferred = false;
};

class pg_prepared_cache
{
  public:
    struct transparent_hash
    {
        using is_transparent = void;
        std::size_t operator()(std::string_view value) const noexcept
        {
            return std::hash<std::string_view>{}(value);
        }
    };

  private:
    using entry_map = std::unordered_map<std::string,
                                         std::shared_ptr<pg_prepared_entry>,
                                         transparent_hash,
                                         std::equal_to<>>;

  public:
    explicit pg_prepared_cache(std::shared_ptr<pg_conn_base> owner = nullptr,
                               std::size_t capacity = 128);
    void bind_owner(const std::shared_ptr<pg_conn_base> &owner);

    pg_prepared_lookup resolve(std::string_view sql,
                               const pg_prepared_weak_ptr &preferred,
                               std::uint64_t session_generation);

    std::shared_ptr<pg_prepared_entry> create(std::string sql,
                                              pg_prepared_meta *evicted = nullptr);
    std::shared_ptr<pg_prepared_entry> find(std::string_view sql);
    pg_prepared_ptr handle_for(const std::shared_ptr<pg_prepared_entry> &entry) const;

    bool erase(std::string_view sql, pg_prepared_meta *removed = nullptr);
    void mark_needs_reparse(std::string_view sql);
    void clear();
    void reset_session();

    std::uint64_t session_generation() const noexcept { return session_generation_; }
    std::size_t size() const noexcept { return by_sql_.size(); }
    std::uint64_t hits() const noexcept { return hits_; }
    std::uint64_t misses() const noexcept { return misses_; }

  private:
    std::weak_ptr<pg_conn_base> owner_;
    std::size_t capacity_;
    std::uint64_t session_generation_ = 0;
    std::uint64_t next_entry_id_ = 0;
    std::uint64_t next_stmt_id_ = 0;
    std::uint64_t lru_seq_ = 0;
    std::uint64_t hits_ = 0;
    std::uint64_t misses_ = 0;
    entry_map by_sql_;
    std::unordered_map<std::uint64_t, std::shared_ptr<pg_prepared_entry>> by_id_;
};

}// namespace orm

#endif
