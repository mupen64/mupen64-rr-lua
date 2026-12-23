/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QWindow>
#include <QtQml/QtQml>
#include <QtQmlIntegration/QtQmlIntegration>

/**
 * @brief Attached properties class for `ActionScope`.
 */
class ActionScopeAttached : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString scope READ scope WRITE setScope NOTIFY scopeChanged)
    QML_ANONYMOUS

  public:
    ActionScopeAttached(QObject *parent = nullptr) : QObject(parent) {}

    QString scope() const { return m_scope; }
    void setScope(const QString &scope)
    {
        if (m_scope == scope) return;
        m_scope = scope;
        scopeChanged();
    }

  signals:
    void scopeChanged();

  private:
    QString m_scope;
};

/**
 * @brief Marks a window with a particular scope.
 */
class ActionScope : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("ActionScope only provides attached properties.")
    QML_ATTACHED(ActionScopeAttached)

  public:
    static ActionScopeAttached *qmlAttachedProperties(QObject *object);

    /** @brief Convenience getter for attached `ActionScope.scope` in QML. */
    static QString scope(QWindow *window)
    {
        using namespace Qt::Literals;
        ActionScopeAttached *attached =
            qobject_cast<ActionScopeAttached *>(qmlAttachedPropertiesObject<ActionScope>(window, false));
        return attached ? attached->scope() : u""_s;
    }

    /** @brief Convenience setter for attached `ActionScope.scope` in QML. */
    static void setScope(QWindow *window, const QString &scope)
    {
        using namespace Qt::Literals;
        ActionScopeAttached *attached =
            qobject_cast<ActionScopeAttached *>(qmlAttachedPropertiesObject<ActionScope>(window, true));
        if (attached) attached->setScope(scope);
    }
};
