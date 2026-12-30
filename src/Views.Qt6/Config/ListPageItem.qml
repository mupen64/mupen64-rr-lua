/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as Dialogs

import Mupen64.Utils
import Mupen64.Components
import Mupen64.Config as Config

DelegateChooser {
    id: root
    enum Type {
        Bool = 0,
        Choices,
        Int,
        Double,
        FolderPath
    }

    required property QtObject dataSource
    property double itemWidth
    property list<string> disabledKeys: []

    role: "type"

    DelegateChoice {
        id: boolChoice
        roleValue: Config.ListPageItem.Bool
        Config.Row {
            id: boolRow
            required property string setting

            enabled: !root.disabledKeys.includes(boolRow.setting)
            width: root.itemWidth

            Switch {
                checked: root.dataSource[boolRow.setting]
                onClicked: root.dataSource[boolRow.setting] = checked
            }
        }
    }
    DelegateChoice {
        roleValue: Config.ListPageItem.Choices
        Config.Row {
            id: choicesRow
            required property string setting
            required property var choices

            enabled: !root.disabledKeys.includes(choicesRow.setting)
            width: root.itemWidth

            ComboBox {
                model: choicesRow.choices
                textRole: "text"
                valueRole: "value"
                // fit the longest choice, not just the current one
                implicitContentWidthPolicy: ComboBox.WidestText

                currentValue: root.dataSource[choicesRow.setting]
                onActivated: root.dataSource[choicesRow.setting] = currentValue
            }
        }
    }
    DelegateChoice {
        roleValue: Config.ListPageItem.Int
        Config.Row {
            id: intRow
            required property string setting
            required property int from
            required property int to
            property int stepSize: 1

            enabled: !root.disabledKeys.includes(intRow.setting)
            width: root.itemWidth

            SpinBox {
                from: intRow.from
                to: intRow.to
                stepSize: intRow.stepSize

                value: root.dataSource[intRow.setting]
                onValueModified: root.dataSource[intRow.setting] = value
            }
        }
    }
    DelegateChoice {
        roleValue: Config.ListPageItem.Double
        Config.Row {
            id: doubleRow
            required property string setting
            required property double from
            required property double to
            property double stepSize: 1.0
            property int decimals: 2

            enabled: !root.disabledKeys.includes(doubleRow.setting)
            width: root.itemWidth

            FixedPointSpinBox {
                dFrom: doubleRow.from
                dTo: doubleRow.to
                dStepSize: doubleRow.stepSize
                decimals: doubleRow.decimals

                dValue: root.dataSource[doubleRow.setting]
                onValueModified: root.dataSource[doubleRow.setting] = dValue
            }
        }
    }
    DelegateChoice {
        roleValue: Config.ListPageItem.FolderPath
        // wrapped, so the gap and collapsing don't depend on GroupBox sizing
        Item {
            id: folderItem
            required property string name
            required property string setting
            required property string dialogTitle
            property string acceptLabel
            property string rejectLabel
            readonly property Config.ListPage page: ListView.view as Config.ListPage
            readonly property bool collapsed: page?.isCollapsed(ListView.section) ?? false

            enabled: !root.disabledKeys.includes(folderItem.setting)

            width: root.itemWidth
            visible: !collapsed
            implicitHeight: collapsed ? 0 : folderBox.implicitHeight + (page?.rowSpacing ?? 0)

            Config.PathBox {
                id: folderBox
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                title: folderItem.name
                path: root.dataSource[folderItem.setting]
                onPathModified: root.dataSource[folderItem.setting] = path
                onOpenDialog: {
                    folderDialog.open()
                }
            }

            Dialogs.FolderDialog {
                id: folderDialog
                title: folderItem.dialogTitle
                acceptLabel: folderItem.acceptLabel
                rejectLabel: folderItem.rejectLabel
                onAccepted: {
                    let path = Paths.toLocalFile(folderDialog.selectedFolder)
                    folderBox.setPath(path);
                }
            }
        }
    }
}
