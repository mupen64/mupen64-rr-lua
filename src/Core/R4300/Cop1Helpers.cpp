/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Core/API.hpp"
#include "Core/Types.hpp"
#include "R4300/Macros.hpp"
#include <Core.hpp>
#include <R4300/Interpreter/PureInterp.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>
#include <R4300/Exception.hpp>
#include <R4300/Cop1Helpers.hpp>
#include <format>
#include <string_view>

namespace Core::R4300
{
static void fail_float(const LocalizedText &reason)
{
    const LocalizedText message{TextKey::float_exception,
        {reason, std::format("{:#06x}", g_state.interpcore ? PureInterp::g_state.address : g_state.PC->addr)}};
    const auto choice = g_params->show_multiple_choice_dialog(CORE_DLG_FLOAT_EXCEPTION,
        {{TextKey::choice_close_rom}, {TextKey::choice_continue}}, message, {TextKey::title_core},
        CoreMessageTone::Error);

    Cause() = 15 << 2;
    Exception::exception_general();

    if (choice == 0)
    {
        g_params->submit_task([] { g_ctx.vr_close_rom(true); });
    }
}

void fail_float_input()
{
    fail_float({TextKey::float_operation_denormal});
}

void fail_float_input_arg(double x)
{
    fail_float({TextKey::float_operation_denormal_arg, {std::format("{}", x)}});
}

void fail_float_output()
{
    fail_float({TextKey::float_result_nan});
}

void fail_float_convert()
{
    fail_float({TextKey::float_out_of_range_conversion});
}
} // namespace Core::R4300
