#pragma once

#include <QRectF>
#include <cmath>
#include <optional>

namespace snaptray::scrollcapture {

// At fractional DPI Chromium may round the UIA document down the
// screen by one pixel. Never include the taskbar or the browser toolbar.
inline QRect verifiedDocumentPixels(QRect uia, QRect renderer, QRect workArea)
{
    if (renderer.isEmpty() || !workArea.contains(renderer)
        || renderer.left() != workArea.left() || renderer.right() != workArea.right()
        || renderer.bottom() != workArea.bottom()) return {};
    if (uia != renderer && uia != renderer.translated(0, 1)) return {};
    return uia.intersected(renderer);
}

// Only a full-height pair of flanking panes with a common top can
// delimit an article. Select the rectangle once, before the first input.
inline QRect articleColumn(QRect viewport, QRect main, QRect left, QRect right, QPoint hit)
{
    if (viewport.isEmpty() || !main.contains(hit) || !viewport.contains(hit)
        || left.isEmpty() || right.isEmpty() || left.right() >= main.left()
        || right.left() <= hit.x() || left.top() != right.top()
        || left.bottom() < viewport.bottom() || right.bottom() < viewport.bottom()
        || main.bottom() < viewport.bottom() || main.top() > left.top()
        || left.left() < viewport.left() || right.right() > viewport.right()) return {};
    const QRect column(QPoint(main.left(), qMax(left.top(), viewport.top())),
                       QPoint(qMin(main.right(), right.left() - 1), viewport.bottom()));
    return column.contains(hit) && viewport.contains(column) ? column : QRect{};
}

// Chromium's standard classic scrollbar occupies 15 CSS px (23 device
// pixels at 150%). Keep the UIA edges in device pixels until the grab.
inline QRect chromiumContentPixels(QRect physical, QPoint origin, qreal scale)
{
    constexpr int kClassicScrollbar = 15;
    if (!std::isfinite(scale) || scale <= 0 || physical.isEmpty()) return {};
    physical.translate(-origin);
    physical.adjust(0, 0, -qRound(kClassicScrollbar * scale), 0);
    return physical.isEmpty() ? QRect{} : physical;
}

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
