/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Emitters.hpp>
#include <R4300/x86_64/RegCache.hpp>
#include <Core.hpp>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace Core::Dynarec
{
namespace
{
bool is_coalesce_safe_alu(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case NOP:
    case SYNC:
    case CACHE:
    case ADDU:
    case SUBU:
    case ADDIU:
    case DADDU:
    case DSUBU:
    case DADDIU:
    case AND:
    case OR:
    case XOR:
    case NOR:
    case ANDI:
    case ORI:
    case XORI:
    case LUI:
    case SLL:
    case SRL:
    case SRA:
    case SLLV:
    case SRLV:
    case SRAV:
    case DSLL:
    case DSRL:
    case DSRA:
    case DSLL32:
    case DSRL32:
    case DSRA32:
    case DSLLV:
    case DSRLV:
    case DSRAV:
    case SLT:
    case SLTU:
    case SLTI:
    case SLTIU:
        return true;
    default:
        return false;
    }
}

bool is_coalesce_safe_branch(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case BEQ:
    case BNE:
    case BLEZ:
    case BGTZ:
    case BLTZ:
    case BGEZ:
        return true;
    default:
        return false;
    }
}

const CoalescedCountRun *find_coalesced_run(uint32_t addr)
{
    for (const auto &run : g_codegeni.coalesced_runs)
    {
        if (addr >= run.start_addr && addr < run.end_addr) return &run;
    }
    return nullptr;
}
} // namespace

void clear_block_coalesced_counts()
{
    g_codegeni.coalesced_runs.clear();
    g_codegeni.fused_mem_runs.clear();
    g_codegeni.active_run = nullptr;
    g_codegeni.pending_fallthrough.reset();
    g_codegeni.loop_countdown_addr = 0;
    g_codegeni.delay_slot_flag_pending = false;
}

static int32_t fused_mem_op_size(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    switch (op)
    {
    case LB:
    case LBU:
    case SB:
        return 1;
    case LH:
    case LHU:
    case SH:
        return 2;
    case LW:
    case SW:
    case LWC1:
    case SWC1:
        return 4;
    default:
        return 0;
    }
}

static bool is_fused_mem_opcode(R4300::InstructionOpcode op)
{
    return fused_mem_op_size(op) != 0;
}

static bool is_fused_mem_load_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == LB || op == LBU || op == LH || op == LHU || op == LW;
}

static bool is_fused_mem_store_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == SB || op == SH || op == SW || op == SWC1;
}

static bool is_fused_mem_fp_opcode(R4300::InstructionOpcode op)
{
    using enum R4300::InstructionOpcode;
    return op == LWC1 || op == SWC1;
}

const CodegenInternal::FusedMemRun *find_fused_mem_run(uint32_t addr)
{
    if (g_codegeni.loop_countdown_addr || g_codegeni.active_run || !R4300::g_state.fast_memory || g_ctx.tl_active())
        return nullptr;
    for (const auto &run : g_codegeni.fused_mem_runs)
    {
        if (addr >= run.start_addr && addr < run.end_addr) return &run;
    }
    return nullptr;
}

static void emit_interpret_run(const asmjit::Label &header)
{
    auto &a = assembler();
    a.lea(x86::rcx, x86::ptr(header));
    a.mov(state_mem(&g_state.runtime.run, 8), x86::rcx);
    mov_reg64_imm64(x86::rax, reinterpret_cast<uintptr_t>(interpret_run));
    call_reg64(x86::rax);
    a.ud2();
}

static void emit_run_header(const asmjit::Label &label, uint32_t start_addr, uint32_t end_addr)
{
    auto &a = assembler();
    bind(label);
    const RunHeader header{g_fragment.block, start_addr, end_addr};
    a.embed(&header, sizeof(header));
    const auto *const words = g_fragment.source + (start_addr - static_cast<uint32_t>(g_fragment.block->start)) / 4;
    a.embed(words, end_addr - start_addr);
}

