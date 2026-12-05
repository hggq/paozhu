#include <algorithm>
#include <cstdio>
#include <functional>
#include <list>
#include <map>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <memory>
#include <cmath>
#include <sstream>
#include <filesystem>
#include <string_view>
#include <sys/types.h>
#include <sys/stat.h>
#include <cctype>
#include <cstdlib>
#include <fstream>
#if defined(__linux__)
#include <sched.h>
#endif
#include "datetime.h"

#ifdef WIN32
#define stat _stat
#endif

#include "func.h"
#include "cost_define.h"

namespace http
{
namespace fs = std::filesystem;

#if defined(__linux__)
namespace
{
// 读取文件首行；文件不存在或读失败返回 false。cgroup 配额文件都只有一行。
bool read_first_line(const char *path, std::string &line)
{
    std::ifstream in(path);
    if (!in)
    {
        return false;
    }
    return static_cast<bool>(std::getline(in, line));
}

// cgroup CPU 配额折算成核数；未设置配额（v2 的 "max"、v1 的 -1）返回 0。
// v2: /sys/fs/cgroup/cpu.max = "<quota> <period>" | "max <period>"
// v1: /sys/fs/cgroup/cpu/cpu.cfs_quota_us + cpu.cfs_period_us
unsigned int cgroup_cpu_limit()
{
    std::string line;
    if (read_first_line("/sys/fs/cgroup/cpu.max", line))
    {
        std::istringstream iss(line);
        std::string quota;
        std::string period;
        if (!(iss >> quota >> period))
        {
            return 0;
        }
        if (quota == "max")
        {
            return 0;
        }
        const long long q = std::strtoll(quota.c_str(), nullptr, 10);
        const long long p = std::strtoll(period.c_str(), nullptr, 10);
        if (q > 0 && p > 0)
        {
            return static_cast<unsigned int>((q + p - 1) / p);
        }
        return 0;
    }

    std::string quota;
    std::string period;
    if (read_first_line("/sys/fs/cgroup/cpu/cpu.cfs_quota_us", quota) &&
        read_first_line("/sys/fs/cgroup/cpu/cpu.cfs_period_us", period))
    {
        const long long q = std::strtoll(quota.c_str(), nullptr, 10);
        const long long p = std::strtoll(period.c_str(), nullptr, 10);
        if (q > 0 && p > 0)
        {
            return static_cast<unsigned int>((q + p - 1) / p);
        }
    }
    return 0;
}
}// namespace
#endif

unsigned int available_cpu_count()
{
    // 进程内不变，只算一次；affinity 与 cgroup 配额都不会在运行期变化。
    static const unsigned int cached = []() -> unsigned int {
        unsigned int n = std::thread::hardware_concurrency();
        if (n == 0)
        {
            n = 1;
        }
#if defined(__linux__)
        cpu_set_t set;
        CPU_ZERO(&set);
        if (sched_getaffinity(0, sizeof(set), &set) == 0)
        {
            const int affinity = CPU_COUNT(&set);
            if (affinity > 0)
            {
                n = static_cast<unsigned int>(affinity);
            }
        }
        const unsigned int quota = cgroup_cpu_limit();
        if (quota > 0 && quota < n)
        {
            n = quota;
        }
#endif
        return n;
    }();
    return cached;
}

bool str_cmp(std::string_view str1, std::string_view str2)
{
    if (str1.size() != str2.size())
    {
        return false;
    }
    for (size_t i = 0; i < str1.size(); i++)
    {
        if (str1[i] != str2[i])
        {
            return false;
        }
    }
    return true;
}
bool str_casecmp(std::string_view str1, std::string_view str2)
{
    if (str1.size() != str2.size())
    {
        return false;
    }
    for (size_t i = 0; i < str1.size(); i++)
    {
        if (str1[i] != str2[i])
        {
            if (str1[i] < 91 && str1[i] > 64)
            {
                if ((str1[i] + 32) == str2[i])
                {
                    continue;
                }
            }
            else if (str2[i] < 91 && str2[i] > 64)
            {
                if (str1[i] == (str2[i] + 32))
                {
                    continue;
                }
            }
            return false;
        }
    }
    return true;
}
bool str_cmp_pre(std::string_view str1, std::string_view str2, unsigned int length)
{
    if (length == 0)
    {
        length = str2.size();
    }
    if (str1.size() < str2.size())
    {
        return false;
    }
    for (size_t i = 0; i < length; i++)
    {
        if (i < str2.size())
        {
            if (str1[i] == str2[i])
            {
                continue;
            }
            else
            {
                return false;
            }
        }
        else
        {
            return true;
        }
    }
    return true;
}
bool str_casecmp_pre(std::string_view str1, std::string_view str2, unsigned int length)
{
    if (length == 0)
    {
        length = str2.size();
    }
    if (str1.size() < str2.size())
    {
        return false;
    }
    for (size_t i = 0; i < length; i++)
    {
        if (i < str2.size())
        {
            if (str1[i] == str2[i])
            {
                continue;
            }
            else
            {
                if (str1[i] < 91 && str1[i] > 64)
                {
                    if ((str1[i] + 32) == str2[i])
                    {
                        continue;
                    }
                }
                else if (str2[i] < 91 && str2[i] > 64)
                {
                    if (str1[i] == (str2[i] + 32))
                    {
                        continue;
                    }
                }
                return false;
            }
        }
        else
        {
            return true;
        }
    }
    return true;
}
bool str_cmp_last(std::string_view str1, std::string_view str2, unsigned int length)
{
    if (length == 0)
    {
        length = str2.size();
    }
    int a = (int)str1.size();
    int b = (int)str2.size();
    if (a == 0)
    {
        return false;
    }
    else if (b == 0)
    {
        return false;
    }
    if (a < b)
    {
        return false;
    }
    // One step per round: this walks the last `length` bytes, so the tail offsets must be
    // 0,1,2,3 - not the cumulative 0,1,3,6 that subtracting the round number gives.
    for (size_t i = 0; i < length; i++)
    {
        a -= 1;
        b -= 1;
        if (b < 0)
        {
            return true;
        }
        if (str1[a] == str2[b])
        {
            continue;
        }
        else
        {
            return false;
        }
    }
    return true;
}

std::string mb_reverse(std::string_view str)
{
    std::string temp;
    if (str.size() == 0)
    {
        return temp;
    }
    int i          = str.size() - 1;
    unsigned int j = 0;
    for (; i >= 0; i--)
    {
        unsigned char cc = str[i];
        if (cc < 0x80)
        {
            temp.push_back(str[i]);
        }
        else
        {
            j = i;
            for (; i >= 0; i--)
            {
                unsigned char dd = str[i];
                if (dd & 0x40)
                {
                    if (i > 2)
                    {
                        //emoji 0x200D
                        //https://unicode.org/Public/emoji/5.0/emoji-data.txt
                        dd               = str[i - 1];
                        unsigned char ee = str[i - 2];
                        unsigned char ff = str[i - 3];
                        if (ff == 0xE2 && ee == 0x80 && dd == 0x8D)
                        {
                            i = i - 3;
                            //1F3FB..1F3FF  ; Emoji_Modifier       #  8.0  [5] (🏻..🏿)    light skin tone..dark skin tone

                            // if(i>3)
                            // {
                            //     cc = str[i-1];
                            //     dd = str[i-2];
                            //     ee = str[i-3];
                            //     ff = str[i-4];
                            //     //F09F8FBB
                            //     if (cc == 0xBB && dd == 0x8F && ee == 0x9F && ff == 0xF0 )
                            //     {
                            //         i = i - 4;
                            //     }
                            //     else if (cc == 0xBC && dd == 0x8F && ee == 0x9F && ff == 0xF0 )
                            //     {
                            //         i = i - 4;
                            //     }
                            //     else if (cc == 0xBD && dd == 0x8F && ee == 0x9F && ff == 0xF0 )
                            //     {
                            //         i = i - 4;
                            //     }
                            //     else if (cc == 0xBE && dd == 0x8F && ee == 0x9F && ff == 0xF0 )
                            //     {
                            //         i = i - 4;
                            //     }
                            //     else if (cc == 0xBF && dd == 0x8F && ee == 0x9F && ff == 0xF0 )
                            //     {
                            //         i = i - 4;
                            //     }
                            // }
                            continue;
                        }
                        else if (ff == 0xE2 && ee == 0x80 && dd == 0x8B)
                        {
                            //Used for separating longer words with line breaks
                            i = i - 3;
                            continue;
                        }
                        else if (ff == 0xE2 && ee == 0x80 && dd == 0x8C)
                        {
                            //Arabic, German, Hindi
                            i = i - 3;
                            continue;
                        }
                        else if (ff == 0xE2 && ee == 0x80 && dd == 0x8E)
                        {
                            //Right to Left
                            i = i - 3;
                            continue;
                        }
                        else if (ff == 0xE2 && ee == 0x80 && dd == 0x8F)
                        {
                            //Right to Left
                            i = i - 3;
                            continue;
                        }
                    }
                    //May be check colour of skin
                    for (size_t k = i; k <= j; k++)
                    {
                        temp.push_back(str[k]);
                    }
                    break;
                }
                if (i == 0)
                {
                    break;
                }
            }
        }
        if (i == 0)
        {
            break;
        }
    }
    return temp;
}

bool str_casecmp_last(std::string_view str1, std::string_view str2, unsigned int length)
{
    if (length == 0)
    {
        length = str2.size();
    }
    int a = (int)str1.size();
    int b = (int)str2.size();
    if (a == 0)
    {
        return false;
    }
    else if (b == 0)
    {
        return false;
    }
    if (a < b)
    {
        return false;
    }
    // One step per round: this walks the last `length` bytes, so the tail offsets must be
    // 0,1,2,3 - not the cumulative 0,1,3,6 that subtracting the round number gives.
    for (size_t i = 0; i < length; i++)
    {
        a -= 1;
        b -= 1;
        if (b < 0)
        {
            return true;
        }
        if (str1[a] == str2[b])
        {
            continue;
        }
        else
        {
            if (str1[a] < 91 && str1[a] > 64)
            {
                if ((str1[a] + 32) == str2[b])
                {
                    continue;
                }
            }
            else if (str2[b] < 91 && str2[b] > 64)
            {
                if (str1[a] == (str2[b] + 32))
                {
                    continue;
                }
            }
            return false;
        }
    }
    return true;
}
void get_filename(const std::string &filename, std::string &filename_name, std::string &filename_ext)
{

    int j = filename.size() - 1;
    if (j == -1)
        return;
    for (; j >= 0; j--)
    {
        unsigned char c = static_cast<unsigned char>(filename[j]);
        // 跳过空字节（防御空字节截断）
        if (c == 0) continue;
        // 反斜杠视作分隔符（Windows 路径兼容 + 路径穿越防御）
        if (c == '/' || c == '\\')
        {
            j--;
            break;
        }
        if (c == '.')
        {
            if (filename_name.size() == 2 && filename_name[0] == 'z' && filename_name[1] == 'g')
            {
                filename_name.push_back('.');
                continue;
            }
            filename_ext = filename_name;
            filename_name.clear();
            continue;
        }
        filename_name.push_back(filename[j]);
    }
    std::reverse(filename_name.begin(), filename_name.end());
    std::reverse(filename_ext.begin(), filename_ext.end());
}
std::string get_filename(const std::string &filename)
{
    std::string filename_name;
    if (filename.empty())
    {
        return "";
    }
    int j = filename.size() - 1;
    if (j == -1)
        return "";
    for (; j >= 0; j--)
    {
        unsigned char c = static_cast<unsigned char>(filename[j]);
        // 跳过空字节
        if (c == 0) continue;
        // 反斜杠视作分隔符
        if (c == '/' || c == '\\')
        {
            j--;
            break;
        }
        if (c == '.')
        {
            if (filename_name.size() == 2 && filename_name[0] == 'z' && filename_name[1] == 'g')
            {
                continue;
            }
            filename_name.clear();
            continue;
        }
        filename_name.push_back(filename[j]);
    }
    std::reverse(filename_name.begin(), filename_name.end());
    return filename_name;
}
std::string get_fileext(const std::string &filename)
{
    unsigned int filename_length = static_cast<unsigned int>(filename.size());
    std::string temp;
    if (filename_length == 0)
    {
        return temp;
    }
    unsigned int j = 0;
    for (size_t i = filename_length - 1; i > 0; i--)
    {
        if (filename[i] == '.')
        {
            break;
        }
        j++;
        if (j > 6)
        {
            j = 0;
            break;
        }
    }
    if (j == 0)
    {
        return temp;
    }
    for (size_t i = filename_length - j; i < filename_length; i++)
    {
        temp.push_back(filename[i]);
    }
    return temp;
}
std::vector<std::string> mb_split(std::string_view pattern, std::string_view msg)
{
    std::vector<std::string> temp;
    std::string mp;
    unsigned int j = 0;
    unsigned int n = static_cast<unsigned int>(msg.size());

    for (size_t i = 0; i < n; i++)
    {
        for (j = 0; j < pattern.size(); j++)
        {
            if ((i + j) >= n)
            {
                break;
            }
            if (pattern[j] != msg[i + j])
            {
                break;
            }
        }
        if (j == pattern.size())
        {
            temp.emplace_back(mp);
            mp.clear();
            i = i + j - 1;
            continue;
        }
        mp.push_back(msg[i]);
    }
    if (mp.size() > 0)
    {
        temp.emplace_back(mp);
    }
    return temp;
}
unsigned int mb_strlen(std::string_view str)
{
    unsigned int length    = 0;
    unsigned long long pos = 0;

    for (; pos < str.size(); pos++)
    {
        unsigned char c = (unsigned char)str[pos];
        if (c < 0x80)
        {
            length++;
        }
        else if (c < 0xC0)
        {
            length++;
        }
        else if (c >= 0xC0 && c < 0xE0)
        {
            pos += 1;
            length++;
        }
        else if (c >= 0xE0 && c < 0xF0)
        {
            pos += 2;
            length++;
        }
        else if (c >= 0xF0 && c < 0xF8)
        {
            pos += 3;
            length++;
        }
        else
        {
            length++;
        }
    }
    return length;
}
bool check_isodate(std::string_view filename)
{
    if (filename.size() < 10)
    {
        return false;
    }
    for (size_t i = 0; i < 4; ++i)
    {
        if (filename[i] > 0x2F && filename[i] < 0x3A)
        {
            continue;
        }
        return false;
    }
    if (filename[4] != '-')
    {
        return false;
    }
    for (size_t i = 5; i < 7; ++i)
    {
        if (filename[i] > 0x2F && filename[i] < 0x3A)
        {
            continue;
        }
        return false;
    }
    if (filename[7] != '-')
    {
        return false;
    }
    for (size_t i = 8; i < 10; ++i)
    {
        if (filename[i] > 0x2F && filename[i] < 0x3A)
        {
            continue;
        }
        return false;
    }
    if (filename.size() > 10)
    {
        return false;
    }
    return true;
}
std::string strip_domainname(std::string_view domainname)
{
    std::string temp;
    for (size_t i = 0; i < domainname.size(); ++i)
    {
        if (domainname[i] > 0x2F && domainname[i] < 0x3A)
        {
            temp.push_back(domainname[i]);
        }
        else if (domainname[i] > 0x40 && domainname[i] < 0x5B)
        {
            temp.push_back(domainname[i] + 32);
        }
        else if (domainname[i] > 0x60 && domainname[i] < 0x7B)
        {
            temp.push_back(domainname[i]);
        }
        else if (domainname[i] == '.')
        {
            if (i > 0)
            {
                if (domainname[i - 1] == '-')
                {
                    temp[temp.size() - 1] = '.';
                }
                else
                {
                    temp.push_back('.');
                }
            }
        }
        else if (domainname[i] == '-')
        {
            if (i > 0)
            {
                if (domainname[i - 1] != '-')
                {
                    temp.push_back('-');
                }
            }
        }
    }
    if (temp[temp.size() - 1] == '-')
    {
        temp.resize(temp.size() - 1);
    }
    return temp;
}
bool tidy_domainname(std::string &domainname)
{
    for (size_t i = 0; i < domainname.size(); ++i)
    {
        if (domainname[i] > 0x2F && domainname[i] < 0x3A)
        {
        }
        else if (domainname[i] > 0x40 && domainname[i] < 0x5B)
        {
            domainname[i] = domainname[i] + 32;
        }
        else if (domainname[i] > 0x60 && domainname[i] < 0x7B)
        {
        }
        else if (domainname[i] == '.')
        {
        }
        else if (domainname[i] == '-')
        {
        }
        else
        {
            return false;
        }
    }
    return true;
}
bool is_domainname(std::string_view domainname)
{
    if (domainname.empty())
    {
        return false;
    }
    if (domainname[0] == '-' || domainname[domainname.size() - 1] == '-')
    {
        return false;
    }
    if (domainname[0] == '.')
    {
        return false;
    }

    for (size_t i = 0; i < domainname.size(); ++i)
    {
        if (domainname[i] > 0x2F && domainname[i] < 0x3A)
        {
        }
        else if (domainname[i] > 0x40 && domainname[i] < 0x5B)
        {
        }
        else if (domainname[i] > 0x60 && domainname[i] < 0x7B)
        {
        }
        else if (domainname[i] == '.')
        {
            unsigned int j = i + 1;
            if (j < domainname.size() && domainname[j] == '-')
            {
                return false;
            }
            if (i > 0)
            {
                if (domainname[i - 1] == '-')
                {
                    return false;
                }
            }
        }
        else if (domainname[i] == '-')
        {
        }
        else
        {
            return false;
        }
    }
    return true;
}
std::string mb_substr(std::string_view str, int begin, int length)
{
    std::string temp;
    int strlength = 0;
    // int spacenum = 0;
    unsigned char c;
    if (begin < 0)
    {
        if (length == 0)
        {
            strlength = mb_strlen(str);
            int n     = strlength + begin;
            if (n > strlength)
            {
                n = strlength;
            }
            if (n < 0)
            {
                n = 0;
            }

            int offsetnum = 0;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
            }

            return temp;
        }
        else if (length < 0)
        {
            strlength = mb_strlen(str);
            int j     = strlength + length;
            if (j > strlength)
            {
                j = strlength;
            }
            if (j < 0)
            {
                j = 0;
            }
            int n = strlength + begin;
            if (n > strlength)
            {
                n = strlength;
            }
            if (n < 0)
            {
                n = 0;
            }

            if (n >= j)
            {
                return temp;
            }
            int offsetnum = 0;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                if (offsetnum >= j)
                {
                    break;
                }
            }
            return temp;
        }
        else
        {
            strlength = mb_strlen(str);

            int n = strlength + begin;
            if (n > strlength)
            {
                n = strlength;
            }
            if (n < 0)
            {
                n = 0;
            }

            int j = n + length;
            if (j > strlength)
            {
                j = strlength;
            }
            if (j < 0)
            {
                j = 0;
            }
            if (n >= j)
            {
                return temp;
            }

            int offsetnum = 0;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                if (offsetnum >= j)
                {
                    break;
                }
            }

