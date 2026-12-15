/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "PaintCommandBuffer.hpp"
#include "NineSlice.hpp"
#include "PaintImageStore.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <QFontMetricsF>

#include <QFontMetricsF>

namespace
{
template <class... Ts> struct Overloaded : Ts...
{
    using Ts::operator()...;
};

/** Font size in canvas units, which are device-independent pixels at 96 DPI. */
double fontPixelSize(const QFont &font)
{
    return font.pixelSize() > 0 ? font.pixelSize() : font.pointSizeF() * 96.0 / 72.0;
}
} // namespace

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
    m_stateStack.clear();
    m_stateStack.push_back({.transform = QTransform(), .alpha = 1.0, .clip = std::nullopt});
}

void PaintCommandBuffer::replay(
    QCanvasPainter *painter, QSizeF targetSize, const QTransform &base, const PaintImageStore *images) const
{
    // clips are applied in device space (under base); QCanvasPainter's save()/restore() is avoided as it breaks
    // clipping
    std::optional<QRectF> clip;
    bool clippedOut = false;
    const auto applyClip = [&] {
        painter->setTransform(base);
        clippedOut = clip && clip->isEmpty();
        // an empty clip rect would disable clipping instead, so those draws are skipped above
        if (clip && !clippedOut)
            painter->setClipRect(*clip);
        else
            painter->resetClipping();
    };
    const auto applyStyle = [&](const PaintStyle &style, bool stroke) {
        std::visit(
            [&](const auto &value) {
                if (stroke)
                    painter->setStrokeStyle(value);
                else
                    painter->setFillStyle(value);
            },
            style);
    };

    painter->setGlobalAlpha(1.0);
    applyClip();

    for (const Command &command : m_commands)
    {
        std::visit(Overloaded{
                       [&](const CmdClear &cmd) {
                           // ignores the clip, like Windows
                           const QRectF bounds(QPointF(0, 0), targetSize);
                           painter->setTransform(base);
                           painter->resetClipping();
                           painter->setGlobalAlpha(1.0);
                           painter->clearRect(bounds);
                           if (cmd.color.alpha() > 0)
                           {
                               painter->setFillStyle(cmd.color);
                               painter->fillRect(bounds);
                           }
                           applyClip();
                       },
                       [&](const CmdSetClip &cmd) {
                           clip = cmd.rect;
                           applyClip();
                       },
                       [&](const CmdFill &cmd) {
                           if (clippedOut) return;

                           // the transform must be set first so gradients are positioned in local coordinates
                           const QTransform transform = cmd.transform * base;
                           painter->setTransform(transform);
                           painter->setGlobalAlpha(cmd.alpha);
                           applyStyle(cmd.style, false);

                           // draw path (if there is a path)
                           if (cmd.pathCount > 0)
                           {
                               painter->beginPath();
                               painter->addPath(m_path, cmd.pathStart, cmd.pathCount);
                               painter->fill();
                           }

                           // draw text runs (if there are text runs)
                           for (size_t i = cmd.textStart; i < cmd.textStart + cmd.textCount; ++i)
                               replayText(painter, m_textRuns[i], transform);
                       },
                       [&](const CmdStroke &cmd) {
                           if (clippedOut) return;
                           painter->setTransform(cmd.transform * base);
                           painter->setGlobalAlpha(cmd.alpha);
                           applyStyle(cmd.style, true);
                           painter->setLineWidth(cmd.params.width);
                           painter->setLineCap(cmd.params.lineCap);
                           painter->setLineJoin(cmd.params.lineJoin);
                           painter->setMiterLimit(cmd.params.miterLimit);

                           // draw path (there will always be a path)
                           painter->beginPath();
                           painter->addPath(m_path, cmd.pathStart, cmd.pathCount);
                           painter->stroke();
                       },
                       [&](const CmdImage &cmd) {
                           if (clippedOut || !images) return;

                           // pull image from store
                           std::optional<QCanvasImage> image = images->image(painter, cmd.image,
                               cmd.nearest ? QCanvasPainter::ImageFlag::Nearest : QCanvasPainter::ImageFlags());
                           if (!image) return;

                           // apply image options
                           image->setTintColor(cmd.tint);
                           const QTransform transform = cmd.transform * base;
                           painter->setTransform(transform);
                           painter->setGlobalAlpha(cmd.alpha);

                           if (cmd.center)
                           {
                               // draw ninesliced image
                               const NineSlice::SliceList slices = NineSlice::compute(
                                   cmd.source, *cmd.center, cmd.destination, cmd.transform, transform);
                               for (const NineSlice::Slice &slice : slices.view())
                                   painter->drawImage(*image, slice.source, slice.destination);
                           }
                           else
                           {
                               // draw regular image
                               painter->drawImage(*image, cmd.source, cmd.destination);
                           }
                       },
                   },
            command);
    }

    // leave the painter as we found it
    clip.reset();
    applyClip();
    painter->resetTransform();
    painter->setGlobalAlpha(1.0);
}

