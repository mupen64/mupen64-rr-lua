/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "RegCache.hpp"
#include "R4300/x86_64/Assemble.hpp"
#include <R4300/InstructionDecode.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/Dynarec/RegCache.hpp>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
using x86::gpd;
using x86::gpq;

namespace
{
constexpr int32_t max_liveness_slots = 1280;
constexpr uint32_t all_gpr_mask = 0xFFFFFFFEu;

struct RegisterCacheInternal
{
    int64_t *reg_content[cache_register_slots]{};
    R4300::precomp_instr *last_access[cache_register_slots]{};
    R4300::precomp_instr *free_since[cache_register_slots]{};
    bool dirty[cache_register_slots]{};
    bool cop1_checked{};
    bool cop1_checked_this_instr{};
    bool suppress_metadata{};
    const R4300::precomp_instr *liveness_block_base{};
    int32_t liveness_start{};
    int32_t liveness_end{};
    std::array<uint32_t, max_liveness_slots> live_before{};
    std::array<uint16_t, max_liveness_slots> entry_dirty{};
    std::array<uint16_t, max_liveness_slots> entry_dirty_xmm{};

    // XMM FPR cache (xmm4..xmm15). Uses R10 as scratch for memory loads/stores so R8/R9 survive.
    R4300::precomp_instr *xmm_last_access[xmm_cache_count]{};
    R4300::precomp_instr *xmm_free_since[xmm_cache_count]{};
    uint8_t xmm_fpr[xmm_cache_count]{};
    FprWidth xmm_width[xmm_cache_count]{};
    bool xmm_dirty[xmm_cache_count]{};
};

RegisterCacheInternal g_reg_cachei;

uint8_t encode_needed_xmm(uint8_t fpr, FprWidth width)
{
    return static_cast<uint8_t>((width == FprWidth::Double ? 33u : 1u) + fpr);
}

// Conservative across both Status.FR=0 and Status.FR=1 (including the legacy FR=0 odd-double mapping).
bool fpr_slots_may_alias(uint8_t n1, FprWidth w1, uint8_t n2, FprWidth w2)
{
    if (w1 == FprWidth::Single && w2 == FprWidth::Single) return n1 == n2;
    return (n1 >> 1) == (n2 >> 1);
}

void emit_load_fpr_to_xmm(const Xmm &xmm, uint8_t fpr, FprWidth width)
{
    auto &a = assembler();
    if (fpr == 0)
    {
        if (width == FprWidth::Double)
            a.movsd(xmm, state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 8));
        else
            a.movss(xmm, state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 4));
        return;
    }
    if (width == FprWidth::Double)
    {
        a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_double[fpr], 8));
        a.movsd(xmm, x86::qword_ptr(x86::r10));
    }
    else
    {
        a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_simple[fpr], 8));
        a.movss(xmm, x86::dword_ptr(x86::r10));
    }
}

void emit_store_xmm_to_fpr(const Xmm &xmm, uint8_t fpr, FprWidth width)
{
    auto &a = assembler();
    if (fpr == 0)
    {
        if (width == FprWidth::Double)
            a.movsd(state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 8), xmm);
        else
            a.movss(state_mem(&R4300::g_state.reg_cop1_fgr_64[0], 4), xmm);
        return;
    }
    if (width == FprWidth::Double)
    {
        a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_double[fpr], 8));
        a.movsd(x86::qword_ptr(x86::r10), xmm);
    }
    else
    {
        a.mov(x86::r10, state_mem(&R4300::g_state.reg_cop1_simple[fpr], 8));
        a.movss(x86::dword_ptr(x86::r10), xmm);
    }
}

void free_fpr_slot(int32_t slot)
{
    if (!g_reg_cachei.suppress_metadata)
    {
        R4300::precomp_instr *last = g_reg_cachei.xmm_last_access[slot] ? g_reg_cachei.xmm_last_access[slot] + 1
                                                                        : g_reg_cachei.xmm_free_since[slot];
        const uint8_t encoded = g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_dirty[slot]
                                    ? encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot])
                                    : 0;
        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_xmm[slot] = encoded;
            ++last;
        }
    }

    if (!g_reg_cachei.xmm_last_access[slot])
    {
        g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
        return;
    }

    if (g_reg_cachei.xmm_dirty[slot])
    {
        emit_store_xmm_to_fpr(
            x86::xmm(xmm_cache_first + slot), g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
        g_reg_cachei.xmm_dirty[slot] = false;
    }
    g_reg_cachei.xmm_last_access[slot] = nullptr;
    g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
}

