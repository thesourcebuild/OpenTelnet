# OpenTelnet's Pico W example: comport_bridge, for the Pico W or (PICO_BOARD pico2_w) the Pico 2 W.
# This folder is a project of its own: open it in the Raspberry Pi Pico VS Code extension, or
# configure it with the Pico SDK (PICO_SDK_PATH). OpenTelnet's project builds it too, with the
# other Pico W examples (CMakePresets.json: pico-w, pico2-w), and sets the SDK up for it then.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The Pico VS Code extension reads and rewrites the next lines, each from the start of its
# line: the SDK, toolchain and picotool it installs, and the board.
# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.0)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
# A board with WiFi: pico_w (Pico W) or pico2_w (Pico 2 W).
set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in the Raspberry Pi Pico SDK (must be before project)
include(${CMAKE_CURRENT_LIST_DIR}/../common/pico_sdk_import.cmake)

project(otelnet_comport_bridge C CXX ASM)

pico_sdk_init()

# OpenTelnet: the protocol and the Pico W port (ports/pico_w).
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../../ports/pico_w otelnet)

endif()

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

# lwIP polled from the main loop, or in the background (OTELNET_PICO_POLL)
include(${PICO_COMMON}/example_pico_arch.cmake)
target_link_libraries(otelnet_comport_bridge pico_stdlib ${EXAMPLE_PICO_ARCH} otelnet_pico_w hardware_uart)

# The console is the USB serial port.
pico_enable_stdio_usb(otelnet_comport_bridge 1)
pico_enable_stdio_uart(otelnet_comport_bridge 0)

target_compile_options(otelnet_comport_bridge PRIVATE -Wall -Wextra)

pico_add_extra_outputs(otelnet_comport_bridge)

# otelnet_comport_bridge_load: build it to load the program onto the board over USB and start it, as
# the Pico VS Code extension's Run does (picotool). The board is in BOOTSEL mode, or runs a
# program with USB stdio, such as these examples, which picotool -f restarts into BOOTSEL.
add_custom_target(otelnet_comport_bridge_load
  COMMAND picotool load $<TARGET_FILE:otelnet_comport_bridge> -fx
  COMMENT "Loading otelnet_comport_bridge onto the board"
  USES_TERMINAL)
add_dependencies(otelnet_comport_bridge_load otelnet_comport_bridge)
