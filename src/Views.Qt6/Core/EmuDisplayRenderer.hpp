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

#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include "PaintImageQueue.hpp"
#include "PaintImageStore.hpp"

class EmuDisplay;
class PaintCommandBuffer;
class VideoSource;

/** Renderer underlying EmuDisplay; handles both game rendering and painting. */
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

    // Drawing layer, kept separate from the game frame like on Windows.
    std::unique_ptr<PaintCommandBuffer> m_paintBuffer;
    QCanvasOffscreenCanvas m_paintLayer;
    // Set when the layer must be redrawn: a new buffer arrived, or the layer was recreated.
    bool m_paintLayerDirty{false};
    qreal m_devicePixelRatio{1.0};

    // Lua images; the queue holds the last operations taken from the display until the next swap.
    PaintImageQueue m_imageQueue;
    PaintImageStore m_imageStore;
    // Set when new image operations arrived; they must only be applied once.
    bool m_imageOpsPending{false};
    // Set when the display had more operations while the last ones were still pending.
    bool m_imageOpsDeferred{false};
    // Set when a new paint buffer arrived; the image store must learn which images it draws.
    bool m_liveBufferChanged{false};
};
