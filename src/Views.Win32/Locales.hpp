/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Core/API.hpp>
#include <cstdint>
#include <string>

namespace Locales
{
/**
 * \brief Registers names for the built-in application actions.
 */
void register_app_actions();

/**
 * \brief Registers the texts that the core refers to by key, and the names of the ROM countries.
 */
void register_core();

/**
 * \brief Looks up a text from the core in the current locale and fills in its arguments.
 */
std::string resolve_core_text(const Core::LocalizedText &text);

/**
 * \brief Gets the name of a ROM's country in the current locale.
 * \param country_code The country code from the ROM header.
 */
std::string country_name(uint16_t country_code);
} // namespace Locales
