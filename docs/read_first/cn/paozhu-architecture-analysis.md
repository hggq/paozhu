# Paozhu 项目架构与系统分析

> 分析日期：2026-12-08
> 分析方式：全程只读（Grep / 分段 Read / ls），未修改任何源码文件。
> 所有引用均为 workspace-relative 路径 + 行号，行号取自分析时的当前工作树。
> 结论已与既有项目认知交叉验证一致。

---

## 一、项目定位：一句话说清

paozhu 是一个 **C++20 单体全栈 Web 框架**，核心主张是"用 C++ 写出脚本语言般的开发效率"。它把 HTTP/1.1 + 自研 HTTP/2 + WebSocket/MQTT/RPC + ORM + 编译型模板引擎 + JSON 反射 + 支付/OAuth/RBAC 等能力打包进**单个可执行文件**，通过 `ENABLE_*` 编译开关裁剪功能。该项目诞生于 2022 年，已承载 20+ 生产项目（`README_CN.md:7-11`）。

技术底座：standalone Asio 1.39.0（`asio/asio/version.hpp`）+ OpenSSL 3.0+，无 Boost 依赖，跨平台。

特性全景（31 条）见 `README_CN.md:15-48`，按能力域归纳：

| 能力域 | 关键特性（行号） |
|---|---|
| 协议 | HTTP/1.1、HTTP/2/h2c（`:20`）、WebSocket 服务端/客户端 + 推送（`:21-22`）、RPC（`:40`）、PHP-FPM FastCGI（`:37`） |
| 并发模型 | 线程池 + 用户代码线程池（`:25`）、Asio 协程（`:26`）、I/O 协程池/用户线程池双池（`:27`） |
| 数据层 | 自研 ORM + 连接池，MySQL/PostgreSQL/SQLite/MariaDB，协程/同步双模式（`:24`）；ORM 结果缓存（`:17`） |
| 路由/开发 | controller 注解路由（`:18`、`34`）、结构体/类 JSON 反射（`:19`、`35`）、插件 .so 热更新（`:16`） |
| 站点/运维 | 多域名 + SaaS 租户 + 主题（`:2-3`）、ACME 自动续证 + OCSP 装订（`:42`）、60 秒滑动平均二级限流（`:41`） |
| 工具库 | 自研 JSON（`:1`）、二维码/验证码/SVG 图表（`:31`）、gzip/br 压缩缓存（`:12`）、SendMail（`:30`）、zip（`:43`）、xlsx/docx（`:44`）、图片处理（`:45`）、HTML→PDF `webpdf`（`:46`）、OAuth2.1/JWT（`:47`）、微信小程序支付（`:38`）、Socket/MQTT（`:39`） |
| 演示 | 完整 Admin 后台（SaaS RBAC，`/admin/main`）（`:36`） |

运行环境：C++20、asio/openssl/zlib/brotli，跨平台 Linux/macOS/Windows（`README_CN.md:49-53`）。

---

## 二、架构总览：分层的"三阶段"模型

理解这个项目最有效的方式，是把它拆成 **构建期 → 启动期 → 运行期** 三个阶段，每个阶段都有明确的边界和生成物。

```
构建期（CMake/xmake）
  paozhu_pre(autopickmethod.cpp) ──扫描 controller/src 的 //@urlpath──>
     ├─ controller/include/*.h（函数声明，自动生成）
     └─ common/autocontrolmethod.hpp（reg_raw 路由表）
  paozhu_cli orm <tag> / view / json ──DB 与模板──> orm/ models/ viewsrc/
        │
启动期（main_dev | main_daemon | main_docker）
  get_server_app() → serverconfig::init_path(server.conf) → loadserverglobalconfig()
  → router_init_sites()（域名→slot，slot0 全局兜底）
  → 三方注册表（自动 + 手写 + 视图/WS/Socket）
  → 计算 ioc 数 → startup_orm_init()（连接池先建）
  → 起 I/O 协程线程池 + httpwatch/ratelimiter + 常驻出站客户端
  → start_accept_pool()：SO_REUSEPORT 的 80/443 acceptor
        │
运行期（每条请求）
  accept → 协议判定(ALPN/首包嗅探) → HTTP/1.1 或 h2 解析
  → router::co_resolve（pre → handler，sync 投业务池 / coro 就地 await）
  → ORM（同步或 co_await）→ client.val / view / output
  → 单写者发送环回写
```

