<a id="s5-9"></a>

<!-- source: 1300-1342 -->
### 5.9 LEFT JOIN / INNER JOIN

`leftJoin<T>()` / `innerJoin<T>()` take the joined **model type**, then a `join*` chain
configures the join. The joined columns appear in the outer SELECT, and the result rows
land in the main model's `record`.

```cpp
// SELECT world.id, world.randomnumber, fortune.message
// FROM world LEFT JOIN fortune ON fortune.id = world.id
auto world = orm::World();
world.btId(2).ltId(6);
world.select("id,randomnumber");
world.leftJoin<orm::Fortune>().joinOn("id", "id").joinSelect("message");
world.fetch();
```

`joinOn(join_col, main_col)` compares one column of the joined table with one column of
the main table; the right-hand name may be a `cols` enum.

`joinWhere()` / `joinWhereOr()` / `joinDesc()` / `joinAsc()` / `joinGroup()` only take
effect once `joinLimit()` is also set: without a limit the ORM emits a plain
`LEFT JOIN tbl ON …` and never builds the sub-query those methods feed. With a limit it
wraps the joined table in `( SELECT … WHERE … ORDER BY … LIMIT n )`, and adding
`joinGroup()` turns that into a `ROW_NUMBER() OVER (PARTITION BY …)` window, i.e. top-N
rows **per group**:

```cpp
// 2 newest articles per topic, for topics owned by user 1
auto topic = orm::cms::Topic();
topic.eqUserid(1);
topic.select("topicid,title AS topictitle");
topic.innerJoin<orm::cms::Article>()
     .joinOn("topicid", orm::cms::topic_info::cols::topicid)
     .joinSelect("aid, title AS arttitle")
     .joinWhere("userid", orm::wq::eq, 1)
     .joinGroup("topicid")
     .joinDesc("aid")
     .joinLimit(2);
topic.fetch();
```

`joinParAppend()` adds further `PARTITION BY` columns.
<!-- /source -->

<a id="s5-10"></a>

<!-- source: 1343-1422 -->
### 5.10 Foreign Keys: oneXXX / manyXXX

`paozhu_cli orm` reads the database's real single-column foreign keys and, for each
related table `{Camel}`, emits `one{Camel}` / `many{Camel}` on both sides of the
relationship. Their bodies live in the generated `orm/{tag}/{table}_opsql.cpp`, so that
file must be in the build for the accessors to link.

```cpp
// child side: fk_child.parent_id -> fk_parent.id
auto child = orm::FkChild();
child.where(orm::fk_child_info::cols::id, 1);
child.fetch_one();                       // oneXXX keys off data, so load the row first

auto parent = child.oneFkParent();       // FkParent scoped to this row's parent_id
parent.fetch_one();

auto parent2 = child.oneFkParent(2);     // explicit key instead of the current row

auto decorated = orm::FkParent();        // void overload: decorate, then keep chaining
child.oneFkParent(decorated);
decorated.select("id,name");

// parent side: all children of every row currently in record
auto parents = orm::FkParent();
parents.fetch();                         // manyXXX keys off record, so fetch first
auto children = parents.manyFkChild();   // WHERE parent_id IN (<ids in record>)
children.fetch();
```

`many{Camel}` builds its `IN (...)` list from
`get_cols_vec<{self}_info::cols::pk>()`, i.e. the primary keys of the rows already
loaded. Load children once and group them in memory instead of
calling the accessor per row — per-row calls are one query each. The `one{Camel}(obj&)`
and `many{Camel}(obj&)` overloads return `void` and add the scope to the model you pass
in, which is how you attach a `select()` or an extra `where()` to the relation.

### 5.11 Cross-Dialect Usage: MySQL / PostgreSQL / SQLite

The three dialects expose the same public API — `mysqlorm.hpp`, `sqliteorm.hpp` and
`postgresqlorm.hpp` differ only in private escaping and placeholder helpers. What differs
is which generated model you use, because a model is bound to the tag it was generated
from at codegen time; there is no runtime switch.

```cpp
auto a = orm::Fortune();          // [default]   MySQL      namespace orm
auto b = orm::cms::Article();     // [cms]       MySQL      namespace orm::cms
auto c = orm::pg::Fortune();      // [pg]        PostgreSQL namespace orm::pg
auto d = orm::lite::Fortune();    // [lite]      SQLite     namespace orm::lite
```

| | MySQL | PostgreSQL | SQLite |
|---|---|---|---|
| `orm.conf` `dbtype` | `mysql` | `postgresql` | `sqlite` |
| `host` / `port` | host / 3306 | host / 5432 | DB file path / empty |
| model namespace | `orm` or `orm::{tag}` | `orm::pg` | `orm::lite` |
| generated tree | `orm/{tag}/` | `orm/pg/` | `orm/lite/` |
| prepared placeholder | `?` | `$1…$n` | `?` |

PostgreSQL emits `DEFAULT` for a zero auto-increment primary key so the sequence assigns
it; SQLite binds `NULL` for the same case. Everything else — `exec_*`, joins, FK
accessors, `andsub()/orsub()/endsub()` — behaves identically across the three.

**SQLite: one resident connection per db file.** For a `dbtype = sqlite` tag the pool
hands every caller the *same* connection object, and one worker thread per db file
serializes the statements. That has three consequences you have to design around:

- A transaction is a property of the shared session, not of your `orm::db_conn` object.
  While it is open, every other caller's statement runs inside it too: an `INSERT` from
  another request reports `affected = 1` and is then rolled back when the holder rolls
  back. So writes that belong to the transaction must go through the same handle
  (`model.lock_conn(ulink->sqlite_edit_conn)`, see [§5.5](queries.md#s5-5)), and nothing unrelated —
  another request, another model object, a scheduled task — may touch that tag while the
  transaction is open. Keep lite transactions short.
- `commit()` / `rollback()` do not check who opened the transaction: the first caller to
  call ends it for everyone. Finish the transaction on the same `orm::db_conn` that
  opened it, and never call `commit_transaction()` on a handle you merely borrowed.
- The auto-increment id belongs to the session, so read it in the same submission as the
  write. The generated `insert()` / `save()` / `exec_insert*()` already do; do not hand
  an `INSERT` to `orm::db_conn` and then read `last_insert_rowid()` as a second call.
<!-- /source -->

### Database FAQ

<!-- source: 2042-2050 -->
**Q: How do I switch between PostgreSQL and MySQL?**  
You don't switch at runtime. Each generated model is bound to its `orm.conf` tag at
code-generation time, so `orm::Fortune` can only ever talk to the MySQL `[default]`
section, while `orm::pg::Fortune` and `orm::lite::Fortune` are separate generated classes
tied to PostgreSQL and SQLite. To run on another engine, generate that tag with
`./bin/paozhu_cli orm <tag>` and use its namespace; `dbtype` in `orm.conf` decides which
client a *new* tag gets, and `./bin/paozhu_cli dbconvert <from> <to>` moves the data
across.
<!-- /source -->
