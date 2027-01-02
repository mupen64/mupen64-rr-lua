/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EmuShortcutTracker.hpp"

#include <algorithm>
#include <utility>
#include <variant>

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWindow>

#include "ActionScope.hpp"
#include "Models/EmuAction.hpp"
#include "Models/EmuActionManager.hpp"
#include "Models/EmuShortcut.hpp"
#include "KeyMapping.hpp"

namespace
{
// Calls fn on each of an action's current shortcuts.
template <typename Fn> void forEachShortcut(EmuAction *action, Fn &&fn)
{
    QQmlListProperty<EmuShortcut> shortcuts = action->shortcuts();
    const qsizetype count = shortcuts.count(&shortcuts);
    for (qsizetype i = 0; i < count; ++i)
    {
        if (const EmuShortcut *shortcut = shortcuts.at(&shortcuts, i)) fn(*shortcut);
    }
}

bool hasParams(EmuAction *action)
{
    QQmlListProperty<EmuActionParam> params = action->params();
    return params.count && params.count(&params) > 0;
}

// Whether the window's focus object accepts a ShortcutOverride for the key, e.g. a text field.
bool isClaimedByFocusObject(const QWindow *window, const QKeyEvent &event)
{
    QObject *focus = window->focusObject();
    if (!focus) return false;

    // The same probe QShortcutMap sends: editable text fields accept it for keys they handle themselves.
    QKeyEvent probe(QEvent::ShortcutOverride, event.key(), event.modifiers(), event.nativeScanCode(),
        event.nativeVirtualKey(), event.nativeModifiers(), event.text(), event.isAutoRepeat(), event.count(),
        event.device());
    probe.ignore();
    QCoreApplication::sendEvent(focus, &probe);
    return probe.isAccepted();
}
} // namespace

EmuShortcutTracker::EmuShortcutTracker(EmuActionManager *manager, QObject *parent) : QObject(parent), m_manager(manager)
{
    qApp->installEventFilter(this);
    // Releases never arrive for keys let go while another application has focus.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive) releaseAll();
    });
}

EmuShortcutTracker::~EmuShortcutTracker()
{
    releaseAll();
    qApp->removeEventFilter(this);
}

bool EmuShortcutTracker::isSuspended() const
{
    return m_suspended;
}

void EmuShortcutTracker::setSuspended(bool suspended)
{
    if (suspended) releaseAll();
    m_suspended = suspended;
}

void EmuShortcutTracker::lock(std::vector<std::unique_ptr<EmuShortcut>> only)
{
    m_locked = true;
    m_lockedShortcuts = std::move(only);
}

void EmuShortcutTracker::unlock()
{
    m_locked = false;
    m_lockedShortcuts.clear();
}

bool EmuShortcutTracker::isLocked() const
{
    return m_locked;
}

const std::vector<std::unique_ptr<EmuShortcut>> &EmuShortcutTracker::lockedShortcuts() const
{
    return m_lockedShortcuts;
}

void EmuShortcutTracker::releaseAll()
{
    while (!m_held.isEmpty()) releaseHeld(m_held.size() - 1);
}

bool EmuShortcutTracker::eventFilter(QObject *watched, QEvent *event)
{
    // Qt Quick and widgets forward input from the window to its items through sendEvent, which passes this filter
    // again; only the window's copy is handled.
    if (!watched->isWindowType()) return false;
    auto *window = static_cast<QWindow *>(watched);

    switch (event->type())
    {
    case QEvent::KeyPress:
        return handleKeyPress(window, static_cast<QKeyEvent *>(event));
    case QEvent::KeyRelease:
        return handleKeyRelease(static_cast<QKeyEvent *>(event));
    case QEvent::MouseButtonPress:
        return handleMousePress(window, static_cast<QMouseEvent *>(event));
    case QEvent::MouseButtonRelease:
        return handleMouseRelease(static_cast<QMouseEvent *>(event));
    default:
        // MouseButtonDblClick follows its own MouseButtonPress, which was already handled.
        return false;
    }
}

