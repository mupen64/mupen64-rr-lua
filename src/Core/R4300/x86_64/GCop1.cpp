/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstdint>
#include <optional>
#include <type_traits>

#include <Core.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec/Codegen.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/RegCache.hpp>

namespace Core::Dynarec
{
namespace x86 = asmjit::x86;
namespace Inst = x86::Inst;
using x86::gpd;
using x86::gpq;

// COP1 emission helpers

// Scratch words the generated code stmxcsr/ldmxcsr through when it swaps the SSE rounding
// mode, mirroring the interpreter's fesetround(mode)/set_rounding() around a convert.
// They are written by emitted code only, hence the fixed addresses baked into it.
static uint32_t g_saved_mxcsr = 0, g_scratch_mxcsr = 0;

// Rounding modes indexed by the N64 mode in FCR31[1:0]; used by dynarec_emit_ctc1 to keep the
// interpreter's rounding mode in sync with what CTC1 just wrote to FCR31.
static const int32_t g_n64_rounding_modes[4] = {
    R4300::MUP_ROUND_NEAREST, R4300::MUP_ROUND_TRUNC, R4300::MUP_ROUND_CEIL, R4300::MUP_ROUND_FLOOR};

static void emit_call_noret(void (*fn)())
{
    write_back_registers_for_call();
    mov_m64_imm64((void *)(&R4300::g_state.PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, (uintptr_t)fn);
    call_reg64(EAX);
    // COMPAT: Trap if exception dispatch returns to the faulting JIT instruction.
    emit(Inst::kIdUd2);
}

alignas(16) static constexpr uint32_t sse_abs_mask_s[16 / sizeof(uint32_t)] = {0x7FFFFFFF};
alignas(16) static constexpr uint32_t sse_sign_mask_s[16 / sizeof(uint32_t)] = {0x80000000};
alignas(16) static constexpr uint64_t sse_abs_mask_d[16 / sizeof(uint64_t)] = {0x7FFFFFFFFFFFFFFFULL};
alignas(16) static constexpr uint64_t sse_sign_mask_d[16 / sizeof(uint64_t)] = {0x8000000000000000ULL};

template <typename Float> static constexpr bool single = std::is_same_v<Float, float>;

template <typename Float> static constexpr FprWidth fpr_width = single<Float> ? FprWidth::Single : FprWidth::Double;

template <typename Float> static constexpr auto fp_compare = single<Float> ? Inst::kIdUcomiss : Inst::kIdUcomisd;

template <typename Float> static void gen_abs(int32_t xmm)
{
    const void *mask = single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d;
    emit(Inst::kIdMovaps, x86::xmm(2), x86::xmm(xmm));
    emit(Inst::kIdAndps, x86::xmm(2), state_mem(mask, 16)); // xmm2 = |x|
}

template <typename Float> static void gen_compare_abs(int32_t xmm)
{
    gen_abs<Float>(xmm);
    const void *largest_denormal =
        single<Float> ? (const void *)&R4300::largest_denormal_float : (const void *)&R4300::largest_denormal_double;
    // COMPAT: The comparison uses the current MXCSR, including denormals-are-zero.
    ucomis_xmm_mem(2, largest_denormal, single<Float>);
}

template <typename Float> static void gencheck_input(int32_t xmm)
{
    gen_compare_abs<Float>(xmm);
    const auto valid = code_label();
    const auto invalid = code_label();
    emit_short(Inst::kIdJa, valid); // Normal or infinity.

    emit(Inst::kIdXorps, x86::xmm(3), x86::xmm(3));
    emit(fp_compare<Float>, x86::xmm(2), x86::xmm(3));
    emit(Inst::kIdJp, invalid);     // NaN.
    emit_short(Inst::kIdJe, valid); // Either sign of zero.
    emit(Inst::kIdJmp, invalid);    // Denormal.
    bind(valid);

    const SlowPath path{invalid};
    emit_call_noret(R4300::fail_float_input);
}

// COMPAT: When float_exception_emulation raises fail_float_output on NaN, the raw result
// is already in the dirty cached dst_xmm, so dynarec_emit_call_noret's write-back makes
// the raw result visible in fd before raising the exception.
template <typename Float> static void finish_checked_fp_store(int32_t dst_xmm)
{
    if (!g_params->cfg->float_exception_emulation) return;

    gen_compare_abs<Float>(dst_xmm);
    const auto normal = code_label();
    const auto nan = code_label();
    emit_short(Inst::kIdJa, normal); // Normal or infinity.
    emit(Inst::kIdJp, nan);

    const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
    emit(Inst::kIdAndps, x86::xmm(dst_xmm), state_mem(mask, 16)); // Flush denormals to zero and keep the sign bit.
    bind(normal);

    const SlowPath path{nan};
    emit_call_noret(R4300::fail_float_output);
}

template <typename Float> static void gen_sign(uint8_t fs, uint8_t fd, bool negate)
{
    const int32_t fs_xmm = allocate_fpr(fs, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation) gencheck_input<Float>(fs_xmm);

    const void *mask = negate ? (single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d)
                              : (single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d);

    if (fd == fs && (negate || !g_params->cfg->float_exception_emulation))
    {
        if (negate)
            emit(Inst::kIdXorps, x86::xmm(fs_xmm), state_mem(mask, 16));
        else
            emit(Inst::kIdAndps, x86::xmm(fs_xmm), state_mem(mask, 16));
        mark_fpr_dirty(fs_xmm);
        return;
    }

    const bool no_alias = single<Float> ? fd != fs : (fd >> 1) != (fs >> 1);
    if (no_alias && !g_params->cfg->float_exception_emulation)
    {
        const int32_t dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
        emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
        if (negate)
            emit(Inst::kIdXorps, x86::xmm(dst_xmm), state_mem(mask, 16));
        else
            emit(Inst::kIdAndps, x86::xmm(dst_xmm), state_mem(mask, 16));
        return;
    }

    int32_t result = 0;
    if (negate)
    {
        emit(Inst::kIdMovaps, x86::xmm(0), x86::xmm(fs_xmm));
        emit(Inst::kIdXorps, x86::xmm(0), state_mem(mask, 16));
    }
    else if (g_params->cfg->float_exception_emulation)
    {
        // The input check already computed |fs| in xmm2 when enabled.
        result = 2;
    }
    else
    {
        emit(Inst::kIdMovaps, x86::xmm(0), x86::xmm(fs_xmm));
        emit(Inst::kIdAndps, x86::xmm(0), state_mem(mask, 16));
    }

    const int32_t dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(result));
}

// ROUND/CEIL/FLOOR: temporarily force the SSE rounding mode (MXCSR RC bits 13-14), then a
// cvt*2si converts with it -- the x64 mirror of the x86 fldcw+fistp path and of the
// interpreter's fesetround(mode)+_mm_cvt. rc_bits: nearest=0, floor(down)=0x2000, ceil(up)=0x4000.
// Uses only R10 + R11 fallback + memory, so R8/R9 and all cached GPRs survive across a convert.
static void emit_mxcsr_set_round(uint32_t rc_bits)
{
    emit(Inst::kIdStmxcsr, state_mem(&g_saved_mxcsr, 4)); // save the current (FCR31) mode
    emit(Inst::kIdMov, x86::r10d, state_mem(&g_saved_mxcsr, 4));
    emit(Inst::kIdAnd, x86::r10d, static_cast<int32_t>(~0x6000u)); // clear the RC field
    if (rc_bits) emit(Inst::kIdOr, x86::r10d, static_cast<int32_t>(rc_bits));
    emit(Inst::kIdMov, state_mem(&g_scratch_mxcsr, 4), x86::r10d);
    emit(Inst::kIdLdmxcsr, state_mem(&g_scratch_mxcsr, 4)); // apply the fixed rounding mode
}
static void emit_mxcsr_restore()
{
    // COMPAT: Restore the entire MXCSR, including the exception flags from before the conversion.
    emit(Inst::kIdLdmxcsr, state_mem(&g_saved_mxcsr, 4));
}

static void emit_fcr31_clear_c()
{
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

static inline bool emit_float_exception_fallback(void (*op)())
{
    if (!g_params->cfg->float_exception_emulation) return false;

    emit_interpreter_call(reinterpret_cast<uintptr_t>(op), 0);
    return true;
}

// Register transfers

// CTC1 ported to native JIT: writes FCR31 + sets the SSE rounding mode (MXCSR), the x64
// analogue of x86's fldcw path. (Was interpreted only because the old #else used x87 fldcw.)
// #define INTERPRET_CTC1

void emit_mfc1()
{
#ifdef INTERPRET_MFC1
    emit_interpreter_call((uintptr_t)R4300::MFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const int32_t src_xmm = allocate_fpr(g_recomp.dst->f.r.nrd, FprWidth::Single);
    const int32_t rt = allocate_register_w(g_recomp.dst->f.r.rt);
    emit(Inst::kIdMovd, gpd(rt), x86::xmm(src_xmm));
    emit(Inst::kIdMovsxd, gpq(rt), gpd(rt));
#endif
}

void emit_dmfc1()
{
#ifdef INTERPRET_DMFC1
    emit_interpreter_call((uintptr_t)R4300::DMFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const int32_t src_xmm = allocate_fpr(g_recomp.dst->f.r.nrd, FprWidth::Double);
    const int32_t rt = allocate_register_w(g_recomp.dst->f.r.rt);
    emit(Inst::kIdMovq, gpq(rt), x86::xmm(src_xmm));
#endif
}

void emit_cfc1()
{
#ifdef INTERPRET_CFC1
    emit_interpreter_call((uintptr_t)R4300::CFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const int32_t rt = allocate_register_w(g_recomp.dst->f.r.rt);
    emit(Inst::kIdMovsxd, gpq(rt),
        state_mem(g_recomp.dst->f.r.nrd == 31 ? static_cast<void *>(&R4300::g_state.FCR31)
                                              : static_cast<void *>(&R4300::g_state.FCR0),
            4));
#endif
}

void emit_mtc1()
{
#ifdef INTERPRET_MTC1
    emit_interpreter_call((uintptr_t)R4300::MTC1, 0);
#else
    emit_check_cop1_unusable();
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.r.nrd, FprWidth::Single);
    emit(Inst::kIdMovd, x86::xmm(dst_xmm), gpd(rt));
#endif
}

void emit_dmtc1()
{
#ifdef INTERPRET_DMTC1
    emit_interpreter_call((uintptr_t)R4300::DMTC1, 0);
#else
    emit_check_cop1_unusable();
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.r.nrd, FprWidth::Double);
    emit(Inst::kIdMovq, x86::xmm(dst_xmm), gpq(rt));
#endif
}

void emit_ctc1()
{
#ifdef INTERPRET_CTC1
    emit_interpreter_call((uintptr_t)R4300::CTC1, 0);
#else
    emit_check_cop1_unusable();

    if (g_recomp.dst->f.r.nrd != 31) return;
    const int32_t rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg32_reg32(R8, rt);
    emit(Inst::kIdAnd, x86::r8d, static_cast<int32_t>(R4300::fcr31_write_mask));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.FCR31, 4), x86::r8d);
    emit(Inst::kIdAnd, x86::r8d, 3); // R8 = FCR31 & 3 = N64 rounding mode

    // Keep the interpreter's rounding mode in sync (interpreter/savestate paths).
    mov_reg32_reg32(R9, R8);
    emit(Inst::kIdShl, x86::r9d, 2);
    emit(Inst::kIdMov, x86::r10d, indexed_mem(reinterpret_cast<uintptr_t>(g_n64_rounding_modes), R9, 4));
    emit(Inst::kIdMov, state_mem(&R4300::g_state.rounding_mode, 4), x86::r10d);

    // Set MXCSR rounding (bits 13-14) from the N64 mode in R8:
    // N64 {0=near,1=zero,2=+inf,3=-inf} -> MXCSR RC {0=near,3=zero,2=+inf,1=-inf} = (4-m)&3.
    emit(Inst::kIdMov, x86::r9d, 4);
    emit(Inst::kIdSub, x86::r9d, x86::r8d);
    emit(Inst::kIdAnd, x86::r9d, 3);
    emit(Inst::kIdShl, x86::r9d, 13);
    emit(Inst::kIdStmxcsr, state_mem(&g_scratch_mxcsr, 4));
    emit(Inst::kIdMov, x86::r10d, state_mem(&g_scratch_mxcsr, 4));
    emit(Inst::kIdAnd, x86::r10d, static_cast<int32_t>(~0x6000u));
    emit(Inst::kIdOr, x86::r10d, x86::r9d);
    emit(Inst::kIdMov, state_mem(&g_scratch_mxcsr, 4), x86::r10d);
    emit(Inst::kIdLdmxcsr, state_mem(&g_scratch_mxcsr, 4));
#endif
}

// COP1 branch conditions

void emit_bc1f_test()
{
    emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    set_reg8_cc(branch_result_reg, X64Condition::Equal);
}

void emit_bc1t_test()
{
    emit(Inst::kIdTest, state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    set_reg8_cc(branch_result_reg, X64Condition::NotEqual);
}

// Single-precision operations

// SSE emitters for COP1 .S — ADD/SUB/MUL/DIV,
// ABS/NEG/MOV (bit ops), all C.cond.S compares, CVT_D_S, SQRT, and the float->int
// conversions (cvt*2si / cvtsi2* / sqrtsd, MXCSR swap for round/ceil/floor). INTERPRET_* left
// commented out below.
// #define INTERPRET_SQRT_S
// #define INTERPRET_ROUND_L_S
// #define INTERPRET_TRUNC_L_S
// #define INTERPRET_CEIL_L_S
// #define INTERPRET_FLOOR_L_S
// #define INTERPRET_ROUND_W_S
// #define INTERPRET_TRUNC_W_S
// #define INTERPRET_CEIL_W_S
// #define INTERPRET_FLOOR_W_S
// #define INTERPRET_CVT_W_S
// #define INTERPRET_CVT_L_S
// Signaling C.cond.S compares raise fail_float_input on NaN, gated on float_exception_emulation.

enum class FpComparePred
{
    Unordered, // PF == 1
    Equal,     // ZF == 1
    Below,     // CF == 1
    BelowEq,   // CF == 1 || ZF == 1
};

template <typename Float> static void emit_ccond_branchless(FpComparePred pred, bool require_ordered)
{
    emit_check_cop1_unusable();

    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, fpr_width<Float>);
    const int32_t ft_xmm = allocate_fpr(g_recomp.dst->f.cf.ft, fpr_width<Float>);

    // For ordered < and <=, swap operands to use seta/setae (both return 0 on NaN without a separate setnp).
    const bool swap_ordered = require_ordered && (pred == FpComparePred::Below || pred == FpComparePred::BelowEq);
    const bool need_setnp = require_ordered && !swap_ordered;

    // Zero R8 (and R9 if ordered) before ucomis* so setcc writes bit 0 without clobbering flags.
    emit(Inst::kIdXor, x86::r8d, x86::r8d);
    if (need_setnp) emit(Inst::kIdXor, x86::r9d, x86::r9d);

    if (swap_ordered)
        emit(fp_compare<Float>, x86::xmm(ft_xmm), x86::xmm(fs_xmm));
    else
        emit(fp_compare<Float>, x86::xmm(fs_xmm), x86::xmm(ft_xmm));

    switch (pred)
    {
    case FpComparePred::Unordered:
        emit(Inst::kIdSetp, x86::r8b);
        break;
    case FpComparePred::Equal:
        set_reg8_cc(R8, X64Condition::Equal);
        break;
    case FpComparePred::Below:
        if (swap_ordered)
            emit(Inst::kIdSeta, x86::r8b);
        else
            set_reg8_cc(R8, X64Condition::Below);
        break;
    case FpComparePred::BelowEq:
        emit(swap_ordered ? Inst::kIdSetae : Inst::kIdSetbe, x86::r8b);
        break;
    }

    if (need_setnp)
    {
        emit(Inst::kIdSetnp, x86::r9b);
        emit(Inst::kIdAnd, x86::r8d, x86::r9d);
    }

    emit(Inst::kIdShl, x86::r8d, 23);
    emit(Inst::kIdMov, x86::r9d, state_mem(&R4300::g_state.FCR31, 4));
    emit(Inst::kIdAnd, x86::r9d, static_cast<int32_t>(~0x800000u));
    emit(Inst::kIdOr, x86::r9d, x86::r8d);
    emit(Inst::kIdMov, state_mem(&R4300::g_state.FCR31, 4), x86::r9d);
}

static void emit_ccond_sig_clear_s()
{
    emit_check_cop1_unusable();
    emit_fcr31_clear_c();
}

template <typename Float> static void emit_binary(asmjit::InstId op)
{
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t ft = g_recomp.dst->f.cf.ft;
    const uint8_t fd = g_recomp.dst->f.cf.fd;

    const int32_t fs_xmm = allocate_fpr(fs, fpr_width<Float>);
    const int32_t ft_xmm = allocate_fpr(ft, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation)
    {
        gencheck_input<Float>(fs_xmm);
        gencheck_input<Float>(ft_xmm);
    }

    if (fd == fs)
    {
        emit(op, x86::xmm(fs_xmm), x86::xmm(ft_xmm));
        mark_fpr_dirty(fs_xmm);
        finish_checked_fp_store<Float>(fs_xmm);
        return;
    }

    const bool dst_aliases_inputs =
        single<Float> ? (fd == fs || fd == ft) : ((fd >> 1) == (fs >> 1) || (fd >> 1) == (ft >> 1));
    if (!dst_aliases_inputs)
    {
        const int32_t dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
        emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
        emit(op, x86::xmm(dst_xmm), x86::xmm(ft_xmm));
        finish_checked_fp_store<Float>(dst_xmm);
        return;
    }

    emit(Inst::kIdMovaps, x86::xmm(0), x86::xmm(fs_xmm));
    emit(op, x86::xmm(0), x86::xmm(ft_xmm));
    const int32_t dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(0));
    finish_checked_fp_store<Float>(dst_xmm);
}

