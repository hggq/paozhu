/*
 * @Author: 黄自权 Huang ziqun
 * @Date:   2025-01-16
 */
#ifndef _ORM_CONN_POOL_H
#define _ORM_CONN_POOL_H

#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <map>
#include <list>
#include <array>
#include <unordered_map>
#include <vector>
#include <asio.hpp>
#include <asio/ssl.hpp>
#include <asio/io_context.hpp>
#include "mysql_conn.h"
#include "pg_conn.h"
#include "sqlite_conn.h"

namespace orm
{

bool str_casecmp(std::string_view str1, std::string_view str2);

// 异步取连接配额打满时挂在本角色等待队列上，归还连接时按 FIFO 交接或唤醒一个。
// 挂起走续体槽：协程把 awaitable handler 登记进 parked（角色锁内与 state 复核原子完成），
// 唤醒方在角色锁内领取 state、锁外取走续体投回 waiter 自己的 executor（续体落在调用方
// ioc，线程亲和与旧退避定时器一致）。唤醒早于登记时，登记方的复核必见 state 已变，自唤醒；
// 唤醒晚于登记时，直接取走续体——两条路都封死，不需要定时器作为唤醒通道。
// 队列由本角色的 edit_mutex / select_mutex 保护（与空闲队列同锁），不另设锁。
//
// 超时：waiter 不再自带 steady_timer（每次等待的定时器入队/摘除约 400ns，全落在饱和
// 背压路径上），改为每槽每角色一条共享 deadline 定时器：入队时保证队首 waiter 的
// deadline 被挂上，到点线程扫掉过期队首并唤醒，再挂下一条。交接与超时对队列节点的
// 竞争由同一把角色锁串行——摘出队列者拥有本次唤醒，续体恰好投递一次。
//
// 交接（handoff）：back_* 归还健康连接时，若队列里有仍在等的 waiter，锁内把连接直接
// 放进它的 handoff 槽并置 delivered，不再落回公共池：一条连接要么在池里，要么在某个
// waiter 的交接槽里，二者只能居一。state 是交接的唯一凭据（不看 listed、不看指针判空）：
//   waiting    在队列里等，handoff 为空
//   delivered  back_* 已把连接交给它并从队列摘除；取走后置 abandoned
//   abandoned  已离开等待（超时、协程销毁、已取走），back_* 见到必须跳过
struct orm_conn_waiter
{
    enum class state_t : unsigned char
    {
        waiting = 0,
        delivered,
        abandoned
    };

    // 续体投递的执行域，取协程调用方的 executor；入队前写入，之后只读
    asio::any_io_executor ex;
    // 本角色等待预算的绝对到期点（= 协程侧 wait_deadline），共享定时器按它扫队首
    std::chrono::steady_clock::time_point deadline{};
    std::list<std::shared_ptr<orm_conn_waiter>>::iterator it;
    bool listed   = false;
    state_t state = state_t::waiting;
    // 协程续体槽：仅当仍在 waiting 且已挂起时非空；唤醒方在角色锁外取走即可保证恰好一次
    std::optional<asio::detail::awaitable_handler<asio::any_io_executor, asio::error_code>> parked;
    // 交接槽：mysql/pg 各一个，同一时刻至多一个非空，归属由 state == delivered 表示
    std::shared_ptr<mysql_conn_base> mysql_handoff;
    std::shared_ptr<pg_conn_base> pg_handoff;
};

// 一条 tag 的连接队列按 io_context 拆成 N 个槽，槽按 io_context 下标对齐。
// 只有本槽的连接队列、锁与计数；tag 级配置（conf_data / min_pool / max_pool）留在 pool，
// 槽只读不复制。
struct orm_slot
{
    // ioc 必须自持，且声明在队列之前：成员逆序析构 => holder 最后释放，
    // 保证连接 close() 时 socket 所属 io_context 仍然活着。
    std::shared_ptr<asio::io_context> io_context_holder;
    asio::io_context *io_context = nullptr;
    unsigned int index           = 0;// 本槽在 slots 里的下标，建连时写进 conn_link