void PaintCommandBuffer::collectImages(std::vector<PaintImageId> &ids) const
{
    for (const Command &command : m_commands)
        if (const auto *cmd = std::get_if<CmdImage>(&command)) ids.push_back(cmd->image);
}

bool PaintCommandBuffer::drawsImage(PaintImageId id) const
{
    return std::ranges::any_of(m_commands, [id](const Command &command) {
        const auto *cmd = std::get_if<CmdImage>(&command);
        return cmd && cmd->image == id;
    });
}

void PaintCommandBuffer::replayText(QCanvasPainter *painter, const TextRun &run, const QTransform &transform)
{
    using enum QCanvasPainter::TextAlign;
    using enum QCanvasPainter::TextBaseline;

    const auto &params = run.params;
    const QRectF &rect = run.rect;
    if (run.text.isEmpty() || !(rect.width() > 0) || !(rect.height() > 0)) return;

    painter->setFont(params.font);
    painter->setTextAntialias(params.antialias ? 1.0 : 0.0);

    // setTextLineHeight() adds to the natural line height in pixels; Lua gives a multiple of the font size.
    // the canvas rounds the natural line height up to whole pixels
    double lineOffset = 0;
    if (params.lineHeight)
    {
        const double natural = std::ceil(QFontMetricsF(params.font).lineSpacing());
        lineOffset = (*params.lineHeight * fontPixelSize(params.font)) - natural;
    }
    painter->setTextLineHeight(lineOffset);

    if (!params.fit)
    {
        painter->setTextAlign(params.align);
        painter->setTextBaseline(params.baseline);
        painter->setTextWrapMode(params.wrap);
        painter->fillText(run.text, rect);
        return;
    }

    // like Windows: lay out unconstrained, scale down uniformly to fit, then align the scaled box
    painter->setTextAlign(Left);
    painter->setTextBaseline(Top);
    painter->setTextWrapMode(QCanvasPainter::WrapMode::NoWrap);
    const QRectF bounds = painter->textBoundingBox(run.text, 0, 0);

    // Compute necessary scale
    double scale = 1.0;
    if (bounds.width() > 0) scale = std::min(scale, rect.width() / bounds.width());
    if (bounds.height() > 0) scale = std::min(scale, rect.height() / bounds.height());

    // determine text position inside scaled box
    const double slackX = rect.width() - bounds.width() * scale;
    const double slackY = rect.height() - bounds.height() * scale;
    double x = rect.left();
    double y = rect.top();
    if (params.align == Center)
        x += slackX / 2;
    else if (params.align == Right)
        x += slackX;
    if (params.baseline == Middle)
        y += slackY / 2;
    else if (params.baseline == Bottom)
        y += slackY;

    // use the new transform to render the text, then restore
    QTransform fitted = transform;
    fitted.translate(x, y);
    fitted.scale(scale, scale);
    painter->setTransform(fitted);
    painter->fillText(run.text, -bounds.x(), -bounds.y());
    painter->setTransform(transform);
}

// UTILITY OPERATIONS
// ===================================

void PaintCommandBuffer::newScope()
{
    // the clip reset belongs to the previous scope, so it survives discardScope()
    if (m_stateStack.back().clip) m_commands.emplace_back(CmdSetClip{.rect = std::nullopt});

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
    constexpr double twoPi = 2 * std::numbers::pi;
    constexpr double epsilon = 1e-6;

    if (radius == 0) return;
    const double delta = endAngle - startAngle;
    if (std::abs(delta) < epsilon) return;

    double sweep = std::fmod(delta, twoPi);
    if (std::abs(sweep) < epsilon)
        sweep = ccw ? -twoPi : twoPi;
    else if (ccw && sweep > 0)
        sweep -= twoPi;
    else if (!ccw && sweep < 0)
        sweep += twoPi;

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
    m_stateStack.push_back(m_stateStack.back());
}

