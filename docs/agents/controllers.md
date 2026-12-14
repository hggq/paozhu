<!-- source: 212-213 -->
## IV. Controller Development Guidelines
<!-- /source -->

<a id="s4-1"></a>

<!-- source: 214-321 -->
### 4.1 Controller File Structure

```cpp
// controller/src/example.cpp
#include "example.h"           // Include the header named after this file (auto-generated, do not hand-write)
#include "orm.h"              // ORM entry
#include "httppeer.h"         // HTTP request/response handler
#include "func.h"             // Utility functions

namespace http
{
// Controller function implementation
}
```

That single `.cpp` is all a controller needs. Do not write `controller/include/example.h`, do
not edit `common/autocontrolmethod.hpp`, do not edit `CMakeLists.txt`: the build's codegen step
generates the header (one declaration per `//@urlpath`-annotated function) and the route table
from this file. Include that generated header (`#include "example.h"`) — the example above does
it. It compiles fine without, but including it is the only way a signature typo in the `.cpp`
gets caught at compile time instead of link time. Functions **without** an annotation are not
emitted into the generated header, so a helper shared by several controllers belongs in `common/`
or `libs/`, not in a controller.

### 4.2 URL Route Registration

Use `//@urlpath` comments to register URL routes:

```cpp
//@urlpath(null,hello)
std::string testhello(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client << "Hello World!";
    return "";
}
```

**Route format**: `//@urlpath(Pre-filter, URL-path)`

- First argument: pre‑filter function name (`null` means no filter)
- Second argument: URL path
- Optional `:maskcode(n)` / `:ratelimit(seconds,count)` suffixes after the closing parenthesis; use that spelling, not the bare `:digits` form. A non-zero `maskcode` is what puts this route under RBAC; the router also copies it to `client.mask_code` before the pre filter runs (see [§4.8](routing.md#s4-8)). A misspelled suffix or a missing/non-numeric argument fails the build
- Optional `:title(name)` suffix: a display name for the route, accepted both quoted (`:title("test name")`) and bare (`:title(test name)`). It never reaches the request — it lands in `reg_methold_mid_t::title` and is what the register page writes into `sysperms.name` (see [§4.8](routing.md#s4-8))

### 4.3 Pre‑filters

```cpp
//@urlpath(null,admin/islogin)
std::string admin_islogin(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    if (client.session["userid"].to_int() == 0)
    {
        client.val["code"] = 0;
        client.val["msg"] = "please login";
        client.out_json();
        return "@exit";         // Returning "@exit" stops further execution
    }
    return "@ok";
}

//@urlpath(admin_islogin,admin/main)  // Use the filter
std::string admin_main(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    client.view("admin/main");
    return "";
}
```

### 4.4 Common httppeer APIs

```cpp
httppeer &client = peer->get_peer();

// Request data
client.post["field"].to_string();   // POST data
client.post["field"].to_int();      // POST data as int
client.get["param"];                // GET parameter
client.client_ip;                   // Client IP
client.is_ssl();                    // Whether HTTPS is used

// Response output
client << "content";                // Direct output
client.view("path");                // Render view (without theme prefix)
peer->theme_view("path");           // Render themed view (automatically adds theme prefix)
client.goto_url("/path");           // Redirect
client.goto_url("/path", 3, msg);   // Redirect with delay and message

// JSON response
client.val["key"] = value;          // Set JSON field
client.out_json();                  // Output JSON

// Session management
client.session["key"] = value;      // Set session
client.session["key"].to_int();     // Read session
client.save_session();              // Save session

// File upload
client.files["field"]["filename"];  // Uploaded filename
client.files["field"]["tempfile"];  // Temporary file path

// Paths
client.get_sitepath();              // Get site path
client.get_hosturl();               // Get host URL
```
<!-- /source -->

<!-- source: 1715-1735 -->
## VIII. Core API Reference

### 8.1 Request Object (httppeer)

| Feature | Method | Description |
|---------|--------|-------------|
| GET parameters | `client.get["key"]` | Get URL query parameters |
| POST data | `client.post["key"]` | Get POST data |
| File uploads | `client.files["field"]` | Get uploaded file info |
| Cookies | `client.cookie["name"]` | Get cookie |
| Session | `client.session["key"]` | Read/write session |
| Output text | `client << "text"` | Output string directly |
| Render view | `client.view("path")` | Render a view template |
| Themed view | `client.theme_view("path")` | Render view with theme prefix |
| Get theme | `client.get_theme()` | Get current domain’s theme name |
| Get theme URL | `client.get_themeurl()` | Get static resource URL prefix for theme |
| Redirect | `client.goto_url("/path")` | Redirect page |
| JSON output | `client.out_json()` | Output JSON response |
| Client IP | `client.client_ip` | Get client IP |
| SSL detection | `client.is_ssl()` | Whether HTTPS is used |
<!-- /source -->

<!-- source: 1984-1997 -->
### 10.1 Adding a New Controller

1. Create one implementation file in `controller/src/` (e.g., `newfeature.cpp`) and
   register its routes with `//@urlpath` comments — that is the whole task.
2. Do **not** write `controller/include/newfeature.h`: the build's codegen step
   (`paozhu_codegen`, running `bin/paozhu_pre`) generates it from the annotations in this file,
   and it will be overwritten on the next build. Whether the `.cpp` includes it is optional
   (see [§4.1](#s4-1)).
3. Do **not** edit `common/autocontrolmethod.hpp` (same codegen step writes the `reg_raw()`
   registrations) and do **not** edit CMakeLists.txt — `controller/src/*.cpp` is collected with
   `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)`, so a plain rebuild picks up the new file, refreshes
   the generated header and re-registers the routes.
4. After changing a controller, rebuild; then the routes are live (e.g. `http://127.0.0.1/newfeature`).
<!-- /source -->

### Controller FAQ

<!-- source: 2068-2082 -->
**Q: Do I have to write a header file for a new controller?**  
No. A controller is one file: `controller/src/<name>.cpp` with `//@urlpath` comments. The build's
codegen step (`paozhu_codegen`, running `bin/paozhu_pre`) writes the matching
`controller/include/<name>.h` and the `reg_raw()` registrations in
`common/autocontrolmethod.hpp` from those annotations, so hand-writing either one is pointless —
they are overwritten on the next build. Including the generated header in your `.cpp` is optional.
Two things to remember: a function with no `//@urlpath` never reaches the generated header, so
shared helpers go to `common/` or `libs/` (see [§4.1](#s4-1)); and the codegen cache keys on the annotation
text, the function's return type, the route mask and title (see [§4.8](routing.md#s4-8)) and the generated header's own mtime
(`cache/method_notes.data`), so switching a controller between `std::string` and
`asio::awaitable<std::string>` needs nothing but a rebuild — never edit the generated header by
hand to "fix" a signature, its mtime only makes the next build overwrite it.

---
<!-- /source -->
