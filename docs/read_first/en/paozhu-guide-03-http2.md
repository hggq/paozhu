# Module 03 — Custom-Built HTTP/2 Protocol Stack

> Topic: Frame parsing, HPACK, stream state machine, two-level flow control, known boundaries
> Prerequisites: `paozhu-guide-02-http-core.md`
> Related: Chapter 5 of `2026-12-08-paozhu-architecture-analysis.md`, risk table in the overview

---

## 1. Design Intent

Paozhu does not use nghttp2 — it implements HTTP/2 entirely from scratch. The rationale and tradeoffs:

- **Intent**: deliver a single executable with zero runtime dependencies; simultaneously deep-optimize the send pipeline (zero-copy, batched writes, two-level flow control);
- **Cost**: limited protocol coverage (no push, no PRIORITY dependency tree), some RFC semantics deliberately simplified. Correctness relies on extensive audit documents and probes.

Core files:

| Responsibility | File |
|---|---|
| Main loop / scheduling | `vendor/httpserver/src/server.cpp` |
| Frame parsing / HPACK | `vendor/httpserver/src/http2_parse.cpp` |
| Frame structures / state | `vendor/httpserver/include/http2_{define,frame,flow,huffman}.h` |
| Session state / send window / HPACK encoder | `vendor/httpserver/include/client_session.h`, `src/client_session.cpp` |
| Request object / stream state | `vendor/httpserver/include/httppeer.h`, `src/httppeer.cpp` |

---

## 2. Entry Points and Frame Parsing

### 2.1 Three Entries Unified

All three paths — plaintext direct (h2c priority), TLS ALPN "h2", and h2c Upgrade — eventually converge into `client_h2_enter` (`server.cpp:4641-4696`):

1. `read_at_least(24)` to fill and verify the connection preface;
2. On validation failure, reply SETTINGS + GOAWAY(PROTOCOL_ERROR) (`server.cpp:4673-4675`);
3. For h2c upgrade, append the converted first frame to the buffer (`:4681-4691`);
4. Start `ring_client_http2_send_loop` (`:4666`), reply SETTINGS (`:4693`), enter `client_http2_loop`.

### 2.2 Main Frame Parsing Loop

```
client_http2_loop                    server.cpp:4206
  └─ http2parse::process(buf, n)     http2_parse.cpp:6143
       └─ read_pack_data             :5999
            ├─ subpad strictly limited to 9 bytes — defends against 1-byte-per-packet slow attacks blowing up buffers  :6001-6019
            └─ process_pack          :5887 (switch on 9 frame types)
                 ├─ DATA 0x00        → readpostdata      :5652
                 ├─ HEADERS 0x01 / CONT 0x09 → readheaders :180
                 └─ PRIORITY / RST / SETTINGS / PING / GOAWAY / WINDOW_UPDATE
```

**TCP reassembly handling**: `process()` returns "the number of bytes actually consumed" (`:6143-6160`). On error, parsing stops at the bad frame's end. The main loop only advances by `offsetnum`, so subsequent frames in the same batch are not lost. Only when the entire data block is consumed does the next read get to overwrite the buffer (`:4581-4585`). This is a critical correctness detail for the protocol implementation.

---

## 3. SETTINGS and HPACK

### 3.1 SETTINGS Processing (`http2_parse.cpp:3178-3294`)

| Parameter | Handling |
|---|---|
| HEADER_TABLE_SIZE | Only recorded locally; our encoder table takes `min(peer_value, 4096)` to prevent 4 GB advertisements from blowing up memory (`:3224-3225`) |
| ENABLE_PUSH | Validated ≤1, recorded only — not acted upon (`:3228-3238`) |
| MAX_CONCURRENT_STREAMS | Recorded only; inbound concurrency managed by our own `CONST_HTTP2_MAX_STREAMS=2048` (`:3240-3247`) |
| INITIAL_WINDOW_SIZE | >2^31-1 → FLOW_CONTROL_ERROR; on success, adjusts send windows of all streams by delta (`:3249-3264`) |
| MAX_FRAME_SIZE | Legal range `[16384, 16777215]`; mirrored to `remote_max_frame_size` to cap outgoing frame splits |

