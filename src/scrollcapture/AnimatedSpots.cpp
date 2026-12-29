#include "scrollcapture/AnimatedSpots.h"

#include "scrollcapture/FrameRowHashes.h"

#include <QtMath>
#include <algorithm>
#include <cstring>

namespace snaptray::scrollcapture {

namespace {

bool within(const QRect& a, const QRect& b, int gap)
{
    return a.adjusted(-gap, -gap, gap, gap).intersects(b);
}

// Groups the pixels `differs` reports into rectangles under the limits.
// `differs(row)` returns the columns of that row to examine via `visit`.
template <typename RowScan>
std::optional<QVector<QRect>> groupDifferences(const QSize& size, const QVector<QRect>& known,
                                               const SpotLimits& limits, qreal scale, RowScan scan)
{
    const int gap = qCeil(limits.mergeGapPt * scale);
    const int maxSide = qFloor(limits.maxSidePt * scale) - 2 * limits.paddingPx;
    const int room = limits.maxSpots - int(known.size());
    QVector<QRect> found;
    bool tooLarge = false;
    const auto add = [&](int x, int y) {
        for (const auto& rect : known)
            if (rect.contains(x, y)) return;
        const QRect pixel(x, y, 1, 1);
        for (auto& rect : found) {
            if (!within(rect, pixel, gap)) continue;
            rect |= pixel;
            tooLarge |= rect.width() > maxSide || rect.height() > maxSide;
            return;
        }
        found.append(pixel);
    };
    for (int y = 0; y < size.height() && !tooLarge; ++y) {
        scan(y, [&](int x) { add(x, y); });
        // Unmerged neighbours are joined below. Far more groups than the
        // limit already means a change that is no spot.
        if (found.size() > 8 * qMax(1, limits.maxSpots)) return std::nullopt;
    }
    if (tooLarge) return std::nullopt;
    for (bool merged = true; merged;) {
        merged = false;
        for (int i = 0; i < found.size() && !merged; ++i) {
            for (int j = i + 1; j < found.size() && !merged; ++j) {
                if (!within(found[i], found[j], gap)) continue;
                found[i] |= found[j];
                found.removeAt(j);
                merged = true;
            }
        }
    }
    if (found.size() > room) return std::nullopt;
    const QRect frame(QPoint(), size);
    for (auto& rect : found) {
        if (rect.width() > maxSide || rect.height() > maxSide) return std::nullopt;
        rect = rect.adjusted(-limits.paddingPx, -limits.paddingPx, limits.paddingPx, limits.paddingPx) & frame;
    }
    std::sort(found.begin(), found.end(), [](const QRect& a, const QRect& b) {
        return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
    });
    return found;
}

} // namespace

std::optional<QVector<QRect>> spotDifference(const QImage& a, const QImage& b,
                                             const QVector<QRect>& known,
                                             const SpotLimits& limits, qreal scale)
{
    if (a.isNull() || a.size() != b.size()) return std::nullopt;
    if (a == b) return QVector<QRect>{};
    const auto first = toComparableFormat(a);
    const auto second = toComparableFormat(b);
    if (first.isNull() || second.isNull() || first.format() != second.format()) return std::nullopt;
    const int width = first.width();
    return groupDifferences(first.size(), known, limits, scale, [&](int y, auto visit) {
        const auto* p = reinterpret_cast<const QRgb*>(first.constScanLine(y));
        const auto* q = reinterpret_cast<const QRgb*>(second.constScanLine(y));
        if (!std::memcmp(p, q, size_t(width) * sizeof(QRgb))) return;
        for (int x = 0; x < width; ++x)
            if (p[x] != q[x]) visit(x);
    });
}

} // namespace snaptray::scrollcapture
