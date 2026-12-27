/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */


#include <cassert>
#include <cstdint>

#include <Core.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <R4300/Macros.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86/Assemble.hpp>

// COP1 emission helpers

static void patch_jump(uint32_t addr, uint32_t target)
{
    int32_t diff = target - addr;
    assert(-128 <= diff && diff < 128);
    (*g_dynarec.assembler.inst_pointer)[addr - 1] = (unsigned char)(diff & 0xFF);
}

static void dynarec_emit_call_noret(void (*fn)())
{
    mov_m32_imm32((uint32_t *)(&g_r4300.PC), (uint32_t)(g_recomp.dst));
    mov_reg32_imm32(EAX, (uint32_t)fn);
    call_reg32(EAX);
    ud2();
}

/**
 * Given the fp stack:
 * ST(0) = x
 * ST(1) = largest denormal (float/double)
 * Assert that x is not denormal or nan, ending with ST(0) and ST(1) popped.
 *
 * If the assert fires, an additional 'stackBase' values are popped.
 */
static void dynarec_emit_check_float_input_valid(int32_t stackBase)
{
    // if abs(x) > largest denormal, goto A
    fabs_();         // ST(0) = abs(ST(0))
    fucomi_fpreg(1); // compare ST(0) <=> ST(1)
    fstp_fpreg(1);   // pop ST(1)
    ja_rj(0);
    uint32_t jump1 = g_dynarec.assembler.code_length;

    // if abs(x) == 0, goto A
    fldz();           // push zero
    fucomip_fpreg(1); // compare ST(0) <=> ST(1), pop
    je_rj(0);
    uint32_t jump2 = g_dynarec.assembler.code_length;

    for (int32_t i = 0; i < stackBase + 1; i++) fstp_fpreg(0); // pop
    dynarec_emit_call_noret(fail_float_input);

    // A:
    patch_jump(jump1, g_dynarec.assembler.code_length);
    patch_jump(jump2, g_dynarec.assembler.code_length);
    fstp_fpreg(0); // pop
}

/**
 * Given the fp stack:
 * ST(0) = largest denormal (float/double)
 * ST(1) = x
 * Assert that x is not nan, and flush denormal x to zero, leaving a
 * replacement value on the fp stack.
 */
static void dynarec_emit_check_float_output_valid()
{
    // if abs(x) > largest denormal, goto DONE
    fld_fpreg(1);     // duplicate ST(1)
    fabs_();          // ST(0) = abs(ST(0))
    fucomip_fpreg(1); // compare ST(0) <=> ST(1), pop
    fstp_fpreg(0);    // pop
    ja_rj(0);
    uint32_t jump1 = g_dynarec.assembler.code_length;

    jp_rj(0); // if unordered (i.e. x is nan), goto FAIL
    uint32_t jump2 = g_dynarec.assembler.code_length;

    // Replace the (denormal or zero) result by zero (see CHECK_OUTPUT in
    // cop1_helpers.hpp for reasoning)

    fldz();           // push zero
    fucomip_fpreg(1); // compare ST(0) <=> ST(1), pop

    je_rj(0); // if equal (x = 0 or -0), goto DONE
    uint32_t jump3 = g_dynarec.assembler.code_length;

    ja_rj(0); // if 0 > x, goto NEGATIVE
    uint32_t jump4 = g_dynarec.assembler.code_length;

    // POSITIVE:
    fstp_fpreg(0);    // pop
    fldz();           // push zero
    jmp_imm_short(0); // goto DONE
    uint32_t jump5 = g_dynarec.assembler.code_length;

    // FAIL:
    patch_jump(jump2, g_dynarec.assembler.code_length);
    fstp_fpreg(0); // pop
    dynarec_emit_call_noret(fail_float_output);

    // NEGATIVE:
    patch_jump(jump4, g_dynarec.assembler.code_length);
    fstp_fpreg(0); // pop
    fldz();        // push zero
    fchs();        // negate it

    // DONE:
    patch_jump(jump1, g_dynarec.assembler.code_length);
    patch_jump(jump3, g_dynarec.assembler.code_length);
    patch_jump(jump5, g_dynarec.assembler.code_length);
}

/**
 * Assert that the last x87 operation did not result in a (masked) Invalid
 * Operation exception. fclex must be called immediately before the operation.
 *
 * Clobbers eax.
 */
