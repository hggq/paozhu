#include "orm.h"
#include <chrono>
#include <thread>
#include <ctime>
#include <fstream>
#include <set>
#include <filesystem>
#include "httppeer.h"
#include "func.h"
#include "sitemap.h"

namespace http
{
namespace fs = std::filesystem;

// sitemap.xml 里的文本需要做 XML 转义，避免 & < > " ' 破坏文档结构
static std::string sitemap_xml_escape(const std::string &value)
{
    std::string result;
    result.reserve(value.size());
    for (unsigned int i = 0; i < value.size(); i++)
    {
        switch (value[i])
        {
        case '&':
            result.append("&amp;");
            break;
        case '<':
            result.append("&lt;");
            break;
        case '>':
            result.append("&gt;");
            break;
        case '"':
            result.append("&quot;");
            break;
        case '\'':
            result.append("&apos;");
            break;
        default:
            result.push_back(value[i]);
            break;
        }
    }
    return result;
}

// 去掉栏目 urlpath 两侧的 /，统一拼成 /path 形式
static std::string sitemap_trim_path(const std::string &value)
{
    unsigned int begin = 0;
    unsigned int end   = value.size();
    while (begin < end && value[begin] == '/')
    {
        begin++;
    }
    while (end > begin && value[end - 1] == '/')
    {
        end--;
    }
    return value.substr(begin, end - begin);
}

// 文章 texturl 是站外绝对地址时，不属于本站 sitemap
static bool sitemap_is_external(const std::string &value)
{
    if (value.size() > 7 && value.compare(0, 8, "https://") == 0)
    {
        return true;
    }
    if (value.size() > 6 && value.compare(0, 7, "http://") == 0)
    {
        return true;
    }
    if (value.size() > 1 && value[0] == '/' && value[1] == '/')
    {
        return true;
    }
    return false;
}

// 从数据库生成 sitemap.xml 内容，地址覆盖首页、栏目页和已发布文章
static std::string sitemap_build(unsigned int userid, const std::string &baseurl, unsigned int &urlcount)
{
    std::string today = get_date("%Y-%m-%d");
    std::set<std::string> added_urls;
    std::string xml;

    xml.append("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    xml.append("<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n");

    auto append_url = [&](const std::string &loc, const std::string &lastmod) {
        if (loc.size() == 0)
        {
            return;
        }
        if (!added_urls.insert(loc).second)
        {
            return;
        }
        xml.append("  <url>\n    <loc>");
        xml.append(sitemap_xml_escape(loc));
        xml.append("</loc>\n    <lastmod>");
        xml.append(sitemap_xml_escape(lastmod));
        xml.append("</lastmod>\n    <changefreq>weekly</changefreq>\n    <priority>0.8</priority>\n  </url>\n");
    };

    append_url(baseurl + "/", today);

    auto topicmodel = orm::cms::Topic();
    topicmodel.select("topicid,cateid,urlpath").where("userid", userid).asc("sortid").fetch();

    for (unsigned int i = 0; i < topicmodel.record.size(); i++)
    {
        unsigned int cateid    = topicmodel.record[i].cateid;
        std::string topicpath  = sitemap_trim_path(topicmodel.record[i].urlpath);

        // 100 是网站首页，已经用 / 输出过
        if (cateid == 100 || topicpath.size() == 0)
        {
            continue;
        }

        std::string topicurl = baseurl + "/" + topicpath;
        append_url(topicurl, today);

        // cms 的栏目类型：5/31/32/33/34/35 是文章类
        bool is_article_topic = (cateid == 5 || cateid == 31 || cateid == 32 ||
                                 cateid == 33 || cateid == 34 || cateid == 35);

        if (is_article_topic)
        {
            auto artmodel = orm::cms::Article();
            artmodel.select("aid,texturl,createtime")
                .where("userid", userid)
                .where("topicid", topicmodel.record[i].topicid)
                .where("isopen", 1)
                .fetch();

            for (unsigned int j = 0; j < artmodel.record.size(); j++)
            {
                std::string lastmod = today;
                if (artmodel.record[j].createtime.size() >= 10)
                {
                    lastmod = artmodel.record[j].createtime.substr(0, 10);
                }

                std::string texturl    = artmodel.record[j].texturl;
                std::string articleurl;

                if (texturl.size() > 1)
                {
                    if (sitemap_is_external(texturl))
                    {
                        continue;
                    }
                    if (texturl[0] == '/')
                    {
                        articleurl = baseurl + texturl;
                    }
                    else
                    {
                        articleurl = topicurl + "/" + texturl;
                    }
                }
                else
                {
                    articleurl = topicurl + "/" + std::to_string(artmodel.record[j].aid);
                }

                append_url(articleurl, lastmod);
            }
        }
    }

    // 产品详情页：路由固定 /products/show/{pid}.html，不按栏目拼
    auto prodmodel = orm::cms::Product();
    prodmodel.select("pid,adddate")
        .where("userid", userid)
        .where("isview", 1)
        .fetch();

    for (unsigned int j = 0; j < prodmodel.record.size(); j++)
    {
        std::string lastmod = today;
        if (prodmodel.record[j].adddate.size() >= 10)
        {
            lastmod = prodmodel.record[j].adddate.substr(0, 10);
        }
        std::string producturl = baseurl + "/products/show/" + std::to_string(prodmodel.record[j].pid) + ".html";
        append_url(producturl, lastmod);
    }

    xml.append("</urlset>\n");
    urlcount = added_urls.size();
    return xml;
}

//@urlpath(admin_islogin,admin/sitemap)
std::string admin_sitemap(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();

    std::string sitepath = client.get_sitepath();
    if (sitepath.size() > 0 && sitepath.back() != '/')
    {
        sitepath.push_back('/');
    }
    std::string filepath = sitepath + "sitemap.xml";

    client.val["sitepath"] = sitepath;
    client.val["filepath"] = filepath;

    bool exists         = false;
    std::string filesize = "0 字节";
    std::string filemtime = "-";

    try
    {
        if (fs::exists(filepath))
        {
            exists               = true;
            unsigned long long n = fs::file_size(filepath);
            filesize             = std::to_string(n) + " 字节";

            auto ftime = fs::last_write_time(filepath);
            auto sctp  = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
            std::time_t write_time = std::chrono::system_clock::to_time_t(sctp);

            std::tm tmtime{};
#ifdef _WIN32
            localtime_s(&tmtime, &write_time);
#else
            localtime_r(&write_time, &tmtime);
#endif
            char timebuf[32] = {0};
            std::strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", &tmtime);
            filemtime = timebuf;
        }
    }
    catch (...)
    {
    }

    client.val["exists"]    = exists ? 1 : 0;
    client.val["filesize"]  = filesize;
    client.val["filemtime"] = filemtime;
    client.val["baseurl"]   = client.get_hosturl();

    peer->view("admin/sitemap");
    return "";
}

//@urlpath(admin_islogin,admin/sitemapcreate)
std::string admin_sitemapcreate(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();

    std::string sitepath = client.get_sitepath();
    if (sitepath.size() == 0)
    {
        client.goto_url("/admin/sitemap", 3, "站点 www 目录不存在！");
        return "";
    }
    if (sitepath.back() != '/')
    {
        sitepath.push_back('/');
    }

    std::string filepath = sitepath + "sitemap.xml";
    std::string temppath = filepath + ".tmp";
    std::string msg;

    try
    {
        unsigned int userid    = client.session["userid"].to_int();
        std::string baseurl    = client.get_hosturl();
        unsigned int urlcount  = 0;
        std::string xml        = sitemap_build(userid, baseurl, urlcount);

        std::ofstream ofile(temppath, std::ios::binary | std::ios::trunc);
        if (!ofile.is_open())
        {
            client.goto_url("/admin/sitemap", 3, "无法写入 sitemap.xml，请检查目录权限！");
            return "";
        }
        ofile.write(xml.data(), static_cast<std::streamsize>(xml.size()));
        ofile.close();

        if (!ofile)
        {
            client.goto_url("/admin/sitemap", 3, "写入 sitemap.xml 失败！");
            return "";
        }

        // 先写临时文件再改名，避免生成中途被访问到半截内容
        std::error_code ec;
        fs::rename(temppath, filepath, ec);
        if (ec)
        {
            std::error_code remove_ec;
            fs::remove(filepath, remove_ec);
            ec.clear();
            fs::rename(temppath, filepath, ec);
        }

        if (ec)
        {
            msg = "保存 sitemap.xml 失败！";
        }
        else
        {
            msg = "生成成功，共 " + std::to_string(urlcount) + " 条地址。";
        }
    }
    catch (const std::exception &e)
    {
        msg = "生成失败：";
        msg.append(e.what());
    }
    catch (...)
    {
        msg = "生成失败，请检查数据库配置！";
    }

    client.goto_url("/admin/sitemap", 3, msg);
    return "";
}

}// namespace http
