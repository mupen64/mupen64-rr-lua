/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: dialog
    modality: Qt.WindowModal

    required property SettingsActions settingsActions
    required property SettingsCore settingsCore
    property bool emulationRunning: false
    property bool movieActive: false
    required property SettingsPaths settingsPaths

    // ensure window fits content
    minimumWidth: 350
    height: 500

    header: TabBar {
        id: tabs
        TabButton {
            //% "Emulation"
            text: qsTrId("config.core")
        }
        TabButton {
            //% "Folders"
            text: qsTrId("config.folders")
        }
        TabButton {
            //% "Hotkeys"
            text: qsTrId("config.hotkeys")
        }
    }

    // windowResizable: true

    StackLayout {
        id: mainStack
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        ConfigEmulationPage {
            settingsCore: dialog.settingsCore
            emulationRunning: dialog.emulationRunning
            movieActive: dialog.movieActive
        }
        ConfigFoldersPage {
            settingsPaths: dialog.settingsPaths
        }
        ConfigHotkeysPage {
            settingsActions: dialog.settingsActions
        }
    }

    onVisibleChanged: {
        if (!visible) {
            settingsCore.sync();
            settingsPaths.sync();
            settingsActions.sync();
        }
    }
}
