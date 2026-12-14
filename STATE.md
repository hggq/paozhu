# HTTP/2 客户端交接记录

基线为 `aa32bb45`。用户已确认[响应所有权、连接与缓冲预算、重试策略](task-README-before.md)。现有异步入口由 `client::async_send()` 构造请求并分派到明文或 TLS 发送路径。压测程序 `startup/http2_multiclient.cpp` 仅作参考。

Windows 本地依赖放在 `build/h2deps`。依照 [计划](PLAN.md) 分工开发。Windows Release 已通过现有帧和 HPACK 测试、Node 互操作与 Paozhu 明文和 TLS 验证。详见[实测报告、复跑方式与验证范围](tests/http2_client/README.md)。