    // 空闲连接按 LIFO 栈存放（vector 尾进尾出）：刚归还的热连接优先复用，
    // 冷连接沉底，由定时清理从栈底扫描回收。
    std::vector<std::shared_ptr<mysql_conn_base>> mysql_edit_pool;
    std::vector<std::shared_ptr<mysql_conn_base>> mysql_select_pool;
    std::vector<std::shared_ptr<pg_conn_base>> pg_edit_pool;
    std::vector<std::shared_ptr<pg_conn_base>> pg_select_pool;
    // SQLite 单连接模式：只使用槽 0
    std::shared_ptr<sqlite_conn_base> sqlite_edit_conn;
    std::shared_ptr<sqlite_conn_base> sqlite_select_conn;

    // 每槽各一套锁，避免不同 ioc 的线程争同一把
    std::mutex edit_mutex;
    std::mutex select_mutex;

    // 配额打满时的等待队列，复用上面同角色的 mutex 保护（与空闲队列同锁）。
    std::list<std::shared_ptr<orm_conn_waiter>> edit_waiters;
    std::list<std::shared_ptr<orm_conn_waiter>> select_waiters;

    // 每角色一条共享 deadline 定时器（绑本槽 io_context，首次挂臂时惰性创建）：
    // 只负责扫过期队首，不再是唤醒通道。*_running 与队列同角色锁保护。
    std::unique_ptr<asio::steady_timer> edit_deadline_timer;
    std::unique_ptr<asio::steady_timer> select_deadline_timer;
    bool edit_deadline_running   = false;
    bool select_deadline_running = false;

    // 计数与在途建连都按角色分开，下标同 conf_data：0=edit(main)，1=select(second)。
    // orm.conf 每个角色各写一条 maxpool（默认 5 / 20），共用一份计数会让 select 池
    // 正常涨满后把 edit 的名额一起吃光，写路径从此只在退避循环里打转。
    std::atomic<unsigned int> connecting[2]  = {0, 0};// 已发起、尚未入池的建连
    // 空闲队列长度的近似镜像，下标同上。增删在锁内与队列同步发生（pop_idle /
    // push_idle），锁外只做 relaxed 读，供选槽与跨槽借用导航；读到过期值只影响
    // 优先选中哪个槽，正确性仍由槽锁内重查队列保证。
    std::atomic<unsigned int> idle_count[2]  = {0, 0};
    // 空闲 + 借出 + 在途；门闩判断用它。计数由连接自己的 conn_link 持 shared_ptr 归还：
    // 建连成功时 bind 报数，连接对象析构时还名额，槽销毁后名额也还得回去。
    std::shared_ptr<std::atomic<unsigned int>> total_count[2] = {
        std::make_shared<std::atomic<unsigned int>>(0),
        std::make_shared<std::atomic<unsigned int>>(0)};

