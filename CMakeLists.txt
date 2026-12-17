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
option(OTELNET_BUILD_TOOLS "Build OpenTelnet's tools (otelnet_proxy)" ${OTELNET_TOP_LEVEL})
option(OTELNET_INSTALL "Install OpenTelnet: libraries, headers, CMake package, pkg-config, tools"
       ${OTELNET_TOP_LEVEL})

option(OTELNET_SANITIZE
       "Build everything with AddressSanitizer and UndefinedBehaviorSanitizer (GCC, Clang)" OFF)
option(OTELNET_FUZZ
       "Also build the decoder's libFuzzer target, otelnet_fuzz_decoder (Clang; sanitizers on)"
       OFF)

include(GNUInstallDirs)

# ---------------------------------------------------------------------------------------
#  Sanitizers (CMakePresets.json: sanitize, fuzz): every target, the libraries included,
#  with AddressSanitizer and UndefinedBehaviorSanitizer; a finding stops the program, so the
#  test that met it fails. OTELNET_FUZZ adds libFuzzer's coverage to every target, and builds
#  otelnet_fuzz_decoder, which alone links libFuzzer's main.
# ---------------------------------------------------------------------------------------
if(OTELNET_SANITIZE OR OTELNET_FUZZ)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "OTELNET_SANITIZE and OTELNET_FUZZ need GCC or Clang: the sanitize "
                        "and fuzz presets, on Linux, macOS or WSL")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                      -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
if(OTELNET_FUZZ)
  if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "OTELNET_FUZZ needs Clang, for libFuzzer (Apple's Clang has none): "
                        "the fuzz preset, on Linux or WSL")
  endif()
  add_compile_options(-fsanitize=fuzzer-no-link)
endif()

# ---------------------------------------------------------------------------------------
#  The version file is the one place to change the version: scripts/gen_version_header.py
#  writes it into src/otelnet_version.h, library.properties, library.json and the Python
#  package. They are tracked, for the builds that run no Python (ESP-IDF, the Pico SDK,
#  Arduino); OpenTelnet's own build rewrites them when the version file changes. A project
#  that adds OpenTelnet leaves its files alone.
# ---------------------------------------------------------------------------------------
if(OTELNET_TOP_LEVEL)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_custom_command(
      OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/src/otelnet_version.h
      BYPRODUCTS ${CMAKE_CURRENT_SOURCE_DIR}/library.properties
                 ${CMAKE_CURRENT_SOURCE_DIR}/library.json
                 ${CMAKE_CURRENT_SOURCE_DIR}/python/otelnet/__init__.py
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_version_header.py
      MAIN_DEPENDENCY ${CMAKE_CURRENT_SOURCE_DIR}/version
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_version_header.py
      COMMENT "Writing the version into its places (scripts/gen_version_header.py)")
    add_custom_target(otelnet_version DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/otelnet_version.h)
  else()
    message(STATUS "No Python: the version's places stay as they are (src/otelnet_version.h)")
  endif()
endif()

# ---------------------------------------------------------------------------------------
#  otelnet: the protocol (no I/O). Always static: there is no DLL export macro, so it is
#  only ever linked into the program.
# ---------------------------------------------------------------------------------------
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/otelnet_sources.cmake)
list(TRANSFORM OTELNET_SOURCE_FILES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/src/
     OUTPUT_VARIABLE OTELNET_SOURCES)

add_library(otelnet STATIC ${OTELNET_SOURCES})
if(TARGET otelnet_version)
  add_dependencies(otelnet otelnet_version)
endif()
target_include_directories(otelnet PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
                                          $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/otelnet>)
set_target_properties(otelnet PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)

