/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/IOHelper.hpp>

#include <cstdint>
#include <string>

#include <sol/sol.hpp>

namespace LuaCore
{
void IOHelper::register_functions(sol::state_view lua)
{
    auto iohelper = lua.create_named_table("iohelper");
    iohelper.set_function("filediag", &IOHelper::file_dialog, this);
}

std::string IOHelper::file_dialog(sol::stack_object, int32_t)
{
    unsupported("iohelper.filediag");
}
} // namespace LuaCore
