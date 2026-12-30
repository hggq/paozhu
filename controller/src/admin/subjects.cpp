#include "orm.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>
#include "httppeer.h"
#include "func.h"
#include "subjects.h"

namespace http
{
namespace fs = std::filesystem;

// 取 subjects 目录的绝对路径（带末尾斜杠）
// Resolve the subjects/ directory under the site wwwpath, trailing slash guaranteed
static std::string get_subjects_dir(httppeer &client)
{
    std::string sitepath = client.session["sitepath"].to_string();
    if (sitepath.size() == 0)
    {
        sitepath = client.get_sitepath();
    }
    if (sitepath.size() == 0)
    {
        return "";
    }
    if (sitepath.back() != '/')
    {
        sitepath.push_back('/');
    }
    sitepath.append("subjects");
    if (!fs::exists(sitepath))
    {
        std::error_code ec;
        fs::create_directories(sitepath, ec);
    }
    if (sitepath.back() != '/')
    {
        sitepath.push_back('/');
    }
    return sitepath;
}

// 取站点 wwwpath 根目录（带末尾斜杠）
// Resolve the site wwwpath root, trailing slash guaranteed
static std::string get_site_root(httppeer &client)
{
    std::string sitepath = client.session["sitepath"].to_string();
    if (sitepath.size() == 0)
    {
        sitepath = client.get_sitepath();
    }
    if (sitepath.size() == 0)
    {
        return "";
    }
    if (sitepath.back() != '/')
    {
        sitepath.push_back('/');
    }
    return sitepath;
}

// 文件名白名单：只允许 0-9 a-z A-Z _ -，其它一律拒绝（含 / \ .. 空格 中文 等）
// Whitelist check: allow only [0-9a-zA-Z_-]; everything else is rejected
static bool is_safe_filename(std::string_view name)
{
    if (name.empty() || name.size() > 120)
    {
        return false;
    }
    for (unsigned char c : name)
    {
        bool ok = (c >= '0' && c <= '9') ||
                  (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  c == '_' || c == '-';
        if (!ok)
        {
            return false;
        }
    }
    return true;
}

// 从完整 HTML 里提取 <title>...</title> 内容
// Extract <title>...</title> inner text
static std::string extract_title(const std::string &html)
{
    const std::string open  = "<title>";
    const std::string close = "</title>";
    auto p1 = html.find(open);
    if (p1 == std::string::npos)
    {
        return "";
    }
    p1 += open.size();
    auto p2 = html.find(close, p1);
    if (p2 == std::string::npos)
    {
        return "";
    }
    return html.substr(p1, p2 - p1);
}

// 从完整 HTML 里提取 <meta name="xxx" content="..."> 的 content
// Extract content from a named meta tag
static std::string extract_meta(const std::string &html, const std::string &name)
{
    const std::string key = "name=\"" + name + "\"";
    auto p = html.find(key);
    if (p == std::string::npos)
    {
        return "";
    }
    // 只在当前 meta 标签范围内找 content
    // Search for content only inside the enclosing meta tag
    auto tag_begin = html.rfind('<', p);
    auto tag_end   = html.find('>', p);
    if (tag_begin == std::string::npos || tag_end == std::string::npos)
    {
        return "";
    }
    std::string tag = html.substr(tag_begin, tag_end - tag_begin);
    const std::string ckey = "content=\"";
    auto c = tag.find(ckey);
    if (c == std::string::npos)
    {
        return "";
    }
    c += ckey.size();
    auto ce = tag.find('"', c);
    if (ce == std::string::npos)
    {
        return "";
    }
    return tag.substr(c, ce - c);
}

// 从完整 HTML 里提取 <!--editbegin--> ... <!--editend--> 之间的内容
// Extract the editable region between <!--editbegin--> and <!--editend-->
static std::string extract_body(const std::string &html)
{
    const std::string open  = "<!--editbegin-->";
    const std::string close = "<!--editend-->";
    auto p1 = html.find(open);
    if (p1 == std::string::npos)
    {
        return "";
    }
    p1 += open.size();
    auto p2 = html.find(close, p1);
    if (p2 == std::string::npos)
    {
        return html.substr(p1);
    }
    return html.substr(p1, p2 - p1);
}

// 用模板套出完整 HTML：title + keywords + description + canonical + body
// Wrap the page fields into the canonical template
static std::string build_page(const std::string &title,
                              const std::string &keywords,
                              const std::string &description,
                              const std::string &canonical,
                              const std::string &body)
{
    std::string out;
    out.reserve(512 + title.size() + keywords.size() + description.size() + canonical.size() + body.size());
    out.append("<!doctype html>\n");
    out.append("<html lang=\"en\" data-bs-theme=\"auto\">\n");
    out.append("<head>\n");
    out.append("  <meta charset=\"utf-8\">\n");
    out.append("  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n");
    out.append("  <meta name=\"keywords\" content=\"");
    out.append(html_encode(keywords));
    out.append("\">\n");
    out.append("  <meta name=\"description\" content=\"");
    out.append(html_encode(description));
    out.append("\">\n");
    out.append("  <link rel=\"canonical\" href=\"");
    out.append(html_encode(canonical));
    out.append("\" />\n");
    out.append("  <title>");
    out.append(html_encode(title));
    out.append("</title>\n\n");
    out.append("  <link href=\"/assets/dist/css/bootstrap.min.css\" rel=\"stylesheet\">\n");
    out.append("  <link rel=\"stylesheet\" href=\"/assets/icons/font/bootstrap-icons.css\">\n");
    out.append(" \n");
    out.append("</head>\n");
    out.append("<body><!--editbegin-->");
    out.append(body);
    out.append("<!--editend-->\n");
    out.append("<script src=\"/assets/dist/js/bootstrap.bundle.min.js\"></script>\n");
    out.append("<script src=\"/js/jquery.min.js\"></script>\n");
    out.append("</body>\n");
    out.append("</html>\n");
    return out;
}

// 列表页：遍历 subjects/ 下所有 .html/.htm 文件
// List all .html/.htm files under subjects/
//@urlpath(admin_islogin,admin/subjects)
std::string admin_subjects(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    try
    {
        std::string dir = get_subjects_dir(client);
        client.val["alist"].set_array();
        if (dir.size() == 0)
        {
            peer->view("admin/subjects");
            return "";
        }
        obj_val temp;
        for (const auto &entry : fs::directory_iterator(dir))
        {
            if (!fs::is_regular_file(entry.status()))
            {
                continue;
            }
            std::string filename = entry.path().filename().string();
            std::string ext      = entry.path().extension().string();
            if (ext != ".html" && ext != ".htm")
            {
                continue;
            }
            temp["filename"] = filename;
            client.val["alist"].push(temp);
        }
    }
    catch (std::exception &e)
    {
        client.val["code"] = 1;
        client.val["msg"]  = e.what();
    }
    peer->view("admin/subjects");
    return "";
}

// 编辑页：带 ?file=xxx.html 读文件内容；不带则为新建
// Edit page: ?file=xxx.html loads content; no file param means new
//@urlpath(admin_islogin,admin/subjectedit)
std::string admin_subjectedit(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    try
    {
        std::string dir = get_subjects_dir(client);
        client.val["info"].set_object();
        client.val["info"]["filename"]    = "";
        client.val["info"]["title"]       = "";
        client.val["info"]["keywords"]    = "";
        client.val["info"]["description"] = "";
        client.val["info"]["content"]     = "";
        client.val["info"]["isnew"]       = 1;
        client.val["info"]["israw"]       = 0;

        std::string filename = client.get["file"].to_string();
        if (filename.size() > 0)
        {
            // 剥后缀后走白名单校验：?file=xxx.html / xxx.htm / xxx 都合法
            // Strip extension then whitelist: xxx.html / xxx.htm / xxx all pass
            std::string base;
            if (filename.size() > 5 &&
                filename.compare(filename.size() - 5, 5, ".html") == 0)
            {
                base = filename.substr(0, filename.size() - 5);
            }
            else if (filename.size() > 4 &&
                     filename.compare(filename.size() - 4, 4, ".htm") == 0)
            {
                base = filename.substr(0, filename.size() - 4);
            }
            else
            {
                base = filename;
            }
            if (!is_safe_filename(base))
            {
                client.goto_url("/admin/subjects", 3, "文件名非法");
                return "";
            }
            std::string filepath = dir + filename;
            if (!fs::exists(filepath) || !fs::is_regular_file(filepath))
            {
                client.goto_url("/admin/subjects", 3, "文件不存在");
                return "";
            }
            std::ifstream ifs(filepath, std::ios::binary);
            std::stringstream ss;
            ss << ifs.rdbuf();
            std::string html = ss.str();
            client.val["info"]["filename"] = filename;
            client.val["info"]["isnew"]    = 0;
            // 没有 <!--editbegin--> 标记 → raw 模式：原样显示完整文件
            // No <!--editbegin--> marker → raw mode: show the whole file verbatim
            if (html.find("<!--editbegin-->") == std::string::npos)
            {
                client.val["info"]["content"] = html_encode(html);
                client.val["info"]["israw"]   = 1;
            }
            else
            {
                client.val["info"]["title"]       = html_encode(extract_title(html));
                client.val["info"]["keywords"]    = html_encode(extract_meta(html, "keywords"));
                client.val["info"]["description"] = html_encode(extract_meta(html, "description"));
                client.val["info"]["content"]     = html_encode(extract_body(html));
            }
        }
    }
    catch (std::exception &e)
    {
        client.val["code"] = 1;
        client.val["msg"]  = e.what();
    }
    peer->view("admin/subjectedit");
    return "";
}

// 保存：校验后缀 → 校验文件名字符集 → 写盘
// Save: validate extension → validate charset → write file
//@urlpath(admin_islogin,admin/subjectpost)
std::string admin_subjectpost(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        std::string raw_name    = client.post["filename"].to_trim();
        std::string title       = client.post["title"].to_trim();
        std::string keywords    = client.post["keywords"].to_trim();
        std::string description = client.post["description"].to_trim();
        std::string content     = client.post["content"].to_string();
        bool israw              = client.post["israw"].to_int() == 1;

        // 第一步：剥后缀。.html / .htm 接受；其它后缀报错；无后缀直接补 .html
        // Step 1: strip extension. Accept .html/.htm, reject others, auto-append .html when missing
        std::string base;
        if (raw_name.size() > 5 &&
            raw_name.compare(raw_name.size() - 5, 5, ".html") == 0)
        {
            base = raw_name.substr(0, raw_name.size() - 5);
        }
        else if (raw_name.size() > 4 &&
                 raw_name.compare(raw_name.size() - 4, 4, ".htm") == 0)
        {
            base = raw_name.substr(0, raw_name.size() - 4);
        }
        else if (raw_name.find('.') == std::string::npos)
        {
            // 没有任何后缀：直接当 base，后面统一加 .html
            // No extension at all: treat the whole input as the base
            base = raw_name;
        }
        else
        {
            client.goto_url("/admin/subjects", 3, "文件名后缀必须是.html或.htm，或留空自动补.html");
            return "";
        }

        // 第二步：过滤文件名，只允许 0-9 a-z A-Z _ -
        // Step 2: keep only [0-9a-zA-Z_-]
        if (base.empty())
        {
            client.goto_url("/admin/subjects", 3, "文件名不能为空");
            return "";
        }
        for (unsigned char c : base)
        {
            bool ok = (c >= '0' && c <= '9') ||
                      (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') ||
                      c == '_' || c == '-';
            if (!ok)
            {
                client.goto_url("/admin/subjects", 3, "文件名只能包含英文、数字、下划线、中划线");
                return "";
            }
        }

        std::string dir      = get_subjects_dir(client);
        std::string filepath  = dir + base + ".html";

        // canonical 由当前站点域名和文件名生成
        // canonical is derived from the site origin and the file name
        std::string canonical = client.get_hosturl() + "/subjects/" + base + ".html";

        // raw 模式原样写盘；普通模式套模板
        // raw mode writes verbatim; normal mode wraps into the template
        std::string html = israw
                               ? content
                               : build_page(title, keywords, description, canonical, content);

        std::ofstream ofs(filepath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            client.goto_url("/admin/subjects", 3, "写入文件失败");
            return "";
        }
        ofs << html;
        ofs.flush();
        msg = "保存成功！";
    }
    catch (...)
    {
        msg = "操作有误！";
    }
    client.goto_url("/admin/subjects", 3, msg);
    return "";
}

// RawHTML 新建页：纯 textarea，无编辑器，直接粘贴完整 HTML
// RawHTML new page: plain textarea, no editor, paste full HTML directly
//@urlpath(admin_islogin,admin/subjectraw)
std::string admin_subjectraw(std::shared_ptr<httppeer> peer)
{
    peer->view("admin/subjectraw");
    return "";
}

// RawHTML 保存：不套模板，内容直接写盘
// RawHTML save: write content verbatim, no template wrap
//@urlpath(admin_islogin,admin/subjectrawpost)
std::string admin_subjectrawpost(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        std::string raw_name = client.post["filename"].to_trim();
        std::string content  = client.post["content"].to_string();

        // 第一步：剥后缀。.html / .htm 接受；其它后缀报错；无后缀直接补 .html
        // Step 1: strip extension. Accept .html/.htm, reject others, auto-append .html when missing
        std::string base;
        if (raw_name.size() > 5 &&
            raw_name.compare(raw_name.size() - 5, 5, ".html") == 0)
        {
            base = raw_name.substr(0, raw_name.size() - 5);
        }
        else if (raw_name.size() > 4 &&
                 raw_name.compare(raw_name.size() - 4, 4, ".htm") == 0)
        {
            base = raw_name.substr(0, raw_name.size() - 4);
        }
        else if (raw_name.find('.') == std::string::npos)
        {
            base = raw_name;
        }
        else
        {
            client.goto_url("/admin/subjects", 3, "文件名后缀必须是.html或.htm，或留空自动补.html");
            return "";
        }

        // 第二步：白名单过滤 base
        // Step 2: whitelist the base name
        if (base.empty() || !is_safe_filename(base))
        {
            client.goto_url("/admin/subjects", 3, "文件名只能包含英文、数字、下划线、中划线");
            return "";
        }

        std::string dir      = get_subjects_dir(client);
        std::string filepath  = dir + base + ".html";

        std::ofstream ofs(filepath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            client.goto_url("/admin/subjects", 3, "写入文件失败");
            return "";
        }
        ofs << content;
        ofs.flush();
        msg = "保存成功！";
    }
    catch (...)
    {
        msg = "操作有误！";
    }
    client.goto_url("/admin/subjects", 3, msg);
    return "";
}

// llms.txt 编辑页：纯 textarea 编辑
// llms.txt edit page: plain textarea
//@urlpath(admin_islogin,admin/llmstxt)
std::string admin_llmstxt(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    try
    {
        std::string filepath = get_site_root(client) + "llms.txt";
        client.val["info"].set_object();
        client.val["info"]["content"] = "";
        if (fs::exists(filepath) && fs::is_regular_file(filepath))
        {
            std::ifstream ifs(filepath, std::ios::binary);
            std::stringstream ss;
            ss << ifs.rdbuf();
            client.val["info"]["content"] = html_encode(ss.str());
        }
    }
    catch (std::exception &e)
    {
        client.val["code"] = 1;
        client.val["msg"]  = e.what();
    }
    peer->view("admin/llmstxt");
    return "";
}

// llms.txt 保存
// llms.txt save
//@urlpath(admin_islogin,admin/llmstxtpost)
std::string admin_llmstxtpost(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        std::string content  = client.post["content"].to_string();
        std::string filepath  = get_site_root(client) + "llms.txt";
        std::ofstream ofs(filepath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            client.goto_url("/admin/llmstxt", 3, "写入文件失败");
            return "";
        }
        ofs << content;
        ofs.flush();
        msg = "保存成功！";
    }
    catch (...)
    {
        msg = "操作有误！";
    }
    client.goto_url("/admin/llmstxt", 3, msg);
    return "";
}

