# Module 07 — Build, Test, and Deployment

> Topic: How to compile, how to strip features, how to add tests, how to go live
> Prerequisites: `paozhu-guide-01-structure.md` (build phase section)
> Related: `paozhu-guide-00-index.md`

---

## 1. Design Intent

The engineering system serves two goals:

1. **Single executable + compile-time feature stripping**: ~20 `ENABLE_*` switches determine which capabilities are compiled in. Output lands uniformly in `bin/`;
2. **Audit-driven defect remediation**: The team uses isolated online probes to reproduce historical defects, writes audit/review documents after fix, forming a traceable closed loop.

The tradeoff: CI only does compile verification, no tests. Regression protection depends on developers running tests manually.

---

## 2. Build System

### 2.1 CMake (Primary)

Top-level options (`CMakeLists.txt:26-70, 813-814`):

- Forces Debug when build type unspecified (`:19-24`); C++20 strict mode (`:131-133`); output to `bin/`, sanitizer builds output to `bin_san/` (`:157-162`);
- **Default OFF**: `ENABLE_VCPKG`, `ENABLE_VIEWSO`/`ENABLE_MODELSO`, `ENABLE_GD`, `ENABLE_BENCHMARK`, `ENABLE_OFFICE`, `ENABLE_IMAGE`, `ENABLE_PDF`, `ENABLE_SMS`, `ENABLE_WEBPAY`, `ENABLE_CHART`, `ENABLE_ZIP`, `ENABLE_SQLITE`, `ENABLE_FASTCGI`, `ENABLE_REDIS`, `ENABLE_TESTS`, `ENABLE_TSAN/UBSAN`, `ENABLE_LTO`, `ENABLE_CONF_INSTALL`;
- **Default ON**: `ENABLE_WEBSOCKETS_CLIENT`, `ENABLE_SOCKETS_CLIENT`, `ENABLE_MQTT_CLIENT`;
- Couplings: `ENABLE_BENCHMARK` forces LTO (`:69-74`); `ENABLE_OFFICE` auto-enables `ENABLE_ZIP` (`:97-101`); Debug forces ASan + `DEBUG` (`:434-456`);
- Dependencies: vcpkg branch uses `find_package(asio/OpenSSL/ZLIB/unofficial-brotli)` (`:584-625`); system branch auto-extracts `asio.zip` if `asio/` is missing but `asio.zip` exists (`:643-651`), imports `asio` as INTERFACE lib + `ASIO_STANDALONE`;
- Install: when `ENABLE_CONF_INSTALL=ON && UNIX`, `make install` copies `conf/` to `PAOZHU_CONF_DIR` (default `/usr/local/etc/paozhu`, `:807-835`). This is deliberately placed at install phase rather than configure phase, to avoid overwriting online configs.

**Standard build commands**:
```bash
cmake . -B build -DCMAKE_BUILD_TYPE=Release [-DENABLE_XXX=ON]
cmake --build build -j
```

### 2.2 xmake (Windows First-Class Support)

`xmake.lua:1-8` specifies C++20 / debug-release; `add_requires("openssl3")`, `asio/zlib/brotli/sqlite3` (`:34-35`); build targets include `paozhu_pre`, `paozhu` (debug with ASan, entry `main_dev.cpp`), `paozhu_empty`, `paozhu_cli`.

```bash
xmake f -y && xmake
```

### 2.3 Entry Points and Products

| Build Mode | Entry |
|---|---|
| Release (non-Windows) | `startup/main_daemon.cpp` (daemon + supervisor) |
| Debug (non-Windows) | `startup/main_dev.cpp` (foreground) |
| `PAOZHU_DOCKER_MODE=ON` / Windows | `startup/main_docker.cpp` (foreground) |

Products: `bin/paozhu` (main service), `bin/paozhu_cli` (maintenance tool), `bin/paozhu_pre` (route generator).

### 2.4 Stripping: mini_project.sh

`mini_project.sh` (647 lines) strips the full demo repo into a minimal scaffold in six steps:

