/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::PureInterp
{
struct PureInterpreterState
{
    uint32_t address{};
};

extern PureInterpreterState g_state;

void run();
} // namespace Core::PureInterp