            return temp;
        }
    }
    else
    {
        if (length == 0)
        {

            int offsetnum = 0;
            int n         = begin;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
            }

            return temp;
        }
        else if (length < 0)
        {
            strlength = mb_strlen(str);
            int j     = strlength + length;
            if (j < 0)
            {
                j = 0;
            }
            if (begin > strlength)
            {
                begin = strlength;
            }

            int n = j;
            j     = begin;

            int offsetnum = 0;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                if (offsetnum >= j)
                {
                    break;
                }
            }

            return temp;
        }
        else
        {
            strlength = mb_strlen(str);

            if (begin > strlength)
            {
                begin = strlength;
            }
            int j = begin + length;
            if (j > strlength)
            {
                j = strlength;
            }
            int n         = begin;
            int offsetnum = 0;
            for (size_t pos = 0; pos < str.size(); pos++)
            {
                c = (unsigned char)str[pos];
                if (c < 0x80)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c < 0xC0)
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                else if (c >= 0xC0 && c < 0xE0)
                {
                    if (pos + 1 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                    }
                    pos += 1;
                    offsetnum++;
                }
                else if (c >= 0xE0 && c < 0xF0)
                {
                    if (pos + 2 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                    }
                    pos += 2;
                    offsetnum++;
                }
                else if (c >= 0xF0 && c < 0xF8)
                {
                    if (pos + 3 >= str.size())
                        break;
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                        temp.push_back(str[pos + 1]);
                        temp.push_back(str[pos + 2]);
                        temp.push_back(str[pos + 3]);
                    }
                    pos += 3;
                    offsetnum++;
                }
                else
                {
                    if (offsetnum >= n)
                    {
                        temp.push_back(str[pos]);
                    }
                    offsetnum++;
                }
                if (offsetnum >= j)
                {
                    break;
                }
            }
            return temp;
        }
    }

    return temp;
}

