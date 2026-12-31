/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <R4300/BlockCache.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/InstructionDecode.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/x86_64/Assemble.hpp>

#include <cstdint>
#include <cstring>

/**
 * Runs single instructions through the handlers of the cached interpreter. Those expect PC to point into an array of
 * decoded instructions, but the dynarec doesn't keep any. They get decoded into a small buffer instead, like
 * mupen64plus-core's new_dynarec does with its fake_pc.
 * (cf.
 * https://github.com/mupen64plus/mupen64plus-core/blob/eb403312affbf1e17ad3338367e9a998b2dc90a0/src/device/r4300/new_dynarec/new_dynarec.h#L80)
 */
namespace Core::Dynarec
{
static RunHeader read_run_header(const unsigned char *run)
{
    // Code isn't aligned.
    RunHeader header;
    std::memcpy(&header, run, sizeof(header));
    return header;
}

// Fetches and decodes an instruction. Returns false if that has raised an exception.
static bool decode(R4300::precomp_instr &instruction)
{
    const auto addr = static_cast<uint32_t>(instruction.addr);
    if (const auto *run = g_state.runtime.run)
    {
        const auto header = read_run_header(run);
        if (addr >= header.start_addr && addr < header.end_addr)
        {
            // Has to behave like the compiled code, even if the memory has changed since.
            uint32_t word;
            std::memcpy(&word, run + sizeof(header) + (addr - header.start_addr), sizeof(word));
            R4300::decode_detached(instruction, word, g_state.runtime.block);
            return true;
        }
    }
    const auto word = R4300::fetch_instruction(addr);
    if (!word) return false;
    R4300::decode_detached(instruction, *word, g_state.runtime.block);
    return true;
}

static bool is_compiled(uint32_t addr)
{
    return R4300::g_state.blocks[addr >> 12]->compiled[(addr & 0xFFF) / 4];
}

// COMPAT: Interpreted delay slots get compiled as well, even though that code isn't used yet. Instructions are
// interpreted when they are entered for the first time, and annulled branches count differently in compiled code.
// Returns false if the page isn't mapped, which has raised an exception.
static bool compile_delay_slot_ahead(R4300::precomp_instr &instruction)
{
    const auto addr = static_cast<uint32_t>(instruction.addr);
    const auto current_addr = static_cast<uint32_t>(current_instruction().addr);
    if (addr >> 12 != current_addr >> 12)
    {
        auto *const actual = R4300::g_state.actual;
        auto *const block = g_state.runtime.block;
        const auto dynarec_interp = R4300::g_state.dynarec_interp;
        // Looks up the page.
        R4300::jump_to(addr);
        if (current_instruction().addr != addr) return false;
        R4300::g_state.actual = actual;
        g_state.runtime.block = block;
        R4300::g_state.dynarec_interp = dynarec_interp;
        set_pc(current_addr);
        R4300::g_state.PC = &instruction;
    }
    if (!is_compiled(addr)) R4300::recompile(addr);
    return true;
}

// Decodes delay slots once they run, since they can be in a page that isn't mapped.
static void run_undecoded()
{
    auto &instruction = *R4300::g_state.PC;
    if (!g_state.runtime.run && !R4300::g_state.skip_jump && !compile_delay_slot_ahead(instruction)) return;
    if (decode(instruction)) instruction.ops();
}

// COMPAT: Long chains of jumps in delay slots end here, and abandon all of their branches. SM64 and its decomp hacks
// don't have jumps in delay slots.
static void leave_buffer()
{
    set_pc(static_cast<uint32_t>(R4300::g_state.PC->addr) + 4);
}

static void prepare_delay_slots()
{
    auto *const current = &current_instruction();
    auto *const last = &g_state.runtime.instructions.back();
    const auto addr = static_cast<uint32_t>(current->addr);
    for (auto *instruction = current + 1; instruction <= last; ++instruction)
    {
        instruction->addr = addr + static_cast<uint32_t>(instruction - current) * 4;
        instruction->ops = instruction == last ? leave_buffer : run_undecoded;
    }
}

void set_pc(uint32_t addr)
{
    auto *const current = &current_instruction();
    current[0].addr = addr;
    // Some handlers still advance PC after an interrupt has changed it.
    current[1].addr = addr + 4;
    R4300::g_state.PC = current;
}

void interpret_at_pc()
{
    // Otherwise PC already is at the exception handler.
    if (!decode(current_instruction())) return;
    prepare_delay_slots();
    current_instruction().ops();
    set_pc(static_cast<uint32_t>(R4300::g_state.PC->addr));
}

// Continues with compiled code after an instruction has been interpreted.
static void resume()
{
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    auto *const block = g_state.runtime.block;
    // Outdated code only keeps running until it leaves its page.
    const bool leaves_page = !block || addr >> 12 != static_cast<uint32_t>(block->start) >> 12;
    if (leaves_page && R4300::g_state.invalid_code[addr >> 12] && !R4300::g_state.skip_jump)
    {
        R4300::jump_to(addr);
        return;
    }
    // Stay in blocks that continue in other pages, whose own blocks might not have been compiled yet.
    if (block && R4300::is_local_address(*block, addr))
    {
        const auto index = (addr - static_cast<uint32_t>(block->start)) / 4;
        if (index >= R4300::page_slots && block->compiled[index])
        {
            resume_at(*block, index);
            return;
        }
    }
    jump();
}

void interpret_run()
{
    const auto header = read_run_header(g_state.runtime.run);
    g_state.runtime.block = header.block;
    const auto &addr = current_instruction().addr;
    // jump() clears the run.
    while (!R4300::g_state.stop && g_state.runtime.run && addr >= header.start_addr && addr < header.end_addr)
        interpret_at_pc();
    if (R4300::g_state.stop)
        stop();
    else
        resume();
}

// Returns whether an instruction is a likely branch that skips its delay slot.
static bool is_annulling(uint32_t word)
{
    R4300::precomp_instr instruction{};
    const auto opcode = R4300::decode_instruction(instruction, word);
    // Only valid for branches that have these operands.
    const auto rs = [&] { return *instruction.f.i.rs; };
    const auto rt = [&] { return *instruction.f.i.rt; };
    const bool condition = R4300::g_state.FCR31 & 0x800000;

    using enum R4300::InstructionOpcode;
    switch (opcode)
    {
    case BEQL:
        return rs() != rt();
    case BNEL:
        return rs() == rt();
    case BLEZL:
        return rs() > 0;
    case BGTZL:
        return rs() <= 0;
    case BLTZL:
    case BLTZALL:
        return rs() >= 0;
    case BGEZL:
    case BGEZALL:
        return rs() < 0;
    case BC1FL:
        return condition;
    case BC1TL:
        return !condition;
    default:
        return false;
    }
}

void interpret_mismatch()
{
    const auto header = read_run_header(g_state.runtime.run);
    g_state.runtime.block = header.block;
    uint32_t word;
    const auto offset = static_cast<uint32_t>(current_instruction().addr) - header.start_addr;
    std::memcpy(&word, g_state.runtime.run + sizeof(header) + offset, sizeof(word));
    // COMPAT: Compiled code counts everything in front of annulled branches, but not the branch and its delay slot. The
    // interpreter counts either all or none of them.
    if (is_annulling(word))
    {
        R4300::update_count();
        R4300::g_state.last_addr = static_cast<uint32_t>(current_instruction().addr) + 8;
    }
    // Exceptions in the delay slot have to know that the branch is interpreted.
    R4300::g_state.dynarec_interp = true;
    interpret_at_pc();
    R4300::g_state.dynarec_interp = false;
    if (R4300::g_state.stop)
        stop();
    else
        resume();
}

void run_interpreter_call()
{
    const auto &call = g_state.runtime.interpreter_call;
    set_pc(static_cast<uint32_t>(current_instruction().addr));
    // The block has been compiled from this word, even if the memory has changed since.
    R4300::decode_instruction(current_instruction(), call.word);
    call.handler();
    set_pc(static_cast<uint32_t>(R4300::g_state.PC->addr));
}

void run_interpreted_branch()
{
    // Exceptions in the delay slot have to know that the branch is interpreted.
    R4300::g_state.dynarec_interp = true;
    prepare_delay_slots();
    run_interpreter_call();
    R4300::g_state.dynarec_interp = false;
    resume();
}

// Runs the first instruction after entering a block that has been looked up.
static void run_first_instruction()
{
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    if (!is_compiled(addr))
    {
        R4300::recompile(addr);
        // Exceptions in the delay slot have to know that the branch is interpreted.
        R4300::g_state.dynarec_interp = true;
    }
    if (current_instruction().addr == addr)
    {
        g_state.runtime.block = R4300::g_state.blocks[addr >> 12];
        interpret_at_pc();
    }
    else
        // The address isn't mapped, so PC already is at the exception handler.
        run_first_instruction();
    R4300::g_state.dynarec_interp = false;
    resume();
}

void enter_not_compiled()
{
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    // Outdated blocks don't get any new code. Looking up the address replaces them.
    if (R4300::g_state.invalid_code[addr >> 12] && !R4300::g_state.skip_jump)
        R4300::jump_to(addr);
    else
        run_first_instruction();
}

void leave_fragment()
{
    const auto addr = static_cast<uint32_t>(current_instruction().addr);
    auto &block = *g_state.runtime.block;
    const auto index = (addr - static_cast<uint32_t>(block.start)) / 4;
    if (!block.redirected) resume_at(block, index);
    // The block is outdated, so the code that has been compiled for the target must not be used.
    else if (index < R4300::page_slots)
        enter_not_compiled();
    else
        R4300::jump_to(addr);
}

// COMPAT: The first instruction of the next block is always interpreted. That matters for the timing, since annulled
// branches count differently in compiled code.
void enter_next_block()
{
    R4300::jump_to(static_cast<uint32_t>(current_instruction().addr));
    run_first_instruction();
}
} // namespace Core::Dynarec
