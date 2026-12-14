# Paozhu Project Architecture and System Analysis

> Analysis date: 2026-12-08
> Analysis method: entirely read-only (Grep / segmented Read / ls), no source files modified.
> All references use workspace-relative path + line number. Line numbers are taken from the working tree at analysis time.
> Conclusions have been cross-validated against existing project knowledge.

---

## I. Project Positioning: One Sentence

Paozhu is a **C++20 monolithic full-stack web framework**. Its core proposition is "achieve script-language-like development efficiency in C++". It packages HTTP/1.1 + custom-built HTTP/2 + WebSocket/MQTT/RPC + ORM + compiled template engine + JSON reflection + payment/OAuth/RBAC into a **single executable**, with features stripped via `ENABLE_*` compile switches. The project started in 2022 and powers 20+ production systems (`README_CN.md:7-11`).

Technical foundation: standalone Asio 1.39.0 (`asio/asio/version.hpp`) + OpenSSL 3.0+, no Boost dependency, cross-platform.

Feature panorama (31 items) at `README_CN.md:15-48`, grouped by capability domain:

| Capability Domain | Key Features (Line) |
|---|---|
| Protocol | HTTP/1.1, HTTP/2/h2c (`:20`), WebSocket server/client + push (`:21-22`), RPC (`:40`), PHP-FPM FastCGI (`:37`) |
| Concurrency Model | Thread pool + user-code thread pool (`:25`), Asio coroutines (`:26`), I/O coroutine pool / user thread pool dual pool (`:27`) |
| Data Layer | Custom ORM + connection pool, MySQL/PostgreSQL/SQLite/MariaDB, coroutine/sync dual mode (`:24`); ORM result cache (`:17`) |
| Routing / Dev | Controller annotation routing (`:18`, `34`), struct/class JSON reflection (`:19`, `35`), plugin `.so` hot reload (`:16`) |
| Site / Ops | Multi-domain + SaaS tenant + themes (`:2-3`), ACME auto-renew + OCSP stapling (`:42`), 60s sliding-average two-level rate limiting (`:41`) |
| Tool Libraries | Custom JSON (`:1`), QR/captcha/SVG charts (`:31`), gzip/br compression cache (`:12`), SendMail (`:30`), zip (`:43`), xlsx/docx (`:44`), image processing (`:45`), HTML→PDF `webpdf` (`:46`), OAuth2.1/JWT (`:47`), WeChat mini-program payment (`:38`), Socket/MQTT (`:39`) |
| Demo | Full Admin backend (SaaS RBAC, `/admin/main`) (`:36`) |

Runtime: C++20, asio/openssl/zlib/brotli, cross-platform Linux/macOS/Windows (`README_CN.md:49-53`).

---

## II. Architecture Overview: Layered "Three-Phase" Model

The most effective way to understand this project is to split it into three phases — **build → startup → runtime** — each with clear boundaries and generated artifacts.

```
Build Phase (CMake/xmake)
  paozhu_pre(autopickmethod.cpp) ──scans //@urlpath in controller/src──>
     ├─ controller/include/*.h (function declarations, auto-generated)
     └─ common/autocontrolmethod.hpp (reg_raw route table)
  paozhu_cli orm <tag> / view / json ──DB & templates──> orm/ models/ viewsrc/
        │
Startup Phase (main_dev | main_daemon | main_docker)
  get_server_app() → serverconfig::init_path(server.conf) → loadserverglobalconfig()
  → router_init_sites() (domain→slot, slot0 global fallback)
  → three registries (auto + hand-written + view/WS/Socket)
  → compute ioc count → startup_orm_init() (pool first)
  → start I/O coroutine thread pool + httpwatch/ratelimiter + resident outbound clients
  → start_accept_pool(): SO_REUSEPORT 80/443 acceptors
        │
Runtime Phase (per request)
  accept → protocol detection (ALPN / first-packet sniff) → HTTP/1.1 or h2 parsing
  → router::co_resolve (pre → handler, sync to business pool / coro await in place)
  → ORM (sync or co_await) → client.val / view / output
  → single-writer send ring writes back
```

Three most critical design decisions in this model:

