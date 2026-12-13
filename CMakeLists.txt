cmake_minimum_required(VERSION 3.14)

# MSVC: no default /W3 in CMAKE_C_FLAGS (CMake 3.15+), so the targets' /W4 stands alone
if(POLICY CMP0092)
  cmake_policy(SET CMP0092 NEW)
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version" OTELNET_VERSION)
string(STRIP "${OTELNET_VERSION}" OTELNET_VERSION)

# ---------------------------------------------------------------------------------------
#  The platform. OpenTelnet's own project builds for one of three (CMakePresets.json names
#  each build):
#   - ESP-IDF, when ESP_PLATFORM is set (idf.py and the ESP-IDF VS Code extension set it):
#     the ESP-IDF example OTELNET_EXAMPLE, as its folder (examples/esp-idf/<example>) builds
#     it. An ESP-IDF project is one application, so it is one example per build.
#   - The Pico SDK, when PICO_BOARD is set (pico_w, pico2_w): the Pico W examples.
#   - Otherwise the host: the libraries, the tests and the desktop examples.
#  A project that adds OpenTelnet with add_subdirectory() gets the libraries, whatever it
#  builds for.
# ---------------------------------------------------------------------------------------
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  if(ESP_PLATFORM)
    cmake_minimum_required(VERSION 3.22)
    # No default: a build of another kind (desktop, Pico) that ESP-IDF's tools run stops here
    # instead of turning into an ESP-IDF build of some example.
    set(OTELNET_ESP_IDF_EXAMPLES server client comport_bridge)
    set(OTELNET_EXAMPLE "" CACHE STRING "The ESP-IDF example to build")
    set_property(CACHE OTELNET_EXAMPLE PROPERTY STRINGS ${OTELNET_ESP_IDF_EXAMPLES})
    if(NOT OTELNET_EXAMPLE IN_LIST OTELNET_ESP_IDF_EXAMPLES)
      message(FATAL_ERROR "OTELNET_EXAMPLE is \"${OTELNET_EXAMPLE}\": an ESP-IDF build of "
                          "OpenTelnet's folder is one of its ESP-IDF examples, chosen by its "
                          "preset (idf.py --preset esp-idf-server, esp-idf-client or "
                          "esp-idf-comport-bridge; in the ESP-IDF extension, ESP-IDF: Select "
                          "Project Configuration). ${CMAKE_BINARY_DIR} is now an ESP-IDF "
                          "build directory: if it is meant for another platform, delete it.")
    endif()
    if(NOT DEFINED ENV{IDF_PATH})
      message(FATAL_ERROR "IDF_PATH is not set: build the ESP-IDF examples in ESP-IDF's "
                          "environment (idf.py, the ESP-IDF extension, or a shell that ran "
                          "ESP-IDF's export script)")
    endif()
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
    # OpenTelnet's component, and the example's main component
    set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/ports/esp_idf/otelnet
                             ${CMAKE_CURRENT_SOURCE_DIR}/examples/esp-idf/${OTELNET_EXAMPLE}/main)
    # "Trim" the build: main, and what it needs.
    idf_build_set_property(MINIMAL_BUILD ON)
    project(otelnet_${OTELNET_EXAMPLE})
    return()
  elseif(PICO_BOARD)
    # The Pico SDK of PICO_SDK_PATH (the environment's or -D), or else the SDK, toolchain and
    # picotool the Pico VS Code extension installs. Chosen at the first configure and kept,
    # since the SDK caches PICO_SDK_PATH itself.
    if(NOT DEFINED CACHE{OTELNET_PICO_VSCODE_SDK})
      if(PICO_SDK_PATH OR DEFINED ENV{PICO_SDK_PATH})
        set(OTELNET_PICO_VSCODE_SDK_DEFAULT OFF)
      else()
        set(OTELNET_PICO_VSCODE_SDK_DEFAULT ON)
      endif()
      set(OTELNET_PICO_VSCODE_SDK ${OTELNET_PICO_VSCODE_SDK_DEFAULT} CACHE BOOL
          "Build with the Pico SDK, toolchain and picotool of the Raspberry Pi Pico VS Code extension")
    endif()
    if(OTELNET_PICO_VSCODE_SDK)
      include(${CMAKE_CURRENT_SOURCE_DIR}/examples/pico/common/pico_vscode.cmake)
    endif()
    # Pull in the Raspberry Pi Pico SDK (must be before project)
    include(${CMAKE_CURRENT_SOURCE_DIR}/examples/pico/common/pico_sdk_import.cmake)
    project(OpenTelnet VERSION ${OTELNET_VERSION} LANGUAGES C CXX ASM)
    add_subdirectory(examples/pico)
    return()
  endif()
