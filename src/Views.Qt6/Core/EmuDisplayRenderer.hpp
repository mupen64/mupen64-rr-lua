/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QImage>
#include <QPointer>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include "Painter/PaintImageQueue.hpp"
#include "Painter/PaintImageStore.hpp"

class EmuDisplay;
class PaintCommandBuffer;
class VideoSource;

/** @brief Renderer underlying EmuDisplay; handles both game rendering and painting. */
class EmuDisplayRenderer : public QCanvasPainterItemRenderer
{
  public:
    EmuDisplayRenderer();
    virtual ~EmuDisplayRenderer();

  protected:
    virtual void synchronizeData(QCanvasPainterItem *item) override;
    virtual void prePaint(QCanvasPainter *painter) override;
    virtual void paint(QCanvasPainter *painter) override;

  private:
    // Only touched on the render thread.
    std::shared_ptr<VideoSource> m_videoSource;
    QImage m_emuFrame;
    std::optional<uint64_t> m_lastSequence;
    bool m_frameLoop{false};
    // Set in synchronizeData(); only copied on the render thread, and checked on the GUI thread.
    QPointer<EmuDisplay> m_display;

    // Drawing layers, each with its own canvas so a clear only affects its own layer, like on Windows.
    struct PaintLayer
    {
        PaintLayerId id;
        std::unique_ptr<PaintCommandBuffer> buffer;
        QCanvasOffscreenCanvas canvas;
        // Set when the canvas must be redrawn: a new buffer arrived, or the canvas was recreated.
        bool dirty{true};
    };
    // Bottom to top, in the display's order.
    std::vector<PaintLayer> m_paintLayers;
    // Canvases of removed layers; destroyed in prePaint(), which has the painter.
    std::vector<QCanvasOffscreenCanvas> m_droppedCanvases;
    qreal m_devicePixelRatio{1.0};

    // Lua images; the queue holds the last operations taken from the display until the next swap.
    PaintImageQueue m_imageQueue;
    PaintImageStore m_imageStore;
    // Set when new image operations arrived; they must only be applied once.
    bool m_imageOpsPending{false};
    // Set when the display had more operations while the last ones were still pending.
    bool m_imageOpsDeferred{false};
    // Set when the layers changed; the image store must learn which images they draw.
    bool m_liveBuffersChanged{false};
};
