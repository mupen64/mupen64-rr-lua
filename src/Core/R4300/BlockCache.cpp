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
#if defined(_M_X64) || defined(__x86_64__)
#include <R4300/x86_64/Assemble.hpp>
#endif
#endif

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <vector>

namespace Core::R4300
{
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
    // Functions in other pages get compiled in their own block, which all of their callers can use.
    else if (opcode == InstructionOpcode::JAL && (target < block.start || target >= block.end))
    {
        instruction.ops = branch->outside_handler;
        return branch->outside_opcode;
    }
    else if (!g_state.interpcore &&
             (!is_local_address(block, target) || !is_local_address(block, instruction.addr + 4)))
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
    // Whether the copy for entering the slot on its own gets emitted after the rest of the block.
    bool standalone{};
};

DelaySlot g_delay_slot;

bool is_jump(InstructionOpcode opcode)
{
    return get_direct_branch(opcode) || opcode == InstructionOpcode::JR || opcode == InstructionOpcode::JALR;
}

bool is_standalone_delay_slot(InstructionOpcode opcode)
{
    return !is_jump(opcode) && opcode != InstructionOpcode::ERET;
}
#endif
} // namespace

bool can_leave_page(const precomp_block &block)
{
    // Other memory either isn't contiguous or can't be checked for changes.
    const auto offset = (static_cast<uint32_t>(block.start) & ~0x20000000u) - 0x80000000u;
    return !block.stays_in_page && offset < sizeof(g_state.rdram) - 0x1000;
}

// Whether branches can target the part of a block that lies in other pages.
static bool has_local_code_in_other_pages()
{
#if defined(MUPEN64RR_ENABLE_DYNAREC) && (defined(_M_X64) || defined(__x86_64__))
    return g_state.dynacore != 0;
#else
    return false;
#endif
}

Fragment find_fragment(const int32_t *source, const precomp_block &block, int32_t start)
{
    int32_t limit = page_slots;
    if (can_leave_page(block))
    {
        const auto offset = (static_cast<uint32_t>(block.start) & ~0x20000000u) - 0x80000000u;
        const auto rdram_slots = static_cast<int32_t>((sizeof(g_state.rdram) - offset) / 4);
        // The delay slot of the last instruction has to be in RDRAM as well.
        limit = std::min({start + max_fragment_slots, max_block_slots, rdram_slots - 1});
    }

    // Code behind a jump still belongs to the fragment if an earlier branch leads to it from another page.
    const bool follow_branches = has_local_code_in_other_pages() && limit > page_slots;
    int32_t last_target = 0;
    // Nothing but zeroes most likely is unused memory, which isn't worth compiling.
    constexpr int32_t max_zeroes = 16;
    int32_t zeroes = 0;
    for (int32_t i = start; i < limit; ++i)
    {
        const auto word = static_cast<uint32_t>(source[i]);
        zeroes = word == 0 ? zeroes + 1 : 0;
        if (zeroes >= max_zeroes && i >= page_slots && i >= last_target) return {i + 1, false};
        const auto opcode = identify_opcode(word);
        if (opcode == InstructionOpcode::ERET && i >= last_target) return {i + 1, true};
        if (opcode == InstructionOpcode::J || opcode == InstructionOpcode::JR)
        {
            if (i + 1 >= last_target) return {std::min(i + 2, limit), i + 2 <= limit};
        }
        else if (follow_branches && get_direct_branch(opcode) && opcode != InstructionOpcode::JAL)
        {
            const auto target = i + 1 + static_cast<int16_t>(word & 0xFFFF);
            if (target >= page_slots && target < limit) last_target = std::max(last_target, target);
        }
    }
    return {limit, false};
}

bool is_local_address(const precomp_block &block, uint32_t addr)
{
    return addr >= block.start && addr < block.code_end;
}

static void invalidate_block(uint32_t page)
{
    g_state.invalid_code[page] = 1;
#if defined(MUPEN64RR_ENABLE_DYNAREC) && (defined(_M_X64) || defined(__x86_64__))
    // Code only notices changes when it leaves its block, which it no longer does at the end of the page.
    auto *block = g_state.blocks[page];
    if (g_state.dynacore && block && block->code_end > block->end) Dynarec::redirect_local_jumps(*block);
#endif
}