When sending SETTINGS (`client_session.cpp:500-512`), we advertise `MAX_CONCURRENT_STREAMS=100` + `INITIAL_WINDOW_SIZE=0xFFFFFF`.

### 3.2 HPACK

- **Decoding**: `hpack_block_process` (`http2_parse.cpp:488`) handles five representations, dispatches to `headertype1/2/3/4`; dynamic table upper bound is 4096 bytes, evicted by bytes (`:2554,2564`);
- **HEADERS/CONTINUATION merging**: `readheaders` (`:180-487`) strips Pad Length / Priority prefix and trailing padding on the **first frame** (`:291-307`) — this is the fix point for historical D1 defect;
- **Trailers**: `is_trailer_block` (`:200-228`) only decodes HPACK, does not create a request;
- **Encoding**: one `hpack_enc` per connection (`client_session.h:368`). On error, GOAWAY with COMPRESSION_ERROR.

---

## 4. Stream State Machine

Stream state is maintained across five tables (`http2_parse.h:423-432`): `http_data` (in-flight strong reference), `http_data_weak` (response-phase weak index), `http_post_data`, `http2_header_recvs`, `stream_list`.

Validity checks (`http2_parse.cpp:194-272`): IDs must be odd, `max_client_stream_id` strictly monotonic, trailers are an exception, reject when live streams ≥2048. The single `header_block_pending` flag implements the §6.10 header-block continuity check (`http2_parse.h:374`).

Cleanup function `cleanup_stream` (`:3568-3653`) uniformly cleans the five tables, send/recv window accounting, and pending dispatch queues. It distinguishes "client RST (only closes our send side, no echo)" from "server stream-level error (attach RST)".

Rapid Reset protection: `rst_stream_count` (`http2_parse.h:383-385`); additionally, `steam_count > 512` triggers GOAWAY (`server.cpp:4571-4577` — note the log message does not match the threshold, this is historical).

---

## 5. Two-Level Flow Control: The Module's Core Design

### 5.1 Four Windows

| Direction | Connection Level | Stream Level |
|---|---|---|
| Send Window | `client_session::http2_send_window` (initial 65535, `client_session.h:251`) | `httppeer::h2s().send_window` (`httppeer.h:377`) |
| Recv Window | `http2parse::conn_recv_window_num` (`http2_parse.h:408`) | `h2s().recv_window` (`httppeer.h:415`) |

### 5.2 Recv Window: Threshold-Based Batch Replenishment, Not Per-Frame WU

`consume_conn_window` (`http2_parse.cpp:3539-3563`):

1. On first DATA consumption, boost connection window from 65535 to `0xFFFFFF` in one shot (delta 16711680, sent only once, to prevent accumulated overflow past 2^31-1);
2. After that, when decrementing, only when it drops **below the half-watermark** `CONST_HTTP2_WINDOW_UPDATE_THRESHOLD = 0xFFFFFF/2`, replenish the consumed amount at once;
3. Same pattern for stream-level: `consume_recv_window()` returns true before calling `grant_recv_window()` (`httppeer.cpp:2435-2448`);
4. The generated WU frames enter `http2_send_control_frame_list`, gathered with SETTINGS/PING/RST into **the same `async_write`** (`server.cpp:3462-3576`).

**Design intent**: "Accumulate a batch before sending one WU" — drives down control-frame overhead and write syscall count. This mirrors the idea of "decoupling credit from wire": window quota is logical accounting, WINDOW_UPDATE is the physical frame, they don't need to be one-to-one.

### 5.3 Send Window: Two-Level CAS Reservation

