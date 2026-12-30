/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQml
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Mupen64.Actions
import Mupen64.Core
import Mupen64.Lua

ApplicationWindow {
    id: window
    visible: true
    //% "mupen64-rr"
    title: qsTrId("app-name")

    ActionScope.scope: "window.builtin.main"

    // WINDOW SIZE
    // =====================================

    // ensure window fits content
    minimumWidth: root.implicitWidth + leftPadding + rightPadding
    minimumHeight: root.implicitHeight + topPadding + bottomPadding

    // lock the window size when the emulator is running
    // minSize check is needed to ensure that everything is actually set
    readonly property bool sizeLocked: core.launched && minimumWidth > 0 && minimumHeight > 0

    Binding {
        when: window.sizeLocked
        window.maximumWidth: window.minimumWidth
        window.maximumHeight: window.minimumHeight
    }

    // the compositor can apply a stale size after the lock changes (e.g. KWin on a focus change), so restore it
    function restoreLockedSize() {
        if (!sizeLocked)
            return;
        if (width !== minimumWidth)
            width = minimumWidth;
        if (height !== minimumHeight)
            height = minimumHeight;
    }
    Connections {
        target: window
        function onWidthChanged() {
            Qt.callLater(window.restoreLockedSize);
        }
        function onHeightChanged() {
            Qt.callLater(window.restoreLockedSize);
        }
    }

    // INITIALIZATION
    // =====================================
    Component.onCompleted: {
        width = 640;
        height = 480;

        // sync settings
        settingsCore.sync();
        settingsPaths.sync();
    }

    // MENU BAR
    // =====================================

    header: ActionMenuBar {
        id: menuBar
        manager: appActions
    }

    // CONTENT VIEW
    // =====================================

    StackLayout {
        id: root
        anchors.fill: parent

        currentIndex: (core.launched) ? 1 : 0

        RomBrowser {
            context: core
            romManager: romList

            Layout.fillHeight: true
            Layout.fillWidth: true
        }
        EmuDisplay {
            id: coreDisplay
            context: core

            Layout.fillHeight: true
            Layout.fillWidth: true
        }
    }

    // Core context
    // =====================================

    EmuContext {
        id: core

        // ROM manager
        romManager: romList

        // Graphics integration
        onGfxRequestSize: (width, height) => coreDisplay.resizeArea(width, height)

        // Dialog service
        onOpenInfoDialog: function (id: int, title: string, content: string, type: int) {
            dialogService.queueInfoDialog(id, title, content, type);
        }
        onOpenAskDialog: function (id: int, title: string, content: string, type: int) {
            dialogService.queueAskDialog(id, title, content, type);
        }
        onOpenMultiDialog: function (id: int, title: string, content: string, choices: list<string>, type: int) {
            dialogService.queueMultiDialog(id, title, content, choices, type);
        }

        // Config options
        options.coreType: settingsCore.coreType
        options.stUndoLoad: settingsCore.stUndoLoad
        options.maxLag: settingsCore.maxLag
        options.wiiVCEmulation: settingsCore.wiiVCEmulation
        options.rcpLagEmulation: settingsCore.rcpLagEmulation
        options.cpuCF: settingsCore.cpuCF
        options.rcpLagFactor: settingsCore.rcpLagFactor
        options.floatExceptionEmulation: settingsCore.floatExceptionEmulation
        options.useSummercart: settingsCore.useSummercart
        options.stScreenshot: settingsCore.stScreenshot
        options.stLZ4: settingsCore.stLZ4
        options.romCacheSize: settingsCore.romCacheSize
        options.audioDelayEnabled: settingsCore.audioDelayEnabled
        options.compiledJumpEnabled: settingsCore.compiledJumpEnabled
        options.ceqsNaNAccurate: settingsCore.ceqsNaNAccurate
        options.accurateRDPCompletion: settingsCore.accurateRDPCompletion
        options.vcrBackups: settingsCore.vcrBackups
        options.vcrAdjustSettingsForSync: settingsCore.vcrAdjustSettingsForSync
        options.vcrWriteExtendedFormat: settingsCore.vcrWriteExtendedFormat

        // Config paths
        paths.saveDir: settingsPaths.saveDir
        paths.screenshotDir: settingsPaths.screenshotDir
        paths.backupDir: settingsPaths.backupDir

        Component.onDestruction: {
            dialogService.discardDialogs();
        }
    }

    RomManager {
        id: romList

        function reloadWithSettings() {
            reloadRomList(String(settingsPaths.romDir), false);
        }

        Component.onCompleted: {
            reloadWithSettings();
        }
    }

    LuaScriptManager {
        id: luaManager
        context: core
        mainDisplay: coreDisplay

        onHotkeyPromptRequested: (script, caption) => {
            diaHotkeyPrompt.script = script;
            diaHotkeyPrompt.prompt(caption);
        }
        onHotkeyPromptCancelled: diaHotkeyPrompt.close()
    }

    // Settings objects
    // =====================================

    SettingsCore {
        id: settingsCore
    }
    SettingsPaths {
        id: settingsPaths
    }

    // Actions
    // =====================================

    AppActions {
        id: appActions

        // core objects
        core: core
        dialogService: dialogService
        settingsCore: settingsCore
        winConfig: winConfig
        winLua: diaLuaManager
        menuOpen: menuBar.opened
    }

    // Auxiliary dialogs
    // =====================================

    DialogService {
        id: dialogService
        onDialogFinished: function (id, result) {
            core.finishDialog(id, result);
        }
    }

    ConfigWindow {
        id: winConfig
        emulationRunning: core.launched
        movieActive: core.vcrTask !== VCRTask.Idle
        actions: appActions
        settingsCore: settingsCore
        settingsPaths: settingsPaths
    }

    LuaScriptWindow {
        id: diaLuaManager
        instanceManager: luaManager
    }

    // Shown by Lua's hotkey.prompt().
    HotkeyDialog {
        id: diaHotkeyPrompt
        manager: appActions

        // the script waiting for the answer
        property LuaScript script: null

        onPromptAnswered: combo => {
            if (!script || script.answerHotkeyPrompt(combo))
                close();
        }
        onPromptClosed: {
            // does nothing if the prompt was answered
            script?.cancelHotkeyPrompt();
            script = null;
        }
    }
}