void emit_fused_mem_check(
    const R4300::precomp_instr &instr, const CodegenInternal::FusedMemRun &run, const x86::Gp &base)
{
    auto &a = assembler();
    if (const auto offset =
            known_rdram_offset(run.min_disp, static_cast<uint32_t>(run.span), static_cast<uint32_t>(run.alignment - 1)))
    {
        a.mov(x86::r9d, *offset);
        return;
    }
    const int32_t adjusted_min = static_cast<int32_t>(static_cast<uint32_t>(run.min_disp) - 0x80000000u);
    a.lea(x86::r9d, x86::ptr(base, adjusted_min));
    a.cmp(x86::r9d, static_cast<int32_t>(sizeof(R4300::g_state.rdram)) - run.span);
    const auto slow = code_label();
    a.jae(slow);
    if (run.alignment > 1)
    {
        a.test(x86::r9b, static_cast<uint8_t>(run.alignment - 1));
        a.jne(slow);
    }
    {
        const SlowPath path{slow};
        const auto interpret = code_label();
        emit_find_mapped_call(base, run.min_disp, static_cast<uint32_t>(run.alignment - 1), run.has_stores);
        a.jnc(interpret);
        // The next page can be mapped to something else.
        a.mov(x86::r10d, x86::r9d);
        a.and_(x86::r10d, 0xFFF);
        a.cmp(x86::r10d, 0x1000 - run.span);
        a.jbe(path.continuation());
        bind(interpret);
        write_back_registers_for_call();
        emit_set_pc(static_cast<uint32_t>(instr.addr));
        const auto header = code_label();
        emit_interpret_run(header);
        emit_run_header(header, run.start_addr, run.end_addr);
    }
}

// Gets the RDRAM operand of an access in a fused run, whose checked base is in R9. Clobbers R10.
x86::Mem fused_mem_operand(const CodegenInternal::FusedMemRun &run, int32_t disp, int32_t size)
{
    const auto rdram = reinterpret_cast<uintptr_t>(R4300::g_state.rdram);
    const auto delta = static_cast<uint32_t>(disp - run.min_disp);
    // RDRAM is stored as host-endian words, so the offset of smaller accesses within their word is flipped.
    const auto flip = static_cast<uint32_t>(4 - size);
    if (!flip || run.alignment == 4) return indexed_mem(rdram + (delta ^ flip), x86::r9, size);

    // The offset within the word is only known at runtime.
    auto &a = assembler();
    lea_reg32_reg32_imm32(x86::r10, x86::r9, static_cast<int32_t>(delta));
    a.xor_(x86::r10d, flip);
    return indexed_mem(rdram, x86::r10, size);
}

