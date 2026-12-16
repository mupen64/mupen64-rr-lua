/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "LuaPainter.hpp"
#include "LuaUtils.hpp"
#include <stdexcept>

#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

sol::object current(sol::this_state L)
{
    sol::object painter = LuaPainter::currentObject(L);
    // same message as Windows
    if (painter.get_type() == sol::type::lua_nil)
        throw std::runtime_error("painter.current() must be called from a painter scope");
    return painter;
}

} // namespace

void registerPainterAPIs(sol::state_view &lua)
{
    // TODO: get_target_fps, set_target_fps, measure_text, the text hit tests, and images
    // clang-format off
    createNamedFunctionTable(lua, "painter", {
        reg<"current", current>,
    });
    // clang-format on
}

} // namespace LuaInternal
