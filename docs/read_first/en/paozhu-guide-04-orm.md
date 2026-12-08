# Module 04 — ORM and Data Layer

> Topic: Three-tier code generation, custom-built database protocols, transactions, connection pools, in-process caching
> Prerequisites: `paozhu-guide-01-structure.md` (build-phase generation section)
> Related: Chapter 6 of `2026-12-08-paozhu-architecture-analysis.md`

---

## 1. Design Intent

The ORM must simultaneously satisfy three things:

1. **Compile-time metadata**: use `constexpr` column enums/meta instead of runtime reflection, for zero-overhead DSL and SQL composition;
2. **One API, three dialects**: generated code has identical APIs for MySQL/PostgreSQL/SQLite; dialect differences live only in the template's private helpers;
3. **Production-grade connection management**: connection pools are slot-separated per ioc, read/write roles split, transaction connections cannot be accidentally returned to the pool.

The implementation generates "metadata + operation templates" entirely into C++ source. Business developers only need to maintain DDL and thin model shells.

---

## 2. Three-Tier Structure: schema → orm → models

| Directory | Role | Editable? |
|---|---|---|
| `schema/{tag}/tables/*.sql` | DDL declaration source + **single source of truth for foreign key relations** + offline fallback when DB unreachable | ✅ Manually maintained |
| `orm/{tag}/include/{table}_base.h` | Compile-time metadata: `cols` enum, `meta`, `dirty_bits`, `constexpr` column name/type/index arrays, `findcolpos()`, `getPK/setPK` | ❌ Auto-generated |
| `orm/{tag}/include/{table}_opsql.h` | Full copy of dialect template: CRTP class body, per-field DSL (`eqXxx/nqXxx/btXxx/likeXxx`), SQL construction, fetch/save/update | ❌ Auto-generated |
| `orm/{tag}/{table}_opsql.cpp` | **Foreign-key tables only**: explicit template specialization for `oneXxx/manyXxx`, must participate in linking | ❌ Auto-generated |
| `models/{tag}/ModelName.h/.cpp` | CRTP thin binding layer `Fortune : fortune_opsql<Fortune, fortune_base>`, passes `mod=this` back to template on construction | ✅ Not overwritten after generation, can be extended |

Unified entry point `orm/orm.h` aggregates all tags. Business code only needs `#include "orm.h"`.

### 2.1 Generation Flow (`vendor/httpcli/modelfun.hpp:9657-11001`)

```
paozhu_cli orm <tag>
  ├─ Reads [tag] section in conf/orm.conf                :9729-9789
  ├─ Connects to real DB for metadata; falls back to parse_*_ddl on failure  :9854-9944
  ├─ Loads schema foreign key info regardless of DB reachability  :9946-9956
  ├─ build_dbtag_foreign_map() builds outgoing/incoming   :9169-9199
  └─ Per-table loop:
       ├─ Reads full template file + placeholder replacement   :1843-1952
       ├─ Writes *_opsql.h / *_base.h                    :2463
       ├─ Writes models/ (skipped if file exists)        :2910-2944
       └─ Writes *_opsql.cpp if foreign keys present      :9417-9499
```

**Templates are not compiled**: `vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp` are purely text templates. After modifying templates, you must re-run `paozhu_cli orm <tag>` for every tag — otherwise the old behavior is silently used.

---

## 3. Runtime Structure

| File | Responsibility |
|---|---|
| `vendor/httpserver/include/orm_common.h` | Common types: `DB_TYPE`, `wq` operators, `Base<T>` reflection base, `ORM_NAMES`, `orm_conn_t`, `exec_cache_key` |
| `vendor/httpserver/include/orm_query.h` | `orm::db_conn`: raw SQL, prepared statements, transaction API |
| `vendor/httpserver/include/orm_conn_pool.h` | Connection pool: slot-separated per tag and per ioc, read/write role split |
| `vendor/httpserver/include/orm_cache.hpp` | In-process query result cache |
| `vendor/httpserver/src/{mysql,pg,sqlite}_conn.cpp` | Three wire-protocol drivers (**fully custom-built, no third-party client libraries**) |

### 3.1 Three Equivalent Condition-Writing Styles

Three styles: column name strings, type-safe `cols` enum, and generated per-field DSL (`eqName("admin")`). All end up in `wheresql`; `pre_op` uses 0/1/2 to distinguish first term, AND, and OR.

