/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>

#include <cstddef>
#include <R4300/Dynarec/AsmJitEncoder.hpp>

#include <cstdint>

#define EAX 0
#define ECX 1
#define EDX 2
#define EBX 3
#define ESP 4
#define EBP 5
#define ESI 6
#define EDI 7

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
constexpr int32_t xmm_cache_count = reg_cache_struct::xmm_register_count;

#define AX 0
#define CX 1
#define DX 2
#define BX 3
#define SP 4
#define BP 5
#define SI 6
#define DI 7

#define AL 0
#define CL 1
#define DL 2
#define BL 3
#define AH 4
#define CH 5
#define DH 6
#define BH 7

static_assert(sizeof(cache_registers) / sizeof(*cache_registers) == reg_cache_struct::register_count);

inline int64_t *&reg_cache_struct::needed_register(int32_t host)
{
    // Pack the cache_registers order, skipping RSP and the scratch registers.
    if (host <= EBX) return needed_registers[host];
    if (host <= EDI) return needed_registers[host - 1];
    return needed_registers[7 + host - R13];
}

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

void dynarec_invalidate_jump_cache();
void dynarec_emit_jump_cop1_unusable();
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
uintptr_t dynarec_get_base();

void debug();

void reserve_code(size_t required);
void put32(uint32_t dword);

void call_interrupt_delivery();
void dynarec_emit_interrupt_delivery();
void mov_reg64_imm64(int32_t reg32, uintptr_t imm64);
void set_reg8_cc(int32_t reg, X64Condition condition);
void set_reg32_cc(int32_t reg, X64Condition condition);
void lea_reg32_reg32_imm32(int32_t dst, int32_t base, int32_t disp);
void mov_m64_imm64(void *_m64, uintptr_t imm64);
void jmp(uint32_t mi_addr);
void dynarec_emit_register_jump();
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

namespace dynarec
{
// Stage one appended fragment or standalone helper. Published block offsets are
// still relative to the executable allocation, including previously compiled fragments.
class AsmJitCode
{
  public:
    AsmJitCode();
    ~AsmJitCode();

    AsmJitCode(const AsmJitCode &) = delete;
    AsmJitCode &operator=(const AsmJitCode &) = delete;

    [[nodiscard]] static AsmJitCode *active();
    [[nodiscard]] asmjit::x86::Assembler &assembler() { return m_assembler; }
    [[nodiscard]] asmjit::Section *slow_section();
    [[nodiscard]] int32_t code_length() const;
    void activate();
    void deactivate();
    void finish();

  private:
    AsmJitCode *m_previous{};
    bool m_active{};
    unsigned char **m_output{};
    int32_t m_start{};
    asmjit::CodeHolder m_code;
    asmjit::x86::Assembler m_assembler;
    asmjit::Section *m_slow_section{};
};

void begin_asmjit_block();
asmjit::Label code_label();
void bind(const asmjit::Label &label);
void emit_short(asmjit::InstId id, const asmjit::Label &target);

class SlowPath
{
  public:
    explicit SlowPath(const asmjit::Label &entry);
    ~SlowPath();

    SlowPath(const SlowPath &) = delete;
    SlowPath &operator=(const SlowPath &) = delete;

    [[nodiscard]] const asmjit::Label &continuation() const { return m_continuation; }

  private:
    asmjit::Section *m_hot_section;
    int32_t m_hot_length;
    asmjit::Label m_continuation;
};

asmjit::x86::Mem indexed_mem(uintptr_t addr, int32_t index, uint32_t size, uint32_t shift = 0, int32_t scratch = R11);
} // namespace dynarec
