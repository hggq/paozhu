# 模块 07 — 构建、测试与部署

> 主题：如何编译、如何裁剪、如何加测试、如何上线
> 前置：`paozhu-guide-01-structure.md`（构建期一节）
> 关联：`paozhu-guide-00-index.md`

---

## 1. 设计意图

工程化体系服务于两个目标：

1. **单可执行文件 + 编译期裁剪**：约 20 个 `ENABLE_*` 开关决定编入哪些能力，产物统一落到 `bin/`；
2. **审计驱动的缺陷治理**：团队用隔离在线探针复现历史缺陷，修复后写审计/复核文档，形成可追溯闭环。

代价是 CI 只做编译验证、不跑测试，回归保护依赖开发者手动执行。

---

## 2. 构建系统

### 2.1 CMake（主力）

顶层选项（`CMakeLists.txt:26-70, 813-814`）：

- 未指定构建类型时强制 Debug（`:19-24`）；C++20 严格模式（`:131-133`）；产物输出到 `bin/`，sanitizer 构建输出到 `bin_san/`（`:157-162`）；
- **默认 OFF**：`ENABLE_VCPKG`、`ENABLE_VIEWSO`/`ENABLE_MODELSO`、`ENABLE_GD`、`ENABLE_BENCHMARK`、`ENABLE_OFFICE`、`ENABLE_IMAGE`、`ENABLE_PDF`、`ENABLE_SMS`、`ENABLE_WEBPAY`、`ENABLE_CHART`、`ENABLE_ZIP`、`ENABLE_SQLITE`、`ENABLE_FASTCGI`、`ENABLE_REDIS`、`ENABLE_TESTS`、`ENABLE_TSAN/UBSAN`、`ENABLE_LTO`、`ENABLE_CONF_INSTALL`；
- **默认 ON**：`ENABLE_WEBSOCKETS_CLIENT`、`ENABLE_SOCKETS_CLIENT`、`ENABLE_MQTT_CLIENT`；
- 联动：`ENABLE_BENCHMARK` 强制 LTO（`:69-74`）；`ENABLE_OFFICE` 自动开 `ENABLE_ZIP`（`:97-101`）；Debug 强制 ASan + `DEBUG`（`:434-456`）；
- 依赖：vcpkg 分支 `find_package(asio/OpenSSL/ZLIB/unofficial-brotli)`（`:584-625`）；系统分支若 `asio/` 缺失但 `asio.zip` 存在则自动解压（`:643-651`），`asio` 以 INTERFACE 库 + `ASIO_STANDALONE` 引入；
- 安装：`ENABLE_CONF_INSTALL=ON && UNIX` 时，`make install` 把 `conf/` 拷贝到 `PAOZHU_CONF_DIR`（默认 `/usr/local/etc/paozhu`，`:807-835`）——这一步刻意放在 install 阶段而非 configure 阶段，避免覆盖线上正在读的配置。

**标准构建命令**：
```bash
cmake . -B build -DCMAKE_BUILD_TYPE=Release [-DENABLE_XXX=ON]
cmake --build build -j
```

### 2.2 xmake（Windows 一线支持）

`xmake.lua:1-8` 指定 C++20/debug-release；`add_requires("openssl3")`、`asio/zlib/brotli/sqlite3`（`:34-35`）；构建目标包括 `paozhu_pre`、`paozhu`（debug 带 ASan，入口 `main_dev.cpp`）、`paozhu_empty`、`paozhu_cli`。

```bash
xmake f -y && xmake
```

### 2.3 入口与产物

| 构建模式 | 入口 |
|---|---|
| Release（非 Windows） | `startup/main_daemon.cpp`（守护 + supervisor） |
| Debug（非 Windows） | `startup/main_dev.cpp`（前台） |
| `PAOZHU_DOCKER_MODE=ON` / Windows | `startup/main_docker.cpp`（前台） |

产物：`bin/paozhu`（主服务）、`bin/paozhu_cli`（维护工具）、`bin/paozhu_pre`（路由生成器）。

### 2.4 裁剪：mini_project.sh

`mini_project.sh`（647 行）把完整演示仓库裁剪成最小骨架，六步：

