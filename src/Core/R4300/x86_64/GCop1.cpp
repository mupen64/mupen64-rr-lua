/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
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

static void emit_call_noret(const R4300::precomp_instr &instr, void (*fn)())
{
    write_back_registers_for_call();
    emit_set_pc(static_cast<uint32_t>(instr.addr));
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

template <typename Float> static void gen_abs(const x86::Vec &xmm)
{
    auto &a = assembler();
    const void *mask = single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d;
    a.movaps(x86::xmm2, xmm);
    a.andps(x86::xmm2, state_mem(mask, 16)); // xmm2 = |x|
}

template <typename Float> static void gen_compare_abs(const x86::Vec &xmm)
{
    gen_abs<Float>(xmm);
    const void *largest_denormal =
        single<Float> ? (const void *)&R4300::largest_denormal_float : (const void *)&R4300::largest_denormal_double;
    // COMPAT: The comparison uses the current MXCSR, including denormals-are-zero.
    assembler().emit(fp_compare<Float>, x86::xmm2, state_mem(largest_denormal, sizeof(Float)));
}

template <typename Float> static void gencheck_input(const R4300::precomp_instr &instr, const x86::Vec &xmm)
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
    emit_call_noret(instr, R4300::fail_float_input);
}

// COMPAT: When float_exception_emulation raises fail_float_output on NaN, the raw result
// has already been committed, so emit_call_noret's write-back makes it visible in fd
// before raising the exception.
template <typename Float>
static void finish_checked_fp_store(const R4300::precomp_instr &instr, const x86::Vec &dst_xmm)
{
    auto &a = assembler();
    if (!g_params->cfg->float_exception_emulation) return;

    commit_results();
    gen_compare_abs<Float>(dst_xmm);
    const auto normal = code_label();
    const auto nan = code_label();
    a.short_().ja(normal); // Normal or infinity.
    a.jp(nan);

    const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
    a.andps(dst_xmm, state_mem(mask, 16)); // Flush denormals to zero and keep the sign bit.
    bind(normal);

    const SlowPath path{nan};
    emit_call_noret(instr, R4300::fail_float_output);
}

template <typename Float> static void gen_sign(const R4300::precomp_instr &instr, bool negate)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation) gencheck_input<Float>(instr, fs_xmm);

    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, fpr_width<Float>);
    if (dst_xmm != fs_xmm) a.movaps(dst_xmm, fs_xmm);
    if (negate)
        a.xorps(
            dst_xmm, state_mem(single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d, 16));
    else
        a.andps(dst_xmm, state_mem(single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d, 16));
}

template <typename Float> static void gen_move(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, fpr_width<Float>);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, fpr_width<Float>);
    if (dst_xmm != fs_xmm) assembler().movaps(dst_xmm, fs_xmm);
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

static inline bool emit_float_exception_fallback(const R4300::precomp_instr &instr, void (*op)())
{
    if (!g_params->cfg->float_exception_emulation) return false;

    emit_interpreter_call(instr, reinterpret_cast<uintptr_t>(op), 0);
    return true;
}

// Register transfers

// CTC1 ported to native JIT: writes FCR31 + sets the SSE rounding mode (MXCSR), the x64
// analogue of x86's fldcw path. (Was interpreted only because the old #else used x87 fldcw.)

void emit_mfc1(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    if (instr.f.r.rt == R4300::g_state.reg) return;
    const x86::Vec src_xmm = source_fpr(instr.f.r.nrd, FprWidth::Single);
    const x86::Gp rt = result_register(instr.f.r.rt);
    a.movd(rt.r32(), src_xmm);
    a.movsxd(rt, rt.r32());
}

void emit_dmfc1(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    if (instr.f.r.rt == R4300::g_state.reg) return;
    const x86::Vec src_xmm = source_fpr(instr.f.r.nrd, FprWidth::Double);
    const x86::Gp rt = result_register(instr.f.r.rt);
    assembler().movq(rt, src_xmm);
}

void emit_cfc1(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    if (instr.f.r.rt == R4300::g_state.reg) return;
    const x86::Gp rt = result_register(instr.f.r.rt);
    assembler().movsxd(rt, state_mem(instr.f.r.nrd == 31 ? static_cast<void *>(&R4300::g_state.FCR31)
                                                         : static_cast<void *>(&R4300::g_state.FCR0),
                               4));
}

void emit_mtc1(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    const x86::Gp rt = source_register(instr.f.r.rt);
    const x86::Vec dst_xmm = result_fpr(instr.f.r.nrd, FprWidth::Single);
    assembler().movd(dst_xmm, rt.r32());
}

void emit_dmtc1(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    const x86::Gp rt = source_register(instr.f.r.rt);
    const x86::Vec dst_xmm = result_fpr(instr.f.r.nrd, FprWidth::Double);
    assembler().movq(dst_xmm, rt);
}

