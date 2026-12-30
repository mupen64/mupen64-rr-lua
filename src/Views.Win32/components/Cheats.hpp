/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <filesystem>
#include <vector>
#include <Core/Types.hpp>

/**
 * \brief A module responsible for implementing frontend components for the cheat feature.
 */
namespace Cheats
{
/**
 * \brief Shows the cheats dialog
 */
void show();

/**
 * \brief Appends cheats from a file to the current cheat list.
 */
bool import_file(const std::filesystem::path &path, std::vector<Core::CoreCheat> *imported = nullptr);
} // namespace Cheats
