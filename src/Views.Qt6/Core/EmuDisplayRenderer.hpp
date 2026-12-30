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
#include <unordered_map>

#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include "Painter/PaintImageStore.hpp"
#include "Painter/PaintSurface.hpp"

class EmuDisplay;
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

    std::shared_ptr<PaintSurface> m_paintSurface;
    // The drawings and image operations last taken from m_paintSurface.
    PaintSurface::Frame m_paintFrame;
    // One canvas per nonempty layer, so a clear only affects its own layer, like on Windows.
    std::unordered_map<PaintLayerId, QCanvasOffscreenCanvas> m_layerCanvases;
    PaintImageStore m_imageStore;
    qreal m_devicePixelRatio{1.0};
};
