#include "serverconfig.h"
#include <iostream>
#include <iomanip>

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    try
    {
        auto &config = http::getserversysconfig();
        config.init_path(argv[1]);
        std::cout << std::quoted(config.mainhost) << ' ' << std::quoted(config.wwwpath) << '\n';
        for (const auto &site : config.sitehostinfos)
        {
            std::cout << std::quoted(site.mainhost) << ' ' << config.get_hostindex(site.mainhost)
                      << ' ' << std::quoted(site.wwwpath) << ' ' << site.http2_enable
                      << ' ' << site.upload_max_size << ' ' << std::quoted(site.cors_domain)
                      << ' ' << std::quoted(site.cors_allow_origin("https://www.hggq.com"))
                      << ' ' << std::quoted(site.themes) << ' ' << std::quoted(site.themes_url)
                      << ' ' << std::quoted(site.certificate_file) << ' ' << std::quoted(site.privateKey_file)
                      << ' ' << site.cors_credentials << ' ' << site.is_acme << '\n';
        }
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
