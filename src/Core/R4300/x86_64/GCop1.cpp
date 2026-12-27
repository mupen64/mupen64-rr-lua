/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "GCop1.hpp"

#include <cstdint>
#include <optional>
#include <type_traits>

#include <Core.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <R4300/Macros.hpp>
#include <R4300/Ops.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Recomp.hpp>
#include <R4300/Recomph.hpp>
#include <R4300/x86_64/Assemble.hpp>

// COP1 emission helpers

// Scratch words the generated code stmxcsr/ldmxcsr through when it swaps the SSE rounding
// mode, mirroring the interpreter's fesetround(mode)/set_rounding() around a convert.
// They are written by emitted code only, hence the fixed addresses baked into it.
static uint32_t g_saved_mxcsr = 0, g_scratch_mxcsr = 0;

// Rounding modes indexed by the N64 mode in FCR31[1:0]; used by genctc1 to keep the
// interpreter's rounding mode in sync with what CTC1 just wrote to FCR31.
static const int32_t g_n64_rounding_modes[4] = {MUP_ROUND_NEAREST, MUP_ROUND_TRUNC, MUP_ROUND_CEIL, MUP_ROUND_FLOOR};

static void gencall_noret(void (*fn)())
{
    mov_m64_imm64((void *)(&g_r4300.PC), (uintptr_t)(g_recomp.dst));
    mov_reg64_imm64(EAX, (uintptr_t)fn);
    call_reg64(EAX);
    // COMPAT: Trap if exception dispatch returns to the faulting JIT instruction.
    ud2();
}

alignas(16) static constexpr uint32_t sse_abs_mask_s[16 / sizeof(uint32_t)] = {0x7FFFFFFF};
alignas(16) static constexpr uint32_t sse_sign_mask_s[16 / sizeof(uint32_t)] = {0x80000000};
alignas(16) static constexpr uint64_t sse_abs_mask_d[16 / sizeof(uint64_t)] = {0x7FFFFFFFFFFFFFFFULL};
alignas(16) static constexpr uint64_t sse_sign_mask_d[16 / sizeof(uint64_t)] = {0x8000000000000000ULL};

template <typename Float> static constexpr bool single = std::is_same_v<Float, float>;

template <typename Float> static constexpr auto load_fp = single<Float> ? movss_xmm_preg64 : movsd_xmm_preg64;

template <typename Float> static constexpr auto store_fp = single<Float> ? movss_preg64_xmm : movsd_preg64_xmm;

template <typename Float> static constexpr auto compare_fp = single<Float> ? ucomiss_xmm_xmm : ucomisd_xmm_xmm;

template <typename Float> static void gen_abs(int32_t xmm)
{
    const void *mask = single<Float> ? (const void *)&sse_abs_mask_s : (const void *)&sse_abs_mask_d;
    movaps_xmm_xmm(2, xmm);
    andps_xmm_m128(2, mask); // xmm2 = |x|
}

template <typename Float> static void gen_compare_abs(int32_t xmm)
{
    gen_abs<Float>(xmm);
    const void *largest_denormal =
        single<Float> ? (const void *)&largest_denormal_float : (const void *)&largest_denormal_double;
    // COMPAT: The comparison uses the current MXCSR, including denormals-are-zero.
    ucomis_xmm_mem(2, largest_denormal, single<Float>);
}

template <typename Float> static void gencheck_input(int32_t xmm)
{
    gen_compare_abs<Float>(xmm);
    ja_rj(0); // Normal or infinity.
    const auto normal = g_dynarec.assembler.code_length - 1;

    xorps_xmm_xmm(3, 3);
    compare_fp<Float>(2, 3);
    jp_rj(0); // NaN.
    const auto nan = g_dynarec.assembler.code_length - 1;
    je_rj(0); // Either sign of zero.
    const auto zero = g_dynarec.assembler.code_length - 1;

    rj_patch(nan); // Denormals fall through here too.
    gencall_noret(fail_float_input);
    rj_patch(normal);
    rj_patch(zero);
}

template <typename Float> static void genload_checked(void *fpr_slot, int32_t xmm)
{
    mov_reg64_m64(EAX, fpr_slot);
    load_fp<Float>(xmm, EAX);
    if (g_core->cfg->float_exception_emulation) gencheck_input<Float>(xmm);
}

template <typename Float> static void genstore_checked(void *fpr_slot, int32_t xmm)
{
    mov_reg64_m64(EAX, fpr_slot);
    // COMPAT: The raw result is visible in fd before the output check can raise an exception.
    store_fp<Float>(EAX, xmm);
    if (!g_core->cfg->float_exception_emulation) return;

    gen_compare_abs<Float>(xmm);
    ja_rj(0); // Normal or infinity.
    const auto normal = g_dynarec.assembler.code_length - 1;
    jp_rj(0); // NaN.
    const auto nan = g_dynarec.assembler.code_length - 1;

    const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
    movaps_xmm_xmm(2, xmm);
    andps_xmm_m128(2, mask); // Flush denormals to zero and keep the sign bit.
    store_fp<Float>(EAX, 2);
    jmp_imm_short(0);
    const auto flushed = g_dynarec.assembler.code_length - 1;

    rj_patch(nan);
    gencall_noret(fail_float_output);
    rj_patch(normal);
    rj_patch(flushed);
}

