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
#include <QTextDocument>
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

    /** @brief The console's contents; owned by the script and only used on the GUI thread. */
    QTextDocument *logDocument() const { return m_logDocument; }
    QString lastError() const { return m_lastError; }
    void setLastError(const QString &err);

    /** @brief The display that `emu.main_window()` wraps; takes effect from the next start. */
    void setMainDisplay(EmuDisplay *display);

    /** @brief Sets what runs the script; takes effect from the next start. */
    void setRealmManager(LuaRealmManager *manager);

    /** @brief Whether the script was stopped along with emulation and hasn't been started since. */
    bool restartsWithEmu() const { return m_restartsWithEmu; }

    /** @brief Starts the script unless it is running, without waiting for it; a failure sets lastError. */
    Q_INVOKABLE void start();
    /** @brief Marks the script as stopped and stops it once its current handler returns. */
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void clearLogs();
    Q_INVOKABLE void appendLog(QStringView text);

  signals:
    void nameChanged();
    void pathChanged();
    void runningChanged();
    void trustedChanged();
    void lastErrorChanged();
    void errorOccurred(QStringView error);
    void started();
    void stopped();

  private:
    /** @brief Marks the script as not running; its realm may still be stopping. */
    void endRun();

    /** @brief Removes the oldest output once the console exceeds 64 Ki characters, keeping about the last 32 Ki. */
    void trimLog();

    // These only handle the current run; messages from earlier ones are dropped by comparing m_run.
    void onRealmStarted();
    void onRealmStartFailed(const QString &error);
    void onRealmStoppingWithEmu();
    void onRealmStopped();

    // The current run's realm. Belongs to the realm manager on the Lua thread, so only use it to identify the run.
    QPointer<LuaRealm> m_realm;
    QPointer<LuaRealmManager> m_realmManager;
    // Identifies the current run; changes with every start and stop.
    uint64_t m_run{0};
    bool m_restartsWithEmu{false};
    QPointer<EmuDisplay> m_mainDisplay;

    QString m_path;
    QString m_name;
    bool m_running{false};
    bool m_trusted{false};
    QTextDocument *m_logDocument{new QTextDocument(this)};
    QString m_lastError;
};
