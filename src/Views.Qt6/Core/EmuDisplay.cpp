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

EmuDisplay::EmuDisplay(QQuickItem *parent) : QQuickItem(parent), m_painterItem(new EmuDisplayPainter(this))
{
    connect(this, &EmuDisplay::visibleChanged, this, &EmuDisplay::visibleChangedImpl);
    connect(this, &QQuickItem::windowChanged, this, &EmuDisplay::windowChangedImpl);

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
    m_videoSource = m_context ? m_context->videoSource() : nullptr;
    if (m_context)
    {
        // tie in any signals for rendering
        connect(m_context, &EmuContext::launchedChanged, this, &EmuDisplay::launchedChangedImpl);
    }
    clearFrame();

    contextChanged();
}

void EmuDisplay::resizeArea(uint32_t width, uint32_t height)
{
    setImplicitSize(width, height);
}

void EmuDisplay::windowChangedImpl(QQuickWindow *window)
{
    disconnect(m_frameSwappedConnection);
    // frameSwapped is emitted on the render thread; the connection queues it to this object's (GUI) thread.
    if (window)
        m_frameSwappedConnection = connect(window, &QQuickWindow::frameSwapped, this, &EmuDisplay::frameSwappedImpl);
}

void EmuDisplay::launchedChangedImpl(bool launched)
{
    clearFrame();
    // start the frame loop; frameSwappedImpl() keeps it going while the ROM runs
    if (launched) m_painterItem->update();
}

void EmuDisplay::frameSwappedImpl()
{
    if (m_context == nullptr || !m_context->isLaunched()) return;

    // Request another frame, so that the display keeps reading the video plugin at the screen's refresh rate, as the
    // Win32 render thread does. Reads are skipped while the plugin's frame sequence is unchanged.
    m_painterItem->update();
    m_context->notifyDisplayFrame();
}

void EmuDisplay::clearFrame()
{
    m_clearPending = true;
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