int32_t pick_victim_xmm()
{
    int32_t best = 0;
    int32_t best_tier = 4;
    uintptr_t best_access = UINTPTR_MAX;

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        const auto *access = g_reg_cachei.xmm_last_access[slot];
        int32_t tier;
        if (!access)
            tier = 0; // Free slot.
        else if (access < g_recomp.dst)
            tier = g_reg_cachei.xmm_dirty[slot] ? 2 : 1; // Clean before dirty.
        else
            tier = 3; // Touched by current instruction.

        const auto access_key = reinterpret_cast<uintptr_t>(access);
        if (tier < best_tier || (tier == best_tier && access_key < best_access))
        {
            best_tier = tier;
            best_access = access_key;
            best = slot;
        }
    }
    return best;
}

bool is_branch_or_jump(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case JR:
    case JALR:
    case BLTZ:
    case BGEZ:
    case BLTZL:
    case BGEZL:
    case BLTZAL:
    case BGEZAL:
    case BLTZALL:
    case BGEZALL:
    case BC1F:
    case BC1T:
    case BC1FL:
    case BC1TL:
    case J:
    case JAL:
    case BEQ:
    case BNE:
    case BLEZ:
    case BGTZ:
    case BEQL:
    case BNEL:
    case BLEZL:
    case BGTZL:
        return true;
    default:
        return false;
    }
}

int32_t gpr_index_from_addr(const int64_t *addr)
{
    if (!addr || addr == &R4300::g_state.hi || addr == &R4300::g_state.lo) return -1;
    return static_cast<int32_t>(addr - R4300::g_state.reg);
}

uint32_t current_live_before_mask()
{
    if (!g_reg_cachei.liveness_block_base || !g_recomp.dst) return all_gpr_mask;
    const auto index = static_cast<int32_t>(g_recomp.dst - g_reg_cachei.liveness_block_base);
    if (index < g_reg_cachei.liveness_start || index >= g_reg_cachei.liveness_end) return all_gpr_mask;
    return g_reg_cachei.live_before[static_cast<size_t>(index)];
}

bool is_reg_dead_before_current(int32_t host)
{
    const auto *access = g_reg_cachei.last_access[host];
    if (!access || access >= g_recomp.dst) return false;
    const int32_t gpr = gpr_index_from_addr(g_reg_cachei.reg_content[host]);
    if (gpr <= 0) return false;
    return (current_live_before_mask() & (uint32_t{1} << gpr)) == 0;
}

int32_t pick_victim_register()
{
    int32_t best = -1;
    int32_t best_tier = 5;
    uintptr_t best_access = UINTPTR_MAX;

    for (const int32_t host : cache_registers)
    {
        const auto *access = g_reg_cachei.last_access[host];

        int32_t tier;
        if (!access)
        {
            tier = 0; // Free slot.
        }
        else if (access < g_recomp.dst)
        {
            if (is_reg_dead_before_current(host))
                tier = 1; // Dead guest register (no write-back needed even if dirty).
            else if (!g_reg_cachei.dirty[host])
                tier = 2; // Clean cached register (no write-back needed).
            else
                tier = 3; // Dirty live register.
        }
        else
        {
            tier = 4; // Touched by current instruction.
        }

        const auto access_key = reinterpret_cast<uintptr_t>(access);
        if (tier < best_tier || (tier == best_tier && access_key < best_access))
        {
            best_tier = tier;
            best_access = access_key;
            best = host;
        }
    }

    return best;
}
} // namespace

void clear_block_liveness()
{
    g_reg_cachei.liveness_block_base = nullptr;
    g_reg_cachei.liveness_start = 0;
    g_reg_cachei.liveness_end = 0;
}

