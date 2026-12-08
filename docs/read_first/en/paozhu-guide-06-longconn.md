# Module 06 — Long-Connection Protocol Family (WebSocket / MQTT / Socket / Redis)

> Topic: How multiple long connections share the same `client_session` lifecycle and unified write exit
> Prerequisites: `paozhu-guide-02-http-core.md` (single writer + send ring section)
> Related: `paozhu-guide-05-view-config.md` (configuration files)

---

## 1. Design Intent

Paozhu unifies WebSocket, MQTT, raw TCP Socket, and Redis pub/sub under the same connection lifecycle management:

- **Inbound**: sniff and dispatch to respective loops via first packet, but share `client_session`, strand, and send ring;
- **Outbound**: unified reconnection coroutine driven by `client_context`. Business code only needs to implement callback headers;
- **Write-back**: all converge into `post_write()`, no protocol holds socket writes on its own.

This way, protocol differences only live at frame construction/parsing layer. Connection management, backpressure, and graceful shutdown are implemented exactly once.

---

## 2. Directories and Responsibilities

| Directory | Responsibility | Editable? |
|---|---|---|
| `websockets/` | WS business objects (e.g. `loopwebsockets*.hpp`) + outbound clients (`echo_ws_client*.hpp`, inherits `ws_subpub_client`) | ✅ Examples; scaffold keeps `arena_ws_echo.hpp` |
| `mqtt/` | MQTT **outbound** broker client example (sync + coroutine versions) | ✅ Examples |
| `sockets/` | Raw TCP outbound long-connection client example (sync + coroutine versions) | ✅ Examples |
| `redis/` | Redis pub/sub **example headers** (two) | ✅ Examples |
| `vendor/pzredis/` | Real Redis client library (`redis_client.h`, `redis_conn.h`, `redis_pool.h`, `redis_pubsub.h`, `redis_subpub.h`) | ❌ Framework |
| `vendor/httpserver/src/ws_*.cpp`, `mqtt_*.cpp` | Protocol frame parsing and state-machine implementations | ❌ Framework |
| `common/*_regmethod.hpp` | Long-connection business registries (sync / coroutine dual-thread model) | ✅ Registration |

**Note**: `redis/ mqtt/ sockets/ websockets/` are header-only example directories. The sole consumer is the registry under `common/`. CMake treats them only as include directories — no object files produced.

---

## 3. Inbound Dispatch

First-packet sniffing (`server.cpp:3223-3257`, see Module 02):

| First Packet Signature | Type Value | Processing Loop |
|---|---|---|
| `"rpc "` | 7 | RPC |
| `"tcp "` | 8 | `client_tcp_loop` (`server.cpp:5691`) |
| `0x10` | 9 (MQTT) | `client_mqtt_loop` (`server.cpp:6141`) |
| WebSocket Upgrade | — | Detected inside `client_http1_loop` (`server.cpp:4088-4115`) → `client_websocket_loop` (`:4850`) |

**MQTT server only supports MQTT 5.0**: CONNECT not matching `("MQTT",5)` returns 0x84. This is an explicit capability boundary.

### 3.1 WebSocket Details

- Inbound upgrade verification in `client_http1_loop` (`server.cpp:4088-4115`);
- Frame writes go through `session.post_write(frame)` in `ws_conn.cpp:15`;
- Inbound backpressure `ws_wait_ingress_low_water` (`server.cpp:4771-4838`) uses high/low watermark control;
- Global dispatch is guarded by `websocket_loop` ticking once per second as a fallback wakeup.

### 3.2 MQTT Details

