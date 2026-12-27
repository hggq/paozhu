/**
 *  @copyright copyright 2022, huang ziquan  All rights reserved.
 *  @author huang ziquan
 *  @author 黄自权
 *  @file templateparse.hpp
 *  @date 2022-03-31
 *
 *  html template to cpp file
 *  Use the <%c and %> tags to include segment of C + + source code
 *
 */

#ifndef PROJECT_TEMPLATEPARSEFILE_HPP
#define PROJECT_TEMPLATEPARSEFILE_HPP

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

#include "utility.hpp"

namespace http
{

namespace fs = std::filesystem;
class viewtemplatefile
{
  public:
    viewtemplatefile(std::string filename_) : filename(std::move(filename_)) {}
    viewtemplatefile() {}
    std::map<std::string, time_t> contrasttime(std::string tagetpath)
    {
        std::map<std::string, time_t> temp;
        for (auto iter = fileslist.begin(); iter != fileslist.end(); iter++)
        {
            fs::path paths      = iter->first;
            std::string extfile = paths.extension().string();

            if (stringcasecmp(extfile, ".html") || stringcasecmp(extfile, ".htm"))
            {
                std::string tempfile;
                tempfile.append(tagetpath);
                paths.replace_extension(".cpp");
                tempfile.append(paths.string());
                auto citer = cachefileslist.find(tempfile);

                if (citer != cachefileslist.end())
                {
                    if (citer->second < iter->second)
                    {
                        temp[iter->first] = iter->second;
                    }
                }
                else
                {
                    temp[iter->first] = iter->second;
                }
            }
        }
        return temp;
    }
    void DisplayDirTree(const fs::path &pathToShow, int level, bool t)
    {
        if (fs::exists(pathToShow) && fs::is_directory(pathToShow))
        {
            auto lead = std::string(level * 3, ' ');
            for (const auto &entry : fs::directory_iterator(pathToShow))
            {
                //auto filename = entry.path().filename();
                if (fs::is_directory(entry.status()))
                {

                    DisplayDirTree(entry, level + 1, t);
                }
                else if (fs::is_regular_file(entry.status()))
                {

                    auto timeEntry = fs::last_write_time(entry);

                    time_t systimeid = std::chrono::duration_cast<std::chrono::seconds>(
                                           timeEntry.time_since_epoch())
                                           .count();
                    if (t)
                    {
                        fileslist[entry.path().string()] = systimeid;
                    }
                    else
                    {
                        cachefileslist[entry.path().string()] = systimeid;
                    }
                }
            }
        }
    }
    void savecpptoh_file()
    {
        std::string includetemp;
        std::map<std::string, std::vector<std::string>> includelist;
        std::string regitem;
        std::string filename_methold, regtemp;
        std::string filename_namespace;
        std::vector<std::string> pathlists;

        for (auto iter = fileslist.begin(); iter != fileslist.end(); iter++)
        {
            fs::path paths       = iter->first;
            std::string extfile  = paths.extension().string();
            std::string filename_a = iter->first;

            bool is_htm = stringcasecmp(extfile, ".htm");
            bool is_html = stringcasecmp(extfile, ".html");

            if (!is_html && !is_htm)
            {
                continue;
            }

            filename_methold.clear();
            filename_namespace.clear();
            regtemp.clear();
            pathlists.clear();

            // Parse filename to namespace + method
            for (unsigned int ii = 0; ii < filename_a.size(); ii++)
            {
                if (filename_a[ii] == '.')
                {
                    break;
                }
                if (filename_a[ii] == '/')
                {
                    if (filename_methold.size() > 0)
                    {
                        if (ii > 5)
                        {
                            pathlists.push_back(filename_methold);
                        }
                    }
                    filename_methold.clear();
                    continue;
                }
                filename_methold.push_back(filename_a[ii]);
            }
            filename_namespace.append(" ");
            for (unsigned int i = 0; i < pathlists.size(); i++)
            {
                regtemp.append(pathlists[i]);
                regtemp.append("/");

                if (i > 0)
                {
                    filename_namespace.append("::");
                }

                filename_namespace.append(pathlists[i]);
            }

            // .htm: read first line param decl
            std::string htm_params;
            if (is_htm)
            {
                FILE *fp = fopen(filename_a.c_str(), "rb");
                if (fp)
                {
                    fseek(fp, 0, SEEK_END);
                    int sz = ftell(fp);
                    fseek(fp, 0, SEEK_SET);
                    std::string buf(sz, '\0');
                    size_t nread = fread(&buf[0], 1, sz, fp);
                    fclose(fp);
                    if (nread != (size_t)sz)
                    {
                        std::cerr << "templateparsefile: short read on " << filename_a << "\n";
                    }
                    else
                    {
                        auto nl = buf.find('\n');
                        if (nl != std::string::npos)
                        {
                            auto line_end = nl;
                            if (line_end > 0 && buf[line_end - 1] == '\r') line_end--;
                            htm_params = buf.substr(0, line_end);
                        }
                    }
                }
            }

            if (is_htm)
            {
                // new-style .htm: void fn(first_line_params); declaration only in viewsrc.h
                filename_a = "\n\tvoid ";
                filename_a.append(filename_methold);
                filename_a.append("(");
                filename_a.append(htm_params);
                filename_a.append(");");
                includelist[filename_namespace].push_back(filename_a);
                // NO VIEW_REG for .htm
            }
            else
            {
                // old-style .html: std::string fn(view_param&, obj_val&) + VIEW_REG
                regtemp.append(filename_methold);

                filename_a = "\n\tstd::string ";
                filename_a.append(filename_methold);
                filename_a.append("(const struct view_param &vinfo,http::obj_val &obj);");

                includelist[filename_namespace].push_back(filename_a);

                filename_a = "\n\t_viewmetholdreg.emplace(\"";
                filename_a.append(regtemp);
                filename_a.append("\",http::view::");

                filename_namespace.clear();
                for (unsigned int i = 0; i < pathlists.size(); i++)
                {
                    filename_namespace.append(pathlists[i]);
                    filename_namespace.append("::");
                }
                filename_namespace.append(filename_methold);

                filename_a.append(filename_namespace);
                filename_a.append(");");
                regitem.append(filename_a);
            }
        }

        std::string includefilename = sofilename + "viewsrc.h";
        std::string regfilefilename = sofilename + "regviewmethod.hpp";

        std::string content;

        content = R"(#ifndef __HTTP_REG_VIEW_METHOD_HPP
#define __HTTP_REG_VIEW_METHOD_HPP

#if defined(_MSC_VER) && (_MSC_VER >= 1200)
#pragma once
#endif // defined(_MSC_VER) && (_MSC_VER >= 1200)

#include<string>
#include<map>
#include<functional>
#include "request.h"
#include "viewso_param.h"
#include "viewmethold_reg.h"
#include "viewsrc.h"

namespace http
{
  void _initview_method_regto(VIEW_REG  &_viewmetholdreg)
  {
            )";
        content.append(regitem);
        content.append("\n");
        content.append("\n\t} \n}\n#endif");

        write_file_if_changed(regfilefilename, content);

        content.clear();
        content =
            "#pragma "
            "once\n#include<string>\n#include<map>\n#include<functional>\n#include "
            "\"request.h\"\n#include \"viewso_param.h\"\n";
        content = R"(#ifndef __HTTP_VIEWSRC_ALL_METHOD_H
#define __HTTP_VIEWSRC_ALL_METHOD_H

#if defined(_MSC_VER) && (_MSC_VER >= 1200)
#pragma once
#endif // defined(_MSC_VER) && (_MSC_VER >= 1200)

#include<string>
#include<map>
#include<functional>
#include "request.h"
#include "viewso_param.h"

)";

        // Collect <%c #include "xxx" %> from all .htm templates, dedup, append to viewsrc.h
        {
            std::vector<std::string> htm_incs;
            for (auto iter = fileslist.begin(); iter != fileslist.end(); iter++)
            {
                fs::path p = iter->first;
                if (!stringcasecmp(p.extension().string(), ".htm")) continue;
                FILE *fp = fopen(iter->first.c_str(), "rb");
                if (!fp) continue;
                fseek(fp, 0, SEEK_END); int sz = ftell(fp); fseek(fp, 0, SEEK_SET);
                std::string buf(sz, '\0');
                size_t nread = fread(&buf[0], 1, sz, fp);
                fclose(fp);
                if (nread != (size_t)sz)
                {
                    std::cerr << "templateparsefile: short read on " << iter->first << "\n";
                    continue;
                }
                std::size_t pos = 0;
                while ((pos = buf.find("<%c", pos)) != std::string::npos)
                {
                    auto start = pos + 3;
                    auto end = buf.find("%>", start);
                    if (end == std::string::npos) break;
                    auto code = buf.substr(start, end - start);
                    auto ip = code.find("#include");
                    if (ip != std::string::npos)
                    {
                        auto q1 = code.find('"', ip);
                        auto q2 = code.find('"', q1 + 1);
                        if (q1 != std::string::npos && q2 != std::string::npos)
                        {
                            std::string inc = code.substr(q1 + 1, q2 - q1 - 1);
                            if (std::find(htm_incs.begin(), htm_incs.end(), inc) == htm_incs.end())
                                htm_incs.push_back(inc);
                        }
                    }
                    pos = end + 2;
                }
            }
            for (auto &h : htm_incs)
            {
                content += "#include \"";
                content += h;
                content += "\"\n";
            }
            if (!htm_incs.empty()) content += "\n";
        }

        content.append("namespace http { \n");
        content.append("namespace view { \n");

        for (auto [first, second] : includelist)
        {
            content.append("\nnamespace ");
            content.append(first);
            content.append("{ \n");

            for (unsigned int i = 0; i < second.size(); i++)
            {
                content.append(second[i]);
            }
            content.append("\n}\n");
        }

        content.append(includetemp);
        content.append("\n");
        content.append("\n}\n");

        content.append("\n}\n#endif");

        write_file_if_changed(includefilename, content);
    }
    std::string viewgetgmtdatetime(time_t inputtime = 0)
    {
        time_t curr_time;
        if (inputtime == 0)
        {
            curr_time = time((time_t *)NULL);
        }
        else
        {
            curr_time = inputtime;
        }
        tm *timeInfo;

        char timestr[30] = {'\0'};
        timeInfo         = gmtime(&curr_time);
        strftime(timestr, sizeof(timestr), "%a, %d %b %Y %H:%M:%S GMT", timeInfo);

        std::string temp(timestr);
        return temp;
    }
    // 从父模板路径向上找到 view 根目录，用于判断 include_sub 指向的子模板类型。
    static fs::path find_view_root(const fs::path &file)
    {
        fs::path dir = file.parent_path();
        while (!dir.empty() && dir.has_filename())
        {
            if (stringcasecmp(dir.filename().string(), "view"))
            {
                return dir;
            }
            dir = dir.parent_path();
        }
        return fs::path();
    }
    // 子模板跟随自身扩展名；找不到文件时回退到父模板类型，保持旧行为。
    bool include_sub_is_htm(const std::string &modelname, bool fallback) const
    {
        const fs::path root = find_view_root(fs::path(filename));
        if (root.empty() || modelname.empty())
        {
            return fallback;
        }
        const fs::path base = root / modelname;
        for (const char *ext : {".htm", ".html"})
        {
            fs::path candidate = base;
            candidate += ext;
            std::error_code ec;
            if (fs::exists(candidate, ec) && !ec)
            {
                return stringcasecmp(ext, ".htm");
            }
        }
        return fallback;
    }
    void reset()
    {
        filename.clear();
        savefilename.clear();
        viewcontent.clear();
        value.clear();
        parsefile.clear();
        custrominclude.clear();
        first_line_params.clear();
        is_htm_path = false;
        codein = true;

        fileslist.clear();
        cachefileslist.clear();
        compiler.clear();
        sofilename.clear();
    }
    bool parseto(std::string file, std::string dest)
    {
        filename = std::move(file);
        if (filename.empty())
        {
            return false;
        }
        // detect .htm vs .html（与 contrasttime / savecpptoh_file 里的 stringcasecmp 保持同一判据，
        // 否则 .Htm 这类文件名会得到"头里新签名、cpp 里旧签名"的错配）
        fs::path p(filename);
        std::string ext = p.extension().string();
        is_htm_path = (ext.size() > 0 && stringcasecmp(ext, ".htm"));

        doparse_hcppfile();
        savefilename = dest;
        templatefiletoframe_hcpp();
        return true;
    }
    bool parse(std::string file)
    {
        filename = std::move(file);
        if (filename.empty())
        {
            return false;
        }
        doparse_hcppfile();

        return true;
    }
    bool parse()
    {
        if (filename.empty())
        {
            return false;
        }

        doparse_hcppfile();

        return true;
    }

