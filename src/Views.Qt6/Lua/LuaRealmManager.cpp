/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaRealmManager.hpp"

#include <Common.Views/LuaHints.hpp>

#include <algorithm>
#include <expected>

#include <QThread>

#include <lua.hpp>

LuaRealmManager::LuaRealmManager(QObject *parent) : QObject(parent), m_paintTimer(this)
{
    m_paintTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_paintTimer, &QTimer::timeout, this, [this] { paintAll(false); });
}

LuaRealmManager::~LuaRealmManager()
{
    stopAll();
}

void LuaRealmManager::setContext(EmuContext *context)
{
    if (m_context == context) return;

    if (m_context) disconnect(m_context, nullptr, this, nullptr);
    m_eventConnections = {};
    m_context = context;
    if (!m_context) return;

    connect(m_context, &EmuContext::emuStopping, this, &LuaRealmManager::onEmuStopping, Qt::BlockingQueuedConnection);
    // does nothing itself: once it runs, so has every start() queued before it
    connect(m_context, &EmuContext::scriptsRestored, this, [] {}, Qt::BlockingQueuedConnection);
    for (size_t i = 0; i < m_handlerCounts.size(); ++i)
    {
        if (m_handlerCounts[i] > 0) connectEvent(static_cast<LuaEvent>(i));
    }
}

void LuaRealmManager::setPaintInterval(std::chrono::milliseconds interval)
{
    m_paintTimer.setInterval(interval);
}

// Scripts
// ============================================

void LuaRealmManager::start(LuaRealm *realm, const QString &path, bool trusted)
{
    Q_ASSERT(realm->thread() == QThread::currentThread());

    connect(realm, &LuaRealm::handlerCountChanged, this, &LuaRealmManager::onHandlerCountChanged);
    connect(realm, &LuaRealm::stopped, this, [this, realm] { onRealmStopped(realm); });
    m_realms.push_back(realm);
    updatePaintTimer();

    if (const auto result = realm->start(path, trusted); !result)
    {
        realm->startFailed(result.error());
        realm->stop();
        return;
    }
    realm->started();
}

void LuaRealmManager::stop(LuaRealm *realm)
{
    if (std::ranges::contains(m_realms, realm)) realm->stop();
}

void LuaRealmManager::stopAll()
{
    // a copy, as each stop removes its realm
    const auto realms = m_realms;
    for (auto *realm : realms) realm->stop();
}

void LuaRealmManager::paintNow()
{
    paintAll(true);
}

// Core events
// ============================================

void LuaRealmManager::onHandlerCountChanged(LuaEvent key, int delta)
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

void LuaRealmManager::connectEvent(LuaEvent key)
{
    auto &connection = m_eventConnections[static_cast<size_t>(key)];
    if (!m_context || connection) return;

    const auto connectTo = [&](auto signal) {
        connection = connect(m_context, signal, this, [this, key] { dispatch(key); }, Qt::BlockingQueuedConnection);
    };

    switch (key)
    {
    case LuaEvent::VI:
        connectTo(&EmuContext::newVI);
        break;
    case LuaEvent::Input:
        connection = connect(
            m_context, &EmuContext::overrideInput, this, &LuaRealmManager::dispatchInput, Qt::BlockingQueuedConnection);
        break;
    case LuaEvent::Interval:
        connectTo(&EmuContext::interval);
        break;
    case LuaEvent::SaveState:
        connectTo(&EmuContext::stateSaved);
        break;
    case LuaEvent::LoadState:
        connectTo(&EmuContext::stateLoaded);
        break;
    case LuaEvent::Reset:
        connectTo(&EmuContext::emuReset);
        break;
    case LuaEvent::PlayMovie:
        connectTo(&EmuContext::moviePlayed);
        break;
    case LuaEvent::StopMovie:
        connectTo(&EmuContext::movieStopped);
        break;
    default:
        // not fed by a blocking core callback
        break;
    }
}

void LuaRealmManager::dispatch(LuaEvent key)
{
    // handlers can't change m_realms: stops they cause are queued
    for (auto *realm : m_realms)
    {
        if (realm->isRunning()) realm->invokeHandlers(key);
    }
}

void LuaRealmManager::dispatchInput(int32_t controller)
{
    for (auto *realm : m_realms)
    {
        if (!realm->isRunning()) continue;
        lua_pushinteger(realm->state(), controller);
        realm->invokeHandlers(LuaEvent::Input, 1);
    }
}

void LuaRealmManager::onEmuStopping()
{
    // a copy, as each stop removes its realm
    const auto realms = m_realms;
    for (auto *realm : realms)
    {
        // as on Win32, scripts opting out keep running
        if (realm->queryHint(LUA_HINT_RESTART_WITH_EMU) == "0") continue;
        realm->stoppingWithEmu();
        realm->stop();
    }
}

// Realms
// ============================================

void LuaRealmManager::onRealmStopped(LuaRealm *realm)
{
    std::erase(m_realms, realm);
    realm->deleteLater();
    updatePaintTimer();
}

// Painting
// ============================================

void LuaRealmManager::paintAll(bool force)
{
    const auto now = std::chrono::steady_clock::now();
    for (auto *realm : m_realms) realm->paintWindows(now, force);
}

void LuaRealmManager::updatePaintTimer()
{
    if (m_realms.empty())
        m_paintTimer.stop();
    else if (!m_paintTimer.isActive())
        m_paintTimer.start();
}
