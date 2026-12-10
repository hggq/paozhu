#include <iostream>
#include <ctime>
#include <array>
#include <string>
#include <string_view>
//#include <sys/time.h>
//#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <random>
#include "datetime.h"

namespace http
{

std::string get_gmttime(time_t inputtime)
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
    const tm *timeInfo;

    char timestr[30] = {};
    timeInfo         = gmtime(&curr_time);
    strftime(timestr, sizeof(timestr), "%a, %d %b %Y %H:%M:%S GMT", timeInfo);

    std::string temp(timestr);
    return temp;
}

// 专门给 HTTP header 用的 GMT 时间串（定长 29 字符）。
// 纯整数 UTC 自算，不走 gmtime/strftime，无锁、无静态状态，每次独立计算。
// Dedicated to HTTP header GMT strings (29 chars).
// Pure-integer UTC calendar, no gmtime/strftime, no lock, no static state.
std::string header_gmttime(time_t inputtime)
{
    unsigned int sec = static_cast<unsigned int>(inputtime);
    if (sec == 0)
        sec = static_cast<unsigned int>(time(nullptr));

    static const char wday[7][4] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char mon[12][4] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

    const unsigned int days = sec / 86400u;
    unsigned int sod        = sec % 86400u;

    const unsigned int z    = days + 719468u;
    const unsigned int era  = z / 146097u;
    const unsigned int doe  = z - era * 146097u;
    const unsigned int yoe  = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const unsigned int doy  = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned int mp   = (5u * doy + 2u) / 153u;
    const unsigned int dd   = doy - (153u * mp + 2u) / 5u + 1u;
    const unsigned int mm   = mp + (mp < 10u ? 3u : (unsigned int)-9);
    const unsigned int year = yoe + era * 400u + (mm <= 2u ? 1u : 0u);

    const unsigned int hh = sod / 3600u;
    sod %= 3600u;
    const unsigned int mi = sod / 60u;
    const unsigned int ss = sod % 60u;

    std::string result;
    result.resize(29);
    char *o = result.data();
    memcpy(o, wday[(days + 4u) % 7u], 3);
    o[3] = ',';
    o[4] = ' ';
    o[5] = static_cast<char>('0' + dd / 10u);
    o[6] = static_cast<char>('0' + dd % 10u);
    o[7] = ' ';
    memcpy(o + 8, mon[mm - 1u], 3);
    o[11] = ' ';
    o[12] = static_cast<char>('0' + year / 1000u);
    o[13] = static_cast<char>('0' + year / 100u % 10u);
    o[14] = static_cast<char>('0' + year / 10u % 10u);
    o[15] = static_cast<char>('0' + year % 10u);
    o[16] = ' ';
    o[17] = static_cast<char>('0' + hh / 10u);
    o[18] = static_cast<char>('0' + hh % 10u);
    o[19] = ':';
    o[20] = static_cast<char>('0' + mi / 10u);
    o[21] = static_cast<char>('0' + mi % 10u);
    o[22] = ':';
    o[23] = static_cast<char>('0' + ss / 10u);
    o[24] = static_cast<char>('0' + ss % 10u);
    o[25] = ' ';
    memcpy(o + 26, "GMT", 3);
    return result;
}