static void dynarec_emit_check_float_conversion_valid()
{
    if (!g_core->cfg->float_exception_emulation) return;

    fstsw_ax();
    test_al_imm8(1); // Invalid Operation bit
    je_rj(0);        // jump if not set (i.e. ZF = 1)
    uint32_t jump1 = g_dynarec.assembler.code_length;

    dynarec_emit_call_noret(fail_float_convert);

    patch_jump(jump1, g_dynarec.assembler.code_length);
}

static void dynarec_emit_check_result_valid_s()
{
    if (!g_core->cfg->float_exception_emulation) return;

    mov_reg32_imm32(EBX, (uint32_t)&largest_denormal_float);
    fld_preg32_dword(EBX);
    dynarec_emit_check_float_output_valid();
}

// Register transfers

void dynarec_emit_mfc1()
{
#ifdef INTERPRET_MFC1
    dynarec_emit_interpreter_call((uint32_t)MFC1, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.r.nrd]));
    mov_reg32_preg32(EBX, EAX);
    mov_m32_reg32((uint32_t *)g_recomp.dst->f.r.rt, EBX);
    sar_reg32_imm8(EBX, 31);
    mov_m32_reg32(((uint32_t *)g_recomp.dst->f.r.rt) + 1, EBX);
#endif
}

void dynarec_emit_dmfc1()
{
#ifdef INTERPRET_DMFC1
    dynarec_emit_interpreter_call((uint32_t)DMFC1, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.r.nrd]));
    mov_reg32_preg32(EBX, EAX);
    mov_reg32_preg32pimm32(ECX, EAX, 4);
    mov_m32_reg32((uint32_t *)g_recomp.dst->f.r.rt, EBX);
    mov_m32_reg32(((uint32_t *)g_recomp.dst->f.r.rt) + 1, ECX);
#endif
}

void dynarec_emit_cfc1()
{
#ifdef INTERPRET_CFC1
    dynarec_emit_interpreter_call((uint32_t)CFC1, 0);
#else
    dynarec_emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.nrd == 31)
        mov_eax_memoffs32((uint32_t *)&g_r4300.FCR31);
    else
        mov_eax_memoffs32((uint32_t *)&g_r4300.FCR0);
    mov_memoffs32_eax((uint32_t *)g_recomp.dst->f.r.rt);
    sar_reg32_imm8(EAX, 31);
    mov_memoffs32_eax(((uint32_t *)g_recomp.dst->f.r.rt) + 1);
#endif
}

void dynarec_emit_mtc1()
{
#ifdef INTERPRET_MTC1
    dynarec_emit_interpreter_call((uint32_t)MTC1, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_m32(EBX, (uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.r.nrd]));
    mov_preg32_reg32(EBX, EAX);
#endif
}

void dynarec_emit_dmtc1()
{
#ifdef INTERPRET_DMTC1
    dynarec_emit_interpreter_call((uint32_t)DMTC1, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_m32(EBX, ((uint32_t *)g_recomp.dst->f.r.rt) + 1);
    mov_reg32_m32(EDX, (uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.r.nrd]));
    mov_preg32_reg32(EDX, EAX);
    mov_preg32pimm32_reg32(EDX, 4, EBX);
#endif
}

void dynarec_emit_ctc1()
{
#ifdef INTERPRET_CTC1
    dynarec_emit_interpreter_call((uint32_t)CTC1, 0);
#else
    dynarec_emit_check_cop1_unusable();

    if (g_recomp.dst->f.r.nrd != 31) return;
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rt);
    mov_memoffs32_eax((uint32_t *)&g_r4300.FCR31);
    and_eax_imm32(3);

    cmp_eax_imm32(0);
    jne_rj(12);
    mov_m32_imm32((uint32_t *)&g_r4300.rounding_mode, MUP_ROUND_NEAREST); // 10
    jmp_imm_short(48);                                                    // 2

    cmp_eax_imm32(1);                                                   // 5
    jne_rj(12);                                                         // 2
    mov_m32_imm32((uint32_t *)&g_r4300.rounding_mode, MUP_ROUND_TRUNC); // 10
    jmp_imm_short(29);                                                  // 2

    cmp_eax_imm32(2);                                                  // 5
    jne_rj(12);                                                        // 2
    mov_m32_imm32((uint32_t *)&g_r4300.rounding_mode, MUP_ROUND_CEIL); // 10
    jmp_imm_short(10);                                                 // 2

    mov_m32_imm32((uint32_t *)&g_r4300.rounding_mode, MUP_ROUND_FLOOR); // 10

    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