void analyze_block_coalesced_counts(
    const int32_t *source, const R4300::precomp_block &block, int32_t start, int32_t end)
{
    clear_block_coalesced_counts();
    if (!g_params->cfg->is_compiled_jump_enabled || !source) return;

    // Mapped code and DMEM.
    if (block.start < 0x80000000 || block.start >= 0xc0000000 || block.start == 0xa4000000) return;

    int32_t i = start;
    // Start runs only after a safe branch's delay slot so last_addr == run.start_addr is guaranteed
    // (entering block.start via FIN_BLOCK fallthrough or start > 0 can leave last_addr stale).
    bool at_leader = false;
    while (i < end)
    {
        if (!at_leader)
        {
            const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[i]));
            if (is_coalesce_safe_branch(op) && i + 1 < end)
            {
                i += 2;
                at_leader = true;
                continue;
            }
            ++i;
            continue;
        }

        const int32_t run_start_idx = i;
        int32_t branch_count = 0;
        int32_t last_branch_delay_idx = -1;
        std::vector<uint32_t> taken_targets;

        while (i < end)
        {
            const auto word = static_cast<uint32_t>(source[i]);
            const auto op = R4300::identify_opcode(word);
            if (is_coalesce_safe_alu(op))
            {
                ++i;
                continue;
            }
            if (is_coalesce_safe_branch(op) && i + 1 < end &&
                is_coalesce_safe_alu(R4300::identify_opcode(static_cast<uint32_t>(source[i + 1]))))
            {
                const int16_t imm = static_cast<int16_t>(word & 0xFFFFu);
                const uint32_t branch_addr = block.start + static_cast<uint32_t>(i * 4);
                const uint32_t taken_addr = branch_addr + 4 + static_cast<uint32_t>(static_cast<int32_t>(imm) * 4);
                // prepare_block converts these into *_OUT.
                if (!R4300::is_local_address(block, taken_addr) || !R4300::is_local_address(block, branch_addr + 4))
                    break;
                taken_targets.push_back(taken_addr);
                last_branch_delay_idx = i + 1;
                ++branch_count;
                i += 2;
                continue;
            }
            break;
        }

        if (branch_count >= 2 && last_branch_delay_idx >= 0)
        {
            const uint32_t run_start = block.start + static_cast<uint32_t>(run_start_idx * 4);
            const uint32_t run_end = block.start + static_cast<uint32_t>((last_branch_delay_idx + 1) * 4);
            bool self_targeted = false;
            for (const uint32_t target : taken_targets)
            {
                if (target >= run_start && target < run_end)
                {
                    self_targeted = true;
                    break;
                }
            }
            if (!self_targeted)
            {
                g_codegeni.coalesced_runs.push_back({
                    run_start,
                    run_end,
                    static_cast<uint32_t>(block.start + static_cast<uint32_t>(last_branch_delay_idx * 4)),
                });
            }
            i = last_branch_delay_idx + 1;
            at_leader = true;
            continue;
        }

        if (i == run_start_idx)
        {
            const auto op = R4300::identify_opcode(static_cast<uint32_t>(source[i]));
            if (is_coalesce_safe_branch(op) && i + 1 < end)
            {
                i += 2;
                at_leader = true;
                continue;
            }
            ++i;
        }
        at_leader = false;
    }

    if (!R4300::g_state.fast_memory || g_ctx.tl_active()) return;

    // Collect local branch targets and delay slots so fused memory runs never swallow a branch target
    // or a delay slot instruction.
    std::vector<bool> blocked(static_cast<size_t>(end), false);
    for (int32_t idx = start; idx < end; ++idx)
    {
        const auto word = static_cast<uint32_t>(source[idx]);
        const auto op = R4300::identify_opcode(word);
        if (is_jump(op) || op == R4300::InstructionOpcode::ERET)
        {
            if (idx + 1 < end) blocked[static_cast<size_t>(idx + 1)] = true;
            if (op != R4300::InstructionOpcode::J && op != R4300::InstructionOpcode::JAL &&
                op != R4300::InstructionOpcode::JR && op != R4300::InstructionOpcode::JALR &&
                op != R4300::InstructionOpcode::ERET)
            {
                const int16_t imm = static_cast<int16_t>(word & 0xFFFFu);
                const uint32_t branch_addr = block.start + static_cast<uint32_t>(idx * 4);
                const uint32_t taken_addr = branch_addr + 4 + static_cast<uint32_t>(static_cast<int32_t>(imm) * 4);
                if (R4300::is_local_address(block, taken_addr))
                {
                    const auto target_idx = static_cast<int32_t>((taken_addr - block.start) / 4);
                    if (target_idx < end) blocked[static_cast<size_t>(target_idx)] = true;
                }
            }
        }
    }

    auto in_coalesced = [&](uint32_t addr) {
        for (const auto &run : g_codegeni.coalesced_runs)
            if (addr >= run.start_addr && addr < run.end_addr) return true;
        return false;
    };

    for (int32_t run_i = start; run_i < end;)
    {
        const auto word0 = static_cast<uint32_t>(source[run_i]);
        const auto op0 = R4300::identify_opcode(word0);
        const int32_t sz0 = fused_mem_op_size(op0);
        const uint32_t addr0 = block.start + static_cast<uint32_t>(run_i * 4);
        const int32_t base_reg = static_cast<int32_t>((word0 >> 21) & 31u);
        const int32_t disp0 = static_cast<int16_t>(word0 & 0xFFFFu);
        if (!sz0 || base_reg == 0 || (disp0 & (sz0 - 1)) != 0 || blocked[static_cast<size_t>(run_i)] ||
            in_coalesced(addr0))
        {
            ++run_i;
            continue;
        }

        const bool first_is_fp = is_fused_mem_fp_opcode(op0);
        int32_t alignment = sz0;
        bool has_stores = is_fused_mem_store_opcode(op0);
        int32_t min_disp = disp0 & ~3;
        int32_t max_end = (disp0 + sz0 + 3) & ~3;
        int32_t j = run_i + 1;
        bool stop_after = (is_fused_mem_load_opcode(op0) && static_cast<int32_t>((word0 >> 16) & 31u) == base_reg);
        while (!stop_after && j < end)
        {
            const auto word = static_cast<uint32_t>(source[j]);
            const auto op = R4300::identify_opcode(word);
            const int32_t sz = fused_mem_op_size(op);
            const uint32_t addr = block.start + static_cast<uint32_t>(j * 4);
            const int32_t rs = static_cast<int32_t>((word >> 21) & 31u);
            const int32_t disp = static_cast<int16_t>(word & 0xFFFFu);
            if (!sz || rs != base_reg || (disp & (sz - 1)) != 0 || blocked[static_cast<size_t>(j)] ||
                in_coalesced(addr))
                break;
            // Ensure COP1 usable check ran at run_i before R9 is established.
            if (is_fused_mem_fp_opcode(op) && !first_is_fp) break;
            const int32_t new_min = std::min(min_disp, disp & ~3);
            const int32_t new_max_end = std::max(max_end, (disp + sz + 3) & ~3);
            if (new_max_end - new_min > 0x1000) break;
            min_disp = new_min;
            max_end = new_max_end;
            alignment = std::max(alignment, sz);
            has_stores |= is_fused_mem_store_opcode(op);
            ++j;
            if (is_fused_mem_load_opcode(op) && static_cast<int32_t>((word >> 16) & 31u) == base_reg) stop_after = true;
        }

        if (j - run_i >= 2)
        {
            g_codegeni.fused_mem_runs.push_back({
                .start_addr = addr0,
                .end_addr = static_cast<uint32_t>(block.start) + static_cast<uint32_t>(j * 4),
                .min_disp = min_disp,
                .span = max_end - min_disp,
                .alignment = alignment,
                .has_stores = has_stores,
            });
            run_i = j;
        }
        else
        {
            ++run_i;
        }
    }
}

