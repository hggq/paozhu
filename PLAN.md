# 原生 HTTP/2 客户端实施计划

## 同步与异步 HTTPS 自动协商

各项遵循 [项目指南](AGENTS.md)、[协作约定](task-README-before.md) 和用户指定的 TLS ALPN 需求。前四项按文件分工并行，接口统一后集成。

1. client 在 `httpclient.h/.cpp` 让同步 HTTPS 建连和发送复用异步协议选择逻辑，公开 ALPN 结果并保留实际协议查询接口。
2. pool 在 `http2_pool` 的 TLS 握手成功后立即读取 ALPN，将连接的选择传给使用它的请求，区分未协商和明确选择 HTTP/1.1。
3. tests 在 `tests/http2_client` 覆盖本地协议选择、回退和复用，并提供指定站点的同步和异步互操作测试。
4. docs 更新协作记录和 [客户端指南](docs/http2_client.md)，列明两个查询接口在不同连接上的返回值。
5. 集成后由 verifier 统一构建并运行本地和真实站点测试，分别报告 ALPN、实际协议、响应和未完成的验证。

## 已完成的统一客户端与显式连接

实测结果见[交接记录](STATE.md)。

各项遵循 [项目指南](AGENTS.md) 与 [协作约定](task-README-before.md)。依赖项完成后集成，独立工作并行。

1. 主代理追踪客户端、服务端和压测程序的调用链，确认协议、资源与重试策略。环境代理准备工作区依赖。
2. codec 从现有协议实现抽取无 I/O 的公共算法，单独提交重构，再补客户端编解码。
3. experiments 在 `tests/h2_experiments` 做同负载原型对照。tests_agent 在 `tests/http2_client` 准备独立服务端、Paozhu 互操作与三种模式的测量工具。
4. connection 管理单连接收发和流状态。pool 管理建连、准入、取消及重试。api 接入 `client` 和 `http2client`。docs 记录边界、用法与限制。
5. 集成后由主代理指定一人验证。记录实际连接与握手数、成功率、吞吐、尾延迟、CPU 和内存，区分冷启动与稳定阶段。单独说明无法执行的项目。
