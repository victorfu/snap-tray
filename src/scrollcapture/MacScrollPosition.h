#pragma once

#include "scrollcapture/ScrollAreaLocator.h"

#include <QJsonArray>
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

// Safari can report a non-scrolling embedded web document as the first
// scroll area. Never substitute a parent for a pane with its own range.
inline bool macEmbeddedWebPanel(const ScrollAreaSnapshot& area, const QRect& window)
{
    const auto path = area.diagnostics.value("rolePath").toArray();
    // Cross-process frames sometimes omit the ancestor from the AX path.
    // Probe only small, inset documents, then require an enclosing web area.
    constexpr int kMaxHeightDivisor = 2;
    return area.level == 0 && area.diagnostics.value("bundleIdentifier") == "com.apple.Safari"
        && window.contains(area.bounds) && area.bounds.height() <= window.height() / kMaxHeightDivisor
        && area.bounds.left() > window.left() && area.bounds.right() < window.right()
        && area.diagnostics.value("contentsRole") == "AXWebArea"
        && path.contains("AXWebArea")
        && !area.diagnostics.value("hasVerticalScrollBar").toBool()
        && !area.position.fraction && !area.position.offset
        && area.position.viewportRatio.value_or(1.0) >= 1.0
        && area.position.contentHeight.value_or(0) <= area.bounds.height();
}

inline bool macWebPanelParent(const ScrollAreaSnapshot& panel, const ScrollAreaSnapshot& parent)
{
    constexpr int kMinParentHeightRatio = 2;
    return panel.processId > 0 && parent.processId == panel.processId
        && parent.level == 0 && parent.availableLevels == 1
        && panel.diagnostics.value("bundleIdentifier") == parent.diagnostics.value("bundleIdentifier")
        && parent.diagnostics.value("contentsRole") == "AXWebArea"
        && parent.bounds.contains(panel.bounds)
        && parent.bounds.height() >= kMinParentHeightRatio * panel.bounds.height();
}

// Safari can show a small title tooltip just below the pointer.
inline bool macHoverTooltipBounds(const QRectF& area, const QRectF& tooltip, const QPoint& cursor)
{
    constexpr int kMaxTooltipHeightPt = 36;
    constexpr int kMaxGapPt = 24;
    constexpr int kAnchorTolerancePt = 2;
    return area.contains(cursor) && tooltip.isValid() && area.contains(tooltip)
        && tooltip.height() <= kMaxTooltipHeightPt && tooltip.width() <= area.width() / 2
        && qAbs(tooltip.left() - cursor.x()) <= kAnchorTolerancePt
        && tooltip.top() > cursor.y() && tooltip.top() - cursor.y() <= kMaxGapPt;
}

// Chrome displays a link URL in a separate window at a lower corner.
// Only a window-only capture may omit this layer. Screen grabs must reject it.
inline bool macLinkPreviewBounds(const QRectF& window, const QRectF& preview)
{
    constexpr int kMaxPreviewHeightPt = 36;
    constexpr int kCornerTolerancePt = 8;
    // Chrome's status bubble extends one point past both window edges.
    constexpr int kBorderPt = 1;
    return preview.isValid() && window.adjusted(-kBorderPt, -kBorderPt, kBorderPt, kBorderPt).contains(preview)
        && preview.height() <= kMaxPreviewHeightPt && preview.width() < window.width()
        && window.bottom() - preview.bottom() <= kCornerTolerancePt
        && (preview.left() - window.left() <= kCornerTolerancePt
            || window.right() - preview.right() <= kCornerTolerancePt);
}

// Keep the original hit height. Manual wheel events go to the pane under
// the pointer, so the caller must confirm its identity at the proposed edge.
inline QPoint macBrowserEdge(const QRect& viewport, const QPoint& hit, Qt::Edge edge)
{
    constexpr int kPointerInsetPt = 5;
    return {edge == Qt::RightEdge ? viewport.right() - kPointerInsetPt : viewport.left() + kPointerInsetPt,
            hit.y()};
}

inline std::optional<QPoint> macPointerEdge(const QRect& viewport, const QRect& crop,
                                            const QPoint& hit, Qt::Edge edge)
{
    if (!viewport.contains(crop) || !crop.contains(hit)) return std::nullopt;
    const auto point = macBrowserEdge(viewport, hit, edge);
    if (!viewport.contains(point) || crop.contains(point)) return std::nullopt;
    return point;
}

inline std::optional<QPoint> macPointerParkingPoint(const QRect& viewport, const QRect& crop,
                                                   const QPoint& hit)
{
    const auto left = macPointerEdge(viewport, crop, hit, Qt::LeftEdge);
    return left ? left : macPointerEdge(viewport, crop, hit, Qt::RightEdge);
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
