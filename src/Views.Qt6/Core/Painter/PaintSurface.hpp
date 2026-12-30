/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#include <QImage>
#include <QObject>
#include <QPointF>
#include <QSize>

#include "Painter/PaintCommandBuffer.hpp"
#include "Painter/PaintImageQueue.hpp"

/**
 * @brief Hands Lua drawings and images from the thread recording them to a display's renderer.
 *
 * Recording isn't locked, so only one thread may record. Changes are published together once no paint is in progress.
 */
class PaintSurface : public QObject
{
    Q_OBJECT

  public:
    /** @brief The renderer's copy of the published state, updated by take(). */
    struct Frame
    {
        struct Layer
        {
            PaintLayerId id;
            std::unique_ptr<PaintCommandBuffer> buffer;
            // Set by take() when the buffer is new; the renderer resets it after drawing.
            bool dirty{true};
        };
        // Bottom to top.
        std::vector<Layer> layers;
        // Set by take() when layers were added, removed or redrawn; the renderer resets it.
        bool layersChanged{false};

        // Kept after replaying until the next take(), which reuses its buffers.
        PaintImageQueue images;
        // Set by take() when there are operations to replay; the renderer resets it after replaying them.
        bool imagesPending{false};
    };

    PaintSurface();
    ~PaintSurface() override;

    // LAYERS (recording thread)
    // ===================================

    /** @brief Adds an empty drawing layer above the existing ones. */
    PaintLayerId addLayer();

    /** @brief Removes a layer and its drawing, ending its paint if one is in progress. */
    void removeLayer(PaintLayerId id);

    /** @brief Resets and returns a layer's buffer to record its next drawing into; call endPaint() when done. */
    PaintCommandBuffer &beginPaint(PaintLayerId id);

    /** @brief Finishes the paint started by beginPaint(), replacing the layer's previous drawing. */
    void endPaint(PaintLayerId id);

    // IMAGES (recording thread)
    // ===================================

    /** @brief Creates a transparent image of the given pixel size. */
    PaintImageId createImage(QSize size);

    /** @brief Creates an image holding a decoded picture. */
    PaintImageId uploadImage(QImage image);

    /**
     * @brief Starts recording a paint onto an image, inside any paint already in progress; finish with
     * endImagePaint() or discardImagePaint().
     */
    PaintCommandBuffer &beginImagePaint(PaintImageId id);

    /** @brief Finishes the innermost paint started by beginImagePaint(). */
    void endImagePaint();

    /** @brief Drops the innermost paint started by beginImagePaint(). */
    void discardImagePaint();

    /** @brief Releases an image once no drawing uses it. */
    void destroyImage(PaintImageId id);

    // RENDERING (render thread)
    // ===================================

    /**
     * @brief Updates `frame` with the newest drawing of each layer and every image operation since the last call.
     * @note Always pass the same frame, as its old buffers are taken back for reuse.
     */
    void take(Frame &frame);

    // DISPLAY STATE (any thread)
    // ===================================

    /** @brief The drawing area's size, as reported to scripts. */
    QSize size() const;
    void setSize(QSize size);

    /** @brief The last seen mouse position in the display's coordinates. */
    QPointF mousePosition() const;
    void setMousePosition(QPointF position);

    /** @brief Whether the display is gone; drawing then has no effect. */
    bool isClosed() const { return m_closed; }
    void close() { m_closed = true; }

  signals:
    /** @brief Emitted on the recording thread when there is something new to take(). */
    void published();

  private:
    /** @brief A layer as seen by the recording thread. */
    struct RecordingLayer
    {
        PaintLayerId id;
        std::unique_ptr<PaintCommandBuffer> buffer;
        // Whether the buffer holds a drawing, finished or not, that hasn't been published.
        bool unpublished{false};
        // Whether the layer is between beginPaint() and endPaint().
        bool painting{false};
    };

    /** @brief A layer waiting to be taken by the renderer. */
    struct PublishedLayer
    {
        PaintLayerId id;
        std::unique_ptr<PaintCommandBuffer> buffer;
        // Whether the buffer is newer than the renderer's.
        bool fresh{false};
    };

    RecordingLayer &recordingLayer(PaintLayerId id);

    /** @brief Whether any layer or image is being painted. */
    bool isPainting() const;

    /** @brief Publishes everything recorded, unless a paint is still in progress. */
    void publishIfIdle();

    // RECORDING STATE; only touched on the recording thread
    // ===================================

    std::vector<RecordingLayer> m_recordingLayers;
    // Whether a drawing was finished or a layer removed since the last publish.
    bool m_recordingLayersChanged{false};
    PaintImageQueue m_recordingImages;
    PaintLayerId m_nextLayerId{1};

    // SHARED STATE; guarded by m_mutex
    // ===================================

    mutable std::mutex m_mutex;
    std::vector<PublishedLayer> m_publishedLayers;
    // Whether layers were added, removed or redrawn since the last take().
    bool m_publishedLayersChanged{false};
    PaintImageQueue m_publishedImages;
    QSize m_size{0, 0};
    QPointF m_mousePosition{-1, -1};

    std::atomic<bool> m_closed{false};
};
