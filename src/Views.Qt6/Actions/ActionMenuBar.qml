/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQml
import QtQuick
import QtQuick.Controls

// A menu bar showing the children of `rootKey`, kept in sync with the manager.
MenuBar {
    id: root

    required property EmuActionManager manager
    /** The menu whose children are shown; for "mupen64", other top-level menus follow them. */
    property string rootKey: "mupen64"

    /** Whether any of the bar's menus is open. */
    readonly property bool opened: {
        for (let i = 0; i < root.count; i++) {
            if (root.menuAt(i)?.visible ?? false)
                return true;
        }
        return false;
    }

    // empty menus are shown disabled
    delegate: MenuBarItem {
        enabled: menu?.enabled ?? true
    }

    Instantiator {
        model: root.manager.menuBarModel(root.rootKey)
        delegate: ActionMenu {
            manager: root.manager
        }
        onObjectAdded: (index, object) => root.insertMenu(index, object as Menu)
        // take rather than remove: the Instantiator destroys its own objects
        onObjectRemoved: (index, object) => {
            for (let i = 0; i < root.count; i++) {
                if (root.menuAt(i) === object) {
                    root.takeMenu(i);
                    return;
                }
            }
        }
    }
}