**Danger point**: there is no `where("isopen=1")` single-argument overload — it writes `op_type` as `wq::qb` and gets silently discarded, potentially expanding `update/remove` into full-table statements (`AGENTS_CN.md:839-844`). `commit_update()/commit_remove()` fall back to the primary key when `wheresql` is empty, and refuse to generate when neither is available.

### 3.2 Dirty Update and save Semantics

- `std::bitset<N> dirty_bits`: only generated setters mark dirty; `update_dirty()` returns 0 on the text path when no columns are dirty, and sets `iserror` with return value `(unsigned)-1` on the prepared-statement path;
- `save()` is a switch, not always INSERT: sends UPDATE when primary key is present and `isrealnew=false`.

### 3.3 Prepared Statements and Result Mapping

- MySQL provides `COM_STMT_PREPARE` (`mysql_conn.cpp:5014-5209`) and `COM_STMT_EXECUTE` (`:5790-5845`); PG has `pg_prepared_cache`;
- Placeholders: MySQL/SQLite use `?`, PG uses `$1…$n`;
- Custom structs inherit `orm::Base<T>` and use `ORM_NAMES(...)`, written by field name via `lite_reflect::for_each_field` (`orm_common.h:27-52,343-352`);
- `orm::table_col<Base, &Names>` / `checked_col()` are used for compile-time full column name validation, because `findcolpos` dispatches by "first letter + length" only — spelling typos could fall into the same branch (`orm_common.h:395-435`).

---

## 4. Transactions: The Easiest Place to Make Mistakes

### 4.1 Connection Borrow Rules

- `lock_conn()` only sets `islock_conn=true`. Subsequent reads/writes reuse the already-borrowed connection;
- `lock_conn(txn_conn)` can attach a transaction connection held by `db_conn`. Read operations also bind to the same connection to read uncommitted rows;
- `unlock_conn()` **only detaches, never returns to pool** for "borrowed transaction connections" (`orm/include/fortune_opsql.h:9581-9623`);
- `db_conn::~db_conn()` performs `rollback()` first if `iscommit` is still true (`orm_query.h:42-89`).

### 4.2 Reconnection Forbidden During Transactions

Drivers track transaction state via `in_transaction_` (identifies `START TRANSACTION/BEGIN/COMMIT/ROLLBACK` with `detect_txn_keyword`). When a transaction is in flight, `try_reconnect()` refuses to reconnect and directly `hard_close()`s so the pool discards that connection (`mysql_conn.cpp:8365-8410`).

**Design intent**: The old session has been rolled back server-side. The new session is in autocommit mode. Resending would re-commit changes the caller thought were rolled back. Note this gate reads statement text — `SET autocommit=0` does not count as a transaction.

### 4.3 Connection Pool Structure (`orm_conn_pool.h:153-338`)

- One pool per tag; `conf_data[2]` corresponds to edit(main) and select(second) roles, each configured with `minpool/maxpool`;
- Split into `orm_slot`s by `io_context` (`:75-151`); each slot has independent lock, LIFO idle queue, FIFO wait handoff, and shared deadline timer;
- When pool is saturated, `orm_conn_waiter` hands off via `waiting/delivered/abandoned` state machine, with continuation dispatched back to the caller's executor;
- **SQLite special case**: one DB file has only one resident connection, and only uses slot 0. The transaction is a shared session property — requires `lock_conn(sqlite_edit_conn)` and keep transactions very short.

---

## 5. Cache: Read-Through, Write-Invalidation Absent (Important Limitation)

`model_meta_cache<BASE_T>` (`orm_cache.hpp`, 314 lines total):

- **Five value-type-split stores**: Static `std::map<size_t,data_cache_t>*` created via `new`, deliberately never destructed to avoid `detach` cleanup threads accessing destructed static objects (`:26-33`);
- **Background cleanup**: on first construction, self-registers in global registry and starts a `detach` thread, scanning every 30 seconds. Copies the registry first, then unlocks before processing — one cache's anomaly doesn't affect others (`:97-147`);
- **TTL**: non-positive → default 120s; positive clamped to 3600s; three macros can be overridden via `-D` (`:55-68`);
- **Two key schemes**:
  - Text path: `std::hash<std::string>{}(sqlstring)` (full SQL);
  - Prepared-statement path uses `orm::exec_cache_key(dbtag, sql, params)` for frame-based hashing (`orm_common.h:1280-1307`). Includes `dbtag` because `switchDB()` only swaps pool, not model class.

