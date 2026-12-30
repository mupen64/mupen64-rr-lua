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

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;

// COP1 emission helpers

static void emit_call_noret(void (*fn)())
{
    emit(Inst::kIdMov, state_mem(&R4300::g_state.PC, 4), (uint32_t)(g_recomp.dst));
    emit(Inst::kIdMov, x86::eax, (uint32_t)fn);
    emit(Inst::kIdCall, x86::eax);
    emit(Inst::kIdUd2);
}

/**
 * Given the fp stack:
 * ST(0) = x
 * ST(1) = largest denormal (float/double)
 * Assert that x is not denormal or nan, ending with ST(0) and ST(1) popped.
 *
 * If the assert fires, an additional 'stackBase' values are popped.
 */
static void emit_check_float_input_valid(int32_t stackBase)
{
    const auto valid = code_label();
    // if abs(x) > largest denormal, goto valid
    emit(Inst::kIdFabs);               // ST(0) = abs(ST(0))
    emit(Inst::kIdFucomi, x86::st(1)); // compare ST(0) <=> ST(1)
    emit(Inst::kIdFstp, x86::st(1));   // pop ST(1)
    emit_short(Inst::kIdJa, valid);

    // if abs(x) == 0, goto valid
    emit(Inst::kIdFldz);                // push zero
    emit(Inst::kIdFucomip, x86::st(1)); // compare ST(0) <=> ST(1), pop
    emit_short(Inst::kIdJe, valid);

    for (int32_t i = 0; i < stackBase + 1; i++) emit(Inst::kIdFstp, x86::st(0)); // pop
    emit_call_noret(R4300::fail_float_input);

    bind(valid);
    emit(Inst::kIdFstp, x86::st(0)); // pop
}

/**
 * Given the fp stack:
 * ST(0) = largest denormal (float/double)
 * ST(1) = x
 * Assert that x is not nan, and flush denormal x to zero, leaving a
 * replacement value on the fp stack.
 */
static void emit_check_float_output_valid()
{
    const auto done = code_label();
    const auto fail = code_label();
    const auto negative = code_label();
    // if abs(x) > largest denormal, goto done
    emit(Inst::kIdFld, x86::st(1));     // duplicate ST(1)
    emit(Inst::kIdFabs);                // ST(0) = abs(ST(0))
    emit(Inst::kIdFucomip, x86::st(1)); // compare ST(0) <=> ST(1), pop
    emit(Inst::kIdFstp, x86::st(0));    // pop
    emit_short(Inst::kIdJa, done);

    emit_short(Inst::kIdJp, fail); // if unordered (i.e. x is nan), goto fail

    // Replace the (denormal or zero) result by zero (see CHECK_OUTPUT in
    // cop1_helpers.hpp for reasoning)

    emit(Inst::kIdFldz);                // push zero
    emit(Inst::kIdFucomip, x86::st(1)); // compare ST(0) <=> ST(1), pop

    emit_short(Inst::kIdJe, done);     // if equal (x = 0 or -0), goto done
    emit_short(Inst::kIdJa, negative); // if 0 > x, goto negative

    // POSITIVE:
    emit(Inst::kIdFstp, x86::st(0)); // pop
    emit(Inst::kIdFldz);             // push zero
    emit_short(Inst::kIdJmp, done);  // goto done

    bind(fail);
    emit(Inst::kIdFstp, x86::st(0)); // pop
    emit_call_noret(R4300::fail_float_output);

    bind(negative);
    emit(Inst::kIdFstp, x86::st(0)); // pop
    emit(Inst::kIdFldz);             // push zero
    emit(Inst::kIdFchs);             // negate it

    bind(done);
}

/**
 * Assert that the last x87 operation did not result in a (masked) Invalid
 * Operation exception. fclex must be called immediately before the operation.
 *
 * Clobbers eax.
 */
static void emit_check_float_conversion_valid()
{
    if (!g_params->cfg->float_exception_emulation) return;

    const auto ok = code_label();
    emit(Inst::kIdFstsw, x86::ax);
    emit(Inst::kIdTest, x86::al, 1); // Invalid Operation bit
    emit_short(Inst::kIdJe, ok);     // jump if not set (i.e. ZF = 1)

    emit_call_noret(R4300::fail_float_convert);

    bind(ok);
}

static void emit_check_result_valid_s()
{
    if (!g_params->cfg->float_exception_emulation) return;

    emit(Inst::kIdMov, x86::ebx, (uint32_t)&R4300::largest_denormal_float);
    emit(Inst::kIdFld, x86::dword_ptr(x86::ebx));
    emit_check_float_output_valid();
}

// Register transfers