这个模型的三条最关键设计决策：

1. **注解即路由**：`//@urlpath` 是唯一事实源，头文件和注册表全部生成，禁止手改（`AGENTS_CN.md:213-233`、`vendor/httpcli/autopickmethod.cpp:113`）。
2. **顺序敏感的确定性启动**：client_context 单例、ORM 连接池、注册表必须在 acceptor 开放前就绪，用"到场计数栅栏"替代固定 sleep（`server.cpp:11470-11474, 11603-11619, 11796-11806`）。
3. **清理即安全**：`mini_project.sh` 逐目录说明"为什么必须删/必须留"，把框架与演示业务彻底分离（`mini_project.sh:328-434`）。

---

## 三、构建期：代码生成驱动的开发模式

这是 paozhu 最独特、也最容易踩坑的地方——**大量"源码"其实是生成物**。

| 生成器 | 输入 | 输出 | 关键位置 |
|---|---|---|---|
| `paozhu_pre`（autopickmethod.cpp） | `controller/src/*.cpp` 的 `//@urlpath(前置,路径):maskcode(n):ratelimit(秒,次)` | `controller/include/*.h` + `common/autocontrolmethod.hpp` | `vendor/httpcli/autopickmethod.cpp:113,399,599` |
| `paozhu_cli orm <tag>` | 真实 DB 元数据（失败回退 `schema/{tag}/tables/*.sql`） | `orm/{tag}/include/*_base.h`/`*_opsql.h` + `models/{tag}/*.h/.cpp` | `vendor/httpcli/modelfun.hpp:9657-11001` |
| `paozhu_cli view [force]` | `view/**/*.html` 的 `<%c ... %>` 标签 | `viewsrc/view/**/*.cpp` + `viewsrc.h` + `regviewmethod.hpp` | `vendor/httpcli/templateparsefile.hpp:647` |

**铁律**：`models/`、`orm/`、`controller/include/`、`viewsrc/` 都是生成物，不要手改；要修改 ORM 行为，得先改 `vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp` 模板，再对所有 tag 重新生成，否则会静默使用旧行为（`AGENTS_CN.md:112,796-800`）。

### 3.1 构建系统与 target

CMake 顶层选项（`CMakeLists.txt:26-70, 813-814`）：
- 构建默认：未指定时强制 Debug（`:19-24`）；C++20 严格模式（`:131-133`）；产物输出到 `bin/`（sanitizer 构建输出到 `bin_san/`，`:157-162`）。
- **功能开关（默认 OFF）**：`ENABLE_VCPKG`（`:27`）、`ENABLE_VIEWSO`/`ENABLE_MODELSO`（`:28-29`）、`ENABLE_GD`、`ENABLE_BENCHMARK`、`ENABLE_OFFICE`、`ENABLE_IMAGE`、`ENABLE_PDF`、`ENABLE_SMS`、`ENABLE_WEBPAY`、`ENABLE_CHART`、`ENABLE_ZIP`、`ENABLE_SQLITE`、`ENABLE_FASTCGI`、`ENABLE_REDIS`、`ENABLE_REDIS_CLIENT`（`:30-42`）、`ENABLE_TESTS`（`:49`）、`ENABLE_TSAN/UBSAN`（`:56-57`）、`ENABLE_LTO`（`:70`）、`ENABLE_CONF_INSTALL`（`:813`）。
- **默认 ON**：`ENABLE_WEBSOCKETS_CLIENT`、`ENABLE_SOCKETS_CLIENT`、`ENABLE_MQTT_CLIENT`（`:46-48`）。
- `ENABLE_BENCHMARK` 强制 LTO（`:69-74`）；`ENABLE_OFFICE` 自动开 `ENABLE_ZIP`（`:97-101`）。

| Target | 定义位置 | 说明 |
|---|---|---|
| `paozhu_pre` | `CMakeLists.txt:501-505` | 代码生成器，源文件为 `vendor/httpcli/autopickmethod.cpp` + `md5.cpp` |
| `paozhu_codegen` | `CMakeLists.txt:523-528` | `add_custom_target(... ALL)`，执行 `paozhu_pre <项目根>`；`add_dependencies(paozhu paozhu_codegen)`（`:531`） |
| `paozhu_cli` | `CMakeLists.txt:291-306` | 维护工具：视图编译、ORM 生成、JSON 反射、DB 迁移/导出（`vendor/httpcli/http_cli.cpp:45-70`） |
| `paozhu` | `CMakeLists.txt:364-367` | 主服务器，源码 = common + viewsrc + framework + orm + reflect + models + controller + startup main |
| `paozhu_empty`（仅 xmake） | `xmake.lua:157-160` | 空注册骨架工具 |