    // 空闲队列的增删入口，必须持对应角色的 mutex 调用：计数与队列同锁变更，
    // 保证锁内 idle_count == 队列长度。role：0=edit，1=select。
    // LIFO：pop 取栈顶（最近归还的热连接），push 入栈顶。
    // （waiter 兜底归还孤儿连接时直接操作队列，同样在锁内同步计数。）
    template <typename ConnT>
    std::shared_ptr<ConnT> pop_idle(std::vector<std::shared_ptr<ConnT>> &q, unsigned int role)
    {
        auto conn = std::move(q.back());
        q.pop_back();
        idle_count[role].fetch_sub(1, std::memory_order_relaxed);
        return conn;
    }
    template <typename ConnT>
    void push_idle(std::vector<std::shared_ptr<ConnT>> &q, std::shared_ptr<ConnT> conn, unsigned int role)
    {
        q.push_back(std::move(conn));
        idle_count[role].fetch_add(1, std::memory_order_relaxed);
    }
    // 定时清理用：摘除指定位置（冷端扫描命中）的一条，同样锁内同步计数。
    template <typename ConnT>
    std::shared_ptr<ConnT> pop_idle_at(std::vector<std::shared_ptr<ConnT>> &q,
                                       typename std::vector<std::shared_ptr<ConnT>>::iterator it,
                                       unsigned int role)
    {
        auto conn = std::move(*it);
        q.erase(it);
        idle_count[role].fetch_sub(1, std::memory_order_relaxed);
        return conn;
    }
};

class orm_conn_pool
{
  public:
    // MySQL connections
    std::shared_ptr<mysql_conn_base> get_mysql_edit_conn();
    std::shared_ptr<mysql_conn_base> add_mysql_edit_connect();
    void back_mysql_edit_conn(std::shared_ptr<mysql_conn_base> conn);
    unsigned int init_mysql_edit_conn(unsigned int n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_add_mysql_edit_connect();
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_get_mysql_edit_conn();

    std::shared_ptr<mysql_conn_base> get_mysql_select_conn();
    std::shared_ptr<mysql_conn_base> add_mysql_select_connect();
    void back_mysql_select_conn(std::shared_ptr<mysql_conn_base> conn);
    unsigned int init_mysql_select_conn(unsigned int n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_add_mysql_select_connect();
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_get_mysql_select_conn();

    // PostgreSQL connections
    std::shared_ptr<pg_conn_base> get_pg_edit_conn();
    std::shared_ptr<pg_conn_base> add_pg_edit_connect();
    void back_pg_edit_conn(std::shared_ptr<pg_conn_base> conn);
    unsigned int init_pg_edit_conn(unsigned int n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_add_pg_edit_connect();
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_get_pg_edit_conn();

    std::shared_ptr<pg_conn_base> get_pg_select_conn();
    std::shared_ptr<pg_conn_base> add_pg_select_connect();
    void back_pg_select_conn(std::shared_ptr<pg_conn_base> conn);
    unsigned int init_pg_select_conn(unsigned int n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_add_pg_select_connect();
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_get_pg_select_conn();
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_get_pg_select_conn_preferred(
        const pg_prepared_weak_ptr &preferred, std::string_view sql, bool &reserved);
    void release_pg_select_reservation(const std::shared_ptr<pg_conn_base> &conn);

    // SQLite connections
    std::shared_ptr<sqlite_conn_base> get_sqlite_edit_conn();
    std::shared_ptr<sqlite_conn_base> add_sqlite_edit_connect();
    void back_sqlite_edit_conn(std::shared_ptr<sqlite_conn_base> conn);
    unsigned int init_sqlite_edit_conn(unsigned char n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<sqlite_conn_base>> async_add_sqlite_edit_connect();
    asio::awaitable<std::shared_ptr<sqlite_conn_base>> async_get_sqlite_edit_conn();

    std::shared_ptr<sqlite_conn_base> get_sqlite_select_conn();
    std::shared_ptr<sqlite_conn_base> add_sqlite_select_connect();
    void back_sqlite_select_conn(std::shared_ptr<sqlite_conn_base> conn);
    unsigned int init_sqlite_select_conn(unsigned char n, unsigned int slot_index = 0);
    asio::awaitable<std::shared_ptr<sqlite_conn_base>> async_add_sqlite_select_connect();
    asio::awaitable<std::shared_ptr<sqlite_conn_base>> async_get_sqlite_select_conn();

    // Common
    unsigned int clear_edit_conn();
    unsigned int clear_select_conn();
    asio::awaitable<bool> clear_edit_conn_2hour();
    asio::awaitable<bool> clear_select_conn_2hour();

    // Helper: check if this pool is for PostgreSQL
    bool is_postgresql() const;
    // Helper: check if this pool is for SQLite
    bool is_sqlite() const;

    ~orm_conn_pool()
    {
        // 析构体先于任何成员析构运行：在这里关连接，关闭时机就不依赖下面
        // slots 与连接表的声明顺序。close() 要往 socket 发包，此刻 io_context
        // 必须还活着——由槽内的 holder 担保。走的是
        // init_orm_conn_pool_release() 已有的同一条路径。
        clear_select_conn();
        clear_edit_conn();
    }

  public:
    // 按 io_context 下标对齐的槽数组；init 时定长创建，之后不再 resize。
    std::vector<std::unique_ptr<orm_slot>> slots;
    // 未命中注入 ioc 的调用方使用轮转游标；同步调用与独立 ioc 保留原选槽行为。
    std::atomic<unsigned int> rr_counter{0};

    // slot_max_of：全局 max_pool 按槽数切分（余数给小槽，每槽保底 1）。
    // slot_min_of：min_pool 为 0 时不预建；否则每槽取 min(min_pool, max(1, max_pool / N), slot_max)。
    // N == 1 时 slot_max 等于 max_pool 原值。
    // init 预建、异步取连接的门闩、启动自检都用这两个值，公开只为便于自检与测试打印。
    unsigned int slot_max_of(unsigned int link_type, unsigned int slot_index) const;
    unsigned int slot_min_of(unsigned int link_type, unsigned int slot_index) const;

    // 兼容视图：老代码与 tests 直接读 pool->mysql_edit_pool 等，语义是"槽 0 的队列"。
    // 分槽后队列搬进了 orm_slot，这里保留同名入口，避免改那些独立二进制。
    template <typename ListT>
    class slot0_list_view
    {
      public:
        slot0_list_view() = default;
        slot0_list_view(orm_conn_pool *pool, ListT orm_slot::*member)
            : pool_(pool), member_(member)
        {
        }
        bool empty() { return list().empty(); }
        std::size_t size() { return list().size(); }
        typename ListT::iterator begin() { return list().begin(); }
        typename ListT::iterator end() { return list().end(); }

      private:
        ListT &list() { return pool_->slot_ref(0).*member_; }

        orm_conn_pool *pool_     = nullptr;
        ListT orm_slot::*member_ = nullptr;
    };

    slot0_list_view<std::vector<std::shared_ptr<mysql_conn_base>>> mysql_edit_pool{this, &orm_slot::mysql_edit_pool};
    slot0_list_view<std::vector<std::shared_ptr<mysql_conn_base>>> mysql_select_pool{this, &orm_slot::mysql_select_pool};
    slot0_list_view<std::vector<std::shared_ptr<pg_conn_base>>> pg_edit_pool{this, &orm_slot::pg_edit_pool};
    slot0_list_view<std::vector<std::shared_ptr<pg_conn_base>>> pg_select_pool{this, &orm_slot::pg_select_pool};
    // execution_context -> 槽下标 的只读反查表，由 init 传入并持有。
    // 共用 HTTP ioc 时，异步取连接按调用方 executor 命中本槽，避免跨 ioc 借用。
    std::shared_ptr<const std::unordered_map<const asio::execution_context *, unsigned int>> ioc_index;

    // tag 级配置：host/port/dbname/user/password/ssl/charset/pretable/db_type，
    // 以及上限/预建预算 max_pool / min_pool。
    // max_pool 是全局预算，init 时按槽数切分成每槽配额（见 slot_max_of）；
    // min_pool 是每槽预建上限，实际还按 max_pool / 槽数封顶（见 slot_min_of）。槽只读，不持有副本。
    std::array<orm_conn_t, 2> conf_data;
    // 最近一次启动预建失败的原因，仅用于日志。预建失败不再注销 tag：池保留下来，
    // 后续 get_*_conn 会按 conf_data 懒建连接，数据库起来后自动恢复。
    std::string error_msg;
    // 建连健康标记：最近一次建连尝试失败即 true，成功即 false。启动预建失败与运行期
    // 任何一次 add_*_connect 建不出连接（conn_failed()）都置 true，建成功的那条分支复位。
    // 语义是被动的：库里还躺着可用连接、数据库刚停时仍报 up；池被抽干后
    // 第一条建不出连接的请求才把它翻成 down。
    // 健康指标 paozhu_orm_pool_up 读它，不读上面的 error_msg，避免跨线程读写字符串。
    // Connection health flag: set by every failed connect attempt (startup prebuild and
    // on-demand lazy connect), cleared by a successful one. The health metric reads this flag
    // instead of the error_msg string.
    std::atomic<bool> pool_down{false};
    // 兼容成员：槽 0 的 ioc 裸指针。httpcli 代码生成器与旧调用点直接写它，
    // 新代码一律用 slots[s]->io_context。
    asio::io_context *io_context = nullptr;

  private:
    // ---- 槽定位与门闩 ----
    orm_slot &slot_ref(unsigned int slot_index);
    // 命中注入 ioc 时固定对应槽；未命中时在轮转与半环外候选里取空闲多的一个。
    unsigned int pick_slot(unsigned int role,
                           const asio::execution_context *context = nullptr,
                           bool *same_ioc                       = nullptr);
    // 每槽上限：max_pool 未配置（0）按 1；link_type 0=edit，1=select。
    unsigned int max_pool_of(unsigned int link_type) const;

    // ---- 建连失败统一出口（置 pool_down 后抛出，文本与逐点 throw 完全一致）----
    [[noreturn]] void conn_failed(const std::string &op, const std::string &reason);

    // ---- 槽内建连（锁外调用，成功后把该角色的名额绑到这条连接上）----
    std::shared_ptr<mysql_conn_base> add_mysql_edit_connect(orm_slot &slot);
    std::shared_ptr<mysql_conn_base> add_mysql_select_connect(orm_slot &slot);
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_add_mysql_edit_connect(orm_slot &slot);
    asio::awaitable<std::shared_ptr<mysql_conn_base>> async_add_mysql_select_connect(orm_slot &slot);

    std::shared_ptr<pg_conn_base> add_pg_edit_connect(orm_slot &slot);
    std::shared_ptr<pg_conn_base> add_pg_select_connect(orm_slot &slot);
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_add_pg_edit_connect(orm_slot &slot);
    asio::awaitable<std::shared_ptr<pg_conn_base>> async_add_pg_select_connect(orm_slot &slot);
};
std::vector<orm_conn_t> get_orm_config_file(const std::string &filename);
std::map<std::string, std::shared_ptr<orm_conn_pool>> &get_orm_conn_pool_obj();

// 多 ioc：pool 按 iocs 下标建槽，ioc_index 是 execution_context -> 下标的只读反查表。
// pool 持一份 ioc_index，保证表比 pool 活得久。
std::string init_orm_conn_pool(
    std::vector<std::shared_ptr<asio::io_context>> iocs,
    std::shared_ptr<const std::unordered_map<const asio::execution_context *, unsigned int>> ioc_index,
    const std::string &orm_config_file);

// 单 ioc：等价于 1 个槽、空反查表（所有查询回退槽 0）。独立二进制与 tests 继续用它。
// pool 接管 io_context 的生命周期：io_context 活到最后一个 pool 析构完毕。
std::string init_orm_conn_pool(std::shared_ptr<asio::io_context> ioc,
                               const std::string &orm_config_file);
// pool 不接管生命周期，只记录地址：调用方必须让自己的 ioc 活得比全局 pool 久，
// 也就是在自己的 ioc 析构前调 init_orm_conn_pool_release() 把连接关完。
// 保留只为兼容外部代码；新代码一律传 shared_ptr，否则退出期仍可能踩析构顺序。
[[deprecated("pass shared_ptr<asio::io_context> so the pool ties its lifetime")]]
std::string init_orm_conn_pool(asio::io_context &ioc, const std::string &orm_config_file);
// 自托管：ORM 自己建 ioc 与 run 线程，进程级一套，所有 tag 共用。
// orm_ioc_num 是 ioc 个数（下限 1、上限 orm_thread_pool_num）。
// orm_thread_pool_num 是线程池总线程数；0 表示用 hardware_concurrency()。
std::string init_orm_conn_pool(const std::string &orm_config_file, unsigned int orm_ioc_num, unsigned int orm_thread_pool_num = 0);
std::string init_orm_conn_pool_release();
}// namespace orm
#endif
