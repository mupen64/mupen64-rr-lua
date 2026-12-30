#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

block()
if (NOT BUILD_TESTING)
    return()
endif()

set(MUPEN64RR_NEMU64_TEST_ROM "" CACHE FILEPATH "Optional path to a nemu64-test (or compatible ISViewer) ROM for headless core system tests.")
set(MUPEN64RR_ACCU64_TEST_ROM "" CACHE FILEPATH "Optional path to an Accu64 ROM for headless core system tests.")

add_executable(Mupen64RR_Core_Tests
    "Common.hpp"
    "DynarecTests.cpp"

    "PluginAPITests.cpp"
    "IOUtilsTests.cpp"
    "SystemTests.cpp"
    "VCRTests.cpp"
    "VRTests.cpp"
)
mupen64rr_copy_vcpkg_deps(Mupen64RR_Core_Tests)
mupen64rr_copy_mingw_runtime(Mupen64RR_Core_Tests)
mupen64rr_reuse_common_pch(Mupen64RR_Core_Tests)
target_compile_features(Mupen64RR_Core_Tests PRIVATE cxx_std_26)
set_target_properties(Mupen64RR_Core_Tests PROPERTIES
    OUTPUT_NAME "Core.Tests"
    RUNTIME_OUTPUT_DIRECTORY "${MUPEN64RR_TEST_OUT_DIR}"
    PDB_OUTPUT_DIRECTORY "${MUPEN64RR_TEST_OUT_DIR}"
)
target_link_libraries(Mupen64RR_Core_Tests PRIVATE
    Catch2::Catch2WithMain
    Mupen64RR_Core__TestIncludes
    Mupen64RR_Plugins_TASRSP
)
if (MUPEN64RR_ENABLE_DYNAREC)
    target_compile_definitions(Mupen64RR_Core_Tests PRIVATE "MUPEN64RR_ENABLE_DYNAREC")
endif()
if (MUPEN64RR_NEMU64_TEST_ROM)
    target_compile_definitions(Mupen64RR_Core_Tests PRIVATE "MUPEN64RR_NEMU64_TEST_ROM=\"${MUPEN64RR_NEMU64_TEST_ROM}\"")
endif()
if (MUPEN64RR_ACCU64_TEST_ROM)
    target_compile_definitions(Mupen64RR_Core_Tests PRIVATE "MUPEN64RR_ACCU64_TEST_ROM=\"${MUPEN64RR_ACCU64_TEST_ROM}\"")
endif()
if (MUPEN64RR_BUILD_QT6)
    windeployqt6(
        TARGET Mupen64RR_Core_Tests
        DEPLOY_TO_BUILD_DIR
        ARGS --qmldir .
    )
endif()

# Skip running tests when cross-compiling between OSes.
if(NOT CMAKE_CROSSCOMPILING)
    catch_discover_tests(Mupen64RR_Core_Tests)
else()
    message(STATUS "Cross-compiling: skipping test discovery for Mupen64RR_Core_Tests (run manually on target)")
endif()
endblock()
