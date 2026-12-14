<!-- source: 463-621 -->
### 4.7 Coroutine Controller Pattern

Controllers can be written using C++20 coroutines for non‑blocking asynchronous I/O. The framework automatically detects the return type and dispatches accordingly.

**Key rules**:
- Return type: `asio::awaitable<std::string>` (instead of `std::string`)
- Use `co_await` for all async ORM operations
- Use `co_return ""` instead of `return ""`
- Use `lock_conn()` / `unlock_conn()` to reuse a single connection in batch operations (avoid repeated connect/disconnect overhead)

**Example 1 – Basic coroutine controller** (no DB, plain response):

```cpp
//@urlpath(null,plaintext)
asio::awaitable<std::string> techempowerplaintext(std::shared_ptr<httppeer> peer)
{
    peer->type("text/plain; charset=UTF-8");
    peer->set_header("Date", get_gmttime());
    peer->output = "Hello, World!";
    co_return "";
}
```

**Example 2 – Coroutine with async ORM query**:

```cpp
//@urlpath(null,db)
asio::awaitable<std::string> techempowerdb(std::shared_ptr<httppeer> peer)
{
    peer->type("application/json; charset=UTF-8");
    peer->set_header("Date", get_gmttime());

    auto myworld = orm::World();
    unsigned int rd_num = rand_range(1, 10000);
    myworld.where("id", rd_num);
    myworld.limit(1);
    co_await myworld.async_fetch_one();   // Async single‑row fetch

    peer->output = myworld.data_tojson();
    co_return "";
}
```

**Example 3 – Coroutine with async batch queries** (using `lock_conn`/`unlock_conn`):

```cpp
//@urlpath(null,queries)
asio::awaitable<std::string> techempowerqueries(std::shared_ptr<httppeer> peer)
{
    peer->type("application/json; charset=UTF-8");
    peer->set_header("Date", get_gmttime());

    unsigned int get_num = peer->get["queries"].to_int();
    if (get_num == 0) get_num = 1;
    else if (get_num > 500) get_num = 500;

    auto myworld = orm::World();
    myworld.record.reserve(get_num);
    myworld.lock_conn();                 // Lock connection for reuse in loop
    for (unsigned int i = 0; i < get_num; i++)
    {
        myworld.wheresql.clear();
        unsigned int rd_num = rand_range(1, 10000);
        myworld.where("id", rd_num);
        co_await myworld.async_fetch_append();  // Async append to record set
    }
    myworld.unlock_conn();               // Release connection
    peer->output = myworld.to_json();
    co_return "";
}
```

**Example 4 – Coroutine with async update** (fetch + update in batch):

```cpp
//@urlpath(null,updates)
asio::awaitable<std::string> techempowerupdates(std::shared_ptr<httppeer> peer)
{
    peer->type("application/json; charset=UTF-8");
    peer->set_header("Date", get_gmttime());
    unsigned int get_num = peer->get["queries"].to_int();
    if (get_num == 0) get_num = 1;
    else if (get_num > 500) get_num = 500;

    auto myworld = orm::World();
    myworld.record.clear();
    myworld.record.reserve(get_num);
    myworld.lock_conn();
    for (unsigned int i = 0; i < get_num; i++)
    {
        myworld.wheresql.clear();
        myworld.where("id", rand_range(1, 10000));
        co_await myworld.async_fetch_append();
        if (myworld.effect() > 0)
        {
            unsigned int j = myworld.record.size() - 1;
            myworld.data.randomnumber = rand_range(1, 10000);
            myworld.record[j].randomnumber = myworld.data.randomnumber;
            co_await myworld.async_update("randomnumber");  // Async update
        }
    }
    myworld.unlock_conn();
    peer->output = myworld.to_json();
    co_return "";
}
```

**Available async ORM methods**:

Text path (values escaped into the statement):

