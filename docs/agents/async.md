# Coroutine controllers and ORM
C++20 nonblocking handlers return `asio::awaitable<std::string>` and use `co_return ""`.
Dispatch by signature lets them coexist with synchronous `std::string` handlers.
Use `co_await` for every async ORM call, including in `asio::awaitable<void>` helpers.
Bracket batches with `lock_conn()` and `unlock_conn()` to avoid reconnecting per iteration.
See [techempower.cpp](../../controller/src/techempower.cpp) for these `techempower` suffixes.
- `plaintext` sets headers and output. `db` awaits `async_fetch_one()` then uses `data_tojson()`.
- `queries` reserves records, clears `wheresql` before each filter and awaits `async_fetch_append()`.
- `updates` mirrors changes in `data` and the last record on `effect()>0` before awaiting the field update.
Text SQL escapes values. Prefix sync calls with `async_`, e.g. `co_await model.async_fetch();` for all matches.
Use `async_fetch_one(isappend=false)` for one, `fetch_append()` to accumulate or `count()` to count.
`async_page(p,pp=10,ln=5)` returns `[bar_min,bar_max,current,total]`.
`async_fetch_to(vec)` and `async_fetch_one_to(obj)` fill custom `orm::Base` rows. The optional
`callback(row&, col_name, const unsigned char *data, std::size_t len, unsigned char field_type, unsigned char flag)`
runs per non-NULL column as read. Rows still append where applicable (no streaming).
[Writes](writes.md) include `save(isrealnew=false)` for inserts and `insert()` with optional
`meta` or `std::vector<meta>` returning `[effect,id]`. Use `update()` with optional fields,
`update_dirty()` for setter changes, `update_col(col,n,sign='+')` for ± or `replace_col(col,old,new)`
for SQL REPLACE in UPDATE. Delete with `remove()` or `remove(id)`.
[Bound](prepared.md) `exec_*` → `async_exec_*` (same arguments and awaited result, see [API](api.md)).
Only `exec_update_fields()` has no twin. Use `async_exec_update("col1,col2")`.
