/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "R4300/Macros.hpp"
#include "R4300/Recomp.hpp"
#include <Core.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Recomph.hpp>
#include <R4300/x86_64/Assemble.hpp>
#include <R4300/x86_64/Gcop1Helpers.hpp>
#include <cstdint>
#include <type_traits>

uint32_t g_saved_mxcsr = 0, g_scratch_mxcsr = 0;

const int32_t g_n64_rounding_modes[4] = {MUP_ROUND_NEAREST, MUP_ROUND_TRUNC, MUP_ROUND_CEIL, MUP_ROUND_FLOOR};

template <void (*fail)()> static void emit_float_exception_stub(const precomp_block &block)
{
    mov_block_instr_pointer(EDX, block);
    mov_m64_reg64(&PC, EDX);
    mov_reg64_imm64(EAX, reinterpret_cast<uintptr_t>(fail));
    call_reg64(EAX);
    // COMPAT: Trap if exception dispatch returns to the faulting JIT instruction.
    ud2();
}

template <void (*fail)()> static void gen_float_exception(X64BlockStub stub)
{
    mov_reg32_imm32(EAX, block_instr_offset(dst));
    jump_block_stub(stub, emit_float_exception_stub<fail>);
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
    const auto normal = code_length - 1;

    xorps_xmm_xmm(3, 3);
    compare_fp<Float>(2, 3);
    jp_rj(0); // NaN.
    const auto nan = code_length - 1;
    je_rj(0); // Either sign of zero.
    const auto zero = code_length - 1;

    rj_patch(nan); // Denormals fall through here too.
    gen_float_exception<fail_float_input>(X64BlockStub::FloatInput);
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
    const auto normal = code_length - 1;
    jp_rj(0); // NaN.
    const auto nan = code_length - 1;

    const void *mask = single<Float> ? (const void *)&sse_sign_mask_s : (const void *)&sse_sign_mask_d;
    movaps_xmm_xmm(2, xmm);
    andps_xmm_m128(2, mask); // Flush denormals to zero and keep the sign bit.
    store_fp<Float>(EAX, 2);
    jmp_imm_short(0);
    const auto flushed = code_length - 1;

    rj_patch(nan);
    gen_float_exception<fail_float_output>(X64BlockStub::FloatOutput);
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

void genload_checked_s(void *fpr_slot, int32_t xmm)
{
    genload_checked<float>(fpr_slot, xmm);
}

void genstore_checked_s(void *fpr_slot, int32_t xmm)
{
    genstore_checked<float>(fpr_slot, xmm);
}

void genload_checked_d(void *fpr_slot, int32_t xmm)
{
    genload_checked<double>(fpr_slot, xmm);
}

void genstore_checked_d(void *fpr_slot, int32_t xmm)
{
    genstore_checked<double>(fpr_slot, xmm);
}

void gen_sign_s(void *fs, void *fd, bool negate)
{
    gen_sign<float>(fs, fd, negate);
}

void gen_sign_d(void *fs, void *fd, bool negate)
{
    gen_sign<double>(fs, fd, negate);
}

// ROUND/CEIL/FLOOR: temporarily force the SSE rounding mode (MXCSR RC bits 13-14), then a
// cvt*2si converts with it -- the x64 mirror of the x86 fldcw+fistp path and of the
// interpreter's fesetround(mode)+_mm_cvt. rc_bits: nearest=0, floor(down)=0x2000, ceil(up)=0x4000.
// stmxcsr/ldmxcsr/and/or all clobber only r11 + memory, so EAX/EBX survive across a convert.
void gen_mxcsr_set_round(uint32_t rc_bits)
{
    stmxcsr_m32(&g_saved_mxcsr);               // save the current (FCR31) mode
    stmxcsr_m32(&g_scratch_mxcsr);             // working copy
    and_m32_imm32(&g_scratch_mxcsr, ~0x6000u); // clear the RC field
    if (rc_bits) or_m32_imm32(&g_scratch_mxcsr, rc_bits);
    ldmxcsr_m32(&g_scratch_mxcsr); // apply the fixed rounding mode
}
void gen_mxcsr_restore()
{
    // COMPAT: Restore the entire MXCSR, including the exception flags from before the conversion.
    ldmxcsr_m32(&g_saved_mxcsr);
}
