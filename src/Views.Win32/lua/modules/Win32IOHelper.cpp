/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32IOHelper.hpp>

#include <cstdint>
#include <string>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Values.hpp>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"
#include <components/FilePicker.hpp>
#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>

std::string Win32IOHelper::file_dialog(sol::stack_object value, int32_t type)
{
    const std::string filter = LuaCore::check_string(value);
    const auto path = LuaThread::on_ui([&] {
        BetterEmulationLock lock;
        WindowDisabler disabler(LuaDialog::hwnd());
        if (type == 0) return FilePicker::show_open_dialog("o_lua_api", g_main_ctx.hwnd, filter);
        return FilePicker::show_save_dialog("s_lua_api", g_main_ctx.hwnd, filter);
    });

    return path.string();
}