template <typename Float> static void gen_sign(void *fs, void *fd, bool negate)
{
    genload_checked<Float>(fs, 0);
    if (negate)
    {
        const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
        movaps_xmm_xmm(2, 0);
        xorps_xmm_m128(2, mask);
    }
    else if (!g_core->cfg->float_exception_emulation)
    {
        // The input check already computed |fs| in xmm2 when enabled.
        gen_abs<Float>(0);
    }
    mov_reg64_m64(EAX, fd);
    store_fp<Float>(EAX, 2);
}

// fpr_slot points to a runtime FPR pointer. Values use xmm0 or xmm1. The checks use xmm2/xmm3
// and RAX/RBX as scratch. Callers load all operands before writing any result to an FPR slot.
// COMPAT: Use the existing runtime slot mapping, including its legacy FR=0 odd double slots.
static void genload_checked_s(void *fpr_slot, int32_t xmm)
{
    genload_checked<float>(fpr_slot, xmm);
}

static void genstore_checked_s(void *fpr_slot, int32_t xmm)
{
    genstore_checked<float>(fpr_slot, xmm);
}

static void genload_checked_d(void *fpr_slot, int32_t xmm)
{
    genload_checked<double>(fpr_slot, xmm);
}

static void genstore_checked_d(void *fpr_slot, int32_t xmm)
{
    genstore_checked<double>(fpr_slot, xmm);
}

static void gen_sign_s(void *fs, void *fd, bool negate)
{
    gen_sign<float>(fs, fd, negate);
}

static void gen_sign_d(void *fs, void *fd, bool negate)
{
    gen_sign<double>(fs, fd, negate);
}

// ROUND/CEIL/FLOOR: temporarily force the SSE rounding mode (MXCSR RC bits 13-14), then a
// cvt*2si converts with it -- the x64 mirror of the x86 fldcw+fistp path and of the
// interpreter's fesetround(mode)+_mm_cvt. rc_bits: nearest=0, floor(down)=0x2000, ceil(up)=0x4000.
// stmxcsr/ldmxcsr/and/or all clobber only r11 + memory, so EAX/EBX survive across a convert.
static void gen_mxcsr_set_round(uint32_t rc_bits)
{
    stmxcsr_m32(&g_saved_mxcsr);               // save the current (FCR31) mode
    stmxcsr_m32(&g_scratch_mxcsr);             // working copy
    and_m32_imm32(&g_scratch_mxcsr, ~0x6000u); // clear the RC field
    if (rc_bits) or_m32_imm32(&g_scratch_mxcsr, rc_bits);
    ldmxcsr_m32(&g_scratch_mxcsr); // apply the fixed rounding mode
}
static void gen_mxcsr_restore()
{
    // COMPAT: Restore the entire MXCSR, including the exception flags from before the conversion.
    ldmxcsr_m32(&g_saved_mxcsr);
}

static void gen_fcr31_set_c()
{
    or_m32_imm32((void *)&g_r4300.FCR31, 0x800000);
}

static void gen_fcr31_clear_c()
{
    and_m32_imm32((void *)&g_r4300.FCR31, ~0x800000);
}

#define GEN_FALLBACK_IF_FLOAT_EXC(op)                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        if (g_core->cfg->float_exception_emulation)                                                                    \
        {                                                                                                              \
            gencallinterp((uintptr_t)(op), 0);                                                                         \
            return;                                                                                                    \
        }                                                                                                              \
    } while (0)

// Register transfers

// CTC1 ported to native JIT: writes FCR31 + sets the SSE rounding mode (MXCSR), the x64
// analogue of x86's fldcw path. (Was interpreted only because the old #else used x87 fldcw.)
// #define INTERPRET_CTC1

void genmfc1()
{
#ifdef INTERPRET_MFC1
    gencallinterp((uintptr_t)MFC1, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.r.nrd])); // 64-bit: float* pointer
    mov_reg32_preg32(EBX, EAX);
    mov_m32_reg32((uint32_t *)g_recomp.dst->f.r.rt, EBX);
    sar_reg32_imm8(EBX, 31);
    mov_m32_reg32(((uint32_t *)g_recomp.dst->f.r.rt) + 1, EBX);
#endif
}

void gendmfc1()
{
#ifdef INTERPRET_DMFC1
    gencallinterp((uintptr_t)DMFC1, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.r.nrd])); // 64-bit: double* pointer
    mov_reg32_preg32(EBX, EAX);
    mov_reg32_preg32pimm32(ECX, EAX, 4);
    mov_m32_reg32((uint32_t *)g_recomp.dst->f.r.rt, EBX);
    mov_m32_reg32(((uint32_t *)g_recomp.dst->f.r.rt) + 1, ECX);
#endif
}

void gencfc1()
{
#ifdef INTERPRET_CFC1
    gencallinterp((uintptr_t)CFC1, 0);
#else
    gencheck_cop1_unusable();
    if (g_recomp.dst->f.r.nrd == 31)
        mov_eax_memoffs32((uintptr_t *)&g_r4300.FCR31);
    else
        mov_eax_memoffs32((uintptr_t *)&g_r4300.FCR0);
    mov_memoffs32_eax((uint32_t *)g_recomp.dst->f.r.rt);
    sar_reg32_imm8(EAX, 31);
    mov_memoffs32_eax(((uint32_t *)g_recomp.dst->f.r.rt) + 1);
#endif
}