入口文件的条件选择（`CMakeLists.txt:353-362`）：
- `WIN32` 或 `PAOZHU_DOCKER_MODE=ON` → `startup/main_docker.cpp`（前台模式）
- 非 Windows 的 Release → `startup/main_daemon.cpp`（守护/supervisor）
- 非 Windows 的 Debug → `startup/main_dev.cpp`（前台开发）

xmake.lua 提供 Windows 一线支持（`xmake.lua:1-8,34-35,101-155`），依赖 `openssl3/asio/zlib/brotli/sqlite3`，debug 带 ASan。

### 3.2 启动期：确定性初始化

**进程模型**：
- 开发版（`main_dev.cpp:14-64`）：`get_server_app()` 取全局单例，安装 RBAC 路由钩子，`httpmy.run()`。
- 守护版（`main_daemon.cpp:25-346`）：`init_daemon()` 双 fork + setsid，supervisor 每轮 `socketpair()` + `fork()` 出 worker；崩溃 <10s 计一次失败，指数退避 1s→…→30s（`main_daemon.cpp:117-139,329-341`）。
- Docker 版（`main_docker.cpp:13-16,92-133`）：不 fork，线程轮询信号，置位后调用 `stop()`，重启交给 compose。

**`httpserver::run()` 初始化顺序**（`vendor/httpserver/src/server.cpp:11463-11866`）：
1. 先定型 client_context 单例（`:11470-11474`，否则出站客户端永久绑定空 ioc）
2. 配置 `init_path()`（`:11480`）
3. 站点/路由：`router_init_sites()` → `_initauto_all_httputils()` → 手写注册表 → 校验（`:11495-11505`）
4. 常驻客户端配置（redis/ws/sock/mqtt，`:11507-11527`）
5. 日志/限速/发送队列初始化（`:11532-11546`）
6. 注册视图/WS/Socket 表（`:11548-11576`）
7. 确定 ioc 数量（`:11578-11601`）
8. ORM 先行：`startup_orm_init()`（`:11603-11619`）
9. peer 池按 ioc 分槽 + work guard（`:11621-11638`）
10. 起 I/O 协程线程池（到场计数栅栏，`:11645-11685`）
11. 辅助线程 httpwatch / ratelimiter / client_context / websocket（`:11694-11714`）
12. spawn 常驻出站客户端重连协程（`:11716-11794`）
13. `runtime_ready=true` → `start_accept_pool(socket_accept_num)`（`:11808-11809`）
14. 阻塞等停止 → `stop()` → join（`:11811-11840`）

优雅停机 `stop()`（`server.cpp:11871-11910`）：先收拢 ORM 连接池 → `request_stop()` → 停止 accept → 停止 client/ws/业务池 → 各 `io_context->stop()`。

---

## 四、网络核心：多 io_context + strand 单写者 + C++20 协程

### 4.1 四层并发骨架

| 层 | 实现 | 位置 |
|---|---|---|
| accept 层 | 每线程独立 `io_context(1)` + `SO_REUSEPORT` 多 acceptor 抢同端口 | `server.cpp:9065-9211, 8712-8717` |
| I/O 协程层 | `io_contexts` 池，数量受 `available_cpu_count()` 与 `cothreadnum/ioc_thread_num` 共同约束；每 ioc 有 `per_ioc_thread_num` 条 run 线程 | `server.cpp:11578-11683` |
| 同步业务层 | `ThreadPool clientrunpool{available_cpu_count()+2}`，按积压动态扩容 | `server.h:523`、`server.cpp:9663` |
| 辅助线程 | httpwatch / ratelimiter / websocket_loop | `server.cpp:11694-11714` |

**连接与线程强绑定**：每条 TCP 连接一个 `client_session`，构造时 `strand_(asio::make_strand(io_context))`（`client_session.cpp:61`），从创建到销毁只属于一个 ioc，其下所有协程（含 h2 全部 stream）都 spawn 在该 strand 上。这是整个并发设计的基石——HPACK 表、窗口账只在连接 strand 上写，消除锁竞争。

