# Module 02 — HTTP Core and Concurrency Model

> Topic: How requests are received, scheduled, routed, and written back
> Prerequisites: `paozhu-guide-01-structure.md`
> Related: `paozhu-guide-03-http2.md` (h2 details), `paozhu-guide-06-longconn.md` (long-connection writes)

---

## 1. Design Intent

The HTTP core resolves three tensions:

1. **High concurrency vs. limited threads** → multiple `io_context`s + coroutines, with each connection bound to a `strand`;
2. **Unpredictable business latency vs. non-blocking network** → sync handlers are dispatched to a business thread pool, async handlers are awaited in place;
3. **Multiple protocols coexisting vs. write races** → each connection has only one writer coroutine, all protocol data passes through a single send ring.

These three points define the entire module's structure.

---

## 2. Concurrency Skeleton: Four Layers

| Layer | Implementation | Key Location |
|---|---|---|
| **Accept layer** | Each thread runs an independent `io_context(1)` + `work_guard`. Multiple acceptors compete for the same port via `SO_REUSEPORT`, then RR-select the target ioc | `server.cpp:9065-9211, 8712-8717, 8834-8838` |
| **I/O coroutine layer** | `io_contexts` pool. Count is jointly bounded by `available_cpu_count()` (respects cgroup affinity) and `cothreadnum/ioc_threadnum`. Each ioc runs `per_ioc_thread_num` run threads | `server.cpp:11578-11683` |
| **Sync business layer** | `ThreadPool clientrunpool{available_cpu_count()+2}`, dynamically expands via `addthread(3)` based on queue backlog | `server.h:523`, `server.cpp:9663-9678` |
| **Auxiliary threads** | `httpwatch` (high-priority periodic patrol), `ratelimiter`, `websocket_loop` | `server.cpp:11694-11714` |

### Connection-Strand Strong Binding

Each TCP connection corresponds to one `client_session`. At construction, it creates `strand_(asio::make_strand(io_context))` (`client_session.cpp:61`). A connection belongs to exactly one ioc from creation to close. All its coroutines (including all HTTP/2 streams) are spawned on this strand.

**This is the single most important design decision**: HPACK encoding tables, flow-control window accounting, and session state are only read/written on the connection strand — naturally serialized, no locking needed. Cross-ioc data (such as messages pushed from other threads) is dispatched to the connection's send ring via `post_write()`.

### Sync/Coro Dual Dispatch

`router::co_resolve()` (`router.h:70-80`, `src/router.cpp:774`) auto-selects the path based on the handler's return type:

- Returns `std::string` → dispatched to `clientrunpool`, then switched back to the original ioc's strand via `asio::dispatch(handler_ptr->get_executor(), ...)` on completion;
- Returns `asio::awaitable<std::string>` → `co_await` in place on the current strand.

**Design intent**: Let sync code and coroutine code coexist in the same project. Business migration doesn't require a full rewrite at once.

---

## 3. Full Lifecycle of a Request

### 3.1 accept → session

```
start_accept_pool(socket_accept_num)     server.cpp:9065
  ├─ One io_context(1) per accept thread
  ├─ setupAcceptor(): IPv4/IPv6 (v6_only false) + reuse_address + no_delay
  │                   + SO_REUSEPORT + bind + listen      :8677-8724
  └─ co_spawn acceptHttpLoop / acceptHttpsLoop            :9204-9211
       ├─ pick_session_io_context() fetch_add for RR      :8834-8838
       ├─ new client_session(session_ioc, slot)           :8858 / 8974
       └─ co_spawn(strand_, acceptDispatch(...))
```

Accept overload protection: throttles pass rate 20/s → 5/s based on load interpolation (`server.cpp:8468-8500`); storm backoff 10/20/30s (`:8871-8888`).

### 3.2 Protocol Detection

```
TLS:   sslhandshake() → SSL_get0_alpn_selected() == "h2" → httpv=2
       server.cpp:7674, 7706-7716
Plaintext:  read_at_least(6) → checkhttp2()                    server.cpp:3223-3257
       "PRI * " → h2c(2) | "rpc " → 7 | "tcp " → 8 | 0x10 → MQTT(9) | other → HTTP/1.1(1)
```

All three h2 entry paths (plaintext direct / ALPN h2 / h2c upgrade) eventually converge into `client_h2_enter` (`server.cpp:4641-4696`). They verify the 24-byte connection preface, then share the same state machine.

### 3.3 HTTP/1.1 Branch

```
client_http1_loop                          server.cpp:3916
  ├─ In-loop direct read socket/ssl → _cache_data (8 KB)  :3946-4009
  ├─ httpparse::process()                     http_parse.cpp:4567
  │    ├─ read_http_header_block              :2059
  │    ├─ read_http_post_block / chunked      :3928 / 4308
  │    └─ getfinish()                         :4676
  ├─ 100-Continue / 405 / 501 / 400           :4011-4041
  ├─ h2c upgrade → make_h2c_header + 101      :4051-4080
  ├─ WebSocket upgrade → client_websocket_loop :4088-4115
  ├─ hook_host_http1 / CORS                   :4083 / 4145-4148
  ├─ co_await http1loop → co_resolve           :2908
  ├─ async_send_writer(head, body)             :3112
  └─ memmove residual bytes / keepalive        :4167-4184
```

