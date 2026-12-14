# Raw SQL and [transactions](../../AGENTS.md)
For complex or unsupported SQL use independent `orm::db_conn("cms")` (orm.conf tag), or reuse a model's pool and tag.
See [testsqlquery and test_co_sqlquery](../../controller/src/test_sql_query.cpp) for orm.h, orm_query.h and result iteration.
SELECT fields must match `std::vector<T>` row fields one-to-one (`ResultHasSetVal`, e.g. `orm::Base<T>` with `ORM_NAMES`).
Never splice request data. Interpolate only values your code produces.
- Read with `query(sql, rows)` → unsigned fetched count. Models route recognized non-SELECTs to edits, discarding results.
- Write with `edit_query(sql)` → int affected. Any SQL goes through the edit connection. `query(sql)` won't compile.
- In an Asio awaitable use `co_await` with `async_query` or `async_edit_query`.
- Model `effect()` gives unsigned row count (fetched or affected). `get_query()` returns the last generated
  statement string for logging (`sqlstring`, unchanged by edit_query).
- Model `commit_insert()` or `commit_insert(row)`, `commit_update(fields)`, `commit_remove()` return save/update/remove
  SQL unsent for inspection, logging, edit_query or bulk import. Only UPDATE/DELETE without WHERE require a PK fallback.
  Without either they return `""`. UPDATE also sets `error_msg = "warning empty where sql!"`.
- MySQL error_code 20 stops text fetch at `result row over 16MB (0xFFFFFF split) not supported`, keeping prior rows
  and connection usable. Select narrower columns. Same limit and code for `COM_STMT_EXECUTE: payload too large`.
