@echo off
setlocal
if not exist build\h2bench mkdir build\h2bench
cl /nologo /O2 /std:c++20 /utf-8 /EHsc /bigobj /MD /D_WIN32_WINNT=0x0601 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Ibuild\h2deps\asio /Ivendor\httpserver\include tests\h2_experiments\compare.cpp vendor\httpserver\src\http2_frame.cpp vendor\httpserver\src\http2_huffman.cpp /Fobuild\h2bench\ /Febuild\h2bench\compare.exe /link ws2_32.lib || exit /b 1
build\h2bench\compare.exe