**Buffer details**: `_cache_data` is a fixed 8 KB (`clientdatacache.h:13`). Each round starts reading from offset 0 and overwrites. Unconsumed tail bytes must be `memmove`d to the head, otherwise the next pipelined request in the same packet will be lost.

### 3.4 Routing and Pre-Filters

The route registry is generated from `//@urlpath` into `common/autocontrolmethod.hpp`, then registered via `reg_raw()` (`httppeer.h:531-567`). Site isolation is implemented via a slot mechanism in `router_init_sites()`: slots are assigned by `alias_domain` (falls back to `mainhost`); slot 0 is always the global fallback (`httppeer.cpp:82-118`).

Pre-filter convention: return `"@exit"` to block the request, return `"@ok"` to let it pass. Control code constants are defined at `httppeer.h:575-579`. The RBAC hook only runs when `mask_code != 0`, and must match `sysperms.maskcode`, otherwise 403 is returned.

---

## 4. Single Writer + Send Ring: Unified Write Hub

**Each connection has exactly one socket writer coroutine**:

| Protocol | Write Path |
|---|---|
| HTTP/1 | Request coroutine calls `async_send_writer` (gathers two buffers into one write) |
| HTTP/2 | Dedicated `ring_client_http2_send_loop` (`server.cpp:3447`) |
| WebSocket / MQTT / raw Socket | Share `ring_client_send_loop` (`server.cpp:3273`), dispatched across threads via `post_write()` |

`post_write()` (`client_session.cpp:2103-2159`) is the critical hub:

- First accumulates `bytes` via CAS, then performs close recheck, `push_locked`, and `wake_ring_consumer`. All three steps are completed inside the `send_mutex` critical section, closing the "check-empty → suspend / enqueue → check-flag" lost-wakeup window;
- Backpressure is controlled by `SEND_RING_BYTE_LIMIT = 1 MB` (`client_session.h:82`). Overflows increment `send_ring_overflow_count`;
- `bytes` is decremented **on ring dequeue** (not after write completes), to avoid slow-client writes from permanently holding quota;
- When an idle connection's buffer exceeds `SEND_BUF_RELEASE_LIMIT = 64 KB`, capacity is released via swap;
- Continuation slot paired with lock-rechecked event source, **the original 2ms timer fallback tick has been removed** (`client_session.cpp:928-952`). Idle connections have zero timer overhead.

**Design intent**: Replace "multi-writer lock contention + periodic polling" with "single writer + bounded queue + explicit wakeup" — balancing correctness, throughput, and idle power consumption.

---

## 5. TLS / ACME / OCSP

- `make_ssl_context()` (`server.cpp:8726-8769`): sslv23 context, disables SSLv2/v3, enables `SSL_MODE_RELEASE_BUFFERS`;
- ALPN registration (`:8760-8766`) paired with SNI switching `SSL_CTX` (`http_domain.cpp:140-195`), decides whether to return "h2" or "http/1.1" based on **per-domain `http2_enable`** (`http_domain.cpp:76-137`);
- OCSP Stapling: `httpwatch` patrols once per second, minimum interval 3600s. DER cache `temp/ocsp_<domain>.der` paired with ETag conditional requests (`http_domain.cpp:308-530`);
- ACME: sleeps 12s after startup, issues / renews per-site in batches. Skips if remaining validity >10 days (`acme_client.cpp`, `acme_run.cpp`).

---

## 6. Performance Design Points

1. **Long-term connection→ioc binding**: No cross-ioc migration. HPACK tables and window accounting are only written on the connection strand, eliminating lock contention;
2. **One PeerPoolSlot per ioc**: `PEER_POOL_MAX=1024` (8192 in BENCHMARK mode, `server.h:169-184`). Each h2 connection additionally stacks a 32-peer hot pool;
3. **BENCHMARK fast path**: h1 small responses under 4096 bytes use two-stage gather (`write_some` + `writev`), no buffer merging (`server.cpp:2966-3015, 3065-3108`);
4. **Zero-copy for static content**: h2 DATA payload uses `string_view` to borrow static cache body (`httppeer.h:390-394`).

---

## 7. User Notes

| Scenario | Recommendation |
|---|---|
| Writing sync handlers | Don't do long blocking (sync DB APIs are acceptable, but `sleep` or large loops occupy business threads) |
| Writing coroutine handlers | Return `asio::awaitable<std::string>`, use `async_*` family for DB |
| Cross-thread push | Use `client_session::post_write()`. Don't hold the socket directly for writes |
| Pre-filter | Use `@exit` to terminate early; `mask_code` must stay consistent with permissions table |
| Tuning concurrency | `cothreadnum`, `ioc_thread_num`, `per_ioc_thread_num`, `socket_accept_num` in `conf/server.conf` |

---

## 8. One-Sentence Summary

The HTTP core's structure is **"multi-acceptor port contention → connection binds strand → protocol dispatch into shared state machine → sync/coro dual dispatch → single-writer send ring"**; its design intent is **to exchange connection-level serialization for concurrency correctness, and isolate latency-sensitive operations via a business thread pool**.
