/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once
#include <array>

#include <QObject>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QSettings>

class TASInputUIManager : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(bool ready READ isReady NOTIFY readyChanged)
  public:
    TASInputUIManager(QQuickWindow *main_window, QObject *parent = nullptr);

    virtual ~TASInputUIManager();

    bool isReady();
    void loadComponent();

    Q_INVOKABLE void open();
    Q_INVOKABLE void close();

    bool hasPort(int port);

    // Called by the window when the user or a gamepad changes the input, but not when it shows a replaced input.
    // `button` is a TASGamepadManager::Button.

    /** @brief Presses or releases a button. */
    Q_INVOKABLE void setButton(int port, int button, bool pressed);

    /** @brief Moves the stick; both axes are clamped to -128..127. */
    Q_INVOKABLE void setStick(int port, int x, int y);

    /** @brief Sets whether a button toggles on every controller poll. */
    Q_INVOKABLE void setAutofire(int port, int button, bool enabled);

  signals:
    void readyChanged();

    // Fired by the plugin to request input.
    void requestInput(int port);

    // Fired by the UI to respond with input state.
    void receiveInput(int port, const QVariantMap &state);

    // Fired by the plugin to change input state.
    void replaceInput(int port, const QVariantMap &state);

  private:
    Q_INVOKABLE void onStatusUpdate();

    QQuickWindow *m_main_window;
    QQmlComponent *m_component;
    std::array<QQuickWindow *, 4> m_windows;
    bool m_is_open;

    QSettings *m_settings;
};
