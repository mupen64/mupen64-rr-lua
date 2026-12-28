/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/Types.hpp>

namespace Core::Debug
{
void call_breakpoints_and_wait(const CoreDbgCPUState &state);
CoreBreakpointId add_breakpoint(uintptr_t address, const CoreBreakpointCallback &callback);
void remove_breakpoint(const CoreBreakpointId &id);
std::string disassemble(const CoreDbgCPUState &state);
} // namespace Core::Debug
