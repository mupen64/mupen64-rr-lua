# 1.6.0

This release adds many quality-of-life features, and massively improves performance throughout the app.

This release's changes to the x64 dynamic recompiler are based primarily on the "new dynarec" of [Mupen64Plus](https://github.com/mupen64plus/mupen64plus-core).
Many thanks to its creator, Ari64, maintainers Gillou68310 and bsmiles32, and all contributors who have worked on it since.

Mupen64 now requires an SSE 4.1-capable CPU to run.

## ✨ Features

- Added an Overwrite in-place movie toggle for recording over existing input samples.
- Added a Branch Movie action, which continues the current movie in a new numbered copy.
- Added ten rows of savestate slots (total of 100 slots).
- Added scoped hotkeys (with Lua API).
- Added holding Shift to keep the command palette open after invoking an action or changing an option.
- Added Lua script-owned window API.
- Added F3DEX3 microcode support to TASVideo.
- Overhauled the piano roll to accept inputs from TASInput.
- Added `memory.readqword2`, `memory.writeqword2`, `memory.readdouble2`, and `memory.writedouble2`.
- Added support for drag-and-dropping cheat files (`.cht`) onto Mupen.
- Added a "Don't show again" button that silences toasts of a given type until a restart.
- Added a "More..." button to the config dialog with "Open config folder" and "Reset all settings" options.
- Removed the "Reset all to default" context menu option from the config dialog in favor of the "Reset all settings" option.
- Added a prompt to make Mupen64 the default app for .m64 movie files.
- Added a warning to the movie playback dialog when the movie's author or description will be modified.
- Added seek string format help to the Seeker dialog.
- Added a drag-and-drop overlay to inform about supported file types.
- Added icons for trusted/running states to the Lua instance list.
- Added tooltips to the TASVideo config dialog.
- Added dark mode to multiple-choice dialogs.
- Improved A/V sync in captures.
- Increased game refresh rate to match the monitor's when using TAS Video.
- Improved TASVideo widescreen support.
- Added more built-in 16:9 resolutions to TASVideo.
- Overhauled the statusbar.
- Overhauled the cheat dialog (with new import/export buttons).
- Overhauled the ROM country icons in the rombrowser.
- Overhauled the TASInput combo panel.
- Improved command palette search.
- Improved the layout of the movie recording/playback dialog.
- Replaced on/off option item text in the config dialog and command palette with checkboxes.
- Changed readonly option items in the config dialog to be grayed out instead of accompanied by a "deny" icon.
- Replaced individual accuracy options with Legacy and Modern modes.
- Added a statusbar indicator for movie sync.
- Removed the ability to try to continue from a crash (it worked in almost no cases anyway).
- Removed Lua presenter and lazy renderer initialization settings from the config dialog.
- Removed the ability to change WiiVC mode while a ROM is running.
- Changed the Interpreter and Pure Interpreter cores to compare NaNs with C.EQ.S inaccurately in Legacy mode, like the dynamic recompiler. They used to always be accurate.
- Removed the x86 dynamic recompiler.
- Changed seeking backwards during playback with seek savestates disabled to rewind to the movie start instead of restarting the emulator.
- Added support for seeking backwards during recording with seek savestates disabled.
- Added support for editing inputs in the Piano Roll with seek savestates disabled.

## 🐞 Bugfixes

