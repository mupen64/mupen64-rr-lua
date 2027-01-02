/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// What the integer instructions compute, shared between the cached and the pure interpreter.

#pragma once

#include "Macros.hpp"
#include <cstdint>
#include <limits>
#include <type_traits>

namespace Core::R4300::Alu
{
/// Sign-extends the lower word of a value, like all instructions with word results do.
constexpr int64_t word(uint64_t value)
{
    return static_cast<int32_t>(value);
}

// Shifts by the shift amount of the instruction.
constexpr auto sll = [](uint32_t rt, uint32_t sa) { return word(rt << sa); };
constexpr auto srl = [](uint32_t rt, uint32_t sa) { return word(rt >> sa); };
constexpr auto sra = [](int64_t rt, uint32_t sa) { return word(rt >> sa); };
constexpr auto dsll = [](uint64_t rt, uint32_t sa) { return rt << sa; };
constexpr auto dsrl = [](uint64_t rt, uint32_t sa) { return rt >> sa; };
constexpr auto dsra = [](int64_t rt, uint32_t sa) { return rt >> sa; };
constexpr auto dsll32 = [](uint64_t rt, uint32_t sa) { return rt << (32 + sa); };
constexpr auto dsrl32 = [](uint64_t rt, uint32_t sa) { return rt >> (32 + sa); };
constexpr auto dsra32 = [](int64_t rt, uint32_t sa) { return rt >> (32 + sa); };

// Shifts by the value of $rs.
constexpr auto sllv = [](uint32_t rs, uint32_t rt) { return word(rt << (rs & 0x1F)); };
constexpr auto srlv = [](uint32_t rs, uint32_t rt) { return word(rt >> (rs & 0x1F)); };
constexpr auto srav = [](uint32_t rs, int64_t rt) { return word(rt >> (rs & 0x1F)); };
constexpr auto dsllv = [](uint32_t rs, uint64_t rt) { return rt << (rs & 0x3F); };
constexpr auto dsrlv = [](uint32_t rs, uint64_t rt) { return rt >> (rs & 0x3F); };
constexpr auto dsrav = [](uint32_t rs, int64_t rt) { return rt >> (rs & 0x3F); };

// Operations on two registers.
constexpr auto addu = [](uint32_t rs, uint32_t rt) { return word(rs + rt); };
constexpr auto subu = [](uint32_t rs, uint32_t rt) { return word(rs - rt); };
constexpr auto daddu = [](uint64_t rs, uint64_t rt) { return rs + rt; };
constexpr auto dsubu = [](uint64_t rs, uint64_t rt) { return rs - rt; };
constexpr auto and_ = [](int64_t rs, int64_t rt) { return rs & rt; };
constexpr auto or_ = [](int64_t rs, int64_t rt) { return rs | rt; };
constexpr auto xor_ = [](int64_t rs, int64_t rt) { return rs ^ rt; };
constexpr auto nor = [](int64_t rs, int64_t rt) { return ~(rs | rt); };

// Operations on a register and the immediate, which is passed sign-extended.
constexpr auto addiu = [](uint32_t rs, uint32_t immediate) { return word(rs + immediate); };
constexpr auto daddiu = [](uint64_t rs, uint64_t immediate) { return rs + immediate; };
constexpr auto andi = [](int64_t rs, uint16_t immediate) { return rs & immediate; };
constexpr auto ori = [](int64_t rs, uint16_t immediate) { return rs | immediate; };
constexpr auto xori = [](int64_t rs, uint16_t immediate) { return rs ^ immediate; };
constexpr auto lui = [](int64_t, uint32_t immediate) { return word(immediate << 16); };

// Comparisons, for the set and trap instructions.
constexpr auto equal = [](int64_t a, int64_t b) { return a == b; };
constexpr auto not_equal = [](int64_t a, int64_t b) { return a != b; };
constexpr auto less = [](int64_t a, int64_t b) { return a < b; };
constexpr auto less_unsigned = [](uint64_t a, uint64_t b) { return a < b; };
constexpr auto greater_equal = [](int64_t a, int64_t b) { return a >= b; };
constexpr auto greater_equal_unsigned = [](uint64_t a, uint64_t b) { return a >= b; };

// Additions and subtractions that detect overflows.
constexpr auto add = [](auto a, auto b, int64_t &result) { return add_overflows(a, b, result); };
constexpr auto sub = [](auto a, auto b, int64_t &result) { return sub_overflows(a, b, result); };

/// The values that multiplications and divisions write to HI and LO.
struct HiLo
{
    int64_t hi, lo;
};

inline HiLo mult(int64_t rs, int64_t rt)
{
    const int64_t result = mult_word(rs, rt);
    return {result >> 32, word(result)};
}

inline HiLo multu(int64_t rs, int64_t rt)
{
    const uint64_t result = static_cast<uint64_t>(static_cast<uint32_t>(rs)) * static_cast<uint32_t>(rt);
    return {word(result >> 32), word(result)};
}

/// Implements DIV, DIVU, DDIV and DDIVU. The operand type determines the width and signedness.
template <typename Integer> HiLo divide(int64_t rs, int64_t rt)
{
    // 32-bit results are always sign-extended.
    using Result = std::make_signed_t<Integer>;
    const auto a = static_cast<Integer>(rs);
    const auto b = static_cast<Integer>(rt);
    if (b == 0) return {static_cast<Result>(a), std::is_signed_v<Integer> && a < 0 ? 1 : -1};
    if constexpr (std::is_signed_v<Integer>)
    {
        // The result doesn't fit, and the host would raise an exception.
        if (a == std::numeric_limits<Integer>::min() && b == -1) return {0, a};
    }
    return {static_cast<Result>(a % b), static_cast<Result>(a / b)};
}

inline uint64_t multiply_high(uint64_t a, uint64_t b)
{
    const uint64_t a_low = static_cast<uint32_t>(a), a_high = a >> 32;
    const uint64_t b_low = static_cast<uint32_t>(b), b_high = b >> 32;
    const uint64_t middle = ((a_low * b_low) >> 32) + a_low * b_high;
    const uint64_t carry = middle + static_cast<uint64_t>(static_cast<uint32_t>(a_high * b_low));
    return (carry >> 32) + ((a_high * b_low) >> 32) + a_high * b_high;
}

inline HiLo dmultu(int64_t rs, int64_t rt)
{
    const uint64_t a = rs, b = rt;
    return {static_cast<int64_t>(multiply_high(a, b)), static_cast<int64_t>(a * b)};
}

inline HiLo dmult(int64_t rs, int64_t rt)
{
    const uint64_t a = rs, b = rt;
    // A negative operand is 2^64 lower than its unsigned value.
    const uint64_t excess = (rs < 0 ? b : 0) + (rt < 0 ? a : 0);
    return {static_cast<int64_t>(multiply_high(a, b) - excess), static_cast<int64_t>(a * b)};
}
} // namespace Core::R4300::Alu
