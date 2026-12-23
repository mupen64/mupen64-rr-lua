/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

// Common setup for a vertical ListView, with optional collapsible sections.
// Rows add rowSpacing themselves, since ListView spaces collapsed rows too.
ListView {
    id: root

    property double itemWidth: width - leftMargin - rightMargin
    property real rowSpacing: 10
    // sections that are collapsed; reassigned rather than mutated, so bindings update
    property var collapsedSections: []
    // header text by section, for when sections are keys; unlisted sections show as is
    property var sectionLabels: ({})

    function isCollapsed(section: string): bool {
        return root.collapsedSections.includes(section);
    }
    function toggleSection(section: string) {
        if (section === "")
            return;
        if (root.isCollapsed(section))
            root.collapsedSections = root.collapsedSections.filter(s => s !== section);
        else
            root.collapsedSections = root.collapsedSections.concat([section]);
    }

    spacing: 0
    section.criteria: ViewSection.FullString
    section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
    // pages without section.property get no headers; ListView would otherwise section by model data
    section.delegate: section.property !== "" ? sectionHeader : null

    Component {
        id: sectionHeader
        SectionHeader {
            page: root
        }
    }
    leftMargin: 10
    rightMargin: 10 + ((scrollBar.visible)? scrollBar.width : 0)

    flickableDirection: Flickable.VerticalFlick
    acceptedButtons: Qt.NoButton
    ScrollBar.vertical: ScrollBar {
        id: scrollBar
        policy: ScrollBar.AsNeeded
    }
    clip: true
}
