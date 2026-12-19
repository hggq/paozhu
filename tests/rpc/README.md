# RPC 连接复用：回归与基准

同一个 `rpc_client` 可交替调用同步 `send()` 和协程 `co_await async_send()`，无需预先建连。**同一实例只串行使用**：调用结束前保持对象和请求缓冲区有效，不改写请求。先取走响应，再用 `reset()` 清除参数、类型、正文和响应；它保留目标、连接、回调和超时配置。

同源（协议、主机、端口相同）时可以换路径复用连接。只有收齐完整响应且帧边界明确时才复用；裸读写后再发整帧会另建连接。超时、断连或响应边界不明时，客户端关闭连接，**不自动重放请求**。调用失败不代表服务端未执行。

## 隔离构建（Windows x64）

在仓库根目录打开 Visual Studio **x64 Developer PowerShell**，使用支持 C++20 的 MSVC、Git for Windows（含 Git Bash）、CMake ≥ 3.21、Ninja 和 pixi。以下命令在同一会话执行。首次安装 Python、psutil ≥ 6、OpenSSL 3（含命令行工具）、zlib 和 Brotli：

```powershell
$b = 'build/rpc/repro'
pixi init "$b/env" --channel conda-forge
pixi add --manifest-path "$b/env/pixi.toml" 'python=3.12' 'psutil>=6' 'openssl=3' zlib brotli libbrotlicommon libbrotlienc libbrotlidec
$prefix = (Resolve-Path "$b/env/.pixi/envs/default").Path
$env:Path = "$prefix;$prefix\Library\bin;$env:Path"
```

`prepare.py` 在 `build/` 下的新目录归档 `HEAD`，默认叠加当前工作区的 RPC 源码。脚本只在副本中裁剪示例、加入回显路由并解压仓库的 `asio.zip`；构建时 `paozhu_pre` 也只在副本中生成控制器头和路由。**不要在工作树运行 `mini_project.sh` 或手改生成文件。**

```powershell
function Build-Rpc($v) {
    $src = (Resolve-Path "$b/src-$v").Path
    cmake -S tests/rpc -B "$b/$v" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DPAOZHU_ROOT=$src" "-DCMAKE_PREFIX_PATH=$prefix/Library"
    if ($LASTEXITCODE) { throw "配置 $v 失败" }
    cmake --build "$b/$v" @args
    if ($LASTEXITCODE) { throw "构建 $v 失败" }
}
python tests/rpc/prepare.py "$b/src-new"
if ($LASTEXITCODE) { throw '准备新版源码失败' }
Build-Rpc new
```

修改 RPC 源码后，用 `python tests/rpc/prepare.py "$b/src-new" --refresh` 更新副本，再执行 `cmake --build "$b/new"`。

## 回归检查

`rpc_views` 独立检查请求视图。`run.py` 在临时目录配置动态端口、临时 CA 和证书，启动 `startup/main_docker.cpp` 构建的真实服务，结束后清理。`http` 和 `https` 分别选择明文 TCP 和 TLS，传输的都是炮竹二进制 RPC。**服务默认监听所有接口**，请在隔离主机或限制入站访问的防火墙后运行。

```powershell
& "$b/new/rpc_views.exe"
if ($LASTEXITCODE) { throw 'rpc_views 失败' }
python -B tests/rpc/run.py --server "$b/new/rpc_server.exe" --checks "$b/new/rpc_checks.exe"
if ($LASTEXITCODE) { throw 'rpc_checks 失败' }
```

`--checks` 始终检查明文和 TLS，覆盖分片与多帧、定长与分块响应、空及二进制正文、显式建连、同步与协程共用连接、跨路由状态隔离、空闲句柄回收及重连。另用明文代理延迟、丢弃或改写真实响应，检查故障后换连接且不重放。

## 回显基准

```powershell
python -B tests/rpc/run.py --server "$b/new/rpc_server.exe" --bench "$b/new/rpc_bench.exe" --modes 'fresh,async,reuse,async-reuse' --out "$b/new.jsonl"
if ($LASTEXITCODE) { throw '新版基准失败' }
```

