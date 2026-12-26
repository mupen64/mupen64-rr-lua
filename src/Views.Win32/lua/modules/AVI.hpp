/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <CaptureManager.hpp>
#include <lua/LuaThread.hpp>
#include <lua.hpp>

namespace LuaCore::Avi
{
static int StartCapture(lua_State *L)
{
    const char *fname = lua_tostring(L, 1);

    if (!CaptureManager::is_capturing())
    {
        // FIXME: Lua side has no callback to check the operation status
        const auto encoder = LuaThread::on_ui([] { return g_config.encoder_type; });
        CaptureManager::start_capture(fname, encoder, false);
    }
    else
        luaL_error(L, "Tried to start AVI capture when one was already in progress");
    return 0;
}

static int StopCapture(lua_State *L)
{
    if (CaptureManager::is_capturing())
    {
        // FIXME: Lua side has no callback to check the operation status
        CaptureManager::stop_capture();
    }
    else
        luaL_error(L, "Tried to end AVI capture when none was in progress");
    return 0;
}
} // namespace LuaCore::Avi
