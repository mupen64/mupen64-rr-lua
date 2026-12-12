/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import Mupen64.Config as Config

Config.ListPage {
    id: root
    required property SettingsCore settingsCore
    property bool emulationRunning: false
    property bool movieActive: false

    delegate: Config.ListPageItem {
        dataSource: root.settingsCore
        itemWidth: root.itemWidth
        disabledKeys: root.movieActive ? ["wiiVCEmulation", "rcpLagEmulation", "cpuCF", "rcpLagFactor"] : []
    }
    header: Config.Row {
        name: qsTr("Accuracy Mode")
        width: root.itemWidth
        height: implicitHeight + 10
        enabled: !root.emulationRunning
        tooltip: qsTr("Legacy preserves emulation behavior for movies dating back to Mupen64 0.5. " + "Modern enables the latest accuracy improvements and may change between releases; " + "movies are not guaranteed to sync across versions. Playback automatically uses the " + "movie's recorded sync settings without changing your preferences.")

        ComboBox {
            model: [qsTr("Legacy"), qsTr("Modern")]
            currentIndex: (root.settingsCore.ceqsNaNAccurate || root.settingsCore.accurateRDPCompletion) ? 1 : 0
            onActivated: {
                root.settingsCore.ceqsNaNAccurate = currentIndex === 1;
                root.settingsCore.accurateRDPCompletion = currentIndex === 1;
            }
        }
    }
    model: [
        {
            //% "Adjust Settings for Sync"
            key: QT_TRID_NOOP("config.core.vcrAdjustSettingsForSync"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "Core Type"
            key: QT_TRID_NOOP("config.core.coreType"),
            type: Config.ListPageItem.Choices,
            choices: [
                {
                    text: "Cached Interpreter",
                    value: 0
                },
                {
                    text: "Dynamic Recompiler",
                    value: 1
                },
                {
                    text: "Pure Interpreter",
                    value: 2
                },
            ]
        },
        {
            //% "Savestate Undo Load"
            key: QT_TRID_NOOP("config.core.stUndoLoad"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "Max Lag"
            key: QT_TRID_NOOP("config.core.maxLag"),
            type: Config.ListPageItem.Int,
            from: 0,
            to: 1000,
            stepSize: 10
        },
        {
            //% "Wii VC Emulation"
            key: QT_TRID_NOOP("config.core.wiiVCEmulation"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "RCP Lag Emulation"
            key: QT_TRID_NOOP("config.core.rcpLagEmulation"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "CPU Counter Factor"
            key: QT_TRID_NOOP("config.core.cpuCF"),
            type: Config.ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2
        },
        {
            //% "RCP Lag Factor"
            key: QT_TRID_NOOP("config.core.rcpLagFactor"),
            type: Config.ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2
        },
        {
            //% "Float Exception Emulation"
            key: QT_TRID_NOOP("config.core.floatExceptionEmulation"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "Use Summercart"
            key: QT_TRID_NOOP("config.core.useSummercart"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "Save Screenshot"
            key: QT_TRID_NOOP("config.core.stScreenshot"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "Save using LZ4"
            key: QT_TRID_NOOP("config.core.stLZ4"),
            type: Config.ListPageItem.Bool
        },
        {
            //% "ROM Cache Size"
            key: QT_TRID_NOOP("config.core.romCacheSize"),
            type: Config.ListPageItem.Int,
            from: 0,
            to: 10,
            stepSize: 1
        }
    ]
}
