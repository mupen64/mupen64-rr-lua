/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>

#include <cstdint>
#include <memory>
#include <qqmlintegration.h>

#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

#include "EmuContext.hpp"
#include "VideoSource.hpp"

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

    void setContext(EmuContext *context);

    // Graphics updates
    // ============================================

    /**
     * @brief Resizes the render area.
     *
     * @param width The requested width.
     * @param height The requested height.
     */
    Q_INVOKABLE void resizeArea(uint32_t width, uint32_t height);

  signals:

    // Properties
    // ============================================
    void contextChanged();

  private:
    friend class EmuDisplayRenderer;
    void visibleChangedImpl();
    void windowChangedImpl(QQuickWindow *window);
    void launchedChangedImpl(bool launched);
    /** Called on the GUI thread after each frame of the window is shown. */
    void frameSwappedImpl();
    void clearFrame();

    QCanvasPainterItem *m_painterItem;
    QPointer<EmuContext> m_context;
    QMetaObject::Connection m_frameSwappedConnection;

    // Picked up by the renderer in synchronizeData() when a clear is pending: call clearFrame() after changing it.
    std::shared_ptr<VideoSource> m_videoSource;
    // Set by clearFrame(); the renderer drops its frame, picks up m_videoSource and resets this in synchronizeData().
    bool m_clearPending{false};
};