void emit_mfc1()
{
#ifdef INTERPRET_MFC1
    emit_interpreter_call((uint32_t)R4300::MFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::ebx);
    emit(Inst::kIdSar, x86::ebx, 31);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::ebx);
#endif
}

void emit_dmfc1()
{
#ifdef INTERPRET_DMFC1
    emit_interpreter_call((uint32_t)R4300::DMFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::eax, 4, 4));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::ecx);
#endif
}

void emit_cfc1()
{
#ifdef INTERPRET_CFC1
    emit_interpreter_call((uint32_t)R4300::CFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    if (g_recomp.dst->f.r.nrd == 31)
        emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.FCR31, 4));
    else
        emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.FCR0, 4));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::eax);
    emit(Inst::kIdSar, x86::eax, 31);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::eax);
#endif
}

void emit_mtc1()
{
#ifdef INTERPRET_MTC1
    emit_interpreter_call((uint32_t)R4300::MTC1, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
#endif
}

void emit_dmtc1()
{
#ifdef INTERPRET_DMTC1
    emit_interpreter_call((uint32_t)R4300::DMTC1, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4));
    emit(Inst::kIdMov, x86::edx, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::edx), x86::eax);
    emit(Inst::kIdMov, x86::ptr(x86::edx, 4, 4), x86::ebx);
#endif
}

void emit_ctc1()
{
#ifdef INTERPRET_CTC1
    emit_interpreter_call((uint32_t)R4300::CTC1, 0);
#else
    emit_check_cop1_unusable();

    if (g_recomp.dst->f.r.nrd != 31) return;
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4));
    emit(Inst::kIdAnd, x86::eax, static_cast<int32_t>(R4300::fcr31_write_mask));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.FCR31, 4), x86::eax);
    emit(Inst::kIdAnd, x86::eax, 3);

    emit(Inst::kIdCmp, x86::eax, 0);
    const auto next_rounding_mode = code_label();
    const auto load_rounding_mode = code_label();
    emit_short(Inst::kIdJne, next_rounding_mode);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rounding_mode, 4), R4300::MUP_ROUND_NEAREST);
    emit_short(Inst::kIdJmp, load_rounding_mode);
    bind(next_rounding_mode);

    emit(Inst::kIdCmp, x86::eax, 1);
    const auto next_rounding_mode_2 = code_label();
    emit_short(Inst::kIdJne, next_rounding_mode_2);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rounding_mode, 4), R4300::MUP_ROUND_TRUNC);
    emit_short(Inst::kIdJmp, load_rounding_mode);
    bind(next_rounding_mode_2);

    emit(Inst::kIdCmp, x86::eax, 2);
    const auto next_rounding_mode_3 = code_label();
    emit_short(Inst::kIdJne, next_rounding_mode_3);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rounding_mode, 4), R4300::MUP_ROUND_CEIL);
    emit_short(Inst::kIdJmp, load_rounding_mode);
    bind(next_rounding_mode_3);

    emit(Inst::kIdMov, state_mem(&R4300::g_state.rounding_mode, 4), R4300::MUP_ROUND_FLOOR);
    bind(load_rounding_mode);

    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
#endif
}

// COP1 branch conditions

void emit_bc1f_test()
{
    emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    const auto not_taken = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJne, not_taken);
    emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
    emit_short(Inst::kIdJmp, done);
    bind(not_taken);
    emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
    bind(done);
}

void emit_bc1t_test()
{
    emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    const auto not_taken = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJe, not_taken);
    emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 1);
    emit_short(Inst::kIdJmp, done);
    bind(not_taken);
    emit(Inst::kIdMov, state_mem(&g_state.runtime.branch_taken, 4), 0);
    bind(done);
}

// Single-precision operations

static void emit_check_eax_valid_s(int32_t stackBase)
{
    if (!g_params->cfg->float_exception_emulation) return;

    emit(Inst::kIdMov, x86::ebx, (uint32_t)&R4300::largest_denormal_float);
    emit(Inst::kIdFld, x86::dword_ptr(x86::ebx));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit_check_float_input_valid(stackBase);
}

