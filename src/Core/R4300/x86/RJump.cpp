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

// NOTE: dynarec isn't compatible with the game debugger

void dynarec_jump()
{
    if (g_r4300.PC->reg_cache_infos.need_map)
        *g_dynarec.runtime.return_address = (uintptr_t)(g_r4300.PC->reg_cache_infos.jump_wrapper);
    else
        *g_dynarec.runtime.return_address = (uintptr_t)(g_r4300.actual->code + g_r4300.PC->local_addr);
}

namespace
{
struct RJumpInternal
{
    jmp_buf context{};
};

RJumpInternal g_rjumpi;
} // namespace

void dynarec_start()
{
    const auto code = reinterpret_cast<void (*)()>(g_r4300.actual->code + g_r4300.PC->local_addr);
    g_r4300.core_executing = true;
    g_core->callbacks.core_executing_changed(g_r4300.core_executing);
    g_core->log_info(std::format("core_executing: {}", (bool)g_r4300.core_executing));
    if (setjmp(g_rjumpi.context) == 0)
    {
        code();
    }
}

void dynarec_stop()
{
    longjmp(g_rjumpi.context, 1);
}
