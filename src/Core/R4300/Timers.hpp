/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <chrono>

namespace Core::Timers
{
typedef std::chrono::high_resolution_clock::time_point time_point;

/**
 * \return Whether the new frame should be visually skipped.
 */
void new_frame();
void new_vi();
void on_speed_modifier_changed();
void get_timings(float &fps, float &vis);
time_point last_frame_time();
} // namespace Core::Timers
