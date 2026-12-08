# 模块 04 — ORM 与数据层

> 主题：三层代码生成、自研数据库协议、事务、连接池、进程内缓存
> 前置：`paozhu-guide-01-structure.md`（构建期生成一节）
> 关联：`2026-12-08-paozhu-architecture-analysis.md` 第六章

---

## 1. 设计意图

ORM 要同时满足三件事：

1. **编译期元信息**：用 `constexpr` 的列枚举/meta 替代运行时反射，让 DSL 与 SQL 拼接零开销；
2. **一份 API、三种方言**：MySQL/PostgreSQL/SQLite 的生成代码 API 相同，方言差异仅体现在模板的私有助手中；
3. **生产级连接管理**：连接池按 ioc 分槽，读写角色分离，事务连接不可误还池。

实现方式是将"元信息 + 操作模板"整体生成为 C++ 源码，业务只需维护 DDL 和薄模型壳。

---

## 2. 三层结构：schema → orm → models

| 目录 | 角色 | 可手改？ |
|---|---|---|
| `schema/{tag}/tables/*.sql` | DDL 声明源 + **外键关系唯一事实源** + DB 不可达时的离线回退源 | ✅ 手工维护 |
| `orm/{tag}/include/{table}_base.h` | 编译期元信息：`cols` 枚举、`meta`、`dirty_bits`、`constexpr` 列名/类型/索引数组、`findcolpos()`、`getPK/setPK` | ❌ 自动生成 |
| `orm/{tag}/include/{table}_opsql.h` | 方言模板的完整副本：CRTP 类体、逐字段 DSL（`eqXxx/nqXxx/btXxx/likeXxx`）、SQL 构造、fetch/save/update | ❌ 自动生成 |
| `orm/{tag}/{table}_opsql.cpp` | **仅外键表**：`oneXxx/manyXxx` 的显式模板特化，必须参与链接 | ❌ 自动生成 |
| `models/{tag}/ModelName.h/.cpp` | CRTP 薄绑定层 `Fortune : fortune_opsql<Fortune, fortune_base>`，构造时将 `mod=this` 传回模板 | ✅ 生成后不覆盖，可扩展 |

统一入口 `orm/orm.h` 聚合所有 tag，业务只需 `#include "orm.h"`。

### 2.1 生成流程（`vendor/httpcli/modelfun.hpp:9657-11001`）

```
paozhu_cli orm <tag>
  ├─ 读 conf/orm.conf 的 [tag]                      :9729-9789
  ├─ 连真实 DB 读元数据；失败回退 parse_*_ddl        :9854-9944
  ├─ 无论 DB 是否可达，都加载 schema 外键信息        :9946-9956
  ├─ build_dbtag_foreign_map() 建 outgoing/incoming  :9169-9199
  └─ 按表循环：
       ├─ 模板整文件读入 + 占位符替换                 :1843-1952
       ├─ 写 *_opsql.h / *_base.h                    :2463
       ├─ 写 models/（文件存在则跳过）                :2910-2944
       └─ 有外键则写 *_opsql.cpp                     :9417-9499
```

**模板不参与编译**：`vendor/httpserver/include/{mysql,sqlite,postgresql}orm.hpp` 只是文本模板。修改模板后，必须对每个 tag 重跑 `paozhu_cli orm <tag>`，否则会静默使用旧行为。

---

## 3. 运行时结构

| 文件 | 职责 |
|---|---|
| `vendor/httpserver/include/orm_common.h` | 公共类型：`DB_TYPE`、`wq` 操作符、`Base<T>` 反射基类、`ORM_NAMES`、`orm_conn_t`、`exec_cache_key` |
| `vendor/httpserver/include/orm_query.h` | `orm::db_conn`：原生 SQL、预编译语句、事务 API |
| `vendor/httpserver/include/orm_conn_pool.h` | 连接池：按 tag、按 ioc 分槽，读写角色分离 |
| `vendor/httpserver/include/orm_cache.hpp` | 进程内查询结果缓存 |
| `vendor/httpserver/src/{mysql,pg,sqlite}_conn.cpp` | 三个 wire protocol 驱动（**全自研，无第三方客户端库**） |

### 3.1 三种条件写法（等价）

三种写法分别是列名字符串、类型安全的 `cols` 枚举、生成的逐字段 DSL（`eqName("admin")`）；最终都会进入 `wheresql`，`pre_op` 用 0/1/2 区分首项、AND 与 OR。

