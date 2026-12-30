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
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::ebx);
    emit(Inst::kIdSar, x86::ebx, 31);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::ebx);
}

void emit_dmfc1()
{
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::eax, 4, 4));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::ebx);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::ecx);
}

void emit_cfc1()
{
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    if (g_recomp.dst->f.r.nrd == 31)
        emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.FCR31, 4));
    else
        emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.FCR0, 4));
    emit(Inst::kIdMov, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4), x86::eax);
    emit(Inst::kIdSar, x86::eax, 31);
    emit(Inst::kIdMov, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4), x86::eax);
}

void emit_mtc1()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::ebx), x86::eax);
}

void emit_dmtc1()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem((uint32_t *)g_recomp.dst->f.r.rt, 4));
    emit(Inst::kIdMov, x86::ebx, state_mem(((uint32_t *)g_recomp.dst->f.r.rt) + 1, 4));
    emit(Inst::kIdMov, x86::edx, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.r.nrd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::edx), x86::eax);
    emit(Inst::kIdMov, x86::ptr(x86::edx, 4, 4), x86::ebx);
}

void emit_ctc1()
{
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
}

void emit_sub_s()
{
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
}

void emit_mul_s()
{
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
}

void emit_div_s()
{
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
}

void emit_sqrt_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFsqrt);
    emit_check_result_valid_s();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
}

void emit_abs_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(1);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFabs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
}

void emit_mov_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::eax), x86::ebx);
}

void emit_neg_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFchs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
}

void emit_round_l_s()
{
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
}

void emit_trunc_l_s()
{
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
}

void emit_ceil_l_s()
{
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
}

void emit_floor_l_s()
{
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
}

void emit_round_w_s()
{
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
}

void emit_trunc_w_s()
{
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
}

void emit_ceil_w_s()
{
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
}

void emit_floor_w_s()
{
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
}

void emit_cvt_d_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}

void emit_cvt_w_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit_check_float_conversion_valid();
}

void emit_cvt_l_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_s(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit_check_float_conversion_valid();
}

void emit_c_f_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_un_s()
{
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
}

void emit_c_eq_s()
{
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
}

void emit_c_ueq_s()
{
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
}

void emit_c_olt_s()
{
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
}

void emit_c_ult_s()
{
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
}

void emit_c_ole_s()
{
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
}

void emit_c_ule_s()
{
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
}

void emit_c_sf_s()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::dword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_ngle_s()
{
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
}

void emit_c_seq_s()
{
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
}

void emit_c_ngl_s()
{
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
}

void emit_c_lt_s()
{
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
}

void emit_c_nge_s()
{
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
}

void emit_c_le_s()
{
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
}

void emit_c_ngt_s()
{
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
}

void emit_sub_d()
{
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
}

void emit_mul_d()
{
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
}

void emit_div_d()
{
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
}

void emit_sqrt_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFsqrt);
    emit_check_result_valid_d();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}

void emit_abs_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFabs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}

void emit_mov_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdMov, x86::ebx, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::ecx, x86::ptr(x86::eax, 4, 4));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdMov, x86::dword_ptr(x86::eax), x86::ebx);
    emit(Inst::kIdMov, x86::ptr(x86::eax, 4, 4), x86::ecx);
}

void emit_neg_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFchs);
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}

void emit_round_l_d()
{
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
}

void emit_trunc_l_d()
{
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
}

void emit_ceil_l_d()
{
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
}

void emit_floor_l_d()
{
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
}

void emit_round_w_d()
{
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
}

void emit_trunc_w_d()
{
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
}

void emit_ceil_w_d()
{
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
}

void emit_floor_w_d()
{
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
}

void emit_cvt_s_d()
{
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
}

void emit_cvt_w_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::dword_ptr(x86::eax));
    emit_check_float_conversion_valid();
}

void emit_cvt_l_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit_check_eax_valid_d(0);
    emit(Inst::kIdFclex);
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFistp, x86::qword_ptr(x86::eax));
    emit_check_float_conversion_valid();
}

void emit_c_f_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_un_d()
{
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
}

void emit_c_eq_d()
{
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
}

void emit_c_ueq_d()
{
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
}

void emit_c_olt_d()
{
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
}

void emit_c_ult_d()
{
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
}

void emit_c_ole_d()
{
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
}

void emit_c_ule_d()
{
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
}

void emit_c_sf_d()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.ft], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFld, x86::qword_ptr(x86::eax));
    emit(Inst::kIdFcomip, x86::st(1));
    emit(Inst::kIdFfree, x86::st(0));
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_ngle_d()
{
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
}

void emit_c_seq_d()
{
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
}

void emit_c_ngl_d()
{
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
}

void emit_c_lt_d()
{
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
}

void emit_c_nge_d()
{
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
}

void emit_c_le_d()
{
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
}

void emit_c_ngt_d()
{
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
}

// Word conversions

void emit_cvt_s_w()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
}

void emit_cvt_d_w()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::dword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}

// Long conversions

void emit_cvt_s_l()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_simple[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::dword_ptr(x86::eax));
}

void emit_cvt_d_l()
{
    emit_check_cop1_unusable();
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fs], 4));
    emit(Inst::kIdFild, x86::qword_ptr(x86::eax));
    emit(Inst::kIdMov, x86::eax, state_mem(&R4300::g_state.reg_cop1_double[g_recomp.dst->f.cf.fd], 4));
    emit(Inst::kIdFstp, x86::qword_ptr(x86::eax));
}
} // namespace Core::Dynarec
