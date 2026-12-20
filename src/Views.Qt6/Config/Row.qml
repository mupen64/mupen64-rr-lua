/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import QtQuick.Layouts

import Mupen64.Components

// Single-row option with a control on the right side.
// Designed for use with Config.Bool, Config.Choices, Config.Int, and Config.Double.
Item {
    id: row
    required property string name
    property string tooltip
    default required property Item control

    property alias label: label
    // the ListPage showing this row, if any
    readonly property ListPage page: ListView.view as ListPage
    readonly property bool collapsed: page?.isCollapsed(ListView.section) ?? false

    Layout.fillWidth: true
    visible: !collapsed

    // the gap is split above and below, so the vertically centred contents stay centred
    implicitHeight: collapsed ? 0 : Math.max(label.height, control.height, 30) + (page?.rowSpacing ?? 0)
    implicitWidth: label.width + control.width

    ToolTipLabel {
        id: label
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        text: row.name
        tooltip: row.tooltip
    }

    // We can't declaratively make it a child, so
    // reattach every time this changes.
    onControlChanged: {
        // parent control
        control.parent = row;
        // bind anchors
        control.anchors.right = row.right;
        control.anchors.verticalCenter = row.verticalCenter;
    }
}
