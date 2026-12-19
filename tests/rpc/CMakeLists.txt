cmake_minimum_required(VERSION 3.21)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "Use a separate build directory (-B build/...).")
endif()
if(NOT IS_ABSOLUTE "${PAOZHU_ROOT}")
  message(FATAL_ERROR "Set -DPAOZHU_ROOT to the absolute path of a prepared RPC source tree.")
endif()
file(REAL_PATH "${PAOZHU_ROOT}" root)
file(REAL_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../.." checkout)
if(root STREQUAL checkout OR NOT EXISTS "${root}/mini_project.sh.bak" OR
   NOT EXISTS "${root}/controller/src/test_rpc_handle.cpp" OR NOT EXISTS "${root}/asio/asio.hpp")
  message(FATAL_ERROR "Use prepare.py to create a separate, trimmed RPC source tree.")
endif()

project(paozhu_rpc LANGUAGES CXX)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
  message(FATAL_ERROR "Paozhu requires GCC 13 or newer for C++20 coroutines.")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_CONFIGURATION_TYPES Release)
elseif(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
elseif(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
  message(FATAL_ERROR "RPC comparisons require -DCMAKE_BUILD_TYPE=Release.")
endif()

if(MSVC)
  add_compile_options(/utf-8 /EHsc /bigobj)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()
if(WIN32)
  add_compile_definitions(WIN32 WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
  if(DEFINED ENV{CONDA_PREFIX})
    list(APPEND CMAKE_PREFIX_PATH "$ENV{CONDA_PREFIX}/Library")
  endif()
endif()
find_package(OpenSSL 3 REQUIRED)
find_package(ZLIB REQUIRED)
find_path(BROTLI_INCLUDE_DIR brotli/encode.h REQUIRED)
find_library(BROTLI_ENC brotlienc REQUIRED)
find_library(BROTLI_DEC brotlidec REQUIRED)
find_library(BROTLI_COMMON brotlicommon REQUIRED)

set(framework "${root}/vendor/httpserver")
add_executable(paozhu_pre "${root}/vendor/httpcli/autopickmethod.cpp" "${framework}/src/md5.cpp")
target_include_directories(paozhu_pre PRIVATE "${framework}/include")
# Keep both comparisons on the same measurement route, even after editing its source.
configure_file(rpc_bench_echo.cpp "${root}/controller/src/rpc_bench_echo.cpp" COPYONLY)
add_custom_target(paozhu_codegen
  COMMAND paozhu_pre "${root}"
  DEPENDS paozhu_pre
  WORKING_DIRECTORY "${root}"
  VERBATIM)

file(GLOB_RECURSE sources CONFIGURE_DEPENDS
  "${framework}/src/*.cpp" "${root}/common/*.cpp" "${root}/controller/src/*.cpp" "${root}/libs/*.cpp")
add_library(rpc_framework STATIC ${sources})
add_dependencies(rpc_framework paozhu_codegen)
target_compile_definitions(rpc_framework PUBLIC
  ASIO_STANDALONE ENABLE_WEBSOCKETS_CLIENT ENABLE_SOCKETS_CLIENT ENABLE_MQTT_CLIENT)
target_include_directories(rpc_framework PUBLIC
  "${root}/asio" "${framework}/include" "${framework}/include/utility" "${framework}/include/os"
  "${root}" "${root}/common" "${root}/controller" "${root}/controller/include"
  "${root}/viewsrc/include" "${root}/viewsrc" "${root}/orm" "${root}/models"
  "${root}/websockets" "${root}/sockets" "${root}/mqtt" "${root}/vendor/httpcli"
  "${root}/libs" "${BROTLI_INCLUDE_DIR}")
file(GLOB lib_dirs "${root}/libs/*")
foreach(dir IN LISTS lib_dirs)
  if(IS_DIRECTORY "${dir}")
    target_include_directories(rpc_framework PUBLIC "${dir}")
  endif()
endforeach()
target_precompile_headers(rpc_framework PRIVATE <utility> <asio.hpp> <asio/ssl.hpp>)
target_link_libraries(rpc_framework PUBLIC OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB
  "${BROTLI_ENC}" "${BROTLI_DEC}" "${BROTLI_COMMON}")
if(WIN32)
  target_link_libraries(rpc_framework PUBLIC ws2_32 psapi)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(rpc_framework PUBLIC Threads::Threads m ${CMAKE_DL_LIBS})
endif()

add_executable(rpc_server "${root}/startup/main_docker.cpp")
add_executable(rpc_bench bench.cpp prototype.cpp metrics.cpp)
add_executable(rpc_checks checks.cpp)
add_executable(rpc_views ../test_request_views.cpp)
foreach(target IN ITEMS rpc_server rpc_bench rpc_checks rpc_views)
  target_link_libraries(${target} PRIVATE rpc_framework)
endforeach()
