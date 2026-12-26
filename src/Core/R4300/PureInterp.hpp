/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

struct PureInterpreterState
{
    uint32_t address{};
};

extern PureInterpreterState g_pure_interpreter;

void pure_interpreter();