void genmtc1()
{
#ifdef INTERPRET_MTC1
    gencallinterp((uintptr_t)MTC1, 0);
#else
    gencheck_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg64_m64(EBX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.r.nrd])); // 64-bit: float* pointer
    mov_preg32_reg32(EBX, EAX);
#endif
}

void gendmtc1()
{
#ifdef INTERPRET_DMTC1
    gencallinterp((uintptr_t)DMTC1, 0);
#else
    gencheck_cop1_unusable();
    mov_eax_memoffs32((uint32_t *)g_recomp.dst->f.r.rt);
    mov_reg32_m32(EBX, ((uint32_t *)g_recomp.dst->f.r.rt) + 1);
    mov_reg64_m64(EDX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.r.nrd])); // 64-bit: double* pointer
    mov_preg32_reg32(EDX, EAX);
    mov_preg32pimm32_reg32(EDX, 4, EBX);
#endif
}

void genctc1()
{
#ifdef INTERPRET_CTC1
    gencallinterp((uintptr_t)CTC1, 0);
#else
    gencheck_cop1_unusable();

    if (g_recomp.dst->f.r.nrd != 31) return;
    // FCR31 = (int32)reg[rt]  (rrt32 = low 32 bits of the source register)
    mov_reg64_m64(EAX, (void *)g_recomp.dst->f.r.rt); // RAX = reg[rt]; EAX = low 32 = rrt32
    mov_m32_reg32((void *)&g_r4300.FCR31, EAX);       // FCR31 = EAX
    and_eax_imm32(3);                                 // EAX = FCR31 & 3 = N64 rounding mode

    // Keep the interpreter's rounding mode in sync (interpreter/savestate paths).
    // MUP_ROUND_* are the impl-defined FE_* values, so a table is needed rather than
    // arithmetic. The and above clamps EAX to 0..3 (zero-extending it into RAX), so the
    // table covers every case and no bounds check is needed.
    mov_reg64_imm64(EBX, (uintptr_t)g_n64_rounding_modes);
    mov_reg32_preg32x4preg32(ECX, EAX, EBX); // ecx = g_n64_rounding_modes[mode]
    mov_m32_reg32((void *)&g_r4300.rounding_mode, ECX);

    // Set MXCSR rounding (bits 13-14) from the N64 mode in EAX (analogue of x86's fldcw):
    // N64 {0=near,1=zero,2=+inf,3=-inf} -> MXCSR RC {0=near,3=zero,2=+inf,1=-inf} = (4-m)&3.
    mov_reg32_imm32(EBX, 4);
    sub_reg32_reg32(EBX, EAX); // ebx = 4 - mode
    and_reg32_imm32(EBX, 3);   // ebx = (4 - mode) & 3 = MXCSR RC value
    shl_reg32_imm8(EBX, 13);   // ebx = RC bits in place (bits 13-14)
    stmxcsr_m32(&g_scratch_mxcsr);
    and_m32_imm32(&g_scratch_mxcsr, ~0x6000u); // clear the RC field
    or_m32_reg32(&g_scratch_mxcsr, EBX);       // set the new RC
    ldmxcsr_m32(&g_scratch_mxcsr);
#endif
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

// --- SSE single-precision compares (C.cond.S), non-signaling family ---
// ucomiss sets: unordered => PF=1 (ZF=CF=1); ordered less => CF=1; equal => ZF=1.
static void gen_cmp_load_s()
{
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    movss_xmm_preg64(0, EAX); // xmm0 = fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]));
    movss_xmm_preg64(1, EAX); // xmm1 = ft
    ucomiss_xmm_xmm(0, 1);
}
// C = 1 when `jset` is taken (UN=jp, UEQ=je, ULT=jb, ULE=jbe). Assumes cop1 check already emitted.
static void ccond_setjump_body_s(void (*jset)(unsigned char))
{
    gen_cmp_load_s();
    jset(0);
    int32_t js = g_dynarec.assembler.code_length - 1;
    gen_fcr31_clear_c();
    jmp_imm_short(0);
    int32_t jd = g_dynarec.assembler.code_length - 1;
    rj_patch(js);
    gen_fcr31_set_c();
    rj_patch(jd);
}
// C = 0 when jp (unordered) or `jclear2`; else C = 1 (EQ=jne, OLT=jae, OLE=ja). Assumes cop1 check emitted.
static void ccond_clearjump_body_s(void (*jclear2)(unsigned char))
{
    gen_cmp_load_s();
    jp_rj(0);
    int32_t jc1 = g_dynarec.assembler.code_length - 1;
    jclear2(0);
    int32_t jc2 = g_dynarec.assembler.code_length - 1;
    gen_fcr31_set_c();
    jmp_imm_short(0);
    int32_t jd = g_dynarec.assembler.code_length - 1;
    rj_patch(jc1);
    rj_patch(jc2);
    gen_fcr31_clear_c();
    rj_patch(jd);
}
// Signaling family: raise fail_float_input on NaN. Only emitted when float_exception_emulation
// is on (matches the interpreter, which now gates the same fail on that toggle).
static void ccond_signaling_nan_s()
{
    gen_cmp_load_s();
    jp_rj(0);
    int32_t jf = g_dynarec.assembler.code_length - 1;
    jmp_imm_short(0);
    int32_t jsk = g_dynarec.assembler.code_length - 1;
    rj_patch(jf);
    gencallinterp((uintptr_t)fail_float_input, 0); // returning call
    rj_patch(jsk);
}
static void gen_ccond_setjump_s(void (*jset)(unsigned char))
{
    gencheck_cop1_unusable();
    ccond_setjump_body_s(jset);
}
static void gen_ccond_clearjump_s(void (*jclear2)(unsigned char))
{
    gencheck_cop1_unusable();
    ccond_clearjump_body_s(jclear2);
}
// Signaling ordered compares (LT/NGE=jae, LE/NGT=ja, SEQ/NGL=jne): NaN fail (toggle-gated) + ordered predicate.
static void gen_ccond_sig_clearjump_s(void (*jclear2)(unsigned char))
{
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation) ccond_signaling_nan_s();
    ccond_clearjump_body_s(jclear2);
}
// Signaling SF/NGLE: NaN fail (toggle-gated) + always clear.
static void gen_ccond_sig_clear_s()
{
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation) ccond_signaling_nan_s();
    gen_fcr31_clear_c();
}

