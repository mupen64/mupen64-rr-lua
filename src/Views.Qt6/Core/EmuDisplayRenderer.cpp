/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"
#include "VideoSource.hpp"

#include <QScopeGuard>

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

    if (display->m_clearPending)
    {
        display->m_clearPending = false;
        m_emuFrame = QImage();
        m_lastSequence.reset();
        m_videoSource = display->m_videoSource;
    }
    else if (!m_videoSource)
    {
        // a renderer recreated by the scene graph missed the last clear, so pick up the source anyway
        m_videoSource = display->m_videoSource;
    }
}
void EmuDisplayRenderer::paint(QCanvasPainter *painter)
{
    painter->save();
    auto guard = qScopeGuard([painter] { painter->restore(); });

    // Read on the render thread, as reading waits for the video plugin's own renderer.
    if (m_videoSource) m_videoSource->readIfNew(m_emuFrame, m_lastSequence);

    if (!m_emuFrame.isNull())
    {
        auto emuImage = painter->addImage(m_emuFrame, QCanvasPainter::ImageFlag::FlipY);
        painter->drawImage(emuImage, 0, 0, m_emuFrame.width(), m_emuFrame.height());
    }
    else
    {
        // for diagnostic purposes
        painter->setFillStyle(QColor::fromRgbF(1.0f, 0.5f, 0.0f));
        painter->circle(100, 100, 50);
        painter->fill();
    }
}
