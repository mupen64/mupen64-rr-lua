#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

add_library(Mupen64RR_Core_Headers INTERFACE
    "include/Core/API.hpp"
    "include/Core/Plugin.hpp"
    "include/Core/Types.hpp"
)
target_compile_features(Mupen64RR_Core_Headers INTERFACE cxx_std_26)
target_include_directories(Mupen64RR_Core_Headers INTERFACE "include")
target_link_libraries(Mupen64RR_Core_Headers INTERFACE Mupen64RR_Common)

# options for specific frontends (specifically for the plugin API)
if (MUPEN64RR_BUILD_WIN32)
    target_compile_definitions(Mupen64RR_Core_Headers INTERFACE MUPEN64RR_BUILD_WIN32)
endif()
if (MUPEN64RR_BUILD_QT6)
    target_compile_definitions(Mupen64RR_Core_Headers INTERFACE MUPEN64RR_BUILD_QT6)
    target_link_libraries(Mupen64RR_Core_Headers INTERFACE Qt6::Core Qt6::Quick)
endif()

add_library(Mupen64RR_Core STATIC
    "Core.hpp"
    "Alloc.hpp"
    "Cheats.hpp"
    "Memory/AudioStream.hpp"
    "Memory/PifLut.hpp"
    "Memory/DMA.hpp"
    "Memory/FlashRAM.hpp"
    "Memory/Memory.hpp"
    "Memory/Pif.hpp"
    "Memory/Savestates.hpp"
    "Memory/ParityChecker.hpp"
    "Memory/Summercart.hpp"
    "Memory/TLB.hpp"
    "R4300/Debug.hpp"
    "R4300/Ops.hpp"
    "R4300/Cop1Helpers.hpp"
    "R4300/Disasm.hpp"
    "R4300/Exception.hpp"
    "R4300/Interrupt.hpp"
    "R4300/Macros.hpp"
    "R4300/R4300.hpp"
    "R4300/Recomp.hpp"
    "R4300/Recomph.hpp"
    "R4300/Rom.hpp"
    "R4300/Timers.hpp"
    "R4300/Tracelog.hpp"
    "R4300/VCR.hpp"

    "Core.cpp"
    "Alloc.cpp"
    "Cheats.cpp"
    "Memory/AudioStream.cpp"
    "Memory/PifLut.cpp"
    "Memory/DMA.cpp"
    "Memory/FlashRAM.cpp"
    "Memory/Memory.cpp"
    "Memory/Pif.cpp"
    "Memory/Savestates.cpp"
    "Memory/ParityChecker.cpp"
    "Memory/Summercart.cpp"
    "Memory/TLB.cpp"
    "R4300/Debug.cpp"
    "R4300/PureInterp.cpp"
    "R4300/Cop0.cpp"
    "R4300/Cop1.cpp"
    "R4300/Cop1D.cpp"
    "R4300/Cop1Helpers.cpp"
    "R4300/Cop1L.cpp"
    "R4300/Cop1S.cpp"
    "R4300/Cop1W.cpp"
    "R4300/Disasm.cpp"
    "R4300/Exception.cpp"
    "R4300/Interrupt.cpp"
    "R4300/R4300.cpp"
    "R4300/Recomp.cpp"
    "R4300/RegImm.cpp"
    "R4300/Rom.cpp"
    "R4300/Special.cpp"
    "R4300/Timers.cpp"
    "R4300/Tracelog.cpp"
    "R4300/BC.cpp"

    "R4300/VCR.cpp"
)
mupen64rr_reuse_common_pch(Mupen64RR_Core)
target_compile_features(Mupen64RR_Core PUBLIC cxx_std_26)
set_target_properties(Mupen64RR_Core PROPERTIES
    OUTPUT_NAME Core
)
target_include_directories(Mupen64RR_Core PUBLIC "include")
target_include_directories(Mupen64RR_Core PRIVATE ".")
target_link_libraries(Mupen64RR_Core PRIVATE
    libdeflate::libdeflate_$<IF:$<TARGET_EXISTS:libdeflate::libdeflate_static>,static,shared>
    PkgConfig::lz4
    vendor::aladdin-md5
)
target_link_libraries(Mupen64RR_Core PUBLIC
    Mupen64RR_Common
    Mupen64RR_Core_Headers
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(Mupen64RR_Core PRIVATE -Werror=nonportable-include-path)
endif()



# options: disable dynarec
if (${MUPEN64RR_ENABLE_DYNAREC})
    target_compile_definitions(Mupen64RR_Core PRIVATE "MUPEN64RR_ENABLE_DYNAREC")
    #[=[
    Select the dynarec backend by target architecture.
        x86-64 -> R4300/x86_64 (x86-64 recompiler)
        x86    -> R4300/x86 (original x86-32 recompiler)

    Note that we detect using the compile triplet when Clang is used; otherwise we use CMAKE_SYSTEM_PROCESSOR.
    ]=]
    set(dynarec_dir)

    if ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "Clang")
        if ("${CMAKE_C_COMPILER_TARGET}" MATCHES "^amd64")
            set(dynarec_dir "R4300/x86_64")
        elseif("${CMAKE_C_COMPILER_TARGET}" MATCHES "^i[346]86")
            set(dynarec_dir "R4300/x86")
        endif()
    endif()

    if(NOT dynarec_dir)
        if ("${CMAKE_SYSTEM_PROCESSOR}" MATCHES "^(AMD64|x86_64)$")
            set(dynarec_dir "R4300/x86_64")
        elseif ("${CMAKE_SYSTEM_PROCESSOR}" MATCHES "^(x86|i[346]86)$")
            set(dynarec_dir "R4300/x86")
        endif()
    endif()

    if (NOT dynarec_dir)
        message(FATAL_ERROR "Dynarec is not supported on this platform!")
    endif()
    message(STATUS "Compiling dynarec: ${dynarec_dir}")

    target_sources(Mupen64RR_Core PRIVATE
        "${dynarec_dir}/Assemble.hpp"
        "${dynarec_dir}/Gcop1Helpers.hpp"
        "${dynarec_dir}/RegCache.hpp"

        "${dynarec_dir}/Assemble.cpp"
        "${dynarec_dir}/GBc.cpp"
        "${dynarec_dir}/GCop0.cpp"
        "${dynarec_dir}/GCop1.cpp"
        "${dynarec_dir}/GCop1D.cpp"
        "${dynarec_dir}/GCop1Helpers.cpp"
        "${dynarec_dir}/GCop1L.cpp"
        "${dynarec_dir}/GCop1S.cpp"
        "${dynarec_dir}/GCop1W.cpp"
        "${dynarec_dir}/GR4300.cpp"
        "${dynarec_dir}/GRegImm.cpp"
        "${dynarec_dir}/GSpecial.cpp"
        "${dynarec_dir}/GTLB.cpp"
        "${dynarec_dir}/RegCache.cpp"
        "${dynarec_dir}/RJump.cpp"
    )
endif()

add_compile_definitions(NOMINMAX)

# FOR TESTING ONLY. DO NOT USE OTHERWISE.
add_library(Mupen64RR_Core__TestIncludes INTERFACE)
target_link_libraries(Mupen64RR_Core__TestIncludes INTERFACE
    Mupen64RR_Core
)
target_include_directories(Mupen64RR_Core__TestIncludes INTERFACE "../" "./")
