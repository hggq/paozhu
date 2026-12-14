# Clean scaffold after cloning
Run [`./mini_project.sh`](../../mini_project.sh) for core + hello. Its numbered steps give exact files, commands and signatures.
For TechEmpower, supply `Benchmark/paozhu_benchmark/` first (absent here). `--benchmark` checks only **after** deleting controllers.
1. In all eleven Step 1 `common/` headers, empty registrations, retaining signatures and only table-type dependencies.
   Since v6, `server.cpp` calls `_initauto_all_httputils()` (regenerated on build), `_inithttpmethodregto()` and
   `_inithttpmethodregto_pre()`. Old map arguments break callers. Both REST path functions still take maps.
   Keep `http_socket.h` and `websockets_callback.h` for `HTTP_SOCKET_REG` and `WEBSOCKET_REG`.
   Inbound MQTT is unconditional in both `mqtt_reg.cpp` and `server.cpp`. Retain each outbound registry's
   `ENABLE_*_CLIENT` guards on body and server include (Redis, WebSockets, sockets, MQTT).
2. Empty but keep `redis/ mqtt/ sockets/ websockets/` (registry-only headers, intended as CMake includes).
   Unlike steps 1–2, the script keeps `arena_ws_echo.hpp` and its WebSocket `/ws` registration.
   Also empty `libs/{webpay,oauth,github,rbac}/` only. CMake and xmake glob all library C++ files,
   so these ORM consumers break without models. Keep utilities including `oauth_client` (see Step 2 for dependencies).
   Remove `paozhu-rbac:begin` through `:end` blocks installing `install_route_guard()` in `startup/main_{dev,daemon}.cpp`.
   Vendor provides only the [hook](routing.md). Without it, nonzero masks return 403 and zero masks are unaffected.
3. Empty `models/ schema/ orm/`, then restore `orm/orm.h` with just a regeneration comment (Step 3).
   Keep the directory on the include path and `#include "orm.h"` usable even without models.
   [`bin/paozhu_cli orm <tag>`](models.md) later rewrites it with one include per model across all tags.
4. Never remove all of `viewsrc/`. Delete regenerated `viewsrc/view/` and empty input `view/` but keep it
   (`paozhu_cli view` only warns if missing). Preserve both `viewsrc/include/` skeletons with includes and wrappers.
   Empty `viewsrc.h`'s `http::view` and `regviewmethod.hpp`'s `_initview_method_regto(VIEW_REG &)` body.
   Declare and register future views there respectively. Keep only `index.html` reading “Hello World! Paozhu” in `www/default/`.
5. Empty `controller/include/`. In `controller/src/` keep only `testhello.cpp` (`//@urlpath(null,hello)`) and
   `serverwatch.cpp` (`/paozhu_status`, `/paozhu_routes`). Router `call_sync_regfun` / `find_sitecontent` look up
   `frametasks_timeloop` by name. Without it interval tasks vanish with only a “frametasks_timeloop not registered” debug log.
6. Only with `--benchmark`, the script actually clears **all** controllers in Step 5 before overlaying the
   TechEmpower controller, World/Fortune models and ORM (replaces `orm.h`), JSON reflection, views and two configs.
   The overlay leaves `CMakeLists.txt`, `vendor/` and `startup/` untouched.
## Rebuild and check
For a normal scaffold on macOS, run `cd build && cmake .. && make -j$(sysctl -n hw.ncpu)`. Run `./bin/paozhu` from root.
Expect “Hello world! 🧨 Paozhu c++ web framework” at http://127.0.0.1/hello per original check.
Current `testhello.cpp` instead emits “Hello, world!” there. The expected text appears on `/hellobusy`.
For stress tests add `-DCMAKE_BUILD_TYPE=Release -DENABLE_BENCHMARK=ON` to that CMake command due to default traffic limits.
