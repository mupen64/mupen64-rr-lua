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
#include <string>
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

sol::protected_function getInspect(sol::state_view &lua)
{
    sol::optional<sol::table> inspectLib = lua["__mupeninspect"];
    if (!inspectLib) throw std::runtime_error("__mupeninspect not in global scope");
    return (*inspectLib)["inspect"];
}

/** @brief Formats an inspect() result as Windows does: unquoted, or the error message if inspect failed. */
std::string formatInspected(const sol::protected_function_result &result, std::string_view quotes)
{
    if (!result.valid())
    {
        sol::error err = result;
        return err.what();
    }

    auto str = result.get<sol::optional<std::string>>();
    if (!str) return "???";

    if (str->size() > 1 && quotes.find(str->front()) != std::string_view::npos && str->back() == str->front())
        return str->substr(1, str->size() - 2);
    return *str;
}

void print(sol::this_state L, sol::variadic_args args)
{
    sol::state_view lua(L);
    auto inspect = getInspect(lua);

    std::string out;
    bool first = true;
    for (auto arg : args)
    {
        if (!first) out += '\t';
        first = false;
        out += formatInspected(inspect(arg), "\"'");
    }
    out += '\n';

    if (auto *inst = getInstance(L)) inst->appendLog(QString::fromStdString(out));
}

std::string tostringex(sol::this_state L, sol::variadic_args args)
{
    sol::state_view lua(L);
    auto inspect = getInspect(lua);
    sol::table options = lua.create_table_with("newline", "");

    std::string out;
    bool first = true;
    for (auto arg : args)
    {
        if (!first) out += '\t';
        first = false;
        out += formatInspected(inspect(arg, options), "\"");
    }
    return out;
}

[[noreturn]] void stopScript(sol::this_state L)
{
    // the error only unwinds the script, as on Windows; the instance doesn't report it
    if (auto *inst = getInstance(L)) inst->requestStop();
    throw std::runtime_error("Stop requested");
}

} // namespace

void registerGlobalAPIs(sol::state_view &lua)
{
    // clang-format off
    setGlobalFunctions(lua, {
        reg<"print", print>,
        reg<"tostringex", tostringex>,
        reg<"stop", stopScript>,
    });
    // clang-format on
}

} // namespace LuaInternal
