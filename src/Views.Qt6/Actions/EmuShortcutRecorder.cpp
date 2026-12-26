/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuShortcutRecorder.hpp"

#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>

#include "Models/EmuActionManager.hpp"
#include "Models/EmuShortcut.hpp"
#include "EmuShortcutTracker.hpp"
#include "KeyMapping.hpp"

namespace
{
// The modifiers EmuShortcut keeps for mouse buttons.
constexpr Qt::KeyboardModifiers MOUSE_MODIFIERS =
    Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier;

// Held modifiers as localized text, e.g. "Ctrl+Shift+".
QString modifierText(Qt::KeyboardModifiers modifiers)
{
    modifiers &= MOUSE_MODIFIERS;
    if (!modifiers) return {};
    QString text = QKeySequence(QKeyCombination(modifiers, Qt::Key_A)).toString(QKeySequence::NativeText);
    text.chop(1);
    return text;
}

EmuShortcutTracker *tracker()
{
    EmuActionManager *manager = EmuActionManager::instance();
    return manager ? manager->tracker() : nullptr;
}
} // namespace

EmuShortcutRecorder::EmuShortcutRecorder(QQuickItem *parent) : QQuickItem(parent)
{
    setActiveFocusOnTab(true);
    // left clicks only take focus; the others can be recorded
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::BackButton | Qt::ForwardButton);
}

EmuShortcutRecorder::~EmuShortcutRecorder()
{
    setSuspending(false);
}

QString EmuShortcutRecorder::displayText() const
{
    return m_displayText;
}

void EmuShortcutRecorder::reset()
{
    m_showingCombo = false;
    setDisplayText({});
}

bool EmuShortcutRecorder::event(QEvent *event)
{
    // Accepting the override sends every key here, instead of to Shortcuts and menu mnemonics.
    if (event->type() == QEvent::ShortcutOverride)
    {
        event->accept();
        return true;
    }
    return QQuickItem::event(event);
}

void EmuShortcutRecorder::keyPressEvent(QKeyEvent *event)
{
    // Tab and Backtab are accepted too, so they're recorded rather than moving focus.
    event->accept();
    if (event->isAutoRepeat()) return;

    const Qt::KeyboardModifiers modifiers = event->modifiers();
    if (event->key() == Qt::Key_Escape && !(modifiers & MOUSE_MODIFIERS))
    {
        reset();
        cleared();
        return;
    }

    // The first candidate is the platform's preferred form, e.g. "Shift+1" rather than "Shift+!".
    const QList<QKeyCombination> candidates = KeyMapping::possibleKeys(*event);
    if (candidates.isEmpty())
    {
        // a modifier alone starts a new combo
        m_showingCombo = false;
        showModifiers(modifiers);
        return;
    }

    // The key mapper drops KeypadModifier, which keeps numpad keys distinct from their main-keyboard counterparts.
    const QKeyCombination preferred = candidates.first();
    Qt::KeyboardModifiers comboModifiers = preferred.keyboardModifiers() & ~Qt::KeypadModifier;
    if (modifiers.testFlag(Qt::KeypadModifier)) comboModifiers |= Qt::KeypadModifier;

    EmuShortcut shortcut;
    shortcut.setTrigger(preferred.key(), comboModifiers);
    m_showingCombo = true;
    setDisplayText(shortcut.displayText());
    recorded(shortcut.combo());
}

void EmuShortcutRecorder::keyReleaseEvent(QKeyEvent *event)
{
    event->accept();
    if (event->isAutoRepeat()) return;
    showModifiers(event->modifiers());
}

void EmuShortcutRecorder::mousePressEvent(QMouseEvent *event)
{
    event->accept();
    if (event->button() == Qt::LeftButton)
    {
        forceActiveFocus(Qt::MouseFocusReason);
        return;
    }

    EmuShortcut shortcut;
    shortcut.setTrigger(event->button(), event->modifiers() & MOUSE_MODIFIERS);
    m_showingCombo = true;
    setDisplayText(shortcut.displayText());
    recorded(shortcut.combo());
}

void EmuShortcutRecorder::itemChange(ItemChange change, const ItemChangeData &value)
{
    if (change == ItemActiveFocusHasChanged) setSuspending(value.boolValue);
    QQuickItem::itemChange(change, value);
}

void EmuShortcutRecorder::setDisplayText(const QString &text)
{
    if (m_displayText == text) return;
    m_displayText = text;
    displayTextChanged();
}

void EmuShortcutRecorder::showModifiers(Qt::KeyboardModifiers modifiers)
{
    if (m_showingCombo) return;
    setDisplayText(modifierText(modifiers));
}

void EmuShortcutRecorder::setSuspending(bool suspending)
{
    if (m_suspending == suspending) return;
    EmuShortcutTracker *shortcuts = tracker();
    // Only resume what this recorder suspended, and only suspend if no one else has.
    if (!shortcuts || (suspending && shortcuts->isSuspended())) return;
    shortcuts->setSuspended(suspending);
    m_suspending = suspending;
}
