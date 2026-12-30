/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Avi.hpp>

#include <sol/sol.hpp>

#include <Common.Views/Config.hpp>
#include <Common.Views/Lua/Values.hpp>

#include <CaptureManager.hpp>
#include <lua/LuaThread.hpp>

void Win32Avi::start_capture(sol::stack_object value)
{
    const auto *fname = LuaCore::check_string(value);
    if (!CaptureManager::is_capturing())
    {
        // FIXME: Lua side has no callback to check the operation status
        const auto encoder = LuaThread::on_ui([] { return g_config.encoder_type; });
        CaptureManager::start_capture(fname, encoder, false);
    }
    else
        throw sol::error("Tried to start AVI capture when one was already in progress");
}

void Win32Avi::stop_capture()
{
    if (CaptureManager::is_capturing())
    {
        // FIXME: Lua side has no callback to check the operation status
        CaptureManager::stop_capture();
    }
    else
        throw sol::error("Tried to end AVI capture when none was in progress");
}
