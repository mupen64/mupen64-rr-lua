/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

/**
 * A module responsible for online update checking.
 */
namespace UpdateChecker
{
/**
 * Checks for updates.
 * @param manual Whether the update check was initiated via a deliberate user interaction.
 */
void check(bool manual);
}; // namespace UpdateChecker
