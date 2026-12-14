# 原生 HTTP/2 客户端实施计划

统一客户端与显式连接已完成，实测结果见[交接记录](STATE.md)。

各项遵循 [项目指南](AGENTS.md) 与 [协作约定](task-README-before.md)。依赖项完成后集成，独立工作并行。

1. 主代理追踪客户端、服务端和压测程序的调用链，确认协议、资源与重试策略。环境代理准备工作区依赖。
2. codec 从现有协议实现抽取无 I/O 的公共算法，单独提交重构，再补客户端编解码。
3. experiments 在 `tests/h2_experiments` 做同负载原型对照。tests_agent 在 `tests/http2_client` 准备独立服务端、Paozhu 互操作与三种模式的测量工具。
4. connection 管理单连接收发和流状态。pool 管理建连、准入、取消及重试。api 接入 `client` 和 `http2client`。docs 记录边界、用法与限制。
5. 集成后由主代理指定一人验证。记录实际连接与握手数、成功率、吞吐、尾延迟、CPU 和内存，区分冷启动与稳定阶段。单独说明无法执行的项目。
