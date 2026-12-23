/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QQuickWindow>
#include <QSize>

#include <string_view>

class EmuDisplay;
class QCloseEvent;

/**
 * @brief A top-level window created by a Lua script, holding an EmuDisplay that only shows Lua drawing.
 */
class LuaWindowHost : public QQuickWindow
{
    Q_OBJECT

  public:
    LuaWindowHost(QWindow *transientParent, bool minimizable, bool maximizable);

    EmuDisplay *display() const { return m_display; }

    /** @brief Whether the user can close the window; when false, close requests are ignored. */
    bool isClosable() const { return m_closable; }
    void setClosable(bool closable) { m_closable = closable; }

    /** @brief Resizes the window's client area; it stays at this size unless the window is maximizable. */
    void setClientSize(QSize size);

    /** @brief Moves the window beside its transient parent: `side` is "left", "right", "top" or "bottom". */
    void placeBeside(std::string_view side);

  signals:
    /** @brief Emitted when the user asks to close a closable window. The window stays open; the receiver decides. */
    void closeRequested();

  protected:
    void closeEvent(QCloseEvent *event) override;

  private:
    EmuDisplay *m_display;
    bool m_maximizable;
    bool m_closable{true};
};
