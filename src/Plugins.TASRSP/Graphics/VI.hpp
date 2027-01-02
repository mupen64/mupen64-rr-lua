/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Types.hpp"

struct VIInfo
{
    u32 width, height;
    u32 lastOrigin;
};

extern VIInfo VI;

void VI_UpdateSize();
