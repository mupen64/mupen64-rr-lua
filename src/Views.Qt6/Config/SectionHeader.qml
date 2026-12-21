/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Collapsible header for a ListPage section.
AbstractButton {
    id: root

    required property string section
    required property ListPage page
    readonly property bool collapsed: page.isCollapsed(section)
    readonly property string label: page.sectionLabels[section] ?? section

    // rows outside any section have no header
    visible: section !== ""
    width: page.itemWidth
    height: visible ? implicitHeight : 0
    topPadding: 10
    bottomPadding: 4
    focusPolicy: Qt.StrongFocus

    text: label
    Accessible.role: Accessible.Button
    Accessible.name: label

    onClicked: page.toggleSection(section)
    Keys.onReturnPressed: page.toggleSection(section)
    Keys.onEnterPressed: page.toggleSection(section)

    // opaque, since the current section's header stays pinned over the rows
    background: Rectangle {
        color: root.palette.window
        border.width: root.visualFocus ? 1 : 0
        border.color: root.palette.highlight
    }

    contentItem: RowLayout {
        spacing: 6

        // like the style's tree indicators: right (left when mirrored) when collapsed, down when expanded
        Label {
            text: "▸"
            color: root.palette.windowText
            rotation: root.collapsed ? (root.mirrored ? 180 : 0) : 90
        }
        Label {
            text: root.label
            color: root.palette.windowText
            font.bold: true
        }
        // faded text colour, since palette.mid can be nearly invisible against the window
        Rectangle {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            implicitHeight: 1
            color: root.palette.windowText
            opacity: 0.25
        }
    }
}
