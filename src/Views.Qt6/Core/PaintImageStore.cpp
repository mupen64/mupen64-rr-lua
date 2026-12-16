/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "PaintImageStore.hpp"

#include <algorithm>

QCanvasOffscreenCanvas *PaintImageStore::create(QCanvasPainter *painter, PaintImageId id, QSize size)
{
    // delete any existing image with this ID (there shouldn't be one)
    release(painter, id);
    if (size.isEmpty()) return nullptr;

    QCanvasOffscreenCanvas canvas = painter->createCanvas(size, 1, QCanvasOffscreenCanvas::Flag::PreserveContents);
    if (canvas.isNull()) return nullptr;
    canvas.setFillColor(Qt::transparent);

    return &m_canvases.insert_or_assign(id, std::move(canvas)).first->second;
}

void PaintImageStore::destroy(QCanvasPainter *painter, PaintImageId id)
{
    // the drawing on display may still need to be replayed, e.g. after a resize
    if (std::ranges::binary_search(m_liveImages, id))
    {
        m_retained.push_back(id);
        return;
    }
    release(painter, id);
}

void PaintImageStore::setLiveBuffers(QCanvasPainter *painter, std::span<const PaintCommandBuffer *const> buffers)
{
    // check which images we're using
    m_liveImages.clear();
    for (const PaintCommandBuffer *buffer : buffers) buffer->collectImages(m_liveImages);
    std::ranges::sort(m_liveImages);

    // clear any duplicates
    const auto duplicates = std::ranges::unique(m_liveImages);
    m_liveImages.erase(duplicates.begin(), duplicates.end());

    // free retained images that are no longer in active use
    std::erase_if(m_retained, [&](PaintImageId id) {
        if (std::ranges::binary_search(m_liveImages, id)) return false;
        release(painter, id);
        return true;
    });
}

void PaintImageStore::release(QCanvasPainter *painter, PaintImageId id)
{
    auto it = m_canvases.find(id);
    if (it == m_canvases.end()) return;

    painter->destroyCanvas(it->second);
    m_canvases.erase(it);
}

void PaintImageStore::releaseUploads(QCanvasPainter *painter)
{
    for (const QCanvasImage &source : m_uploads) painter->removeImage(source);
    m_uploads.clear();
}

void PaintImageStore::clear(QCanvasPainter *painter)
{
    releaseUploads(painter);
    for (auto &[id, canvas] : m_canvases) painter->destroyCanvas(canvas);
    m_canvases.clear();
    m_liveImages.clear();
    m_retained.clear();
}

QCanvasOffscreenCanvas *PaintImageStore::canvas(PaintImageId id)
{
    auto it = m_canvases.find(id);
    return it != m_canvases.end() ? &it->second : nullptr;
}

std::optional<QCanvasImage> PaintImageStore::image(
    QCanvasPainter *painter, PaintImageId id, QCanvasPainter::ImageFlags flags) const
{
    auto it = m_canvases.find(id);
    if (it == m_canvases.end()) return std::nullopt;

    // canvas textures hold premultiplied alpha
    return painter->addImage(it->second, flags | QCanvasPainter::ImageFlag::Premultiplied);
}