void emit_add_s()
{
#ifdef INTERPRET_ADD_S
    emit_interpreter_call((uintptr_t)R4300::ADD_S, 0);
#else
    emit_binary<float>(Inst::kIdAddss);
#endif
}

void emit_sub_s()
{
#ifdef INTERPRET_SUB_S
    emit_interpreter_call((uintptr_t)R4300::SUB_S, 0);
#else
    emit_binary<float>(Inst::kIdSubss);
#endif
}

void emit_mul_s()
{
#ifdef INTERPRET_MUL_S
    emit_interpreter_call((uintptr_t)R4300::MUL_S, 0);
#else
    emit_binary<float>(Inst::kIdMulss);
#endif
}

void emit_div_s()
{
#ifdef INTERPRET_DIV_S
    emit_interpreter_call((uintptr_t)R4300::DIV_S, 0);
#else
    emit_binary<float>(Inst::kIdDivss);
#endif
}

void emit_sqrt_s()
{
#ifdef INTERPRET_SQRT_S
    emit_interpreter_call((uintptr_t)R4300::SQRT_S, 0);
#else
    // sqrt in DOUBLE then narrow: interpreter does (float)sqrt((double)fs), not sqrtf.
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(fs_xmm);
    emit(Inst::kIdCvtss2sd, x86::xmm(0), x86::xmm(fs_xmm));
    emit(Inst::kIdSqrtsd, x86::xmm(0), x86::xmm(0));   // xmm0 = sqrt(xmm0)
    emit(Inst::kIdCvtsd2ss, x86::xmm(0), x86::xmm(0)); // xmm0 = (float)xmm0
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(0));
    finish_checked_fp_store<float>(dst_xmm);
