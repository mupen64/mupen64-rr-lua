/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include <cstddef>
#include <stdexcept>
#include <string_view>

#include <QString>
#include <QtTypes>
#include <QObject>

#include <lua.hpp>
#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

/** Formats a value as Windows' print() does: with inspect.lua, without the quotes around a string. */
QString inspectForPrint(lua_State *L, int index)
{
    lua_getglobal(L, "__mupeninspect");
    if (!lua_istable(L, -1))
    {
        lua_pop(L, 1);
        throw std::runtime_error("__mupeninspect not in global scope");
    }
    lua_getfield(L, -1, "inspect");
    lua_pushvalue(L, index);
    // as on Windows, an error message is printed in place of the value
    lua_pcall(L, 1, 1, 0);

    size_t len = 0;
    const char *data = lua_tolstring(L, -1, &len);
    QString result = QStringLiteral("???");
    if (data)
    {
        std::string_view str(data, len);
        if (str.size() > 1 && (str.front() == '"' || str.front() == '\'') && str.back() == str.front())
            str = str.substr(1, str.size() - 2);
        result = QString::fromUtf8(str.data(), static_cast<qsizetype>(str.size()));
    }
    lua_pop(L, 2);
    return result;
}

void print(sol::this_state L, sol::variadic_args args)
{
    QString out;
    const int start = args.stack_index();
    for (int i = start; i <= args.top(); i++)
    {
        if (i != start) out += '\t';
        out += inspectForPrint(L, i);
    }
    out += '\n';

    if (auto *inst = getInstance(L)) inst->appendLog(out);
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
