# Pico SDK: the INTERFACE library otelnet_pico_w (the protocol and the Pico W port). In an
# application's CMakeLists.txt, after pico_sdk_init():
#
#   add_subdirectory(<path to OpenTelnet>/ports/pico_w otelnet)
#   target_link_libraries(my_app pico_stdlib pico_cyw43_arch_lwip_poll otelnet_pico_w)
#
# The application picks the cyw43 architecture library: pico_cyw43_arch_lwip_poll (lwIP runs
# when the main loop polls) or pico_cyw43_arch_lwip_threadsafe_background (lwIP runs in the
# background); its main loop calls OTELNET_PICO_POLL() on each pass, which suits both
# (otelnet_pico_w.h). It provides its lwipopts.h too (LWIP_DNS for connecting by name,
# LWIP_TCP_KEEPALIVE for the keepalive timing).
add_library(otelnet_pico_w INTERFACE)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/otelnet_sources.cmake)
list(TRANSFORM OTELNET_SOURCE_FILES PREPEND ${CMAKE_CURRENT_LIST_DIR}/../../src/
     OUTPUT_VARIABLE OTELNET_PICO_SOURCES)

target_sources(otelnet_pico_w INTERFACE
        ${OTELNET_PICO_SOURCES}
        ${CMAKE_CURRENT_LIST_DIR}/otelnet_pico_w.c
        )

target_include_directories(otelnet_pico_w INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/../../src
        ${CMAKE_CURRENT_LIST_DIR}
        )

# get_absolute_time(), sleep_ms()
target_link_libraries(otelnet_pico_w INTERFACE pico_time)
