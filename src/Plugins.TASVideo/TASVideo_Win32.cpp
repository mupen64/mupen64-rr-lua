/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ConfigDialog_Win32.hpp"
#include "TASVideo.hpp"
#include <windows.h>

namespace BuiltinTAS::TASVideo
{
void show_renderer_error(M64RRSpec::WindowHandle parent)
{
    MessageBoxW(parent.hwnd(),
        L"TASVideo requires OpenGL ES 3.0 or desktop OpenGL 4.1 Core.\n\n"
        L"Update your graphics driver or use a different video plugin.",
        L"TASVideo", MB_OK | MB_ICONERROR);
}

EXPORT void CALL M64RRShowConfig(M64RRSpec::WindowHandle parent_window)
{
    ::TASVideo::ConfigDialog::show(parent_window.hwnd());
}
} // namespace BuiltinTAS::TASVideo
