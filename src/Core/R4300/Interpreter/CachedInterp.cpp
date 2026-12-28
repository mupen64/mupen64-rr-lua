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

void cached_interpreter()
{
    g_core->log_info("interpreter");
    init_blocks();
    g_r4300.last_addr = g_r4300.PC->addr;
    g_r4300.core_executing = true;
    g_core->callbacks.core_executing_changed(g_r4300.core_executing);
    g_core->log_info(std::format("core_executing: {}", (bool)g_r4300.core_executing));
    while (!g_r4300.stop)
    {
        g_r4300.PC->ops();
        g_r4300.beq_ignore_jmp = false;
    }
}
