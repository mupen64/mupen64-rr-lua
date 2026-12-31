/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <Core.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>

#include <asmjit/x86.h>

#include <cstdint>
#include <cstdlib>
#include <format>
#include <string_view>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;

namespace
{
RegisterMap g_registers;
const InstructionPlan *g_plan{};
// Bit mask of the current instruction's results that its emitter has asked for.
uint32_t g_requested_results{};

// Continuing would run wrong code.
[[noreturn]] void fail(std::string_view reason)
{
    g_params->log_error(std::format("[Dynarec] FATAL: {} (address={:#010x}, word={:#010x})", reason,
        static_cast<uint32_t>(g_recomp.dst->addr), g_recomp.src));
    std::abort();
}

x86::Gp gpr_host(int32_t slot)
{
    return x86::gpq(cache_registers[slot]);
}

x86::Vec xmm_host(int32_t slot)
{
    return x86::xmm(xmm_cache_first + slot - gpr_slot_count);
}

const int64_t *gpr_address(GuestValue value)
{
    if (value == value_hi) return &R4300::g_state.hi;
    if (value == value_lo) return &R4300::g_state.lo;
    return &R4300::g_state.reg[value];
}

// Gets the location of an FPR. Clobbers R10, so that R8 and R9 survive.
x86::Mem fpr_mem(GuestValue value)
{
    const bool is_double = value >= value_fpr_double;
    const auto fpr = value - (is_double ? value_fpr_double : value_fpr_single);
    const uint32_t size = is_double ? 8 : 4;
    if (fpr == 0) return state_mem(&R4300::g_state.reg_cop1_fgr_64[0], size);

    const void *pointer = is_double ? static_cast<const void *>(&R4300::g_state.reg_cop1_double[fpr])
                                    : static_cast<const void *>(&R4300::g_state.reg_cop1_simple[fpr]);
    assembler().mov(x86::r10, state_mem(pointer, 8));
    return x86::ptr(x86::r10, 0, size);
}

void emit_load(int32_t slot, GuestValue value)
{
    auto &a = assembler();
    if (value == 0)
        a.xor_(gpr_host(slot).r32(), gpr_host(slot).r32());
    else if (!is_fpr(value))
        a.mov(gpr_host(slot), state_mem(gpr_address(value), 8));
    else if (value >= value_fpr_double)
        a.movsd(xmm_host(slot), fpr_mem(value));
    else
        a.movss(xmm_host(slot), fpr_mem(value));
}

void emit_store(int32_t slot, GuestValue value)
{
    auto &a = assembler();
    if (!is_fpr(value))
        a.mov(state_mem(gpr_address(value), 8), gpr_host(slot));
    else if (value >= value_fpr_double)
        a.movsd(fpr_mem(value), xmm_host(slot));
    else
        a.movss(fpr_mem(value), xmm_host(slot));
}

void emit_stores(uint32_t slots)
{
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (slots & (uint32_t{1} << slot)) emit_store(slot, g_registers.values[slot]);
}

int32_t find_source(GuestValue value)
{
    // The results might already have been committed, which leaves the inputs intact.
    const auto slot = g_plan->active.find(value);
    if (slot < 0) fail("instruction reads a register that it isn't known to use");
    return slot;
}

int32_t find_result(GuestValue value)
{
    for (size_t i = 0; i < g_plan->write_slots.size(); ++i)
    {
        if (g_plan->operands.writes[i] != value || g_plan->write_slots[i] < 0) continue;
        g_requested_results |= 1u << i;
        return g_plan->write_slots[i];
    }
    fail("instruction writes a register that it isn't known to use");
}
} // namespace

const RegisterMap &current_registers()
{
    return g_registers;
}

void set_current_registers(const RegisterMap &registers)
{
    g_registers = registers;
}

void enter_instruction(const InstructionPlan &plan)
{
    clean_registers(plan.entry);
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
    {
        const auto value = plan.entry.values[slot];
        if (value != value_none && value != g_registers.values[slot]) fail("register plan doesn't match the code");
    }
    g_registers = plan.entry;
}

void begin_operands(const InstructionPlan &plan)
{
    g_plan = &plan;
    g_requested_results = 0;
    clean_registers(plan.active);
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
    {
        const auto value = plan.active.values[slot];
        if (value != value_none && value != g_registers.values[slot]) emit_load(slot, value);
    }
    g_registers = plan.active;
}

void commit_results()
{
    g_registers = g_plan->exit;
}

void finish_operands()
{
    for (size_t i = 0; i < g_plan->write_slots.size(); ++i)
        if (g_plan->write_slots[i] >= 0 && !(g_requested_results & (1u << i)))
            fail("instruction doesn't write a register that it is supposed to");
    if (g_plan->operands.flush && !g_registers.empty()) fail("instruction doesn't write its registers back");
    commit_results();
}

x86::Gp source_register(const int64_t *addr)
{
    return gpr_host(find_source(gpr_value(addr)));
}

x86::Gp result_register(const int64_t *addr)
{
    return result_register(gpr_value(addr));
}

x86::Gp result_register(GuestValue value)
{
    return gpr_host(find_result(value));
}

x86::Vec source_fpr(uint8_t fpr, FprWidth width)
{
    return xmm_host(find_source(fpr_value(fpr, width)));
}

x86::Vec result_fpr(uint8_t fpr, FprWidth width)
{
    return xmm_host(find_result(fpr_value(fpr, width)));
}

void emit_register_loads(const RegisterMap &registers)
{
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (registers.values[slot] != value_none) emit_load(slot, registers.values[slot]);
}

void write_back_registers_for_call()
{
    emit_stores(g_registers.dirty);
}

void reload_registers_after_call()
{
    emit_register_loads(g_registers);
}

void clean_registers(const RegisterMap &target)
{
    const auto kept = g_registers.matching(target) & target.dirty;
    emit_stores(g_registers.dirty & ~kept);
    g_registers.dirty &= kept;
}

void flush_registers()
{
    clean_registers();
    g_registers = {};
}
} // namespace Core::Dynarec