void analyze_block_liveness(const int32_t *source, const R4300::precomp_block &block, int32_t start)
{
    clear_block_liveness();
    if (!source || !block.block || start < 0 || start >= max_liveness_slots) return;

    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    const bool restricted = block.start == 0xa4000000 || block.start >= 0xc0000000 || block.end < 0x80000000;
    const bool mapped = block.start >= 0xc0000000 || block.end < 0x80000000;

    std::array<R4300::InstructionOpcode, max_liveness_slots> opcodes{};
    int32_t i = start;
    int32_t finished = 0;
    for (; finished != 2 && i < max_liveness_slots; ++i)
    {
        const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[i]));
        opcodes[static_cast<size_t>(i)] = op;

        if (i >= length - 2 + (length >> 2)) finished = 2;
        if (i >= (length - 1) && restricted) finished = 2;
        if (op == R4300::InstructionOpcode::ERET || finished == 1) finished = 2;
        if ((op == R4300::InstructionOpcode::J || op == R4300::InstructionOpcode::JR) && !(i >= (length - 1) && mapped))
            finished = 1;
    }

    const int32_t end = i;
    uint32_t live = all_gpr_mask;
    auto gpr_bit = [](uint32_t reg) -> uint32_t { return reg ? (uint32_t{1} << reg) : 0u; };

    for (int32_t idx = end - 1; idx >= start; --idx)
    {
        // Delay slots exit via the preceding branch/jump, so all registers are live after them.
        if (idx > start && is_branch_or_jump(opcodes[static_cast<size_t>(idx - 1)])) live = all_gpr_mask;

        const uint32_t word = static_cast<uint32_t>(source[idx]);
        const uint32_t rs = (word >> 21) & 0x1Fu;
        const uint32_t rt = (word >> 16) & 0x1Fu;
        const uint32_t rd = (word >> 11) & 0x1Fu;

        using enum R4300::InstructionOpcode;
        uint32_t uses = 0;
        uint32_t defs = 0;
        bool barrier = false;

        switch (opcodes[static_cast<size_t>(idx)])
        {
        case NOP:
        case SYNC:
        case CACHE:
            break;
        case ADDU:
        case SUBU:
        case AND:
        case OR:
        case XOR:
        case NOR:
        case SLT:
        case SLTU:
        case DADDU:
        case DSUBU:
        case SLLV:
        case SRLV:
        case SRAV:
        case DSLLV:
        case DSRLV:
        case DSRAV:
            uses = gpr_bit(rs) | gpr_bit(rt);
            defs = gpr_bit(rd);
            break;
        case SLL:
        case SRL:
        case SRA:
        case DSLL:
        case DSRL:
        case DSRA:
        case DSLL32:
        case DSRL32:
        case DSRA32:
            uses = gpr_bit(rt);
            defs = gpr_bit(rd);
            break;
        case MFHI:
        case MFLO:
            defs = gpr_bit(rd);
            break;
        case MTHI:
        case MTLO:
            uses = gpr_bit(rs);
            break;
        case MULT:
        case MULTU:
        case DIV:
        case DIVU:
        case DMULT:
        case DMULTU:
        case DDIV:
        case DDIVU:
            uses = gpr_bit(rs) | gpr_bit(rt);
            break;
        case ADDIU:
        case SLTI:
        case SLTIU:
        case ANDI:
        case ORI:
        case XORI:
        case DADDIU:
            uses = gpr_bit(rs);
            defs = gpr_bit(rt);
            break;
        case LUI:
            defs = gpr_bit(rt);
            break;
        default:
            barrier = true;
            break;
        }

        live = barrier ? all_gpr_mask : ((live & ~defs) | uses);
        g_reg_cachei.live_before[static_cast<size_t>(idx)] = live;
    }

    g_reg_cachei.liveness_block_base = block.block;
    g_reg_cachei.liveness_start = start;
    g_reg_cachei.liveness_end = end;
}

void begin_instruction_cop1_state()
{
    if (!g_reg_cachei.cop1_checked_this_instr) g_reg_cachei.cop1_checked = false;
    g_reg_cachei.cop1_checked_this_instr = false;
}

bool try_skip_cop1_check()
{
    if (g_reg_cachei.cop1_checked)
    {
        if (!g_reg_cachei.cop1_checked_this_instr && !g_reg_cachei.suppress_metadata)
            g_recomp.dst->reg_cache_infos.need_cop1_check = true;
        g_reg_cachei.cop1_checked_this_instr = true;
        return true;
    }
    g_reg_cachei.cop1_checked = true;
    g_reg_cachei.cop1_checked_this_instr = true;
    return false;
}

void init_cache(R4300::precomp_instr *start)
{
    init_register_cache(cache_registers, g_reg_cachei.last_access, g_reg_cachei.free_since, start);
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        g_reg_cachei.xmm_last_access[slot] = nullptr;
        g_reg_cachei.xmm_free_since[slot] = start;
        g_reg_cachei.xmm_dirty[slot] = false;
    }
    g_reg_cachei.cop1_checked = false;
    g_reg_cachei.cop1_checked_this_instr = false;
    g_reg_cachei.suppress_metadata = false;
    clear_block_liveness();
}

