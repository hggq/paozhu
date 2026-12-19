# client_context also services MQTT, FastCGI and WebSocket clients. Reuse
# the framework objects so their full server dependencies resolve as well.
add_executable(http2_client_driver driver.cpp
  "$<FILTER:$<TARGET_OBJECTS:paozhu>,EXCLUDE,main_(dev|daemon|docker)[.]cpp[.]>")
add_dependencies(http2_client_driver paozhu)
target_compile_definitions(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,COMPILE_DEFINITIONS>)
target_include_directories(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,INCLUDE_DIRECTORIES>)
target_link_libraries(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,LINK_LIBRARIES>)
target_compile_options(http2_client_driver PRIVATE $<TARGET_PROPERTY:paozhu,COMPILE_OPTIONS>)
