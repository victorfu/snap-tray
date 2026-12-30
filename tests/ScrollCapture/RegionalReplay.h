#pragma once

#include "scrollcapture/RegionalColumn.h"
#include "scrollcapture/RegionalRecovery.h"

namespace snaptray::scrollcapture::regional {

// An intermediate observation may be promoted to the last good frame
// only if its own join is exact and independently position-checked.
struct ReplayResult {
    SeamResult segment;
    QRect viewport;
    QString stopReason;
    bool columnOnly = false;
    bool extended = false;
    bool partial() const { return !segment.image.isNull() && (columnOnly || segment.partial()); }
};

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

struct EdgeEvidence {
    SeamObservation donor;
    SeamObservation confirmation;
};

inline ReplayResult replaySegment(const QImage& first, const QImage& last, int step,
                                  const std::optional<SeamObservation>& middle = {},
                                  const std::optional<EdgeEvidence>& extra = {})
{
    ReplayResult result;
    result.viewport = first.rect();
    if (!step || step <= -first.height() / 2 || step >= first.height() / 2) {
        result.segment.error = QStringLiteral("invalid_step");
        result.stopReason = result.segment.error;
        return result;
    }
    // A supplied intermediate frame is evidence too. Never bypass its
    // inconsistencies with a two-frame retry.
    if (!middle) {
        result.segment = exactPair(first, last, step);
        if (!result.segment.image.isNull()) return result;
    }
    result.segment = verifyRegionalSeam(first, last, step, middle);
    if (result.segment.partial() && extra)
        result.extended = recoverCoveredEdge(result.segment, step, extra->donor, extra->confirmation);
    if (!result.segment.image.isNull()) return result;
    result.stopReason = result.segment.error;
    if (!middle || result.stopReason != QStringLiteral("unverified_motion")) return result;
    const int earlier = middle->shiftFromFirst;
    if (earlier <= (std::min)(0, step) || earlier >= (std::max)(0, step)) return result;
    auto prefix = exactPair(first, middle->frame, earlier);
    if (!prefix.image.isNull()) {
        prefix.trimTop = (std::max)(0, earlier - step);
        prefix.trimBottom = (std::max)(0, step - earlier);
        result.segment = prefix;
    }
    return result;
}

// Separate opt-in scope: hit is in the original viewport. The extra
// observation is used to identify fixed UI, never to fill article pixels.
inline ReplayResult replayArticle(const QImage& first, const QImage& last, int step,
                                  QPoint hit, const SeamObservation& calibration,
                                  const std::optional<SeamObservation>& middle = {})
{
    const qint64 delta = qint64(calibration.shiftFromFirst) - step;
    if (first.size() == last.size() && delta > -last.height() && delta < last.height()
        && ((step > 0 && delta > 0) || (step < 0 && delta < 0))) {
        if (const auto column = detectArticleColumn(first, last, calibration.frame, hit, int(delta))) {
            std::optional<SeamObservation> cropped = std::nullopt;
            if (middle) {
                if (middle->frame.size() != first.size()) {
                    ReplayResult invalid;
                    invalid.segment.error = QStringLiteral("invalid_frame");
                    invalid.stopReason = invalid.segment.error;
                    return invalid;
                }
                cropped = SeamObservation{middle->frame.copy(*column), middle->shiftFromFirst};
            }
            auto result = replaySegment(first.copy(*column), last.copy(*column), step, cropped);
            result.viewport = *column;
            result.columnOnly = true;
            return result;
        }
    }
    ReplayResult result;
    result.segment.error = QStringLiteral("unverified_column");
    result.stopReason = result.segment.error;
    return result;
}

} // namespace snaptray::scrollcapture::regional
