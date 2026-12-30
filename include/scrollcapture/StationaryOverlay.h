#pragma once

#include <QImage>
#include <QSet>
#include <QVector>
#include <algorithm>
#include <utility>

namespace snaptray::scrollcapture::regional::seam {

struct StationaryOverlay {
    QVector<QRect> bounds;    // Padded, in viewport pixels.
    QSet<QPoint> repeated;    // Only actual differences, never padding.
    int trimTop = 0;
    int trimBottom = 0;
};

// Test one projected occurrence of a viewport-fixed object. For example,
// when the upper frame is covered, the lower and middle frames must show
// identical document pixels there. The same object must obscure a second
// set of document pixels at its original viewport position in the middle.
inline bool stationaryOccurrence(const QImage& upper, const QImage& middle, const QImage& lower,
                                 int step, int offset, const QRect& area, bool inUpper,
                                 StationaryOverlay& result)
{
    constexpr int kMinRows = 8;
    constexpr int kMinColumns = 2;
    constexpr double kMinStableFraction = 0.9;
    const auto screen = area.translated(0, inUpper ? step : 0);
    if (screen.width() >= upper.width() / 2 || screen.height() >= (std::min)(offset, step - offset))
        return false;

    QSet<int> rows, columns;
    int changed = 0, stable = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const auto a = upper.pixel(x, y + step);
            const auto b = lower.pixel(x, y);
            const auto witness = middle.pixel(x, y + step - offset);
            if (witness != (inUpper ? b : a)) return false;
            if (a == b) continue;

            const int v = inUpper ? y + step : y;
            const auto fixed = inUpper ? a : b;
            const auto revealed = inUpper ? lower.pixel(x, y + offset) : upper.pixel(x, y + offset);
            if (qAlpha(fixed) != 255 || middle.pixel(x, v) != fixed || revealed == fixed)
                return false;
            ++changed;
            // A translucent edge may vary against the third background.
            // This fraction identifies the object, never the output pixels.
            if ((inUpper ? lower : upper).pixel(x, v) == fixed) ++stable;
            rows.insert(v);
            columns.insert(x);
            result.repeated.insert(QPoint(x, v));
        }
    }
    if (rows.size() < kMinRows || columns.size() < kMinColumns
        || stable < kMinStableFraction * changed)
        return false;

    if (!result.bounds.contains(screen)) result.bounds.append(screen);
    // No other endpoint can reveal a covered leading or trailing row.
    // Preserve the width and return only a continuous segment.
    if (screen.top() < step)
        result.trimTop = (std::max)(result.trimTop, screen.bottom() + 1);
    if (screen.bottom() >= upper.height() - step)
        result.trimBottom = (std::max)(result.trimBottom, upper.height() - screen.top());
    return true;
}

inline StationaryOverlay locateOverlay(const QImage& upper, const QImage& middle,
                                       const QImage& lower, int step, int offset,
                                       const QVector<QRect>& spots)
{
    StationaryOverlay result;
    for (const auto& area : spots) {
        // Each occurrence must have exactly one clean donor. Two projections
        // of an interior button lead back to the same viewport rectangle.
        StationaryOverlay next = result;
        if (!stationaryOccurrence(upper, middle, lower, step, offset, area, true, next)) {
            next = result;
            if (!stationaryOccurrence(upper, middle, lower, step, offset, area, false, next))
                return {};
        }
        result = std::move(next);
    }
    for (const QRect& a : result.bounds) {
        for (const QRect& b : result.bounds) {
            // Never use a second overlay as a donor or witness.
            if (a.translated(0, step).intersects(b) || a.translated(0, offset).intersects(b)
                || a.translated(0, step - offset).intersects(b))
                return {};
        }
    }
    return result;
}

} // namespace snaptray::scrollcapture::regional::seam
