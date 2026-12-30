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
    "Memory/ISViewer.hpp"
    "Memory/Memory.hpp"
    "Memory/Pif.hpp"
    "Memory/Savestates.hpp"
    "Memory/ParityChecker.hpp"
    "Memory/Summercart.hpp"
    "Memory/TLB.hpp"
    "R4300/BlockCache.hpp"
    "R4300/Debug.hpp"
    "R4300/Dynarec.hpp"
    "R4300/Dynarec/Codegen.hpp"
    "R4300/Ops.hpp"
    "R4300/Cop1Helpers.hpp"
    "R4300/Disasm.hpp"
    "R4300/Exception.hpp"
    "R4300/InstructionDecode.hpp"
    "R4300/InstructionTable.inc"
    "R4300/Interrupt.hpp"
    "R4300/Interpreter/CachedInterp.hpp"
    "R4300/Interpreter/PureInterp.hpp"
    "R4300/Macros.hpp"
    "R4300/Precomp.hpp"
    "R4300/R4300.hpp"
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
    "Memory/ISViewer.cpp"
    "Memory/Memory.cpp"
    "Memory/Pif.cpp"
    "Memory/Savestates.cpp"
    "Memory/ParityChecker.cpp"
    "Memory/Summercart.cpp"
    "Memory/TLB.cpp"
    "R4300/BlockCache.cpp"
    "R4300/InstructionDecode.cpp"
    "R4300/Debug.cpp"
    "R4300/Interpreter/CachedInterp.cpp"
    "R4300/Interpreter/PureInterp.cpp"
    "R4300/Cop0.cpp"
    "R4300/Cop1.cpp"
    "R4300/Cop1Helpers.cpp"
    "R4300/Disasm.cpp"
    "R4300/Exception.cpp"
    "R4300/Interrupt.cpp"
    "R4300/R4300.cpp"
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

    find_package(asmjit CONFIG REQUIRED)
    target_link_libraries(Mupen64RR_Core PRIVATE asmjit::asmjit)

    target_sources(Mupen64RR_Core PRIVATE
        "R4300/Dynarec/AsmJitCode.hpp"
        "R4300/Dynarec/AsmJitCode.cpp"
        "R4300/Dynarec/AsmJitCompat.hpp"
        "R4300/Dynarec/AsmJitEncoder.hpp"
        "R4300/Dynarec/AsmJitErrorHandler.hpp"
        "R4300/Dynarec/AsmJitErrorHandler.cpp"
        "R4300/Dynarec/Assembler.hpp"
        "R4300/Dynarec/Assembler.cpp"
        "R4300/Dynarec/BlockCode.cpp"
        "R4300/Dynarec/Branch.cpp"
        "R4300/Dynarec/EmitInstruction.cpp"
        "R4300/Dynarec/RegCache.hpp"
        "${dynarec_dir}/Assemble.hpp"
        "${dynarec_dir}/RegCache.hpp"

        "${dynarec_dir}/Assemble.cpp"
        "${dynarec_dir}/GCop1.cpp"
        "${dynarec_dir}/GR4300.cpp"
        "${dynarec_dir}/GRegImm.cpp"
        "${dynarec_dir}/GSpecial.cpp"
        "${dynarec_dir}/RegCache.cpp"
        "${dynarec_dir}/RJump.cpp"
    )
    if("${dynarec_dir}" STREQUAL "R4300/x86_64")
        target_sources(Mupen64RR_Core PRIVATE
            "R4300/x86_64/PerfMap.hpp"
            "R4300/x86_64/PerfMap.cpp"
        )
    endif()
endif()

add_compile_definitions(NOMINMAX)

# FOR TESTING ONLY. DO NOT USE OTHERWISE.
add_library(Mupen64RR_Core__TestIncludes INTERFACE)
target_link_libraries(Mupen64RR_Core__TestIncludes INTERFACE
    Mupen64RR_Core
)
target_include_directories(Mupen64RR_Core__TestIncludes INTERFACE "../" "./")