1. Clear function bodies in 11 `common/*.hpp` registration files;
2. Remove demo code (redis/mqtt/sockets/websockets, libs/webpay/oauth/github/rbac) — **because `.cpp` files in these dirs are unconditionally globbed into the build and depend on `orm.h`**;
3. `rm -rf models/* schema/* orm/*`, but **must keep empty `orm/orm.h`**, otherwise all `#include "orm.h"` fail;
4. Clear views (`view/`, `viewsrc/`), keep input directories;
5. Keep only `controller/src/testhello.cpp` (`/hello`) and `serverwatch.cpp` (with `/paozhu_status`, `/paozhu_routes` self-check pages; router finds `frametasks_timeloop` by name);
6. `--benchmark` mode overrides Techempower controllers/models/ORM/configs from `Benchmark/paozhu_benchmark/` (port 8888).

At end, the script renames itself to `mini_project.sh.bak` to prevent re-execution.

---

## 3. Test System

### 3.1 Custom Minimal Framework

`tests/test_framework.hpp:1-20`: C++20 `source_location` + concept + `inline` counters, macros `TEST_CASE/REQUIRE/REQUIRE_EQ` (`:95-120`). Static objects auto-register on construction (`Registry`, `:24-60`). Exit code 0 = all pass, 1 = some failed.

### 3.2 Build and Run

When `ENABLE_TESTS=ON`, `add_subdirectory(tests)` (`CMakeLists.txt:837-843`). `tests/CMakeLists.txt:1-12`: `tests/*.cpp` and `tests/orm/*.cpp` auto-generate same-named executables. CTest tags by filename (`unit/stress/mysql/pg/sqlite/jwt/http1/http2/router/post/office/zip`). Default timeout 120s, stress 600s.

```bash
cmake -S . -B build -DENABLE_TESTS=ON [-DENABLE_SQLITE=ON]
cmake --build build -j && ctest --test-dir build --output-on-failure [-L <tag>]
```

Special dependencies inject source files by filename (`tests/CMakeLists.txt:83-230`): `pool_thread` skipped (needs full framework link), `post_form` registers per v1..v12, `send_ring`/`http2_headers_split`/`http2_hpack`/`jwt`/`views` each supplement their own sources.

### 3.3 Covered Subsystems

- **HTTP/2**: `test_http2_hpack_encoder.cpp`, `test_http2_headers_split.cpp`, `test_wire_buffer_pool.cpp`, `test_send_ring_queue.cpp`;
- **HTTP/1 / Forms**: `test_post_form_probe.cpp`, `tests/http1_consume/*`, `tests/raw_post_fastpath/*`, `tests/multipart_*/*`;
- **ORM / DB**: `tests/orm/test_{mysql,pg,sqlite}_stress[_mt].cpp`, `test_conn_pool_borrow[_stress].cpp`, `test_orm_lazy_reconnect.cpp`;
- **Other**: `test_jwt_smoke.cpp`, `test_router_{hooks,views}.cpp`, `test_websocket_close.cpp`, `test_pzexcel_p2.cpp`, `test_pzzip.cpp`.

### 3.4 Specialized Online Probes

These probes don't go into CTest. Each ships with `run.sh` + Python mutation scripts, must run with Debug binary in isolated directory:

| Probe Directory | Purpose |
|---|---|
| `tests/hpack_live/` | HPACK dynamic table and streaming send online criteria (isolated workspace `temp/hpack_live_run/`) |
| `tests/http1_consume/` | HTTP/1 consumption semantics |
| `tests/multipart_boundary/`, `tests/multipart_part_headers/` | Multipart boundary and header parsing |
| `tests/raw_post_fastpath/`, `tests/postform/` | POST fast path and form parsing |
| `tests/orm/*_probe/` | ORM real/cache/prepared-statement behavior |

### 3.5 Performance Baselines

