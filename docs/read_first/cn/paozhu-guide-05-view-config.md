# 模块 05 — 模板引擎与配置体系

> 主题：HTML 如何变成 C++ 渲染函数、配置如何加载、"热更新"到底是什么
> 前置：`paozhu-guide-01-structure.md`
> 关联：`paozhu-guide-06-longconn.md`

---

## 1. 设计意图

模板和配置都服务于同一个目标：**让 Web 开发者少写 C++ 胶水代码**。

- 模板：用 C++ 片段表达 HTML 里的动态部分，**在编译期翻译成 C++ 函数**，运行时零解释开销；
- 配置：把端口、域名、证书、路径、限流等全部外置到 INI，业务代码不再硬编码。

两者都具有"看起来支持热更新、实际有条件"的特点，需要弄清楚边界。

---

## 2. 模板引擎：编译型，而非解释型

### 2.1 目录角色

| 目录 | 角色 |
|---|---|
| `view/**/*.html` | 模板源文件，人工编写（约 70 个） |
| `viewsrc/view/**/*.cpp` | 由 `view/` 生成的 C++ 渲染函数，编译进主程序 |
| `viewsrc/include/viewsrc.h`、`regviewmethod.hpp` | 生成的函数声明与注册表 |
| `www/default/` | 纯静态资源（HTML/CSS/JS/图片/vue/element UI），服务器直接发送 |

### 2.2 标签语法与数据绑定

核心类：`http::viewtemplate`（`vendor/httpcli/templateparse.hpp:33`）、`http::viewtemplatefile`（`templateparsefile.hpp:33`）。文件头注释明确写道：`Use the <%c and %> tags to include segment of C++ source code`。

| 语法 | 用法 | 位置 |
|---|---|---|
| `<%c ... %>` | 切入 C++ 模式，`%>` 切回文本 | `templateparse.hpp:176-209` |
| 静态文本 | 转义后生成 `echo<<"..."` | `templateparse.hpp:210-239` |
| 数据输出 | `<%c echo<<obj["key"].to_string(); %>` | `view/home/header.html:42` |
| 循环 | `<%c for(...) { %>...<%c } %>` | `view/techempower/fortunes.html:1-5` |
| 子视图 | `include_sub("home/header", obj)` | `view/cms/show.html:14` |
| 自定义头 | 模板中的 `#include xxx` 会被收集 | `templateparse.hpp:324-350` |

生成函数的签名统一为：`std::string f(const struct view_param &vinfo, http::obj_val &obj)`。`view_param` 封装了 `get / post / cookie / session / viewsopath` 五个成员（`viewso_param.h:12-22`）。

### 2.3 生成与编译链路

1. **CLI**：`paozhu_cli view [force]`，`view` 只更新改动过的模板，`force` 则全量重生成（`http_cli.cpp:45-85`）；
2. **增量判定**：`contrasttime("viewsrc/")` 比较 HTML 与已生成的 `.cpp` 文件的 mtime（`templateparse.hpp:42-67`）；
3. **两种产物形态**：
   - **编译进主程序**（默认）：`templatefiletoframe_hcpp()` 生成 `http::view::<命名空间>::<方法>()`（`templateparsefile.hpp:647,831`）；
   - **独立 `.so` 热加载**（`ENABLE_VIEWSO`）：`templatefiletocpp()` 生成带 `PZ_DLL_ALIAS(http::view, view)` 的导出函数（`templateparse.hpp:364,432`），运行时由 `loadviewso()` 按文件名执行 `stat` 检查，随后 `dlopen` 并缓存回调（`loadviewso.cpp:34-105`）；
4. **编译参数**：取自 `conf/gcc.conf`（g++）与 `conf/viewbuild.conf`（`-shared -fPIC -DENABLE_VIEWSO -std=c++20 -lz -lssl -lcrypto -ldl`，`templateparse.hpp:456-572`）。

### 2.4 静态资源服务

- 路径映射：`conf/server.conf:41-46` 的 `wwwpath=./www/default`、`index=index.html`、`viewpath=./view`、`viewsopath=./module/view`；
- 请求处理：由 `http1_static_file_authority()`（`server.cpp:2526`）与 `http2_static_file_authority()`（`:1609`）判定；目录浏览由 `displaydirectory()`（`:1893, 2819`）生成，并受 `directorylist=1` 控制；
- 压缩缓存：提供 `.br/.gzip` 双变体（`server.cpp:631-740`），失败时回落原文（`:935-949`）；
- HTML 缓存：`usehtmlcache=1`、`usehtmlcachetime=3600`；带点 URL 先查磁盘上的文件，未过期则直接发送，过期后才交给同名注册路由重生成（`conf/server.conf:51-53`）。

---

## 3. 配置体系

### 3.1 格式与加载

统一采用 INI 风格：`[section]` + `key=value`，`;`/`#` 为注释，支持引号与逗号分隔列表。服务器配置由 `vendor/httpserver/src/serverconfig.cpp` 的 `load_server_config_files()` 组合读取。

在 `conf/server.conf` 的 `[default]` 中设置全局参数和 `mainhost`。将各域名段（如 `[www.hggq.com]`）放在同目录的 `vhost.conf`，部署时一起复制，修改后重启。旧版单文件配置仍然可用，迁移时请移动整个域名段，避免两个文件重复定义。自定义这两个文件时请使用 LF 换行，CRLF 中的回车符可能被读入域名。

