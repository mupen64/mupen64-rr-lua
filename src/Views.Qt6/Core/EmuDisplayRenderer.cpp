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

    // windows that only show Lua drawing don't read the emulator at all
    m_videoSource = display->m_showEmu ? display->m_videoSource : nullptr;
    if (display->m_clearPending || !m_videoSource)
    {
        display->m_clearPending = false;
        m_emuFrame = QImage();
        m_lastSequence.reset();
    }

    m_frameLoop = display->m_frameLoop;

    // Lua must run on the GUI thread, so the per-frame notification is queued there
    if (m_frameLoop) QMetaObject::invokeMethod(display, &EmuDisplay::frameRenderedImpl, Qt::QueuedConnection);

    // TODO(painter): sync painter command buffer
}
void EmuDisplayRenderer::paint(QCanvasPainter *painter)
{
    // ensure we don't fuck up painter settings by accident
    painter->save();
    auto guard = qScopeGuard([painter] { painter->restore(); });

    // Read on the render thread, as reading waits for the video plugin's own renderer.
    if (m_videoSource) m_videoSource->readIfNew(m_emuFrame, m_lastSequence);

    if (!m_emuFrame.isNull())
    {
        auto emuImage = painter->addImage(m_emuFrame, QCanvasPainter::ImageFlag::FlipY);
        painter->drawImage(emuImage, 0, 0, m_emuFrame.width(), m_emuFrame.height());
    }

    // this schedules the next frame's repaint, so that we repaint every single frame.
    // this also incldues reading off the next frame from the video plugin (if required).
    if (m_frameLoop) update();
}