void begin_coalesced_instruction(uint32_t addr)
{
    auto &a = assembler();
    g_codegeni.active_run = find_coalesced_run(addr);
    if (!g_codegeni.active_run || addr != g_codegeni.active_run->start_addr) return;

    const auto &run = *g_codegeni.active_run;
    const uint32_t total_delta = (run.end_addr - run.start_addr) >> 1;
    // Use R8/R9 (scratch registers never allocated to the GPR cache or state_mem).
    // Fast path is only safe when Count() < next_interrupt (unsigned) and
    // next_interrupt - Count() > total_delta (unsigned), avoiding uint32_t wraparound.
    a.mov(x86::r8d, state_mem(&R4300::Count(), 4));
    a.mov(x86::r9d, state_mem(&R4300::g_state.next_interrupt, 4));
    a.cmp(x86::r9d, x86::r8d);
    const auto slow = code_label();
    a.jbe(slow);
    a.sub(x86::r9d, x86::r8d);
    a.cmp(x86::r9d, static_cast<int32_t>(total_delta));
    a.jbe(slow);
    {
        const SlowPath path{slow};
        write_back_registers_for_call();
        emit_set_pc(addr);
        const auto header = code_label();
        emit_interpret_run(header);
        emit_run_header(header, run.start_addr, run.end_addr);
    }
}

void emit_coalesced_run_entry(uint32_t addr)
{
    // Runs expect last_addr to be their first instruction, but it still is an earlier one when falling into them.
    const auto *run = find_coalesced_run(addr);
    if (!run || run->start_addr != addr) return;
    emit_update_count(addr);
    assembler().mov(state_mem(&R4300::g_state.last_addr, 4), addr);
}

bool is_in_coalesced_run(uint32_t addr)
{
    return find_coalesced_run(addr) != nullptr;
}

bool is_coalesced_interior_instruction(uint32_t addr)
{
    for (const auto &run : g_codegeni.coalesced_runs)
    {
        if (addr > run.start_addr && addr < run.end_addr) return true;
    }
    for (const auto &run : g_codegeni.fused_mem_runs)
    {
        if (addr > run.start_addr && addr < run.end_addr) return true;
    }
    return false;
}

void emit_coalesced_entry_stubs(const R4300::precomp_block &block, std::span<RegisterMap> entries)
{
    auto emit_range = [&](uint32_t start_addr, uint32_t end_addr) {
        const auto header = code_label();
        const auto start_idx = static_cast<int32_t>((start_addr - block.start) / 4);
        const auto end_idx = static_cast<int32_t>((end_addr - block.start) / 4);
        for (int32_t idx = start_idx + 1; idx < end_idx; ++idx)
        {
            // The slow path loads what it needs on its own.
            entries[static_cast<size_t>(idx - g_fragment.start)] = {};
            g_fragment.code_offset(idx) = static_cast<uint32_t>(current_code_length());
            emit_set_pc(static_cast<uint32_t>(g_fragment.instruction(idx).addr));
            emit_interpret_run(header);
        }
        emit_run_header(header, start_addr, end_addr);
    };
    for (const auto &run : g_codegeni.coalesced_runs) emit_range(run.start_addr, run.end_addr);
    for (const auto &run : g_codegeni.fused_mem_runs) emit_range(run.start_addr, run.end_addr);
}
} // namespace Core::Dynarec