static void gen_binary_s(void (*op_xmm)(int32_t, int32_t), void (*op_mem)(int32_t, int32_t))
{
    gencheck_cop1_unusable();
    genload_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs], 0);
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft], 1);
        op_xmm(0, 1);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.ft]);
        op_mem(0, EAX);
    }
    genstore_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd], 0);
}

void genadd_s()
{
#ifdef INTERPRET_ADD_S
    gencallinterp((uintptr_t)ADD_S, 0);
#else
    gen_binary_s(addss_xmm_xmm, addss_xmm_preg64);
#endif
}

void gensub_s()
{
#ifdef INTERPRET_SUB_S
    gencallinterp((uintptr_t)SUB_S, 0);
#else
    gen_binary_s(subss_xmm_xmm, subss_xmm_preg64);
#endif
}

void genmul_s()
{
#ifdef INTERPRET_MUL_S
    gencallinterp((uintptr_t)MUL_S, 0);
#else
    gen_binary_s(mulss_xmm_xmm, mulss_xmm_preg64);
#endif
}

void gendiv_s()
{
#ifdef INTERPRET_DIV_S
    gencallinterp((uintptr_t)DIV_S, 0);
#else
    gen_binary_s(divss_xmm_xmm, divss_xmm_preg64);
#endif
}

void gensqrt_s()
{
#ifdef INTERPRET_SQRT_S
    gencallinterp((uintptr_t)SQRT_S, 0);
#else
    // sqrt in DOUBLE then narrow: interpreter does (float)sqrt((double)fs), not sqrtf.
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs], 0);
        cvtss2sd_xmm_xmm(0, 0);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]);
        cvtss2sd_xmm_preg64(0, EAX);
    }
    sqrtsd_xmm_xmm(0, 0);   // xmm0 = sqrt(xmm0)
    cvtsd2ss_xmm_xmm(0, 0); // xmm0 = (float)xmm0
    genstore_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd], 0);
#endif
}

void genabs_s()
{
#ifdef INTERPRET_ABS_S
    gencallinterp((uintptr_t)ABS_S, 0);
#else
    gencheck_cop1_unusable();
    gen_sign_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs], &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd], false);
#endif
}

void genmov_s()
{
#ifdef INTERPRET_MOV_S
    gencallinterp((uintptr_t)MOV_S, 0);
#else
    // Raw 32-bit copy (no check). 64-bit pointer loads (the old mov_eax_memoffs32
    // truncated the FPR pointer on x64).
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    mov_reg32_preg32(EBX, EAX);
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg32_reg32(EAX, EBX);
#endif
}

void genneg_s()
{
#ifdef INTERPRET_NEG_S
    gencallinterp((uintptr_t)NEG_S, 0);
#else
    gencheck_cop1_unusable();
    gen_sign_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs], &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd], true);
#endif
}

