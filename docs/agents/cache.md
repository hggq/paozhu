# In-process result cache
Chain `use_cache(int ttl=0)` to arm the next read-through. No config, persistence or serialization.
All three generated dialects share identical cache logic. Text keys hash full built SQL (including limits), excluding DB tag.
Prepared keys use `orm::exec_cache_key` in [orm_common.h](../../vendor/httpserver/include/orm_common.h) with
current tag (including `switchDB`), placeholder SQL and each parameter framed by type byte, decimal length, colon and text.
## Armed reads and write-back (including async twins)
Per-meta hits skip SQL, fill `data` or `record` separately and set `is_hit_cache`. Return 1 for `data`, `record.size()` for vectors.
- Single `meta` (`data`) needs `effect_num > 0` to distinguish absence from all-zero data in `fetch_one` and `get_one`.
  Prepared `exec_one` also needs `!iserror`. Vector `exec_fetch` needs only `!iserror`, so undetected truncation can stick.
- Vector `record` accepts empty results too. For `fetch`/`fetch_append` snapshot `read_is_clean` before pool return.
  Require `select_conn->error_msg.empty() && !select_conn->isclose` even after partial reads. Failure leaves caching armed.
  Keep guards byte-identical across templates. Model errors can miss silent closure and SQLite lacks `error_code`.
- `fetch_row` alone uses three process-wide text-keyed stores (string matrix, column names and name→index map), TTL eviction only.
  It catches missing/expired gets and queries unless all three hit with rows. No hit flag. Empty reads stay armed without saving.
  Store nonempty rows for `exptime`, adding one second for both name stores only on positive TTL.
Other reads bypass cache (including count/page, projections and prepared append). `fetch_obj` always queries and preserves vectors.
`isuse_cache()` reports `iscache` (armed). Passing true tests `!iscache && exptime==0`. Hits and write-backs disarm.
Write-backs and prepared hits zero `exptime`, text hits retain it. `set_cache_state(bool)` changes only the flag.
`clear()`/`clearWhere()` reset flag and effect count but retain TTL. No write anywhere invalidates, even on this object.
[orm_cache.hpp](../../vendor/httpserver/include/orm_cache.hpp) sets every deadline via `orm_cache_deadline`, including updates.
Nonpositive TTL defaults to 120s, positive caps at 3600s. `try_get` erases expired misses. Sweeps only reclaim memory every 30s.
Override with `-D` on `ORM_CACHE_DEFAULT_TTL`, `ORM_CACHE_MAX_TTL`, `ORM_CACHE_SCAN_INTERVAL` respectively.
## [Model overloads](../../vendor/httpserver/include/mysqlorm.hpp) near `use_cache`
Keys are `std::size_t` from `std::hash<std::string>{}(name)`. Named calls hash internally, implicit keys need built text SQL.
`save_data_cache`/`save_cache` store data/record or take key/name and value (all `ttl=0`). Named `save_cache` accepts either.
Saves on present keys reset deadlines only (wrappers leave `cover_data=false`). `get_data_cache(key)`/`get_record_cache(key)`
fill destinations or reset and return false. Misses leave errors and locked connections untouched, even for throwing getters.
Use optional `try_get_cache(name)`/`try_get_vector_cache(name)` in new code. Without `try_`, catch `std::runtime_error("Not in cache")`.
Hit → `record=*hit`. Else `clearWhere()`, fetch open by `aid` DESC LIMIT 3, `save_vector_cache(name,record,60)` (= `save_cache`).
`check_cache(key)` gives meta seconds left (possibly negative before sweep), −1 absent. Vector `update_cache(ttl=0)` or
`update_cache(key,ttl)` returns 1 refreshed or −1 absent. `clear_cache` clears both, `remove_exptime_cache` purges expired.
`remove_cache()` (text) or `remove_cache(key)` returns true if either held it. For prepared eviction pass the last armed
read’s public `last_exec_cache_hash`, never zero (none). After `m.use_cache(60).exec_fetch()` use that hash.
