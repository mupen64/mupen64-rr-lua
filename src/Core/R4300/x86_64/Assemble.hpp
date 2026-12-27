/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Precomp.hpp>

#include <cstddef>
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
void or_al_memoffs8(const unsigned char *memoffs8);
void call_near_rj(uint32_t rel32);
void jmp_m64(const void *mem);
void jmp_rip_rel_indirect();
void defer_slow_path_with_entry(int32_t branch, int32_t branch2, int32_t entry2_offset, int32_t continuation);
void cmp_m32_reg32_indexed(int32_t index_reg, uintptr_t addr64, int32_t reg32);
void mov_m64_reg64_indexed(int32_t index_reg, uintptr_t addr64, int32_t reg64);
void jmp_m64_indexed(int32_t index_reg, uintptr_t addr64);
void mov_reg8_m8_indexed(int32_t reg8, int32_t index_reg, uintptr_t addr64);
void or_reg8_m8_indexed(int32_t reg8, int32_t index_reg, uintptr_t addr64);
void jae_near_rj(uint32_t saut);
void jz_near_rj(uint32_t saut);
void jp_near_rj(uint32_t saut);
void cmovne_reg32_reg32(int32_t dst, int32_t src);
void cmp_reg64_imm32(int32_t reg64, int32_t imm32);
void mov_reg64_imm32(int32_t reg64, int32_t imm32);
void movsx_reg64_m8(int32_t reg64, const void *m8);
void movsx_reg64_m16(int32_t reg64, const void *m16);
void movsxd_reg64_m32(int32_t reg64, const void *m32);
void ucomiss_xmm_preg64(int32_t xmm, int32_t reg64);
void ucomisd_xmm_preg64(int32_t xmm, int32_t reg64);
void set_reg8_cc_np(int32_t reg);
void set_reg8_cc_p(int32_t reg);
void set_reg8_cc_be(int32_t reg);
void ror_reg64_imm8(int32_t reg64, uint8_t imm8);
void mov_reg64_m64_indexed(int32_t dst_reg, int32_t index_reg, uintptr_t addr64);
void mov_reg64_reg64(int32_t dst, int32_t src);
void sub_reg64_reg64(int32_t dst, int32_t src);
void and_reg64_reg64(int32_t dst, int32_t src);
void or_reg64_reg64(int32_t dst, int32_t src);
void xor_reg64_reg64(int32_t dst, int32_t src);
void not_reg64(int32_t reg);
void neg_reg64(int32_t reg);
void mul_reg64(int32_t reg);
void add_reg64_imm32(int32_t reg, int32_t imm32);
void or_reg64_imm32(int32_t reg, int32_t imm32);
void xor_reg64_imm32(int32_t reg, int32_t imm32);
void shl_reg64_imm8(int32_t reg, uint8_t imm8);
void shr_reg64_imm8(int32_t reg, uint8_t imm8);
void sar_reg64_imm8(int32_t reg, uint8_t imm8);
void shl_reg64_cl(int32_t reg);
void shr_reg64_cl(int32_t reg);
void sar_reg64_cl(int32_t reg);
void lea_reg64_reg64_reg64(int32_t dst, int32_t base, int32_t index);

// Base kept in r15 across recompiled code (see the dynarec_start trampoline).
uintptr_t dynarec_get_base();

void debug();

void reserve_code(size_t required);
void put8(unsigned char octet);
void put32(uint32_t dword);

