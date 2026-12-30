#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

cmake_minimum_required(VERSION 3.22.1 FATAL_ERROR)
project(mupen64-rr
    VERSION 1.6.0
    DESCRIPTION "Powerful N64 TASing emulator with Lua scripting support"
    LANGUAGES C CXX
)

# Options
# ===========================================

# The dynarec only supports x86_64, other architectures always build without it.
set(MUPEN64RR_ENABLE_DYNAREC ON CACHE BOOL "If on, enables the dynamic recompiler (x86_64 only).")
# With Clang, the compile triplet determines the architecture instead of CMAKE_SYSTEM_PROCESSOR.
if(MUPEN64RR_ENABLE_DYNAREC AND NOT (CMAKE_SIZEOF_VOID_P EQUAL 8
    AND "${CMAKE_C_COMPILER_TARGET} ${CMAKE_SYSTEM_PROCESSOR}" MATCHES "^(amd64|x86_64)-| (AMD64|amd64|x86_64)$"))
    message(STATUS "The dynamic recompiler only supports x86_64, building without it")
    set(MUPEN64RR_ENABLE_DYNAREC OFF)
endif()

# The Windows view can, of course, only be compiled on Windows.
# This is in place to allow future frontends to be written separately.
set(MUPEN64RR_BUILD_WIN32 OFF CACHE BOOL "If on, enables the Win32 view and plugins.")

if(MUPEN64RR_BUILD_WIN32 AND NOT "${CMAKE_SYSTEM_NAME}" STREQUAL "Windows")
    message(FATAL_ERROR "Unsupported platform for the Win32 frontend!")
endif()

# This is the cross-platform command-line frontend, intended primarily as an integration test between plugins and frontend code.
set(MUPEN64RR_BUILD_QT6 OFF CACHE BOOL "If on, enables the Qt6 view (experimental)")
if (MUPEN64RR_BUILD_QT6)
    message(WARNING "The Qt6 frontend is experimental. Not all features may be implemented or work as expected.")
endif()

# Basic checks and setup
# ===========================================

# Check generator type
get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

if(is_multi_config)
    message(WARNING "These build files are not designed to handle multi-config generators. You're on your own, good luck.")
endif()

# set default build type
if(NOT CMAKE_BUILD_TYPE AND NOT is_multi_config)
    set(CMAKE_BUILD_TYPE "Debug" CACHE STRING "The build type to use with CMake. [Debug;Release;MinSizeRel;RelWithDebInfo]")
endif()

# version suffix
if(DEFINED ENV{VERSION_SUFFIX})
    set(MUPEN64RR_VERSION_SUFFIX "$ENV{VERSION_SUFFIX}")
else()
    set(MUPEN64RR_VERSION_SUFFIX "")
endif()

# nightly build flag
if(DEFINED ENV{NIGHTLY})
    set(MUPEN64RR_NIGHTLY "$ENV{NIGHTLY}")
else()
    set(MUPEN64RR_NIGHTLY "0")
endif()

message(STATUS "Full version name: ${PROJECT_VERSION}${MUPEN64RR_VERSION_SUFFIX}")
message(STATUS "Nightly build: ${MUPEN64RR_NIGHTLY}")

# build output
set(MUPEN64RR_OUT_DIR "${PROJECT_BINARY_DIR}/out/")
set(MUPEN64RR_PLUGIN_OUT_DIR "${PROJECT_BINARY_DIR}/out/plugin/")
set(MUPEN64RR_TEST_OUT_DIR "${PROJECT_BINARY_DIR}/test/out/")

# Workarounds
# ===========================================

include("cmake/workarounds.cmake")

# Libraries
# =======================================

# make sure pkg-config is available
find_package(PkgConfig REQUIRED)

# find the Python interpreter
find_package(Python COMPONENTS Interpreter REQUIRED)

# Common dependencies
find_package(Catch2 CONFIG REQUIRED)
find_package(libdeflate CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)