endif()

project(OpenTelnet VERSION ${OTELNET_VERSION} LANGUAGES C)

# Tests and examples only when OpenTelnet is the project being built: a project that adds it
# with add_subdirectory() gets the libraries and nothing else.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(OTELNET_TOP_LEVEL ON)
else()
  set(OTELNET_TOP_LEVEL OFF)
endif()

option(OTELNET_BUILD_TESTS "Build OpenTelnet's tests" ${OTELNET_TOP_LEVEL})
option(OTELNET_BUILD_EXAMPLES "Build OpenTelnet's desktop examples" ${OTELNET_TOP_LEVEL})

# ---------------------------------------------------------------------------------------
#  otelnet: the protocol (no I/O). Always static: there is no DLL export macro, so it is
#  only ever linked into the program.
# ---------------------------------------------------------------------------------------
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/otelnet_sources.cmake)
list(TRANSFORM OTELNET_SOURCE_FILES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/src/
     OUTPUT_VARIABLE OTELNET_SOURCES)

add_library(otelnet STATIC ${OTELNET_SOURCES})
target_include_directories(otelnet PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(otelnet PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)

# ---------------------------------------------------------------------------------------
#  otelnet_socket: the socket port (POSIX sockets, Winsock), static like otelnet. It links
#  Winsock itself, so a project that adds OpenTelnet needs nothing more.
# ---------------------------------------------------------------------------------------
add_library(otelnet_socket STATIC ports/socket/otelnet_socket.c)
target_include_directories(otelnet_socket PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ports/socket)
target_link_libraries(otelnet_socket PUBLIC otelnet)
if(WIN32)
  target_link_libraries(otelnet_socket PUBLIC ws2_32)
endif()
set_target_properties(otelnet_socket PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON
                                                C_EXTENSIONS OFF)

if(OTELNET_TOP_LEVEL)
  foreach(lib otelnet otelnet_socket)
    if(MSVC)
      target_compile_options(${lib} PRIVATE /W4 /WX)
    else()
      target_compile_options(${lib} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                            -Wundef -Wstrict-prototypes -Wmissing-prototypes
                                            -Werror)
    endif()
  endforeach()
endif()

# ---------------------------------------------------------------------------------------
#  Tests
# ---------------------------------------------------------------------------------------
if(OTELNET_BUILD_TESTS)
  enable_testing()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)

  # The shared vectors (tests/vectors/*.json) as a C header, made by tests/gen_vectors.py
  file(GLOB OTELNET_VECTORS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/*.json)
  set(OTELNET_VECTORS_H ${CMAKE_CURRENT_BINARY_DIR}/generated/otelnet_vectors.h)
  add_custom_command(
    OUTPUT ${OTELNET_VECTORS_H}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gen_vectors.py
            ${OTELNET_VECTORS_H} ${OTELNET_VECTORS}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/gen_vectors.py ${OTELNET_VECTORS}
    COMMENT "Generating otelnet_vectors.h")

  foreach(test test_otelnet_core test_otelnet_vectors test_otelnet_socket)
    add_executable(${test} tests/${test}.c tests/harness.c)
    target_link_libraries(${test} PRIVATE otelnet otelnet_socket)
    target_include_directories(${test} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    set_target_properties(${test} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
    if(MSVC)
      target_compile_options(${test} PRIVATE /W4 /WX)
    else()
      target_compile_options(${test} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
  target_sources(test_otelnet_vectors PRIVATE ${OTELNET_VECTORS_H})
  target_include_directories(test_otelnet_vectors PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
endif()

# ---------------------------------------------------------------------------------------
#  Examples (desktop; the ESP-IDF and Pico W ones are the platform builds above)
# ---------------------------------------------------------------------------------------
if(OTELNET_BUILD_EXAMPLES)
  add_subdirectory(examples/desktop)
endif()
