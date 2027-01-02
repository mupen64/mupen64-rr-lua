/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstdint>

namespace Core::ParityChecker
{
/**
 * \brief A module that provides parity checking functionality based on a running hash of sync-determining emulator
 * state.
 */
void start(int32_t interval);
void stop();
void on_sample(int32_t sample);
bool active();
} // namespace Core::ParityChecker