    void doparse_hcppfile()
    {

        FILE *fp = fopen(filename.c_str(), "rb");
        if (fp)
        {
            fseek(fp, 0, SEEK_END);
            int n = ftell(fp);
            fseek(fp, 0, SEEK_SET);

            viewcontent.resize(n);
            auto nread = fread(&viewcontent[0], 1, n, fp);
            viewcontent.resize(nread);
            fclose(fp);
        }
        else
        {
            return;
        }

        // .htm: strip first line (param decl like "std::string &out, const Type &param")
        std::size_t scan_start = 0;
        if (is_htm_path)
        {
            auto nl = viewcontent.find('\n');
            if (nl != std::string::npos)
            {
                // strip \r if present before \n
                auto line_end = nl;
                if (line_end > 0 && viewcontent[line_end - 1] == '\r')
                {
                    line_end--;
                }
                first_line_params = viewcontent.substr(0, line_end);
                scan_start = nl + 1;
            }
        }

        std::string filename_methold;
        std::string filename_namespace;

        int j = filename.size() - 1;
        for (; j > 0; j--)
        {
            if (filename[j] == '.')
            {
                filename_methold.clear();
                continue;
            }
            if (filename[j] == '/')
            {
                j--;
                break;
            }
            filename_methold.push_back(filename[j]);
        }
        std::reverse(filename_methold.begin(), filename_methold.end());

        for (; j > 0; j--)
        {
            if (filename[j] == '.')
            {
                continue;
            }
            if (filename[j] == '/')
            {

                break;
            }
            filename_namespace.push_back(filename[j]);
        }
        std::reverse(filename_namespace.begin(), filename_namespace.end());
        filename_namespace.append("::");
        filename_namespace.append(filename_methold);
        for (unsigned int i = scan_start; i < viewcontent.size(); i++)
        {

            if (codein && viewcontent[i] == '<' && viewcontent[i + 1] == '%' &&
                viewcontent[i + 2] == 'c')
            {
                i += 3;
                if (viewcontent[i] == '+')
                {
                    i++;
                }
                if (viewcontent[i] == '+')
                {
                    i++;
                }
                // flush accumulated plain text as echo<< or out +=
                if (!value.empty()) flush_plain_text();
                codein = false;
                i -= 1;

                continue;
            }
            else if (codein && viewcontent[i] == '<' && viewcontent[i + 1] == '%' &&
                     viewcontent[i + 2] == 0x20)
            {
                i += 3;
                if (viewcontent[i] == 'c' && viewcontent[i + 1] == ' ')
                {
                    i += 2;
                }

                if (!value.empty()) flush_plain_text();
                codein = false;
                i -= 1;

                continue;
            }
            else if (codein && viewcontent[i] == '<' && viewcontent[i + 1] == '%' &&
                     viewcontent[i + 2] == 0x0A)
            {
                i += 3;
                if (viewcontent[i] == 'c' && viewcontent[i + 1] == ' ')
                {
                    i += 2;
                }

                if (!value.empty()) flush_plain_text();
                codein = false;
                i -= 1;

                continue;
            }
            else if (codein && viewcontent[i] == '<' && viewcontent[i + 1] == '%' &&
                     viewcontent[i + 2] == 0x0D)
            {
                i += 3;
                if (viewcontent[i] == 'c' && viewcontent[i + 1] == ' ')
                {
                    i += 2;
                }

                if (!value.empty()) flush_plain_text();
                codein = false;
                i -= 1;

                continue;
            }

            if (viewcontent[i] == '%' && viewcontent[i + 1] == '>' && !codein)
            {
                parsefile.append(value);
                codein = true;
                i += 1;
                value.clear();
                if (viewcontent[i + 1] == 0x0A)
                {
                    i++;
                }
                continue;
            }
            if (codein)
            {
                if (viewcontent[i] == '"')
                {
                    value.push_back(0x5C);
                }
                if (viewcontent[i] == 0x5C)
                {
                    value.push_back(0x5C);
                }

                if (viewcontent[i] == 0x0D)
                {
                    value.push_back(0x5C);
                    value.push_back('r');
                }
                else if (viewcontent[i] == 0x0A)
                {
                    value.push_back(0x5C);
                    value.push_back('n');
                }
                else if (viewcontent[i] == 0x09)
                {
                    value.push_back(0x5C);
                    value.push_back('t');
                }
                else
                {
                    value.push_back(viewcontent[i]);
                }
            }
            else
            {
                // include_sub("aa/bbb",obj);
                if (viewcontent[i] == 'i' && viewcontent[i + 1] == 'n' &&
                    viewcontent[i + 2] == 'c')
                {

                    if (viewcontent[i + 3] == 'l' && viewcontent[i + 4] == 'u' &&
                        viewcontent[i + 5] == 'd')
                    {

                        if (viewcontent[i + 6] == 'e' && viewcontent[i + 7] == '_' &&
                            viewcontent[i + 8] == 's')
                        {

                            if (viewcontent[i + 9] == 'u' && viewcontent[i + 10] == 'b' &&
                                viewcontent[i + 11] == '(')
                            {

                                // echo<<render["view"]("show/after")(obj);
                                unsigned int jj = i + 11;
                                int nn          = 00;

                                if (viewcontent[jj] == '(')
                                {
                                    jj++;
                                }
                                if (viewcontent[jj] == 0x20)
                                {
                                    jj++;
                                }
                                if (viewcontent[jj] == 0x22)
                                {
                                    jj++;
                                }
                                // .html 子模板：std::string fn(const view_param&, obj_val&)，结果流进 echo。
                                // .htm    子模板：void fn(std::string &out, ...)，首参传 out，直接往同一个缓冲尾追。
                                auto peek_sub_name = [&]() {
                                    std::string n;
                                    for (unsigned int k = jj; k < viewcontent.size(); ++k)
                                    {
                                        if (viewcontent[k] == 0x22)
                                        {
                                            break;
                                        }
                                        n.push_back(viewcontent[k]);
                                    }
                                    return n;
                                };
                                const bool sub_is_htm = include_sub_is_htm(peek_sub_name(), is_htm_path);
                                if (sub_is_htm)
                                {
                                    value.append(" \t\t\ttry{ http::view::");
                                }
                                else
                                {
                                    value.append(" \t\t\ttry{ echo<<http::view::");
                                }
                                // value.append(filename_namespace);
                                // value.append("(vinfo.viewsopath+\"");

                                std::string tempmodelname;
                                for (; jj < viewcontent.size(); jj++)
                                {
                                    if (viewcontent[jj] == 0x22)
                                    {
                                        jj++;
                                        break;
                                    }
                                    if (viewcontent[jj] == '/')
                                    {
                                        value.append("::");
                                        tempmodelname.push_back(viewcontent[jj]);
                                        continue;
                                    }
                                    nn++;
                                    if (nn > 72)
                                    {
                                        if (sub_is_htm)
                                        {
                                            value.append("(out);  }catch (std::exception& e)   { "
                                                         "         out += "
                                                         "\"--- include_sub ");
                                        }
                                        else
                                        {
                                            value.append("(vinfo,obj);  }catch (std::exception& e)   { "
                                                         "         echo<< "
                                                         "\"--- include_sub ");
                                        }
                                        value.append(tempmodelname);
                                        value.append(" error ---\";  }");
                                        nn = 0;
                                        break;
                                    }
                                    value.push_back(viewcontent[jj]);
                                    tempmodelname.push_back(viewcontent[jj]);
                                }
                                if (nn > 0)
                                {
                                    if (sub_is_htm)
                                    {
                                        value.append("(out,");
                                    }
                                    else
                                    {
                                        value.append("(vinfo,");
                                    }
                                    if (viewcontent[jj] == ',')
                                    {
                                        jj++;
                                    }

                                    for (; jj < viewcontent.size(); jj++)
                                    {
                                        if (viewcontent[jj] == 0x3B)
                                        {
                                            value.append(";");
                                            jj++;

                                            break;
                                        }

                                        value.push_back(viewcontent[jj]);
                                    }
                                    i = jj;
                                    if (sub_is_htm)
                                    {
                                        value.append(" }catch (std::exception& e)   {          "
                                                     "out += \"--- include_sub ");
                                    }
                                    else
                                    {
                                        value.append(" }catch (std::exception& e)   {          "
                                                     "echo<< \"--- include_sub ");
                                    }
                                    value.append(tempmodelname);
                                    value.append(" error ---\";  }");
                                    continue;
                                }
                            }
                        }
                    }
                }
                else if (viewcontent[i] == '#' && viewcontent[i + 1] == 'i' &&
                         viewcontent[i + 2] == 'n' && viewcontent[i + 3] == 'c')
                {

                    if (viewcontent[i + 4] == 'l' && viewcontent[i + 5] == 'u' &&
                        viewcontent[i + 6] == 'd' && viewcontent[i + 7] == 'e')
                    {
                        unsigned int jj = i + 8;
                        for (; jj < viewcontent.size(); jj++)
                        {
                            if (viewcontent[jj] != 0x20)
                            {
                                break;
                            }
                        }
                        custrominclude.append("\n#include ");
                        for (; jj < viewcontent.size(); jj++)
                        {
                            if (viewcontent[jj] == 0x20)
                            {
                                break;
                            }

                            custrominclude.push_back(viewcontent[jj]);
                        }
                        custrominclude.append("\n");
                        i = jj;
                        continue;
                    }
                }

                value.push_back(viewcontent[i]);
            }
        }
        if (!value.empty())
        {
            flush_plain_text();
        }
    }

