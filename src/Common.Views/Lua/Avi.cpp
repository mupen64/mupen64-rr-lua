/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Avi.hpp>

#include <sol/sol.hpp>

namespace LuaCore
{
void Avi::register_functions(sol::state_view lua)
{
    auto avi = lua.create_named_table("avi");
    avi.set_function("startcapture", &Avi::start_capture, this);
    avi.set_function("stopcapture", &Avi::stop_capture, this);
}

void Avi::start_capture(sol::stack_object)
{
    unsupported("avi.startcapture");
}

void Avi::stop_capture()
{
    unsupported("avi.stopcapture");
}
} // namespace LuaCore