// epoch 秒 → "Sun, 02 Dec 2026 12:34:56 GMT"（定长 29 字符，直接追加进 out）。
// 日历换算用 Howard Hinnant civil_from_days（days 基准 1970-01-01，周四），
// 全程无符号整数除法，无 libc 时区/.locale 查询、无锁、无堆分配、无静态状态。
unsigned int http_header_get_gmttime(unsigned int inputtime, std::string &out)
{
    // inputtime==0 时走 auto-mode：每秒只调一次 time(nullptr)，同一秒内
    // 所有请求复用同一份 Date 字符串，省掉 syscall + 重复日历计算。
    // 显式传入 inputtime 则每次精确计算（不进缓存）。
    static thread_local unsigned int cache_sec   = 0;
    static thread_local char         cache_buf[32];
    static thread_local unsigned int cache_len   = 0;

    bool auto_mode = false;
    if (inputtime == 0)
    {
        auto_mode = true;
        const unsigned int now = static_cast<unsigned int>(time(nullptr));
        if (now == cache_sec)
        {
            out.append(cache_buf, cache_len);
            return 29;
        }
        inputtime = now;
    }

    static const char wday[7][4] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char mon[12][4] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

    const unsigned int days = inputtime / 86400u;
    unsigned int sod        = inputtime % 86400u;

    const unsigned int z    = days + 719468u;
    const unsigned int era  = z / 146097u;
    const unsigned int doe  = z - era * 146097u;
    const unsigned int yoe  = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const unsigned int doy  = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned int mp   = (5u * doy + 2u) / 153u;
    const unsigned int dd   = doy - (153u * mp + 2u) / 5u + 1u;
    const unsigned int mm   = mp + (mp < 10u ? 3u : (unsigned int)-9);
    const unsigned int year = yoe + era * 400u + (mm <= 2u ? 1u : 0u);

    const unsigned int hh = sod / 3600u;
    sod %= 3600u;
    const unsigned int mi = sod / 60u;
    const unsigned int ss = sod % 60u;

    char buf[29];
    char *o   = buf;
    memcpy(o, wday[(days + 4u) % 7u], 3);
    o[3] = ',';
    o[4] = ' ';
    o[5] = static_cast<char>('0' + dd / 10u);
    o[6] = static_cast<char>('0' + dd % 10u);
    o[7] = ' ';
    memcpy(o + 8, mon[mm - 1u], 3);
    o[11] = ' ';
    o[12] = static_cast<char>('0' + year / 1000u);
    o[13] = static_cast<char>('0' + year / 100u % 10u);
    o[14] = static_cast<char>('0' + year / 10u % 10u);
    o[15] = static_cast<char>('0' + year % 10u);
    o[16] = ' ';
    o[17] = static_cast<char>('0' + hh / 10u);
    o[18] = static_cast<char>('0' + hh % 10u);
    o[19] = ':';
    o[20] = static_cast<char>('0' + mi / 10u);
    o[21] = static_cast<char>('0' + mi % 10u);
    o[22] = ':';
    o[23] = static_cast<char>('0' + ss / 10u);
    o[24] = static_cast<char>('0' + ss % 10u);
    o[25] = ' ';
    memcpy(o + 26, "GMT", 3);

    if (auto_mode)
    {
        cache_sec = inputtime;
        memcpy(cache_buf, buf, 29);
        cache_len = 29;
    }
    out.append(buf, 29);
    return 29;
}
std::string get_utctime(time_t inputtime)
{
    std::time_t curr_time;
    if (inputtime == 0)
    {
        curr_time = time((time_t *)NULL);
    }
    else
    {
        curr_time = inputtime;
    }
    const tm *timeInfo;

    char timestr[30] = {};
    timeInfo         = gmtime(&curr_time);
    //std::size_t n=
    strftime(timestr, sizeof(timestr), "%Y-%m-%dT%H:%M:%SZ", timeInfo);
    std::string temp(timestr);
    return temp;
}

std::string get_utc(time_t t)
{
    if (t == 0)
    {
        t = time((time_t *)NULL);
    }

    struct tm tm_val{};
#ifdef _WIN32
    gmtime_s(&tm_val, &t);
#else
    gmtime_r(&t, &tm_val);
#endif
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S UTC", &tm_val);
    return std::string(buf);
}

unsigned int rand_range(unsigned int a, unsigned int b)
{
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<unsigned int> distrib(a, b);

    return distrib(gen);
}
std::string rand_string(unsigned int a, unsigned char isupper)
{
    const char strrand[]      = {"0123456789abcdefghijkmnpqrstuvwxyABCDEFGHJKLMNPQRSTUVWXY"};
    const char strrand_pure[] = {"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"};
    std::string temp;

    switch (isupper)
    {
    case 0:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (56 - 0)) + 0);
            temp[i]          = strrand[ta];
        }
        break;
    case 1:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (36 - 0)) + 0);
            temp[i]          = strrand_pure[ta];
        }
        break;
    case 2:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (26 - 0)) + 0) + 10;
            temp[i]          = strrand_pure[ta];
        }
        break;
    case 3:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (26 - 0)) + 0) + 36;
            temp[i]          = strrand_pure[ta];
        }
        break;
    case 4:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (10 - 0)) + 0);
            temp[i]          = strrand[ta];
        }
        break;
    default:
        srand((int)time(NULL));
        temp.resize(a);
        for (unsigned int i = 0; i < a; i++)
        {
            unsigned char ta = ((rand() % (56 - 0)) + 0);
            temp[i]          = strrand[ta];
        }
        break;
    }

    return temp;
}

unsigned int timeid() { return time((time_t *)NULL); }

