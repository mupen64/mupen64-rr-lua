/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <QSize>

#include <QtCanvasPainter/QCanvasImage>
#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainter>

#include "Painter/PaintImageQueue.hpp"

/** @brief Holds a display's Lua images on the GPU; only used on the render thread. */
class PaintImageStore
{
  public:
    /**
     * @brief Creates a canvas for an image, replacing any existing one with the same id.
     * @note Its contents are undefined until cleared, as canvases keep their contents between paints.
     * @return The new canvas, or nullptr if size is empty.
     */
    QCanvasOffscreenCanvas *create(QCanvasPainter *painter, PaintImageId id, QSize size);

    /** @brief Destroys an image's canvas, keeping it until the live buffer no longer draws it. */
    void destroy(PaintImageId id);

    /** @brief Sets the buffers on display, releasing destroyed images that they don't draw. */
    void setLiveBuffers(std::span<const PaintCommandBuffer *const> buffers);

    /** @brief Keeps an uploaded picture's texture until releaseDeferred(), as drawing it into a canvas is deferred. */
    void addUpload(const QCanvasImage &source) { m_uploads.push_back(source); }

    /** @brief Releases upload textures and destroyed canvases; call once the frame that drew them is submitted. */
    void releaseDeferred(QCanvasPainter *painter);

    /** @brief Destroys every canvas and upload texture. */
    void clear(QCanvasPainter *painter);

    /** @brief The canvas for an image, or nullptr if it has none. */
    QCanvasOffscreenCanvas *canvas(PaintImageId id);

    /** @brief Registers an image's canvas with the painter for drawing, or returns nullopt if it has none. */
    std::optional<QCanvasImage> image(
        QCanvasPainter *painter, PaintImageId id, QCanvasPainter::ImageFlags flags = {}) const;

  private:
    /** @brief Removes an image's canvas, keeping it until releaseDeferred() as drawing it into a canvas is deferred. */
    void release(PaintImageId id);

    std::unordered_map<PaintImageId, QCanvasOffscreenCanvas> m_canvases;
    // Images the live buffer draws, sorted.
    std::vector<PaintImageId> m_liveImages;
    // Destroyed images kept for the live buffer.
    std::vector<PaintImageId> m_retained;
    // Uploaded pictures' textures; drawing them into canvases is deferred, so they must outlive the frame that does it.
    std::vector<QCanvasImage> m_uploads;
    // Canvases of released images, kept for the same reason.
    std::vector<QCanvasOffscreenCanvas> m_releasedCanvases;
};
