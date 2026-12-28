/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuAction.hpp"
#include "Logging.hpp"

#include <algorithm>
#include <utility>

#include "Models/EmuActionParam.hpp"
#include "Models/EmuShortcut.hpp"

#include <QDebug>
#include <QJSEngine>

bool EmuAction::isEnabled() const
{
    return m_enabled;
}

void EmuAction::setEnabled(bool enabled)
{
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    enabledChanged();
}

bool EmuAction::isActive() const
{
    return m_active;
}

void EmuAction::setActive(bool active)
{
    if (m_active == active) return;
    m_active = active;
    activeChanged();
}

EmuAction::Type EmuAction::getType() const
{
    return m_type;
}

void EmuAction::setType(Type type)
{
    if (m_type == type) return;
    m_type = type;
    typeChanged();
}

QQmlListProperty<EmuActionParam> EmuAction::params()
{
    return {this, &m_params};
}

QQmlListProperty<EmuShortcut> EmuAction::shortcuts()
{
    return {this, nullptr, &EmuAction::appendShortcut, &EmuAction::shortcutCount, &EmuAction::shortcutAt,
        &EmuAction::clearShortcuts, &EmuAction::replaceShortcut, &EmuAction::removeLastShortcut};
}

QQmlListProperty<EmuShortcut> EmuAction::defaultShortcuts()
{
    return {this, nullptr, &EmuAction::appendDefaultShortcut, &EmuAction::defaultShortcutCount,
        &EmuAction::defaultShortcutAt, &EmuAction::clearDefaultShortcuts};
}

bool EmuAction::isShortcutDefaulted() const
{
    return m_shortcutDefaulted;
}

void EmuAction::resetShortcuts()
{
    // Goes through the list property so the list functions' side effects apply.
    QQmlListProperty<EmuShortcut> list = shortcuts();
    list.clear(&list);
    for (const EmuShortcut *def : std::as_const(m_defaultShortcuts))
    {
        auto *copy = new EmuShortcut(this);
        copy->setTrigger(def->trigger(), def->modifiers());
        copy->setContexts(def->contexts());
        list.append(&list, copy);
    }
}

bool EmuAction::press(const QVariantMap &args)
{
    if (!m_enabled) return false;
    // As on Windows: actions without parameters ignore any arguments; others need exactly their parameters' keys.
    if (!m_params.isEmpty())
    {
        if (args.size() != m_params.size()) return false;
        const bool missingArg =
            std::ranges::any_of(m_params, [&](const EmuActionParam *param) { return !args.contains(param->key()); });
        if (missingArg) return false;
    }

    ++m_pressCount;
    // Hold actions only report the first of overlapping presses; the others report every press.
    if (m_type != Hold || m_pressCount == 1) pressed(args);
    return true;
}

void EmuAction::release()
{
    if (m_pressCount == 0) return;
    --m_pressCount;
    if (m_type == Hold && m_pressCount == 0) released();
}

namespace
{
EmuAction *listOwner(const QQmlListProperty<EmuShortcut> *list)
{
    return static_cast<EmuAction *>(list->object);
}
} // namespace

void EmuAction::appendShortcut(QQmlListProperty<EmuShortcut> *list, EmuShortcut *shortcut)
{
    EmuAction *self = listOwner(list);
    if (!shortcut)
    {
        qCWarning(Logging::lcView) << "EmuAction: ignoring null shortcut appended to" << self->key();
        return;
    }
    self->attachShortcut(shortcut);
    self->m_shortcuts.append(shortcut);
    self->notifyShortcutsChanged();
}

qsizetype EmuAction::shortcutCount(QQmlListProperty<EmuShortcut> *list)
{
    return listOwner(list)->m_shortcuts.size();
}

EmuShortcut *EmuAction::shortcutAt(QQmlListProperty<EmuShortcut> *list, qsizetype index)
{
    return listOwner(list)->m_shortcuts.value(index, nullptr);
}

void EmuAction::clearShortcuts(QQmlListProperty<EmuShortcut> *list)
{
    EmuAction *self = listOwner(list);
    if (self->m_shortcuts.isEmpty()) return;
    const QList<EmuShortcut *> old = std::exchange(self->m_shortcuts, {});
    for (EmuShortcut *shortcut : old) self->detachShortcut(shortcut);
    self->notifyShortcutsChanged();
}

