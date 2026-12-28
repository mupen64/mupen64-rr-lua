/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

namespace Core::Dynarec
{
#ifdef MUPEN64RR_ENABLE_DYNAREC
void start();
void jump();
void stop();
#endif
} // namespace Core::Dynarec
