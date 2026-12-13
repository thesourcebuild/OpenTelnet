# OpenTelnet's ESP-IDF example: comport_bridge (target esp32 unless set). Build it in this
# folder with idf.py build, or in OpenTelnet's folder with its preset in CMakePresets.json:
#   idf.py --preset esp-idf-comport-bridge build
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# OpenTelnet's component: the protocol and the socket port, on ESP-IDF's lwIP sockets.
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../../ports/esp_idf/otelnet)
# "Trim" the build: main, and what it needs.
idf_build_set_property(MINIMAL_BUILD ON)
project(otelnet_comport_bridge)
