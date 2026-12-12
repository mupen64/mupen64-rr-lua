/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QObject>
#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <qqmlintegration.h>

#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include "EmuContext.hpp"

class EmuDisplay;

class EmuDisplayPainter : public QCanvasPainterItem
{
  public:
    explicit EmuDisplayPainter(EmuDisplay *display);

    EmuDisplay *display() const { return m_display; }

  protected:
    virtual QCanvasPainterItemRenderer *createItemRenderer() const;

  private:
    EmuDisplay *m_display;
};

class EmuDisplay : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(EmuContext *context READ context WRITE setContext NOTIFY contextChanged)
  public:
    // Inherited stuff
    // ============================================

    EmuDisplay(QQuickItem *parent = nullptr);
    virtual ~EmuDisplay() {}

    // Properties
    // ============================================

    EmuContext *context() const { return m_context; }

    void setContext(EmuContext *context)
    {
        if (m_context == context) return;
        m_context = context;
        contextChanged();
    }

    // Graphics updates
    // ============================================

    /**
     * @brief Preemptively resizes the video buffer in preparation to receive data.
     *
     * @param width The request
     * @param height
     */
    Q_INVOKABLE void reserveSize(uint32_t width, uint32_t height);

    /**
     * @brief Reads the current context's video buffer into the internal buffer.
     */
    Q_INVOKABLE void readPixels();

  signals:

    // Properties
    // ============================================
    void contextChanged();

  private:
    friend class EmuDisplayRenderer;
    void visibleChangedImpl();

    QCanvasPainterItem* m_painterItem;
    QPointer<EmuContext> m_context;
    QImage m_emuFrame;
};
