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

#include <cstdint>
#include <flat_set>
#include <memory>
#include <optional>
#include <vector>
#include <qqmlintegration.h>

#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include <Common.Views/LuaEventArgs.hpp>
#include <InputConversion.hpp>

#include "EmuContext.hpp"
#include "Painter/PaintCommandBuffer.hpp"
#include "Painter/PaintImageQueue.hpp"
#include "VideoSource.hpp"

class EmuDisplay;

/**
 * @brief Internal `QCanvasPainterItem` underlying `EmuDisplay`, as `QCanvasPainterItem` cannot be instantiated from
 * QML.
 *
 */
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

/**
 * @brief Displays emulator output and/or Lua drawings.
 */
class EmuDisplay : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(EmuContext *context READ context WRITE setContext NOTIFY contextChanged)
    Q_PROPERTY(QSize areaSize READ areaSize NOTIFY areaSizeChanged)
    Q_PROPERTY(QPointF mousePosition READ mousePosition NOTIFY mousePositionChanged)
    Q_PROPERTY(bool showEmu READ showEmu WRITE setShowEmu NOTIFY showEmuChanged)
  private:
    // Input
    // ============================================
    using KeySet = std::flat_set<SDL_Keycode>;

  public:
    // Inherited stuff
    // ============================================

    EmuDisplay(QQuickItem *parent = nullptr);
    virtual ~EmuDisplay() {}

    // Properties
    // ============================================

    EmuContext *context() const { return m_context; }

    void setContext(EmuContext *context);

    /** @brief Whether the emulator's frame is drawn; off for windows that only show Lua drawing. */
    bool showEmu() const { return m_showEmu; }
    void setShowEmu(bool showEmu);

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

    // Painting
    // ============================================

    /** @brief Adds an empty drawing layer above the existing ones. */
    PaintLayerId addPaintLayer();

    /** @brief Removes a layer and its drawing. */
    void removePaintLayer(PaintLayerId id);

    /** @brief Resets and returns a layer's buffer to record its next drawing into; call endPaint() when done. */
    PaintCommandBuffer &beginPaint(PaintLayerId id);

    /** @brief Hands a layer's buffer from beginPaint() to the renderer, replacing that layer's previous drawing. */
    void endPaint(PaintLayerId id);

    // Images
    // ============================================

    /** @brief Creates a transparent image of the given pixel size. */
    PaintImageId createImage(QSize size);

    /** @brief Creates an image holding a decoded picture. */
    PaintImageId uploadImage(QImage image);

    /** @brief Starts recording a paint onto an image; finish with endImagePaint() or discardImagePaint(). */
    PaintCommandBuffer &beginImagePaint(PaintImageId id);

    /** @brief Hands the paint started by beginImagePaint() to the renderer. */
    void endImagePaint();

    /** @brief Drops the paint started by beginImagePaint(). */
    void discardImagePaint();

    /** @brief Releases an image. */
    void destroyImage(PaintImageId id);

    // Input
    // ============================================

    /**
     * @brief The last seen mouse position in the display's coordinates.
     *
     * @note This differs from the Windows behaviour of tracking the cursor outside the display; this is simply not
     * possible on Wayland.
     */
    QPointF mousePosition() const { return m_mousePosition; }

    /**
     * @brief Returns iterators to a set of SDL key codes that are currently being pressed.
     */
    KeySet::iterator keysBegin() const { return m_pressedKeys.cbegin(); }
    KeySet::iterator keysEnd() const { return m_pressedKeys.cend(); }

    /**
     * @brief Returns the last wheel direction: +1 for up, -1 for down, 0 if no wheel events have been detected.
     */
    int lastWheelDir() const { return m_lastWheelDir; }

  signals:

    // Properties
    // ============================================
    void contextChanged();
    void areaSizeChanged();
    void showEmuChanged();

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
    void launchedChangedImpl(bool launched);
    /** @brief Queued to the GUI thread by the renderer's paint() for each frame it renders while m_frameLoop is set. */
    void frameRenderedImpl();
    void clearFrame();
    /** @brief Emits keyInput() for the key and for any text it types. */
    void emitKeyInput(const QKeyEvent &event);
    void emitMouseInput(const std::optional<LuaMouseEventArgs> &args);
    void setMousePosition(QPointF position);
    /** @brief Sets the implicit size and areaSize(). */
    void setArea(QSize size);

    struct PaintLayer
    {
        PaintLayerId id;
        std::unique_ptr<PaintCommandBuffer> buffer;
        // Set by endPaint(); the renderer takes the buffer and resets this.
        bool pending{false};
    };
    PaintLayer &paintLayer(PaintLayerId id);

    QCanvasPainterItem *m_painterItem;
    QPointer<EmuContext> m_context;

    QSize m_areaSize{0, 0};

    // RENDERING STATE
    // =========================================================================

    // Call clearFrame() after changing it, so the renderer drops the old source's frame.
    std::shared_ptr<VideoSource> m_videoSource;
    // Set by clearFrame(); the renderer drops its frame and resets this.
    bool m_clearPending{false};
    bool m_showEmu{true};
    // While set, the renderer requests another frame after each one; set while a ROM is running.
    bool m_frameLoop{false};
    // Bottom to top; recorded on the GUI thread, and synced to the renderer while m_paintLayersChanged is set.
    std::vector<PaintLayer> m_paintLayers;
    bool m_paintLayersChanged{false};
    PaintLayerId m_nextPaintLayerId{1};
    // Recorded on the GUI thread; handed to the renderer's queue in synchronizeData().
    PaintImageQueue m_imageQueue;

    // INPUT TRACKING
    // =========================================================================

    InputConversion::ClickTracker m_clickTracker;
    QPointF m_mousePosition{-1, -1};
    KeySet m_pressedKeys{};
    int m_lastWheelDir{0};
};
