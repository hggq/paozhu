<!-- source: 1736-1926 -->
### 8.2 ORM Chainable Query Methods

Method names below are the ones defined in
`vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp`; the three dialects expose the
same set.

**Conditions** — the first argument is either a column name (`"status"`) or a
`{tag}::{table}_info::cols` value. It is never a SQL fragment; there is no
`where("isopen=1")` overload ([§5.3](queries.md#s5-3)). Every `whereXxx` below has a `whereOrXxx` sibling
taking the same arguments; it only differs in joining with `OR` to the condition that
precedes it, which is what you want inside a group opened by `andsub()` / `orsub()`.

| Method | SQL | Example |
|--------|-----|---------|
| `where(col, val)` | `AND col = ?` | `.where("status", 1)` |
| `whereEQ` / `whereNE` | `=` / `!=` | `.whereNE("status", 0)` |
| `whereBT` / `whereBE` | `>` / `>=` | `.whereBE("price", 100)` |
| `whereLT` / `whereLE` | `<` / `<=` | `.whereLT("price", 100)` |
| `whereGT` / `whereGE` | aliases of `whereBT` / `whereBE` | `.whereGE("price", 100)` |
| `whereNQ(col, val)` | `!=` | `.whereNQ("status", 0)` |
| `whereIn(col, vals)` | `IN (...)` — array, `std::vector`, or raw csv | `.whereIn("id", std::vector<int>{1,2,3})` |
| `whereNotIn(col, vals)` | `NOT IN (...)` | `.whereNotIn("id", "4,5")` |
| `whereNull(col)` / `whereNotNull(col)` | `IS NULL` / `IS NOT NULL` | `.whereNull("deleted_at")` |
| `whereAnd(col, val)` | explicit AND | `.whereAnd("type", 2)` |
| `whereOr(col, val)` | explicit OR | `.whereOr("tag", 3)` |
| `whereOrBT` / `whereOrBE` / `whereOrLT` / `whereOrLE` / `whereOrNQ` | `OR` with `>` / `>=` / `<` / `<=` / `!=` | `.whereOrLT("price", 100)` |
| `whereOrIn(col, vals)` / `whereOrNotIn(col, vals)` | `OR IN (...)` / `OR NOT IN (...)` | `.whereOrIn("id", ids)` |
| `whereOrNull(col)` / `whereOrNotNull(col)` | `OR IS NULL` / `OR IS NOT NULL` | `.whereOrNull("deleted_at")` |
| `where(col, "op", val)` | operator as a string (`"="`, `"!="`, `">"`, `"<"`, `"LIKE"`, `"NOT LIKE"`, …) | `.where("title", "NOT LIKE", "kw")` |

`whereOrGT` / `whereOrGE` and `whereOrEQ` / `whereOrNE` do not exist: `whereOr(col, val)`
already means `OR col = val`, and `>` / `>=` are spelled `whereOrBT` / `whereOrBE`.

**LIKE** — the ORM attaches the `%` wildcards; never pass them yourself.

| Method | SQL | Example |
|--------|-----|---------|
| `whereLike(col, v)` | `LIKE '%v%'` | `.whereLike("title", "kw")` |
| `whereLikeLeft(col, v)` | `LIKE '%v'` (suffix match) | `.whereLikeLeft("title", "kw")` |
| `whereLikeRight(col, v)` | `LIKE 'v%'` (prefix match) | `.whereLikeRight("title", "kw")` |
| `whereNotLike(col, v)` | `NOT LIKE '%v%'` | `.whereNotLike("title", "kw")` |
| `whereOrLike` / `whereOrLikeLeft` / `whereOrLikeRight` / `whereOrNotLike` | same four, joined with `OR` | `.whereOrLike("content", "kw")` |

**Grouping and modifiers**

| Method | Description | Example |
|--------|-------------|---------|
| `andsub()` | opens `AND (` | see [§5.4](queries.md#s5-4) |
| `orsub()` | opens `OR (` | see [§5.4](queries.md#s5-4) |
| `endsub()` | closes the parenthesis with `)` | see [§5.4](queries.md#s5-4) |
| `clearWhere()` | drop all conditions and group markers | |
| `clear()` | drop conditions, data and generated SQL | |
| `desc(col)` / `asc(col)` | `ORDER BY` | `.desc("aid")` |
| `order(col, "ASC")` / `order(col, "DESC")` | `ORDER BY` from a `cols` enum and a direction string — the column must be the enum, there is no `order("aid", "DESC")` overload | `.order(orm::cms::article_info::cols::aid, "DESC")` |
| `order("expr")` / `asc("expr")` / `desc("expr")` | `ORDER BY` with the argument copied verbatim | `.order("aid DESC, title ASC")` |
| `asc()` / `desc()` | `ORDER BY` on the primary key | `.desc()` |
| `limit(n)` / `limit(offset, n)` | `LIMIT` | `.limit(0, 20)` |
| `select(fields)` | column list, expressions and aliases allowed | `.select("id,title")` |
| `group(col)` | `GROUP BY` | `.group("topicid")` |
| `having(cond)` | `HAVING` | `.having("count(*) > 1")` |
| `lock_conn()` / `unlock_conn()` | reuse one connection across a batch | [§5.5](queries.md#s5-5) |
| `lock_conn(txn_conn)` | borrow the connection an `orm::db_conn` transaction is holding | [§5.5](queries.md#s5-5) |

**Execution — text path** (values escaped into the statement)

| Method | Returns |
|--------|---------|
| `fetch()` | effect count; rows land in `record`, `data` is left alone |
| `fetch_one(isappend = false)` | effect count; the row lands in `data`, and `record` is appended only when `isappend` is true |
| `fetch_append()` | appends rows to `record` |
| `fetch_to(vec)` / `fetch_one_to(obj)` | fill a custom `orm::Base` struct |
| `count()` | number of matching rows |
| `page(page, per_page, list_num)` | `[bar_min, bar_max, current, total]` |
| `save()` / `update(fields)` / `remove()` | `[effect, id]` / effect / effect |
| `insert()` / `insert(row)` / `insert(rows)` | `[effect, id]`; always INSERT, `rows` is one multi-row statement ([§5.6](writes.md#s5-6)) |
| `update_batch(fields)` | effect; one upsert (or replace, with an empty argument) built from `record` ([§5.6](writes.md#s5-6)) |
| `soft_remove()` / `soft_remove(extra)` | effect; the generated flag-column UPDATE, `0` when the table has none ([§5.6](writes.md#s5-6)) |
| `update_col(col, n, sign)` | increment (`'+'`) or decrement (`'-'`) |
| `replace_col(col, old, new)` | `REPLACE()` inside an UPDATE |
| `update_dirty()` | effect; `0` and no statement when no column is dirty ([§5.6](writes.md#s5-6)) |

**Execution — prepared path** ([§5.8](prepared.md#s5-8)): every read and single-row write above has an `exec_`
twin, and the coroutine form prefixes `async_`. No prepared equivalent exists for
`insert(rows)` (`exec_insert_batch()` covers the batch case), `update_batch()`,
`soft_remove()`, or the `query()`/`edit_query()` family.

| Text | Prepared | Async prepared |
|------|----------|----------------|
| `count()` | `exec_count()` | `async_exec_count()` |
| `page(...)` | `exec_page(...)` | `async_exec_page(...)` |
| `fetch()` | `exec_fetch()` / `exec_fetch_to(v)` | `async_exec_fetch()` / `async_exec_fetch_to(v)` |
| `fetch_one()` | `exec_one()` / `exec_one_to(v)` | `async_exec_one()` / `async_exec_one_to(v)` |
| `fetch_append()` | `exec_fetch_append()` | `async_exec_fetch_append()` |
| `save()` | `exec_insert()` | `async_exec_insert()` |
| batch insert | `exec_insert_batch()` | `async_exec_insert_batch()` |
| `update(...)` | `exec_update()` / `exec_update(fields)` / `exec_update_fields(pairs)` / `exec_update_dirty()` | `async_exec_update*()` (no `async_exec_update_fields`) |
| `update_col(...)` | `exec_update_col(...)` | `async_exec_update_col(...)` |
| `replace_col(...)` | `exec_replace_col(...)` | `async_exec_replace_col(...)` |
| `remove()` | `exec_remove()` | `async_exec_remove()` |

**Joins and foreign keys** ([§5.9](relations.md#s5-9), [§5.10](relations.md#s5-10))

| Method | Description |
|--------|-------------|
| `leftJoin<T>()` / `innerJoin<T>()` | start a join with model type `T` |
| `joinOn(join_col, main_col)` | `ON` condition, column to column |
| `joinSelect(fields)` | columns of the joined table to return |
| `joinWhere(col, op, val)` / `joinWhereOr(...)` | condition inside the joined sub-query (needs `joinLimit`) |
| `joinAsc(col)` / `joinDesc(col)` | order inside the joined sub-query (needs `joinLimit`) |
| `joinGroup(col)` / `joinParAppend(col)` | `PARTITION BY` column (needs `joinLimit`) |
| `joinLimit(n)` | switches to the sub-query form; with `joinGroup` = top-N per group |
| `one{Camel}()` / `one{Camel}(id)` / `one{Camel}(obj&)` | generated FK: the single related row |
| `many{Camel}()` / `many{Camel}(obj&)` | generated FK: all related rows for the loaded set |
| `get_cols_vec<{table}_info::cols::col>()` | the column values of `record`, the set `many{Camel}` scopes with. Generated per table in `_base.h`; an overload takes a `bool(const value&)` filter |

**Result cache** ([§5.13](cache.md#s5-13)) — "store" says which of the two maps a method touches: `meta`
holds one row (`data`), `vector` holds a row set (`record`).

| Method | Store | Notes |
|--------|-------|-------|
| `use_cache(ttl = 0)` | — | chainable; arms the next read — a text-path read or `exec_one()` / `exec_fetch()` |
| `isuse_cache(bydate = false)` | — | the arming flag, not a hit indicator; `is_hit_cache` is the hit flag |
| `set_cache_state(bool)` | — | force `iscache`, leaves `exptime` |
| `save_data_cache(ttl = 0)` | `meta` | stores `data` under `hash(sqlstring)` |
| `save_data_cache(name, row, ttl = 0)` | `meta` | caller-named key |
| `save_data_cache(key, row, ttl = 0)` | `meta` | a `std::size_t` key — use with `last_exec_cache_hash` |
| `save_cache(ttl = 0)` | `vector` | stores `record` under `hash(sqlstring)` |
| `save_cache(key, rows, ttl = 0)` / `save_cache(name, rows, ttl = 0)` / `save_vector_cache(name, rows, ttl = 0)` | `vector` | caller-named key |
| `save_cache(name, row, ttl = 0)` | `meta` | one row under a name |
| `get_data_cache(key)` / `get_record_cache(key)` | `meta` / `vector` | fill `data` / `record`, return `bool`; a miss resets them and returns `false` without touching `error_msg`, `iserror` or the connection |
| `get_cache(name)` / `get_vector_cache(name)` | `meta` / `vector` | return the stored value; **throw** `std::runtime_error` on a miss |
| `try_get_cache(name)` / `try_get_vector_cache(name)` | `meta` / `vector` | the non-throwing twins: `std::optional`, empty on a miss |
| `check_cache(key)` | `meta` | `-1` absent, else seconds remaining (negative once the deadline passed but the sweeper has not run yet) |
| `update_cache(ttl = 0)` / `update_cache(key, ttl)` | `vector` | re-arms the deadline under the same framework policy; `-1` absent, `1` refreshed |
| `remove_cache()` / `remove_cache(key)` | `meta` + `record` | the no-arg form keys off `hash(sqlstring)` and cannot reach a prepared entry; `true` when either store held the key |
| `clear_cache()` / `remove_exptime_cache()` | `meta` + `record` | whole stores / entries whose TTL lapsed |
| `last_exec_cache_hash` | — | public `std::size_t`: the key the last armed `exec_*` read used, for `remove_cache()`; `0` when none |

Read-through is built into `fetch()`, `fetch_append()`, `fetch_one()`, `get_one()`,
`exec_one()`, `exec_fetch()` and their `async_` twins, plus `fetch_row()`; `fetch_obj()`,
`fetch_to()` / `fetch_one_to()`, `count()` / `exec_count()`, `page()` / `exec_page()` and
`exec_fetch_append()` touch the cache in neither direction.

**Untyped result shapes** — for a column list the typed `meta` cannot express. These read
the same `select()/where()/limit()` state as `fetch()`.

| Method | Returns | Notes |
|--------|---------|-------|
| `fetch_obj()` | `std::vector<std::map<std::string, std::string>>` | one map per row; every value is a string and `NULL` becomes `""`, so a `0` and an empty column are indistinguishable |
| `fetch_row()` | `tuple<vector<string>, map<string, unsigned int>, vector<vector<string>>>` | column names, name → index, and the rows; positional access keeps duplicate column names |
| `fetch_json()` / `async_fetch_json()` | `http::obj_val` | an array of string-valued objects, ready to output |
| `get_one(id)` / `async_get_one(id)` | `long long` | one row by primary key into `data`; ignores `wheresql` entirely, so a chained `where()` is silently dropped |

Both forms of `get_one()` return the number of rows read, so `if (m.get_one(id) > 0)` means
the row landed in `data`. A result-cache hit reports the same codes as the read it replaced —
`record.size()` for a row-set read, `1` for a single-row read — so a caller that tests the
return value does not need to know whether the cache answered; `is_hit_cache` tells it which.

**Table and connection switching**

| Method | Description |
|--------|-------------|
| `set_table(name)` | overrides the table name for subsequent statements; an empty argument is ignored |
| `reset_table()` | restores `org_tablename` |
| `switchDB(tag)` | rebinds the model to another `orm.conf` tag **of the same engine** — a MySQL model refuses a `postgresql`/`sqlite` tag. On success `dbtag` follows the switch, so later statements and error text name the pool actually in use |
| `resetDB()` | the inverse: rebinds to `B_BASE::_rmstag`, the tag this model was **generated** from, and so drops whatever `switchDB()` pointed the object at. Chainable, same engine guard as `switchDB()` |
| `get_db_type()` | the model's compile-time engine, `DB_TYPE::MYSQL` / `POSTGRESQL` / `SQLITE` — a property of the generated class, not of the connection |
| `data` | the current row (`{table}_info::meta`) |
| `record` | the loaded row set (`std::vector<meta>`) |
| `error_msg` | last error text |
| `iserror` | latches once set — while it is true, most reads and writes return `0` without touching the database. Only `clear()` / `clearWhere()` reset it (both also clear `error_msg`) |

`switchDB()` changes only the pool the model borrows connections from, which makes it the
hook for same-engine sharding. It is a chainable `M_MODEL &` method, so
`model.switchDB("cms").where("aid", id).fetch()` is the intended spelling. A rejected switch
clears the connection and latches `iserror`, and the chain continues onto that object — the
read that follows returns `0` without touching a database, so check `error_msg` after the
chain rather than after the call. Both rejection texts name **the tag being asked for**:
`conn_pool not found <tag>` when no such section exists, `conn_pool db type error <tag>` when
the section is on another engine.

`resetDB()` is the matching return trip — `model.switchDB("cms").fetch()` then
`model.resetDB().fetch()` reads the shard and then the table's own database again, on one
object. It is a plain rebind, not a repair: it re-attaches the connection pool but, like
every other method, leaves a latched `iserror` alone. After a **failed** `switchDB()`, a
`resetDB()` restores `conn_obj` and `dbtag` yet the model still refuses to read — call
`clear()` (or `clearWhere()`) to drop the latch, and note that `clear()` also wipes
`error_msg`, so read it first.

---
<!-- /source -->