#endif
}

void emit_abs_s()
{
#ifdef INTERPRET_ABS_S
    emit_interpreter_call((uintptr_t)R4300::ABS_S, 0);
#else
    emit_check_cop1_unusable();
    gen_sign<float>(g_recomp.dst->f.cf.fs, g_recomp.dst->f.cf.fd, false);
#endif
}

void emit_mov_s()
{
#ifdef INTERPRET_MOV_S
    emit_interpreter_call((uintptr_t)R4300::MOV_S, 0);
#else
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    if (fd == fs) return;
    const int32_t fs_xmm = allocate_fpr(fs, FprWidth::Single);
    const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
#endif
}

void emit_neg_s()
{
#ifdef INTERPRET_NEG_S
    emit_interpreter_call((uintptr_t)R4300::NEG_S, 0);
#else
    emit_check_cop1_unusable();
    gen_sign<float>(g_recomp.dst->f.cf.fs, g_recomp.dst->f.cf.fd, true);
#endif
}

static void emit_convert_s_to_int(asmjit::InstId convert, bool word, std::optional<uint32_t> rounding = std::nullopt)
{
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    if (rounding) emit_mxcsr_set_round(*rounding);
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    emit(convert, dst, x86::xmm(fs_xmm));
    if (rounding) emit_mxcsr_restore();
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        emit(Inst::kIdMovd, x86::xmm(dst_xmm), x86::r9d);
    else
        emit(Inst::kIdMovq, x86::xmm(dst_xmm), x86::r9);
}

