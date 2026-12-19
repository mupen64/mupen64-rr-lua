#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

configure_file(
    "include/Common/VersionNameHelpers.hpp.in"
    "${PROJECT_BINARY_DIR}/generated/Common/VersionNameHelpers.hpp"
    @ONLY
)

add_library(Mupen64RR_Common STATIC
    "Assert.cpp"
    "CommonPCH.cpp"
    "I18n.cpp"
    "include/Common/Assert.hpp"
    "include/Common/CommonPCH.hpp"
    "include/Common/DummyPluginStub.hpp"
    "include/Common/IOUtils.hpp"
    "include/Common/MiscHelpers.hpp"
    "include/Common/StrUtils.hpp"
    "${PROJECT_BINARY_DIR}/generated/Common/VersionNameHelpers.hpp"
    "include/Common/FNV1A.hpp"
    "include/Common/I18n.hpp"
)
target_compile_features(Mupen64RR_Common PUBLIC cxx_std_26)
target_include_directories(Mupen64RR_Common PUBLIC
    include
    "${PROJECT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/xxhash64"
)
target_precompile_headers(Mupen64RR_Common PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Common/CommonPCH.hpp"
)

# Qt builds with reduce_relocations (e.g. the official installer's) compile every Qt user with -fPIC. A PCH only loads
# with matching PIC/PIE settings, so make Common and everything using its PCH (see mupen64rr_reuse_common_pch) match.
if (TARGET Qt6::Core)
    get_target_property(qt_core_options Qt6::Core INTERFACE_COMPILE_OPTIONS)
    if (qt_core_options MATCHES "-fPIC")
        target_compile_options(Mupen64RR_Common PUBLIC -fPIC)
    endif()
endif()

target_link_libraries(Mupen64RR_Common PUBLIC
    libdeflate::libdeflate_$<IF:$<TARGET_EXISTS:libdeflate::libdeflate_static>,static,shared>
    PkgConfig::lz4
    vendor::xxhash64
    SDL3::SDL3
    nlohmann_json::nlohmann_json
)

# only MSVCRT implements C11 Annex K, libsafec is needed on other platforms
if (NOT WIN32)
    target_link_libraries(Mupen64RR_Common PUBLIC PkgConfig::libsafec)
endif()

target_compile_definitions(Mupen64RR_Common PUBLIC NOMINMAX)
