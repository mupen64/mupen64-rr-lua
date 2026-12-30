/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <lua/modules/Win32Global.hpp>

#include "Main.hpp"

// NOTE: The default os.exit implementation calls C++ destructors before closing the main window (WM_CLOSE +
// WM_DESTROY), thereby ripping the program apart for the remaining section of time until the exit, which causes
// extremely unpredictable crashes and an impossible program state. We therefore use our own softer os.exit.
void Win32Global::exit()
{
    // FIXME: Exit-code and close params are ignored
    PostMessage(g_main_ctx.hwnd, WM_CLOSE, 0, 0);
}
