/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QKeyCombination>
#include <QVariant>
#include <QQmlListProperty>
#include <qqmlintegration.h>

class EmuShortcut : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString combo READ combo WRITE setCombo NOTIFY comboChanged)
    Q_PROPERTY(QList<QString> contexts READ contexts WRITE setContexts NOTIFY contextsChanged)
public:
    using QObject::QObject;

    QString combo() const;
    void setCombo(const QString &combo);

    QList<QString> contexts() const;
    void setContexts(const QList<QString> &contexts);

signals:
    void comboChanged();
    void contextsChanged();

private:
    QKeyCombination m_combo;
    QList<QString> m_contexts{"window.builtin.main", "window.lua.*"};
};
