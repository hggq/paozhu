/*
 *  @author 黄自权 huangziquan
 *  @date 2023-04-24
 *  @dest struct json reflect file
 */
#pragma once
#include <map>
#include <vector>
#include <string>
#include <iostream>
#include <filesystem>

namespace fs = std::filesystem;

struct obj_reflect_type
{
    std::string name;
    std::string type;
    std::string value;
    std::vector<std::pair<std::string, std::string>> mapvalue;
    std::vector<std::string> listvalue;
    std::string inputalias;
    std::string outputalias;
    std::string varname;
    std::string namespacename;
    std::vector<obj_reflect_type> children;
    unsigned char typevalue;// 0 null 1 struct 2 class 3 func  10 float 11 double 12 char 13 unsigned char 14 long long
                            // 15 unsigned long long  16 int 17 unsigned  20 string 21 vector 22 map 23 array 30 other
    bool ispublic = true;   // 0 public 1 private
    bool has_view = false;  // 注解带 view(...)：生成零拷贝 view struct + encode 重载 + 范围编码入口
    std::vector<std::string> view_computed;
    // void display(int level = 0) { level = 1; }
};

// True only for a user-defined reflect struct field type (not builtin/std/struct/class/rawjson).
inline bool is_user_reflect_type(const std::string &t)
{
    if (t.empty() || t == "struct" || t == "class" || t == "rawjson")
    {
        return false;
    }
    if (t.rfind("std::", 0) == 0)
    {
        return false;
    }
    static const char *builtins[] = {
        "unsigned int", "unsigned char", "int", "char", "unsigned long long", "long long",
        "float", "double", "bool", "long", "short", "unsigned", "signed", "size_t", "void"};
    for (const char *b : builtins)
    {
        if (t == b)
        {
            return false;
        }
    }
    // must look like a plain identifier / qualified name (no spaces, template args, arrays)
    for (char c : t)
    {
        if (c == ' ' || c == '\t' || c == '<' || c == '>' || c == '[' || c == ']' || c == ',' || c == '*')
        {
            return false;
        }
    }
    return true;
}

class typejsonfiles
{
  public:
    std::vector<std::string> readallfile(const std::string &methodpath)
    {
        fs::path tagetpath = methodpath;
        std::vector<std::string> temp;
        if (fs::exists(tagetpath) && fs::is_directory(tagetpath))
        {

            for (const auto &entry : fs::directory_iterator(tagetpath))
            {
                auto filename = entry.path().filename().string();
                if (fs::is_regular_file(entry.status()))
                {
                    std::string ext = entry.path().extension().string();
                    if (ext == ".h")
                    {
                        temp.emplace_back(filename.substr(0, filename.size() - 2));
                    }
                }
                else if (fs::is_directory(entry.status()))
                {
                    std::string ext;
                    if (methodpath.back() == '/')
                    {

                        ext.append(methodpath);
                        ext.append(filename);
                    }
                    else
                    {
                        ext.append(methodpath);
                        ext.append("/");
                        ext.append(filename);
                    }
                    std::vector<std::string> directory_temp = readallfile(ext);
                    if (directory_temp.size() > 0)
                    {
                        for (unsigned int j = 0; j < directory_temp.size(); j++)
                        {
                            ext.clear();
                            ext.append(filename);
                            ext.append("/");
                            ext.append(directory_temp[j]);
                            temp.emplace_back(ext);
                        }
                    }
                }
            }
        }
        return temp;
    }
    std::vector<struct obj_reflect_type> pickreflectfile(const std::string &methodpathfile)
    {
        std::vector<struct obj_reflect_type> temp;
        std::unique_ptr<std::FILE, int (*)(std::FILE *)> fp(std::fopen(methodpathfile.c_str(), "rb"), std::fclose);

        if (!fp.get())
        {
            return temp;
        }

        std::string filecontent;
        std::string namespacename;

        fseek(fp.get(), 0, SEEK_END);
        long file_size_raw = ftell(fp.get());
        fseek(fp.get(), 0, SEEK_SET);

        if (file_size_raw <= 0)
        {
            return temp;
        }

        unsigned long long file_size = static_cast<unsigned long long>(file_size_raw);

        filecontent.resize(file_size);
        file_size = fread(&filecontent[0], 1, file_size, fp.get());
        filecontent.resize(file_size);

        for (unsigned int i = 0; i < filecontent.size(); i++)
        {
            if (filecontent[i] == '/')
            {
                if ((i + 1) < filecontent.size() && filecontent[i + 1] == '*')
                {
                    i += 2;
                    for (; i < filecontent.size(); i++)
                    {
                        if (filecontent[i] == '*')
                        {
                            if ((i + 1) < filecontent.size() && filecontent[i + 1] == '/')
                            {
                                i += 2;
                                break;
                            }
                        }
                    }
                }
                else if ((i + 1) < filecontent.size() && filecontent[i + 1] == '/')
                {
                    for (; i < filecontent.size(); i++)
                    {
                        if (filecontent[i] == 0x0A)
                        {
                            i++;

                            if (i < filecontent.size() && filecontent[i] == 0x0D)
                            {
                                i++;
                            }

                            break;
                        }
                    }
                }

                continue;
            }

            // pick namespace
            if ((i + 9) < filecontent.size() && filecontent[i] == 'n' && filecontent[i + 1] == 'a' &&
                filecontent[i + 2] == 'm' && filecontent[i + 3] == 'e' && filecontent[i + 4] == 's' &&
                filecontent[i + 5] == 'p' && filecontent[i + 6] == 'a' && filecontent[i + 7] == 'c' &&
                filecontent[i + 8] == 'e' && filecontent[i + 9] == ' ')
            {
                unsigned j = i + 10;
                for (; j < filecontent.size(); j++)
                {
                    if (filecontent[j] == ' ' || filecontent[j] == '\t')
                    {
                        continue;
                    }
                    break;
                }
                for (; j < filecontent.size(); j++)
                {
                    if (filecontent[j] == ' ' || filecontent[j] == '\t' || filecontent[j] == '{' ||
                        filecontent[j] == 0x0A || filecontent[j] == 0x0D)
                    {
                        break;
                    }
                    namespacename.push_back(filecontent[j]);
                }
                break;
            }
        }

        bool isbegin = true;
        for (unsigned int i = 0; i < filecontent.size(); i++)
        {
            if (isbegin == false)
            {
                if (filecontent[i] == 0x0A)
                {
                    isbegin = true;
                }
                continue;
            }

            // if (filecontent[i] > 0x2F)
            // {
            //     isbegin = false;
            //     continue;
            // }
            ////@reflect
            if ((i + 6) < filecontent.size() && filecontent[i] == '/' && filecontent[i + 1] == '/' &&
                filecontent[i + 2] == '@' && filecontent[i + 3] == 'r' && filecontent[i + 4] == 'e' &&
                filecontent[i + 5] == 'f' && filecontent[i + 6] == 'l')
            {
                if ((i + 14) < filecontent.size() && filecontent[i + 7] == 'e' && filecontent[i + 8] == 'c' &&
                    filecontent[i + 9] == 't' && filecontent[i + 10] == ' ' && filecontent[i + 11] == 'j' &&
                    filecontent[i + 12] == 's' && filecontent[i + 13] == 'o' && filecontent[i + 14] == 'n')
                {
                    std::string prename;
                    std::string tempname;
                    unsigned int j = i + 15;
                    unsigned int annotebegin = j;
                    unsigned int annoteend   = j;
                    for (; j < filecontent.size(); j++)
                    {
                        if (filecontent[j] == 0x0A)
                        {
                            annoteend = j;
                            j++;

                            if (j < filecontent.size() && filecontent[j] == 0x0D)
                            {
                                j++;
                            }

                            break;
                        }
                    }

                    auto [newoffset, a] = processclass(filecontent, j);
                    i                   = newoffset;

                    auto [objendoffset, varname] = processvarname(filecontent, i);
                    if (varname.size() > 0)
                    {
                        i = objendoffset;
                    }

                    a.varname       = varname;
                    a.namespacename = namespacename;

                    std::string annote = filecontent.substr(annotebegin, annoteend - annotebegin);
                    // 逐处匹配 "view"，要求词首（行首/空白）且词尾是空白或 '('：
                    // 防止 preview/review 吞掉后面的真 view(...)，也防止 viewable(x) 误触发
                    std::size_t vp = std::string::npos;
                    for (std::size_t k = annote.find("view"); k != std::string::npos; k = annote.find("view", k + 1))
                    {
                        bool head_ok = (k == 0 || annote[k - 1] == ' ' || annote[k - 1] == '\t');
                        char nx      = (k + 4 < annote.size()) ? annote[k + 4] : ' ';
                        bool tail_ok = (nx == ' ' || nx == '\t' || nx == '(');
                        if (head_ok && tail_ok)
                        {
                            vp = k;
                            break;
                        }
                    }
                    if (vp != std::string::npos)
                    {
                        a.has_view = true;
                        std::size_t op = annote.find('(', vp);
                        if (op != std::string::npos)
                        {
                            std::size_t cp = annote.find(')', op);
                            if (cp != std::string::npos)
                            {
                                std::size_t pos = op + 1;
                                while (pos < cp)
                                {
                                    std::size_t sep = annote.find(',', pos);
                                    if (sep == std::string::npos || sep > cp)
                                    {
                                        sep = cp;
                                    }
                                    std::string fname = annote.substr(pos, sep - pos);
                                    while (!fname.empty() && (fname.front() == ' ' || fname.front() == '\t'))
                                    {
                                        fname.erase(fname.begin());
                                    }
                                    while (!fname.empty() && (fname.back() == ' ' || fname.back() == '\t'))
                                    {
                                        fname.pop_back();
                                    }
                                    if (!fname.empty())
                                    {
                                        bool vfound = false;
                                        for (auto &ch : a.children)
                                        {
                                            if (ch.name == fname)
                                            {
                                                vfound = true;
                                                break;
                                            }
                                        }
                                        if (vfound)
                                        {
                                            // 重名字段只收一次，避免 view(total,total) 在头里生成重复成员
                                            bool vdup = false;
                                            for (const std::string &old : a.view_computed)
                                            {
                                                if (old == fname)
                                                {
                                                    vdup = true;
                                                    break;
                                                }
                                            }
                                            if (!vdup)
                                            {
                                                a.view_computed.push_back(fname);
                                            }
                                        }
                                        else
                                        {
                                            std::cout << "[REFLECT-WARN] view field not found: " << fname
                                                      << " in " << a.name << "\n";
                                        }
                                    }
                                    pos = sep + 1;
                                }
                            }
                        }
                    }

                    // rawjson(字段名,...)：声明成 std::string 的字段按 JSON 原文透传。
                    // encode 直接 append（空串出 null），decode 与 DB 填充分支都只做字节拷贝、不解析。
                    // 词首/词尾守卫与 view(...) 同理，防止 rawjsonx / myrawjson 误触发。
                    std::size_t rp = std::string::npos;
                    for (std::size_t k = annote.find("rawjson"); k != std::string::npos;
                         k              = annote.find("rawjson", k + 1))
                    {
                        bool head_ok = (k == 0 || annote[k - 1] == ' ' || annote[k - 1] == '\t');
                        char nx      = (k + 7 < annote.size()) ? annote[k + 7] : ' ';
                        bool tail_ok = (nx == ' ' || nx == '\t' || nx == '(');
                        if (head_ok && tail_ok)
                        {
                            rp = k;
                            break;
                        }
                    }
                    if (rp != std::string::npos)
                    {
                        std::size_t rop = annote.find('(', rp);
                        if (rop != std::string::npos)
                        {
                            std::size_t rcp = annote.find(')', rop);
                            if (rcp != std::string::npos)
                            {
                                std::size_t rpos = rop + 1;
                                while (rpos < rcp)
                                {
                                    std::size_t sep = annote.find(',', rpos);
                                    if (sep == std::string::npos || sep > rcp)
                                    {
                                        sep = rcp;
                                    }
                                    std::string fname = annote.substr(rpos, sep - rpos);
                                    while (!fname.empty() && (fname.front() == ' ' || fname.front() == '\t'))
                                    {
                                        fname.erase(fname.begin());
                                    }
                                    while (!fname.empty() && (fname.back() == ' ' || fname.back() == '\t'))
                                    {
                                        fname.pop_back();
                                    }
                                    if (!fname.empty())
                                    {
                                        // 只认本结构体的顶层字段：内联 struct 子字段的名字在 varname 上
                                        bool rfound = false;
                                        for (auto &ch : a.children)
                                        {
                                            if (ch.name != fname)
                                            {
                                                continue;
                                            }
                                            rfound = true;
                                            if (ch.type != "std::string")
                                            {
                                                jr_add_error(a.name + " rawjson field '" + fname + "' type '" +
                                                             ch.type + "': rawjson needs std::string");
                                            }
                                            else
                                            {
                                                ch.type = "rawjson";
                                            }
                                            break;
                                        }
                                        if (!rfound)
                                        {
                                            jr_add_error(a.name + " rawjson field not found: " + fname);
                                        }
                                    }
                                    rpos = sep + 1;
                                }
                            }
                        }
                    }

                    temp.push_back(a);
                    continue;
                }
            }
        }

        return temp;
    }

