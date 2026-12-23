/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    visible: true
    //% "TASInput (P%1)"
    title: qsTrId("tasinput.title").arg(port + 1)

    // ensure window fits content
    minimumWidth: rootItem.implicitWidth + leftPadding + rightPadding
    minimumHeight: rootItem.implicitHeight + topPadding + bottomPadding

    topPadding: 5
    leftPadding: 5
    rightPadding: 5
    bottomPadding: 5

    // do not allow window to be closed normally
    onClosing: function (close) {
        close.accepted = false;
    }

    width: 300
    height: 200

    property var backend
    property int port: 0
    property url configUrl

    ColumnLayout {
        id: rootItem
        JoystickSection {
            id: joystick
        }
        ButtonsSection {
            id: buttons
        }
        CheckBox {
            // the option lives in the port settings: it survives restarts, and stays reachable
            // when no pad happens to be connected at startup
            checked: settings.gamepadEnabled
            onToggled: settings.gamepadEnabled = checked
            text: gamepad.connected
                //% "Gamepad: %1"
                ? qsTrId("tasinput.gamepad-connected").arg(gamepad.deviceName)
                //% "No gamepad connected"
                : qsTrId("tasinput.gamepad-none")
        }
    }

    GamepadManager {
        id: gamepad
        enabled: settings.gamepadEnabled

        readonly property var buttonStates: ["stateA", "stateB", "stateZ", "stateS", "stateL", "stateR", "stateDU", "stateDD", "stateDL", "stateDR", "stateCU", "stateCD", "stateCL", "stateCR"]

        onButtonEdge: function (button, pressed) {
            buttons[buttonStates[button]] = pressed;
        }
        onStickMoved: function (x, y) {
            joystick.posX = x;
            joystick.posY = y;
        }
    }

    Settings {
        id: settings
        location: root.configUrl
        category: `port${root.port}`
        property bool gamepadEnabled: true
    }

    Connections {
        enabled: root.backend != null
        target: root.backend
        function onRequestInput(port: int) {
            if (port != root.port) return;

            gamepad.poll();

            // buttons need to be updated
            buttons.doPollUpdate();

            // Yes, this is comically inefficient, but it's the easiest way to send all
            // this data over the FFI barrier.
            root.backend.receiveInput(port, {
                x: joystick.posX,
                y: joystick.posY,
                btnL: buttons.stateL,
                btnZ: buttons.stateZ,
                btnR: buttons.stateR,
                btnDU: buttons.stateDU,
                btnDL: buttons.stateDL,
                btnDR: buttons.stateDR,
                btnDD: buttons.stateDD,
                btnS: buttons.stateS,
                btnCU: buttons.stateCU,
                btnCL: buttons.stateCL,
                btnCR: buttons.stateCR,
                btnCD: buttons.stateCD,
                btnB: buttons.stateB,
                btnA: buttons.stateA
            });
        }
        function onReplaceInput(port: int, state: var) {
            if (port != root.port) return;
            joystick.posX = state.x;
            joystick.posY = state.y;
            buttons.stateL = state.btnL;
            buttons.stateZ = state.btnZ;
            buttons.stateR = state.btnR;
            buttons.stateDU = state.btnDU;
            buttons.stateDL = state.btnDL;
            buttons.stateDR = state.btnDR;
            buttons.stateDD = state.btnDD;
            buttons.stateS = state.btnS;
            buttons.stateCU = state.btnCU;
            buttons.stateCL = state.btnCL;
            buttons.stateCR = state.btnCR;
            buttons.stateCD = state.btnCD;
            buttons.stateB = state.btnB;
            buttons.stateA = state.btnA;
        }
    }
}
