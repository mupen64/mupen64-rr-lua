/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/PaintTextLayout.hpp"

#include <algorithm>
#include <cmath>

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QTextLine>
#include <QTextOption>

#include "Painter/PaintCommandBuffer.hpp"

// Mirrors QCDistanceFieldGlyphCache::generateGlyphRuns() and QCTextLayout in Qt Canvas Painter 6.12, which lay out
// fillText(). Keep them in step when Qt changes.

namespace
{
using enum QCanvasPainter::TextAlign;
using enum QCanvasPainter::TextBaseline;

QTextOption::WrapMode toQtWrapMode(QCanvasPainter::WrapMode mode)
{
    switch (mode)
    {
    case QCanvasPainter::WrapMode::NoWrap:
        return QTextOption::NoWrap;
    case QCanvasPainter::WrapMode::Wrap:
        return QTextOption::WrapAtWordBoundaryOrAnywhere;
    case QCanvasPainter::WrapMode::WordWrap:
        return QTextOption::WordWrap;
    case QCanvasPainter::WrapMode::WrapAnywhere:
        return QTextOption::WrapAnywhere;
    }
    return QTextOption::NoWrap;
}

Qt::Alignment toQtAlignment(QCanvasPainter::TextAlign align)
{
    switch (align)
    {
    case Center:
        return Qt::AlignCenter;
    case Right:
        return Qt::AlignRight;
    default:
        return Qt::AlignLeft;
    }
}

/** @brief Font size in canvas units, which are device-independent pixels at 96 DPI. */
double fontPixelSize(const QFont &font)
{
    return font.pixelSize() > 0 ? font.pixelSize() : font.pointSizeF() * 96.0 / 72.0;
}
} // namespace

PaintTextLayout::PaintTextLayout(
    const QString &text, const PaintTextParams &params, std::optional<double> width, int maxLines)
    : m_align(params.align), m_baseline(params.baseline), m_unconstrained(!width)
{
    // an unconstrained layout matches fillText() at a point with no maximum width, as the fit option draws
    QTextOption option;
    option.setWrapMode(width ? toQtWrapMode(params.wrap) : QTextOption::NoWrap);
    option.setAlignment(width ? toQtAlignment(params.align) : Qt::AlignLeft);
    // the painter's default direction, which is never changed
    option.setTextDirection(QGuiApplication::layoutDirection());

    const QString converted = canvasText(text);
    // record the location of any "\r\n" line breaks
    for (qsizetype given = 0, canvas = 0; given < text.size(); ++given, ++canvas)
    {
        if (text[given] == u'\r' && given + 1 < text.size() && text[given + 1] == u'\n')
        {
            m_collapsedBreaks.push_back(canvas);
            ++given;
        }
    }

    m_layout.setTextOption(option);
    m_layout.setFont(params.font);
    m_layout.setText(converted);

    // the canvas truncates the leading when drawing, though not in textBoundingBox()
    const int leading = static_cast<int>(QFontMetricsF(params.font).leading());
    const double lineOffset = lineHeightOffset(params);
    double y = 0;

    // setup the actual text layout
    m_layout.beginLayout();
    while (true)
    {
        // if we reach maxLines, stop; the text is truncated if the last line doesn't reach its end
        if (maxLines > 0 && m_layout.lineCount() >= maxLines)
        {
            const QTextLine last = m_layout.lineAt(m_layout.lineCount() - 1);
            m_truncated = last.textStart() + last.textLength() < converted.size();
            break;
        }

        QTextLine line = m_layout.createLine();
        if (!line.isValid()) break;

        // position the next line
        line.setLineWidth(width.value_or(0));
        y += leading;
        line.setPosition(QPointF(0, y));
        y += line.height() + lineOffset;
    }
    m_layout.endLayout();
}

QString PaintTextLayout::canvasText(QStringView text)
{
    QString converted = text.toString();
    converted.replace(QStringLiteral("\r\n"), QChar(QChar::LineSeparator));
    converted.replace(QChar('\r'), QChar(QChar::LineSeparator));
    converted.replace(QChar('\n'), QChar(QChar::LineSeparator));
    return converted;
}

double PaintTextLayout::lineHeightOffset(const PaintTextParams &params)
{
    // the canvas adds this to the natural line height, which it rounds up to whole pixels; Lua gives a multiple of
    // the font size
    if (!params.lineHeight) return 0;
    const double natural = std::ceil(QFontMetricsF(params.font).lineSpacing());
    return (*params.lineHeight * fontPixelSize(params.font)) - natural;
}