void flush_aliasing_fprs(uint8_t fpr, FprWidth width)
{
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot]) continue;
        if (g_reg_cachei.xmm_fpr[slot] == fpr && g_reg_cachei.xmm_width[slot] == width) continue;
        if (fpr_slots_may_alias(fpr, width, g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]))
            free_fpr_slot(slot);
    }
}

Xmm allocate_fpr(uint8_t fpr, FprWidth width)
{
    flush_aliasing_fprs(fpr, width);

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_fpr[slot] == fpr &&
            g_reg_cachei.xmm_width[slot] == width)
        {
            if (!g_reg_cachei.suppress_metadata)
            {
                const uint8_t encoded = encode_needed_xmm(fpr, width);
                for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                    instr->reg_cache_infos.needed_xmm[slot] = encoded;
            }
            g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
            return x86::xmm(xmm_cache_first + slot);
        }
    }

    const int32_t slot = pick_victim_xmm();
    if (g_reg_cachei.xmm_last_access[slot])
        free_fpr_slot(slot);
    else if (!g_reg_cachei.suppress_metadata)
    {
        for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
            g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
    }
    else
    {
        g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
    }

    g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    g_reg_cachei.xmm_fpr[slot] = fpr;
    g_reg_cachei.xmm_width[slot] = width;
    g_reg_cachei.xmm_dirty[slot] = false;
    emit_load_fpr_to_xmm(x86::xmm(xmm_cache_first + slot), fpr, width);
    return x86::xmm(xmm_cache_first + slot);
}

Xmm allocate_fpr_w(uint8_t fpr, FprWidth width)
{
    flush_aliasing_fprs(fpr, width);

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_fpr[slot] == fpr &&
            g_reg_cachei.xmm_width[slot] == width)
        {
            if (!g_reg_cachei.suppress_metadata)
            {
                for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                    instr->reg_cache_infos.needed_xmm[slot] = 0;
            }
            g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
            g_reg_cachei.xmm_dirty[slot] = true;
            return x86::xmm(xmm_cache_first + slot);
        }
    }

    const int32_t slot = pick_victim_xmm();
    if (g_reg_cachei.xmm_last_access[slot])
        free_fpr_slot(slot);
    else if (!g_reg_cachei.suppress_metadata)
    {
        for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
            g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
    }
    else
    {
        g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
    }

    g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    g_reg_cachei.xmm_fpr[slot] = fpr;
    g_reg_cachei.xmm_width[slot] = width;
    g_reg_cachei.xmm_dirty[slot] = true;
    return x86::xmm(xmm_cache_first + slot);
}

Xmm reserve_fpr_w(uint8_t fpr, FprWidth width)
{
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_fpr[slot] == fpr &&
            g_reg_cachei.xmm_width[slot] == width)
        {
            return x86::xmm(xmm_cache_first + slot);
        }
    }

    const int32_t slot = pick_victim_xmm();
    if (g_reg_cachei.xmm_last_access[slot]) free_fpr_slot(slot);
    return x86::xmm(xmm_cache_first + slot);
}

void commit_fpr_w(const Xmm &xmm, uint8_t fpr, FprWidth width)
{
    const int32_t slot = static_cast<int32_t>(xmm.id()) - xmm_cache_first;
    assert(slot >= 0 && slot < xmm_cache_count);
    if (g_reg_cachei.xmm_last_access[slot])
    {
        assert(g_reg_cachei.xmm_fpr[slot] == fpr && g_reg_cachei.xmm_width[slot] == width);
        if (!g_reg_cachei.suppress_metadata)
        {
            for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                instr->reg_cache_infos.needed_xmm[slot] = 0;
        }
    }
    else if (!g_reg_cachei.suppress_metadata)
    {
        for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
            g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
    }
    else
    {
        g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
    }

    g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    g_reg_cachei.xmm_fpr[slot] = fpr;
    g_reg_cachei.xmm_width[slot] = width;
    g_reg_cachei.xmm_dirty[slot] = true;
}

void mark_fpr_dirty(const Xmm &xmm)
{
    const int32_t slot = static_cast<int32_t>(xmm.id()) - xmm_cache_first;
    if (slot >= 0 && slot < xmm_cache_count && g_reg_cachei.xmm_last_access[slot])
    {
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
        g_reg_cachei.xmm_dirty[slot] = true;
    }
}

