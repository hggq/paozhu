# ORM queries
Include `"orm.h"`. For `orm::cms::Article()`, choose one style per chain. Equivalent `wheresql` entries come from
`where("userid",123)`, typed `where(orm::cms::article_info::cols::userid,123)` or generated `eqUserid(123)`.
Each field has `{op}{Field}` and `or{op}{Field}` for eq, nq, bt, be, lt, le, like, null, notnull.
- Pass only a column first. Use `where("price",orm::wq::be,100)` or `where("price",">=",100)`.
  Names like `" aid="` fail column checks (literal checks can precede `findcolpos`'s `field is not table column`).
  All dialects removed `where("isopen=1")`. Builders skipped `orm::wq::qb`, risking table-wide update/remove.
- AND is implicit. See [helpers and ordering](api.md) for whereAnd/whereOr and comparisons. Never add LIKE wildcards.
  `andsub()` / `orsub()` join a group by AND / OR. Close each with `endsub()` or SQL is invalid.
  See [text and prepared groups](../../controller/src/test_ormprepared.cpp) for DSL and [bound](prepared.md)
  `AND(col,op,val)` / `OR(col,op,val)` with `exec_count()`. Reuse via `clearWhere()` to drop conditions and group markers.
- `whereIn` / `whereNotIn` take containers or CSV, never queries. Fetch inner IDs into a vector first or use raw SQL.
  For full-text, EXISTS or multi-column expressions use [raw](sql.md) `orm::db_conn` with custom `orm::Base`.
  Interpolate only code-produced values, never request data. Log SQL with `debug_enable = 1` in `server.conf`.
- Chain `select("aid,title")`, `group(col)`, `limit([offset,]count)` before `fetch()`. `count()` returns unsigned int.
  `page(1,10)` returns [minpage, maxpage, curpage, total] before `fetch()`.
  No sum/avg/max/min methods. Use `select("sum(price) as total")` then `fetch_to(rows)` for `rows[0].total`
  with `std::vector<T>` and `struct T : orm::Base<T> { long long total; ORM_NAMES(total); };` in `orm::cust`.
- `lock_conn()` through `unlock_conn()` pins a batch to the model's own session. Writes there commit independently.
  Only after `db_conn::begin_commit()` succeeds, bind via `model.lock_conn(tx->mysql_edit_conn)` (empty pointer ignored).
  Public alternatives are `pg_edit_conn` and `sqlite_edit_conn`. Wrong engines fail to compile.
  `unlock_conn()` only detaches. [db_conn](../../controller/src/test_sql_commit.cpp) returns it on commit/rollback.
