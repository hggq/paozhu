# Build with C++20, async Asio and OpenSSL 3.0+ for TLS
- From the repository root run `mkdir build && cd build && cmake .. && make -j$(nproc)`.
- Back at root run `./bin/paozhu_cli` (CLI) or `./bin/paozhu` (server). See [architecture](architecture.md) for vendor modules.
- Optional features include Redis sessions, FastCGI for PHP and zlib compression (CMake requires ZLIB).
- Built-in sync/coroutine clients need no MySQL Connector/C++, PostgreSQL libpq or manual SQLite linking.
- MySQL 8.0.4+ and MariaDB 12.1+ support `caching_sha2_password`, MySQL 8.0’s default.
- For `[lite]`, add `-DENABLE_SQLITE=ON` to CMake for `sqlite_conn.cpp` and vcpkg’s `find_package(SQLite3 REQUIRED)`
  or system `find_path`/`find_library`. Both `vcpkg.json` and `xmake.lua` list sqlite3.
- Always compiled, `vendor/httpserver/src/sqlite_conn_stub.cpp` takes over when OFF (default).
  Connecting with `dbtype = sqlite` then fails cleanly with `SQLite support not compiled. Rebuild with -DENABLE_SQLITE=ON`.