1. 清空 11 个 `common/*.hpp` 注册文件函数体；
2. 删演示代码（redis/mqtt/sockets/websockets、libs/webpay/oauth/github/rbac）——**因为这些目录的 `.cpp` 会被 glob 无条件纳入构建，且依赖 `orm.h`**；
3. `rm -rf models/* schema/* orm/*`，但**必须保留空 `orm/orm.h`**，否则所有 `#include "orm.h"` 失败；
4. 清视图（`view/`、`viewsrc/`），保留输入目录；
5. 只留 `controller/src/testhello.cpp`（`/hello`）与 `serverwatch.cpp`（带 `/paozhu_status`、`/paozhu_routes` 自检页，router 按名字找 `frametasks_timeloop`）；
6. `--benchmark` 模式从 `Benchmark/paozhu_benchmark/` 覆盖 Techempower 控制器/模型/ORM/配置（8888 端口）。

收尾时把脚本自身改名为 `mini_project.sh.bak`，防止重复执行。

---

## 3. 测试体系

### 3.1 自研极简框架

`tests/test_framework.hpp:1-20`：C++20 `source_location` + concept + `inline` 计数器，宏 `TEST_CASE/REQUIRE/REQUIRE_EQ`（`:95-120`），静态对象构造时自动注册（`Registry`，`:24-60`），退出码 0 表示全部通过，1 表示有失败。

### 3.2 构建与运行

`ENABLE_TESTS=ON` 时 `add_subdirectory(tests)`（`CMakeLists.txt:837-843`）。`tests/CMakeLists.txt:1-12`：`tests/*.cpp` 与 `tests/orm/*.cpp` 自动生成同名可执行文件，CTest 按文件名打标签（`unit/stress/mysql/pg/sqlite/jwt/http1/http2/router/post/office/zip`），默认超时 120s、stress 600s。

```bash
cmake -S . -B build -DENABLE_TESTS=ON [-DENABLE_SQLITE=ON]
cmake --build build -j && ctest --test-dir build --output-on-failure [-L <标签>]
```

特殊依赖按文件名注入源文件（`tests/CMakeLists.txt:83-230`）：`pool_thread` 跳过（需整框架链接）、`post_form` 按 v1..v12 注册、`send_ring`/`http2_headers_split`/`http2_hpack`/`jwt`/`views` 等各自补充源文件。

### 3.3 覆盖的子系统

- **HTTP/2**：`test_http2_hpack_encoder.cpp`、`test_http2_headers_split.cpp`、`test_wire_buffer_pool.cpp`、`test_send_ring_queue.cpp`；
- **HTTP/1/表单**：`test_post_form_probe.cpp`、`tests/http1_consume/*`、`tests/raw_post_fastpath/*`、`tests/multipart_*/*`；
- **ORM/DB**：`tests/orm/test_{mysql,pg,sqlite}_stress[_mt].cpp`、`test_conn_pool_borrow[_stress].cpp`、`test_orm_lazy_reconnect.cpp`；
- **其他**：`test_jwt_smoke.cpp`、`test_router_{hooks,views}.cpp`、`test_websocket_close.cpp`、`test_pzexcel_p2.cpp`、`test_pzzip.cpp`。

### 3.4 专项在线探针

这些探针不进 CTest，自带 `run.sh` + Python 变异脚本，必须用 Debug 二进制在隔离目录中运行：

| 探针目录 | 用途 |
|---|---|
| `tests/hpack_live/` | HPACK 动态表与流式发送在线判据（隔离台 `temp/hpack_live_run/`） |
| `tests/http1_consume/` | HTTP/1 消费语义 |
| `tests/multipart_boundary/`、`tests/multipart_part_headers/` | multipart 边界与头解析 |
| `tests/raw_post_fastpath/`、`tests/postform/` | POST 快路径与表单解析 |
| `tests/orm/*_probe/` | ORM 真实/缓存/预编译行为 |

### 3.5 性能基准

- `Benchmark/paozhu.dockerfile`：TechEmpower 基准，Release + `ENABLE_BENCHMARK` 默认 ON，EXPOSE 8888，`CMD ["./bin/paozhu"]`；
- 结果文档：`docx/mysql_stress_report.md`、`pg_stress_report.md`、`sqlite_stress_report.md` 及 `_mt` 版本，含 Iter/Total/Avg/P50/P99/Throughput/Errors；
- 注意：**压测必须开 `ENABLE_BENCHMARK`**，否则默认限流生效，数据失真。