    // Append accumulated plain text as echo<< (old .html) or out += (new .htm)
    void flush_plain_text()
    {
        if (is_htm_path)
        {
            parsefile.append("\n\t\tout += \"");
            parsefile.append(value);
            parsefile.append("\";\n");
        }
        else
        {
            parsefile.append("\r\n \t\t\t echo<<\"");
            parsefile.append(value);
            parsefile.append("\";\r\n");
        }
        value.clear();
    }

    void templatefiletoframe_hcpp(std::string savefile = "")
    {

        if (savefilename.size() == 0)
        {
            if (savefile.size() == 0)
            {
                return;
            }
            savefilename = savefile;
        }

        std::string filename_methold;
        std::string filename_namespace;

        int j = savefilename.size() - 1;
        for (; j > 0; j--)
        {
            if (savefilename[j] == '.')
            {
                filename_methold.clear();
                continue;
            }
            if (savefilename[j] == '/')
            {
                j--;
                break;
            }
            filename_methold.push_back(savefilename[j]);
        }

        std::reverse(filename_methold.begin(), filename_methold.end());
        for (; j > 0; j--)
        {
            if (savefilename[j] == '.')
            {
                continue;
            }
            if (savefilename[j] == '/')
            {
                break;
            }
            filename_namespace.push_back(savefilename[j]);
        }

        std::reverse(filename_namespace.begin(), filename_namespace.end());

        std::string tempsv;
        for (; j > 0; j--)
        {
            if (savefilename[j] == '/')
            {
                continue;
            }
            break;
        }
        for (; j > 0; j--)
        {
            if (savefilename[j] == '.')
            {
                continue;
            }
            if (savefilename[j] == '/')
            {

                break;
            }
            tempsv.push_back(savefilename[j]);
        }

        std::reverse(tempsv.begin(), tempsv.end());

        if (tempsv.size() > 0 && tempsv != "view")
        {
            tempsv.append("::");
            tempsv.append(filename_namespace);
            filename_namespace = tempsv;

            //check three level directory
            tempsv.clear();
            for (; j > 0; j--)
            {
                if (savefilename[j] == '/')
                {
                    continue;
                }
                break;
            }
            for (; j > 0; j--)
            {
                if (savefilename[j] == '.')
                {
                    continue;
                }
                if (savefilename[j] == '/')
                {

                    break;
                }
                tempsv.push_back(savefilename[j]);
            }
            std::reverse(tempsv.begin(), tempsv.end());
            if (tempsv.size() > 0 && tempsv != "view")
            {
                tempsv.append("::");
                tempsv.append(filename_namespace);
                filename_namespace = tempsv;
            }

        }

        fs::path paths = savefilename;
        fs::path mulu  = paths.remove_filename();
        fs::create_directories(mulu);
        fs::permissions(mulu,
                        fs::perms::owner_all | fs::perms::group_all |
                            fs::perms::others_read,
                        fs::perm_options::add);

        std::string filecontent;

        std::string headtxt = R"(#include<iostream>
#include <cstdio>
#include <string>
#include <sstream>
#include <map> 
#include <vector>
#include <ctime>
#include <array>
#include <sys/stat.h>
#include <cstdlib>
#include "request.h"
#include "datetime.h"
#include "cookie.h"
#include "urlcode.h"
#include "loadviewso.h"
#include "viewso_param.h"
#include "http_so_common_api.h"
#include "viewsrc.h"
)";
        // For .htm: put custrominclude BEFORE hard-coded includes, so
        // param type headers (e.g. fortune_row.h) are visible to viewsrc.h declarations.
        if (is_htm_path && custrominclude.size() > 0)
        {
            filecontent.append(custrominclude);
            filecontent.append("\n");
        }
        filecontent.append(headtxt);

