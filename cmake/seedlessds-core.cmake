# Builds the core as the static library `recon_fn` for a Linux frontend:
#
#   project(my_frontend C CXX ASM)
#   include(path/to/SeedlessDS-Core/cmake/seedlessds-core.cmake)
#   target_link_libraries(my_frontend recon_fn)
#
# recon_fn carries its include directory and everything it links (GLESv2, zlib,
# libm, libdl, threads, the C++ runtime). Options:
#
#   SEEDLESS_PLATFORM         linux (the only value here; the Android app has
#                             its own CMake project)
#   SEEDLESS_THIRD_PARTY_DIR  directory that already holds the pinned
#                             libarchive, unarr and LZMA SDK archives, for a
#                             build without network. It must be writable: the
#                             archives are unpacked there.
#   SEEDLESS_PGO              OFF. The profile in pgo/ is for the Android
#                             build's Clang and no other compiler can read it.

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    message(FATAL_ERROR "SeedlessDS-Core needs AArch64; this build is for ${CMAKE_SYSTEM_PROCESSOR}")
endif()

set(SEEDLESS_PLATFORM "linux" CACHE STRING "Core platform layer: android or linux")
if(NOT SEEDLESS_PLATFORM STREQUAL "linux")
    message(FATAL_ERROR "cmake/seedlessds-core.cmake builds SEEDLESS_PLATFORM=linux, not ${SEEDLESS_PLATFORM}")
endif()

option(SEEDLESS_PGO "Use the bundled Clang profile of the Android build" OFF)
if(SEEDLESS_PGO)
    message(FATAL_ERROR "SEEDLESS_PGO: the bundled profile only fits the Android build")
endif()

get_filename_component(SEEDLESS_CORE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

add_subdirectory("${SEEDLESS_CORE_DIR}/third_party" "${CMAKE_CURRENT_BINARY_DIR}/seedless_third_party")

find_package(Threads REQUIRED)

add_library(recon_fn STATIC)
set_target_properties(recon_fn PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 17
    C_EXTENSIONS ON)
target_include_directories(recon_fn
    PUBLIC "${SEEDLESS_CORE_DIR}/include"
    PRIVATE "${SEEDLESS_CORE_DIR}/third_party/lua")
target_link_libraries(recon_fn seedless_lua seedless_libarchive seedless_unarr seedless_lzma z)
include("${SEEDLESS_CORE_DIR}/src/CMakeLists.txt")

# The remaining options make GCC follow the rules the code was written under: the
# Android ABI keeps x18 out of compiled code while the JIT uses it as a guest
# register, Clang contracts floating-point operations only within one
# expression, and the reconstructed code indexes through neighbouring fields.
target_compile_options(recon_fn PRIVATE
    -O2 -fno-strict-aliasing
    $<$<NOT:$<CONFIG:Debug>>:-fno-stack-protector>
    -ffixed-x18
    -ffp-contract=on
    $<$<COMPILE_LANG_AND_ID:C,GNU>:-fno-aggressive-loop-optimizations>
    $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-aggressive-loop-optimizations>)

target_link_libraries(recon_fn GLESv2 dl m Threads::Threads)

# These two call back into the core (recon_lua_fopen, recon_archive_fopen), so
# a static link has to see the core again after them.
target_link_libraries(seedless_lua INTERFACE recon_fn)
target_link_libraries(seedless_unarr INTERFACE recon_fn)
target_link_libraries(seedless_lzma INTERFACE recon_fn)
