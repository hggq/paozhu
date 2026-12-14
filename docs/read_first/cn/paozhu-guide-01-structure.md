# 模块 01 — 项目结构与三阶段运行模型

> 主题：目录怎么划分、程序怎么启动、请求如何走完全程
> 前置：无（建议作为第一份阅读）
> 关联：`paozhu-guide-00-index.md`、`2026-12-08-paozhu-architecture-analysis.md`

---

## 1. 设计意图

paozhu 要解决的问题是：**用 C++ 写出接近脚本语言的 Web 开发效率，同时保持单可执行文件部署**。

这个目标直接决定了项目结构：

- 为了"效率"，项目把路由、ORM、模板都做成**代码生成**，业务开发者只写注解、DDL、HTML；
- 为了"单文件部署"，项目把所有能力编进一个二进制，并用 `ENABLE_*` 开关裁剪；
- 为了"生产可用"，项目自研并内建 HTTP/2、TLS、连接池、协程调度。

因此，理解结构的关键是区分**"源文件 / 生成物 / 演示业务"**三类内容：它们虽然都混在根目录里，但生命周期完全不同。

---

## 2. 目录结构：按职责分类

### 2.1 框架核心（不要手改）

| 目录 | 职责 |
|---|---|
| `vendor/httpserver/` | 框架核心：server.cpp（1.2 万行）、router、httppeer、client_session、HTTP/1/h2 解析、ORM 连接、TLS/ACME/OCSP |
| `vendor/httpcli/` | CLI 与代码生成器：`http_cli.cpp`、`autopickmethod.cpp`、`modelfun.hpp`、`templateparse*.hpp` |
| `vendor/pzexcel/ pzword/ pzzip/ pzimage/ pzcharts/ pzredis/ webpdf/ sms/ webpay/` | 可选能力库，由 `ENABLE_*` 控制是否编入 |
| `asio/` | 解压后的 standalone Asio 1.39.0 头文件包（源自 `asio.zip`） |

### 2.2 生成物（由工具产生，禁止手改）

| 目录 | 由谁生成 | 生成命令 |
|---|---|---|
| `controller/include/*.h` | `paozhu_pre` 扫描 `//@urlpath` | 构建时自动 |
| `common/autocontrolmethod.hpp` | 同上（路由注册表） | 构建时自动 |
| `orm/{tag}/include/*_base.h`/`*_opsql.h` | `paozhu_cli orm <tag>` | 手动，改 schema 后重跑 |
| `models/{tag}/*.h/.cpp` | 同上（CRTP 薄壳，存在则不覆盖） | 手动，首次生成后可改 |
| `viewsrc/view/**/*.cpp` | `paozhu_cli view [force]` | 手动，改模板后重跑 |

### 2.3 业务与配置（使用者维护）

| 目录 | 职责 |
|---|---|
| `controller/src/` | 业务控制器：一个 `.cpp` 对应一个控制器，用 `//@urlpath` 声明路由 |
| `schema/{tag}/tables/*.sql` | 数据模型声明源（DDL），外键关系的唯一事实源 |
| `view/**/*.html` | 模板源文件，用 `<%c ... %>` 嵌 C++ |
| `www/default/` | 静态资源根目录 |
| `conf/` | 全部 INI 配置与证书：`server.conf`、`vhost.conf`、`orm.conf`、`redis.conf`、`mqtt.conf` 等 |
| `common/` | 注册胶水层与全局常量（非传统工具库） |
| `libs/` | 业务工具库：`webpay/ oauth/ github/ rbac/`（依赖 ORM）+ `img/ markdown/ pinyin/` 等 |
| `module/` | 编译好的热加载 `.so`（控制器/视图） |

### 2.4 支撑目录

| 目录 | 职责 |
|---|---|
| `startup/` | 三个程序入口 + 压测/工具 main |
| `bin/` | 构建产物：`paozhu`、`paozhu_cli`、`paozhu_pre` |
| `build/ build_mother/` | CMake 构建树 |
| `tests/` | 单元测试与在线探针 |
| `docx/` | 345 份过程文档（审计 / 计划 / 复核），以及本套指南 |
| `docs/` | 文档站资源与教程 |
| `Benchmark/` | TechEmpower 压测骨架 |
| `temp/ log/ cache/` | 运行时临时文件 / 日志 / 代码生成增量缓存 |
| `mini_project.sh` | 一键把完整演示仓库裁剪成最小脚手架 |

---

## 3. 三阶段运行模型

### 3.1 构建期：代码生成

```
paozhu_pre (autopickmethod.cpp)
  扫描 controller/src/*.cpp 的 //@urlpath(前置,路径):maskcode(n):ratelimit(秒,次)
  ├─→ controller/include/<name>.h     函数声明
  └─→ common/autocontrolmethod.hpp    reg_raw(...) 路由注册表
      每条带 `// controller/src/<路径>:<行号>` 尾注

