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
#include <cstddef>
#include <cstdint>

namespace
{
constexpr int32_t max_liveness_slots = 1280;
constexpr uint32_t all_gpr_mask = 0xFFFFFFFEu;

struct RegisterCacheInternal
{
    uintptr_t reg_content[cache_register_slots]{};
    precomp_instr *last_access[cache_register_slots]{};
    precomp_instr *free_since[cache_register_slots]{};
    bool dirty[cache_register_slots]{};
    int8_t r64[cache_register_slots]{};
    uintptr_t r0{};
    bool cop1_checked{};
    bool cop1_checked_this_instr{};
    const precomp_instr *liveness_block_base{};
    int32_t liveness_start{};
    int32_t liveness_end{};
    std::array<uint32_t, max_liveness_slots> live_before{};

    // XMM FPR cache (xmm4..xmm15). Uses R10 as scratch for memory loads/stores so R8/R9 survive.
    precomp_instr *xmm_last_access[xmm_cache_count]{};
    precomp_instr *xmm_free_since[xmm_cache_count]{};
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
    if (n1 == n2) return true;
    if (w1 == FprWidth::Double && w2 == FprWidth::Double)
    {
        if ((n1 & 1) && n2 == 2 * n1) return true;
        if ((n2 & 1) && n1 == 2 * n2) return true;
        return false;
    }
    const uint8_t s = w1 == FprWidth::Single ? n1 : n2;
    const uint8_t d = w1 == FprWidth::Double ? n1 : n2;
    if ((d & 1) == 0) return (s >> 1) == (d >> 1);
    return (s >> 1) == d;
}

void emit_load_fpr_to_xmm(int32_t xmm, uint8_t fpr, FprWidth width)
{
    if (fpr == 0)
    {
        if (width == FprWidth::Double)
            movsd_xmm_m64(xmm, &g_r4300.reg_cop1_fgr_64[0]);
        else
            movss_xmm_m32(xmm, &g_r4300.reg_cop1_fgr_64[0]);
        return;
    }
    if (width == FprWidth::Double)
    {
        mov_reg64_m64(R10, &g_r4300.reg_cop1_double[fpr]);
        movsd_xmm_preg64(xmm, R10);
    }
    else
    {
        mov_reg64_m64(R10, &g_r4300.reg_cop1_simple[fpr]);
        movss_xmm_preg64(xmm, R10);
    }
}

void emit_store_xmm_to_fpr(int32_t xmm, uint8_t fpr, FprWidth width)
{
    if (fpr == 0)
    {
        if (width == FprWidth::Double)
            movsd_m64_xmm(&g_r4300.reg_cop1_fgr_64[0], xmm);
        else
            movss_m32_xmm(&g_r4300.reg_cop1_fgr_64[0], xmm);
        return;
    }
    if (width == FprWidth::Double)
    {
        mov_reg64_m64(R10, &g_r4300.reg_cop1_double[fpr]);
        movsd_preg64_xmm(R10, xmm);
    }
    else
    {
        mov_reg64_m64(R10, &g_r4300.reg_cop1_simple[fpr]);
        movss_preg64_xmm(R10, xmm);
    }
}

void free_fpr_slot(int32_t slot)
{
    precomp_instr *last =
        g_reg_cachei.xmm_last_access[slot] ? g_reg_cachei.xmm_last_access[slot] + 1 : g_reg_cachei.xmm_free_since[slot];
    const uint8_t encoded = g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_dirty[slot]
                                ? encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot])
                                : 0;
    while (last <= g_recomp.dst)
    {
        last->reg_cache_infos.needed_xmm[slot] = encoded;
        ++last;
    }

    if (!g_reg_cachei.xmm_last_access[slot])
    {
        g_reg_cachei.xmm_free_since[slot] = g_recomp.dst + 1;
        return;
    }

    if (g_reg_cachei.xmm_dirty[slot])
    {
        emit_store_xmm_to_fpr(xmm_cache_first + slot, g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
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

bool is_branch_or_jump(InstructionOpcode op)
{
    using enum InstructionOpcode;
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

int32_t gpr_index_from_addr(uintptr_t addr)
{
    const auto base = reinterpret_cast<uintptr_t>(g_r4300.reg);
    if (addr < base || addr >= base + sizeof(g_r4300.reg)) return -1;
    const auto index = static_cast<int32_t>((addr - base) / sizeof(g_r4300.reg[0]));
    return index > 0 && index < 32 ? index : -1;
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

int32_t pick_victim_register(int32_t exclude = -1)
{
    const auto *locked = reinterpret_cast<precomp_instr *>(UINTPTR_MAX);
    int32_t best = -1;
    int32_t best_tier = 5;
    uintptr_t best_access = UINTPTR_MAX;

    for (const int32_t host : cache_registers)
    {
        if (host == exclude) continue;
        const auto *access = g_reg_cachei.last_access[host];
        if (access == locked) continue;

        const int8_t partner = g_reg_cachei.r64[host];
        if (access && partner != -1)
        {
            if (partner == exclude || g_reg_cachei.last_access[partner] == locked) continue;
        }

        int32_t tier;
        if (!access)
        {
            tier = 0; // Free slot.
        }
        else if (access < g_recomp.dst && (partner == -1 || g_reg_cachei.last_access[partner] < g_recomp.dst))
        {
            const bool is_dirty = g_reg_cachei.dirty[host] || (partner != -1 && g_reg_cachei.dirty[partner]);
            if (is_reg_dead_before_current(host) && (partner == -1 || is_reg_dead_before_current(partner)))
                tier = 1; // Dead guest register (no write-back needed even if dirty).
            else if (!is_dirty)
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

    return best >= 0 ? best : cache_registers[0];
}
} // namespace

void clear_block_liveness()
{
    g_reg_cachei.liveness_block_base = nullptr;
    g_reg_cachei.liveness_start = 0;
    g_reg_cachei.liveness_end = 0;
}

void analyze_block_liveness(const int32_t *source, const precomp_block &block, int32_t start)
{
    clear_block_liveness();
    if (!source || !block.block || start < 0 || start >= max_liveness_slots) return;

    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    const bool restricted = block.start == 0xa4000000 || block.start >= 0xc0000000 || block.end < 0x80000000;
    const bool mapped = block.start >= 0xc0000000 || block.end < 0x80000000;

    std::array<InstructionOpcode, max_liveness_slots> opcodes{};
    int32_t i = start;
    int32_t finished = 0;
    for (; finished != 2 && i < max_liveness_slots; ++i)
    {
        const auto op = identify_opcode(static_cast<uint32_t>(source[i]));
        opcodes[static_cast<size_t>(i)] = op;

        if (i >= length - 2 + (length >> 2)) finished = 2;
        if (i >= (length - 1) && restricted) finished = 2;
        if (op == InstructionOpcode::ERET || finished == 1) finished = 2;
        if ((op == InstructionOpcode::J || op == InstructionOpcode::JR) && !(i >= (length - 1) && mapped)) finished = 1;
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

        using enum InstructionOpcode;
        uint32_t uses = 0;
        uint32_t defs = 0;
        bool barrier = false;

        switch (opcodes[static_cast<size_t>(idx)])
        {
        case NOP:
        case SYNC:
        case CACHE:
            break;
        case ADD:
        case ADDU:
        case SUB:
        case SUBU:
        case AND:
        case OR:
        case XOR:
        case NOR:
        case SLT:
        case SLTU:
        case DADD:
        case DADDU:
        case DSUB:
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
        case ADDI:
        case ADDIU:
        case SLTI:
        case SLTIU:
        case ANDI:
        case ORI:
        case XORI:
        case DADDI:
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
        if (!g_reg_cachei.cop1_checked_this_instr) g_recomp.dst->reg_cache_infos.need_cop1_check = true;
        g_reg_cachei.cop1_checked_this_instr = true;
        return true;
    }
    g_reg_cachei.cop1_checked = true;
    g_reg_cachei.cop1_checked_this_instr = true;
    return false;
}

void init_cache(precomp_instr *start)
{
    dynarec_init_register_cache(cache_registers, g_reg_cachei.last_access, g_reg_cachei.free_since, start);
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        g_reg_cachei.xmm_last_access[slot] = nullptr;
        g_reg_cachei.xmm_free_since[slot] = start;
        g_reg_cachei.xmm_dirty[slot] = false;
    }
    g_reg_cachei.r0 = (uintptr_t)g_r4300.reg;
    g_reg_cachei.cop1_checked = false;
    g_reg_cachei.cop1_checked_this_instr = false;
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

int32_t allocate_fpr(uint8_t fpr, FprWidth width)
{
    flush_aliasing_fprs(fpr, width);

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_fpr[slot] == fpr &&
            g_reg_cachei.xmm_width[slot] == width)
        {
            const uint8_t encoded = encode_needed_xmm(fpr, width);
            for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                instr->reg_cache_infos.needed_xmm[slot] = encoded;
            g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
            return xmm_cache_first + slot;
        }
    }

    const int32_t slot = pick_victim_xmm();
    if (g_reg_cachei.xmm_last_access[slot])
        free_fpr_slot(slot);
    else
    {
        for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
            g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
    }

    g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    g_reg_cachei.xmm_fpr[slot] = fpr;
    g_reg_cachei.xmm_width[slot] = width;
    g_reg_cachei.xmm_dirty[slot] = false;
    emit_load_fpr_to_xmm(xmm_cache_first + slot, fpr, width);
    return xmm_cache_first + slot;
}

int32_t allocate_fpr_w(uint8_t fpr, FprWidth width)
{
    flush_aliasing_fprs(fpr, width);

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (g_reg_cachei.xmm_last_access[slot] && g_reg_cachei.xmm_fpr[slot] == fpr &&
            g_reg_cachei.xmm_width[slot] == width)
        {
            for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
                instr->reg_cache_infos.needed_xmm[slot] = 0;
            g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
            g_reg_cachei.xmm_dirty[slot] = true;
            return xmm_cache_first + slot;
        }
    }

    const int32_t slot = pick_victim_xmm();
    if (g_reg_cachei.xmm_last_access[slot])
        free_fpr_slot(slot);
    else
    {
        for (; g_reg_cachei.xmm_free_since[slot] <= g_recomp.dst; ++g_reg_cachei.xmm_free_since[slot])
            g_reg_cachei.xmm_free_since[slot]->reg_cache_infos.needed_xmm[slot] = 0;
    }

    g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
    g_reg_cachei.xmm_fpr[slot] = fpr;
    g_reg_cachei.xmm_width[slot] = width;
    g_reg_cachei.xmm_dirty[slot] = true;
    return xmm_cache_first + slot;
}

void mark_fpr_dirty(int32_t xmm)
{
    const int32_t slot = xmm - xmm_cache_first;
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
    dynarec_flush_register_cache(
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

static void write_back_register(int32_t host)
{
    if (g_reg_cachei.r64[host] == -1)
    {
        movsxd_reg64_reg32(host, host);
        mov_m64_reg64((void *)g_reg_cachei.reg_content[host], host);
    }
    else
    {
        mov_m32_reg32((void *)g_reg_cachei.reg_content[host], host);
    }
}

void write_back_registers_for_call()
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || !g_reg_cachei.dirty[host]) continue;

        for (auto *instr = g_reg_cachei.last_access[host] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(host) = (void *)g_reg_cachei.reg_content[host];
        g_reg_cachei.last_access[host] = g_recomp.dst;
        write_back_register(host);
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot] || !g_reg_cachei.xmm_dirty[slot]) continue;

        const uint8_t encoded = encode_needed_xmm(g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
        for (auto *instr = g_reg_cachei.xmm_last_access[slot] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_xmm[slot] = encoded;
        g_reg_cachei.xmm_last_access[slot] = g_recomp.dst;
        emit_store_xmm_to_fpr(xmm_cache_first + slot, g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
    }
}

void reload_registers_after_call(uintptr_t overwritten)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host]) continue;
        if (overwritten &&
            (g_reg_cachei.reg_content[host] == overwritten || g_reg_cachei.reg_content[host] == overwritten + 4))
            continue;

        mov_reg32_m32(host, (void *)g_reg_cachei.reg_content[host]);
    }

    for (int32_t slot = 0; slot < xmm_cache_count; ++slot)
    {
        if (!g_reg_cachei.xmm_last_access[slot]) continue;
        emit_load_fpr_to_xmm(xmm_cache_first + slot, g_reg_cachei.xmm_fpr[slot], g_reg_cachei.xmm_width[slot]);
    }
}

