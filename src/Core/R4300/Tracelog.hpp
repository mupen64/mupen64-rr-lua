/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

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
void log_pure();

bool active();

void start(std::filesystem::path path, bool binary, bool append);
void stop();
} // namespace Core::Tracelog