    std::tuple<unsigned int, obj_reflect_type> processclass(const std::string &filecontent, unsigned int offset = 0)
    {
        struct obj_reflect_type temp;
        std::string classname;
        for (; offset < filecontent.size(); offset++)
        {
            // struct
            if ((offset + 6) < filecontent.size() && filecontent[offset] == 's' && filecontent[offset + 1] == 't' &&
                filecontent[offset + 2] == 'r' && filecontent[offset + 3] == 'u' && filecontent[offset + 4] == 'c' &&
                filecontent[offset + 5] == 't' && filecontent[offset + 6] == ' ')
            {
                offset = offset + 7;
                for (; offset < filecontent.size(); offset++)
                {
                    bool isalpha = false;
                    if (filecontent[offset] > 0x2F && filecontent[offset] < 0x3A)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] > 0x40 && filecontent[offset] < 0x5B)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] > 0x60 && filecontent[offset] < 0x7B)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] == 0x5F)
                    {
                        isalpha = true;
                    }
                    if (isalpha)
                    {
                        classname.push_back(filecontent[offset]);
                    }
                    else
                    {
                        // name ends at next non-identifier char
                        break;
                    }
                }
                if (classname.empty())
                {
                    // no name after 'struct ', skip
                    continue;
                }
                // Look for '{' or ';' (forward declaration like "struct Foo;")
                bool found_open = false;
                for (; offset < filecontent.size(); offset++)
                {
                    if (filecontent[offset] == '{')
                    {
                        offset++;
                        found_open = true;
                        break;
                    }
                    if (filecontent[offset] == ';')
                    {
                        offset++;
                        break; // forward decl, skip
                    }
                }
                if (!found_open)
                {
                    classname.clear();
                    continue;
                }
                // main content begin
                temp.typevalue = 1;
                temp.type      = "struct";
                break;
            }
            // class
            if ((offset + 5) < filecontent.size() && filecontent[offset] == 'c' && filecontent[offset + 1] == 'l' &&
                filecontent[offset + 2] == 'a' && filecontent[offset + 3] == 's' && filecontent[offset + 4] == 's' &&
                filecontent[offset + 5] == ' ')
            {
                offset = offset + 6;
                for (; offset < filecontent.size(); offset++)
                {
                    bool isalpha = false;
                    if (filecontent[offset] > 0x2F && filecontent[offset] < 0x3A)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] > 0x40 && filecontent[offset] < 0x5B)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] > 0x60 && filecontent[offset] < 0x7B)
                    {
                        isalpha = true;
                    }
                    else if (filecontent[offset] == 0x5F)
                    {
                        isalpha = true;
                    }
                    if (isalpha)
                    {
                        classname.push_back(filecontent[offset]);
                    }
                    else
                    {
                        // name ends at next non-identifier char
                        break;
                    }
                }
                if (classname.empty())
                {
                    // no name after 'class ', skip
                    continue;
                }
                // Look for '{' or ';' (forward declaration like "class Foo;")
                bool found_open = false;
                for (; offset < filecontent.size(); offset++)
                {
                    if (filecontent[offset] == '{')
                    {
                        offset++;
                        found_open = true;
                        break;
                    }
                    if (filecontent[offset] == ';')
                    {
                        offset++;
                        break; // forward decl, skip
                    }
                }
                if (!found_open)
                {
                    classname.clear();
                    continue;
                }
                // main content begin
                temp.typevalue = 2;
                temp.type      = "class";
                break;
            }
        }
        if (classname.size() > 0)
        {
            temp.name     = classname;
            bool ispublic = true;

            if (temp.typevalue == 2)
            {
                ispublic = false;
            }

            for (; offset < filecontent.size();)
            {
                // offset-=1;
                auto [newoffset, linecontent] = readlinecontent(filecontent, offset);
                // offset = newoffset;
                // process class or struct
                // struct
                bool isobj = false;
                if (linecontent.size() > 5 && linecontent[0] == 's' && linecontent[1] == 't' && linecontent[2] == 'r' &&
                    linecontent[3] == 'u' && linecontent[4] == 'c' && linecontent[5] == 't' && linecontent[6] == ' ')
                {
                    isobj = true;
                }
                // class
                if (linecontent.size() > 4 && linecontent[0] == 'c' && linecontent[1] == 'l' && linecontent[2] == 'a' &&
                    linecontent[3] == 's' && linecontent[4] == 's' && linecontent[5] == ' ')
                {
                    isobj = true;
                }
                // public:
                if (linecontent[0] == 'p' && linecontent[1] == 'u' && linecontent[2] == 'b' && linecontent[3] == 'l' &&
                    linecontent[4] == 'i' && linecontent[5] == 'c' && linecontent[6] == ':')
                {
                    ispublic = true;
                    offset   = newoffset;
                    continue;
                }
                else if (linecontent[0] == 'p' && linecontent[1] == 'r' && linecontent[2] == 'i' &&
                         linecontent[3] == 'v' && linecontent[4] == 'a' && linecontent[5] == 't' &&
                         linecontent[6] == 'e' && linecontent[7] == ':')
                {
                    // private
                    ispublic = false;
                    offset   = newoffset;
                    continue;
                }
                if (isobj)
                {
                    offset              = newoffset - linecontent.size() - 1;
                    auto [offsetnew, a] = processclass(filecontent, offset);
                    offset              = offsetnew;

                    // 内部定义对象名称 如果没有定义应该出错
                    auto [objendoffset, varname] = processvarname(filecontent, offset);
                    if (varname.size() > 0)
                    {
                        offset = objendoffset;
                    }
                    a.varname = varname;

                    a.ispublic = ispublic;
                    temp.children.push_back(a);
                }
                else
                {
                    auto [isfunc, a] = processclassline(linecontent);
                    if (isfunc < 0)
                    {
                        offset = newoffset + isfunc;
                        offset = processfunc(filecontent, offset);
                    }
                    else
                    {
                        a.ispublic = ispublic;
                        if (a.name.size() > 0)
                        {
                            temp.children.push_back(a);
                        }
                        unsigned int aa = isfunc;
                        if (isfunc < 0)
                        {
                            aa = 0;
                        }
                        if (aa < linecontent.size())
                        {

                            // offset=newoffset - ( linecontent.size() -   isfunc );
                            // for ( ; offset < filecontent.size(); offset++)
                            // {
                            //     if (filecontent[offset] != ' ' && filecontent[offset] != '\t')
                            //     {
                            //         break;
                            //     }
                            // }
                            // if (filecontent[offset] == '}')
                            // {
                            //     offset+=1;
                            // }
                            // this obj end;
                            break;
                        }
                        else
                        {
                            offset = newoffset;
                        }
                    }
                }
            }
        }

        return std::make_tuple(offset, temp);
    }
    std::tuple<unsigned int, std::string> processvarname(const std::string &filecontent, unsigned int offset = 0)
    {
        std::string varname;
        for (; offset < filecontent.size(); offset++)
        {
            if (filecontent[offset] != ' ' && filecontent[offset] != '\t')
            {
                break;
            }
        }
        if (offset < filecontent.size() && filecontent[offset] == '}')
        {
            offset += 1;
            for (; offset < filecontent.size(); offset++)
            {
                if (filecontent[offset] != ' ' && filecontent[offset] != '\t')
                {
                    break;
                }
            }
        }
        for (; offset < filecontent.size(); offset++)
        {
            if (filecontent[offset] == ' ' || filecontent[offset] == '\t' || filecontent[offset] == ';')
            {
                offset += 1;
                break;
            }
            bool isalpha = false;
            if (filecontent[offset] > 0x2F && filecontent[offset] < 0x3A)
            {
                isalpha = true;
            }
            else if (filecontent[offset] > 0x40 && filecontent[offset] < 0x5B)
            {
                isalpha = true;
            }
            else if (filecontent[offset] > 0x60 && filecontent[offset] < 0x7B)
            {
                isalpha = true;
            }
            else if (filecontent[offset] == 0x5F)
            {
                isalpha = true;
            }

            if (isalpha)
            {
                varname.push_back(filecontent[offset]);
            }
            else
            {
                break;
            }
        }
        return std::make_tuple(offset, varname);
    }
    unsigned int processfunc(const std::string &filecontent, unsigned int offset = 0)
    {
        unsigned int levelnum = 0;
        bool isdefinefunc     = true;
        // unsigned int beginpos = offset;
        for (; offset < filecontent.size(); offset++)
        {
            if (isdefinefunc)
            {
                if (filecontent[offset] == ';')
                {
                    offset++;
                    break;
                }
            }
            if (filecontent[offset] == '/')
            {
                if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '*')
                {
                    offset += 2;
                    for (; offset < filecontent.size(); offset++)
                    {
                        if (filecontent[offset] == '*')
                        {
                            if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '/')
                            {
                                offset += 1;
                                break;
                            }
                        }
                    }
                }
                else if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '/')
                {
                    for (; offset < filecontent.size(); offset++)
                    {
                        if (filecontent[offset] == 0x0A)
                        {

                            if (offset < filecontent.size() && filecontent[offset] == 0x0D)
                            {
                                offset++;
                            }

                            break;
                        }
                    }
                }
                continue;
            }
            if (filecontent[offset] == '"')
            {
                offset++;
                for (; offset < filecontent.size(); offset++)
                {
                    if (filecontent[offset] == '"' && filecontent[offset - 1] != 0x5C)
                    {
                        // offset++;
                        break;
                    }
                }
                continue;
            }

            if (filecontent[offset] == '{')
            {
                isdefinefunc = false;
                if (offset > 0 && (offset + 1) < filecontent.size() && filecontent[offset - 1] == 0x27 &&
                    filecontent[offset + 1] == 0x27)
                {
                }
                else
                {

                    levelnum += 1;
                }
            }
            if (filecontent[offset] == '}')
            {
                if (offset > 0 && (offset + 1) < filecontent.size() && filecontent[offset - 1] == 0x27 &&
                    filecontent[offset + 1] == 0x27)
                {
                }
                else
                {
                    if (levelnum > 0)
                    {
                        levelnum -= 1;
                    }
                }

                if (levelnum == 0)
                {
                    // end func
                    offset += 1;
                    break;
                }
            }
        }
        return offset;
    }
    std::tuple<int, obj_reflect_type> processclassline(const std::string &linecontent)
    {
        struct obj_reflect_type temp;
        unsigned int offset      = 0;
        unsigned int startoffset = 0;
        // unsigned int saveoffset  = 0;
        std::string fulltypename;
        std::string vartypename;
        for (; offset < linecontent.size(); offset++)
        {
            if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
            {
                continue;
            }
            break;
        }
        startoffset = offset;
        int tpldepth = 0;
        for (; offset < linecontent.size(); offset++)
        {
            char tokch = linecontent[offset];
            if (tokch == '<')
            {
                tpldepth++;
            }
            else if (tokch == '>')
            {
                if (tpldepth > 0)
                {
                    tpldepth--;
                }
            }
            else if ((tokch == ' ' || tokch == '\t') && tpldepth <= 0)
            {
                break;
            }
            vartypename.push_back(tokch);
        }
        for (; offset < linecontent.size(); offset++)
        {
            if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
            {
                continue;
            }
            break;
        }
        // 捕获指针修饰符：`std::vector<Foo> *bar` 里的 `*`（可以多层）
        // 注意：`const *` / `* const` 里的 const 已经在前面 vartypename 里
        // 我们只需要把紧跟着的 * 追加到 vartypename 末尾，用空格分隔便于后续 trim
        while (offset < linecontent.size() && linecontent[offset] == '*')
        {
            vartypename.push_back(' ');
            vartypename.push_back('*');
            offset++;
            // `* const *` 里的 const 可能插中间；跳过它继续找 *
            while (offset < linecontent.size() &&
                   (linecontent[offset] == ' ' || linecontent[offset] == '\t' ||
                    linecontent.compare(offset, 5, "const") == 0))
            {
                if (linecontent.compare(offset, 5, "const") == 0)
                {
                    offset += 5;
                }
                else
                {
                    offset++;
                }
            }
        }
        if (vartypename.size() > 0)
        {
            if (vartypename[0] == '}')
            {
                // obj end;
                return std::make_tuple((int)startoffset, temp);
            }
        }
        if (vartypename == "const")
        {
            // fullvartypename="const ";
            vartypename.clear();
            for (; offset < linecontent.size(); offset++)
            {
                if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                {
                    break;
                }
                vartypename.push_back(linecontent[offset]);
            }
            for (; offset < linecontent.size(); offset++)
            {
                if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                {
                    continue;
                }
                break;
            }
            fulltypename.append(vartypename);
            if (vartypename == "unsigned")
            {
                vartypename.clear();
                for (; offset < linecontent.size(); offset++)
                {
                    if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                    {
                        break;
                    }
                    vartypename.push_back(linecontent[offset]);
                }
                for (; offset < linecontent.size(); offset++)
                {
                    if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                    {
                        continue;
                    }
                    break;
                }
                fulltypename.append(" ");
                fulltypename.append(vartypename);
                if (vartypename == "long")
                {
                    vartypename.clear();
                    for (; offset < linecontent.size(); offset++)
                    {
                        if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                        {
                            break;
                        }
                        vartypename.push_back(linecontent[offset]);
                    }
                    for (; offset < linecontent.size(); offset++)
                    {
                        if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                        {
                            continue;
                        }
                        break;
                    }
                    fulltypename.append(" ");
                    fulltypename.append(vartypename);
                }
            }
        }
        else
        {
            fulltypename.append(vartypename);
            // 修饰符续接：unsigned → long / short / int；long → long；拼成 unsigned long long / long long / unsigned short 等
            auto _peek_next = [&]() -> std::string {
                std::string t;
                for (unsigned int o = offset; o < linecontent.size(); o++)
                {
                    if (linecontent[o] == ' ' || linecontent[o] == '\t')
                    {
                        break;
                    }
                    t.push_back(linecontent[o]);
                }
                return t;
            };
            auto _consume_next = [&]() {
                vartypename.clear();
                for (; offset < linecontent.size(); offset++)
                {
                    if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                    {
                        break;
                    }
                    vartypename.push_back(linecontent[offset]);
                }
                for (; offset < linecontent.size(); offset++)
                {
                    if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                    {
                        continue;
                    }
                    break;
                }
            };
            // C++ 类型修饰符链：unsigned/signed → long/short/int → long 可再接 long（long long）→ 可再接 int
            auto _is_cvmod = [](const std::string &t) {
                return t == "unsigned" || t == "signed" || t == "long" || t == "short" || t == "int";
            };
            while (_is_cvmod(_peek_next()))
            {
                _consume_next();
                fulltypename.append(" ");
                fulltypename.append(vartypename);
                // 继续尝试拼接下一个修饰符：long 后面还可以再接 long 或 int
            }
        }
        {
            std::string jrtype_norm;
            jrtype_norm.reserve(fulltypename.size());
            unsigned int k = 0;
            while (k < fulltypename.size())
            {
                char kc = fulltypename[k];
                if (kc == ' ' || kc == '\t')
                {
                    unsigned int e = k + 1;
                    while (e < fulltypename.size() && (fulltypename[e] == ' ' || fulltypename[e] == '\t'))
                    {
                        e++;
                    }
                    char prevc = jrtype_norm.empty() ? '\0' : jrtype_norm.back();
                    char nextc = (e < fulltypename.size()) ? fulltypename[e] : '\0';
                    if (prevc != '<' && prevc != '>' && prevc != ',' && nextc != '<' && nextc != '>' &&
                        nextc != ',')
                    {
                        jrtype_norm.push_back(' ');
                    }
                    k = e;
                }
                else
                {
                    jrtype_norm.push_back(kc);
                    k++;
                }
            }
            fulltypename.swap(jrtype_norm);
        }
        temp.type = fulltypename;
        vartypename.clear();
        bool isfunc = false;
        // startoffset = offset;
        for (; offset < linecontent.size(); offset++)
        {
            if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
            {
                break;
            }
            if (linecontent[offset] == '(')
            {
                isfunc = true;
                break;
            }
            if (linecontent[offset] == '=')
            {
                break;
            }
            if (linecontent[offset] == ';')
            {
                break;
            }
            if (linecontent[offset] == '*')
            {
                // 指针修饰符，跳过不进字段名
                offset++;
                continue;
            }
            vartypename.push_back(linecontent[offset]);
        }
        temp.name = vartypename;
        if (isfunc)
        {
            return std::make_tuple((int)(startoffset - linecontent.size()), temp);
        }

        for (; offset < linecontent.size(); offset++)
        {
            if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
            {
                continue;
            }
            break;
        }

        std::string defaultvalue;
        if (offset < linecontent.size() && linecontent[offset] == '=')
        {
            offset += 1;
            for (; offset < linecontent.size(); offset++)
            {
                if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                {
                    continue;
                }
                break;
            }
            for (; offset < linecontent.size(); offset++)
            {
                if (linecontent[offset] == ' ' || linecontent[offset] == '\t')
                {
                    break;
                }
                if (linecontent[offset] == ';')
                {
                    break;
                }
                defaultvalue.push_back(linecontent[offset]);
            }
        }
        temp.value = defaultvalue;
        if (offset < linecontent.size() && linecontent[offset] == ';')
        {
            offset += 1;
        }
        isfunc = false;
        for (; offset < linecontent.size(); offset++)
        {
            if (linecontent[offset] == '/')
            {
                break;
            }
            if (linecontent[offset] == '}')
            {
                isfunc = true;
                break;
            }
        }
        if (isfunc)
        {
            startoffset = offset;
            return std::make_tuple((int)startoffset, temp);
        }
        return std::make_tuple((int)linecontent.size(), temp);
    }
    std::tuple<unsigned int, std::string> readlinecontent(const std::string &filecontent, unsigned int offset = 0)
    {
        std::string linecontent;
        for (; offset < filecontent.size(); offset++)
        {
            if (filecontent[offset] == '/')
            {
                if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '*')
                {
                    offset += 2;
                    for (; offset < filecontent.size(); offset++)
                    {
                        if (filecontent[offset] == '*')
                        {
                            if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '/')
                            {
                                offset += 1;
                                break;
                            }
                        }
                    }
                }
                else if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '/')
                {
                    for (; offset < filecontent.size(); offset++)
                    {
                        if (filecontent[offset] == 0x0A)
                        {

                            if (offset < filecontent.size() && filecontent[offset] == 0x0D)
                            {
                                offset++;
                            }

                            break;
                        }
                    }
                }

                continue;
            }

            bool isalpha = true;
            // if (filecontent[offset] > 0x2F && filecontent[offset] < 0x3A )
            // {
            //     isalpha=true;
            // }else if (filecontent[offset] > 0x40 && filecontent[offset] < 0x5B )
            // {
            //     isalpha=true;
            // }else if (filecontent[offset] > 0x60 && filecontent[offset] < 0x7B )
            // {
            //     isalpha=true;
            // }else if (filecontent[offset] == 0x5F )
            // {
            //     isalpha=true;
            // }
            if (filecontent[offset] == ' ' || filecontent[offset] == '\t')
            {
                isalpha = false;
            }
            if (isalpha)
            {
                for (; offset < filecontent.size(); offset++)
                {
                    if (filecontent[offset] == '/')
                    {
                        if ((offset + 1) < filecontent.size() && filecontent[offset + 1] == '/')
                        {
                            offset += 2;
                            for (; offset < filecontent.size(); offset++)
                            {
                                if (filecontent[offset] == 0x0A)
                                {
                                    offset++;

                                    if (offset < filecontent.size() && filecontent[offset] == 0x0D)
                                    {
                                        offset++;
                                    }

                                    break;
                                }
                            }
                            break;
                        }
                    }
                    else if (filecontent[offset] == 0x0A)
                    {
                        offset++;

                        if (offset < filecontent.size() && filecontent[offset] == 0x0D)
                        {
                            offset++;
                        }

                        break;
                    }
                    linecontent.push_back(filecontent[offset]);
                }
                break;
            }
        }

        return std::make_tuple(offset, linecontent);
    }
    // 递归判断结构体(含内联子结构体)是否存在 rawjson 透传字段
    bool tree_has_rawjson(const struct obj_reflect_type &node)
    {
        for (unsigned int i = 0; i < node.children.size(); i++)
        {
            if (node.children[i].type == "rawjson")
            {
                return true;
            }
            if (node.children[i].type == "struct" && tree_has_rawjson(node.children[i]))
            {
                return true;
            }
        }
        return false;
    }
    // 生成一个用于"跳过一个 JSON 值"的辅助函数(捕获 rawjson 原始文本时使用)
    std::string rawjson_skip_helper()
    {
        return R"(
static unsigned int _paozhu_json_skip_value(const std::string &_json_data, unsigned int _offset)
{
    _offset = http::json_string_trim(_json_data, _offset);
    if (_offset >= _json_data.size())
    {
        return _offset;
    }
    char _c = _json_data[_offset];
    if (_c == '"')
    {
        _offset += 1;
        for (; _offset < _json_data.size(); _offset++)
        {
            if (_json_data[_offset] == 0x5C)
            {
                _offset += 1;
                continue;
            }
            if (_json_data[_offset] == '"')
            {
                _offset += 1;
                break;
            }
        }
        return _offset;
    }
    if (_c == '{' || _c == '[')
    {
        int _depth = 0;
        bool _instr = false;
        for (; _offset < _json_data.size(); _offset++)
        {
            char _ch = _json_data[_offset];
            if (_instr)
            {
                if (_ch == 0x5C)
                {
                    _offset += 1;
                    continue;
                }
                if (_ch == '"')
                {
                    _instr = false;
                }
                continue;
            }
            if (_ch == '"')
            {
                _instr = true;
                continue;
            }
            if (_ch == '{' || _ch == '[')
            {
                _depth += 1;
            }
            else if (_ch == '}' || _ch == ']')
            {
                _depth -= 1;
                if (_depth <= 0)
                {
                    _offset += 1;
                    break;
                }
            }
        }
        return _offset;
    }
    for (; _offset < _json_data.size(); _offset++)
    {
        char _ch = _json_data[_offset];
        if (_ch == ',' || _ch == '}' || _ch == ']' || _ch == 0x20 || _ch == 0x0A || _ch == 0x0D || _ch == '\t')
        {
            break;
        }
    }
    return _offset;
}
)";
    }
    void createhfile(const std::string &filename,
                     const std::vector<struct obj_reflect_type> &methodpathfile,
                     const std::string &headerfilename)
    {
        std::unique_ptr<std::FILE, int (*)(std::FILE *)> fp(std::fopen(filename.c_str(), "wb"), std::fclose);

        if (!fp.get())
        {
            return;
        }

        std::string namespacename;
        if (methodpathfile.size() > 0)
        {
            namespacename = methodpathfile[0].namespacename;
        }

        std::string header_content = R"(#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <cstring>
#include <charconv>
)";
        header_content += headerfilename;
        header_content += R"(
