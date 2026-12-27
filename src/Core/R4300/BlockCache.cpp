/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "BlockCache.hpp"

#include <Alloc.hpp>
#include <Core.hpp>
#include <Memory/TLB.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Tracelog.hpp>

#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/Codegen.hpp>
#endif

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>

namespace
{
enum class BranchTarget
{
    Immediate,
    Jump,
};

struct Branch
{
    InstructionOpcode idle_opcode;
    void (*idle_handler)();
    InstructionOpcode outside_opcode;
    void (*outside_handler)();
    bool absolute_target;
};

const Branch *get_direct_branch(InstructionOpcode opcode)
{
    switch (opcode)
    {
#define OP(...)
#define BRANCH(op, handler, emitter, format, idle, idle_emitter, outside, outside_emitter)                             \
    case InstructionOpcode::op: {                                                                                      \
        static constexpr Branch branch{InstructionOpcode::op##_IDLE, idle, InstructionOpcode::op##_OUT, outside,       \
            BranchTarget::format == BranchTarget::Jump};                                                               \
        return &branch;                                                                                                \
    }
#include "InstructionTable.inc"
#undef BRANCH
#undef OP
    default:
        return nullptr;
    }
}

InstructionOpcode prepare_instruction(
    precomp_instr &instruction, uint32_t word, const precomp_block &block, bool delay_slot_nop)
{
    const auto opcode = decode_instruction(instruction, word);
    const auto *branch = get_direct_branch(opcode);
    if (!branch) return opcode;

    const uint32_t target = branch->absolute_target
                                ? (instruction.f.j.inst_index << 2) | (instruction.addr & 0xF0000000)
                                : instruction.addr + instruction.f.i.immediate * 4 + 4;
    if (target == instruction.addr)
    {
        if (delay_slot_nop)
        {
            instruction.ops = branch->idle_handler;
            return branch->idle_opcode;
        }
    }
    else if (!g_r4300.interpcore && (target < block.start || target >= block.end || instruction.addr == block.end - 4))
    {
        instruction.ops = branch->outside_handler;
        return branch->outside_opcode;
    }
    return opcode;
}

#ifdef MUPEN64RR_ENABLE_DYNAREC
struct DelaySlot
{
    const int32_t *source{};
    bool nop{};
    uint8_t instructions_until_flush{};
};

DelaySlot g_delay_slot;
#endif
} // namespace

static precomp_block &get_or_create_block(uint32_t addr)
{
    auto *&block = g_r4300.blocks[addr >> 12];
    if (!block)
    {
        block = static_cast<precomp_block *>(malloc(sizeof(precomp_block)));
        block->code = nullptr;
        block->block = nullptr;
        block->jumps_table = nullptr;
        block->start = addr & ~0xFFF;
        block->end = block->start + 0x1000;
    }
    return *block;
}

void init_block(precomp_block &block)
{
    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    const bool new_block = !block.block;
    if (new_block)
        block.block = static_cast<precomp_instr *>(malloc_exec(((length + 1) + (length >> 2)) * sizeof(precomp_instr)));

    for (int32_t i = 0; i < length; ++i)
    {
        auto &instruction = block.block[i];
        if (new_block) instruction.addr = block.start + i * 4;
        instruction.reg_cache_infos.need_map = false;
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
        instruction.reg_cache_infos.need_cop1_check = false;
#endif
        instruction.ops = NOTCOMPILED;
        instruction.local_addr = 0;
    }

#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) dynarec_init_block_code(block, length, new_block);
#endif
    // A block with stubs is valid even before its instructions have been compiled.
    g_r4300.invalid_code[block.start >> 12] = 0;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_r4300.dynacore) dynarec_protect_rdram_page(block.start);
#endif

#ifdef MUPEN64RR_ENABLE_DYNAREC
    // Recursive initialization of aliases can replace the active assembler buffer.
    const DynarecAssemblerScope assembler_scope(g_r4300.dynacore != 0);
