/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>

#include <cstdint>
#include <memory>
#include <optional>
#include <qqmlintegration.h>

#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include <Common.Views/LuaEventArgs.hpp>
#include <InputConversion.hpp>

#include "EmuContext.hpp"
#include "VideoSource.hpp"

class EmuDisplay;

class EmuDisplayPainter : public QCanvasPainterItem
{
  public:
    explicit EmuDisplayPainter(EmuDisplay *display);

    EmuDisplay *display() const { return m_display; }

  protected:
    virtual QCanvasPainterItemRenderer *createItemRenderer() const;

  private:
    EmuDisplay *m_display;
};

class EmuDisplay : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(EmuContext *context READ context WRITE setContext NOTIFY contextChanged)
    Q_PROPERTY(QPointF mousePosition READ mousePosition NOTIFY mousePositionChanged)
  public:
    // Inherited stuff
    // ============================================

    EmuDisplay(QQuickItem *parent = nullptr);
    virtual ~EmuDisplay() {}

    // Properties
    // ============================================

    EmuContext *context() const { return m_context; }

    void setContext(EmuContext *context);

    // Graphics updates
    // ============================================

    /**
     * @brief Resizes the render area.
     *
     * @param width The requested width.
     * @param height The requested height.
     */
    Q_INVOKABLE void resizeArea(uint32_t width, uint32_t height);

    // Input
    // ============================================

    /**
     * @brief The mouse position in the display's coordinates.
     *
     * Current while the cursor is over the display, and during a drag that started on it, even outside the display.
     * When the cursor leaves, it is placed just beyond the edge it crossed (-1 past the left or top edge, width + 1 or
     * height + 1 past the right or bottom edge, as hit tests often include the far edge), where it stays until the
     * cursor returns. While the display is hidden, it is (-1, -1).
     * @note This differs from the Windows behaviour of tracking the cursor outside the display; this is simply not
     * possible on Wayland.
     */
    QPointF mousePosition() const { return m_mousePosition; }

  signals:

    // Properties
    // ============================================
    void contextChanged();

    // Input
    // ============================================

    /**
     * @brief Emitted for each Lua-equivalent key event the display receives, already converted for Lua (see `atkey`).
     *
     * A key press that types text is followed by a second emission carrying only the text, like Win32's WM_CHAR.
     * Emitted from the input hook on the GUI thread; the arguments are only valid during emission, so connect
     * directly.
     */
    void keyInput(const LuaKeyEventArgs &args);

    /**
     * @brief Emitted for each mouse button or wheel event the display receives, already converted for Lua (see
     * `atmouse`).
     *
     * Emitted from the input hook on the GUI thread; the arguments are only valid during emission, so connect
     * directly.
     */
    void mouseInput(const LuaMouseEventArgs &args);

    void mousePositionChanged();

  protected:
    // Input hooks
    // ============================================

    // TODO(lua-windowing): the hooks also print debug output for testing input delivery; remove it once tested.
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void hoverEnterEvent(QHoverEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;

  private:
    friend class EmuDisplayRenderer;
    void visibleChangedImpl();
    void windowChangedImpl(QQuickWindow *window);
    void launchedChangedImpl(bool launched);
    /** Called on the GUI thread after each frame of the window is shown. */
    void frameSwappedImpl();
    void clearFrame();
    /** Converts a key event for Lua and emits keyInput(), once for the key and once for any text it types. */
    void emitKeyInput(const QKeyEvent &event);
    void emitMouseInput(const std::optional<LuaMouseEventArgs> &args);
    void setMousePosition(QPointF position);

    QCanvasPainterItem *m_painterItem;
    QPointer<EmuContext> m_context;
    QMetaObject::Connection m_frameSwappedConnection;

    // Picked up by the renderer in synchronizeData() when a clear is pending: call clearFrame() after changing it.
    std::shared_ptr<VideoSource> m_videoSource;
    // Set by clearFrame(); the renderer drops its frame, picks up m_videoSource and resets this in synchronizeData().
    bool m_clearPending{false};

    // One tracker for the display, as every listener sees the same clicks.
    InputConversion::ClickTracker m_clickTracker;
    QPointF m_mousePosition{-1, -1};
};
