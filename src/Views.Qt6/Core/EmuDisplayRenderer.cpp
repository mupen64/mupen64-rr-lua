/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplayRenderer.hpp"
#include "EmuDisplay.hpp"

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
    if (!m_emuFrame.isNull())
    {
        auto emuImage = painter->addImage(m_emuFrame);
        painter->drawImage(emuImage, 0, 0, emuImage.width(), emuImage.height());
    }
}
