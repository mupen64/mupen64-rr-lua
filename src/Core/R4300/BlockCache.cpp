/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "BlockCache.hpp"

#include <Alloc.hpp>
#include <Core.hpp>
#include <Memory/TLB.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Ops.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Tracelog.hpp>

#ifdef MUPEN64RR_ENABLE_DYNAREC
#include <R4300/Dynarec/CodeCache.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>
#include <utility>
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

uint32_t get_target(const Branch &branch, const precomp_instr &instruction)
{
    return branch.absolute_target ? (instruction.f.j.inst_index << 2) | (instruction.addr & 0xF0000000)
                                  : instruction.addr + instruction.f.i.immediate * 4 + 4;
}

void log_when_run(precomp_instr &instruction, uint32_t word)
{
    if (!g_ctx.tl_active()) return;
    instruction.s_ops = instruction.ops;
    instruction.ops = Tracelog::log_interp_ops;
    instruction.src = word;
}
} // namespace

InstructionOpcode prepare_instruction(
    precomp_instr &instruction, uint32_t word, const precomp_block &block, bool delay_slot_nop)
{
    const auto opcode = decode_instruction(instruction, word);
    const auto *branch = get_direct_branch(opcode);
    if (!branch) return opcode;

    const uint32_t target = get_target(*branch, instruction);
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
std::optional<uint32_t> fetch_instruction(uint32_t addr)
{
    if (addr >> 16 == 0xa400) return g_state.SP_DMEM[(addr & 0x1FFF) / 4];

    uint32_t paddr = addr;
    if (addr < 0x80000000 || addr >= 0xc0000000)
    {
        paddr = TLB::virtual_to_physical_address(addr, 2);
        if (!paddr) return std::nullopt;
    }
    paddr &= 0x1FFFFFFC;
    if (paddr >= 0x10000000)
    {
        const auto offset = paddr - 0x10000000;
        return offset < g_state.rom.size ? reinterpret_cast<const uint32_t *>(g_state.rom.data)[offset / 4] : 0;
    }
    return paddr < sizeof(g_state.rdram) ? g_state.rdram[paddr / 4] : 0;
}

void decode_detached(precomp_instr &instruction, uint32_t word, const precomp_block *block)
{
    if (const auto *branch = get_direct_branch(decode_instruction(instruction, word)))
    {
        const auto addr = static_cast<uint32_t>(instruction.addr);
        const bool idle = get_target(*branch, instruction) == addr && TLB::probe_nop(addr + 4);
        if (block)
            prepare_instruction(instruction, word, *block, idle);
        else
            instruction.ops = idle ? branch->idle_handler : branch->outside_handler;
    }
    log_when_run(instruction, word);
}
#endif

bool can_leave_page(const precomp_block &block)
{
    // Other memory either isn't contiguous or can't be checked for changes.
    const auto offset = (static_cast<uint32_t>(block.start) & ~0x20000000u) - 0x80000000u;
    return !block.stays_in_page && offset < sizeof(g_state.rdram) - 0x1000;
}

// Whether branches can target the part of a block that lies in other pages.
static bool has_local_code_in_other_pages()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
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

std::vector<int32_t> find_function_parts(const int32_t *source, const precomp_block &block, int32_t start, int32_t end)
{
    std::vector<int32_t> parts{end};
    int32_t last_target = 0;
    while (end < page_slots)
    {
        for (int32_t i = start; i < end; ++i)
        {
            const auto word = static_cast<uint32_t>(source[i]);
            const auto *branch = get_direct_branch(identify_opcode(word));
            if (!branch || branch->absolute_target) continue;
            const auto target = i + 1 + static_cast<int16_t>(word & 0xFFFF);
            if (target < page_slots) last_target = std::max(last_target, target);
        }
        if (last_target < end) break;
        const auto next = find_fragment(source, block, end);
        // Code that runs into the next page changes where the block ends, so it only gets compiled once it's needed.
        if (!next.complete || next.end >= page_slots) break;
        start = std::exchange(end, next.end);
        parts.push_back(end);
    }
    return parts;
}

bool is_local_address(const precomp_block &block, uint32_t addr)
{
    return addr >= block.start && addr < block.code_end;
}

static void invalidate_block(uint32_t page)
{
    g_state.invalid_code[page] = 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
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
        block = new precomp_block{};
        block->start = addr & ~0xFFF;
        block->end = block->start + 0x1000;
        block->code_end = block->end;
        block->source_end = block->end;
    }
    return *block;
}

bool is_compiled_from(uint32_t addr)
{
    const auto &block = *g_state.blocks[addr >> 12];
    const auto index = (addr & 0xFFF) / 4;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore) return block.compiled_words[index];
#endif
    return block.block[index].ops != NOTCOMPILED;
}

// Makes sure that changes to an instruction get noticed, even if it only has been compiled as a part of other blocks.
static void watch_instruction(precomp_block &block, int32_t index)
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        block.compiled_words.set(static_cast<size_t>(index));
        return;
    }
