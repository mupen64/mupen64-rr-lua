/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <lua.hpp>
#include <Common.Views/LuaHelpers.hpp>
#include <Common.Win32/WinUtils.hpp>

#include "Main.hpp"
#include <components/FilePicker.hpp>
#include <lua/LuaDialog.hpp>
#include <lua/LuaThread.hpp>

namespace LuaCore::IOHelper
{
// IO
static int LuaFileDialog(lua_State *L)
{
    const auto filter = std::string(luaL_checkstring(L, 1));
    const int32_t type = luaL_checkinteger(L, 2);

    const auto path = LuaThread::on_ui([&] {
        BetterEmulationLock lock;
        WindowDisabler disabler(LuaDialog::hwnd());
        if (type == 0) return FilePicker::show_open_dialog("o_lua_api", g_main_ctx.hwnd, filter);
        return FilePicker::show_save_dialog("s_lua_api", g_main_ctx.hwnd, filter);
    });

    lua_pushstring(L, path.string().c_str());
    return 1;
}
} // namespace LuaCore::IOHelper
