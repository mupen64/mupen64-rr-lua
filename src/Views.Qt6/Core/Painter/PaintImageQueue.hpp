/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include <QImage>
#include <QSize>

#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainter>

#include <std23/function_ref.h>

#include "Painter/PaintCommandBuffer.hpp"

class PaintImageStore;

/** @brief Records image operations on the GUI thread, to be applied in order by the renderer. */
class PaintImageQueue
{
  public:
    /** @brief Queues a transparent image of the given pixel size and returns its id. */
    PaintImageId create(QSize size);

    /** @brief Queues an image holding a decoded picture and returns its id. */
    PaintImageId upload(QImage image);

    /**
     * @brief Starts recording a paint onto an image, inside any paint already recording; finish with endPaint() or
     * discardPaint().
     */
    PaintCommandBuffer &beginPaint(PaintImageId id);

    /** @brief Queues the innermost paint started by beginPaint(). */
    void endPaint();

    /** @brief Drops the innermost paint started by beginPaint(). */
    void discardPaint();

    /** @brief Whether a paint is being recorded. */
    bool isPainting() const { return !m_paints.empty(); }

    /**
     * @brief Queues an image's release, dropping its pending operations.
     * @param id The image to release.
     * @param drawn Whether pending drawing uses the image; its operations are then kept.
     */
    void destroy(PaintImageId id, bool drawn);

    /** @brief Whether no operations are pending. */
    bool isEmpty() const { return m_ops.empty(); }

    /**
     * @brief Hands this queue's pending operations to other, taking back its applied ones to reuse their buffers.
     * @note Call on the recording queue; ids and in-progress paints stay with each queue.
     */
    void swapOps(PaintImageQueue &other);

    /** @brief Moves this queue's pending operations to the end of other's. */
    void moveOpsTo(PaintImageQueue &other);

    /** @brief Moves this queue's unused buffers to other, for its next paints. */
    void moveSpareBuffersTo(PaintImageQueue &other);

    /** @brief Drops all operations, keeping their buffers for reuse; call once they have been replayed. */
    void clearOps();

    /**
     * @brief Applies the pending operations to store's images, in order.
     * @note Call from prePaint(); beginCanvas and endCanvas wrap the renderer's beginCanvasPainting() and
     * endCanvasPainting().
     */
    void replay(QCanvasPainter *painter, PaintImageStore &store,
        std23::function_ref<void(QCanvasOffscreenCanvas &)> beginCanvas, std23::function_ref<void()> endCanvas) const;

  private:
    /** @brief Creates a transparent image. */
    struct OpCreate
    {
        PaintImageId id;
        QSize size;
    };

    /** @brief Creates an image holding a decoded picture. */
    struct OpUpload
    {
        PaintImageId id;
        QImage image;
    };

    /** @brief Replays commands onto an image, on top of its existing contents. */
    struct OpPaint
    {
        PaintImageId id;
        std::unique_ptr<PaintCommandBuffer> commands;
    };

    /** @brief Releases an image. */
    struct OpDestroy
    {
        PaintImageId id;
    };

    using Op = std::variant<OpCreate, OpUpload, OpPaint, OpDestroy>;

    /** @brief A paint being recorded; an id of 0 means its image was destroyed, so it's dropped when it ends. */
    struct Paint
    {
        PaintImageId id;
        std::unique_ptr<PaintCommandBuffer> commands;
        // destroy() calls on images this paint draws, made again once it ends
        std::vector<std::pair<PaintImageId, bool>> destroyAfter;
    };

    static PaintImageId opId(const Op &op);

    /** @brief Pops the innermost paint, queueing it if keep is set, then retries the destroys waiting on it. */
    void finishPaint(bool keep);

    /** @brief Whether a queued paint operation draws an image. */
    bool queuedPaintsDraw(PaintImageId id) const;

    /** @brief Moves the buffers of paint operations into the spare pool. */
    void recycleBuffers();

    std::unique_ptr<PaintCommandBuffer> takeBuffer();

    std::vector<Op> m_ops;
    std::vector<std::unique_ptr<PaintCommandBuffer>> m_spareBuffers;

    // Innermost last; the buffers are heap-allocated, so references to outer ones survive nested paints.
    std::vector<Paint> m_paints;

    PaintImageId m_nextId{1};
};