void emit_ctc1(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);

    if (instr.f.r.nrd != 31) return;
    const x86::Gp rt = source_register(instr.f.r.rt);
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
    emit_slow_path_call(instr, reinterpret_cast<uintptr_t>(R4300::check_fcr31_exception));
}

// Single-precision operations

// SSE emitters for COP1 .S — ADD/SUB/MUL/DIV,
// ABS/NEG/MOV (bit ops), all C.cond.S compares, CVT_D_S, SQRT, and the float->int
// conversions (cvt*2si / cvtsi2* / sqrtsd, MXCSR swap for round/ceil/floor).
// Signaling C.cond.S compares raise fail_float_input on NaN, gated on float_exception_emulation.

enum class FpComparePred
{
    Unordered, // PF == 1
    Equal,     // ZF == 1
    Below,     // CF == 1
    BelowEq,   // CF == 1 || ZF == 1
};

template <typename Float>
static void emit_ccond_branchless(const R4300::precomp_instr &instr, FpComparePred pred, bool require_ordered)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);

    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, fpr_width<Float>);
    const x86::Vec ft_xmm = source_fpr(instr.f.cf.ft, fpr_width<Float>);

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

static void emit_ccond_sig_clear_s(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    emit_fcr31_clear_c();
}

template <typename Float> static void emit_binary(const R4300::precomp_instr &instr, asmjit::InstId op)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const uint8_t fs = instr.f.cf.fs;
    const uint8_t ft = instr.f.cf.ft;
    const uint8_t fd = instr.f.cf.fd;

    const x86::Vec fs_xmm = source_fpr(fs, fpr_width<Float>);
    const x86::Vec ft_xmm = source_fpr(ft, fpr_width<Float>);
    if (g_params->cfg->float_exception_emulation)
    {
        gencheck_input<Float>(instr, fs_xmm);
        gencheck_input<Float>(instr, ft_xmm);
    }

    const x86::Vec dst_xmm = result_fpr(fd, fpr_width<Float>);
    if (dst_xmm == ft_xmm && dst_xmm != fs_xmm)
    {
        a.movaps(x86::xmm0, fs_xmm);
        a.emit(op, x86::xmm0, ft_xmm);
        a.movaps(dst_xmm, x86::xmm0);
    }
    else
    {
        if (dst_xmm != fs_xmm) a.movaps(dst_xmm, fs_xmm);
        a.emit(op, dst_xmm, ft_xmm);
    }
    finish_checked_fp_store<Float>(instr, dst_xmm);
}

void emit_add_s(const R4300::precomp_instr &instr)
{
    emit_binary<float>(instr, Inst::kIdAddss);
}

void emit_sub_s(const R4300::precomp_instr &instr)
{
    emit_binary<float>(instr, Inst::kIdSubss);
}

void emit_mul_s(const R4300::precomp_instr &instr)
{
    emit_binary<float>(instr, Inst::kIdMulss);
}

void emit_div_s(const R4300::precomp_instr &instr)
{
    emit_binary<float>(instr, Inst::kIdDivss);
}

void emit_sqrt_s(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(instr, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, FprWidth::Single);
    if (dst_xmm != fs_xmm) a.movaps(dst_xmm, fs_xmm);
    // NOTE: The interpreter computes (float)sqrt((double)fs). That gives the same bits for every input in all rounding
    // modes, since a double has more than twice the precision of a float.
    a.sqrtss(dst_xmm, dst_xmm);
    finish_checked_fp_store<float>(instr, dst_xmm);
}

void emit_abs_s(const R4300::precomp_instr &instr)
{
    gen_sign<float>(instr, false);
}

void emit_mov_s(const R4300::precomp_instr &instr)
{
    gen_move<float>(instr);
}

void emit_neg_s(const R4300::precomp_instr &instr)
{
    gen_sign<float>(instr, true);
}

static void emit_convert_s_to_int(const R4300::precomp_instr &instr, asmjit::InstId convert, bool word,
    std::optional<uint32_t> rounding = std::nullopt)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Single);
    if (rounding) emit_mxcsr_set_round(*rounding);
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    a.emit(convert, dst, fs_xmm);
    if (rounding) emit_mxcsr_restore();
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        a.movd(dst_xmm, x86::r9d);
    else
        a.movq(dst_xmm, x86::r9);
}

void emit_round_l_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::ROUND_L_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, false, 0x0000);
}

void emit_trunc_l_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::TRUNC_L_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvttss2si, false);
}

void emit_ceil_l_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::CEIL_L_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, false, 0x4000);
}

void emit_floor_l_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::FLOOR_L_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, false, 0x2000);
}

