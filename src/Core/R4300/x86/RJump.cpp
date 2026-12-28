/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <csetjmp>
#include <cstdint>
#include <format>

#include <Core.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Dynarec.hpp>
#include <R4300/Dynarec/Codegen.hpp>

namespace Core::Dynarec
{
// NOTE: dynarec isn't compatible with the game debugger

void jump()
{
    if (R4300::g_state.PC->reg_cache_infos.need_map)
        *g_state.runtime.return_address = (uintptr_t)(R4300::g_state.PC->reg_cache_infos.jump_wrapper);
    else
        *g_state.runtime.return_address = (uintptr_t)(R4300::g_state.actual->code + R4300::g_state.PC->local_addr);
}

namespace
{
struct RJumpInternal
{
    jmp_buf context{};
};

RJumpInternal g_rjumpi;
} // namespace

void start()
{
    const auto code = reinterpret_cast<void (*)()>(R4300::g_state.actual->code + R4300::g_state.PC->local_addr);
    R4300::g_state.core_executing = true;
    g_params->callbacks.core_executing_changed(R4300::g_state.core_executing);
    g_params->log_info(std::format("core_executing: {}", (bool)R4300::g_state.core_executing));
    if (setjmp(g_rjumpi.context) == 0)
    {
        code();
    }
}

void stop()
{
    longjmp(g_rjumpi.context, 1);
}
} // namespace Core::Dynarec
