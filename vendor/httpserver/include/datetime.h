#ifndef FRAME_DATETIME_UTILITY
#define FRAME_DATETIME_UTILITY

#include <iostream>
#include <ctime>
#include <array>
#include <string>
#include <string_view>
#ifndef _MSC_VER
#include <sys/time.h>
#include <unistd.h>
#endif
namespace http
{

std::string get_gmttime(time_t inputtime = 0);

// 专门给 HTTP header 用的 GMT 时间串（定长 29 字符）。
// 纯整数 UTC 自算，不走 gmtime/strftime，无锁，每次独立计算。
// Dedicated to HTTP header GMT strings (29 chars).
// Pure-integer UTC calendar, no gmtime/strftime, no lock, no static state.
std::string header_gmttime(time_t inputtime);

// HTTP date 头正文（RFC 9110 IMF-fixdate，如 "Sun, 02 Dec 2026 12:34:56 GMT"，定长 29 字符）。
// 无锁自算：纯整数 UTC 换算，不走 gmtime/strftime，无任何静态/线程局部状态，
// 结果直接 append 进调用方的 out 串。返回追加长度 29。
// inputtime 传连接/请求已取过的秒级时间戳可省一次 time()；0 = 现取。
// Date 头按规范固定 GMT，server_timezone 不参与。
unsigned int http_header_get_gmttime(unsigned int inputtime, std::string &out);
std::string get_utctime(time_t inputtime = 0);
std::string get_utc(time_t inputtime = 0);
unsigned int timeid();
unsigned int rand_range(unsigned int a, unsigned int b);
std::string rand_string(unsigned int a, unsigned char b = 0);
std::string get_date(const std::string &format, unsigned int inputtime = 0);

// Sat, 02 Jan 2021 00:12:45 GMT to sec
unsigned int strgmttotime(std::string_view gmtstr);

// 2022-02-09 08:12:45 to sec
unsigned int strtotime(std::string_view str);
std::string get_uuid();
}// namespace http
#endif