// this function frees a specific X86 GPR
static void free_register_impl(int32_t reg, bool allow_dead_drop)
{
    precomp_instr *last;

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1 &&
        (uintptr_t)g_reg_cachei.reg_content[reg] != (uintptr_t)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]] - 4)
    {
        free_register_impl(g_reg_cachei.r64[reg], allow_dead_drop);
        return;
    }

    const bool dead = allow_dead_drop && is_reg_dead_before_current(reg) &&
                      (g_reg_cachei.r64[reg] == -1 || is_reg_dead_before_current(g_reg_cachei.r64[reg]));

    if (g_reg_cachei.last_access[reg] != NULL)
        last = g_reg_cachei.last_access[reg] + 1;
    else
        last = g_reg_cachei.free_since[reg];

    while (last <= g_recomp.dst)
    {
        if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.dirty[reg] && !dead)
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
        else
            last->reg_cache_infos.needed_register(reg) = NULL;

        if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.r64[reg] != -1)
        {
            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]] && !dead)
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) = NULL;
        }

        last++;
    }
    if (g_reg_cachei.last_access[reg] == NULL)
    {
        g_reg_cachei.free_since[reg] = g_recomp.dst + 1;
        return;
    }

    if (g_reg_cachei.dirty[reg])
    {
        if (!dead)
        {
            write_back_register(reg);
            if (g_reg_cachei.r64[reg] != -1) write_back_register(g_reg_cachei.r64[reg]);
        }
        if (g_reg_cachei.r64[reg] != -1) g_reg_cachei.dirty[g_reg_cachei.r64[reg]] = 0;
        g_reg_cachei.dirty[reg] = 0;
    }
    g_reg_cachei.last_access[reg] = NULL;
    g_reg_cachei.free_since[reg] = g_recomp.dst + 1;
    if (g_reg_cachei.r64[reg] != -1)
    {
        g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
        g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
    }
}

