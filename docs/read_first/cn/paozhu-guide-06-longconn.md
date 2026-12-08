# 模块 06 — 长连接协议族（WebSocket / MQTT / Socket / Redis）

> 主题：多种长连接如何共享同一条 client_session 生命线与统一写出口
> 前置：`paozhu-guide-02-http-core.md`（单写者 + 发送环一节）
> 关联：`paozhu-guide-05-view-config.md`（配置文件）

---

## 1. 设计意图

paozhu 把 WebSocket、MQTT、原生 TCP Socket 和 Redis pub/sub 都纳入同一套连接生命周期管理：

- **入站**：通过首包嗅探分流到各自的循环，但共享 `client_session`、strand 与发送环；
- **出站**：统一由 `client_context` 驱动重连协程，业务只需实现回调头；
- **写出**：全部收敛到 `post_write()`，不各自持有 socket 写。

这样一来，协议差异只存在于帧构造/解析层，连接管理、背压、优雅停机则只实现一次。

---

## 2. 目录与职责

| 目录 | 职责 | 可手改？ |
|---|---|---|
| `websockets/` | WS 业务对象（如 `loopwebsockets*.hpp`）+ 出站客户端（`echo_ws_client*.hpp`，继承 `ws_subpub_client`） | ✅ 示例，脚手架保留 `arena_ws_echo.hpp` |
| `mqtt/` | MQTT **出站** broker 客户端示例（同步/协程双版） | ✅ 示例 |
| `sockets/` | 原生 TCP 出站长连接客户端示例（同步/协程双版） | ✅ 示例 |
| `redis/` | Redis pub/sub **示例头文件**（两个） | ✅ 示例 |
| `vendor/pzredis/` | 真正的 Redis 客户端库（`redis_client.h`、`redis_conn.h`、`redis_pool.h`、`redis_pubsub.h`、`redis_subpub.h`） | ❌ 框架 |
| `vendor/httpserver/src/ws_*.cpp`、`mqtt_*.cpp` | 协议帧解析与状态机实现 | ❌ 框架 |
| `common/*_regmethod.hpp` | 长连接业务注册表（同步/协程双线程模型） | ✅ 注册 |

**注意**：`redis/ mqtt/ sockets/ websockets/` 是仅包含头文件的示例目录，唯一使用者是 `common/` 下的注册表；CMake 只把它们当作 include 目录，不产出目标文件。

---

## 3. 入站分流

首包嗅探（`server.cpp:3223-3257`，见模块 02）：

| 首包特征 | 类型值 | 处理循环 |
|---|---|---|
| `"rpc "` | 7 | RPC |
| `"tcp "` | 8 | `client_tcp_loop`（`server.cpp:5691`） |
| `0x10` | 9 (MQTT) | `client_mqtt_loop`（`server.cpp:6141`） |
| WebSocket Upgrade | — | `client_http1_loop` 内检测（`server.cpp:4088-4115`）→ `client_websocket_loop`（`:4850`） |

**MQTT server 只支持 MQTT 5.0**：非 `("MQTT",5)` 的 CONNECT 回 0x84。这是明确的能力边界。

### 3.1 WebSocket 细节

- 入站升级校验在 `client_http1_loop`（`server.cpp:4088-4115`）；
- 帧写出经 `ws_conn.cpp:15` 的 `session.post_write(frame)`；
- 入站背压 `ws_wait_ingress_low_water`（`server.cpp:4771-4838`）采用高低水位控制；
- 全局分发由 `websocket_loop` 每秒 tick 兜底唤醒。

### 3.2 MQTT 细节

