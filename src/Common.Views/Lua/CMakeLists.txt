#[===[
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
]===]

# The Lua modules are separate from Common.Views, because everything in a program that uses sol has to be compiled with
# the same sol settings, and the Qt frontend's Lua engine doesn't use the ones below.
add_library(Mupen64RR_Common_Views_Lua STATIC
    "../include/Common.Views/Lua/Action.hpp"
    "../include/Common.Views/Lua/Avi.hpp"
    "../include/Common.Views/Lua/Callback.hpp"
    "../include/Common.Views/Lua/CallbackKey.hpp"
    "../include/Common.Views/Lua/Clipboard.hpp"
    "../include/Common.Views/Lua/ControllerState.hpp"
    "../include/Common.Views/Lua/Debugger.hpp"
    "../include/Common.Views/Lua/Dialogs.hpp"
    "../include/Common.Views/Lua/Emu.hpp"
    "../include/Common.Views/Lua/Global.hpp"
    "../include/Common.Views/Lua/Hotkey.hpp"
    "../include/Common.Views/Lua/IOHelper.hpp"
    "../include/Common.Views/Lua/Input.hpp"
    "../include/Common.Views/Lua/Joypad.hpp"
    "../include/Common.Views/Lua/Memory.hpp"
    "../include/Common.Views/Lua/Module.hpp"
    "../include/Common.Views/Lua/Movie.hpp"
    "../include/Common.Views/Lua/Notify.hpp"
    "../include/Common.Views/Lua/Painter.hpp"
    "../include/Common.Views/Lua/Savestate.hpp"
    "../include/Common.Views/Lua/Scheduler.hpp"
    "../include/Common.Views/Lua/ScriptHost.hpp"
    "../include/Common.Views/Lua/Values.hpp"
    "../include/Common.Views/Lua/Wgui.hpp"
    "../include/Common.Views/Lua/Window.hpp"
    "Action.cpp"
    "Avi.cpp"
    "Clipboard.cpp"
    "Debugger.cpp"
    "Dialogs.cpp"
    "Emu.cpp"
    "Global.cpp"
    "Hotkey.cpp"
    "IOHelper.cpp"
    "Input.cpp"
    "Joypad.cpp"
    "Memory.cpp"
    "Module.cpp"
    "Movie.cpp"
    "Painter.cpp"
    "Savestate.cpp"
    "Wgui.cpp"
    "Window.cpp"
)
mupen64rr_reuse_common_pch(Mupen64RR_Common_Views_Lua)
target_link_libraries(Mupen64RR_Common_Views_Lua PUBLIC
    Mupen64RR_Common_Views
    Lua::Lua
    vendor::sol3_single
)
target_compile_definitions(Mupen64RR_Common_Views_Lua PUBLIC
    SOL_ALL_SAFETIES_ON=1
    SOL_STRINGS_ARE_NUMBERS=1
)
if (MUPEN64RR_BUILD_QT6)
    qt6_disable_unicode_defines(Mupen64RR_Common_Views_Lua)
endif()