void genround_l_s()
{
#ifdef INTERPRET_ROUND_L_S
    gencallinterp((uintptr_t)ROUND_L_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(ROUND_L_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x0000); // nearest
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg64_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg64(EAX, EBX);
#endif
}

void gentrunc_l_s()
{
#ifdef INTERPRET_TRUNC_L_S
    gencallinterp((uintptr_t)TRUNC_L_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(TRUNC_L_S);
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvttss2si_reg64_preg64(EBX, EAX); // rbx = (int64)trunc(fs)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg64(EAX, EBX); // fd = rbx
#endif
}

void genceil_l_s()
{
#ifdef INTERPRET_CEIL_L_S
    gencallinterp((uintptr_t)CEIL_L_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(CEIL_L_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x4000); // up (+inf)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg64_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg64(EAX, EBX);
#endif
}

void genfloor_l_s()
{
#ifdef INTERPRET_FLOOR_L_S
    gencallinterp((uintptr_t)FLOOR_L_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(FLOOR_L_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x2000); // down (-inf)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg64_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg64(EAX, EBX);
#endif
}

void genround_w_s()
{
#ifdef INTERPRET_ROUND_W_S
    gencallinterp((uintptr_t)ROUND_W_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(ROUND_W_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x0000); // nearest
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg32_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg32(EAX, EBX);
#endif
}

void gentrunc_w_s()
{
#ifdef INTERPRET_TRUNC_W_S
    gencallinterp((uintptr_t)TRUNC_W_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(TRUNC_W_S);
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvttss2si_reg32_preg64(EBX, EAX); // ebx = (int32)trunc(fs)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg32(EAX, EBX); // fd = ebx
#endif
}

void genceil_w_s()
{
#ifdef INTERPRET_CEIL_W_S
    gencallinterp((uintptr_t)CEIL_W_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(CEIL_W_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x4000); // up (+inf)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg32_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg32(EAX, EBX);
#endif
}

void genfloor_w_s()
{
#ifdef INTERPRET_FLOOR_W_S
    gencallinterp((uintptr_t)FLOOR_W_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(FLOOR_W_S);
    gencheck_cop1_unusable();
    gen_mxcsr_set_round(0x2000); // down (-inf)
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg32_preg64(EBX, EAX);
    gen_mxcsr_restore();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg32(EAX, EBX);
#endif
}

void gencvt_d_s()
{
#ifdef INTERPRET_CVT_D_S
    gencallinterp((uintptr_t)CVT_D_S, 0);
#else
    // float -> double widening (cvtss2sd). No output check (widening is exact).
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs], 0);
        cvtss2sd_xmm_xmm(0, 0);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]);
        cvtss2sd_xmm_preg64(0, EAX);
    }
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    movsd_preg64_xmm(EAX, 0);
#endif
}

void gencvt_w_s()
{
#ifdef INTERPRET_CVT_W_S
    gencallinterp((uintptr_t)CVT_W_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(CVT_W_S);
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg32_preg64(EBX, EAX); // ebx = (int32)round(fs) per MXCSR
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg32(EAX, EBX); // fd = ebx
#endif
}

void gencvt_l_s()
{
#ifdef INTERPRET_CVT_L_S
    gencallinterp((uintptr_t)CVT_L_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(CVT_L_S);
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtss2si_reg64_preg64(EBX, EAX); // rbx = (int64)round(fs) per MXCSR
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg64_reg64(EAX, EBX); // fd = rbx
#endif
}

void genc_f_s()
{
#ifdef INTERPRET_C_F_S
    gencallinterp((uintptr_t)C_F_S, 0);
#else
    gencheck_cop1_unusable();
    and_m32_imm32((void *)&g_r4300.FCR31, ~0x800000);
#endif
}

void genc_un_s()
{
#ifdef INTERPRET_C_UN_S
    gencallinterp((uintptr_t)C_UN_S, 0);
#else
    gen_ccond_setjump_s(jp_rj); // C = unordered
#endif
}

void genc_eq_s()
{
#ifdef INTERPRET_C_EQ_S
    gencallinterp((uintptr_t)C_EQ_S, 0);
#else
    gen_ccond_clearjump_s(jne_rj); // C = ordered && equal (always NaN-accurate, matches interpreter)
#endif
}

void genc_ueq_s()
{
#ifdef INTERPRET_C_UEQ_S
    gencallinterp((uintptr_t)C_UEQ_S, 0);
#else
    gen_ccond_setjump_s(je_rj); // C = unordered || equal
#endif
}

void genc_olt_s()
{
#ifdef INTERPRET_C_OLT_S
    gencallinterp((uintptr_t)C_OLT_S, 0);
#else
    gen_ccond_clearjump_s(jae_rj); // C = ordered && less
#endif
}

void genc_ult_s()
{
#ifdef INTERPRET_C_ULT_S
    gencallinterp((uintptr_t)C_ULT_S, 0);
#else
    gen_ccond_setjump_s(jb_rj); // C = unordered || less
#endif
}

void genc_ole_s()
{
#ifdef INTERPRET_C_OLE_S
    gencallinterp((uintptr_t)C_OLE_S, 0);
#else
    gen_ccond_clearjump_s(ja_rj); // C = ordered && (less or equal)
#endif
}

void genc_ule_s()
{
#ifdef INTERPRET_C_ULE_S
    gencallinterp((uintptr_t)C_ULE_S, 0);
#else
    gen_ccond_setjump_s(jbe_rj); // C = unordered || (less or equal)
#endif
}

void genc_sf_s()
{
#ifdef INTERPRET_C_SF_S
    gencallinterp((uintptr_t)C_SF_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_SF_S);
    gen_ccond_sig_clear_s(); // C = 0 (signaling false)
#endif
}

void genc_ngle_s()
{
#ifdef INTERPRET_C_NGLE_S
    gencallinterp((uintptr_t)C_NGLE_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGLE_S);
    gen_ccond_sig_clear_s(); // interpreter clears unconditionally (C = 0)
#endif
}

void genc_seq_s()
{
#ifdef INTERPRET_C_SEQ_S
    gencallinterp((uintptr_t)C_SEQ_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_SEQ_S);
    gen_ccond_sig_clearjump_s(jne_rj); // ordered equal
#endif
}

void genc_ngl_s()
{
#ifdef INTERPRET_C_NGL_S
    gencallinterp((uintptr_t)C_NGL_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGL_S);
    gen_ccond_sig_clearjump_s(jne_rj); // interpreter: ordered equal (same as SEQ)
#endif
}

void genc_lt_s()
{
#ifdef INTERPRET_C_LT_S
    gencallinterp((uintptr_t)C_LT_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_LT_S);
    gen_ccond_sig_clearjump_s(jae_rj); // ordered less
#endif
}

void genc_nge_s()
{
#ifdef INTERPRET_C_NGE_S
    gencallinterp((uintptr_t)C_NGE_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGE_S);
    gen_ccond_sig_clearjump_s(jae_rj); // interpreter: ordered less (same as LT)
#endif
}

void genc_le_s()
{
#ifdef INTERPRET_C_LE_S
    gencallinterp((uintptr_t)C_LE_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_LE_S);
    gen_ccond_sig_clearjump_s(ja_rj); // ordered less-or-equal
#endif
}

void genc_ngt_s()
{
#ifdef INTERPRET_C_NGT_S
    gencallinterp((uintptr_t)C_NGT_S, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGT_S);
    gen_ccond_sig_clearjump_s(ja_rj); // interpreter: ordered less-or-equal (same as LE)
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

// --- SSE double-precision compares (C.cond.D), non-signaling family ---
static void gen_cmp_load_d()
{
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    movsd_xmm_preg64(0, EAX); // xmm0 = fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]));
    movsd_xmm_preg64(1, EAX); // xmm1 = ft
    ucomisd_xmm_xmm(0, 1);
}
static void ccond_setjump_body_d(void (*jset)(unsigned char))
{
    gen_cmp_load_d();
    jset(0);
    int32_t js = g_dynarec.assembler.code_length - 1;
    gen_fcr31_clear_c();
    jmp_imm_short(0);
    int32_t jd = g_dynarec.assembler.code_length - 1;
    rj_patch(js);
    gen_fcr31_set_c();
    rj_patch(jd);
}
static void ccond_clearjump_body_d(void (*jclear2)(unsigned char))
{
    gen_cmp_load_d();
    jp_rj(0);
    int32_t jc1 = g_dynarec.assembler.code_length - 1;
    jclear2(0);
    int32_t jc2 = g_dynarec.assembler.code_length - 1;
    gen_fcr31_set_c();
    jmp_imm_short(0);
    int32_t jd = g_dynarec.assembler.code_length - 1;
    rj_patch(jc1);
    rj_patch(jc2);
    gen_fcr31_clear_c();
    rj_patch(jd);
}
static void ccond_signaling_nan_d()
{
    gen_cmp_load_d();
    jp_rj(0);
    int32_t jf = g_dynarec.assembler.code_length - 1;
    jmp_imm_short(0);
    int32_t jsk = g_dynarec.assembler.code_length - 1;
    rj_patch(jf);
    gencallinterp((uintptr_t)fail_float_input, 0);
    rj_patch(jsk);
}
static void gen_ccond_setjump_d(void (*jset)(unsigned char))
{
    gencheck_cop1_unusable();
    ccond_setjump_body_d(jset);
}
static void gen_ccond_clearjump_d(void (*jclear2)(unsigned char))
{
    gencheck_cop1_unusable();
    ccond_clearjump_body_d(jclear2);
}
static void gen_ccond_sig_clearjump_d(void (*jclear2)(unsigned char))
{
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation) ccond_signaling_nan_d();
    ccond_clearjump_body_d(jclear2);
}
static void gen_ccond_sig_clear_d()
{
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation) ccond_signaling_nan_d();
    gen_fcr31_clear_c();
}

static void gen_binary_d(void (*op_xmm)(int32_t, int32_t), void (*op_mem)(int32_t, int32_t))
{
    gencheck_cop1_unusable();
    genload_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], 0);
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft], 1);
        op_xmm(0, 1);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.ft]);
        op_mem(0, EAX);
    }
    genstore_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd], 0);
}

