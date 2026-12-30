/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <array>
#include <atomic>
#include <cstddef>

#include <Core/Types.hpp>

namespace LuaCore
{
/**
 * \brief Controller data shared by all scripts.
 */
struct ControllerState
{
    static constexpr size_t port_count = 4;

    // The inputs most recently polled by the core. Can be accessed from any thread.
    std::array<std::atomic<Core::CoreButtons>, port_count> last{};

    // Inputs set by scripts, which replace the next polled ones if the port is overridden.
    std::array<Core::CoreButtons, port_count> overrides{};
    std::array<bool, port_count> overridden{};

    // The number of dispatched atinput events.
    size_t input_count{};
};
} // namespace LuaCore
