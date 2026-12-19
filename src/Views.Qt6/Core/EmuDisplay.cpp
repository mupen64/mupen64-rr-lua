/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplay.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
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

    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setAcceptHoverEvents(true);
    setFocusPolicy(Qt::StrongFocus);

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
    m_frameLoop = m_context && m_context->isLaunched();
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
    int qtWidth = static_cast<int>(std::min<uint32_t>(width, std::numeric_limits<int>::max()));
    int qtHeight = static_cast<int>(std::min<uint32_t>(height, std::numeric_limits<int>::max()));
    setArea(QSize(qtWidth, qtHeight));
}

void EmuDisplay::setArea(QSize size)
{
    setImplicitSize(size.width(), size.height());
    if (m_areaSize == size) return;
    m_areaSize = size;
    areaSizeChanged();
}

void EmuDisplay::setShowEmu(bool showEmu)
{
    if (showEmu == m_showEmu) return;
    m_showEmu = showEmu;
    clearFrame();
    showEmuChanged();
}

PaintLayerId EmuDisplay::addPaintLayer()
{
    const PaintLayerId id = m_nextPaintLayerId++;
    m_paintLayers.push_back({.id = id, .buffer = std::make_unique<PaintCommandBuffer>()});
    // an empty layer draws nothing, so the renderer can pick it up with the next drawing
    return id;
}

void EmuDisplay::removePaintLayer(PaintLayerId id)
{
    std::erase_if(m_paintLayers, [id](const PaintLayer &layer) { return layer.id == id; });
    m_paintLayersChanged = true;
    m_painterItem->update();
}

PaintCommandBuffer &EmuDisplay::beginPaint(PaintLayerId id)
{
    // the renderer may have handed back its old buffer, or the last one may never have been picked up
    PaintCommandBuffer &buffer = *paintLayer(id).buffer;
    buffer.reset();
    return buffer;
}

void EmuDisplay::endPaint(PaintLayerId id)
{
    paintLayer(id).pending = true;
    m_paintLayersChanged = true;
    // not covered by the frame loop while no ROM is running
    m_painterItem->update();
}

EmuDisplay::PaintLayer &EmuDisplay::paintLayer(PaintLayerId id)
{
    auto it = std::ranges::find(m_paintLayers, id, &PaintLayer::id);
    Q_ASSERT(it != m_paintLayers.end());
    return *it;
}

PaintImageId EmuDisplay::createImage(QSize size)
{
    const PaintImageId id = m_imageQueue.create(size);
    m_painterItem->update();
    return id;
}

PaintImageId EmuDisplay::uploadImage(QImage image)
{
    const PaintImageId id = m_imageQueue.upload(std::move(image));
    m_painterItem->update();
    return id;
}

PaintCommandBuffer &EmuDisplay::beginImagePaint(PaintImageId id)
{
    return m_imageQueue.beginPaint(id);
}

void EmuDisplay::endImagePaint()
{
    m_imageQueue.endPaint();
    m_painterItem->update();
}

void EmuDisplay::discardImagePaint()
{
    m_imageQueue.discardPaint();
}

void EmuDisplay::destroyImage(PaintImageId id)
{
    // the buffers may hold drawings not yet handed over, or one being recorded
    const bool drawn =
        std::ranges::any_of(m_paintLayers, [id](const PaintLayer &layer) { return layer.buffer->drawsImage(id); });
    m_imageQueue.destroy(id, drawn);
    m_painterItem->update();
}

void EmuDisplay::launchedChangedImpl(bool launched)
{
    m_frameLoop = launched;
    // also starts the frame loop, which the renderer keeps going while m_frameLoop is set
    clearFrame();
    if (launched) forceActiveFocus(Qt::OtherFocusReason);
}

void EmuDisplay::frameRenderedImpl()
{
    if (m_context) m_context->notifyDisplayFrame();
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
        setArea(QSize(0, 0));
        setMousePosition({-1, -1});
        m_clickTracker.reset();
    }
}

// Input hooks
// ============================================

void EmuDisplay::emitKeyInput(const QKeyEvent &event)
{
    if (const auto args = InputConversion::keyEventArgs(event))
    {
        keyInput(*args);
        if (args->keycode2)
        {
            // track key presses
            if (event.type() == QEvent::KeyPress)
                m_pressedKeys.insert(args->keycode2.value());
            else
                m_pressedKeys.erase(args->keycode2.value());
        }
    }
    if (const auto args = InputConversion::textEventArgs(event))
    {
        keyInput(*args);
    }
}

void EmuDisplay::emitMouseInput(const std::optional<LuaMouseEventArgs> &args)
{
    if (!args) return;
    mouseInput(*args);
}

void EmuDisplay::setMousePosition(QPointF position)
{
    if (m_mousePosition == position) return;
    m_mousePosition = position;
    mousePositionChanged();
}

void EmuDisplay::keyPressEvent(QKeyEvent *event)
{
    emitKeyInput(*event);
    event->accept();
}

void EmuDisplay::keyReleaseEvent(QKeyEvent *event)
{
    emitKeyInput(*event);
    event->accept();
}

void EmuDisplay::mousePressEvent(QMouseEvent *event)
{
    forceActiveFocus(Qt::MouseFocusReason);
    setMousePosition(event->position());
    emitMouseInput(m_clickTracker.convert(*event));
    // accepting grabs the mouse, so moves and the release arrive even outside the display
    event->accept();
}

void EmuDisplay::mouseMoveEvent(QMouseEvent *event)
{
    // only delivered during a grab
    setMousePosition(event->position());
    event->accept();
}

void EmuDisplay::mouseReleaseEvent(QMouseEvent *event)
{
    setMousePosition(event->position());
    emitMouseInput(m_clickTracker.convert(*event));
    event->accept();
}

void EmuDisplay::wheelEvent(QWheelEvent *event)
{
    setMousePosition(event->position());
    emitMouseInput(InputConversion::wheelEventArgs(*event));

    // set the last wheel direction
    int deltaY = event->angleDelta().y();
    if (deltaY != 0) m_lastWheelDir = (deltaY > 0) ? 1 : -1;

    event->accept();
}

void EmuDisplay::hoverEnterEvent(QHoverEvent *event)
{
    setMousePosition(event->position());
    QQuickItem::hoverEnterEvent(event);
}

void EmuDisplay::hoverMoveEvent(QHoverEvent *event)
{
    setMousePosition(event->position());
    QQuickItem::hoverMoveEvent(event);
}

void EmuDisplay::hoverLeaveEvent(QHoverEvent *event)
{
    // move the position just past the nearest edge; +1 on the far edges, as hit tests often include them
    QPointF position = event->position();
    if (contains(position))
    {
        const qreal toLeft = position.x();
        const qreal toRight = width() - position.x();
        const qreal toTop = position.y();
        const qreal toBottom = height() - position.y();
        const qreal nearest = std::min({toLeft, toRight, toTop, toBottom});
        if (nearest == toLeft)
            position.setX(-1);
        else if (nearest == toRight)
            position.setX(width() + 1);
        else if (nearest == toTop)
            position.setY(-1);
        else
            position.setY(height() + 1);
    }
    setMousePosition(position);
    QQuickItem::hoverLeaveEvent(event);
}
