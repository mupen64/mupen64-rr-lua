/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Mupen64.Components
import Mupen64.Config

ListPage {
    id: root
    required property SettingsCore settingsCore

    delegate: ListPageItem {
        dataSource: root.settingsCore
        itemWidth: root.itemWidth
    }
    model: [
        {
            //% "Core Type"
            name: qsTrId("config.core.core-type"),
            setting: "coreType",
            type: ListPageItem.Choices,
            choices: [
                { text: "Cached Interpreter", value: 0 },
                { text: "Dynamic Recompiler", value: 1 },
                { text: "Pure Interpreter", value: 2 },
            ]
        },
        {
            //% "Savestate Undo Load"
            name: qsTrId("config.core.st-undo-load"),
            setting: "stUndoLoad",
            type: ListPageItem.Bool,
        },
        {
            //% "Max Lag"
            name: qsTrId("config.core.max-lag"),
            setting: "maxLag",
            type: ListPageItem.Int,
            from: 0,
            to: 1000,
            stepSize: 10,
        },
        {
            //% "Wii VC Emulation"
            name: qsTrId("config.core.wii-vc-emulation"),
            setting: "wiiVCEmulation",
            type: ListPageItem.Bool,
        },
        {
            //% "RCP Lag Emulation"
            name: qsTrId("config.core.rcp-lag-emulation"),
            setting: "rcpLagEmulation",
            type: ListPageItem.Bool,
        },
        {
            //% "CPU Counter Factor"
            name: qsTrId("config.core.cpu-cf"),
            setting: "cpuCF",
            type: ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2,
        },
        {
            //% "RCP Lag Factor"
            name: qsTrId("config.core.rcp-lag-factor"),
            setting: "rcpLagFactor",
            type: ListPageItem.Double,
            from: 1.0,
            to: 4.0,
            stepSize: 0.1,
            decimals: 2,
        },
        {
            //% "Float Exception Emulation"
            name: qsTrId("config.core.float-exception-emulation"),
            setting: "floatExceptionEmulation",
            type: ListPageItem.Bool,
        },
        {
            //% "Use Summercart"
            name: qsTrId("config.core.use-summercart"),
            setting: "useSummercart",
            type: ListPageItem.Bool,
        },
        {
            //% "Save Screenshot"
            name: qsTrId("config.core.st-screenshot"),
            setting: "stScreenshot",
            type: ListPageItem.Bool,
        },
        {
            //% "Save using LZ4"
            name: qsTrId("config.core.st-lz4"),
            setting: "stLZ4",
            type: ListPageItem.Bool,
        },
        {
            //% "ROM Cache Size"
            name: qsTrId("config.core.rom-cache-size"),
            setting: "romCacheSize",
            type: ListPageItem.Int,
            from: 0,
            to: 10,
            stepSize: 1,
        }
    ]
}
