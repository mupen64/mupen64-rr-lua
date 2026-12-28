/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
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

    if (g_core->callbacks.isviewer_output)
    {
        const size_t len = std::min<size_t>(value, ISViewerState::kMaxBufferLength);
        const char *data = reinterpret_cast<const char *>(g_r4300.isviewer.memory + ISViewerState::kBufferOffset);
        g_core->callbacks.isviewer_output(std::string_view(data, len));
    }

    write_be32(g_r4300.isviewer.memory + ISViewerState::kLengthOffset, 0);
}
} // namespace

void init_isviewer()
{
    std::memset(g_r4300.isviewer.memory, 0, sizeof(g_r4300.isviewer.memory));
}

void read_isviewer()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 4);
    *g_r4300.rdword = read_be32(g_r4300.isviewer.memory + offset);
}

void read_isviewerb()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 1);
    *g_r4300.rdword = g_r4300.isviewer.memory[offset];
}

void read_isviewerh()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 2);
    const uint8_t *src = g_r4300.isviewer.memory + offset;
    *g_r4300.rdword = (static_cast<uint64_t>(src[0]) << 8) | static_cast<uint64_t>(src[1]);
}

void read_isviewerd()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 8);
    const uint64_t hi = read_be32(g_r4300.isviewer.memory + offset);
    const uint64_t lo = read_be32(g_r4300.isviewer.memory + offset + 4);
    *g_r4300.rdword = (hi << 32) | lo;
}

void write_isviewer()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 4);
    write_be32(g_r4300.isviewer.memory + offset, g_r4300.word);
    flush_if_triggered(offset, g_r4300.word);
}

void write_isviewerb()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 1);
    g_r4300.isviewer.memory[offset] = g_r4300.byte;
}

void write_isviewerh()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 2);
    g_r4300.isviewer.memory[offset] = static_cast<uint8_t>(g_r4300.hword >> 8);
    g_r4300.isviewer.memory[offset + 1] = static_cast<uint8_t>(g_r4300.hword);
}

void write_isviewerd()
{
    const uint32_t offset = g_r4300.address & (ISViewerState::kWindowSize - 8);
    const uint32_t hi = static_cast<uint32_t>(g_r4300.dword >> 32);
    const uint32_t lo = static_cast<uint32_t>(g_r4300.dword);
    write_be32(g_r4300.isviewer.memory + offset, hi);
    write_be32(g_r4300.isviewer.memory + offset + 4, lo);
    flush_if_triggered(offset, hi);
    flush_if_triggered(offset + 4, lo);
}
