/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtCore
import QtQml

Settings {
    category: "core"

    // Win32 "core" -> CoreCfg
    property int coreType: 1
    property bool stUndoLoad: true
    property int maxLag: 480
    property bool wiiVCEmulation: false
    property bool rcpLagEmulation: false
    property double cpuCF: 1.0
    property double rcpLagFactor: 1.0
    property bool floatExceptionEmulation: false
    property bool useSummercart: false
    property bool stScreenshot: false
    property bool stLZ4: true
    property int romCacheSize: 0

    // Win32 "debug" -> CoreCfg
    property bool audioDelayEnabled: true
    property bool compiledJumpEnabled: true
    // 0 - Legacy, 1 - Modern
    property int accuracyMode: 1

    // Older configs had separate options instead of the accuracy mode.
    Component.onCompleted: {
        if (value("accuracyMode") !== undefined)
            return;
        const isOff = key => String(value(key, true)) === "false";
        if (isOff("ceqsNaNAccurate") && isOff("accurateRDPCompletion"))
            accuracyMode = 0;
    }

    // Win32 "vcr" -> CoreCfg
    property bool vcrBackups: true
    property bool vcrAdjustSettingsForSync: true
    property bool vcrWriteExtendedFormat: true

    // Win32 "vcr" (frontend only)
    property bool vcrResetRecordingEnabled: false
}
