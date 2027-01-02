/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ParityChecker.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>

#include <Common/FNV1A.hpp>

#include <Core.hpp>
#include <Memory/Savestates.hpp>
#include <Memory/ParityChecker.hpp>
#include <utility>
#include <vector>

namespace Core::ParityChecker
{
struct Context
{
    bool active;
    int32_t interval;
    uint64_t running;
    std::vector<std::pair<int32_t, uint64_t>> checkpoints;
};

static Context g_ctx;

void start(int32_t interval)
{
    if (g_ctx.active) return;
    g_ctx.active = true;
    g_ctx.interval = std::max(interval, 1);
    g_ctx.running = FNV1A::fnv_offset_basis;
    g_ctx.checkpoints.clear();
    g_params->log_info(std::format("[ParityChecker] Started (interval={} samples)", g_ctx.interval));
}

void stop()
{
    if (!g_ctx.active) [[likely]]
        return;

    g_ctx.active = false;

    g_params->log_info(
        std::format("[ParityChecker] Final hash: {:016x} ({} checkpoints)", g_ctx.running, g_ctx.checkpoints.size()));
}

void on_sample(int32_t sample)
{
    if (!g_ctx.active) [[likely]]
        return;

    if (sample % g_ctx.interval != 0) return;

    const auto result = Savestates::sync_hash([=](const uint64_t hash) {
        const auto running_span = std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(&hash), sizeof(hash));
        g_ctx.running = FNV1A::hash(running_span, g_ctx.running);
        g_ctx.checkpoints.emplace_back(sample, hash);
        g_params->log_info(std::format("[ParityChecker] sample {} -> {:016x}", sample, hash));
    });

    if (!result)
    {
        g_params->log_error("[ParityChecker] Failed to save savestate");
        return;
    }
}

bool active()
{
    return g_ctx.active;
}
} // namespace Core::ParityChecker
