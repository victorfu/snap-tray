#pragma once

#include <QRectF>
#include <cmath>
#include <optional>

namespace snaptray::scrollcapture {

// Use UIA's original physical height, never the outward-rounded Qt rectangle.
// A percent step is relative to scrollable travel, not total document height.
inline std::optional<double> nextScrollPercent(double fraction, double viewRatio,
                                               double viewportPixels, bool upward)
{
    constexpr double maxStepPx = 160;
    if (!(fraction >= 0 && fraction <= 1 && viewRatio > 0 && viewRatio < 1
          && viewportPixels > 0) || !std::isfinite(viewportPixels)) return {};
    const double travel = viewportPixels * (1 - viewRatio) / viewRatio;
    const double delta = qMin(maxStepPx, viewportPixels / 4) / travel;
    const double next = qBound(0.0, fraction + (upward ? -delta : delta), 1.0);
    if (next == fraction) return {};
    return next * 100;
}

inline QRect logicalScrollBounds(const QRectF& physicalBounds, const QPoint& screenOrigin,
                                 qreal devicePixelRatio)
{
    const QPointF origin(screenOrigin);
    const QPointF topLeft = origin + (physicalBounds.topLeft() - origin) / devicePixelRatio;
    const QPointF bottomRight = origin + (physicalBounds.bottomRight() - origin) / devicePixelRatio;
    return QRectF(topLeft, bottomRight).toAlignedRect();
}

} // namespace snaptray::scrollcapture