#endif
    if (block.block[index].ops == NOTCOMPILED) block.block[index].ops = NOTCOMPILED2;
}

// Reserves slots in a block of the cached interpreter for instructions in other pages.
static void commit_slots(precomp_block &block, int32_t count)
{
    if (Alloc::commit(block.block, count * sizeof(precomp_instr))) return;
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
        for (int32_t i = 0; i < count; ++i) watch_instruction(other, i);
    }
    block.source_end = std::max(block.source_end, source_end);
}

static void init_instructions(precomp_block &block, int32_t length)
{
    const bool new_block = !block.block;
    if (new_block)
    {
        block.block =
            static_cast<precomp_instr *>(Alloc::reserve((max_block_slots + block_end_slots) * sizeof(precomp_instr)));
        commit_slots(block, length + block_end_slots);
    }
    for (int32_t i = 0; i < length; ++i)
    {
        auto &instruction = block.block[i];
        if (new_block) instruction.addr = block.start + i * 4;
        instruction.ops = NOTCOMPILED;
    }
}

void init_block(precomp_block &block)
{
    const auto length = static_cast<int32_t>((block.end - block.start) / 4);
    block.code_end = block.end;
    block.source_end = block.end;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        block.compiled_words.reset();
        Dynarec::retire_fragments(block);
    }
    else
#endif
        init_instructions(block, length);
    // The block is valid even before its instructions have been compiled.
    g_state.invalid_code[block.start >> 12] = 0;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore) Dynarec::protect_rdram_page(block.start);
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
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        Dynarec::set_pc(0xa4000040);
        return;
    }
#endif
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
        if (!g_state.dynacore) commit_slots(*block, end + block_end_slots);
        if (can_leave_page(*block)) watch_other_pages(*block, end);
    }
    const auto previous_code_end = block->code_end;
    if (has_local_code_in_other_pages()) block->code_end = std::max(block->code_end, block->start + end * 4);

    if (block->start < 0x80000000 || block->start >= 0xc0000000)
    {
        for (int32_t i = start; i < end; ++i)
        {
            const auto mapped = TLB::virtual_to_physical_address(block->start + i * 4, 0);
            watch_instruction(*g_state.blocks[mapped >> 12], (mapped >> 2) & 0x3FF);
        }
    }

    // Other fragments can already have compiled the code behind this one.
    const bool ends_block = end >= length && !(complete && block->start + end * 4 < previous_code_end);
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        for (int32_t i = start; i < std::min(end, length); ++i) watch_instruction(*block, i);
        Dynarec::compile_fragment(*block, source, start, end, ends_block);
        return;
    }
#endif
    for (int32_t i = start; i < end; ++i)
    {
        auto &instruction = block->block[i];
        instruction.addr = block->start + i * 4;
        prepare_instruction(instruction, source[i], *block, source[i + 1] == 0);
        log_when_run(instruction, source[i]);
    }
    if (ends_block)
    {
        for (int32_t i = end; i < end + block_end_slots; ++i)
        {
            block->block[i].addr = block->start + i * 4;
            block->block[i].ops = FIN_BLOCK;
        }
    }
}

void free_blocks()
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    Dynarec::free_blocks();
    Dynarec::reset_code_cache(Dynarec::code_cache_capacity());
#endif
    for (uint32_t i = 0; i < 0x100000; i++)
    {
        if (g_state.blocks[i] != NULL)
        {
            if (g_state.blocks[i]->block)
            {
                Alloc::release(g_state.blocks[i]->block);
                g_state.blocks[i]->block = NULL;
            }
            delete g_state.blocks[i];
            g_state.blocks[i] = NULL;
        }
    }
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

// Gets the memory that the code of a block at a physical address is read from. Readable past its page, as far as a
// fragment and its delay slot can reach.
static int32_t *block_source(uint32_t offset)
{
    if (offset < sizeof(g_state.rdram)) return (int32_t *)(g_state.rdram + (offset >> 2));
    if (offset >= 0x10000000 && offset - 0x10000000 < g_state.rom.capacity)
        return (int32_t *)g_state.rom.data + ((offset - 0x10000000) >> 2);
    // There is nothing here, so games only find NOPs.
    static int32_t nothing[max_block_slots + block_end_slots + 1]{};
    return nothing;
}

int32_t *find_source(const precomp_block &block, uint32_t addr)
{
    if (addr >> 16 == 0xa400) return (int32_t *)g_state.SP_DMEM;

    const uint32_t paddr = block_physical_address(addr);
    if (!paddr) return nullptr;
    return block_source((paddr - (addr - block.start)) & 0x1FFFFFFF);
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

    auto *block = g_state.blocks[addr >> 16 == 0xa400 ? 0xa4000000 >> 12 : addr >> 12];
    if (!block) return;
    if (auto *source = find_source(*block, addr)) prepare_block(source, block, addr);
}
} // namespace Core::R4300