static void free_register_impl(int32_t reg, bool allow_dead_drop);

static void free_register_no_drop(int32_t reg)
{
    free_register_impl(reg, false);
}

void free_all_registers()
{
    flush_register_cache(
        cache_registers, g_reg_cachei.last_access, g_reg_cachei.free_since, g_recomp.dst, free_register_no_drop);
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot])
            free_fpr_slot(slot);
        else
        {
            for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
                g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
        }
    }
    g_reg_cachei.cop1_checked = false;
    g_reg_cachei.cop1_checked_this_instr = false;
}

static void record_wrapper_input(int32_t host, int64_t *value)
{
    if (g_reg_cachei.suppress_metadata) return;
    const auto last = g_reg_cachei.last_access[host];
    for (auto *instr = last ? last + 1 : g_reg_cachei.free_since[host]; instr <= g_recomp.dst; ++instr)
        instr->reg_cache_infos.needed_register(host) = value;
}

void record_entry_dirty_registers()
{
    const auto index = g_recomp.dst - g_recomp.dst_block->block;
    if (index >= max_liveness_slots) return;
    uint16_t mask = 0;
    for (const auto host : cache_registers)
        if (g_reg_cachei.last_access[host] && g_reg_cachei.dirty[host]) mask |= 1u << host;
    g_reg_cachei.entry_dirty[index] = mask;

    uint16_t xmm_mask = 0;
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_dirty[slot]) xmm_mask |= 1u << slot;
    g_reg_cachei.entry_dirty_xmm[index] = xmm_mask;
}

void discard_loop_registers()
{
    for (const auto host : cache_registers) g_reg_cachei.dirty[host] = false;
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot) g_reg_cachei.xmm_dirty[slot] = false;
}

bool prepare_loop_link(R4300::precomp_instr &target)
{
    const auto index = &target - g_recomp.dst_block->block;
    auto &info = target.reg_cache_infos;
    if (index < g_reg_cachei.liveness_start || index >= max_liveness_slots || info.need_cop1_check) return false;

    bool mapped = false;
    uint16_t spill = 0;
    uint16_t used = 0;
    for (const auto host : cache_registers)
    {
        const auto last = g_reg_cachei.last_access[host];
        auto *value = last ? g_reg_cachei.reg_content[host] : nullptr;
        const bool dirty = last && g_reg_cachei.dirty[host];
        // The pending flush has not yet finished recording wrapper inputs.
        const auto first = last ? last + 1 : g_reg_cachei.free_since[host];
        auto *needed = first <= &target ? (dirty ? value : nullptr) : info.needed_register(host);
        if (needed && needed != value) return false;
        // A clean entry can discard its host value without ever writing it back.
        if (dirty && (!needed || !(g_reg_cachei.entry_dirty[index] & (1u << host)))) spill |= 1u << host;
        if (needed) used |= 1u << host;
        mapped |= needed != nullptr;
    }

    uint16_t xmm_spill = 0;
    uint16_t xmm_used = 0;
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        const auto last = g_reg_cachei.xmm_last_access[slot];
        const uint8_t encoded = last ? encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]) : 0;
        const bool dirty = last && g_reg_cachei.xmm_dirty[slot];
        const auto first = last ? last + 1 : g_reg_cachei.xmm_free_since[slot];
        const uint8_t needed = first <= &target ? (dirty ? encoded : 0) : info.needed_xmm[slot];
        if (needed && needed != encoded) return false;
        if (dirty && (!needed || !(g_reg_cachei.entry_dirty_xmm[index] & (1u << slot)))) xmm_spill |= 1u << slot;
        if (needed) xmm_used |= 1u << slot;
        mapped |= needed != 0;
    }

    if (!mapped) return false;
    // The link skips the target's wrapper, which makes it an access to the registers that the target expects. They have
    // to get loaded when entering the loop after their last access inside of it.
    for (const auto host : cache_registers)
    {
        if (!((spill | used) & (1u << host))) continue;
        record_wrapper_input(host, g_reg_cachei.reg_content[host]);
        g_reg_cachei.last_access[host] = g_recomp.dst;
        if (!(spill & (1u << host))) continue;
        assembler().mov(state_mem(g_reg_cachei.reg_content[host], 8), gpq(host));
        g_reg_cachei.dirty[host] = false;
    }
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!((xmm_spill | xmm_used) & (1u << slot))) continue;
        const uint8_t encoded = encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
        for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_xmm[slot] = encoded;
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
        if (!(xmm_spill & (1u << slot))) continue;
        emit_store_xmm_to_fpr(
            x86::xmm(xmm_cache_first + slot), g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
        g_reg_cachei.xmm_dirty[slot] = false;
    }
    return true;
}

