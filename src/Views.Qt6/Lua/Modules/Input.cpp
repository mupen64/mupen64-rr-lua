/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstance.hpp"
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"

#include <QGuiApplication>

namespace LuaInternal
{
namespace
{
sol::stack_table get(sol::this_state L)
{
    auto *inst = getInstance(L);
    sol::state_view lua {L};

    sol::stack_table result{lua, sol::new_table {}};
    return result;
}

sol::stack_table diff(sol::this_state L, sol::stack_table t1, sol::stack_table t2)
{
    sol::state_view lua {L};

    sol::stack_table result{lua, sol::new_table {}};
    return result;
}
}

void registerInputAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "input", {
        reg<"get", get>,
        reg<"diff", diff>,
    });
    // clang-format on
}
}
