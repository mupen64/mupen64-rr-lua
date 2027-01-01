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
        disabledKeys: [...(root.emulationRunning ? ["wiiVCEmulation"] : []), ...(root.movieActive ? ["vcrAdjustSettingsForSync", "rcpLagEmulation", "cpuCF", "rcpLagFactor"] : [])]
    }
    header: Config.Row {
        //% "Accuracy Mode"
        name: qsTrId("config.core.accuracy-mode")
        width: root.itemWidth
        height: implicitHeight + 10
        enabled: !root.emulationRunning
        //% "Legacy preserves emulation behavior for movies dating back to Mupen64 0.5. "
        //% "Modern enables the latest accuracy improvements and may change between releases; "
        //% "movies are not guaranteed to sync across versions. Playback automatically uses the "
        //% "movie's recorded sync settings without changing your preferences."
        tooltip: qsTrId("config.core.accuracy-mode.tooltip")

        ComboBox {
            model: [
                //% "Legacy"
                qsTrId("config.core.accuracy-mode.legacy"),
                //% "Modern"
                qsTrId("config.core.accuracy-mode.modern")
            ]
            currentIndex: root.settingsCore.accuracyMode
            onActivated: root.settingsCore.accuracyMode = currentIndex
        }
    }
    model: [
        {
            //% "Adjust Settings for Sync"
            name: qsTrId("config.core.vcr-adjust-settings-for-sync"),
            setting: "vcrAdjustSettingsForSync",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "Core Type"
            name: qsTrId("config.core.core-type"),
            setting: "coreType",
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
            name: qsTrId("config.core.st-undo-load"),
            setting: "stUndoLoad",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "Max Lag"
            name: qsTrId("config.core.max-lag"),
            setting: "maxLag",
            type: Config.ListPageItem.Int,
            from: 0,
            to: 1000,
            stepSize: 10
        },
        {
            //% "Wii VC Emulation"
            name: qsTrId("config.core.wii-vc-emulation"),
            setting: "wiiVCEmulation",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "RCP Lag Emulation"
            name: qsTrId("config.core.rcp-lag-emulation"),
            setting: "rcpLagEmulation",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "CPU Counter Factor"
            name: qsTrId("config.core.cpu-cf"),
            setting: "cpuCF",
            type: Config.ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2
        },
        {
            //% "RCP Lag Factor"
            name: qsTrId("config.core.rcp-lag-factor"),
            setting: "rcpLagFactor",
            type: Config.ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2
        },
        {
            //% "Float Exception Emulation"
            name: qsTrId("config.core.float-exception-emulation"),
            setting: "floatExceptionEmulation",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "Use Summercart"
            name: qsTrId("config.core.use-summercart"),
            setting: "useSummercart",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "Save Screenshot"
            name: qsTrId("config.core.st-screenshot"),
            setting: "stScreenshot",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "Save using LZ4"
            name: qsTrId("config.core.st-lz4"),
            setting: "stLZ4",
            type: Config.ListPageItem.Bool,
        },
        {
            //% "ROM Cache Size"
            name: qsTrId("config.core.rom-cache-size"),
            setting: "romCacheSize",
            type: Config.ListPageItem.Int,
            from: 0,
            to: 10,
            stepSize: 1
        }
    ]
}
