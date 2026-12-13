# OpenTelnet's Pico W examples, added by the top-level CMakeLists.txt when PICO_BOARD is set
# (CMakePresets.json: pico-w, pico2-w): the server, the client and the COM-PORT bridge, in
# one build. Each example's folder is also a project of its own (the Pico VS Code extension
# opens one folder per project).

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

# OpenTelnet: the protocol and the Pico W port (ports/pico_w).
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../ports/pico_w otelnet)

foreach(example server client comport_bridge)
  add_subdirectory(${example})
endforeach()
