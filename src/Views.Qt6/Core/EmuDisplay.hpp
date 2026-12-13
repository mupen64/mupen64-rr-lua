/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QSize>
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
    Q_PROPERTY(QSize areaSize READ areaSize NOTIFY areaSizeChanged)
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

    /**
     * @brief The size of the render area, as last requested through resizeArea(), or empty while the display is
     * hidden.
     */
    QSize areaSize() const { return m_areaSize; }

    // Input
    // ============================================

    /**
     * @brief The mouse position in the display's coordinates.
     *
     * @note This differs from the Windows behaviour of tracking the cursor outside the display; this is simply not
     * possible on Wayland.
     */
    QPointF mousePosition() const { return m_mousePosition; }

  signals:

    // Properties
    // ============================================
    void contextChanged();
    void areaSizeChanged();

    // Input
    // ============================================

    /**
     * @brief Emitted for each key event, converted for Lua.
     * @note The arguments are only valid during emission; connect directly.
     */
    void keyInput(const LuaKeyEventArgs &args);

    /**
     * @brief Emitted for each mouse button or wheel event, converted for Lua.
     * @note The arguments are only valid during emission; connect directly.
     */
    void mouseInput(const LuaMouseEventArgs &args);

    void mousePositionChanged();

  protected:
    // Input hooks
    // ============================================

    // TODO(lua-windowing): remove debug output once tested.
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
    /** Emits keyInput() for the key and for any text it types. */
    void emitKeyInput(const QKeyEvent &event);
    void emitMouseInput(const std::optional<LuaMouseEventArgs> &args);
    void setMousePosition(QPointF position);
    /** Sets the implicit size and areaSize(). */
    void setArea(QSize size);

    QCanvasPainterItem *m_painterItem;
    QPointer<EmuContext> m_context;
    QMetaObject::Connection m_frameSwappedConnection;

    // Picked up by the renderer in synchronizeData() when a clear is pending: call clearFrame() after changing it.
    std::shared_ptr<VideoSource> m_videoSource;
    // Set by clearFrame(); the renderer drops its frame, picks up m_videoSource and resets this in synchronizeData().
    bool m_clearPending{false};

    InputConversion::ClickTracker m_clickTracker;
    QPointF m_mousePosition{-1, -1};

    QSize m_areaSize{0, 0};
};