#endif
}

// COP1 branch conditions

void dynarec_emit_bc1f_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    jne_rj(12);
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    jmp_imm_short(10);                                               // 2
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
}

void dynarec_emit_bc1t_test()
{
    test_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);
    je_rj(12);
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 1); // 10
    jmp_imm_short(10);                                               // 2
    mov_m32_imm32((uint32_t *)(&g_dynarec.runtime.branch_taken), 0); // 10
}

// Single-precision operations

static void dynarec_emit_check_eax_valid_s(int32_t stackBase)
{
    if (!g_core->cfg->float_exception_emulation) return;

    mov_reg32_imm32(EBX, (uint32_t)&largest_denormal_float);
    fld_preg32_dword(EBX);
    fld_preg32_dword(EAX);
    dynarec_emit_check_float_input_valid(stackBase);
}

void dynarec_emit_add_s()
{
#ifdef INTERPRET_ADD_S
    dynarec_emit_interpreter_call((uint32_t)ADD_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_s(1);
    fadd_preg32_dword(EAX);
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_sub_s()
{
#ifdef INTERPRET_SUB_S
    dynarec_emit_interpreter_call((uint32_t)SUB_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_s(1);
    fsub_preg32_dword(EAX);
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_mul_s()
{
#ifdef INTERPRET_MUL_S
    dynarec_emit_interpreter_call((uint32_t)MUL_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_s(1);
    fmul_preg32_dword(EAX);
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_div_s()
{
#ifdef INTERPRET_DIV_S
    dynarec_emit_interpreter_call((uint32_t)DIV_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_s(1);
    fdiv_preg32_dword(EAX);
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_sqrt_s()
{
#ifdef INTERPRET_SQRT_S
    dynarec_emit_interpreter_call((uint32_t)SQRT_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    fsqrt();
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_abs_s()
{
#ifdef INTERPRET_ABS_S
    dynarec_emit_interpreter_call((uint32_t)ABS_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(1);
    fld_preg32_dword(EAX);
    fabs_();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_mov_s()
{
#ifdef INTERPRET_MOV_S
    dynarec_emit_interpreter_call((uint32_t)MOV_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    mov_reg32_preg32(EBX, EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg32_reg32(EAX, EBX);
#endif
}

void dynarec_emit_neg_s()
{
#ifdef INTERPRET_NEG_S
    dynarec_emit_interpreter_call((uint32_t)NEG_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    fchs();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_round_l_s()
{
#ifdef INTERPRET_ROUND_L_S
    dynarec_emit_interpreter_call((uint32_t)ROUND_L_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.round_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_trunc_l_s()
{
#ifdef INTERPRET_TRUNC_L_S
    dynarec_emit_interpreter_call((uint32_t)TRUNC_L_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.trunc_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_ceil_l_s()
{
#ifdef INTERPRET_CEIL_L_S
    dynarec_emit_interpreter_call((uint32_t)CEIL_L_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.ceil_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_floor_l_s()
{
#ifdef INTERPRET_FLOOR_L_S
    dynarec_emit_interpreter_call((uint32_t)FLOOR_L_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.floor_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_round_w_s()
{
#ifdef INTERPRET_ROUND_W_S
    dynarec_emit_interpreter_call((uint32_t)ROUND_W_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.round_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_trunc_w_s()
{
#ifdef INTERPRET_TRUNC_W_S
    dynarec_emit_interpreter_call((uint32_t)TRUNC_W_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.trunc_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_ceil_w_s()
{
#ifdef INTERPRET_CEIL_W_S
    dynarec_emit_interpreter_call((uint32_t)CEIL_W_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.ceil_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_floor_w_s()
{
#ifdef INTERPRET_FLOOR_W_S
    dynarec_emit_interpreter_call((uint32_t)FLOOR_W_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.floor_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_cvt_d_s()
{
#ifdef INTERPRET_CVT_D_S
    dynarec_emit_interpreter_call((uint32_t)CVT_D_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_cvt_w_s()
{
#ifdef INTERPRET_CVT_W_S
    dynarec_emit_interpreter_call((uint32_t)CVT_W_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_cvt_l_s()
{
#ifdef INTERPRET_CVT_L_S
    dynarec_emit_interpreter_call((uint32_t)CVT_L_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_s(0);
    fclex();
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_c_f_s()
{
#ifdef INTERPRET_C_F_S
    dynarec_emit_interpreter_call((uint32_t)C_F_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000);
#endif
}

void dynarec_emit_c_un_s()
{
#ifdef INTERPRET_C_UN_S
    dynarec_emit_interpreter_call((uint32_t)C_UN_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(12);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
    jmp_imm_short(10);                                    // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
#endif
}

void dynarec_emit_c_eq_s()
{
#ifdef INTERPRET_C_EQ_S
    dynarec_emit_interpreter_call((uint32_t)C_EQ_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    if (g_core->cfg->c_eq_s_nan_accurate)
    {
        jp_rj(12);
    }
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ueq_s()
{
#ifdef INTERPRET_C_UEQ_S
    dynarec_emit_interpreter_call((uint32_t)C_UEQ_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_olt_s()
{
#ifdef INTERPRET_C_OLT_S
    dynarec_emit_interpreter_call((uint32_t)C_OLT_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jae_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ult_s()
{
#ifdef INTERPRET_C_ULT_S
    dynarec_emit_interpreter_call((uint32_t)C_ULT_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jae_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ole_s()
{
#ifdef INTERPRET_C_OLE_S
    dynarec_emit_interpreter_call((uint32_t)C_OLE_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    ja_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ule_s()
{
#ifdef INTERPRET_C_ULE_S
    dynarec_emit_interpreter_call((uint32_t)C_ULE_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    ja_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_sf_s()
{
#ifdef INTERPRET_C_SF_S
    dynarec_emit_interpreter_call((uint32_t)C_SF_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000);
#endif
}

void dynarec_emit_c_ngle_s()
{
#ifdef INTERPRET_C_NGLE_S
    dynarec_emit_interpreter_call((uint32_t)C_NGLE_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(12);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
    jmp_imm_short(10);                                    // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
#endif
}

void dynarec_emit_c_seq_s()
{
#ifdef INTERPRET_C_SEQ_S
    dynarec_emit_interpreter_call((uint32_t)C_SEQ_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ngl_s()
{
#ifdef INTERPRET_C_NGL_S
    dynarec_emit_interpreter_call((uint32_t)C_NGL_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_lt_s()
{
#ifdef INTERPRET_C_LT_S
    dynarec_emit_interpreter_call((uint32_t)C_LT_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jae_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_nge_s()
{
#ifdef INTERPRET_C_NGE_S
    dynarec_emit_interpreter_call((uint32_t)C_NGE_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jae_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_le_s()
{
#ifdef INTERPRET_C_LE_S
    dynarec_emit_interpreter_call((uint32_t)C_LE_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    ja_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ngt_s()
{
#ifdef INTERPRET_C_NGT_S
    dynarec_emit_interpreter_call((uint32_t)C_NGT_S, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    fld_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fld_preg32_dword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    ja_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

// Double-precision operations

static void dynarec_emit_check_eax_valid_d(int32_t stackBase)
{
    if (!g_core->cfg->float_exception_emulation) return;

    mov_reg32_imm32(EBX, (uint32_t)&largest_denormal_double);
    fld_preg32_qword(EBX);
    fld_preg32_qword(EAX);
    dynarec_emit_check_float_input_valid(stackBase);
}

static void dynarec_emit_check_result_valid_d()
{
    if (!g_core->cfg->float_exception_emulation) return;

    mov_reg32_imm32(EBX, (uint32_t)&largest_denormal_double);
    fld_preg32_qword(EBX);
    dynarec_emit_check_float_output_valid();
}

void dynarec_emit_add_d()
{
#ifdef INTERPRET_ADD_D
    dynarec_emit_interpreter_call((uint32_t)ADD_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_d(1);
    fadd_preg32_qword(EAX);
    dynarec_emit_check_result_valid_d();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_sub_d()
{
#ifdef INTERPRET_SUB_D
    dynarec_emit_interpreter_call((uint32_t)SUB_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_d(1);
    fsub_preg32_qword(EAX);
    dynarec_emit_check_result_valid_d();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_mul_d()
{
#ifdef INTERPRET_MUL_D
    dynarec_emit_interpreter_call((uint32_t)MUL_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_d(1);
    fmul_preg32_qword(EAX);
    dynarec_emit_check_result_valid_d();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_div_d()
{
#ifdef INTERPRET_DIV_D
    dynarec_emit_interpreter_call((uint32_t)DIV_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    dynarec_emit_check_eax_valid_d(1);
    fdiv_preg32_qword(EAX);
    dynarec_emit_check_result_valid_d();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_sqrt_d()
{
#ifdef INTERPRET_SQRT_D
    dynarec_emit_interpreter_call((uint32_t)SQRT_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    fsqrt();
    dynarec_emit_check_result_valid_d();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_abs_d()
{
#ifdef INTERPRET_ABS_D
    dynarec_emit_interpreter_call((uint32_t)ABS_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    fabs_();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_mov_d()
{
#ifdef INTERPRET_MOV_D
    dynarec_emit_interpreter_call((uint32_t)MOV_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    mov_reg32_preg32(EBX, EAX);
    mov_reg32_preg32pimm32(ECX, EAX, 4);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg32_reg32(EAX, EBX);
    mov_preg32pimm32_reg32(EAX, 4, ECX);
#endif
}

void dynarec_emit_neg_d()
{
#ifdef INTERPRET_NEG_D
    dynarec_emit_interpreter_call((uint32_t)NEG_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    fchs();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

void dynarec_emit_round_l_d()
{
#ifdef INTERPRET_ROUND_L_D
    dynarec_emit_interpreter_call((uint32_t)ROUND_L_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.round_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_trunc_l_d()
{
#ifdef INTERPRET_TRUNC_L_D
    dynarec_emit_interpreter_call((uint32_t)TRUNC_L_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.trunc_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_ceil_l_d()
{
#ifdef INTERPRET_CEIL_L_D
    dynarec_emit_interpreter_call((uint32_t)CEIL_L_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.ceil_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_floor_l_d()
{
#ifdef INTERPRET_FLOOR_L_D
    dynarec_emit_interpreter_call((uint32_t)FLOOR_L_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.floor_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_round_w_d()
{
#ifdef INTERPRET_ROUND_W_D
    dynarec_emit_interpreter_call((uint32_t)ROUND_W_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.round_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_trunc_w_d()
{
#ifdef INTERPRET_TRUNC_W_D
    dynarec_emit_interpreter_call((uint32_t)TRUNC_W_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.trunc_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_ceil_w_d()
{
#ifdef INTERPRET_CEIL_W_D
    dynarec_emit_interpreter_call((uint32_t)CEIL_W_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.ceil_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_floor_w_d()
{
#ifdef INTERPRET_FLOOR_W_D
    dynarec_emit_interpreter_call((uint32_t)FLOOR_W_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    fldcw_m16((uint16_t *)&g_r4300.floor_mode);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_cvt_s_d()
{
#ifdef INTERPRET_CVT_S_D
    dynarec_emit_interpreter_call((uint32_t)CVT_S_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    if (g_core->cfg->wii_vc_emulation)
    {
        fldcw_m16((uint16_t *)&g_r4300.trunc_mode);
    }
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fld_preg32_qword(EAX);
    dynarec_emit_check_result_valid_s();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
    if (g_core->cfg->wii_vc_emulation)
    {
        fldcw_m16((uint16_t *)&g_r4300.rounding_mode);
    }
#endif
}

void dynarec_emit_cvt_w_d()
{
#ifdef INTERPRET_CVT_W_D
    dynarec_emit_interpreter_call((uint32_t)CVT_W_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fistp_preg32_dword(EAX);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_cvt_l_d()
{
#ifdef INTERPRET_CVT_L_D
    dynarec_emit_interpreter_call((uint32_t)CVT_L_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    dynarec_emit_check_eax_valid_d(0);
    fclex();
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fistp_preg32_qword(EAX);
    dynarec_emit_check_float_conversion_valid();
#endif
}

void dynarec_emit_c_f_d()
{
#ifdef INTERPRET_C_F_D
    dynarec_emit_interpreter_call((uint32_t)C_F_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000);
#endif
}

void dynarec_emit_c_un_d()
{
#ifdef INTERPRET_C_UN_D
    dynarec_emit_interpreter_call((uint32_t)C_UN_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(12);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
    jmp_imm_short(10);                                    // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
#endif
}

void dynarec_emit_c_eq_d()
{
#ifdef INTERPRET_C_EQ_D
    dynarec_emit_interpreter_call((uint32_t)C_EQ_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jne_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ueq_d()
{
#ifdef INTERPRET_C_UEQ_D
    dynarec_emit_interpreter_call((uint32_t)C_UEQ_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_olt_d()
{
#ifdef INTERPRET_C_OLT_D
    dynarec_emit_interpreter_call((uint32_t)C_OLT_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jae_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ult_d()
{
#ifdef INTERPRET_C_ULT_D
    dynarec_emit_interpreter_call((uint32_t)C_ULT_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jae_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ole_d()
{
#ifdef INTERPRET_C_OLE_D
    dynarec_emit_interpreter_call((uint32_t)C_OLE_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    ja_rj(12);                                            // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ule_d()
{
#ifdef INTERPRET_C_ULE_D
    dynarec_emit_interpreter_call((uint32_t)C_ULE_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fucomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    ja_rj(12);                                            // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_sf_d()
{
#ifdef INTERPRET_C_SF_D
    dynarec_emit_interpreter_call((uint32_t)C_SF_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000);
#endif
}

void dynarec_emit_c_ngle_d()
{
#ifdef INTERPRET_C_NGLE_D
    dynarec_emit_interpreter_call((uint32_t)C_NGLE_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(12);
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
    jmp_imm_short(10);                                    // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
#endif
}

void dynarec_emit_c_seq_d()
{
#ifdef INTERPRET_C_SEQ_D
    dynarec_emit_interpreter_call((uint32_t)C_SEQ_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jne_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ngl_d()
{
#ifdef INTERPRET_C_NGL_D
    dynarec_emit_interpreter_call((uint32_t)C_NGL_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jne_rj(12);
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_lt_d()
{
#ifdef INTERPRET_C_LT_D
    dynarec_emit_interpreter_call((uint32_t)C_LT_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jae_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_nge_d()
{
#ifdef INTERPRET_C_NGE_D
    dynarec_emit_interpreter_call((uint32_t)C_NGE_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    jae_rj(12);                                           // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_le_d()
{
#ifdef INTERPRET_C_LE_D
    dynarec_emit_interpreter_call((uint32_t)C_LE_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    ja_rj(12);                                            // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

void dynarec_emit_c_ngt_d()
{
#ifdef INTERPRET_C_NGT_D
    dynarec_emit_interpreter_call((uint32_t)C_NGT_D, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    fld_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fld_preg32_qword(EAX);
    fcomip_fpreg(1);
    ffree_fpreg(0);
    jp_rj(14);
    ja_rj(12);                                            // 2
    or_m32_imm32((uint32_t *)&g_r4300.FCR31, 0x800000);   // 10
    jmp_imm_short(10);                                    // 2
    and_m32_imm32((uint32_t *)&g_r4300.FCR31, ~0x800000); // 10
#endif
}

// Word conversions

void dynarec_emit_cvt_s_w()
{
#ifdef INTERPRET_CVT_S_W
    dynarec_emit_interpreter_call((uint32_t)CVT_S_W, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fild_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_cvt_d_w()
{
#ifdef INTERPRET_CVT_D_W
    dynarec_emit_interpreter_call((uint32_t)CVT_D_W, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    fild_preg32_dword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}

// Long conversions

void dynarec_emit_cvt_s_l()
{
#ifdef INTERPRET_CVT_S_L
    dynarec_emit_interpreter_call((uint32_t)CVT_S_L, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fild_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    fstp_preg32_dword(EAX);
#endif
}

void dynarec_emit_cvt_d_l()
{
#ifdef INTERPRET_CVT_D_L
    dynarec_emit_interpreter_call((uint32_t)CVT_D_L, 0);
#else
    dynarec_emit_check_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    fild_preg32_qword(EAX);
    mov_eax_memoffs32((uint32_t *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    fstp_preg32_qword(EAX);
#endif
}