void genadd_d()
{
#ifdef INTERPRET_ADD_D
    gencallinterp((uintptr_t)ADD_D, 0);
#else
    gen_binary_d(addsd_xmm_xmm, addsd_xmm_preg64);
#endif
}

void gensub_d()
{
#ifdef INTERPRET_SUB_D
    gencallinterp((uintptr_t)SUB_D, 0);
#else
    gen_binary_d(subsd_xmm_xmm, subsd_xmm_preg64);
#endif
}

void genmul_d()
{
#ifdef INTERPRET_MUL_D
    gencallinterp((uintptr_t)MUL_D, 0);
#else
    gen_binary_d(mulsd_xmm_xmm, mulsd_xmm_preg64);
#endif
}

void gendiv_d()
{
#ifdef INTERPRET_DIV_D
    gencallinterp((uintptr_t)DIV_D, 0);
#else
    gen_binary_d(divsd_xmm_xmm, divsd_xmm_preg64);
#endif
}

void gensqrt_d()
{
#ifdef INTERPRET_SQRT_D
    gencallinterp((uintptr_t)SQRT_D, 0);
#else
    // sqrt(double) is unambiguously double precision -> sqrtsd (bit-exact).
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], 0);
        sqrtsd_xmm_xmm(0, 0);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]);
        sqrtsd_xmm_preg64(0, EAX);
    }
    genstore_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd], 0);
#endif
}

void genabs_d()
{
#ifdef INTERPRET_ABS_D
    gencallinterp((uintptr_t)ABS_D, 0);
#else
    gencheck_cop1_unusable();
    gen_sign_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd], false);
#endif
}

void genmov_d()
{
#ifdef INTERPRET_MOV_D
    gencallinterp((uintptr_t)MOV_D, 0);
#else
    // Raw 64-bit copy (two dwords), no check. 64-bit pointer loads.
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    mov_reg32_preg32(EBX, EAX);
    mov_reg32_preg32pimm32(ECX, EAX, 4);
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    mov_preg32_reg32(EAX, EBX);
    mov_preg32pimm32_reg32(EAX, 4, ECX);
#endif
}

