# otelnet_proxy: a Telnet proxy that shows the traffic (otelnet_proxy.c), on the socket port.
# Added by the top-level CMakeLists.txt when OTELNET_BUILD_TOOLS is on.

add_executable(otelnet_proxy ${CMAKE_CURRENT_LIST_DIR}/otelnet_proxy.c
                             ${CMAKE_CURRENT_LIST_DIR}/otelnet_trace.c)
target_link_libraries(otelnet_proxy PRIVATE otelnet_socket)
set_target_properties(otelnet_proxy PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON
                                               C_EXTENSIONS OFF)
if(MSVC)
  target_compile_options(otelnet_proxy PRIVATE /W4 /WX)
else()
  target_compile_options(otelnet_proxy PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                               -Wundef -Wstrict-prototypes -Wmissing-prototypes
                                               -Werror)
endif()
