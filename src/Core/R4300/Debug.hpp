/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/Types.hpp>

#include <atomic>
#include <cstdint>

namespace Core::Debug
{
inline std::atomic<uint32_t> g_breakpoint_count{};

/// The pure interpreter checks this for every instruction, so it has to be inlined.
inline bool has_breakpoints()
{
    return g_breakpoint_count.load(std::memory_order_relaxed) != 0;
}

void call_breakpoints_and_wait(const CoreDbgCPUState &state);
CoreBreakpointId add_breakpoint(uintptr_t address, const CoreBreakpointCallback &callback);
void remove_breakpoint(const CoreBreakpointId &id);
std::string disassemble(const CoreDbgCPUState &state);
} // namespace Core::Debug
