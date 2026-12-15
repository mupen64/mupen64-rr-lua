/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "PaintImageStore.hpp"

QCanvasOffscreenCanvas *PaintImageStore::create(QCanvasPainter *painter, PaintImageId id, QSize size)
{
    // delete any existing image with this ID (there shouldn't be one)
    destroy(painter, id);
    if (size.isEmpty()) return nullptr;

    QCanvasOffscreenCanvas canvas = painter->createCanvas(size, 1, QCanvasOffscreenCanvas::Flag::PreserveContents);
    if (canvas.isNull()) return nullptr;
    canvas.setFillColor(Qt::transparent);

    return &m_canvases.insert_or_assign(id, std::move(canvas)).first->second;
}

void PaintImageStore::destroy(QCanvasPainter *painter, PaintImageId id)
{
    auto it = m_canvases.find(id);
    if (it == m_canvases.end()) return;

    painter->destroyCanvas(it->second);
    m_canvases.erase(it);
}

void PaintImageStore::clear(QCanvasPainter *painter)
{
    for (auto &[id, canvas] : m_canvases) painter->destroyCanvas(canvas);
    m_canvases.clear();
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
