/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QList>
#include <QObject>
#include <QQmlComponent>
#include <QQmlParserStatus>
#include <qqmlintegration.h>

#include "Models/EmuMenu.hpp"

/**
 * @brief Instantiates a sequence of `EmuActionElement`s using an integer model.
 * @note The model and delegate are fixed once the component completes (or is first collected, if created from C++).
 */
class EmuActionRepeater : public EmuActionElement, public QQmlParserStatus // NOLINT(misc-multiple-inheritance)
{
    Q_OBJECT
    QML_ELEMENT
    Q_INTERFACES(QQmlParserStatus)
    Q_CLASSINFO("DefaultProperty", "delegate")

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

    void classBegin() override;
    void componentComplete() override;

    void collect(QList<EmuMenu *> &out) override;

  signals:
    void modelChanged();
    void delegateChanged();

  private:
    /** @brief Creates the instances and locks the model and delegate; does nothing once locked. */
    void instantiate();

    int m_model{0};
    QQmlComponent *m_delegate{nullptr};
    // owned by this repeater, created once by instantiate()
    QList<EmuActionElement *> m_instances;
    bool m_locked{false};
};