默认只跑 `fresh`（同步）和 `async`（协程），每次新建客户端。上例额外跑 `reuse` 和 `async-reuse`，每个 worker 串行复用自己的客户端。每次调用都通过 `/rpc_bench_echo` 核对完成状态、状态码、类型、请求 ID、对端端口、长度和全部正文，空正文也校验 ID。

默认参数为 `--protocols http,https --sizes 64,16384,131072 --workers 1,4 --count 256 --warmup 32 --repeat 1`。每种组合新起客户端进程，`cold` 为每个 worker 首次调用，不含服务启动；随后所有 worker 合计预热 32 次（校验但不输出），再合计测量 256 次（`steady`）。`--timeout` 限制单次进程运行时间，不是 RPC 读超时。`--out` 必填，会覆盖同名 JSONL；失败返回非零，不要用残缺结果做对照。

**Windows 端口压力：** 默认一轮的两种逐次重连模式合计新建 6972 条连接，另需为探测、复用和其他进程留出余量。用 `netsh int ipv4 show dynamicport tcp` 查看动态端口范围，用 `@(Get-NetTCPConnection -State TimeWait).Count` 观察积压（记录数不等于已占用的不同端口数）。逐组运行，等积压回落再开始下一组；端口不足时减小 `--count`、`--warmup` 或缩小矩阵。`--repeat` 不会自动等待端口释放。

### 可选：上游旧版对照

本地 Git 历史需包含以下上游提交。`--ref` 只取该提交的框架源码，不叠加工作区修改；两组使用相同的测量工具和回显路由。不要对旧版副本执行 `--refresh`。旧版只测逐次新建，和新版同名模式对比：

```powershell
python tests/rpc/prepare.py "$b/src-old" --ref bbe40894a1d58ef7947acca0bee297e956aac0eb
if ($LASTEXITCODE) { throw '准备旧版源码失败' }
Build-Rpc old --target rpc_server rpc_bench
python -B tests/rpc/run.py --server "$b/old/rpc_server.exe" --bench "$b/old/rpc_bench.exe" --out "$b/old.jsonl"
if ($LASTEXITCODE) { throw '旧版基准失败' }
```

跨版本互通可分别替换 `--server` 或 `--bench` 的版本目录，并更换 `--out` 文件名。只测内存响应解析可运行 `& "$b/new/rpc_bench.exe" parse 131072 6000`（正文字节数、次数；正文不超过 16 MiB），不含网络。`proto-new`、`proto-reuse`、`proto-gather` 使用独立同步收发逻辑，分段计时仅供原型间比较，不代表公开 API 的内部耗时。

## 读取 JSONL

比较相同协议、主机、正文大小、worker 数和阶段的记录。先看 `errors` 和 `error_rate`；失败不重试，也不计入成功样本。

| 指标 | 统计范围与限制 |
| --- | --- |
| `rps`、`p50_us`、`p95_us`、`p99_us` | 有效吞吐为 `ok × 1000 / wall_ms`。延迟只统计成功调用，含准备客户端、复制正文、校验和按模式释放，不含生成 ID 和填充测试正文。 |
| `cpu_ms`、`server_cpu_ms` | 两进程各自的用户态与内核态 CPU 增量。Windows 计时有量化，短阶段读数为零不代表没有消耗。 |
| `client_rss_peak_bytes`、`server_rss_peak_bytes` | 阶段边界及等待结果期间约每 10 ms 采样的 RSS 最大值，含已有驻留内存，可能漏掉短峰值。 |
| `allocs`、`alloc_bytes` | 客户端工作线程的 C++ `new` / `new[]` 次数及请求字节总和，含驱动和校验，不含直接 `malloc`、其他线程或服务端，不是存活堆大小。 |
| `connections`、`server_established_after` | 前者为成功响应中不同 `x-port` 数，端口复用时不等于累计建连次数；后者是阶段结束时服务端的已建立连接数，不是峰值。 |
