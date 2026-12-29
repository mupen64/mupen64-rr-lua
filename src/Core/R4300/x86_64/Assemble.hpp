/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>

#include <cstddef>
#include <R4300/Dynarec/AsmJitCode.hpp>
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>

namespace Core::Dynarec
{
inline constexpr int EAX = 0;
inline constexpr int ECX = 1;
inline constexpr int EDX = 2;
inline constexpr int EBX = 3;
inline constexpr int ESP = 4;
inline constexpr int EBP = 5;
inline constexpr int ESI = 6;
inline constexpr int EDI = 7;

constexpr int32_t R8 = 8;
constexpr int32_t R9 = 9;
constexpr int32_t R10 = 10;
constexpr int32_t R11 = 11;
constexpr int32_t R12 = 12;
constexpr int32_t R13 = 13;
constexpr int32_t R14 = 14;
constexpr int32_t R15 = 15;

constexpr int32_t branch_result_reg = R12;
constexpr int32_t cache_registers[] = {EAX, ECX, EDX, EBX, EBP, ESI, EDI, R13, R14};
constexpr int32_t cache_register_slots = R14 + 1;
constexpr int32_t xmm_cache_first = 4;
constexpr int32_t xmm_cache_count = R4300::reg_cache_struct::xmm_register_count;

inline constexpr int AX = 0;
inline constexpr int CX = 1;
inline constexpr int DX = 2;
inline constexpr int BX = 3;
inline constexpr int SP = 4;
inline constexpr int BP = 5;
inline constexpr int SI = 6;
inline constexpr int DI = 7;

inline constexpr int AL = 0;
inline constexpr int CL = 1;
inline constexpr int DL = 2;
inline constexpr int BL = 3;
inline constexpr int AH = 4;
inline constexpr int CH = 5;
inline constexpr int DH = 6;
inline constexpr int BH = 7;

static_assert(sizeof(cache_registers) / sizeof(*cache_registers) == R4300::reg_cache_struct::register_count);

} // namespace Core::Dynarec

namespace Core::R4300
{
inline int64_t *&reg_cache_struct::needed_register(int32_t host)
{
    // Pack the cache_registers order, skipping RSP and the scratch registers.
    if (host <= Dynarec::EBX) return needed_registers[host];
    if (host <= Dynarec::EDI) return needed_registers[host - 1];
    return needed_registers[7 + host - Dynarec::R13];
}

} // namespace Core::R4300

namespace Core::Dynarec
{
enum class X64Condition : uint8_t
{
    Below = 0x92,
    Equal = 0x94,
    NotEqual = 0x95,
    Less = 0x9C,
    GreaterEqual = 0x9D,
    LessEqual = 0x9E,
    Greater = 0x9F,
};

void invalidate_jump_cache();
void emit_jump_cop1_unusable();
void call_near_rj(uint32_t rel32);
void cmp_reg64_imm32(int32_t reg64, int32_t imm32);
void mov_reg64_imm32(int32_t reg64, int32_t imm32);
void mov_reg64_reg64(int32_t dst, int32_t src);
void add_reg64_imm32(int32_t reg, int32_t imm32);
void or_reg64_imm32(int32_t reg, int32_t imm32);
void xor_reg64_imm32(int32_t reg, int32_t imm32);
void shl_reg64_imm8(int32_t reg, uint8_t imm8);
void shr_reg64_imm8(int32_t reg, uint8_t imm8);
void sar_reg64_imm8(int32_t reg, uint8_t imm8);

// Base kept in r15 across recompiled code (see the dynarec_start trampoline).
uintptr_t get_base();

void debug();

void reserve_code(size_t required);

void call_interrupt_delivery();
void emit_interrupt_delivery();
void mov_reg64_imm64(int32_t reg32, uintptr_t imm64);
void set_reg8_cc(int32_t reg, X64Condition condition);
void set_reg32_cc(int32_t reg, X64Condition condition);
void lea_reg32_reg32_imm32(int32_t dst, int32_t base, int32_t disp);
void mov_m64_imm64(void *_m64, uintptr_t imm64);
void jmp(uint32_t mi_addr);
void je_loop_body(uint32_t offset);
void jmp_loop_body(uint32_t offset);
void emit_register_jump(bool returns_via_ra);
void je_near(uint32_t mi_addr);
void jne_near(uint32_t mi_addr);
void jge_near(uint32_t mi_addr);
void jle_near(uint32_t mi_addr);
void call_reg64(uint32_t reg32);
void jl_near(uint32_t mi_addr);
void mov_reg32_reg32(uint32_t reg1, uint32_t reg2);
void cmp_eax_imm32(uint32_t imm32);
void cmp_rax_imm64(uintptr_t imm64); // x64: mov r11, imm64 ; cmp rax, r11
void jg_near(uint32_t mi_addr);
void call_shared_helper(const unsigned char *const *entry);
void cmp_reg32_imm8(int32_t reg32, unsigned char imm8);
void cmp_reg32_imm32(int32_t reg32, uint32_t imm32);

void ucomis_xmm_mem(int32_t xmm, const void *value, bool single_precision);
void test_reg32_imm32(int32_t reg32, uint32_t imm32);

void analyze_block_coalesced_counts(const int32_t *source, const R4300::precomp_block &block, int32_t start);
void clear_block_coalesced_counts();
void begin_coalesced_instruction(R4300::precomp_instr &instruction);
void emit_coalesced_entry_stubs(R4300::precomp_instr *dest, R4300::precomp_block *block);
bool is_coalesced_interior_instruction(uint32_t addr);

asmjit::x86::Mem indexed_mem(uintptr_t addr, int32_t index, uint32_t size, uint32_t shift = 0, int32_t scratch = R11);
} // namespace Core::Dynarec
