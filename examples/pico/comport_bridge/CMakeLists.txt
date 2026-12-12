# OpenTelnet's Pico W example: comport_bridge. Configure with the Pico SDK (PICO_SDK_PATH), for the
# Pico W or, with -DPICO_BOARD=pico2_w, the Pico 2 W.
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# A board with WiFi: pico_w (Pico W) or pico2_w (Pico 2 W).
set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in the Raspberry Pi Pico SDK (must be before project)
include(${CMAKE_CURRENT_LIST_DIR}/../common/pico_sdk_import.cmake)

project(otelnet_comport_bridge C CXX ASM)

pico_sdk_init()

# OpenTelnet: the protocol and the Pico W port (ports/pico_w).
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../../ports/pico_w otelnet)

# What the examples share (examples/common) and what the Pico examples share (lwipopts.h).
set(COMMON ${CMAKE_CURRENT_LIST_DIR}/../../common)
set(PICO_COMMON ${CMAKE_CURRENT_LIST_DIR}/../common)

add_executable(otelnet_comport_bridge
  main.c
  ${PICO_COMMON}/example_pico.c
  ${COMMON}/example_log.c
  ${COMMON}/example_comport.c
  ${COMMON}/example_bridge.c
)

# wifi_credentials.h, lwipopts.h, the shared code
target_include_directories(otelnet_comport_bridge PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${PICO_COMMON}
  ${COMMON}
)

target_link_libraries(otelnet_comport_bridge pico_stdlib pico_cyw43_arch_lwip_threadsafe_background
                      otelnet_pico_w hardware_uart)

# The console is the USB serial port.
pico_enable_stdio_usb(otelnet_comport_bridge 1)
pico_enable_stdio_uart(otelnet_comport_bridge 0)

target_compile_options(otelnet_comport_bridge PRIVATE -Wall -Wextra)

pico_add_extra_outputs(otelnet_comport_bridge)