bool EmuShortcutTracker::handleKeyPress(QWindow *window, QKeyEvent *event)
{
    if (event->isAutoRepeat())
    {
        // Swallow repeats of a held shortcut so they don't reach the focused item; never re-press.
        return std::ranges::any_of(m_held, [&](const HeldShortcut &held) { return isSameKey(held, *event); });
    }
    if (m_suspended || !m_manager) return false;

    const QList<QKeyCombination> candidates = KeyMapping::possibleKeys(*event);
    if (candidates.isEmpty()) return false;
    const bool keypad = event->modifiers().testFlag(Qt::KeypadModifier);
    const QString scope = ActionScope::scope(window);

    QList<EmuAction *> matched;
    for (EmuAction *action : m_manager->actions())
    {
        bool hit = false;
        forEachShortcut(action, [&](const EmuShortcut &shortcut) {
            hit = hit ||
                  (shortcut.appliesTo(scope) && shortcut.matches(candidates, keypad) && !isShortcutLocked(shortcut));
        });
        if (hit) matched.append(action);
    }
    if (matched.isEmpty() || isClaimedByFocusObject(window, *event)) return false;

    bool triggered = false;
    for (EmuAction *action : std::as_const(matched))
    {
        if (!pressAction(action)) continue;
        triggered = true;
        if (hasParams(action)) continue; // nothing to release; the parameter UI invokes it later
        m_held.append({
            .action = action,
            .trigger = Qt::Key(candidates.first().key()),
            .nativeScanCode = event->nativeScanCode(),
            .nativeVirtualKey = event->nativeVirtualKey(),
        });
    }
    return triggered;
}

bool EmuShortcutTracker::handleKeyRelease(QKeyEvent *event)
{
    // X11 reports auto-repeat as release/press pairs; only the final release counts.
    if (event->isAutoRepeat()) return false;

    bool released = false;
    for (qsizetype i = m_held.size() - 1; i >= 0; --i)
    {
        if (!isSameKey(m_held[i], *event)) continue;
        releaseHeld(i);
        released = true;
    }
    return released;
}

bool EmuShortcutTracker::handleMousePress(QWindow *window, QMouseEvent *event)
{
    if (m_suspended || !m_manager) return false;
    const QString scope = ActionScope::scope(window);

    bool triggered = false;
    for (EmuAction *action : m_manager->actions())
    {
        bool hit = false;
        forEachShortcut(action, [&](const EmuShortcut &shortcut) {
            hit = hit || (shortcut.appliesTo(scope) && shortcut.matches(*event) && !isShortcutLocked(shortcut));
        });
        if (!hit || !pressAction(action)) continue;
        triggered = true;
        if (hasParams(action)) continue;
        m_held.append({.action = action, .trigger = event->button()});
    }
    return triggered;
}

bool EmuShortcutTracker::handleMouseRelease(QMouseEvent *event)
{
    bool released = false;
    for (qsizetype i = m_held.size() - 1; i >= 0; --i)
    {
        const auto *button = std::get_if<Qt::MouseButton>(&m_held[i].trigger);
        if (!button || *button != event->button()) continue;
        releaseHeld(i);
        released = true;
    }
    return released;
}

bool EmuShortcutTracker::isShortcutLocked(const EmuShortcut &shortcut) const
{
    if (!m_locked) return false;
    if (m_lockedShortcuts.empty()) return true;
    return std::ranges::any_of(m_lockedShortcuts, [&](const auto &locked) { return locked->conflictsWith(shortcut); });
}

bool EmuShortcutTracker::isSameKey(const HeldShortcut &held, const QKeyEvent &event)
{
    const auto *key = std::get_if<Qt::Key>(&held.trigger);
    if (!key) return false;
    if (held.nativeScanCode != 0) return held.nativeScanCode == event.nativeScanCode();
    if (held.nativeVirtualKey != 0) return held.nativeVirtualKey == event.nativeVirtualKey();
    // No native data (synthetic events, or the key with virtual key 0 on macOS): compare the unmodified key.
    const QList<QKeyCombination> candidates = KeyMapping::possibleKeys(event);
    return candidates.isEmpty() ? event.key() == *key : candidates.first().key() == *key;
}

bool EmuShortcutTracker::pressAction(EmuAction *action)
{
    // Actions with parameters can't be held; the manager asks the UI for their arguments instead.
    if (hasParams(action)) return m_manager && m_manager->trigger(action);
    // As on Windows, a shortcut takes over a menu latch: the action stays down until the shortcut is released.
    if (m_manager && m_manager->takeLatch(action)) return true;
    return action->press();
}

void EmuShortcutTracker::releaseHeld(qsizetype index)
{
    const HeldShortcut held = m_held.takeAt(index);
    if (held.action) held.action->release();
}