**"sync/coro 双模派单"**：`router::co_resolve()` 对返回 `std::string` 的同步 handler 投递业务线程池（完成后用 `asio::dispatch(handler_ptr->get_executor())` 回跳到原 ioc），对返回 `asio::awaitable<std::string>` 的协程 handler 就地 `co_await`（`router.h:70-80`、`src/pool_step.cpp`）。这就是 README 所说的"Go 风格调度"的落点。

### 4.2 单写者 + 发送环：统一写出枢纽

每个连接**只有一个 socket 写者协程**，这是避免写竞态的关键：

- HTTP/1：请求协程内 `async_send_writer`（gather 两个 buffer，一次写出）；
- HTTP/2：专属 `ring_client_http2_send_loop`（`server.cpp:3447`）；
- WebSocket / MQTT / 原生 Socket：共用 `ring_client_send_loop`（`server.cpp:3273`），经统一入口 `post_write()`（`client_session.cpp:2103-2159`）跨线程投递。

发送环 `send_ring_cache` 有 32 个槽，每槽做 `std::string` 深拷贝，入环即可释放源缓冲；`bytes` 在**出环时**扣减，而不是写完后才扣减，避免慢客户端长期占闸；1MB 字节闸做背压（`client_session.h:82`）。续体槽与同锁复查事件源消除了丢唤醒窗口，并**删除了原先 2ms timer 兜底 tick**（`client_session.cpp:928-952`），空闲连接没有定时开销。

缓冲区细节：`_cache_data` 固定 8KB（`include/clientdatacache.h:13`），h1 循环每轮从下标 0 开始覆盖读取，未消费尾部必须 `memmove` 到头部（`server.cpp:4176-4180`），否则同包 pipeline 的下一条请求会永久丢失。

### 4.3 协议判定链路

```
TLS:   sslhandshake → SSL_get0_alpn_selected("h2") → httpv=2（跳过嗅探）
明文:  read_at_least(6) → checkhttp2(): "PRI * "→h2c | "rpc "→7 | "tcp "→8 | 0x10→MQTT | 其它→HTTP/1.1
```

h2 的三条入口（明文直连 / ALPN h2 / h2c 升级）最终全部汇入 `client_h2_enter`（`server.cpp:4641-4696`），校验 24 字节连接前言后，三者共用同一状态机。

### 4.4 目录职责

| 目录 | 职责 | 与 HTTP 核心的衔接点 |
|---|---|---|
| `asio/` | 内置的 standalone Asio 1.39.0 源码（header-only） | 全框架基础设施 |
| `sockets/` | 原生 TCP 出站长连接验证客户端（同步/协程双版） | 入站类型 8 → `client_tcp_loop`（`server.cpp:5691`） |
| `websockets/` | WS 业务对象 + 出站客户端 | 入站升级在 `server.cpp:4088-4115` → `client_websocket_loop`（`:4850`） |
| `mqtt/` | MQTT 出站 broker 客户端示例 | 入站类型 0x10 → `client_mqtt_loop`（`server.cpp:6141`） |

---

## 五、HTTP/2：自研栈的完整主路径与刻意边界

这是 paozhu 最有技术含量、也最"硬核"的部分（全自研，无 nghttp2）。

**已完整实现**：
- SETTINGS 六个参数解析，对端 `HEADER_TABLE_SIZE` 超过 4096 只记账不采纳，防止 4GB 广告值撑爆内存（`http2_parse.cpp:3224`）；
- HPACK 解码五类表示 + 动态表 4096 字节逐出，HEADERS/CONTINUATION 合并时在**首帧**剥离 padding（历史 D1 缺陷已修，`http2_parse.cpp:291-307`）；
- stream 状态机五张表 + 严格递增 stream id 校验 + Rapid Reset 计数 + 2048 并发上限；
- 两级流控：连接级/流级 × 发送窗/接收窗。核心创新是**"credit 与 wire 解耦"**——`h2_reserve_credit` 用两级 CAS 预留额度（`client_session.cpp:989-1031`）；接收窗采用**半水位阈值批补**（低于 `0xFFFFFF/2` 才一次补回，而不是每帧回一个 WU，`http2_parse.cpp:3539-3563`）；产生的 WINDOW_UPDATE 与 SETTINGS/PING/RST 合写进同一次 `async_write`。若 push 失败，只累加 pending、不丢帧；per-connection 重投的触发点在 `server.cpp:2567`。
- 零拷贝：`body_ref` 用 `shared_ptr<const std::string>` 钉住静态缓存正文，DATA 帧用 `string_view` 构建，缓存换版不影响在途响应（`httppeer.h:390-394`）。