- `Benchmark/paozhu.dockerfile`: TechEmpower baseline. Release + `ENABLE_BENCHMARK` default ON, EXPOSE 8888, `CMD ["./bin/paozhu"]`;
- Result documents: `docx/mysql_stress_report.md`, `pg_stress_report.md`, `sqlite_stress_report.md` and `_mt` versions, containing Iter/Total/Avg/P50/P99/Throughput/Errors;
- Note: **pressure tests must enable `ENABLE_BENCHMARK`**, otherwise default rate limiting kicks in, distorting results.

---

## 4. Documentation Governance

Under `docx/` there are 345 process documents named by date, showing a clear timeline:

| Period | Theme | Representative Documents |
|---|---|---|
| 2026-09 | Route / Payment / OAuth / MQTT refactoring | `router_refactor_plan_2026-09-29.md`, `webpay_audit_report_2026-09-22.md` |
| 2026-10 | Intensive protocol security audits | `http2_flow_control_audit_2026-10-16.md`, `cve_fix_plan_2026-10-20.md` |
| 2026-11 | HTTP/2 send pipeline refactor, ORM connection pool, RBAC | `2026-11-25-h2-pull-based-send-refactor.md`, `2026-11-24-paozhu-orm-conn-pool-and-metadata-optimization.md`, `2026-11-05-paozhu-rbac-design.md` |
| 2026-12 | Static file three-tier cache, string_view safety, HTTPS scan | `2026-12-06-static-file-three-tier-cache-plan.md`, `2026-12-05-httpserver-security-scan.md` |

By theme: security audit / review ~92, HTTP/2 protocol and send pipeline ~68, ORM/database ~48, payment ~41, RBAC/OAuth ~13. The rest cover Redis/MQTT/WebSocket/static files/Office, etc.

**This is a closed-loop engineering culture of "audit → plan → fix → review"**, an important embodiment of this project's quality management.

---

## 5. Deployment and CI

### 5.1 Docker

- `docker/prod/Dockerfile`: ubuntu:24.04, copies stripped `Benchmark/paozhu_benchmark`, extracts asio.zip, Release build, EXPOSE 8888, foreground CMD;
- `docker/prod/docker-compose.yml`: port 8888:8888, `restart: unless-stopped`, database provided externally;
- `.dockerignore` excludes build/bin/.git/docs/temp files to speed up build.

### 5.2 GitHub Actions

All 5 workflows run `on: [push]`, **compile verification only**:

| File | Platform | Commands |
|---|---|---|
| `ubuntu.yml` | ubuntu-latest | apt install brotli/ssl/zlib → `cmake . && make` |
| `macos.yml` | macos-latest | brew install cmake/asio/zlib/brotli → `cmake . -B build && cmake --build build` |
| `windows.yml` | windows-latest | setup-xmake → `xmake f -a x64 -y && xmake` |
| `vcpkg.yml` | windows-latest | vcpkg + ninja + MSVC |
| `expanpack.yml` | windows-latest | Exploratory vcpkg package expansion |

**Gap**: no test phase, no release phase. Regression protection depends on developers running CTest and probes manually.

---

## 6. User Notes

| Scenario | Recommendation |
|---|---|
| First compile | Verify `asio/` exists (or `asio.zip`), otherwise CMake FATAL_ERROR |
| Production build | `-DCMAKE_BUILD_TYPE=Release`, produces daemon entry |
| Local dev | Default Debug with ASan, foreground entry for easy debugging |
| Adding new feature | Think first whether an `ENABLE_*` switch is needed; OFF-by-default capabilities must be explicitly enabled |
| Submitting code | CI only compiles — you must manually run `ctest` and relevant probes |
| Going live | Release uses main_daemon's supervisor/worker; Docker uses foreground entry + restart policy |
| Config deployment | When `ENABLE_CONF_INSTALL=ON`, `make install` copies configs; don't overwrite online configs at configure phase |

---

## 7. One-Sentence Summary

The engineering system's structure is **"CMake/xmake compile-time stripping → mini_project.sh one-click scaffold strip → custom test framework + CTest tagging + isolated probes → Docker/CI compile verification → docx audit closed loop"**; its design intent is **to push capability selection to build time, and precipitate defect remediation into traceable documents**. Users need to fill one gap: **proactively run tests — don't rely on CI**.
