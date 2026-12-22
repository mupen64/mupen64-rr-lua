/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/PaintImageStore.hpp"

#include <algorithm>

QCanvasOffscreenCanvas *PaintImageStore::create(QCanvasPainter *painter, PaintImageId id, QSize size)
{
    // delete any existing image with this ID (there shouldn't be one)
    release(id);
    if (size.isEmpty()) return nullptr;

    QCanvasOffscreenCanvas canvas = painter->createCanvas(size, 1, QCanvasOffscreenCanvas::Flag::PreserveContents);
    if (canvas.isNull()) return nullptr;
    canvas.setFillColor(Qt::transparent);

    return &m_canvases.insert_or_assign(id, std::move(canvas)).first->second;
}

void PaintImageStore::destroy(PaintImageId id)
{
    // the drawing on display may still need to be replayed, e.g. after a resize
    if (std::ranges::binary_search(m_liveImages, id))
    {
        m_retained.push_back(id);
        return;
    }
    release(id);
}

void PaintImageStore::setLiveBuffers(std::span<const PaintCommandBuffer *const> buffers)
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
        release(id);
        return true;
    });
}

void PaintImageStore::release(PaintImageId id)
{
    auto it = m_canvases.find(id);
    if (it == m_canvases.end()) return;

    m_releasedCanvases.push_back(it->second);
    m_canvases.erase(it);
}

void PaintImageStore::releaseDeferred(QCanvasPainter *painter)
{
    for (const QCanvasImage &source : m_uploads) painter->removeImage(source);
    m_uploads.clear();
    for (QCanvasOffscreenCanvas &canvas : m_releasedCanvases) painter->destroyCanvas(canvas);
    m_releasedCanvases.clear();
}

void PaintImageStore::clear(QCanvasPainter *painter)
{
    releaseDeferred(painter);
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