**刻意的边界（需知晓）**：

| 边界 | 事实 | 影响 |
|---|---|---|
| 无 server push | 收 PUSH_PROMISE 直接报 40016（`http2_parse.cpp:5960`） | 协议合规但功能缺失，主流已弃用 push |
| 无 PRIORITY 依赖树 | 只解析记录，不调度（`http2_parse.cpp:3295`） | 多流优先级退化，实测影响小 |
| 负窗口语义简化 | SETTINGS 下调初始窗口时，unsigned 值被钳制到 0，不追踪负值 | h2spec 6.9.2 #2 一项 FAIL（期望 DATA len:1 实得 2），触发面极窄；2026-10 定案维持现状 |
| `header_block_pending` 单标志 | 多流交错 pending 时可能提前断连 | 正常路径零开销的权衡 |

TLS 侧 ALPN 注册于 `server.cpp:8760-8766`，按**每域名 `http2_enable`** 决定返回 "h2" 还是 "http/1.1"（`http_domain.cpp:76-137`）；ACME 自动签发/续期（`acme_client.cpp`）、OCSP Stapling 带 ETag 缓存（`http_domain.cpp:308-530`）均已落地。

---

## 六、ORM 与数据层：三层生成 + 自研协议 + 进程内缓存

### 6.1 三层分工

| 目录 | 角色 | 可手改？ |
|---|---|---|
| `schema/{tag}/tables/*.sql` | DDL 声明源 + 外键关系唯一事实源 + DB 不可达时的回退源 | ✅ 手工维护 |
| `orm/{tag}/include/*_base.h`/`*_opsql.h` | 机械生成：编译期元信息（cols/meta/dirty_bits）+ 方言模板完整副本 | ❌ 自动生成 |
| `models/{tag}/*.h/.cpp` | CRTP 薄绑定层 `Fortune : fortune_opsql<Fortune,fortune_base>` | ✅ 生成后不覆盖，可业务扩展 |

三种方言（`MYSQL/POSTGRESQL/SQLITE`）的 wire protocol 驱动**全部自研**（`vendor/httpserver/src/mysql_conn.cpp` 等），无第三方客户端库。每个 CRUD/查询 API 都有同步与 `asio::awaitable` 孪生版本，在 handler 里可直接 `co_await`。

生成的 ORM 接入示例：`controller/src/test_orm.cpp:9-27`（协程 DSL + `co_await`）、`controller/src/techempower.cpp:37-75`（`lock_conn()` 复用连接）、`controller/src/testormcache.cpp:9-38`（`use_cache(60)` + `is_hit_cache`）、`controller/src/test_sql_commit.cpp:11-75`（`db_conn` 事务）、`controller/src/test_ormfk.cpp:13-107`（外键与 JOIN）。

### 6.2 事务与连接池的关键约束

- **事务连接不可误还回连接池**：`lock_conn(txn_conn)` 把模型绑到 `db_conn` 持有的事务连接，`unlock_conn()` 只解绑、不归还连接池（`orm/include/fortune_opsql.h:9581-9623`）；`db_conn` 析构时若 `iscommit` 仍为真，会先 `rollback()`（`orm_query.h:42-89`）。
- **事务中禁止重连**：驱动用 `in_transaction_` 跟踪，事务在途时 `try_reconnect()` 拒绝并 `hard_close()`，防止旧会话回滚后，新会话把调用方以为已经回滚的改动提交回去（`mysql_conn.cpp:8365-8410`）。
- **连接池按 ioc 分槽 + 读写角色分离**：每槽独立锁、LIFO 空闲队列、FIFO 配额交接（`orm_conn_pool.h:75-151`）；SQLite 例外——一个 DB 文件只有一条常驻连接，只使用槽 0，事务必须写得很短。

### 6.3 缓存：读穿、写不失效（重要局限）

