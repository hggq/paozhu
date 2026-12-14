# ORM method lookup
Search `vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp` for shared overloads, including `exec_one_append(vec)`.
## [Query](queries.md) suffixes
`where(col,v)` means AND equality. Pass names or `{tag}::{table}_info::cols`, never fragments. Try `where(col,"NOT LIKE",v)` for string operators.
- Append `And` or `EQ` (=), `NE` or `NQ` (!=), `BT`/`GT` (>), `BE`/`GE` (>=), `LT` (<), `LE` (<=). `Null`/`NotNull` take only col.
- `In`/`NotIn` take vectors. Check documented array and CSV forms against overloads (MySQL explicitly splits CSV for `whereIn`).
- `whereLike`/`whereNotLike` supply `%v%`, `LikeLeft` adds `%v`, `LikeRight` supplies `v%`. Never supply wildcards yourself.
- Join to the preceding predicate with `whereOr` (=) or append a suffix except And/EQ/NE/GT/GE to it, e.g. `whereOrNQ`.
- `asc`/`desc` default to the primary key. Use enum columns for `order(col,"ASC"|"DESC")`, never plain strings there.
  Verify documented verbatim `order(expr)`/`asc(expr)`/`desc(expr)` before use. MySQL checks columns and takes two order arguments.
- `select(fields)` allows expressions and aliases. Use `group(col)`, `having(cond)`, `limit([offset,]n)`.
## Results (prepared forms include `exec_one()`, `exec_one_to(obj)` and `exec_fetch_append()`)
Text reads escape values. `fetch()` fills `record` (vector of meta), leaving `data` (current meta) alone. `fetch_append()` adds rows.
`fetch_one(false)` fills data (pass true to append too). `fetch_to(vec)`/`fetch_one_to(obj)` target custom `orm::Base` types.
`get_one(id)` and `async_get_one(id)` ignore where, read by primary key into data and return a long long count (>0 on success).
[Cache](cache.md) hits preserve counts (record size or 1). Check `is_hit_cache`. For non-meta projections keep select/where/limit.
- `fetch_obj()` gives a vector of string maps. NULL becomes empty. The guide warns of ambiguous zero, though MySQL preserves "0".
- `fetch_row()` returns (string names, name → unsigned int index map, string rows). Positions preserve duplicate names.
- `fetch_json()`/`async_fetch_json()` return an `http::obj_val` array of string-valued objects.
See [writes](writes.md), [prepared](prepared.md), [async](async.md), [joins/FKs](relations.md). `exec_update_fields(pairs)` is sync only.
No prepared `insert(rows)` (use `exec_insert_batch()`), `update_batch`, `soft_remove`, `query` or `edit_query` family.
Generated `_base.h` offers `get_cols_vec<table_info::cols::col>()` over record with optional `bool(const value&)` filter.
## Sharding
`set_table(name)` ignores empty names, otherwise overrides until changed. `reset_table()` restores `org_tablename`.
`switchDB(tag)` changes only the orm.conf pool and diagnostic `dbtag`. `resetDB()` rebinds to generated `B_BASE::_rmstag`.
Both chain (M_MODEL&) only within `get_db_type()` (static MYSQL, POSTGRESQL or SQLITE). Rejection clears `conn_obj` and latches `iserror`.
Check `error_msg` after the chain for `conn_pool not found <tag>` or `conn_pool db type error <tag>` naming the requested tag.
Even after successful resetDB, latched `iserror` makes most reads/writes return 0 without DB access. Read diagnostics first.
Only `clearWhere()` and `clear()` reset the latch, message, conditions and groups. `clear()` wipes data and generated SQL too.