struct stat filestat(std::string &file_name)
{
    struct stat finfo = {};
    stat(file_name.c_str(), &finfo);
    return finfo;
}
std::map<std::string, std::string> filepath(std::string &str)
{
    std::map<std::string, std::string> temp;
    std::vector<std::string> vpath;
    bool isext     = false;
    bool isurl     = false;
    unsigned int i = 0;
    for (; i < str.size(); i++)
    {
        if (str[i] == 0x20 || str[i] == 0x09 || str[i] == 0x0D || str[i] == 0x0A)
        {
            continue;
        }
        break;
    }
    if (i < str.size() && str[i] == 'h')
    {
        if (((i + 6) < str.size()) && str[i + 1] == 't' && str[i + 2] == 't' && str[i + 3] == 'p' && str[i + 4] == ':' &&
            str[i + 5] == '/' && str[i + 6] == '/')
        {
            temp["scheme"] = "http";
            bool isip6     = false;
            bool isport    = false;
            std::string temphost;
            std::string tempport;
            unsigned int j = i + 7;
            for (; j < str.size(); j++)
            {
                if (str[j] == '/')
                {
                    break;
                }
                if (str[j] == '[')
                {
                    isip6 = true;
                    continue;
                }
                if (str[j] == ']')
                {
                    isip6 = false;
                    continue;
                }
                if (isip6)
                {
                    temphost.push_back(str[j]);
                }
                else
                {
                    if (str[j] == ':')
                    {
                        isport = true;
                        continue;
                    }
                    if (isport)
                    {
                        tempport.push_back(str[j]);
                    }
                    else
                    {
                        temphost.push_back(str[j]);
                    }
                }
            }
            temp["host"] = temphost;
            if (tempport.size() > 0)
            {
                temp["port"] = tempport;
            }
            i     = j;
            isurl = true;
        }
        else if (((i + 7) < str.size()) && str[i + 1] == 't' && str[i + 2] == 't' && str[i + 3] == 'p' && str[i + 4] == 's' &&
                 str[i + 5] == ':' && str[i + 6] == '/' && str[i + 7] == '/')
        {
            temp["scheme"] = "https";
            bool isip6     = false;
            bool isport    = false;
            std::string temphost;
            std::string tempport;
            unsigned int j = i + 8;
            for (; j < str.size(); j++)
            {
                if (str[j] == '/')
                {
                    break;
                }
                if (str[j] == '[')
                {
                    isip6 = true;
                    continue;
                }
                if (str[j] == ']')
                {
                    isip6 = false;
                    continue;
                }
                if (isip6)
                {
                    temphost.push_back(str[j]);
                }
                else
                {
                    if (str[j] == ':')
                    {
                        isport = true;
                        continue;
                    }
                    if (isport)
                    {
                        tempport.push_back(str[j]);
                    }
                    else
                    {
                        temphost.push_back(str[j]);
                    }
                }
            }
            temp["host"] = temphost;
            if (tempport.size() > 0)
            {
                temp["port"] = tempport;
            }
            i     = j;
            isurl = true;
        }
    }

    if (str[i] == '/')
    {
        temp["dirname"] = "/";
    }
    for (; i < str.size(); i++)
    {
        if (isurl)
        {
            if (str[i] == '#')
            {
                break;
            }
            if (str[i] == '?')
            {
                for (size_t j = i + 1; j < str.size(); j++)
                {
                    if (str[j] == '#')
                    {
                        break;
                    }
                    temp["querystring"].push_back(str[j]);
                }
                break;
            }
        }
        if (str[i] == '/')
        {
            if (temp["basename"].size() > 0)
            {
                if (temp["basename"].size() == 1 && temp["basename"][0] == '.')
                {
                }
                else if (temp["basename"].size() == 2 && temp["basename"] == "..")
                {

                    if (vpath.size() > 0)
                    {
                        vpath.pop_back();
                    }
                }
                else
                {
                    vpath.push_back(temp["basename"]);
                }
            }
            temp["basename"]  = "";
            temp["extension"] = "";
            temp["filename"]  = "";
            isext             = false;

            continue;
        }
        temp["basename"].push_back(str[i]);
        if (str[i] == '.')
        {
            if (isext)
            {
                temp["filename"].push_back('.');
                temp["filename"].append(temp["extension"]);
                temp["extension"] = "";
            }
            isext = true;
            continue;
        }

        if (isext)
        {
            temp["extension"].push_back(str[i]);
        }
        else
        {
            temp["filename"].push_back(str[i]);
        }
    }
    if (vpath.size() > 0)
    {
        for (size_t j = 0; j < vpath.size(); j++)
        {
            if (j > 0)
            {
                temp["dirname"].push_back('/');
            }
            temp["dirname"].append(vpath[j]);
        }
    }
    return temp;
}
std::string str_trim(std::string_view str)
{
    std::string temp;
    unsigned int tlen = static_cast<unsigned int>(str.size());
    for (; tlen > 0; tlen--)
    {
        unsigned int j = tlen - 1;
        if (str[j] == 0x20 || str[j] == 0x09 || str[j] == 0x0A || str[j] == 0x0D)
        {
            continue;
        }
        break;
    }
    unsigned int i = 0;
    for (; i < tlen; i++)
    {
        if (str[i] == 0x20 || str[i] == 0x09 || str[i] == 0x0A || str[i] == 0x0D)
        {
            continue;
        }
        break;
    }
    for (; i < tlen; i++)
    {
        temp.push_back(str[i]);
    }
    return temp;
}

