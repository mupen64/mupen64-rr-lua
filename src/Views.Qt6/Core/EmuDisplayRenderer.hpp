/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <QImage>

#include <cstdint>
#include <memory>
#include <optional>

#include <QtCanvasPainter/QCanvasPainterItem>
#include <QtCanvasPainter/QCanvasPainterItemRenderer>

class VideoSource;

/** Renderer underlying EmuDisplay; handles both game rendering and painting. */
class EmuDisplayRenderer : public QCanvasPainterItemRenderer
{
  public:
    EmuDisplayRenderer();
    virtual ~EmuDisplayRenderer();

  protected:
    virtual void synchronizeData(QCanvasPainterItem *item) override;
    virtual void paint(QCanvasPainter *painter) override;

  private:
    // Only touched on the render thread.
    std::shared_ptr<VideoSource> m_videoSource;
    QImage m_emuFrame;
    std::optional<uint64_t> m_lastSequence;
    bool m_frameLoop{false};
};