void genneg_d()
{
#ifdef INTERPRET_NEG_D
    gencallinterp((uintptr_t)NEG_D, 0);
#else
    gencheck_cop1_unusable();
    gen_sign_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd], true);
#endif
}

static void gen_convert_d_to_int(void (*convert_xmm)(int32_t, int32_t), void (*convert_mem)(int32_t, int32_t),
    bool word, std::optional<uint32_t> rounding = std::nullopt)
{
    gencheck_cop1_unusable();
    const bool checked = g_core->cfg->float_exception_emulation;
    if (checked) genload_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], 0);
    if (rounding) gen_mxcsr_set_round(*rounding);

    // COMPAT: Native .D-to-integer conversions keep SSE's indefinite value on overflow,
    // even with float exception emulation enabled.
    if (checked)
    {
        convert_xmm(EBX, 0);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]);
        convert_mem(EBX, EAX);
    }

    if (rounding) gen_mxcsr_restore();
    if (word)
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]);
        mov_preg64_reg32(EAX, EBX);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]);
        mov_preg64_reg64(EAX, EBX);
    }
}

void genround_l_d()
{
#ifdef INTERPRET_ROUND_L_D
    gencallinterp((uintptr_t)ROUND_L_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg64_xmm, cvtsd2si_reg64_preg64, false, 0x0000);
#endif
}

void gentrunc_l_d()
{
#ifdef INTERPRET_TRUNC_L_D
    gencallinterp((uintptr_t)TRUNC_L_D, 0);
#else
    gen_convert_d_to_int(cvttsd2si_reg64_xmm, cvttsd2si_reg64_preg64, false);
#endif
}

void genceil_l_d()
{
#ifdef INTERPRET_CEIL_L_D
    gencallinterp((uintptr_t)CEIL_L_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg64_xmm, cvtsd2si_reg64_preg64, false, 0x4000);
#endif
}

void genfloor_l_d()
{
#ifdef INTERPRET_FLOOR_L_D
    gencallinterp((uintptr_t)FLOOR_L_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg64_xmm, cvtsd2si_reg64_preg64, false, 0x2000);
#endif
}

void genround_w_d()
{
#ifdef INTERPRET_ROUND_W_D
    gencallinterp((uintptr_t)ROUND_W_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg32_xmm, cvtsd2si_reg32_preg64, true, 0x0000);
#endif
}

void gentrunc_w_d()
{
#ifdef INTERPRET_TRUNC_W_D
    gencallinterp((uintptr_t)TRUNC_W_D, 0);
#else
    gen_convert_d_to_int(cvttsd2si_reg32_xmm, cvttsd2si_reg32_preg64, true);
#endif
}

void genceil_w_d()
{
#ifdef INTERPRET_CEIL_W_D
    gencallinterp((uintptr_t)CEIL_W_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg32_xmm, cvtsd2si_reg32_preg64, true, 0x4000);
#endif
}

void genfloor_w_d()
{
#ifdef INTERPRET_FLOOR_W_D
    gencallinterp((uintptr_t)FLOOR_W_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg32_xmm, cvtsd2si_reg32_preg64, true, 0x2000);
#endif
}

void gencvt_s_d()
{
#ifdef INTERPRET_CVT_S_D
    gencallinterp((uintptr_t)CVT_S_D, 0);
#else
    // WiiVC emulation forces truncation for this narrowing; keep that case interpreted.
    if (g_core->cfg->wii_vc_emulation)
    {
        gencallinterp((uintptr_t)CVT_S_D, 0);
        return;
    }
    // double -> float narrowing (cvtsd2ss, rounds per MXCSR = the game's FCR31 mode).
    gencheck_cop1_unusable();
    if (g_core->cfg->float_exception_emulation)
    {
        genload_checked_d(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs], 0);
        cvtsd2ss_xmm_xmm(0, 0);
    }
    else
    {
        mov_reg64_m64(EAX, &g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]);
        cvtsd2ss_xmm_preg64(0, EAX);
    }
    genstore_checked_s(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd], 0);
#endif
}

void gencvt_w_d()
{
#ifdef INTERPRET_CVT_W_D
    gencallinterp((uintptr_t)CVT_W_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg32_xmm, cvtsd2si_reg32_preg64, true);
#endif
}

void gencvt_l_d()
{
#ifdef INTERPRET_CVT_L_D
    gencallinterp((uintptr_t)CVT_L_D, 0);
#else
    gen_convert_d_to_int(cvtsd2si_reg64_xmm, cvtsd2si_reg64_preg64, false);
#endif
}

void genc_f_d()
{
#ifdef INTERPRET_C_F_D
    gencallinterp((uintptr_t)C_F_D, 0);
#else
    gencheck_cop1_unusable();
    and_m32_imm32((void *)&g_r4300.FCR31, ~0x800000);
#endif
}

void genc_un_d()
{
#ifdef INTERPRET_C_UN_D
    gencallinterp((uintptr_t)C_UN_D, 0);
#else
    gen_ccond_setjump_d(jp_rj); // C = unordered
#endif
}

void genc_eq_d()
{
#ifdef INTERPRET_C_EQ_D
    gencallinterp((uintptr_t)C_EQ_D, 0);
#else
    gen_ccond_clearjump_d(jne_rj); // C = ordered && equal
#endif
}