#include "json_reflect_headers.h"
#include "unicode.h"
#include "func.h"
//This file is automatically created, do not edit it
)";

        if (namespacename.size() > 0)
        {
            header_content.append("\nnamespace ");
            header_content.append(namespacename);
            header_content.append("\n{\n");
        }
        header_content += R"(
// escape_json=false 最小转义扫描表：1 = 需要转义（" \ 及 <0x20 控制符）
static constexpr struct jr_esc_tab_t
{
    unsigned char t[256];
    constexpr jr_esc_tab_t() : t()
    {
        for (int c = 0; c < 0x20; ++c)
        {
            t[c] = 1;
        }
        t[0x22] = 1;
        t[0x5C] = 1;
    }
} jr_esc_tab{};
)";
        fwrite(&header_content[0], 1, header_content.size(), fp.get());

        bool _need_rawjson = false;
        for (unsigned int i = 0; i < methodpathfile.size(); i++)
        {
            if (tree_has_rawjson(methodpathfile[i]))
            {
                _need_rawjson = true;
                break;
            }
        }
        if (_need_rawjson)
        {
            std::string rawjson_helper = rawjson_skip_helper();
            fwrite(&rawjson_helper[0], 1, rawjson_helper.size(), fp.get());
        }

        for (unsigned int i = 0; i < methodpathfile.size(); i++)
        {
            header_content.clear();
            header_content = createjsonobj(methodpathfile[i], &methodpathfile);
            fwrite(&header_content[0], 1, header_content.size(), fp.get());
        }

        header_content.clear();
        if (namespacename.size() > 0)
        {

            header_content.append("\n}\n");
        }
        if (header_content.size() > 0)
        {
            fwrite(&header_content[0], 1, header_content.size(), fp.get());
        }
    }
    // [REFLECT-ERROR] channel: field types with no emitter branch are collected here;
    // the jsoncli driver prints them and exits non-zero.
    // Predicates below must mirror the branch tables of single_obj_itemto_json (encode)
    // and the three per-children decode loops (struct/map loop, vector loop, scalar chain).
    std::vector<std::string> reflect_errors;

    void jr_add_error(const std::string &msg)
    {
        for (const std::string &e : reflect_errors)
        {
            if (e == msg)
            {
                return;
            }
        }
        reflect_errors.push_back(msg);
    }

    bool jr_enc_type_known(const std::string &type, const std::string &selfitem) const
    {
        static const char *known[] = {
            "rawjson", "unsigned int", "unsigned char", "unsigned long long",
            "int", "char", "long long", "float", "double", "bool", "std::string",
            "std::string_view",
            "std::vector<int>", "std::vector<unsigned int>", "std::vector<float>",
            "std::vector<double>", "std::vector<long long>", "std::vector<unsigned long long>",
            "std::vector<std::string>",
            "std::vector<std::vector<std::string>>", "std::vector<std::vector<float>>",
            "std::vector<std::vector<double>>", "std::vector<std::vector<unsigned int>>",
            "std::vector<std::vector<int>>",
            "std::map<int,std::string>", "std::map<std::string,std::string>",
            "std::map<std::string,int>", "std::map<std::string,float>"};
        for (const char *k : known)
        {
            if (type == k)
            {
                return true;
            }
        }
        if (type == selfitem)
        {
            return true;
        }
        if (!type.starts_with("std:"))
        {
            return true;
        }
        if (type.size() > 11 && type.starts_with("std::vector<"))
        {
            return true;
        }
        return false;
    }

    bool jr_dec_type_known(const std::string &type) const
    {
        if (type == "struct")
        {
            return true;
        }
        static const char *known[] = {"struct",  "rawjson",
                                      "std::map<std::string,int>", "std::map<std::string,std::string>",
                                      "std::map<int,std::string>", "std::map<std::string,float>",
                                      "char", "unsigned char", "signed char"};
        for (const char *k : known)
        {
            if (type == k)
            {
                return true;
            }
        }
        if (is_user_reflect_type(type))
        {
            return true;
        }
        if (type.size() > 12 && type.starts_with("std::vector"))
        {
            return true;
        }
        if (type.starts_with("unsigned") || type.starts_with("int") || type.starts_with("long") ||
            type.starts_with("float") || type.starts_with("double") || type.starts_with("std::string") ||
            type.starts_with("bool"))
        {
            return true;
        }
        return false;
    }

    void jr_check_coverage(const obj_reflect_type &o)
    {
        std::string selfitem = "std::vector<" + o.name + ">";
        std::string owner    = o.namespacename.size() > 0 ? (o.namespacename + "::" + o.name) : o.name;
        for (const obj_reflect_type &c : o.children)
        {
            if (c.name.empty() || c.name[0] == '_')
            {
                continue;
            }
            if (c.type == "struct" || c.type == "class")
            {
                jr_check_coverage(c);
                continue;
            }
            // 指针字段：剥掉尾部 `*` / `const` 后用裸类型查覆盖表
            std::string bare = c.type;
            while (!bare.empty() &&
                   (bare.back() == '*' || bare.back() == ' '))
                bare.pop_back();
            if (bare.size() >= 5 &&
                bare.compare(bare.size() - 5, 5, "const") == 0)
            {
                bare.resize(bare.size() - 5);
                while (!bare.empty() && bare.back() == ' ')
                    bare.pop_back();
            }

            bool enc_ok = jr_enc_type_known(bare, selfitem);
            bool dec_ok = jr_dec_type_known(bare);
            // std::string_view 和指针字段暂不做 decode（decode 还没支持这两种），只查 encode
            bool is_string_view = (bare == "std::string_view");
            bool ptr_field_seen = (bare != c.type);   // 原类型有 * 被剥掉 → 是指针

            if (enc_ok && (dec_ok || is_string_view))
            {
                continue;
            }
            std::string msg = owner + " field '" + c.name + "' type '" + c.type + "': ";
            if (!enc_ok && !dec_ok && !is_string_view)
            {
                msg += "no encode/decode branch";
            }
            else if (!enc_ok)
            {
                msg += "no encode branch";
            }
            else
            {
                msg += "no decode branch (pointer / string_view not covered for decode yet)";
            }
            jr_add_error(msg);
        }
    }

    // ================= 数据库列名 → 字段填充（生成的 set_val 自由函数） =================
    // orm::pramas_query_to_results 交给结构体的是数据库返回的文本字节，框架不解释列类型：
    // 这里按字段的 C++ 类型把文本落到成员，和 json_decode 的分支表同源但输入不是 JSON
    // （std::string / rawjson 原样取字节、不做反转义；std::vector<std::string> 仍按 jsonb
    // 文本走 http::json_string_array，PG text[] 的 {a,b} 字面量不解析）。
    static bool jr_setval_integral(const std::string &type, bool &is_unsigned)
    {
        is_unsigned = false;
        static const char *signed_tbl[]   = {"char", "signed char", "short", "int", "long", "long long"};
        static const char *unsigned_tbl[] = {"unsigned char", "unsigned short", "unsigned",
                                            "unsigned int", "unsigned long", "unsigned long long", "size_t"};
        for (const char *k : signed_tbl)
        {
            if (type == k)
            {
                return true;
            }
        }
        for (const char *k : unsigned_tbl)
        {
            if (type == k)
            {
                is_unsigned = true;
                return true;
            }
        }
        return false;
    }

    // 单字段落地语句；返回空串表示该类型没有填充分支（列会被跳过，字段留默认值）。
    std::string jr_setval_field_stmt(const std::string &acc, const std::string &type) const
    {
        bool is_unsigned = false;
        if (jr_setval_integral(type, is_unsigned))
        {
            if (is_unsigned)
            {
                return "unsigned long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); " + acc +
                       " = static_cast<" + type + ">(_rv);";
            }
            return "long long _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); " + acc +
                   " = static_cast<" + type + ">(_rv);";
        }
        if (type == "float" || type == "double")
        {
            return "double _rv = 0; std::from_chars(_rcs, _rcs + _clen, _rv); " + acc + " = static_cast<" + type +
                   ">(_rv);";
        }
        if (type == "bool")
        {
            return acc + " = (_rcs[0] == 't' || _rcs[0] == 'T' || _rcs[0] == '1');";
        }
        if (type == "std::string" || type == "rawjson")
        {
            return acc + ".assign(_rcs, _clen);";
        }
        if (type == "std::vector<std::string>")
        {
            return acc + ".clear(); http::json_string_array(std::string_view(_rcs, _clen), " + acc + ");";
        }
        return std::string();
    }

    std::string jsonobjfuncset_val(const struct obj_reflect_type &json_reflect_data,
                                   const std::string &jsonobjtypename)
    {
        std::string temp = "\n\n// 数据库列名 -> 字段填充：orm::pramas_query_to_results 的行结构体入口。\n";
        temp += "// 列名忽略大小写全等匹配；带点列名（\"rating.score\"）落到同名嵌套 reflect 字段。\n";

        std::string body;
        std::vector<std::string> no_branch;
        bool first      = true;
        bool has_nested = false;
        bool has_leaf   = false;
        for (const obj_reflect_type &c : json_reflect_data.children)
        {
            if (c.name.empty() || c.name[0] == '_')
            {
                continue;
            }
            const std::string acc  = "json_setobj." + c.name;
            const std::string stmt = jr_setval_field_stmt(acc, c.type);
            std::string kw         = first ? "    if" : "    else if";
            if (!stmt.empty())
            {
                first    = false;
                has_leaf = true;
                body += kw + " (http::str_colname_casecmp(_match_name, \"" + c.name + "\"))\n    {\n        ";
                body += stmt + "\n        return;\n    }\n";
                continue;
            }
            if (is_user_reflect_type(c.type))
            {
                has_nested = true;
                first      = false;
                body += kw + " (http::str_colname_casecmp(_match_name, \"" + c.name +
                        "\") && !_tail.empty())\n    {\n        set_val(json_setobj." + c.name +
                        ", _tail, _cbuf, _clen, _ctype);\n        return;\n    }\n";
                continue;
            }
            no_branch.push_back(c.name + " : " + c.type);
        }

        if (!no_branch.empty())
        {
            temp += "// 无填充分支的字段（对应列被跳过）：";
            for (unsigned int i = 0; i < no_branch.size(); i++)
            {
                if (i > 0)
                {
                    temp += ", ";
                }
                temp += no_branch[i];
            }
            temp += "\n";
        }

        temp += "void set_val(" + jsonobjtypename +
                " &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, "
                "[[maybe_unused]] unsigned char _ctype)\n{\n";
        if (first)
        {
            // 一个分支都没有：保留入口，让 ORM 侧约束命中后按列名自然不匹配
            temp += "    (void)json_setobj; (void)_cname; (void)_cbuf; (void)_clen; (void)_ctype;\n}\n";
            return temp;
        }
        temp += "    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值\n";
        if (has_leaf)
        {
            temp += "    const char *_rcs = reinterpret_cast<const char *>(_cbuf);\n";
        }
        if (has_nested)
        {
            temp += "    const std::size_t _dot = _cname.find('.');\n";
            temp += "    std::string_view _tail;\n";
            temp += "    std::string_view _match_name = _cname;\n";
            temp += "    if (_dot != std::string_view::npos)\n    {\n        _match_name = _cname.substr(0, _dot); "
                    " _tail = _cname.substr(_dot + 1);\n    }\n";
        }
        else
        {
            temp += "    const std::string_view _match_name = _cname;\n";
        }
        temp += body;
        temp += "}\n";
        return temp;
    }

    // 列序模式里一个成员占多少个下标：
    // 嵌套 reflect 结构体按它自己的成员摊开（数据库把 rating 拆成 rating_score / rating_count
    // 两列，成员序也要是两格才能对上），其余类型一律占 1 格。
    // 嵌套结构体不在本批 reflect 列表里（别处声明、拿不到成员数）时退回占 1 格且不生成分支。
    unsigned int jr_setval_at_span(const obj_reflect_type &c,
                                   const std::vector<struct obj_reflect_type> *siblings,
                                   unsigned int depth) const
    {
        if (depth == 0 || siblings == nullptr || !is_user_reflect_type(c.type))
        {
            return 1;
        }
        const obj_reflect_type *sub = nullptr;
        for (const obj_reflect_type &s : *siblings)
        {
            if (s.name == c.type)
            {
                sub = &s;
                break;
            }
        }
        if (sub == nullptr)
        {
            return 1;
        }
        unsigned int n = 0;
        for (const obj_reflect_type &sc : sub->children)
        {
            n += jr_setval_at_span(sc, siblings, depth - 1);
        }
        return n == 0 ? 1 : n;
    }

    // 列序模式：成员下标 == SELECT 列序，热路径上一次列名比较都不跑。
    // 每个非静态数据成员至少占一个下标，包括没有填充分支的成员（否则后面的成员整体错位）。
    // 嵌套 reflect 成员整段转发给它自己的 set_val，下标在子结构体内重新从 0 计。
    std::string jsonobjfuncset_val_at(const struct obj_reflect_type &json_reflect_data,
                                      const std::string &jsonobjtypename,
                                      const std::vector<struct obj_reflect_type> *siblings)
    {
        std::string temp = "\n\n// 数据库列序 -> 成员下标填充：列序模式不比列名，要求 SELECT 列序与成员序一致。\n";
        temp += "// 嵌套 reflect 成员按它自己的成员数占下标（rating 占 2 格），整段转发给它自己的 set_val。\n";
        std::string body;
        std::vector<std::string> no_branch;
        unsigned int idx    = 0;
        bool any            = false;
        bool has_leaf       = false;
        for (const obj_reflect_type &c : json_reflect_data.children)
        {
            const unsigned int slot = idx;
            const unsigned int span = jr_setval_at_span(c, siblings, 16);
            idx += span;
            if (c.name.empty() || c.name[0] == '_')
            {
                continue;
            }
            const std::string stmt = jr_setval_field_stmt("json_setobj." + c.name, c.type);
            if (!stmt.empty())
            {
                any      = true;
                has_leaf = true;
                body += "        case " + std::to_string(slot) + ": { " + stmt + " return; }\n";
                continue;
            }
            if (span > 1)
            {
                any = true;
                for (unsigned int k = 0; k < span; ++k)
                {
                    body += "        case " + std::to_string(slot + k) + ": { set_val(json_setobj." + c.name +
                            ", " + std::to_string(k) + ", _cbuf, _clen, _ctype); return; }\n";
                }
                continue;
            }
            no_branch.push_back(c.name + "[" + std::to_string(slot) + "] : " + c.type);
        }
        if (!no_branch.empty())
        {
            temp += "// 这些成员占下标但没有填充分支（该列被跳过）：";
            for (unsigned int i = 0; i < no_branch.size(); i++)
            {
                if (i > 0)
                {
                    temp += ", ";
                }
                temp += no_branch[i];
            }
            temp += "\n";
        }
        temp += "void set_val(" + jsonobjtypename +
                " &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, "
                "[[maybe_unused]] unsigned char _ctype)\n{\n";
        if (!any)
        {
            temp += "    (void)json_setobj; (void)_cidx; (void)_cbuf; (void)_clen; (void)_ctype;\n}\n";
            return temp;
        }
        temp += "    if (_cbuf == nullptr || _clen == 0) { return; }  // NULL / 空列：字段留默认值\n";
        if (has_leaf)
        {
            temp += "    const char *_rcs = reinterpret_cast<const char *>(_cbuf);\n";
        }
        temp += "    switch (_cidx)\n    {\n";
        temp += body;
        temp += "        default: break;  // 多出来的列 / 无填充分支的成员\n    }\n}\n";
        return temp;
    }

    // 整行落地语句：直接吃 decode_row 出来的 col_value_variant，按下标 std::get 写成员。
    // 分支按 wire 层归一化后的可选类型来（见 pg_wire_result.cpp / mysql_conn.cpp 的 decode）：
    // 整型 ← int64（无符号整型额外观测 uint64，覆盖 oid / 无符号列），浮点 ← double，
    // std::string / rawjson / std::vector<std::string> ← string_view 原文。
    // 返回空串表示该类型没有落地分支（成员占下标但留默认值）。
    std::string jr_rowfill_field_stmt(const std::string &acc, const std::string &type,
                                      const std::string &cell) const
    {
        bool is_unsigned = false;
        if (jr_setval_integral(type, is_unsigned))
        {
            std::string out = "if (const auto *_rfv = std::get_if<std::int64_t>(&" + cell + ")) { " + acc +
                              " = static_cast<" + type + ">(*_rfv); }";
            if (is_unsigned)
            {
                out += " else if (const auto *_rfuv = std::get_if<std::uint64_t>(&" + cell + ")) { " + acc +
                       " = static_cast<" + type + ">(*_rfuv); }";
            }
            return out;
        }
        if (type == "float" || type == "double")
        {
            return "if (const auto *_rfv = std::get_if<double>(&" + cell + ")) { " + acc + " = static_cast<" + type +
                   ">(*_rfv); }";
        }
        if (type == "bool")
        {
            return "if (const auto *_rfv = std::get_if<std::int64_t>(&" + cell + ")) { " + acc + " = (*_rfv != 0); }";
        }
        if (type == "std::string" || type == "rawjson")
        {
            return "if (const auto *_rfv = std::get_if<std::string_view>(&" + cell + ")) { " + acc +
                   ".assign(_rfv->data(), _rfv->size()); }";
        }
        if (type == "std::vector<std::string>")
        {
            return "if (const auto *_rfv = std::get_if<std::string_view>(&" + cell + ")) { " + acc +
                   ".clear(); http::json_string_array(*_rfv, " + acc + "); }";
        }
        return std::string();
    }

    // 整行落地（对应压测端手写的 std::get<...>(values[N]) 模式，一行一次调用）：
    // 下标就是 SELECT 列序，成员序必须和列序对得上。框架侧不做任何校验——列名不比对、
    // 数值不再往返成文本、类型配不上也只是该成员留默认值，写错自己负责。
    // 下标摊开规则与 jsonobjfuncset_val_at 同源（jr_setval_at_span）：每个非静态数据成员
    // 至少占 1 格（含 _ 前缀与无法落地的成员），嵌套 reflect 成员占它自己的成员数。
    std::string jsonobjfuncrow_fill(const struct obj_reflect_type &json_reflect_data,
                                    const std::string &jsonobjtypename,
                                    const std::vector<struct obj_reflect_type> *siblings)
    {
        std::string temp =
            "\n\n// 数据库行值 -> 整行落地：orm::pramas_query_to_results_at 的行结构体入口（经 ADL 命中）。\n";
        temp += "// 下标即 SELECT 列序，直接 std::get 写成员：不比列名、不把数值往返成文本、不校验类型。\n";
        temp += "// 分支：整型/bool <- int64（无符号整型额外接 uint64），浮点 <- double，字符串/rawjson/字符串数组 <- "
                "string_view。\n";
        temp += "// 列数少于成员数时越界的成员留默认值（_jrn = 本结构体起始下标之后的可用列数）；多出来的列忽略。\n";
        temp += "// 接不到的分支该成员留默认值；嵌套 reflect 成员按自身成员数占段，带基址转发给它自己的 row_fill。\n";

        std::string body;
        std::vector<std::string> no_branch;
        unsigned int idx = 0;
        bool any     = false;
        for (const obj_reflect_type &c : json_reflect_data.children)
        {
            const unsigned int slot = idx;
            const unsigned int span = jr_setval_at_span(c, siblings, 16);
            idx += span;
            if (c.name.empty() || c.name[0] == '_')
            {
                continue;
            }
            const std::string acc   = "json_setobj." + c.name;
            const std::string off   = std::to_string(slot) + "ULL";
            const std::string cell  = "json_values[_jrobase + " + off + "]";
            const std::string guard = off + " < _jrn";
            const std::string stmt  = jr_rowfill_field_stmt(acc, c.type, cell);
            if (!stmt.empty())
            {
                any   = true;
                body += "    if (" + guard + ") { " + stmt + " }\n";
                continue;
            }
            if (is_user_reflect_type(c.type))
            {
                any = true;
                body += "    if (" + guard + ") { row_fill(" + acc + ", json_values, _jrobase + " +
                        std::to_string(slot) + "U); }\n";
                continue;
            }
            no_branch.push_back(c.name + "[" + std::to_string(slot) + "] : " + c.type);
        }
        if (!no_branch.empty())
        {
            temp += "// 这些成员占下标但没有落地分支（对应列被跳过）：";
            for (unsigned int i = 0; i < no_branch.size(); i++)
            {
                if (i > 0)
                {
                    temp += ", ";
                }
                temp += no_branch[i];
            }
            temp += "\n";
        }
        temp += "void row_fill(" + jsonobjtypename +
                " &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase)\n{\n";
        if (!any)
        {
            temp += "    (void)json_setobj; (void)json_values; (void)_jrobase;\n}\n";
            return temp;
        }
        temp += "    const std::size_t _jrn = json_values.size() > static_cast<std::size_t>(_jrobase)\n"
                "                             ? json_values.size() - static_cast<std::size_t>(_jrobase) : 0ULL;\n";
        temp += body;
        temp += "}\n";
        return temp;
    }

    std::string createjsonobj(const struct obj_reflect_type &json_reflect_data,
                              const std::vector<struct obj_reflect_type> *siblings = nullptr)
    {
        std::string temp;
        std::string objtypename = json_reflect_data.name;
        jr_check_coverage(json_reflect_data);
        // to_json
        temp.append(jsonobjfuncto_json(json_reflect_data, objtypename));
        temp.append(jsonobjfuncfrom_json(json_reflect_data, objtypename));
        // 数据库列名 → 字段填充
        temp.append(jsonobjfuncset_val(json_reflect_data, objtypename));
        // 数据库列序 → 成员下标填充
        temp.append(jsonobjfuncset_val_at(json_reflect_data, objtypename, siblings));
        // 数据库行值 → 整行直接落地
        temp.append(jsonobjfuncrow_fill(json_reflect_data, objtypename, siblings));
        return temp;
    }
    std::string jsonobjfuncto_json(const struct obj_reflect_type &json_reflect_data, const std::string &jsonobjtypename)
    {
        std::string temp;
        // to_json: sink 版是字段遍历真身，string 版只做 reserve + 转发
        temp = "\n\nvoid json_encode(std::string &_out, const " + jsonobjtypename + " &json_reflectobj, [[maybe_unused]] bool escape_json)\n\t{\n";
        temp += single_obj_to_json(json_reflect_data, jsonobjtypename, "json_reflectobj", true, 1);
        temp += "\n\t}\n";

        temp += "\n\nstd::string json_encode(const " + jsonobjtypename + " &json_reflectobj, bool escape_json)\n\t{\n";
        temp += "\tstd::string _out;\n\t_out.reserve(256);\n\tjson_encode(_out, json_reflectobj, escape_json);\n\treturn _out;\n\t}\n";

        temp += "\n\nvoid json_encode(std::string &_out, const std::vector<" + jsonobjtypename + "> &json_reflectobj, bool escape_json)";
        temp += R"(
        {
        _out += "[";

            for(unsigned int i=0;i<json_reflectobj.size();i++)
            {
                if(i>0)
                {
                    _out += ",";
                }
                json_encode(_out, json_reflectobj[i], escape_json);
            }

        _out += "]";
        }
            )";

        temp += "\n\nstd::string json_encode(const std::vector<" + jsonobjtypename + "> &json_reflectobj, bool escape_json)";
        temp += R"(
        {
        std::string _out;
        _out.reserve(64 + json_reflectobj.size() * 128);
        json_encode(_out, json_reflectobj, escape_json);
        return _out;
        }
            )";
        if (json_reflect_data.has_view)
        {
            // T3 零拷贝：view struct 只带源行指针 + 计算字段，encode 直接读 v.src->，无中间行拷贝
            temp += "\n\nvoid json_encode(std::string &_out, const " + jsonobjtypename +
                    "_view_t &v, [[maybe_unused]] bool escape_json)\n\t{\n";
            temp += single_obj_to_json(json_reflect_data, jsonobjtypename, "v.src->", false, 1, true,
                                       &json_reflect_data.view_computed);
            temp += "\n\t}\n";
        }
        return temp;
    }
    std::string jsonobjfuncfrom_json(const struct obj_reflect_type &json_reflect_data,
                                     const std::string &jsonobjtypename)
    {
        std::string temp;
        // std::string objname=jsonobjtypename+".";
        // to_json
        temp = single_obj_fromjson(json_reflect_data, jsonobjtypename, 0);
        temp += array_obj_fromjson(jsonobjtypename);
        return temp;
    }
    std::string single_obj_fromjson(const struct obj_reflect_type &json_reflect_data,
                                    const std::string &jsonobjtypename,
                                    [[maybe_unused]] unsigned int levelnum = 0)
    {
        std::string tempcontent;
        std::string tempobjname = "json_reflectobj.";
        unsigned int ishas      = 0;
        std::string obj_name_array_tempname;

        tempcontent = R"(  
     unsigned int json_decode()";
        tempcontent += jsonobjtypename;
        tempcontent += R"( &json_reflectobj,const std::string &_json_data,unsigned int _offset)
     {           
             bool _isarray=false;
        for(;_offset<_json_data.size();_offset++)
        {
            if(_json_data[_offset]=='{')
            {
                break;
            }
            if(_json_data[_offset]=='[')
            {
                _isarray=true;
                break;
            }
        }

        if(_isarray)
        {
            for(;_offset<_json_data.size();_offset++)
            {
                if(_json_data[_offset]=='{')
                {
                    _isarray=false;
                    break;
                }   
            }
        }

        if(_isarray==false)
        {
            if(_json_data[_offset]=='{')
            {
                _offset++;
            }
            std::string _json_key_name,_json_value_name;
            for(;_offset<_json_data.size();_offset++)
            {

                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    return _offset;
                }
                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    unsigned int temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);

                    _offset=temp_offset;
                    if(_offset < _json_data.size() &&_json_data[_offset]==0x22)
                    {
                        _offset+=1;
                    }
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() &&_json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);
                    
                    )";
        // ── 指针归一化（decode 侧）：扫描 children，对指针字段生成分配代码和解引用访问前缀 ──
        // 和 encode 侧 single_obj_itemto_json 里的归一化逻辑一致
        // 由于 _children 是 const 引用，我们拷贝一份改 type 以便后续分支直接命中
        std::vector<struct obj_reflect_type> _children = json_reflect_data.children;
        struct DecodeFieldInfo {
            bool is_ptr = false;
            std::string access_expr;   // 解引用后的访问路径，如 "*json_reflectobj.tags"
            std::string alloc_expr;    // 指针判空+分配代码（仅指针字段有）
        };
        std::vector<DecodeFieldInfo> _decode_field_info(_children.size());
        for (std::size_t _fi = 0; _fi < _children.size(); ++_fi)
        {
            auto &_c = _children[_fi];
            DecodeFieldInfo _info;
            std::string _bt = _c.type;
            while (!_bt.empty() && (_bt.back() == '*' || _bt.back() == ' '))
            {
                if (_bt.back() == '*') { _info.is_ptr = true; _bt.pop_back(); }
                else                  _bt.pop_back();
            }
            if (_bt.size() >= 5 &&
                _bt.compare(_bt.size() - 5, 5, "const") == 0)
            {
                _bt.resize(_bt.size() - 5);
                while (!_bt.empty() && _bt.back() == ' ') _bt.pop_back();
            }
            if (_info.is_ptr)
            {
                // 改写 _c.type 为裸类型，后续原有分支判断直接命中
                _c.type = _bt;
                // access_expr: "*" + tempobjname + bare_name → 解引用后访问
                _info.access_expr = "(*" + tempobjname + _c.name + ")";
                _info.alloc_expr  =
                    "if ((" + tempobjname + _c.name + ") == nullptr) "
                    "{ " + tempobjname + _c.name + " = new " + _bt + "(); }\n";
            }
            else
            {
                _info.access_expr = tempobjname + _c.name;
                _info.alloc_expr.clear();
            }
            _decode_field_info[_fi] = std::move(_info);
        }
        for (unsigned int _ri = 0; _ri < _children.size(); _ri++)
        {
            if (_children[_ri].type == "rawjson")
            {
                tempcontent += R"(
                    if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[_ri].name;
                tempcontent += R"("))
                    {
                        unsigned int _raw_begin=_offset;
                        unsigned int _raw_end=_paozhu_json_skip_value(_json_data,_offset);
                        if(_raw_end>_raw_begin && _raw_end<=_json_data.size())
                        {
                            )";
                tempcontent += tempobjname;
                tempcontent += _children[_ri].name;
                tempcontent += R"(.assign(_json_data,_raw_begin,_raw_end-_raw_begin);
                        }
                        _offset=_raw_end;
                        if(_offset>0){_offset-=1;}
                        continue;
                    }
                    )";
            }
        }
        tempcontent += R"(
                    if(_offset < _json_data.size() &&_json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                        //1 内置 struct map<std::string,*>
                        //递归代码
                    )";
        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {
            if (_children[i].type == "struct")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].varname;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                std::string temp_obj_name_obj = tempobjname + _children[i].varname;

                tempcontent += object_item_fromjson(_children[i], temp_obj_name_obj, 1);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,int>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 6);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,std::string>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 7);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<int,std::string>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 8);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,float>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 9);
                tempcontent += R"(
                            }
                            )";
            }
            else if (is_user_reflect_type(_children[i].type))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                tempcontent += R"(
                            _offset=)";
                tempcontent += "json_decode(" + _decode_field_info[i].access_expr;
                tempcontent += R"(,_json_data,_offset);
                            }
                            )";
            }
        }

        // 当没有item时候
        if (ishas == 0)
        {
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == '}')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }

        tempcontent += R"(                        

                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
                        continue;   
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                        //////////////////////////////////////////////////////////////////////
                        //begin level1 []
                        //vector<std::string> vector<std::pair<std::string,*>>   vector<vector<int|long|float|double>>
                        //如果是非内置类型 直接使用json_decode<>

                        //递归代码     

                    )";

        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {

            if (_children[i].type.size() > 12 &&
                _children[i].type.starts_with("std::vector<std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 30);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<unsigned long long>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 21);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<long long>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 22);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<double>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 10);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<float>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 11);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<unsigned int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 23);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 24);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type == "std::vector<std::vector<std::string>>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 60);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<double>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 40);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<float>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 41);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<unsigned int>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 53);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<int>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 54);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 6);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 7);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<int,std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 8);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,float>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 9);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<") &&
                     _children[i].type.size() >= 3 &&
                     _children[i].type.compare(_children[i].type.size() - 3, 3, " *>") == 0)
            {
                // vector<T*>: no decoder for pointer vectors yet; skip the JSON value
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {
                                _offset = _paozhu_json_skip_value(_json_data, _offset);
                            )";
                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                _offset=json_decode()";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"(,_json_data,_offset);
                            )";

                tempcontent += R"(     
                            }
                            )";
            }
        }

        // 当没有item时候
        if (ishas == 0)
        {
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == ']')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }
        tempcontent += R"(
                        //直接下一个，不用处理键值
                        if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }
                        continue;    
                        //end level1[]
                        ////////////////////////////////////////////////////////////////////
                    }
                    else if(_json_data[_offset]==0x22)
                    {
                        //如果键值也是字符串
                        temp_offset=_offset;
                        _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
                        _offset=temp_offset;
                        if(_json_data[_offset]==0x22)
                        {
                            if((_offset+1)<_json_data.size())
                            {
                                if(_json_data[_offset+1]!=']'&&_json_data[_offset+1]!='}')
                                {
                                    _offset+=1;
                                }
                            }
                        }
                    }
                    else
                    {
                        //表示是数字 bool NULL
                        for(;_offset<_json_data.size();_offset++)
                        {
                            //结束条件
                            if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                            {
                                break;
                            }
                            _json_value_name.push_back(_json_data[_offset]);
                        }
                        //让前面循环退出或返回
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    ////////////////////////////////////////////////////////
                    // level1
                    //处理对象赋值
                    )";

        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {
            if (_children[i].type == "char" ||
                _children[i].type == "unsigned char" ||
                _children[i].type == "signed char")
            {
                if (ishas > 0)
                {
                    tempcontent += "else ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    int _chartmp = 0;
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _chartmp);
                                    if (_fcres.ec != std::errc())
                                    {
                                        _chartmp = 0;
                                    }
                                    )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = static_cast<decltype()";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"()>(_chartmp);
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("unsigned"))
            {
                if (ishas > 0)
                {
                    tempcontent += "else ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("int"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("long"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("float"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("double"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("std::string"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {

                                )";

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1);

                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"(=_json_value_name;)";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("bool"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {
                                )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");)";
                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
        }

        tempcontent += R"(
                    ////////////////////////////////////////////////////////
                    //继续循环下一个键值
                    continue;
                }
            }
        }
        return _offset;
    }
)";
        return tempcontent;
    }

    std::string object_item_fromjson(const struct obj_reflect_type &json_reflect_data,
                                     const std::string &jsonobjtypename,
                                     [[maybe_unused]] unsigned int levelnum = 0)
    {
        std::string tempcontent;
        std::string tempobjname = jsonobjtypename + ".";

        // ── 指针归一化（decode 侧）：拷贝 children 并解引用指针字段
        std::vector<struct obj_reflect_type> _children = json_reflect_data.children;
        struct DecodeFieldInfo {
            bool is_ptr = false;
            std::string access_expr;
            std::string alloc_expr;
        };
        std::vector<DecodeFieldInfo> _decode_field_info(_children.size());
        for (std::size_t _fi = 0; _fi < _children.size(); ++_fi)
        {
            auto &_c = _children[_fi];
            DecodeFieldInfo _info;
            std::string _bt = _c.type;
            while (!_bt.empty() && (_bt.back() == '*' || _bt.back() == ' '))
            {
                if (_bt.back() == '*') { _info.is_ptr = true; _bt.pop_back(); }
                else                  _bt.pop_back();
            }
            if (_bt.size() >= 5 && _bt.compare(_bt.size() - 5, 5, "const") == 0)
            {
                _bt.resize(_bt.size() - 5);
                while (!_bt.empty() && _bt.back() == ' ') _bt.pop_back();
            }
            if (_info.is_ptr)
            {
                _c.type = _bt;
                _info.access_expr = "(*" + tempobjname + _c.name + ")";
                _info.alloc_expr  =
                    "if ((" + tempobjname + _c.name + ") == nullptr) "
                    "{ " + tempobjname + _c.name + " = new " + _bt + "(); }\n";
            }
            else
            {
                _info.access_expr = tempobjname + _c.name;
                _info.alloc_expr.clear();
            }
            _decode_field_info[_fi] = std::move(_info);
        }
        unsigned ishas          = 0;

        std::string obj_name_array_tempname;
        std::string ptype_tempname;

        tempcontent = R"(  

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }

                //直到引号
                if(_json_data[_offset]==0x22)
                {
                    temp_offset=_offset;
                    _json_value_name.clear();
                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
                    _offset=temp_offset;
                    if(_json_data[_offset]==0x22)
                    {
                        if((_offset+1)<_json_data.size())
                        {
                            if(_json_data[_offset+1]!=']'&&_json_data[_offset+1]!='}')
                            {
                                _offset+=1;
                            }
                        }
                    }
                    //键名 后就是键值类型 循环去除空格
                    _offset=http::json_string_trim(_json_data,_offset);
                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                    {
                        return _offset; 
                    }
                    _offset++;
                    _offset=http::json_string_trim(_json_data,_offset);

                    )";
        for (unsigned int _ri = 0; _ri < _children.size(); _ri++)
        {
            if (_children[_ri].type == "rawjson")
            {
                tempcontent += R"(
                    if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[_ri].name;
                tempcontent += R"("))
                    {
                        unsigned int _raw_begin=_offset;
                        unsigned int _raw_end=_paozhu_json_skip_value(_json_data,_offset);
                        if(_raw_end>_raw_begin && _raw_end<=_json_data.size())
                        {
                            )";
                tempcontent += tempobjname;
                tempcontent += _children[_ri].name;
                tempcontent += R"(.assign(_json_data,_raw_begin,_raw_end-_raw_begin);
                        }
                        _offset=_raw_end;
                        if(_offset>0){_offset-=1;}
                        continue;
                    }
                    )";
            }
        }
        tempcontent += R"(
                    if(_offset < _json_data.size() && _json_data[_offset]=='{')
                    {   //还是一个对象，表示有嵌套对象
                    )";

        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {
            if (_children[i].type == "struct")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].varname;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                std::string temp_obj_name_obj = tempobjname + _children[i].varname;

                tempcontent += object_item_fromjson(_children[i], temp_obj_name_obj, levelnum);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,int>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 6);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,std::string>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 7);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<int,std::string>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 8);
                tempcontent += R"(
                            }
                            )";
            }
            else if (_children[i].type == "std::map<std::string,float>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 9);
                tempcontent += R"(
                            }
                            )";
            }
            else if (is_user_reflect_type(_children[i].type))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                tempcontent += R"(
                            _offset=)";
                tempcontent += "json_decode(" + _decode_field_info[i].access_expr;
                tempcontent += R"(,_json_data,_offset);
                            }
                            )";
            }
        }

        // 当没有item时候
        if (ishas == 0)
        {

            // 当没有item时候
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == '}')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }

        tempcontent += R"(
                        if( _offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                        {
                            _offset-=1;
                        }  
                        continue;    
                    }
                    else if(_json_data[_offset]=='[')
                    {   //表示有数组 
                    )";

        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {

            if (_children[i].type.size() > 12 &&
                _children[i].type.starts_with("std::vector<std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 30);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<unsigned long long>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 21);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<long long>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 22);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<double>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 10);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<float>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 11);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<unsigned int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 23);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 24);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type == "std::vector<std::vector<std::string>>")
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 60);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<double>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 40);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<float>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 41);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<unsigned int>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 53);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector<std::vector<int>>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 54);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,int>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 6);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 7);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<int,std::string>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 8);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::map<std::string,float>"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }
                obj_name_array_tempname = _decode_field_info[i].access_expr;
                tempcontent += array_item_fromjson(_children[i], obj_name_array_tempname, 1, 9);

                tempcontent += R"(     
                            }
                            )";
            }
            else if (_children[i].type.size() > 12 &&
                     _children[i].type.starts_with("std::vector"))
            {
                ishas = 1;
                tempcontent += R"(
                            if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                // tempcontent+=array_item_fromjson(_children[i],jsonobjtypename,1,0);

                tempcontent += R"(
                                _offset=json_decode()";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"(,_json_data,_offset);
                            )";

                tempcontent += R"(     
                            }
                            )";
            }
        }

        // 当没有item时候
        if (ishas == 0)
        {

            // 当没有item时候
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == ']')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }
        tempcontent += R"(  
                        if(_offset < _json_data.size() && _json_data[_offset]==']')
                        {
                            _offset-=1;
                        }
                        //嵌套对象收尾的 `}` 子级已停在原地，交给 continue 后的 ++ 越过它，回到父层继续后续字段
                        continue;    
                    }
                    else if(_json_data[_offset]==0x22)
                    {
                        //如果键值也是字符串
                        temp_offset=_offset;
                        _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
                        _offset=temp_offset;
                        if(_json_data[_offset]==0x22)
                        {
                            if((_offset+1)<_json_data.size())
                            {
                                if(_json_data[_offset+1]!=']'&&_json_data[_offset+1]!='}')
                                {
                                    _offset+=1;
                                }
                            }
                        }
                    }
                    else
                    {
                        //表示是数字 bool NULL
                        for(;_offset<_json_data.size();_offset++)
                        {
                            //结束条件
                            if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                            {
                                break;
                            }
                            _json_value_name.push_back(_json_data[_offset]);
                        }
                        //让前面循环退出或返回 主要与数组不同这里是大括号
                        if(_offset < _json_data.size() && _json_data[_offset]=='}')
                        {
                            _offset-=1;
                        }
                    }
                    )";

        ishas = 0;
        for (unsigned int i = 0; i < _children.size(); i++)
        {

            if (_children[i].type == "char" ||
                _children[i].type == "unsigned char" ||
                _children[i].type == "signed char")
            {
                if (ishas > 0)
                {
                    tempcontent += "else ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    int _chartmp = 0;
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _chartmp);
                                    if (_fcres.ec != std::errc())
                                    {
                                        _chartmp = 0;
                                    }
                                    )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = static_cast<decltype()";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"()>(_chartmp);
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("unsigned"))
            {
                if (ishas > 0)
                {
                    tempcontent += "else ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("int"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("long"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("float"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("double"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {)";
                if (_decode_field_info[i].is_ptr) { tempcontent += _decode_field_info[i].alloc_expr; }

                tempcontent += R"(
                                {
                                    auto _fcres = std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"();
                                    if (_fcres.ec != std::errc())
                                    {
                                        )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = 0;
                                    }
                                }
                            )";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("std::string"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {

                                )";

                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"(=_json_value_name;)";

                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
            else if (_children[i].type.starts_with("bool"))
            {
                if (ishas > 0)
                {
                    tempcontent += "\t\t\telse ";
                }
                tempcontent += R"(if (http::str_casecmp(_json_key_name, ")";
                tempcontent += _children[i].name;
                tempcontent += R"("))
                            {
                                )";
                tempcontent += tempobjname;
                tempcontent += _children[i].name;
                tempcontent += R"( = (_json_value_name=="true"||_json_value_name=="1"||_json_value_name=="TRUE"||_json_value_name=="True");)";
                tempcontent += R"(     
                            }
                            )";
                ishas += 1;
            }
        }

        tempcontent += R"(  
                    //直接下一个，不用处理键值
                    continue;   

                }
            }

            )";
        return tempcontent;
    }

    std::string array_item_fromjson(const struct obj_reflect_type &json_reflect_data,
                                    const std::string &jsonobjtypename,
                                    [[maybe_unused]] unsigned int levelnum = 0,
                                    unsigned int typenum                   = 0)
    {
        std::string tempcontent;
        std::string tempobjname = jsonobjtypename + ".";
        unsigned ishas          = 0;

        tempcontent = R"(  
            if(_json_data[_offset]==0x5B||_json_data[_offset]==0x7D)
            {
                _offset+=1;
            }

            for(;_offset<_json_data.size();_offset++)
            {
                //去除空格
                _offset=http::json_string_trim(_json_data,_offset);
                //如果是右侧括号表示这个对象已经结束
                if(_json_data[_offset]==0x5D||_json_data[_offset]==0x7D)
                {
                    _offset+=1;
                    break;
                }
                //直到引号
                if(_json_data[_offset]=='{')
                {   //还是一个对象，表示有嵌套对象
                    //_offset=psy::json_decode(_json_data,_offset);
                    //直接下一个，不用处理键值
                    //需要动态生成 std::stol bool string
                    //json_reflectobj.children.push_back(_json_key_name,_json_value_name);
                    )";
        ishas       = 0;

        if (typenum == 6)
        {
            ishas = 1;
            tempcontent += R"( 
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                _offset=http::json_string_trim(_json_data,_offset);
                                if (_json_data[_offset] == ']' || _json_data[_offset] == '}')
                                {
                                    break;
                                }
                                if(_json_data[_offset]==0x22)
                                {
                                    unsigned int t_offset=_offset;
                                    
                                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_offset);
                                    _offset=t_offset;
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    //键名 后就是键值类型 循环去除空格
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                                    {
                                        return _offset; 
                                    }
                                    _offset+=1;
                                    _json_value_name.clear();
                                    for(;_offset<_json_data.size();_offset++)
                                    {
                                        //结束条件
                                        if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                                        {
                                            break;
                                        }
                                        _json_value_name.push_back(_json_data[_offset]);
                                    }
                                    )";

            tempcontent += R"( 
                                     try{
                                        )";
            tempcontent += jsonobjtypename;
            tempcontent += R"([_json_key_name]=std::stoi(_json_value_name);
                                    }catch (...) 
                                    { 
                                        )";
            tempcontent += jsonobjtypename;
            tempcontent += R"([_json_key_name]=0;
                                    }
                                    )";
            tempcontent += R"( 
                                }
                                if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                                {
                                    break;
                                }
                                
                            }
                            )";
        }
        else if (typenum == 7)
        {
            ishas = 1;
            tempcontent += R"( 
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                _offset=http::json_string_trim(_json_data,_offset);
                                if (_json_data[_offset] == ']' || _json_data[_offset] == '}')
                                {
                                    break;
                                }
                                if(_json_data[_offset]==0x22)
                                {
                                    unsigned int t_offset=_offset;
                                    
                                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_offset);
                                    _offset=t_offset;
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    //键名 后就是键值类型 循环去除空格
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                                    {
                                        return _offset; 
                                    }
                                    _offset+=1;
                                                                        unsigned int t_value_offset=_offset;
                                    _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_value_offset);
                                    _offset=t_value_offset;
                                    if(_offset < _json_data.size() && _json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"([_json_key_name]=_json_value_name;
                                    )";

            tempcontent += R"( 
                                }
                                if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                                {
                                    break;
                                }
                                
                            }
                            )";
        }
        else if (typenum == 8)
        {
            ishas = 1;
            tempcontent += R"( 
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                _offset=http::json_string_trim(_json_data,_offset);
                                if (_json_data[_offset] == ']' || _json_data[_offset] == '}')
                                {
                                    break;
                                }
                                if(_json_data[_offset]==0x22)
                                {
                                    unsigned int t_offset=_offset;
                                    
                                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_offset);
                                    _offset=t_offset;
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    //键名 后就是键值类型 循环去除空格
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                                    {
                                        return _offset; 
                                    }
                                    _offset+=1;
                                                                        unsigned int t_value_offset=_offset;
                                    _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_value_offset);
                                    _offset=t_value_offset;
                                    if(_offset < _json_data.size() && _json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    )";

            tempcontent += R"( 
                                     try{
                                        int a=)";
            tempcontent += "std::stoi(_json_key_name);";
            tempcontent += jsonobjtypename;
            tempcontent += R"([a]=_json_value_name;
                                    }catch (...) 
                                    { 

                                    }
                                   
                                    )";
            tempcontent += R"( 
                                }
                                if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                                {
                                    break;
                                }
                                
                            }
                            )";
        }
        else if (typenum == 9)
        {
            ishas = 1;
            tempcontent += R"( 
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                _offset=http::json_string_trim(_json_data,_offset);
                                if (_json_data[_offset] == ']' || _json_data[_offset] == '}')
                                {
                                    break;
                                }
                                if(_json_data[_offset]==0x22)
                                {
                                    unsigned int t_offset=_offset;
                                    
                                    _json_key_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,t_offset);
                                    _offset=t_offset;
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_json_data[_offset]==0x22)
                                    {
                                        _offset+=1;
                                    }
                                    //键名 后就是键值类型 循环去除空格
                                    _offset=http::json_string_trim(_json_data,_offset);
                                    if(_offset < _json_data.size() && _json_data[_offset]!=':')
                                    {
                                        return _offset; 
                                    }
                                    _offset+=1;
                                    _json_value_name.clear();
                                    for(;_offset<_json_data.size();_offset++)
                                    {
                                        //结束条件
                                        if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                                        {
                                            break;
                                        }
                                        _json_value_name.push_back(_json_data[_offset]);
                                    }
                                    
                                    )";

            tempcontent += R"( 
                                     try{
                                        )";
            tempcontent += jsonobjtypename;
            tempcontent += R"([_json_key_name]=std::stof(_json_value_name);
                                    }catch (...) 
                                    { 
                                         )";
            tempcontent += jsonobjtypename;
            tempcontent += R"([_json_key_name]=0.0;
                                    }
                                   
                                    )";
            tempcontent += R"( 
                                }
                                if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                                {
                                    break;
                                }
                                
                            }
                            )";
        }

        if (ishas == 0)
        {
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == '}')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }

        tempcontent += R"(  
                    if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                    {
                        _offset-=1;
                    }
                    continue;    
                }
                else if(_json_data[_offset]=='[')
                {   //表示有数组 
                    ///////////////////////////////////////////////////////
                )";

        ishas = 0;

        if (typenum > 39)
        {
            ishas                   = 1;
            unsigned int temptype_a = typenum - 30;

            if (typenum == 24)
            {
                tempcontent += R"( std::vector<int> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }
            if (typenum == 23)
            {

                tempcontent += R"( std::vector<unsigned int> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            if (typenum == 10)
            {
                tempcontent += R"( std::vector<double> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            if (typenum == 11)
            {

                tempcontent += R"( std::vector<float> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            if (typenum == 21)
            {
                tempcontent += R"( std::vector<unsigned long long> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            if (typenum == 22)
            {

                tempcontent += R"( std::vector<long long> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            if (temptype_a == 30)
            {
                tempcontent += R"( std::vector<std::string> a;
                                    )";
                tempcontent += jsonobjtypename;
                tempcontent += R"(.push_back(a);)";
            }

            tempcontent += R"(
                        unsigned int temp_size=)";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.size();
                        temp_size-=1;
                        )";

            std::string tempobjname_a = jsonobjtypename + "[temp_size]";
            tempcontent += array_item_fromjson(json_reflect_data, tempobjname_a, levelnum, temptype_a);
        }

        // 当没有item时候
        if (ishas == 0)
        {
            // 当没有item时候
            tempcontent += R"(
                            _offset++;
                            for ( ; _offset < _json_data.size(); _offset++)
                            {
                                if (_json_data[_offset] == ']')
                                {
                                    //offset++;
                                    break;
                                }
                                if (_json_data[_offset] == '"')
                                {
                                    _offset++;
                                    for ( ; _offset < _json_data.size(); _offset++)
                                    {
                                        if (_json_data[_offset] == '"'&&_json_data[_offset-1]!=0x5C)
                                        {
                                            break;
                                        }
                                    }
                                }
                            }
                        )";
        }

        tempcontent += R"(  
                    ///////////////////////////////////////////////////////
                    //直接下一个，不用处理键值
                    if(_offset < _json_data.size() && (_json_data[_offset]==']'||_json_data[_offset]=='}'))
                    {
                        _offset-=1;
                    }
                    continue;    
                }
                else if(_json_data[_offset]==0x22)
                {
                    //如果键值也是字符串
                    temp_offset=_offset;
                    _json_value_name=http::jsonstring_to_utf8(&_json_data[_offset],_json_data.size()-_offset,temp_offset);
                    _offset=temp_offset;
                    if(_json_data[_offset]==0x22)
                    {
                        if((_offset+1)<_json_data.size())
                        {
                            if(_json_data[_offset+1]!=']'&&_json_data[_offset+1]!='}')
                            {
                                _offset+=1;
                            }
                        }
                        
                    }
                    //json_reflectobj.children.push_back(_json_key_name,_json_value_name);
                }
                else
                {
                    //表示是数字 bool NULL
                    for(;_offset<_json_data.size();_offset++)
                    {
                        //结束条件
                        if(_json_data[_offset]==','||_json_data[_offset]==']'||_json_data[_offset]=='}'||_json_data[_offset]==0x20||_json_data[_offset]==0x0A||_json_data[_offset]==0x0D||_json_data[_offset]=='\t')
                        {
                            break;
                        }
                        _json_value_name.push_back(_json_data[_offset]);
                    }
                    //让前面循环退出或返回 主要与对象不同这里是中括号
                    if(_offset < _json_data.size() && _json_data[_offset]==']')
                    {
                        _offset-=1;
                    }
                }
                // 数字  bool std::string 列表
                //直接下一个，不用处理键值
                /////////////////////////////
                )";

        if (typenum == 24)
        {
            tempcontent += R"(
                                {
                                    int _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }
        if (typenum == 23)
        {
            tempcontent += R"(
                                {
                                    unsigned int _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }

        if (typenum == 10)
        {
            tempcontent += R"(
                                {
                                    double _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }

        if (typenum == 11)
        {
            tempcontent += R"(
                                {
                                    float _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }

        if (typenum == 21)
        {
            tempcontent += R"(
                                {
                                    unsigned long long _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }

        if (typenum == 22)
        {
            tempcontent += R"(
                                {
                                    long long _fcv = 0;
                                    std::from_chars(_json_value_name.data(), _json_value_name.data() + _json_value_name.size(), _fcv);
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_fcv);
                                }
                            )";
        }

        if (typenum == 30)
        {
            tempcontent += R"(
                                    )";
            tempcontent += jsonobjtypename;
            tempcontent += R"(.push_back(_json_value_name); _json_value_name.clear();)";
        }

        tempcontent += R"(  
                /////////////////////////////
                continue;   
            }
        )";
        return tempcontent;
    }

    std::string array_obj_fromjson(const std::string &jsonobjtypename)
    {
        std::string tempcontent;
        tempcontent = R"(  
unsigned int json_decode(std::vector<)";
        tempcontent += jsonobjtypename;
        tempcontent += R"(> &json_reflectobj,const std::string &_json_data,unsigned int _offset)
      {          
             json_reflectobj.clear();
             bool _isarray=false;
        for(;_offset<_json_data.size();_offset++)
        {
            if(_json_data[_offset]=='{')
            {
                break;
            }
            if(_json_data[_offset]=='[')
            {
                _isarray=true;
                break;
            }
        }

        if(_isarray)
        {
            if(_json_data[_offset]=='[')
            {
                _offset+=1;
            }
            for(;_offset<_json_data.size();_offset++)
            {
                _offset=http::json_string_trim(_json_data,_offset);
                //直接返回，这样可以防插入空的对象
                if(_json_data[_offset]==0x5D)
                {
                    return _offset;
                }else if(_json_data[_offset]=='{')
                {
                    )";
        tempcontent += jsonobjtypename;
        tempcontent += R"( temp;
                    _offset=json_decode(temp,_json_data,_offset);
                    json_reflectobj.push_back(temp);
                }

            }
            
        }
        else
        {
            )";
        tempcontent += jsonobjtypename;
        tempcontent += R"( temp;
            _offset=json_decode(temp,_json_data,_offset);
            json_reflectobj.push_back(temp);
            
        }

        return _offset; 
    }
         )";
        return tempcontent;
    }

    std::string single_obj_to_json(const struct obj_reflect_type &json_reflect_data,
                                   const std::string &jsonobjtypename,
                                   std::string objnameval = "",
                                   bool isheadcontent     = true,
                                   unsigned int leveobj   = 1,
                                   bool is_view           = false,
                                   const std::vector<std::string> *computed = nullptr)
    {
        (void)isheadcontent;
        // 分隔符折叠：`{` / `,` / 字符串字段的收尾 `"` 不再单独 append，
        // 而是拼进下一个字段 key 的同一条字面量，输出形态与手写版一致：
        //   _out += "{\"id\":";  _out += ",\"price\":";  _out += "\",\"name\":\"";
        std::string maincontent;
        // view 模式下 objnameval 已是 "v.src->"，再补点会断表达式
        std::string tempobjname = is_view ? objnameval : objnameval + ".";
        bool first_field        = true;
        bool prev_close_quote   = false;
        const std::string needle = "_out += \"";
        for (unsigned int i = 0; i < json_reflect_data.children.size(); i++)
        {
            if (json_reflect_data.children[i].name.size() > 0 && json_reflect_data.children[i].name[0] == '_')
            {
                continue;
            }
            std::string chunk;
            if (json_reflect_data.children[i].type == "struct")
            {
                std::string templevel = tempobjname + json_reflect_data.children[i].varname;
                chunk += jr_key_stmt(json_reflect_data.children[i].varname);
                unsigned int newlevelobj = leveobj + 1;
                chunk +=
                    single_obj_to_json(json_reflect_data.children[i], jsonobjtypename, templevel, false, newlevelobj);
            }
            else
            {
                std::string fieldbase = tempobjname;
                if (is_view && computed != nullptr)
                {
                    for (const std::string &cname : *computed)
                    {
                        if (cname == json_reflect_data.children[i].name)
                        {
                            // view 计算字段直接读 view struct 成员，不经 src
                            fieldbase = "v.";
                            break;
                        }
                    }
                }
                chunk +=
                    single_obj_itemto_json(json_reflect_data.children[i], jsonobjtypename, fieldbase, leveobj);
            }
            std::string pre;
            if (first_field)
            {
                pre = "{";
            }
            else if (prev_close_quote)
            {
                // 插入点在 key 自带 `\"` 之前，这里只需补 收尾引号+逗号：`\",`
                pre = "\\\"";
                pre += ",";
            }
            else
            {
                pre = ",";
            }
            std::size_t pos = chunk.find(needle);
            if (pos != std::string::npos)
            {
                chunk.insert(pos + needle.size(), pre);
            }
            else
            {
                maincontent += "\t_out += \"";
                maincontent += pre;
                maincontent += "\";\n\t";
            }
            maincontent += chunk;
            prev_close_quote = (json_reflect_data.children[i].type == "std::string");
            first_field      = false;
        }

        if (first_field)
        {
            maincontent += "\n    _out += \"{}\";\n";
        }
        else if (prev_close_quote)
        {
            maincontent += "\n    _out += \"\\\"}\";\n";
        }
        else
        {
            maincontent += "\n    _out += \"}\";\n";
        }

        return maincontent;
    }
    // ---- 生成体 inline 输出块辅助（只产文本，不引入框架 helper）----
    // 生成: _out += "\"name\":";
    std::string jr_key_stmt(const std::string &name)
    {
        std::string s = R"XJ(_out += "\")XJ";
        s += name;
        s += R"XJ(\":";)XJ";
        return s + "\n";
    }
    // 生成: _out += "\"name\":\"";
    std::string jr_key_open_str(const std::string &name)
    {
        std::string s = R"XJ(_out += "\")XJ";
        s += name;
        s += R"XJ(\":\"";)XJ";
        return s + "\n";
    }
    // escape_json=false 分支：最小转义（" \ 控制符），UTF-8 原样透传，零临时串
    std::string jr_escape_block(const std::string &expr)
    {
        std::string s = "if (escape_json)\n{\n    _out += http::utf8_to_jsonstring(";
        s += expr;
        s += ");\n}\nelse\n{\n";
        s += R"XJ(    const std::string &_esc_v = ()XJ";
        s += expr;
        s += R"XJ();
    const char *_esc_p = _esc_v.data();
    const char *_esc_e = _esc_p + _esc_v.size();
    const char *_esc_s = _esc_p;
    while ((std::size_t)(_esc_e - _esc_p) >= 8)
    {
        unsigned long long _esc_w;
        std::memcpy(&_esc_w, _esc_p, 8);
        const unsigned long long _esc_r01 = 0x0101010101010101ULL;
        const unsigned long long _esc_r80 = 0x8080808080808080ULL;
        unsigned long long _esc_t = _esc_w & 0xE0E0E0E0E0E0E0E0ULL;
        unsigned long long _esc_q = _esc_w ^ 0x2222222222222222ULL;
        unsigned long long _esc_b = _esc_w ^ 0x5C5C5C5C5C5C5C5CULL;
        unsigned long long _esc_h = ((_esc_t - _esc_r01) & ~_esc_t & _esc_r80)
            | ((_esc_q - _esc_r01) & ~_esc_q & _esc_r80)
            | ((_esc_b - _esc_r01) & ~_esc_b & _esc_r80);
        if (_esc_h != 0ULL)
        {
            break;
        }
        _esc_p += 8;
    }
    for (; _esc_p != _esc_e; ++_esc_p)
    {
        unsigned char _esc_c = (unsigned char)(*_esc_p);
        if (jr_esc_tab.t[_esc_c] != 0)
        {
            _out.append(_esc_s, (std::size_t)(_esc_p - _esc_s));
            if (_esc_c == 0x22) { _out += "\\\""; }
            else if (_esc_c == 0x5C) { _out += "\\\\"; }
            else if (_esc_c == 0x08) { _out += "\\b"; }
            else if (_esc_c == 0x0C) { _out += "\\f"; }
            else if (_esc_c == 0x0A) { _out += "\\n"; }
            else if (_esc_c == 0x0D) { _out += "\\r"; }
            else if (_esc_c == 0x09) { _out += "\\t"; }
            else
            {
                static const char _esc_hex[17] = "0123456789abcdef";
                _out += "\\u00";
                _out.push_back(_esc_hex[(_esc_c >> 4) & 0x0F]);
                _out.push_back(_esc_hex[_esc_c & 0x0F]);
            }
            _esc_s = _esc_p + 1;
        }
    }
    _out.append(_esc_s, (std::size_t)(_esc_e - _esc_s));
)XJ";
        s += "}\n";
        return s;
    }
    std::string jr_int_block(const std::string &expr, bool is_unsigned)
    {
        std::string s;
        if (is_unsigned)
        {
            s += "{\n    unsigned long long _iv = (unsigned long long)(";
            s += expr;
            s += R"XJ();
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do { *(--_ip) = (char)('0' + (_iv % 10ULL)); _iv /= 10ULL; } while (_iv != 0ULL);
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
)XJ";
            return s;
        }
        s += "{\n    long long _iv = (long long)(";
        s += expr;
        s += R"XJ();
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    bool _ineg = _iv < 0;
    unsigned long long _iu = _ineg ? (unsigned long long)(-(_iv + 1)) + 1ULL : (unsigned long long)_iv;
    do { *(--_ip) = (char)('0' + (_iu % 10ULL)); _iu /= 10ULL; } while (_iu != 0ULL);
    if (_ineg) { *(--_ip) = '-'; }
    _out.append(_ip, (std::size_t)(_ib + sizeof(_ib) - _ip));
}
)XJ";
        return s;
    }
    std::string jr_float_block(const std::string &expr)
    {
        std::string s = "{\n    std::string _ftemp;\n    std::stringstream _floatstream;\n    _floatstream.precision(15);\n    _floatstream <<(";
        s += expr;
        s += R"XJ();
    _ftemp = _floatstream.str();
    unsigned int _fi = 0;
    for (; _fi < _ftemp.length(); _fi++)
    {
        if (_ftemp[_fi] == '.')
        {
            break;
        }
    }
    if (_fi == _ftemp.length())
    {
        _ftemp.append(".0");
    }
    _out += _ftemp;
}
)XJ";
        return s;
    }
    std::string single_obj_itemto_json(const struct obj_reflect_type &json_reflect_data,
                                       const std::string &jsonobjtypename,
                                       std::string pre_name                   = "",
                                       [[maybe_unused]] unsigned int levelnum = 0)
    {
        std::string maincontent;
        std::string selfitem     = "std::vector<" + jsonobjtypename + ">";
        std::string selfitem_ptr = "std::vector<" + jsonobjtypename + " *>";

        // ── vector<T*> 指针元素检查（在归一化之前，因为归一化只剥字段尾部 *）
        // 如果 field.type == "std::vector<X *>" 且 X 是已知可 encode 类型，
        // 生成：for each ptr → nullptr?"null":encode(*ptr)
        std::string vector_ptr_elem_type;  // 提取的指针元素裸类型 T，空 = 不是 vector<T*>
        {
            const std::string &t = json_reflect_data.type;
            const std::string prefix = "std::vector<";
            if (t.size() > prefix.size() + 3 &&
                t.compare(0, prefix.size(), prefix) == 0 &&
                t.back() == '>' &&
                t[t.size() - 2] == '*')
            {
                vector_ptr_elem_type = t.substr(prefix.size(), t.size() - prefix.size() - 2);
                while (!vector_ptr_elem_type.empty() && vector_ptr_elem_type.back() == ' ')
                    vector_ptr_elem_type.pop_back();
            }
        }

        // ── 指针归一化：type 末尾有 * → 提取裸类型 + 解引用访问 ──────────────
        // 归一化后，后续所有分支按裸类型分派，emit 完再用 nullptr 判空包裹整块
        obj_reflect_type field = json_reflect_data;   // 副本，可安全改写
        bool field_is_ptr      = false;
        std::string field_ptr_check_expr;              // 判空用：pre.name 不解引用
        std::string field_ptr_deref_expr;               // 解引用用：pre.*name 或 pre->name

        // 从右向左剥掉所有尾部 *，兼容 `T * const **`（const 也剥）
        std::string stripped_type = field.type;
        while (!stripped_type.empty() &&
               (stripped_type.back() == '*' || stripped_type.back() == ' '))
        {
            if (stripped_type.back() == '*')
            {
                field_is_ptr = true;
            }
            stripped_type.pop_back();
        }
        // 尾部 const 也剥：类型归一成 `T` 而不是 `T const`
        if (stripped_type.size() >= 5 &&
            stripped_type.compare(stripped_type.size() - 5, 5, "const") == 0)
        {
            stripped_type.resize(stripped_type.size() - 5);
            // 剥掉 const 后可能留尾部空格
            while (!stripped_type.empty() && stripped_type.back() == ' ')
                stripped_type.pop_back();
        }

        if (field_is_ptr)
        {
            field.type = stripped_type;
            // 判空表达式（不解引用）："json_reflectobj.field"
            field_ptr_check_expr = pre_name + field.name;
            // 解引用访问：`*json_reflectobj.field`（`*` 在最前）
            // pre_name 末尾带 `.`（如 "json_reflectobj."），所以拼接就是 `*json_reflectobj.tags`
            field_ptr_deref_expr = "*" + pre_name + field.name;
        }

        // 接下来的分支统一用归一化后的 field 和 jr_expr（指针时 jr_expr 已是解引用形式）
        std::string jr_expr = field_is_ptr ? field_ptr_deref_expr
                                           : pre_name + field.name;
        if (field.name.size() > 0 && field.name[0] == '_')
        {
            return "";
        }
        if (field.type == "rawjson")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "if ((" + jr_expr + ").empty())\n{\n    _out += \"null\";\n}\nelse\n{\n    _out += " + jr_expr + ";\n}\n";
            return maincontent;
        }
        if (field.type == "unsigned int" || field.type == "unsigned char" ||
            field.type == "unsigned long long")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += jr_int_block(jr_expr, true);
        }
        else if (field.type == "int" || field.type == "char" ||
                 field.type == "long long")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += jr_int_block(jr_expr, false);
        }
        else if (field.type == "float" || field.type == "double")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += jr_float_block(jr_expr);
        }
        else if (field.type == "bool")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += (" + jr_expr + " ? \"true\" : \"false\");\n";
        }
        else if (field.type == "std::string")
        {
            // 收尾引号不在这里输出：由下一字段折叠的 `\",\"` 前缀或函数尾部 `"}"` 关闭
            maincontent += jr_key_open_str(field.name);
            maincontent += jr_escape_block(jr_expr);
        }
        else if (field.type == "std::string_view")
        {
            // string_view 按字符串处理，但 escape_block 内部要引用 std::string，
            // 这里包一层构造临时 string 的 lambda：jr_escape_block 里会用
            // const std::string& = std::string(jr_expr)，即把 string_view 拷贝成临时串
            maincontent += jr_key_open_str(field.name);
            // 生成：std::string _sv_tmp(jr_expr.data(), jr_expr.size());
            //       再把 _sv_tmp 喂给 escape_block（它内部有 const std::string& 接收）
            std::string sv_tmp_expr = "std::string(" + jr_expr + ".data(), " + jr_expr + ".size())";
            maincontent += jr_escape_block(sv_tmp_expr);
        }
        else if (!vector_ptr_elem_type.empty() &&
                 jr_enc_type_known(vector_ptr_elem_type, ""))
        {
            // vector<T*>: each element is a pointer to a known struct T.
            // Emit dereferenced T, or "null" if ptr is nullptr.
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n";
            maincontent += "for (unsigned int i = 0; i < " + jr_expr + ".size(); i++)\n{\n";
            maincontent += "    if (i > 0)\n    {\n        _out += \",\";\n    }\n";
            maincontent += "    if (" + jr_expr + "[i] == nullptr)\n    {\n        _out += \"null\";\n    }\n    else\n    {\n        json_encode(_out, *" + jr_expr + "[i], escape_json);\n    }\n";
            maincontent += "}\n";
            maincontent += "_out += \"]\";\n";
        }
        else if (field.type == selfitem)
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n";
            maincontent += "for (unsigned int i = 0; i < " + jr_expr + ".size(); i++)\n{\n    if (i > 0)\n    {\n        _out += \",\";\n    }\n    json_encode(_out, " + jr_expr + "[i], escape_json);\n}\n";
            maincontent += "_out += \"]\";\n";
        }
        else if (field.type == "std::vector<int>" ||
                 field.type == "std::vector<unsigned int>" ||
                 field.type == "std::vector<float>" || field.type == "std::vector<double>" ||
                 field.type == "std::vector<long long>" ||
                 field.type == "std::vector<unsigned long long>")
        {
            std::string jrel = field.type.substr(12, field.type.size() - 13);
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n";
            if (jrel == "float" || jrel == "double")
            {
                maincontent += jr_float_block("_cv[i]");
            }
            else
            {
                maincontent += jr_int_block("_cv[i]", jrel == "unsigned int" || jrel == "unsigned long long");
            }
            maincontent += "    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::string>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += '\"';\n";
            maincontent += jr_escape_block("_cv[i]");
            maincontent += "    _out += '\"';\n    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::vector<std::string>>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += \"[\";\n        for (unsigned int j = 0; j < _cv[i].size(); j++)\n        {\n            if (j > 0)\n            {\n                _out += \",\";\n            }\n            _out += '\"';\n";
            maincontent += jr_escape_block("_cv[i][j]");
            maincontent += "        _out += '\"';\n        }\n        _out += \"]\";\n    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::vector<float>>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += \"[\";\n        for (unsigned int j = 0; j < _cv[i].size(); j++)\n        {\n            if (j > 0)\n            {\n                _out += \",\";\n            }\n";
            maincontent += jr_float_block("_cv[i][j]");
            maincontent += "        }\n        _out += \"]\";\n    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::vector<double>>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += \"[\";\n        for (unsigned int j = 0; j < _cv[i].size(); j++)\n        {\n            if (j > 0)\n            {\n                _out += \",\";\n            }\n";
            maincontent += jr_float_block("_cv[i][j]");
            maincontent += "        }\n        _out += \"]\";\n    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::vector<unsigned int>>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += \"[\";\n        for (unsigned int j = 0; j < _cv[i].size(); j++)\n        {\n            if (j > 0)\n            {\n                _out += \",\";\n            }\n";
            maincontent += jr_int_block("_cv[i][j]", true);
            maincontent += "        }\n        _out += \"]\";\n    }\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::vector<std::vector<int>>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\n{\n    const auto &_cv = " + jr_expr + ";\n    for (unsigned int i = 0; i < _cv.size(); i++)\n    {\n        if (i > 0)\n        {\n            _out += \",\";\n        }\n        _out += \"[\";\n        for (unsigned int j = 0; j < _cv[i].size(); j++)\n        {\n            if (j > 0)\n            {\n                _out += \",\";\n            }\n";
            maincontent += jr_int_block("_cv[i][j]", false);
            maincontent += "        }\n        _out += \"]\";\n    }\n}\n_out += \"]\";\n";
        }
        else if (!field.type.starts_with("std:"))
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "json_encode(_out, " + jr_expr + ", escape_json);\n";
        }
        else if (field.type.size() > 10 && field.type[0] == 's' &&
                 field.type[1] == 't' && field.type[2] == 'd' &&
                 field.type[3] == ':' && field.type[4] == ':' &&
                 field.type[5] == 'v' && field.type[6] == 'e' &&
                 field.type[7] == 'c' && field.type[8] == 't' &&
                 field.type[9] == 'o' && field.type[10] == 'r' &&
                 field.type[11] == '<')
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"[\";\nfor (unsigned int i = 0; i < " + jr_expr + ".size(); i++)\n{\n    if (i > 0)\n    {\n        _out += \",\";\n    }\n    json_encode(_out, " + jr_expr + "[i], escape_json);\n}\n_out += \"]\";\n";
        }
        else if (field.type == "std::map<int,std::string>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"{\";\n{\n    unsigned int count_i = 0;\n    for (auto&[first,second]:" + jr_expr + ")\n    {\n        if (count_i > 0)\n        {\n            _out += \",\";\n        }\n        _out += '\"';\n";
            maincontent += jr_int_block("first", false);
            maincontent += "        _out += \"\\\":\\\"\";\n";
            maincontent += jr_escape_block("second");
            maincontent += "        _out += '\"';\n        count_i += 1;\n    }\n}\n_out += \"}\";\n";
        }
        else if (field.type == "std::map<std::string,std::string>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"{\";\n{\n    unsigned int count_i = 0;\n    for (auto&[first,second]:" + jr_expr + ")\n    {\n        if (count_i > 0)\n        {\n            _out += \",\";\n        }\n        _out += '\"';\n";
            maincontent += jr_escape_block("first");
            maincontent += "        _out += \"\\\":\\\"\";\n";
            maincontent += jr_escape_block("second");
            maincontent += "        _out += '\"';\n        count_i += 1;\n    }\n}\n_out += \"}\";\n";
        }
        else if (field.type == "std::map<std::string,int>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"{\";\n{\n    unsigned int count_i = 0;\n    for (auto&[first,second]:" + jr_expr + ")\n    {\n        if (count_i > 0)\n        {\n            _out += \",\";\n        }\n        _out += '\"';\n";
            maincontent += jr_escape_block("first");
            maincontent += "        _out += \"\\\":\";\n";
            maincontent += jr_int_block("second", false);
            maincontent += "        count_i += 1;\n    }\n}\n_out += \"}\";\n";
        }
        else if (field.type == "std::map<std::string,float>")
        {
            maincontent += jr_key_stmt(field.name);
            maincontent += "_out += \"{\";\n{\n    unsigned int count_i = 0;\n    for (auto&[first,second]:" + jr_expr + ")\n    {\n        if (count_i > 0)\n        {\n            _out += \",\";\n        }\n        _out += '\"';\n";
            maincontent += jr_escape_block("first");
            maincontent += "        _out += \"\\\":\";\n        _out += std::to_string(second);\n        count_i += 1;\n    }\n}\n_out += \"}\";\n";
        }
        // ── 指针判空包裹：所有分支 emit 完后统一包 ──────────────────────
        // 如果是指针字段，整段 emit 代码用 `if (ptr != nullptr) { <emit> } else { _out += "null"; }` 包裹
        if (field_is_ptr && !maincontent.empty())
        {
            std::string wrapped;
            wrapped += "if ((";
            wrapped += field_ptr_check_expr;
            wrapped += ") != nullptr)\n{\n";
            // maincontent 已经是 "\t..." 缩进的代码块；追加一层缩进让块内更整齐
            // 但外面已有统一的分隔符拼接（pre + needle 插入），保持原样即可
            wrapped += maincontent;
            wrapped += "\n}\nelse\n{\n";
            // key 也要带：null 分支同样输出 key，值为 "null"
            wrapped += jr_key_stmt(field.name);
            wrapped += "_out += \"null\";\n";
            wrapped += "}\n";
            maincontent = wrapped;
        }
        return maincontent;
    }
    std::string get_jsonreflect_header(const std::vector<struct obj_reflect_type> &methodpathfile)
    {
        std::string temp;
        std::string namespacename;
        namespacename.clear();
        if (methodpathfile.size() > 0)
        {
            namespacename = methodpathfile[0].namespacename;
        }
        if (namespacename.size() > 0)
        {
            temp.append("\nnamespace ");
            temp.append(namespacename);
            temp.append("\n{\n");
        }
        for (unsigned int i = 0; i < methodpathfile.size(); i++)
        {

            temp += "\n\nvoid json_encode(std::string &_out, const " + methodpathfile[i].name + " &json_reflectobj, bool escape_json = true);\n";
            temp += "\n\nstd::string json_encode(const " + methodpathfile[i].name + " &json_reflectobj, bool escape_json = true);\n";
            temp += "\n\nvoid json_encode(std::string &_out, const std::vector<" + methodpathfile[i].name + "> &json_reflectobj, bool escape_json = true);\n";
            temp += "\n\nstd::string json_encode(const std::vector<" + methodpathfile[i].name + "> &json_reflectobj, bool escape_json = true);";
            temp += "\n\nunsigned int json_decode(" + methodpathfile[i].name +
                    " &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);";
            temp += "\n\nunsigned int json_decode(std::vector<" + methodpathfile[i].name +
                    "> &json_reflectobj,const std::string &_json_data,unsigned int _offset=0);";
            // 数据库列名 → 字段填充（orm::pramas_query_to_results 行结构体入口，经 ADL 命中）
            temp += "\n\nvoid set_val(" + methodpathfile[i].name +
                    " &json_setobj, std::string_view _cname, const unsigned char *_cbuf, std::size_t _clen, "
                    "[[maybe_unused]] unsigned char _ctype);";
            // 数据库列序 → 成员下标填充（orm::pramas_query_to_results_at 行结构体入口，经 ADL 命中）
            temp += "\n\nvoid set_val(" + methodpathfile[i].name +
                    " &json_setobj, unsigned int _cidx, const unsigned char *_cbuf, std::size_t _clen, "
                    "[[maybe_unused]] unsigned char _ctype);";
            // 数据库行值 → 整行直接落地（同上，优先于逐列 set_val；第三参数是本结构体在本行的起始下标）
            temp += "\n\nvoid row_fill(" + methodpathfile[i].name +
                    " &json_setobj, const std::vector<orm::col_value_variant> &json_values, unsigned int _jrobase);";
            if (methodpathfile[i].has_view)
            {
                const std::string viewname = methodpathfile[i].name + "_view_t";
                temp += "\n\nstruct " + viewname + "\n{\n    const " + methodpathfile[i].name + " *src = nullptr;\n";
                for (const std::string &cname : methodpathfile[i].view_computed)
                {
                    for (const auto &child : methodpathfile[i].children)
                    {
                        if (child.name == cname)
                        {
                            temp += "    " + child.type + " " + cname + "{};\n";
                            break;
                        }
                    }
                }
                temp += "};\n";
                temp += "\n\nvoid json_encode(std::string &_out, const " + viewname +
                        " &v, bool escape_json = true);\n";
                temp += "\n\ntemplate <class CALC>\ninline void json_encode_view(std::string &_out, const std::vector<" +
                        methodpathfile[i].name + "> &items, unsigned int len, CALC calc, bool escape_json = true)\n{\n"
                        "    if (len > items.size())\n    {\n        len = static_cast<unsigned int>(items.size());\n    }\n"
                        "    for (unsigned int i = 0; i < len; ++i)\n    {\n"
                        "        if (i > 0)\n        {\n            _out += \",\";\n        }\n"
                        "        " + viewname + " v;\n        v.src = &items[i];\n        calc(v);\n"
                        "        json_encode(_out, v, escape_json);\n    }\n}\n";
            }
        }
        if (namespacename.size() > 0)
        {
            temp.append("\n}\n");
        }
        return temp;
    }
    void createhjson_reflectfile(const std::string &filename,
                                 const std::string &content,
                                 const std::vector<std::string> hfiles)
    {
        std::unique_ptr<std::FILE, int (*)(std::FILE *)> fp(std::fopen(filename.c_str(), "wb"), std::fclose);

        if (!fp.get())
        {
            return;
        }

        std::string header_content = R"(#pragma once
#include <sstream>
#include <string>
#include <vector>
#include <map>
)";

        for (unsigned int i = 0; i < hfiles.size(); i++)
        {
            header_content += "\n" + hfiles[i];
        }

        header_content += R"(
#include "unicode.h"
#include "orm_col_value_variant.h"
)";
        header_content += R"(
namespace http
{
// sink 通用入口：结构体/容器经 ADL 命中生成的 void json_encode(std::string&, const T&, bool)
template <class T>
inline void json_encode_to(std::string &_out, const T &json_reflectobj, bool escape_json = true)
{
    json_encode(_out, json_reflectobj, escape_json);
}
inline void json_encode_to(std::string &_out, bool json_reflect_val, bool = true)
{
    _out += (json_reflect_val ? "true" : "false");
}
inline void json_encode_to(std::string &_out, int json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, unsigned int json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, long long json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
inline void json_encode_to(std::string &_out, unsigned long long json_reflect_val, bool = true)
{
    _out += std::to_string(json_reflect_val);
}
}
)";
        fwrite(&header_content[0], 1, header_content.size(), fp.get());

        fwrite(&content[0], 1, content.size(), fp.get());
    }

  public:
    std::vector<std::string> filelists;
};