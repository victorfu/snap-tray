#pragma once

#include <QImage>
#include <QRect>
#include <QVector>
#include <optional>

namespace snaptray::scrollcapture {

// A spot is a small rectangle in which a page changes by itself: a pulsing
// dot, a spinner, a caret. Pixels inside a spot are left out of comparisons
// once the spot was seen to change while the page was at rest.
struct SpotLimits {
    // Largest width and height of one spot, in points.
    int maxSidePt = 48;
    // Most spots in one frame, carried and new together.
    int maxSpots = 4;
    // Differences closer than this form one spot, in points.
    int mergeGapPt = 8;
    // Margin around the differing pixels for anti-aliased edges.
    int paddingPx = 2;
    // How long a difference first seen at a join is watched at rest.
    int probeMs = 600;
};

// Rectangles, in pixels, outside `known` in which two frames of the same
// scroll position differ. Each is grown by paddingPx and clipped to the
// frame. No value when the frames differ in size, a rectangle is larger
// than the limit, or there would be more spots than the limit allows.
// Identical frames give an empty list.
std::optional<QVector<QRect>> spotDifference(const QImage& a, const QImage& b,
                                             const QVector<QRect>& known,
                                             const SpotLimits& limits, qreal scale);

} // namespace snaptray::scrollcapture
