# OpenTelnet's desktop examples (POSIX sockets, Winsock), added by the top-level CMakeLists.txt
# when OTELNET_BUILD_EXAMPLES is on: the server, the multi-session server and the console
# client, on the socket port, with the examples' common code (examples/common).

set(OTELNET_EXAMPLES_COMMON ${CMAKE_CURRENT_LIST_DIR}/../common)

add_library(otelnet_example_common STATIC
  ${OTELNET_EXAMPLES_COMMON}/example_log.c
  ${OTELNET_EXAMPLES_COMMON}/example_comport.c
  ${OTELNET_EXAMPLES_COMMON}/example_session.c
  ${OTELNET_EXAMPLES_COMMON}/example_client.c
  ${OTELNET_EXAMPLES_COMMON}/example_bridge.c
  ${CMAKE_CURRENT_LIST_DIR}/example_desktop.c
)
target_include_directories(otelnet_example_common PUBLIC ${OTELNET_EXAMPLES_COMMON}
                                                         ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(otelnet_example_common PUBLIC otelnet otelnet_socket)

set(OTELNET_EXAMPLE_TARGETS otelnet_example_common)
foreach(example server multi_server client)
  add_executable(otelnet_example_${example} ${CMAKE_CURRENT_LIST_DIR}/${example}/${example}.c)
  target_link_libraries(otelnet_example_${example} PRIVATE otelnet_example_common)
  list(APPEND OTELNET_EXAMPLE_TARGETS otelnet_example_${example})
endforeach()

foreach(target ${OTELNET_EXAMPLE_TARGETS})
  set_target_properties(${target} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MSVC)
    # snprintf() and getenv() are what the examples mean to use
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${target} PRIVATE /W4 /WX)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                             -Wundef -Wstrict-prototypes -Wmissing-prototypes
                                             -Werror)
  endif()
endforeach()
