/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ISViewer.hpp"

#include <Core.hpp>
#include <R4300/R4300.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace Core::ISViewer
{
namespace
{
uint32_t read_be32(const uint8_t *src)
{
    return (static_cast<uint32_t>(src[0]) << 24) | (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) | static_cast<uint32_t>(src[3]);
}

void write_be32(uint8_t *dst, uint32_t value)
{
    dst[0] = static_cast<uint8_t>(value >> 24);
    dst[1] = static_cast<uint8_t>(value >> 16);
    dst[2] = static_cast<uint8_t>(value >> 8);
    dst[3] = static_cast<uint8_t>(value);
}

void flush_if_triggered(uint32_t offset, uint32_t value)
{
    if (offset != ISViewerState::kLengthOffset || value == 0)
    {
        return;
    }

    if (g_params->callbacks.isviewer_output)
    {
        const size_t len = std::min<size_t>(value, ISViewerState::kMaxBufferLength);
        const char *data =
            reinterpret_cast<const char *>(R4300::g_state.isviewer.memory + ISViewerState::kBufferOffset);
        g_params->callbacks.isviewer_output(std::string_view(data, len));
    }

    write_be32(R4300::g_state.isviewer.memory + ISViewerState::kLengthOffset, 0);
}
} // namespace

void init()
{
    std::memset(R4300::g_state.isviewer.memory, 0, sizeof(R4300::g_state.isviewer.memory));
}

void read_word()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 4);
    *R4300::g_state.rdword = read_be32(R4300::g_state.isviewer.memory + offset);
}

void read_byte()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 1);
    *R4300::g_state.rdword = R4300::g_state.isviewer.memory[offset];
}

void read_halfword()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 2);
    const uint8_t *src = R4300::g_state.isviewer.memory + offset;
    *R4300::g_state.rdword = (static_cast<uint64_t>(src[0]) << 8) | static_cast<uint64_t>(src[1]);
}

void read_doubleword()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 8);
    const uint64_t hi = read_be32(R4300::g_state.isviewer.memory + offset);
    const uint64_t lo = read_be32(R4300::g_state.isviewer.memory + offset + 4);
    *R4300::g_state.rdword = (hi << 32) | lo;
}

void write_word()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 4);
    write_be32(R4300::g_state.isviewer.memory + offset, R4300::g_state.word);
    flush_if_triggered(offset, R4300::g_state.word);
}

void write_byte()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 1);
    R4300::g_state.isviewer.memory[offset] = R4300::g_state.byte;
}

void write_halfword()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 2);
    R4300::g_state.isviewer.memory[offset] = static_cast<uint8_t>(R4300::g_state.hword >> 8);
    R4300::g_state.isviewer.memory[offset + 1] = static_cast<uint8_t>(R4300::g_state.hword);
}

void write_doubleword()
{
    const uint32_t offset = R4300::g_state.address & (ISViewerState::kWindowSize - 8);
    const uint32_t hi = static_cast<uint32_t>(R4300::g_state.dword >> 32);
    const uint32_t lo = static_cast<uint32_t>(R4300::g_state.dword);
    write_be32(R4300::g_state.isviewer.memory + offset, hi);
    write_be32(R4300::g_state.isviewer.memory + offset + 4, lo);
    flush_if_triggered(offset, hi);
    flush_if_triggered(offset + 4, lo);
}
} // namespace Core::ISViewer