void emit_round_l_s()
{
#ifdef INTERPRET_ROUND_L_S
    emit_interpreter_call((uintptr_t)R4300::ROUND_L_S, 0);
#else
    if (emit_float_exception_fallback(R4300::ROUND_L_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, false, 0x0000);
#endif
}

void emit_trunc_l_s()
{
#ifdef INTERPRET_TRUNC_L_S
    emit_interpreter_call((uintptr_t)R4300::TRUNC_L_S, 0);
#else
    if (emit_float_exception_fallback(R4300::TRUNC_L_S)) return;
    emit_convert_s_to_int(Inst::kIdCvttss2si, false);
#endif
}

void emit_ceil_l_s()
{
#ifdef INTERPRET_CEIL_L_S
    emit_interpreter_call((uintptr_t)R4300::CEIL_L_S, 0);
#else
    if (emit_float_exception_fallback(R4300::CEIL_L_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, false, 0x4000);
#endif
}

void emit_floor_l_s()
{
#ifdef INTERPRET_FLOOR_L_S
    emit_interpreter_call((uintptr_t)R4300::FLOOR_L_S, 0);
#else
    if (emit_float_exception_fallback(R4300::FLOOR_L_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, false, 0x2000);
#endif
}

void emit_round_w_s()
{
#ifdef INTERPRET_ROUND_W_S
    emit_interpreter_call((uintptr_t)R4300::ROUND_W_S, 0);
#else
    if (emit_float_exception_fallback(R4300::ROUND_W_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, true, 0x0000);
#endif
}

void emit_trunc_w_s()
{
#ifdef INTERPRET_TRUNC_W_S
    emit_interpreter_call((uintptr_t)R4300::TRUNC_W_S, 0);
#else
    if (emit_float_exception_fallback(R4300::TRUNC_W_S)) return;
    emit_convert_s_to_int(Inst::kIdCvttss2si, true);
#endif
}

void emit_ceil_w_s()
{
#ifdef INTERPRET_CEIL_W_S
    emit_interpreter_call((uintptr_t)R4300::CEIL_W_S, 0);
#else
    if (emit_float_exception_fallback(R4300::CEIL_W_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, true, 0x4000);
#endif
}

void emit_floor_w_s()
{
#ifdef INTERPRET_FLOOR_W_S
    emit_interpreter_call((uintptr_t)R4300::FLOOR_W_S, 0);
#else
    if (emit_float_exception_fallback(R4300::FLOOR_W_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, true, 0x2000);
#endif
}

void emit_cvt_d_s()
{
#ifdef INTERPRET_CVT_D_S
    emit_interpreter_call((uintptr_t)R4300::CVT_D_S, 0);
#else
    // float -> double widening (cvtss2sd). No output check (widening is exact).
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    const int32_t fs_xmm = allocate_fpr(fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(fs_xmm);
    if ((fd >> 1) != (fs >> 1))
    {
        const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
        emit(Inst::kIdCvtss2sd, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
        return;
    }
    emit(Inst::kIdCvtss2sd, x86::xmm(0), x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(0));
#endif
}

void emit_cvt_w_s()
{
#ifdef INTERPRET_CVT_W_S
    emit_interpreter_call((uintptr_t)R4300::CVT_W_S, 0);
#else
    if (emit_float_exception_fallback(R4300::CVT_W_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, true);
#endif
}

void emit_cvt_l_s()
{
#ifdef INTERPRET_CVT_L_S
    emit_interpreter_call((uintptr_t)R4300::CVT_L_S, 0);
#else
    if (emit_float_exception_fallback(R4300::CVT_L_S)) return;
    emit_convert_s_to_int(Inst::kIdCvtss2si, false);
#endif
}

void emit_c_f_s()
{
#ifdef INTERPRET_C_F_S
    emit_interpreter_call((uintptr_t)R4300::C_F_S, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_un_s()
{
#ifdef INTERPRET_C_UN_S
    emit_interpreter_call((uintptr_t)R4300::C_UN_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::Unordered, false);
#endif
}

void emit_c_eq_s()
{
#ifdef INTERPRET_C_EQ_S
    emit_interpreter_call((uintptr_t)R4300::C_EQ_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::Equal, true);
#endif
}

void emit_c_ueq_s()
{
#ifdef INTERPRET_C_UEQ_S
    emit_interpreter_call((uintptr_t)R4300::C_UEQ_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::Equal, false);
#endif
}

void emit_c_olt_s()
{
#ifdef INTERPRET_C_OLT_S
    emit_interpreter_call((uintptr_t)R4300::C_OLT_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::Below, true);
#endif
}

void emit_c_ult_s()
{
#ifdef INTERPRET_C_ULT_S
    emit_interpreter_call((uintptr_t)R4300::C_ULT_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::Below, false);
#endif
}

void emit_c_ole_s()
{
#ifdef INTERPRET_C_OLE_S
    emit_interpreter_call((uintptr_t)R4300::C_OLE_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::BelowEq, true);
#endif
}

void emit_c_ule_s()
{
#ifdef INTERPRET_C_ULE_S
    emit_interpreter_call((uintptr_t)R4300::C_ULE_S, 0);
#else
    emit_ccond_branchless<float>(FpComparePred::BelowEq, false);
#endif
}

void emit_c_sf_s()
{
#ifdef INTERPRET_C_SF_S
    emit_interpreter_call((uintptr_t)R4300::C_SF_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_SF_S)) return;
    emit_ccond_sig_clear_s(); // C = 0 (signaling false)
#endif
}

void emit_c_ngle_s()
{
#ifdef INTERPRET_C_NGLE_S
    emit_interpreter_call((uintptr_t)R4300::C_NGLE_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGLE_S)) return;
    emit_ccond_sig_clear_s(); // interpreter clears unconditionally (C = 0)
#endif
}

void emit_c_seq_s()
{
#ifdef INTERPRET_C_SEQ_S
    emit_interpreter_call((uintptr_t)R4300::C_SEQ_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_SEQ_S)) return;
    emit_ccond_branchless<float>(FpComparePred::Equal, true);
#endif
}

void emit_c_ngl_s()
{
#ifdef INTERPRET_C_NGL_S
    emit_interpreter_call((uintptr_t)R4300::C_NGL_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGL_S)) return;
    emit_ccond_branchless<float>(FpComparePred::Equal, true);
#endif
}

void emit_c_lt_s()
{
#ifdef INTERPRET_C_LT_S
    emit_interpreter_call((uintptr_t)R4300::C_LT_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_LT_S)) return;
    emit_ccond_branchless<float>(FpComparePred::Below, true);
#endif
}

void emit_c_nge_s()
{
#ifdef INTERPRET_C_NGE_S
    emit_interpreter_call((uintptr_t)R4300::C_NGE_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGE_S)) return;
    emit_ccond_branchless<float>(FpComparePred::Below, true);
#endif
}

void emit_c_le_s()
{
#ifdef INTERPRET_C_LE_S
    emit_interpreter_call((uintptr_t)R4300::C_LE_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_LE_S)) return;
    emit_ccond_branchless<float>(FpComparePred::BelowEq, true);
#endif
}

void emit_c_ngt_s()
{
#ifdef INTERPRET_C_NGT_S
    emit_interpreter_call((uintptr_t)R4300::C_NGT_S, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGT_S)) return;
    emit_ccond_branchless<float>(FpComparePred::BelowEq, true);
#endif
}

// Double-precision operations

// SSE emitters for COP1 .D — ADD/SUB/MUL/DIV,
// SQRT, ABS/NEG/MOV (bit ops), all C.cond.D compares, CVT_S_D, and the float->int
// conversions (cvt*2si, MXCSR swap for round/ceil/floor). INTERPRET_* left commented out below.
// #define INTERPRET_ROUND_L_D
// #define INTERPRET_TRUNC_L_D
// #define INTERPRET_CEIL_L_D
// #define INTERPRET_FLOOR_L_D
// #define INTERPRET_ROUND_W_D
// #define INTERPRET_TRUNC_W_D
// #define INTERPRET_CEIL_W_D
// #define INTERPRET_FLOOR_W_D
// #define INTERPRET_CVT_W_D
// #define INTERPRET_CVT_L_D
// Signaling C.cond.D compares raise fail_float_input on NaN, gated on float_exception_emulation.

static void emit_ccond_sig_clear_d()
{
    emit_check_cop1_unusable();
    emit_fcr31_clear_c();
}

void emit_add_d()
{
#ifdef INTERPRET_ADD_D
    emit_interpreter_call((uintptr_t)R4300::ADD_D, 0);
#else
    emit_binary<double>(Inst::kIdAddsd);
#endif
}

void emit_sub_d()
{
#ifdef INTERPRET_SUB_D
    emit_interpreter_call((uintptr_t)R4300::SUB_D, 0);
#else
    emit_binary<double>(Inst::kIdSubsd);
#endif
}

void emit_mul_d()
{
#ifdef INTERPRET_MUL_D
    emit_interpreter_call((uintptr_t)R4300::MUL_D, 0);
#else
    emit_binary<double>(Inst::kIdMulsd);
#endif
}

void emit_div_d()
{
#ifdef INTERPRET_DIV_D
    emit_interpreter_call((uintptr_t)R4300::DIV_D, 0);
#else
    emit_binary<double>(Inst::kIdDivsd);
#endif
}

void emit_sqrt_d()
{
#ifdef INTERPRET_SQRT_D
    emit_interpreter_call((uintptr_t)R4300::SQRT_D, 0);
#else
    // sqrt(double) is unambiguously double precision -> sqrtsd (bit-exact).
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    emit(Inst::kIdSqrtsd, x86::xmm(0), x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(0));
    finish_checked_fp_store<double>(dst_xmm);
#endif
}

void emit_abs_d()
{
#ifdef INTERPRET_ABS_D
    emit_interpreter_call((uintptr_t)R4300::ABS_D, 0);
#else
    emit_check_cop1_unusable();
    gen_sign<double>(g_recomp.dst->f.cf.fs, g_recomp.dst->f.cf.fd, false);
#endif
}

void emit_mov_d()
{
#ifdef INTERPRET_MOV_D
    emit_interpreter_call((uintptr_t)R4300::MOV_D, 0);
#else
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    if (fd == fs) return;
    const int32_t fs_xmm = allocate_fpr(fs, FprWidth::Double);
    const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
#endif
}

void emit_neg_d()
{
#ifdef INTERPRET_NEG_D
    emit_interpreter_call((uintptr_t)R4300::NEG_D, 0);
#else
    emit_check_cop1_unusable();
    gen_sign<double>(g_recomp.dst->f.cf.fs, g_recomp.dst->f.cf.fd, true);
#endif
}

static void emit_convert_d_to_int(asmjit::InstId convert, bool word, std::optional<uint32_t> rounding = std::nullopt)
{
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    if (rounding) emit_mxcsr_set_round(*rounding);

    // COMPAT: Native .D-to-integer conversions keep SSE's indefinite value on overflow,
    // even with float exception emulation enabled.
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    emit(convert, dst, x86::xmm(fs_xmm));

    if (rounding) emit_mxcsr_restore();
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        emit(Inst::kIdMovd, x86::xmm(dst_xmm), x86::r9d);
    else
        emit(Inst::kIdMovq, x86::xmm(dst_xmm), x86::r9);
}

void emit_round_l_d()
{
#ifdef INTERPRET_ROUND_L_D
    emit_interpreter_call((uintptr_t)R4300::ROUND_L_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, false, 0x0000);
#endif
}

void emit_trunc_l_d()
{
#ifdef INTERPRET_TRUNC_L_D
    emit_interpreter_call((uintptr_t)R4300::TRUNC_L_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvttsd2si, false);
#endif
}

void emit_ceil_l_d()
{
#ifdef INTERPRET_CEIL_L_D
    emit_interpreter_call((uintptr_t)R4300::CEIL_L_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, false, 0x4000);
#endif
}

void emit_floor_l_d()
{
#ifdef INTERPRET_FLOOR_L_D
    emit_interpreter_call((uintptr_t)R4300::FLOOR_L_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, false, 0x2000);
#endif
}

void emit_round_w_d()
{
#ifdef INTERPRET_ROUND_W_D
    emit_interpreter_call((uintptr_t)R4300::ROUND_W_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, true, 0x0000);
#endif
}

void emit_trunc_w_d()
{
#ifdef INTERPRET_TRUNC_W_D
    emit_interpreter_call((uintptr_t)R4300::TRUNC_W_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvttsd2si, true);
#endif
}

void emit_ceil_w_d()
{
#ifdef INTERPRET_CEIL_W_D
    emit_interpreter_call((uintptr_t)R4300::CEIL_W_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, true, 0x4000);
#endif
}

void emit_floor_w_d()
{
#ifdef INTERPRET_FLOOR_W_D
    emit_interpreter_call((uintptr_t)R4300::FLOOR_W_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, true, 0x2000);
#endif
}

void emit_cvt_s_d()
{
#ifdef INTERPRET_CVT_S_D
    emit_interpreter_call((uintptr_t)R4300::CVT_S_D, 0);
#else
    // WiiVC emulation forces truncation for this narrowing; keep that case interpreted.
    if (g_params->cfg->wii_vc_emulation)
    {
        emit_interpreter_call((uintptr_t)R4300::CVT_S_D, 0);
        return;
    }
    // double -> float narrowing (cvtsd2ss, rounds per MXCSR = the game's FCR31 mode).
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    const int32_t fs_xmm = allocate_fpr(fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    if ((fd >> 1) != (fs >> 1))
    {
        const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
        emit(Inst::kIdCvtsd2ss, x86::xmm(dst_xmm), x86::xmm(fs_xmm));
        finish_checked_fp_store<float>(dst_xmm);
        return;
    }
    emit(Inst::kIdCvtsd2ss, x86::xmm(0), x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
    emit(Inst::kIdMovaps, x86::xmm(dst_xmm), x86::xmm(0));
    finish_checked_fp_store<float>(dst_xmm);
#endif
}

void emit_cvt_w_d()
{
#ifdef INTERPRET_CVT_W_D
    emit_interpreter_call((uintptr_t)R4300::CVT_W_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, true);
#endif
}

void emit_cvt_l_d()
{
#ifdef INTERPRET_CVT_L_D
    emit_interpreter_call((uintptr_t)R4300::CVT_L_D, 0);
#else
    emit_convert_d_to_int(Inst::kIdCvtsd2si, false);
#endif
}

void emit_c_f_d()
{
#ifdef INTERPRET_C_F_D
    emit_interpreter_call((uintptr_t)R4300::C_F_D, 0);
#else
    emit_check_cop1_unusable();
    emit(Inst::kIdAnd, state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
#endif
}

void emit_c_un_d()
{
#ifdef INTERPRET_C_UN_D
    emit_interpreter_call((uintptr_t)R4300::C_UN_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::Unordered, false);
#endif
}

void emit_c_eq_d()
{
#ifdef INTERPRET_C_EQ_D
    emit_interpreter_call((uintptr_t)R4300::C_EQ_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::Equal, true);
#endif
}

void emit_c_ueq_d()
{
#ifdef INTERPRET_C_UEQ_D
    emit_interpreter_call((uintptr_t)R4300::C_UEQ_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::Equal, false);
#endif
}

void emit_c_olt_d()
{
#ifdef INTERPRET_C_OLT_D
    emit_interpreter_call((uintptr_t)R4300::C_OLT_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::Below, true);
#endif
}

void emit_c_ult_d()
{
#ifdef INTERPRET_C_ULT_D
    emit_interpreter_call((uintptr_t)R4300::C_ULT_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::Below, false);
#endif
}

void emit_c_ole_d()
{
#ifdef INTERPRET_C_OLE_D
    emit_interpreter_call((uintptr_t)R4300::C_OLE_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::BelowEq, true);
#endif
}

void emit_c_ule_d()
{
#ifdef INTERPRET_C_ULE_D
    emit_interpreter_call((uintptr_t)R4300::C_ULE_D, 0);
#else
    emit_ccond_branchless<double>(FpComparePred::BelowEq, false);
#endif
}

void emit_c_sf_d()
{
#ifdef INTERPRET_C_SF_D
    emit_interpreter_call((uintptr_t)R4300::C_SF_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_SF_D)) return;
    emit_ccond_sig_clear_d(); // C = 0 (signaling false)
#endif
}

void emit_c_ngle_d()
{
#ifdef INTERPRET_C_NGLE_D
    emit_interpreter_call((uintptr_t)R4300::C_NGLE_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGLE_D)) return;
    emit_ccond_sig_clear_d(); // interpreter clears unconditionally (C = 0)
#endif
}

void emit_c_seq_d()
{
#ifdef INTERPRET_C_SEQ_D
    emit_interpreter_call((uintptr_t)R4300::C_SEQ_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_SEQ_D)) return;
    emit_ccond_branchless<double>(FpComparePred::Equal, true);
#endif
}

void emit_c_ngl_d()
{
#ifdef INTERPRET_C_NGL_D
    emit_interpreter_call((uintptr_t)R4300::C_NGL_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGL_D)) return;
    emit_ccond_branchless<double>(FpComparePred::Equal, true);
#endif
}

void emit_c_lt_d()
{
#ifdef INTERPRET_C_LT_D
    emit_interpreter_call((uintptr_t)R4300::C_LT_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_LT_D)) return;
    emit_ccond_branchless<double>(FpComparePred::Below, true);
#endif
}

void emit_c_nge_d()
{
#ifdef INTERPRET_C_NGE_D
    emit_interpreter_call((uintptr_t)R4300::C_NGE_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGE_D)) return;
    emit_ccond_branchless<double>(FpComparePred::Below, true);
#endif
}

