#ifndef PROJECT_UNICODE_HPP
#define PROJECT_UNICODE_HPP

#include <string>
#include <cstdlib>
#include <charconv>
#include <cstring>
#include <string_view>
#include <vector>
#include <utility>
#include <concepts>
#include <iostream>

namespace http
{

    /*
    *   消除空格
    */
    unsigned int json_string_trim(std::string_view _json_data,unsigned int _offset);
    /*
     *  utf-16转utf8
     */
    std::string unicode_to_utf8(std::string &source);
    /*
     *  utf8转unicode
     */
    std::string utf8_to_unicode(std::string &source);
    /*
     *  utf8转unicodestring
     */
    std::string utf8_to_unicodestring(std::string &source);
    /*
     *  utf8转jsonstring
     */
    //std::string utf8_to_jsonstring(std::string &source);
    std::string utf8_to_jsonstring(const std::string &source);
    std::string utf8_to_json_string(const std::string &source);
    
    /*
     *  jsonstring转utf8
     */
    std::string jsonstring_to_utf8(const char * jsonstr,unsigned int str_length,unsigned int &offset_length);
    std::string json_str_to_utf8(std::string_view jsonstr);
    /*
     *  扁平 json 字符串数组 ["a","b"] 直接解码进 out（追加语义，调用方负责 clear）
     *  非字符串标量跳过；嵌套数组/对象按深度整体跳过，不递归解析
     */
    void json_string_array(std::string_view json, std::vector<std::string> &out);
    /*
     *  扁平 json 数字数组 [1,-2,3.5] 直接解码进 out（追加语义，调用方负责 clear）
     *  词元整段 std::from_chars 命中才入 out，不做部分解析；
     *  非数字起始的标量（null、true 等）与字符串/嵌套元素跳过
     *  T 为整数或浮点；bool 数组请用 json_bool_array
     */
    template <typename T>
    inline void json_num_array(std::string_view json, std::vector<T> &out)
    {
        static_assert(std::is_arithmetic_v<T> && !std::is_same_v<std::decay_t<T>, bool>,
            "json_num_array: arithmetic element type required; use json_bool_array for std::vector<bool>");
        unsigned int off = 0;
        const unsigned int n = static_cast<unsigned int>(json.size());

        off = json_string_trim(json, off);
        if (off >= n || json[off] != 0x5B)//'['
        {
            return;
        }
        off++;

        for (; off < n; off++)
        {
            off = json_string_trim(json, off);
            if (off >= n)
            {
                break;
            }
            const char c = json[off];
            if (c == 0x5D)//']'
            {
                break;
            }
            else if (c == 0x22)//'"' 字符串元素跳过，不把 "1" 猜成数字
            {
                off++;
                for (; off < n; off++)
                {
                    if (json[off] == 0x5c)
                    {
                        off++;
                    }
                    else if (json[off] == 0x22)
                    {
                        break;
                    }
                }
            }
            else if (c == 0x5B || c == 0x7B)//'[' '{' 嵌套结构按深度跳过
            {
                unsigned int depth = 1;
                off++;
                for (; off < n && depth > 0; off++)
                {
                    if (json[off] == 0x5B || json[off] == 0x7B)
                    {
                        depth++;
                    }
                    else if (json[off] == 0x5D || json[off] == 0x7D)
                    {
                        depth--;
                    }
                    else if (json[off] == 0x22)
                    {
                        off++;
                        for (; off < n; off++)
                        {
                            if (json[off] == 0x5c)
                            {
                                off++;
                            }
                            else if (json[off] == 0x22)
                            {
                                break;
                            }
                        }
                    }
                }
                off--; // 外层 for 的 ++ 抵掉闭合括号这一格
            }
            else if (c == 0x2C)//','
            {
                continue;
            }
            else
            {
                const unsigned int start = off;
                while (off < n && json[off] != 0x2C && json[off] != 0x5D &&
                       json[off] != 0x20 && json[off] != 0x0A && json[off] != 0x0D && json[off] != 0x09)
                {
                    off++;
                }
                const unsigned int len = off - start;
                const char *p = json.data() + start;
                if (len > 0 && (c == 0x2D || (c >= 0x30 && c <= 0x39)))//- 或数字开头才尝试解析
                {
                    T val{};
                    bool ok = false;
#if defined(_LIBCPP_VERSION) && \
    (!defined(__cpp_lib_to_chars) || __cpp_lib_to_chars < 201611L || \
    (defined(__apple_build_version__) && __clang_major__ < 21))
                    if constexpr (std::is_floating_point_v<T>)
                    {
                        // 旧 libc++ 无浮点 from_chars，退 strtod 并校验整段命中
                        if (len < 64)
                        {
                            char buf[64];
                            std::memcpy(buf, p, len);
                            buf[len] = '\0';
                            char *end = nullptr;
                            const double d = std::strtod(buf, &end);
                            if (end == buf + len)
                            {
                                ok = true;
                                val = static_cast<T>(d);
                            }
                        }
                    }
                    else
                    {
                        auto res = std::from_chars(p, p + len, val);
                        ok = (res.ec == std::errc{} && res.ptr == p + len);
                    }
#else
                    auto res = std::from_chars(p, p + len, val);
                    ok = (res.ec == std::errc{} && res.ptr == p + len);
#endif
                    if (ok)
                    {
                        out.push_back(val);
                    }
                }
                if (off < n && json[off] == 0x5D)
                {
                    break;
                }
            }
        }
    }
    /*
     *  扁平 json bool 数组 [true,false] 直接解码进 out（追加语义，调用方负责 clear）
     *  仅认未加引号的 true / false 词元；字符串/嵌套/其他标量（含 1/0、null）跳过
     */
    void json_bool_array(std::string_view json, std::vector<bool> &out);
    /*
     *  unicode转unicodestring
     */
    std::string unicode_to_unicodestring(std::string &source);
    /*
     *  unicode转unicodestring
     */
    std::string utf8_to_string(std::string &source);
    /*
     *  long转hexstring
     */
    std::string to_hexstring(unsigned long long soucr);
    /*
     * unicode 数字字符转utf8
     */