void push_reg32(int32_t reg32);
void mov_eax_memoffs32(void *_memoffs32);
void cmp_reg32_m32(int32_t reg32, void *_m32);
void jne_rj(unsigned char saut);
// Patch a previously-emitted rel8 short-jump displacement (jcc/jmp) so it
// targets the current emission point. `disp_pos` is the offset of the
// displacement byte (i.e. code_length-1 right after emitting the jump with a
// placeholder of 0). This avoids hand-counting x64 instruction sizes.
void rj_patch(int32_t disp_pos);
// Patch a previously-emitted rel32 near-jump displacement (e.g. je_near_rj(0))
// so it targets the current emission point. `disp_pos` is the offset of the
// 4-byte displacement field (code_length-4 right after emitting the jump).
void rj_patch_near(int32_t disp_pos);
void defer_slow_path(int32_t branch, int32_t continuation);
void call_interrupt_delivery();
void dynarec_emit_interrupt_delivery();
void mov_reg32_imm32(int32_t reg32, uint32_t imm32);
void mov_reg64_imm64(int32_t reg32, uintptr_t imm64);
void add_reg64_reg64(uint32_t reg1, uint32_t reg2);
void mov_reg32_preg64(int32_t dst, int32_t base);
void mov_reg64_preg64(int32_t dst, int32_t base);
void mov_reg64_preg64pimm32(int32_t dst, int32_t base, int32_t disp);
void jmp_imm(int32_t saut);
void dec_reg32(int32_t reg32);
void mov_memoffs32_eax(void *_memoffs32);
void or_m32_imm32(void *_m32, uint32_t imm32);
void pop_reg32(int32_t reg32);
void add_m32_imm32(void *_m32, uint32_t imm32);
void inc_reg32(int32_t reg32);
void push_imm32(uint32_t imm32);
void add_reg32_imm8(uint32_t reg32, unsigned char imm8);
void inc_m32(void *_m32);
void cmp_m32_imm32(void *_m32, uint32_t imm32);
void mov_m32_imm32(void *_m32, uint32_t imm32);
void set_reg8_cc(int32_t reg, X64Condition condition);
void mov_reg8_imm8(int32_t reg, uint8_t imm);
void test_reg32(int32_t reg);
void test_reg64(int32_t reg);
void btr_reg32_imm8(int32_t reg, uint8_t bit);
void movzx_reg32_m8(int32_t reg, void *mem);
void movzx_reg32_m16(int32_t reg, void *mem);
void test_reg8(int32_t reg);
void set_reg32_cc(int32_t reg, X64Condition condition);
void lea_reg32_reg32_reg32(int32_t dst, int32_t base, int32_t index);
void lea_reg32_reg32_imm32(int32_t dst, int32_t base, int32_t disp);
void lea_reg64_reg64_imm32(int32_t dst, int32_t base, int32_t disp);
void lea_reg64_rip_relative(int32_t dst, int32_t disp);
void mov_m64_imm64(void *_m64, uintptr_t imm64);
void je_rj(unsigned char saut);
void jmp(uint32_t mi_addr);
void dynarec_emit_register_jump();
void cdq();
void mov_m32_reg32(void *_m32, uint32_t reg32);
void mov_m64_reg64(void *_m64, uint32_t reg64);      // x64: save full 64-bit register
void movsxd_reg64_reg32(uint32_t dst, uint32_t src); // sign-extend 32-bit reg into 64-bit reg
void mov_reg64_m64(uint32_t reg64, void *_m64);      // x64: load full 64-bit register
void je_near(uint32_t mi_addr);
void jne_near(uint32_t mi_addr);
void jge_near(uint32_t mi_addr);
void jle_rj(unsigned char saut);
void jge_rj(unsigned char saut);
void ret();
void jle_near(uint32_t mi_addr);
void call_reg32(uint32_t reg32);
void call_reg64(uint32_t reg32);
void jne_near_rj(uint32_t saut);
void jl_rj(unsigned char saut);
void sub_reg32_m32(int32_t reg32, void *_m32);
void shr_reg32_imm8(uint32_t reg32, unsigned char imm8);
void mul_m32(void *_m32);
void add_reg32_reg32(uint32_t reg1, uint32_t reg2);
void add_reg32_m32(uint32_t reg32, void *_m32);
void jmp_reg32(uint32_t reg32);
void jmp_reg64(uint32_t reg64);
void sub_reg32_imm32(int32_t reg32, uint32_t imm32);
void mov_reg32_preg32(uint32_t reg1, uint32_t reg2);
void sub_eax_imm32(uint32_t imm32);
void add_reg32_imm32(uint32_t reg32, uint32_t imm32);
void jl_near(uint32_t mi_addr);
void add_eax_imm32(uint32_t imm32);
void shl_reg32_imm8(uint32_t reg32, unsigned char imm8);
void mov_reg32_m32(uint32_t reg32, void *_m32);
void and_eax_imm32(uint32_t imm32);
void mov_al_memoffs8(unsigned char *memoffs8);
void mov_memoffs8_al(unsigned char *memoffs8);
void nop();
void mov_ax_memoffs16(uint16_t *memoffs16);
void mov_memoffs16_ax(uint16_t *memoffs16);
void cwde();
void jb_rj(unsigned char saut);
void ja_rj(unsigned char saut);
void jg_rj(unsigned char saut);
void and_ax_imm16(uint16_t imm16);
void or_ax_imm16(uint16_t imm16);
void xor_ax_imm16(uint16_t imm16);
void or_eax_imm32(uint32_t imm32);
void or_m32_reg32(void *_m32, uint32_t reg32);
void or_reg32_reg32(uint32_t reg1, uint32_t reg2);
void sar_reg32_imm8(uint32_t reg32, unsigned char imm8);
void and_reg32_reg32(uint32_t reg1, uint32_t reg2);
void xor_reg32_reg32(uint32_t reg1, uint32_t reg2);
void imul_m32(void *_m32);
void mov_reg32_reg32(uint32_t reg1, uint32_t reg2);
void idiv_m32(void *_m32);
void shr_reg32_cl(uint32_t reg32);
void shl_reg32_cl(uint32_t reg32);
void cmp_eax_imm32(uint32_t imm32);
void cmp_eax_r11(); // x64: cmp eax, r11 (compare against 64-bit value in r11)
void cmp_rax_r11(); // x64: cmp rax, r11 (full 64-bit comparison)
void mov_rax_preg32x4pimm32(int32_t reg1, int32_t reg2, uintptr_t base); // x64: mov reg1, [base + reg2*8]
void cmp_rax_imm64(uintptr_t imm64);                                     // x64: mov r11, imm64 ; cmp rax, r11
void jg_near(uint32_t mi_addr);
void add_m32_reg32(void *_m32, int32_t reg32);
void je_near_rj(uint32_t saut);
void jge_near_rj(uint32_t saut);
void jl_near_rj(uint32_t saut);
void jle_near_rj(uint32_t saut);
void call_shared_helper(const unsigned char *const *entry);
void and_reg32_m32(uint32_t reg32, void *_m32);
void or_reg32_m32(uint32_t reg32, void *_m32);
void neg_reg32(int32_t reg);
void xor_reg32_m32(uint32_t reg32, void *_m32);
void sar_reg32_cl(uint32_t reg32);
void jmp_imm_short(char saut);
void jmp_m32(void *_m32);
void mov_reg32_preg32preg32pimm32(int32_t reg1, int32_t reg2, int32_t reg3, uint32_t imm32);
void mov_reg32_preg32pimm32(int32_t reg1, int32_t reg2, uint32_t imm32);
void cmp_m32_imm8(void *_m32, unsigned char imm8);
void cmp_m8_imm8(const void *mem, uint8_t imm);
void mov_reg32_preg32x4preg32(int32_t reg1, int32_t reg2, int32_t reg3);
void mov_reg32_preg32x4preg32pimm32(int32_t reg1, int32_t reg2, int32_t reg3, uint32_t imm32);
void mov_reg32_preg32x4pimm32(int32_t reg1, int32_t reg2, uint32_t imm32);
void mov_reg32_preg32x4pimm64(int32_t reg1, int32_t reg2,
    uint64_t ptr); // x64: load 64-bit ptr into R10 then mov [idx*4+R10]
