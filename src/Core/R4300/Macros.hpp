/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <R4300/Dynarec.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>

#include <cstdint>
#include <cstring>
#include <type_traits>

#if defined(_M_X64) || defined(__x86_64__)
#include <cfenv>
#include <emmintrin.h>
#else
#include <float.h>
#endif

namespace Core::R4300
{
template <typename Integer> constexpr void sign_extended(Integer &value)
{
    value = static_cast<int64_t>(static_cast<int32_t>(value));
}

constexpr void sign_extendedb(int64_t &value)
{
    value = static_cast<char>(value);
}

constexpr void sign_extendedh(int64_t &value)
{
    value = static_cast<int16_t>(value);
}

constexpr auto &rrt(const R4300State &state = g_state)
{
    return *state.PC->f.r.rt;
}

constexpr auto &rrd(const R4300State &state = g_state)
{
    return *state.PC->f.r.rd;
}

constexpr auto &rfs(const R4300State &state = g_state)
{
    return state.PC->f.r.nrd;
}

constexpr auto &rrs(const R4300State &state = g_state)
{
    return *state.PC->f.r.rs;
}

constexpr auto &rsa(const R4300State &state = g_state)
{
    return state.PC->f.r.sa;
}

constexpr auto &irt(const R4300State &state = g_state)
{
    return *state.PC->f.i.rt;
}

constexpr auto &iimmediate(const R4300State &state = g_state)
{
    return state.PC->f.i.immediate;
}

/// Computes a + b, returning whether the signed result overflowed.
constexpr bool add_overflows(int64_t a, int64_t b, int64_t &result)
{
    result = static_cast<int64_t>(static_cast<uint64_t>(a) + static_cast<uint64_t>(b));
    return ((a ^ result) & (b ^ result)) < 0;
}

constexpr bool add_overflows(int32_t a, int32_t b, int64_t &result)
{
    result = static_cast<int64_t>(a) + b;
    return result != static_cast<int32_t>(result);
}

/// Computes a - b, returning whether the signed result overflowed.
constexpr bool sub_overflows(int64_t a, int64_t b, int64_t &result)
{
    result = static_cast<int64_t>(static_cast<uint64_t>(a) - static_cast<uint64_t>(b));
    return ((a ^ b) & (a ^ result)) < 0;
}

constexpr bool sub_overflows(int32_t a, int32_t b, int64_t &result)
{
    result = static_cast<int64_t>(a) - b;
    return result != static_cast<int32_t>(result);
}

inline int64_t translate64(int64_t a)
{
    if (a == static_cast<int32_t>(a) || !(g_state.reg_cop0[12] & 0x80)) return a;
    if ((static_cast<uint64_t>(a) >> 62) == 2 && !(static_cast<uint64_t>(a) & 0x07FFFFFF00000000ULL))
        return static_cast<int32_t>(0xA0000000u | (static_cast<uint32_t>(a) & 0x1FFFFFFFu));
    return a;
}

inline int64_t lsaddr(const R4300State &state = g_state)
{
    return translate64((state.PC - 1)->f.i.immediate + (*(state.PC - 1)->f.i.rs));
}

constexpr auto &lsrt(const R4300State &state = g_state)
{
    return *(state.PC - 1)->f.i.rt;
}

constexpr auto &irs(const R4300State &state = g_state)
{
    return *state.PC->f.i.rs;
}

constexpr auto &jinst_index(const R4300State &state = g_state)
{
    return state.PC->f.j.inst_index;
}

constexpr auto &lfbase(const R4300State &state = g_state)
{
    return state.PC->f.lf.base;
}

constexpr auto &lfft(const R4300State &state = g_state)
{
    return state.PC->f.lf.ft;
}

constexpr auto &lfoffset(const R4300State &state = g_state)
{
    return state.PC->f.lf.offset;
}

inline int64_t lslfaddr(const R4300State &state = g_state)
{
    return translate64((state.PC - 1)->f.lf.offset + state.reg[(state.PC - 1)->f.lf.base]);
}

constexpr auto &lslfft(const R4300State &state = g_state)
{
    return (state.PC - 1)->f.lf.ft;
}

constexpr auto &cfft(const R4300State &state = g_state)
{
    return state.PC->f.cf.ft;
}

constexpr auto &cffs(const R4300State &state = g_state)
{
    return state.PC->f.cf.fs;
}

constexpr auto &cffd(const R4300State &state = g_state)
{
    return state.PC->f.cf.fd;
}

inline auto &rrt32()
{
    return *reinterpret_cast<int32_t *>(g_state.PC->f.r.rt);
}

inline auto &rrd32()
{
    return *reinterpret_cast<int32_t *>(g_state.PC->f.r.rd);
}

inline auto &rrs32()
{
    return *reinterpret_cast<int32_t *>(g_state.PC->f.r.rs);
}

inline auto &irs32()
{
    return *reinterpret_cast<int32_t *>(g_state.PC->f.i.rs);
}

inline auto &irt32()
{
    return *reinterpret_cast<int32_t *>(g_state.PC->f.i.rt);
}

// COP0 registers
constexpr uint32_t &Index()
{
    return g_state.reg_cop0[0];
}

constexpr uint32_t &Random()
{
    return g_state.reg_cop0[1];
}

constexpr uint32_t &EntryLo0()
{
    return g_state.reg_cop0[2];
}

constexpr uint32_t &EntryLo1()
{
    return g_state.reg_cop0[3];
}

constexpr uint32_t &Context()
{
    return g_state.reg_cop0[4];
}

constexpr uint32_t &PageMask()
{
    return g_state.reg_cop0[5];
}

constexpr uint32_t &Wired()
{
    return g_state.reg_cop0[6];
}

constexpr uint32_t &BadVAddr()
{
    return g_state.reg_cop0[8];
}

constexpr uint32_t &Count()
{
    return g_state.reg_cop0[9];
}

constexpr uint32_t &EntryHi()
{
    return g_state.reg_cop0[10];
}

constexpr uint32_t &Compare()
{
    return g_state.reg_cop0[11];
}

constexpr uint32_t &Status()
{
    return g_state.reg_cop0[12];
}

constexpr uint32_t &Cause()
{
    return g_state.reg_cop0[13];
}

constexpr uint32_t &EPC()
{
    return g_state.reg_cop0[14];
}

constexpr uint32_t &PRevID()
{
    return g_state.reg_cop0[15];
}

constexpr uint32_t &Config_cop0()
{
    return g_state.reg_cop0[16];
}

constexpr uint32_t &LLAddr()
{
    return g_state.reg_cop0[17];
}

constexpr uint32_t &WatchLo()
{
    return g_state.reg_cop0[18];
}

constexpr uint32_t &WatchHi()
{
    return g_state.reg_cop0[19];
}

constexpr uint32_t &XContext()
{
    return g_state.reg_cop0[20];
}

constexpr uint32_t &PErr()
{
    return g_state.reg_cop0[26];
}

constexpr uint32_t &CacheErr()
{
    return g_state.reg_cop0[27];
}

constexpr uint32_t &TagLo()
{
    return g_state.reg_cop0[28];
}

constexpr uint32_t &TagHi()
{
    return g_state.reg_cop0[29];
}

constexpr uint32_t &ErrorEPC()
{
    return g_state.reg_cop0[30];
}

constexpr uint32_t cop1_usable_mask = 1u << 29;
constexpr uint32_t fcr31_write_mask = 0x0183FFFFu;
constexpr uint32_t fcr31_cause_mask = 0x0003F000u;
/// Multiplies like MULT does on hardware. It uses all of rs, but only the lower 35 bits of rt.
/// NOTE: This only matters for operands that aren't sign-extended words, which the 32-bit code of SM64 and its decomp
/// hacks doesn't produce.
inline int64_t mult_word(int64_t rs, int64_t rt)
{
    return static_cast<int64_t>(static_cast<uint64_t>(rs) * static_cast<uint64_t>((rt << 29) >> 29));
}

constexpr bool is_cop0_unused_reg(uint32_t reg)
{
    return reg == 7 || (reg >= 21 && reg <= 25) || reg == 31;
}

/// Gets the value of a COP0 register whose value isn't stored in the register file.
/// Unused registers return the value that was last written to any COP0 register. Random counts down to Wired.
/// NOTE: SM64 and HackerSM64 never read any of these, nor PRevID, so this can't affect them.
/// (cf.
/// https://github.com/mupen64plus/mupen64plus-core/blob/eb403312af/src/device/r4300/mips_instructions.def#L1255-L1262)
inline uint64_t read_cop0_computed(uint32_t reg)
{
    if (is_cop0_unused_reg(reg)) return g_state.cop0_latch;
    const uint32_t instructions = peek_count() / 2;
    return Wired() >= 32 ? 63 - instructions % 64 : 31 - instructions % (32 - Wired());
}

constexpr bool is_cop0_computed_reg(uint32_t reg)
{
    return reg == 1 || is_cop0_unused_reg(reg);
}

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
    return (static_cast<uint64_t>(g_state.reg_cop0_hi[reg]) << 32) | g_state.reg_cop0[reg];
}

