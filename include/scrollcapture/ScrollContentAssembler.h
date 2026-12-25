#pragma once

#include <QImage>
#include <functional>
#include <QRect>
#include <QString>
#include <QVector>

namespace snaptray::scrollcapture {

inline constexpr qint64 kDefaultMaxScrollContentPixels = 64LL * 1024 * 1024;

// Lossless, settled frames of the SAME platform scroll viewport. The caller
// must validate injection, geometry and platform-prior synchronization first.
struct ScrollContentPair {
    QImage before;
    QImage after;
    int shift = 0;
};

struct ScrollContentResult {
    QString error;
    // Physical pixels relative to the original viewport, unchanged for ALL pairs.
    QRect contentRect;
    QImage image;
    QRect endpointRows{}; // Final viewport coordinates, outside the common overlap.
    bool ok() const { return error.isEmpty() && !image.isNull(); }
};

// Incremental overlap constraints with a lossless, bounded in-memory replay
// buffer. The final crop may change until the last pair. Discard on failure.
class ScrollContentStream
{
public:
    explicit ScrollContentStream(qint64 maxPixels = kDefaultMaxScrollContentPixels);
    QString add(const ScrollContentPair& pair);
    // Optional columns for a verified bottom margin. The caller must
    // recheck the returned endpointRows against a live endpoint before use.
    ScrollContentResult finish(const std::function<bool()>& cancelled = {},
                               const QRect& endpointColumns = {}) const;
    // Negative evidence only. False means no majority-height exact
    // rectangle can contain this inclusive span, even with more frames.
    bool mayCoverColumns(int left, int right) const;
    qint64 retainedBytes() const { return m_retained; }
    qsizetype count() const { return m_frames.size(); }

private:
    struct PackedPair {
        // Rebuild before from the preceding after and this exact patch.
        // An empty rectangle denotes identical frames, not missing evidence.
        QRect patchRect;
        QByteArray patch;
        QByteArray after;
        int shift;
    };
    QString append(const ScrollContentPair& pair);
    qint64 m_limit;
    qint64 m_retained = 0;
    qint64 m_shift = 0;
    QVector<PackedPair> m_frames;
    QVector<int> m_requiredTop;
    QImage m_previous;
    QRect m_candidate;
    QString m_error;
};

// Opt-in content-only export. Finds a common rectangle with EXACT overlap in
// every pair, excluding fixed/independently moving content. It never changes
// the supplied shifts, rescales, or promotes whole-frame success. The initial
// frame prefix retains full width (including a title spanning above a sidebar);
// subsequent strips contain only the content rectangle with transparent margins.
// Downward motion only; rejects minority-width/height crops, weak detail,
// moving columns outside the crop, discontinuities between pairs, and outputs
// exceeding the allocation budget.
// Each shift must be positive and less than half the viewport height, preserving
// enough overlap for independent row evidence. Error codes: invalid_input,
// invalid_geometry, color_space_changed, non_positive_shift, shift_too_large, pixel_budget_exceeded,
// allocation_failed, no_common_content_region, discontinuous_capture,
// moving_content_outside_crop, endpoint_overlap_changed, insufficient_content_evidence.
// Failures return a null image.
ScrollContentResult assembleScrollContent(const QVector<ScrollContentPair>& pairs,
                                         qint64 maxOutputPixels = kDefaultMaxScrollContentPixels);

} // namespace snaptray::scrollcapture
