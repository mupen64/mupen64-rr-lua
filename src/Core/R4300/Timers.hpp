/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

namespace Core::Timers
{
void new_frame();
void new_vi();
void on_resumed();
void on_speed_modifier_changed();
void get_timings(float &fps, float &vis);
} // namespace Core::Timers
