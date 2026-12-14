<a id="s5-6"></a>

<!-- source: 1014-1144 -->
### 5.6 ORM Data Manipulation

```cpp
auto model = orm::cms::Article();

// Insert
model.data.title = "Title";
model.data.content = "Content";
model.data.userid = 1;
auto [effect, newId] = model.save();   // returns [affected rows, auto-increment ID]; save() already sets PK

// Update
model.data.title = "New Title";
model.where("aid", id).update("title");

// Batch update
model.data.status = 1;
model.where("userid", 1).update("status");

// Delete
model.where("aid", id).remove();

// Increment / decrement
model.where("aid", id).update_col("readnum", 1);     // readnum + 1
model.where("aid", id).update_col("stock", -1);      // stock - 1

// Replace in column
model.where("aid", id).replace_col("content", "old", "new");

// Query by primary key (setPK records the auto-increment ID after save();
// it cannot replace a where() query)
model.where("aid", id).fetch_one();
```

**Update only the columns you touched** — `update_dirty()`, its coroutine twin
`async_update_dirty()`, and the prepared pair `exec_update_dirty()` /
`async_exec_update_dirty()`. A column counts as touched only when the generated
per-field setter writes it; assigning `model.data.x` directly leaves no trace, and the
primary-key setters (`setAid`, `setPK`) never mark dirty.

```cpp
auto model = orm::cms::Article();
model.setTopicid(7);            // marks topicid dirty
model.setTitle("New Title");    // marks title dirty
model.data.content = "quiet";   // NOT dirty — this column is not in the UPDATE

model.where("aid", id).update_dirty();       // UPDATE ... SET topicid=7,title='New Title'
model.clear_dirty();                         // reset by hand if needed
model.where("aid", id).exec_update_dirty();  // same set, values bound as parameters
```

Guard rails, in both the text and the prepared form: with no dirty column the text path
returns `0` and sends nothing, while `exec_update_dirty()` sets `iserror` and returns
`(unsigned int)-1`. When `wheresql` is empty the statement falls back to the primary key
(`getPK() > 0`); with neither, the text path returns `0` and the prepared path refuses to
emit the statement. A successful update clears the dirty bits.

**`save()` is a switch, not an insert** — when the model already carries a primary key
(`getPK() > 0`) and `isrealnew` is false, `save()` emits `UPDATE ... WHERE pk = ...`
instead of an INSERT. Use `insert()` or `save(true)` when a new row is what you want.

```cpp
auto articles = orm::cms::Article();
articles.data.title = "Title";
auto [effect, newId] = articles.insert();   // always INSERT, returns [affected rows, new id]

articles.data.title = "Second";
auto [e2, id2] = articles.save(true);       // always INSERT even though a PK is set

articles.data.title = "Patched";
auto [e3, _] = articles.save();             // UPDATE the row whose pk == id2
```

`insert()` has three overloads — `insert()` takes the row from `data`, `insert(row)` takes
one `meta`, `insert(rows)` takes a `std::vector<meta>` and emits a single multi-row
`INSERT INTO t (every column) VALUES (...),(...)`, so a row you did not fill writes `0` /
`''` rather than the column default. All three return `[affected rows, insert id]` and call
`setPK()` with that id. A multi-row statement yields **one** id for the whole batch (MySQL
reports the first generated key), so it identifies a single row at best — re-query if the
callers need every new primary key.

```cpp
auto rows = std::vector<orm::cms::article_info::meta>();
// fill every column of each row, then:
auto [batch_effect, batch_id] = articles.insert(rows);
```

`set_data(row)` assigns a whole `meta` into `data` and returns the chain; `get()` is a
no-op that returns the model reference, so a long chain can be split across statements.
Neither has a call site in this repository yet — `model.data = row;` is what the existing
controllers use.

```cpp
orm::cms::Article one_row;                 // fetched elsewhere
articles.set_data(one_row.data).insert();  // data = one_row.data, then INSERT
```

**Batch upsert / replace of the whole `record` set** — `update_batch(fieldname)` sends one
statement built from `record`, not from `data`, and returns `0` immediately when `record`
is empty. Which statement it is depends on the dialect and on the argument:

| Dialect | `update_batch("a,b")` | `update_batch("")` |
|---|---|---|
| MySQL | `INSERT ... ON DUPLICATE KEY UPDATE` | `REPLACE INTO` |
| PostgreSQL | `INSERT ... ON CONFLICT (pk) DO UPDATE SET` | `INSERT ... ON CONFLICT DO NOTHING` |
| SQLite | `INSERT ... ON CONFLICT(pk) DO UPDATE SET` | `REPLACE INTO` |

The upsert form needs the conflict target, so the primary key must be set in every row of
`record`. There is no async twin and no prepared twin — use `exec_insert_batch()` for a
prepared batch insert.

**Soft delete** — `soft_remove()` / `soft_remove("extra, set, clauses")` run the `UPDATE`
that the generator emits from the table's column names, so a row is flagged rather than
deleted. `paozhu_cli orm` recognises a fixed set of conventions and writes the matching
assignment into `{table}_base.h::soft_remove_sql()`:

| Column name | Emitted assignment |
|---|---|
| `isdelete`, `deleted`, `isdeleted`, `is_deleted`, `is_delete`, `order_deleted`, `order_delete` | `col=1` |
| `deletetime`, `delete_time`, `deletedtime`, `deleted_time`, `deleted_at`, `delete_at` | `col=<unix time>` (the value is also copied into `data` when that column is selected) |

A table with none of those columns gets an empty body, and then `soft_remove()` sets
`error_msg = "soft delete field empty."` and returns `0` without sending anything. No table
in this repository currently has a matching column, so treat the API as available for new
schemas only. Like `remove()`, an empty `wheresql` falls back to the primary key and
`group()/order()/limit()` are appended to the statement.

```cpp
articles.where("aid", id).soft_remove();   // UPDATE article SET isdelete=1 WHERE aid = id
```
<!-- /source -->