`orm_cache.hpp` 的 `model_meta_cache<T>` 是纯进程内 TTL 缓存：按值类型分五份 `std::map<size_t,data_cache_t>`，后台 detach 线程每 30 秒扫描过期项，TTL 钳制在 `[1,3600]`，默认 120 秒（`orm_cache.hpp:26-33,55-68,136-147`）。

键的生成有两套：文本路径用 `std::hash<std::string>{}(sqlstring)`；预编译路径用 `orm::exec_cache_key(dbtag, sql, params)` 分帧哈希（`orm_common.h:1280-1307`），之所以带 dbtag，是因为 `switchDB()` 只换池、不换模型类。

已知局限：
1. **写操作从不失效缓存**——经 `db_conn` 或其他进程改过的行会一直返回旧值直到 TTL 到期；
2. `save()` 对已存在键只延长 `exptime`、不换数据，且 `cover_data` 无包装函数可传；
3. `get_record_cache()` 虽已改走 `try_get()` 不抛异常，但空结果也会缓存；
4. `isuse_cache()` 不是命中标志，判断命中要用 `is_hit_cache`；
5. 无配置开关、无 Redis/文件后端，`cache_time` 是唯一旋钮。

外键访问器（`oneFkParent/manyFkChild`）是**显式模板特化**，实现放在生成的 `orm/{tag}/*.cpp` 中（必须参与链接），而且依赖先通过 `fetch_one()/fetch()` 取到数据；应批量查询后在内存中分组，避免 N+1（`orm/fk_child_opsql.cpp:1-45`）。

顺带澄清两个易混淆目录：`redis/` 只是出站 pub/sub **示例头文件**（真正的客户端在 `vendor/pzredis/`），`cache/` 只是控制器代码生成的增量校验缓存——**二者都与 ORM 查询路径无关**。

---

## 七、模板、配置与长连接

### 7.1 编译型模板引擎

模板引擎是**编译型而非解释型**：`view/**/*.html` 用 `<%c ... %>` 嵌入 C++，`echo<<obj["key"].to_string()` 输出，`paozhu_cli view` 把它翻译成 C++ 函数编入主程序；开启 `ENABLE_VIEWSO` 后则编成 `.so`，由 `loadviewso()` 按文件存在性执行 `dlopen`，天然支持热更新（`vendor/httpcli/templateparse.hpp:243-323`、`loadviewso.cpp:34-105`）。生成函数签名统一为 `std::string f(const struct view_param &vinfo, http::obj_val &obj)`，`view_param` 封装 `get/post/cookie/session/viewsopath`（`viewso_param.h:12-22`）。

静态资源：`www/default/` 由服务器直接发送，brotli/gzip 双变体缓存（`server.cpp:631-740`），`usehtmlcache=1` + `usehtmlcachetime=3600` 带点 URL 先查盘上文件（`conf/server.conf:51-53`）。

### 7.2 配置体系

INI 风格（`[section]` + `key=value`），服务器配置由 `serverconfig.cpp` 的 `load_server_config_files()` 组合读取。`server.conf` 提供 `[default]`，同目录下可选的 `vhost.conf` 提供域名段。两个文件均为**启动一次性加载**，没有运行时重新解析。所谓"热更新"，实际是 `httpwatch` 线程刷新**内存状态**（线程池、日志刷盘、静态缓存清理、ACME/OCSP），以及 `.so`/HTML 缓存重载。

关键项：`httpport=80`/`httpsport=443`、`socket_accept_num=8`、`cothreadnum=12`、`per_ioc_thread_num=1`、`ioc_thread_num=8`、`mainhost=www.hggq.com`（`conf/server.conf:4-21`）。`conf/orm.conf` 有 `[default] [docs] [cms] [pg] [lite]` 五个标签，节名就是数据库标签，既是 CLI 参数，也是 `orm::db_conn("cms")` 使用的字符串。

### 7.3 长连接协议族

WebSocket/MQTT/原生 TCP 的入站由首包嗅探分流（`client_tcp_loop`/`client_mqtt_loop`/`client_websocket_loop`），出站客户端（Redis/WS/Socket/MQTT）由 `client_context` 统一驱动重连协程，写回统一走 `post_write()`。值得注意的是：**MQTT server 只接受 MQTT 5.0**（非 `("MQTT",5)` 的 CONNECT 回 0x84），与既有认知一致。

### 7.4 common/ 与支付体系