void use_cached_registers()
{
    for (const auto host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || !g_reg_cachei.reg_content[host]) continue;
        record_wrapper_input(host, g_reg_cachei.reg_content[host]);
        g_reg_cachei.last_access[host] = g_recomp.dst;
    }
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot]) continue;
        const uint8_t encoded = encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
        for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_xmm[slot] = encoded;
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    }
}

void write_back_registers_for_call()
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || !g_reg_cachei.dirty[host]) continue;

        record_wrapper_input(host, g_reg_cachei.reg_content[host]);
        g_reg_cachei.last_access[host] = g_recomp.dst;
        assembler().mov(state_mem(g_reg_cachei.reg_content[host], 8), gpq(host));
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot] || !g_reg_cachei.xmm_dirty[slot]) continue;

        if (!g_reg_cachei.suppress_metadata)
        {
            const uint8_t encoded = encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
            for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                instr->reg_cache_infos.needed_xmm[slot] = encoded;
        }
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
        emit_store_xmm_to_fpr(
            x86::xmm(xmm_cache_first + slot), g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
    }
}

void reload_registers_after_call(const int64_t *overwritten)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host]) continue;
        if (!g_reg_cachei.reg_content[host] || g_reg_cachei.reg_content[host] == overwritten) continue;

        assembler().mov(gpq(host), state_mem(g_reg_cachei.reg_content[host], 8));
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot]) continue;
        emit_load_fpr_to_xmm(
            x86::xmm(xmm_cache_first + slot), g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
    }
}

static void free_register_impl(int32_t reg, bool allow_dead_drop)
{
    const bool spill = g_reg_cachei.last_access[reg] && g_reg_cachei.dirty[reg] &&
                       !(allow_dead_drop && is_reg_dead_before_current(reg));
    record_wrapper_input(reg, spill ? g_reg_cachei.reg_content[reg] : nullptr);
    if (spill) assembler().mov(state_mem(g_reg_cachei.reg_content[reg], 8), gpq(reg));
    g_reg_cachei.last_access[reg] = nullptr;
    g_reg_cachei.free_since[reg] = g_recomp.dst + 1;
}

void free_register(const x86::Gp &reg)
{
    free_register_impl(static_cast<int32_t>(reg.id()), true);
}

enum class Access
{
    Read,
    Write,
    ReadWrite,
};

static int32_t acquire_register(int64_t *addr, Access access, int32_t fixed = -1)
{
    auto &a = assembler();
    const bool load = access != Access::Write;
    bool dirty = access != Access::Read;
    assert(!dirty || (addr && addr != R4300::g_state.reg));

    // A null address requests an unbacked scratch register.
    if (addr)
    {
        for (const int32_t host : cache_registers)
        {
            if (!g_reg_cachei.last_access[host] || g_reg_cachei.reg_content[host] != addr) continue;

            // Entry before a read needs the old value, even if the same
            // instruction subsequently overwrites it or moves it to a fixed host.
            record_wrapper_input(host, load ? addr : nullptr);
            dirty |= g_reg_cachei.dirty[host];
            if (fixed < 0 || fixed == host)
            {
                g_reg_cachei.last_access[host] = g_recomp.dst;
                g_reg_cachei.dirty[host] = dirty;
                return host;
            }

            free_register_impl(fixed, true);
            if (load) a.mov(gpq(fixed), gpq(host));
            g_reg_cachei.last_access[host] = nullptr;
            g_reg_cachei.free_since[host] = g_recomp.dst + 1;
            g_reg_cachei.last_access[fixed] = g_recomp.dst;
            g_reg_cachei.reg_content[fixed] = addr;
            g_reg_cachei.dirty[fixed] = dirty;
            return fixed;
        }
    }

    const int32_t host = fixed < 0 ? pick_victim_register() : fixed;
    free_register_impl(host, true);
    g_reg_cachei.last_access[host] = g_recomp.dst;
    g_reg_cachei.reg_content[host] = addr;
    g_reg_cachei.dirty[host] = dirty;
    if (load && addr)
    {
        if (addr == R4300::g_state.reg)
            a.xor_(gpd(host), gpd(host));
        else
            a.mov(gpq(host), state_mem(addr, 8));
    }
    return host;
}