void mov_reg32_preg32x4_r10(int32_t dst_reg, int32_t index_reg,
    uint64_t func_ptr); // x64: load 64-bit func_ptr into R10 then mov [idx*4+R10]
void cmp_reg32_prx4_r10(int32_t index_reg,
    uint64_t func_ptr);                 // x64: load 64-bit func_ptr into R10, mov to r11, for compare ops
void mov_rax_r11_idx4(int32_t idx_reg); // x64: mov rax, [r11 + idx*4] - base already in r11
void and_reg32_imm32(int32_t reg32, uint32_t imm32);
void and_reg32_imm32(int32_t reg32, uint32_t imm32);
void sub_reg32_reg32(int32_t reg1, int32_t reg2);
void cbw();
void and_reg32_imm8(int32_t reg32, unsigned char imm8);
void cmp_reg32_imm8(int32_t reg32, unsigned char imm8);
void add_m32_imm8(void *_m32, unsigned char imm8);
void mov_reg8_m8(int32_t reg8, unsigned char *m8);
void mov_preg32preg32pimm32_reg8(int32_t reg1, int32_t reg2, uint32_t imm32, int32_t reg8);
void mov_preg32pimm32_reg16(int32_t reg32, uint32_t imm32, int32_t reg16);
void cmp_reg32_imm32(int32_t reg32, uint32_t imm32);
void mov_preg32pimm32_reg32(int32_t reg1, uint32_t imm32, int32_t reg2);
void fld_fpreg(int32_t fpreg);
void fld_preg32_dword(int32_t reg32);
void fdiv_preg32_dword(int32_t reg32);

