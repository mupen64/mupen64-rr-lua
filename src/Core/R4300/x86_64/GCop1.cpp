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
    mov_reg64_imm64(x86::rax, (uintptr_t)fn);
    call_reg64(x86::rax);
    // COMPAT: Trap if exception dispatch returns to the faulting JIT instruction.
    assembler().ud2();
}

alignas(16) static constexpr uint32_t sse_abs_mask_s[16 / sizeof(uint32_t)] = {0x7FFFFFFF};
alignas(16) static constexpr uint32_t sse_sign_mask_s[16 / sizeof(uint32_t)] = {0x80000000};
alignas(16) static constexpr uint64_t sse_abs_mask_d[16 / sizeof(uint64_t)] = {0x7FFFFFFFFFFFFFFFULL};
alignas(16) static constexpr uint64_t sse_sign_mask_d[16 / sizeof(uint64_t)] = {0x8000000000000000ULL};

template <typename Float> static constexpr bool single = std::is_same_v<Float, float>;

template <typename Float> static constexpr FprWidth fpr_width = single<Float> ? FprWidth::Single : FprWidth::Double;

template <typename Float> static constexpr auto fp_compare = single<Float> ? Inst::kIdUcomiss : Inst::kIdUcomisd;

template <typename Float> static void gen_abs(const Xmm &xmm)
{
    auto &a = assembler();
    const void *mask = single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d;
    a.movaps(x86::xmm2, xmm);
    a.andps(x86::xmm2, state_mem(mask, 16)); // xmm2 = |x|
}

template <typename Float> static void gen_compare_abs(const Xmm &xmm)
{
    gen_abs<Float>(xmm);
    const void *largest_denormal =
        single<Float> ? (const void *)&R4300::largest_denormal_float : (const void *)&R4300::largest_denormal_double;
    // COMPAT: The comparison uses the current MXCSR, including denormals-are-zero.
    assembler().emit(fp_compare<Float>, x86::xmm2, state_mem(largest_denormal, sizeof(Float)));
}

template <typename Float> static void gencheck_input(const Xmm &xmm)
{
    auto &a = assembler();
    gen_compare_abs<Float>(xmm);
    const auto valid = code_label();
    const auto invalid = code_label();
    a.short_().ja(valid); // Normal or infinity.

    a.xorps(x86::xmm3, x86::xmm3);
    a.emit(fp_compare<Float>, x86::xmm2, x86::xmm3);
    a.jp(invalid);        // NaN.
    a.short_().je(valid); // Either sign of zero.
    a.jmp(invalid);       // Denormal.
    bind(valid);

    const SlowPath path{invalid};
    emit_call_noret(R4300::fail_float_input);
}

// COMPAT: When float_exception_emulation raises fail_float_output on NaN, the raw result
// is already in the dirty cached dst_xmm, so dynarec_emit_call_noret's write-back makes
// the raw result visible in fd before raising the exception.
template <typename Float> static void finish_checked_fp_store(const Xmm &dst_xmm)
{
    auto &a = assembler();
    if (!g_params->cfg->float_exception_emulation) return;

    gen_compare_abs<Float>(dst_xmm);
    const auto normal = code_label();
    const auto nan = code_label();
    a.short_().ja(normal); // Normal or infinity.
    a.jp(nan);

    const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
    a.andps(dst_xmm, state_mem(mask, 16)); // Flush denormals to zero and keep the sign bit.
    bind(normal);

    const SlowPath path{nan};
    emit_call_noret(R4300::fail_float_output);
}

