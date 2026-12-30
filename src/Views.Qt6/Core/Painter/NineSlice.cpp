/*
 * Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "Painter/NineSlice.hpp"

#include <cmath>

namespace
{
constexpr double axis_aligned_epsilon = 1e-6;

/** @brief Builds a rect from its edges; QRectF itself stores a size. */
QRectF fromEdges(double left, double top, double right, double bottom)
{
    return QRectF(QPointF(left, top), QPointF(right, bottom));
}

/** @brief The length a unit vector along one axis is scaled to, or 1 if that is degenerate. */
double cornerScale(double a, double b)
{
    const double scale = std::hypot(a, b);
    return scale > 0 && std::isfinite(scale) ? scale : 1;
}
} // namespace

namespace NineSlice
{
double snapCoordinate(double coordinate, double scale, double translation)
{
    if (!std::isfinite(coordinate) || !std::isfinite(scale) || scale == 0 || !std::isfinite(translation))
        return coordinate;

    const double devicePixel = coordinate * scale + translation;
    if (!std::isfinite(devicePixel)) return coordinate;
    return (std::round(devicePixel) - translation) / scale;
}

std::array<double, 4> snapAxis(
    double start, double innerStart, double innerEnd, double end, double scale, double translation)
{
    std::array<double, 4> result{start, innerStart, innerEnd, end};
    if (!std::isfinite(start) || !std::isfinite(innerStart) || !std::isfinite(innerEnd) || !std::isfinite(end) ||
        !std::isfinite(scale) || scale == 0 || !std::isfinite(translation))
        return result;

    const double startPixel = std::round(start * scale + translation);
    const double endPixel = std::round(end * scale + translation);
    double startWidthPixels = std::round((innerStart - start) * scale);
    double endWidthPixels = std::round((end - innerEnd) * scale);

    // rounding can make the corners overflow; shrink them in proportion
    const double totalPixels = endPixel - startPixel;
    const double cornerPixels = std::fabs(startWidthPixels) + std::fabs(endWidthPixels);
    if (cornerPixels > std::fabs(totalPixels))
    {
        const double direction = std::signbit(totalPixels) ? -1.0 : 1.0;
        startWidthPixels = std::round(std::fabs(totalPixels) * std::fabs(startWidthPixels) / cornerPixels) * direction;
        endWidthPixels = totalPixels - startWidthPixels;
    }

    const auto toCoordinate = [&](double pixel) { return (pixel - translation) / scale; };
    result[0] = toCoordinate(startPixel);
    result[1] = toCoordinate(startPixel + startWidthPixels);
    result[2] = toCoordinate(endPixel - endWidthPixels);
    result[3] = toCoordinate(endPixel);
    return result;
}

SliceList compute(const QRectF &source, const QRectF &center, const QRectF &destination, const QTransform &transform,
    const QTransform &deviceTransform)
{
    SliceList result;

    const bool axisAligned = std::fabs(deviceTransform.m12()) <= axis_aligned_epsilon &&
                             std::fabs(deviceTransform.m21()) <= axis_aligned_epsilon;
    const double scaleX = deviceTransform.m11();
    const double scaleY = deviceTransform.m22();
    const double translateX = deviceTransform.dx();
    const double translateY = deviceTransform.dy();

    // corners keep their source size after the transform
    const double cornerScaleX = cornerScale(transform.m11(), transform.m12());
    const double cornerScaleY = cornerScale(transform.m21(), transform.m22());
    const double leftWidth = (center.left() - source.left()) / cornerScaleX;
    const double rightWidth = (source.right() - center.right()) / cornerScaleX;
    const double topHeight = (center.top() - source.top()) / cornerScaleY;
    const double bottomHeight = (source.bottom() - center.bottom()) / cornerScaleY;

    // the corners don't fit: stretch only the center over the destination
    if (destination.width() < leftWidth + rightWidth || destination.height() < topHeight + bottomHeight)
    {
        if (!axisAligned)
        {
            result.add({center, destination});
            return result;
        }
        const QRectF snapped = fromEdges(snapCoordinate(destination.left(), scaleX, translateX),
            snapCoordinate(destination.top(), scaleY, translateY),
            snapCoordinate(destination.right(), scaleX, translateX),
            snapCoordinate(destination.bottom(), scaleY, translateY));
        result.add({center, snapped});
        return result;
    }

    const std::array<double, 4> sourceX{source.left(), center.left(), center.right(), source.right()};
    const std::array<double, 4> sourceY{source.top(), center.top(), center.bottom(), source.bottom()};
    const std::array<double, 4> unsnappedX{
        destination.left(),
        destination.left() + leftWidth,
        destination.right() - rightWidth,
        destination.right(),
    };
    const std::array<double, 4> unsnappedY{
        destination.top(),
        destination.top() + topHeight,
        destination.bottom() - bottomHeight,
        destination.bottom(),
    };
    const std::array<double, 4> destinationX =
        axisAligned ? snapAxis(unsnappedX[0], unsnappedX[1], unsnappedX[2], unsnappedX[3], scaleX, translateX)
                    : unsnappedX;
    const std::array<double, 4> destinationY =
        axisAligned ? snapAxis(unsnappedY[0], unsnappedY[1], unsnappedY[2], unsnappedY[3], scaleY, translateY)
                    : unsnappedY;

    for (size_t y = 0; y < 3; ++y)
    {
        for (size_t x = 0; x < 3; ++x)
        {
            const QRectF sliceSource = fromEdges(sourceX[x], sourceY[y], sourceX[x + 1], sourceY[y + 1]);
            const QRectF sliceDestination =
                fromEdges(destinationX[x], destinationY[y], destinationX[x + 1], destinationY[y + 1]);
            // empty slices come from zero-width corners or edges
            if (sliceSource.width() > 0 && sliceSource.height() > 0 && sliceDestination.width() > 0 &&
                sliceDestination.height() > 0)
                result.add({sliceSource, sliceDestination});
        }
    }
    return result;
}
} // namespace NineSlice