| Sync method | Async method | Description |
|-------------|-------------|-------------|
| `fetch()` | `async_fetch()` | Fetch all matching records |
| `fetch_one()` | `async_fetch_one(isappend = false)` | Fetch single record |
| `fetch_append()` | `async_fetch_append()` | Fetch and append to existing record set |
| `fetch_to(vec)` | `async_fetch_to(vec)` | Fill a vector of custom `orm::Base` structs |
| `fetch_one_to(obj)` | `async_fetch_one_to(obj)` | Fill one custom `orm::Base` struct |
| `count()` | `async_count()` | Count matching records |
| `page(p, pp, ln)` | `async_page(p, pp = 10, ln = 5)` | Same `[bar_min, bar_max, current, total]` tuple |
| `save(isrealnew)` | `async_save(isrealnew = false)` | Insert new record |
| `insert()` / `insert(row)` / `insert(rows)` | `async_insert()` / `async_insert(row)` / `async_insert(rows)` | Same `[effect, id]` tuple; `row` is a `meta` struct, `rows` a `std::vector<meta>` |
| `update()` / `update(fields)` | `async_update()` / `async_update(fields)` | Update existing record |
| `update_dirty()` | `async_update_dirty()` | Update only columns written through the generated setters ([§5.6](writes.md#s5-6)) |
| `update_col(col, n, sign)` | `async_update_col(col, n, sign = '+')` | Increment or decrement |
| `replace_col(col, old, new)` | `async_replace_col(col, old, new)` | `REPLACE()` inside an UPDATE |
| `remove()` / `remove(id)` | `async_remove()` / `async_remove(id)` | Delete record |

`async_fetch_to` and `async_fetch_one_to` each have a second overload that takes a
callback, `(vec, callback)` / `(obj, callback)`. It fires once per non-`NULL` column of
every row as that row is read, with
`(row&, col_name, const unsigned char *data, std::size_t len, unsigned char field_type, unsigned char flag)`,
and the row is still appended afterwards — it is a column hook, not a streaming mode.

Prepared path (values bound as parameters, see [§5.8](prepared.md#s5-8)) — every `exec_` method gains an
`async_exec_` twin with the same signature and return type:

| Sync method | Async method |
|-------------|-------------|
| `exec_count()` | `async_exec_count()` |
| `exec_page()` | `async_exec_page()` |
| `exec_fetch()` | `async_exec_fetch()` |
| `exec_fetch_to(rows)` | `async_exec_fetch_to(rows)` |
| `exec_fetch_append()` | `async_exec_fetch_append()` |
| `exec_one()` | `async_exec_one()` |
| `exec_one_to(rec)` | `async_exec_one_to(rec)` |
| `exec_one_append(vec)` | `async_exec_one_append(vec)` |
| `exec_insert()` | `async_exec_insert()` |
| `exec_insert_batch()` | `async_exec_insert_batch()` |
| `exec_update()` | `async_exec_update()` |
| `exec_update_dirty()` | `async_exec_update_dirty()` |
| `exec_update_col()` | `async_exec_update_col()` |
| `exec_replace_col()` | `async_exec_replace_col()` |
| `exec_remove()` | `async_exec_remove()` |

`exec_update_fields()` has no async twin; use `async_exec_update("col1,col2")` instead.

**Note**: Synchronous controllers (returning `std::string`) and coroutine controllers (returning `asio::awaitable<std::string>`) can coexist in the same project. The framework automatically selects the correct execution path based on the function signature.
<!-- /source -->

<a id="s5-12"></a>

<!-- source: 1423-1446 -->
### 5.12 Asynchronous ORM Operations

```cpp
// Use asynchronous ORM inside a coroutine
asio::awaitable<void> handle_request()
{
    auto model = orm::cms::Article();

    // Asynchronous queries (text path)
    co_await model.async_fetch();
    co_await model.async_count();

    // Asynchronous operations (text path)
    co_await model.async_save();
    co_await model.async_update();
    co_await model.async_remove();

    // Asynchronous prepared path
    co_await model.async_exec_count();
    co_await model.async_exec_fetch();
    co_await model.async_exec_insert();
}
```
<!-- /source -->
