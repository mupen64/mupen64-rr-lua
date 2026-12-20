/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "KeyMapping.hpp"

#include <QKeyEvent>
#include <QtGui/private/qkeymapper_p.h>

// QKeyMapper::possibleKeys(const QKeyEvent *) -> QList<QKeyCombination> is unchanged from Qt 6.7 through 6.12;
// before 6.7 it took a non-const QKeyEvent * and returned QList<int>.
#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
#error "KeyMapping requires Qt 6.7 or later for QKeyMapper::possibleKeys."
#elif QT_VERSION >= QT_VERSION_CHECK(6, 13, 0)
#warning "KeyMapping uses QKeyMapper::possibleKeys, which has only been checked against Qt 6.7 through 6.12."
#endif

namespace KeyMapping
{
QList<QKeyCombination> possibleKeys(const QKeyEvent &event)
{
    // Same rule as QShortcutMap::nextState: modifier keys alone can't be shortcuts.
    if (event.key() >= Qt::Key_Shift && event.key() <= Qt::Key_ScrollLock) return {};

    QList<QKeyCombination> keys = QKeyMapper::possibleKeys(&event);

    // QShortcutMap retries Shift+Backtab as Shift+Tab when nothing matched.
    if (event.key() == Qt::Key_Backtab && (event.modifiers() & Qt::ShiftModifier))
    {
        const QKeyEvent tab(event.type(), Qt::Key_Tab, event.modifiers(), event.text());
        keys.append(QKeyMapper::possibleKeys(&tab));
    }

    return keys;
}

bool matches(const QKeyEvent &event, const QKeyCombination combo)
{
    // QShortcutMap retries without KeypadModifier; we don't, since numpad keys are distinct shortcuts.
    return possibleKeys(event).contains(combo);
}
} // namespace KeyMapping
