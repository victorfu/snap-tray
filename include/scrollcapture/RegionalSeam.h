#pragma once

#include "RegionalDisplacement.h"
#include "StationaryOverlay.h"
#include "scrollcapture/AnimatedSpots.h"
#include "scrollcapture/ScrollContentAssembler.h"

#include <QColorSpace>
#include <QHash>
#include <cstring>

namespace snaptray::scrollcapture::regional {

// Inputs must be settled, opaque captures of the same moving
// viewport, with fixed chrome already excluded. The middle observation is
// evidence, never an output pixel source or the test's reference image.
struct SeamObservation {
    QImage frame;
    int shiftFromFirst = 0; // Signed physical pixels, strictly between the two offsets.
};

struct SeamResult {
    QString error;
    QImage image; // A segment in reading order, with no claim about endpoints.
    QVector<int> cut; // Single-seam path only. Overlay joins may switch donors twice.
    QVector<QRect> overlays; // Viewport-relative, including padding.
    int trimTop = 0;
    int trimBottom = 0;
    QSet<QPoint> obscured; // Exact stationary pixels, excluding rectangle padding.
    // Earlier visible pixels now hidden by the final control, in the
    // last viewport's coordinates. Never retain an extra full frame.
    QHash<QPoint, QRgb> edgeEvidence;
    bool disputedEdge = false;
    // Distance needed to reveal the control. The withheld output can be
    // larger because it also excludes rows without a clean witness.
    int revealRows = 0;
    bool partial() const { return trimTop || trimBottom; }

    void checkDeferredRows(const QImage& middle, const QImage& last, int delta,
                           const QSet<QPoint>& hiddenInMiddle)
    {
        const int height = last.height();
        const int first = delta > 0 ? height - trimBottom : -delta;
        const int stop = delta > 0 ? height - delta : trimTop;
        for (int y = first; y < stop; ++y) {
            const auto* earlier = reinterpret_cast<const QRgb*>(middle.constScanLine(y + delta));
            const auto* later = reinterpret_cast<const QRgb*>(last.constScanLine(y));
            for (int x = 0; x < last.width(); ++x) {
                const QPoint point(x, y);
                const bool hidden = obscured.contains(point);
                if (!hidden && earlier[x] == later[x]) continue;
                if (hiddenInMiddle.contains(QPoint(x, y + delta))) continue;
                if (hidden) edgeEvidence.insert(point, earlier[x]);
                else {
                    disputedEdge = true;
                    return;
                }
            }
        }
    }
};

// Only publish rows shared by two unobstructed views. The new part
// starts at the previous viewport's end. Stop before the witness runs
// out or enters a control, regardless of the colours in the last view.
inline int witnessedTrim(const QVector<QRect>& controls, int height, int step,
                         int intermediate, int reveal, bool up)
{
    if (!reveal) return 0;
    int extension = (std::min)(step - reveal, intermediate);
    for (const auto& rect : controls) {
        const int first = up ? height - 1 - rect.bottom() : rect.top();
        const int last = up ? height - 1 - rect.top() : rect.bottom();
        if (last >= height - intermediate)
            extension = (std::min)(extension, first - (height - intermediate));
    }
    return step - (std::max)(0, extension);
}

// Use the strict full-row path first. A grid disagreement never authorizes
// a mismatched overlap, and a reported step alone cannot prove alignment.
inline SeamResult exactPair(const QImage& first, const QImage& last, int step)
{
    SeamResult result;
    result.error = QStringLiteral("not_exact");
    if (first.isNull() || first.size() != last.size() || first.format() != last.format()
        || first.colorSpace() != last.colorSpace() || first.devicePixelRatio() != last.devicePixelRatio()
        || (first.format() != QImage::Format_RGB32 && first.format() != QImage::Format_ARGB32)
        || !step || step <= -first.height() / 2 || step >= first.height() / 2
        || qint64(first.width()) * (first.height() + qint64(qAbs(step))) > kDefaultMaxScrollContentPixels)
        return result;
    const auto& top = step > 0 ? first : last;
    const auto& bottom = step > 0 ? last : first;
    const int travel = qAbs(step);
    const auto a = computeRowHashes(top);
    const auto b = computeRowHashes(bottom);
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto motion = estimateVerticalShift(a, b, options);
    if (motion.status != ShiftEstimate::Status::Found || motion.shift != travel) return result;
    for (int other = 1; other < top.height() / 2; ++other) {
        if (other != travel && std::equal(a.cbegin() + other, a.cend(), b.cbegin())) return result;
    }
    const auto assembled = assembleScrollContent({{top, bottom, travel}});
    if (!assembled.ok() || assembled.contentRect != top.rect()
        || assembled.image.size() != QSize(top.width(), top.height() + travel)) return result;
    for (int y = 0; y < assembled.image.height(); ++y) {
        const auto* pixels = reinterpret_cast<const QRgb*>(assembled.image.constScanLine(y));
        if (std::any_of(pixels, pixels + top.width(), [](QRgb pixel) { return qAlpha(pixel) != 255; }))
            return result;
    }
    result.image = assembled.image.convertToFormat(top.format());
    if (result.image.isNull()) return result;
    result.image.setColorSpace(top.colorSpace());
    result.image.setDevicePixelRatio(top.devicePixelRatio());
    result.error.clear();
    return result;
}

namespace seam {

inline bool matches(const QImage& a, const QImage& b, const QRect& area)
{
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const auto* p = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const auto* q = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        if (std::memcmp(p + area.left(), q + area.left(), area.width() * sizeof(QRgb)))
            return false;
    }
    return true;
}

// A cut can move at most one row between columns. Propagate the reachable
// interval left to right, then trace back a path near the overlap centre.
inline QVector<int> findCut(const QImage& top, const QImage& bottom, const QImage& middle,
                            const QVector<QRect>& spots, int guard)
{
    const int width = top.width();
    QVector<int> low(width, guard), high(width, top.height() - guard);
    for (const QRect& spot : spots) {
        // The entire padded region must agree with one observation. Do not
        // mix two animation phases inside a single spot.
        const bool useTop = matches(top, middle, spot);
        if (!useTop && !matches(bottom, middle, spot)) return {};
        for (int x = spot.left(); x <= spot.right(); ++x) {
            if (useTop) low[x] = (std::max)(low[x], spot.bottom() + 1);
            else high[x] = (std::min)(high[x], spot.top());
        }
    }
    for (int x = 0; x < width; ++x) {
        if (x) {
            low[x] = (std::max)(low[x], low[x - 1] - 1);
            high[x] = (std::min)(high[x], high[x - 1] + 1);
        }
        if (low[x] > high[x]) return {};
    }
    QVector<int> cut(width);
    for (int x = width - 1; x >= 0; --x) {
        const int target = x == width - 1 ? top.height() / 2 : cut[x + 1];
        cut[x] = std::clamp(target, low[x], high[x]);
        if (!matches(top, bottom, QRect(x, cut[x] - guard, 1, 2 * guard))) return {};
    }
    return cut;
}

} // namespace seam

