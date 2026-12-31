# HTTP/2 客户端实测

## 复跑

使用仓库的 CMake 依赖，开启 ENABLE_TESTS。Windows 还需开启 ENABLE_VCPKG，设置 vcpkg 工具链，并将运行时 DLL、openssl 和 Node 放入 PATH。以下命令使用单配置 Release 生成器，工作目录为仓库根目录。

```sh
cmake --build build/h2win --target http2_client_driver test_http2_headers_split test_http2_hpack_encoder
ctest --test-dir build/h2win -R http2_h --output-on-failure
node tests/http2_client/run.mjs bin/http2_client_driver.exe 8 4096
```

脚本在 build 下生成临时证书，使用本机 Node HTTP/2 和 HTTPS 服务端，结束后删除证书。每个模式在独立进程中使用一个 io_context 线程，请求相同的 /bench/{序号}，服务端返回请求路径。首批 8 个请求完成后才开始稳态统计。HTTP/1.1 使用 Connection: close，独立 HTTP/2 每请求建连。该对照不能代表已有 HTTP/1.1 长连接池的负载。

Paozhu 自测使用空的 build/h2run 工作目录，conf/ 仅需复制 server.conf、dh4096.pem 并放入本地证书和密钥。不要复制依赖外部数据库的 orm.conf。配置 httpport=18480、httpsport=18443、mainhost=localhost、certificate_chain_file=localhost.pem、private_key_file=localhost.key、ip6_listen_enable=0、http2_enable=1。证书需包含 DNS:localhost。进入 build/h2run 执行以下命令，在另一终端同目录运行驱动。

```sh
../../bin/paozhu.exe conf/server.conf
../../bin/http2_client_driver.exe paozhu http://127.0.0.1:18480 conf/localhost.pem 8 8
../../bin/http2_client_driver.exe paozhu https://localhost:18443 conf/localhost.pem 8 8
```

## 公网互操作

在仓库根目录执行 `bin/http2_client_driver.exe live`。驱动使用 OpenSSL 默认信任路径，也可以执行 `bin/http2_client_driver.exe live ca.pem` 指定 CA 证书包。同步和异步入口各向 https://www.paozhu.net/ 发送一次默认策略的 GET，打印 TLS 选择的 ALPN、实际使用的 HTTP 版本、状态码、正文长度和前 120 字节。两次请求都需满足协议与 ALPN 一致、状态码 200 且正文非空。无 ALPN 时预期 HTTP/1.1。公网测试独立运行，本地脚本无需联网。

## 协议断言

`auto`、`fallback`、`noalpn` 分别覆盖服务端选择 h2、选择 http/1.1 和未选择 ALPN。同步入口分别直接发送和先建连再发送，异步入口同时覆盖协议策略与连接复用。服务端统计 TCP 连接和请求，检查没有额外探测连接或请求。

`fallback` 使用支持 ALPNCallback 的 Node.js（建议 22 或更高版本），直接记录客户端声明的协议顺序。服务端只接受 HTTP/1.1。脚本对照实际请求数与 TCP 连接数，检查强制 HTTP/2 的失败和显式连接回落后的握手复用。

`clear` 使用明文 h2c，`pinned` 让服务端在客户端优先声明 HTTP/1.1 时选择 h2，`dropped` 强制 TLS HTTP/2。三个模式均限定两条并发流，服务端收到两个请求后才乱序回包。三个独立请求必须在同一 TCP 连接完成，状态码、请求头、响应头及正文逐一匹配。日志中的 routes 记录每个路径对应的 [连接编号, 流编号]。

`pinned` 还会暂停 512 KiB 文件上传直到收到小请求，并核对完整的 multipart 文件内容。随后两条流占满名额，第三条请求在排队时超时，服务端不得收到该路径。取消其中一条活动流必须产生 CANCEL 复位，释放的名额允许新请求进入，另一条流继续完成。GOAWAY 或异常断线后继续提交请求必须失败，服务端不得看到新连接。

`frames` 使用独立 TCP 服务端控制 HTTP/2 帧序列，验证流和连接的窗口更新、动态 SETTINGS 及并发上传调度。

## 既有基准结果

Windows x64、i7-13645HX、MSVC 14.52 Release、OpenSSL 3.5.10、Node 26.13.1。本机回环单次测量，时间单位为毫秒。每行按阶段报告新建 TCP 连接和 TLS 握手，内存为客户端进程截至阶段结束的峰值工作集。CPU 是客户端进程内核和用户时间之和，短阶段读数 0 表示未跨越计时粒度。

| 模式 | 阶段 | 成功/请求 | 请求/秒 | p50 | p95 | p99 | CPU | 峰值字节 | 新 TCP/TLS |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| HTTP/1.1 | 冷 | 8/8 | 597.49 | 8.576 | 12.162 | 12.162 | 0 | 16039936 | 8/8 |
| HTTP/1.1 | 稳态 | 4096/4096 | 1154.69 | 6.840 | 7.853 | 8.581 | 3484.38 | 16736256 | 4096/4096 |
| 独立 HTTP/2 | 冷 | 8/8 | 648.64 | 11.944 | 12.056 | 12.056 | 15.625 | 16416768 | 8/8 |
| 独立 HTTP/2 | 稳态 | 4096/4096 | 1143.87 | 6.876 | 8.853 | 10.266 | 3437.50 | 17420288 | 4096/4096 |
| 共享 HTTP/2 | 冷 | 8/8 | 1161.42 | 6.638 | 6.845 | 6.845 | 0 | 15040512 | 1/1 |
| 共享 HTTP/2 | 稳态 | 4096/4096 | 39826.70 | 0.173 | 0.312 | 0.416 | 93.75 | 15335424 | 0/0 |

共享模式稳态沿用首批唯一一条物理连接。Node 观测到两个入口依次复用流 1、3 至 17。并发上限为 2 时，8 个请求使用两条连接，每连接最多 2 个活动流。乱序回包、65535 字节和 256 KiB 上传回显、分段 SSE、响应上限、复位、拒绝后重试、取消、超时、GOAWAY、断线恢复及 ALPN 回落均通过。Paozhu 的 h2c、TLS 各 8 个请求均返回预期的 Hello, World!。该配置下用 IP 代替 localhost 发起 TLS 握手失败。现有 headers_split、hpack_encoder 两项测试通过。

各驱动完成请求后调用 close_idle，io_context 自然退出。取消、超时后同一物理连接仍可用。峰值工作集和进程退出不能证明无泄漏。本轮未使用内存或线程消毒器，未覆盖多线程竞争、执行上下文中途销毁、流 ID 耗尽、文件落盘、慢消费者长时间施压、Linux 或 macOS。
