# ESP-IDF component `otelnet` (a project adds this folder through EXTRA_COMPONENT_DIRS): the
# protocol and the socket port (ports/socket), which runs on ESP-IDF's lwIP sockets. The
# component is this folder, named after it, which holds only this file: ESP-IDF counts every
# file under a component's folder as the component's, so the other ports, the tests and the
# examples stay out of it.
include(${CMAKE_CURRENT_LIST_DIR}/../../../cmake/otelnet_sources.cmake)
list(TRANSFORM OTELNET_SOURCE_FILES PREPEND "../../../src/" OUTPUT_VARIABLE otelnet_srcs)

idf_component_register(SRCS ${otelnet_srcs}
                            "../../socket/otelnet_socket.c"
                       INCLUDE_DIRS "../../../src" "../../socket"
                       # sockets, getaddrinfo(); poll() goes through the VFS's select()
                       REQUIRES lwip
                       PRIV_REQUIRES vfs)
