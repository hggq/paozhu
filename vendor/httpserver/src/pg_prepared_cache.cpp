#include "pg_prepared_cache.h"

#include <algorithm>

namespace orm
{

pg_prepared_cache::pg_prepared_cache(std::shared_ptr<pg_conn_base> owner, std::size_t capacity)
    : owner_(std::move(owner)), capacity_(capacity == 0 ? 1 : capacity)
{
}

void pg_prepared_cache::bind_owner(const std::shared_ptr<pg_conn_base> &owner)
{
    owner_ = owner;
    reset_session();
}

pg_prepared_lookup pg_prepared_cache::resolve(std::string_view sql,
                                               const pg_prepared_weak_ptr &preferred,
                                               std::uint64_t session_generation)
{
    if (auto handle = preferred.lock())
    {
        auto entry = handle->entry.lock();
        auto handle_owner = handle->owner.lock();
        auto self = owner_.lock();
        if (entry && handle_owner && self == handle_owner &&
            handle->session_generation == session_generation && entry->sql == sql)
        {
            const auto active = by_id_.find(handle->entry_id);
            if (active != by_id_.end() && active->second == entry)
            {
                entry->meta.lru_seq = ++lru_seq_;
                ++hits_;
                return {std::move(entry), true};
            }
        }
    }

    auto entry = find(sql);
    if (entry && entry->handle &&
        entry->handle->session_generation == session_generation_ &&
        session_generation == session_generation_)
    {
        return {std::move(entry), false};
    }
    return {};
}

std::shared_ptr<pg_prepared_entry> pg_prepared_cache::create(std::string sql,
                                                             pg_prepared_meta *evicted)
{
    if (evicted)
        *evicted = pg_prepared_meta{};

    const auto existing = by_sql_.find(sql);
    if (existing != by_sql_.end())
    {
        if (evicted)
            *evicted = existing->second->meta;
        by_id_.erase(existing->second->handle->entry_id);
        by_sql_.erase(existing);
    }

    while (by_sql_.size() >= capacity_)
    {
        auto victim = std::min_element(by_sql_.begin(), by_sql_.end(),
                                       [](const auto &left, const auto &right)
                                       {
                                           return left.second->meta.lru_seq < right.second->meta.lru_seq;
                                       });
        if (victim == by_sql_.end())
            break;
        if (evicted && evicted->stmt_name.empty())
            *evicted = victim->second->meta;
        by_id_.erase(victim->second->handle->entry_id);
        by_sql_.erase(victim);
    }

    auto entry = std::make_shared<pg_prepared_entry>(std::move(sql));
    entry->handle = std::make_shared<pg_prepared_handle>();
    entry->handle->entry = entry;
    entry->handle->owner = owner_;
    entry->handle->sql = entry->sql;
    entry->handle->entry_id = ++next_entry_id_;
    entry->handle->session_generation = session_generation_;
    entry->meta.stmt_name = "pgw_" + std::to_string(++next_stmt_id_);
    entry->meta.lru_seq = ++lru_seq_;

    by_sql_.emplace(entry->sql, entry);
    by_id_.emplace(entry->handle->entry_id, entry);
    return entry;
}

std::shared_ptr<pg_prepared_entry> pg_prepared_cache::find(std::string_view sql)
{
    const auto it = by_sql_.find(sql);
    if (it == by_sql_.end())
    {
        ++misses_;
        return {};
    }
    it->second->meta.lru_seq = ++lru_seq_;
    ++hits_;
    return it->second;
}

pg_prepared_ptr pg_prepared_cache::handle_for(const std::shared_ptr<pg_prepared_entry> &entry) const
{
    return entry ? entry->handle : pg_prepared_ptr{};
}

bool pg_prepared_cache::erase(std::string_view sql, pg_prepared_meta *removed)
{
    if (removed)
        *removed = pg_prepared_meta{};
    const auto it = by_sql_.find(sql);
    if (it == by_sql_.end())
        return false;
    if (removed)
        *removed = it->second->meta;
    by_id_.erase(it->second->handle->entry_id);
    by_sql_.erase(it);
    return true;
}

void pg_prepared_cache::mark_needs_reparse(std::string_view sql)
{
    const auto it = by_sql_.find(sql);
    if (it != by_sql_.end())
        it->second->meta.needs_reparse = true;
}

void pg_prepared_cache::clear()
{
    by_sql_.clear();
    by_id_.clear();
}

void pg_prepared_cache::reset_session()
{
    clear();
    ++session_generation_;
}

}// namespace orm
