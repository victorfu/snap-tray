#pragma once

#include "scrollcapture/ScrollAreaLocator.h"

#include <QRectF>
#include <algorithm>

namespace snaptray::scrollcapture {

// Re-hit the same native element, never a new ancestor at the same coordinates.
bool macAreaStillAt(const ScrollArea& area, const QPoint& point);

// Retain fresh anchors only at a verified position, before sending input.
bool bindMacWebAnchors(ScrollArea& area, const QRect& viewport, double origin);

// Stop reporting a relative offset for this area.
void releaseMacWebAnchors(ScrollArea& area);

inline std::optional<double> macAnchorShift(const QRectF& before, const QRectF& after)
{
    if (before.isEmpty() || before.size() != after.size() || before.x() != after.x())
        return std::nullopt;
    return before.y() - after.y();
}

// AX hit-test ancestry can include a stale viewport outside the visible window.
inline bool macScrollAreaContainsPoint(const QRect& bounds, const QPoint& point)
{
    return bounds.isValid() && bounds.contains(point);
}

// A permanent scrollbar can leave only the right side outside the crop.
// Keep the AX hit for wheel events and move the pointer only into an omitted strip.
inline std::optional<QPoint> macPointerParkingPoint(const QRect& viewport, const QRect& crop,
                                                   const QPoint& hit)
{
    constexpr int kPointerInsetPt = 5;
    if (!viewport.contains(crop) || !crop.contains(hit)) return std::nullopt;
    for (const int x : {viewport.left() + kPointerInsetPt, viewport.right() - kPointerInsetPt}) {
        const QPoint point(x, hit.y());
        if (viewport.contains(point) && !crop.contains(point)) return point;
    }
    return std::nullopt;
}

// A Finder list exposes the column header inside AXScrollArea. Only
// remove a full-width top header independently confirmed by the track.
inline QRect finderListViewport(const QRect& area, const QRect& header, const QRect& track)
{
    constexpr int kTrackRoundingPt = 1;
    if (!area.isValid() || !header.isValid() || !track.isValid()
        || area.topLeft() != header.topLeft() || area.width() != header.width()
        || header.height() >= area.height() || !area.intersects(track)
        || qAbs(track.top() - header.bottom() - 1) > kTrackRoundingPt
        || qAbs(track.bottom() - area.bottom()) > kTrackRoundingPt) return {};
    return area.adjusted(0, header.height(), 0, 0);
}

// AXContents can describe a viewport rather than document geometry, including
// native AXOutline providers. Do not let a zero-range frame override a scrollbar.
// Pure geometry policy so platform AX observations can be regression-tested.
inline void resolveMacScrollPosition(ScrollPosition& position, const QRectF& viewport,
                                     const QString& contentsRole,
                                     const std::optional<QRectF>& contentsFrame)
{
    constexpr double kEdgeFractionEpsilon = 0.001;
    constexpr double kEdgePixelEpsilon = 0.5;
    const double viewportHeight = viewport.height();
    const bool hasScrollBarPosition = position.fraction.has_value() ||
        (position.viewportRatio && *position.viewportRatio > 0.0 && *position.viewportRatio < 1.0);
    const bool contentsMayBeViewport = contentsFrame && hasScrollBarPosition &&
        contentsFrame->height() <= viewportHeight + kEdgePixelEpsilon;
    if (contentsFrame && contentsRole != QStringLiteral("AXWebArea") &&
        !contentsMayBeViewport &&
        contentsFrame->height() + kEdgePixelEpsilon >= viewportHeight) {
        position.contentHeight = contentsFrame->height();
        position.offset = viewport.y() - contentsFrame->y();
        position.sources << QStringLiteral("AXContents");
    }

    if (!position.contentHeight && position.viewportRatio && *position.viewportRatio > 0.0) {
        position.contentHeight = viewportHeight / *position.viewportRatio;
    }
    if (position.contentHeight && !position.viewportRatio && *position.contentHeight > 0.0) {
        position.viewportRatio = std::min(1.0, viewportHeight / *position.contentHeight);
    }
    const std::optional<double> scrollRange = position.contentHeight
        ? std::optional<double>(std::max(0.0, *position.contentHeight - viewportHeight))
        : std::nullopt;
    if (!position.fraction && position.offset && scrollRange && *scrollRange > 0.0) {
        position.fraction = std::clamp(*position.offset / *scrollRange, 0.0, 1.0);
    }
    if (!position.offset && position.fraction && scrollRange) {
        position.offset = *position.fraction * *scrollRange;
    }

    if (scrollRange && *scrollRange <= kEdgePixelEpsilon) {
        position.atTop = true;
        position.atBottom = true;
    } else if (position.fraction) {
        position.atTop = *position.fraction <= kEdgeFractionEpsilon;
        position.atBottom = *position.fraction >= 1.0 - kEdgeFractionEpsilon;
    } else if (position.offset && scrollRange) {
        position.atTop = *position.offset <= kEdgePixelEpsilon;
        position.atBottom = *position.offset >= *scrollRange - kEdgePixelEpsilon;
    }
}

} // namespace snaptray::scrollcapture