void emit_c_le_d()
{
#ifdef INTERPRET_C_LE_D
    emit_interpreter_call((uintptr_t)R4300::C_LE_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_LE_D)) return;
    emit_ccond_branchless<double>(FpComparePred::BelowEq, true);
#endif
}

void emit_c_ngt_d()
{
#ifdef INTERPRET_C_NGT_D
    emit_interpreter_call((uintptr_t)R4300::C_NGT_D, 0);
#else
    if (emit_float_exception_fallback(R4300::C_NGT_D)) return;
    emit_ccond_branchless<double>(FpComparePred::BelowEq, true);
#endif
}

// Word conversions

// int->float converts ported to native SSE (cvtsi2ss / cvtsi2sd).
// #define INTERPRET_CVT_S_W
// #define INTERPRET_CVT_D_W

void emit_cvt_s_w()
{
#ifdef INTERPRET_CVT_S_W
    emit_interpreter_call((uintptr_t)R4300::CVT_S_W, 0);
#else
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    emit(Inst::kIdMovd, x86::r8d, x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    emit(Inst::kIdCvtsi2ss, x86::xmm(dst_xmm), x86::r8d);
#endif
}

void emit_cvt_d_w()
{
#ifdef INTERPRET_CVT_D_W
    emit_interpreter_call((uintptr_t)R4300::CVT_D_W, 0);
#else
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    emit(Inst::kIdMovd, x86::r8d, x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    emit(Inst::kIdCvtsi2sd, x86::xmm(dst_xmm), x86::r8d);
#endif
}

// Long conversions

// int64->float converts ported to native SSE (cvtsi2ss / cvtsi2sd, 64-bit source).
// #define INTERPRET_CVT_S_L
// #define INTERPRET_CVT_D_L

void emit_cvt_s_l()
{
#ifdef INTERPRET_CVT_S_L
    emit_interpreter_call((uintptr_t)R4300::CVT_S_L, 0);
#else
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    emit(Inst::kIdMovq, x86::r8, x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    emit(Inst::kIdCvtsi2ss, x86::xmm(dst_xmm), x86::r8);
#endif
}

void emit_cvt_d_l()
{
#ifdef INTERPRET_CVT_D_L
    emit_interpreter_call((uintptr_t)R4300::CVT_D_L, 0);
#else
    emit_check_cop1_unusable();
    const int32_t fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    emit(Inst::kIdMovq, x86::r8, x86::xmm(fs_xmm));
    const int32_t dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    emit(Inst::kIdCvtsi2sd, x86::xmm(dst_xmm), x86::r8);
#endif
}

} // namespace Core::Dynarec