#endif

    if (block.end < 0x80000000 || block.start >= 0xc0000000)
    {
        auto paddr = virtual_to_physical_address(block.start, 2);
        g_r4300.invalid_code[paddr >> 12] = 0;
        init_block(get_or_create_block(paddr));

        paddr += block.end - block.start - 4;
        g_r4300.invalid_code[paddr >> 12] = 0;
        init_block(get_or_create_block(paddr));
    }
    else
    {
        if (block.start >= 0x80000000 && block.end < 0xa0000000 &&
            g_r4300.invalid_code[(block.start + 0x20000000) >> 12])
            init_block(get_or_create_block(block.start + 0x20000000));

        if (block.start >= 0xa0000000 && block.end < 0xc0000000 &&
            g_r4300.invalid_code[(block.start - 0x20000000) >> 12])
            init_block(get_or_create_block(block.start - 0x20000000));
    }
}

void init_blocks()
{
    for (int32_t i = 0; i < 0x100000; ++i)
    {
        g_r4300.invalid_code[i] = 1;
        g_r4300.blocks[i] = nullptr;
    }
    dynarec_free_blocks();
    auto &boot_block = get_or_create_block(0xa4000000);
    g_r4300.actual = &boot_block;
    init_block(boot_block);
    g_r4300.PC = boot_block.block + (0x40 / 4);
}