1. **Annotation-as-route**: `//@urlpath` is the single source of truth. Headers and registries are all generated — do not edit by hand (`AGENTS_CN.md:213-233`, `vendor/httpcli/autopickmethod.cpp:113`).
2. **Order-sensitive deterministic startup**: `client_context` singleton, ORM connection pool, and registries must be ready before acceptors open. Uses an "arrival-count fence" instead of a fixed sleep (`server.cpp:11470-11474, 11603-11619, 11796-11806`).
3. **Cleanup-as-safety**: `mini_project.sh` explains per-directory "why this must be deleted / must be kept", completely separating framework from demo business code (`mini_project.sh:328-434`).

---

## III. Build Phase: Code-Generation-Driven Development

This is paozhu's most distinctive and most error-prone area — **many "source files" are actually generated artifacts**.

| Generator | Input | Output | Key Location |
|---|---|---|---|
| `paozhu_pre` (autopickmethod.cpp) | `//@urlpath(pre_filter, path):mask_code(n):ratelimit(seconds, count)` in `controller/src/*.cpp` | `controller/include/*.h` + `common/autocontrolmethod.hpp` | `vendor/httpcli/autopickmethod.cpp:113,399,599` |
| `paozhu_cli orm <tag>` | Real DB metadata (falls back to `schema/{tag}/tables/*.sql` on failure) | `orm/{tag}/include/*_base.h`/`*_opsql.h` + `models/{tag}/*.h/.cpp` | `vendor/httpcli/modelfun.hpp:9657-11001` |
| `paozhu_cli view [force]` | `<%c ... %>` tags in `view/**/*.html` | `viewsrc/view/**/*.cpp` + `viewsrc.h` + `regviewmethod.hpp` | `vendor/httpcli/templateparsefile.hpp:647` |

**Iron rule**: `models/`, `orm/`, `controller/include/`, `viewsrc/` are all generated artifacts. Don't edit by hand. To modify ORM behavior, first change the templates in `vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp`, then regenerate for all tags — otherwise old behavior is silently used (`AGENTS_CN.md:112,796-800`).

### 3.1 Build System and Targets

CMake top-level options (`CMakeLists.txt:26-70, 813-814`):
- Build default: forces Debug when unspecified (`:19-24`); C++20 strict mode (`:131-133`); output to `bin/` (sanitizer builds to `bin_san/`, `:157-162`).
- **Feature switches (default OFF)**: `ENABLE_VCPKG` (`:27`), `ENABLE_VIEWSO`/`ENABLE_MODELSO` (`:28-29`), `ENABLE_GD`, `ENABLE_BENCHMARK`, `ENABLE_OFFICE`, `ENABLE_IMAGE`, `ENABLE_PDF`, `ENABLE_SMS`, `ENABLE_WEBPAY`, `ENABLE_CHART`, `ENABLE_ZIP`, `ENABLE_SQLITE`, `ENABLE_FASTCGI`, `ENABLE_REDIS`, `ENABLE_REDIS_CLIENT` (`:30-42`), `ENABLE_TESTS` (`:49`), `ENABLE_TSAN/UBSAN` (`:56-57`), `ENABLE_LTO` (`:70`), `ENABLE_CONF_INSTALL` (`:813`).
- **Default ON**: `ENABLE_WEBSOCKETS_CLIENT`, `ENABLE_SOCKETS_CLIENT`, `ENABLE_MQTT_CLIENT` (`:46-48`).
- `ENABLE_BENCHMARK` forces LTO (`:69-74`); `ENABLE_OFFICE` auto-enables `ENABLE_ZIP` (`:97-101`).

| Target | Definition | Description |
|---|---|---|
| `paozhu_pre` | `CMakeLists.txt:501-505` | Code generator; sources: `vendor/httpcli/autopickmethod.cpp` + `md5.cpp` |
| `paozhu_codegen` | `CMakeLists.txt:523-528` | `add_custom_target(... ALL)`, runs `paozhu_pre <project_root>`; `add_dependencies(paozhu paozhu_codegen)` (`:531`) |
| `paozhu_cli` | `CMakeLists.txt:291-306` | Maintenance tool: view compilation, ORM generation, JSON reflection, DB migration/export (`vendor/httpcli/http_cli.cpp:45-70`) |
| `paozhu` | `CMakeLists.txt:364-367` | Main server; sources = common + viewsrc + framework + orm + reflect + models + controller + startup main |
| `paozhu_empty` (xmake only) | `xmake.lua:157-160` | Empty registration scaffold tool |

