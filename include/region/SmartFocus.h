#pragma once

#include "detection/BoundarySnapIndex.h"
#include <QRegion>
#include <QVector>

namespace SmartFocus {
constexpr int kRadius = 16;
constexpr int kArm = 8;
constexpr int kSpotRadius = 88;
constexpr int kMovingRadius = 124;
constexpr int kDwellMs = 160;
constexpr int kTransitionMs = 140;

inline QRect frame(const QPoint& cursor, const QRect& selection)
{
    if (selection.isValid()) return selection;
    return QRect(cursor, cursor).adjusted(-kRadius, -kRadius, kRadius, kRadius);
}

inline QRegion corners(const QRect& rect)
{
    constexpr int extent = kArm + 3;
    QRegion region;
    for (const QPoint& point : {rect.topLeft(), rect.topRight(), rect.bottomLeft(), rect.bottomRight()}) {
        region += QRect(point, point).adjusted(-extent, -extent, extent, extent);
    }
    return region;
}

// Nested, selectable logical rectangles from the smallest object to the screen.
QVector<QRect> levels(const BoundarySnapIndex& index, qreal dpr, QPoint cursor,
                      QRect screen, QRect control = {}, QRect window = {});
} // namespace SmartFocus