std::string str_nl2br(std::string_view str)
{
    std::string temp;

    unsigned int i = 0;
    for (; i < str.size(); i++)
    {
        if (str[i] == 0x0A || str[i] == 0x0D)
        {
            temp.append("<br />");
            continue;
        }
        temp.push_back(str[i]);
    }

    return temp;
}

std::string_view str_trim_view(std::string_view str)
{
    unsigned int tlen = static_cast<unsigned int>(str.size());
    for (; tlen > 0; tlen--)
    {
        unsigned int j = tlen - 1;
        if (str[j] == 0x20 || str[j] == 0x09 || str[j] == 0x0A || str[j] == 0x0D)
        {
            continue;
        }
        break;
    }
    unsigned int i = 0;
    for (; i < tlen; i++)
    {
        if (str[i] == 0x20 || str[i] == 0x09 || str[i] == 0x0A || str[i] == 0x0D)
        {
            continue;
        }
        break;
    }
    tlen = tlen - i;
    return str.substr(i, tlen);
}

// 两参数重载 = 追加式：普通字符成段拷贝，命中五个特殊字节才逐个处理。
// 单引号输出 &#39;：HTML 4.01 没有 &apos;，数字实体全版本合法。
void html_escape(std::string &out, std::string_view value)
{
    if (value.empty())
    {
        return;
    }
    std::size_t plain_begin = 0;
    for (std::size_t i = 0; i < value.size(); i++)
    {
        const char *escaped = nullptr;
        switch (value[i])
        {
            case '&':  escaped = "&amp;";  break;
            case '<':  escaped = "&lt;";   break;
            case '>':  escaped = "&gt;";   break;
            case '"':  escaped = "&quot;"; break;
            case '\'': escaped = "&#39;";  break;
            default:   continue;
        }
        out.append(value.data() + plain_begin, i - plain_begin);
        out += escaped;
        plain_begin = i + 1;
    }
    out.append(value.data() + plain_begin, value.size() - plain_begin);
}
std::string html_escape(std::string_view str)
{
    std::string temp;
    html_escape(temp, str);
    return temp;
}
// 旧名字，转发性实现；输出与 html_escape 逐字节相同。
std::string html_encode(std::string_view str)
{
    return html_escape(str);
}
unsigned long long str2uint(std::string_view source)
{
    unsigned long long temp = 0;
    unsigned int qi         = 0;
    unsigned int length     = static_cast<unsigned int>(source.size());
    for (; qi < length; qi++)
    {
        if (source[qi] != 0x20)
        {
            break;
        }
    }
    for (; qi < length; qi++)
    {
        if (source[qi] < 0x3A && source[qi] > 0x2F)
        {
            temp = temp * 10 + (source[qi] - 0x30);
        }
    }
    return temp;
}

unsigned long long str2uint(const char *source, unsigned int str_length)
{
    unsigned long long temp = 0;
    unsigned int qi         = 0;
    for (; qi < str_length; qi++)
    {
        if (source[qi] != 0x20)
        {
            break;
        }
    }

    for (; qi < str_length; qi++)
    {
        if (source[qi] < 0x3A && source[qi] > 0x2F)
        {
            temp = temp * 10 + (source[qi] - 0x30);
        }
    }

    return temp;
}

