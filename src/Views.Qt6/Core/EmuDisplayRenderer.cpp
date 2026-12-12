/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"

#include <print>

EmuDisplayRenderer::EmuDisplayRenderer()
{
}
EmuDisplayRenderer::~EmuDisplayRenderer()
{
}
void EmuDisplayRenderer::synchronizeData(QCanvasPainterItem *item)
{
    EmuDisplay* display = static_cast<EmuDisplayPainter*>(item)->display();

    m_emuFrame = display->m_emuFrame;
}
void EmuDisplayRenderer::paint(QCanvasPainter *painter)
{
    painter->save();
    auto guard = qScopeGuard([painter] { painter->restore(); });

    if (!m_emuFrame.isNull())
    {
        auto emuImage = painter->addImage(m_emuFrame, QCanvasPainter::ImageFlag::FlipY);
        painter->drawImage(emuImage, 0, 0, m_emuFrame.width(), m_emuFrame.height());

    }
    else {
        // for diagnostic purposes
        painter->setFillStyle(QColor::fromRgbF(1.0f, 0.5f, 0.0f));
        painter->circle(100, 100, 50);
        painter->fill();
    }
}
