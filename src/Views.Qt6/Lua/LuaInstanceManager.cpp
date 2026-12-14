/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaInstanceManager.hpp"
#include "EmuContext.hpp"
#include <qabstractitemmodel.h>
#include <QHash>
#include <QHashFunctions>
#include <QObject>
#include <QStringView>
#include <qtmetamacros.h>
#include <QVariant>

namespace
{
template <LuaCallbackKey Key, class... Args> struct Dispatch
{
    LuaInstanceManager *self;
    void operator()(Args... args) const { self->dispatchCallback<Key>(args...); }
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
    static const QHash<int, QByteArray> roles = {
        {NameRole, "name"},
        {PathRole, "path"},
        {RunningRole, "running"},
        {TrustedRole, "trusted"},
        {LogsRole, "logs"},
        {LastErrorRole, "lastError"},
        {InstanceRole, "instance"},
    };
    return roles;
}

void LuaInstanceManager::setContext(EmuContext *ctx)
{
    if (m_context == ctx) return;

    if (m_context)
    {
        // clear all old signal handlers
        disconnect(m_context, nullptr, this, nullptr);
    }

    m_context = ctx;

    if (m_context)
    {
        // hook into necessary callbacks for Lua
        connect(m_context, &EmuContext::displayFrame, this, Dispatch<LuaCallbackKey::UpdateScreen>{this});
        connect(m_context, &EmuContext::newVI, this, Dispatch<LuaCallbackKey::VI>{this});
        connect(m_context, &EmuContext::overrideInput, this, Dispatch<LuaCallbackKey::Input, int32_t>{this});
        connect(m_context, &EmuContext::interval, this, Dispatch<LuaCallbackKey::Interval>{this});
        connect(m_context, &EmuContext::stateSaved, this, Dispatch<LuaCallbackKey::SaveState>{this});
        connect(m_context, &EmuContext::stateLoaded, this, Dispatch<LuaCallbackKey::LoadState>{this});
        connect(m_context, &EmuContext::emuReset, this, Dispatch<LuaCallbackKey::Reset>{this});
        connect(m_context, &EmuContext::moviePlayed, this, Dispatch<LuaCallbackKey::PlayMovie>{this});
        connect(m_context, &EmuContext::movieStopped, this, Dispatch<LuaCallbackKey::StopMovie>{this});
    }

    contextChanged();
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
