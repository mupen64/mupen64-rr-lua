/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/R4300.hpp>

#include <cstdint>

#ifdef _MSC_VER
#include <float.h>
#endif

#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#include <fenv.h>

#if _MSC_VER
#include <intrin.h>
#endif

#endif

#define sign_extended(a) a = (int64_t)((int32_t)a)
#define sign_extendedb(a) a = (int64_t)((char)a)
#define sign_extendedh(a) a = (int64_t)((int16_t)a)

#define core_rrt *g_r4300.PC->f.r.rt
#define core_rrd *g_r4300.PC->f.r.rd
#define core_rfs g_r4300.PC->f.r.nrd
#define core_rrs *g_r4300.PC->f.r.rs
#define core_rsa g_r4300.PC->f.r.sa
#define core_irt *g_r4300.PC->f.i.rt
#define core_ioffset g_r4300.PC->f.i.immediate
#define core_iimmediate g_r4300.PC->f.i.immediate
#define core_lsaddr (g_r4300.PC - 1)->f.i.immediate + (*(g_r4300.PC - 1)->f.i.rs)
#define core_lsrt *(g_r4300.PC - 1)->f.i.rt
#define core_irs *g_r4300.PC->f.i.rs
#define core_ibase *g_r4300.PC->f.i.rs
#define core_jinst_index g_r4300.PC->f.j.inst_index
#define core_lfbase g_r4300.PC->f.lf.base
#define core_lfft g_r4300.PC->f.lf.ft
#define core_lfoffset g_r4300.PC->f.lf.offset
#define core_lslfaddr (g_r4300.PC - 1)->f.lf.offset + g_r4300.reg[(g_r4300.PC - 1)->f.lf.base]
#define core_lslfft (g_r4300.PC - 1)->f.lf.ft
#define core_cfft g_r4300.PC->f.cf.ft
#define core_cffs g_r4300.PC->f.cf.fs
#define core_cffd g_r4300.PC->f.cf.fd

#define rrt32 *((int32_t *)g_r4300.PC->f.r.rt)
#define rrd32 *((int32_t *)g_r4300.PC->f.r.rd)
#define rrs32 *((int32_t *)g_r4300.PC->f.r.rs)
#define irs32 *((int32_t *)g_r4300.PC->f.i.rs)
#define irt32 *((int32_t *)g_r4300.PC->f.i.rt)

// cop0 macros
#define core_Index g_r4300.reg_cop0[0]
#define core_Random g_r4300.reg_cop0[1]
#define core_EntryLo0 g_r4300.reg_cop0[2]
#define core_EntryLo1 g_r4300.reg_cop0[3]
#define core_Context g_r4300.reg_cop0[4]
#define core_PageMask g_r4300.reg_cop0[5]
#define core_Wired g_r4300.reg_cop0[6]
#define core_BadVAddr g_r4300.reg_cop0[8]
#define core_Count g_r4300.reg_cop0[9]
#define core_EntryHi g_r4300.reg_cop0[10]
#define core_Compare g_r4300.reg_cop0[11]
#define core_Status g_r4300.reg_cop0[12]
#define core_Cause g_r4300.reg_cop0[13]
#define core_EPC g_r4300.reg_cop0[14]
#define core_PRevID g_r4300.reg_cop0[15]
#define core_Config_cop0 g_r4300.reg_cop0[16]
#define core_LLAddr g_r4300.reg_cop0[17]
#define core_WatchLo g_r4300.reg_cop0[18]
#define core_WatchHi g_r4300.reg_cop0[19]
#define core_XContext g_r4300.reg_cop0[20]
#define core_PErr g_r4300.reg_cop0[26]
#define core_CacheErr g_r4300.reg_cop0[27]
#define core_TagLo g_r4300.reg_cop0[28]
#define core_TagHi g_r4300.reg_cop0[29]
#define core_ErrorEPC g_r4300.reg_cop0[30]

constexpr uint32_t cop1_usable_mask = 1u << 29;

inline int32_t check_cop1_unusable()
{
    if (core_Status & cop1_usable_mask) [[likely]]
        return 0;
    raise_cop1_unusable();
    return 1;
}

#if defined(_M_X64) || defined(__x86_64__)
// A full page starts with 1024 five-byte calls and a shared footer.
#define CODE_BLOCK_SIZE 8192
#else
#define CODE_BLOCK_SIZE 81920
#endif
#define JUMP_TABLE_SIZE 1000

