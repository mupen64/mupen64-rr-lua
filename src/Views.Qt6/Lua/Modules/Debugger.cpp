/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInternal.hpp"
#include "LuaUtils.hpp"
#include "EmuContext.hpp"
#include <cstdint>
#include <stdexcept>
#include <string>

#include <sol/sol.hpp>

namespace LuaInternal
{

namespace
{

std::string disassemble(sol::table state)
{
    sol::optional<uintptr_t> address = state["address"];
    sol::optional<uint32_t> opcode = state["opcode"];
    if (!address || !opcode) throw std::invalid_argument("state must have integer `address` and `opcode` fields");
    return EmuContext::instance()->disassemble({*address, *opcode});
}

} // namespace

void registerDebuggerAPIs(sol::state_view &lua)
{
    // clang-format off
    createNamedFunctionTable(lua, "debugger", {
        reg<"disassemble", disassemble>,
    });
    // clang-format on
}

} // namespace LuaInternal
