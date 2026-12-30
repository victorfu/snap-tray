#include "scrollcapture/AnimatedSpots.h"

#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QColorSpace>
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
    const auto fresh = std::count_if(found.cbegin(), found.cend(), [&](const QRect& rect) {
        return std::none_of(known.cbegin(), known.cend(),
                            [&](const QRect& spot) { return within(spot, rect, gap); });
    });
    if (fresh > qMax(0, room)) return std::nullopt;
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

std::optional<int> absorbSpots(QVector<QRect>& spots, const QVector<QRect>& found,
                               const SpotLimits& limits, qreal scale)
{
    const int gap = qCeil(limits.mergeGapPt * scale);
    const int maxSide = qFloor(limits.maxSidePt * scale);
    auto merged = spots;
    int added = 0;
    for (const auto& rect : found) {
        const auto spot = std::find_if(merged.begin(), merged.end(),
                                       [&](const QRect& known) { return within(known, rect, gap); });
        if (spot == merged.end()) {
            if (rect.width() > maxSide || rect.height() > maxSide) return std::nullopt;
            merged.append(rect);
            ++added;
            continue;
        }
        *spot |= rect;
        if (spot->width() > maxSide || spot->height() > maxSide) return std::nullopt;
    }
    if (merged.size() > limits.maxSpots) return std::nullopt;
    spots = std::move(merged);
    return added;
}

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

std::optional<JoinExamination> examineJoin(const QImage& previous, const QImage& frame,
                                           const QVector<QRect>& previousSpots,
                                           const QVector<QRect>& frameSpots,
                                           const SpotLimits& limits, qreal scale,
                                           const std::optional<JoinBands>& bands,
                                           const QVector<SpotSample>& beforeInput)
{
    if (previous.isNull() || previous.size() != frame.size()) return std::nullopt;
    const auto before = toComparableFormat(previous);
    const auto after = toComparableFormat(frame);
    if (before.isNull() || after.isNull() || before.format() != after.format()) return std::nullopt;
    const auto estimate = estimateVerticalShift(computeRowHashes(before), computeRowHashes(after));
    const int width = after.width();
    const int height = after.height();
    if (estimate.status != ShiftEstimate::Status::Found || estimate.shift <= 0
        || estimate.shift >= height / 2) return std::nullopt;
    const int shift = estimate.shift;
    const int bodyTop = bands ? bands->leading + bands->leadingShade : 0;
    const int bodyBottom = bands ? height - bands->trailing - bands->trailingShade : height;
    if (bodyBottom - bodyTop <= shift) return std::nullopt;
    JoinExamination result;
    result.shift = shift;
    // Where a spot that moved with the page lies now.
    QVector<QRect> moving;
    if (bands) {
        result.expected = carrySpots(previousSpots, shift, bodyTop, bodyBottom, after.size());
        for (const auto& spot : std::as_const(result.expected))
            if (spot.top() >= bodyTop && spot.bottom() < bodyBottom) moving.append(spot);
    } else {
        for (const auto& spot : previousSpots) {
            // Before bands are measured, keep a spot in place only if the
            // rest of its rows stayed fixed. Never spend one observation twice.
            const auto clipped = spot & after.rect();
            if (clipped.isEmpty()) continue;
            bool stationary = clipped.bottom() < shift && clipped.width() < width;
            for (int y = clipped.top(); stationary && y <= clipped.bottom(); ++y) {
                const auto* a = reinterpret_cast<const QRgb*>(before.constScanLine(y));
                const auto* b = reinterpret_cast<const QRgb*>(after.constScanLine(y));
                stationary = std::equal(a, a + clipped.left(), b)
                    && std::equal(a + clipped.right() + 1, a + width, b + clipped.right() + 1);
            }
            if (stationary) {
                result.expected.append(clipped);
                continue;
            }
            const auto moved = spot.translated(0, -shift) & after.rect();
            if (moved.isEmpty()) continue;
            result.expected.append(moved);
            moving.append(moved);
        }
    }
    // A spot confirmed while settling can already be off against an
    // identical background on the first join, before bands are known.
    for (const auto& spot : frameSpots)
        if (spot.top() >= bodyTop && spot.bottom() < bodyBottom) moving.append(spot);
    const auto expectedAt = [&](int x, int y) {
        return std::any_of(moving.cbegin(), moving.cend(), [&](const QRect& spot) { return spot.contains(x, y); });
    };
    // A row that scrolled into view is new content, unless nearly all of it
    // equals the row above it in time: then it lies in a fixed footer.
    constexpr int kBandRowDivisor = 8;
    const auto evidence = result.expected + frameSpots;
    QVector<bool> touched(evidence.size(), false);
    auto found = groupDifferences(after.size(), {}, limits, scale, [&](int y, auto unknown) {
        // Separate unsupported pixels before grouping. Otherwise a nearby
        // static change can inherit a dot's evidence through the merge gap.
        const auto visit = [&](int x) {
            for (qsizetype i = 0; i < evidence.size(); ++i) {
                if (!evidence[i].contains(x, y)) continue;
                touched[i] = true;
                return;
            }
            result.unexplained.append(QPoint(x, y));
            unknown(x);
        };
        const auto* now = reinterpret_cast<const QRgb*>(after.constScanLine(y));
        const auto* still = reinterpret_cast<const QRgb*>(before.constScanLine(y));
        if (bands) {
            const bool inBand = y < bands->leading || y >= height - bands->trailing;
            if (!inBand && (y < bodyTop || y >= bodyBottom)) return;
            if (inBand) {
                if (bands->changing) return;
                for (int x = 0; x < width; ++x)
                    if (now[x] != still[x]) visit(x);
                return;
            }
            if (y >= bodyBottom - shift) return;
        } else if (y >= height - shift) {
            int changed = 0;
            for (int x = 0; x < width; ++x) changed += now[x] != still[x];
            if (changed > width / kBandRowDivisor) return;
            for (int x = 0; x < width; ++x)
                if (now[x] != still[x]) visit(x);
            return;
        }
        const auto* moved = reinterpret_cast<const QRgb*>(before.constScanLine(y + shift));
        if (!std::memcmp(now, moved, size_t(width) * sizeof(QRgb))) return;
        const int sourceY = y + shift;
        const auto* atSource = reinterpret_cast<const QRgb*>(after.constScanLine(sourceY));
        // Inside the overlap the old location has a known page background.
        // If it matches, a blink into that background is not a floating button.
        const auto* pageAtSource = sourceY < bodyBottom - shift
            ? reinterpret_cast<const QRgb*>(before.constScanLine(sourceY + shift)) : nullptr;
        for (int x = 0; x < width; ++x) {
            // Transparent corners are outside the visible overlap. The
            // strict join still checks the visible pixels on these rows.
            if (now[x] == moved[x] || !qAlpha(now[x]) || !qAlpha(moved[x])) continue;
            const bool expected = expectedAt(x, y);
            if (expected && (!pageAtSource || atSource[x] != pageAtSource[x])) {
                const QPoint source(x, sourceY);
                // In new rows there is no earlier page pixel for the old
                // location. Look for the sampled phase at the destination.
                // A blink into unchanged background is only consistent
                // when the old location also shows that background.
                const auto ambiguousMotion = [&](const SpotSample& sample) {
                    if (!sample.rect.contains(source)) return false;
                    if (sample.pixels.pixel(source - sample.rect.topLeft()) != now[x]) return true;
                    if (now[x] == still[x]) return atSource[x] != now[x];
                    return atSource[x] == now[x]; // The phase appears twice.
                };
                // In the overlap, a different phase needs its own probe.
                // A pulse there cannot also authorize the shifted copy.
                const bool pulsingInPlace =
                    std::any_of(previousSpots.cbegin(), previousSpots.cend(), [&](const QRect& spot) {
                        return spot.contains(source);
                    })
                    && std::any_of(frameSpots.cbegin(), frameSpots.cend(), [&](const QRect& spot) {
                        return spot.contains(source) && !spot.contains(x, y);
                    });
                if (pulsingInPlace || (atSource[x] == moved[x] && moved[x] != still[x])
                    || (!pageAtSource && std::any_of(beforeInput.cbegin(), beforeInput.cend(), ambiguousMotion))) {
                    result.floating = true;
                    return;
                }
            }
            if (now[x] != still[x] || expected) visit(x);
        }
    });
    if (result.floating) return result;
    if (!found) return std::nullopt;
    const int maxSide = qFloor(limits.maxSidePt * scale);
    for (qsizetype i = 0; i < evidence.size(); ++i) {
        if (!touched[i]) continue;
        const auto rect = evidence[i] & after.rect();
        if (rect.width() > maxSide || rect.height() > maxSide) return std::nullopt;
        result.spots.append({rect, true});
    }
    for (const auto& rect : *found) result.spots.append({rect, false});
    return result;
}

