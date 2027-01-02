#[===[
Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

qt_add_library(Mupen64RR_Views_Qt6_Lua STATIC)
mupen64rr_reuse_common_pch(Mupen64RR_Views_Qt6_Lua)
qt_add_qml_module(Mupen64RR_Views_Qt6_Lua
    URI "Mupen64.Lua"
    IMPORTS
        TARGET Mupen64RR_Views_Qt6_Core
        TARGET Mupen64RR_Views_Qt6_Utils
    SOURCES
        "LuaActionRegistry.hpp"
        "LuaConsoleBinder.hpp"
        "LuaHandlerList.hpp"
        "LuaHandlerList.cpp"
        "LuaHotkey.hpp"
        "LuaScript.hpp"
        "LuaScriptManager.hpp"
        "LuaRealm.hpp"
        "LuaRealmManager.hpp"
        "LuaSavestateReply.hpp"
        "Painter/LuaPainter.hpp"
        "Painter/LuaPainterImage.hpp"
        "LuaUtils.hpp"
        "Painter/LuaWindow.hpp"
        "Painter/LuaWindowHost.hpp"
        "Resources.hpp"

        "Modules/Action.cpp"
        "Modules/Clipboard.cpp"
        "Modules/Debugger.cpp"
        "Modules/Emu.cpp"
        "Modules/Global.cpp"
        "Modules/Hotkey.cpp"
        "Modules/Input.cpp"
        "Modules/Joypad.cpp"
        "Modules/Memory.cpp"
        "Modules/Movie.cpp"
        "Modules/Painter.cpp"
        "Modules/Savestate.cpp"
        "LuaActionRegistry.cpp"
        "LuaConsoleBinder.cpp"
        "LuaHotkey.cpp"
        "LuaScript.cpp"
        "LuaScriptManager.cpp"
        "LuaInternal.cpp"
        "LuaRealm.cpp"
        "LuaRealmManager.cpp"
        "Painter/LuaPainter.cpp"
        "Painter/LuaPainterImage.cpp"
        "Painter/LuaWindow.cpp"
        "Painter/LuaWindowHost.cpp"
        "LuaInternal.hpp"
        "Resources.cpp"
)
target_compile_features(Mupen64RR_Views_Qt6_Lua PUBLIC cxx_std_26)
target_include_directories(Mupen64RR_Views_Qt6_Lua PUBLIC ".")
target_link_libraries(Mupen64RR_Views_Qt6_Lua PUBLIC
    Mupen64RR_Common
    Mupen64RR_Common_Views
    Mupen64RR_Core
    Mupen64RR_Views_Qt6_Actions
    Mupen64RR_Views_Qt6_Core
    Mupen64RR_Views_Qt6_Utils

    Qt6::Core
    Qt6::Quick
    Qt6::QuickControls2
    Lua::Lua
    vendor::sol3_single
)

# add Lua resources; disable compression to allow zero-copy loading at runtime
set(lua_dir "${PROJECT_SOURCE_DIR}/src/Lua")
set(lua_inspect "${PROJECT_SOURCE_DIR}/vendor/lua-modules/inspect.lua")
set(lua_files
    "${lua_dir}/sandbox.lua"
    "${lua_dir}/api.lua"
    "${lua_inspect}"
)

set_source_files_properties("${lua_inspect}" PROPERTIES
    QT_RESOURCE_ALIAS "inspect.lua"
)
qt_add_resources(Mupen64RR_Views_Qt6_Lua Mupen64RR_Views_Qt6_Lua_Scripts
    OUTPUT_TARGETS script_res_targets
    PREFIX "/lua"
    BASE "${lua_dir}"
    FILES ${lua_files}
    OPTIONS "-no-compress"
)

# i18n: don't check Lua files for translatable text
set_target_properties(Mupen64RR_Views_Qt6_Lua PROPERTIES
    QT_EXCLUDE_SOURCES_FROM_TRANSLATION "${lua_files}"
)