long long str2int(std::string_view source)
{
    long long temp      = 0;
    unsigned int qi     = 0;
    unsigned int length = static_cast<unsigned int>(source.size());
    bool issub          = false;
    for (; qi < length; qi++)
    {
        if (source[qi] != 0x20)
        {
            break;
        }
    }
    if (qi < length && source[qi] == '-')
    {
        issub = true;
        qi++;
    }
    for (; qi < length; qi++)
    {
        if (source[qi] < 0x3A && source[qi] > 0x2F)
        {
            temp = temp * 10 + (source[qi] - 0x30);
        }
        else if (source[qi] == '.')
        {
            break;
        }
    }
    if (issub)
    {
        temp = ~temp + 1;
    }
    return temp;
}
long long str2int(const char *source, unsigned int str_length)
{
    long long temp  = 0;
    unsigned int qi = 0;
    bool issub      = false;
    for (; qi < str_length; qi++)
    {
        if (source[qi] != 0x20)
        {
            break;
        }
    }
    if (qi < str_length && source[qi] == '-')
    {
        issub = true;
        qi++;
    }
    for (; qi < str_length; qi++)
    {
        if (source[qi] < 0x3A && source[qi] > 0x2F)
        {
            temp = temp * 10 + (source[qi] - 0x30);
        }
    }
    if (issub)
    {
        temp = ~temp + 1;
    }
    return temp;
}
std::string char2hex(const unsigned char *source, unsigned int str_length, unsigned char sp)
{
    static const unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string obj;
    unsigned int qi = 0;

    for (; qi < str_length; qi++)
    {
        unsigned char tmc = source[qi];
        obj.push_back(str[tmc >> 4 & 0x0F]);
        obj.push_back(str[tmc & 0x0F]);
        if (sp > 0)
        {
            if ((qi + 1) % sp == 0)
            {
                obj.push_back(0x20);
            }
        }
    }
    return obj;
}

std::string str2hex(std::string_view source, bool is_space)
{
    std::string hexchar;
    for (unsigned char i = 0; i < source.size(); i++)
    {
        unsigned char a, b;
        a = source[i];
        if (is_space)
        {
            if (a == 0x20 || a == '\t')
            {
                continue;
            }
        }

        if (a >= '0' && a <= '9')
        {
            a = a - '0';
        }
        else if (a >= 'A' && a <= 'F')
        {
            a = a - 'A' + 10;
        }
        else if (a >= 'a' && a <= 'f')
        {
            a = a - 'a' + 10;
        }
        else
        {
            a = 0;
        }

        b = source[i + 1];
        i++;

        if (b >= '0' && b <= '9')
        {
            b = b - '0';
        }
        else if (b >= 'A' && b <= 'F')
        {
            b = b - 'A' + 10;
        }
        else if (b >= 'a' && b <= 'f')
        {
            b = b - 'a' + 10;
        }
        else
        {
            b = 0;
        }

        a = a << 4;
        a = a & 0xF0;
        b = b & 0x0F;
        a = a + b;
        hexchar.push_back(a);
    }
    return hexchar;
}
std::string hex2str(std::string_view source, unsigned char is_space)
{
    static const unsigned char str[] = "0123456789ABCDEF";
    std::string obj;
    unsigned int qi = 0;

    for (; qi < source.size(); qi++)
    {
        unsigned char tmc = source[qi];
        obj.push_back(str[tmc >> 4 & 0x0F]);
        obj.push_back(str[tmc & 0x0F]);
        if (is_space > 0)
        {
            if ((qi + 1) % is_space == 0)
            {
                obj.push_back(0x20);
            }
        }
    }
    return obj;
}
// 修复：长度类头部（Content-Length 等）严格解析。
// 旧路径用 str2int：它会跳过所有非数字字符（"5, 5"→55、"1e3"→13）、接受负号、
// 且调用方把超限值静默改成 0（声明了 body 却不消费 → 报文错位/走私）。
// 本函数只接受纯数字，带位数上限与溢出判断，失败即拒绝。
bool str2uint64_strict(std::string_view source, unsigned long long &out, unsigned int max_digits)
{
    out = 0;
    if (source.size() == 0 || source.size() > max_digits)
    {
        return false;
    }
    for (size_t i = 0; i < source.size(); i++)
    {
        if (source[i] < 0x30 || source[i] > 0x39)
        {
            return false;
        }
        unsigned long long digit = static_cast<unsigned long long>(source[i] - 0x30);
        if (out > (0xFFFFFFFFFFFFFFFFULL - digit) / 10)
        {
            return false;
        }
        out = out * 10 + digit;
    }
    return true;
}

std::string str2safepath(const char *source, unsigned int str_length)
{
    std::string temp;
    for (size_t i = 0; i < str_length; i++)
    {

        if ((source[i] > 0x2F && source[i] < 0x3A) || source[i] == '(' || source[i] == ')' || source[i] == '~' ||
            source[i] == '_' || source[i] == '-' || (source[i] > 0x40 && source[i] < 0x5B) ||
            (source[i] > 0x60 && source[i] < 0x7B))
        {
            temp.push_back(source[i]);
        }
    }
    return temp;
}
std::string str2safefile(const char *source, unsigned int str_length)
{
    std::string temp;
    for (size_t i = 0; i < str_length; i++)
    {
        unsigned char c = static_cast<unsigned char>(source[i]);
        // 空字节：C 字符串终止符，必须显式跳过防止截断/绕权
        if (c == 0) continue;
        // 白名单：A-Z a-z 0-9 . _ - () ~ []
        // /  \  ..  : 等路径穿越字符不在白名单，自动被过滤
        if ((c > 0x2F && c < 0x3A) || c == '.' || c == '[' || c == ']' ||
            c == '(' || c == ')' || c == '~' || c == '_' || c == '-' ||
            (c > 0x40 && c < 0x5B) || (c > 0x60 && c < 0x7B))
        {
            temp.push_back(c);
        }
    }
    return temp;
}
std::string safe_filename(std::string_view raw)
{
    std::string s;
    s.reserve(raw.size());
    for (unsigned char c : raw)
    {
        // 空字节：攻击者伪造扩展名的手段，当作路径分隔符让后面的 basename 自然取出来
        // NUL bytes are extension-forging tricks; treat as path separator so basename covers them.
        if (c == 0) s.push_back('/');
        else if (c == '\\') s.push_back('/');  // Windows 分隔符统一成正斜杠
        else s.push_back(c);
    }
    auto pos = s.find_last_of('/');              // 只取最后一段 basename，吃掉所有上半部分
    if (pos != std::string::npos)
        s = s.substr(pos + 1);
    return s;                                    // 不含 '/' 或 '\'，扩展名保留
}
std::string str2safemethold(const char *source, unsigned int str_length)
{
    std::string temp;
    for (size_t i = 0; i < str_length; i++)
    {

        if ((source[i] > 0x2F && source[i] < 0x3A) || source[i] == '_' || (source[i] > 0x40 && source[i] < 0x5B) ||
            (source[i] > 0x60 && source[i] < 0x7B))
        {
            temp.push_back(source[i]);
        }
    }
    return temp;
}
std::string array_to_sql(const std::vector<std::string> a, char b, bool isquote)
{
    std::string temp;
    for (size_t j = 0; j < a.size(); j++)
    {
        if (j > 0)
        {
            temp.push_back(b);
        }
        if (isquote)
        {
            temp.append(a[j]);
        }
        else
        {
            temp.push_back('\'');
            temp.append(str_addslash(a[j]));
            temp.push_back('\'');
        }
    }
    return temp;
}
std::string str_addslash(const std::string &content)
{
    std::string temp;
    for (size_t i = 0; i < content.size(); i++)
    {
        if (content[i] == '\'')
        {
            temp.append("\\'");
            continue;
        }
        else if (content[i] == '"')
        {
            temp.append("\\\"");
            continue;
        }
        else if (content[i] == '\\')
        {
            temp.append("\\\\");
            continue;
        }
        temp.push_back(content[i]);
    }
    return temp;
}
std::string strip_sql_escape(std::string_view str)
{
    std::string out;
    out.reserve(str.size());
    for (size_t i = 0; i < str.size(); ++i)
    {
        if (str[i] == '\\' && i + 1 < str.size())
        {
            switch (str[i + 1])
            {
            case '"':  out.push_back('"');  ++i; continue;
            case '\'': out.push_back('\''); ++i; continue;
            case '\\': out.push_back('\\'); ++i; continue;
            case 'n':  out.push_back('\n'); ++i; continue;
            case 'r':  out.push_back('\r'); ++i; continue;
            default: break;
            }
        }
        out.push_back(str[i]);
    }
    return out;
}

