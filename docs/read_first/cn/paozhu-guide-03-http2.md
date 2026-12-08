# 模块 03 — HTTP/2 自研协议栈

> 主题：帧解析、HPACK、stream 状态机、两级流控、已知边界
> 前置：`paozhu-guide-02-http-core.md`
> 关联：`2026-12-08-paozhu-architecture-analysis.md` 第五章、总览的风险表

---

## 1. 设计意图

paozhu 不使用 nghttp2，而是完全自研 HTTP/2。原因与取舍如下：

- **意图**：交付单可执行文件，实现零运行时依赖；同时针对自身的发送管线做深度优化（零拷贝、批量写出、两级流控）；
- **代价**：协议覆盖面有限（无 push、无 PRIORITY 依赖树），部分 RFC 语义刻意简化，需要依靠大量审计文档与探针来守住正确性。

核心文件：
| 职责 | 文件 |
|---|---|
| 主循环 / 调度 | `vendor/httpserver/src/server.cpp` |
| 帧解析 / HPACK | `vendor/httpserver/src/http2_parse.cpp` |
| 帧结构 / 状态 | `vendor/httpserver/include/http2_{define,frame,flow,huffman}.h` |
| 会话状态 / 发送窗 / hpack 编码器 | `vendor/httpserver/include/client_session.h`、`src/client_session.cpp` |
| 请求对象 / stream 状态 | `vendor/httpserver/include/httppeer.h`、`src/httppeer.cpp` |

---

## 2. 入口与帧解析

### 2.1 三条入口归一

明文直连（h2c priority）、TLS ALPN "h2"、h2c Upgrade 三条路径最终都进入 `client_h2_enter`（`server.cpp:4641-4696`）：

1. `read_at_least(24)` 补齐并校验连接前言；
2. 校验失败时回复 SETTINGS + GOAWAY(PROTOCOL_ERROR)（`server.cpp:4673-4675`）；
3. h2c 升级时，把转换出的首帧追加到缓冲区（`:4681-4691`）；
4. 启动 `ring_client_http2_send_loop`（`:4666`），回复 SETTINGS（`:4693`），进入 `client_http2_loop`。

### 2.2 帧解析主循环

```
client_http2_loop                    server.cpp:4206
  └─ http2parse::process(buf, n)     http2_parse.cpp:6143
       └─ read_pack_data             :5999
            ├─ subpad 严格限 9 字节，防 1 字节/包慢速攻击撑爆缓冲  :6001-6019
            └─ process_pack          :5887（switch 9 种帧型）
                 ├─ DATA 0x00        → readpostdata      :5652
                 ├─ HEADERS 0x01 / CONT 0x09 → readheaders :180
                 └─ PRIORITY/RST/SETTINGS/PING/GOAWAY/WINDOW_UPDATE
```

**TCP 拆包处理**：`process()` 返回"真正消费的字节数"（`:6143-6160`）；出错时解析停在坏帧末尾，主循环只前移 `offsetnum`，同批的后续帧不会丢失；只有整块数据读完，才允许下一轮读取覆盖缓冲区（`:4581-4585`）。这是协议实现正确性的关键细节。

---

## 3. SETTINGS 与 HPACK

### 3.1 SETTINGS 处理（`http2_parse.cpp:3178-3294`）

| 参数 | 处理方式 |
|---|---|
| HEADER_TABLE_SIZE | 只记账；本端编码表取 `min(对端值, 4096)`，防止 4GB 的通告值撑爆内存（`:3224-3225`） |
| ENABLE_PUSH | 校验 ≤1，仅记录不生效（`:3228-3238`） |
| MAX_CONCURRENT_STREAMS | 仅记录；入站并发由本端 `CONST_HTTP2_MAX_STREAMS=2048` 自行管理（`:3240-3247`） |
| INITIAL_WINDOW_SIZE | >2^31-1 报 FLOW_CONTROL_ERROR；成功则以 delta 调整所有流的发送窗（`:3249-3264`） |
| MAX_FRAME_SIZE | 合法区间为 `[16384, 16777215]`，并镜像到 `remote_max_frame_size`，用于发送分片封顶 |

