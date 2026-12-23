/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GridLayout {
    id: root
    uniformCellWidths: true
    uniformCellHeights: true

    property bool stateL
    property bool stateZ
    property bool stateR

    property bool stateDU
    property bool stateDL
    property bool stateDR
    property bool stateDD

    property bool stateS

    property bool stateCU
    property bool stateCL
    property bool stateCR
    property bool stateCD

    property bool stateB
    property bool stateA

    // Emitted when the user changes a button; `button` is a GamepadManager.Button.
    signal buttonToggled(int button, bool pressed)
    signal autofireToggled(int button, bool enabled)

    // trigger buttons
    TASButton {
        id: btnL
        Layout.column: 0
        Layout.row: 0
        Layout.columnSpan: 3

        label: "L"
        checked: root.stateL
        onToggled: {
            root.stateL = checked;
            root.buttonToggled(GamepadManager.L, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.L, rapidFire)
    }
    TASButton {
        id: btnZ
        Layout.column: 3
        Layout.row: 0
        Layout.columnSpan: 3

        label: "Z"
        checked: root.stateZ
        onToggled: {
            root.stateZ = checked;
            root.buttonToggled(GamepadManager.Z, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.Z, rapidFire)
    }
    TASButton {
        id: btnR
        Layout.column: 6
        Layout.row: 0
        Layout.columnSpan: 3

        label: "R"
        checked: root.stateR
        onToggled: {
            root.stateR = checked;
            root.buttonToggled(GamepadManager.R, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.R, rapidFire)
    }

    // d-pad
    TASButton {
        id: btnDU
        Layout.column: 1
        Layout.row: 1

        label: "\u25B2" // up
        checked: root.stateDU
        onToggled: {
            root.stateDU = checked;
            root.buttonToggled(GamepadManager.DU, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.DU, rapidFire)
    }
    TASButton {
        id: btnDL
        Layout.column: 0
        Layout.row: 2

        label: "\u25C0" // left
        checked: root.stateDL
        onToggled: {
            root.stateDL = checked;
            root.buttonToggled(GamepadManager.DL, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.DL, rapidFire)
    }
    TASButton {
        id: btnDR
        Layout.column: 2
        Layout.row: 2

        label: "\u25B6" // right
        checked: root.stateDR
        onToggled: {
            root.stateDR = checked;
            root.buttonToggled(GamepadManager.DR, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.DR, rapidFire)
    }
    TASButton {
        id: btnDD
        Layout.column: 1
        Layout.row: 3

        label: "\u25BC" // down
        checked: root.stateDD
        onToggled: {
            root.stateDD = checked;
            root.buttonToggled(GamepadManager.DD, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.DD, rapidFire)
    }
    TASPadLabel {
        Layout.column: 1
        Layout.row: 2

        text: "D"
    }

    // start
    TASButton {
        id: btnS
        Layout.column: 4
        Layout.row: 2

        label: "S"
        checked: root.stateS
        onToggled: {
            root.stateS = checked;
            root.buttonToggled(GamepadManager.S, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.S, rapidFire)
    }

    // c-buttons
    TASButton {
        id: btnCU
        Layout.column: 7
        Layout.row: 1

        label: "\u25B2" // up
        checked: root.stateCU
        onToggled: {
            root.stateCU = checked;
            root.buttonToggled(GamepadManager.CU, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.CU, rapidFire)
    }
    TASButton {
        id: btnCL
        Layout.column: 6
        Layout.row: 2

        label: "\u25C0" // left
        checked: root.stateCL
        onToggled: {
            root.stateCL = checked;
            root.buttonToggled(GamepadManager.CL, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.CL, rapidFire)
    }
    TASButton {
        id: btnCR
        Layout.column: 8
        Layout.row: 2

        label: "\u25B6" // right
        checked: root.stateCR
        onToggled: {
            root.stateCR = checked;
            root.buttonToggled(GamepadManager.CR, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.CR, rapidFire)
    }
    TASButton {
        id: btnCD
        Layout.column: 7
        Layout.row: 3

        label: "\u25BC" // down
        checked: root.stateCD
        onToggled: {
            root.stateCD = checked;
            root.buttonToggled(GamepadManager.CD, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.CD, rapidFire)
    }
    TASPadLabel {
        Layout.column: 7
        Layout.row: 2

        text: "C"
    }

    // a & b
    TASButton {
        id: btnB
        Layout.column: 5
        Layout.row: 3

        label: "B"
        checked: root.stateB
        onToggled: {
            root.stateB = checked;
            root.buttonToggled(GamepadManager.B, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.B, rapidFire)
    }
    TASButton {
        id: btnA
        Layout.column: 6
        Layout.row: 4

        label: "A"
        checked: root.stateA
        onToggled: {
            root.stateA = checked;
            root.buttonToggled(GamepadManager.A, checked);
        }
        onRapidFireChanged: root.autofireToggled(GamepadManager.A, rapidFire)
    }
}