paozhu_cli orm <tag>
  DB 元数据（连不上则回退 schema/{tag}/tables/*.sql）
  ├─→ orm/{tag}/include/*_base.h    编译期元信息
  ├─→ orm/{tag}/include/*_opsql.h   方言模板完整副本
  ├─→ orm/{tag}/*_opsql.cpp         外键关系的显式模板特化
  └─→ models/{tag}/*.h/.cpp         CRTP 绑定层

paozhu_cli view [force]
  view/**/*.html 的 <%c ... %> 标签
  └─→ viewsrc/view/**/*.cpp + viewsrc.h + regviewmethod.hpp
```

**关键位置**：`vendor/httpcli/autopickmethod.cpp:113,399,599`；`vendor/httpcli/modelfun.hpp:9657-11001`；`vendor/httpcli/templateparsefile.hpp:647`。

**设计意图**：让框架在编译期就掌握所有路由、字段元信息和渲染逻辑，运行时无需反射或解释，同时省去手写注册表的重复劳动。

### 3.2 启动期：确定性就绪

三个入口按构建模式选择：

| 入口 | 模式 | 进程模型 |
|---|---|---|
| `startup/main_dev.cpp:10` | Debug | 前台，`get_server_app()` 取单例后 `run()` |
| `startup/main_daemon.cpp:189` | Release | 双 fork + setsid，supervisor/worker，崩溃指数退避 1s→30s |
| `startup/main_docker.cpp:30` | Docker / Benchmark | 前台 PID 1，重启交给 compose |

`httpserver::run()`（`vendor/httpserver/src/server.cpp:11463-11866`）的 14 步初始化中，最关键的顺序约束是：

1. **client_context 单例必须先于任何 acceptor/worker 构造**（`:11470-11474`），否则出站客户端绑定到空 io_context 时会崩溃；
2. **ORM 连接池必须先于监听线程建立**（`:11603-11619`）；
3. **所有注册表必须先于端口开放就绪**（`:11495-11505`）；
4. **必须用"到场计数栅栏"等待所有 run 线程报到**（`:11796-11806`）后才 `start_accept_pool()`，从而取代固定 sleep。

**设计意图**：消除"服务已 accepting 但内部状态未就绪"的竞态窗口。这是生产服务稳定性的基础。

### 3.3 运行期：请求全链路

```
accept（SO_REUSEPORT 多 acceptor，RR 选 ioc）
  ↓ client_session 绑定 strand（一连接一 ioc）
协议判定
  ├─ TLS: ALPN "h2" → 跳过嗅探，直接 h2
  └─ 明文: 首包 6 字节嗅探 → h2c / rpc / tcp / MQTT / HTTP1
  ↓
HTTP/1 解析 或 HTTP/2 帧解析（HPACK）
  ↓
router::co_resolve
  ├─ 站点钩子 / 限流 / RBAC mask_code
  ├─ pre 前置过滤器（返回 "@exit" 阻断 / "@ok" 放行）
  └─ handler
       ├─ 返回 std::string      → 投递同步业务线程池，完成后 dispatch 回原 ioc
       └─ 返回 awaitable<string> → 就地 co_await
  ↓
ORM（同步或 async_）/ view 渲染 / client.val 输出
  ↓
单写者发送环 → async_write
```

**设计意图**：I/O 协程与业务线程分离，避免慢业务阻塞网络；同步 / 异步 handler 可以混用，迁移成本低。

---

## 4. 使用者视角：典型开发循环

```
1. 设计表 → 写 schema/{tag}/tables/*.sql
2. bin/paozhu_cli orm <tag>            # 生成 orm/ models/
3. 写 controller/src/xxx.cpp
   //@urlpath(pre_filter, "/api/xxx"):title(示例):ratelimit(60,100)
   std::string myhandler(httppeer& client) { ... }
4. 写 view/xxx.html，bin/paozhu_cli view
5. 重新构建 → paozhu_codegen 自动刷新路由表
6. 访问 /api/xxx 验证
```

新项目可以从 `mini_project.sh` 开始：该脚本会清空演示代码，删除演示 ORM / 视图 / 控制器，只保留 `/hello` 与 `/paozhu_status` 自检页，生成最小可编译骨架（`mini_project.sh:68-539`）。

---

## 5. 常见陷阱

| 陷阱 | 后果 | 规避 |
|---|---|---|
| 手改 `controller/include/` 或 `orm/` | 下次构建时改动会被覆盖，且没有任何提示 | 只改源文件（注解 / DDL / 模板） |
| 修改 `vendor/httpserver/include/*orm.hpp` 模板后没有重新生成 | 已生成的 `*_opsql.h` 仍沿用旧行为 | 对每个 tag 重跑 `paozhu_cli orm <tag>` |
| 把无注解的辅助函数放进 `controller/src/` | 不会进入生成头，编译时找不到 | 放到 `common/` 或 `libs/` |
| 配置路径写绝对路径 | 部署到其他位置后失效 | 使用相对路径，框架会在 `init_path()` 中补全 |
| 压测时忘记开启 `ENABLE_BENCHMARK` | 默认限流生效，压测数据失真 | `cmake -DENABLE_BENCHMARK=ON` |

---

## 6. 一句话总结

paozhu 的结构可以概括为：**源头是注解 + DDL + HTML，中间层是构建期生成的 C++，运行时是一个单进程多 io_context 的协程服务器**。读者理解了"哪些是源、哪些是产物"，也就理解了一半。
