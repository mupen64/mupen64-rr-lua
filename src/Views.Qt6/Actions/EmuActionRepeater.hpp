/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QList>
#include <QObject>
#include <QQmlComponent>
#include <qqmlintegration.h>

#include "EmuMenu.hpp"

/**
 * @brief Instantiates a delegate once per model index, in place of itself.
 */
class EmuActionRepeater : public EmuActionElement
{
    Q_OBJECT
    QML_ELEMENT

    /** @brief The number of delegate instances. */
    Q_PROPERTY(int model READ model WRITE setModel NOTIFY modelChanged)
    /** @brief The element to instantiate; receives a required `index` property. */
    Q_PROPERTY(QQmlComponent *delegate READ delegate WRITE setDelegate NOTIFY delegateChanged REQUIRED)

  public:
    using EmuActionElement::EmuActionElement;

    int model() const;
    void setModel(int model);

    QQmlComponent *delegate() const;
    void setDelegate(QQmlComponent *delegate);

    void collect(QList<EmuMenu *> &out) override;

  signals:
    void modelChanged();
    void delegateChanged();

  private:
    int m_model{0};
    QQmlComponent *m_delegate{nullptr};
    // owned by this repeater, recreated when the model or delegate changes
    QList<EmuActionElement *> m_instances;
};