本端发送 SETTINGS（`client_session.cpp:500-512`）时通告 `MAX_CONCURRENT_STREAMS=100` + `INITIAL_WINDOW_SIZE=0xFFFFFF`。

### 3.2 HPACK

- **解码**：`hpack_block_process`（`http2_parse.cpp:488`）处理 5 种表示，分派给 `headertype1/2/3/4`；动态表上限为 4096 字节，按字节逐出（`:2554,2564`）；
- **HEADERS/CONTINUATION 合并**：`readheaders`（`:180-487`）在**首帧**剥离 Pad Length/Priority 前缀与尾部 padding（`:291-307`）——这是历史 D1 缺陷的修复点；
- **trailers**：`is_trailer_block`（`:200-228`）只解 HPACK，不建立请求；
- **编码**：每条连接一个 `hpack_enc`（`client_session.h:368`），出错时按 COMPRESSION_ERROR 走 GOAWAY。

---

## 4. stream 状态机

stream 状态通过五张表维护（`http2_parse.h:423-432`）：`http_data`（在途强引用）、`http_data_weak`（响应期弱索引）、`http_post_data`、`http2_header_recvs`、`stream_list`。

合法性校验（`http2_parse.cpp:194-272`）：id 必须为奇数、`max_client_stream_id` 严格递增、trailers 例外、存活流 ≥2048 时拒绝。通过单个 `header_block_pending` 标志实现 §6.10 的头部块连续性检查（`http2_parse.h:374`）。

回收函数 `cleanup_stream`（`:3568-3653`）统一清理五张表、收/发窗账与待派发队列，并区分"客户端 RST（只关本端发送、不回显）"与"服务端流级错误（挂 RST）"。

Rapid Reset 防护：`rst_stream_count` 计数（`http2_parse.h:383-385`）；另有 `steam_count > 512` 时触发 GOAWAY（`server.cpp:4571-4577`，注意日志文案与阈值不符，属历史遗留）。

---

## 5. 两级流控：本模块最核心的设计

### 5.1 四个窗口

| 方向 | 连接级 | 流级 |
|---|---|---|
| 发送窗 | `client_session::http2_send_window`（初值 65535，`client_session.h:251`） | `httppeer::h2s().send_window`（`httppeer.h:377`） |
| 接收窗 | `http2parse::conn_recv_window_num`（`http2_parse.h:408`） | `h2s().recv_window`（`httppeer.h:415`） |

### 5.2 接收窗：阈值批补，而非逐帧回 WU

`consume_conn_window`（`http2_parse.cpp:3539-3563`）：

1. 首次消费 DATA 时，一次性把连接窗从 65535 提升到 `0xFFFFFF`（增量 16711680，只发一次，防止重复累加顶穿 2^31-1）；
2. 此后扣减时，只有**低于半水位** `CONST_HTTP2_WINDOW_UPDATE_THRESHOLD = 0xFFFFFF/2`，才一次性补回已消费量；
3. 流级同理：`consume_recv_window()` 返回 true 时才调用 `grant_recv_window()`（`httppeer.cpp:2435-2448`）；
4. 产生的 WU 帧进入 `http2_send_control_frame_list`，由发送环与 SETTINGS/PING/RST 一起 gather 进**同一次 `async_write`**（`server.cpp:3462-3576`）。

**设计意图**："攒够一批再发一个 WU"，把控制帧开销和写系统调用次数都压下来。这与"credit 与 wire 解耦"异曲同工——窗口额度是逻辑账，WINDOW_UPDATE 是物理帧，两者不必一一对应。

### 5.3 发送窗：两级 CAS 预留

