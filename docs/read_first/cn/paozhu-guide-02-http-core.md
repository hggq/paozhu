# 模块 02 — HTTP 核心与并发模型

> 主题：请求如何被接收、调度、路由、写回
> 前置：`paozhu-guide-01-structure.md`
> 关联：`paozhu-guide-03-http2.md`（h2 细节）、`paozhu-guide-06-longconn.md`（长连接写出）

---

## 1. 设计意图

HTTP 核心要解决三个矛盾：

1. **高并发连接 vs 有限线程** → 多 io_context + 协程，每条连接绑定一个 strand；
2. **业务耗时不确定 vs 网络不能阻塞** → 同步 handler 投递到业务线程池，异步 handler 就地 await；
3. **多协议共存 vs 写竞态** → 每条连接只有一个写者协程，所有协议数据都经过同一个发送环。

这三条决定了整个模块的结构。

---

## 2. 并发骨架：四层

| 层 | 实现 | 关键位置 |
|---|---|---|
| **accept 层** | 每个线程独立运行 `io_context(1)` + work_guard，多个 acceptor 通过 `SO_REUSEPORT` 抢占同一端口，再按 RR 选择目标 ioc | `server.cpp:9065-9211, 8712-8717, 8834-8838` |
| **I/O 协程层** | `io_contexts` 池，数量由 `available_cpu_count()`（含 cgroup 亲和性）与 `cothreadnum/ioc_thread_num` 共同限定；每个 ioc 运行 `per_ioc_thread_num` 条 run 线程 | `server.cpp:11578-11683` |
| **同步业务层** | `ThreadPool clientrunpool{available_cpu_count()+2}`，按队列积压情况通过 `addthread(3)` 动态扩容 | `server.h:523`、`server.cpp:9663-9678` |
| **辅助线程** | httpwatch（高优先级定时巡检）、ratelimiter、websocket_loop | `server.cpp:11694-11714` |

### 连接与 strand 强绑定

每条 TCP 连接对应一个 `client_session`，构造时创建 `strand_(asio::make_strand(io_context))`（`client_session.cpp:61`）。连接从建立到关闭只属于一个 ioc，其下所有协程（含 HTTP/2 全部 stream）都在这个 strand 上 spawn。

**这是最重要的设计决策**：HPACK 编码表、流控窗口账、会话状态只在连接 strand 上读写，天然串行，无需加锁。跨 ioc 的数据（如其他线程推送的消息）通过 `post_write()` 投递到该连接的发送环。

### sync/coro 双模派单

`router::co_resolve()`（`router.h:70-80`、`src/router.cpp:774`）根据 handler 返回类型自动选路：

- 返回 `std::string` → 投递到 `clientrunpool`，完成后用 `asio::dispatch(handler_ptr->get_executor(), ...)` 切回原 ioc 的 strand；
- 返回 `asio::awaitable<std::string>` → 在当前 strand 就地 `co_await`。

**设计意图**：让同步代码和协程代码可以共存于同一项目，业务迁移无需一次性改写。

---

## 3. 一条请求的完整链路

### 3.1 accept → session

```
start_accept_pool(socket_accept_num)     server.cpp:9065
  ├─ 每个 accept 线程一个 io_context(1)
  ├─ setupAcceptor(): IPv4/IPv6(v6_only false) + reuse_address + no_delay
  │                   + SO_REUSEPORT + bind + listen      :8677-8724
  └─ co_spawn acceptHttpLoop / acceptHttpsLoop            :9204-9211
       ├─ pick_session_io_context() 用 fetch_add 做 RR    :8834-8838
       ├─ new client_session(session_ioc, slot)           :8858 / 8974
       └─ co_spawn(strand_, acceptDispatch(...))
```

accept 过载保护：按负载插值放行率 20/s→5/s（`server.cpp:8468-8500`），storm backoff 10/20/30s（`:8871-8888`）。

### 3.2 协议判定

```
TLS:   sslhandshake() → SSL_get0_alpn_selected() == "h2" → httpv=2
       server.cpp:7674, 7706-7716
明文:  read_at_least(6) → checkhttp2()                    server.cpp:3223-3257
       "PRI * " → h2c(2) | "rpc " → 7 | "tcp " → 8 | 0x10 → MQTT(9) | 其它 → HTTP/1.1(1)
```

h2 的三条入口（明文直连 / ALPN h2 / h2c 升级）最终全部汇入 `client_h2_enter`（`server.cpp:4641-4696`），校验 24 字节连接前言后共用同一状态机。

### 3.3 HTTP/1.1 分支

```
client_http1_loop                          server.cpp:3916
  ├─ 页内直读 socket/ssl → _cache_data（8KB）  :3946-4009
  ├─ httpparse::process()                     http_parse.cpp:4567
  │    ├─ read_http_header_block              :2059
  │    ├─ read_http_post_block / chunked      :3928 / 4308
  │    └─ getfinish()                         :4676
  ├─ 100-Continue / 405 / 501 / 400           :4011-4041
  ├─ h2c 升级 → make_h2c_header + 101          :4051-4080
  ├─ WebSocket 升级 → client_websocket_loop    :4088-4115
  ├─ hook_host_http1 / CORS                   :4083 / 4145-4148
  ├─ co_await http1loop → co_resolve           :2908
  ├─ async_send_writer(head, body)             :3112
  └─ memmove 残留字节 / keepalive              :4167-4184
```