Conditional selection of entry file (`CMakeLists.txt:353-362`):
- `WIN32` or `PAOZHU_DOCKER_MODE=ON` → `startup/main_docker.cpp` (foreground)
- Non-Windows Release → `startup/main_daemon.cpp` (daemon/supervisor)
- Non-Windows Debug → `startup/main_dev.cpp` (foreground dev)

xmake.lua provides first-class Windows support (`xmake.lua:1-8,34-35,101-155`), depends on `openssl3/asio/zlib/brotli/sqlite3`, debug with ASan.

### 3.2 Startup Phase: Deterministic Initialization

**Process Model**:
- Dev version (`main_dev.cpp:14-64`): `get_server_app()` obtains global singleton, installs RBAC route hook, `httpmy.run()`.
- Daemon version (`main_daemon.cpp:25-346`): `init_daemon()` double fork + setsid; supervisor does `socketpair()` + `fork()` each round to spawn workers; crash <10s counts as one failure, exponential backoff 1s → … → 30s (`main_daemon.cpp:117-139,329-341`).
- Docker version (`main_docker.cpp:13-16,92-133`): no fork, thread polls signals, calls `stop()` on set; restart delegated to compose.

**`httpserver::run()` initialization order** (`vendor/httpserver/src/server.cpp:11463-11866`):
1. First finalize `client_context` singleton (`:11470-11474`, otherwise outbound clients permanently bind empty ioc)
2. Config `init_path()` (`:11480`)
3. Site/routing: `router_init_sites()` → `_initauto_all_httputils()` → hand-written registries → validation (`:11495-11505`)
4. Resident client configs (redis/ws/sock/mqtt, `:11507-11527`)
5. Log/rate-limit/send-queue initialization (`:11532-11546`)
6. Register view/WS/Socket tables (`:11548-11576`)
7. Determine ioc count (`:11578-11601`)
8. ORM first: `startup_orm_init()` (`:11603-11619`)
9. Peer pool slot per ioc + work guard (`:11621-11638`)
10. Start I/O coroutine thread pool (arrival-count fence, `:11645-11685`)
11. Auxiliary threads: httpwatch / ratelimiter / client_context / websocket (`:11694-11714`)
12. Spawn resident outbound client reconnection coroutines (`:11716-11794`)
13. `runtime_ready=true` → `start_accept_pool(socket_accept_num)` (`:11808-11809`)
14. Block waiting for stop → `stop()` → join (`:11811-11840`)

Graceful shutdown `stop()` (`server.cpp:11871-11910`): first drain ORM connection pool → `request_stop()` → stop accept → stop client/ws/business pool → each `io_context->stop()`.

---

## IV. Network Core: Multi-`io_context` + Strand Single Writer + C++20 Coroutines

### 4.1 Four-Layer Concurrency Skeleton

| Layer | Implementation | Location |
|---|---|---|
| Accept Layer | Each thread runs independent `io_context(1)` + `SO_REUSEPORT` multi-acceptor contention for same port | `server.cpp:9065-9211, 8712-8717` |
| I/O Coroutine Layer | `io_contexts` pool, count bounded by `available_cpu_count()` and `cothreadnum/ioc_thread_num`; each ioc has `per_ioc_thread_num` run threads | `server.cpp:11578-11683` |
| Sync Business Layer | `ThreadPool clientrunpool{available_cpu_count()+2}`, dynamic expansion based on backlog | `server.h:523`, `server.cpp:9663` |
| Auxiliary Threads | httpwatch / ratelimiter / websocket_loop | `server.cpp:11694-11714` |

**Connection-thread strong binding**: each TCP connection has one `client_session`, creates `strand_(asio::make_strand(io_context))` at construction (`client_session.cpp:61`), belongs to exactly one ioc from creation to destruction. All its coroutines (including all h2 streams) are spawned on that strand. This is the foundation of the entire concurrency design — HPACK tables and window accounting are only written on the connection strand, eliminating lock contention.

