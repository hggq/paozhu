#include "http_header.h"
#include "unicode.h"
#include "httppeer.h"
namespace http
{
std::map<unsigned int, std::string> http_status_static_table = {
    {101, "Switching Protocols"},
    {200, "OK"},
    {202, "Accepted"},
    {204, "No Content"},
    {205, "Reset Content"},
    {206, "Partial Content"},
    {300, "Multiple Choices"},
    {301, "Moved Permanently"},
    {302, "Found"},
    {304, "Not Modified"},
    {400, "Bad Request"},
    {401, "Unauthorized"},
    {403, "Forbidden"},
    {404, "Not Found"},
    {405, "Method Not Allowed"},
    {416, "Range Not Satisfiable"},
    {500, "Internal Server Error"},
    {502, "Bad Gateway"},
    {503, "Service Unavailable"},
};
std::string make_header_etag(unsigned long long file_size, unsigned long long file_mix)
{
    std::string etag;
    etag.append(to_hexstring(file_size));
    etag.push_back('-');
    etag.append(to_hexstring(file_mix));
    return etag;
}

// 只读查表 + 按类兜底。find() 不插入，表初始化后全程只读，并发请求安全；
// 兜底串是静态存储期，返回引用不悬空。缺码（201/408/429/501/504…）落到类名。
const std::string &http_status_reason(unsigned int code)
{
    auto it = http_status_static_table.find(code);
    if (it != http_status_static_table.end())
    {
        return it->second;
    }
    static const std::string informational = "Informational";
    static const std::string successful    = "Successful";
    static const std::string redirection   = "Redirection";
    static const std::string client_error  = "Client Error";
    static const std::string server_error  = "Server Error";
    static const std::string unknown       = "Unknown";
    if (code >= 100 && code < 200) return informational;
    if (code >= 200 && code < 300) return successful;
    if (code >= 300 && code < 400) return redirection;
    if (code >= 400 && code < 500) return client_error;
    if (code >= 500 && code < 600) return server_error;
    return unknown;
}

// bool make_file_mime(std::string &hh_data, const std::string &filename)
// {
//     return true;
// }

}// namespace http