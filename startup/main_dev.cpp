#include <string>
#include <iostream>
#include <filesystem>
#include "server.h"
#include "serverconfig.h"
// paozhu-rbac:begin
#include "rbac/route_guard.h"
// paozhu-rbac:end

int main(int argc, char *argv[])
{
    try
    {
        http::httpserver &httpmy = http::get_server_app();
        std::string argv_str;
        if (argc > 1)
        {
            //server.conf filepath or confpath
            argv_str.append(argv[1]);

            // run() 内部的探测链从 cwd 的 conf/ 开始，配合 SO_REUSEPORT 会在项目根
            // 传别的 conf 时静默读回本树配置并与现网进程共享端口。显式传了 argv[1]
            // 就只用 argv[1]：解析成具体的 server.conf 后预置给配置单例，解析失败直接
            // 报错退出，不回落探测链；未传参数时仍走原有的 cwd 探测（初学者流程不变）。
            std::filesystem::path cand(argv[1]);
            if (std::filesystem::is_directory(cand))
            {
                std::filesystem::path sub = cand / "conf" / "server.conf";
                if (!std::filesystem::is_regular_file(sub))
                {
                    sub = cand / "server.conf";
                }
                if (std::filesystem::is_regular_file(sub))
                {
                    cand = sub;
                }
            }
            if (!std::filesystem::is_regular_file(cand))
            {
                std::cerr << "paozhu: server.conf not found from argv[1]: " << argv[1] << "\n";
                return 1;
            }
            http::getserversysconfig().configfile = cand.string();
        }
        // paozhu-rbac:begin
        // 只装钩子，不查库：钩子未装时带 maskcode 的路由按 403 拒绝，装了以后
        // 权限表不可读也在第一个请求上 fail-closed，不需要在这里拦启动。
        http::rbac::install_route_guard();
        // paozhu-rbac:end
        httpmy.run(argv_str);
        // run() 找不到 server.conf 只打一行日志就返回，退出码照旧是 0——
        // "根本没起来"和"跑完收工"在 shell 里看起来一模一样，所以在这里补一个非零出口。
        if (http::getserversysconfig().configfile.empty())
        {
            std::cerr << "paozhu: server.conf not found; pass its full path or a conf directory as argv[1]\n";
            return 1;
        }
    }
    catch (std::exception &e)
    {
        std::printf("Exception: %s\n", e.what());
        return 1;
    }
    return 0;
}