x86::Gp allocate_register(int64_t *addr)
{
    return gpq(acquire_register(addr, Access::Read));
}

x86::Gp allocate_register_w(int64_t *addr)
{
    return gpq(acquire_register(addr, Access::Write));
}

x86::Gp reserve_register_w(int64_t *addr)
{
    assert(addr && addr != R4300::g_state.reg);
    for (const int32_t host : cache_registers)
    {
        if (g_reg_cachei.last_access[host] && g_reg_cachei.reg_content[host] == addr) return gpq(host);
    }

    const int32_t host = pick_victim_register();
    free_register_impl(host, true);
    return gpq(host);
}

void commit_register_w(const x86::Gp &reg, int64_t *addr)
{
    const auto host = static_cast<int32_t>(reg.id());
    assert(addr && addr != R4300::g_state.reg);
    if (g_reg_cachei.last_access[host])
    {
        assert(g_reg_cachei.reg_content[host] == addr);
        record_wrapper_input(host, nullptr);
    }
    else
    {
        free_register_impl(host, true);
    }

    g_reg_cachei.last_access[host] = g_recomp.dst;
    g_reg_cachei.reg_content[host] = addr;
    g_reg_cachei.dirty[host] = true;
}

void allocate_register_manually(const x86::Gp &reg, int64_t *addr)
{
    acquire_register(addr, Access::Read, static_cast<int32_t>(reg.id()));
}

void allocate_register_manually_w(const x86::Gp &reg, int64_t *addr, bool load)
{
    acquire_register(addr, load ? Access::ReadWrite : Access::Write, static_cast<int32_t>(reg.id()));
}

void build_wrappers(R4300::precomp_instr *instr, int32_t start, int32_t end, R4300::precomp_block *block)
{
    for (int32_t i = start; i < end; i++)
    {
        bool need_wrapper = instr[i].reg_cache_infos.need_cop1_check;
        if (!need_wrapper)
        {
            for (const int32_t reg : cache_registers)
            {
                if (instr[i].reg_cache_infos.needed_register(reg) != nullptr)
                {
                    need_wrapper = true;
                    break;
                }
            }
        }
        if (!need_wrapper)
        {
            for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
            {
                if (instr[i].reg_cache_infos.needed_xmm[slot] != 0)
                {
                    need_wrapper = true;
                    break;
                }
            }
        }
        instr[i].reg_cache_infos.need_map = need_wrapper;
        if (need_wrapper) build_wrapper(&instr[i], block);
    }
}

void simplify_access()
{
    g_recomp.dst->local_addr = current_code_length();
    for (const int32_t i : cache_registers) g_recomp.dst->reg_cache_infos.needed_register(i) = nullptr;
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot) g_recomp.dst->reg_cache_infos.needed_xmm[slot] = 0;
}

void set_cache_metadata_suppressed(bool suppressed)
{
    g_reg_cachei.suppress_metadata = suppressed;
}

CacheStateSnapshot save_cache_state()
{
    static_assert(CacheStateSnapshot::max_gpr_slots == cache_register_slots);
    static_assert(CacheStateSnapshot::max_xmm_slots == xmm_cache_count);
    CacheStateSnapshot snap;
    for (int32_t i = 0; i < cache_register_slots; ++i)
    {
        snap.reg_content[i] = g_reg_cachei.reg_content[i];
        snap.last_access[i] = g_reg_cachei.last_access[i];
        snap.free_since[i] = g_reg_cachei.free_since[i];
        snap.dirty[i] = g_reg_cachei.dirty[i];
    }
    snap.cop1_checked = g_reg_cachei.cop1_checked;
    snap.cop1_checked_this_instr = g_reg_cachei.cop1_checked_this_instr;
    for (int32_t i = 0; i < xmm_cache_count; ++i)
    {
        snap.xmm_last_access[i] = g_reg_cachei.xmm_last_access[i];
        snap.xmm_free_since[i] = g_reg_cachei.xmm_free_since[i];
        snap.xmm_fpr[i] = g_reg_cachei.xmm_fpr[i];
        snap.xmm_width[i] = g_reg_cachei.xmm_width[i];
        snap.xmm_dirty[i] = g_reg_cachei.xmm_dirty[i];
    }
    return snap;
}