void invalidate_page(uint32_t page)
{
    if (!g_state.invalid_code[page]) invalidate_block(page);

    constexpr uint32_t max_pages = (max_block_slots + page_slots - 1) / page_slots;
    const uint32_t start = page << 12;
    for (uint32_t i = 1; i < max_pages && i <= page; ++i)
    {
        auto *block = g_state.blocks[page - i];
        if (!block || g_state.invalid_code[page - i] || block->source_end <= start) continue;
        invalidate_block(page - i);
        block->stays_in_page = true;
    }
}

precomp_block &get_or_create_block(uint32_t addr)
{
    auto *&block = g_state.blocks[addr >> 12];
    if (!block)
    {
        block = static_cast<precomp_block *>(malloc(sizeof(precomp_block)));
        *block = {};
        block->start = addr & ~0xFFF;
        block->end = block->start + 0x1000;
        block->code_end = block->end;
        block->source_end = block->end;
    }
    return *block;
}

// Reserves slots in a block for instructions in other pages.
static void commit_slots(precomp_block &block, int32_t count)
{
    if (Alloc::commit_exec(block.block, count * sizeof(precomp_instr))) return;
    g_params->log_error(std::format("[Core] Failed to allocate instructions for block {:#010x}", block.start));
    std::abort();
}

// Makes sure that changes to the other pages that a fragment runs into get noticed.
static void watch_other_pages(precomp_block &block, int32_t end)
{
    // Includes the delay slot of the last instruction.
    const auto source_end = block.start + (end + 1) * 4;
    for (auto page = block.end; page < source_end; page += 0x1000)
    {
        auto &other = get_or_create_block(page);
        if (g_state.invalid_code[page >> 12]) init_block(other);
        const auto count = std::min<int32_t>((source_end - page) / 4, page_slots);
        for (int32_t i = 0; i < count; ++i)
            if (other.block[i].ops == NOTCOMPILED) other.block[i].ops = NOTCOMPILED2;
    }
    block.source_end = std::max(block.source_end, source_end);
}

void init_block(precomp_block &block)
{
    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    const bool new_block = !block.block;
    if (new_block)
    {
        block.block = static_cast<precomp_instr *>(
            Alloc::reserve_exec((max_block_slots + block_end_slots) * sizeof(precomp_instr)));
        commit_slots(block, length + block_end_slots);
    }
    block.code_end = block.end;
    block.source_end = block.end;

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
    if (g_state.dynacore) Dynarec::init_block_code(block, length, new_block);
#endif
    // A block with stubs is valid even before its instructions have been compiled.
    g_state.invalid_code[block.start >> 12] = 0;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore) Dynarec::protect_rdram_page(block.start);
#endif

#ifdef MUPEN64RR_ENABLE_DYNAREC
    // Recursive initialization of aliases can replace the active assembler buffer.
    const Dynarec::DynarecAssemblerScope assembler_scope(g_state.dynacore != 0);
#endif

    if (block.end < 0x80000000 || block.start >= 0xc0000000)
    {
        auto paddr = TLB::virtual_to_physical_address(block.start, 2);
        g_state.invalid_code[paddr >> 12] = 0;
        init_block(get_or_create_block(paddr));

        paddr += block.end - block.start - 4;
        g_state.invalid_code[paddr >> 12] = 0;
        init_block(get_or_create_block(paddr));
    }
    else
    {
        if (block.start >= 0x80000000 && block.end < 0xa0000000 &&
            g_state.invalid_code[(block.start + 0x20000000) >> 12])
            init_block(get_or_create_block(block.start + 0x20000000));

        if (block.start >= 0xa0000000 && block.end < 0xc0000000 &&
            g_state.invalid_code[(block.start - 0x20000000) >> 12])
            init_block(get_or_create_block(block.start - 0x20000000));
    }
}

