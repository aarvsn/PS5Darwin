# PS5Darwin — CMake build.
#
# Host build + tests (what this environment can run) and the PS5 payload
# cross-build (ps5-payload-sdk toolchain, PROSPERO). The Makefile is the
# verified-in-this-environment path; this file mirrors it for the toolchains
# that require CMake (the SDK ships prospero.cmake).
cmake_minimum_required(VERSION 3.16)
project(ps5darwin VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(PS5DARWIN_BUILD_HOST "Host CLI + tests" ON)
option(PS5DARWIN_BUILD_TESTS "Unit tests" ON)

# PROSPERO is set by the ps5-payload-sdk toolchain; the PS5 target exists only
# under it (same discipline as PS5Droid: no silent fake builds).
if(DEFINED PROSPERO)
  set(PS5DARWIN_PS5 ON)
else()
  set(PS5DARWIN_PS5 OFF)
endif()

# The hostos shims are FIRST on every include path (the arm64 ucontext shape
# and the Linux syscall-number view the Darwin kernel is written against).
include_directories(BEFORE ${CMAKE_CURRENT_SOURCE_DIR}/src/hostos/shims)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/src)
add_compile_definitions(_GNU_SOURCE PS5DARWIN_VERSION="0.1.0")
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -fno-exceptions)
find_package(Threads REQUIRED)

# ---- portable sources (both builds) -----------------------------------------
file(GLOB PD_PLATFORM_SRCS CONFIGURE_DEPENDS src/platform/*.cpp)
file(GLOB PD_COMPAT_SRCS CONFIGURE_DEPENDS src/compat/*.cpp)
file(GLOB PD_KERNEL_SRCS CONFIGURE_DEPENDS src/kernel/*.cpp)
list(REMOVE_ITEM PD_KERNEL_SRCS ${CMAKE_CURRENT_SOURCE_DIR}/src/kernel/main.cpp)
# entry.S is arm64-only (hostos/entry.cpp replaces it on host-ISA builds); on
# an arm64 host build it would be compiled back in (not wired in v1).
list(REMOVE_ITEM PD_KERNEL_SRCS ${CMAKE_CURRENT_SOURCE_DIR}/src/kernel/entry.S)
file(GLOB PD_ISA_SRCS CONFIGURE_DEPENDS src/isa/*.cpp)
file(GLOB PD_HOSTOS_SRCS CONFIGURE_DEPENDS src/hostos/*.cpp)
set(PD_PORTABLE_SRCS ${PD_PLATFORM_SRCS} ${PD_COMPAT_SRCS} ${PD_KERNEL_SRCS}
                      ${PD_ISA_SRCS} ${PD_HOSTOS_SRCS} src/darwin/runtime.cpp)

add_library(ps5darwin_core STATIC ${PD_PORTABLE_SRCS})
target_link_libraries(ps5darwin_core PUBLIC Threads::Threads dl)

# ---- host CLI ----------------------------------------------------------------
if(PS5DARWIN_BUILD_HOST AND NOT PS5DARWIN_PS5)
  add_executable(ps5darwin-host src/app/main.cpp)
  target_link_libraries(ps5darwin-host PRIVATE ps5darwin_core)
endif()

# ---- tests --------------------------------------------------------------------
if(PS5DARWIN_BUILD_TESTS AND NOT PS5DARWIN_PS5)
  file(GLOB PD_TEST_SRCS CONFIGURE_DEPENDS tests/*.cpp)
  add_executable(ps5darwin-tests ${PD_TEST_SRCS})
  target_link_libraries(ps5darwin-tests PRIVATE ps5darwin_core)
  target_compile_definitions(ps5darwin-tests PRIVATE
    PS5DARWIN_BIN="$<TARGET_FILE:ps5darwin-host>"
    PS5DARWIN_DEMO="${CMAKE_BINARY_DIR}/demo")
  add_custom_target(ps5darwin_demo ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/demo
    COMMAND python3 tools/gen_demo_guest.py ${CMAKE_BINARY_DIR}/demo
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  add_dependencies(ps5darwin-tests ps5darwin_demo)
  enable_testing()
  add_test(NAME unit COMMAND ps5darwin-tests)
endif()

# ---- PS5 payload ----------------------------------------------------------------
if(PS5DARWIN_PS5)
  target_sources(ps5darwin_core PRIVATE
    src/platform/ps5/display_ps5.cpp
    src/platform/ps5/input_ps5.cpp)
  add_executable(ps5droid src/app/ps5_main.cpp)
  set_target_properties(ps5droid PROPERTIES OUTPUT_NAME "ps5darwin.elf")
  target_link_libraries(ps5droid PRIVATE
    ps5darwin_core
    kernel SceVideoOut ScePad SceSystemService SceUserService)
  target_compile_definitions(ps5droid PRIVATE PS5DROID_PLATFORM_PS5=1)
endif()
