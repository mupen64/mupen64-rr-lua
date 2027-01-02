/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "AudioStream.hpp"

#include "Memory.hpp"
#include <Core.hpp>
#include <R4300/Interrupt.hpp>
#include <R4300/R4300.hpp>
#include <R4300/Rom.hpp>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace Core::AudioStream
{
constexpr uint64_t vi_units = 1ull << 32;
constexpr uint32_t startup_sample_rate = 48000;

static uint64_t g_vi_position;
static uint64_t g_sample_remainder;
static std::vector<int16_t> g_current_dma;
static std::vector<int16_t> g_next_dma;
static size_t g_dma_offset;
static std::vector<int16_t> g_output;

static uint32_t sample_rate()
{
    const auto rate = Rom::get_audio_sample_rate();
    return rate ? rate : startup_sample_rate;
}

static uint64_t vi_position()
{
    const auto period = R4300::g_state.vi_register.vi_delay;
    const auto remaining = static_cast<int32_t>(Interrupt::get_event(Interrupt::VI_INT) - R4300::peek_count());
    if (remaining <= 0) return vi_units;
    const auto ticks_left = static_cast<uint32_t>(remaining);
    if (ticks_left >= period) return 0;
    return (period - ticks_left) * vi_units / period;
}

static void advance(uint64_t position)
{
    if (position <= g_vi_position) return;

    const auto denominator = Rom::get_vis_per_second(R4300::g_state.rom.header.Country_code) * vi_units;
    const auto numerator = (position - g_vi_position) * sample_rate() + g_sample_remainder;
    const auto output_samples = static_cast<size_t>(numerator / denominator) * 2;
    g_sample_remainder = numerator % denominator;
    g_vi_position = position;

    auto output_offset = g_output.size();
    g_output.resize(output_offset + output_samples, 0);
    while (output_offset < g_output.size() && !g_current_dma.empty())
    {
        const auto count = std::min(g_output.size() - output_offset, g_current_dma.size() - g_dma_offset);
        std::copy_n(g_current_dma.data() + g_dma_offset, count, g_output.data() + output_offset);
        g_dma_offset += count;
        output_offset += count;
        if (g_dma_offset == g_current_dma.size())
        {
            g_current_dma.clear();
            g_current_dma.swap(g_next_dma);
            g_dma_offset = 0;
        }
    }
}

static void flush()
{
    if (g_output.empty()) return;
    g_params->callbacks.new_audio_available(g_output, sample_rate());
    g_output.clear();
}

void reset()
{
    g_current_dma.clear();
    g_next_dma.clear();
    g_output.clear();
    g_vi_position = g_sample_remainder = 0;
    g_dma_offset = 0;
}

void queue_dma()
{
    if (!g_params->callbacks.new_audio_available) return;

    advance(vi_position());
    if (!g_next_dma.empty()) return;

    const auto address = R4300::g_state.ai_register.ai_dram_addr & 0x00FFFFF8;
    const auto length = R4300::g_state.ai_register.ai_len & 0x0003FFF8;
    if (length == 0 || address >= sizeof(R4300::g_state.rdram)) return;

    const auto frames = std::min<size_t>(length, sizeof(R4300::g_state.rdram) - address) / sizeof(uint32_t);
    auto &dma = g_current_dma.empty() ? g_current_dma : g_next_dma;
    dma.resize(frames * 2);
    for (size_t i = 0; i < frames; ++i)
    {
        const auto stereo = R4300::g_state.rdram[address / sizeof(uint32_t) + i];
        dma[i * 2] = static_cast<int16_t>(stereo >> 16);
        dma[i * 2 + 1] = static_cast<int16_t>(stereo);
    }
}

void before_rate_change()
{
    if (!g_params->callbacks.new_audio_available) return;

    advance(vi_position());
    flush();
}

void on_vi()
{
    if (!g_params->callbacks.new_audio_available) return;

    advance(vi_units);
    flush();
    g_vi_position = 0;
}
} // namespace Core::AudioStream
