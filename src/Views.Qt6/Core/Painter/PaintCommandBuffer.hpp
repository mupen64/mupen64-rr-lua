/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <QColor>
#include <QFont>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringView>
#include <QTransform>

#include <QtCanvasPainter/QCanvasBrush>
#include <QtCanvasPainter/QCanvasPainter>
#include <QtCanvasPainter/QCanvasPath>

/** @brief Identifies a Lua image within one display; 0 is never a valid id. */
using PaintImageId = uint32_t;

/** @brief Identifies a drawing layer within one display; 0 is never a valid id. */
using PaintLayerId = uint64_t;

class PaintImageStore;

/** @brief Parameters for stroking a path. */
struct PaintStrokeParams
{
    double width;
    QCanvasPainter::LineCap lineCap;
    QCanvasPainter::LineJoin lineJoin;
    double miterLimit;

    // TODO: dashes when Qt Canvas Painter implements them
};

/** @brief Parameters for drawing text. */
struct PaintTextParams
{
    QFont font;
    // multiple of the font size; nullopt for the font's natural line height
    std::optional<double> lineHeight;
    bool antialias;
    bool fit;
    // align_x in Lua
    QCanvasPainter::TextAlign align;
    // align_y in Lua
    QCanvasPainter::TextBaseline baseline;
    QCanvasPainter::WrapMode wrap;

    // TODO: overflow and clipping (if possible)
};

/** @brief Parameters for drawing an image. */
struct PaintImageParams
{
    // in image pixels; the whole image if Lua gives none
    QRectF source;
    // nine-slice center rect in image pixels
    std::optional<QRectF> center;
    double opacity{1.0};
    bool nearest{false};
    QColor tint{Qt::white};
};

/** @brief Fill or stroke paint: a solid color or a gradient brush. */
using PaintStyle = std::variant<QColor, QCanvasBrush>;

/** @brief Stores commands that can be replayed onto a `QCanvasPainter`. */
class PaintCommandBuffer
{
  public:
    PaintCommandBuffer();

    /**
     * @brief Clears all recorded commands.
     */
    void reset();

    /** @brief Whether no commands have been recorded. */
    bool isEmpty() const { return m_commands.empty(); }

    /**
     * @brief Replays all recorded commands to a QCanvasPainter whose target is `targetSize` large.
     * @param painter The painter to replay to.
     * @param targetSize The size of the painter's target.
     * @param base Maps recorded coordinates to the target's, e.g. a device pixel ratio scale.
     * @param images Resolves image draws; they are skipped without it.
     */
    void replay(QCanvasPainter *painter, QSizeF targetSize, const QTransform &base = QTransform(),
        const PaintImageStore *images = nullptr) const;

    /** @brief Appends the ids of every image drawn, possibly with repeats. */
    void collectImages(std::vector<PaintImageId> &ids) const;

    /** @brief Whether an image is drawn. */
    bool drawsImage(PaintImageId id) const;

    // UTILITY OPERATIONS
    // ===================================

    /**
     * @brief Starts a new scope with a clean state: default parameters, empty state stack and empty path.
     */
    void newScope();

    /**
     * @brief Discards everything recorded since the last newScope() and returns to a clean state.
     */
    void discardScope();

    /**
     * @brief Clears the canvas to a single color.
     */
    void clearColor(QColor color);

    // PATH DRAWING OPERATIONS
    // ===================================

    void beginPath();

    void moveTo(QPointF point);
    void lineTo(QPointF point);
    void cubicTo(QPointF c1, QPointF c2, QPointF point);
    void quadraticTo(QPointF c1, QPointF point);
    void arc(QPointF center, double radius, double startAngle, double endAngle, bool ccw);

    void closePath();

    // DRAWING STATE STACK
    // ===================================

    void save();
    /** @brief Returns false if there is no matching save(). */
    bool restore();

    QTransform transform() const;
    void setTransform(const QTransform &txf);

    double alpha() const;
    void setAlpha(double alpha);

    /** @brief Device-space clip, or nullopt if unclipped. */
    std::optional<QRectF> clip() const;
    void addClip(QRectF rect);

    void translate(QPointF offset);
    void rotate(double angle);
    void scale(QSizeF factor);

    // RENDERING OPERATIONS
    // ===================================

    void fill(const PaintStyle &style);
    void stroke(const PaintStyle &style, const PaintStrokeParams &strokeParams);

    void text(QStringView text, const QRectF &rect, const PaintTextParams &textParams);

    void image(PaintImageId id, const QRectF &destination, const PaintImageParams &imageParams);

    // COMPOSITE DRAWING OPERATIONS
    // ===================================

    void rect(const QRectF &rect);
    void roundRect(const QRectF &rect, double radius);
    void circle(const QRectF &rect);

    void line(QPointF start, QPointF end);

    void polyline(std::span<const QPointF> points);
    void polygon(std::span<const QPointF> points);

  private:
    struct TextRun;

    /** @brief Draws a text run under a fill command's transform, using the current fill style. */
    static void replayText(QCanvasPainter *painter, const TextRun &run, const QTransform &transform);

    /** @brief Resets the state stack to its base entry. */
    void resetStack();

    // TRACKED STATE
    // =============================

    /** @brief Text queued on the current path. */
    struct TextRun
    {
        QString text;
        QRectF rect;
        PaintTextParams params;
    };
    /** @brief The current state of the transform stack. */
    struct StackState
    {
        QTransform transform;
        double alpha;
        std::optional<QRectF> clip;
    };

    // COMMANDS
    // =============================

    /** @brief Clears the whole target, ignoring the clip. */
    struct CmdClear
    {
        QColor color;
    };

    /** @brief Replaces the clip with a device-space rect, or removes it if empty. */
    struct CmdSetClip
    {
        std::optional<QRectF> rect;
    };

    /** @brief Fills a range of m_path, then draws a range of m_textRuns. */
    struct CmdFill
    {
        QTransform transform;
        PaintStyle style;
        double alpha;
        qsizetype pathStart;
        qsizetype pathCount;
        size_t textStart;
        size_t textCount;
    };

    /** @brief Strokes a range of m_path. */
    struct CmdStroke
    {
        QTransform transform;
        PaintStyle style;
        double alpha;
        PaintStrokeParams params;
        qsizetype pathStart;
        qsizetype pathCount;
    };

    /** @brief Draws an image, in nine slices if center is set. */
    struct CmdImage
    {
        QTransform transform;
        double alpha;
        PaintImageId image;
        QRectF source;
        QRectF destination;
        std::optional<QRectF> center;
        QColor tint;
        bool nearest;
    };

    // Command variant
    using Command = std::variant<CmdClear, CmdSetClip, CmdFill, CmdStroke, CmdImage>;

    // current state
    std::vector<StackState> m_stateStack;
    qsizetype m_pathStart;
    size_t m_textStart;
    size_t m_scopeCommandStart;
    size_t m_scopeTextStart;
    qsizetype m_scopePathStart;

    // recorded commands
    std::vector<Command> m_commands;
    QCanvasPath m_path;
    std::vector<TextRun> m_textRuns;
};
