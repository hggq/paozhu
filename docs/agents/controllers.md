# Controllers
Add one file like `controller/src/example.cpp` in namespace `http`. Rebuild after changes to activate routes.
Leave CMakeLists.txt alone. `GLOB_RECURSE ... CONFIGURE_DEPENDS` picks up new files.
`paozhu_codegen` runs `bin/paozhu_pre`. Never hand-write `controller/include/example.h` or edit
`common/autocontrolmethod.hpp`. It regenerates declarations and `reg_raw` entries from annotations.
Include `"example.h"` (optional) to catch signature errors at compile time instead of link time.
Use `"httppeer.h"` for requests and responses, `"orm.h"` for ORM and `"func.h"` for utilities.
Unannotated functions get no declaration. Put shared helpers in `common/` or `libs/`.
`cache/method_notes.data` tracks annotations including mask and title, return type and header mtime.
Switching to/from `asio::awaitable<std::string>` needs only a rebuild. Manual header fixes get overwritten.
## Routes and pre-filters
Put `//@urlpath(null,hello)` above `std::string testhello(std::shared_ptr<httppeer> peer)`.
Bind `httppeer &client = peer->get_peer();`, write `client << "Hello World!";` and `return "";`.
Use `//@urlpath(admin_islogin,admin/main)` (filter name, URL path). `null` means no filter.
Annotate the filter too, e.g. `//@urlpath(null,admin/islogin)`. Return `"@ok"` to proceed.
For JSON denial when `client.session["userid"].to_int() == 0`, send code 0 and msg "please login",
then return `"@exit"` to stop. See [admin_isloginjson](../../controller/src/admin/main.cpp).
Optional [suffixes](routing.md) follow `)`. Use `:maskcode(n)` and `:ratelimit(seconds,count)`, never `:digits`.
Typos or missing/nonnumeric mask or rate arguments fail builds. Nonzero masks enable RBAC. Pre sees `client.mask_code`.
`:title(test name)` (quotes optional) sets `reg_methold_mid_t::title` to register `sysperms.name`, never request data.
## On client
- Read `get["param"]`, `cookie["name"]`, `post["field"].to_string()` or `.to_int()`, `client_ip` and `is_ssl()` (HTTPS).
- Upload `files["field"]` has `["filename"]` and `["tempfile"]` (path). Use `get_sitepath()` and `get_hosturl()`.
- Assign `session["key"]` then `save_session()`. Set `val["key"]` then `out_json()` for JSON.
- Redirect via `goto_url("/path")` or `goto_url("/path", 3, msg)` for delay. See [views and themes](views.md).