# Common dependencies (pkg-config)
pkg_check_modules(speexdsp IMPORTED_TARGET GLOBAL "speexdsp")
pkg_check_modules(libav IMPORTED_TARGET GLOBAL "libavformat" "libavcodec" "libavutil")
pkg_check_modules(lz4 IMPORTED_TARGET GLOBAL "liblz4")

# libsafec (required on most runtimes to support C11 Annex K)
if(NOT WIN32)
    pkg_check_modules(libsafec IMPORTED_TARGET GLOBAL "libsafec")
endif()

# Lua, because Lua sucks
find_package(Lua REQUIRED)

if(LUA_FOUND AND NOT TARGET Lua::Lua)
    add_library(Lua::Lua INTERFACE IMPORTED)
    set_target_properties(
        Lua::Lua
        PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${LUA_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${LUA_LIBRARIES}"
    )
endif()

# Windows-only dependencies
if(MUPEN64RR_BUILD_WIN32)
    pkg_check_modules(speexdsp IMPORTED_TARGET GLOBAL "speexdsp")
    pkg_check_modules(libav IMPORTED_TARGET GLOBAL "libavformat" "libavcodec" "libavutil")
endif()

if(MUPEN64RR_BUILD_QT6)
    find_package(Qt6 CONFIG REQUIRED COMPONENTS
        Core Gui GuiPrivate Widgets
        Qml Quick QuickControls2 CanvasPainter
        LinguistTools
    )
    qt_policy(SET QTP0001 NEW)
    qt_policy(SET QTP0004 NEW)
    qt_policy(SET QTP0005 NEW)
    qt_standard_project_setup(
        # I18N_SOURCE_LANGUAGE "en_US"
        # I18N_TRANSLATED_LANGUAGES
        # "en_US"
    )

    include(cmake/Windeployqt.cmake)
endif()

# Utility functions
# =======================================

#[=======================[
Copies all vcpkg dependencies into the target's folder.
]=======================]
function(mupen64rr_copy_vcpkg_deps target)
    if(NOT(${CMAKE_SYSTEM_NAME} STREQUAL "Windows" AND DEFINED VCPKG_INSTALLED_DIR))
        return()
    endif()

    add_custom_command(
        TARGET "${target}" POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}$<$<CONFIG:Debug>:/debug>/bin" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM
    )
endfunction()

#[=======================[
Copies MinGW runtime DLLs (libgcc, libstdc++, libwinpthread) to the target's
output directory. Only active when cross-compiling with MinGW.
]=======================]
function(mupen64rr_copy_mingw_runtime target)
    if(NOT MINGW)
        return()
    endif()

    # Derive the MinGW prefix from the compiler name.
    # e.g. /bin/x86_64-w64-mingw32-g++ -> x86_64-w64-mingw32
    get_filename_component(_compiler_name "${CMAKE_CXX_COMPILER}" NAME)
    string(REGEX REPLACE "-g\\+\\+.*$" "" _mingw_prefix "${_compiler_name}")
    set(_mingw_bindir "/usr/${_mingw_prefix}/bin")

    set(_mingw_runtime_dlls
        "${_mingw_bindir}/libstdc++-6.dll"
        "${_mingw_bindir}/libwinpthread-1.dll"
    )
    foreach(_libgcc_name libgcc_s_seh-1.dll libgcc_s_dw2-1.dll libgcc_s_sjlj-1.dll)
        if(EXISTS "${_mingw_bindir}/${_libgcc_name}")
            list(PREPEND _mingw_runtime_dlls "${_mingw_bindir}/${_libgcc_name}")
            break()
        endif()
    endforeach()

    add_custom_command(
        TARGET "${target}" POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        ${_mingw_runtime_dlls}
        "$<TARGET_FILE_DIR:${target}>"
        VERBATIM
    )
endfunction()

