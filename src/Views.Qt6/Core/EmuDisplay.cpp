/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "EmuDisplay.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>

#include <QDebug>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QString>
#include <QWheelEvent>
#include <QSGImageNode>
#include <qsgnode.h>

#include "EmuDisplayRenderer.hpp"

// TODO(lua-windowing): temporary, for testing input delivery. Silence with
// QT_LOGGING_RULES="mupen.display.input=false".
Q_STATIC_LOGGING_CATEGORY(lcDisplayInput, "mupen.display.input")

namespace
{

// TODO(lua-windowing): temporary, for testing input delivery.
template <class T> QString describeOptional(const std::optional<T> &value)
{
    if (!value) return QStringLiteral("nil");
    if constexpr (std::is_same_v<T, std::string>)
        return QString::fromStdString(*value);
    else if constexpr (std::is_same_v<T, bool>)
        return *value ? QStringLiteral("true") : QStringLiteral("false");
    else
        return QString::number(*value, 16);
}

QString describe(const LuaKeyEventArgs &args)
{
    return QStringLiteral("keycode2=%1 pressed=%2 text=%3 repeat=%4 ctrl=%5 alt=%6 shift=%7 meta=%8")
        .arg(describeOptional(args.keycode2), describeOptional(args.pressed), describeOptional(args.text))
        .arg(args.repeat)
        .arg(args.ctrl)
        .arg(args.alt)
        .arg(args.shift)
        .arg(args.meta);
}

QString describe(const LuaMouseEventArgs &args)
{
    return QStringLiteral("x=%1 y=%2 button=%3 pressed=%4 double=%5 triple=%6 x_wheel=%7 y_wheel=%8 ctrl=%9 alt=%10 "
                          "shift=%11 meta=%12")
        .arg(args.x)
        .arg(args.y)
        .arg(describeOptional(args.button), describeOptional(args.pressed), describeOptional(args.double_click),
            describeOptional(args.triple_click))
        .arg(args.x_wheel ? QString::number(*args.x_wheel) : QStringLiteral("nil"),
            args.y_wheel ? QString::number(*args.y_wheel) : QStringLiteral("nil"))
        .arg(args.ctrl)
        .arg(args.alt)
        .arg(args.shift)
        .arg(args.meta);
}

} // namespace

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

    // receive input: the buttons and wheel reported to Lua, hover for the mouse position, and keys while focused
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
    if (launched) forceActiveFocus(Qt::OtherFocusReason);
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
        // a hidden item gets no more hover or mouse events, and the cursor has no edge to have left through
        setMousePosition({-1, -1});
    }
}

// Input hooks
// ============================================

void EmuDisplay::emitKeyInput(const QKeyEvent &event)
{
    if (const auto args = InputConversion::keyEventArgs(event))
    {
        qCDebug(lcDisplayInput).noquote() << "  -> keyInput" << describe(*args);
        keyInput(*args);
    }
    if (const auto args = InputConversion::textEventArgs(event))
    {
        qCDebug(lcDisplayInput).noquote() << "  -> keyInput" << describe(*args);
        keyInput(*args);
    }
}

void EmuDisplay::emitMouseInput(const std::optional<LuaMouseEventArgs> &args)
{
    if (!args) return;
    qCDebug(lcDisplayInput).noquote() << "  -> mouseInput" << describe(*args);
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
    qCDebug(lcDisplayInput).nospace() << "keyPress key=" << Qt::Key(event->key()) << " text=" << event->text()
                                      << " modifiers=" << event->modifiers() << " scan=" << Qt::hex
                                      << event->nativeScanCode() << " vk=" << event->nativeVirtualKey() << Qt::dec
                                      << " repeat=" << event->isAutoRepeat() << " t=" << event->timestamp();
    emitKeyInput(*event);
    event->accept();
}

