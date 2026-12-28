/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Debug.hpp"
#include "Core/Types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <shared_mutex>

#include <R4300/Debug.hpp>
#include <R4300/Disasm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
struct Breakpoint
{
    CoreBreakpointId id;
    CoreBreakpointCallback callback;
};

struct DebuggerInternal
{
    std::shared_mutex mtx;
    std::atomic<uint32_t> breakpoint_count{0};
    std::array<std::atomic<uint32_t>, 65536> breakpoint_filter{};
    CoreDbgCPUState cpu_state{};
    std::unordered_map<uintptr_t, std::vector<Breakpoint>> breakpoints;
    CoreBreakpointId next_breakpoint_id{0};
};

DebuggerInternal g_dbg;
} // namespace

static constexpr size_t breakpoint_filter_index(uintptr_t address)
{
    return (address >> 2) & 0xFFFF;
}

void dbg_call_breakpoints_and_wait(const CoreDbgCPUState &state)
{
    if (g_dbg.breakpoint_count == 0) return;

    if (g_dbg.breakpoint_filter[breakpoint_filter_index(state.address)].load(std::memory_order_relaxed) == 0) return;

    std::shared_lock lock(g_dbg.mtx);
    const auto it = g_dbg.breakpoints.find(state.address);
    if (it == g_dbg.breakpoints.end()) return;

    const auto bps_copy = it->second;
    lock.unlock();

    for (const auto &bp : bps_copy) bp.callback(state);
}

CoreBreakpointId dbg_add_breakpoint(uintptr_t address, const CoreBreakpointCallback &callback)
{
    std::unique_lock lock(g_dbg.mtx);
    CoreBreakpointId id = g_dbg.next_breakpoint_id++;
    g_dbg.breakpoints[address].push_back({id, callback});
    g_dbg.breakpoint_filter[breakpoint_filter_index(address)].fetch_add(1, std::memory_order_relaxed);
    g_dbg.breakpoint_count++;
    return id;
}

void dbg_remove_breakpoint(const CoreBreakpointId &id)
{
    std::unique_lock lock(g_dbg.mtx);
    for (auto &[address, bps] : g_dbg.breakpoints)
    {
        auto it = std::find_if(bps.begin(), bps.end(), [&](const Breakpoint &bp) { return bp.id == id; });
        if (it != bps.end())
        {
            bps.erase(it);
            g_dbg.breakpoint_filter[breakpoint_filter_index(address)].fetch_sub(1, std::memory_order_relaxed);
            g_dbg.breakpoint_count--;
            break;
        }
    }
}

std::string dbg_disassemble(const CoreDbgCPUState &state)
{
    INSTDECODE decode;
    DecodeInstruction(state.opcode, &decode);

    char buf[120]{};
    char *ptr = buf;
    const char *op = GetOpecodeString(&decode);
    while (*op) *ptr++ = *op++;
    *ptr++ = ' ';

    GetOperandString(ptr, &decode, state.address);

    return std::string(buf);
}
