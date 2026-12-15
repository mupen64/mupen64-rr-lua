/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>
#include <memory>
#include <variant>
#include <vector>

#include <QImage>
#include <QSize>

#include <QtCanvasPainter/QCanvasOffscreenCanvas>
#include <QtCanvasPainter/QCanvasPainter>

#include <std23/function_ref.h>

#include "PaintCommandBuffer.hpp"

/** Identifies a Lua image within one display; 0 is never a valid id. */
using PaintImageId = uint32_t;

class PaintImageStore;

/** Records image operations on the GUI thread, to be applied in order by the renderer. */
class PaintImageQueue
{
  public:
    /** Queues a transparent image of the given pixel size and returns its id. */
    PaintImageId create(QSize size);

    /** Queues an image holding a decoded picture and returns its id. */
    PaintImageId upload(QImage image);

    /** Starts recording a paint onto an image; finish with endPaint() or discardPaint(). */
    PaintCommandBuffer &beginPaint(PaintImageId id);

    /** Queues the paint started by beginPaint(). */
    void endPaint();

    /** Drops the paint started by beginPaint(). */
    void discardPaint();

    /** Whether a paint is being recorded. */
    bool isPainting() const { return m_paintTarget != 0; }

    /** Queues an image's release, dropping its pending operations. */
    void destroy(PaintImageId id);

    /** Whether no operations are pending. */
    bool isEmpty() const { return m_ops.empty(); }

    /**
     * @brief Hands this queue's pending operations to other, taking back its applied ones to reuse their buffers.
     * @note Call on the recording queue; ids and in-progress paints stay with each queue.
     */
    void swapOps(PaintImageQueue &other);

    /**
     * @brief Applies the pending operations to store's images, in order.
     * @note Call from prePaint(); beginCanvas and endCanvas wrap the renderer's beginCanvasPainting() and
     * endCanvasPainting().
     */
    void replay(QCanvasPainter *painter, PaintImageStore &store,
        std23::function_ref<void(QCanvasOffscreenCanvas &)> beginCanvas, std23::function_ref<void()> endCanvas) const;

  private:
    /** Creates a transparent image. */
    struct OpCreate
    {
        PaintImageId id;
        QSize size;
    };

    /** Creates an image holding a decoded picture. */
    struct OpUpload
    {
        PaintImageId id;
        QImage image;
    };

    /** Replays commands onto an image, on top of its existing contents. */
    struct OpPaint
    {
        PaintImageId id;
        std::unique_ptr<PaintCommandBuffer> commands;
    };

    /** Releases an image. */
    struct OpDestroy
    {
        PaintImageId id;
    };

    using Op = std::variant<OpCreate, OpUpload, OpPaint, OpDestroy>;

    static PaintImageId opId(const Op &op);

    /** Moves the buffers of paint operations into the spare pool. */
    void recycleBuffers();

    std::unique_ptr<PaintCommandBuffer> takeBuffer();

    std::vector<Op> m_ops;
    std::vector<std::unique_ptr<PaintCommandBuffer>> m_spareBuffers;

    std::unique_ptr<PaintCommandBuffer> m_paintBuffer;
    PaintImageId m_paintTarget{0};

    PaintImageId m_nextId{1};
};