void restore_cache_state(const CacheStateSnapshot &snap)
{
    for (int32_t i = 0; i < cache_register_slots; ++i)
    {
        g_reg_cachei.reg_content[i] = snap.reg_content[i];
        g_reg_cachei.last_access[i] = snap.last_access[i];
        g_reg_cachei.free_since[i] = snap.free_since[i];
        g_reg_cachei.dirty[i] = snap.dirty[i];
    }
    g_reg_cachei.cop1_checked = snap.cop1_checked;
    g_reg_cachei.cop1_checked_this_instr = snap.cop1_checked_this_instr;
    for (int32_t i = 0; i < xmm_cache_count; ++i)
    {
        g_reg_cachei.xmm_last_access[i] = snap.xmm_last_access[i];
        g_reg_cachei.xmm_free_since[i] = snap.xmm_free_since[i];
        g_reg_cachei.xmm_fpr[i] = snap.xmm_fpr[i];
        g_reg_cachei.xmm_width[i] = snap.xmm_width[i];
        g_reg_cachei.xmm_dirty[i] = snap.xmm_dirty[i];
    }
}

bool can_match_cache_state(const CacheStateSnapshot &target)
{
    for (const int32_t host : cache_registers)
    {
        if (!target.last_access[host]) continue;
        if (!g_reg_cachei.last_access[host] || g_reg_cachei.reg_content[host] != target.reg_content[host]) return false;
    }
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!target.xmm_last_access[slot]) continue;
        if (!g_reg_cachei.xmm_last_access[slot] || g_reg_cachei.xmm_fpr[slot] != target.xmm_fpr[slot] ||
            g_reg_cachei.xmm_width[slot] != target.xmm_width[slot])
            return false;
    }
    return true;
}

void emit_match_cache_state_spills(const CacheStateSnapshot &target)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || !g_reg_cachei.dirty[host]) continue;
        if (target.last_access[host] && target.dirty[host]) continue;
        assembler().mov(state_mem(g_reg_cachei.reg_content[host], 8), gpq(host));
    }
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot] || !g_reg_cachei.xmm_dirty[slot]) continue;
        if (target.xmm_last_access[slot] && target.xmm_dirty[slot]) continue;
        emit_store_xmm_to_fpr(
            x86::xmm(xmm_cache_first + slot), g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
    }
}

void retain_registers(const CacheStateSnapshot *annulled)
{
    // Entering the code between the last access and the branch only loads a clean register if something recorded that
    // it's needed there. The slot might have undone that, unless the value was written back in front of it.
    for (const auto host : cache_registers)
    {
        const auto *last = g_reg_cachei.last_access[host];
        auto *value = g_reg_cachei.reg_content[host];
        bool keep = last && value;
        if (keep && annulled)
            keep = annulled->last_access[host] && annulled->reg_content[host] == value &&
                   (annulled->dirty[host] || annulled->last_access[host] == last);
        if (!keep)
        {
            free_register_no_drop(host);
            continue;
        }
        if (!g_reg_cachei.dirty[host]) continue;
        record_wrapper_input(host, value);
        g_reg_cachei.last_access[host] = g_recomp.dst;
        assembler().mov(state_mem(value, 8), gpq(host));
        g_reg_cachei.dirty[host] = false;
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        const auto *last = g_reg_cachei.xmm_last_access[slot];
        const auto fpr = g_reg_cachei.xmm_fpr[slot];
        const auto width = g_reg_cachei.xmm_width[slot];
        bool keep = last != nullptr;
        if (keep && annulled)
            keep = annulled->xmm_last_access[slot] && annulled->xmm_fpr[slot] == fpr &&
                   annulled->xmm_width[slot] == width &&
                   (annulled->xmm_dirty[slot] || annulled->xmm_last_access[slot] == last);
        if (!keep)
        {
            free_fpr_slot(slot);
            continue;
        }
        if (!g_reg_cachei.xmm_dirty[slot]) continue;
        const uint8_t encoded = encode_needed_xmm(fpr, width);
        for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_xmm[slot] = encoded;
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
        emit_store_xmm_to_fpr(x86::xmm(xmm_cache_first + slot), fpr, width);
        g_reg_cachei.xmm_dirty[slot] = false;
    }
    g_reg_cachei.cop1_checked = false;
    g_reg_cachei.cop1_checked_this_instr = false;
}
} // namespace Core::Dynarec