    std::string stringunicode_to_utf8(std::string &source);
    bool str_colname_casecmp(std::string_view str1, std::string_view str2);

    template <typename T>
    std::string fast_to_string(T value) {
        char buf[64];
        auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
        if (ec != std::errc{}) {
            return "";
        }
        return std::string(buf, ptr);
    }

    template<typename T>
    std::string to_json_value(const T& val) 
    {
        using U = std::decay_t<T>;
        if constexpr (std::is_arithmetic_v<U>) {
            if constexpr (std::is_same_v<U, bool>) {
                return val ? "true" : "false";
            } 
            else
            {
                return fast_to_string(val);
            }
        } else if constexpr (std::is_convertible_v<U, std::string_view>) {
            return utf8_to_json_string(val);
        } else {
            return "";
        }
    }

        // 整数赋值重载
    template <typename T>
    inline auto try_set_val(T& field, const unsigned char* buf, size_t length,[[maybe_unused]] unsigned char _field_type) 
        -> std::enable_if_t<std::is_integral_v<T>> 
    {
        auto result = std::from_chars(
            reinterpret_cast<const char*>(buf),
            reinterpret_cast<const char*>(buf) + length,
            field);
        if (result.ec == std::errc{}) {
  
        }
        else
        {
            field = 0;
        }
    }

