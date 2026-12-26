#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

add_subdirectory(Utils)
add_subdirectory(Actions)
add_subdirectory(Components)
add_subdirectory(Config)
add_subdirectory(Core)
add_subdirectory(Lua)
add_subdirectory(Views)


# C++ FILES
# ===================================

qt_add_executable(Mupen64RR_Views_Qt6
    "Main.cpp"
)
mupen64rr_reuse_common_pch(Mupen64RR_Views_Qt6)
target_compile_features(Mupen64RR_Views_Qt6 PRIVATE cxx_std_26)
set_target_properties(Mupen64RR_Views_Qt6 PROPERTIES
    # output location
    OUTPUT_NAME "mupen64-qt6"
    RUNTIME_OUTPUT_DIRECTORY "${MUPEN64RR_OUT_DIR}"
    PDB_OUTPUT_DIRECTORY "${MUPEN64RR_OUT_DIR}"
    # only debug builds get a console on Windows
    WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>
)
target_include_directories(Mupen64RR_Views_Qt6 PRIVATE ".")
target_link_libraries(Mupen64RR_Views_Qt6 PRIVATE
    Mupen64RR_Common
    Mupen64RR_Common_Views
    Mupen64RR_Core

    Mupen64RR_Views_Qt6_Actionsplugin
    Mupen64RR_Views_Qt6_Componentsplugin
    Mupen64RR_Views_Qt6_Configplugin
    Mupen64RR_Views_Qt6_Core
    Mupen64RR_Views_Qt6_Coreplugin
    Mupen64RR_Views_Qt6_Lua
    Mupen64RR_Views_Qt6_Luaplugin
    Mupen64RR_Views_Qt6_Utils
    Mupen64RR_Views_Qt6_Utilsplugin
    Mupen64RR_Views_Qt6_Viewsplugin

    Qt::Widgets
    Qt::Quick
    Qt::QuickControls2
)

# C++ OPTIONS
# ===================================

# MinGW needs this for std::print(ln) some reason...
if(MINGW)
    target_link_libraries(Mupen64RR_Views_Qt6 PRIVATE stdc++exp)
endif()

# Deploy Qt dependencies on Windows
windeployqt6(
    TARGET Mupen64RR_Views_Qt6
    DEPLOY_TO_BUILD_DIR
    ARGS --qmldir "${CMAKE_CURRENT_SOURCE_DIR}"
)
# clang-cl generates a faulty UAC manifest section. Since Qt is generating
# it already, we just ignore it.
if (MSVC)
    target_link_options(Mupen64RR_Views_Qt6 PRIVATE "/MANIFESTUAC:NO")
endif()

# ASSETS
# ===================================

qt_add_resources(Mupen64RR_Views_Qt6
    BASE "Assets/"
    FILES
        "Assets/Regions/beta.svg"
        "Assets/Regions/unknown.svg"
        "Assets/Regions/flag-AU.svg"
        "Assets/Regions/flag-BR.svg"
        "Assets/Regions/flag-CA.svg"
        "Assets/Regions/flag-CN.svg"
        "Assets/Regions/flag-DE.svg"
        "Assets/Regions/flag-ES.svg"
        "Assets/Regions/flag-EU.svg"
        "Assets/Regions/flag-FR.svg"
        "Assets/Regions/flag-IT.svg"
        "Assets/Regions/flag-JP.svg"
        "Assets/Regions/flag-KR.svg"
        "Assets/Regions/flag-NL.svg"
        "Assets/Regions/flag-SE.svg"
        "Assets/Regions/flag-US.svg"
)

# LOCALIZATION
# ===================================

set(fallback_ts_name "${PROJECT_NAME}_${QT_I18N_SOURCE_LANGUAGE}.ts")
set(ts_dir "${CMAKE_CURRENT_SOURCE_DIR}/Translations")
set(fallback_ts "${ts_dir}/${fallback_ts_name}")

# Collects the project's own sources (those under src/) from the given targets.
# Sources linked in from other targets (e.g. vendored headers) and generated files are left out.
function(mupen64_collect_i18n_sources out_var)
    set(src_dir "${PROJECT_SOURCE_DIR}/src")
    set(result "")
    foreach(target IN LISTS ARGN)
        get_target_property(target_sources ${target} SOURCES)
        get_target_property(target_dir ${target} SOURCE_DIR)
        if(NOT target_sources)
            continue()
        endif()
        foreach(source IN LISTS target_sources)
            if(source MATCHES "\\$<")
                continue()
            endif()
            cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${target_dir}" NORMALIZE)
            cmake_path(IS_PREFIX src_dir "${source}" NORMALIZE in_src)
            if(in_src AND source MATCHES "\\.(cpp|hpp|h|qml|js)$")
                list(APPEND result "${source}")
            endif()
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES result)
    set(${out_var} "${result}" PARENT_SCOPE)
endfunction()

qt_collect_translation_source_targets(all_i18n_targets DIRECTORY "..")
mupen64_collect_i18n_sources(i18n_sources ${all_i18n_targets})

# Sources only, not targets: lupdate follows #includes through a target's include paths, and vendored headers like
# sol.hpp exhaust its memory. All translations are ID-based, so include paths aren't needed.
qt_add_lupdate(
    LUPDATE_TARGET "${PROJECT_NAME}_lupdate"
    SOURCES ${i18n_sources}
    TS_FILES "${fallback_ts}"
)
qt_add_lrelease(
    LRELEASE_TARGET "${PROJECT_NAME}_lrelease"
    TS_FILES "${fallback_ts}"
    QM_FILES_OUTPUT_VARIABLE qm_files
)
qt_add_resources(Mupen64RR_Views_Qt6 "Mupen64RR_Views_Qt6_translations"
    PREFIX "/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}"
    FILES ${qm_files}
)

add_custom_command(TARGET mupen64-rr_lupdate POST_BUILD
    COMMAND Python::Interpreter ARGS
        "${PROJECT_SOURCE_DIR}/tools/qt_translate_identity.py"
        "${fallback_ts}"
    COMMENT "Filling translations for ${fallback_ts_name}"
)
