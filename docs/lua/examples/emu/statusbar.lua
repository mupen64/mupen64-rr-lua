--
-- Copyright (c) 2027, Mupen64 Organization (https://mupen64.com)
--
-- SPDX-License-Identifier: GPL-2.0-or-later
--

emu.statusbar("a cool statusbar message")

emu.atinterval(function()
	if input.get().N then
		emu.statusbar("User just pressed the N key!")
	end
end)
