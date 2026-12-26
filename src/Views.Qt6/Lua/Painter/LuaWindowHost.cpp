/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/LuaWindowHost.hpp"

#include <QCloseEvent>
#include <QColor>
#include <QMargins>
#include <QPoint>
#include <QRect>
#include <QQuickItem>

#include <EmuDisplay.hpp>

LuaWindowHost::LuaWindowHost(QWindow *transientParent, bool minimizable, bool maximizable)
    : m_display(new EmuDisplay(contentItem())), m_maximizable(maximizable)
{
    Qt::WindowFlags flags = Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                            Qt::WindowCloseButtonHint;
    if (minimizable) flags |= Qt::WindowMinimizeButtonHint;
    if (maximizable) flags |= Qt::WindowMaximizeButtonHint;
    setFlags(flags);

    //
    setTransientParent(transientParent);
    setColor(QColorConstants::Black);

    m_display->setShowEmu(false);
    m_display->setFocus(true);

    // Add the window; bind its size to the window's size
    QQuickItem *content = contentItem();
    m_display->setPosition({0.0f, 0.0f});
    m_display->setSize(content->size());
    connect(content, &QQuickItem::widthChanged, m_display, [this, content] { m_display->setWidth(content->width()); });
    connect(
        content, &QQuickItem::heightChanged, m_display, [this, content] { m_display->setHeight(content->height()); });

    // scripts see the window's own size, as its content only follows once a resize event arrives
    const auto updateArea = [this] { m_display->resizeArea(width(), height()); };
    connect(this, &QWindow::widthChanged, m_display, updateArea);
    connect(this, &QWindow::heightChanged, m_display, updateArea);
}

void LuaWindowHost::setClientSize(QSize size)
{
    if (!m_maximizable)
    {
        setMinimumSize(size);
        setMaximumSize(size);
    }
    resize(size);
}

void LuaWindowHost::placeBeside(std::string_view side)
{
    QWindow *parent = transientParent();
    if (!parent) return;

    const QRect main = parent->frameGeometry();
    // this window's frame isn't known until it is shown; assume the same decorations as the main window
    const QSize frame = size().grownBy(parent->frameMargins());
    QPoint position = main.topLeft();
    if (side == "right")
        position.setX(main.x() + main.width());
    else if (side == "left")
        position.setX(main.x() - frame.width());
    else if (side == "bottom")
        position.setY(main.y() + main.height());
    else if (side == "top")
        position.setY(main.y() - frame.height());
    setFramePosition(position);
}

void LuaWindowHost::closeEvent(QCloseEvent *event)
{
    // QQuickWindow's handler only emits the QML closing() signal, which nothing listens to here
    event->ignore();
    if (m_closable) closeRequested();
}
