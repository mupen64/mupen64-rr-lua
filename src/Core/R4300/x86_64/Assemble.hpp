/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>
#include <R4300/x86_64/RegisterPlan.hpp>

#include <cassert>
#include <cstddef>
#include <R4300/Dynarec/AsmJitCode.hpp>
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>
#include <span>

namespace Core::Dynarec
{
constexpr auto branch_result_reg = asmjit::x86::r12;
// Physical register IDs.
constexpr int32_t cache_registers[] = {
    asmjit::x86::Gp::kIdAx,
    asmjit::x86::Gp::kIdCx,
    asmjit::x86::Gp::kIdDx,
    asmjit::x86::Gp::kIdBx,
    asmjit::x86::Gp::kIdBp,
    asmjit::x86::Gp::kIdSi,
    asmjit::x86::Gp::kIdDi,
    asmjit::x86::Gp::kIdR13,
    asmjit::x86::Gp::kIdR14,
};
constexpr int32_t xmm_cache_first = 4;

static_assert(sizeof(cache_registers) / sizeof(*cache_registers) == gpr_slot_count);
static_assert(xmm_cache_first + xmm_slot_count == 16);

/** Gets the assembler that code is currently being emitted to. One must be active. */
inline asmjit::x86::Assembler &assembler()
{
    auto *active = active_assembler();
    assert(active);
    return *active;
}

/** Gets the opposite of a condition. */
constexpr asmjit::x86::CondCode negate(asmjit::x86::CondCode condition)
{
    return static_cast<asmjit::x86::CondCode>(static_cast<uint8_t>(condition) ^ 1);
}

void invalidate_jump_table();
void emit_jump_cop1_unusable();
void cmp_reg_imm32(const asmjit::x86::Gp &reg, int32_t imm32);
void mov_reg64_imm32(const asmjit::x86::Gp &reg, int32_t imm32);
void mov_reg64_reg64(const asmjit::x86::Gp &dst, const asmjit::x86::Gp &src);

// Base kept in r15 across recompiled code (see the dynarec_start trampoline).
uintptr_t get_base();

void debug();

void reserve_code(size_t required);

void mov_reg64_imm64(const asmjit::x86::Gp &reg, uintptr_t imm64);
void set_reg32_cc(const asmjit::x86::Gp &reg, asmjit::x86::CondCode condition);
void lea_reg32_reg32_imm32(const asmjit::x86::Gp &dst, const asmjit::x86::Gp &base, int32_t disp);
void mov_m64_imm64(void *_m64, uintptr_t imm64);
/** Sets the program counter to an address, which is all that helpers know about the current instruction. */
void emit_set_pc(uint32_t addr);
void emit_set_pc(const asmjit::x86::Gp &addr);
void jmp(uint32_t mi_addr);
/** Emits a call that hands the instructions behind a header over to the interpreter. PC has to be set already. */
void emit_interpret_run(const asmjit::Label &header, void (*function)());
void emit_run_header(const asmjit::Label &label, uint32_t start_addr, uint32_t end_addr);
/**
 * Emits a jump inside of the page that keeps the current registers, which don't have to be written back. If `is_loop`
 * is set, it stays in the fragment even if that's outdated, and can_keep_registers() has to be true for its target.
 */
void jmp_with_registers(uint32_t mi_addr, bool is_loop = false);
void je_with_registers(uint32_t mi_addr, bool is_loop = false);
void je_loop_body(uint32_t offset);
void jmp_loop_body(uint32_t offset);
void emit_register_jump(bool returns_via_ra);
void je_near(uint32_t mi_addr);
void call_reg64(const asmjit::x86::Gp &reg);
void mov_reg32_reg32(const asmjit::x86::Gp &dst, const asmjit::x86::Gp &src);
void call_shared_helper(const unsigned char *const *entry);

void analyze_block_coalesced_counts(
    const int32_t *source, const R4300::precomp_block &block, int32_t start, int32_t end);
void clear_block_coalesced_counts();
void begin_coalesced_instruction(uint32_t addr);
/** `entries` has the registers that each instruction of the fragment expects. */
void emit_coalesced_entry_stubs(const R4300::precomp_block &block, std::span<RegisterMap> entries);
/** Finishes the code that has been emitted for the current fragment, and puts it into the code cache. */
void finalize_code(R4300::precomp_block &block, size_t range, std::span<RegisterMap> entries, bool restored);
bool is_in_coalesced_run(uint32_t addr);
bool is_coalesced_interior_instruction(uint32_t addr);
/** Prepares for falling into the instruction at an address, in case a coalesced run starts there. */
void emit_coalesced_run_entry(uint32_t addr);
/** Has to be called before emitting the code at an address, so that the previous branch can fall through to it. */
void resolve_fallthrough(uint32_t next_addr);

asmjit::x86::Mem indexed_mem(uintptr_t addr, const asmjit::x86::Gp &index, uint32_t size, uint32_t shift = 0,
    const asmjit::x86::Gp &scratch = asmjit::x86::r11);
void emit_trapping_alu_reg(asmjit::InstId instruction, bool is_64bit);
/** Calls a function from a slow path, keeping the cached registers intact. */
void emit_slow_path_call(uintptr_t function);
} // namespace Core::Dynarec
