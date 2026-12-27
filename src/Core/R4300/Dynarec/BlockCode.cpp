/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Codegen.hpp"

#include <Alloc.hpp>
#include <Core.hpp>
#include <R4300/Macros.hpp>

#if defined(_M_X64) || defined(__x86_64__)
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>
#elif defined(_M_IX86) || defined(__i386__)
#include <R4300/x86/RegCache.hpp>
#endif

#include <cstdlib>
#include <format>

RecompState g_recomp;
DynarecState g_dynarec;

DynarecAssemblerScope::DynarecAssemblerScope(bool active)
{
    if (active)
    {
        m_saved = g_dynarec.assembler;
        m_code = *m_saved.inst_pointer;
    }
}

DynarecAssemblerScope::~DynarecAssemblerScope()
{
    if (!m_saved.inst_pointer) return;
    g_dynarec.assembler = m_saved;
    *m_saved.inst_pointer = m_code;
}

void dynarec_init_block_code(precomp_block &block, int32_t length, [[maybe_unused]] bool new_block)
{
    if (!block.code)
    {
        block.code = alloc_dynarec_code(CODE_BLOCK_SIZE);
        if (!block.code)
        {
            g_core->log_error(std::format("[Dynarec] Failed to allocate code buffer for block {:#010x}", block.start));
            std::abort();
        }
        g_dynarec.assembler.max_code_length = CODE_BLOCK_SIZE;
    }
    else
    {
        g_dynarec.assembler.max_code_length = block.max_code_length;
    }
    g_dynarec.assembler.code_length = 0;
    g_dynarec.assembler.inst_pointer = &block.code;

    free(block.jumps_table);
    block.jumps_table = nullptr;
    dynarec_init_assembler(nullptr, 0);
    init_cache(block.block);

#if defined(_M_X64) || defined(__x86_64__)
    block.interrupt_delivery_offset = 0;
    const auto stub_size = dynarec_emit_not_compiled_stubs(block.block, length);
    for (int32_t i = 0; i < length; ++i) block.block[i].local_addr = i * stub_size;
#else
    static int32_t stub_code_length = 0;
    if (new_block)
    {
        for (int32_t i = 0; i < length; ++i)
        {
            g_recomp.dst = &block.block[i];
            dynarec_emit_not_compiled();
        }
        stub_code_length = g_dynarec.assembler.code_length;
    }
    else
    {
        g_dynarec.assembler.code_length = stub_code_length;
        const auto stub_size = length ? stub_code_length / length : 0;
        for (int32_t i = 0; i < length; ++i) block.block[i].local_addr = i * stub_size;
    }
#endif

    if (length) g_recomp.dst = &block.block[length - 1];
    free_all_registers();
    block.code_length = g_dynarec.assembler.code_length;
    block.max_code_length = g_dynarec.assembler.max_code_length;
    dynarec_finish_assembler(&block.jumps_table, &block.jumps_number);
    g_core->log_trace(std::format("[Dynarec] stubs block={:#010x} guest_slots={} code_bytes={} capacity_bytes={}",
        block.start, length, block.code_length, block.max_code_length));
}

void dynarec_begin_block(precomp_block &block, int32_t start, const int32_t *source)
{
    g_recomp.dst_block = &block;
    g_dynarec.assembler.code_length = block.code_length;
    g_dynarec.assembler.max_code_length = block.max_code_length;
    g_dynarec.assembler.inst_pointer = &block.code;
    dynarec_init_assembler(block.jumps_table, block.jumps_number);
    init_cache(block.block + start);
#if defined(_M_X64) || defined(__x86_64__)
    dynarec::begin_asmjit_block();
    analyze_block_liveness(source, block, start);
#else
    (void)source;
#endif
}

void dynarec_begin_instruction(precomp_instr &instruction, uint32_t word)
{
    g_recomp.dst = &instruction;
    g_recomp.src = word;
#if defined(_M_X64) || defined(__x86_64__)
    instruction.local_addr = dynarec::current_code_length();
    begin_instruction_cop1_state();
#else
    instruction.local_addr = g_dynarec.assembler.code_length;
#endif
}

void dynarec_begin_delay_slot_instruction()
{
#if defined(_M_X64) || defined(__x86_64__)
    begin_instruction_cop1_state();
#endif
}

void dynarec_emit_block_end(precomp_instr &instruction)
{
    g_recomp.dst = &instruction;
#if defined(_M_X64) || defined(__x86_64__)
    instruction.local_addr = dynarec::current_code_length();
#else
    instruction.local_addr = g_dynarec.assembler.code_length;
#endif
    dynarec_emit_fin_block();
}

void dynarec_finish_block(precomp_block &block, uint32_t addr, int32_t start, int32_t end, int32_t guest_slots)
{
#if defined(_M_X64) || defined(__x86_64__)
    clear_block_liveness();
#endif
    free_all_registers();
    const auto previous_length = block.code_length;
#if defined(_M_X64) || defined(__x86_64__)
    const auto body_end = dynarec::current_code_length();
#else
    const auto body_end = g_dynarec.assembler.code_length;
#endif
    dynarec_finalize_code(block.block, start, end, &block);
    block.code_length = g_dynarec.assembler.code_length;
    block.max_code_length = g_dynarec.assembler.max_code_length;
    dynarec_finish_assembler(&block.jumps_table, &block.jumps_number);
    g_core->log_trace(std::format("[Dynarec] compiled block={:#010x} entry={:#010x} guest_slots={} appended_bytes={} "
                                  "body_bytes={} finalization_bytes={} code_bytes={} capacity_bytes={}",
        block.start, addr, guest_slots, block.code_length - previous_length, body_end - previous_length,
        g_dynarec.assembler.code_length - body_end, block.code_length, block.max_code_length));
}

void dynarec_flush_registers()
{
    free_all_registers();
}

void dynarec_free_blocks()
{
#if defined(_M_X64) || defined(__x86_64__)
    dynarec_invalidate_jump_cache();
#endif
}
