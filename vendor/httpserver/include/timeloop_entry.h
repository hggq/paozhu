#ifndef FRAME_TIMELOOP_ENTRY_H
#define FRAME_TIMELOOP_ENTRY_H

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>

#include "client_session.h"

namespace http
{

class httppeer;

// — 间隔任务的登记项 —
// 这组状态原先长在 httppeer 上，六个成员实测让 sizeof(httppeer) 从 1472 涨到 1520。间隔任务是
// 极少数连接才用的通路，而 httppeer 是按连接、按 HTTP/2 流批量分配的对象（一条 h2 连接最多同时
// 握 33 个 peer：本连接 idle 池上限 32 + 在用 1），于是 99.999% 的普通请求都在为它白付内存。
// 搬进表项后：每个 peer 省 48 字节，每条连接只在 client_session::timeloop_pinned 上付 4 字节，
// 而那 4 字节实测正好落进既有的对齐空洞（sizeof(client_session) 544 不变）。
// 单独成一个头是因为可见面：真正要摸这些字段的只有登记表所在的三个编译单元（server.cpp 的每秒
// 拍、httppeer.cpp 的登记口与收尾口、threadpool.cpp 的 worker），而 httppeer.h 是全仓业务码都要
// 包的头。放在那里等于把调度状态摊给每个包含者看。
// 生命周期：httppeer::add_timeloop_task() 建并入 httpserver::clientlooptasks 表；tick 决定摘除、
// 或业务调 clear_timeloop_task() 让它下一拍被摘。投递给业务池时 worker 拿的也是这一个 shared_ptr，
// 所以"入队之后、弹出之前业务摘了任务"那笔仍然由 entry 上的 armed 兜住。
struct timeloop_entry_t
{
    std::shared_ptr<httppeer> peer;
    // 登记那一刻的连接快照。tick 用它判死连接，而不是去读 peer->socket_session：那个成员由会话
    // strand 写，tick 线程读它是跨线程读非原子 shared_ptr。weak 不额外 pin 住连接。
    std::weak_ptr<client_session> sess;
    // hash(taskname + url)：同一条任务的重复登记按它去重，同时兼作展示用的稳定标识。
    std::size_t id = 0;
    // 要跑的 regfun 名。不能借 pathinfos：那是解析器每个请求重填的路由段表，keep-alive 的
    // 下一个请求就把任务名换成了新 URL 的段。
    std::string taskname;
    // 查表用的站点快照：登记那一刻的 host_index。任务是 clientrunpool 线程在跑，而这条 peer
    // 属于一条还活着的连接，keep-alive 的下一个请求会在 strand 上把 host_index 归 0 再重写，
    // 池线程去读就是拿别的站点的 slot 找这个名字，任务静默查不到。
    unsigned int slot = 0;
    // 下面四个由业务线程（执行任务的池线程）与 tick 线程并发读写，两边不同锁，所以都是原子。
    // 间隔拍数：fps % interval == 0 才投；归 0 即"这条可以摘了"。
    std::atomic<unsigned int> interval{0};
    // 执行次数计数：业务调 add_timeloop_count(0) 清零表示自己收尾。
    std::atomic<unsigned int> count{0};
    // 认领旗：worker 弹出这一条时按它决定跑不跑。过去借的是 linktype，而 linktype 同时是
    // php/fastcgi 的分流字段，一条 php 请求就把已登记的任务静默改成"没人认领"。
    std::atomic<unsigned char> armed{0};
    // 单飞旗：tick 抢到才投递，worker 弹出后统一放（见 threadpool.cpp 取货循环的 flag_guard）。
    // 没有它，一条比自己的间隔还慢的任务会被两个池线程同时跑，而且越攒越多。
    std::atomic<bool> inflight{false};
    // 本条是否在登记时给 sess->timeloop_pinned 加过一（加的那半见 httppeer.cpp 的
    // add_timeloop_task）。去重失败、没入表的临时 entry 带着 false 析构，就不会误减。
    bool pinned_held = false;
    // 出作用域时按 pinned_held 放开本连接的禁池计数。写在析构里而不是每个 erase 点手写减，是为了
    // 不让"忘记减"变成一条只有长跑压测才暴露的连接池泄漏。连接已经先走就没什么可放的了：那个
    // client_session 连同它的计数一起没了。
    ~timeloop_entry_t()
    {
        if (!pinned_held)
        {
            return;
        }
        std::shared_ptr<client_session> sess_alive = sess.lock();
        if (sess_alive)
        {
            sess_alive->timeloop_pinned.fetch_sub(1, std::memory_order_relaxed);
        }
    }
};

}// namespace http

#endif// FRAME_TIMELOOP_ENTRY_H