#if defined(_M_X64) || defined(__x86_64__)

#define MUP_ROUND_TRUNC FE_TOWARDZERO
#define MUP_ROUND_NEAREST FE_TONEAREST
#define MUP_ROUND_CEIL FE_UPWARD
#define MUP_ROUND_FLOOR FE_DOWNWARD

#define set_rounding() fesetround(g_r4300.rounding_mode)
#define set_trunc() fesetround(FE_TOWARDZERO)
#define set_round_to_nearest() fesetround(FE_TONEAREST)
#define set_ceil() fesetround(FE_UPWARD)
#define set_floor() fesetround(FE_DOWNWARD)

#define clear_x87_exceptions() feclearexcept(FE_ALL_EXCEPT)

// #define read_x87_status_word() fegetexceptflag()

inline int64_t convert_float_to_int64(float f)
{
    return _mm_cvtss_si64(_mm_set_ss(f));
}

inline int32_t convert_float_to_int32(float f)
{
    return _mm_cvtss_si32(_mm_set_ss(f));
}

inline int64_t convert_double_to_int64(double d)
{
    return _mm_cvtsd_si64(_mm_set_sd(d));
}

inline int32_t convert_double_to_int32(double d)
{
    return _mm_cvtsd_si32(_mm_set_sd(d));
}

inline uint16_t read_x87_status_word()
{
    return _mm_getcsr() & 0x3F;
}

#define FLOAT_CONVERT_L_S(s, d) (*(int64_t *)(d) = convert_float_to_int64(*(float *)(s)))
#define FLOAT_CONVERT_W_S(s, d) (*(int32_t *)(d) = convert_float_to_int32(*(float *)(s)))
#define FLOAT_CONVERT_L_D(s, d) (*(int64_t *)(d) = convert_double_to_int64(*(double *)(s)))
#define FLOAT_CONVERT_W_D(s, d) (*(int32_t *)(d) = convert_double_to_int32(*(double *)(s)))

#else

#define MUP_ROUND_TRUNC 0xE3F
#define MUP_ROUND_NEAREST 0x23F
#define MUP_ROUND_CEIL 0xA3F
#define MUP_ROUND_FLOOR 0x63F

#define set_rounding() __asm { fldcw g_r4300.rounding_mode }
#define set_trunc() __asm { fldcw g_r4300.trunc_mode }
#define set_round_to_nearest() __asm { fldcw g_r4300.round_mode }
#define set_ceil() __asm { fldcw g_r4300.ceil_mode }
#define set_floor() __asm { fldcw g_r4300.floor_mode }
#define clear_x87_exceptions() __asm { fclex }
// #define read_x87_status_word() __asm { fstsw x87_status_word }

inline uint16_t read_x87_status_word()
{
    return _status87() & 0x3F;
}

// asm converter that respects rounding modes
#define FLOAT_CONVERT(input_width, output_width)                                                                       \
    __asm { \
__asm mov eax, src \
__asm fld input_width ptr [eax] \
__asm mov eax, dest \
__asm fistp output_width ptr [eax] }

#define FLOAT_CONVERT_L_S(s, d)                                                                                        \
    {                                                                                                                  \
        float *src = s;                                                                                                \
        int64_t *dest = (int64_t *)d;                                                                                  \
        FLOAT_CONVERT(dword, qword);                                                                                   \
    }
#define FLOAT_CONVERT_W_S(s, d)                                                                                        \
    {                                                                                                                  \
        float *src = s;                                                                                                \
        int32_t *dest = (int32_t *)d;                                                                                  \
        FLOAT_CONVERT(dword, dword);                                                                                   \
    }
#define FLOAT_CONVERT_L_D(s, d)                                                                                        \
    {                                                                                                                  \
        double *src = s;                                                                                               \
        int64_t *dest = (int64_t *)d;                                                                                  \
        FLOAT_CONVERT(qword, dword);                                                                                   \
    }
#define FLOAT_CONVERT_W_D(s, d)                                                                                        \
    {                                                                                                                  \
        double *src = s;                                                                                               \
        int32_t *dest = (int32_t *)d;                                                                                  \
        FLOAT_CONVERT(qword, qword);                                                                                   \
    }

#endif