void free_register(int32_t reg)
{
    free_register_impl(reg, true);
}

int32_t lru_register()
{
    return pick_victim_register();
}

int32_t lru_register_exc1(int32_t exc1)
{
    return pick_victim_register(exc1);
}

// this function finds a register to put the data contained in addr,
// if there was another value before it's cleanly removed of the
// register cache. After that, the register number is returned.
// If data are already cached, the function only returns the register number
int32_t allocate_register(uintptr_t addr)
{
    // is it already cached ?
    if (addr != 0)
    {
        for (const int32_t i : cache_registers)
        {
            if (g_reg_cachei.last_access[i] != NULL && (uintptr_t)g_reg_cachei.reg_content[i] == addr)
            {
                precomp_instr *last = g_reg_cachei.last_access[i] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                    last++;
                }
                g_reg_cachei.last_access[i] = g_recomp.dst;
                if (g_reg_cachei.r64[i] != -1)
                {
                    last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                    while (last <= g_recomp.dst)
                    {
                        last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) =
                            (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
                        last++;
                    }
                    g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                }

                return i;
            }
        }
    }

    const int32_t reg = pick_victim_register();

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 0;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, (void *)addr);
    }

    return reg;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the LSB part
int32_t allocate_64_register1(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? 0 : addr + 4);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 4;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return i;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

    return reg1;
}