`common/` 不是传统工具函数库，而是**框架与业务之间的注册胶水层与常量层**：HTTP 路由注册（`reghttpmethod.hpp`、`autocontrolmethod.hpp`）、长连接客户端/服务端注册、**全局限制常量**（`cost_define.h`，HTTP/MQTT/RPC/WS/Socket 各类 body 上限）、JSON 反射聚合头、钩子实现。

支付由三层提供（`ENABLE_WEBPAY` 默认 OFF）：底层 SDK `vendor/webpay/`（`wxpay.h` V3 / `weixinpay.h` V2 / `alipay.h`）、业务封装 `libs/webpay/`（订单状态机、V3 证书闸、幂等键）、配置 `conf/webpay.conf` 四段商户配置。业务默认走 V2，V3 作为备用保留。

---

## 八、工程化与质量体系

- **测试**：自研极简框架（`tests/test_framework.hpp`：`TEST_CASE/REQUIRE` + `source_location` + 静态注册），`ENABLE_TESTS=ON` 接入 CTest 并按 `unit/stress/http2/mysql/...` 打标签（`tests/CMakeLists.txt:1-12,66-70`）。另有 6 类自带 `run.sh` 的隔离在线探针（HPACK 动态表、HTTP/1 consume、multipart boundary 等），用 Debug 二进制 + Python 变异脚本复现历史缺陷。
- **文档治理**：`docx/` 下 345 份按日期命名的审计/计划/复核文档构成清晰时间线——9 月路由/支付/OAuth 重构 → 10 月协议安全密集审计 → 11 月 HTTP/2 发送链重构与 RBAC → 12 月静态文件三级缓存与 HTTPS 扫描。呈现出"审计 → 计划 → 修复 → 复核"的闭环文化。
- **部署/CI**：Docker 面向裁剪后的 TechEmpower 基准项目（Release + 前台入口，`docker/prod/Dockerfile`）；5 个 GitHub Actions workflow 全部只做**编译验证**（Linux/macOS/Windows/vcpkg），无测试与发布阶段——这是质量体系的一个明显缺口。
- **性能数据**：`docx/*_stress_report.md` 系列记录 MySQL/PG/SQLite 的 P50/P99/吞吐，`Benchmark/` 提供 `mini_project.sh --benchmark` 的 Techempower 骨架。

---

## 九、总体评价：优势、权衡与风险

### 核心优势
1. 单可执行文件 + 编译期裁剪，部署极简，无运行时依赖爆炸；
2. 注解路由 + 三层 ORM 生成 + 编译型模板，把样板代码压缩到极致，开发效率接近脚本语言；
3. 自研 HTTP/2 栈在生产环境可用，两级流控与零拷贝设计有真实工程深度；
4. 连接-strand 绑定 + 单写者发送环，并发正确性设计干净；
5. 文档与审计闭环罕见地完整，历史缺陷可追溯。

### 关键权衡与风险

| 项 | 判断 |
|---|---|
| 生成物体量大、`ENABLE_*` 开关多 | 新用户上手门槛高；改了模板却忘记重新生成，会静默出错，属于最大"陷阱" |
| ORM 缓存写不失效 | 多实例/多进程部署下数据陈旧风险，需靠 TTL 容忍或手动 `remove_cache` |
| HTTP/2 刻意简化（无 push/PRIORITY、负窗口地板 0） | 合规性与极端场景缺口，但均有文档定案、生产影响有限 |
| CI 只编译不跑测试 | 回归保护依赖开发者手动跑 CTest 与探针 |
| 文档 HTML 缓存 1 小时 + 模板编译型 | 动态内容与缓存失效边界需要开发者自己把握 |

---

## 十、一句话结论

paozhu 是一个**"以代码生成换开发效率、以连接级串行化换并发正确性、以自研协议栈换零依赖部署"**的 C++20 全栈框架，其架构成熟度已在生产项目中得到验证；理解它的钥匙是"构建期生成 → 启动期确定性就绪 → 运行期 strand 单写者"这条主线，而运维时最需要盯住的是**生成物一致性、ORM 缓存失效、HTTP/2 已知简化边界**这三处。

后续可深入方向（按需）：逐帧走一遍 HTTP/2 发送链、逐行分析 ORM 缓存接入点、梳理 RBAC/支付模块的完整调用路径。