void init_blocks()
{
    for (int32_t i = 0; i < 0x100000; ++i)
    {
        g_state.invalid_code[i] = 1;
        g_state.blocks[i] = nullptr;
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::free_blocks();
#endif
    auto &boot_block = get_or_create_block(0xa4000000);
    g_state.actual = &boot_block;
    init_block(boot_block);
    g_state.PC = boot_block.block + (0x40 / 4);
}

void prepare_block(int32_t *source, precomp_block *block, uint32_t addr)
{
    const auto start = static_cast<int32_t>((addr & 0xFFF) / 4);
    const auto length = static_cast<int32_t>((block->end - block->start) / 4);
    block->hash = 0;

    const auto [end, complete] = find_fragment(source, *block, start);
    if (end >= length)
    {
        commit_slots(*block, end + block_end_slots);
        if (can_leave_page(*block)) watch_other_pages(*block, end);
    }
    const auto previous_code_end = block->code_end;
    if (has_local_code_in_other_pages()) block->code_end = std::max(block->code_end, block->start + end * 4);

#ifdef MUPEN64RR_ENABLE_DYNAREC
    const bool emit_code = g_state.dynacore != 0;
    if (emit_code) Dynarec::begin_block(*block, start, end, source);
#if defined(_M_X64) || defined(__x86_64__)
    // Branches contain a copy of their delay slot. The copies for entering it on its own are rarely used, so they get
    // emitted after the rest of the code, which lets branches fall through to the instruction after their delay slot.
    struct StandaloneDelaySlot
    {
        int32_t index;
        InstructionOpcode opcode;
    };
    std::vector<StandaloneDelaySlot> standalone_delay_slots;
    const precomp_instr *last_delay_slot = nullptr;
#endif
#endif

    int32_t i = start;
    for (; i < end; ++i)
    {
        auto &instruction = block->block[i];
        if (block->start < 0x80000000 || block->start >= 0xc0000000)
        {
            const auto mapped = TLB::virtual_to_physical_address(block->start + i * 4, 0);
            auto &alias = g_state.blocks[mapped >> 12]->block[(mapped >> 2) & 0x3FF];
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
        bool emit_later = false;
#if defined(_M_X64) || defined(__x86_64__)
        emit_later = &instruction == last_delay_slot && is_standalone_delay_slot(opcode);
        // Runs already have an entry for every instruction inside of them.
        if (emit_later && !Dynarec::is_coalesced_interior_instruction(instruction.addr))
            standalone_delay_slots.push_back({i, opcode});
#endif
        if (emit_code && !emit_later)
        {
            g_delay_slot.source = source + i;
            g_delay_slot.nop = delay_slot_nop;
            Dynarec::begin_instruction(instruction, trace_word);
            Dynarec::emit_instruction(opcode);

            // A branch emitter can advance the active instruction to its delay slot.
            trace_instruction = Dynarec::g_recomp.dst;
            trace_word = Dynarec::g_recomp.src;
#if defined(_M_X64) || defined(__x86_64__)
            if (trace_instruction != &instruction) last_delay_slot = trace_instruction;
#endif
        }
#else
        (void)opcode;
#endif
        if (g_ctx.tl_active())
        {
            trace_instruction->s_ops = trace_instruction->ops;
            trace_instruction->ops = Tracelog::log_interp_ops;
            trace_instruction->src = trace_word;
        }
#ifdef MUPEN64RR_ENABLE_DYNAREC
        if (emit_code)
        {
            Dynarec::g_recomp.dst = &instruction;
            if (g_delay_slot.instructions_until_flush)
            {
                --g_delay_slot.instructions_until_flush;
                Dynarec::flush_registers();
            }
        }
#endif
    }

#ifdef MUPEN64RR_ENABLE_DYNAREC
    const int32_t guest_slots = i - start;
#endif
    // Other fragments can already have compiled the code behind this one.
    if (i >= length && !(complete && block->start + i * 4 < previous_code_end))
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
            if (emit_code) Dynarec::emit_block_end(instruction);
#endif
        };
        for (int32_t slot = 0; slot < block_end_slots; ++slot) add_block_end(i++);
    }
#ifdef MUPEN64RR_ENABLE_DYNAREC
    else if (emit_code)
        Dynarec::emit_link_subblock();
#if defined(_M_X64) || defined(__x86_64__)
    for (const auto &[index, opcode] : standalone_delay_slots)
        Dynarec::emit_standalone_delay_slot(block->block[index], source[index], opcode);
#endif
    if (emit_code) Dynarec::finish_block(*block, addr, start, i, guest_slots);
#endif
}

