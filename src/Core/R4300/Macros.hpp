/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/R4300.hpp>

#include <cstdint>
#include <cstring>
#include <type_traits>

#if defined(_M_X64) || defined(__x86_64__)
#include <cfenv>
#include <emmintrin.h>
#else
#include <float.h>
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
constexpr uint32_t fcr31_write_mask = 0x0183FFFFu;
constexpr uint32_t cop0_wired_write_mask = 0x0000003Fu;
constexpr uint32_t cop0_status_write_mask = 0xFF54FFFFu;
constexpr uint32_t cop0_status_preserve_mask = 0x00200000u; // TS is read-only (cleared only by reset)
constexpr uint32_t cop0_cause_write_mask = 0x00000300u;     // IP1:IP0 only
constexpr uint32_t cop0_config_write_mask = 0x0F00800Fu;    // EP, BE, CU, K0
constexpr uint32_t cop0_perr_write_mask = 0x000000FFu;

constexpr bool is_cop0_64bit_reg(uint32_t reg)
{
    return reg == 4 || reg == 8 || reg == 10 || reg == 14 || reg == 20 || reg == 30;
}

inline uint64_t cop0_get_64(uint32_t reg)
{
    return (static_cast<uint64_t>(g_r4300.reg_cop0_hi[reg]) << 32) | g_r4300.reg_cop0[reg];
}

inline void cop0_set_64(uint32_t reg, uint64_t value)
{
    g_r4300.reg_cop0[reg] = static_cast<uint32_t>(value);
    g_r4300.reg_cop0_hi[reg] = static_cast<uint32_t>(value >> 32);
}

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

constexpr int32_t MUP_ROUND_TRUNC = FE_TOWARDZERO;
constexpr int32_t MUP_ROUND_NEAREST = FE_TONEAREST;
constexpr int32_t MUP_ROUND_CEIL = FE_UPWARD;
constexpr int32_t MUP_ROUND_FLOOR = FE_DOWNWARD;

#else

// The 32-bit recompiler loads these words directly with FLDCW.
constexpr int32_t MUP_ROUND_TRUNC = 0xE3F;
constexpr int32_t MUP_ROUND_NEAREST = 0x23F;
constexpr int32_t MUP_ROUND_CEIL = 0xA3F;
constexpr int32_t MUP_ROUND_FLOOR = 0x63F;

#endif

inline void set_rounding(int32_t mode = g_r4300.rounding_mode)
{
#if defined(_M_X64) || defined(__x86_64__)
    std::fesetround(mode);
#elif defined(_MSC_VER)
    __asm { fldcw word ptr mode }
#else
    const auto cw = static_cast<uint16_t>(mode);
    __asm__ volatile("fldcw %0" : : "m"(cw));
#endif
}

inline bool conversion_failed()
{
#if defined(_M_X64)
    return std::fetestexcept(FE_ALL_EXCEPT & ~FE_INEXACT) != 0;
#elif defined(__x86_64__)
    return (_mm_getcsr() & _MM_EXCEPT_INVALID) != 0;
#else
    return (_status87() & 1) != 0;
#endif
}

constexpr int use_current_rounding = -1;

// The two interpreters sometimes select different FPR slots for the same instruction.
// The opcode determines the write width independently of the destination pointer type.
// Reload the operand so optimizers cannot reuse a conversion across rounding mode changes.
template <typename Integer, int Mode = use_current_rounding, typename Float>
inline void convert_to_integer(const volatile Float *src, void *dest)
{
#ifdef __clang__
#pragma STDC FENV_ACCESS ON
#endif
    static_assert(std::is_same_v<Integer, int32_t> || std::is_same_v<Integer, int64_t>);
    static_assert(std::is_same_v<Float, float> || std::is_same_v<Float, double>);
    constexpr bool single = std::is_same_v<Float, float>;
    constexpr bool word = std::is_same_v<Integer, int32_t>;

#if defined(_M_X64) || defined(__x86_64__)
    // CVTT truncates independently of MXCSR, avoiding a temporary rounding mode change.
    constexpr bool truncate = Mode == MUP_ROUND_TRUNC;
    if constexpr (Mode != use_current_rounding && !truncate) set_rounding(Mode);
    std::feclearexcept(FE_ALL_EXCEPT);
    Integer result;
    if constexpr (single)
    {
        const auto value = _mm_set_ss(*src);
        if constexpr (word)
            result = truncate ? _mm_cvttss_si32(value) : _mm_cvtss_si32(value);
        else
            result = truncate ? _mm_cvttss_si64(value) : _mm_cvtss_si64(value);
    }
    else
    {
        const auto value = _mm_set_sd(*src);
        if constexpr (word)
            result = truncate ? _mm_cvttsd_si32(value) : _mm_cvtsd_si32(value);
        else
            result = truncate ? _mm_cvttsd_si64(value) : _mm_cvtsd_si64(value);
    }
    std::memcpy(dest, &result, sizeof(result));
#elif defined(_MSC_VER)
    // x86-32 has no SSE conversion to int64 and the dynarec sets only x87 rounding.
    if constexpr (Mode != use_current_rounding) set_rounding(Mode);
    if constexpr (single)
    {
        __asm {
            fclex
            mov eax, src
            fld dword ptr [eax]
        }
    }
    else
    {
        __asm {
            fclex
            mov eax, src
            fld qword ptr [eax]
        }
    }
    // COMPAT: the original x86 double conversions swapped W and L store widths.
    if constexpr (single == word)
    {
        __asm {
            mov eax, dest
            fistp dword ptr [eax]
        }
    }
    else
    {
        __asm {
            mov eax, dest
            fistp qword ptr [eax]
        }
    }
#else
    // x86-32 has no SSE conversion to int64 and the dynarec sets only x87 rounding.
    if constexpr (Mode != use_current_rounding) set_rounding(Mode);
    if constexpr (single)
    {
        if constexpr (word)
            __asm__ volatile("fclex\n\tflds %1\n\tfistpl %0" : "=m"(*static_cast<int32_t *>(dest)) : "m"(*src));
        else
            __asm__ volatile("fclex\n\tflds %1\n\tfistpll %0" : "=m"(*static_cast<int64_t *>(dest)) : "m"(*src));
    }
    else
    {
        // COMPAT: the original x86 double conversions swapped W and L store widths.
        if constexpr (word)
            __asm__ volatile("fclex\n\tfldl %1\n\tfistpll %0" : "=m"(*static_cast<int64_t *>(dest)) : "m"(*src));
        else
            __asm__ volatile("fclex\n\tfldl %1\n\tfistpl %0" : "=m"(*static_cast<int32_t *>(dest)) : "m"(*src));
    }
#endif
    if constexpr (Mode != use_current_rounding) set_rounding();
}
