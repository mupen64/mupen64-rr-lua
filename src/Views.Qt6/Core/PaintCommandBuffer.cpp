/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "PaintCommandBuffer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

PaintCommandBuffer::PaintCommandBuffer()
{
    reset();
}

void PaintCommandBuffer::reset()
{
    m_commands.clear();
    m_path.clear();
    m_textRuns.clear();
    m_pathStart = 0;
    m_textStart = 0;
    m_scopeCommandStart = 0;
    m_scopeTextStart = 0;
    m_scopePathStart = 0;

    resetStack();
}

void PaintCommandBuffer::resetStack()
{
    m_stateStack = {};
    m_stateStack.push({.transform = QTransform(), .alpha = 1.0, .clip = std::nullopt});
}

// UTILITY OPERATIONS
// ===================================

void PaintCommandBuffer::newScope()
{
    // the clip reset belongs to the previous scope, so it survives discardScope()
    if (m_stateStack.top().clip) m_commands.emplace_back(CmdSetClip{.rect = std::nullopt});

    resetStack();
    beginPath();

    m_scopeCommandStart = m_commands.size();
    m_scopeTextStart = m_textRuns.size();
    m_scopePathStart = m_path.commandsSize();
}

void PaintCommandBuffer::discardScope()
{
    m_commands.erase(m_commands.begin() + m_scopeCommandStart, m_commands.end());
    m_textRuns.erase(m_textRuns.begin() + m_scopeTextStart, m_textRuns.end());

    // QCanvasPath can't be truncated in place; copying the prefix is fine since this only runs on errors
    if (m_path.commandsSize() > m_scopePathStart) m_path = m_path.sliced(0, m_scopePathStart);

    resetStack();
    beginPath();
}

void PaintCommandBuffer::clearColor(QColor color)
{
    m_commands.emplace_back(CmdClear{.color = color});
}

// PATH DRAWING OPERATIONS
// ===================================

void PaintCommandBuffer::beginPath()
{
    m_pathStart = m_path.commandsSize();
    m_textStart = m_textRuns.size();
}

void PaintCommandBuffer::moveTo(QPointF point)
{
    m_path.moveTo(point);
}

void PaintCommandBuffer::lineTo(QPointF point)
{
    m_path.lineTo(point);
}

void PaintCommandBuffer::cubicTo(QPointF c1, QPointF c2, QPointF point)
{
    m_path.bezierCurveTo(c1, c2, point);
}

void PaintCommandBuffer::quadraticTo(QPointF c1, QPointF point)
{
    m_path.quadraticCurveTo(c1, point);
}

void PaintCommandBuffer::arc(QPointF center, double radius, double startAngle, double endAngle, bool ccw)
{
    // normalize the sweep like Windows: zero adds nothing, multiples of 2pi make a full turn, otherwise wrap into
    // (0, 2pi) in the requested direction
    constexpr double two_pi = 2 * std::numbers::pi;
    constexpr double epsilon = 1e-6;

    if (radius == 0) return;
    const double delta = endAngle - startAngle;
    if (std::abs(delta) < epsilon) return;

    double sweep = std::fmod(delta, two_pi);
    if (std::abs(sweep) < epsilon)
        sweep = ccw ? -two_pi : two_pi;
    else if (ccw && sweep > 0)
        sweep -= two_pi;
    else if (!ccw && sweep < 0)
        sweep += two_pi;

    m_path.arc(center, radius, startAngle, startAngle + sweep,
        ccw ? QCanvasPainter::PathWinding::CounterClockWise : QCanvasPainter::PathWinding::ClockWise,
        QCanvasPainter::PathConnection::Connected);
}

void PaintCommandBuffer::closePath()
{
    m_path.closePath();
}

// DRAWING STATE STACK
// ===================================

void PaintCommandBuffer::save()
{
    m_stateStack.push(m_stateStack.top());
}

