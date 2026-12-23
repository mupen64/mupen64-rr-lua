/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>

#include <QAbstractListModel>
#include <QList>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <qqmlintegration.h>

#include <Core/Types.hpp>
#include "LuaScript.hpp"
#include "LuaRealm.hpp"
#include "LuaRealmManager.hpp"
#include "EmuContext.hpp"
#include "EmuDisplay.hpp"

/**
 * @brief Manages Lua instances.
 */
class LuaScriptManager : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(EmuContext *context READ context WRITE setContext NOTIFY contextChanged)
    Q_PROPERTY(EmuDisplay *mainDisplay READ mainDisplay WRITE setMainDisplay NOTIFY mainDisplayChanged)
    Q_PROPERTY(QList<LuaScript *> instances READ instances NOTIFY instancesChanged)

  public:
    enum Roles
    {
        NameRole = Qt::DisplayRole,
        PathRole = Qt::UserRole + 1,
        RunningRole,
        TrustedRole,
        LogsRole,
        LastErrorRole,
        InstanceRole
    };
    Q_ENUM(Roles)

    explicit LuaScriptManager(QObject *parent = nullptr);
    ~LuaScriptManager() override;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return static_cast<int>(m_instances.size()); }
    QList<LuaScript *> instances() const { return m_instances; }

    EmuContext *context() const { return m_context; }
    void setContext(EmuContext *ctx);

    /** @brief The display that scripts get from `emu.main_window()`. */
    EmuDisplay *mainDisplay() const { return m_mainDisplay; }
    void setMainDisplay(EmuDisplay *display);

    Q_INVOKABLE LuaScript *addInstance(const QString &path, bool autoStart = false);
    Q_INVOKABLE void removeInstance(int index);
    Q_INVOKABLE void removeInstance(LuaScript *instance);
    Q_INVOKABLE LuaScript *get(int index) const;
    Q_INVOKABLE LuaScript *getByPath(const QString &path) const;

    Q_INVOKABLE void startAll();
    Q_INVOKABLE void stopAll();
    Q_INVOKABLE void restartAll();
    Q_INVOKABLE void clearAll();

    template <LuaEvent Key, class... Args> void dispatchEvent(Args &&...args);

    /**
     * @brief Runs `atpaint` for every script's windows now, ignoring their target frame rates; e.g. before a capture.
     */
    void paintNow();

    /** @brief Postpones quitting until the ROM is closed and every script has stopped. */
    bool eventFilter(QObject *watched, QEvent *event) override;

  signals:
    void countChanged();
    void contextChanged();
    void mainDisplayChanged();
    void instancesChanged();
    void instanceAdded(LuaScript *instance);
    void instanceRemoved(LuaScript *instance);

  private:
    void connectInstance(LuaScript *inst, int row);
    void onHandlerCountChanged(LuaEvent key, int delta);
    /** @brief Connects the EmuContext signal feeding `key`, if any; the core only blocks on connected signals. */
    void connectEvent(LuaEvent key);
    /** @brief Stops running scripts when emulation stops, remembering those to restart (hint restart_with_emu). */
    void storeAndStopAll();
    /** @brief Restarts the scripts stopped by storeAndStopAll(). */
    void restoreStored();

    /** @brief Runs `atpaint` for the windows that are due, or all of them if `force` is set. */
    void paintAll(bool force);
    /** @brief Runs the paint clock while any script is running. */
    void updatePaintClock();
    /** @brief Ticks the paint clock at the refresh rate of the main display's screen, following it as it changes. */
    void followRefreshRate();

    /** @brief Starts the Lua thread and the realm manager on it. */
    void startLuaThread();
    /** @brief Stops every script, then ends the Lua thread and quits; returns immediately. */
    void stopLuaThreadAndQuit();

    QThread m_luaThread;
    // Lives on the Lua thread and is deleted there; reach it only through queued calls.
    LuaRealmManager *m_realmManager{};
    // Set once quitting has been postponed to stop the scripts first.
    bool m_quitAfterStop{false};

    QList<LuaScript *> m_instances;
    QPointer<EmuContext> m_context{nullptr};
    QPointer<EmuDisplay> m_mainDisplay{nullptr};

    // handlers registered for each event across all instances
    std::array<int, static_cast<size_t>(LuaEvent::NumKeys)> m_handlerCounts{};
    std::array<QMetaObject::Connection, static_cast<size_t>(LuaEvent::NumKeys)> m_eventConnections;

    // scripts stopped with emulation, restarted when it launches again
    QList<QPointer<LuaScript>> m_storedInstances;

    // Drives `atpaint` independently of emulation, like the draw clock on Windows.
    QTimer m_paintClock;
    QMetaObject::Connection m_displayWindowConnection;
    QMetaObject::Connection m_screenConnection;
    QMetaObject::Connection m_refreshRateConnection;
};

template <LuaEvent Key, class... Args> void LuaScriptManager::dispatchEvent(Args &&...args)
{
    for (auto *inst : m_instances)
    {
        LuaRealm *realm = inst->realm();
        if (!realm || !realm->isRunning()) continue;

        sol::stack::multi_push(realm->state(), args...);
        realm->invokeHandlers(Key, sizeof...(args));
    }
}