- Fixed playing a movie with an empty author or description from the playback dialog writing "(unspecified)" into it.
- Fixed movie backups losing inputs when loading an earlier savestate in read-write mode.
- Fixed movie backups overwriting each other when created within the same second.
- Fixed movies playing back with the cheats of the previous movie when started during its playback.
- Fixed the titlebar briefly losing the movie name when restarting or switching movies.
- Fixed cheat changes being ignored after switching from movie playback to recording.
- Fixed an input getting lost when continuing recording while a script handles the current frame.
- Fixed TASInput randomly ignoring inputs while emulation was running.
- Fixed various crashes related to the Lua painter API under wine.
- Potentially fixed spurious swapchain initialization errors on ROM start.
- Fixed issues with framebuffer staleness related to savestates.
- Fixed savestate actions sometimes taking effect a frame late while emulation is running.
- Fixed savestates with an invalid interrupt queue, as written by some external tools, freezing emulation after loading.
- Fixed a framebuffer emulation inaccuracy.
- Fixed the crash handler not triggering in certain cases.
- Fixed Mupen sometimes staying around as a zombie process after closing.
- Fixed screenshot overwriting when more than one is taken within a second.
- Fixed screenshots not respecting configured screenshot directory.
- Fixed certain settings not being saved when changed from outside the config dialog.
- Fixed captures started too early or right after savestate loads having buggy audio.
- Fixed emulation running on for a moment instead of waiting for operations like starting a capture to finish.
- Fixed captures missing their first frame when started while the game is running.
- Fixed the last frames of a capture being drawn while the game was still running.
- Fixed certain actions (e.g. fast forwarD) staying pressed when their modifier is released while another modifier is held.
- Fixed the generated STROOP config line causing STROOP to fail to attach to x64 Mupen processes.
- Fixed Unicode text input and clipboard text in Lua scripts.
- Fixed Lua-created windows turning black when unfocused under Wine.
- Fixed Lua graphics staying above other applications when Mupen is sent to the background under Wine.
- Fixed the statusbar turning white after a Lua script resizes the main window under Wine.
- Fixed TASInput taking focus away from Mupen when appearing.
- Fixed missing dpad down button in piano roll.
- Fixed inaccurate flipped rectangle rendering in TASVideo.
- Fixed certain text in Super Mario 64 (PAL) appearing garbled with TASVideo.
- Fixed scrolling dialogs having their text overflow due to improper scissor handling with TASVideo.
- Fixed TASVideo SM64 black bars hack sometimes failing during fade transitions.
- Fixed assigning certain non-ASCII hotkeys (like `ä`) not working as expected.
- Fixed the option item editbox breaking when scrolling the settings list.
- Fixed typing to select and highlight ROMs by name in the rombrowser.
- Fixed rombrowser entries for unreachable ROMs leaving ghost items.
- Fixed Alt and F10 not activating the main window's menu bar.
- Fixed windows beeping at you when pressing keys in some cases.
- Fixed multi-line subtitles in toasts causing them to fill the window horizontally.
- Fixed low contrast on option item changed indicators in dark mode.
- Fixed inconsistent capitalization of option item names.
- Fixed the FPS and VI/s counters fluctuating excessively, especially during fast-forward and after unpausing.
- Fixed emulation running slightly below full speed when some frames take too long to emulate.
- Fixed very low speed modifiers (below about 3%) causing emulation to run at unlimited speed.
- Fixed incorrect SM64 texture environment mapping in TASVideo (BoB bubbles, Metal Mario, etc...). 
- Fixed crafted ROMs, savestates and movies being able to corrupt the emulator's memory, read it from the game, or write save files outside the saves folder.

## ⚡ Performance

- Greatly improved end-to-end performance.
- Improved performance of the dynamic recompiler core (better code generation).
- Improved performance of the dynamic recompiler core in WiiVC mode.
- Moved Lua to a dedicated thread.
- Moved game and overlay rendering to a dedicated thread.
- Improved video capture performance, most of all in the hybrid capture mode and with the VFW encoder.
- Improved state save and load performance.
- Improved Pure Interpreter core performance when breakpoints are present.
- Slightly improved TASRSP performance.
- Improved statusbar performance.
- Improved performance of the Lua painter API.

# 1.5.0-8

This release fixes some annoying bugs and adds new parameters to a Lua API.

## ✨ Features

- Added new `emu.get_pref` preferences ("caret_blink_time", "high_contrast", "reduced_motion")
- Added `dialogs.show_notification`

## 🐞 Bugfixes

- Fixed TASVideo crashing on certain romhacks (e.g. B3313 v0.7)
- Fixed crash when recompiling not-yet-reached blocks (affected `memory.recompile`)
- Fixed dark mode issues