bool PaintCommandBuffer::restore()
{
    // the bottom entry is the base state, not a save()
    if (m_stateStack.size() <= 1) return false;

    const auto old_clip = m_stateStack.top().clip;
    m_stateStack.pop();
    const auto &new_clip = m_stateStack.top().clip;

    if (new_clip != old_clip) m_commands.emplace_back(CmdSetClip{.rect = new_clip});
    return true;
}

QTransform PaintCommandBuffer::transform() const
{
    return m_stateStack.top().transform;
}

void PaintCommandBuffer::setTransform(const QTransform &txf)
{
    m_stateStack.top().transform = txf;
}

double PaintCommandBuffer::alpha() const
{
    return m_stateStack.top().alpha;
}

void PaintCommandBuffer::setAlpha(double alpha)
{
    m_stateStack.top().alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0, 1.0) : 1.0;
}

std::optional<QRectF> PaintCommandBuffer::clip() const
{
    return m_stateStack.top().clip;
}

void PaintCommandBuffer::addClip(QRectF rect)
{
    auto &state = m_stateStack.top();

    // like Windows: clip to the device-space bounding box, intersected with the current clip
    const QRectF device = state.transform.mapRect(rect.normalized());
    state.clip = state.clip ? state.clip->intersected(device) : device;

    m_commands.emplace_back(CmdSetClip{.rect = state.clip});
}

void PaintCommandBuffer::translate(QPointF offset)
{
    m_stateStack.top().transform.translate(offset.x(), offset.y());
}

void PaintCommandBuffer::rotate(double angle)
{
    m_stateStack.top().transform.rotateRadians(angle);
}

void PaintCommandBuffer::scale(QSizeF factor)
{
    m_stateStack.top().transform.scale(factor.width(), factor.height());
}

// RENDERING OPERATIONS
// ===================================

void PaintCommandBuffer::fill(const PaintStyle &style)
{
    const qsizetype path_count = m_path.commandsSize() - m_pathStart;
    const size_t text_count = m_textRuns.size() - m_textStart;
    if (path_count == 0 && text_count == 0) return;

    const auto &state = m_stateStack.top();
    m_commands.emplace_back(CmdFill{
        .transform = state.transform,
        .style = style,
        .alpha = state.alpha,
        .pathStart = m_pathStart,
        .pathCount = path_count,
        .textStart = m_textStart,
        .textCount = text_count,
    });
}

void PaintCommandBuffer::stroke(const PaintStyle &style, const PaintStrokeParams &strokeParams)
{
    // text is never stroked
    const qsizetype path_count = m_path.commandsSize() - m_pathStart;
    if (path_count == 0) return;

    const auto &state = m_stateStack.top();
    m_commands.emplace_back(CmdStroke{
        .transform = state.transform,
        .style = style,
        .alpha = state.alpha,
        .params = strokeParams,
        .pathStart = m_pathStart,
        .pathCount = path_count,
    });
}

void PaintCommandBuffer::text(QStringView text, const QRectF &rect, const PaintTextParams &textParams)
{
    m_textRuns.push_back({.text = text.toString(), .rect = rect, .params = textParams});
}

// COMPOSITE DRAWING OPERATIONS
// ===================================

void PaintCommandBuffer::rect(const QRectF &rect)
{
    m_path.rect(rect);
}

void PaintCommandBuffer::roundRect(const QRectF &rect, double radius)
{
    m_path.roundRect(rect, radius);
}

void PaintCommandBuffer::circle(const QRectF &rect)
{
    m_path.ellipse(rect);
}

void PaintCommandBuffer::line(QPointF start, QPointF end)
{
    m_path.moveTo(start);
    m_path.lineTo(end);
}

void PaintCommandBuffer::polyline(std::span<const QPointF> points)
{
    if (points.empty()) return;

    m_path.moveTo(points.front());
    for (const QPointF &point : points.subspan(1)) m_path.lineTo(point);
}

void PaintCommandBuffer::polygon(std::span<const QPointF> points)
{
    if (points.empty()) return;

    polyline(points);
    m_path.closePath();
}
