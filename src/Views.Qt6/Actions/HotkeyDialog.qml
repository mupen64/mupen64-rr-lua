/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Mupen64.Actions
import Mupen64.Components

// Records a shortcut for one action, or resets it to its defaults, asking first if that conflicts.
// Can also record a combo without an action, see prompt().
DialogBase {
    id: dialog

    required property EmuActionManager manager
    property EmuAction action: null

    // change waiting on the conflict prompt: a recorded combo or a reset, its display text, and the conflicting keys
    property string pendingCombo
    property bool pendingReset
    property string pendingText
    property list<string> pendingConflicts
    readonly property bool resolving: pendingConflicts.length > 0

    // whether the dialog was opened by prompt(), and the headline shown in place of the action's name
    property bool prompting
    property string caption

    // A combo was recorded for prompt(), or the hotkey was cleared if it's empty; the dialog stays open.
    signal promptAnswered(combo: string)
    // The dialog was closed while prompting; also follows an answer, once the dialog is closed.
    signal promptClosed

    readonly property string currentCombo: action?.shortcuts[0]?.combo ?? ""
    readonly property string currentText: action?.shortcuts[0]?.displayText ?? ""

    //% "Bind a Hotkey"
    title: qsTrId("dialogs.hotkey.title")
    windowResizable: false
    standardButtons: Dialog.Cancel

    function bind(action: EmuAction) {
        dialog.action = action;
        dialog.open();
    }

    // Resets the action's shortcuts to their defaults, opening the conflict prompt only if they're taken.
    function restoreDefaults(action: EmuAction) {
        const conflicts = dialog.manager.defaultConflicts(action);
        if (conflicts.length === 0) {
            action.resetShortcuts();
            return;
        }
        dialog.action = action;
        dialog.pendingReset = true;
        dialog.pendingText = action.defaultShortcuts.map(shortcut => shortcut.displayText).filter(text => text).join(", ");
        dialog.pendingConflicts = conflicts;
        dialog.open();
    }

    // Asks for a combo without changing any action; close the dialog to accept an answer.
    function prompt(caption: string) {
        dialog.caption = caption;
        dialog.prompting = true;
        dialog.open();
    }

    function apply(combo: string) {
        if (dialog.prompting) {
            dialog.promptAnswered(combo);
            // still open, so the combo wasn't accepted
            if (dialog.prompting)
                recorder.reset();
            return;
        }
        dialog.manager.setShortcut(dialog.action, combo);
        dialog.close();
    }

    function record(combo: string) {
        if (dialog.prompting) {
            dialog.apply(combo);
            return;
        }
        if (combo === dialog.currentCombo) {
            dialog.close();
            return;
        }
        const conflicts = dialog.manager.conflicts(dialog.action, combo);
        if (conflicts.length === 0) {
            dialog.apply(combo);
            return;
        }
        dialog.pendingCombo = combo;
        dialog.pendingText = recorder.displayText;
        dialog.pendingConflicts = conflicts;
        btnKeepNew.forceActiveFocus();
    }

    // Applies the pending change despite the conflicts.
    function proceed() {
        if (dialog.pendingReset) {
            dialog.action.resetShortcuts();
            dialog.close();
        } else {
            dialog.apply(dialog.pendingCombo);
        }
    }

    function keepNew() {
        for (const key of dialog.pendingConflicts)
            dialog.manager.setShortcut(dialog.manager.findAction(key), "");
        dialog.proceed();
    }

    // Keeps the other actions' shortcuts: a reset is cancelled, a recorded combo leaves this action unbound.
    function keepOld() {
        if (dialog.pendingReset)
            dialog.close();
        else
            dialog.apply("");
    }

    onOpened: {
        if (dialog.resolving) {
            btnKeepNew.forceActiveFocus();
            return;
        }
        recorder.reset();
        recorder.forceActiveFocus();
    }
    onClosed: {
        dialog.pendingConflicts = [];
        dialog.pendingReset = false;
        dialog.action = null;
        if (dialog.prompting) {
            dialog.prompting = false;
            dialog.promptClosed();
        }
    }

    contentItem: ColumnLayout {
        spacing: 10

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            font.bold: true
            textFormat: Text.PlainText
            text: dialog.prompting ? dialog.caption : dialog.action?.text ?? ""
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            visible: !dialog.prompting
            text: {
                //% "(none)"
                const none = qsTrId("misc.no-hotkey");
                //% "Current: %1"
                return qsTrId("dialogs.hotkey.current").arg(dialog.currentText || none);
            }
        }

        Frame {
            Layout.fillWidth: true
            Layout.preferredWidth: 300
            Layout.preferredHeight: 40
            visible: !dialog.resolving

            background: Rectangle {
                color: dialog.palette.base
                border.width: recorder.activeFocus ? 2 : 1
                border.color: recorder.activeFocus ? dialog.palette.highlight : Qt.alpha(dialog.palette.windowText, 0.25)
            }

            EmuShortcutRecorder {
                id: recorder
                anchors.fill: parent
                enabled: !dialog.resolving

                Accessible.role: Accessible.EditableText
                Accessible.name: dialog.title
                Accessible.description: hint.text

                onRecorded: combo => dialog.record(combo)
                onCleared: dialog.apply("")

                Label {
                    anchors.centerIn: parent
                    color: dialog.palette.text
                    //% "(awaiting key or mouse press...)"
                    text: recorder.displayText || qsTrId("dialogs.hotkey.awaiting")
                }
            }
        }
        Label {
            id: hint
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            visible: !dialog.resolving
            opacity: 0.7
            //% "Press Esc to unbind."
            text: qsTrId("dialogs.hotkey.hint")
        }

        Label {
            Layout.fillWidth: true
            Layout.maximumWidth: 300
            visible: dialog.resolving
            wrapMode: Text.Wrap
            text: {
                const names = dialog.pendingConflicts.map(key => "- " + (dialog.manager.findAction(key)?.text ?? key));
                //% "The key combination %1 is already used by:"
                return qsTrId("dialogs.hotkey.conflict").arg(dialog.pendingText) + "\n\n" + names.join("\n") + "\n\n"
                    //% "How would you like to proceed?"
                    + qsTrId("dialogs.hotkey.conflict-question");
            }
        }
    }

    footer: DialogButtonBox {
        Button {
            visible: !dialog.resolving
            //% "Clear Hotkey"
            text: qsTrId("dialogs.hotkey.clear")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.apply("")
        }
        Button {
            id: btnKeepNew
            visible: dialog.resolving
            //% "Keep New"
            text: qsTrId("dialogs.hotkey.keep-new")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.keepNew()
        }
        Button {
            visible: dialog.resolving
            //% "Keep Old"
            text: qsTrId("dialogs.hotkey.keep-old")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.keepOld()
        }
        Button {
            visible: dialog.resolving
            //% "Proceed Anyway"
            text: qsTrId("dialogs.hotkey.proceed")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: dialog.proceed()
        }
    }
}
