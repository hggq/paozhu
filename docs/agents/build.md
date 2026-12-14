<!-- source: 1982-1983 -->
## X. Development Workflow
<!-- /source -->

<!-- source: 2013-2029 -->
### 10.4 Building the Project

```bash
# CMake configuration
mkdir build && cd build
cmake ..                 # add -DENABLE_SQLITE=ON to build the [lite] tag (§XII)

# Compile
make -j$(nproc)

# Run
./bin/paozhu_cli         # CLI tool
./bin/paozhu             # Web server
```

---
<!-- /source -->

<a id="sxii"></a>

<!-- source: 2083-2123 -->
## XII. Technology Stack Dependencies

### Core Dependencies
- **C++20** – Programming language standard
- **Asio** – Asynchronous networking library
- **OpenSSL 3.0+** – SSL/TLS encryption

### Built‑in Database Clients
- The framework integrates the MySQL, PostgreSQL and SQLite clients directly – no need to
  install MySQL Connector/C++, libpq or link SQLite by hand.
- Supports **MySQL 8.0.4 and above** (including `caching_sha2_password` authentication plugin).
- Supports **MariaDB 12.1+** (starting from 12.1, it supports the `caching_sha2_password` authentication plugin, compatible with MySQL 8.0’s default authentication).
- **SQLite** is behind the `ENABLE_SQLITE` CMake option (default `OFF`). Turn it on to
  build the `[lite]` tag: CMake then adds `sqlite_conn.cpp` and locates the library —
  `find_package(SQLite3 REQUIRED)` in the vcpkg branch, `find_path`/`find_library` in the
  system branch. `vcpkg.json` / `xmake.lua` already list `sqlite3` as a dependency.
- With `ENABLE_SQLITE=OFF`, `vendor/httpserver/src/sqlite_conn_stub.cpp` still compiles
  (it is always in the source list) but its `#ifndef ENABLE_SQLITE` stubs win, so a
  `dbtype = sqlite` section fails at connect time with
  `SQLite support not compiled. Rebuild with -DENABLE_SQLITE=ON` instead of crashing.
- Supports both **C++20 coroutines** (asynchronous) and **synchronous** operation.

### Optional Dependencies
- **Redis** – Session storage
- **FastCGI** – PHP support
- **zlib** – Compression support

### Internal Modules
- `vendor/httpserver/` – HTTP server core
- `vendor/httpcli/` – CLI code generator
- `vendor/pzexcel/` – Excel processing
- `vendor/pzword/` – Word processing
- `vendor/pzzip/` – ZIP compression
- `vendor/pzimage/` – Image processing
- `vendor/pzcharts/` – SVG charts
- `vendor/webpdf/` – PDF generation
- `vendor/sms/` – SMS service
- `vendor/webpay/` – Payment integration

---
<!-- /source -->
