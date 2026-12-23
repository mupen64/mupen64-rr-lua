/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#include <array>
#include <cstddef>
#include <span>

#include <QRectF>
#include <QTransform>

/** @brief Splits image draws into nine slices, snapped to device pixels. */
namespace NineSlice
{
/** @brief A part of the image and where to draw it. */
struct Slice
{
    QRectF source;
    QRectF destination;
};

/** @brief Up to nine slices. */
struct SliceList
{
    std::array<Slice, 9> slices;
    size_t count{0};

    void add(const Slice &slice) { slices[count++] = slice; }
    std::span<const Slice> view() const { return {slices.data(), count}; }
};

/**
 * @brief Rounds a coordinate to the nearest device pixel along one axis.
 * @param coordinate The coordinate to round.
 * @param scale,translation Map the coordinate to device pixels.
 */
double snapCoordinate(double coordinate, double scale, double translation);

/**
 * @brief Snaps one axis of a nine-slice destination to device pixels, shrinking the corners if they overflow.
 * @param start,innerStart,innerEnd,end The axis's outer and inner edges, in order.
 * @param scale,translation Map coordinates to device pixels.
 * @return The snapped start, innerStart, innerEnd and end.
 */
std::array<double, 4> snapAxis(
    double start, double innerStart, double innerEnd, double end, double scale, double translation);

/**
 * @brief Splits a nine-sliced draw of source into destination.
 * @param source The image rectangle to draw.
 * @param center The center rectangle, within source.
 * @param destination The rectangle to draw into.
 * @param transform The drawing transform; corners keep their size in the space it maps to.
 * @param deviceTransform Maps destination coordinates to device pixels, for snapping.
 */
SliceList compute(const QRectF &source, const QRectF &center, const QRectF &destination, const QTransform &transform,
    const QTransform &deviceTransform);
} // namespace NineSlice