void free_blocks()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::free_blocks();
#endif
    for (uint32_t i = 0; i < 0x100000; i++)
    {
        if (g_state.blocks[i] != NULL)
        {
            if (g_state.blocks[i]->block)
            {
                Alloc::free_exec(g_state.blocks[i]->block);
                g_state.blocks[i]->block = NULL;
            }
            Alloc::free_dynarec_code(g_state.blocks[i]->code);
            if (g_state.blocks[i]->jumps_table)
            {
                free(g_state.blocks[i]->jumps_table);
                g_state.blocks[i]->jumps_table = NULL;
            }
            free(g_state.blocks[i]);
            g_state.blocks[i] = NULL;
        }
    }

    if (const auto arena = Alloc::release_dynarec_code_arena(); arena.slabs)
    {
        g_params->log_trace(std::format("[Dynarec] arena slabs={} mapped_bytes={} block_buffers={} live_bytes={} "
                                        "retired_bytes={} in_place_growths={} relocations={}",
            arena.slabs, arena.mapped_bytes, arena.block_buffers, arena.live_bytes, arena.retired_bytes,
            arena.in_place_growths, arena.relocations));
    }

    // Free any buffers that were superseded by realloc_exec but kept alive
    // because emitted code might still reference them. Safe now that no
    // dynarec code is executing.
    Alloc::free_all_deferred_exec_buffers();
}

static uint32_t block_physical_address(uint32_t addr)
{
    if (addr >= 0x80000000 && addr < 0xC0000000)
    {
        return addr;
    }
    else
    {
        return TLB::virtual_to_physical_address(addr, 2);
    }
}

void recompile(uint32_t addr)
{
    if (addr == UINT32_MAX)
    {
        g_params->log_info("core_vr_recompile all blocks");
        memset(g_state.invalid_code, 1, 0x100000);
#ifdef MUPEN64RR_ENABLE_DYNAREC
        Dynarec::free_blocks();
#endif
        return;
    }

    if (addr >> 16 == 0xa400)
    {
        prepare_block((int32_t *)g_state.SP_DMEM, g_state.blocks[0xa4000000 >> 12], addr);
    }
    else
    {
        if (!g_state.blocks[addr >> 12])
        {
            return;
        }

        uint32_t paddr = block_physical_address(addr);
        if (paddr)
        {
            if ((paddr & 0x1FFFFFFF) >= 0x10000000)
            {
                auto ptr = (int32_t *)g_state.rom.data +
                           ((((paddr - (addr - g_state.blocks[addr >> 12]->start)) & 0x1FFFFFFF) - 0x10000000) >> 2);
                prepare_block(ptr, g_state.blocks[addr >> 12], addr);
            }
            else
            {
                auto ptr = (int32_t *)(g_state.rdram +
                                       (((paddr - (addr - g_state.blocks[addr >> 12]->start)) & 0x1FFFFFFF) >> 2));
                prepare_block(ptr, g_state.blocks[addr >> 12], addr);
            }
        }
    }
}
} // namespace Core::R4300

#ifdef MUPEN64RR_ENABLE_DYNAREC
namespace Core::Dynarec
{
bool delay_slot_is_nop()
{
    return R4300::g_delay_slot.nop;
}

uint32_t delay_slot_word()
{
    return static_cast<uint32_t>(R4300::g_delay_slot.source[1]);
}

void compile_delay_slot()
{
    g_recomp.src = *++R4300::g_delay_slot.source;
    auto &instruction = *++g_recomp.dst;
    instruction.addr = (g_recomp.dst - 1)->addr + 4;
    instruction.reg_cache_infos.need_map = false;
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
    instruction.reg_cache_infos.need_cop1_check = false;
#endif
    auto opcode = R4300::decode_instruction(instruction, g_recomp.src);
    R4300::g_delay_slot.standalone = R4300::is_standalone_delay_slot(opcode);
    if (R4300::is_jump(opcode))
    {
        instruction.ops = R4300::NOP;
        opcode = R4300::InstructionOpcode::NOP;
    }
    begin_delay_slot_instruction();
    emit_instruction(opcode);
    R4300::g_delay_slot.instructions_until_flush = 2;
}

bool keep_registers_after_delay_slot()
{
    // Otherwise the next code belongs to the slot itself, which doesn't get entered from the branch.
    if (!R4300::g_delay_slot.standalone) return false;
    R4300::g_delay_slot.instructions_until_flush = 0;
    return true;
}
} // namespace Core::Dynarec
#endif
