/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QKeyCombination>
#include <QKeySequence>
#include <QVariant>
#include <qqmlintegration.h>

/**
 * @brief Functions exposed to QML to improve key and mouse handling.
 */
class ActionHelpers : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
  public:
    ActionHelpers(QObject *parent = nullptr) : QObject(parent) {}

    /**
     * @brief The combos bound to a standard key on this platform, in portable text, primary binding first.
     * @return Empty if the platform has no binding; multi-key sequences are skipped.
     */
    Q_INVOKABLE QStringList standardKeyCombos(QKeySequence::StandardKey key);
};

constexpr size_t bleh = sizeof(QVariant);
