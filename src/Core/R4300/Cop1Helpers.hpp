/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Macros.hpp"
#include <Core.hpp>
#include <cmath>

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
} // namespace Core::R4300
