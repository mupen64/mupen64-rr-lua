/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstanceManager.hpp"
#include "EmuContext.hpp"

#include <Common.Views/LuaHints.hpp>

#include <utility>
#include <qabstractitemmodel.h>
#include <QHash>
#include <QHashFunctions>
#include <QObject>
#include <QStringView>
#include <qtmetamacros.h>
#include <QVariant>

namespace
{
template <LuaEvent Key, class... Args> struct Dispatch
{
    LuaInstanceManager *self;
    void operator()(Args... args) const { self->dispatchEvent<Key>(args...); }
};
} // namespace

LuaInstanceManager::LuaInstanceManager(QObject *parent) : QAbstractListModel(parent)
{
}

LuaInstanceManager::~LuaInstanceManager()
{
    clearAll();
}

int LuaInstanceManager::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(m_instances.size());
}

QVariant LuaInstanceManager::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_instances.size())
    {
        return QVariant();
    }

    auto *inst = m_instances[index.row()];
    switch (role)
    {
    case NameRole:
        return inst->name();
    case PathRole:
        return inst->path();
    case RunningRole:
        return inst->isRunning();
    case TrustedRole:
        return inst->isTrusted();
    case LogsRole:
        return inst->logs();
    case LastErrorRole:
        return inst->lastError();
    case InstanceRole:
        return QVariant::fromValue(inst);
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> LuaInstanceManager::roleNames() const
{
    static const QHash<int, QByteArray> s_roles = {
        {NameRole, "name"},
        {PathRole, "path"},
        {RunningRole, "running"},
        {TrustedRole, "trusted"},
        {LogsRole, "logs"},
        {LastErrorRole, "lastError"},
        {InstanceRole, "instance"},
    };
    return s_roles;
}

void LuaInstanceManager::setContext(EmuContext *ctx)
{
    if (m_context == ctx) return;

    if (m_context)
    {
        // clear all old signal handlers
        disconnect(m_context, nullptr, this, nullptr);
        m_eventConnections = {};
    }

    m_context = ctx;

    if (m_context)
    {
        // emitted on the GUI thread, so it costs the core nothing
        connect(m_context, &EmuContext::displayFrame, this, Dispatch<LuaEvent::UpdateScreen>{this});
        connect(m_context, &EmuContext::emuStopping, this, &LuaInstanceManager::storeAndStopAll);
        connect(m_context, &EmuContext::emuLaunched, this, &LuaInstanceManager::restoreStored);
        for (size_t i = 0; i < m_handlerCounts.size(); ++i)
        {
            if (m_handlerCounts[i] > 0) connectEvent(static_cast<LuaEvent>(i));
        }
    }

    contextChanged();
}

void LuaInstanceManager::storeAndStopAll()
{
    m_storedInstances.clear();
    for (auto *inst : m_instances)
    {
        if (!inst->isRunning()) continue;
        // as on Win32, scripts opting out keep running
        if (inst->queryHint(LUA_HINT_RESTART_WITH_EMU) == "0") continue;
        m_storedInstances.append(inst);
    }

    for (const auto &inst : m_storedInstances) inst->stop();
}

void LuaInstanceManager::restoreStored()
{
    const auto stored = std::exchange(m_storedInstances, {});
    for (const auto &inst : stored)
    {
        // skip removed instances, which may not be deleted yet, and ones the user started meanwhile
        if (!inst || !m_instances.contains(inst.get()) || inst->isRunning()) continue;
        inst->start();
    }
}

void LuaInstanceManager::onHandlerCountChanged(LuaEvent key, int delta)
{
    const auto i = static_cast<size_t>(key);
    const int old = m_handlerCounts[i];
    m_handlerCounts[i] += delta;

    if (old == 0 && m_handlerCounts[i] > 0)
    {
        connectEvent(key);
    }
    else if (old > 0 && m_handlerCounts[i] == 0)
    {
        disconnect(m_eventConnections[i]);
        m_eventConnections[i] = {};
    }
}

void LuaInstanceManager::connectEvent(LuaEvent key)
{
    auto &connection = m_eventConnections[static_cast<size_t>(key)];
    if (!m_context || connection) return;

    switch (key)
    {
    case LuaEvent::VI:
        connection = connect(m_context, &EmuContext::newVI, this, Dispatch<LuaEvent::VI>{this});
        break;
    case LuaEvent::Input:
        connection = connect(m_context, &EmuContext::overrideInput, this, Dispatch<LuaEvent::Input, int32_t>{this});
        break;
    case LuaEvent::Interval:
        connection = connect(m_context, &EmuContext::interval, this, Dispatch<LuaEvent::Interval>{this});
        break;
    case LuaEvent::SaveState:
        connection = connect(m_context, &EmuContext::stateSaved, this, Dispatch<LuaEvent::SaveState>{this});
        break;
    case LuaEvent::LoadState:
        connection = connect(m_context, &EmuContext::stateLoaded, this, Dispatch<LuaEvent::LoadState>{this});
        break;
    case LuaEvent::Reset:
        connection = connect(m_context, &EmuContext::emuReset, this, Dispatch<LuaEvent::Reset>{this});
        break;
    case LuaEvent::PlayMovie:
        connection = connect(m_context, &EmuContext::moviePlayed, this, Dispatch<LuaEvent::PlayMovie>{this});
        break;
    case LuaEvent::StopMovie:
        connection = connect(m_context, &EmuContext::movieStopped, this, Dispatch<LuaEvent::StopMovie>{this});
        break;
    default:
        // not fed by a blocking core callback
        break;
    }
}

void LuaInstanceManager::setMainDisplay(EmuDisplay *display)
{
    if (m_mainDisplay == display) return;
    m_mainDisplay = display;
    for (auto *inst : m_instances) inst->setMainDisplay(display);
    mainDisplayChanged();
}

void LuaInstanceManager::connectInstance(LuaInstance *inst, int row)
{
    auto notifyRowChanged = [this, inst]() {
        int r = m_instances.indexOf(inst);
        if (r >= 0)
        {
            QModelIndex idx = index(r);
            dataChanged(idx, idx);
        }
    };

    connect(inst, &LuaInstance::runningChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::logsChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::lastErrorChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::trustedChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::nameChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::pathChanged, this, notifyRowChanged);
    connect(inst, &LuaInstance::handlerCountChanged, this, &LuaInstanceManager::onHandlerCountChanged);
}

LuaInstance *LuaInstanceManager::addInstance(const QString &path, bool autoStart)
{
    int newRow = static_cast<int>(m_instances.size());
    beginInsertRows(QModelIndex(), newRow, newRow);

    auto *inst = new LuaInstance(path, this);
    inst->setMainDisplay(m_mainDisplay);
    m_instances.append(inst);
    connectInstance(inst, newRow);

    endInsertRows();

    countChanged();
    instancesChanged();
    instanceAdded(inst);

    if (autoStart)
    {
        inst->start();
    }

    return inst;
}

void LuaInstanceManager::removeInstance(int index)
{
    if (index < 0 || index >= m_instances.size()) return;

    auto *inst = m_instances[index];
    beginRemoveRows(QModelIndex(), index, index);

    inst->stop();
    m_instances.removeAt(index);

    endRemoveRows();

    countChanged();
    instancesChanged();
    instanceRemoved(inst);

    inst->deleteLater();
}

void LuaInstanceManager::removeInstance(LuaInstance *instance)
{
    int idx = m_instances.indexOf(instance);
    if (idx >= 0)
    {
        removeInstance(idx);
    }
}

LuaInstance *LuaInstanceManager::get(int index) const
{
    if (index < 0 || index >= m_instances.size()) return nullptr;
    return m_instances[index];
}

LuaInstance *LuaInstanceManager::getByPath(const QString &path) const
{
    for (auto *inst : m_instances)
    {
        if (inst->path() == path) return inst;
    }
    return nullptr;
}

void LuaInstanceManager::startAll()
{
    for (auto *inst : m_instances)
    {
        if (!inst->isRunning()) inst->start();
    }
}

void LuaInstanceManager::stopAll()
{
    for (auto *inst : m_instances)
    {
        if (inst->isRunning()) inst->stop();
    }
}

void LuaInstanceManager::restartAll()
{
    for (auto *inst : m_instances)
    {
        inst->restart();
    }
}

void LuaInstanceManager::clearAll()
{
    if (m_instances.isEmpty()) return;

    beginResetModel();
    for (auto *inst : m_instances)
    {
        inst->stop();
        instanceRemoved(inst);
        inst->deleteLater();
    }
    m_instances.clear();
    endResetModel();

    countChanged();
    instancesChanged();
}