    // 浮点赋值重载
    template <typename T>
    inline auto try_set_val(T& field, const unsigned char* buf, size_t length,[[maybe_unused]] unsigned char _field_type) 
        -> std::enable_if_t<std::is_floating_point_v<T>> 
    {

        #if defined(_LIBCPP_VERSION) && \
            (!defined(__cpp_lib_to_chars) || __cpp_lib_to_chars < 201611L || \
            (defined(__apple_build_version__) && __clang_major__ < 21))

            field = 0.0;
            try {
                const char* p = reinterpret_cast<const char*>(buf);

                if (length == 0 || *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
                    field = 0.0;
                } else {
                    std::string tmp(p, length);
                    size_t idx = 0;
                    long double parsed = std::stold(tmp, &idx);
                    if (idx > 0 && idx <= length) {
                        field = static_cast<double>(parsed);
                    } else {
                        field = 0.0;
                    }
                }
            } catch (const std::exception &) {
                field = 0.0;
            }

        #else

        auto result = std::from_chars(
            reinterpret_cast<const char*>(buf),
            reinterpret_cast<const char*>(buf) + length,
            field);
        if (result.ec == std::errc{}) {
        }
        else
        {
            field = 0.0;
        }
        #endif
    }

    // 字符串赋值重载
    template <typename T>
    inline auto try_set_val(T& field, const unsigned char* buf, size_t length,[[maybe_unused]] unsigned char _field_type) 
        -> std::enable_if_t<std::is_same_v<std::decay_t<T>, std::string>> 
    {
        field = std::string(reinterpret_cast<const char*>(buf), length);
    }

    // 字符串赋值重载
    template <typename T>
    inline auto try_set_val(T& field, const unsigned char* buf, size_t length,[[maybe_unused]] unsigned char _field_type) 
        -> std::enable_if_t<std::is_same_v<std::decay_t<T>, bool>> 
    {
        if(length > 0 && length < 4)
        {
            if(buf[0] != '0')
            {
                field = true;
            }
            else
            {
                field = false;
            }
        }
        else if(length > 2)
        {
            if(buf[0] == 'F' || buf[0] == 'f')
            {
                field = false;
            }
            else
            {
                field = true;
            }
        }
    }

    ///json 
     // 整数赋值重载
    template <typename T>
    inline auto json_set_val(T& field, const std::string &buf)
        -> std::enable_if_t<std::is_integral_v<T>>
    {
        auto result = std::from_chars(
            buf.data(),
            buf.data() + buf.size(),
            field);
        if (result.ec != std::errc{}) {
            field = 0;
        }
    }

    // 浮点赋值重载
    template <typename T>
    inline auto json_set_val(T& field, const std::string &buf)
        -> std::enable_if_t<std::is_floating_point_v<T>>
    {
        #if defined(_LIBCPP_VERSION) && \
            (!defined(__cpp_lib_to_chars) || __cpp_lib_to_chars < 201611L || \
            (defined(__apple_build_version__) && __clang_major__ < 21))

            field = 0.0;
            try {
                const char* p = buf.data();
                size_t length = buf.size();   // 从 string 获取长度

                if (length == 0 || *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
                    field = 0.0;
                } else {
                    std::string tmp(p, length);
                    size_t idx = 0;
                    long double parsed = std::stold(tmp, &idx);
                    if (idx > 0 && idx <= length) {
                        field = static_cast<double>(parsed);
                    } else {
                        field = 0.0;
                    }
                }
            } catch (const std::exception &) {
                field = 0.0;
            }

        #else
            auto result = std::from_chars(
                buf.data(),
                buf.data() + buf.size(),
                field);
            if (result.ec != std::errc{}) {
                field = 0.0;
            }
        #endif
    }

    // 字符串赋值重载
    template <typename T>
    inline auto json_set_val(T& field, const std::string &buf) 
        -> std::enable_if_t<std::is_same_v<std::decay_t<T>, std::string>> 
    {
        field = buf;
    }

    // 字符串赋值重载
    template <typename T>
    inline auto json_set_val(T& field,const std::string &buf) 
        -> std::enable_if_t<std::is_same_v<std::decay_t<T>, bool>> 
    {
        if(buf.size() > 0 && buf.size() < 4)
        {
            if(buf[0] != '0')
            {
                field = true;
            }
            else
            {
                field = false;
            }
        }
        else if(buf.size() > 2)
        {
            if(buf[0] == 'F' || buf[0] == 'f')
            {
                field = false;
            }
            else
            {
                field = true;
            }
        }
    }
}
#endif