inline void cop0_set_64(uint32_t reg, uint64_t value)
{
    g_state.reg_cop0[reg] = static_cast<uint32_t>(value);
    g_state.reg_cop0_hi[reg] = static_cast<uint32_t>(value >> 32);
}

inline int32_t check_cop1_unusable()
{
    if (Status() & cop1_usable_mask) [[likely]]
        return 0;
    raise_cop1_unusable();
    return 1;
}

// A full page starts with 1024 five-byte calls and a shared footer.
inline constexpr int CODE_BLOCK_SIZE = 8192;
inline constexpr int JUMP_TABLE_SIZE = 1000;

#if defined(_M_X64) || defined(__x86_64__)

constexpr int32_t MUP_ROUND_TRUNC = FE_TOWARDZERO;
constexpr int32_t MUP_ROUND_NEAREST = FE_TONEAREST;
constexpr int32_t MUP_ROUND_CEIL = FE_UPWARD;
constexpr int32_t MUP_ROUND_FLOOR = FE_DOWNWARD;

#else

// x87 control words, which set_rounding loads with FLDCW.
constexpr int32_t MUP_ROUND_TRUNC = 0xE3F;
constexpr int32_t MUP_ROUND_NEAREST = 0x23F;
constexpr int32_t MUP_ROUND_CEIL = 0xA3F;
constexpr int32_t MUP_ROUND_FLOOR = 0x63F;

