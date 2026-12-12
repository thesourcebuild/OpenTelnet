cmake_minimum_required(VERSION 3.14)

# MSVC: no default /W3 in CMAKE_C_FLAGS (CMake 3.15+), so the targets' /W4 stands alone
if(POLICY CMP0092)
  cmake_policy(SET CMP0092 NEW)
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/version" OTELNET_VERSION)
string(STRIP "${OTELNET_VERSION}" OTELNET_VERSION)
project(OpenTelnet VERSION ${OTELNET_VERSION} LANGUAGES C)

# Tests, examples and install rules only when OpenTelnet is the project being built: a
# project that adds it with add_subdirectory() gets the libraries and nothing else.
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
#  Examples (desktop; the embedded ones have their own projects under examples/)
# ---------------------------------------------------------------------------------------
if(OTELNET_BUILD_EXAMPLES)
  add_subdirectory(examples/desktop)
endif()
