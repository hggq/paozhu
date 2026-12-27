#include "orm.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include "httppeer.h"
#include "func.h"
#include "hostlog.h"

namespace http
{
//@urlpath(admin_islogin,admin/hostlog)
std::string admin_hostlog(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    try
    {
        unsigned int page = client.get["page"].to_int();

        auto logm = orm::cms::Sitelog();
        // 按当前登录站点过滤：userid = siteid（hook_host_log 写入时同口径）
        logm.where("userid", client.session["userid"].to_int());
        auto [bar_min, bar_max, current_page, total_page] = logm.page(page, 50, 5);

        client.val["pageinfo"].set_object();
        client.val["pageinfo"]["min"]     = bar_min;
        client.val["pageinfo"]["max"]     = bar_max;
        client.val["pageinfo"]["current"] = current_page;
        client.val["pageinfo"]["total"]   = total_page;

        logm.select("logid,ipaddress,hostname,cururl,referer,keywords,hostsource,useragent,visittime")
            .desc("logid")
            .fetch();

        client.val["alist"].set_array();
        obj_val temp;
        for (auto &item : logm)
        {
            temp["logid"]    = item.logid;
            temp["ip"]       = item.ipaddress;
            temp["hostname"] = item.hostname;
            temp["cururl"]   = item.cururl;
            temp["referer"]  = item.referer;
            temp["keywords"] = item.keywords;
            temp["hostsource"] = item.hostsource;
            temp["useragent"] = item.useragent;
            // visittime 是 unix 秒，转成 YYYY-MM-DD HH:MM:SS 给视图
            temp["visittime"] = get_date("%Y-%m-%d %X", item.visittime);
            client.val["alist"].push(temp);
        }
    }
    catch (std::exception &e)
    {
        client.val["code"] = 1;
        client.val["msg"]  = e.what();
    }
    peer->view("admin/hostlog");
    return "";
}

//@urlpath(admin_islogin,admin/hostlogclearall)
std::string admin_hostlogclearall(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        auto logm = orm::cms::Sitelog();
        int n     = logm.where("userid", client.session["userid"].to_int()).remove();
        msg       = (n >= 0) ? "已清空全部日志！" : "清空失败！";
    }
    catch (...)
    {
        msg = "数据操作有误！";
    }
    client.goto_url("/admin/hostlog", 3, msg);
    return "";
}

//@urlpath(admin_islogin,admin/hostlogclearbefore)
std::string admin_hostlogclearbefore(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        // post["before_date"] 形如 2026-12-20；转 unix 秒
        std::string before_date = client.post["before_date"].to_trim();
        if (before_date.size() < 10)
        {
            client.goto_url("/admin/hostlog", 3, "请输入正确的日期（YYYY-MM-DD）！");
            return "";
        }
        // get_date("%Y-%m-%d", ts) 反过来：手动解析 YYYY-MM-DD 成 unix 秒
        std::tm tm{0};
        tm.tm_year = std::stoi(before_date.substr(0, 4)) - 1900;
        tm.tm_mon  = std::stoi(before_date.substr(5, 2)) - 1;
        tm.tm_mday = std::stoi(before_date.substr(8, 2));
        std::time_t ts = std::mktime(&tm);

        auto logm = orm::cms::Sitelog();
        int n    = logm.where("userid", client.session["userid"].to_int())
                       .ltVisittime(static_cast<unsigned int>(ts))
                       .remove();
        msg      = (n >= 0) ? "已清除 " + before_date + " 之前的日志！" : "清除失败！";
    }
    catch (...)
    {
        msg = "数据操作有误！";
    }
    client.goto_url("/admin/hostlog", 3, msg);
    return "";
}

//@urlpath(admin_islogin,admin/hostlogstats)
std::string admin_hostlogstats(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    try
    {
        // days：1/3/7/15/30，默认 7
        unsigned int days = client.get["days"].to_int();
        if (days != 1 && days != 3 && days != 7 && days != 15 && days != 30)
            days = 7;
        client.val["days"] = days;

        unsigned int since = timeid() - days * 86400;

        auto logm = orm::cms::Sitelog();
        // 只统计 hostsource 不为空（搜索引擎来源）的记录，C++ 侧按 keywords 聚合计数
        logm.where("userid", client.session["userid"].to_int())
            .btVisittime(since)
            .nqHostsource("")
            .select("keywords")
            .fetch();

        // C++ 侧词频统计
        std::map<std::string, unsigned int> freq_map;
        for (auto &item : logm)
        {
            if (!item.keywords.empty())
                freq_map[item.keywords]++;
        }
        // 转成 vector 按词频降序排，取前 100
        std::vector<std::pair<std::string, unsigned int>> freq_vec(freq_map.begin(), freq_map.end());
        std::sort(freq_vec.begin(), freq_vec.end(),
                  [](const auto &a, const auto &b) { return a.second > b.second; });
        if (freq_vec.size() > 100)
            freq_vec.resize(100);

        client.val["alist"].set_array();
        obj_val temp;
        for (auto &[kw, cnt] : freq_vec)
        {
            temp["keywords"] = kw;
            temp["freq"]     = cnt;
            client.val["alist"].push(temp);
        }
    }
    catch (std::exception &e)
    {
        client.val["code"] = 1;
        client.val["msg"]  = e.what();
    }
    peer->view("admin/hostlogstats");
    return "";
}

}// namespace http
