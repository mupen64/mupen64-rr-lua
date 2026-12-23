/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaScriptManager.hpp"
#include "EmuContext.hpp"

#include <Common.Views/LuaHints.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <qabstractitemmodel.h>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>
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
    LuaScriptManager *self;
    void operator()(Args... args) const { self->dispatchEvent<Key>(args...); }
};
} // namespace

LuaScriptManager::LuaScriptManager(QObject *parent) : QAbstractListModel(parent)
{
    m_paintClock.setTimerType(Qt::PreciseTimer);
    connect(&m_paintClock, &QTimer::timeout, this, [this] { paintAll(false); });
    followRefreshRate();
}

LuaScriptManager::~LuaScriptManager()
{
    clearAll();
}

int LuaScriptManager::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) return 0;
    return static_cast<int>(m_instances.size());
}

QVariant LuaScriptManager::data(const QModelIndex &index, int role) const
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

QHash<int, QByteArray> LuaScriptManager::roleNames() const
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

void LuaScriptManager::setContext(EmuContext *ctx)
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
        connect(m_context, &EmuContext::emuStopping, this, &LuaScriptManager::storeAndStopAll);
        connect(m_context, &EmuContext::emuLaunched, this, &LuaScriptManager::restoreStored);
        for (size_t i = 0; i < m_handlerCounts.size(); ++i)
        {
            if (m_handlerCounts[i] > 0) connectEvent(static_cast<LuaEvent>(i));
        }
    }

    contextChanged();
}

void LuaScriptManager::storeAndStopAll()
{
    m_storedInstances.clear();
    for (auto *inst : m_instances)
    {
        if (!inst->isRunning()) continue;
        // as on Win32, scripts opting out keep running
        if (inst->realm()->queryHint(LUA_HINT_RESTART_WITH_EMU) == "0") continue;
        m_storedInstances.append(inst);
    }

    for (const auto &inst : m_storedInstances) inst->stop();
}

void LuaScriptManager::restoreStored()
{
    const auto stored = std::exchange(m_storedInstances, {});
    for (const auto &inst : stored)
    {
        // skip removed instances, which may not be deleted yet, and ones the user started meanwhile
        if (!inst || !m_instances.contains(inst.get()) || inst->isRunning()) continue;
        inst->start();
    }
}

void LuaScriptManager::onHandlerCountChanged(LuaEvent key, int delta)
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

void LuaScriptManager::connectEvent(LuaEvent key)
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

void LuaScriptManager::setMainDisplay(EmuDisplay *display)
{
    if (m_mainDisplay == display) return;
    m_mainDisplay = display;
    for (auto *inst : m_instances) inst->setMainDisplay(display);

    disconnect(m_displayWindowConnection);
    if (m_mainDisplay)
        m_displayWindowConnection =
            connect(m_mainDisplay, &QQuickItem::windowChanged, this, &LuaScriptManager::followRefreshRate);
    followRefreshRate();

    mainDisplayChanged();
}

void LuaScriptManager::paintNow()
{
    paintAll(true);
}

void LuaScriptManager::paintAll(bool force)
{
    const auto now = std::chrono::steady_clock::now();
    // a copy, as a handler's error stops its script, which other scripts must not notice mid-loop
    const auto instances = m_instances;
    for (auto *inst : instances)
    {
        if (LuaRealm *realm = inst->realm()) realm->paintWindows(now, force);
    }
}

bool LuaScriptManager::eventFilter(QObject *watched, QEvent *event)
{
    return QAbstractListModel::eventFilter(watched, event);
}

void LuaScriptManager::startLuaThread()
{
}

void LuaScriptManager::stopLuaThreadAndQuit()
{
}

void LuaScriptManager::updatePaintClock()
{
    const bool anyRunning = std::ranges::any_of(m_instances, &LuaScript::isRunning);
    if (anyRunning && !m_paintClock.isActive())
        m_paintClock.start();
    else if (!anyRunning)
        m_paintClock.stop();
}

void LuaScriptManager::followRefreshRate()
{
    disconnect(m_screenConnection);
    disconnect(m_refreshRateConnection);

    QQuickWindow *window = m_mainDisplay ? m_mainDisplay->window() : nullptr;
    QScreen *screen = window ? window->screen() : QGuiApplication::primaryScreen();
    if (window)
        m_screenConnection = connect(window, &QWindow::screenChanged, this, &LuaScriptManager::followRefreshRate);
    if (screen)
        m_refreshRateConnection =
            connect(screen, &QScreen::refreshRateChanged, this, &LuaScriptManager::followRefreshRate);

    const qreal rate = screen && screen->refreshRate() > 0 ? screen->refreshRate() : 60.0;
    // rounded up: a tick shorter than a frame would make a target of the refresh rate skip every other tick
    m_paintClock.setInterval(static_cast<int>(std::ceil(1000.0 / rate)));
}

void LuaScriptManager::connectInstance(LuaScript *inst, int row)
{
    auto notifyRowChanged = [this, inst]() {
        int r = m_instances.indexOf(inst);
        if (r >= 0)
        {
            QModelIndex idx = index(r);
            dataChanged(idx, idx);
        }
    };

    connect(inst, &LuaScript::runningChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::logsChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::lastErrorChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::trustedChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::nameChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::pathChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::handlerCountChanged, this, &LuaScriptManager::onHandlerCountChanged);
    connect(inst, &LuaScript::runningChanged, this, &LuaScriptManager::updatePaintClock);
}

LuaScript *LuaScriptManager::addInstance(const QString &path, bool autoStart)
{
    int newRow = static_cast<int>(m_instances.size());
    beginInsertRows(QModelIndex(), newRow, newRow);

    auto *inst = new LuaScript(path, this);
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

void LuaScriptManager::removeInstance(int index)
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

void LuaScriptManager::removeInstance(LuaScript *instance)
{
    int idx = m_instances.indexOf(instance);
    if (idx >= 0)
    {
        removeInstance(idx);
    }
}

LuaScript *LuaScriptManager::get(int index) const
{
    if (index < 0 || index >= m_instances.size()) return nullptr;
    return m_instances[index];
}

LuaScript *LuaScriptManager::getByPath(const QString &path) const
{
    for (auto *inst : m_instances)
    {
        if (inst->path() == path) return inst;
    }
    return nullptr;
}

void LuaScriptManager::startAll()
{
    for (auto *inst : m_instances)
    {
        if (!inst->isRunning()) inst->start();
    }
}

void LuaScriptManager::stopAll()
{
    for (auto *inst : m_instances)
    {
        if (inst->isRunning()) inst->stop();
    }
}

void LuaScriptManager::restartAll()
{
    for (auto *inst : m_instances)
    {
        inst->restart();
    }
}

void LuaScriptManager::clearAll()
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