void EmuAction::replaceShortcut(QQmlListProperty<EmuShortcut> *list, qsizetype index, EmuShortcut *shortcut)
{
    EmuAction *self = listOwner(list);
    if (index < 0 || index >= self->m_shortcuts.size()) return;
    if (!shortcut)
    {
        qCWarning(Logging::lcView) << "EmuAction: ignoring null shortcut assigned to" << self->key();
        return;
    }
    EmuShortcut *old = self->m_shortcuts[index];
    if (old == shortcut) return;
    self->attachShortcut(shortcut);
    self->m_shortcuts[index] = shortcut;
    self->detachShortcut(old);
    self->notifyShortcutsChanged();
}

void EmuAction::removeLastShortcut(QQmlListProperty<EmuShortcut> *list)
{
    EmuAction *self = listOwner(list);
    if (self->m_shortcuts.isEmpty()) return;
    self->detachShortcut(self->m_shortcuts.takeLast());
    self->notifyShortcutsChanged();
}

void EmuAction::attachShortcut(EmuShortcut *shortcut)
{
    if (!shortcut->parent() && QJSEngine::objectOwnership(shortcut) == QJSEngine::JavaScriptOwnership)
    {
        // Shortcuts created in JS would otherwise be garbage-collected while still in use. Parentless shortcuts
        // owned by C++ are left alone, since their owner deletes them.
        shortcut->setParent(this);
        QJSEngine::setObjectOwnership(shortcut, QJSEngine::CppOwnership);
    }
    // Editing a shortcut in place changes the list's contents, and can change whether it matches the defaults.
    connect(shortcut, &EmuShortcut::comboChanged, this, &EmuAction::onShortcutEdited, Qt::UniqueConnection);
    connect(shortcut, &EmuShortcut::contextsChanged, this, &EmuAction::onShortcutEdited, Qt::UniqueConnection);
}

void EmuAction::detachShortcut(EmuShortcut *shortcut)
{
    // The same object can be listed more than once, or in both lists.
    if (m_shortcuts.contains(shortcut) || m_defaultShortcuts.contains(shortcut)) return;
    disconnect(shortcut, nullptr, this, nullptr);
    if (shortcut->parent() == this) shortcut->deleteLater();
}

void EmuAction::notifyShortcutsChanged()
{
    // Updated first, so handlers of shortcutsChanged see the new value.
    updateShortcutDefaulted();
    shortcutsChanged();
}

void EmuAction::onShortcutEdited()
{
    if (m_shortcuts.contains(qobject_cast<EmuShortcut *>(sender())))
        notifyShortcutsChanged();
    else
        updateShortcutDefaulted();
}

void EmuAction::updateShortcutDefaulted()
{
    const bool defaulted = std::ranges::equal(
        m_shortcuts, m_defaultShortcuts, [](const EmuShortcut *a, const EmuShortcut *b) { return *a == *b; });
    if (m_shortcutDefaulted == defaulted) return;
    m_shortcutDefaulted = defaulted;
    shortcutDefaultedChanged();
}

void EmuAction::appendDefaultShortcut(QQmlListProperty<EmuShortcut> *list, EmuShortcut *shortcut)
{
    EmuAction *self = listOwner(list);
    if (!shortcut)
    {
        qCWarning(Logging::lcView) << "EmuAction: ignoring null default shortcut appended to" << self->key();
        return;
    }
    // Watched too, since a declared default's bindings may be evaluated after it is appended.
    self->attachShortcut(shortcut);
    self->m_defaultShortcuts.append(shortcut);
    self->updateShortcutDefaulted();
}

qsizetype EmuAction::defaultShortcutCount(QQmlListProperty<EmuShortcut> *list)
{
    return listOwner(list)->m_defaultShortcuts.size();
}

EmuShortcut *EmuAction::defaultShortcutAt(QQmlListProperty<EmuShortcut> *list, qsizetype index)
{
    return listOwner(list)->m_defaultShortcuts.value(index, nullptr);
}

void EmuAction::clearDefaultShortcuts(QQmlListProperty<EmuShortcut> *list)
{
    EmuAction *self = listOwner(list);
    if (self->m_defaultShortcuts.isEmpty()) return;
    const QList<EmuShortcut *> old = std::exchange(self->m_defaultShortcuts, {});
    for (EmuShortcut *shortcut : old) self->detachShortcut(shortcut);
    self->updateShortcutDefaulted();
}