void emit_round_w_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::ROUND_W_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, true, 0x0000);
}

void emit_trunc_w_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::TRUNC_W_S)) return;
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Single);
    // The other lanes don't hold anything.
    assembler().cvttps2dq(result_fpr(instr.f.cf.fd, FprWidth::Single), fs_xmm);
}

void emit_ceil_w_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::CEIL_W_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, true, 0x4000);
}

void emit_floor_w_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::FLOOR_W_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, true, 0x2000);
}

void emit_cvt_d_s(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    // float -> double widening (cvtss2sd). No output check (widening is exact).
    emit_check_cop1_unusable(instr);
    const uint8_t fs = instr.f.cf.fs;
    const uint8_t fd = instr.f.cf.fd;
    const x86::Vec fs_xmm = source_fpr(fs, FprWidth::Single);
    if (g_params->cfg->float_exception_emulation) gencheck_input<float>(instr, fs_xmm);
    a.cvtss2sd(result_fpr(fd, FprWidth::Double), fs_xmm);
}

void emit_cvt_w_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::CVT_W_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, true);
}

void emit_cvt_l_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::CVT_L_S)) return;
    emit_convert_s_to_int(instr, Inst::kIdCvtss2si, false);
}

void emit_c_f_s(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    assembler().and_(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_un_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::Unordered, false);
}

void emit_c_eq_s(const R4300::precomp_instr &instr)
{
    // COMPAT: On hardware, comparing a NaN is always false. The legacy dynarec treated it as true, so movies recorded
    // with it might desync with the accurate behaviour if the game compares a NaN.
    emit_ccond_branchless<float>(instr, FpComparePred::Equal, R4300::is_ceqs_accurate());
}

void emit_c_ueq_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::Equal, false);
}

void emit_c_olt_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::Below, true);
}

void emit_c_ult_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::Below, false);
}

void emit_c_ole_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::BelowEq, true);
}

void emit_c_ule_s(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<float>(instr, FpComparePred::BelowEq, false);
}

void emit_c_sf_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_SF_S)) return;
    emit_ccond_sig_clear_s(instr); // C = 0 (signaling false)
}

void emit_c_ngle_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGLE_S)) return;
    emit_ccond_sig_clear_s(instr); // interpreter clears unconditionally (C = 0)
}

void emit_c_seq_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_SEQ_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::Equal, true);
}

void emit_c_ngl_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGL_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::Equal, true);
}

void emit_c_lt_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_LT_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::Below, true);
}

void emit_c_nge_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGE_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::Below, true);
}

void emit_c_le_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_LE_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::BelowEq, true);
}

void emit_c_ngt_s(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGT_S)) return;
    emit_ccond_branchless<float>(instr, FpComparePred::BelowEq, true);
}

// Double-precision operations

// SSE emitters for COP1 .D — ADD/SUB/MUL/DIV,
// SQRT, ABS/NEG/MOV (bit ops), all C.cond.D compares, CVT_S_D, and the float->int
// conversions (cvt*2si, MXCSR swap for round/ceil/floor).
// Signaling C.cond.D compares raise fail_float_input on NaN, gated on float_exception_emulation.

static void emit_ccond_sig_clear_d(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    emit_fcr31_clear_c();
}

void emit_add_d(const R4300::precomp_instr &instr)
{
    emit_binary<double>(instr, Inst::kIdAddsd);
}

void emit_sub_d(const R4300::precomp_instr &instr)
{
    emit_binary<double>(instr, Inst::kIdSubsd);
}

void emit_mul_d(const R4300::precomp_instr &instr)
{
    emit_binary<double>(instr, Inst::kIdMulsd);
}

void emit_div_d(const R4300::precomp_instr &instr)
{
    emit_binary<double>(instr, Inst::kIdDivsd);
}

void emit_sqrt_d(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    // sqrt(double) is unambiguously double precision -> sqrtsd (bit-exact).
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(instr, fs_xmm);
    a.sqrtsd(x86::xmm0, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, FprWidth::Double);
    a.movaps(dst_xmm, x86::xmm0);
    finish_checked_fp_store<double>(instr, dst_xmm);
}

void emit_abs_d(const R4300::precomp_instr &instr)
{
    gen_sign<double>(instr, false);
}

void emit_mov_d(const R4300::precomp_instr &instr)
{
    gen_move<double>(instr);
}

void emit_neg_d(const R4300::precomp_instr &instr)
{
    gen_sign<double>(instr, true);
}