### Known Limitations (Must Know)

1. **Write operations never invalidate cache**: save/update/remove don't touch any store. Rows modified via `db_conn` or by other processes keep returning stale values until TTL expires;
2. `save()` only extends `exptime` for existing keys, doesn't replace data; `cover_data` has no wrapper function to pass;
3. Single-row storage can't distinguish "no row" from "all-zero-value row";
4. Empty results also get cached; `exec_fetch` halfway through without setting error may still store partial results;
5. `isuse_cache()` is not a hit flag — use `is_hit_cache` to determine hit;
6. Named-key hashing must be kept consistent manually: `check_cache()` takes `size_t`, `try_get_cache()` takes `string`. Parameterless `remove_cache()` can never reach prepared-statement entries;
7. No config switch, no Redis/file backend, `cache_time` is the only knob.

**Not related to Redis**: ORM cache is pure process-memory cache. `redis/` is just an example header for outbound pub/sub (the real client is in `vendor/pzredis/`). `cache/` is just the controller generation incremental validation cache.

---

## 6. Foreign Key Relationships

The generator parses single-column foreign keys from schema DDL, and generates `orm/{tag}/{table}_opsql.cpp` for each table with foreign keys (only declarations in header files). Semantics:

- `oneFkParent()` → `FkParent().where(id, eq, data.parent_id)` (depends on current row `data`);
- `oneFkParent(int id)` → uses explicit key;
- `oneFkParent(obj&)` / `manyFkParent(obj&)` → returns void, only adds qualifying conditions to the passed-in model, to continue chaining;
- `manyFkChild()` → `FkChild().whereIn(parent_id, get_cols_vec<id>())`, uses primary key set of already-loaded rows for IN query.

**Usage constraint**: `oneXXX` needs `fetch_one()` first, `manyXXX` needs `fetch()` first. Query in one shot and group in memory to avoid N+1 from per-row calls (`orm/fk_child_opsql.cpp:1-45`, correct example in `controller/src/test_ormfk.cpp:13-60`).

---

## 7. Typical Usage Examples

| Scenario | Location | Key Points |
|---|---|---|
| Coroutine + per-field DSL | `controller/src/test_orm.cpp:9-27` | `co_await users.eqName("admin").async_exec_fetch_one()` |
| Connection reuse | `controller/src/techempower.cpp:37-75` | `lock_conn()` then loop `async_fetch_append()` |
| Read-through cache | `controller/src/testormcache.cpp:9-38` | `use_cache(60).fetch_one()` + `is_hit_cache` |
| Raw SQL + transaction | `controller/src/test_sql_commit.cpp:11-75` | `db_conn("cms")` + `begin_commit()` + `iserror` check |
| Foreign key / JOIN | `controller/src/test_ormfk.cpp:13-107` | Foreign key accessor + `leftJoin/innerJoin + joinLimit` |
| Background CRUD | `controller/src/admin/articles.cpp:10-85` | Model directly receives `client.post/session` args then calls `save()` |

---

## 8. User Notes (Pitfall Checklist)

1. Re-run `paozhu_cli orm <tag>` after schema changes; re-run for **all** tags after ORM template changes;
2. Don't use `where("a=1")` single-argument form;
3. `andsub()/orsub()/endsub()` must be paired manually — no auto-balancing;
4. Transaction connections must `lock_conn(txn_conn)`, never `unlock_conn()` then return the connection to pool during a transaction;
5. SQLite can only use one connection — keep transactions extremely short;
6. ORM cache produces stale reads under multi-instance deployment — rely on TTL tolerance or manually `remove_cache()` after writes;
7. Fetch data first before calling `oneXXX/manyXXX`. Batch query then group in memory to avoid N+1.

---

## 9. One-Sentence Summary

The ORM module's structure is **"DDL is source → three-tier generated artifacts → CRTP runtime → custom-built wire protocol → ioc-slot separated connection pool"**; its design intent is **to exchange compile-time metadata for zero-overhead DSL, and isolate hand-written code from mechanical code via generation**. Users most need to watch three things: **generated-artifact consistency, transaction connection borrowing, and write-invalidation-absent cache**.