// 删除文件
// Delete a file
//@urlpath(admin_islogin,admin/subjectdelete)
std::string admin_subjectdelete(std::shared_ptr<httppeer> peer)
{
    httppeer &client = peer->get_peer();
    std::string msg;
    try
    {
        std::string filename = client.get["file"].to_string();
        // 剥后缀后走白名单校验，防止路径穿越
        // Strip extension then whitelist, block any path traversal
        std::string base;
        if (filename.size() > 5 &&
            filename.compare(filename.size() - 5, 5, ".html") == 0)
        {
            base = filename.substr(0, filename.size() - 5);
        }
        else if (filename.size() > 4 &&
                 filename.compare(filename.size() - 4, 4, ".htm") == 0)
        {
            base = filename.substr(0, filename.size() - 4);
        }
        else
        {
            base = filename;
        }
        if (!is_safe_filename(base))
        {
            client.goto_url("/admin/subjects", 3, "文件名非法");
            return "";
        }
        std::string dir      = get_subjects_dir(client);
        std::string filepath = dir + filename;
        std::error_code ec;
        if (fs::exists(filepath) && fs::is_regular_file(filepath))
        {
            fs::remove(filepath, ec);
            msg = ec ? "删除失败！" : "删除成功！";
        }
        else
        {
            msg = "文件不存在！";
        }
    }
    catch (...)
    {
        msg = "操作有误！";
    }
    client.goto_url("/admin/subjects", 3, msg);
    return "";
}

}// namespace http
