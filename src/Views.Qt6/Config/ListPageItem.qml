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

    role: "type"

    DelegateChoice {
        id: boolChoice
        roleValue: ListPageItem.Bool
        Config.Row {
            id: boolRow
            required property string setting

            width: root.itemWidth

            Switch {
                checked: root.dataSource[boolRow.setting]
                onClicked: root.dataSource[boolRow.setting] = checked
            }
        }
    }
    DelegateChoice {
        roleValue: ListPageItem.Choices
        Config.Row {
            id: choicesRow
            required property string setting
            required property var choices

            width: root.itemWidth

            ComboBox {
                model: choicesRow.choices
                textRole: "text"
                valueRole: "value"

                currentValue: root.dataSource[choicesRow.setting]
                onActivated: root.dataSource[choicesRow.setting] = currentValue
            }
        }
    }
    DelegateChoice {
        roleValue: ListPageItem.Int
        Config.Row {
            id: intRow
            required property string setting
            required property int from
            required property int to
            property int stepSize: 1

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
        roleValue: ListPageItem.Double
        Config.Row {
            id: doubleRow
            required property string setting
            required property double from
            required property double to
            property double stepSize: 1.0
            property int decimals: 2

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
        roleValue: ListPageItem.FolderPath
        Config.PathBox {
            id: folderBox
            required property string name
            required property string setting
            required property string dialogTitle
            property string acceptLabel
            property string rejectLabel

            width: root.itemWidth
            title: folderBox.name
            path: root.dataSource[folderBox.setting]
            onOpenDialog: {
                folderDialog.open()
            }

            Dialogs.FolderDialog {
                id: folderDialog
                title: folderBox.dialogTitle
                acceptLabel: folderBox.acceptLabel
                rejectLabel: folderBox.rejectLabel
                onAccepted: {
                    let path = Paths.toLocalFile(folderDialog.selectedFolder)
                    folderBox.setPath(path);
                }
            }
        }
    }
}