void emit_add_s()
{
#ifdef INTERPRET_ADD_S
    emit_interpreter_call((uint32_t)R4300::ADD_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFadd, x86::dword_ptr(x86::eax));
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_sub_s()
{
#ifdef INTERPRET_SUB_S
    emit_interpreter_call((uint32_t)R4300::SUB_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFsub, x86::dword_ptr(x86::eax));
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_mul_s()
{
#ifdef INTERPRET_MUL_S
    emit_interpreter_call((uint32_t)R4300::MUL_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFmul, x86::dword_ptr(x86::eax));
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_div_s()
{
#ifdef INTERPRET_DIV_S
    emit_interpreter_call((uint32_t)R4300::DIV_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFdiv, x86::dword_ptr(x86::eax));
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_sqrt_s()
{
#ifdef INTERPRET_SQRT_S
    emit_interpreter_call((uint32_t)R4300::SQRT_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFsqrt);
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_abs_s()
{
#ifdef INTERPRET_ABS_S
    emit_interpreter_call((uint32_t)R4300::ABS_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFabs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_mov_s()
{
#ifdef INTERPRET_MOV_S
    emit_interpreter_call((uint32_t)R4300::MOV_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::eax), x86::ebx);
#endif
}

void emit_neg_s()
{
#ifdef INTERPRET_NEG_S
    emit_interpreter_call((uint32_t)R4300::NEG_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFchs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_round_l_s()
{
#ifdef INTERPRET_ROUND_L_S
    emit_interpreter_call((uint32_t)R4300::ROUND_L_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.round_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_trunc_l_s()
{
#ifdef INTERPRET_TRUNC_L_S
    emit_interpreter_call((uint32_t)R4300::TRUNC_L_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.trunc_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_ceil_l_s()
{
#ifdef INTERPRET_CEIL_L_S
    emit_interpreter_call((uint32_t)R4300::CEIL_L_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.ceil_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_floor_l_s()
{
#ifdef INTERPRET_FLOOR_L_S
    emit_interpreter_call((uint32_t)R4300::FLOOR_L_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.floor_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_round_w_s()
{
#ifdef INTERPRET_ROUND_W_S
    emit_interpreter_call((uint32_t)R4300::ROUND_W_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.round_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_trunc_w_s()
{
#ifdef INTERPRET_TRUNC_W_S
    emit_interpreter_call((uint32_t)R4300::TRUNC_W_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.trunc_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_ceil_w_s()
{
#ifdef INTERPRET_CEIL_W_S
    emit_interpreter_call((uint32_t)R4300::CEIL_W_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.ceil_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_floor_w_s()
{
#ifdef INTERPRET_FLOOR_W_S
    emit_interpreter_call((uint32_t)R4300::FLOOR_W_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.floor_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_cvt_d_s()
{
#ifdef INTERPRET_CVT_D_S
    emit_interpreter_call((uint32_t)R4300::CVT_D_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_cvt_w_s()
{
#ifdef INTERPRET_CVT_W_S
    emit_interpreter_call((uint32_t)R4300::CVT_W_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit_check_float_conversion_valid();
#endif
}

void emit_cvt_l_s()
{
#ifdef INTERPRET_CVT_L_S
    emit_interpreter_call((uint32_t)R4300::CVT_L_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit_check_float_conversion_valid();
#endif
}

void emit_c_f_s()
{
#ifdef INTERPRET_C_F_S
    emit_interpreter_call((uint32_t)R4300::C_F_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_un_s()
{
#ifdef INTERPRET_C_UN_S
    emit_interpreter_call((uint32_t)R4300::C_UN_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    bind(done);
#endif
}

void emit_c_eq_s()
{
#ifdef INTERPRET_C_EQ_S
    emit_interpreter_call((uint32_t)R4300::C_EQ_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    // COMPAT: On hardware, comparing a NaN is always false. The legacy dynarec treated it as true, so movies recorded
    // with it might desync with the accurate behaviour if the game compares a NaN.
    if (g_params->cfg->c_eq_s_nan_accurate) emit_short(Inst::kIdJp, condition_failed);
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ueq_s()
{
#ifdef INTERPRET_C_UEQ_S
    emit_interpreter_call((uint32_t)R4300::C_UEQ_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_olt_s()
{
#ifdef INTERPRET_C_OLT_S
    emit_interpreter_call((uint32_t)R4300::C_OLT_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ult_s()
{
#ifdef INTERPRET_C_ULT_S
    emit_interpreter_call((uint32_t)R4300::C_ULT_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ole_s()
{
#ifdef INTERPRET_C_OLE_S
    emit_interpreter_call((uint32_t)R4300::C_OLE_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ule_s()
{
#ifdef INTERPRET_C_ULE_S
    emit_interpreter_call((uint32_t)R4300::C_ULE_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_sf_s()
{
#ifdef INTERPRET_C_SF_S
    emit_interpreter_call((uint32_t)R4300::C_SF_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_ngle_s()
{
#ifdef INTERPRET_C_NGLE_S
    emit_interpreter_call((uint32_t)R4300::C_NGLE_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    bind(done);
#endif
}

void emit_c_seq_s()
{
#ifdef INTERPRET_C_SEQ_S
    emit_interpreter_call((uint32_t)R4300::C_SEQ_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ngl_s()
{
#ifdef INTERPRET_C_NGL_S
    emit_interpreter_call((uint32_t)R4300::C_NGL_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_lt_s()
{
#ifdef INTERPRET_C_LT_S
    emit_interpreter_call((uint32_t)R4300::C_LT_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_nge_s()
{
#ifdef INTERPRET_C_NGE_S
    emit_interpreter_call((uint32_t)R4300::C_NGE_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_le_s()
{
#ifdef INTERPRET_C_LE_S
    emit_interpreter_call((uint32_t)R4300::C_LE_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ngt_s()
{
#ifdef INTERPRET_C_NGT_S
    emit_interpreter_call((uint32_t)R4300::C_NGT_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

// Double-precision operations

static void emit_check_eax_valid_d(int32_t stackBase)
{
    if (!g_params->cfg->float_exception_emulation) return;

    emit(Inst::kIdMov, x86::ebx, (uint32_t)&R4300::largest_denormal_double);
    emit(Inst::kIdFld, x86::qword_ptr(x86::ebx));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit_check_float_input_valid(stackBase);
}

static void emit_check_result_valid_d()
{
    if (!g_params->cfg->float_exception_emulation) return;

    emit(Inst::kIdMov, x86::ebx, (uint32_t)&R4300::largest_denormal_double);
    emit(Inst::kIdFld, x86::qword_ptr(x86::ebx));
    emit_check_float_output_valid();
}

void emit_add_d()
{
#ifdef INTERPRET_ADD_D
    emit_interpreter_call((uint32_t)R4300::ADD_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_d(1);
    emit(Inst::kIdFadd, x86::qword_ptr(x86::eax));
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_sub_d()
{
#ifdef INTERPRET_SUB_D
    emit_interpreter_call((uint32_t)R4300::SUB_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_d(1);
    emit(Inst::kIdFsub, x86::qword_ptr(x86::eax));
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_mul_d()
{
#ifdef INTERPRET_MUL_D
    emit_interpreter_call((uint32_t)R4300::MUL_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_d(1);
    emit(Inst::kIdFmul, x86::qword_ptr(x86::eax));
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_div_d()
{
#ifdef INTERPRET_DIV_D
    emit_interpreter_call((uint32_t)R4300::DIV_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit_check_eax_valid_d(1);
    emit(Inst::kIdFdiv, x86::qword_ptr(x86::eax));
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_sqrt_d()
{
#ifdef INTERPRET_SQRT_D
    emit_interpreter_call((uint32_t)R4300::SQRT_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFsqrt);
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_abs_d()
{
#ifdef INTERPRET_ABS_D
    emit_interpreter_call((uint32_t)R4300::ABS_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFabs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_mov_d()
{
#ifdef INTERPRET_MOV_D
    emit_interpreter_call((uint32_t)R4300::MOV_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::eax, 4, 4));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::eax), x86::ebx);
    emit(Inst::kIdMov, x86::ptr(x86::eax, 4, 4), x86::ecx);
#endif
}

void emit_neg_d()
{
#ifdef INTERPRET_NEG_D
    emit_interpreter_call((uint32_t)R4300::NEG_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFchs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

void emit_round_l_d()
{
#ifdef INTERPRET_ROUND_L_D
    emit_interpreter_call((uint32_t)R4300::ROUND_L_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.round_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_trunc_l_d()
{
#ifdef INTERPRET_TRUNC_L_D
    emit_interpreter_call((uint32_t)R4300::TRUNC_L_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.trunc_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_ceil_l_d()
{
#ifdef INTERPRET_CEIL_L_D
    emit_interpreter_call((uint32_t)R4300::CEIL_L_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.ceil_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_floor_l_d()
{
#ifdef INTERPRET_FLOOR_L_D
    emit_interpreter_call((uint32_t)R4300::FLOOR_L_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.floor_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_round_w_d()
{
#ifdef INTERPRET_ROUND_W_D
    emit_interpreter_call((uint32_t)R4300::ROUND_W_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.round_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_trunc_w_d()
{
#ifdef INTERPRET_TRUNC_W_D
    emit_interpreter_call((uint32_t)R4300::TRUNC_W_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.trunc_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_ceil_w_d()
{
#ifdef INTERPRET_CEIL_W_D
    emit_interpreter_call((uint32_t)R4300::CEIL_W_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.ceil_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_floor_w_d()
{
#ifdef INTERPRET_FLOOR_W_D
    emit_interpreter_call((uint32_t)R4300::FLOOR_W_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.floor_mode, 2));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    emit_check_float_conversion_valid();
#endif
}

void emit_cvt_s_d()
{
#ifdef INTERPRET_CVT_S_D
    emit_interpreter_call((uint32_t)R4300::CVT_S_D, 0);
#else
    emit_check_cop1_unusable();
    if (g_params->cfg->wii_vc_emulation)
    {
        emit(Inst::kIdFldcw, state_mem(&R4300::g_state.trunc_mode, 2));
    }
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
    if (g_params->cfg->wii_vc_emulation)
    {
        emit(Inst::kIdFldcw, state_mem(&R4300::g_state.rounding_mode, 2));
    }
#endif
}

void emit_cvt_w_d()
{
#ifdef INTERPRET_CVT_W_D
    emit_interpreter_call((uint32_t)R4300::CVT_W_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit_check_float_conversion_valid();
#endif
}

void emit_cvt_l_d()
{
#ifdef INTERPRET_CVT_L_D
    emit_interpreter_call((uint32_t)R4300::CVT_L_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit_check_float_conversion_valid();
#endif
}

void emit_c_f_d()
{
#ifdef INTERPRET_C_F_D
    emit_interpreter_call((uint32_t)R4300::C_F_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_un_d()
{
#ifdef INTERPRET_C_UN_D
    emit_interpreter_call((uint32_t)R4300::C_UN_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    bind(done);
#endif
}

void emit_c_eq_d()
{
#ifdef INTERPRET_C_EQ_D
    emit_interpreter_call((uint32_t)R4300::C_EQ_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ueq_d()
{
#ifdef INTERPRET_C_UEQ_D
    emit_interpreter_call((uint32_t)R4300::C_UEQ_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_olt_d()
{
#ifdef INTERPRET_C_OLT_D
    emit_interpreter_call((uint32_t)R4300::C_OLT_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ult_d()
{
#ifdef INTERPRET_C_ULT_D
    emit_interpreter_call((uint32_t)R4300::C_ULT_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ole_d()
{
#ifdef INTERPRET_C_OLE_D
    emit_interpreter_call((uint32_t)R4300::C_OLE_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ule_d()
{
#ifdef INTERPRET_C_ULE_D
    emit_interpreter_call((uint32_t)R4300::C_ULE_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFucomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_sf_d()
{
#ifdef INTERPRET_C_SF_D
    emit_interpreter_call((uint32_t)R4300::C_SF_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_ngle_d()
{
#ifdef INTERPRET_C_NGLE_D
    emit_interpreter_call((uint32_t)R4300::C_NGLE_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    bind(done);
#endif
}

void emit_c_seq_d()
{
#ifdef INTERPRET_C_SEQ_D
    emit_interpreter_call((uint32_t)R4300::C_SEQ_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ngl_d()
{
#ifdef INTERPRET_C_NGL_D
    emit_interpreter_call((uint32_t)R4300::C_NGL_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJne, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_lt_d()
{
#ifdef INTERPRET_C_LT_D
    emit_interpreter_call((uint32_t)R4300::C_LT_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_nge_d()
{
#ifdef INTERPRET_C_NGE_D
    emit_interpreter_call((uint32_t)R4300::C_NGE_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJae, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_le_d()
{
#ifdef INTERPRET_C_LE_D
    emit_interpreter_call((uint32_t)R4300::C_LE_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

void emit_c_ngt_d()
{
#ifdef INTERPRET_C_NGT_D
    emit_interpreter_call((uint32_t)R4300::C_NGT_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    const auto unordered = code_label();
    const auto condition_failed = code_label();
    const auto done = code_label();
    emit_short(Inst::kIdJp, unordered);
    emit_short(Inst::kIdJa, condition_failed);
    emit(Inst::kIdOr, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(0x800000));
    emit_short(Inst::kIdJmp, done);
    bind(unordered);
    bind(condition_failed);
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
    bind(done);
#endif
}

// Word conversions

void emit_cvt_s_w()
{
#ifdef INTERPRET_CVT_S_W
    emit_interpreter_call((uint32_t)R4300::CVT_S_W, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_cvt_d_w()
{
#ifdef INTERPRET_CVT_D_W
    emit_interpreter_call((uint32_t)R4300::CVT_D_W, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}

// Long conversions

void emit_cvt_s_l()
{
#ifdef INTERPRET_CVT_S_L
    emit_interpreter_call((uint32_t)R4300::CVT_S_L, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
#endif
}

void emit_cvt_d_l()
{
#ifdef INTERPRET_CVT_D_L
    emit_interpreter_call((uint32_t)R4300::CVT_D_L, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
#endif
}
} // namespace Core::Dynarec
