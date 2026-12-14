<a id="s5-13"></a>

<!-- source: 1447-1614 -->
### 5.13 Result Cache (`use_cache`, in-process)

`vendor/httpserver/include/orm_cache.hpp`, plus the `use_cache` block copied into every
generated model, is a read-through cache of query results. It is process-local memory only:
no Redis, no file, no serialization, and no `orm.conf` / `server.conf` key enables or
disables it — the call is the only switch. The block is byte-identical in all three dialect
templates.

**What is stored.** Two stores exist, selected by the value type, and they never collide:

| Store | Value | Written by | Read by |
|-------|-------|------------|---------|
| `meta` | `data` (one row) | `fetch_one()`, `get_one()`, `exec_one()`, `save_data_cache()` | `fetch_one()`, `get_one()`, `exec_one()`, `get_data_cache()` |
| `std::vector<meta>` | `record` (row set) | `fetch()`, `fetch_append()`, `exec_fetch()`, `save_cache()` | `fetch()`, `fetch_append()`, `exec_fetch()`, `get_record_cache()` |

The two paths build different keys, so an entry written by one is never read by the other:

- **text path** (`fetch()`, `fetch_one()`, `get_one()` …) — `std::hash<std::string>{}(sqlstring)`,
  the fully built statement, so the select list, the WHERE text, the group/order and the limit are
  all part of it. The DB tag is not; a model's tag is fixed when it is constructed.
- **prepared path** (`exec_one()`, `exec_fetch()` and their `async_` twins) —
  `orm::exec_cache_key(dbtag, sqlstring, params)` (`vendor/httpserver/include/orm_common.h`), i.e.
  the tag the model is currently bound to, the statement with its `?` / `$n` placeholders, and every
  bound value framed as `type byte + decimal length + ':' + text`. Two statements that differ only
  in a bound value get different keys, and the same statement run against another tag through
  `switchDB()` gets a different key.

`fetch_row()` keeps its rows in three further stores — the
`std::vector<std::vector<std::string>>` itself, the column-name vector and the name → index
map — keyed like the text path. Their value types say nothing about the model, so all three are
shared process-wide: unlike the two stores above, they are not per-`meta`-type.
Nothing else is cached: `fetch_to()` / `fetch_one_to()` / `fetch_obj()`, `count()` /
`exec_count()`, `page()` / `exec_page()`, `exec_fetch_append()`, the `exec_fetch_to()` /
`exec_one_to()` / `exec_one_append()` template readers, and every write.

**Arming a read-through.** `use_cache(int cache_time = 0)` is chainable and arms the next
read. The framework owns expiry, the caller only asks for less of it: a non-positive
`cache_time` (including the default) stores `ORM_CACHE_DEFAULT_TTL` seconds (120), a positive one
is honoured but clamped to `ORM_CACHE_MAX_TTL` (3600). Both are `-D`-overridable macros in
`orm_cache.hpp`, next to `ORM_CACHE_SCAN_INTERVAL`, and the deadline is computed in one function
(`orm_cache_deadline()`), so changing the policy touches that file only.
`ORM_CACHE_SCAN_INTERVAL` (30) is a different knob and never changes correctness: it is how long
the sweeper thread sleeps between `remove_exptime()` passes, so it only bounds how much later a
lapsed entry leaves memory. Expiry itself is judged on every read — `try_get()` compares the
stored deadline and erases the entry as it misses — so a lapsed row is never served.

```cpp
auto articles = orm::cms::Article();
articles.where("isopen", 1).where("topicid", 3).use_cache(60).fetch();  // record store, 60s
```

Before the statement goes out, the read consults its store; on a hit it fills `record` / `data`,
disarms, sets `is_hit_cache`, and returns the rows it handed back — `record.size()` for a row-set
read, `1` for a single-row read — so `if (model.fetch_one() > 0)` reads a hit as a success. After
a real read it writes back and disarms, under these guards:

| Read | Store | Write-back guard | Caches an empty result? |
|------|-------|------------------|-------------------------|
| `fetch()` / `fetch_append()` (+ `async_`) | `record` | `iscache && read_is_clean` | yes, but only for a read that came back clean |
| `exec_fetch()` (+ `async_exec_fetch()`) | `record` | `iscache && !iserror` | yes, but never after a read that reported an error |
| `fetch_one()` / `get_one()` (+ `async_`) | `meta` | `iscache && effect_num > 0` | no |
| `exec_one()` (+ `async_exec_one()`) | `meta` | `iscache && !iserror && effect_num > 0` | no |

The single-row store cannot tell "no such row" from "one row that happens to be all zeros", so it
stores only a row that was actually read. Three consequences worth stating:

- There is no permanent entry: every stored key carries a real deadline, so the sweeper can and
  will collect it. `update_cache(name)` with no TTL re-arms `ORM_CACHE_DEFAULT_TTL` rather than
  pinning the entry forever — it can no longer lengthen a row set beyond `ORM_CACHE_MAX_TTL`
  either. `remove_cache()` / `clear_cache()` stay the way to drop an entry before its deadline.
