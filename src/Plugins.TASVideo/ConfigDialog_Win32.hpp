/*
 * Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <Common.Win32/Common.hpp>

namespace TASVideo
{
/*
 * \brief Provides a config dialog.
 */
namespace ConfigDialog
{
/*
 * \brief Shows the config dialog.
 * \param parent The parent window.
 */
void show(HWND parent);
} // namespace ConfigDialog
} // namespace TASVideo