std::string json_addslash(const std::string &content)
{
    std::string temp;
    for (size_t i = 0; i < content.size(); i++)
    {
        if (content[i] == '"')
        {
            temp.append("\\\"");
            continue;
        }
        else if (content[i] == '\\')
        {
            temp.append("\\\\");
            continue;
        }
        temp.push_back(content[i]);
    }
    return temp;
}

std::string json_escape(const std::string &content)
{
    std::string temp;
    temp.reserve(content.size());
    for (size_t i = 0; i < content.size(); i++)
    {
        unsigned char c = (unsigned char)content[i];
        switch (c)
        {
        case '"':
            temp.append("\\\"");
            break;
        case '\\':
            temp.append("\\\\");
            break;
        case '\b':
            temp.append("\\b");
            break;
        case '\f':
            temp.append("\\f");
            break;
        case '\n':
            temp.append("\\n");
            break;
        case '\r':
            temp.append("\\r");
            break;
        case '\t':
            temp.append("\\t");
            break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                temp.append(buf);
            }
            else
            {
                temp.push_back(content[i]);
            }
        }
    }
    return temp;
}

std::string strip_html(std::string_view content)
{
    std::string temp;
    std::string tempstr;
    unsigned int tag_count = 0;

    for (size_t i = 0; i < content.size(); i++)
    {
        if (content[i] == '<')
        {
            if (content[i + 1] > 0x20 && content[i + 1] < 0x7F)
            {
                i++;
                tempstr.clear();
                for (; i < content.size(); i++)
                {
                    if (content[i] == '>' || content[i] == ' ' || content[i] == '\t' || content[i] == 0x0D ||
                        content[i] == 0x0A)
                    {
                        break;
                    }
                    tempstr.push_back(content[i]);
                }

                if (str_casecmp(tempstr, "style"))
                {
                    for (; i < content.size(); i++)
                    {
                        if (content[i] == '>')
                        {
                            break;
                        }
                        if (content[i] == '"')
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '"' && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                        else if (content[i] == 0x27)
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == 0x27 && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                    }
                    for (; i < content.size(); i++)
                    {
                        if (content[i] == '<' && content[i + 1] == 0x2F)
                        {
                            i += 2;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '>' || content[i] == ' ' || content[i] == '\t' ||
                                    content[i] == 0x0D || content[i] == 0x0A)
                                {
                                    continue;
                                }
                                break;
                            }
                            tempstr.clear();
                            for (; i < content.size(); i++)
                            {
                                if ((content[i] > 0x40 && content[i] < 0x5B) ||
                                    (content[i] > 0x60 && content[i] < 0x7B))
                                {
                                    tempstr.push_back(content[i]);
                                    continue;
                                }
                                break;
                            }
                            if (str_casecmp(tempstr, "style"))
                            {
                                for (; i < content.size(); i++)
                                {
                                    if (content[i] == ' ' || content[i] == '\t')
                                    {
                                        continue;
                                    }
                                    break;
                                }
                                break;
                            }
                        }
                        if (content[i] == '"')
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '"' && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                        else if (content[i] == 0x27)
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == 0x27 && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                    }
                    continue;
                }
                else if (str_casecmp(tempstr, "script"))
                {
                    for (; i < content.size(); i++)
                    {
                        if (content[i] == '>')
                        {
                            i++;
                            break;
                        }
                        if (content[i] == '"')
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '"' && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                        else if (content[i] == 0x27)
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == 0x27 && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                    }

                    for (; i < content.size(); i++)
                    {
                        if (content[i] == '<' && content[i + 1] == 0x2F)
                        {
                            i += 2;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '>' || content[i] == ' ' || content[i] == '\t' ||
                                    content[i] == 0x0D || content[i] == 0x0A)
                                {
                                    continue;
                                }
                                break;
                            }

                            tempstr.clear();
                            for (; i < content.size(); i++)
                            {
                                if ((content[i] > 0x40 && content[i] < 0x5B) ||
                                    (content[i] > 0x60 && content[i] < 0x7B))
                                {
                                    tempstr.push_back(content[i]);
                                    continue;
                                }
                                break;
                            }

                            if (str_casecmp(tempstr, "script"))
                            {
                                for (; i < content.size(); i++)
                                {
                                    if (content[i] == ' ')
                                    {
                                        continue;
                                    }
                                    break;
                                }

                                break;
                            }
                        }

                        if (content[i] == '"')
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == '"' && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                        else if (content[i] == 0x27)
                        {
                            i++;
                            for (; i < content.size(); i++)
                            {
                                if (content[i] == 0x27 && content[i - 1] != 0x5C)
                                {
                                    break;
                                }
                            }
                            continue;
                        }
                    }
                    continue;
                }

                tag_count = 0;
                // nornal tag
                for (; i < content.size(); i++)
                {
                    if (content[i] == '>')
                    {
                        if (tag_count == 0)
                        {
                            break;
                        }
                        else
                        {
                            tag_count -= 1;
                            continue;
                        }
                    }
                    if (content[i] == '"')
                    {
                        i++;
                        for (; i < content.size(); i++)
                        {
                            if (content[i] == '"' && content[i - 1] != 0x5C)
                            {
                                break;
                            }
                        }
                        continue;
                    }
                    if (content[i] == 0x27)
                    {
                        i++;
                        for (; i < content.size(); i++)
                        {
                            if (content[i] == 0x27 && content[i - 1] != 0x5C)
                            {
                                break;
                            }
                        }
                        continue;
                    }
                    if (content[i] == '<')
                    {
                        // may be script tag in tag
                        tag_count += 1;
                        continue;
                    }
                }
                continue;
            }
            else
            {
                continue;
            }
        }
        temp.push_back(content[i]);
    }

    return temp;
}
std::string strip_annot(std::string_view content)
{
    std::string temp;
    for (size_t i = 0; i < content.size(); i++)
    {
        if (content[i] == '/' && ((i + 1) < content.size()) && content[i + 1] == '/')
        {

            i += 2;
            for (; i < content.size(); i++)
            {
                if (content[i] == 0x0A || content[i] == 0x0D)
                {
                    // 消费 CRLF 两个字符中的紧接者
                    if (content[i] == 0x0A && (i + 1) < content.size() && content[i + 1] == 0x0D)
                    {
                        i++;
                    }
                    else if (content[i] == 0x0D && (i + 1) < content.size() && content[i + 1] == 0x0A)
                    {
                        i++;
                    }
                    break;
                }
            }
            continue;
        }
        else if (content[i] == '/' && ((i + 1) < content.size()) && content[i + 1] == '*')
        {
            i += 2;
            for (; i < content.size(); i++)
            {
                if (content[i] == '*')
                {
                    if ((i + 1) < content.size() && content[i + 1] == '/')
                    {
                        i += 1;
                        break;
                    }
                }
            }
            continue;
        }
        else if (content[i] == '"')
        {
            temp.push_back(content[i]);
            i++;
            for (; i < content.size(); i++)
            {
                temp.push_back(content[i]);
                if (content[i] == '"' && content[i - 1] != 0x5C)
                {
                    break;
                }
            }
            continue;
        }
        else if (content[i] == 0x27)
        {
            temp.push_back(content[i]);
            i++;
            for (; i < content.size(); i++)
            {
                temp.push_back(content[i]);
                if (content[i] == 0x27 && content[i - 1] != 0x5C)
                {
                    break;
                }
            }
            continue;
        }

        temp.push_back(content[i]);
    }
    return temp;
}

