/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringView>
#include <qqmlintegration.h>

#include <EmuDisplay.hpp>

#include "LuaRealm.hpp"
#include "LuaRealmManager.hpp"

/**
 * @brief A script in the script manager; each run of it is a LuaRealm.
 */
class LuaScript : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(bool trusted READ isTrusted WRITE setTrusted NOTIFY trustedChanged)
    Q_PROPERTY(QString logs READ logs NOTIFY logsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

  public:
    explicit LuaScript(QObject *parent = nullptr);
    explicit LuaScript(const QString &path, QObject *parent = nullptr);
    ~LuaScript() override;

    QString name() const;
    QString path() const { return m_path; }
    void setPath(QStringView path);

    bool isRunning() const { return m_running; }
    bool isTrusted() const { return m_trusted; }
    void setTrusted(bool trusted);

    QString logs() const { return m_logs; }
    QString lastError() const { return m_lastError; }
    void setLastError(const QString &err);

    /** @brief The current run, or null if there is none. */
    LuaRealm *realm() const { return m_realm; }

    /** @brief The display that `emu.main_window()` wraps; takes effect from the next start. */
    void setMainDisplay(EmuDisplay *display);

    /** @brief Sets what runs the script; takes effect from the next start. */
    void setRealmManager(LuaRealmManager *manager);

    /** @brief Whether the script was stopped along with emulation and hasn't been started since. */
    bool restartsWithEmu() const { return m_restartsWithEmu; }

    /** @brief Starts the script unless it is running; a failure sets lastError. */
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void appendLog(QStringView text);

  signals:
    void nameChanged();
    void pathChanged();
    void runningChanged();
    void trustedChanged();
    void logsChanged();
    void lastErrorChanged();
    void logAdded(QStringView text);
    void errorOccurred(QStringView error);
    /** @brief The number of handlers registered for `key` changed by `delta`. */
    void handlerCountChanged(LuaEvent key, int delta);
    void started();
    void stopped();

  private:
    // These only handle the current run; messages from earlier ones are dropped by comparing m_run.
    void onRealmStarted();
    void onRealmStartFailed(const QString &error);
    void onRealmStoppingWithEmu();
    /** @brief Lets go of the current run once it has stopped. */
    void onRealmStopped();

    // Deleted later once stopped, as it is still running stop() when it reports that.
    LuaRealm *m_realm{};
    QPointer<LuaRealmManager> m_realmManager;
    // Identifies the current run; changes with every start and stop.
    uint64_t m_run{0};
    bool m_restartsWithEmu{false};
    QPointer<EmuDisplay> m_mainDisplay;

    QString m_path;
    QString m_name;
    bool m_running{false};
    bool m_trusted{false};
    QString m_logs;
    QString m_lastError;
};