# ---------------------------------------------------------------------------------------
#  otelnet_socket: the socket port (POSIX sockets, Winsock), static like otelnet. It links
#  Winsock itself, so a project that adds OpenTelnet needs nothing more.
# ---------------------------------------------------------------------------------------
add_library(otelnet_socket STATIC ports/socket/otelnet_socket.c)
target_include_directories(otelnet_socket
                           PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/ports/socket>
                                  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/otelnet>)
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

  foreach(test test_otelnet_core test_otelnet_vectors test_otelnet_socket test_otelnet_trace)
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
  # otelnet_proxy's decoder, whatever OTELNET_BUILD_TOOLS says
  target_sources(test_otelnet_trace PRIVATE tools/proxy/otelnet_trace.c)
  target_include_directories(test_otelnet_trace PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tools/proxy)

  # The decoder's fuzz target (tests/fuzz). Its seeds come from the vectors: a header for
  # test_otelnet_fuzz, which replays them and random inputs through the target on every build
  # and compiler, and a folder of files for libFuzzer.
  set(OTELNET_FUZZ_SEEDS_H ${CMAKE_CURRENT_BINARY_DIR}/generated/otelnet_fuzz_seeds.h)
  set(OTELNET_FUZZ_CORPUS ${CMAKE_CURRENT_BINARY_DIR}/fuzz-corpus)
  add_custom_command(
    OUTPUT ${OTELNET_FUZZ_SEEDS_H}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/gen_seeds.py
            ${OTELNET_FUZZ_SEEDS_H} ${OTELNET_FUZZ_CORPUS} ${OTELNET_VECTORS}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/gen_seeds.py ${OTELNET_VECTORS}
    COMMENT "Generating the fuzz target's seeds")
  add_custom_target(otelnet_fuzz_seeds DEPENDS ${OTELNET_FUZZ_SEEDS_H})

  add_executable(test_otelnet_fuzz tests/fuzz/fuzz_decoder.c tests/fuzz/fuzz_replay.c
                                   ${OTELNET_FUZZ_SEEDS_H})
  target_link_libraries(test_otelnet_fuzz PRIVATE otelnet)
  target_include_directories(test_otelnet_fuzz PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  set_target_properties(test_otelnet_fuzz PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
  if(MSVC)
    target_compile_options(test_otelnet_fuzz PRIVATE /W4 /WX)
  else()
    target_compile_options(test_otelnet_fuzz PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME test_otelnet_fuzz COMMAND test_otelnet_fuzz)

  if(OTELNET_FUZZ)
    # libFuzzer: ./otelnet_fuzz_decoder -max_total_time=60 <new inputs> fuzz-corpus
    add_executable(otelnet_fuzz_decoder tests/fuzz/fuzz_decoder.c)
    target_link_libraries(otelnet_fuzz_decoder PRIVATE otelnet)
    target_compile_options(otelnet_fuzz_decoder PRIVATE -fsanitize=fuzzer)
    target_link_options(otelnet_fuzz_decoder PRIVATE -fsanitize=fuzzer)
    set_target_properties(otelnet_fuzz_decoder PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
    add_dependencies(otelnet_fuzz_decoder otelnet_fuzz_seeds)
  endif()
elseif(OTELNET_FUZZ)
  message(FATAL_ERROR "OTELNET_FUZZ needs OTELNET_BUILD_TESTS: the seeds come from the vectors")
endif()

# ---------------------------------------------------------------------------------------
#  Tools: otelnet_proxy, a Telnet proxy that shows the traffic
# ---------------------------------------------------------------------------------------
if(OTELNET_BUILD_TOOLS)
  add_subdirectory(tools/proxy)
endif()

# ---------------------------------------------------------------------------------------
#  Examples (desktop; the ESP-IDF and Pico W ones are the platform builds above)
# ---------------------------------------------------------------------------------------
if(OTELNET_BUILD_EXAMPLES)
  add_subdirectory(examples/desktop)
endif()

# ---------------------------------------------------------------------------------------
#  Install: the two libraries and their headers, a CMake package (find_package(OpenTelnet):
#  OpenTelnet::otelnet, OpenTelnet::otelnet_socket), pkg-config files (otelnet,
#  otelnet-socket) and the tools. The headers go in <includedir>/otelnet, which the package
#  and the pkg-config files both name, so a program includes "otelnet.h" there as it does in
#  a build that adds OpenTelnet's folder.
# ---------------------------------------------------------------------------------------
if(OTELNET_INSTALL)
  include(CMakePackageConfigHelpers)
  set(OTELNET_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/OpenTelnet)

  list(TRANSFORM OTELNET_HEADER_FILES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/src/
       OUTPUT_VARIABLE OTELNET_HEADERS)
  install(TARGETS otelnet otelnet_socket EXPORT OpenTelnetTargets
          ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
  install(FILES ${OTELNET_HEADERS} ${CMAKE_CURRENT_SOURCE_DIR}/ports/socket/otelnet_socket.h
          DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/otelnet)
  install(EXPORT OpenTelnetTargets NAMESPACE OpenTelnet:: DESTINATION ${OTELNET_CMAKE_DIR})

  # Before 1.0 a new minor version may change the API; from 1.0, only a new major version
  if(PROJECT_VERSION_MAJOR EQUAL 0)
    set(OTELNET_COMPATIBILITY SameMinorVersion)
  else()
    set(OTELNET_COMPATIBILITY SameMajorVersion)
  endif()
  configure_package_config_file(cmake/OpenTelnetConfig.cmake.in
                                ${CMAKE_CURRENT_BINARY_DIR}/OpenTelnetConfig.cmake
                                INSTALL_DESTINATION ${OTELNET_CMAKE_DIR})
  write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/OpenTelnetConfigVersion.cmake
                                   VERSION ${PROJECT_VERSION}
                                   COMPATIBILITY ${OTELNET_COMPATIBILITY})
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/OpenTelnetConfig.cmake
                ${CMAKE_CURRENT_BINARY_DIR}/OpenTelnetConfigVersion.cmake
          DESTINATION ${OTELNET_CMAKE_DIR})

  # pkg-config: with relative install folders (the usual), the prefix is found from where the
  # .pc file is (${pcfiledir}), so the files stay right wherever the install goes
  # (cmake --install --prefix, a package's staging folder).
  if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}" OR IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(OTELNET_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
    set(OTELNET_PC_LIBDIR "${CMAKE_INSTALL_FULL_LIBDIR}")
    set(OTELNET_PC_INCLUDEDIR "${CMAKE_INSTALL_FULL_INCLUDEDIR}")
  else()
    file(RELATIVE_PATH OTELNET_PC_UP /prefix/${CMAKE_INSTALL_LIBDIR}/pkgconfig /prefix)
    string(REGEX REPLACE "/$" "" OTELNET_PC_UP "${OTELNET_PC_UP}")
    set(OTELNET_PC_PREFIX "\${pcfiledir}/${OTELNET_PC_UP}")
    set(OTELNET_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
    set(OTELNET_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
  endif()
  if(WIN32)
    set(OTELNET_PC_SOCKET_LIBS " -lws2_32")
  else()
    set(OTELNET_PC_SOCKET_LIBS "")
  endif()
  configure_file(cmake/otelnet.pc.in ${CMAKE_CURRENT_BINARY_DIR}/otelnet.pc @ONLY)
  configure_file(cmake/otelnet-socket.pc.in ${CMAKE_CURRENT_BINARY_DIR}/otelnet-socket.pc @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/otelnet.pc ${CMAKE_CURRENT_BINARY_DIR}/otelnet-socket.pc
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

  if(OTELNET_BUILD_TOOLS)
    install(TARGETS otelnet_proxy RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
endif()
