# Prepared reads and writes
Prefer `exec_` twins for request values. They bind instead of escaping, keeping SQL shape fixed
(`?` on MySQL/SQLite, `$1…$n` on PostgreSQL). Text methods remain for compatibility and SQL fragments
like `whereIn("id", "1,2,3")` or select expressions. [Async](async.md) names start with `async_exec_`.
Keep where, field DSL and andsub/orsub/endsub. See [test_ormprepared_exec and test_ormprepared_write](../../controller/src/test_ormprepared.cpp)
for grouped AND/OR, projections, clearing before filtering by new ID and batch meta rows.
- Use `exec_count()`, `exec_page(page, per_page, list_num)` as count/page. `exec_one()` fills data,
  `exec_fetch()` fills record and `exec_fetch_to(rows)` fills a custom vector.
- Returns mirror text writes. Like save, `exec_insert()` returns (effect, new ID), `exec_insert_batch()` uses record → (effect, first ID).
- Use `exec_update("content")`, `exec_update()` for all set fields or `exec_update_fields({{"content","x"}})`.
- `exec_update_col("parentid", 3, '+')` adds 3 (`'-'` subtracts). Use `exec_replace_col("content","old","new")`
  for replacements and `exec_remove()` to delete.
