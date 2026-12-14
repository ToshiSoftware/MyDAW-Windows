# MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
# SPDX-License-Identifier: AGPL-3.0-only
#
# Builds libmp3lame.dll (LAME, LGPL) from the official source tree, as
# scripts/build-lame.ps1 unpacks it (LAME_SOURCE_DIR). The same settings as
# LAME's own Makefile.MSVC: configMS.h as config.h, the MP3 decoder (mpglib)
# included, the exports of include/lame.def. MyDAW loads the DLL at run time,
# so it stays a separate, replaceable library.

cmake_minimum_required(VERSION 3.22)
project(libmp3lame LANGUAGES C)

if(NOT LAME_SOURCE_DIR)
    message(FATAL_ERROR "LAME_SOURCE_DIR is not set")
endif()

# LAME includes "config.h"; configMS.h is its Windows version.
configure_file("${LAME_SOURCE_DIR}/configMS.h" "${CMAKE_CURRENT_BINARY_DIR}/config.h" COPYONLY)

file(GLOB LAME_SOURCES
    "${LAME_SOURCE_DIR}/libmp3lame/*.c"
    "${LAME_SOURCE_DIR}/libmp3lame/vector/xmm_quantize_sub.c"
    "${LAME_SOURCE_DIR}/mpglib/*.c")

add_library(libmp3lame SHARED ${LAME_SOURCES} "${LAME_SOURCE_DIR}/include/lame.def")
set_target_properties(libmp3lame PROPERTIES OUTPUT_NAME "libmp3lame" PREFIX "")
target_include_directories(libmp3lame PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${LAME_SOURCE_DIR}"
    "${LAME_SOURCE_DIR}/include"
    "${LAME_SOURCE_DIR}/libmp3lame"
    "${LAME_SOURCE_DIR}/mpglib")
target_compile_definitions(libmp3lame PRIVATE
    HAVE_CONFIG_H HAVE_MPGLIB NDEBUG WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS)
if(MSVC)
    # The same CRT as MyDAW.exe would not matter (no CRT objects cross the
    # API), but a static CRT keeps the DLL free of extra redistributables.
    set_property(TARGET libmp3lame PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(libmp3lame PRIVATE /O2 /W1)
endif()