// this function is similar to allocate_register except it loads
// a 64 bits value, and return the register number of the MSB part
int32_t allocate_64_register2(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register(addr);
                reg2 = allocate_register(g_reg_cachei.dirty[i] ? 0 : addr + 4);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;

                if (g_reg_cachei.dirty[i])
                {
                    g_reg_cachei.reg_content[reg2] = addr + 4;
                    g_reg_cachei.dirty[reg2] = 1;
                    mov_reg32_reg32(reg2, i);
                    sar_reg32_imm8(reg2, 31);
                }

                return reg2;
            }
        }
    }

    reg1 = allocate_register(addr);
    reg2 = allocate_register(addr + 4);
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;

    return reg2;
}

// Returns 1 for a pair, 0 for a known sign-extended 32-bit entry, and -1 to consult memory.
int32_t is64(uintptr_t addr)
{
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            // A clean standalone entry may hold only the low half of a 64-bit guest value,
            // so consult memory unless a 32-bit write in this block guaranteed sign extension.
            if (g_reg_cachei.r64[i] == -1) return g_reg_cachei.dirty[i] ? 0 : -1;
            return 1;
        }
    }
    return -1;
}

static int32_t allocate_register_for_write(uintptr_t addr, int32_t exclude)
{
    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = NULL;
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            g_reg_cachei.dirty[i] = 1;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) = NULL;
                    last++;
                }
                g_reg_cachei.free_since[g_reg_cachei.r64[i]] = g_recomp.dst + 1;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = NULL;
                g_reg_cachei.r64[i] = -1;
            }

            return i;
        }
    }

    const int32_t reg = pick_victim_register(exclude);

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 1;
    g_reg_cachei.r64[reg] = -1;

    return reg;
}