QRectF PaintTextLayout::lineRect(int index) const
{
    // naturalTextRect() includes the alignment offset, which QTextLine::x() doesn't; the canvas lays lines out by
    // height(), which is rounded up to whole pixels
    const QTextLine line = m_layout.lineAt(index);
    const QRectF text = line.naturalTextRect();
    return QRectF(text.x(), line.y(), text.width(), line.height());
}

double PaintTextLayout::width() const
{
    double result = 0;
    for (int i = 0; i < m_layout.lineCount(); ++i) result = std::max(result, m_layout.lineAt(i).horizontalAdvance());
    return result;
}

double PaintTextLayout::height() const
{
    if (m_layout.lineCount() == 0) return 0;
    const QTextLine last = m_layout.lineAt(m_layout.lineCount() - 1);
    return last.y() + last.height();
}

double PaintTextLayout::baseline() const
{
    if (m_layout.lineCount() == 0) return 0;
    const QTextLine first = m_layout.lineAt(0);
    return first.y() + first.ascent();
}

double PaintTextLayout::verticalOffset(double boxHeight) const
{
    // the canvas aligns the bounding rect's height, which starts at the first line rather than the layout's top
    const double layoutHeight = m_layout.boundingRect().height();
    switch (m_baseline)
    {
    case Middle:
        return (boxHeight - layoutHeight) / 2;
    case Bottom:
        return boxHeight - layoutHeight;
    default:
        return 0;
    }
}

QTransform PaintTextLayout::fitTransform(const QRectF &rect) const
{
    Q_ASSERT(m_unconstrained);
    const QRectF bounds = m_layout.boundingRect();

    // scale down uniformly to fit
    double scale = 1.0;
    if (bounds.width() > 0) scale = std::min(scale, rect.width() / bounds.width());
    if (bounds.height() > 0) scale = std::min(scale, rect.height() / bounds.height());

    // align the scaled box to its boundary
    const double slackX = rect.width() - (bounds.width() * scale);
    const double slackY = rect.height() - (bounds.height() * scale);
    double x = rect.left();
    double y = rect.top();
    if (m_align == Center)
        x += slackX / 2;
    else if (m_align == Right)
        x += slackX;
    if (m_baseline == Middle)
        y += slackY / 2;
    else if (m_baseline == Bottom)
        y += slackY;

    QTransform transform;
    transform.translate(x, y);
    transform.scale(scale, scale);
    transform.translate(-bounds.x(), -bounds.y());
    return transform;
}

PaintTextLayout::Hit PaintTextLayout::hitTest(QPointF point) const
{
    Q_ASSERT(m_layout.lineCount() > 0);

    // the last line starting at or above the point, so gaps between lines belong to the line above
    int index = 0;
    while (index + 1 < m_layout.lineCount() && m_layout.lineAt(index + 1).y() <= point.y()) ++index;
    const QTextLine line = m_layout.lineAt(index);

    const QRectF text = lineRect(index);
    const bool inside = point.y() >= line.y() && point.y() < line.y() + line.height() && point.x() >= text.left() &&
                        point.x() < text.right();
    return {toGiven(line.xToCursor(point.x())), index, inside};
}

PaintTextLayout::Caret PaintTextLayout::caret(qsizetype position) const
{
    Q_ASSERT(m_layout.lineCount() > 0);

    // the end of the text belongs to the last line
    const int canvas = static_cast<int>(toCanvas(position));
    QTextLine line = m_layout.lineForTextPosition(canvas);
    if (!line.isValid()) line = m_layout.lineAt(m_layout.lineCount() - 1);
    return {QPointF(line.cursorToX(canvas), line.y()), line.lineNumber()};
}

qsizetype PaintTextLayout::toGiven(qsizetype position) const
{
    // each collapsed break before the position was two characters
    const auto before = std::ranges::lower_bound(m_collapsedBreaks, position) - m_collapsedBreaks.begin();
    return position + before;
}

qsizetype PaintTextLayout::toCanvas(qsizetype position) const
{
    // a collapsed break's "\r" is at its canvas position plus the collapsed breaks before it; a position after that
    // "\r", including between it and its "\n", loses one
    qsizetype result = position;
    for (size_t i = 0; i < m_collapsedBreaks.size(); ++i)
    {
        if (m_collapsedBreaks[i] + static_cast<qsizetype>(i) >= position) break;
        --result;
    }
    return result;
}
