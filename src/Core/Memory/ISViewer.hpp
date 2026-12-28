/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

struct ISViewerState
{
    static constexpr uint32_t kWindowSize = 0x10000;
    static constexpr uint32_t kLengthOffset = 0x14;
    static constexpr uint32_t kBufferOffset = 0x20;
    static constexpr uint32_t kMaxBufferLength = kWindowSize - kBufferOffset;

    uint8_t memory[kWindowSize]{};
};

void init_isviewer();

void read_isviewer();
void read_isviewerb();
void read_isviewerh();
void read_isviewerd();

void write_isviewer();
void write_isviewerb();
void write_isviewerh();
void write_isviewerd();
