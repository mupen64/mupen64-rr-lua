/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Models/EmuActionRepeater.hpp"
#include "Logging.hpp"

#include <utility>

#include <QDebug>
#include <QQmlContext>
#include <QQmlEngine>
#include <QVariantMap>

int EmuActionRepeater::model() const
{
    return m_model;
}

void EmuActionRepeater::setModel(int model)
{
    if (m_model == model) return;
    if (m_locked)
    {
        qCWarning(Logging::lcView) << "EmuActionRepeater: model can't change after the component completes";
        return;
    }
    if (model < 0)
    {
        qCWarning(Logging::lcView) << "EmuActionRepeater: negative model" << model << "treated as 0";
        model = 0;
    }
    m_model = model;
    modelChanged();
}

QQmlComponent *EmuActionRepeater::delegate() const
{
    return m_delegate;
}

void EmuActionRepeater::setDelegate(QQmlComponent *delegate)
{
    if (m_delegate == delegate) return;
    if (m_locked)
    {
        qCWarning(Logging::lcView) << "EmuActionRepeater: delegate can't change after the component completes";
        return;
    }
    m_delegate = delegate;
    delegateChanged();
}

void EmuActionRepeater::classBegin()
{
}

void EmuActionRepeater::componentComplete()
{
    instantiate();
}

void EmuActionRepeater::collect(QList<EmuMenu *> &out)
{
    // Repeaters created from C++ never complete, so collecting locks them instead.
    instantiate();
    for (EmuActionElement *instance : std::as_const(m_instances)) instance->collect(out);
}

void EmuActionRepeater::instantiate()
{
    if (m_locked) return;
    m_locked = true;
    if (m_model == 0) return;
    if (!m_delegate)
    {
        qCWarning(Logging::lcView) << "EmuActionRepeater: no delegate to instantiate";
        return;
    }
    if (!m_delegate->isReady())
    {
        qCWarning(Logging::lcView) << "EmuActionRepeater: delegate isn't ready:" << m_delegate->errorString();
        return;
    }

    // Instances see the repeater's scope, as if declared in its place.
    QQmlContext *context = qmlContext(this);
    for (int i = 0; i < m_model; ++i)
    {
        QObject *object = m_delegate->createWithInitialProperties({{QStringLiteral("index"), i}}, context);
        if (!object)
        {
            qCWarning(Logging::lcView) << "EmuActionRepeater: failed to create instance" << i << ":"
                                       << m_delegate->errorString();
            continue;
        }
        auto *element = qobject_cast<EmuActionElement *>(object);
        if (!element)
        {
            qCWarning(Logging::lcView) << "EmuActionRepeater: delegate root must be a menu, action or repeater, not"
                                       << object;
            delete object;
            continue;
        }
        element->setParent(this);
        QQmlEngine::setObjectOwnership(element, QQmlEngine::CppOwnership);
        m_instances.append(element);
    }
}