- `h2_reserve_credit` (`client_session.cpp:989-1031`): one CAS each at session and stream level. Available quota = `window - total - reserved`;
- `h2_commit_send_credit` (`:1047-1067`): first increment `total`, then release `reserved`. Ensures pool threads outside the strand don't see inflated quota;
- On frame drop, uses `h2_refund_session_reserved` (`:1033-1045`);
- `readwinupdate` (`http2_parse.cpp:3347-3480`): zero delta → error; unknown or closed streams silently dropped and counted; legal delta, after 2^31-1 overflow validation, accumulated via CAS, finally calls `wake_ring_consumer()`;
- The only suspension point `http2_wait_send_event` (`client_session.cpp:928-952`): registers continuation and rechecks event source under the same lock, paired with producer's "publish → unconditional wake".

---

## 6. Send Scheduling and Zero-Copy

- `h2_distribute_frames` distributes frame counts per batch round-robin; `ring_client_http2_send_loop` (`server.cpp:3625-3704`) controls frame priority, round-robins per peer, splits DATA by `remote_max_frame_size`;
- File responses are read-and-refilled via `http2_refill_peer_file` (`server.cpp:377, 3737-3753`);
- `h2send_state_t::is_send_type` three sources are mutually exclusive (`src_out / src_content / src_body_ref`, `httppeer.h:382-394`); static-cache bodies are pinned with `shared_ptr<const std::string> body_ref`, surviving across send rounds — cache replacement doesn't affect in-flight responses;
- DATA frame `h2_make_data_chunk` (`client_session.h:77`) builds payload from `string_view`, avoiding body append into header buffer.

---

## 7. Known Boundaries (Users Must Know)

| Boundary | Fact | Impact / Decision |
|---|---|---|
| **No server push** | On PUSH_PROMISE, directly returns `error=40016` (`http2_parse.cpp:5960-5962`); `ENABLE_PUSH` only recorded | Mainstream browsers have deprecated push, limited impact |
| **No PRIORITY dependency tree** | `readpriority` (`:3295-3306`) only parses and records | Multi-stream priority degraded, measured impact is small |
| **Negative window semantics simplified** | When SETTINGS lowers initial window, unsigned lower bound is 0, negative values not tracked | h2spec 6.9.2 #2 one FAIL (expected DATA len:1 got 2); extremely narrow trigger surface; decision made in Oct 2026 to keep as-is |
| `header_block_pending` single flag | Possible premature disconnect when multiple streams interleave pending | Tradeoff for zero overhead on normal path |
| Log text mismatch | When `steam_count > 512` triggers GOAWAY, log says "> 2024 stream" (`server.cpp:4571-4576`) | Misleading for troubleshooting, historical leftover |

**Audit support**: `docx/2026-11-04-paozhu-http2-parse-audit.md` records historical defects and fixes: PADDED+CONTINUATION HPACK misalignment (D1), trailer misidentification (D2), response HEADERS not split by MAX_FRAME_SIZE (D3), 31-bit stream id false rejection (D4), Huffman decode failure silently accepted (D6), etc. `docx/2026-11-25-h2-send-gap-proa-vs-paozhu.md` compares send pipeline gaps with hyper/h2 (some conclusions describe state before refactoring).

---

## 8. User Notes

- **Don't assume push is supported**: Business layer cannot rely on server push, use WebSocket instead;
- **Configure h2 per domain**: In `[domain]` sections of `conf/server.conf`, `http2_enable` decides whether that site uses h2;
- **Enable `ENABLE_BENCHMARK` for h2 pressure tests**: Otherwise default rate limiting kicks in, distorting results;
- **Troubleshooting flow control issues**: First check `conn_recv_window_num` / `h2_send_window` and `winupdate_dropped` counts, then check the 10s stall timeout `CONST_HTTP2_WINDOW_STALL_TIMEOUT`.

---

## 9. One-Sentence Summary

The HTTP/2 module's structure is **"three entries unified → frame parsing (strict reassembly) → five-table stream state machine → two-level flow control CAS → control-frame coalesced write"**; its design intent is **to decouple logical quota from physical frames, and reduce overhead via threshold batch replenishment and coalesced writes**, at the cost of having explicit, well-documented protocol boundaries.