int32_t allocate_register_w(uintptr_t addr)
{
    return allocate_register_for_write(addr, -1);
}

static void set_64_register_state(int32_t reg1, int32_t reg2, uintptr_t addr, int32_t d);

void allocate_64_register_overwrite(uintptr_t addr, int32_t &low, int32_t &high)
{
    for (const int32_t host : cache_registers)
    {
        if (!g_reg_cachei.last_access[host] || g_reg_cachei.reg_content[host] != addr || g_reg_cachei.r64[host] == -1)
            continue;
        low = host;
        high = g_reg_cachei.r64[host];
        for (auto *instr = g_reg_cachei.last_access[low] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(low) = nullptr;
        for (auto *instr = g_reg_cachei.last_access[high] + 1; instr <= g_recomp.dst; ++instr)
            instr->reg_cache_infos.needed_register(high) = nullptr;
        set_64_register_state(low, high, addr, 1);
        return;
    }

    low = allocate_register_w(addr);
    high = allocate_register_for_write(addr + 4, low);
    set_64_register_state(low, high, addr, 1);
}

int32_t allocate_64_register1_w(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (g_reg_cachei.last_access[reg2]) free_register(reg2);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;
                g_reg_cachei.last_access[reg2] = g_recomp.dst;

                g_reg_cachei.reg_content[reg2] = addr + 4;
                g_reg_cachei.dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return i;
            }
            else
            {
                g_reg_cachei.last_access[i] = g_recomp.dst;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                g_reg_cachei.dirty[i] = g_reg_cachei.dirty[g_reg_cachei.r64[i]] = 1;
                return i;
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (g_reg_cachei.last_access[reg2])
        free_register(reg2);
    else
    {
        while (g_reg_cachei.free_since[reg2] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.dirty[reg2] = 1;

    return reg1;
}

int32_t allocate_64_register2_w(uintptr_t addr)
{
    int32_t reg1, reg2;

    // is it already cached as a 32 bits value ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            if (g_reg_cachei.r64[i] == -1)
            {
                allocate_register_w(addr);
                reg2 = lru_register();
                if (g_reg_cachei.last_access[reg2]) free_register(reg2);
                g_reg_cachei.r64[i] = reg2;
                g_reg_cachei.r64[reg2] = i;
                g_reg_cachei.last_access[reg2] = g_recomp.dst;

                g_reg_cachei.reg_content[reg2] = addr + 4;
                g_reg_cachei.dirty[reg2] = 1;
                mov_reg32_reg32(reg2, i);
                sar_reg32_imm8(reg2, 31);

                return reg2;
            }
            else
            {
                g_reg_cachei.last_access[i] = g_recomp.dst;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
                g_reg_cachei.dirty[i] = g_reg_cachei.dirty[g_reg_cachei.r64[i]] = 1;
                return g_reg_cachei.r64[i];
            }
        }
    }

    reg1 = allocate_register_w(addr);
    reg2 = lru_register();
    if (g_reg_cachei.last_access[reg2])
        free_register(reg2);
    else
    {
        while (g_reg_cachei.free_since[reg2] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg2]->reg_cache_infos.needed_register(reg2) = NULL;
            g_reg_cachei.free_since[reg2]++;
        }
    }
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.dirty[reg2] = 1;

    return reg2;
}

