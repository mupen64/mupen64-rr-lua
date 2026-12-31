/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <sol/sol.hpp>
#include <lua/LuaValues.hpp>
#include <string>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"
#include <components/FilePicker.hpp>
#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>

namespace LuaCore::IOHelper
{
// IO
static std::string LuaFileDialog(sol::stack_object value, int32_t type)
{
    const std::string filter = check_string(value);
    const auto path = LuaThread::on_ui([&] {
        BetterEmulationLock lock;
        WindowDisabler disabler(LuaDialog::hwnd());
        if (type == 0) return FilePicker::show_open_dialog("o_lua_api", g_main_ctx.hwnd, filter);
        return FilePicker::show_save_dialog("s_lua_api", g_main_ctx.hwnd, filter);
    });

    return path.string();
}
} // namespace LuaCore::IOHelper