- Frame codec: `mqtt_frame` (pure MQTT 5) + `mqtt_framing.h` three-state frame splitting;
- Session state machine: `mqtt_session` (single connection); broker: `mqtt_broker` (weak_ptr subscription + retained + client_id index); business hook: `mqtt_api`;
- Global dispatch coroutine `mqtt_send_loop` (`server.cpp:6542`) scans session FIFO to feed back into the send ring; `mqtt_session::flush_pending` (`src/mqtt_session.cpp:367`);
- Quota accounting: inbound staging/retained uses `mqtt_publish_info::accounted_bytes()` (topic + payload + props), outbound uses `mqtt_inflight_bytes()`;
- Subscription limit: 256 per session, 100000 total;
- `on_auth` base class defaults to deny — business must explicitly return true;
- Still incomplete: Will Message not implemented, no independent mqtt port switch, `prune()` at end of `unsubscribe_all` is O(entire table).

---

## 4. Outbound Clients: Unified by `client_context`

Inside `httpserver::run()`, the framework spawns resident reconnection coroutines based on the `enable` soft switch in config (`:11450-11461`, `server.cpp:11716-11794`):

- Four client types: Redis subscribe / WebSocket / raw Socket / MQTT;
- Config files derived from the directory where `server.conf` resides (`conf/redis.conf`, `conf/websockets.conf`, `conf/sockets.conf`, `conf/mqtt.conf`);
- **These `enable` switches are only read once at startup. Changes require restart**;
- Business code connects by inheriting `*subpub_client`, implementing callback headers (e.g. `echo_subscriber.hpp`, `echo_ws_client.hpp`), and registering in `common/*_regmethod.hpp`.

**The `client_context` singleton must be constructed with a real `io_context` before any acceptor / worker thread is created** (`server.cpp:11470-11474`). Otherwise outbound clients permanently bind to an empty ioc and crash — this is the easiest pitfall in the startup sequence.

---

## 5. Unified Write Exit: `post_write()`

All long-connection writes go through `client_session::post_write()` (`client_session.cpp:2103-2159`):

- Cross-thread data enters this connection's send ring, does not block the caller;
- Shares the same 32-slot send ring (`send_ring_queue.h:29-52`) and 1 MB byte gate (`client_session.h:82`) with HTTP/2;
- WebSocket/MQTT/Socket share consumer `ring_client_send_loop` (`server.cpp:3273`). HTTP/2 uses dedicated `ring_client_http2_send_loop` (`:3447`).

**Design intent**: Reuse backpressure, wakeup, and graceful-shutdown logic across protocols. Protocol implementers only need to construct frames and call `post_write()` — no direct socket manipulation.

---

## 6. User Perspective

### Integrating a WebSocket Server Endpoint

```
1. Implement business object header under websockets/, handle connection establish / message / close
2. Register in common/websockets_method_reg.hpp
3. Configure enable and params in conf/websockets.conf
4. Client connects with HTTP Upgrade request; framework auto-dispatches to client_websocket_loop
```

### Integrating an Outbound MQTT Client

```
1. Inherit mqtt_subpub_client under mqtt/, implement on_message and other callbacks
2. Register in common/mqtt_client_regmethod.hpp
3. Set enable=1 and broker address in conf/mqtt.conf
4. Restart process (enable only read at startup)
```

### Sending Frames

Unified approach: `session.post_write(frame)` or the owning client's send API. Never directly manipulate socket writes — avoid breaking the single-writer constraint.

---

## 7. Known Boundaries

| Module | Boundary |
|---|---|
| MQTT | Only supports 5.0; Will Message not implemented; no independent enable port switch; O(entire table) prune at end of `unsubscribe_all` |
| All long connections | `enable` switch only read at startup; config changes require restart |
| Outbound clients | Must construct client_context singleton first, otherwise binds empty ioc → crash |
| Send ring | 1 MB byte gate; overflows counted in `send_ring_overflow_count`, needs monitoring |

---

## 8. One-Sentence Summary

The long-connection module's structure is **"first-packet sniff dispatch → per-protocol independent state machine → shared client_session/strand → unified post_write send ring → client_context drives outbound reconnect"**; its design intent is **to keep protocol differences at frame level, and implement connection management and backpressure exactly once**.
