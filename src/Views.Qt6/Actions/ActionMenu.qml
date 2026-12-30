/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQml
import QtQml.Models
import QtQuick
import QtQuick.Controls

// The menu for one EmuMenu, kept in sync with its model; submenus are ActionMenus too.
Menu {
    id: root

    required property EmuMenu item
    required property EmuActionManager manager
    readonly property EmuMenuModel model: root.manager.menuModel(root.item.key)

    title: root.item.text
    // empty menus stay visible, but disabled
    enabled: (root.model?.count ?? 0) > 0

    width: {
        // this is the minimum width
        let widest = 160.0;
        // see if any item needs more than that
        for (let i = 0; i < root.count; i++) {
            const nextItem = root.itemAt(i) as MenuItem;
            if (nextItem === null)
                continue;
            // size of just the contentItem + padding
            let nextWidth = nextItem.contentItem.implicitWidth + nextItem.leftPadding + nextItem.rightPadding;
            // add the indicator (if it is visible), using the same logic as the delegate
            if (nextItem.indicator?.visible ?? false)
                nextWidth += nextItem.indicator.implicitWidth + nextItem.leftPadding;
            widest = Math.max(widest, nextWidth);
        }
        // account for padding on this menu
        return widest + root.leftPadding + root.rightPadding;
    }

    // used for submenu entries, which Menu creates itself
    delegate: ActionMenuItem {}

    // Looked up when used: a file can't declare its own type, even in a delegate.
    readonly property Component submenuComponent: Qt.createComponent("Mupen64.Actions", "ActionMenu")

    // A submenu row's delegate; owns the submenu, which is destroyed with it.
    component SubmenuHolder: QtObject {
        id: holder
        required property EmuMenu item
        property EmuActionManager manager
        property Component menuComponent
        property Menu menu: null

        Component.onCompleted: holder.menu = holder.menuComponent.createObject(holder, {
            item: holder.item,
            manager: holder.manager
        }) as Menu
    }

    Instantiator {
        model: root.model
        delegate: DelegateChooser {
            role: "kind"
            DelegateChoice {
                roleValue: EmuMenuModel.Action
                ActionMenuItem {
                    required property EmuMenu item
                    emuAction: item as EmuAction
                    manager: root.manager
                }
            }
            DelegateChoice {
                roleValue: EmuMenuModel.Menu
                SubmenuHolder {
                    manager: root.manager
                    menuComponent: root.submenuComponent
                }
            }
            DelegateChoice {
                roleValue: EmuMenuModel.Separator
                MenuSeparator {}
            }
        }
        // model rows are menu positions
        onObjectAdded: (index, object) => {
            if (object instanceof Item)
                root.insertItem(index, object as Item);
            else
                root.insertMenu(index, (object as SubmenuHolder).menu);
        }
        // take rather than remove: the Instantiator destroys its own objects
        onObjectRemoved: (index, object) => {
            for (let i = 0; i < root.count; i++) {
                if (root.itemAt(i) === object) {
                    root.takeItem(i);
                    return;
                }
                if (root.menuAt(i) === (object as SubmenuHolder)?.menu) {
                    root.takeMenu(i);
                    return;
                }
            }
        }
    }
}