**缓冲区细节**：`_cache_data` 固定 8KB（`clientdatacache.h:13`），每轮从下标 0 开始覆盖读，未消费的尾部必须 `memmove` 到头部，否则同一数据包中 pipeline 的下一条请求会丢失。

### 3.4 路由与前置过滤器

路由注册表由 `//@urlpath` 生成到 `common/autocontrolmethod.hpp`，再通过 `reg_raw()`（`httppeer.h:531-567`）注册。站点隔离由 `router_init_sites()` 的 slot 机制实现：按 `alias_domain`（没有则用 `mainhost`）分配 slot，其中 slot 0 固定作为全局兜底（`httppeer.cpp:82-118`）。

前置过滤器约定：返回 `"@exit"` 阻断请求，返回 `"@ok"` 放行。控制码常量见 `httppeer.h:575-579`。只有当 `mask_code != 0` 时才会走 RBAC 钩子，且必须与 `sysperms.maskcode` 对齐，否则返回 403。

---

## 4. 单写者 + 发送环：统一写出枢纽

**每个连接只有一个 socket 写者协程**：

| 协议 | 写路径 |
|---|---|
| HTTP/1 | 请求协程内调用 `async_send_writer`（gather 两个 buffer 后一次写出） |
| HTTP/2 | 专属 `ring_client_http2_send_loop`（`server.cpp:3447`） |
| WebSocket / MQTT / 原生 Socket | 共用 `ring_client_send_loop`（`server.cpp:3273`），经 `post_write()` 跨线程投递 |

`post_write()`（`client_session.cpp:2103-2159`）是关键枢纽：

- 先通过 CAS 累加 `bytes`，再做关闭复查、`push_locked`、`wake_ring_consumer`；三者都在 `send_mutex` 临界区内完成，从而封死"查空→挂起 / 入队→查旗"的丢唤醒窗口；
- 背压由 `SEND_RING_BYTE_LIMIT = 1MB`（`client_session.h:82`）控制，溢出计入 `send_ring_overflow_count`；
- `bytes` 在**出环时**扣减（不是写完后），避免慢客户端写入期间积压字节一直占用额度；
- 空闲连接的缓冲区超过 `SEND_BUF_RELEASE_LIMIT = 64KB` 时，通过 swap 释放容量；
- 续体槽配合同锁复查事件源，**删除了原先 2ms timer 兜底 tick**（`client_session.cpp:928-952`），空闲连接没有定时开销。

**设计意图**：用"单写者 + 有界队列 + 显式唤醒"替代"多写者抢锁 + 定时轮询"，兼顾正确性、吞吐与空闲功耗。

---

## 5. TLS / ACME / OCSP

- `make_ssl_context()`（`server.cpp:8726-8769`）：sslv23 context，禁用 SSLv2/v3，开启 `SSL_MODE_RELEASE_BUFFERS`；
- ALPN 注册（`:8760-8766`）配合 SNI 切换 `SSL_CTX`（`http_domain.cpp:140-195`），并根据**每个域名的 `http2_enable`** 决定返回 "h2" 还是 "http/1.1"（`http_domain.cpp:76-137`）；
- OCSP Stapling：httpwatch 每秒巡检一次，最小间隔 3600s，DER 缓存 `temp/ocsp_<domain>.der` 配合 ETag 条件请求（`http_domain.cpp:308-530`）；
- ACME：启动后 sleep 12s，按站点分批签发 / 续期，剩余有效期 >10 天则跳过（`acme_client.cpp`、`acme_run.cpp`）。

---

## 6. 性能设计要点

1. **连接→ioc 长期绑定**：不发生跨 ioc 迁移，HPACK 表和窗口账只在连接 strand 上写入，消除了锁竞争；
2. **每 ioc 一个 PeerPoolSlot**：`PEER_POOL_MAX=1024`（BENCHMARK 时 8192，`server.h:169-184`），h2 中每条连接再叠加 32 个 peer 热池；
3. **BENCHMARK 快路**：h1 小响应在 4096 字节以内走 `write_some` + `writev` 两段 gather，不拼接合并缓冲（`server.cpp:2966-3015, 3065-3108`）；
4. **静态内容零拷贝**：h2 DATA 载荷用 `string_view` 借用静态缓存正文（`httppeer.h:390-394`）。

---

## 7. 使用者须知

| 场景 | 建议 |
|---|---|
| 写同步 handler | 不要做长时间阻塞（DB 使用同步 API 可以接受，但 sleep / 大循环会占用业务线程） |
| 写协程 handler | 返回 `asio::awaitable<std::string>`，DB 使用 `async_*` 系列 |
| 跨线程推送 | 使用 `client_session::post_write()`，不要直接持有 socket 进行写操作 |
| 前置过滤器 | 使用 `@exit` 提前终止；`mask_code` 要与权限表保持一致 |
| 调并发参数 | `conf/server.conf` 的 `cothreadnum`、`ioc_thread_num`、`per_ioc_thread_num`、`socket_accept_num` |

---

## 8. 一句话总结

HTTP 核心的结构是 **"多 acceptor 抢端口 → 连接绑定 strand → 协议分流后进入同一状态机 → sync/coro 双模派单 → 单写者发送环"**；它的设计意图是**用连接级串行化换取并发正确性，用业务线程池隔离耗时操作**。
