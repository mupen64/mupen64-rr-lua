/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::ISViewer
{
struct ISViewerState
{
    static constexpr uint32_t kWindowSize = 0x10000;
    static constexpr uint32_t kLengthOffset = 0x14;
    static constexpr uint32_t kBufferOffset = 0x20;
    static constexpr uint32_t kMaxBufferLength = kWindowSize - kBufferOffset;

    uint8_t memory[kWindowSize]{};
};

void init();

void read_word();
void read_byte();
void read_halfword();
void read_doubleword();

void write_word();
void write_byte();
void write_halfword();
void write_doubleword();
} // namespace Core::ISViewer
