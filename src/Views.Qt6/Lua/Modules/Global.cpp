/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include <cstddef>

#include <QtTypes>
#include <QObject>

#include <lua.hpp>
#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

void print(sol::this_state L, sol::variadic_args args)
{
    auto *inst = getInstance(L);

    QString out;
    size_t len = 0;

    const int start_idx = args.stack_index();
    for (int i = start_idx; i <= args.top(); i++)
    {
        if (i != start_idx) out += '\t';

        const char *data = luaL_tolstring(L, i, &len);
        if (data) out += QString::fromUtf8(data, static_cast<qsizetype>(len));
        lua_pop(L, 1);
    }
    out += '\n';
    inst->appendLog(out);
}

} // namespace

void registerGlobalAPIs(sol::state_view &lua)
{
    // clang-format off
    setGlobalFunctions(lua, {
        reg<"print", print>,
    });
    // clang-format on
}

} // namespace LuaInternal
