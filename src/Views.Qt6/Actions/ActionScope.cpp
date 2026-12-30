/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ActionScope.hpp"

#include <QObject>
#include <QWindow>
#include <QQmlInfo>

ActionScopeAttached *ActionScope::qmlAttachedProperties(QObject *object)
{
    auto *window = qobject_cast<QWindow *>(object);
    if (!window)
    {
        qmlWarning(object) << "Action scopes may only be set on a QWindow";
        return nullptr;
    }
    return new ActionScopeAttached(object);
}
