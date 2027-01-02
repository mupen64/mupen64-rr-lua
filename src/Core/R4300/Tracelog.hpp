/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>

namespace Core::Tracelog
{
/**
 * \brief Logs a dynarec-generated instruction
 */
void log_interp_ops();

/**
 * \brief Logs a pure interp instruction
 */
void log_pure(uint32_t address, uint32_t op);

inline std::atomic<bool> g_active{};

/// The pure interpreter checks this for every instruction, so it has to be inlined.
inline bool active()
{
    return g_active.load(std::memory_order_relaxed);
}

void start(std::filesystem::path path, bool binary, bool append);
void stop();
} // namespace Core::Tracelog
