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
// than the limit, or there would be more spots than the limit allows. A
// rectangle within the merge gap of a known one is that spot grown and
// needs no room.
// Identical frames give an empty list.
std::optional<QVector<QRect>> spotDifference(const QImage& a, const QImage& b,
                                             const QVector<QRect>& known,
                                             const SpotLimits& limits, qreal scale);

// Adds `found` to `spots`. A rectangle within the merge gap of a spot is that
// spot in a larger state and widens it. Any other is a new spot. Returns how
// many spots were new. No value, and `spots` unchanged, when a spot, new or
// widened, would exceed maxSidePt or the list maxSpots.
std::optional<int> absorbSpots(QVector<QRect>& spots, const QVector<QRect>& found,
                               const SpotLimits& limits, qreal scale);

struct JoinSpot {
    // In the new frame's pixels.
    QRect rect;
    // Overlaps a spot carried from the previous frame, taken as moved by the
    // shift or as left in place, or a spot already found on the new frame.
    bool known = false;
};

struct JoinExamination {
    // A proposal only. The strict join measures the shift that is used.
    int shift = 0;
    // Empty when every pixel is explained.
    QVector<JoinSpot> spots;
    // Where the previous frame's spots may lie in the new frame.
    QVector<QRect> expected;
    // The source may still be at its old position. Neither freezing nor
    // splitting off a late bar can verify that it moved.
    bool floating = false;
    // Actual unexplained pixels, before grouping and padding. A probe must
    // observe a change on the difference itself, not just in its margin.
    QVector<QPoint> unexplained;
};

// The fixed rows an earlier join established, in frame rows. Rows between
// the bands travel with the page.
struct JoinBands {
    int leading = 0;
    int trailing = 0;
    // Rows next to a band that a bar shades. They are never compared.
    int leadingShade = 0;
    int trailingShade = 0;
    // A band may change between frames and is then not compared either.
    bool changing = false;
};

// A second phase observed just before input, in previous-frame coordinates.
struct SpotSample {
    QRect rect;
    QImage pixels;
};

// Why a join of two settled frames may have failed. A pixel of `frame` is
// explained when it equals `previous` at the proposed shift (it moved with
// the content) or at the same place (it belongs to a fixed band). Rows that
// scrolled into view are new content. No value when no shift can be
// proposed or the unexplained pixels do not fit the limits.
//
// A previous spot has one expected location. Before bands are established,
// only a spot above the shift with stationary surrounding rows can stay
// in place. Other spots travel with the page. Where a moving spot is
// expected, a pixel must equal the moved one: a dot that is off shows the
// background, which the same place of the previous frame may show too.
std::optional<JoinExamination> examineJoin(const QImage& previous, const QImage& frame,
                                           const QVector<QRect>& previousSpots,
                                           const QVector<QRect>& frameSpots,
                                           const SpotLimits& limits, qreal scale,
                                           const std::optional<JoinBands>& bands = {},
                                           const QVector<SpotSample>& beforeInput = {});

// A copy of `frame` in which each rectangle holds the pixels `previous` has
// for the same element: at the same place when inPlace is set for it, else
// `shift` rows further down. A moving spot is frozen only where both rows
// belong to the scrolling body. Skip a source pixel if it is
// transparent: that is a masked window corner, not page content.
QImage freezeSpots(const QImage& previous, const QImage& frame,
                   const QVector<QRect>& rects, const QVector<bool>& inPlace, int shift,
                   const QRect& body);

// The spots of a frame as they lie in the next one. Rectangles with a row in
// [bodyTop, bodyBottom) move up by `shift` and are clipped to that body.
// The others belong to a fixed band and stay in place.
QVector<QRect> carrySpots(const QVector<QRect>& spots, int shift, int bodyTop, int bodyBottom,
                          const QSize& frame);

} // namespace snaptray::scrollcapture