void EmuDisplay::keyReleaseEvent(QKeyEvent *event)
{
    qCDebug(lcDisplayInput).nospace() << "keyRelease key=" << Qt::Key(event->key()) << " text=" << event->text()
                                      << " modifiers=" << event->modifiers() << " scan=" << Qt::hex
                                      << event->nativeScanCode() << " vk=" << event->nativeVirtualKey() << Qt::dec
                                      << " repeat=" << event->isAutoRepeat() << " t=" << event->timestamp();
    emitKeyInput(*event);
    event->accept();
}

void EmuDisplay::mousePressEvent(QMouseEvent *event)
{
    qCDebug(lcDisplayInput).nospace() << "mousePress pos=" << event->position() << " button=" << event->button()
                                      << " buttons=" << event->buttons() << " modifiers=" << event->modifiers()
                                      << " t=" << event->timestamp();
    forceActiveFocus(Qt::MouseFocusReason);
    setMousePosition(event->position());
    emitMouseInput(m_clickTracker.convert(*event));
    // accepting the press grabs the mouse, so that mouseMoveEvent keeps tracking it until the release, which is
    // delivered here too, even outside the display
    event->accept();
}

void EmuDisplay::mouseMoveEvent(QMouseEvent *event)
{
    // only delivered while a button is held (during the grab), when hover events stop; tracks the mouse position
    qCDebug(lcDisplayInput).nospace() << "mouseMove pos=" << event->position() << " buttons=" << event->buttons()
                                      << " t=" << event->timestamp();
    setMousePosition(event->position());
    event->accept();
}

void EmuDisplay::mouseReleaseEvent(QMouseEvent *event)
{
    qCDebug(lcDisplayInput).nospace() << "mouseRelease pos=" << event->position() << " button=" << event->button()
                                      << " buttons=" << event->buttons() << " modifiers=" << event->modifiers()
                                      << " t=" << event->timestamp();
    // a drag released outside the display keeps its real position there, until the cursor returns
    setMousePosition(event->position());
    emitMouseInput(m_clickTracker.convert(*event));
    event->accept();
}

void EmuDisplay::wheelEvent(QWheelEvent *event)
{
    qCDebug(lcDisplayInput).nospace() << "wheel pos=" << event->position() << " angleDelta=" << event->angleDelta()
                                      << " pixelDelta=" << event->pixelDelta() << " phase=" << event->phase()
                                      << " inverted=" << event->inverted() << " modifiers=" << event->modifiers();
    setMousePosition(event->position());
    emitMouseInput(InputConversion::wheelEventArgs(*event));
    event->accept();
}

void EmuDisplay::hoverEnterEvent(QHoverEvent *event)
{
    // the entry point arrives here rather than as a hover move
    setMousePosition(event->position());
    QQuickItem::hoverEnterEvent(event);
}

void EmuDisplay::hoverMoveEvent(QHoverEvent *event)
{
    // tracks the mouse position, as QCursor::pos() is unreliable on Wayland
    setMousePosition(event->position());
    // qCDebug(lcDisplayInput).nospace() << "hoverMove pos=" << event->position();
    QQuickItem::hoverMoveEvent(event);
}

void EmuDisplay::hoverLeaveEvent(QHoverEvent *event)
{
    // Also sent when the cursor leaves the window. Qt often reports the last position inside the display here, so place
    // the cursor just beyond the nearest edge instead, so that hover effects end. The far edges use width + 1 and
    // height + 1, as hit tests (such as UGUI's) often include the far edge of a rectangle.
    QPointF position = event->position();
    if (contains(position))
    {
        const qreal to_left = position.x();
        const qreal to_right = width() - position.x();
        const qreal to_top = position.y();
        const qreal to_bottom = height() - position.y();
        const qreal nearest = std::min({to_left, to_right, to_top, to_bottom});
        if (nearest == to_left)
            position.setX(-1);
        else if (nearest == to_right)
            position.setX(width() + 1);
        else if (nearest == to_top)
            position.setY(-1);
        else
            position.setY(height() + 1);
    }
    // TODO(lua-windowing): temporary, for testing input delivery.
    qCDebug(lcDisplayInput).nospace() << "hoverLeave pos=" << event->position() << " -> mousePosition " << position;
    setMousePosition(position);
    QQuickItem::hoverLeaveEvent(event);
}