**危险点**：不存在 `where("isopen=1")` 单参数重载——它会把 `op_type` 写成 `wq::qb` 而被静默丢弃，可能把 `update/remove` 扩大成全表语句（`AGENTS_CN.md:839-844`）。`commit_update()/commit_remove()` 在 `wheresql` 为空时回退主键，两者都没有时则拒绝生成。

### 3.2 脏更新与 save 语义

- `std::bitset<N> dirty_bits`：只有生成的 setter 会标脏；`update_dirty()` 在无脏列时，文本路径返回 0，预编译路径置 `iserror` 并返回 `(unsigned)-1`；
- `save()` 是开关而非总是 INSERT：带主键且 `isrealnew=false` 时发送 UPDATE。

### 3.3 预编译与结果映射

- MySQL 提供 `COM_STMT_PREPARE`（`mysql_conn.cpp:5014-5209`）与 `COM_STMT_EXECUTE`（`:5790-5845`），PG 则有 `pg_prepared_cache`；
- 占位符：MySQL/SQLite 用 `?`，PG 用 `$1…$n`；
- 自定义结构体继承 `orm::Base<T>` 并使用 `ORM_NAMES(...)`，通过 `lite_reflect::for_each_field` 按字段名写入（`orm_common.h:27-52,343-352`）；
- `orm::table_col<Base, &Names>` / `checked_col()` 用于编译期列名全名校验，因为 `findcolpos` 只按"首字母+长度"分派，拼写错误会落入同一分支（`orm_common.h:395-435`）。

---

## 4. 事务：最容易出错的地方

### 4.1 连接借贷规则

- `lock_conn()` 只设置 `islock_conn=true`，后续读写复用已借出的连接；
- `lock_conn(txn_conn)` 可挂接 `db_conn` 持有的事务连接，读操作也绑定到同一条连接，以读取未提交的行；
- `unlock_conn()` 对"借用的事务连接"**只解绑，绝不还池**（`orm/include/fortune_opsql.h:9581-9623`）；
- `db_conn::~db_conn()` 若 `iscommit` 仍为真，则先 `rollback()`（`orm_query.h:42-89`）。

### 4.2 事务中禁止重连

驱动通过 `in_transaction_`（借助 `detect_txn_keyword` 识别 `START TRANSACTION/BEGIN/COMMIT/ROLLBACK`）跟踪事务状态。事务在途时，`try_reconnect()` 拒绝重连，直接 `hard_close()` 让连接池丢弃该连接（`mysql_conn.cpp:8365-8410`）。

**设计意图**：旧会话已被服务端回滚，新会话处于 autocommit 模式，重发等于把调用方以为已回滚的提交再次提交。注意，这道门禁读取的是语句文本，`SET autocommit=0` 不算事务。

### 4.3 连接池结构（`orm_conn_pool.h:153-338`）

- 每个 tag 一个池；`conf_data[2]` 分别对应 edit(main) 与 select(second) 角色，各自配置 `minpool/maxpool`；
- 按 `io_context` 拆成 `orm_slot`（`:75-151`）；每个槽有独立锁、LIFO 空闲队列、FIFO 等待交接和共享的 deadline 定时器；
- 连接池饱和时，`orm_conn_waiter` 通过 `waiting/delivered/abandoned` 状态机交接，续体投递回调用方的 executor；
- **SQLite 特例**：一个 DB 文件只有一条常驻连接，且只使用槽 0；事务是共享的会话属性，要求 `lock_conn(sqlite_edit_conn)`，并把事务写得很短。

---

## 5. 缓存：读穿、写不失效（重要局限）

`model_meta_cache<BASE_T>`（`orm_cache.hpp`，全文 314 行）：

- **按值类型分五份存储**：通过 `new` 创建的静态 `std::map<size_t,data_cache_t>*`，故意不析构，以避免 detach 清理线程访问已析构的静态对象（`:26-33`）；
- **后台清理**：首次构造时自注册到全局 registry 并启动 detach 线程，每 30 秒扫描一次；先拷贝 registry，再解锁执行，单个缓存异常不影响其他缓存（`:97-147`）；
- **TTL**：非正值 → 默认 120s，正值钳制到 3600s；三个宏可用 `-D` 覆盖（`:55-68`）；
- **两套键**：
  - 文本路径 `std::hash<std::string>{}(sqlstring)`（完整 SQL）；
  - 预编译路径使用 `orm::exec_cache_key(dbtag, sql, params)` 做分帧哈希（`orm_common.h:1280-1307`）；带上 dbtag 是因为 `switchDB()` 只换连接池，不换模型类。