- `h2_reserve_credit`（`client_session.cpp:989-1031`）：会话级与流级各做一次 CAS，可见额度 = `window - total - reserved`；
- `h2_commit_send_credit`（`:1047-1067`）：先加 `total` 再放 `reserved`，保证 strand 外的池线程不会读到虚增的额度；
- 丢弃帧时走 `h2_refund_session_reserved`（`:1033-1045`）；
- `readwinupdate`（`http2_parse.cpp:3347-3480`）：增量为 0 时报错；陌生流或已关闭流静默丢弃并计数；合法增量经 2^31-1 上溢校验后 CAS 累加，最后调用 `wake_ring_consumer()`；
- 唯一的挂起点 `http2_wait_send_event`（`client_session.cpp:928-952`）：登记续体，并在同一把锁下复查事件源，与生产者的"发布→无条件唤醒"配对。

---

## 6. 发送调度与零拷贝

- `h2_distribute_frames` 按 batch 轮转分配帧数；`ring_client_http2_send_loop`（`server.cpp:3625-3704`）控制帧优先、按 peer 轮转，DATA 按 `remote_max_frame_size` 分片；
- 文件响应通过 `http2_refill_peer_file` 边读边补（`server.cpp:377, 3737-3753`）；
- `h2send_state_t::is_send_type` 三个来源互斥（`src_out / src_content / src_body_ref`，`httppeer.h:382-394`）；静态缓存的正文用 `shared_ptr<const std::string> body_ref` 钉住，可跨发送轮存活，缓存换版不影响在途响应；
- DATA 帧 `h2_make_data_chunk`（`client_session.h:77`）以 `string_view` 作为载荷构建，避免把正文 append 进头串。

---

## 7. 已知边界（使用者必须知晓）

| 边界 | 事实 | 影响 / 决策 |
|---|---|---|
| **无 server push** | 收到 PUSH_PROMISE 时直接返回 `error=40016`（`http2_parse.cpp:5960-5962`）；`ENABLE_PUSH` 只记录 | 主流浏览器已弃用 push，影响有限 |
| **无 PRIORITY 依赖树** | `readpriority`（`:3295-3306`）只解析并记录 | 多流优先级退化，实测影响小 |
| **负窗口语义简化** | SETTINGS 下调初始窗口时，unsigned 值的下限为 0，不追踪负值 | h2spec 6.9.2 #2 一项 FAIL（期望 DATA len:1 实得 2）；触发面极窄，2026-10 定案维持 |
| `header_block_pending` 单标志 | 多流交错 pending 时可能提前断连 | 正常路径零开销的权衡 |
| 日志文案不符 | `steam_count > 512` 触发 GOAWAY 时，日志写的是 "> 2024 stream"（`server.cpp:4571-4576`） | 排查易误导，属历史遗留 |

**审计支撑**：`docx/2026-11-04-paozhu-http2-parse-audit.md` 记录了 PADDED+CONTINUATION HPACK 错位（D1）、trailers 误判（D2）、响应 HEADERS 不按 MAX_FRAME_SIZE 拆分（D3）、31-bit 流 id 误拒（D4）、Huffman 解码失败静默接受（D6）等历史缺陷及其修复；`docx/2026-11-25-h2-send-gap-proa-vs-paozhu.md` 对比了与 hyper/h2 的发送链差距（部分结论描述的是重构前的状态）。

---

## 8. 使用者须知

- **不要假设支持 push**：业务层不能依赖服务端推送，应改用 WebSocket；
- **配置 h2 要按域名**：`conf/server.conf` 的 `[域名]` 段中，由 `http2_enable` 决定该站点是否走 h2；
- **压测 h2 要开 `ENABLE_BENCHMARK`**：否则默认限流会生效，导致数据失真；
- **排查流控问题**：先看 `conn_recv_window_num` / `h2_send_window` 与 `winupdate_dropped` 计数，再查 10s 停等超时 `CONST_HTTP2_WINDOW_STALL_TIMEOUT`。

---

## 9. 一句话总结

HTTP/2 模块的结构是 **"三入口归一 → 帧解析（严格拆包）→ stream 五表状态机 → 两级流控 CAS → 控制帧合写发送"**；设计意图是**用逻辑额度与物理帧解耦、用阈值批补与合写降低开销**，代价是存在明确且已文档化的协议边界。
