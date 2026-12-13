/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

// fpr_slot points to a runtime FPR pointer. Values use xmm0 or xmm1. The checks use xmm2/xmm3
// and RAX/RBX as scratch. Callers load all operands before writing any result to an FPR slot.
// COMPAT: Use the existing runtime slot mapping, including its legacy FR=0 odd double slots.
void genload_checked_s(void *fpr_slot, int32_t xmm);
void genstore_checked_s(void *fpr_slot, int32_t xmm);
void genload_checked_d(void *fpr_slot, int32_t xmm);
void genstore_checked_d(void *fpr_slot, int32_t xmm);
void gen_sign_s(void *fs, void *fd, bool negate);
void gen_sign_d(void *fs, void *fd, bool negate);

// ROUND/CEIL/FLOOR SSE rounding-mode swap (MXCSR). rc_bits: nearest=0, floor=0x2000, ceil=0x4000.
void gen_mxcsr_set_round(uint32_t rc_bits);
void gen_mxcsr_restore();

// Scratch words the generated code stmxcsr/ldmxcsr through when it swaps the SSE rounding
// mode, mirroring the interpreter's fesetround(mode)/set_rounding() around a convert.
// They are written by emitted code only, hence the fixed addresses baked into it.
extern uint32_t g_saved_mxcsr, g_scratch_mxcsr;

// Rounding modes indexed by the N64 mode in FCR31[1:0]; used by genctc1 to keep the
// interpreter's `rounding_mode` global in sync with what CTC1 just wrote to FCR31.
extern const int32_t g_n64_rounding_modes[4];

#define GEN_FALLBACK_IF_FLOAT_EXC(op)                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        if (g_core->cfg->float_exception_emulation)                                                                    \
        {                                                                                                              \
            gencallinterp((uintptr_t)(op), 0);                                                                         \
            return;                                                                                                    \
        }                                                                                                              \
    } while (0)