        if (!is_htm_path && custrominclude.size() > 0)
        {
            filecontent.append(custrominclude);
        }

        headtxt = "//This file create by paozhu";

        headtxt.append("\nnamespace http {\n");
        headtxt.append("\nnamespace view {\n");
        headtxt.append("\tnamespace ");
        headtxt.append(filename_namespace);
        headtxt.append("{\n");

        std::string middle_wrap;
        std::string endtxt;

        if (is_htm_path)
        {
            // new-style: void fn(first_line_params)
            headtxt.append("\t\tvoid ");
            headtxt.append(filename_methold);
            headtxt.append("(");
            headtxt.append(first_line_params);
            headtxt.append(")\n\t\t{\n ");

            // no ostringstream, no try/catch, parsefile already contains out += "..."
            middle_wrap = "";
            endtxt = "\n\t\t}\n\n\t\t}\n\t}\n}\n";
        }
        else
        {
            // old-style: std::string fn(view_param&, obj_val&)
            headtxt.append(" \t\t std::string ");
            headtxt.append(filename_methold);
            headtxt.append("([[maybe_unused]] const struct view_param "
                           "&vinfo,[[maybe_unused]] http::obj_val &obj)\n\t\t\t{\n ");

            middle_wrap = R"(
                     std::ostringstream echo;
                     try
                     {
                    
        )";
            endtxt = R"(
                    }
                    catch(const char *e)
                    {
                        echo << e;
                        return echo.str();
                    }
                  return echo.str();
             }

         }
        }
       }
    )";
        }

        filecontent.append(headtxt);
        filecontent.append(middle_wrap);
        filecontent.append(parsefile);
        filecontent.append(endtxt);

        if (write_file_if_changed(savefilename, filecontent, filename))
        {
            fs::permissions(savefilename,
                            fs::perms::owner_all | fs::perms::group_all |
                                fs::perms::others_read | fs::perms::others_write,
                            fs::perm_options::add);
        }
    }

  public:
    std::map<std::string, time_t> fileslist;
    std::map<std::string, time_t> cachefileslist;
    std::string compiler;
    std::string sofilename;
    // .htm uses new-style template (void fn(std::string&, const Type&));
    // .html keeps old style (std::string fn(view_param&, obj_val&))
    bool is_htm_path = false;

  private:
    std::string filename;
    std::string savefilename;
    std::string viewcontent;
    std::string value;
    std::string parsefile;
    std::string custrominclude;
    std::string first_line_params;   // first line of .htm: param decl
    bool codein = true;
};
}// namespace http
#endif// PROJECT_TEMPLATEPARSE_HPP
