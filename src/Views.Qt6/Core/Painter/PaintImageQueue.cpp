/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/PaintImageQueue.hpp"
#include "Painter/PaintImageStore.hpp"

#include <algorithm>
#include <cassert>
#include <iterator>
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
    assert(id != 0);
    assert(std::ranges::none_of(m_paints, [id](const Paint &paint) { return paint.id == id; }));
    m_paints.push_back({.id = id, .commands = takeBuffer()});
    return *m_paints.back().commands;
}

void PaintImageQueue::endPaint()
{
    finishPaint(true);
}

void PaintImageQueue::discardPaint()
{
    finishPaint(false);
}

void PaintImageQueue::finishPaint(bool keep)
{
    assert(isPainting());
    Paint paint = std::move(m_paints.back());
    m_paints.pop_back();

    if (keep && paint.id != 0 && !paint.commands->isEmpty())
        m_ops.emplace_back(OpPaint{.id = paint.id, .commands = std::move(paint.commands)});
    else
        m_spareBuffers.push_back(std::move(paint.commands));

    // with this paint queued or gone, each destroy can go ahead, or wait on an outer paint that also draws the image
    for (const auto &[id, drawn] : paint.destroyAfter) destroy(id, drawn);
}

bool PaintImageQueue::queuedPaintsDraw(PaintImageId id) const
{
    return std::ranges::any_of(m_ops, [id](const Op &op) {
        const auto *paint = std::get_if<OpPaint>(&op);
        return paint && paint->commands && paint->commands->drawsImage(id);
    });
}

void PaintImageQueue::destroy(PaintImageId id, bool drawn)
{
    // paints end in order, so one on the destroyed image is only marked, to be dropped when it ends
    for (Paint &paint : m_paints)
        if (paint.id == id) paint.id = 0;

    // an open paint that draws the image is queued after anything appended now, so wait for the innermost one to end
    for (auto paint = m_paints.rbegin(); paint != m_paints.rend(); ++paint)
    {
        if (paint->id != 0 && paint->commands->drawsImage(id))
        {
            paint->destroyAfter.emplace_back(id, drawn);
            return;
        }
    }

    // the renderer must still create the image for the drawing, then keep it until that drawing is replaced; queued
    // paints are replayed before the destroy appended here
    if (drawn || queuedPaintsDraw(id))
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

void PaintImageQueue::moveOpsTo(PaintImageQueue &other)
{
    if (&other == this) return;
    std::ranges::move(m_ops, std::back_inserter(other.m_ops));
    m_ops.clear();
}

void PaintImageQueue::moveSpareBuffersTo(PaintImageQueue &other)
{
    if (&other == this) return;
    std::ranges::move(m_spareBuffers, std::back_inserter(other.m_spareBuffers));
    m_spareBuffers.clear();
}

void PaintImageQueue::clearOps()
{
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
                       [&](const OpDestroy &cmd) { store.destroy(cmd.id); },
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