**"sync/coro dual dispatch"**: `router::co_resolve()` dispatches sync handlers returning `std::string` to the business thread pool (on completion, jumps back to original ioc via `asio::dispatch(handler_ptr->get_executor())`), and `co_await`s coroutine handlers returning `asio::awaitable<std::string>` in place (`router.h:70-80`, `src/pool_step.cpp`). This is where the README's "Go-style scheduling" lands.

### 4.2 Single Writer + Send Ring: Unified Write Hub

Each connection has **exactly one socket writer coroutine** — key to avoiding write races:

- HTTP/1: `async_send_writer` inside request coroutine (gathers two buffers into one write);
- HTTP/2: dedicated `ring_client_http2_send_loop` (`server.cpp:3447`);
- WebSocket / MQTT / raw Socket: share `ring_client_send_loop` (`server.cpp:3273`), dispatched across threads via unified entry `post_write()` (`client_session.cpp:2103-2159`).

The `send_ring_cache` send ring has 32 slots, each performing `std::string` deep copy — source buffer can be released once enqueued. `bytes` is decremented **on ring dequeue**, not after write completes, avoiding slow-client permanent quota occupancy; 1 MB byte gate for backpressure (`client_session.h:82`). Continuation slot with same-lock event-source recheck eliminates the lost-wakeup window, and **the original 2ms timer fallback tick has been removed** (`client_session.cpp:928-952`) — idle connections have zero timer overhead.

Buffer details: `_cache_data` is fixed 8 KB (`include/clientdatacache.h:13`). h1 loop reads from offset 0 each round and overwrites. Unconsumed tail must be `memmove`d to head (`server.cpp:4176-4180`), otherwise the next pipelined request in the same packet is permanently lost.

### 4.3 Protocol Detection Chain

```
TLS:   sslhandshake → SSL_get0_alpn_selected("h2") → httpv=2 (skip sniffing)
Plaintext:  read_at_least(6) → checkhttp2(): "PRI * "→h2c | "rpc "→7 | "tcp "→8 | 0x10→MQTT | other→HTTP/1.1
```

All three h2 entry paths (plaintext direct / ALPN h2 / h2c upgrade) eventually converge into `client_h2_enter` (`server.cpp:4641-4696`). After verifying the 24-byte connection preface, all three share the same state machine.

### 4.4 Directory Responsibilities

| Directory | Responsibility | Integration Point with HTTP Core |
|---|---|---|
| `asio/` | Bundled standalone Asio 1.39.0 source (header-only) | Full framework infrastructure |
| `sockets/` | Raw TCP outbound long-connection verification client (sync/coroutine dual) | Inbound type 8 → `client_tcp_loop` (`server.cpp:5691`) |
| `websockets/` | WS business objects + outbound clients | Inbound upgrade at `server.cpp:4088-4115` → `client_websocket_loop` (`:4850`) |
| `mqtt/` | MQTT outbound broker client example | Inbound type 0x10 → `client_mqtt_loop` (`server.cpp:6141`) |

---

## V. HTTP/2: Complete Main Path and Deliberate Boundaries of Custom-Built Stack

This is paozhu's most technically substantial and "hardcore" component (fully custom-built, no nghttp2).

**Fully implemented**:
- All six SETTINGS parameter parsing. Peer's `HEADER_TABLE_SIZE` over 4096 is only recorded but not adopted — prevents 4 GB advertisement from blowing up memory (`http2_parse.cpp:3224`);
- HPACK decoding five representations + dynamic table 4096-byte eviction. HEADERS/CONTINUATION merge strips padding on the **first frame** (historical D1 defect fixed, `http2_parse.cpp:291-307`);
- Stream state machine five tables + strictly monotonic stream id validation + Rapid Reset counting + 2048 concurrency limit;
- Two-level flow control: connection/stream × send/recv window. Core innovation is **"credit decoupled from wire"** — `h2_reserve_credit` uses two-level CAS reservation (`client_session.cpp:989-1031`); recv window uses **half-watermark threshold batch replenishment** (only replenishes once below `0xFFFFFF/2`, not one WU per frame, `http2_parse.cpp:3539-3563`); generated WINDOW_UPDATE coalesces with SETTINGS/PING/RST into the same `async_write`. If push fails, only accumulates pending, no frame loss; per-connection re-dispatch trigger at `server.cpp:2567`.
- Zero-copy: `body_ref` pins static-cache body with `shared_ptr<const std::string>`, DATA frames built from `string_view` — cache replacement doesn't affect in-flight responses (`httppeer.h:390-394`).