- 帧编解码：`mqtt_frame`（纯 MQTT5）+ `mqtt_framing.h` 三态拆帧；
- 会话状态机：`mqtt_session`（单连接）；broker：`mqtt_broker`（weak_ptr 订阅 + retained + client_id 索引）；业务钩子：`mqtt_api`；
- 全局分发协程 `mqtt_send_loop`（`server.cpp:6542`）扫会话 FIFO 回灌发送环；`mqtt_session::flush_pending`（`src/mqtt_session.cpp:367`）；
- 配额口径：入站暂存/retained 用 `mqtt_publish_info::accounted_bytes()`（topic+payload+props），出站用 `mqtt_inflight_bytes()`；
- 订阅上限：每会话 256、总计 100000；
- `on_auth` 基类默认 deny，业务必须显式返回 true；
- 仍待完善：Will Message 未实现、无独立 mqtt 端口开关，`unsubscribe_all` 末尾的 `prune()` 为 O(全表)。

---

## 4. 出站客户端：统一由 client_context 驱动

在 `httpserver::run()` 中，框架按配置文件的 `enable` 软开关（`:11450-11461`）spawn 常驻重连协程（`server.cpp:11716-11794`）：

- Redis 订阅 / WebSocket / 原生 Socket / MQTT 四类客户端；
- 配置文件按 `server.conf` 所在目录推导（`conf/redis.conf`、`conf/websockets.conf`、`conf/sockets.conf`、`conf/mqtt.conf`）；
- **这些 `enable` 只在启动时读一次，改后需重启**；
- 业务通过继承 `*subpub_client` 并实现回调头（如 `echo_subscriber.hpp`、`echo_ws_client.hpp`）接入，注册到 `common/*_regmethod.hpp`。

**`client_context` 单例必须在创建任何 acceptor/worker 线程之前，用真正的 io_context 构造**（`server.cpp:11470-11474`），否则出站客户端会永久绑定空 ioc 并崩溃——这是启动顺序中最容易踩的坑。

---

## 5. 统一写出口：post_write()

所有长连接写出都走 `client_session::post_write()`（`client_session.cpp:2103-2159`）：

- 跨线程数据进入本连接的发送环，不阻塞调用方；
- 与 HTTP/2 共享同一个 32 槽发送环（`send_ring_queue.h:29-52`）和 1MB 字节闸（`client_session.h:82`）；
- WebSocket/MQTT/Socket 共用消费者 `ring_client_send_loop`（`server.cpp:3273`），HTTP/2 用专属 `ring_client_http2_send_loop`（`:3447`）。

**设计意图**：跨协议复用背压、唤醒、优雅停机逻辑。协议实现者只需构造帧并调用 `post_write()`，不必直接操作 socket。

---

## 6. 使用者视角

### 接入一个 WebSocket 服务端

```
1. 在 websockets/ 下实现业务对象头，处理连接建立/消息/关闭
2. 在 common/websockets_method_reg.hpp 注册
3. conf/websockets.conf 配 enable 等参数
4. 客户端以 HTTP Upgrade 请求接入，框架自动分流到 client_websocket_loop
```

### 接入一个出站 MQTT 客户端

```
1. 在 mqtt/ 下继承 mqtt_subpub_client，实现 on_message 等回调
2. 在 common/mqtt_client_regmethod.hpp 注册
3. conf/mqtt.conf 设 enable=1 与 broker 地址
4. 重启进程（enable 只在启动时读）
```

### 发送帧

统一用 `session.post_write(frame)` 或所属客户端的发送 API；不要直接操作 socket 写，避免破坏单写者约束。

---

## 7. 已知边界

| 模块 | 边界 |
|---|---|
| MQTT | 只支持 5.0；Will Message 未实现；无独立 enable 端口开关；`unsubscribe_all` 末尾 O(全表) prune |
| 全部长连接 | `enable` 开关只在启动时读取，改配置需重启 |
| 出站客户端 | 必须先构造 client_context 单例，否则绑定空 ioc 崩溃 |
| 发送环 | 1MB 字节闸；溢出计入 `send_ring_overflow_count`，需监控 |

---

## 8. 一句话总结

长连接模块的结构是 **"首包嗅探分流 → 各协议独立状态机 → 共享 client_session/strand → 统一 post_write 发送环 → client_context 驱动出站重连"**；设计意图是**让协议差异只留在帧层，连接管理与背压只实现一次**。
