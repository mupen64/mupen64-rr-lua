/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>
#include <span>

namespace Core::Dynarec
{
struct CodeFragment;

/** A jump to a guest address in the same page. */
struct DynarecJump
{
    uint32_t mi_addr;
    // Offset of the displacement in the fragment's code.
    uint32_t pc_addr;
    // Offset of the code that looks up the target, for when there's none to jump to.
    uint32_t exit;
    // Offset of the code that keeps the registers while jumping to the target in the same fragment, or 0.
    uint32_t direct;
    // Whether the exit writes registers back that other fragments wouldn't expect to be modified.
    bool exit_writes_back;
    // The fragment that the jump currently leads into, or null if it goes to the exit.
    const CodeFragment *into;
};

/** Forgets the jumps of the previous fragment. */
void init_jumps();
DynarecJump &add_jump(uint32_t pc_addr, uint32_t mi_addr);
std::span<DynarecJump> jumps();
} // namespace Core::Dynarec
