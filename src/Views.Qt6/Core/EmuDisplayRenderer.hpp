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

class EmuDisplayRenderer : public QCanvasPainterItemRenderer {
public:
    EmuDisplayRenderer();
    virtual ~EmuDisplayRenderer();
protected:
    virtual void synchronizeData(QCanvasPainterItem *item) override;
    virtual void paint(QCanvasPainter *painter) override;
private:
    QImage m_emuFrame;
};
