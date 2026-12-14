<a id="s5-7"></a>

<!-- source: 1145-1225 -->
### 5.7 Raw SQL Queries

When complex SQL is needed or ORM does not support the query, use `orm::db_conn` as an independent database connection:

```cpp
#include "orm.h"
#include "orm_query.h"

// 1. Define a result structure inheriting from orm::Base, using ORM_NAMES macro
namespace orm::cust
{
    struct LocalusersqlStruct : orm::Base<LocalusersqlStruct>
    {
        unsigned int adminid;
        std::string name;
        std::string nickname;
        ORM_NAMES(adminid, name, nickname);
    };
}

// 2. Use an independent database connection to execute SQL
std::vector<orm::cust::LocalusersqlStruct> loaduser;
auto ulink = std::make_unique<orm::db_conn>("cms");  // "cms" is the database label in orm.conf

std::string sqlstring = "SELECT adminid,name,nickname FROM sysuser where 1 limit 1";

// Synchronous mode
ulink->query(sqlstring, loaduser);

// Coroutine mode (inside an asio::awaitable function)
co_await ulink->async_query(sqlstring, loaduser);

// 3. Read results
for (auto &row : loaduser)
{
    client << "adminid:" << row.adminid
           << ", name:" << row.name
           << "<br />";
}
```

**Note**: The fields selected in the SQL must correspond one‑to‑one with the fields in the returned structure.

**The model object also runs raw SQL.** `orm::db_conn` is a standalone connection;
every model has its own set of entry points that reuse its connection pool and tag.

```cpp
auto articles = orm::cms::Article();

std::vector<orm::cust::ArticleTopSql> top;
unsigned int rows = articles.query("SELECT aid,title FROM article WHERE isopen=1 LIMIT 3", top);
// rows == top.size(); the struct must satisfy orm::Base / ResultHasSetVal

co_await articles.async_query(sqlstring, top);          // coroutine form

int affected = articles.edit_query("UPDATE article SET readnum=readnum+1 WHERE topicid=3");
co_await articles.async_edit_query(sql);                // coroutine form
```

| Method | Returns | Behaviour |
|--------|---------|-----------|
| `query(sql, rows)` / `async_query(sql, rows)` | rows fetched | SELECT path; a non‑SELECT is handed to `edit_query` and its result set is discarded |
| `edit_query(sql)` / `async_edit_query(sql)` | affected rows | sends anything through the edit connection; `sqlstring` is left alone |
| `get_query()` | `std::string` | the last generated statement, for logging; not set by `edit_query` |
| `effect()` | `unsigned int` | `effect_num` — affected rows for a write, row count for a fetch |
| `commit_insert()` / `commit_insert(row)` | `std::string` | the INSERT text, without sending it |
| `commit_update(fields)` / `commit_remove()` | `std::string` | the UPDATE / DELETE text, without sending it |

Reading takes `query(sql, rows)`, writing takes `edit_query(sql)`; there is no
`query(sql)` that takes only a statement, so a leftover call of that shape is a compile
error rather than a read that quietly returns zero rows. Never splice request data into any
of them — interpolate only values your own code produced, as in the `orm::db_conn` example
above.

`commit_*` are the escape hatch for statements the query DSL cannot express: they build the
same text the corresponding `save()`/`update()`/`remove()` would have sent, so you can
inspect it, log it, or pass it to `edit_query()` / a bulk importer. `commit_update()` and
`commit_remove()` refuse to produce an unbounded statement — with an empty `wheresql` they
fall back to the primary key, and with neither they return `""` (`commit_update()` also
sets `error_msg = "warning empty where sql!"`). `commit_insert()` has no such guard.
<!-- /source -->

**Transactions** are in the [project guide](../../AGENTS.md#transactions).

<!-- source: 1238-1245 -->
**Rows over 16 MB (MySQL).** A single row whose text-protocol packet exceeds 16 MB — a large
`LONGTEXT`/`LONGBLOB`, or `REPEAT()` of ~16.7 M characters — is not read: the fetch stops there,
sets `error_code = 20` with `result row over 16MB (0xFFFFFF split) not supported`, returns the rows
it delivered before that one, and leaves the connection usable. The same ceiling applies to a bound
parameter (`COM_STMT_EXECUTE: payload too large`, also `error_code = 20`). Select narrower columns
instead.
<!-- /source -->
