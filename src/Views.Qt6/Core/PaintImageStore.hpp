/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <optional>
#include <unordered_map>

#include <QSize>

#include <QtCanvasPainter/QCanvasImage>
#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainter>

#include "PaintImageQueue.hpp"

/** Holds a display's Lua images on the GPU; only used on the render thread. */
class PaintImageStore
{
  public:
    /**
     * @brief Creates a canvas for an image, replacing any existing one with the same id.
     * @note Its contents are undefined until cleared, as canvases keep their contents between paints.
     * @return The new canvas, or nullptr if size is empty.
     */
    QCanvasOffscreenCanvas *create(QCanvasPainter *painter, PaintImageId id, QSize size);

    /** Destroys an image's canvas, if it has one. */
    void destroy(QCanvasPainter *painter, PaintImageId id);

    /** Destroys every canvas. */
    void clear(QCanvasPainter *painter);

    /** The canvas for an image, or nullptr if it has none. */
    QCanvasOffscreenCanvas *canvas(PaintImageId id);

    /** Registers an image's canvas with the painter for drawing, or returns nullopt if it has none. */
    std::optional<QCanvasImage> image(
        QCanvasPainter *painter, PaintImageId id, QCanvasPainter::ImageFlags flags = {}) const;

  private:
    std::unordered_map<PaintImageId, QCanvasOffscreenCanvas> m_canvases;
};
