For raw statements in the query examples, see [§5.7](sql.md#s5-7).

<a id="s5-3"></a>

<!-- source: 850-915 -->
### 5.3 Basic ORM Queries

A condition can be written three equivalent ways. Pick one per call chain; all three end
up in the same `wheresql` vector.

```cpp
#include "orm.h"

auto model = orm::cms::Article();

// 1. column name as a string
model.where("userid", 123).fetch();

// 2. type-safe column enum  (orm::{tag}::{table}_info::cols)
model.where(orm::cms::article_info::cols::userid, 123).fetch();

// 3. generated per-field DSL — one method per column, {op}{Field}
//    ops: eq nq bt be lt le like null notnull, each with an or{op}{Field} sibling
model.eqUserid(123).fetch();
```

The first argument is always a **column name**, never a SQL fragment. There is no
`where("isopen=1")`: that single-argument overload was removed from all three templates
because it stamped `op_type` with `orm::wq::qb`, no builder had a case for it, and the
condition was silently dropped — which could widen an `update()` or `remove()` to the
whole table. Writing the operator inside the column string is not a supported spelling
either; `where(" aid=", aid)` fails the `findcolpos` check and sets
`field is not table column`. Pass the column and the value separately
(`where("isopen", 1).where("aid", aid)`), and when the query shape really is exotic, run
the statement through `orm::db_conn` ([§5.7](sql.md#s5-7)).

```cpp
// Comparison helpers (string or cols enum as the first argument)
model.whereBE("price", 100);      // >=
model.whereBT("price", 100);      // >
model.whereLT("price", 100);      // <
model.whereLE("price", 100);      // <=
model.whereNQ("price", 100);      // !=
model.whereNull("deleted_at");
model.whereNotNull("deleted_at");

// Several conditions AND together by default; whereAnd/whereOr state it explicitly
model.where("userid", 123)
     .whereAnd("status", 1)
     .fetch();

// LIKE: the ORM attaches the % wildcards, callers must NOT write them
model.whereLike("title", "kw");        // LIKE '%kw%'
model.whereLikeLeft("title", "kw");    // LIKE '%kw'  (suffix match)
model.whereLikeRight("title", "kw");   // LIKE 'kw%'  (prefix match)
model.whereNotLike("title", "kw");     // NOT LIKE '%kw%'
// the same four exist with an Or prefix: whereOrLike / whereOrLikeLeft /
// whereOrLikeRight / whereOrNotLike. Passing "kw%" yourself yields "kw%%".

// Ordering
model.desc("aid").fetch();             // ORDER BY aid DESC
model.asc("addtime").fetch();

// Pagination
auto [minpage, maxpage, curpage, total] = model.page(1, 10);
model.fetch();

// Count
unsigned int total = model.count();
```
<!-- /source -->

<a id="s5-4"></a>

<!-- source: 916-949 -->
### 5.4 Parenthesis Grouping (Boolean Logic)

`andsub()` and `orsub()` open a parenthesis and choose how it joins to what precedes it
(`andsub` = `AND (`, `orsub` = `OR (`); `endsub()` closes it with `)`. They take no
conditions themselves, and nothing is auto-balanced — an unclosed group yields invalid SQL.

```cpp
// WHERE isopen >= 1 AND aid > 0 AND (title LIKE '%kw%' OR content LIKE '%kw%')
art.beIsopen(1)
   .btAid(0)
   .andsub()
   .likeTitle("kw")
   .orlikeContent("kw")
   .endsub()
   .fetch();
```

The same three methods feed the prepared path ([§5.8](prepared.md#s5-8)), where the generic `AND()` / `OR()`
spelling is available too:

```cpp
// WHERE id >= 1 AND id <= 200 AND (randomnumber > 5000 OR randomnumber < 200)
world.AND("id", orm::wq::be, 1)
     .AND("id", orm::wq::le, 200)
     .orsub()
     .AND("randomnumber", orm::wq::bt, 5000)
     .OR("randomnumber", orm::wq::lt, 200)
     .endsub();
world.exec_count();
```

`clearWhere()` drops every accumulated condition (including group markers) so one model
object can be reused for the next query.
<!-- /source -->

<a id="s5-5"></a>

<!-- source: 950-1013 -->
### 5.5 Advanced ORM Queries

```cpp
// Limit results
model.limit(10).fetch();
model.limit(5, 10).fetch();  // offset, count

// Select fields
model.select("aid,title,addtime").fetch();

// Grouping
model.group("category_id").fetch();

// Aggregate functions (no sum/avg/max/min chain methods;
// use a SELECT alias plus a custom struct with fetch_to)
namespace orm::cust
{
    struct SumStruct : orm::Base<SumStruct>
    {
        long long total;
        ORM_NAMES(total);
    };
}
std::vector<orm::cust::SumStruct> result;
model.select("sum(price) as total");
model.fetch_to(result);    // result[0].total holds the aggregate

// IN lists: a container of values, or a comma-separated string
std::vector<long long> ids = {1, 2, 3};
model.whereIn("category_id", ids).fetch();
model.whereIn("category_id", "1,2,3").fetch();
model.whereNotIn("category_id", ids).fetch();
// No overload takes a query object, so a subquery is either a fetch-then-bind
// (run the inner query, collect its ids into a vector, pass it above) or a raw
// statement through orm::db_conn (§5.7).

// Batch operations: keep the same connection (within transactions)
model.lock_conn();
model.where("id", 1).fetch_one();
// ... more operations
model.unlock_conn();

// Inside an orm::db_conn transaction the plain lock_conn() is not enough: the model still
// borrows its own connection from the pool, so its writes go to another session and are
// committed on their own. Pass the transaction connection to lock_conn() and the model
// borrows that one instead; unlock_conn() then only unbinds — ownership stays with db_conn,
// which returns the connection to the pool when it commits or rolls back.
auto ulink = std::make_unique<orm::db_conn>("cms");
if (ulink->begin_commit())
{
    auto article = orm::cms::Article();
    article.lock_conn(ulink->mysql_edit_conn);   // the connection begin_commit() is holding
    article.data.title = "in transaction";
    article.where("aid", 1).update("title");     // now really inside the transaction
    article.unlock_conn();
    ulink->commit();                             // or rollback()
}
```

The connection member name follows the dialect: `mysql_edit_conn`, `pg_edit_conn`,
`sqlite_edit_conn` (all public on `orm::db_conn`). Binding the wrong type is a compile error,
so a model can never attach to another engine's transaction. Passing an empty pointer is a
no-op, so only call this after `begin_commit()` returned true.
<!-- /source -->

### Query FAQ

<!-- source: 2051-2058 -->
**Q: A predicate the query DSL does not cover — how do I express it in `where()`?**  
You cannot hand a SQL fragment to `where()`. Its first argument is a column name and the
operator is a separate argument (`where("price", orm::wq::be, 100)`, or
`where("price", ">=", 100)`). For anything the DSL does not cover — full‑text matches,
`EXISTS`, expressions over several columns — run the statement verbatim through
`orm::db_conn` ([§5.7](sql.md#s5-7)) with a custom `orm::Base` struct, and interpolate only values your
code produced, not request data.
<!-- /source -->

<!-- source: 2065-2067 -->
**Q: How can I debug SQL queries?**  
Set `debug_enable = 1` in `server.conf`; ORM will log the generated SQL statements.
<!-- /source -->