template <typename Float> static void gen_sign(uint8_t fs, uint8_t fd, bool negate)
{
    auto &a = assembler();
    const Xmm fs_xmm = allocate_fpr(fs, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation) gencheck_input<Float>(fs_xmm);

    const void *mask = negate ? (single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d)
                              : (single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d);

    if (fd == fs && (negate || !g_params->cfg->float_exception_emulation))
    {
        if (negate)
            a.xorps(fs_xmm, state_mem(mask, 16));
        else
            a.andps(fs_xmm, state_mem(mask, 16));
        mark_fpr_dirty(fs_xmm);
        return;
    }

    const bool no_alias = single<Float> ? fd != fs : (fd >> 1) != (fs >> 1);
    if (no_alias && !g_params->cfg->float_exception_emulation)
    {
        const Xmm dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
        a.movaps(dst_xmm, fs_xmm);
        if (negate)
            a.xorps(dst_xmm, state_mem(mask, 16));
        else
            a.andps(dst_xmm, state_mem(mask, 16));
        return;
    }

    Xmm result = x86::xmm0;
    if (negate)
    {
        a.movaps(x86::xmm0, fs_xmm);
        a.xorps(x86::xmm0, state_mem(mask, 16));
    }
    else if (g_params->cfg->float_exception_emulation)
    {
        // The input check already computed |fs| in xmm2 when enabled.
        result = x86::xmm2;
    }
    else
    {
        a.movaps(x86::xmm0, fs_xmm);
        a.andps(x86::xmm0, state_mem(mask, 16));
    }

    const Xmm dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
    a.movaps(dst_xmm, result);
}

// ROUND/CEIL/FLOOR: temporarily force the SSE rounding mode (MXCSR RC bits 13-14), then a
// cvt*2si converts with it -- the x64 mirror of the x86 fldcw+fistp path and of the
// interpreter's fesetround(mode)+_mm_cvt. rc_bits: nearest=0, floor(down)=0x2000, ceil(up)=0x4000, truncate=0x6000.
// Uses only R10 + R11 fallback + memory, so R8/R9 and all cached GPRs survive across a convert.
static void emit_mxcsr_set_round(uint32_t rc_bits)
{
    auto &a = assembler();
    a.stmxcsr(state_mem(&g_saved_mxcsr, 4)); // save the current (FCR31) mode
    a.mov(x86::r10d, state_mem(&g_saved_mxcsr, 4));
    a.and_(x86::r10d, static_cast<int32_t>(~0x6000u)); // clear the RC field
    if (rc_bits) a.or_(x86::r10d, static_cast<int32_t>(rc_bits));
    a.mov(state_mem(&g_scratch_mxcsr, 4), x86::r10d);
    a.ldmxcsr(state_mem(&g_scratch_mxcsr, 4)); // apply the fixed rounding mode
}
static void emit_mxcsr_restore()
{
    // COMPAT: Restore the entire MXCSR, including the exception flags from before the conversion.
    assembler().ldmxcsr(state_mem(&g_saved_mxcsr, 4));
}

