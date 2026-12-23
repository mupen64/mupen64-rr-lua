/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <optional>
#include <vector>

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringView>
#include <QTextLayout>
#include <QTransform>

#include <QtCanvasPainter/QCanvasPainter>

struct PaintTextParams;

/**
 * @brief Lays out text the way `QCanvasPainter::fillText()` does, for measuring and hit testing without a canvas.
 * @note Coordinates are relative to the layout, before the vertical offset or fit transform that places it in a rect.
 * Positions are UTF-16 positions in the text as given, before `canvasText()` converts its line breaks.
 */
class PaintTextLayout
{
  public:
    /**
     * @brief Lays out the text.
     * @param text The text to lay out.
     * @param params The font and line height to lay it out with.
     * @param width The line width, or nullopt for one unwrapped, left-aligned line per paragraph.
     * @param maxLines The most lines to lay out; non-positive for no limit.
     */
    PaintTextLayout(const QString &text, const PaintTextParams &params, std::optional<double> width, int maxLines = 0);

    PaintTextLayout(const PaintTextLayout &) = delete;
    PaintTextLayout &operator=(const PaintTextLayout &) = delete;

    /** @brief The canvas line height adjustment for `params.lineHeight`. */
    static double lineHeightOffset(const PaintTextParams &params);
    /** @brief Converts line breaks to U+2028, the only one the canvas breaks lines at. */
    static QString canvasText(QStringView text);

    int lineCount() const { return m_layout.lineCount(); }
    /** @brief The box of line `index`'s text, excluding trailing whitespace. */
    QRectF lineRect(int index) const;
    /** @brief The widest line, including trailing whitespace. */
    double width() const;
    /** @brief The bottom of the last line. */
    double height() const;
    /** @brief The first line's baseline. */
    double baseline() const;
    /** @brief Whether `maxLines` cut off some of the text. */
    bool truncated() const { return m_truncated; }

    /** @brief The vertical offset of the layout in a box of height `boxHeight`, by the params' baseline. */
    double verticalOffset(double boxHeight) const;
    /**
     * @brief Maps the layout into `rect` like the fit option: scaled down uniformly, then aligned; needs a nullopt
     * width.
     */
    QTransform fitTransform(const QRectF &rect) const;

    /** @brief The result of hitTest(). */
    struct Hit
    {
        // UTF-16 cursor position in the text
        qsizetype position;
        // zero-based line
        int line;
        // whether the point lies on the line's text
        bool inside;
    };
    /** @brief The cursor position nearest to `point`; requires at least one line. */
    Hit hitTest(QPointF point) const;

    /** @brief The result of caret(). */
    struct Caret
    {
        // top of the cursor
        QPointF point;
        // zero-based line
        int line;
    };
    /** @brief The top of the cursor at UTF-16 position `position`; requires at least one line. */
    Caret caret(qsizetype position) const;

  private:
    /** @brief Maps between positions in the given text and the canvas text. */
    qsizetype toGiven(qsizetype position) const;
    qsizetype toCanvas(qsizetype position) const;

    QTextLayout m_layout;
    // canvas text positions of line breaks that were "\r\n" in the given text
    std::vector<qsizetype> m_collapsedBreaks;
    QCanvasPainter::TextAlign m_align;
    QCanvasPainter::TextBaseline m_baseline;
    bool m_unconstrained;
    bool m_truncated{false};
};