bool PaintCommandBuffer::restore()
{
    // the bottom entry is the base state, not a save()
    if (m_stateStack.size() <= 1) return false;

    const auto oldClip = m_stateStack.back().clip;
    m_stateStack.pop_back();
    const auto &newClip = m_stateStack.back().clip;

    if (newClip != oldClip) m_commands.emplace_back(CmdSetClip{.rect = newClip});
    return true;
}

QTransform PaintCommandBuffer::transform() const
{
    return m_stateStack.back().transform;
}

void PaintCommandBuffer::setTransform(const QTransform &txf)
{
    m_stateStack.back().transform = txf;
}

double PaintCommandBuffer::alpha() const
{
    return m_stateStack.back().alpha;
}

void PaintCommandBuffer::setAlpha(double alpha)
{
    m_stateStack.back().alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0, 1.0) : 1.0;
}

std::optional<QRectF> PaintCommandBuffer::clip() const
{
    return m_stateStack.back().clip;
}

void PaintCommandBuffer::addClip(QRectF rect)
{
    auto &state = m_stateStack.back();

    // like Windows: clip to the device-space bounding box, intersected with the current clip
    const QRectF device = state.transform.mapRect(rect.normalized());
    state.clip = state.clip ? state.clip->intersected(device) : device;

    m_commands.emplace_back(CmdSetClip{.rect = state.clip});
}

void PaintCommandBuffer::translate(QPointF offset)
{
    m_stateStack.back().transform.translate(offset.x(), offset.y());
}

void PaintCommandBuffer::rotate(double angle)
{
    m_stateStack.back().transform.rotateRadians(angle);
}

void PaintCommandBuffer::scale(QSizeF factor)
{
    m_stateStack.back().transform.scale(factor.width(), factor.height());
}

// RENDERING OPERATIONS
// ===================================

void PaintCommandBuffer::fill(const PaintStyle &style)
{
    const qsizetype pathCount = m_path.commandsSize() - m_pathStart;
    const size_t textCount = m_textRuns.size() - m_textStart;
    if (pathCount == 0 && textCount == 0) return;

    const auto &state = m_stateStack.back();
    m_commands.emplace_back(CmdFill{
        .transform = state.transform,
        .style = style,
        .alpha = state.alpha,
        .pathStart = m_pathStart,
        .pathCount = pathCount,
        .textStart = m_textStart,
        .textCount = textCount,
    });
}

void PaintCommandBuffer::stroke(const PaintStyle &style, const PaintStrokeParams &strokeParams)
{
    // text is never stroked
    const qsizetype pathCount = m_path.commandsSize() - m_pathStart;
    if (pathCount == 0) return;

    const auto &state = m_stateStack.back();
    m_commands.emplace_back(CmdStroke{
        .transform = state.transform,
        .style = style,
        .alpha = state.alpha,
        .params = strokeParams,
        .pathStart = m_pathStart,
        .pathCount = pathCount,
    });
}

void PaintCommandBuffer::text(QStringView text, const QRectF &rect, const PaintTextParams &textParams)
{
    // QCanvasPainter ignores '\n'; only U+2028 breaks lines
    QString converted = text.toString();
    converted.replace(QStringLiteral("\r\n"), QChar(QChar::LineSeparator));
    converted.replace(QChar('\r'), QChar(QChar::LineSeparator));
    converted.replace(QChar('\n'), QChar(QChar::LineSeparator));

    m_textRuns.push_back({.text = std::move(converted), .rect = rect, .params = textParams});
}

void PaintCommandBuffer::image(PaintImageId id, const QRectF &destination, const PaintImageParams &imageParams)
{
    if (id == 0) return;

    const double opacity = std::isfinite(imageParams.opacity) ? std::clamp(imageParams.opacity, 0.0, 1.0) : 1.0;
    const auto &state = m_stateStack.back();
    m_commands.emplace_back(CmdImage{
        .transform = state.transform,
        .alpha = state.alpha * opacity,
        .image = id,
        .source = imageParams.source,
        .destination = destination,
        .center = imageParams.center,
        .tint = imageParams.tint,
        .nearest = imageParams.nearest,
    });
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
