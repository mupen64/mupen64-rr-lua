/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "PaintImageQueue.hpp"
#include "PaintImageStore.hpp"

#include <cassert>
#include <utility>

namespace
{
template <class... Ts> struct Overloaded : Ts...
{
    using Ts::operator()...;
};
} // namespace

PaintImageId PaintImageQueue::opId(const Op &op)
{
    return std::visit([](const auto &value) { return value.id; }, op);
}

PaintImageId PaintImageQueue::create(QSize size)
{
    const PaintImageId id = m_nextId++;
    m_ops.emplace_back(OpCreate{.id = id, .size = size});
    return id;
}

PaintImageId PaintImageQueue::upload(QImage image)
{
    const PaintImageId id = m_nextId++;
    m_ops.emplace_back(OpUpload{.id = id, .image = std::move(image)});
    return id;
}

PaintCommandBuffer &PaintImageQueue::beginPaint(PaintImageId id)
{
    assert(!isPainting() && id != 0);
    m_paintTarget = id;
    m_paintBuffer = takeBuffer();
    return *m_paintBuffer;
}

void PaintImageQueue::endPaint()
{
    assert(isPainting());
    if (m_paintBuffer->isEmpty())
    {
        discardPaint();
        return;
    }
    m_ops.emplace_back(OpPaint{.id = m_paintTarget, .commands = std::move(m_paintBuffer)});
    m_paintTarget = 0;
}

void PaintImageQueue::discardPaint()
{
    assert(isPainting());
    m_spareBuffers.push_back(std::move(m_paintBuffer));
    m_paintTarget = 0;
}

void PaintImageQueue::destroy(PaintImageId id, bool drawn)
{
    if (m_paintTarget == id) discardPaint();

    // the renderer must still create the image for the drawing, then keep it until that drawing is replaced
    if (drawn)
    {
        m_ops.emplace_back(OpDestroy{.id = id});
        return;
    }

    // the renderer never needs to see operations on an image that is already gone
    bool createdHere = false;
    std::erase_if(m_ops, [&](Op &op) {
        if (opId(op) != id) return false;
        if (auto *paint = std::get_if<OpPaint>(&op))
            m_spareBuffers.push_back(std::move(paint->commands));
        else if (!std::holds_alternative<OpDestroy>(op))
            createdHere = true;
        return true;
    });

    if (!createdHere) m_ops.emplace_back(OpDestroy{.id = id});
}

void PaintImageQueue::swapOps(PaintImageQueue &other)
{
    std::swap(m_ops, other.m_ops);
    recycleBuffers();
}

void PaintImageQueue::replay(QCanvasPainter *painter, PaintImageStore &store,
    std23::function_ref<void(QCanvasOffscreenCanvas &)> beginCanvas, std23::function_ref<void()> endCanvas) const
{
    // canvases keep their contents between paints, so new ones start out undefined
    const auto beginCleared = [&](QCanvasOffscreenCanvas &canvas) {
        beginCanvas(canvas);
        painter->resetTransform();
        painter->resetClipping();
        painter->clearRect(0, 0, canvas.width(), canvas.height());
    };

    for (const Op &op : m_ops)
    {
        std::visit(Overloaded{
                       [&](const OpCreate &cmd) {
                           QCanvasOffscreenCanvas *canvas = store.create(painter, cmd.id, cmd.size);
                           if (!canvas) return;
                           beginCleared(*canvas);
                           endCanvas();
                       },
                       [&](const OpUpload &cmd) {
                           QCanvasOffscreenCanvas *canvas = store.create(painter, cmd.id, cmd.image.size());
                           if (!canvas) return;
                           beginCleared(*canvas);
                           const QCanvasImage source = painter->addImage(cmd.image);
                           painter->drawImage(source, 0, 0, cmd.image.width(), cmd.image.height());
                           endCanvas();
                           // removing the texture now would drop it before the canvas is drawn
                           store.addUpload(source);
                       },
                       [&](const OpPaint &cmd) {
                           QCanvasOffscreenCanvas *canvas = store.canvas(cmd.id);
                           if (!canvas || !cmd.commands) return;
                           beginCanvas(*canvas);
                           cmd.commands->replay(painter, canvas->size(), QTransform(), &store);
                           endCanvas();
                       },
                       [&](const OpDestroy &cmd) { store.destroy(painter, cmd.id); },
                   },
            op);
    }
}

void PaintImageQueue::recycleBuffers()
{
    for (Op &op : m_ops)
    {
        auto *paint = std::get_if<OpPaint>(&op);
        if (paint && paint->commands) m_spareBuffers.push_back(std::move(paint->commands));
    }
    m_ops.clear();
}

std::unique_ptr<PaintCommandBuffer> PaintImageQueue::takeBuffer()
{
    if (m_spareBuffers.empty()) return std::make_unique<PaintCommandBuffer>();

    auto buffer = std::move(m_spareBuffers.back());
    m_spareBuffers.pop_back();
    (*buffer).reset();
    return buffer;
}
