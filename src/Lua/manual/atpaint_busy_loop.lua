--
-- Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

emu.main_window():atpaint(function()
    local deadline = os.clock() + 0.2
    while os.clock() < deadline do
    end
end)

emu.atvi(function()
end)
