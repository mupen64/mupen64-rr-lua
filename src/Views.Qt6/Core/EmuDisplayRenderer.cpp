/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"
#include "Painter/PaintCommandBuffer.hpp"
#include "VideoSource.hpp"

#include <algorithm>
#include <vector>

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

    m_paintSurface = display->m_paintSurface;

    m_devicePixelRatio = item->window() ? item->window()->effectiveDevicePixelRatio() : 1.0;
}
void EmuDisplayRenderer::prePaint(QCanvasPainter *painter)
{
    // the previous frame drew these into canvases
    m_imageStore.releaseDeferred(painter);

    // taken here rather than in synchronizeData(), which the frame loop doesn't call
    if (m_paintSurface) m_paintSurface->take(m_paintFrame);

    // before the image operations, so destroying an image the new drawings use is deferred
    if (m_paintFrame.layersChanged)
    {
        m_paintFrame.layersChanged = false;

        std::erase_if(m_layerCanvases, [&](auto &entry) {
            if (std::ranges::contains(m_paintFrame.layers, entry.first, &PaintSurface::Frame::Layer::id)) return false;
            painter->destroyCanvas(entry.second);
            return true;
        });

        std::vector<const PaintCommandBuffer *> buffers;
        buffers.reserve(m_paintFrame.layers.size());
        for (const auto &layer : m_paintFrame.layers) buffers.push_back(layer.buffer.get());
        m_imageStore.setLiveBuffers(buffers);
    }

    // images first, so this frame's drawing sees them
    if (m_paintFrame.imagesPending)
    {
        m_paintFrame.imagesPending = false;
        m_paintFrame.images.replay(
            painter, m_imageStore, [this](QCanvasOffscreenCanvas &canvas) { beginCanvasPainting(canvas); },
            [this] { endCanvasPainting(); });
    }

    // offscreen canvases always render at a device pixel ratio of 1, so size and scale them to match the screen
    const QSizeF logicalSize(width(), height());
    const QSize pixelSize = (logicalSize * m_devicePixelRatio).toSize();
    const QTransform base = QTransform::fromScale(m_devicePixelRatio, m_devicePixelRatio);

    for (auto &layer : m_paintFrame.layers)
    {
        // an empty layer draws nothing, so it needs no canvas
        if (layer.buffer->isEmpty() || pixelSize.isEmpty())
        {
            if (auto it = m_layerCanvases.find(layer.id); it != m_layerCanvases.end())
            {
                painter->destroyCanvas(it->second);
                m_layerCanvases.erase(it);
            }
            layer.dirty = true;
            continue;
        }

        // resize canvas if necessary
        QCanvasOffscreenCanvas &canvas = m_layerCanvases[layer.id];
        if (canvas.size() != pixelSize)
        {
            if (!canvas.isNull()) painter->destroyCanvas(canvas);
            canvas = painter->createCanvas(pixelSize);
            canvas.setFillColor(Qt::transparent);
            layer.dirty = true;
        }

        // the canvas keeps its contents, so only redraw when it changes
        if (!layer.dirty) continue;
        layer.dirty = false;

        // now we can actually draw
        beginCanvasPainting(canvas);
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

    for (const auto &layer : m_paintFrame.layers)
    {
        auto it = m_layerCanvases.find(layer.id);
        if (it == m_layerCanvases.end() || it->second.isNull()) continue;
        // canvas textures hold premultiplied alpha
        auto paintImage = painter->addImage(it->second, QCanvasPainter::ImageFlag::Premultiplied);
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