#endif

inline void set_rounding(int32_t mode = g_state.rounding_mode)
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
    // x86-32 has no SSE conversion to int64, and set_rounding only affects the x87.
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
    // x86-32 has no SSE conversion to int64, and set_rounding only affects the x87.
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

// Continues at an address in the current block.
inline void jump_in_block(uint32_t addr)
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        Dynarec::set_pc(addr);
        return;
    }
#endif
    g_state.PC = g_state.actual->block + ((addr - g_state.actual->start) >> 2);
}

// Continues at the target of a branch in the current block, after having run its delay slot.
inline void branch_in_block()
{
    const int32_t offset = (g_state.PC - 2)->f.i.immediate - 1;
#ifdef MUPEN64RR_ENABLE_DYNAREC
    if (g_state.dynacore)
    {
        Dynarec::set_pc(static_cast<uint32_t>(g_state.PC->addr) + offset * 4);
        return;
    }
#endif
    g_state.PC += offset;
}

// Runs the delay slot of a branch in the cached interpreter. If it jumped elsewhere, the branch gets abandoned, like
// when exceptions occur. COMPAT: On hardware, the jump in the delay slot also uses the first instruction at the target
// of the branch as its own delay slot. SM64 and its decomp hacks don't have jumps in delay slots.
inline void run_delay_slot()
{
    const auto *next = g_state.PC + 1;
    g_state.delay_slot = 1;
    g_state.PC->ops();
    if (g_state.PC == next || g_state.skip_jump || g_state.beq_ignore_jmp) [[likely]]
        return;

    g_state.skip_jump = g_state.PC->addr;
    g_state.next_interrupt = 0;
}
} // namespace Core::R4300