- A text row-set write-back is gated on the read itself. Before the connection is returned to the
  pool the model snapshots `read_is_clean = select_conn->error_msg.empty() && !select_conn->isclose`
  and writes back only when that holds, so a read that broke part-way (rows already handed to the
  callback, then the stream died) or a driver exit that sets `isclose` without writing any error
  text no longer pins an empty or truncated row set; the slot stays armed, so the next run of the
  same statement goes to the database. A clean read that legitimately matched 0 rows is still
  cached — an empty result is itself an answer. The guard uses those two fields and not `iserror`
  because the driver can fail without setting the model flag, and not `error_code` because SQLite's
  connection has no such member while this block must stay byte-identical across the three dialect
  templates. The `exec_fetch()` form keeps its own `!iserror` guard, so a prepared read that broke
  part-way without latching `iserror` still stores the truncated row set.
- Nothing else disarms the slot. `clear()` and `clearWhere()` reset `iscache` (and `effect_num`), but
  leave `exptime` behind; `set_cache_state(bool)` sets the flag alone.

**Writes never invalidate.** No `save()`, `update()`, `update_dirty()`, `update_col()`,
`replace_col()` or `remove()` touches either store, and no `exec_*` write does either. Rows changed
through those methods, through `orm::db_conn`, or by any other process keep being served until the
TTL lapses — including rows this very object just wrote.

**There is no refresh in place.** `model_meta_cache::save()` inserts; if the key is already
present it rewrites only the stored `exptime` and leaves the old rows untouched
(`cover_data` defaults to `false` and no wrapper passes it). Re-caching a live key extends
its life, never changes its content. The delete/clear family — `clear_cache()`,
`remove_cache()` in both forms, and `remove_exptime_cache()` — reaches the `meta` and the
`record` store, so either row set can be dropped, and `remove_cache()` reports `true` when
either store held the key. `check_cache()` and `update_cache()` stay single-store (`meta`
and `record` respectively). The three stores `fetch_row()` uses are keyed by generic value
types, so every model shares them; nothing on a model clears them and they age out by TTL
alone.

**A miss is silent.** `get_data_cache()` and `get_record_cache()` read through
`model_meta_cache::try_get()`, so a cold read never throws; on a miss they reset `data` /
`record` and return `false`. They set neither `error_msg` nor `iserror` and never call
`unlock_conn()`, so a cold read inside a `lock_conn()` batch keeps its connection. The
lookup that missed also erases the entry when it was present but expired.

**Named keys.** The manual API takes a caller-chosen `std::string` and hashes it itself,
which is how you cache anything whose SQL the DSL builds differently. The accessors that
return a stored value come in two spellings: `get_cache(name)` and `get_vector_cache(name)`
throw `std::runtime_error("Not in cache")` on a miss — without touching `error_msg`,
`iserror` or the connection — so they need a `try`; `try_get_cache(name)` and
`try_get_vector_cache(name)` return a `std::optional` instead and are the spelling to use in
new code. `check_cache()`, `get_record_cache()` and `update_cache()` take the
`std::size_t` directly, so hash the same name with `std::hash<std::string>{}(name)`.

```cpp
const std::string key = "cms:article:top3:" + std::to_string(topicid);
auto hit = articles.try_get_vector_cache(key);
if (hit)
{
    articles.record = *hit;
}
else
{
    articles.clearWhere();
    articles.where("isopen", 1).desc("aid").limit(3).fetch();
    articles.save_vector_cache(key, articles.record, 60);
}
```

`save_vector_cache(name, rows, ttl)` and `save_cache(name, rows, ttl)` are the same call.
`remove_cache()` with no argument keys off `std::hash<std::string>{}(sqlstring)`, so it does
something only after a text-path statement has been built on that object — and it can never
reach a prepared entry, whose key also contains the tag and the bound values. To evict one,
hand back the key the read actually used:

```cpp
auto articles = orm::cms::Article();
articles.where("isopen", 1).use_cache(60).exec_fetch();
articles.remove_cache(articles.last_exec_cache_hash);   // 0 = nothing was armed, do not use
```

**`isuse_cache()` is not a hit flag.** With no argument it reports whether the slot is still
armed. `isuse_cache(true)` returns `exptime == 0 && iscache == false`, and what a read leaves
behind differs by path, so the reading is not comparable across them: after a real text-path
read the write-back has just zeroed both, so it returns `true`; a text-path **hit** zeroes
`iscache` only and leaves `exptime` at `60`, so it returns `false`; an `exec_*` hit zeroes both
in one block, so it returns `true` whether or not the rows came from cache. Treat it as "the
arming slot is empty", not as "the rows came from cache" — `is_hit_cache` is the flag that
answers that question, and it is set by the `record` / `meta` read-throughs but not by
`fetch_row()`.

**A cold `fetch_row()` does not throw.** Its read consults three stores under one key, and
`model_meta_cache::get()` throws on a miss or an expired entry, so the three gets sit in a
`try`; a miss — or a set that lapsed unevenly — falls through to a real query. A hit counts
only when all three succeed **and** the stored row set is non-empty, which is why the returned
tuple never carries rows with an empty column-name list. The write-back mirrors that: it runs
only when the query returned at least one row, and it stores the rows under `exptime` while the
two name stores get `exptime + 1` — that offset only exists when the caller passed a positive TTL,
so with the framework default all three lapse on the same deadline. Either way a hit needs all
three stores, so a set that lapsed unevenly just costs one real query. An empty result therefore
writes nothing and leaves the slot armed, and a hit disarms without zeroing `exptime`.
`fetch_obj()` touches the cache in neither direction: it reads from the database every time and
writes nothing back, so it cannot empty out the `record` store that `fetch()` reads through.
The named-key accessors above still throw by design.

---
<!-- /source -->
