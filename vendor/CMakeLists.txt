#[===[
Copyright (c) 2026, Mupen64 maintainers, contributors, and original authors (Hacktarux, ShadowPrince, linker).

SPDX-License-Identifier: GPL-2.0-or-later
]===]

add_subdirectory(aladdin-md5)
add_library(vendor::aladdin-md5 ALIAS aladdin-md5)

add_subdirectory(argh)
add_library(vendor::argh ALIAS argh)

add_subdirectory(bs-thread-pool)
add_library(vendor::bs-thread-pool ALIAS bs-thread-pool)

add_subdirectory(decan)
add_library(vendor::decan ALIAS decan-hpp)

add_subdirectory(hqx)
add_library(vendor::hqx ALIAS hqx)

add_subdirectory(glad)
add_library(vendor::glad ALIAS glad)

add_subdirectory(mini)
add_library(vendor::mini ALIAS mini)

add_subdirectory(nontype_functional)
add_library(vendor::nontype_functional ALIAS nontype_functional)

add_subdirectory(sol3)
add_library(vendor::sol3_single ALIAS sol3_single)

add_subdirectory(xxhash64)
add_library(vendor::xxhash64 ALIAS xxhash64)

add_subdirectory(xbrz)
add_library(vendor::xbrz ALIAS xbrz)

add_subdirectory(windarkmode)
add_library(vendor::windarkmode ALIAS windarkmode)

if(MUPEN64RR_ENABLE_DYNAREC)
    set(ASMJIT_STATIC ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_INSTALL ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_AARCH64 ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_BUILDER ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_COMPILER ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_UJIT ON CACHE BOOL "" FORCE)
    set(ASMJIT_NO_JIT ON CACHE BOOL "" FORCE)
    add_subdirectory(asmjit)
    add_library(vendor::asmjit ALIAS asmjit)
endif()
