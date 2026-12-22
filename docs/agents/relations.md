# Joins and foreign keys
Chain `leftJoin<Model>()` or `innerJoin<Model>()` with `joinOn(joined_col, main_col)` (main accepts a `cols` enum).
`joinSelect` adds outer SELECT columns. `fetch()` fills the main model’s `record`.
Plain joins ignore `joinWhere`, `joinWhereOr`, `joinDesc`, `joinAsc` and `joinGroup` until `joinLimit(n)` builds a subquery.
Then `joinGroup` gives top n per ROW_NUMBER partition. `joinParAppend` adds partition columns.
See [test_ormfk_join](../../controller/src/test_ormfk.cpp) for World/Fortune and two newest articles per topic.
For real single-column FKs, `paozhu_cli orm` emits `one{Camel}` and `many{Camel}` on both sides.
Build `orm/{tag}/{table}_opsql.cpp` to link them. See `test_ormfk_one` and `test_ormfk_many` in the same file.
After `child.fetch_one()`, `child.oneFkParent()` scopes by data.parent_id (or pass an explicit key). Fetch the returned model.
After `parents.fetch()`, `manyFkChild()` scopes parent_id IN the record’s `get_cols_vec<fk_parent_info::cols::id>()` PKs.
Fetch once and group in memory to avoid one query per row. Both `(obj&)` forms scope in place (void) before select/where.
## Dialects
`{mysql,postgresql,sqlite}orm.hpp` share public APIs including `exec_*`, joins, FK and `andsub/orsub/endsub`. Escaping and placeholders vary.
`orm.conf` dbtype fixes the engine at generation (`./bin/paozhu_cli orm <tag>` → `orm/{tag}/`).
Use that namespace instead of switching engines at runtime. Move data via `./bin/paozhu_cli dbconvert <from> <to>`.
- `mysql` host/3306, `?`, [default] `orm::Fortune` or [cms] `orm::cms::Article`.
- `postgresql` host/5432, `$1…$n`, `orm::pg::Fortune`, DEFAULT for zero auto PK so the sequence assigns it.
- `sqlite` file path as host, empty port, `?`, `orm::lite::Fortune`, bind NULL for zero auto PK.
SQLite shares one connection and serial worker per file. Keep transactions short.
Exclude all unrelated tag access until finished. Even another request’s insert reporting affected=1 rolls back with yours.
Route transaction writes through [the same handle](queries.md) via `model.lock_conn(ulink->sqlite_edit_conn)`.
First commit()/rollback() wins for everyone. Finish on the opening `orm::db_conn`. Never commit_transaction() on a borrowed handle.
Read auto IDs in the same submission as `insert()/save()/exec_insert*()` do, never by a separate `last_insert_rowid()` call.
