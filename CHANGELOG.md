# 1.6.0

Mupen64 now requires SSE 4.1 hardware support to run.

## ✨ Features

- Overhauled the statusbar.
- Added ten rows of savestate slots (total of 100 slots).
- Added F3DEX3 microcode support to TASVideo.
- Added Lua script-owned window API.
- Added scoped hotkeys (with Lua API).
- Improved TASVideo widescreen support.
- Added more built-in 16:9 resolutions to TASVideo.
- Overhauled the piano roll to accept inputs from TASInput.
- Added tooltips to the TASVideo config dialog.
- Increased game refresh rate to match the monitor's when using TAS Video.
- Added a "Don't show again" button that silences toasts of a given type until a restart.
- Added an Overwrite in-place movie toggle for recording over existing input samples.
- Added a prompt to make Mupen64 the default app for .m64 movie files.
- Removed Lua presenter and lazy renderer initialization settings from the config dialog.
- Changed readonly option items in the config dialog to be grayed out instead of accompanied by a "deny" icon.
- Replaced on/off option item text in the config dialog and command palette with checkboxes.
- Improved A/V sync in captures.
- Added dark mode to multiple-choice dialogs.
- Improved the layout of the movie recording/playback dialog.
- Added seek string format help to the Seeker dialog.
- Overhauled the cheat dialog (with new import/export buttons).
- Added a drag-and-drop overlay to inform about supported file types.
- Added support for drag-and-dropping cheat files (`.cht`) onto Mupen.
- Improved command palette search.
- Removed the ability to try to continue from a crash (it worked in almost no cases anyway).
- Added `memory.readqword2`, `memory.writeqword2`, `memory.readdouble2`, and `memory.writedouble2`.
- Added icons for trusted/running states to the Lua instance list.
 
## 🐞 Bugfixes

- Fixed TASInput randomly ignoring inputs while emulation was running.
- Fixed certain actions (e.g. fast forwarD) staying pressed when their modifier is released while another modifier is held.
- Fixed certain settings not being saved when changed from outside the config dialog.
- Fixed Unicode text input and clipboard text in Lua scripts.
- Fixed Lua-created windows turning black when unfocused under Wine.
- Fixed the statusbar turning white after a Lua script resizes the main window under Wine.
- Fixed Lua graphics staying above other applications when Mupen is sent to the background under Wine.
- Fixed windows beeping at you when pressing keys in some cases.
- Fixed Alt and F10 not activating the main window's menu bar.
- Fixed screenshot overwriting when more than one is taken within a second.
- Fixed screenshots not respecting configured screenshot directory.
- Fixed movie backups losing inputs when loading an earlier savestate in read-write mode.
- Fixed movie backups overwriting each other when created within the same second.
- Fixed missing dpad down button in piano roll.
- Fixed Mupen sometimes staying around as a zombie process after closing.
- Fixed rombrowser entries for unreachable ROMs leaving ghost items.
- Fixed typing to select and highlight ROMs by name in the rombrowser.
- Fixed multi-line subtitles in toasts causing them to fill the window horizontally.
- Fixed captures started too early or right after savestate loads having buggy audio.
- Fixed inaccurate flipped rectangle rendering in TASVideo.
- Fixed certain text in Super Mario 64 (PAL) appearing garbled with TASVideo.
- Fixed scrolling dialogs having their text overflow due to improper scissor handling with TASVideo.
- Fixed TASVideo SM64 black bars hack sometimes failing during fade transitions.
- Fixed the generated STROOP config line causing STROOP to fail to attach to x64 Mupen processes.
- Fixed issues with framebuffer staleness related to savestates.
- Fixed a framebuffer emulation inaccuracy.
- Fixed assigning certain non-ASCII hotkeys (like `ä`) not working as expected.
- Fixed low contrast on option item changed indicators in dark mode.
- Fixed the option item editbox breaking when scrolling the settings list.
- Fixed inconsistent capitalization of option item names.
- Fixed various crashes related to the Lua painter API under wine.
- Fixed TASInput taking focus away from Mupen when appearing.
- Fixed the crash handler not triggering in certain cases.
- Potentially fixed spurious swapchain initialization errors on ROM start.

## ⚡ Performance

- Greatly improved end-to-end performance.
- Greatly improved general Lua performance.
- Improved Pure Interpreter core performance when breakpoints are present.
- Improved statusbar performance.
- Improved performance of the dynamic recompiler core (better code generation).
- Improved state save and load performance.
- Slightly improved TASRSP performance.

# 1.5.0-8

This release fixes some annoying bugs and adds new parameters to a Lua API.

## ✨ Features

- Added new `emu.get_pref` preferences ("caret_blink_time", "high_contrast", "reduced_motion")
- Added `dialogs.show_notification`

## 🐞 Bugfixes

- Fixed TASVideo crashing on certain romhacks (e.g. B3313 v0.7)
- Fixed crash when recompiling not-yet-reached blocks (affected `memory.recompile`)
- Fixed dark mode issues
