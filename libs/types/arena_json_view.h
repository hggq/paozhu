#ifndef LIBS_TYPES_ARENA_JSON_VIEW_H
#define LIBS_TYPES_ARENA_JSON_VIEW_H

#include <charconv>
#include <string>

#include "json_reflect_headers.h"
#include "types/arena_json.h"

namespace http
{
// arena_response_view_t 的零拷贝编码：{"items":[前 count 项经 view+calc],"count":count}。
// 手写在这个头里而不是 common/json_reflect_headers.h：paozhu_cli json 只反射带
// //@reflect 注解的结构体，arena_response_view_t 没有注解，写进生成头会被下一次
// codegen 整文件冲掉。字段顺序与生成的 arena_response_t 编码逐字节一致。
template <class CALC>
inline void json_encode(std::string &_out, const arena_response_view_t &resp, CALC calc, bool escape_json = true)
{
    _out += "{\"items\":[";
    if (resp.items != nullptr)
    {
        json_encode_view(_out, *resp.items, resp.count, calc, escape_json);
    }
    _out += "],\"count\":";
    unsigned long long _uv = resp.count;
    char _ib[24];
    char *_ip = _ib + sizeof(_ib);
    do
    {
        *(--_ip) = static_cast<char>('0' + (_uv % 10ULL));
        _uv /= 10ULL;
    } while (_uv != 0ULL);
    _out.append(_ip, static_cast<std::size_t>(_ib + sizeof(_ib) - _ip));
    _out += "}";
}

}  // namespace http

#endif