static void emit_convert_d_to_int(const R4300::precomp_instr &instr, asmjit::InstId convert, bool word,
    std::optional<uint32_t> rounding = std::nullopt)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(instr, fs_xmm);
    if (rounding) emit_mxcsr_set_round(*rounding);

    // COMPAT: Native .D-to-integer conversions keep SSE's indefinite value on overflow,
    // even with float exception emulation enabled.
    const x86::Gp dst = word ? x86::Gp(x86::r9d) : x86::Gp(x86::r9);
    a.emit(convert, dst, fs_xmm);

    if (rounding) emit_mxcsr_restore();
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, word ? FprWidth::Single : FprWidth::Double);
    if (word)
        a.movd(dst_xmm, x86::r9d);
    else
        a.movq(dst_xmm, x86::r9);
}

void emit_round_l_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, false, 0x0000);
}

void emit_trunc_l_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvttsd2si, false);
}

void emit_ceil_l_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, false, 0x4000);
}

void emit_floor_l_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, false, 0x2000);
}

void emit_round_w_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, true, 0x0000);
}

void emit_trunc_w_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvttsd2si, true);
}

void emit_ceil_w_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, true, 0x4000);
}

void emit_floor_w_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, true, 0x2000);
}

static void emit_narrow_d_to_s(const x86::Vec &dst_xmm, const x86::Vec &src_xmm)
{
    auto &a = assembler();
    if (!R4300::get_sync_config().wii_vc_emulation)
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

void emit_cvt_s_d(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const uint8_t fs = instr.f.cf.fs;
    const uint8_t fd = instr.f.cf.fd;
    const x86::Vec fs_xmm = source_fpr(fs, FprWidth::Double);
    if (g_params->cfg->float_exception_emulation) gencheck_input<double>(instr, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(fd, FprWidth::Single);
    emit_narrow_d_to_s(dst_xmm, fs_xmm);
    finish_checked_fp_store<float>(instr, dst_xmm);
}

void emit_cvt_w_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, true);
}

void emit_cvt_l_d(const R4300::precomp_instr &instr)
{
    emit_convert_d_to_int(instr, Inst::kIdCvtsd2si, false);
}

void emit_c_f_d(const R4300::precomp_instr &instr)
{
    emit_check_cop1_unusable(instr);
    assembler().and_(state_mem(&R4300::g_state.FCR31, 4), static_cast<int32_t>(~0x800000));
}

void emit_c_un_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::Unordered, false);
}

void emit_c_eq_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::Equal, true);
}

void emit_c_ueq_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::Equal, false);
}

void emit_c_olt_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::Below, true);
}

void emit_c_ult_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::Below, false);
}

void emit_c_ole_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::BelowEq, true);
}

void emit_c_ule_d(const R4300::precomp_instr &instr)
{
    emit_ccond_branchless<double>(instr, FpComparePred::BelowEq, false);
}

void emit_c_sf_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_SF_D)) return;
    emit_ccond_sig_clear_d(instr); // C = 0 (signaling false)
}

void emit_c_ngle_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGLE_D)) return;
    emit_ccond_sig_clear_d(instr); // interpreter clears unconditionally (C = 0)
}

void emit_c_seq_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_SEQ_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::Equal, true);
}

void emit_c_ngl_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGL_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::Equal, true);
}

void emit_c_lt_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_LT_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::Below, true);
}

void emit_c_nge_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGE_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::Below, true);
}

void emit_c_le_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_LE_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::BelowEq, true);
}

void emit_c_ngt_d(const R4300::precomp_instr &instr)
{
    if (emit_float_exception_fallback(instr, R4300::C_NGT_D)) return;
    emit_ccond_branchless<double>(instr, FpComparePred::BelowEq, true);
}

// Word conversions

// int->float converts ported to native SSE (cvtsi2ss / cvtsi2sd).

void emit_cvt_s_w(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Single);
    // The other lanes don't hold anything.
    a.cvtdq2ps(result_fpr(instr.f.cf.fd, FprWidth::Single), fs_xmm);
}

void emit_cvt_d_w(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Single);
    a.movd(x86::r8d, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, FprWidth::Double);
    a.cvtsi2sd(dst_xmm, x86::r8d);
}

// Long conversions

// int64->float converts ported to native SSE (cvtsi2ss / cvtsi2sd, 64-bit source).

void emit_cvt_s_l(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Double);
    a.movq(x86::r8, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, FprWidth::Single);
    a.cvtsi2ss(dst_xmm, x86::r8);
}

void emit_cvt_d_l(const R4300::precomp_instr &instr)
{
    auto &a = assembler();
    emit_check_cop1_unusable(instr);
    const x86::Vec fs_xmm = source_fpr(instr.f.cf.fs, FprWidth::Double);
    a.movq(x86::r8, fs_xmm);
    const x86::Vec dst_xmm = result_fpr(instr.f.cf.fd, FprWidth::Double);
    a.cvtsi2sd(dst_xmm, x86::r8);
}

} // namespace Core::Dynarec