QImage freezeSpots(const QImage& previous, const QImage& frame,
                   const QVector<QRect>& rects, const QVector<bool>& inPlace, int shift,
                   const QRect& body)
{
    QImage frozen = frame.convertToFormat(QImage::Format_ARGB32);
    const auto source = previous.convertToFormat(QImage::Format_ARGB32);
    if (frozen.isNull() || source.isNull() || frozen.size() != source.size() || !frozen.bits()) return {};
    frozen.setColorSpace(frame.colorSpace());
    const QRect visible = body & frame.rect();
    const QRect overlap = visible & visible.translated(0, -shift);
    for (qsizetype i = 0; i < rects.size(); ++i) {
        const int offset = i < inPlace.size() && inPlace[i] ? 0 : shift;
        const auto rect = rects[i] & (offset ? overlap : frozen.rect());
        for (int y = rect.top(); y <= rect.bottom(); ++y) {
            auto* to = reinterpret_cast<QRgb*>(frozen.scanLine(y));
            const auto* from = reinterpret_cast<const QRgb*>(source.constScanLine(y + offset));
            // A transparent pixel is a masked window corner.
            for (int x = rect.left(); x <= rect.right(); ++x)
                if (qAlpha(from[x])) to[x] = from[x];
        }
    }
    return frozen;
}

QVector<QRect> carrySpots(const QVector<QRect>& spots, int shift, int bodyTop, int bodyBottom,
                          const QSize& frame)
{
    QVector<QRect> carried;
    const QRect bounds(QPoint(), frame);
    const QRect body = bounds & QRect(0, bodyTop, frame.width(), bodyBottom - bodyTop);
    for (const auto& spot : spots) {
        const auto moving = spot & body;
        const auto moved = moving.isEmpty() ? spot & bounds : moving.translated(0, -shift) & body;
        if (!moved.isEmpty()) carried.append(moved);
    }
    return carried;
}

} // namespace snaptray::scrollcapture
