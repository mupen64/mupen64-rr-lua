--
-- Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

-- runs 60 times per second on Super Mario 64
emu.atvi(function()
	local vis = emu.framecount()
	print("VI number " .. vis)
end)
