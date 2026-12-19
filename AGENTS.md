# Paozhu (炮竹) · high-performance MVC on nonblocking Asio
Use C++20+ and `co_await` for async code on macOS, Linux and Windows. Native HTTP/1.1, HTTP/2 and HTTPS.
Built-in templates and MySQL/PostgreSQL/SQLite ORM. Extensions include imaging, Excel, Word, PDF and charts.
## Across this repository, read all guides matching the decisions you need to make
- [Layout](docs/agents/architecture.md) · [Build, run, dependencies](docs/agents/build.md) · [Strip demos, scaffold, TechEmpower](docs/agents/clean.md)
- [Server, DB tags and ACME](docs/agents/configuration.md) · [JSON reflection, migrations and SQL export](docs/agents/cli.md)
- For handler, route, filter or helper changes and rebuilds read [controllers](docs/agents/controllers.md). [CRUD example](docs/agents/crud.md)
- For pages add [views](docs/agents/views.md) for data, tenant themes, assets and template compilation.
- For protected routes add [routing](docs/agents/routing.md). Also read it for masks, rate limits, titles, RBAC registration, grants and dispatch.
- For coroutine handlers add [async](docs/agents/async.md). For async ORM combine it with relevant query, binding, write and cache topics.
- [Add DBs or models, extend logic, regenerate](docs/agents/models.md) · [Joins, foreign keys and portability](docs/agents/relations.md)
- [Queries](docs/agents/queries.md) cover filters, grouping, pagination, unsupported predicates, connection borrowing and SQL debugging.
- [Binding reads, writes and credentials](docs/agents/prepared.md) · [Insert, update, dirty fields and delete](docs/agents/writes.md)
- [Raw SQL, large rows and transactions](docs/agents/sql.md) · For transactions with models add [borrowing](docs/agents/queries.md) (last bullet).
- [Cache stores, hits, expiry and eviction](docs/agents/cache.md) · [ORM overloads, contracts and same-engine tag switches](docs/agents/api.md)
## Generated files
Avoid hand-editing generated `models/` and `orm/` code. Change shared templates in `vendor/httpserver/include/`
and regenerate from the database with `bin/paozhu_cli orm <dbtag>`. Every build runs `paozhu_codegen` (`bin/paozhu_pre`).
Never write controller headers. It overwrites `controller/include/<name>.h` with a declaration per `//@urlpath` function
in `controller/src/<name>.cpp`. Rebuild after edits to refresh generated `common/autocontrolmethod.hpp` instead of editing it.
Each `reg_raw` and `reg_urlpath` ends with `// controller/src/<rel_path>:<line>` pointing to the annotation.
## Security
Prevent traversal with `std::filesystem::canonical`. Temporary files must grant no group or other permissions.
Use secure random session IDs, validate sessions for sensitive operations and support configurable expiry.
TLS requires OpenSSL 3.0+ and automatic OCSP stapling. ACME automatically issues and renews certificates.
Bind ORM parameters to prevent SQL injection. Encrypting sensitive config and least-privilege DB connections are recommended.
Register outbound HTTP, RPC, socket, WebSocket, MQTT and SMTP read deadlines on the single process-wide `client_context` thread.
Never use per-connection watchdog threads or `SO_RCVTIMEO`. Both leak resources per session. Accept several seconds'
delay from whole-second expiry on four-second ticks. Hold clients by `std::shared_ptr` (registry uses `weak_ptr`).
Expose `timeout_end`, `iserror`, `iswait_exit`, `get_timeout()`, `set_timeout()` and `close_connect()`.
## Credentials and transactions
- Never use raw credentials or escape them in controllers. For `admin/loginpost` and `superadmin/loginpost` bind
`client.post["username"].to_trim()` via `where("name", username)…exec_one()`. Bind identical name bytes on
`admin/rbac/sysuser/add` via `exec_insert()` or login fails. Only pass `client.post["password"].to_string()`
unchanged to `md5()` to preserve the digest. Only the ORM escapes. MySQL `escape_text_value` doubles quotes but keeps
backslashes, so pre-escaping can consume one quote and end the literal early. Reserve `obj_val::to_escape()` for
hand-spliced MySQL `orm::db_conn::query()` or `edit_query()`. See `vendor/httpserver/include/request.h` and
`vendor/httpserver/src/request.cpp` (`to_sql_mysql_escape`) for MySQL escapes. Non-strings convert plainly.
Strings trim edge space/tab/CR/LF. PostgreSQL/SQLite retain backslashes. No LIKE `%`/`_`, HTML or charset handling.
- **Transactions.** Use `orm::db_conn` (`orm_query.h`) with `begin_commit()` then `commit()` or `rollback()` (or use `async_` variants).
All statements share its write connection. Models must borrow it via `lock_conn(txn_conn)` after a successful begin.
Socket loss rolls back. Tracked calls fail and close for pool removal instead of reconnecting. Tracking reads SQL text,
so `SET autocommit=0` escapes detection and a reconnect commits the next write independently.
