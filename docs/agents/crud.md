# Article CRUD example
Include `orm.h`, `httppeer.h`, `func.h` and `testcrud.h` before opening namespace `http`.
Use [controller](controllers.md) signatures (`std::string`, `client`, return `""`) for `//@urlpath(null,crud/X)` → `crud_X`.
Each uses a fresh `orm::cms::Article m`. Let `uid` be `client.session["userid"].to_int()` and IDs unsigned via `to_int()`.
- **list** takes unsigned `client.get["page"].to_int()`, replacing zero with one.
  `auto [min,max,current,total] = m.page(page,10,5)` counts before filtering (10 rows, 5 page links).
  `m.where("userid",uid).desc("aid").fetch()` supplies `m.record`. Let `v` denote `client.val`.
  After `v["list"].set_array()`, `push` one `obj_val` per record with `id` from `aid` and `title` from `title`.
  After `v["pagination"].set_object()`, fill its `total` and `current` from the tuple. Render `peer->view("crud/list")`.
- **addpost** sets `m.data.userid` to `uid` and copies POST `title` and `content` via `to_string()` to matching fields.
  `m.save()` sets the PK and returns affected rows and auto-ID. **editpost** copies only POST title and reads POST `id`.
  Edit with `m.where("aid",id).update("title")`. Both use `client.goto_url("/crud/list",3,msg)` with a success message.
- **delete** uses GET `id` in `m.where("aid",id).remove()`, sets `client.val` code 1 and success msg, then `client.out_json()`.
