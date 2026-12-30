#pragma once

#include "RegionalSeam.h"

namespace snaptray::scrollcapture::regional {

inline constexpr int kMinRailPt = 24;

// Only for an explicitly requested article. Never change a full viewport
// request. All settled views must belong to the same locked scroll target.
// Keep the origin for independent verification and partial-result labelling.
inline std::optional<QRect> detectArticleColumn(const QImage& initial, const QImage& view, const QImage& next,
                                               QPoint hit, int step)
{
    constexpr int kMinGutterPt = 8;
    const int w = view.width(), h = view.height();
    if (view.isNull() || !view.rect().contains(hit) || view.size() != next.size()
        || initial.size() != view.size() || initial.format() != view.format()
        || initial.colorSpace() != view.colorSpace() || initial.devicePixelRatio() != view.devicePixelRatio()
        || view.format() != next.format() || view.depth() != 32
        || view.colorSpace() != next.colorSpace() || view.devicePixelRatio() != next.devicePixelRatio()
        || step == 0 || step <= -h / 2 || step >= h / 2
        || qint64(w) * h > kDefaultMaxScrollContentPixels)
        return {};

    const int minGap = qCeil(kMinGutterPt * view.devicePixelRatio());
    const int minRail = qCeil(kMinRailPt * view.devicePixelRatio());
    QVector<bool> fixed(w, true), plain(w, true), boundary(w, true);
    const auto* first = reinterpret_cast<const QRgb*>(view.constScanLine(0));
    for (int y = 0; y < h; ++y) {
        const auto* prior = reinterpret_cast<const QRgb*>(initial.constScanLine(y));
        const auto* a = reinterpret_cast<const QRgb*>(view.constScanLine(y));
        const auto* b = reinterpret_cast<const QRgb*>(next.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (prior[x] != a[x] || a[x] != b[x]) fixed[x] = false;
            if (a[x] != first[x] || qAlpha(a[x]) != 255) plain[x] = false;
            // A header can cross the gutter before it sticks. Never split
            // a glyph in that earlier frame, even if the later gap is clear.
            if (x && (prior[x] != prior[x - 1] || a[x] != a[x - 1])) boundary[x] = false;
        }
    }
    if (fixed[hit.x()]) return {};

    // Never discard a moving column. A blank margin alone has no unique
    // rows and cannot establish a sidebar.
    const auto edge = [&](bool left) {
        const int start = left ? 0 : w - 1;
        const int direction = left ? 1 : -1;
        int extent = 0;
        while (extent < w && fixed[start + extent * direction]) ++extent;
        int gap = 0;
        while (gap < extent) {
            const int x = start + (extent - gap - 1) * direction;
            if (!plain[x] || (gap && !boundary[left ? x + 1 : x])) break;
            ++gap;
        }
        const int rail = extent - gap;
        if (gap < minGap || rail < minRail) return 0;
        const auto hashes = computeRowHashes(view.copy(left ? 0 : w - rail, 0, rail, h));
        const auto index = uniqueRows(hashes);
        // One fixed button on an empty margin is not a navigation rail.
        constexpr int kMinSpanDivisor = 4;
        int firstRow = h, lastRow = -1, distinct = 0;
        for (int y : index) {
            if (y < 0) continue;
            firstRow = (std::min)(firstRow, y);
            lastRow = (std::max)(lastRow, y);
            ++distinct;
        }
        if (distinct < ShiftEstimatorOptions{}.minDistinctMatches
            || lastRow - firstRow < h / kMinSpanDivisor) return 0;
        return rail + gap / 2;
    };
    const int left = edge(true);
    const int right = edge(false);
    const QRect column(left, 0, w - left - right, h);
    if ((!left && !right) || column.width() <= w / 2 || !column.contains(hit)) return {};
    const auto motion = estimateVerticalShift(computeRowHashes(view.copy(column)),
                                              computeRowHashes(next.copy(column)));
    if (motion.status != ShiftEstimate::Status::Found || motion.shift != step) return {};
    return column;
}

} // namespace snaptray::scrollcapture::regional
