/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Mupen64.Actions
import Mupen64.Config as Config

// Every action's shortcut, grouped by menu; changes apply immediately.
Config.ListPage {
    id: root
    required property EmuActionManager actions

    readonly property EmuShortcutModel shortcuts: actions.shortcutModel()

    model: root.shortcuts
    section.property: "groupKey"
    sectionLabels: root.shortcuts.groupLabels

    delegate: Config.Row {
        id: row
        required property EmuAction item
        required property string text
        required property string shortcutText
        required property bool defaulted

        width: root.itemWidth
        name: text
        // modified shortcuts stand out, as on Windows
        label.font.bold: !defaulted

        RowLayout {
            spacing: 6

            Button {
                Layout.preferredWidth: 160
                //% "(none)"
                text: row.shortcutText || qsTrId("misc.no-hotkey")
                onClicked: diaHotkey.bind(row.item)
            }
            Button {
                enabled: !row.defaulted
                //% "Reset"
                text: qsTrId("config.hotkeys.reset")
                onClicked: diaHotkey.restoreDefaults(row.item)
            }
        }
    }

    Config.HotkeyDialog {
        id: diaHotkey
        manager: root.actions
    }
}
