# ORM writes
`orm::cms::Article m` uses `m.data=row` in controllers. Unused chains include `m.set_data(row).insert()` and identity `m.get()` by reference.
- Insert/save return [affected rows, ID]. Inserts call `setPK(ID)`, so `save()` with `getPK()>0` updates by PK (unless WHERE supplied).
- Force INSERT via `save(true)`, `insert()` (both use data), `insert(row)` or one multi-row `insert(rows)`.
  For `article_info::meta` or `std::vector<meta>` fill all columns (0/'' override defaults). One ID (MySQL first). Re-query for all keys.
- After `m.data.title="Title"`, use `m.where("aid",id).update("title")` or filter by userid for multiple rows.
  Likewise use `update_col("readnum",1)` (negative to decrement) or `replace_col("content","old","new")`.
  Fetch via `m.where("aid",id).fetch_one()`, never substitute `setPK`.
- Only generated non-PK setters (`setTopicid`, `setTitle`) mark dirty fields. Reset with `clear_dirty()`. `data`, `setAid` and `setPK` don't.
  `update_dirty()` and bound `exec_update_dirty()` (also prefix `async_`) write touched columns and clear on success.
  No dirty columns → no SQL, text returns 0, bound sets `iserror` and returns `(unsigned int)-1`.
  Empty WHERE falls back to positive PK. Without either, text returns 0 and bound refuses execution.
- `update_batch("a,b")` upserts all `record` in one INSERT (empty returns 0). Set each PK for MySQL DUPLICATE KEY or PG/SQLite CONFLICT(pk).
  `""` means REPLACE INTO (PG ON CONFLICT DO NOTHING). No async/prepared twin. Use `exec_insert_batch()` for prepared inserts.
- `where("aid",id).remove()` and `soft_remove()` fall back to PK without WHERE and append `group()/order()/limit()`.
  Soft removal accepts extra SET fields. `paozhu_cli orm` generates UPDATE in `{table}_base.h::soft_remove_sql()`.
  Flags isdelete, deleted, isdeleted, is_deleted, is_delete, order_deleted, order_delete get 1.
  Set deletetime, delete_time, deletedtime, deleted_time, deleted_at, delete_at to Unix time (also in data when selected).
  No match → no SQL, 0, `error_msg="soft delete field empty."`. Treat as new-schema only despite [Testa](../../orm/cms/include/testa_base.h).