// SSE single-precision emitters (FP JIT port)
void movaps_xmm_xmm(int32_t dst, int32_t src);
void andps_xmm_m128(int32_t dst, const void *mask);
void xorps_xmm_m128(int32_t dst, const void *mask);
void ucomis_xmm_mem(int32_t xmm, const void *value, bool single_precision);
void movss_xmm_preg64(int32_t xmm, int32_t reg64);
void movss_preg64_xmm(int32_t reg64, int32_t xmm);
void movss_xmm_m32(int32_t xmm, const void *mem);
void movss_m32_xmm(void *mem, int32_t xmm);
void movss_xmm_m32_indexed(int32_t xmm, int32_t index_reg, uintptr_t addr64);
void movss_m32_indexed_xmm(int32_t index_reg, uintptr_t addr64, int32_t xmm);
void movsd_xmm_m64(int32_t xmm, const void *mem);
void movsd_m64_xmm(void *mem, int32_t xmm);
void movd_reg32_xmm(int32_t dst_gpr, int32_t src_xmm);
void movd_xmm_reg32(int32_t dst_xmm, int32_t src_gpr);
void movq_reg64_xmm(int32_t dst_gpr, int32_t src_xmm);
void movq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr);
void cvttss2si_reg32_xmm(int32_t dst, int32_t xmm);
void cvtss2si_reg32_xmm(int32_t dst, int32_t xmm);
void cvttss2si_reg64_xmm(int32_t dst, int32_t xmm);
void cvtss2si_reg64_xmm(int32_t dst, int32_t xmm);
void cvtsi2ss_xmm_reg32(int32_t dst_xmm, int32_t src_gpr);
void cvtsi2ssq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr);
void cvtsi2sd_xmm_reg32(int32_t dst_xmm, int32_t src_gpr);
void cvtsi2sdq_xmm_reg64(int32_t dst_xmm, int32_t src_gpr);
void addss_xmm_xmm(int32_t dst, int32_t src);
void addss_xmm_preg64(int32_t xmm, int32_t reg64);
void subss_xmm_xmm(int32_t dst, int32_t src);
void subss_xmm_preg64(int32_t xmm, int32_t reg64);
void mulss_xmm_xmm(int32_t dst, int32_t src);
void mulss_xmm_preg64(int32_t xmm, int32_t reg64);
void divss_xmm_xmm(int32_t dst, int32_t src);
void divss_xmm_preg64(int32_t xmm, int32_t reg64);
void sqrtss_xmm_preg64(int32_t xmm, int32_t reg64);
void andps_xmm_xmm(int32_t dst, int32_t src);
void xorps_xmm_xmm(int32_t dst, int32_t src);
void ucomiss_xmm_xmm(int32_t a, int32_t b);
// SSE double-precision emitters (FP JIT port)
void movsd_xmm_preg64(int32_t xmm, int32_t reg64);
void movsd_preg64_xmm(int32_t reg64, int32_t xmm);
void addsd_xmm_xmm(int32_t dst, int32_t src);
void addsd_xmm_preg64(int32_t xmm, int32_t reg64);
void subsd_xmm_xmm(int32_t dst, int32_t src);
void subsd_xmm_preg64(int32_t xmm, int32_t reg64);
void mulsd_xmm_xmm(int32_t dst, int32_t src);
void mulsd_xmm_preg64(int32_t xmm, int32_t reg64);
void divsd_xmm_xmm(int32_t dst, int32_t src);
void divsd_xmm_preg64(int32_t xmm, int32_t reg64);
void sqrtsd_xmm_preg64(int32_t xmm, int32_t reg64);
void andpd_xmm_xmm(int32_t dst, int32_t src);
void xorpd_xmm_xmm(int32_t dst, int32_t src);
void ucomisd_xmm_xmm(int32_t a, int32_t b);
void cvtss2sd_xmm_preg64(int32_t xmm, int32_t reg64);
void cvtsd2ss_xmm_preg64(int32_t xmm, int32_t reg64);
void cvttss2si_reg32_preg64(int32_t dst, int32_t base);
void cvtss2si_reg32_preg64(int32_t dst, int32_t base);
void mov_preg64_reg32(int32_t base, int32_t src);
void cvttss2si_reg64_preg64(int32_t dst, int32_t base);
void cvtss2si_reg64_preg64(int32_t dst, int32_t base);
void mov_preg64_reg64(int32_t base, int32_t src);
void cvttsd2si_reg32_xmm(int32_t dst, int32_t xmm);
void cvttsd2si_reg32_preg64(int32_t dst, int32_t base);
void cvtsd2si_reg32_xmm(int32_t dst, int32_t xmm);
void cvtsd2si_reg32_preg64(int32_t dst, int32_t base);
void cvttsd2si_reg64_xmm(int32_t dst, int32_t xmm);
void cvttsd2si_reg64_preg64(int32_t dst, int32_t base);
void cvtsd2si_reg64_xmm(int32_t dst, int32_t xmm);
void cvtsd2si_reg64_preg64(int32_t dst, int32_t base);
void cvtsi2ss_xmm_preg64(int32_t xmm, int32_t base);
void cvtsi2ssq_xmm_preg64(int32_t xmm, int32_t base);
void cvtsi2sd_xmm_preg64(int32_t xmm, int32_t base);
void cvtsi2sdq_xmm_preg64(int32_t xmm, int32_t base);
void sqrtsd_xmm_xmm(int32_t dst, int32_t src);
void cvtss2sd_xmm_xmm(int32_t dst, int32_t src);
void cvtsd2ss_xmm_xmm(int32_t dst, int32_t src);
void stmxcsr_m32(void *m32);
void ldmxcsr_m32(void *m32);
void fstp_fpreg(int32_t fpreg);
void fstp_preg32_dword(int32_t reg32);
void mov_preg32_reg32(int32_t reg1, int32_t reg2);
void fldz();
void fchs();
void fstp_preg32_qword(int32_t reg32);
void fadd_preg32_dword(int32_t reg32);
void fmul_preg32_dword(int32_t reg32);
void fcomp_preg32_dword(int32_t reg32);
void and_m32_imm32(void *_m32, uint32_t imm32);
void fistp_m32(void *_m32);
void fistp_m64(uint64_t *m64);
void div_m32(void *_m32);
void mov_reg16_m16(int32_t reg16, uint16_t *m16);
void mov_m16_reg16(uint16_t *m16, int32_t reg16);
void fld_preg32_qword(int32_t reg32);
void fadd_preg32_qword(int32_t reg32);
void fdiv_preg32_qword(int32_t reg32);
void fsub_preg32_dword(int32_t reg32);
void xor_reg32_imm32(int32_t reg32, uint32_t imm32);
void xor_al_imm8(unsigned char imm8);
void mov_preg32pimm32_reg8(int32_t reg32, uint32_t imm32, int32_t reg8);
void xor_reg8_imm8(int32_t reg8, unsigned char imm8);
void fsub_preg32_qword(int32_t reg32);
void fmul_preg32_qword(int32_t reg32);
void sub_m32_imm32(void *_m32, uint32_t imm32);
void jbe_rj(unsigned char saut);
void cmp_reg64_reg64(int32_t reg1, int32_t reg2);
void or_reg32_imm32(int32_t reg32, uint32_t imm32);
void and_al_imm8(unsigned char imm8);
void test_al_imm8(unsigned char imm8);
void cmp_al_imm8(unsigned char imm8);
void mov_preg32pimm32_imm8(int32_t reg32, uint32_t imm32, unsigned char imm8);
void mov_m8_imm8(void *mem, uint8_t imm);
void mov_m8_reg8(unsigned char *m8, int32_t reg8);
void test_reg32_imm32(int32_t reg32, uint32_t imm32);
void imul_reg32(uint32_t reg32);
void imul_reg32_imm32(int32_t reg, uint32_t imm);
void mul_reg32(uint32_t reg32);
void idiv_reg32(uint32_t reg32);
void div_reg32(uint32_t reg32);
void cmp_preg32pimm32_imm8(int32_t reg32, uint32_t imm32, unsigned char imm8);
void test_m8_imm8(const void *mem, uint8_t imm);
void test_m32_imm32(void *_m32, uint32_t imm32);
void fldcw_m16(uint16_t *m16);
void fsqrt();
void fabs_();
void fistp_preg32_qword(int32_t reg32);
void fistp_preg32_dword(int32_t reg32);
void fcomip_fpreg(int32_t fpreg);
void fucomi_fpreg(int32_t fpreg);
void fucomip_fpreg(int32_t fpreg);
void ffree_fpreg(int32_t fpreg);
void jp_rj(unsigned char saut);
void jae_rj(unsigned char saut);
void fild_preg32_qword(int32_t reg32);
void fild_preg32_dword(int32_t reg32);
void fclex();
void fstsw_ax();
void ud2();

// x64: 64-bit address variants — load addr into R11, add index reg, dereference [r11]
void cmp_preg32pimm32_imm8_r11(int32_t reg32, uintptr_t addr64, unsigned char imm8);
void mov_reg32_preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
void mov_preg32pimm32_reg8_r11(int32_t reg32, uintptr_t addr64, int32_t reg8);
void mov_preg32pimm32_imm8_r11(int32_t reg32, uintptr_t addr64, unsigned char imm8);
void mov_preg32pimm32_reg16_r11(int32_t reg32, uintptr_t addr64, int32_t reg16);
void mov_preg32pimm32_reg32_r11(int32_t reg1, uintptr_t addr64, int32_t reg2);
void movsx_reg64_8preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
void movsx_reg64_16preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
void movsxd_reg64_32preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
void movzx_reg32_8preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
void movzx_reg32_16preg32pimm32_r11(int32_t reg1, int32_t reg2, uintptr_t addr64);