std::string get_date(const std::string &format, unsigned int inputtime)
{
    std::time_t curr_time;
    if (inputtime == 0)
    {
        curr_time = time((time_t *)NULL);
    }
    else
    {
        curr_time = inputtime;
    }
    const tm *timeInfo;
    std::string temp(36, 0x00);
    timeInfo = localtime(&curr_time);
    strftime(temp.data(), temp.length(), format.c_str(), timeInfo);
    for (unsigned int i = 0; i < temp.size(); i++)
    {
        if (temp[i] == 0x00)
        {
            temp.resize(i);
            break;
        }
    }
    return temp;
}

// Sat, 02 Jan 2021 00:12:45 GMT to sec
unsigned int strgmttotime(std::string_view gmtstr)
{
    unsigned int temp = 0;
    tm timeInfo;
    unsigned int i = 0;

    if (gmtstr.length() < 29)
    {
        return 0;
    }

    for (; i < gmtstr.length(); i++)
    {
        if (gmtstr[i] != 0x20)
        {
            break;
        }
    }
    char tc[4] = {0x00};
    if (i + 3 < gmtstr.length() && gmtstr[i + 3] == ',')
    {
        i += 5;
    }
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[0] = gmtstr[i] - '0';
    }
    i++;
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[1] = gmtstr[i] - '0';
    }
    i++;
    timeInfo.tm_mday = tc[0] * 10 + tc[1];
    if (gmtstr[i] != 0x20)
    {
        return temp;
    }
    i++;
    switch (gmtstr[i])
    {
    case 'J':
        if (gmtstr[i + 1] == 'a')
        {
            timeInfo.tm_mon = 0;
        }
        else if (gmtstr[i + 2] == 'n')
        {
            timeInfo.tm_mon = 5;
        }
        else
        {
            timeInfo.tm_mon = 6;
        }
        break;
    case 'F': timeInfo.tm_mon = 1; break;
    case 'S': timeInfo.tm_mon = 8; break;
    case 'M':
        if (gmtstr[i + 2] == 'r')
        {
            timeInfo.tm_mon = 2;
        }
        else
        {
            timeInfo.tm_mon = 4;
        }
        break;
    case 'A':
        if (gmtstr[i + 2] == 'r')
        {
            timeInfo.tm_mon = 3;
        }
        else
        {
            timeInfo.tm_mon = 7;
        }
        break;
    case 'O': timeInfo.tm_mon = 9; break;
    case 'N': timeInfo.tm_mon = 10; break;
    case 'D': timeInfo.tm_mon = 11; break;
    default: timeInfo.tm_mon = 0;
    }
    i += 4;
    if ((unsigned int)(i + 13) > gmtstr.length())
    {
        return temp;
    }
    tc[0] = gmtstr[i] - '0';
    i++;
    tc[1] = gmtstr[i] - '0';
    i++;
    tc[2] = gmtstr[i] - '0';
    i++;
    tc[3] = gmtstr[i] - '0';
    i++;
    timeInfo.tm_year = tc[0] * 1000 + tc[1] * 100 + tc[2] * 10 + tc[3] - 1900;

    if (timeInfo.tm_year < 0)
    {
        timeInfo.tm_year = 70;
    }

    i++;

    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[0] = gmtstr[i] - '0';
    }
    i++;
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[1] = gmtstr[i] - '0';
    }
    i++;

    i++;
    timeInfo.tm_hour = tc[0] * 10 + tc[1] + 1;

    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[0] = gmtstr[i] - '0';
    }
    i++;
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[1] = gmtstr[i] - '0';
    }
    i++;
    i++;
    timeInfo.tm_min = tc[0] * 10 + tc[1];
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[0] = gmtstr[i] - '0';
    }
    i++;
    if (gmtstr[i] >= '0' && gmtstr[i] <= '9')
    {
        tc[1] = gmtstr[i] - '0';
    }
    i++;

    timeInfo.tm_sec = tc[0] * 10 + tc[1];

    i++;
    if (gmtstr[i] == 'G' && gmtstr[i + 1] == 'M' && gmtstr[i + 2] == 'T')
    {
        std::time_t rt = std::mktime(&timeInfo);
        std::tm *tm    = std::gmtime((const std::time_t *)&rt);
        std::time_t gt = std::mktime(tm);
        temp           = rt + (rt - gt);
    }
    else
    {
        temp = std::mktime(&timeInfo);
    }
    return temp;
}

