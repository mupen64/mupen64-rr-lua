/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplay.hpp"

#include <cstdint>

#include <QQuickWindow>
#include <QSGImageNode>
#include <qsgnode.h>

#include "EmuDisplayRenderer.hpp"

EmuDisplayPainter::EmuDisplayPainter(EmuDisplay *display) : QCanvasPainterItem(display), m_display(display)
{
    setFlag(ItemHasContents);
    setFillColor(QColorConstants::Black);
}

QCanvasPainterItemRenderer *EmuDisplayPainter::createItemRenderer() const
{
    return new EmuDisplayRenderer();
}

EmuDisplay::EmuDisplay(QQuickItem *parent)
    : QQuickItem(parent), m_emuFrame(), m_painterItem(new EmuDisplayPainter(this))
{
    connect(this, &EmuDisplay::visibleChanged, this, &EmuDisplay::visibleChangedImpl);

    m_painterItem->setPosition({0, 0});
    m_painterItem->setSize(size());
    connect(this, &EmuDisplay::widthChanged, m_painterItem, [this] { m_painterItem->setWidth(width()); });
    connect(this, &EmuDisplay::heightChanged, m_painterItem, [this] { m_painterItem->setHeight(height()); });
}

void EmuDisplay::setContext(EmuContext *context)
{
    if (m_context == context) return;
    if (m_context != nullptr) disconnect(m_context, nullptr, this, nullptr);

    m_context = context;
    if (m_context)
    {
        // tie in any signals for rendering
        connect(m_context, &EmuContext::launchedChanged, this, [this] { clearFrame(); });
    }
    clearFrame();

    contextChanged();
}

void EmuDisplay::reserveSize(uint32_t width, uint32_t height)
{
    // TODO
    setImplicitSize(width, height);
}

void EmuDisplay::readPixels()
{
    static int counter = 10;

    if (m_context == nullptr) return;
    m_context->readVideoOutput(m_emuFrame);
    setImplicitSize(m_emuFrame.width(), m_emuFrame.height());
    m_painterItem->update();
}

void EmuDisplay::clearFrame()
{
    m_emuFrame = QImage();
    m_painterItem->update();
}

void EmuDisplay::visibleChangedImpl()
{
    if (!isVisible())
    {
        // Don't constrain the window when the display is hidden.
        setImplicitSize(0, 0);
    }
}