void set_register_state(int32_t reg, uintptr_t addr, int32_t d)
{
    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.r64[reg] = -1;
    g_reg_cachei.dirty[reg] = d;
}

static void set_64_register_state(int32_t reg1, int32_t reg2, uintptr_t addr, int32_t d)
{
    g_reg_cachei.last_access[reg1] = g_recomp.dst;
    g_reg_cachei.last_access[reg2] = g_recomp.dst;
    g_reg_cachei.reg_content[reg1] = addr;
    g_reg_cachei.reg_content[reg2] = addr + 4;
    g_reg_cachei.r64[reg1] = reg2;
    g_reg_cachei.r64[reg2] = reg1;
    g_reg_cachei.dirty[reg1] = d;
    g_reg_cachei.dirty[reg2] = d;
}

void lock_register(int32_t reg)
{
    free_register(reg);
    g_reg_cachei.last_access[reg] = (precomp_instr *)UINTPTR_MAX;
    g_reg_cachei.reg_content[reg] = 0;
}

void unlock_register(int32_t reg)
{
    g_reg_cachei.last_access[reg] = NULL;
}

void force_32(int32_t reg)
{
    if (g_reg_cachei.r64[reg] != -1)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            if (g_reg_cachei.dirty[reg])
                last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            else
                last->reg_cache_infos.needed_register(reg) = NULL;

            if (g_reg_cachei.dirty[g_reg_cachei.r64[reg]])
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
            else
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) = NULL;

            last++;
        }

        if (g_reg_cachei.dirty[reg])
        {
            // Collapsing a 64-bit pair down to a 32-bit value: the surviving low
            // half must be sign-extended (its former high half is discarded).
            // movsxd keeps the low 32 bits intact and sets the upper 32 to the
            // sign, so reg stays a valid live register afterwards.
            movsxd_reg64_reg32(reg, reg);
            mov_m64_reg64((void *)g_reg_cachei.reg_content[reg], reg);
            g_reg_cachei.dirty[reg] = 0;
        }
        g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
        g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
        g_reg_cachei.r64[reg] = -1;
    }
}

void allocate_register_manually(int32_t reg, uintptr_t addr)
{

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;
        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
                last++;
            }
            g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = g_recomp.dst;
        }
        return;
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;

                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) =
                        (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[i]];
                    last++;
                }
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = g_recomp.dst;
            }

            mov_reg32_reg32(reg, i);
            g_reg_cachei.last_access[reg] = g_recomp.dst;
            g_reg_cachei.r64[reg] = g_reg_cachei.r64[i];
            if (g_reg_cachei.r64[reg] != -1) g_reg_cachei.r64[g_reg_cachei.r64[reg]] = reg;
            g_reg_cachei.dirty[reg] = g_reg_cachei.dirty[i];
            g_reg_cachei.reg_content[reg] = g_reg_cachei.reg_content[i];
            g_reg_cachei.free_since[i] = g_recomp.dst + 1;
            g_reg_cachei.last_access[i] = NULL;

            return;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 0;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, (void *)addr);
    }
}

