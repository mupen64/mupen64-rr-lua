/*
 * Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "LuaScriptManager.hpp"
#include "EmuContext.hpp"

#include <chrono>
#include <cmath>
#include <utility>
#include <qabstractitemmodel.h>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QQuickWindow>
#include <QScreen>
#include <QHash>
#include <QHashFunctions>
#include <QObject>
#include <QStringView>
#include <QThread>
#include <qtmetamacros.h>
#include <QVariant>

LuaScriptManager::LuaScriptManager(QObject *parent) : QAbstractListModel(parent)
{
    startLuaThread();
    followRefreshRate();

    QCoreApplication *app = QCoreApplication::instance();
    app->installEventFilter(this);
    // for QCoreApplication::exit(), which eventFilter() can't postpone; scripts still use the context and display
    connect(app, &QCoreApplication::aboutToQuit, this, [this] { stopLuaThread(true); });
}

LuaScriptManager::~LuaScriptManager()
{
    clearAll();
    stopLuaThread(true);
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
        {LastErrorRole, "lastError"},
        {InstanceRole, "instance"},
    };
    return s_roles;
}

void LuaScriptManager::setContext(EmuContext *ctx)
{
    if (m_context == ctx) return;

    if (m_context) disconnect(m_context, nullptr, this, nullptr);
    m_context = ctx;
    if (m_context)
    {
        connect(m_context, &EmuContext::emuLaunched, this, &LuaScriptManager::restoreStored);
        connect(m_context, &EmuContext::displayFrame, this, [this] {
            if (m_realmManager) m_realmManager->requestPaint();
        });
    }

    if (auto *manager = m_realmManager)
        QMetaObject::invokeMethod(manager, [manager, ctx] { manager->setContext(ctx); });

    contextChanged();
}

void LuaScriptManager::restoreStored()
{
    for (auto *inst : m_instances)
    {
        if (inst->restartsWithEmu()) inst->start();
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

bool LuaScriptManager::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != QCoreApplication::instance() || event->type() != QEvent::Quit || !m_luaThread.isRunning())
        return QAbstractListModel::eventFilter(watched, event);

    // closing the ROM waits for the scripts
    m_refusePrompts = true;
    cancelHotkeyPrompts();
    // EmuContext closes the ROM first, then quits again
    if (m_context && m_context->isLaunched()) return QAbstractListModel::eventFilter(watched, event);

    if (!m_quitAfterStop) stopLuaThreadAndQuit();
    return true;
}

void LuaScriptManager::startLuaThread()
{
    m_realmManager = new LuaRealmManager;
    m_realmManager->moveToThread(&m_luaThread);
    m_luaThread.setObjectName(QStringLiteral("Lua"));
    m_luaThread.start();
}

void LuaScriptManager::stopLuaThread(bool wait)
{
    if (auto *manager = std::exchange(m_realmManager, nullptr))
    {
        for (auto *inst : m_instances) inst->setRealmManager(nullptr);
        // after the above, which refuses new prompts
        cancelHotkeyPrompts();
        QMetaObject::invokeMethod(manager, [manager] {
            manager->stopAll();
            // both this and the stopped realms are deleted as the thread ends
            manager->deleteLater();
            QThread::currentThread()->quit();
        });
    }
    if (!wait) return;

    // the event loop may have ended, so run the calls that scripts are waiting for here
    while (!m_luaThread.wait(1))
    {
        if (m_context) QCoreApplication::sendPostedEvents(m_context, QEvent::MetaCall);
    }
}

void LuaScriptManager::stopLuaThreadAndQuit()
{
    m_quitAfterStop = true;
    connect(&m_luaThread, &QThread::finished, this, [this] {
        m_luaThread.wait();
        QCoreApplication::quit();
    });
    stopLuaThread(false);
}

void LuaScriptManager::cancelHotkeyPrompts()
{
    for (auto *inst : m_instances) inst->cancelHotkeyPrompt();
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
    // rounded up, so that the paint timer never outpaces the screen
    const std::chrono::milliseconds interval(static_cast<int>(std::ceil(1000.0 / rate)));
    if (auto *manager = m_realmManager)
        QMetaObject::invokeMethod(manager, [manager, interval] { manager->setPaintInterval(interval); });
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
    connect(inst, &LuaScript::lastErrorChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::trustedChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::nameChanged, this, notifyRowChanged);
    connect(inst, &LuaScript::pathChanged, this, notifyRowChanged);

    connect(inst, &LuaScript::hotkeyPromptRequested, this, [this, inst](const QString &caption) {
        if (m_refusePrompts)
            inst->cancelHotkeyPrompt();
        else
            hotkeyPromptRequested(inst, caption);
    });
    connect(inst, &LuaScript::hotkeyPromptCancelled, this, &LuaScriptManager::hotkeyPromptCancelled);
}

LuaScript *LuaScriptManager::addInstance(const QString &path, bool autoStart)
{
    int newRow = static_cast<int>(m_instances.size());
    beginInsertRows(QModelIndex(), newRow, newRow);

    auto *inst = new LuaScript(path, this);
    inst->setMainDisplay(m_mainDisplay);
    inst->setRealmManager(m_realmManager);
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
