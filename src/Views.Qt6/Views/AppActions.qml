/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as Dialogs

import Mupen64.Actions
import Mupen64.Core
import Mupen64.Utils

// The app's built-in actions and menus. Keys match the Windows frontend's, so scripts see the same paths.
EmuActionManager {
    id: root

    required property EmuContext core
    required property SettingsCore settingsCore
    required property DialogService dialogService
    required property ConfigWindow winConfig
    property ApplicationWindow winLua: null

    property bool menuOpen: false

    // FILE
    // ================================

    EmuMenu {
        //% "File"
        key: QT_TRID_NOOP("mupen64.file")
    }
    EmuAction {
        //% "Load ROM..."
        key: QT_TRID_NOOP("mupen64.file.load-rom")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+O" }
        onPressed: diaOpenRom.open()
    }
    EmuAction {
        //% "Close ROM"
        key: QT_TRID_NOOP("mupen64.file.close-rom")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+W" }
        enabled: root.core.launched
        onPressed: root.core.closeROM()
    }
    EmuAction {
        //% "Reset ROM"
        key: QT_TRID_NOOP("mupen64.file.reset-rom")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+R" }
        enabled: root.core.launched
        onPressed: root.core.resetROM(false, true)
    }

    // EMULATION (PAUSE/SPEED)
    // ================================

    EmuMenu {
        //% "Emulation"
        key: QT_TRID_NOOP("mupen64.emulation")
    }
    EmuAction {
        id: actPause
        //% "Pause"
        key: QT_TRID_NOOP("mupen64.emulation.pause")
        type: EmuAction.Toggle
        defaultShortcuts: EmuShortcut { combo: "Pause" }
        enabled: root.core.launched
        onPressed: active = !active
    }
    EmuAction {
        //% "Speed Down"
        key: QT_TRID_NOOP("mupen64.emulation.speed-down")
        // note: Qt represents numpad keys as "Num+[key]"
        // e.g. numpad 0 -> "Num+0"
        defaultShortcuts: EmuShortcut { combo: "Num+-" }
        enabled: root.core.launched
        onPressed: root.core.speedModifier -= 5
    }
    EmuAction {
        //% "Speed Up"
        key: QT_TRID_NOOP("mupen64.emulation.speed-up")
        defaultShortcuts: EmuShortcut { combo: "Num++" }
        enabled: root.core.launched
        onPressed: root.core.speedModifier += 5
    }
    EmuAction {
        //% "Reset Speed"
        key: QT_TRID_NOOP("mupen64.emulation.reset-speed")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Num++" }
        enabled: root.core.launched
        onPressed: root.core.speedModifier = 100
    }
    EmuAction {
        id: actFastForward
        //% "Fast Forward"
        key: QT_TRID_NOOP("mupen64.emulation.fast-forward")
        type: EmuAction.Hold
        defaultShortcuts: EmuShortcut { combo: "`" }
        enabled: root.core.launched
        onPressed: active = true
        onReleased: active = false
    }
    EmuAction {
        id: actGSButton
        //% "GS Button"
        key: QT_TRID_NOOP("mupen64.emulation.gs-button")
        type: EmuAction.Hold
        sep: true
        defaultShortcuts: EmuShortcut { combo: "G" }
        enabled: root.core.launched
        onPressed: active = true
        onReleased: active = false
    }

    // EMULATION (FRAME ADVANCE)
    // ================================

    EmuAction {
        //% "Frame Advance"
        key: QT_TRID_NOOP("mupen64.emulation.frame-advance")
        defaultShortcuts: EmuShortcut { combo: "Num+5" }
        enabled: root.core.launched
        onPressed: {
            actPause.active = true;
            root.core.frameAdvance(1);
        }
    }
    EmuAction {
        id: actMultiFrameAdvance
        property int frameCount: 0

        //% "Multi-Frame Advance"
        key: QT_TRID_NOOP("mupen64.emulation.multi-frame-advance")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Num+5" }
        enabled: root.core.launched
        onPressed: {
            if (frameCount == 0)
                return;
            actPause.active = true;
            root.core.frameAdvance(frameCount);
        }
    }
    EmuAction {
        //% "Multi-Frame Advance +1"
        key: QT_TRID_NOOP("mupen64.emulation.multi-frame-advance-increment")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Q" }
        enabled: root.core.launched
        onPressed: {
            // TODO: should this be capped?
            actMultiFrameAdvance.frameCount += 1;
        }
    }
    EmuAction {
        //% "Multi-Frame Advance -1"
        key: QT_TRID_NOOP("mupen64.emulation.multi-frame-advance-decrement")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+E" }
        enabled: root.core.launched
        onPressed: {
            if (actMultiFrameAdvance.frameCount > 0)
                actMultiFrameAdvance.frameCount -= 1;
        }
    }
    EmuAction {
        //% "Multi-Frame Advance Reset"
        key: QT_TRID_NOOP("mupen64.emulation.multi-frame-advance-reset")
        sep: true
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Shift+E" }
        enabled: root.core.launched
        onPressed: {
            // TODO: supply this from config
            actMultiFrameAdvance.frameCount = 0;
        }
    }

    // EMULATION (SAVESTATES)
    // ================================

    EmuMenu {
        //% "Save State"
        key: QT_TRID_NOOP("mupen64.emulation.save-state")
    }
    EmuAction {
        //% "Save Current Slot"
        key: QT_TRID_NOOP("mupen64.emulation.save-state.save-current-slot")
        defaultShortcuts: EmuShortcut { combo: "I" }
        enabled: root.core.launched
        onPressed: root.core.saveSlot(priv.currentSlot)
    }
    EmuAction {
        //% "Save as File..."
        key: QT_TRID_NOOP("mupen64.emulation.save-state.save-as-file")
        sep: true
        enabled: root.core.launched
        onPressed: diaSaveState.open()
    }
    EmuActionRepeater {
        model: 10
        EmuAction {
            id: saveSlot
            required property int index
            key: `mupen64.emulation.save-state.save-slot-${index + 1}`
            //% "Slot %1"
            text: qsTrId("mupen64.emulation.save-state.slot-n").arg(root.core.savestateSlotOffset + index + 1)
            defaultShortcuts: EmuShortcut {
                combo: "Shift+" + ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0"][saveSlot.index]
            }
            enabled: root.core.launched
            onPressed: {
                priv.currentSlot = index;
                root.core.saveSlot(index);
            }
        }
    }

    EmuMenu {
        //% "Load State"
        key: QT_TRID_NOOP("mupen64.emulation.load-state")
    }
    EmuAction {
        //% "Load Current Slot"
        key: QT_TRID_NOOP("mupen64.emulation.load-state.load-current-slot")
        defaultShortcuts: EmuShortcut { combo: "P" }
        enabled: root.core.launched
        onPressed: root.core.loadSlot(priv.currentSlot)
    }
    EmuAction {
        //% "Load from File..."
        key: QT_TRID_NOOP("mupen64.emulation.load-state.load-from-file")
        sep: true
        enabled: root.core.launched
        onPressed: diaLoadState.open()
    }
    EmuActionRepeater {
        model: 10
        EmuAction {
            id: loadSlot
            required property int index
            key: `mupen64.emulation.load-state.load-slot-${index + 1}`
            //% "Slot %1"
            text: qsTrId("mupen64.emulation.load-state.slot-n").arg(root.core.savestateSlotOffset + index + 1)
            defaultShortcuts: EmuShortcut {
                combo: ["F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10"][loadSlot.index]
            }
            enabled: root.core.launched
            onPressed: {
                priv.currentSlot = index;
                root.core.loadSlot(index);
            }
        }
    }

    EmuMenu {
        //% "Current State Slot"
        key: QT_TRID_NOOP("mupen64.emulation.current-state-slot")
    }
    EmuActionRepeater {
        model: 10
        EmuAction {
            id: selectSlot
            required property int index
            key: `mupen64.emulation.current-state-slot.slot-${index + 1}`
            //% "Slot %1"
            text: qsTrId("mupen64.emulation.current-state-slot.slot-n").arg(root.core.savestateSlotOffset + index + 1)
            type: EmuAction.Toggle
            active: index === priv.currentSlot
            sep: index === 9
            defaultShortcuts: EmuShortcut {
                combo: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0"][selectSlot.index]
            }
            enabled: root.core.launched
            onPressed: priv.currentSlot = index
        }
    }
    EmuAction {
        //% "Savestate Row Down"
        key: QT_TRID_NOOP("mupen64.emulation.current-state-slot.savestate-row-down")
        defaultShortcuts: EmuShortcut { combo: "Shift+Down" }
        enabled: root.core.launched
        onPressed: root.core.moveSavestateRow(true)
    }
    EmuAction {
        //% "Savestate Row Up"
        key: QT_TRID_NOOP("mupen64.emulation.current-state-slot.savestate-row-up")
        defaultShortcuts: EmuShortcut { combo: "Shift+Up" }
        enabled: root.core.launched
        onPressed: root.core.moveSavestateRow(false)
    }

    // OPTIONS
    // ================================

    EmuMenu {
        //% "Options"
        key: QT_TRID_NOOP("mupen64.options")
    }
    EmuAction {
        //% "Settings..."
        key: QT_TRID_NOOP("mupen64.options.settings")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+S" }
        onPressed: root.winConfig.show()
    }

    // MOVIE
    // ================================

    EmuMenu {
        //% "Movie"
        key: QT_TRID_NOOP("mupen64.movie")
    }
    EmuAction {
        //% "Start Movie Recording"
        key: QT_TRID_NOOP("mupen64.movie.start-movie-recording")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Shift+R" }
        enabled: root.core.launched
        onPressed: diaMovieRecord.show()
    }
    EmuAction {
        //% "Start Movie Playback"
        key: QT_TRID_NOOP("mupen64.movie.start-movie-playback")
        sep: true
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Shift+P" }
        onPressed: diaMoviePlayback.show()
    }
    EmuAction {
        //% "Stop Movie"
        key: QT_TRID_NOOP("mupen64.movie.stop-movie")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Shift+C" }
        enabled: root.core.launched
        onPressed: root.core.vcrStopAll()
    }
    EmuAction {
        //% "Create Movie Backup"
        key: QT_TRID_NOOP("mupen64.movie.create-movie-backup")
        sep: true
        defaultShortcuts: EmuShortcut { combo: "Ctrl+Shift+B" }
        enabled: root.core.launched
        onPressed: root.core.vcrWriteBackup()
    }
    EmuAction {
        id: actVcrLoopPlayback
        //% "Loop Movie Playback"
        key: QT_TRID_NOOP("mupen64.movie.loop-movie-playback")
        type: EmuAction.Toggle
        defaultShortcuts: EmuShortcut { combo: "Shift+L" }
        onPressed: active = !active
    }
    EmuAction {
        id: actVcrReadonly
        //% "Read-Only"
        key: QT_TRID_NOOP("mupen64.movie.read-only")
        type: EmuAction.Toggle
        defaultShortcuts: EmuShortcut { combo: "Shift+R" }
        onPressed: active = !active
    }
    EmuAction {
        id: actVcrOverwriteInPlace
        //% "Overwrite in-place"
        key: QT_TRID_NOOP("mupen64.movie.overwrite-in-place")
        type: EmuAction.Toggle
        onPressed: active = !active
    }
    EmuAction {
        id: actVcrWaitAtEnd
        //% "Wait at End"
        key: QT_TRID_NOOP("mupen64.movie.wait-at-movie-end")
        type: EmuAction.Toggle
        onPressed: active = !active
    }

    // LUA
    // ================================

    EmuMenu {
        //% "Lua"
        key: QT_TRID_NOOP("mupen64.lua-script")
    }
    EmuAction {
        //% "Script Manager..."
        key: QT_TRID_NOOP("mupen64.lua-script.show-instances")
        defaultShortcuts: EmuShortcut { combo: "Ctrl+L" }
        onPressed: {
            if (root.winLua)
                root.winLua.show();
        }
    }

    // Everything that isn't an action or menu: the manager's default property only takes those.
    readonly property list<QtObject> auxiliary: [
        QtObject {
            id: priv
            property int currentSlot: 0
            function showDialogForError(result) {
                let message = CoreResult.message(result);
                if (message == null)
                    return;

                let title = `${message.module} Error ${result}`;
                root.dialogService.queueInfoDialog(-1, title, message.error, CoreMessageTone.Error);
            }
        },

        // Dialogs
        // ================================

        Dialogs.FileDialog {
            id: diaOpenRom
            //% "Load ROM..."
            title: qsTrId("dialogs.load-rom.title")
            fileMode: Dialogs.FileDialog.OpenFile
            //% "N64 ROMs"
            nameFilters: [`${qsTrId("formats.rom")} (*.n64 *.z64 *.v64 *.rom)`]
            onAccepted: {
                let path = Paths.toLocalFile(selectedFile);
                root.core.startROM(path);
            }
        },
        Dialogs.FileDialog {
            id: diaLoadState
            //% "Load State..."
            title: qsTrId("dialogs.load-state.title")
            fileMode: Dialogs.FileDialog.OpenFile
            //% "Savestates"
            nameFilters: [`${qsTrId("formats.state")} (*.st *.savestate *.st? *.st??)`]
            onAccepted: {
                let path = Paths.toLocalFile(selectedFile);
                root.core.loadFile(path);
            }
        },
        Dialogs.FileDialog {
            id: diaSaveState
            //% "Save State..."
            title: qsTrId("dialogs.save-state.title")
            fileMode: Dialogs.FileDialog.SaveFile
            nameFilters: [`${qsTrId("formats.state")} (*.st *.savestate)`]
            onAccepted: {
                let path = Paths.toLocalFile(selectedFile);
                root.core.saveFile(path);
            }
        },
        MovieDialog {
            id: diaMovieRecord
            forPlayback: false

            onAccepted: root.core.vcrStartRecording(currentPath, currentStartFlags, currentAuthor, currentDescription)
        },
        MovieDialog {
            id: diaMoviePlayback
            forPlayback: true

            onAccepted: root.core.vcrStartPlayback(currentPath, currentAuthor, currentDescription)
        },

        // Bindings
        // ================================

        Binding {
            // Pause the core if we're interacting with the menu or its items
            root.core.paused: [
                actPause.active,
                // menu interactions
                root.menuOpen,
                diaLoadState.visible,
                diaSaveState.visible,
                diaMovieRecord.visible,
                diaMoviePlayback.visible,
                // config dialog
                root.winConfig.visible,
                // root.winLua?.visible ?? false
            ].some(value => value)

            // Tie relevant core states to their UI actions
            root.core.gsButton: actGSButton.active
            root.core.speedMode: actFastForward.active ? CoreSpeedMode.FastForward : CoreSpeedMode.Normal
            root.core.vcrReadonly: actVcrReadonly.active
            root.core.vcrOverwriteInPlace: actVcrOverwriteInPlace.active
            root.core.movieLoopEnabled: actVcrLoopPlayback.active
            root.core.waitAtMovieEnd: actVcrWaitAtEnd.active
        },
        Connections {
            target: root.core

            // reset toggleable actions on startup and shutdown
            function onLaunchedChanged() {
                actPause.active = false;
                actGSButton.active = false;
                actFastForward.active = false;
            }
        }
    ]

    // TODO: load saved shortcuts once the hotkey settings exist; until then, every action starts on its defaults.
    Component.onCompleted: {
        for (const action of root.actions())
            action.resetShortcuts();
    }
}