void get_directory_all_file(std::map<unsigned long long, std::string> &listobj,
                            const std::string &file_path,
                            const std::string &url_path,
                            const std::string &extfile)
{
    std::filesystem::path tagetpath = file_path;
    std::string extname;
    std::string filename;
    std::string urlname = url_path;
    std::string temp_str;
    if (urlname.size() > 0 && urlname.back() != '/')
    {
        urlname.push_back('/');
    }
    if (std::filesystem::exists(tagetpath) && std::filesystem::is_directory(tagetpath))
    {
        for (const auto &entry : std::filesystem::directory_iterator(tagetpath))
        {
            filename = entry.path().filename().string();
            if (std::filesystem::is_regular_file(entry.status()))
            {
                extname = entry.path().extension().string();
                if (extfile.size() == 1 && extfile[0] == '*')
                {
                    unsigned long long time_last_edit = 0;
                    time_last_edit =
                        std::chrono::duration_cast<std::chrono::seconds>(entry.last_write_time().time_since_epoch())
                            .count();
                    temp_str                = urlname + filename;
                    listobj[time_last_edit] = temp_str;
                }
                else if (filename.size() > 0 && filename[0] != '.')
                {
                    if (extname.size() > 0 && extfile.find(extname) != std::string::npos)
                    {
                        unsigned long long time_last_edit = 0;
                        time_last_edit =
                            std::chrono::duration_cast<std::chrono::seconds>(entry.last_write_time().time_since_epoch())
                                .count();
                        temp_str                = urlname + filename;
                        listobj[time_last_edit] = temp_str;
                    }
                }
            }
            else if (std::filesystem::is_directory(entry.status()))
            {
                std::string tempurlpath  = urlname + filename + "/";
                std::string tempfilepath = file_path + filename + "/";
                get_directory_all_file(listobj, tempfilepath, tempurlpath, extfile);
            }
        }
    }
}

std::string get_safepath(std::string_view source)
{
    std::string temp;
    for (size_t i = 0; i < source.size(); i++)
    {
        char temc = source[i];
        if (temc >= 'A' && temc <= 'Z')
        {
            temp.push_back(temc + 32);
        }
        else if (temc >= 'a' && temc <= 'z')
        {
            temp.push_back(temc);
        }
        else if (temc >= '0' && temc <= '9')
        {
            temp.push_back(temc);
        }
        else if (temc == '-')
        {
            temp.push_back(temc);
        }
        else if (temc == '_')
        {
            temp.push_back(temc);
        }
        else if (temc == '.')
        {
            temp.push_back(temc);
        }
    }
    return temp;
}

std::string numstr_to_sql(const char *source, unsigned int str_length, char b)
{
    std::string tempt;
    std::string tempstr;

    for (size_t i = 0; i < str_length; i++)
    {
        if (source[i] == '-' || (source[i] > 0x2F && source[i] < 0x3A))
        {
            tempstr.push_back(source[i]);
        }
        else if (source[i] == b)
        {
            if (tempstr.size() > 0)
            {
                if (tempt.size() > 0)
                {
                    tempt.push_back(b);
                }
                tempt.append(tempstr);
            }
            tempstr.clear();
        }
    }
    if (tempstr.size() > 0)
    {
        if (tempt.size() > 0)
        {
            tempt.push_back(b);
        }
        tempt.append(tempstr);
    }
    return tempt;
}

std::string dir_name(std::string_view name)
{
    using namespace std::filesystem;

    if (name.empty())
        return ".";

    std::string path_str(name);

    // 1. 根据平台去除末尾分隔符
#ifdef _WIN32
    const std::string separators = "/\\";
#else
    const std::string separators = "/";
#endif
    while (!path_str.empty() && separators.find(path_str.back()) != std::string::npos)
    {
        path_str.pop_back();
    }

    if (path_str.empty())
    {
        // 根目录情况
        if (name.size() >= 2 && std::isalpha(name[0]) && name[1] == ':')
        {
            return std::string(name.substr(0, 2)) + "\\";
        }
        return "/";
    }

    // 2. 统一分隔符为 '/'
    std::replace(path_str.begin(), path_str.end(), '\\', '/');

    // 3. 构造 path，识别绝对路径（含 Windows 盘符）
    path p(path_str);
    bool is_absolute = p.is_absolute();
#ifndef _WIN32
    if (!is_absolute && path_str.size() >= 2 && std::isalpha(path_str[0]) && path_str[1] == ':')
    {
        is_absolute = true;
    }
#endif

    // 4. 绝对化（相对路径加当前工作目录）
    path abs_path = is_absolute ? p : absolute(p);

    // 5. 词法规范化（解析 . 和 ..）
    path norm = abs_path.lexically_normal();

    // 6. 返回父目录（PHP dirname 语义）
    return norm.parent_path().string();
}

double money_get_num(long long a)
{
    //may be define MONEY_PART 1000000
    return (double)((long double)a / CONST_MONEY_PART);
}
long long money_put_num(double a)
{
    return std::round(a * CONST_MONEY_PART);
}

long long num_get_money(long long a)
{
    //may be define MONEY_PART 1000000
    return std::round(a / CONST_MONEY_PART);
}
long long num_put_money(long long a)
{
    return a * CONST_MONEY_PART;
}

std::string money_format(long long cents)
{
    bool neg = cents < 0;
    unsigned long long abs_cents = neg ? static_cast<unsigned long long>(-cents) : static_cast<unsigned long long>(cents);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%llu.%02llu", neg ? "-" : "", abs_cents / 100, abs_cents % 100);
    return std::string(buf);
}

bool ip_is_local(const std::string &ip)
{
    if (ip.empty())
        return false;
    std::string v = ip;
    if (v.rfind("::ffff:", 0) == 0)
        v.erase(0, 7);// IPv4 映射写法
    if (v == "::1" || v == "localhost")
        return true;

    if (v.find(':') != std::string::npos)
    {
        // 还剩冒号就是 IPv6：只认唯一本地地址 fc00::/7（v[0]=='f' && v[1]∈{'c','d'}），
        // 链路本地 fe80::/10 与全局 2xxx/3xxx 不放行；带端口的 "1.2.3.4:80" 也落到这里 ⇒ 拒。
        return v.size() > 1 && v[0] == 'f' && (v[1] == 'c' || v[1] == 'd');
    }

    // IPv4 点分四段严格解析：多一个字符（端口、空格、主机名）都不认。
    unsigned int part[4] = {0, 0, 0, 0};
    unsigned int idx     = 0;
    unsigned int digits  = 0;
    for (char ch : v)
    {
        if (ch >= '0' && ch <= '9')
        {
            if (digits >= 3)
                return false;
            part[idx] = part[idx] * 10 + static_cast<unsigned int>(ch - '0');
            digits++;
        }
        else if (ch == '.')
        {
            if (idx >= 3 || digits == 0)
                return false;
            idx++;
            digits = 0;
        }
        else
        {
            return false;
        }
    }
    if (idx != 3 || digits == 0)
        return false;
    for (size_t i = 0; i < 4; i++)
        if (part[i] > 255)
            return false;

    if (part[0] == 127 || part[0] == 10)
        return true;
    if (part[0] == 192 && part[1] == 168)
        return true;
    if (part[0] == 172 && part[1] >= 16 && part[1] <= 31)
        return true;
    return false;
}

