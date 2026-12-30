/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Module.hpp>

#include <format>
#include <string_view>

#include <sol/sol.hpp>

namespace LuaCore
{
void Module::unsupported(std::string_view function)
{
    throw sol::error(std::format("{} is not supported by this frontend", function));
}
} // namespace LuaCore
