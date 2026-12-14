/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include "EmuContext.hpp"

namespace LuaInternal
{

namespace
{

sol::table get(sol::this_state L, std::optional<int> portIn)
{
    const int port = portIn.value_or(1) - 1;
    if (port < 0 || port >= 4) throw std::invalid_argument("port: 1-4");

    CoreButtons buttons = EmuContext::instance()->luaControllerInput(port);

    // use stack to manually handle setting fields; sol can't do this
    // properly with bitfields.
    lua_newtable(L);
    {
        const auto btn = [&](const char *key, bool value) {
            sol::stack::push(L, value);
            lua_setfield(L, -2, key);
        };
        const auto axis = [&](const char *key, int axis) {
            sol::stack::push(L, axis);
            lua_setfield(L, -2, key);
        };
        btn("right", buttons.dr);
        btn("left", buttons.dl);
        btn("down", buttons.dd);
        btn("up", buttons.du);
        btn("start", buttons.start);
        btn("Z", buttons.z);
        btn("B", buttons.b);
        btn("A", buttons.a);
        btn("Cright", buttons.cr);
        btn("Cleft", buttons.cl);
        btn("Cdown", buttons.cd);
        btn("Cup", buttons.cu);
        btn("R", buttons.r);
        btn("L", buttons.l);
        axis("X", buttons.x);
        axis("Y", buttons.y);
    }
    // move the table to the registry to return to sol
    auto result = sol::table(L, -1);
    lua_pop(L, 1);

    return result;
}
void set(sol::this_state L, int portIn, const sol::table &value)
{
    const int port = portIn - 1;
    if (port < 0 || port >= 4) throw std::invalid_argument("port: 1-4");

    CoreButtons keys{};

    // use stack to manually handle reading fields; sol can't do this
    // properly with bitfields. Missing fields read as false or 0, as on Win32.
    value.push();
    {
        const auto btn = [&](const char *key) {
            lua_getfield(L, -1, key);
            const bool value = lua_toboolean(L, -1);
            lua_pop(L, 1);
            return value;
        };
        const auto axis = [&](const char *key) {
            lua_getfield(L, -1, key);
            const auto value = static_cast<int>(lua_tointeger(L, -1));
            lua_pop(L, 1);
            return value;
        };
        keys.dr = btn("right");
        keys.dl = btn("left");
        keys.dd = btn("down");
        keys.du = btn("up");
        keys.start = btn("start");
        keys.z = btn("Z");
        keys.b = btn("B");
        keys.a = btn("A");
        keys.cr = btn("Cright");
        keys.cl = btn("Cleft");
        keys.cd = btn("Cdown");
        keys.cu = btn("Cup");
        keys.r = btn("R");
        keys.l = btn("L");
        keys.x = axis("X");
        keys.y = axis("Y");
    }
    lua_pop(L, 1);
    // clang-format on

    EmuContext::instance()->luaSetControllerInput(port, keys);
}
void setPort1(sol::this_state L, const sol::table &value)
{
    set(L, 1, value);
}

} // namespace

void registerJoypadAPIs(sol::state_view &state)
{
    // clang-format off
    createNamedFunctionTable(state, "joypad", {
        reg<"get", get>,
        reg_overload<"set", set, setPort1>,
    });
    // clang-format on
}

} // namespace LuaInternal