加载路径：`serverconfig::init_path()` → `loadserverglobalconfig()` → `load_server_config_files()`，在启动时调用。`argv[1]` 可传配置文件或目录；未传时按以下探测链查找：`cwd/conf/server.conf` → `/usr/local/etc/paozhu/server.conf` → `/etc/paozhu/conf/server.conf`。

服务器在实际加载的主配置文件旁查找 `vhost.conf`。例如，指定 `/srv/shop/conf/server.conf` 时读取 `/srv/shop/conf/vhost.conf`。文件不存在或为空时沿用主文件的配置。无法读取、在站点文件中写入 `[default]` 或在两个文件中重复定义同一域名都会导致启动失败。

各字段保持原有继承规则。例如，省略 `cors_domain` 时继承默认白名单，写成 `cors_domain =` 时拒绝跨域，`cors_credentials = 0` 则显式禁用跨域凭据。

### 3.2 配置项分类

| 类别 | 关键项（位置） |
|---|---|
| 端口/并发 | `httpport=80`、`httpsport=443`、`bmcport=7755`、`cothreadnum=12`、`ioc_thread_num=8`、`per_ioc_thread_num=1`、`orm_thread_pool_num=4`（`conf/server.conf:3-11`） |
| TLS | `certificate_chain_file`、`private_key_file`、`tmp_dh_file`、`acme_auto`、`ocsp_intv_time`（`:18-24,55-58`） |
| 日志/运维 | `logpath=./log`、`clean_cron=m5t600`、`reboot_cron`、`temp_clean_time=86400`（`:42-48`） |
| 路径 | `modelspath/serverpath/viewpath/viewsopath/controlpath/temppath/wwwpath/pluginspath/libspath`（`:36-46`） |
| 路由 | `rewrite_404`、`method_pre/after`、`static_pre`、`cors_domain`（`:65-70,78-100`） |
| 缓存/会话 | `session_type=1`（内存，0~4）、`static_file_compress_cache`、`usehtmlcache`（`:26-27,51-53`） |
| 数据库 | `conf/orm.conf`：`[default] [docs] [cms] [pg] [lite]`，每节包含 main/second 两组连接池 |
| 其他子系统 | `redis.conf`、`mqtt.conf`、`websockets.conf`、`sockets.conf`（三者 `enable=0` 只在启动时读一次）、`acme.conf`、`oauth.conf`、`github.conf`、`webpay.conf` |

### 3.3 "热更新"的真相

真正动态的是**运行时状态**，不是配置文件：

- 后台 `httpwatch()` 线程（`server.cpp:10489` 起）周期性执行以下操作：线程池调整（`:9663`）、访问/错误日志刷盘（`:9807,9853`）、静态缓存清理（`:10307`）、临时文件回收（`:10218`）、ACME/OCSP、重启阈值检查（`:10464`）。读取的是内存单例 `getserversysconfig()`；
- `controller/src/serverwatch.cpp:708-741` 中的 `frametasks_timeloop` 是任务登记入口，router 按名字查找；
- 代码层的热更新：`.so` 由 `loadviewso()` 按文件存在性重新 `dlopen`；HTML 缓存按 mtime 过期后重生成；模板 CLI 使用 `contrasttime` 做增量编译。

**结论**：修改 `server.conf` 或 `vhost.conf` 必须重启进程；修改模板需要重跑 CLI；只有 `.so` 和 HTML 缓存能在不重启的情况下生效。

---

## 4. 使用者视角

### 编写一个页面

```
1. 写 view/home/my.html，用 <%c %> 嵌入 C++ 表达式
2. bin/paozhu_cli view          # 生成 viewsrc/view/home/my.cpp
3. 在 controller 里 client.view("home/my", obj) 渲染
4. 重新构建（新渲染函数编进主程序）
```

要在不重新编译的情况下更新模板：开启 `ENABLE_VIEWSO`，把模板编译成 `.so` 放到 `module/view/`，运行时按文件存在性重载。

### 修改配置

```
改 conf/server.conf 或 conf/vhost.conf → 重启进程（必须）
改 conf/orm.conf    → 重启进程；若表结构变了还要 paozhu_cli orm <tag>
改 conf/webpay.conf → 由 load_webpay_file() 单独加载（serverconfig.cpp:669-681）
```

---

## 5. 常见陷阱

| 陷阱 | 后果 | 规避 |
|---|---|---|
| 手动修改 `viewsrc/` | 下次运行 `paozhu_cli view` 时被覆盖 | 只修改 `view/*.html` |
| 修改模板后没重跑 CLI | 页面仍是旧内容 | 重跑 `paozhu_cli view [force]` |
| 以为修改 `server.conf` 或 `vhost.conf` 能热生效 | 配置不会更新 | 重启进程 |
| `session_type=2`（Redis）但未开启 `ENABLE_REDIS` | 会话不可用 | 编译开关与配置要保持一致 |
| HTML 缓存时长 1 小时 | 动态页面被缓存后内容陈旧 | 带点 URL 走缓存；动态内容使用不带点的路径或注册路由 |
| 模板中的 `echo<<` 未转义用户输入 | XSS | 使用框架的转义/编码工具 |

---

## 6. 一句话总结

模板模块的结构是 **"HTML 源 → CLI 翻译 → C++ 渲染函数（或 .so）→ 注册表"**；配置模块的结构是 **"INI 源 → 启动一次性加载 → httpwatch 刷新内存状态"**。设计意图都是**把胶水代码外置、把运行时开销前置到构建期**，而"热更新"只在 `.so` 与 HTML 缓存层面成立。