void allocate_register_manually_w(int32_t reg, uintptr_t addr, int32_t load)
{

    if (g_reg_cachei.last_access[reg] != NULL && g_reg_cachei.reg_content[reg] == addr)
    {
        precomp_instr *last = g_reg_cachei.last_access[reg] + 1;

        while (last <= g_recomp.dst)
        {
            last->reg_cache_infos.needed_register(reg) = (void *)g_reg_cachei.reg_content[reg];
            last++;
        }
        g_reg_cachei.last_access[reg] = g_recomp.dst;

        if (g_reg_cachei.r64[reg] != -1)
        {
            last = g_reg_cachei.last_access[g_reg_cachei.r64[reg]] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(g_reg_cachei.r64[reg]) =
                    (void *)g_reg_cachei.reg_content[g_reg_cachei.r64[reg]];
                last++;
            }
            g_reg_cachei.last_access[g_reg_cachei.r64[reg]] = NULL;
            g_reg_cachei.free_since[g_reg_cachei.r64[reg]] = g_recomp.dst + 1;
            g_reg_cachei.r64[reg] = -1;
        }
        g_reg_cachei.dirty[reg] = 1;
        return;
    }

    if (g_reg_cachei.last_access[reg])
        free_register(reg);
    else
    {
        while (g_reg_cachei.free_since[reg] <= g_recomp.dst)
        {
            g_reg_cachei.free_since[reg]->reg_cache_infos.needed_register(reg) = NULL;
            g_reg_cachei.free_since[reg]++;
        }
    }

    // is it already cached ?
    for (const int32_t i : cache_registers)
    {
        if (g_reg_cachei.last_access[i] != NULL && g_reg_cachei.reg_content[i] == addr)
        {
            precomp_instr *last = g_reg_cachei.last_access[i] + 1;

            while (last <= g_recomp.dst)
            {
                last->reg_cache_infos.needed_register(i) = (void *)g_reg_cachei.reg_content[i];
                last++;
            }
            g_reg_cachei.last_access[i] = g_recomp.dst;
            if (g_reg_cachei.r64[i] != -1)
            {
                last = g_reg_cachei.last_access[g_reg_cachei.r64[i]] + 1;
                while (last <= g_recomp.dst)
                {
                    last->reg_cache_infos.needed_register(g_reg_cachei.r64[i]) = NULL;
                    last++;
                }
                g_reg_cachei.free_since[g_reg_cachei.r64[i]] = g_recomp.dst + 1;
                g_reg_cachei.last_access[g_reg_cachei.r64[i]] = NULL;
                g_reg_cachei.r64[i] = -1;
            }

            if (load) mov_reg32_reg32(reg, i);
            g_reg_cachei.last_access[reg] = g_recomp.dst;
            g_reg_cachei.dirty[reg] = 1;
            g_reg_cachei.r64[reg] = -1;
            g_reg_cachei.reg_content[reg] = g_reg_cachei.reg_content[i];
            g_reg_cachei.free_since[i] = g_recomp.dst + 1;
            g_reg_cachei.last_access[i] = NULL;

            return;
        }
    }

    g_reg_cachei.last_access[reg] = g_recomp.dst;
    g_reg_cachei.reg_content[reg] = addr;
    g_reg_cachei.dirty[reg] = 1;
    g_reg_cachei.r64[reg] = -1;

    if (addr != 0 && load)
    {
        if (addr == g_reg_cachei.r0 || addr == g_reg_cachei.r0 + sizeof(uint32_t))
            xor_reg32_reg32(reg, reg);
        else
            mov_reg32_m32(reg, (void *)addr);
    }
}

void build_wrappers(precomp_instr *instr, int32_t start, int32_t end, precomp_block *block)
{
    for (int32_t i = start; i < end; i++)
    {
        bool need_wrapper = instr[i].reg_cache_infos.need_cop1_check;
        if (!need_wrapper)
        {
            for (const int32_t reg : cache_registers)
            {
                if (instr[i].reg_cache_infos.needed_register(reg) != NULL)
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
    g_recomp.dst->local_addr = g_dynarec.assembler.code_length;
    for (const int32_t i : cache_registers) g_recomp.dst->reg_cache_infos.needed_register(i) = NULL;
    for (int32_t slot = 0; slot < xmm_cache_count; ++slot) g_recomp.dst->reg_cache_infos.needed_xmm[slot] = 0;
}
