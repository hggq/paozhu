# Paozhu 原生 HTTP/2 客户端

## 选择入口

| 入口 | HTTPS | 明文 HTTP | 结果 |
|---|---|---|---|
| `http::client::async_send()` | ALPN 协商 h2 或 HTTP/1.1 | 默认 HTTP/1.1 | 读 `ec`、`error_msg` 和 `page` |
| `http::http2client` | 要求协商出 h2 | 直接发 HTTP/2 连接前言，要求服务端支持明文 HTTP/2 | 返回持有数据的 `http2response` |

同步 `client::send()` 保持 HTTP/1.1。每个正在执行的请求使用一个独立实例。两个入口都能在同一 Asio 执行上下文中复用连接，无须自行保存连接或把可变的请求对象放进全局变量。

下面两个协程可直接在 Paozhu 的异步控制器中调用。请先判断传输错误，再判断 HTTP 状态码。服务器返回 404 时仍可能收到完整的响应。

```cpp
#include "http2client.h"

asio::awaitable<std::string> fetch_text(std::string url)
{
    http::client c;
    c.get(url);
    c.timeout(10);
    co_await c.async_send();
    if (c.ec)
        throw asio::system_error(c.ec);
    if (c.page.code != 200)
        throw std::runtime_error(std::to_string(c.page.code));
    co_return std::move(c.page.content);
}

asio::awaitable<http::http2response> fetch_json(std::string url, std::stop_token stop)
{
    http::http2client h;
    auto &c = h.request();
    c.set_header("Accept", "application/json");
    c.http2_stop = stop;
    c.timeout(10);
    co_return co_await h.get(url);
}
```

`fetch_json` 返回后仍可使用响应的 `ec`、`error_msg`、`status`、`headers`、`body`、`cookie`、`json` 和 `file`。独立入口把结果从请求对象移入响应对象。后续读取应以返回值为准。调用方可用 `std::stop_source` 提供令牌，通过 `request_stop()` 取消该次请求。

### 表单、上传和下载

`request()` 返回原有的 `http::client &`。调用 `post_json`、`add_post`、`add_file` 或 `set_cookie` 配置请求后，用外层对象的 `async_send()` 要求 HTTP/2。

```cpp
asio::awaitable<http::http2response> upload(std::string url, std::string filename)
{
    http::http2client h;
    h.request().post(url).add_file("file", std::move(filename));
    co_return co_await h.async_send();
}
```

上传期间保持文件可读。二进制响应按 MIME 类型写入临时文件，可事先设置 `request().temppath`，完成后读取 `response.file.tempfile`。缺少类型的响应按文本处理。下载大文件时请让服务端明确返回二进制类型。

SSE 沿用 `async_on_sse_event` 或 `on_sse_event`，事件包含 `data:` 前缀。回调中如需长期保存事件，请复制字符串。使用栈上的 `client` 时，HTTP/2 回调的第二个参数可以为空。独立入口内部持有共享指针。慢回调应异步等待，避免阻塞同源 strand。取消时，正在执行的异步消费必须先退出，因此回调中等待的操作也应支持取消。

## 连接与资源预算

以下字段在 `client` 上设置，独立入口通过 `request()` 设置。

| 字段 | 默认值 | 含义 |
|---|---|---|
| `http1_only` | false | 统一入口仅使用 HTTP/1.1 |
| `http2_only` | false | 要求 HTTP/2，独立入口发送时开启 |
| `http2_independent` | false | 单独建连，可用于测量连接建立成本 |
| `http2_max_connections` | 2 | 每个池键可接收新流的连接预算 |
| `http2_max_streams` | 100 | 单连接准入上限，同时受对端 SETTINGS 限制 |
| `http2_max_buffer` | 16 MiB | 单流缓冲正文或单个 SSE 事件的上限 |
| `http2_retry` | true | 仅在明确未处理且可重放时重试一次 |

同一执行上下文内，主机、端口、TLS 模式、CA 和客户端证书及密钥路径、连接与流上限、空闲策略共同区分连接池。HTTPS 使用 OpenSSL 信任路径，必要时将 `load_verify_file` 指向可信 CA 的 PEM 文件。不同策略会建立不同的池。每源两条连接的默认值按池键计算，退役中的连接可继续完成旧流。应用还需限制同时发起的请求数，单流缓冲预算无法限制整个进程的内存。

