/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQml
import QtQuick
import QtQuick.Controls

// A menu entry for an action, or (with no action) a submenu's entry; shows the action's first shortcut on the right.
MenuItem {
    id: root

    // Named so it doesn't hide MenuItem.action, which is a Qt Quick Controls Action.
    property EmuAction emuAction: null
    property EmuActionManager manager: null

    readonly property string shortcutText: {
        if (root.emuAction === null)
            return "";
        for (const shortcut of root.emuAction.shortcuts) {
            if (shortcut.displayText !== "")
                return shortcut.displayText;
        }
        return "";
    }

    text: root.emuAction?.text ?? root.subMenu?.title ?? ""
    enabled: root.emuAction?.enabled ?? root.subMenu?.enabled ?? true

    // The style's own check indicator. Checkable items flip `checked` when clicked, so the binding is restored after.
    checkable: root.emuAction !== null && (root.emuAction.type === EmuAction.Toggle || root.emuAction.active)
    checked: root.emuAction?.active ?? false
    onTriggered: {
        if (root.emuAction === null)
            return;
        root.manager.trigger(root.emuAction);
        root.checked = Qt.binding(() => root.emuAction?.active ?? false);
    }

    contentItem: Item {
        id: content
        // need some spacing between the two labels
        implicitWidth: nameLabel.implicitWidth + shortcutLabel.implicitWidth + 20
        implicitHeight: Math.max(nameLabel.implicitHeight, shortcutLabel.implicitHeight)

        // make space for the indicator if one is there
        anchors.left: (root.indicator?.visible ?? false) ? root.indicator.right : root.left
        anchors.leftMargin: root.leftPadding
        anchors.right: root.right
        anchors.rightMargin: root.rightPadding

        Label {
            id: nameLabel
            text: root.text
            anchors.left: content.left
            anchors.verticalCenter: content.verticalCenter
        }
        Label {
            id: shortcutLabel
            text: root.shortcutText
            anchors.right: content.right
            anchors.verticalCenter: content.verticalCenter
        }
    }
}