#[=======================[
Copies MSVC runtime DLLs (msvcp140, msvcp140_atomic_wait, vcruntime140) to the
target's output directory. Needed on Windows 10 where these aren't pre-installed.
]=======================]
function(mupen64rr_copy_msvc_runtime target)
  if(NOT (WIN32 AND NOT MINGW))
    return()
  endif()

  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(_msvc_arch "x64")
  else()
    set(_msvc_arch "x86")
  endif()

  get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(_candidates "${_compiler_dir}")

  if(DEFINED ENV{VCToolsInstallDir} AND NOT "$ENV{VCToolsInstallDir}" STREQUAL "")
    list(APPEND _candidates "$ENV{VCToolsInstallDir}/bin/Hostx64/${_msvc_arch}")
  endif()

  get_filename_component(_tools_dir "${_compiler_dir}/../../.." ABSOLUTE)
  file(GLOB _msvc_versions "${_tools_dir}/MSVC/*")
  foreach(_ver IN LISTS _msvc_versions)
    list(APPEND _candidates "${_ver}/bin/Hostx64/${_msvc_arch}")
  endforeach()

  set(_msvc_bindir "")
  foreach(_dir IN LISTS _candidates)
    if(EXISTS "${_dir}/msvcp140.dll")
      set(_msvc_bindir "${_dir}")
      break()
    endif()
  endforeach()

  if(NOT _msvc_bindir)
    message(WARNING "mupen64rr_copy_msvc_runtime: could not locate the MSVC runtime DLLs (msvcp140.dll, msvcp140_atomic_wait.dll, vcruntime140.dll). Skipping the copy.")
    return()
  endif()

  add_custom_command(
    TARGET "${target}" POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${_msvc_bindir}/msvcp140.dll"
    "${_msvc_bindir}/msvcp140_atomic_wait.dll"
    "${_msvc_bindir}/vcruntime140.dll"
    "$<TARGET_FILE_DIR:${target}>"
    VERBATIM
  )
endfunction()

# CMake modules
# =======================================
include(CTest)
include(Catch)

# Global build settings
# =======================================

# Avoid "lib" prefixes for plugins (e.g. libTASVideo.dll instead of TASVideo.dll).
set(CMAKE_SHARED_MODULE_PREFIX "")

if(MSVC)
    # Include linker options to:
    # - disable Address-Space Layout Randomization (ASLR)
    # - enable the program to use pointers larger than 2GB
    # - disable the generation of a manifest file (since it's pulled in internally via the resource script)
    add_link_options(/DYNAMICBASE:NO /LARGEADDRESSAWARE /MANIFEST:NO)

    # Data Execution Prevention (DEP) is left enabled on 64-bit, where it can't be turned
    # off anyway and where the x86_64 dynarec allocates its code buffers as executable. Only
    # the 32-bit build opts out, as it has historically relied on that.
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        add_link_options(/NXCOMPAT:NO)
    endif()

    # Enable UTF-8 in Windows-adjacent APIs where possible
    add_compile_options(/utf-8)

    # Lua raises errors by unwinding out of its extern "C" functions, but CMake's default of /EHsc makes the compiler
    # assume that those never unwind. The resulting unwind tables are wrong for calls into Lua, so that an invalid
    # argument passed to a function bound with sol can terminate the program.
    # This applies to all targets because they share a precompiled header.
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/EHs>" "$<$<COMPILE_LANGUAGE:CXX>:/EHc->")
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86|i[346]86|x86_64|AMD64|amd64|x64)$" AND CMAKE_CXX_COMPILER_ID MATCHES "^GNU$|Clang$")
    add_compile_options(-msse4.1)
endif()

# By default, GCC runs its garbage collector many times per file, which takes over 10% of the compile time in
# template-heavy files. Let the heap grow to 1 GiB before collecting. This doesn't affect the generated code.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:--param=ggc-min-heapsize=1048576>")
endif()

# define _DEBUG for debug builds
add_compile_definitions("$<$<CONFIG:Debug>:_DEBUG>")

# Subdirectories
# ===========================================

# vendored libraries
add_subdirectory(vendor)

# subprojects
add_subdirectory(src)
