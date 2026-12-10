#ifndef __SERVER_LOCAL_VAR_H__
#define __SERVER_LOCAL_VAR_H__

#include <iostream>
#include <string>
#include <vector>
#include <map>
namespace http
{
// 方便 so 调用  target so file call server var

struct server_loaclvar
{
    std::string server_path;
    std::string temp_path;
    std::string control_so_path;
    std::string view_so_path;
    std::string log_path;
    bool http2_enable        = true;
    bool debug_enable        = false;
    bool deamon_enable       = true;
    bool show_visitinfo      = false;
    bool is_alias_uploadpath = false;
    bool is_alias_urlpath    = false;
    bool rate_limit_status   = false;
    // 缺配置键时默认开启（见 serverconfig.cpp）：仅控制压缩结果是否落盘（L2），
    // 关闭时仍会进程内压缩 br/gzip 发送；压缩发送总开关是 server.h 的 send_compress_enable
    bool static_file_compress_cache = true;

    unsigned char session_type      = 0;
    std::string reboot_password;
    std::string www_path;
    std::string config_path;
    std::map<std::string, std::map<std::string, std::string>> map_value;
    std::map<std::string, std::string> map_kv;
};
server_loaclvar &get_server_global_var();
unsigned int get_server_siteinfo_index(const std::string &);
std::vector<server_loaclvar> &get_server_siteinfo_var();
}//namespace http
#endif
