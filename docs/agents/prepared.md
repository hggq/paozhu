<a id="s5-8"></a>

<!-- source: 1246-1299 -->
### 5.8 Prepared Statement Queries

Every read and write has a prepared twin. The condition-building API is shared, so
`where()`, the per-field DSL and `andsub()/orsub()/endsub()` all work unchanged — the
difference is only in how the SQL reaches the server: values are bound as parameters
(`?` on MySQL and SQLite, `$1…$n` on PostgreSQL) instead of being escaped into the
statement text, so no value can alter the query shape.

```cpp
auto world = orm::World();
world.AND("id", orm::wq::be, 1)
     .AND("id", orm::wq::le, 200)
     .orsub()
     .AND("randomnumber", orm::wq::bt, 5000)
     .OR("randomnumber", orm::wq::lt, 200)
     .endsub();

unsigned int total = world.exec_count();          // vs. count()
world.select("id,randomnumber");
world.exec_fetch();                               // rows into world.record
std::vector<orm::cust::WorldRowStruct> rows;
world.exec_fetch_to(rows);                         // rows into a custom struct
world.exec_one();                                   // single row lands in world.data
```

Writes follow the same naming, and mirror the text-path return values:

```cpp
auto model = orm::cms::Testa();
model.data.parentid = 7;
model.data.content  = "prepared insert";
auto [effect, newid] = model.exec_insert();       // same tuple as save()

model.clear();
model.data.content = "prepared update";
model.where(orm::cms::testa_info::cols::id, newid);
model.exec_update("content");                     // or exec_update() for all set fields
model.exec_update_fields({{"content", "x"}});     // explicit name/value pairs
model.exec_update_col("parentid", 3, '+');        // += 3   ('-' decrements)
model.exec_replace_col("content", "old", "new");
model.exec_remove();

auto batch = orm::cms::Testa();
batch.record.push_back(row1);                     // meta structs
batch.record.push_back(row2);
auto [batch_effect, first_id] = batch.exec_insert_batch();
```

`exec_page(page, per_page, list_num)` and `exec_count()` are the prepared equivalents of
`page()` and `count()`. Async versions prefix `async_exec_` ([§5.12](async.md#s5-12)). Prefer the `exec_`
family for anything whose value comes from a request; the text family is kept for
compatibility and for SQL fragments (raw `whereIn("id", "1,2,3")`, expressions in
`select()`) that must be spliced into the statement.
<!-- /source -->
