/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QPointer>
#include <QThread>
#include <qqmlintegration.h>

#include <Core/Types.hpp>
#include "LuaScript.hpp"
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

    /** @brief Postpones quitting until the ROM is closed and every script has stopped. */
    bool eventFilter(QObject *watched, QEvent *event) override;

  signals:
    void countChanged();
    void contextChanged();
    void mainDisplayChanged();
    void instancesChanged();
    void instanceAdded(LuaScript *instance);
    void instanceRemoved(LuaScript *instance);
    /** @brief A script wants the user to enter a hotkey; only one can at a time, as they share a thread. */
    void hotkeyPromptRequested(LuaScript *script, const QString &caption);
    /** @brief The current hotkey prompt was cancelled, so its dialog should close. */
    void hotkeyPromptCancelled();

  private:
    void connectInstance(LuaScript *inst, int row);
    /** @brief Restarts the scripts that stopped along with emulation. */
    void restoreStored();

    /** @brief Cancels any script's hotkey prompt, so that the Lua thread can go on; used when quitting. */
    void cancelHotkeyPrompts();

    /** @brief Tells the realm manager the refresh rate of the main display's screen, following it as it changes. */
    void followRefreshRate();

    /** @brief Starts the Lua thread and the realm manager on it. */
    void startLuaThread();
    /**
     * @brief Stops every script, then ends the Lua thread; scripts can't be started afterwards.
     * @param wait Returns once the thread has ended, running the GUI calls scripts make until then.
     */
    void stopLuaThread(bool wait);
    /** @brief Stops every script, then ends the Lua thread and quits; returns immediately. */
    void stopLuaThreadAndQuit();

    QThread m_luaThread;
    // Lives on the Lua thread and is deleted there; reach it only through queued calls and requestPaint().
    LuaRealmManager *m_realmManager{};
    // Set once quitting has been postponed to stop the scripts first.
    bool m_quitAfterStop{false};
    // Set once quitting has begun, after which hotkey prompts are cancelled at once.
    bool m_refusePrompts{false};

    QList<LuaScript *> m_instances;
    QPointer<EmuContext> m_context{nullptr};
    QPointer<EmuDisplay> m_mainDisplay{nullptr};

    QMetaObject::Connection m_displayWindowConnection;
    QMetaObject::Connection m_screenConnection;
    QMetaObject::Connection m_refreshRateConnection;
};
