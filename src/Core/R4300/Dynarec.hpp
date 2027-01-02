/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::Dynarec
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
void start();
/** Makes the code that called into the interpreter continue at the program counter. */
void jump();
/** Sets the program counter, which only consists of an address while no instruction is being interpreted. */
void set_pc(uint32_t addr);
void stop();
#endif
} // namespace Core::Dynarec