### 已知局限（必须知晓）

1. **写操作从不失效缓存**：save/update/remove 都不碰任何存储；经 `db_conn` 或其他进程修改过的行，在 TTL 到期前会一直返回旧值；
2. `save()` 对已存在的键只延长 `exptime`，不替换数据；`cover_data` 没有包装函数可传；
3. 单行存储分不清"无行"与"全零值行"；
4. 空结果也会被缓存；`exec_fetch` 读到一半且未点亮 error 时，仍可能存入半截结果；
5. `isuse_cache()` 不是命中标志，判断是否命中要用 `is_hit_cache`；
6. 具名键的哈希需要自行保持一致：`check_cache()` 接收 `size_t`，`try_get_cache()` 接收 `string`；无参 `remove_cache()` 永远够不到预编译条目；
7. 没有配置开关，也没有 Redis/文件后端，`cache_time` 是唯一旋钮。

**与 Redis 无关**：ORM 缓存是纯进程内存缓存。`redis/` 只是出站 pub/sub 的示例头（真正的客户端在 `vendor/pzredis/`），`cache/` 只是控制器生成的增量校验缓存。

---

## 6. 外键关系

生成器从 schema DDL 解析单列外键，为每个有外键的表生成 `orm/{tag}/{table}_opsql.cpp`，头文件中只有声明。语义如下：

- `oneFkParent()` → `FkParent().where(id, eq, data.parent_id)`（依赖当前行 `data`）；
- `oneFkParent(int id)` → 使用显式键；
- `oneFkParent(obj&)` / `manyFkParent(obj&)` → 返回 void，只把限定条件加到传入的模型上，便于继续链式调用；
- `manyFkChild()` → `FkChild().whereIn(parent_id, get_cols_vec<id>())`，使用已加载行的主键集合做 IN 查询。

**使用约束**：`oneXXX` 要先 `fetch_one()`，`manyXXX` 要先 `fetch()`；应一次查出后在内存中分组，避免逐行调用形成 N+1（`orm/fk_child_opsql.cpp:1-45`，正确示范见 `controller/src/test_ormfk.cpp:13-60`）。

---

## 7. 典型用法示例

| 场景 | 位置 | 要点 |
|---|---|---|
| 协程 + 逐字段 DSL | `controller/src/test_orm.cpp:9-27` | `co_await users.eqName("admin").async_exec_fetch_one()` |
| 连接复用 | `controller/src/techempower.cpp:37-75` | `lock_conn()` 后循环 `async_fetch_append()` |
| 读穿缓存 | `controller/src/testormcache.cpp:9-38` | `use_cache(60).fetch_one()` + `is_hit_cache` |
| 原生 SQL + 事务 | `controller/src/test_sql_commit.cpp:11-75` | `db_conn("cms")` + `begin_commit()` + `iserror` 判断 |
| 外键 / JOIN | `controller/src/test_ormfk.cpp:13-107` | 外键访问器 + `leftJoin/innerJoin + joinLimit` |
| 后台 CRUD | `controller/src/admin/articles.cpp:10-85` | 模型直接接收 `client.post/session` 参数后调用 `save()` |

---

## 8. 使用者须知（避坑清单）

1. 修改 schema 后要重跑 `paozhu_cli orm <tag>`；修改 ORM 模板后要对**所有** tag 重跑；
2. 不要用 `where("a=1")` 单参数形式；
3. `andsub()/orsub()/endsub()` 手工配对，不自动配平；
4. 事务连接必须 `lock_conn(txn_conn)`，绝不要在事务中 `unlock_conn()` 后将连接还池；
5. SQLite 只能使用一条连接，事务要极短；
6. 多实例部署下 ORM 缓存会产生脏读，只能靠 TTL 容忍，或在写后手动 `remove_cache()`；
7. 先取数据再调用 `oneXXX/manyXXX`，批量查询后在内存中分组，避免 N+1。

---

## 9. 一句话总结

ORM 模块的结构是 **"DDL 是源 → 三层生成物 → CRTP 运行时 → 自研 wire protocol → 按 ioc 分槽的连接池"**；设计意图是**用编译期元信息换零开销 DSL、用生成手段隔离手写代码与机械代码**，而使用者最需要注意的是**生成物一致性、事务连接借贷、缓存写不失效**这三件事。
