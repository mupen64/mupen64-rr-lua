/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"
#include "PaintCommandBuffer.hpp"
#include "VideoSource.hpp"

#include <algorithm>

#include <QGuiApplication>
#include <QQuickWindow>

EmuDisplayRenderer::EmuDisplayRenderer()
{
}
EmuDisplayRenderer::~EmuDisplayRenderer()
{
}
void EmuDisplayRenderer::synchronizeData(QCanvasPainterItem *item)
{
    // runs while the GUI thread is blocked: only pick up shared state here, the read happens in paint()
    EmuDisplay *display = static_cast<EmuDisplayPainter *>(item)->display();

    // windows that only show Lua drawing don't read the emulator at all
    m_videoSource = display->m_showEmu ? display->m_videoSource : nullptr;
    if (display->m_clearPending || !m_videoSource)
    {
        display->m_clearPending = false;
        m_emuFrame = QImage();
        m_lastSequence.reset();
    }

    m_frameLoop = display->m_frameLoop;
    m_display = display;

    // follow the display's layers, taking each newest drawing; the display gets the old buffer back to record into
    if (display->m_paintLayersChanged)
    {
        display->m_paintLayersChanged = false;

        std::vector<PaintLayer> layers;
        layers.reserve(display->m_paintLayers.size());
        for (auto &source : display->m_paintLayers)
        {
            auto it = std::ranges::find(m_paintLayers, source.id, &PaintLayer::id);
            PaintLayer layer = it != m_paintLayers.end()
                                   ? std::move(*it)
                                   : PaintLayer{.id = source.id, .buffer = std::make_unique<PaintCommandBuffer>()};
            if (it != m_paintLayers.end()) m_paintLayers.erase(it);

            if (source.pending)
            {
                source.pending = false;
                std::swap(layer.buffer, source.buffer);
                layer.dirty = true;
            }
            layers.push_back(std::move(layer));
        }

        // whatever is left was removed from the display
        for (auto &removed : m_paintLayers)
            if (!removed.canvas.isNull()) m_droppedCanvases.push_back(std::move(removed.canvas));
        m_paintLayers = std::move(layers);
        m_liveBuffersChanged = true;
    }
    // take the pending image operations; the display gets the applied ones back to reuse their buffers
    if (!display->m_imageQueue.isEmpty())
    {
        if (m_imageOpsPending)
        {
            // the last operations haven't been applied yet; swapping now would hand them back unapplied
            m_imageOpsDeferred = true;
        }
        else
        {
            display->m_imageQueue.swapOps(m_imageQueue);
            m_imageOpsPending = true;
        }
    }

    m_devicePixelRatio = item->window() ? item->window()->effectiveDevicePixelRatio() : 1.0;
}
void EmuDisplayRenderer::prePaint(QCanvasPainter *painter)
{
    for (auto &canvas : m_droppedCanvases) painter->destroyCanvas(canvas);
    m_droppedCanvases.clear();
    // the previous frame drew these into their canvases
    m_imageStore.releaseUploads(painter);

    // before the image operations, so destroying an image the new drawings use is deferred
    if (m_liveBuffersChanged)
    {
        m_liveBuffersChanged = false;
        std::vector<const PaintCommandBuffer *> buffers;
        buffers.reserve(m_paintLayers.size());
        for (const auto &layer : m_paintLayers) buffers.push_back(layer.buffer.get());
        m_imageStore.setLiveBuffers(painter, buffers);
    }

    // images first, so this frame's drawing sees them
    if (m_imageOpsPending)
    {
        m_imageOpsPending = false;
        m_imageQueue.replay(
            painter, m_imageStore, [this](QCanvasOffscreenCanvas &canvas) { beginCanvasPainting(canvas); },
            [this] { endCanvasPainting(); });

        if (m_imageOpsDeferred)
        {
            m_imageOpsDeferred = false;
            // ask for another sync to pick up the operations left on the display
            QMetaObject::invokeMethod(
                qApp,
                [display = m_display] {
                    if (display) display->m_painterItem->update();
                },
                Qt::QueuedConnection);
        }
    }

    // offscreen canvases always render at a device pixel ratio of 1, so size and scale them to match the screen
    const QSizeF logicalSize(width(), height());
    const QSize pixelSize = (logicalSize * m_devicePixelRatio).toSize();
    const QTransform base = QTransform::fromScale(m_devicePixelRatio, m_devicePixelRatio);

    for (auto &layer : m_paintLayers)
    {
        // an empty layer draws nothing, so it needs no canvas
        if (layer.buffer->isEmpty() || pixelSize.isEmpty())
        {
            if (!layer.canvas.isNull()) painter->destroyCanvas(layer.canvas);
            layer.dirty = true;
            continue;
        }

        if (layer.canvas.size() != pixelSize)
        {
            if (!layer.canvas.isNull()) painter->destroyCanvas(layer.canvas);
            layer.canvas = painter->createCanvas(pixelSize);
            layer.canvas.setFillColor(Qt::transparent);
            layer.dirty = true;
        }

        // the canvas keeps its contents, so only redraw when it changes
        if (!layer.dirty) continue;
        layer.dirty = false;

        beginCanvasPainting(layer.canvas);
        layer.buffer->replay(painter, logicalSize, base, &m_imageStore);
        endCanvasPainting();
    }
}
void EmuDisplayRenderer::paint(QCanvasPainter *painter)
{
    // Read on the render thread, as reading waits for the video plugin's own renderer.
    if (m_videoSource) m_videoSource->readIfNew(m_emuFrame, m_lastSequence);

    if (!m_emuFrame.isNull())
    {
        auto emuImage = painter->addImage(m_emuFrame, QCanvasPainter::ImageFlag::FlipY);
        painter->drawImage(emuImage, 0, 0, m_emuFrame.width(), m_emuFrame.height());
    }

    for (const auto &layer : m_paintLayers)
    {
        if (layer.canvas.isNull()) continue;
        // canvas textures hold premultiplied alpha
        auto paintImage = painter->addImage(layer.canvas, QCanvasPainter::ImageFlag::Premultiplied);
        painter->drawImage(paintImage, 0, 0, width(), height());
    }

    // this schedules the next frame's repaint, so that we repaint every single frame.
    // this also includes reading off the next frame from the video plugin (if required).
    // it does not call synchronizeData() again; only updates from the GUI side do.
    if (m_frameLoop)
    {
        update();

        // signal the rendered frame back to the GUI thread; the display is checked there, as it may be gone by then
        QMetaObject::invokeMethod(
            qApp,
            [display = m_display] {
                if (display) display->frameRenderedImpl();
            },
            Qt::QueuedConnection);
    }
}
