/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

namespace Core::AudioStream
{
void reset();
void queue_dma();
void before_rate_change();
void on_vi();
} // namespace Core::AudioStream
