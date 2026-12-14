# Only client-side dependencies. The timeout scanner also references the
# framework's other outgoing connection types.
set(client_sources
  httpclient http2_pool http2_connection http2_wire http2_frame http2_huffman http2_define
  client_context http_mqtt_client http_rpcclient http_socket_client http_websocket_client
  send_email async_send_email fastcgi mqtt_frame ws_wire ws_parser ws_handshake
  atomic_count atomic_guard base64 cookie datetime debug_log file_get_content func
  gzip https_brotli md5 mime request str_fun unicode urlcode)
list(TRANSFORM client_sources PREPEND "${CMAKE_SOURCE_DIR}/vendor/httpserver/src/")
list(TRANSFORM client_sources APPEND ".cpp")
add_executable(http2_client_driver driver.cpp ${client_sources})
target_compile_definitions(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,COMPILE_DEFINITIONS>)
target_include_directories(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,INCLUDE_DIRECTORIES>)
target_link_libraries(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,LINK_LIBRARIES>)
if(MSVC)
  target_compile_options(http2_client_driver PRIVATE /Gy /bigobj /utf-8)
  target_link_options(http2_client_driver PRIVATE /OPT:REF)
elseif(APPLE)
  target_link_options(http2_client_driver PRIVATE -Wl,-dead_strip)
else()
  target_compile_options(http2_client_driver PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(http2_client_driver PRIVATE -Wl,--gc-sections)
endif()