**Deliberate boundaries (must know)**:

| Boundary | Fact | Impact |
|---|---|---|
| No server push | PUSH_PROMISE directly reports 40016 (`http2_parse.cpp:5960`) | Protocol compliant but feature missing; mainstream has deprecated push |
| No PRIORITY dependency tree | Only parsed and recorded, not scheduled (`http2_parse.cpp:3295`) | Multi-stream priority degraded, measured impact is small |
| Negative window semantics simplified | When SETTINGS lowers initial window, unsigned clamped to 0, negative values not tracked | h2spec 6.9.2 #2 one FAIL (expected DATA len:1 got 2), extremely narrow trigger surface; decision made Oct 2026 to keep as-is |
| `header_block_pending` single flag | Possible premature disconnect when multiple streams interleave pending | Tradeoff for zero overhead on normal path |

TLS-side ALPN registered at `server.cpp:8760-8766`, decides "h2" vs "http/1.1" per **domain's `http2_enable`** (`http_domain.cpp:76-137`); ACME auto-issue/renew (`acme_client.cpp`), OCSP Stapling with ETag cache (`http_domain.cpp:308-530`) all landed.

---

## VI. ORM and Data Layer: Three-Tier Generation + Custom Protocols + In-Process Cache

### 6.1 Three-Tier Division

| Directory | Role | Editable? |
|---|---|---|
| `schema/{tag}/tables/*.sql` | DDL declaration source + foreign key single source of truth + fallback when DB unreachable | ✅ Manually maintained |
| `orm/{tag}/include/*_base.h`/`*_opsql.h` | Mechanically generated: compile-time metadata (cols/meta/dirty_bits) + full dialect template copy | ❌ Auto-generated |
| `models/{tag}/*.h/.cpp` | CRTP thin binding layer `Fortune : fortune_opsql<Fortune,fortune_base>` | ✅ Not overwritten after generation, business-extensible |

Wire-protocol drivers for all three dialects (`MYSQL/POSTGRESQL/SQLITE`) are **fully custom-built** (e.g. `vendor/httpserver/src/mysql_conn.cpp`), no third-party client libraries. Every CRUD/query API has a sync and an `asio::awaitable` twin version — can directly `co_await` in handlers.

Generated ORM integration examples: `controller/src/test_orm.cpp:9-27` (coroutine DSL + `co_await`), `controller/src/techempower.cpp:37-75` (`lock_conn()` connection reuse), `controller/src/testormcache.cpp:9-38` (`use_cache(60)` + `is_hit_cache`), `controller/src/test_sql_commit.cpp:11-75` (`db_conn` transaction), `controller/src/test_ormfk.cpp:13-107` (foreign key and JOIN).

### 6.2 Critical Constraints on Transactions and Connection Pool

- **Transaction connections must not be accidentally returned to pool**: `lock_conn(txn_conn)` binds the model to the transaction connection held by `db_conn`; `unlock_conn()` only detaches, doesn't return to pool (`orm/include/fortune_opsql.h:9581-9623`); if `iscommit` is still true when `db_conn` destructs, it does `rollback()` first (`orm_query.h:42-89`);
- **Reconnection forbidden during transactions**: drivers track via `in_transaction_`. When a transaction is in flight, `try_reconnect()` refuses and `hard_close()`, preventing the new session from re-committing changes the caller thought were already rolled back (`mysql_conn.cpp:8365-8410`);
- **Connection pool split by ioc slot + read/write role separation**: each slot has independent lock, LIFO idle queue, FIFO quota handoff (`orm_conn_pool.h:75-151`); SQLite exception — one DB file has only one resident connection, only uses slot 0, transactions must be kept very short.

