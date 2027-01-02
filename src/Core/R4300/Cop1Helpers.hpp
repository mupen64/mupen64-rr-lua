/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Macros.hpp"
#include <Core.hpp>
#include <cmath>
#include <cstdint>
#include <optional>

namespace Core::R4300
{
inline constexpr float largest_denormal_float = 1.1754942106924411e-38f;
inline constexpr double largest_denormal_double = 2.225073858507201e-308;

void fail_float_input();
void fail_float_input_arg(double x);
void fail_float_output();
void fail_float_convert();

template <typename Float>
inline constexpr double largest_denormal =
    sizeof(Float) == sizeof(float) ? largest_denormal_float : largest_denormal_double;

template <typename Float> inline bool reject_float_input(const Float &value)
{
    if (g_params->cfg->float_exception_emulation && !(std::fabs(value) > largest_denormal<Float>) && value != 0)
    {
        fail_float_input_arg(value);
        return true;
    }
    return false;
}

template <typename Float> inline bool reject_float_output(Float &value)
{
    if (g_params->cfg->float_exception_emulation && !(std::fabs(value) > largest_denormal<Float>))
    {
        if (std::isnan(value))
        {
            fail_float_output();
            return true;
        }

        // Flush denormals manually while preserving the sign.
        value = std::copysign(Float{0}, value);
    }
    return false;
}

inline bool reject_float_conversion()
{
    if (g_params->cfg->float_exception_emulation && conversion_failed())
    {
        fail_float_convert();
        return true;
    }
    return false;
}

/// The bit of FCR31 that comparisons write and the COP1 branches test.
inline constexpr uint32_t cop1_condition = 1u << 23;

/// The bits of a C.cond instruction's function field. They select the relations that set the condition bit.
inline constexpr uint32_t compare_unordered = 1, compare_equal = 2, compare_less = 4, compare_signaling = 8;

/// Gets a floating point register. Its type determines which of the two register views gets used.
template <typename T> inline T &fpr(uint32_t index)
{
    if constexpr (sizeof(T) == sizeof(float))
        return *reinterpret_cast<T *>(g_state.reg_cop1_simple[index]);
    else
        return *reinterpret_cast<T *>(g_state.reg_cop1_double[index]);
}

inline void set_cop1_condition(bool condition)
{
    g_state.FCR31 = condition ? g_state.FCR31 | cop1_condition : g_state.FCR31 & ~cop1_condition;
}

/// Gets the host rounding mode that a value of FCR31 selects.
inline int32_t fcr31_rounding_mode(uint32_t fcr31)
{
    constexpr int32_t modes[] = {MUP_ROUND_NEAREST, MUP_ROUND_TRUNC, MUP_ROUND_CEIL, MUP_ROUND_FLOOR};
    return modes[fcr31 & 3];
}

/// Compares two operands for a C.cond instruction. Returns nothing if the comparison raised an exception.
template <typename Float> inline std::optional<bool> compare_floats(uint32_t condition, Float a, Float b)
{
    if (std::isnan(a) || std::isnan(b)) [[unlikely]]
    {
        if ((condition & compare_signaling) && g_params->cfg->float_exception_emulation)
        {
            fail_float_input();
            return std::nullopt;
        }
        // COMPAT: On hardware, signaling comparisons of unordered operands raise an exception. They fail here instead.
        return (condition & compare_unordered) && !(condition & compare_signaling);
    }
    return ((condition & compare_less) && a < b) || ((condition & compare_equal) && a == b);
}
} // namespace Core::R4300
