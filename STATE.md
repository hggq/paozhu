# HTTP/2 客户端交接记录

## TLS ALPN 集成

本轮基线为 `5cdb5af9`。异步路径已有 TLS ALPN 与 HTTP/2 收发，同步 HTTPS 路径仅使用 HTTP/1.1。用户确认同步和异步都要覆盖。当前工作按[计划](PLAN.md)分工，验证范围见[协作约定](task-README-before.md)。下方数据来自本轮变更前的测试。

### 本轮实测（Windows MSVC Release，ebea555c）

- 重编客户端及使用其头文件的目标后，通过 `http2_client_driver` 构建。旧缓存中有不同尺寸的 `http::client` 实例，ASan 报告分配 2736 字节、释放 2728 字节。复用旧构建目录时应同时重编引用方。
- `http2_client_driver.exe live` 指定 Git for Windows 的 CA 包后，同步和异步 GET `https://www.paozhu.net/` 均得到 ALPN `h2`、HTTP/2、状态 200 和 21537 字节的 HTML。
- `node tests/http2_client/run.mjs bin/http2_client_driver.exe 8 4096` 全部通过。自动协商场景的三次调用共用到三条 TCP 连接和三次 TLS 握手。明确选择 HTTP/1.1 和未选 ALPN 的回退场景都通过。修复独立连接关闭时的重置后，HTTP/1.1、独立 HTTP/2、共享 HTTP/2 均为冷启动 8/8、稳定阶段 4096/4096，共享模式稳定阶段新增连接和 TLS 握手均为零。

- 服务端已发送 GOAWAY 时，修正关闭逻辑后再次运行完整脚本，未再出现两次各约 30 秒的退出等待。

## 统一客户端实测结果（本轮变更前）

Windows MSVC Release 已重新构建，客户端指南中的 C++ 示例通过 `/c` 编译，CTest 的 `http2_h` 测试通过 2/2。`node tests/http2_client/run.mjs bin/http2_client_driver.exe 8 4096` 通过全部场景，包括帧级流控实验。

| 实测场景 | 服务端观察 |
|---|---|
| 显式 HTTPS | 1 条 TCP 连接、1 次 TLS 握手，9 条流使用 1 至 17 的奇数流号，峰值并发为 2。收到 RST_STREAM（CANCEL，错误码 8）后，流号 15 恢复发送，GOAWAY 场景使用流号 17 |
| 显式 h2c | 1 条 TCP 连接、0 次 TLS 握手，流号为 1、3、5 |
| HTTP/1.1、HTTP/2 独立建连及自动池 | 每种模式冷启动成功 8/8，稳定阶段成功 4096/4096。自动池稳定阶段新增 TCP 连接和 TLS 握手均为 0 |

测试中，重置后立即发起新流曾触发 Node 错误码 11。服务端在收到重置流的关闭事件后发送 SSE 通知，测试据此发起后续请求。客户端没有为此增加重试。

## 项目基线

基线为 `aa32bb45`。用户已确认[响应所有权、连接与缓冲预算、重试策略](task-README-before.md)。现有异步入口由 `client::async_send()` 构造请求并分派到明文或 TLS 发送路径。压测程序 `startup/http2_multiclient.cpp` 仅作参考。

Windows 本地依赖放在 `build/h2deps`。依照 [计划](PLAN.md) 分工开发。Windows Release 已通过现有帧和 HPACK 测试、Node 互操作与 Paozhu 明文和 TLS 验证。详见[实测报告、复跑方式与验证范围](tests/http2_client/README.md)。

