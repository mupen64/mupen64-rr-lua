/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"
#include "PaintCommandBuffer.hpp"
#include "VideoSource.hpp"

#include <QGuiApplication>
#include <QQuickWindow>

EmuDisplayRenderer::EmuDisplayRenderer() : m_paintBuffer(std::make_unique<PaintCommandBuffer>())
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

    // take the newest drawing; the display gets the old buffer back to record into
    if (display->m_paintPending)
    {
        display->m_paintPending = false;
        std::swap(m_paintBuffer, display->m_paintBuffer);
        m_paintLayerDirty = true;
        m_liveBufferChanged = true;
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
    // before the image operations, so destroying an image the new drawing uses is deferred
    if (m_liveBufferChanged)
    {
        m_liveBufferChanged = false;
        m_imageStore.setLiveBuffer(painter, *m_paintBuffer);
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

    // Delete the offscreen canvas if we have no paint buffer to play on it
    if (m_paintBuffer->isEmpty())
    {
        if (!m_paintLayer.isNull()) painter->destroyCanvas(m_paintLayer);
        return;
    }

    // offscreen canvases always render at a device pixel ratio of 1, so size and scale it to match the screen
    const QSizeF logicalSize(width(), height());
    const QSize pixelSize = (logicalSize * m_devicePixelRatio).toSize();
    if (pixelSize.isEmpty()) return;
    if (m_paintLayer.size() != pixelSize)
    {
        if (!m_paintLayer.isNull()) painter->destroyCanvas(m_paintLayer);
        m_paintLayer = painter->createCanvas(pixelSize);
        m_paintLayer.setFillColor(Qt::transparent);
        m_paintLayerDirty = true;
    }

    // the layer keeps its contents, so only redraw when it changes
    if (!m_paintLayerDirty) return;
    m_paintLayerDirty = false;

    // repaint the Lua graphics
    beginCanvasPainting(m_paintLayer);
    m_paintBuffer->replay(
        painter, logicalSize, QTransform::fromScale(m_devicePixelRatio, m_devicePixelRatio), &m_imageStore);
    endCanvasPainting();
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

    if (!m_paintLayer.isNull())
    {
        // canvas textures hold premultiplied alpha
        auto paintImage = painter->addImage(m_paintLayer, QCanvasPainter::ImageFlag::Premultiplied);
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
