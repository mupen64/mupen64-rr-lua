/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/PaintSurface.hpp"

#include <algorithm>
#include <utility>

#include <QtAssert>

PaintSurface::PaintSurface() = default;
PaintSurface::~PaintSurface() = default;

PaintLayerId PaintSurface::addLayer()
{
    // an empty layer draws nothing, so it can be published with its first drawing
    const PaintLayerId id = m_nextLayerId++;
    m_recordingLayers.push_back({.id = id, .buffer = std::make_unique<PaintCommandBuffer>()});
    return id;
}

void PaintSurface::removeLayer(PaintLayerId id)
{
    std::erase_if(m_recordingLayers, [id](const RecordingLayer &layer) { return layer.id == id; });
    m_recordingLayersChanged = true;
    publishIfIdle();
}

PaintCommandBuffer &PaintSurface::beginPaint(PaintLayerId id)
{
    RecordingLayer &layer = recordingLayer(id);
    Q_ASSERT(!layer.painting);
    layer.painting = true;
    layer.unpublished = true;
    // may hold an older drawing that was published before
    (*layer.buffer).reset();
    return *layer.buffer;
}

void PaintSurface::endPaint(PaintLayerId id)
{
    RecordingLayer &layer = recordingLayer(id);
    Q_ASSERT(layer.painting);
    layer.painting = false;
    m_recordingLayersChanged = true;
    publishIfIdle();
}

PaintImageId PaintSurface::createImage(QSize size)
{
    const PaintImageId id = m_recordingImages.create(size);
    publishIfIdle();
    return id;
}

PaintImageId PaintSurface::uploadImage(QImage image)
{
    const PaintImageId id = m_recordingImages.upload(std::move(image));
    publishIfIdle();
    return id;
}

PaintCommandBuffer &PaintSurface::beginImagePaint(PaintImageId id)
{
    return m_recordingImages.beginPaint(id);
}

void PaintSurface::endImagePaint()
{
    m_recordingImages.endPaint();
    publishIfIdle();
}

void PaintSurface::discardImagePaint()
{
    m_recordingImages.discardPaint();
    // image releases may have been waiting for the paint to end
    publishIfIdle();
}

void PaintSurface::destroyImage(PaintImageId id)
{
    // published drawings need no check, as the renderer keeps an image until no drawing uses it
    const bool drawn = std::ranges::any_of(m_recordingLayers,
        [id](const RecordingLayer &layer) { return layer.unpublished && layer.buffer->drawsImage(id); });
    m_recordingImages.destroy(id, drawn);
    publishIfIdle();
}

void PaintSurface::take(Frame &frame)
{
    if (!frame.imagesPending) frame.images.clearOps();

    const std::scoped_lock lock(m_mutex);
    if (m_publishedLayersChanged)
    {
        m_publishedLayersChanged = false;

        // pull all updated published layers into `frame`
        std::vector<Frame::Layer> layers;
        layers.reserve(m_publishedLayers.size());
        for (PublishedLayer &source : m_publishedLayers)
        {
            // find the layer for `source`
            auto it = std::ranges::find(frame.layers, source.id, &Frame::Layer::id);

            // move the existing layer or create one if there isn't
            Frame::Layer &layer = layers.emplace_back(
                it != frame.layers.end()
                    ? std::move(*it)
                    : Frame::Layer{.id = source.id, .buffer = std::make_unique<PaintCommandBuffer>()});

            // swap out the buffer if it's new
            if (!source.fresh) continue;
            source.fresh = false;
            std::swap(layer.buffer, source.buffer);
            layer.dirty = true;
        }

        frame.layers = std::move(layers);
        frame.layersChanged = true;
    }

    // take pending image operations; hand back free buffers
    m_publishedImages.moveOpsTo(frame.images);
    frame.images.moveSpareBuffersTo(m_publishedImages);
    frame.imagesPending = !frame.images.isEmpty();
}

QSize PaintSurface::size() const
{
    const std::scoped_lock lock(m_mutex);
    return m_size;
}

void PaintSurface::setSize(QSize size)
{
    const std::scoped_lock lock(m_mutex);
    m_size = size;
}

QPointF PaintSurface::mousePosition() const
{
    const std::scoped_lock lock(m_mutex);
    return m_mousePosition;
}

void PaintSurface::setMousePosition(QPointF position)
{
    const std::scoped_lock lock(m_mutex);
    m_mousePosition = position;
}

PaintSurface::RecordingLayer &PaintSurface::recordingLayer(PaintLayerId id)
{
    auto it = std::ranges::find(m_recordingLayers, id, &RecordingLayer::id);
    Q_ASSERT(it != m_recordingLayers.end());
    return *it;
}

bool PaintSurface::isPainting() const
{
    return m_recordingImages.isPainting() || std::ranges::any_of(m_recordingLayers, &RecordingLayer::painting);
}

void PaintSurface::publishIfIdle()
{
    if (isPainting() || (!m_recordingLayersChanged && m_recordingImages.isEmpty())) return;

    {
        const std::scoped_lock lock(m_mutex);

        // publish paint layers, if any changed
        if (m_recordingLayersChanged)
        {
            m_recordingLayersChanged = false;
            m_publishedLayersChanged = true;

            // delete any removed layers
            std::erase_if(m_publishedLayers, [this](const PublishedLayer &layer) {
                return !std::ranges::contains(m_recordingLayers, layer.id, &RecordingLayer::id);
            });

            // move recorded layers into the published list
            // new layers always go on top, so appending them keeps both lists in the same order
            for (RecordingLayer &source : m_recordingLayers)
            {
                auto it = std::ranges::find(m_publishedLayers, source.id, &PublishedLayer::id);
                if (it == m_publishedLayers.end())
                    it = m_publishedLayers.insert(it, {source.id, std::make_unique<PaintCommandBuffer>()});
                if (!source.unpublished) continue;

                source.unpublished = false;
                std::swap(it->buffer, source.buffer);
                it->fresh = true;
            }
        }

        // publish image changes
        m_recordingImages.moveOpsTo(m_publishedImages);
        m_publishedImages.moveSpareBuffersTo(m_recordingImages);
    }

    // outside the lock, as a direct connection may call take()
    published();
}