static void emit_fcr31_clear_c()
{
    assembler().and_(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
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
    auto &a = assembler();
#ifdef INTERPRET_MFC1
    emit_interpreter_call((uintptr_t)R4300::MFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const Xmm src_xmm = allocate_fpr(g_recomp.dst->f.r.nrd, FprWidth::Single);
    const x86::Gp rt = allocate_register_w(g_recomp.dst->f.r.rt);
    a.movd(rt.r32(), src_xmm);
    a.movsxd(rt, rt.r32());
#endif
}

void emit_dmfc1()
{
#ifdef INTERPRET_DMFC1
    emit_interpreter_call((uintptr_t)R4300::DMFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const Xmm src_xmm = allocate_fpr(g_recomp.dst->f.r.nrd, FprWidth::Double);
    const x86::Gp rt = allocate_register_w(g_recomp.dst->f.r.rt);
    assembler().movq(rt, src_xmm);
#endif
}

void emit_cfc1()
{
#ifdef INTERPRET_CFC1
    emit_interpreter_call((uintptr_t)R4300::CFC1, 0);
#else
    emit_check_cop1_unusable();
    if (g_recomp.dst->f.r.rt == R4300::g_state.reg) return;
    const x86::Gp rt = allocate_register_w(g_recomp.dst->f.r.rt);
    assembler().movsxd(rt, state_mem(g_recomp.dst->f.r.nrd == 31 ? static_cast<void *>(&R4300::g_state.FCR31)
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
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.r.nrd, FprWidth::Single);
    assembler().movd(dst_xmm, rt.r32());
#endif
}

void emit_dmtc1()
{
#ifdef INTERPRET_DMTC1
    emit_interpreter_call((uintptr_t)R4300::DMTC1, 0);
#else
    emit_check_cop1_unusable();
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.r.nrd, FprWidth::Double);
    assembler().movq(dst_xmm, rt);
#endif
}

void emit_ctc1()
{
    auto &a = assembler();
#ifdef INTERPRET_CTC1
    emit_interpreter_call((uintptr_t)R4300::CTC1, 0);
#else
    emit_check_cop1_unusable();

    if (g_recomp.dst->f.r.nrd != 31) return;
    const x86::Gp rt = allocate_register(g_recomp.dst->f.r.rt);
    mov_reg32_reg32(x86::r8, rt);
    a.and_(x86::r8d, static_cast<int32_t>(R4300::fcr31_write_mask));
    a.mov(state_mem(&R4300::g_state.FCR31, 4), x86::r8d);
    a.and_(x86::r8d, 3); // R8 = FCR31 & 3 = N64 rounding mode

    // Keep the interpreter's rounding mode in sync (interpreter/savestate paths).
    mov_reg32_reg32(x86::r9, x86::r8);
    a.shl(x86::r9d, 2);
    a.mov(x86::r10d, indexed_mem(reinterpret_cast<uintptr_t>(g_n64_rounding_modes), x86::r9, 4));
    a.mov(state_mem(&R4300::g_state.rounding_mode, 4), x86::r10d);

    // Set MXCSR rounding (bits 13-14) from the N64 mode in R8:
    // N64 {0=near,1=zero,2=+inf,3=-inf} -> MXCSR RC {0=near,3=zero,2=+inf,1=-inf} = (4-m)&3.
    a.mov(x86::r9d, 4);
    a.sub(x86::r9d, x86::r8d);
    a.and_(x86::r9d, 3);
    a.shl(x86::r9d, 13);
    a.stmxcsr(state_mem(&g_scratch_mxcsr, 4));
    a.mov(x86::r10d, state_mem(&g_scratch_mxcsr, 4));
    a.and_(x86::r10d, static_cast<int32_t>(~0x6000u));
    a.or_(x86::r10d, x86::r9d);
    a.mov(state_mem(&g_scratch_mxcsr, 4), x86::r10d);
    a.ldmxcsr(state_mem(&g_scratch_mxcsr, 4));

    a.test(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(R4300::fcr31_cause_mask));
    const auto slow = code_label();
    a.jne(slow);
    const SlowPath path{slow};
    emit_slow_path_call(reinterpret_cast<uintptr_t>(R4300::check_fcr31_exception));
#endif
}

// COP1 branch conditions

void emit_bc1f_test()
{
    auto &a = assembler();
    a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    a.set(x86::CondCode::kEqual, branch_result_reg.r8());
}

void emit_bc1t_test()
{
    auto &a = assembler();
    a.test(state_mem(&R4300::g_state.FCR31, 4), 0x800000);
    a.set(x86::CondCode::kNotEqual, branch_result_reg.r8());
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
    auto &a = assembler();
    emit_check_cop1_unusable();

    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, fpr_width<Float>);
    const Xmm ft_xmm = allocate_fpr(g_recomp.dst->f.cf.ft, fpr_width<Float>);

    // For ordered < and <=, swap operands to use seta/setae (both return 0 on NaN without a separate setnp).
    const bool swap_ordered = require_ordered && (pred == FpComparePred::Below || pred == FpComparePred::BelowEq);
    const bool need_setnp = require_ordered && !swap_ordered;

    // Zero R8 (and R9 if ordered) before ucomis* so setcc writes bit 0 without clobbering flags.
    a.xor_(x86::r8d, x86::r8d);
    if (need_setnp) a.xor_(x86::r9d, x86::r9d);

    if (swap_ordered)
        a.emit(fp_compare<Float>, ft_xmm, fs_xmm);
    else
        a.emit(fp_compare<Float>, fs_xmm, ft_xmm);

    switch (pred)
    {
    case FpComparePred::Unordered:
        a.setp(x86::r8b);
        break;
    case FpComparePred::Equal:
        a.sete(x86::r8b);
        break;
    case FpComparePred::Below:
        a.set(swap_ordered ? x86::CondCode::kUnsignedGT : x86::CondCode::kUnsignedLT, x86::r8b);
        break;
    case FpComparePred::BelowEq:
        a.set(swap_ordered ? x86::CondCode::kUnsignedGE : x86::CondCode::kUnsignedLE, x86::r8b);
        break;
    }

    if (need_setnp)
    {
        a.setnp(x86::r9b);
        a.and_(x86::r8d, x86::r9d);
    }

    a.shl(x86::r8d, 23);
    a.mov(x86::r9d, state_mem(&R4300::g_state.FCR31, 4));
    a.and_(x86::r9d, static_cast<int32_t>(~0x800000u));
    a.or_(x86::r9d, x86::r8d);
    a.mov(state_mem(&R4300::g_state.FCR31, 4), x86::r9d);
}

static void emit_ccond_sig_clear_s()
{
    emit_check_cop1_unusable();
    emit_fcr31_clear_c();
}

template <typename Float> static void emit_binary(asmjit::InstId op)
{
    auto &a = assembler();
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t ft = g_recomp.dst->f.cf.ft;
    const uint8_t fd = g_recomp.dst->f.cf.fd;

    const Xmm fs_xmm = allocate_fpr(fs, fpr_width<Float>);
    const Xmm ft_xmm = allocate_fpr(ft, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation)
    {
        gencheck_input<Float>(fs_xmm);
        gencheck_input<Float>(ft_xmm);
    }

    if (fd == fs)
    {
        a.emit(op, fs_xmm, ft_xmm);
        mark_fpr_dirty(fs_xmm);
        finish_checked_fp_store<Float>(fs_xmm);
        return;
    }

    const bool dst_aliases_inputs =
        single<Float> ? (fd == fs || fd == ft) : ((fd >> 1) == (fs >> 1) || (fd >> 1) == (ft >> 1));
    if (!dst_aliases_inputs)
    {
        const Xmm dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
        a.movaps(dst_xmm, fs_xmm);
        a.emit(op, dst_xmm, ft_xmm);
        finish_checked_fp_store<Float>(dst_xmm);
        return;
    }

    a.movaps(x86::xmm0, fs_xmm);
    a.emit(op, x86::xmm0, ft_xmm);
    const Xmm dst_xmm = allocate_fpr_w(fd, fpr_width<Float>);
    a.movaps(dst_xmm, x86::xmm0);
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
    auto &a = assembler();
#ifdef INTERPRET_SQRT_S
    emit_interpreter_call((uintptr_t)R4300::SQRT_S, 0);
#else
    // sqrt in DOUBLE then narrow: interpreter does (float)sqrt((double)fs), not sqrtf.
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(fs_xmm);
    a.cvtss2sd(x86::xmm0, fs_xmm);
    a.sqrtsd(x86::xmm0, x86::xmm0);   // xmm0 = sqrt(xmm0)
    a.cvtsd2ss(x86::xmm0, x86::xmm0); // xmm0 = (float)xmm0
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    a.movaps(dst_xmm, x86::xmm0);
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
    const Xmm fs_xmm = allocate_fpr(fs, FprWidth::Single);
    const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
    assembler().movaps(dst_xmm, fs_xmm);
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
    auto &a = assembler();
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    if (rounding) emit_mxcsr_set_round(*rounding);
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    a.emit(convert, dst, fs_xmm);
    if (rounding) emit_mxcsr_restore();
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        a.movd(dst_xmm, x86::r9d);
    else
        a.movq(dst_xmm, x86::r9);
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
    auto &a = assembler();
#ifdef INTERPRET_CVT_D_S
    emit_interpreter_call((uintptr_t)R4300::CVT_D_S, 0);
#else
    // float -> double widening (cvtss2sd). No output check (widening is exact).
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    const Xmm fs_xmm = allocate_fpr(fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(fs_xmm);
    if ((fd >> 1) != (fs >> 1))
    {
        const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
        a.cvtss2sd(dst_xmm, fs_xmm);
        return;
    }
    a.cvtss2sd(x86::xmm0, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
    a.movaps(dst_xmm, x86::xmm0);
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
    assembler().and_(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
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
    // COMPAT: On hardware, comparing a NaN is always false. The legacy dynarec treated it as true, so movies recorded
    // with it might desync with the accurate behaviour if the game compares a NaN.
    emit_ccond_branchless<float>(FpComparePred::Equal, g_params->cfg->c_eq_s_nan_accurate != 0);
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
    auto &a = assembler();
#ifdef INTERPRET_SQRT_D
    emit_interpreter_call((uintptr_t)R4300::SQRT_D, 0);
#else
    // sqrt(double) is unambiguously double precision -> sqrtsd (bit-exact).
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    a.sqrtsd(x86::xmm0, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    a.movaps(dst_xmm, x86::xmm0);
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
    const Xmm fs_xmm = allocate_fpr(fs, FprWidth::Double);
    const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Double);
    assembler().movaps(dst_xmm, fs_xmm);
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
    auto &a = assembler();
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    if (rounding) emit_mxcsr_set_round(*rounding);

    // COMPAT: Native .D-to-integer conversions keep SSE's indefinite value on overflow,
    // even with float exception emulation enabled.
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    a.emit(convert, dst, fs_xmm);

    if (rounding) emit_mxcsr_restore();
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        a.movd(dst_xmm, x86::r9d);
    else
        a.movq(dst_xmm, x86::r9);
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

static void emit_narrow_d_to_s(const Xmm &dst_xmm, const Xmm &src_xmm)
{
    auto &a = assembler();
    if (!g_params->cfg->wii_vc_emulation)
    {
        // Rounds per MXCSR = the game's FCR31 mode.
        a.cvtsd2ss(dst_xmm, src_xmm);
        return;
    }

    // The Wii VC always truncates here.
    emit_mxcsr_set_round(0x6000);
    a.cvtsd2ss(dst_xmm, src_xmm);
    emit_mxcsr_restore();
}

void emit_cvt_s_d()
{
    auto &a = assembler();
#ifdef INTERPRET_CVT_S_D
    emit_interpreter_call((uintptr_t)R4300::CVT_S_D, 0);
#else
    emit_check_cop1_unusable();
    const uint8_t fs = g_recomp.dst->f.cf.fs;
    const uint8_t fd = g_recomp.dst->f.cf.fd;
    const Xmm fs_xmm = allocate_fpr(fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(fs_xmm);
    if ((fd >> 1) != (fs >> 1))
    {
        const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
        emit_narrow_d_to_s(dst_xmm, fs_xmm);
        finish_checked_fp_store<float>(dst_xmm);
        return;
    }
    emit_narrow_d_to_s(x86::xmm0, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(fd, FprWidth::Single);
    a.movaps(dst_xmm, x86::xmm0);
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
    assembler().and_(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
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
    auto &a = assembler();
#ifdef INTERPRET_CVT_S_W
    emit_interpreter_call((uintptr_t)R4300::CVT_S_W, 0);
#else
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    a.movd(x86::r8d, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    a.cvtsi2ss(dst_xmm, x86::r8d);
#endif
}

void emit_cvt_d_w()
{
    auto &a = assembler();
#ifdef INTERPRET_CVT_D_W
    emit_interpreter_call((uintptr_t)R4300::CVT_D_W, 0);
#else
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Single);
    a.movd(x86::r8d, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    a.cvtsi2sd(dst_xmm, x86::r8d);
#endif
}

// Long conversions

// int64->float converts ported to native SSE (cvtsi2ss / cvtsi2sd, 64-bit source).
// #define INTERPRET_CVT_S_L
// #define INTERPRET_CVT_D_L

void emit_cvt_s_l()
{
    auto &a = assembler();
#ifdef INTERPRET_CVT_S_L
    emit_interpreter_call((uintptr_t)R4300::CVT_S_L, 0);
#else
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    a.movq(x86::r8, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Single);
    a.cvtsi2ss(dst_xmm, x86::r8);
#endif
}

void emit_cvt_d_l()
{
    auto &a = assembler();
#ifdef INTERPRET_CVT_D_L
    emit_interpreter_call((uintptr_t)R4300::CVT_D_L, 0);
#else
    emit_check_cop1_unusable();
    const Xmm fs_xmm = allocate_fpr(g_recomp.dst->f.cf.fs, FprWidth::Double);
    a.movq(x86::r8, fs_xmm);
    const Xmm dst_xmm = allocate_fpr_w(g_recomp.dst->f.cf.fd, FprWidth::Double);
    a.cvtsi2sd(dst_xmm, x86::r8);
#endif
}

} // namespace Core::Dynarec