// A two-frame hint can defer loose band inference, never authorize a join.
inline bool looksStationary(const QImage& before, const QImage& after,
                            const SpotLimits& limits, qreal scale)
{
    const auto motion = estimateRegionalMotion(before, after);
    if (motion.status != RegionalMotion::Status::Candidate) return false;
    const int step = motion.support.firstKey();
    if (step <= 0) return false;
    const int rows = before.height() - step;
    const auto differences = spotDifference(before.copy(0, step, before.width(), rows),
                                             after.copy(0, 0, after.width(), rows), {}, limits, scale);
    if (!differences) return false;
    for (const auto& area : *differences) {
        int fixedRows = 0;
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                if (before.pixel(x, y + step) == after.pixel(x, y)) continue;
                if (before.pixel(x, y + step) == after.pixel(x, y + step)
                    || before.pixel(x, y) == after.pixel(x, y)) {
                    ++fixedRows;
                    break;
                }
            }
        }
        if (fixedRows >= ShiftEstimatorOptions{}.minDistinctMatches) return true;
    }
    return false;
}

inline SeamResult verifyRegionalSeam(const QImage& first, const QImage& second,
                                      std::optional<int> measuredShift = {},
                                      const std::optional<SeamObservation>& observation = {})
{
    const auto reject = [](const char* reason) {
        return SeamResult{QString::fromLatin1(reason), {}, {}, {}, 0, 0, {}, {}};
    };
    const int width = first.width();
    const int height = first.height();
    const auto compatible = [&](const QImage& frame) {
        return frame.size() == first.size() && frame.format() == first.format()
            && frame.colorSpace() == first.colorSpace()
            && frame.devicePixelRatio() == first.devicePixelRatio();
    };
    if (first.isNull() || !compatible(second) || (observation && !compatible(observation->frame))
        || (first.format() != QImage::Format_RGB32 && first.format() != QImage::Format_ARGB32)
        || qint64(width) * height > kDefaultMaxScrollContentPixels)
        return reject("invalid_frame");

    using Status = RegionalMotion::Status;
    const auto motion = estimateRegionalMotion(first, second, measuredShift);
    if (motion.status != Status::Candidate) return reject("unverified_motion");
    const int signedShift = motion.support.firstKey();
    const int shift = qAbs(signedShift);
    if (qint64(width) * (height + shift) > kDefaultMaxScrollContentPixels)
        return reject("pixel_budget_exceeded");
    const auto& upper = signedShift > 0 ? first : second;
    const auto& lower = signedShift > 0 ? second : first;
    const int overlap = height - shift;
    const auto a = upper.copy(0, shift, width, overlap);
    const auto b = lower.copy(0, 0, width, overlap);
    const SpotLimits limits;
    const auto spots = spotDifference(a, b, {}, limits, first.devicePixelRatio());
    if (!spots) return reject("difference_limit");

    int middleOffset = 0;
    seam::StationaryOverlay overlay;
    if (observation) {
        const int delta = observation->shiftFromFirst;
        if (delta <= (std::min)(0, signedShift) || delta >= (std::max)(0, signedShift))
            return reject("observation_motion");
        middleOffset = delta - (std::min)(0, signedShift);
        if (!spots->isEmpty())
            overlay = seam::locateOverlay(upper, observation->frame, lower, shift, middleOffset, *spots, limits.paddingPx);
        const auto policy = overlay.bounds.isEmpty() ? DuplicatePolicy::Veto
                                                     : DuplicatePolicy::CheckExposedCopies;
        if (estimateRegionalMotion(first, observation->frame, delta, policy).status != Status::Candidate
            || estimateRegionalMotion(observation->frame, second, signedShift - delta, policy).status != Status::Candidate)
            return reject("observation_motion");
    } else if (!spots->isEmpty()) {
        return reject("missing_observation");
    }

    QVector<int> cut(width, overlap / 2);
    if (!spots->isEmpty() && overlay.bounds.isEmpty()) {
        if (seam::hasFixedEdge(upper, observation->frame, lower, shift, *spots))
            return reject("unverified_overlay");
        const auto middle = observation->frame.copy(0, shift - middleOffset, width, overlap);
        if (middle.isNull()) return reject("allocation_failed");
        cut = seam::findCut(a, b, middle, *spots, limits.paddingPx);
        if (cut.isEmpty()) return reject("no_verified_cut");
    }

    const bool up = signedShift < 0;
    const int reveal = up ? overlay.trimTop : overlay.trimBottom;
    const int trim = witnessedTrim(overlay.bounds, height, shift, up ? shift - middleOffset : middleOffset,
                                   reveal, up);
    if (up) overlay.trimTop = trim;
    else overlay.trimBottom = trim;
    const int start = overlay.trimTop;
    const int end = height + shift - overlay.trimBottom;
    if (end - start <= height) return reject("no_visible_extension");
    QImage output(width, end - start, first.format());
    if (output.isNull()) return reject("allocation_failed");
    output.setColorSpace(first.colorSpace());
    output.setDevicePixelRatio(first.devicePixelRatio());
    std::transform(cut.cbegin(), cut.cend(), cut.begin(), [shift](int row) { return row + shift; });
    const auto [lowest, highest] = std::minmax_element(cut.cbegin(), cut.cend());
    const size_t rowBytes = size_t(width) * sizeof(QRgb);
    for (int y = start; y < end; ++y) {
        auto* out = reinterpret_cast<QRgb*>(output.scanLine(y - start));
        if (y < *lowest) {
            std::memcpy(out, upper.constScanLine(y), rowBytes);
        } else if (y >= *highest) {
            std::memcpy(out, lower.constScanLine(y - shift), rowBytes);
        } else {
            const auto* p = reinterpret_cast<const QRgb*>(upper.constScanLine(y));
            const auto* q = reinterpret_cast<const QRgb*>(lower.constScanLine(y - shift));
            for (int x = 0; x < width; ++x) out[x] = y < cut.at(x) ? p[x] : q[x];
        }
        // At a fixed control use the unobstructed endpoint, never the
        // intermediate frame. Every replacement must match that witness.
        for (const auto& rect : overlay.bounds) {
            const bool useLower = y >= rect.top() && y <= rect.bottom();
            const bool useUpper = y - shift >= rect.top() && y - shift <= rect.bottom();
            if (!useLower && !useUpper) continue;
            if (y < shift || y >= height) return reject("covered_endpoint");
            const auto* source = useLower ? lower.constScanLine(y - shift) : upper.constScanLine(y);
            std::memcpy(out + rect.left(), source + rect.left() * sizeof(QRgb),
                        rect.width() * sizeof(QRgb));
        }
        if (output.hasAlphaChannel()
            && std::any_of(out, out + width, [](QRgb pixel) { return qAlpha(pixel) != 255; }))
            return reject("masked_pixels");
        const int middleRow = y - middleOffset;
        if (observation && middleRow >= 0 && middleRow < height) {
            const auto* witness = reinterpret_cast<const QRgb*>(observation->frame.constScanLine(middleRow));
            if (std::memcmp(out, witness, rowBytes) == 0) continue;
            for (int x = 0; x < width; ++x) {
                if (out[x] != witness[x] && !overlay.repeated.contains(QPoint(x, middleRow)))
                    return reject("observation_mismatch");
            }
        }
    }
    SeamResult result{{}, output, cut, overlay.bounds, overlay.trimTop, overlay.trimBottom, overlay.repeated, {}};
    if (!overlay.bounds.isEmpty()) {
        result.revealRows = reveal;
        result.cut.clear();
        // The middle-frame exemption is not proof that a translucent or
        // disappearing control still hides this pixel in the last frame.
        result.obscured.removeIf([&](QPoint p) { return upper.pixel(p) != lower.pixel(p); });
        result.checkDeferredRows(observation->frame, second, signedShift - observation->shiftFromFirst,
                                 overlay.repeated);
        // Withholding more of the edge must not turn a witnessed change
        // outside the original control band into an acceptable join.
        if (result.disputedEdge && trim > reveal) return reject("observation_mismatch");
    }
    return result;
}

} // namespace snaptray::scrollcapture::regional