### 6.3 Cache: Read-Through, Write-Invalidation Absent (Important Limitation)

`model_meta_cache<T>` in `orm_cache.hpp` is a pure in-process TTL cache: five `std::map<size_t,data_cache_t>` split by value type, background `detach` thread scans expired items every 30s, TTL clamped to `[1,3600]`, default 120 seconds (`orm_cache.hpp:26-33,55-68,136-147`).

Two key generation paths: text path uses `std::hash<std::string>{}(sqlstring)`; prepared-statement path uses frame-based hashing via `orm::exec_cache_key(dbtag, sql, params)` (`orm_common.h:1280-1307`). The `dbtag` is included because `switchDB()` only swaps pools, not model classes.

Known limitations:
1. **Write operations never invalidate cache** — rows modified via `db_conn` or other processes keep returning stale values until TTL expires;
2. `save()` only extends `exptime` for existing keys, doesn't replace data, and `cover_data` has no wrapper function to pass;
3. `get_record_cache()` now uses `try_get()` and doesn't throw, but empty results are also cached;
4. `isuse_cache()` is not a hit flag — use `is_hit_cache` to detect hits;
5. No config switch, no Redis/file backend, `cache_time` is the only knob.

Foreign key accessors (`oneFkParent/manyFkChild`) are **explicit template specializations** implemented in generated `orm/{tag}/*.cpp` (must participate in linking), and depend on data fetched first via `fetch_one()/fetch()`. Batch query then group in memory to avoid N+1 (`orm/fk_child_opsql.cpp:1-45`).

Two easily-confused directories clarified: `redis/` is just an outbound pub/sub **example header** (the real client is in `vendor/pzredis/`). `cache/` is just the controller code-generation incremental validation cache — **neither is related to ORM query path**.

---

## VII. Templates, Config, and Long Connections

### 7.1 Compiled Template Engine

The template engine is **compiled, not interpreted**: `view/**/*.html` embeds C++ via `<%c ... %>`, outputs via `echo<<obj["key"].to_string()`. `paozhu_cli view` translates it into C++ functions compiled into the main program; with `ENABLE_VIEWSO`, compiled into `.so`, runtime `loadviewso()` performs `dlopen` based on file existence — naturally supports hot reload (`vendor/httpcli/templateparse.hpp:243-323`, `loadviewso.cpp:34-105`). Generated functions have unified signature `std::string f(const struct view_param &vinfo, http::obj_val &obj)`, `view_param` encapsulates `get/post/cookie/session/viewsopath` (`viewso_param.h:12-22`).

Static assets: `www/default/` sent directly by server, brotli/gzip dual-variant cache (`server.cpp:631-740`), `usehtmlcache=1` + `usehtmlcachetime=3600`, URLs with dots first check disk file (`conf/server.conf:51-53`).

### 7.2 Configuration System

INI style (`[section]` + `key=value`), loaded by `load_server_config_files()` in `serverconfig.cpp`. `server.conf` provides `[default]`. The optional `vhost.conf` in the same directory provides domain sections. The server reads both files **once at startup**. So-called "hot reload" is actually `httpwatch` thread refreshing **in-memory state** (thread pool, log flush, static cache cleanup, ACME/OCSP), plus `.so`/HTML cache reload.

Key items: `httpport=80`/`httpsport=443`, `socket_accept_num=8`, `cothreadnum=12`, `per_ioc_thread_num=1`, `ioc_thread_num=8`, `mainhost=www.hggq.com` (`conf/server.conf:4-21`). `conf/orm.conf` has five sections `[default] [docs] [cms] [pg] [lite]`, section names are database tags — both CLI parameters and strings used by `orm::db_conn("cms")`.

### 7.3 Long-Connection Protocol Family

WebSocket/MQTT/raw TCP inbound is dispatched by first-packet sniffing (`client_tcp_loop`/`client_mqtt_loop`/`client_websocket_loop`). Outbound clients (Redis/WS/Socket/MQTT) are unified by `client_context` driving reconnection coroutines. Writes all go through `post_write()`. Worth noting: **MQTT server only accepts MQTT 5.0** (CONNECT not `("MQTT",5)` returns 0x84), consistent with prior knowledge.