void genc_ueq_d()
{
#ifdef INTERPRET_C_UEQ_D
    gencallinterp((uintptr_t)C_UEQ_D, 0);
#else
    gen_ccond_setjump_d(je_rj); // C = unordered || equal
#endif
}

void genc_olt_d()
{
#ifdef INTERPRET_C_OLT_D
    gencallinterp((uintptr_t)C_OLT_D, 0);
#else
    gen_ccond_clearjump_d(jae_rj); // C = ordered && less
#endif
}

void genc_ult_d()
{
#ifdef INTERPRET_C_ULT_D
    gencallinterp((uintptr_t)C_ULT_D, 0);
#else
    gen_ccond_setjump_d(jb_rj); // C = unordered || less
#endif
}

void genc_ole_d()
{
#ifdef INTERPRET_C_OLE_D
    gencallinterp((uintptr_t)C_OLE_D, 0);
#else
    gen_ccond_clearjump_d(ja_rj); // C = ordered && (less or equal)
#endif
}

void genc_ule_d()
{
#ifdef INTERPRET_C_ULE_D
    gencallinterp((uintptr_t)C_ULE_D, 0);
#else
    gen_ccond_setjump_d(jbe_rj); // C = unordered || (less or equal)
#endif
}

void genc_sf_d()
{
#ifdef INTERPRET_C_SF_D
    gencallinterp((uintptr_t)C_SF_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_SF_D);
    gen_ccond_sig_clear_d(); // C = 0 (signaling false)
#endif
}

void genc_ngle_d()
{
#ifdef INTERPRET_C_NGLE_D
    gencallinterp((uintptr_t)C_NGLE_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGLE_D);
    gen_ccond_sig_clear_d(); // interpreter clears unconditionally (C = 0)
#endif
}

void genc_seq_d()
{
#ifdef INTERPRET_C_SEQ_D
    gencallinterp((uintptr_t)C_SEQ_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_SEQ_D);
    gen_ccond_sig_clearjump_d(jne_rj); // ordered equal
#endif
}

void genc_ngl_d()
{
#ifdef INTERPRET_C_NGL_D
    gencallinterp((uintptr_t)C_NGL_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGL_D);
    gen_ccond_sig_clearjump_d(jne_rj); // interpreter: ordered equal (same as SEQ)
#endif
}

void genc_lt_d()
{
#ifdef INTERPRET_C_LT_D
    gencallinterp((uintptr_t)C_LT_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_LT_D);
    gen_ccond_sig_clearjump_d(jae_rj); // ordered less
#endif
}

void genc_nge_d()
{
#ifdef INTERPRET_C_NGE_D
    gencallinterp((uintptr_t)C_NGE_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGE_D);
    gen_ccond_sig_clearjump_d(jae_rj); // interpreter: ordered less (same as LT)
#endif
}

void genc_le_d()
{
#ifdef INTERPRET_C_LE_D
    gencallinterp((uintptr_t)C_LE_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_LE_D);
    gen_ccond_sig_clearjump_d(ja_rj); // ordered less-or-equal
#endif
}

void genc_ngt_d()
{
#ifdef INTERPRET_C_NGT_D
    gencallinterp((uintptr_t)C_NGT_D, 0);
#else
    GEN_FALLBACK_IF_FLOAT_EXC(C_NGT_D);
    gen_ccond_sig_clearjump_d(ja_rj); // interpreter: ordered less-or-equal (same as LE)
#endif
}

// Word conversions

// int->float converts ported to native SSE (cvtsi2ss / cvtsi2sd).
// #define INTERPRET_CVT_S_W
// #define INTERPRET_CVT_D_W

void gencvt_s_w()
{
#ifdef INTERPRET_CVT_S_W
    gencallinterp((uintptr_t)CVT_S_W, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtsi2ss_xmm_preg64(0, EAX); // xmm0 = (float)(int32)fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    movss_preg64_xmm(EAX, 0); // fd = xmm0
#endif
}

void gencvt_d_w()
{
#ifdef INTERPRET_CVT_D_W
    gencallinterp((uintptr_t)CVT_D_W, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fs]));
    cvtsi2sd_xmm_preg64(0, EAX); // xmm0 = (double)(int32)fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    movsd_preg64_xmm(EAX, 0); // fd = xmm0
#endif
}

// Long conversions

// int64->float converts ported to native SSE (cvtsi2ss / cvtsi2sd, 64-bit source).
// #define INTERPRET_CVT_S_L
// #define INTERPRET_CVT_D_L

void gencvt_s_l()
{
#ifdef INTERPRET_CVT_S_L
    gencallinterp((uintptr_t)CVT_S_L, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    cvtsi2ssq_xmm_preg64(0, EAX); // xmm0 = (float)(int64)fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_simple[g_recomp.dst->f.cf.fd]));
    movss_preg64_xmm(EAX, 0); // fd = xmm0
#endif
}

void gencvt_d_l()
{
#ifdef INTERPRET_CVT_D_L
    gencallinterp((uintptr_t)CVT_D_L, 0);
#else
    gencheck_cop1_unusable();
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fs]));
    cvtsi2sdq_xmm_preg64(0, EAX); // xmm0 = (double)(int64)fs
    mov_reg64_m64(EAX, (void *)(&g_r4300.reg_cop1_double[g_recomp.dst->f.cf.fd]));
    movsd_preg64_xmm(EAX, 0); // fd = xmm0
#endif
}

#undef GEN_FALLBACK_IF_FLOAT_EXC
