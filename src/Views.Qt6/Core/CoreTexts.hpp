/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Core/API.hpp"
#include <QString>
#include <cstdint>

/**
 * \brief Looks up a text from the core in the current language and fills in its arguments.
 */
QString resolveCoreText(const Core::LocalizedText &text);

/**
 * \brief Gets the name of a ROM's country in the current language.
 * \param countryCode The country code from the ROM header.
 */
QString countryName(uint16_t countryCode);