// 2022-02-09 08:12:45 to sec
unsigned int strtotime(std::string_view str)
{
    unsigned int temp = 0;
    unsigned int i    = 0;
    tm datetime;
    char tc[4] = {0x00};

    for (; i < str.length(); i++)
    {
        if (str[i] != 0x20)
        {
            break;
        }
    }

    if ((unsigned int)(i + 5) > str.length())
    {
        return 0;
    }

    tc[0] = str[i] - '0';
    i++;
    tc[1] = str[i] - '0';
    i++;
    tc[2] = str[i] - '0';
    i++;
    tc[3] = str[i] - '0';
    i++;
    datetime.tm_year = tc[0] * 1000 + tc[1] * 100 + tc[2] * 10 + tc[3] - 1900;

    if ((unsigned char)str[i] > 0x7F)
    {
        i += 3;
    }
    else
    {
        i++;
    }

    if (i < str.length() && str[i] >= '0' && str[i] <= '9')
    {
        tc[0] = str[i] - '0';
    }
    i++;
    if (i < str.length() && str[i] >= '0' && str[i] <= '9')
    {
        tc[1] = str[i] - '0';
        i++;
        datetime.tm_mon = tc[0] * 10 + tc[1];
    }
    else
    {
        datetime.tm_mon = tc[0];
    }

    if (datetime.tm_mon > 0)
    {
        datetime.tm_mon = datetime.tm_mon - 1;
    }

    if (i < str.length() && (unsigned char)str[i] > 0x7F)
    {
        i += 3;
    }
    else
    {
        i++;
    }

    if (i < str.length() && str[i] >= '0' && str[i] <= '9')
    {
        tc[0] = str[i] - '0';
    }
    i++;
    if (i < str.length() && str[i] >= '0' && str[i] <= '9')
    {
        tc[1] = str[i] - '0';
        i++;
        datetime.tm_mday = tc[0] * 10 + tc[1];
    }
    else
    {
        datetime.tm_mday = tc[0];
    }

    if (datetime.tm_mday == 0)
    {
        datetime.tm_mday = 1;
    }

    if (i < str.length() && (unsigned char)str[i] > 0x7F)
    {
        i += 3;
    }
    else
    {
        i++;
    }

    if (i >= str.length())
    {
        datetime.tm_hour = 0;
        datetime.tm_min  = 0;
        datetime.tm_sec  = 0;
    }
    else
    {

        for (; i < str.length(); i++)
        {
            if (str[i] != 0x20)
            {
                break;
            }
        }

        if (i < str.length() && str[i] >= '0' && str[i] <= '9')
        {
            tc[0] = str[i] - '0';
        }
        i++;

        if (i < str.length() && str[i] >= '0' && str[i] <= '9')
        {
            tc[1] = str[i] - '0';
            i++;
            datetime.tm_hour = tc[0] * 10 + tc[1];
        }
        else
        {
            datetime.tm_hour = tc[0];
        }

        if (i < str.length() && (unsigned char)str[i] > 0x7F)
        {
            i += 3;
        }
        else
        {
            i++;
        }

        if (i >= str.length())
        {

            datetime.tm_min = 0;
        }
        else
        {

            if (i < str.length() && str[i] >= '0' && str[i] <= '9')
            {
                tc[0] = str[i] - '0';
            }
            i++;
            if (i < str.length() && str[i] >= '0' && str[i] <= '9')
            {
                tc[1] = str[i] - '0';
                i++;
                datetime.tm_min = tc[0] * 10 + tc[1];
            }
            else
            {
                datetime.tm_min = tc[0];
            }

            if (i < str.length() && (unsigned char)str[i] > 0x7F)
            {
                i += 3;
            }
            else
            {
                i++;
            }
        }

        if (i >= str.length())
        {

            datetime.tm_sec = 0;
        }
        else
        {

            if (i < str.length() && str[i] >= '0' && str[i] <= '9')
            {
                tc[0] = str[i] - '0';
            }
            i++;
            if (i < str.length() && str[i] >= '0' && str[i] <= '9')
            {
                tc[1] = str[i] - '0';
                i++;
                datetime.tm_sec = tc[0] * 10 + tc[1];
            }
            else
            {
                datetime.tm_sec = tc[0];
            }
        }
    }

    temp = mktime(&datetime);

    return temp;
}
std::string get_uuid()
{
    static std::random_device dev;
    static std::mt19937 rng(dev());

    std::uniform_int_distribution<int> dist(0, 15);

    static const unsigned char str[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    static const bool dash[]         = {0, 0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0};

    std::string res;
    for (int i = 0; i < 16; i++)
    {
        if (dash[i])
            res += "-";
        res += str[dist(rng)];
        res += str[dist(rng)];
    }
    return res;
}

}// namespace http
