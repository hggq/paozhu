add_rules("mode.debug", "mode.release")
-- add_defines("release")
if is_mode("release") then
else
    add_defines("DEBUG")
end
set_languages("c++20")
set_encodings("utf-8")

if is_plat("windows") then 
    add_defines("WIN32")
    add_defines("_WIN32_WINDOWS")
    add_defines("WIN32_LEAN_AND_MEAN")
    -- 与 CMakeLists.txt 的 WIN32 分支同一口径：pzredis 同步路径用的 WSAPoll 要 Vista 以上的门限
    add_defines("_WIN32_WINNT=0x0601")
    -- server.cpp 等大 TU 超出 MSVC 默认 obj 节数上限（C1128），/bigobj 放宽
    add_cxflags("/bigobj")
    -- 全仓 fopen/localtime 等 CRT 名字按 POSIX 拼写用，压掉 C4996 建议改用 _s 系的告警
    add_defines("_CRT_SECURE_NO_WARNINGS")
    add_syslinks("advapi32")
    set_runtimes("MD")
    if is_mode("debug") then
        add_defines("_DISABLE_VECTOR_ANNOTATION")
        add_defines("_DISABLE_STRING_ANNOTATION")
    end
    add_syslinks("psapi")
end

if is_plat("mingw") then 
    add_defines("_WIN32_WINDOWS")
    add_defines("WIN32_LEAN_AND_MEAN")
    add_syslinks("psapi")
end
add_requires("openssl3")
add_requires("asio", "zlib", "brotli", "sqlite3")

add_includedirs(".")
add_includedirs("common")
add_includedirs("controller")
add_includedirs("vendor/httpcli")
add_includedirs("viewsrc/include")
add_includedirs("sockets")
add_includedirs("websockets")
add_includedirs("mqtt")
add_includedirs("vendor/httpserver/include")
add_includedirs("vendor/httpserver/include/utility")
add_includedirs("vendor/pzredis/include")
add_includedirs("orm")
add_includedirs("orm/include")
add_includedirs("orm/cms/include")
add_includedirs("models/cms/include")
add_includedirs("models/include")
add_includedirs("models")
add_includedirs("controller/include")
add_includedirs("controller/include/admin")
add_includedirs("controller/include/superadmin")
add_includedirs("controller/include/github")
add_includedirs("controller/include/oauth")
add_includedirs("controller/include/oauth_client")
add_includedirs("libs")
add_includedirs("libs/department")
add_includedirs("libs/img")
add_includedirs("libs/types")
add_includedirs("libs/ipdata")
add_includedirs("libs/markdown")
add_includedirs("libs/pinyin")
add_includedirs("libs/oauth")
add_includedirs("libs/github")
add_includedirs("libs/oauth_client")
add_includedirs("asio")

for _, dir in ipairs(os.dirs("$(buildir)/libs/**")) do
    add_includedirs(dir)
end

for _, dir in ipairs(os.dirs("$(buildir)/orm/**")) do
    add_includedirs(dir)
end

for _, dir in ipairs(os.dirs("$(buildir)/controller/**")) do
    add_includedirs(dir)
end

for _, dir in ipairs(os.dirs("$(buildir)/vendor/**")) do
    add_includedirs(dir)
end

for _, dir in ipairs(os.dirs("$(buildir)/orm/include")) do
    add_includedirs(dir)
end

for _, dir in ipairs(os.dirs("$(buildir)/models/**")) do
    add_includedirs(dir)
end

target("paozhu_pre")
    set_kind("binary")
    add_files("vendor/httpcli/autopickmethod.cpp")
    add_files("vendor/httpserver/src/md5.cpp")

target("paozhu")
    if is_mode("debug") then
        set_policy("build.sanitizer.address", true)
    end
    set_kind("binary")
    add_deps("paozhu_pre")
    add_packages("asio")
    add_packages("openssl3")
    add_packages("zlib")
    add_packages("brotli")
    add_packages("sqlite3")
    add_defines("ENABLE_SQLITE")
    add_defines("ENABLE_REDIS")
    -- 打开下面一行才启用 FastCGI/PHP 支持（对应 CMake 的 -DENABLE_FASTCGI=ON），默认关
    -- Enable FastCGI/PHP support by uncommenting (matches CMake -DENABLE_FASTCGI=ON), off by default
    -- add_defines("ENABLE_FASTCGI")
    add_files("models/**.cpp")
    add_files("orm/**.cpp")
    add_files("vendor/httpserver/**.cpp")
    add_files("vendor/pzredis/src/**.cpp")
-- 可以打开支持扩展模块
-- You can open the support extension module    
-- add_files("vendor/pzimage/src/**.cpp")
-- add_files("vendor/webpdf/src/**.cpp")
-- add_files("vendor/pzexcel/src/**.cpp")
    add_files("common/**.cpp")
    add_files("controller/src/**.cpp")
    add_files("viewsrc/view/**.cpp")
    add_files("libs/**.cpp")
    add_files("startup/main_dev.cpp")

    on_load(function (target)
        if is_plat("linux", "macosx") then
            target:add("links", "pthread")
        elseif is_plat("windows") then
            target:add("links", "ws2_32")
            if os.isdir("include") then
                target:add({includedirs = "./include"})
            end 
            if os.isdir("lib") then
                for _, linkdir in ipairs({"./lib"}) do
                    if os.isdir(linkdir) then
                        target:add("linkdirs", linkdir)
                    end
                end
            end 
        end
    end)


    after_build(function (target)
        if is_mode("debug") then
            cprint("${red}enable asan also need copy dll from VS install dir. \nsuch as from \"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Tools\\MSVC\\14.38.33130\\bin\\Hostx64\\x64\\clang_rt.asan_dynamic-x86_64.dll\"")
        end
    end)

target("paozhu_empty")
    set_kind("binary")
    add_files("vendor/httpcli/autoemptymethod.cpp")
    add_deps("paozhu_pre")

target("paozhu_cli")
    set_kind("binary")
    add_packages("openssl3")
    add_packages("asio")
    add_packages("sqlite3")
    add_defines("ENABLE_SQLITE")
    add_files("vendor/httpcli/http_cli.cpp")
    add_files("vendor/httpserver/src/mysql_conn.cpp")
    add_files("vendor/httpserver/src/orm_conn_pool.cpp")
    add_files("vendor/httpserver/src/orm_common.cpp")
    add_files("vendor/httpserver/src/wire_buffer_pool.cpp")
    add_files("vendor/httpserver/src/pg_wire_result.cpp")
    add_files("vendor/httpserver/src/pg_prepared_cache.cpp")
    add_files("vendor/httpserver/src/pg_wire_collect.cpp")
    add_files("vendor/httpserver/src/pg_conn.cpp")
    add_files("vendor/httpserver/src/clientdatacache.cpp")
    add_files("vendor/httpserver/src/sqlite_conn.cpp")
    add_files("vendor/httpserver/src/sqlite_conn_stub.cpp")
    add_files("vendor/httpserver/src/parse_ini.cpp")
    add_files("vendor/httpserver/src/request.cpp")

    on_load(function (target)
        if is_plat("windows") then
            target:add("links", "ws2_32")
            if os.isdir("include") then
                target:add({includedirs = "./include"})
            end    
            if os.isdir("lib") then
                for _, linkdir in ipairs({"./lib"}) do
                    if os.isdir(linkdir) then
                        target:add("linkdirs", linkdir)
                    end
                end
            end 
        end
    end)