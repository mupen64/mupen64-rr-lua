/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Common.Views/Lua/Joypad.hpp>

#include <sol/sol.hpp>

#include <Common.Views/Lua/Values.hpp>

namespace LuaCore
{
void Joypad::register_functions(sol::state_view lua)
{
    auto joypad = lua.create_named_table("joypad");
    joypad.set_function("get", &Joypad::get, this);
    joypad.set_function("set", &Joypad::set, this);
    joypad.set_function("count", &Joypad::count, this);
}

sol::table Joypad::get(sol::object port, sol::this_state state)
{
    const auto i = port.valid() ? port.as<lua_Integer>() : 1;
    if (i < 1 || i > 4)
    {
        throw sol::error("port: 1-4");
    }

    const auto buttons = m_controllers.last[i - 1].load();
    sol::state_view lua(state);
    return lua.create_table_with("right", static_cast<bool>(buttons.dr), "left", static_cast<bool>(buttons.dl), "down",
        static_cast<bool>(buttons.dd), "up", static_cast<bool>(buttons.du), "start", static_cast<bool>(buttons.start),
        "Z", static_cast<bool>(buttons.z), "B", static_cast<bool>(buttons.b), "A", static_cast<bool>(buttons.a),
        "Cright", static_cast<bool>(buttons.cr), "Cleft", static_cast<bool>(buttons.cl), "Cdown",
        static_cast<bool>(buttons.cd), "Cup", static_cast<bool>(buttons.cu), "R", static_cast<bool>(buttons.r), "L",
        static_cast<bool>(buttons.l), "Y", static_cast<lua_Integer>(buttons.y), "X",
        static_cast<lua_Integer>(buttons.x));
}

sol::table Joypad::set(sol::object port_or_buttons, sol::optional<sol::table> buttons)
{
    lua_Integer port = 1;
    sol::table values;
    if (port_or_buttons.is<sol::table>())
    {
        values = port_or_buttons.as<sol::table>();
    }
    else
    {
        if (port_or_buttons.valid()) port = port_or_buttons.as<lua_Integer>();
        if (port < 1 || port > 4) throw sol::error("control: 1-4");
        if (!buttons) throw sol::error("expected a controller table");
        values = *buttons;
    }

    auto &data = m_controllers.overrides[port - 1];
    const auto pressed = [&](const char *key) {
        const sol::object value = values[key];
        return truthy(value);
    };
    data.dr = pressed("right");
    data.dl = pressed("left");
    data.dd = pressed("down");
    data.du = pressed("up");
    data.start = pressed("start");
    data.z = pressed("Z");
    data.b = pressed("B");
    data.a = pressed("A");
    data.cr = pressed("Cright");
    data.cl = pressed("Cleft");
    data.cd = pressed("Cdown");
    data.cu = pressed("Cup");
    data.r = pressed("R");
    data.l = pressed("L");
    data.y = values.get<sol::optional<lua_Integer>>("Y").value_or(0);
    data.x = values.get<sol::optional<lua_Integer>>("X").value_or(0);
    m_controllers.overridden[port - 1] = true;
    return values;
}

lua_Integer Joypad::count()
{
    return m_controllers.input_count;
}
} // namespace LuaCore
