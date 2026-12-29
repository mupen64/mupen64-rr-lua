/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

// Declares the core's text IDs and their English text so that lupdate picks them up.

#include <QtTranslation>

namespace
{
[[maybe_unused]] const char *const CORE_TEXT_IDS[] = {
    //% "Core"
    QT_TRID_NOOP("core.title.core"),
    //% "Demo"
    QT_TRID_NOOP("rom.country.demo"),
    //% "Beta"
    QT_TRID_NOOP("rom.country.beta"),
    //% "USA/Japan"
    QT_TRID_NOOP("rom.country.usa-japan"),
    //% "Germany"
    QT_TRID_NOOP("rom.country.germany"),
    //% "USA"
    QT_TRID_NOOP("rom.country.usa"),
    //% "France"
    QT_TRID_NOOP("rom.country.france"),
    //% "Italy"
    QT_TRID_NOOP("rom.country.italy"),
    //% "Japan"
    QT_TRID_NOOP("rom.country.japan"),
    //% "Spain"
    QT_TRID_NOOP("rom.country.spain"),
    //% "Australia"
    QT_TRID_NOOP("rom.country.australia"),
    //% "Europe"
    QT_TRID_NOOP("rom.country.europe"),
    //% "Unknown ({})"
    QT_TRID_NOOP("rom.country.unknown"),
    //% "Critical Error"
    QT_TRID_NOOP("core.title.critical-error"),
    //% "Savestate"
    QT_TRID_NOOP("core.title.savestate"),
    //% "VCR"
    QT_TRID_NOOP("core.title.vcr"),
    //% "Cancel"
    QT_TRID_NOOP("core.choice.cancel"),
    //% "Close ROM"
    QT_TRID_NOOP("core.choice.close-rom"),
    //% "Continue"
    QT_TRID_NOOP("core.choice.continue"),
    //% "A floating point exception has occurred in the core. This error is likely unrecoverable.\n\n{} (PC = {})"
    //% "\n\nHow would you like to proceed?"
    QT_TRID_NOOP("core.float.exception"),
    //% "Operation on denormal or NaN"
    QT_TRID_NOOP("core.float.operation-denormal"),
    //% "Operation on denormal or NaN: {}"
    QT_TRID_NOOP("core.float.operation-denormal-arg"),
    //% "Float operation resulted in NaN"
    QT_TRID_NOOP("core.float.result-nan"),
    //% "Out-of-range float conversion"
    QT_TRID_NOOP("core.float.out-of-range-conversion"),
    //% "Unknown error"
    QT_TRID_NOOP("core.error.unknown"),
    //% "A critical emulation error has occurred: {}.\n\nEmulation will now stop."
    QT_TRID_NOOP("core.error.critical-emulation"),
    //% "Executed NI. See logs for more information"
    QT_TRID_NOOP("core.error.executed-ni"),
    //% "Unknown MTC0 write to register {}"
    QT_TRID_NOOP("core.error.unknown-mtc0-write"),
    //% "Unknown SI DMA PIF address {}"
    QT_TRID_NOOP("core.error.unknown-si-dma-pif-address"),
    //% "Invalid SI register contents during DMA write"
    QT_TRID_NOOP("core.error.invalid-si-register-dma-write"),
    //% "Invalid SI register contents during DMA read"
    QT_TRID_NOOP("core.error.invalid-si-register-dma-read"),
    //% "Reading SC_REGD is not supported by the RCP"
    QT_TRID_NOOP("core.error.read-sc-regd-not-supported"),
    //% "Unknown FlashRAM command with mode {}"
    QT_TRID_NOOP("core.error.unknown-flashram-mode"),
    //% "Unknown FlashRAM DMA read mode {}"
    QT_TRID_NOOP("core.error.unknown-flashram-dma-read"),
    //% "Interrupt pool exhausted"
    QT_TRID_NOOP("core.error.interrupt-pool-exhausted"),
    //% "Delay slot TLB refill exception"
    QT_TRID_NOOP("core.error.delay-slot-tlb-refill"),
    //% "TLB invalid exception"
    QT_TRID_NOOP("core.error.tlb-invalid"),
    //% "XTLB refill exception"
    QT_TRID_NOOP("core.error.xtlb-refill"),
    //% "TLB modification exception"
    QT_TRID_NOOP("core.error.tlb-mod"),
    //% "Integer overflow exception"
    QT_TRID_NOOP("core.error.integer-overflow"),
    //% "Coprocessor unusable exception"
    QT_TRID_NOOP("core.error.coprocessor-unusable"),
    //% "Attempted to prefetch unmapped memory at {}"
    QT_TRID_NOOP("core.error.prefetch-unmapped-memory"),
    //% "The savestate was created on a ROM with hash {}, but is being loaded on another ROM.\r\nThe emulator may "
    //% "crash. Are you sure you want to continue?"
    QT_TRID_NOOP("core.savestate.hash-mismatch"),
    //% "Failed to restore movie: {} Loading the savestate might desynchronize the movie.\r\nAre you sure you want to "
    //% "continue?"
    QT_TRID_NOOP("core.savestate.movie-restore-warning"),
    //% "The savestate is not from this movie."
    QT_TRID_NOOP("core.savestate.movie-restore-not-from-movie"),
    //% "The savestate frame is outside the movie's bounds."
    QT_TRID_NOOP("core.savestate.movie-restore-invalid-frame"),
    //% "The savestate freeze buffer format is invalid."
    QT_TRID_NOOP("core.savestate.movie-restore-invalid-format"),
    //% "An unknown error occurred."
    QT_TRID_NOOP("core.savestate.movie-restore-unknown-error"),
    //% "The savestate is not from a movie. Loading it might desynchronize the movie.\r\nAre you sure you want to "
    //% "continue?"
    QT_TRID_NOOP("core.savestate.not-from-movie-warning"),
    //% "Warning: An active controller in the input plugin is set to accept \"Raw Data\". This can cause issues when "
    //% "recording and playing movies."
    QT_TRID_NOOP("core.vcr.raw-input-warning"),
    //% "Failed to save seek savestate at frame {}."
    QT_TRID_NOOP("core.vcr.seek-save-failed"),
    //% "Failed to reset the ROM when starting recording from the beginning.\nRecording will be stopped."
    QT_TRID_NOOP("core.vcr.record-reset-failed"),
    //% "Failed to reset the ROM when starting playback from the beginning.\nPlayback will be stopped."
    QT_TRID_NOOP("core.vcr.playback-reset-failed"),
    //% "Failed to reset the ROM following a user-invoked reset."
    QT_TRID_NOOP("core.vcr.user-reset-failed"),
    //% "Failed to reset the ROM following a movie-invoked reset.\nPlayback will be stopped."
    QT_TRID_NOOP("core.vcr.movie-reset-failed"),
    //% "The seek passed its target frame without stopping. This incident was logged; "
    //% "please report it with the log file."
    QT_TRID_NOOP("core.vcr.seek-exceeded"),
    //% "Failed to save a savestate while starting recording.\nRecording will be stopped."
    QT_TRID_NOOP("core.vcr.record-save-state-failed"),
    //% "Failed to load a savestate while starting playback.\nPlayback will be stopped."
    QT_TRID_NOOP("core.vcr.playback-load-state-failed"),
    //% "Failed to load the seek savestate."
    QT_TRID_NOOP("core.vcr.seek-load-state-failed"),
    //% "The seek savestate interval cannot be 0 when seeking backwards during recording."
    QT_TRID_NOOP("core.vcr.zero-seek-interval"),
    //% "Controller {} is disabled by the input plugin but enabled in the movie. Playback cannot start."
    QT_TRID_NOOP("core.vcr.controller-disabled-mismatch"),
    //% "Controller {} is enabled by the input plugin but disabled in the movie. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.controller-extra"),
    //% "Controller {} has a Memory Pak in the movie. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.controller-missing-mempak"),
    //% "Controller {} has a Rumble Pak in the movie. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.controller-missing-rumblepak"),
    //% "Controller {} has no Memory Pak or Rumble Pak in the movie. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.controller-extra-pak"),
    //% "The movie is from a newer version of Mupen64. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.newer-movie-format-warning"),
    //% "The movie predates the extended format but contains data in an extended section. The movie may be corrupted. "
    //% "Are you sure you want to continue?"
    QT_TRID_NOOP("core.vcr.old-extended-data-warning"),
    //% "This movie has an associated cheat file that could not be loaded. Playback might desynchronize."
    QT_TRID_NOOP("core.vcr.cheat-load-warning"),
    //% "Switch ROM"
    QT_TRID_NOOP("core.vcr.choice.switch-rom"),
    //% "Play Anyway"
    QT_TRID_NOOP("core.vcr.choice.play-anyway"),
    //% "The movie was recorded on ROM '{}', but is being played back on '{}'. "
    //% "Playback might desynchronize. How do you want to continue?"
    QT_TRID_NOOP("core.vcr.rom-name-mismatch"),
    //% "The movie was recorded on a {} ROM, but is being played back on {}. "
    //% "Playback might desynchronize. How do you want to continue?"
    QT_TRID_NOOP("core.vcr.rom-country-mismatch"),
    //% "The movie was recorded with ROM CRC {}, but the current ROM has CRC {}. "
    //% "Playback might desynchronize. How do you want to continue?"
    QT_TRID_NOOP("core.vcr.rom-crc-mismatch"),
    //% "The movie has different synchronization characteristics than expected:\n{}\nPlayback might desynchronize."
    QT_TRID_NOOP("core.vcr.sync-settings-mismatch.1"),
    //% "The movie has different synchronization characteristics than "
    //% "expected:\n{}\n{}\nPlayback might desynchronize."
    QT_TRID_NOOP("core.vcr.sync-settings-mismatch.2"),
    //% "The movie has different synchronization characteristics than "
    //% "expected:\n{}\n{}\n{}\nPlayback might desynchronize."
    QT_TRID_NOOP("core.vcr.sync-settings-mismatch.3"),
    //% "The movie has different synchronization characteristics than "
    //% "expected:\n{}\n{}\n{}\n{}\nPlayback might desynchronize."
    QT_TRID_NOOP("core.vcr.sync-settings-mismatch.4"),
    //% "The movie has different synchronization characteristics than "
    //% "expected:\n{}\n{}\n{}\n{}\n{}\nPlayback might desynchronize."
    QT_TRID_NOOP("core.vcr.sync-settings-mismatch.5"),
    //% "{} was not specified in the movie."
    QT_TRID_NOOP("core.vcr.sync.bool-not-specified"),
    //% "C.EQ.S correctness was not specified in the movie. Interpreter and Pure Interpreter cores always treat it as "
    //% "enabled."
    QT_TRID_NOOP("core.vcr.sync.ceqs-not-specified-interpreter"),
    //% "{} was {} in the movie, but {} in the emulator."
    QT_TRID_NOOP("core.vcr.sync.bool-mismatch"),
    //% "C.EQ.S correctness was {} in the movie, but {} in the emulator. Interpreter and Pure Interpreter cores "
    //% "always treat it as enabled."
    QT_TRID_NOOP("core.vcr.sync.ceqs-mismatch-interpreter"),
    //% "{} was not specified in the movie."
    QT_TRID_NOOP("core.vcr.sync.value-not-specified"),
    //% "{} was {} in the movie, but {} in the emulator."
    QT_TRID_NOOP("core.vcr.sync.value-mismatch"),
    //% "enabled"
    QT_TRID_NOOP("core.vcr.sync.enabled"),
    //% "disabled"
    QT_TRID_NOOP("core.vcr.sync.disabled"),
    //% "WiiVC mode"
    QT_TRID_NOOP("core.vcr.sync.wii-vc-mode"),
    //% "C.EQ.S correctness"
    QT_TRID_NOOP("core.vcr.sync.ceqs-correctness"),
    //% "RDP completion accuracy"
    QT_TRID_NOOP("core.vcr.sync.rdp-completion-accuracy"),
    //% "CPU counter factor"
    QT_TRID_NOOP("core.vcr.sync.cpu-counter-factor"),
    //% "RCP lag factor"
    QT_TRID_NOOP("core.vcr.sync.rcp-lag-factor"),
    //% "Seek operation 1 failed."
    QT_TRID_NOOP("core.summercart.seek-error-1"),
    //% "Seek operation 2 failed."
    QT_TRID_NOOP("core.summercart.seek-error-2"),
    //% "Read error."
    QT_TRID_NOOP("core.summercart.read-error"),
    //% "Invalid VHD file."
    QT_TRID_NOOP("core.summercart.invalid-vhd"),
    //% "Invalid VHD type: a fixed disk is required."
    QT_TRID_NOOP("core.summercart.invalid-vhd-type"),
    //% "Could not open the SD image file."
    QT_TRID_NOOP("core.summercart.open-image-failed"),
    //% "Could not open the SD state file."
    QT_TRID_NOOP("core.summercart.open-state-failed"),
    //% "Could not allocate a buffer."
    QT_TRID_NOOP("core.summercart.allocate-buffer-failed"),
    //% "SD read error"
    QT_TRID_NOOP("core.summercart.read-title"),
    //% "SD write error"
    QT_TRID_NOOP("core.summercart.write-title"),
    //% "Save error"
    QT_TRID_NOOP("core.summercart.save-title"),
    //% "Load error"
    QT_TRID_NOOP("core.summercart.load-title"),
};
} // namespace