void prepare_block(int32_t *source, precomp_block *block, uint32_t addr)
{
    const auto start = static_cast<int32_t>((addr & 0xFFF) / 4);
    const auto length = static_cast<int32_t>((block->end - block->start) / 4);
    block->hash = 0;

#ifdef MUPEN64RR_ENABLE_DYNAREC
    const bool emit_code = g_r4300.dynacore != 0;
    if (emit_code) dynarec_begin_block(*block, start, source);
#endif

    int32_t i = start;
    int32_t finished = 0;
    for (; finished != 2; ++i)
    {
        auto &instruction = block->block[i];
        if (block->start < 0x80000000 || block->start >= 0xc0000000)
        {
            const auto mapped = virtual_to_physical_address(block->start + i * 4, 0);
            auto &alias = g_r4300.blocks[mapped >> 12]->block[(mapped >> 2) & 0x3FF];
            if (alias.ops == NOTCOMPILED) alias.ops = NOTCOMPILED2;
        }

        const bool delay_slot_nop = source[i + 1] == 0;
        instruction.addr = block->start + i * 4;
        instruction.reg_cache_infos.need_map = false;
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
        instruction.reg_cache_infos.need_cop1_check = false;
#endif
        const auto opcode = prepare_instruction(instruction, source[i], *block, delay_slot_nop);
        auto *trace_instruction = &instruction;
        uint32_t trace_word = source[i];
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (emit_code)
        {
            g_delay_slot.source = source + i;
            g_delay_slot.nop = delay_slot_nop;
            dynarec_begin_instruction(instruction, trace_word);
            dynarec_emit_instruction(opcode);

            // A branch emitter can advance the active instruction to its delay slot.
            trace_instruction = g_recomp.dst;
            trace_word = g_recomp.src;
        }
#else
        (void)opcode;
#endif
        if (g_ctx.tl_active())
        {
            trace_instruction->s_ops = trace_instruction->ops;
            trace_instruction->ops = tracelog_log_interp_ops;
            trace_instruction->src = trace_word;
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (emit_code)
        {
            g_recomp.dst = &instruction;
            if (g_delay_slot.instructions_until_flush)
            {
                --g_delay_slot.instructions_until_flush;
                dynarec_flush_registers();
            }
        }
#endif

        if (i >= length - 2 + (length >> 2)) finished = 2;
        if (i >= (length - 1) && (block->start == 0xa4000000 || block->start >= 0xc0000000 || block->end < 0x80000000))
            finished = 2;
        if (instruction.ops == ERET || finished == 1) finished = 2;
        if ((instruction.ops == J || instruction.ops == J_OUT || instruction.ops == JR) &&
            !(i >= (length - 1) && (block->start >= 0xc0000000 || block->end < 0x80000000)))
            finished = 1;
    }

#ifdef MUPEN64RR_ENABLE_DYNAREC
    const int32_t guest_slots = i - start;
#endif
    if (i >= length)
    {
        const auto add_block_end = [&](int32_t index) {
            auto &instruction = block->block[index];
            instruction.addr = block->start + index * 4;
            instruction.reg_cache_infos.need_map = false;
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
            instruction.reg_cache_infos.need_cop1_check = false;
#endif
            instruction.ops = FIN_BLOCK;
#ifdef MUPEN64RR_ENABLE_DYNAREC
            if (emit_code) dynarec_emit_block_end(instruction);
#endif
        };
        add_block_end(i++);
        if (i < length - 1 + (length >> 2)) add_block_end(i++);
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (emit_code)
        dynarec_emit_link_subblock();
    if (emit_code) dynarec_finish_block(*block, addr, start, i, guest_slots);
#endif
}

#ifdef MUPEN64RR_ENABLE_DYNAREC
bool dynarec_delay_slot_is_nop()
{
    return g_delay_slot.nop;
}

void dynarec_compile_delay_slot()
{
    g_recomp.src = *++g_delay_slot.source;
    auto &instruction = *++g_recomp.dst;
    instruction.addr = (g_recomp.dst - 1)->addr + 4;
    instruction.reg_cache_infos.need_map = false;
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
    instruction.reg_cache_infos.need_cop1_check = false;
#endif
    auto opcode = decode_instruction(instruction, g_recomp.src);
    if (get_direct_branch(opcode) || opcode == InstructionOpcode::JR || opcode == InstructionOpcode::JALR)
    {
        instruction.ops = NOP;
        opcode = InstructionOpcode::NOP;
    }
    dynarec_begin_delay_slot_instruction();
    dynarec_emit_instruction(opcode);
    g_delay_slot.instructions_until_flush = 2;
}
#endif

void free_blocks()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    dynarec_free_blocks();
#endif
    for (uint32_t i = 0; i < 0x100000; i++)
    {
        if (g_r4300.blocks[i] != NULL)
        {
            if (g_r4300.blocks[i]->block)
            {
                free_exec(g_r4300.blocks[i]->block);
                g_r4300.blocks[i]->block = NULL;
            }
            free_dynarec_code(g_r4300.blocks[i]->code);
            if (g_r4300.blocks[i]->jumps_table)
            {
                free(g_r4300.blocks[i]->jumps_table);
                g_r4300.blocks[i]->jumps_table = NULL;
            }
            free(g_r4300.blocks[i]);
            g_r4300.blocks[i] = NULL;
        }
    }

    if (const auto arena = release_dynarec_code_arena(); arena.slabs)
    {
        g_core->log_trace(std::format("[Dynarec] arena slabs={} mapped_bytes={} block_buffers={} live_bytes={} "
                                      "retired_bytes={} in_place_growths={} relocations={}",
            arena.slabs, arena.mapped_bytes, arena.block_buffers, arena.live_bytes, arena.retired_bytes,
            arena.in_place_growths, arena.relocations));
    }

    // Free any buffers that were superseded by realloc_exec but kept alive
    // because emitted code might still reference them. Safe now that no
    // dynarec code is executing.
    free_all_deferred_exec_buffers();
}

static uint32_t block_physical_address(uint32_t addr)
{
    if (addr >= 0x80000000 && addr < 0xC0000000)
    {
        return addr;
    }
    else
    {
        return virtual_to_physical_address(addr, 2);
    }
}

void vr_recompile(uint32_t addr)
{
    if (addr == UINT32_MAX)
    {
        g_core->log_info("core_vr_recompile all blocks");
        memset(g_r4300.invalid_code, 1, 0x100000);
#ifdef MUPEN64RR_ENABLE_DYNAREC
        dynarec_free_blocks();
#endif
        return;
    }

    if (addr >> 16 == 0xa400)
    {
        prepare_block((int32_t *)g_r4300.SP_DMEM, g_r4300.blocks[0xa4000000 >> 12], addr);
    }
    else
    {
        if (!g_r4300.blocks[addr >> 12])
        {
            return;
        }

        uint32_t paddr = block_physical_address(addr);
        if (paddr)
        {
            if ((paddr & 0x1FFFFFFF) >= 0x10000000)
            {
                auto ptr = (int32_t *)g_r4300.rom.data +
                           ((((paddr - (addr - g_r4300.blocks[addr >> 12]->start)) & 0x1FFFFFFF) - 0x10000000) >> 2);
                prepare_block(ptr, g_r4300.blocks[addr >> 12], addr);
            }
            else
            {
                auto ptr = (int32_t *)(g_r4300.rdram +
                                       (((paddr - (addr - g_r4300.blocks[addr >> 12]->start)) & 0x1FFFFFFF) >> 2));
                prepare_block(ptr, g_r4300.blocks[addr >> 12], addr);
            }
        }
    }
}