### 7.4 common/ and Payment System

`common/` is not a traditional utility library. It's the **registration glue layer and constants layer between framework and business**: HTTP route registration (`reghttpmethod.hpp`, `autocontrolmethod.hpp`), long-connection client/server registration, **global limit constants** (`cost_define.h`, body caps for HTTP/MQTT/RPC/WS/Socket), JSON reflection aggregate header, hook implementations.

Payment is provided in three layers (`ENABLE_WEBPAY` default OFF): bottom-layer SDK `vendor/webpay/` (`wxpay.h` V3 / `weixinpay.h` V2 / `alipay.h`), business wrapper `libs/webpay/` (order state machine, V3 certificate gate, idempotency key), config `conf/webpay.conf` with four merchant config sections. Business defaults to V2, V3 retained as backup.

---

## VIII. Engineering and Quality System

- **Testing**: custom minimal framework (`tests/test_framework.hpp`: `TEST_CASE/REQUIRE` + `source_location` + static registration). `ENABLE_TESTS=ON` integrates with CTest and tags by `unit/stress/http2/mysql/...` (`tests/CMakeLists.txt:1-12,66-70`). Six additional classes of isolated online probes with `run.sh` (HPACK dynamic table, HTTP/1 consume, multipart boundary, etc.), using Debug binary + Python mutation scripts to reproduce historical defects.
- **Documentation governance**: 345 process documents under `docx/` named by date form a clear timeline — September route/payment/OAuth refactoring → October intensive protocol security audit → November HTTP/2 send pipeline refactor and RBAC → December static file three-tier cache and HTTPS scan. This shows a closed-loop culture of "audit → plan → fix → review".
- **Deployment / CI**: Docker targets stripped TechEmpower baseline project (Release + foreground entry, `docker/prod/Dockerfile`); all 5 GitHub Actions workflows do **compile verification only** (Linux/macOS/Windows/vcpkg), no test or release phase — a clear gap in the quality system.
- **Performance data**: `docx/*_stress_report.md` series records P50/P99/throughput for MySQL/PG/SQLite. `Benchmark/` provides Techempower scaffold via `mini_project.sh --benchmark`.

---

## IX. Overall Assessment: Strengths, Tradeoffs, and Risks

### Core Strengths

1. Single executable + compile-time feature stripping, extremely simple deployment, no runtime dependency explosion;
2. Annotation routing + three-tier ORM generation + compiled templates — boilerplate minimized to the extreme, development efficiency approaching script languages;
3. Custom-built HTTP/2 stack is production-usable, with two-level flow control and zero-copy design having real engineering depth;
4. Connection-strand binding + single-writer send ring — clean concurrency correctness design;
5. Documentation and audit closed loop is unusually complete, historical defects traceable.

### Key Tradeoffs and Risks

| Item | Assessment |
|---|---|
| Large generated artifacts + many `ENABLE_*` switches | High barrier for new users; modifying templates and forgetting to regenerate causes silent errors — the single biggest "pitfall" |
| ORM cache write-invalidation absent | Data staleness risk under multi-instance/multi-process deployment; must rely on TTL tolerance or manual `remove_cache` |
| HTTP/2 deliberate simplification (no push/PRIORITY, negative-window floor 0) | Compliance and edge-case gaps, but all have documented decisions and limited production impact |
| CI only compiles, no test execution | Regression protection depends on developers manually running CTest and probes |
| Document HTML cache TTL 1 hour + compiled templates | Dynamic content and cache invalidation boundaries must be handled by developers themselves |

---

## X. One-Sentence Conclusion

Paozhu is a C++20 full-stack framework that **trades code generation for developer productivity, connection-level serialization for concurrency correctness, and a custom-built protocol stack for zero-dependency deployment**. Its architectural maturity has been validated in production projects. The key to understanding it is the main thread of "build-time generation → startup deterministic readiness → runtime strand single writer". For operations, the three areas most to watch are **generated-artifact consistency, ORM cache invalidation, and known HTTP/2 simplification boundaries**.

Possible next deep dives (as needed): walk the HTTP/2 send pipeline frame by frame, analyze ORM cache integration points line by line, or trace the complete RBAC/payment module call path.