短命程序中，空闲连接的异步读和回收定时器可能让 `io.run()` 在最后一次请求后继续等待 30 秒。包含 `http2_pool.h`，在全部请求结束后调用 `http::h2::close_idle(io);`，让该上下文异步关闭空闲连接，再等待 `run()` 返回。

## 从请求到协程恢复

1. [业务入口](../vendor/httpserver/src/httpclient.cpp) 用既有请求构造逻辑处理参数、Cookie 和上传内容。HTTP/2 适配层将请求转换为伪头字段、普通字段和按需读取的正文。HTTPS 协商出 HTTP/1.1 时，统一入口使用已经握手的 TLS 流继续发送。
2. [连接池](../vendor/httpserver/src/http2_pool.cpp) 在执行上下文内定位源，由 `co_spawn` 把调度工作交给该源的 strand。首次连接等待首个 SETTINGS，并发请求排队共享这次建连。优先填满已有连接，饱和后按预算扩容，其余请求按先后顺序等待。空闲回收默认等待 30 秒。
3. [连接](../vendor/httpserver/src/http2_connection.cpp) 为每个请求分配单调递增的奇数流号。流从待发送进入等待响应头、接收正文和接收完成，错误进入失败状态。上传进度独立记录，以便处理服务端提前响应。连接拥有流表和两个独立的 HPACK 状态，读循环按流号分发。写入串行执行，按实际发送顺序编码请求头，同一头块的 CONTINUATION 连续发送。
4. 每条流独立消费数据。连接和流的初始接收窗口均为 65,535 字节，按半窗累计更新。连接在接收数据后归还额度，流在应用消费完成后归还额度。这样慢流的积压受自身窗口限制，其他流仍可前进。流量窗口与应用累积正文的缓冲上限分别生效。
5. 超时、取消或断线时，连接结束受影响的流，等待正在消费的回调退出，再交付请求结果。`co_spawn` 将业务协程恢复到调用方的执行器。客户端销毁后，池仍可复用有效连接。停止 `io_context` 会暂停完成处理，需 `restart()` 后再 `run()` 才能交付剩余结果。直接析构上下文只能清理挂起操作。

收到 GOAWAY 或用尽流号时，连接停止准入。GOAWAY 最后接受的流号以外的请求、收到 REFUSED_STREAM 的请求可以判定为未处理，仍须满足可重放条件。普通断线、超时或业务错误不能证明请求未执行。遇到这类失败，调用方应先确认业务结果再决定是否重新提交。

## 协议共享与调度取舍

[公共协议代码](../vendor/httpserver/include/http2_wire.h) 处理帧头、网络字节序、SETTINGS 范围、窗口增长及 HPACK 整数。客户端与[服务端解析器](../vendor/httpserver/src/http2_parse.cpp) 共用这些算法，以及现有 HPACK 表结构、字段编码和 Huffman 实现。每个角色各自管理连接状态、头字段语义和错误处置。客户端协议层无需构造服务端的 `httppeer` 或 `client_session`。压测程序 `startup/http2_multiclient.cpp` 仍独立运行。

客户端每方向的 HPACK 动态表预算为 4096 字节。`authorization`、`proxy-authorization`、`cookie` 和 `set-cookie` 使用从不索引的编码。响应的压缩头块及解码后字段列表各限 64 KiB，超限终止连接。调整正文缓冲上限不会扩大这两项限制。

有序流表既能按流号开启请求，又能从上轮游标的后一条流继续轮转，代价是查找需要对数时间。每轮每个上传流最多发送一帧 16 KiB 数据，并受连接和流的剩余窗口约束。较大的对端帧上限允许发送更大帧，但会让其他上传流等待更久。

[原型实验](../tests/h2_experiments/) 用于比较局部实现选择。[互操作与性能工具](../tests/http2_client/) 对比 HTTP/1.1、HTTP/2 独立建连和共享连接。评估复用效果时同时查看服务端观察到的连接数、握手数、成功率和延迟，区分冷启动与稳定运行。
