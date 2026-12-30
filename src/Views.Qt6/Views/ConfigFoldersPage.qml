/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import Mupen64.Config

ListPage {
    id: root
    required property SettingsPaths settingsPaths

    delegate: ListPageItem {
        dataSource: root.settingsPaths
        itemWidth: root.itemWidth
    }
    model: [
        {
            //% "ROM Directory"
            name: qsTrId("config.paths.rom-dir"),
            setting: "romDir",
            type: ListPageItem.FolderPath,
            //% "Set ROM Directory..."
            dialogTitle: qsTrId("dialogs.pick-rom-dir.title")
        },
        {
            //% "Save Directory"
            name: qsTrId("config.paths.save-dir"),
            setting: "saveDir",
            type: ListPageItem.FolderPath,
            //% "Set Save Directory..."
            dialogTitle: qsTrId("dialogs.pick-save-dir.title")
        },
        {
            //% "Screenshot Directory"
            name: qsTrId("config.paths.screenshot-dir"),
            setting: "screenshotDir",
            type: ListPageItem.FolderPath,
            //% "Set Screenshot Directory..."
            dialogTitle: qsTrId("dialogs.pick-screenshot-dir.title")
        },
        {
            //% "ROM Directory"
            name: qsTrId("config.paths.backup-dir"),
            setting: "backupDir",
            type: ListPageItem.FolderPath,
            //% "Set ROM Directory..."
            dialogTitle: qsTrId("dialogs.pick-backup-dir.title")
        }
    ]
}
