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

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <string_view>
#include <utility>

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

void emit_extensions(uint32_t slots)
{
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        if (slots & (uint32_t{1} << slot)) assembler().movsxd(gpr_host(slot), gpr_host(slot).r32());
}

// Sign-extends the registers as well, since the CPU state holds all bits.
void emit_stores(uint32_t slots)
{
    emit_extensions(slots & g_registers.narrow);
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
        if (plan.entry.words & ~g_registers.words & (uint32_t{1} << slot)) fail("register isn't known to be a word");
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

x86::Gp sized_operand(const x86::Gp &source)
{
    return g_plan->uses_words ? x86::Gp(source.r32()) : source;
}

void emit_word_result(const x86::Gp &result, const x86::Gp &source)
{
    auto &a = assembler();
    const auto slot = uint32_t{1} << g_plan->write_slots[0];
    if (g_plan->exit.narrow & slot)
    {
        if (result != source) a.mov(result.r32(), source.r32());
    }
    // Copies of words that have already been extended.
    else if (g_plan->operands.moves_word && g_plan->uses_words)
    {
        if (result != source) a.mov(result, source);
    }
    else
    {
        a.movsxd(result, source.r32());
    }
}

void extend_source_for_slow_path(const x86::Gp &source)
{
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
        if (gpr_host(slot) == source.r64()) emit_extensions(g_registers.narrow & (uint32_t{1} << slot));
}

x86::Vec source_fpr(uint8_t fpr, FprWidth width)
{
    return xmm_host(find_source(fpr_value(fpr, width)));
}

x86::Vec result_fpr(uint8_t fpr, FprWidth width)
{
    return xmm_host(find_result(fpr_value(fpr, width)));
}

void emit_word_checks(
    const RegisterMap &registers, const RegisterMap &target, uint32_t words_needed, const asmjit::Label &mismatch)
{
    auto &a = assembler();
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
    {
        if (!(words_needed & (uint32_t{1} << slot))) continue;
        const auto source = registers.find(target.values[slot]);
        if (source >= 0 && (registers.words & (uint32_t{1} << source))) continue;
        if (source >= 0)
        {
            a.movsxd(x86::r8, gpr_host(source).r32());
            a.cmp(x86::r8, gpr_host(source));
        }
        else
        {
            const auto *const address = gpr_address(target.values[slot]);
            a.movsxd(x86::r8, state_mem(address, 4));
            a.cmp(x86::r8, state_mem(address, 8));
        }
        a.jne(mismatch);
    }
}

void emit_register_loads(const RegisterMap &registers)
{
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (registers.values[slot] != value_none) emit_load(slot, registers.values[slot]);
}

static void emit_move(int32_t to, int32_t from)
{
    if (to < gpr_slot_count)
        assembler().mov(gpr_host(to), gpr_host(from));
    else
        assembler().movaps(xmm_host(to), xmm_host(from));
}

static void emit_swap(int32_t first, int32_t second)
{
    auto &a = assembler();
    if (first < gpr_slot_count)
    {
        a.xchg(gpr_host(first), gpr_host(second));
        return;
    }
    a.movaps(x86::xmm0, xmm_host(first));
    a.movaps(xmm_host(first), xmm_host(second));
    a.movaps(xmm_host(second), x86::xmm0);
}

void emit_register_transfer(const RegisterMap &from, const RegisterMap &to)
{
    set_current_registers(from);
    // This has to come first, since loads can read an FPR that is a part of a modified one.
    uint32_t stores = 0;
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
    {
        if (!(from.dirty & (uint32_t{1} << slot))) continue;
        const auto target = to.find(from.values[slot]);
        if (target < 0 || !(to.dirty & (uint32_t{1} << target))) stores |= uint32_t{1} << slot;
    }
    emit_stores(stores);
    // The remaining ones only have to be extended if the target expects that.
    uint32_t extensions = 0;
    for (int32_t slot = 0; slot < gpr_slot_count; ++slot)
    {
        if (!(from.narrow & ~stores & (uint32_t{1} << slot))) continue;
        const auto target = to.find(from.values[slot]);
        if (target >= 0 && !(to.narrow & (uint32_t{1} << target))) extensions |= uint32_t{1} << slot;
    }
    emit_extensions(extensions);

    // The slots that still have to be moved into each slot, or -1.
    std::array<int32_t, register_slot_count> sources;
    uint32_t loads = 0;
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
    {
        const auto value = to.values[slot];
        sources[slot] = value == value_none ? -1 : from.find(value);
        if (value != value_none && sources[slot] < 0) loads |= uint32_t{1} << slot;
        if (sources[slot] == slot) sources[slot] = -1;
    }
    while (true)
    {
        const auto is_pending = [](int32_t source) { return source >= 0; };
        const auto pending = std::ranges::find_if(sources, is_pending);
        if (pending == sources.end()) break;

        // Start with slots whose own value isn't needed anymore. If there are none, the moves form a cycle.
        auto slot = static_cast<int32_t>(pending - sources.begin());
        bool is_cycle = true;
        for (int32_t i = 0; i < register_slot_count && is_cycle; ++i)
        {
            if (sources[i] < 0 || std::ranges::contains(sources, i)) continue;
            slot = i;
            is_cycle = false;
        }
        const auto source = std::exchange(sources[slot], -1);
        if (!is_cycle)
        {
            emit_move(slot, source);
            continue;
        }
        emit_swap(slot, source);
        std::ranges::replace(sources, slot, source);
        if (sources[source] == source) sources[source] = -1;
    }
    for (int32_t slot = 0; slot < register_slot_count; ++slot)
        if (loads & (uint32_t{1} << slot)) emit_load(slot, to.values[slot]);
    set_current_registers(to);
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
    const auto matching = g_registers.matching(target);
    const auto stores = g_registers.dirty & ~(matching & target.dirty);
    emit_stores(stores);
    g_registers.dirty &= ~stores;
    g_registers.narrow &= ~stores;
    const auto extensions = g_registers.narrow & matching & ~target.narrow;
    emit_extensions(extensions);
    g_registers.narrow &= ~extensions;
}

void flush_registers()
{
    clean_registers();
    g_registers = {};
}
} // namespace Core::Dynarec