// 临时件名字里"每次调用必不同"的那一段：微秒时间戳 + 进程内自增号 + 6 位随机。
// rand_string 每调用一次就重新 srand(time(NULL))，同一秒内重播的是同一个序列；
// 秒级时间戳也不够，同一个请求里两个 content_length 相同的文件 part 会取到同名文件，
// 后一个把前一个覆盖掉（回显的 size 各归各，只有读盘才发现少了一个）。
static std::string temp_name_uniq_tail()
{
    static std::atomic<unsigned long long> seq{0};
    unsigned long long usec = std::chrono::duration_cast<std::chrono::microseconds>(
                                  std::chrono::system_clock::now().time_since_epoch())
                                  .count();
    return std::to_string(usec) + std::to_string(seq.fetch_add(1)) + rand_string(6, 0);
}

std::string make_http_temp_raw_name()
{
    // 原名是裸 hash(去重性靠 hash)，这里统一加上前缀，便于 httpwatch 精确识别；
    // 白名单只认 前缀 + 纯数字，所以唯一性进种子、名字仍旧是 hash 的十进制。
    std::string seed = std::string(HTTP_TEMP_RAW_PREFIX) + temp_name_uniq_tail();
    return std::string(HTTP_TEMP_RAW_PREFIX) + std::to_string(std::hash<std::string>{}(seed));
}

std::string make_http_temp_upload_name(unsigned long long content_length)
{
    // 名字形状仍是 前缀 + 字母数字 + _ + 长度，httpwatch 的 is_http_temp_filename 白名单照旧命中。
    return std::string(HTTP_TEMP_UPLOAD_PREFIX) + temp_name_uniq_tail() + "_" + std::to_string(content_length);
}

bool is_http_temp_filename(std::string_view name)
{
    if (name.size() <= HTTP_TEMP_RAW_PREFIX.size())
    {
        return false;
    }
    if (name.compare(0, HTTP_TEMP_RAW_PREFIX.size(), HTTP_TEMP_RAW_PREFIX) == 0)
    {
        std::string_view tail = name.substr(HTTP_TEMP_RAW_PREFIX.size());
        for (char ch : tail)
        {
            if (ch < '0' || ch > '9')
            {
                return false;
            }
        }
        return true;
    }
    // 不以 pzup_ 开头的话，继续检查 sess 后缀；两者都不是才 return false。
    // If not pzup_ prefix, fall through to sess suffix check before returning false.
    if (name.size() <= HTTP_TEMP_UPLOAD_PREFIX.size() ||
        name.compare(0, HTTP_TEMP_UPLOAD_PREFIX.size(), HTTP_TEMP_UPLOAD_PREFIX) != 0)
    {
        // sess 文件后缀：保存 session 的落盘临时文件，sessionfile 字符集已在上游过筛。
        // sess file suffix for session storage; session IDs are filtered upstream to [A-Za-z0-9_-].
        constexpr std::string_view SESS_SUFFIX = "_sess";
        if (name.size() > SESS_SUFFIX.size() &&
            name.substr(name.size() - SESS_SUFFIX.size()) == SESS_SUFFIX)
        {
            std::string_view body = name.substr(0, name.size() - SESS_SUFFIX.size());
            if (!body.empty())
            {
                for (char ch : body)
                {
                    unsigned char uc = static_cast<unsigned char>(ch);
                    if (!std::isalnum(uc) && ch != '_' && ch != '-')
                    {
                        return false;
                    }
                }
                return true;
            }
        }
        return false;
    }
    {
        std::string_view tail = name.substr(HTTP_TEMP_UPLOAD_PREFIX.size());
        std::size_t sep_pos   = tail.find('_');
        if (sep_pos == std::string_view::npos || sep_pos == 0 || sep_pos + 1 >= tail.size())
        {
            return false;
        }
        for (std::size_t i = 0; i < sep_pos; i++)
        {
            unsigned char ch = static_cast<unsigned char>(tail[i]);
            if (!std::isalnum(ch))
            {
                return false;
            }
        }
        for (std::size_t i = sep_pos + 1; i < tail.size(); i++)
        {
            if (tail[i] < '0' || tail[i] > '9')
            {
                return false;
            }
        }
        return true;
    }
}

bool build_urlpath(std::string_view raw_path,
                   std::string &urlpath,
                   std::vector<std::string_view> &pathinfos)
{
    pathinfos.clear();
    urlpath.clear();
    urlpath.reserve(raw_path.size() + 1);

    auto hex_value = [](char c) -> unsigned char
    {
        if (c >= '0' && c <= '9') return static_cast<unsigned char>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned char>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<unsigned char>(c - 'A' + 10);
        return 0;
    };
    auto is_hex = [](char c)
    {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
               (c >= 'A' && c <= 'F');
    };

    std::size_t seg_begin = 0;
    for (std::size_t k = 0; k <= raw_path.size(); ++k)
    {
        if (k < raw_path.size() && raw_path[k] != '/')
            continue;

        std::string_view raw_seg = raw_path.substr(seg_begin, k - seg_begin);
        seg_begin = k + 1;
        if (raw_seg.empty())
            continue;

        const std::size_t content_begin = urlpath.size();
        const bool add_separator = !urlpath.empty();
        if (add_separator)
            urlpath.push_back('/');
        const std::size_t decoded_begin = urlpath.size();

        for (std::size_t i = 0; i < raw_seg.size(); ++i)
        {
            char c = raw_seg[i];
            if (c == '%' && i + 2 < raw_seg.size() &&
                is_hex(raw_seg[i + 1]) && is_hex(raw_seg[i + 2]))
            {
                c = static_cast<char>((hex_value(raw_seg[i + 1]) << 4) |
                                      hex_value(raw_seg[i + 2]));
                i += 2;
            }

            const unsigned char u = static_cast<unsigned char>(c);
            if (u == 0 || u == '/' || u == '\\' || u < 0x20 || u == 0x7f)
                return false;
            urlpath.push_back(c);
        }

        std::string_view decoded(urlpath.data() + decoded_begin,
                                 urlpath.size() - decoded_begin);
        if (decoded.size() > 255)
            return false;

        if (decoded == ".")
        {
            urlpath.resize(content_begin);
        }
        else if (decoded == "..")
        {
            urlpath.resize(content_begin);
            const auto slash = urlpath.rfind('/');
            urlpath.resize(slash == std::string::npos ? 0 : slash);
        }
    }

    if (urlpath.empty())
    {
        urlpath.push_back('/');
    }
    else
    {
        urlpath.insert(urlpath.begin(), '/');
    }

    std::size_t begin = 1;
    for (std::size_t i = 1; i <= urlpath.size(); ++i)
    {
        if (i == urlpath.size() || urlpath[i] == '/')
        {
            if (i > begin)
                pathinfos.emplace_back(urlpath.data() + begin, i - begin);
            begin = i + 1;
        }
    }
    return true;
}
}// namespace http