---

## 4. 文档治理

`docx/` 下有 345 份按日期命名的过程文档，呈现出清晰的时间线：

| 时期 | 主题 | 代表文档 |
|---|---|---|
| 2026-09 | 路由/支付/OAuth/MQTT 重构 | `router_refactor_plan_2026-09-29.md`、`webpay_audit_report_2026-09-22.md` |
| 2026-10 | 协议安全密集审计 | `http2_flow_control_audit_2026-10-16.md`、`cve_fix_plan_2026-10-20.md` |
| 2026-11 | HTTP/2 发送链重构、ORM 连接池、RBAC | `2026-11-25-h2-pull-based-send-refactor.md`、`2026-11-24-paozhu-orm-conn-pool-and-metadata-optimization.md`、`2026-11-05-paozhu-rbac-design.md` |
| 2026-12 | 静态文件三级缓存、string_view 安全、HTTPS 扫描 | `2026-12-06-static-file-three-tier-cache-plan.md`、`2026-12-05-httpserver-security-scan.md` |

按主题归类：安全审计/复核 ~92 份、HTTP/2 协议与发送链 ~68 份、ORM/数据库 ~48 份、支付 ~41 份、RBAC/OAuth ~13 份，其余为 Redis/MQTT/WebSocket/静态文件/Office 等。

**这是一种"审计 → 计划 → 修复 → 复核"的闭环工程文化**，是本项目管理质量的重要体现。

---

## 5. 部署与 CI

### 5.1 Docker

- `docker/prod/Dockerfile`：ubuntu:24.04，复制裁剪后的 `Benchmark/paozhu_benchmark`，解压 asio.zip，Release 构建，EXPOSE 8888，前台 CMD；
- `docker/prod/docker-compose.yml`：端口 8888:8888，`restart: unless-stopped`，数据库外部提供；
- `.dockerignore` 排除 build/bin/.git/docs/临时文件，以加速构建。

### 5.2 GitHub Actions

5 个 workflow 全部 `on: [push]`，**只做编译验证**：

| 文件 | 平台 | 命令 |
|---|---|---|
| `ubuntu.yml` | ubuntu-latest | apt 安装 brotli/ssl/zlib → `cmake . && make` |
| `macos.yml` | macos-latest | brew 安装 cmake/asio/zlib/brotli → `cmake . -B build && cmake --build build` |
| `windows.yml` | windows-latest | setup-xmake → `xmake f -a x64 -y && xmake` |
| `vcpkg.yml` | windows-latest | vcpkg + ninja + MSVC |
| `expanpack.yml` | windows-latest | 探索性 vcpkg 包展开 |

**缺口**：无测试阶段、无发布阶段。回归保护依赖开发者手动跑 CTest 与探针。

---

## 6. 使用者须知

| 场景 | 建议 |
|---|---|
| 首次编译 | 确认 `asio/` 存在（或 `asio.zip`），否则 CMake FATAL_ERROR |
| 生产构建 | `-DCMAKE_BUILD_TYPE=Release`，得到守护进程入口 |
| 本地开发 | 默认 Debug，带 ASan，前台入口便于调试 |
| 加新功能 | 先想清楚是否需要 `ENABLE_*` 开关；默认 OFF 的能力要显式打开 |
| 提交代码 | CI 只编译，自己必须手动跑 `ctest` 和相关探针 |
| 上线 | Release 用 main_daemon 的 supervisor/worker；Docker 用前台入口 + restart 策略 |
| 改配置部署 | `ENABLE_CONF_INSTALL=ON` 时 `make install` 拷贝配置；别在 configure 阶段覆盖线上配置 |

---

## 7. 一句话总结

工程化体系的结构是 **"CMake/xmake 编译期裁剪 → mini_project.sh 一键裁剪脚手架 → 自研测试框架 + CTest 标签化 + 隔离探针 → Docker/CI 编译验证 → docx 审计闭环"**；设计意图是**把能力选择前置到构建期、把缺陷治理沉淀成可追溯文档**，而使用者要补上的一环是**主动跑测试，不要指望 CI**。
