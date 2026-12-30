/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "CachedInterp.hpp"

#include <Core.hpp>
#include <R4300/BlockCache.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Precomp.hpp>

#include <format>

namespace Core::CachedInterp
{
void run()
{
    g_params->log_info("interpreter");
    R4300::init_blocks();
    R4300::g_state.last_addr = R4300::g_state.PC->addr;
    R4300::g_state.core_executing = true;
    g_params->callbacks.core_executing_changed(R4300::g_state.core_executing);
    g_params->log_info(std::format("core_executing: {}", (bool)R4300::g_state.core_executing));
    while (!R4300::g_state.stop)
    {
        R4300::g_state.PC->ops();
        R4300::g_state.beq_ignore_jmp = false;
    }
}
} // namespace Core::CachedInterp
