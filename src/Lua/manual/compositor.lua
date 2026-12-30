--
-- Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

local main = emu.main_window()
local original = main:size()
main:resize(original.x + 120, original.y + 80)
emu.atstop(function()
    main:resize(original.x, original.y)
end)

local extra = emu.create_window({ id = 'Compositor test', size = { x = 200, y = 80 } })

local function bar(p, x)
    p:begin_path()
    p:rect({ x = x, y = 8, w = 24, h = 64 })
    p:fill({ r = 1, g = 0, b = 0, a = 0.5 })
end

painter.set_target_fps(10)
local frame = 0
main:atpaint(function()
    frame = frame + 1
    local p = painter.current()
    p:clear({ r = 0, g = 0, b = 0, a = 0 })
    bar(p, frame * 4 % 160)
end)

emu.atupdatescreen(function()
    wgui.fillrect(16, 16, 64, 64, 0, 255, 0)
    wgui.fillrect(32, 32, 48, 48, 255, 0, 255)
end)

local ticks = 0
extra:atpaint(function()
    ticks = ticks + 1
    if ticks == 60 then extra:resize(240, 100) end
    local p = painter.current()
    p:clear({ r = 0, g = 0, b = 1, a = 1 })
    bar(p, ticks % 160)
end)
