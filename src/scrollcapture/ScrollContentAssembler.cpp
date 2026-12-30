#include "scrollcapture/ScrollContentAssembler.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QColorSpace>

#include <algorithm>
#include <cstring>
#include <limits>
#include <new>

namespace snaptray::scrollcapture {
namespace {
constexpr int kBytesPerPixel = sizeof(QRgb);

ScrollContentResult fail(const char* reason)
{
    ScrollContentResult result;
    result.error = QLatin1String(reason);
    return result;
}

QRect largestCommonRegion(const QVector<int>& requiredTop, const QSize& size,
                          const QRect& widen = {}, bool keepTop = false)
{
    // A missing constraint map means every compared pixel agreed.
    if (requiredTop.isEmpty()) return QRect(QPoint(), size);
    const int width = size.width();
    const int height = size.height();
    // Largest valid rectangle via histogram stacks, O(width * height).
    // Require a majority of BOTH viewport dimensions, not a lucky tiny patch.
    QRect region;
    qint64 bestArea = 0;
    QVector<int> heights(width + 1, 0);
    QVector<int> tops(width, 0);
    QVector<int> stack;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            tops[x] = std::max(tops[x], requiredTop[y * width + x]);
            heights[x] = y - tops[x] + 1;
        }
        stack.clear();
        for (int x = 0; x <= width; ++x) {
            while (!stack.isEmpty() && heights[stack.last()] > heights[x]) {
                const int h = heights[stack.takeLast()];
                const int left = stack.isEmpty() ? 0 : stack.last() + 1;
                const int w = x - left;
                const qint64 area = qint64(w) * h;
                if (w <= width / 2 || h <= height / 2) continue;
                if (!widen.isEmpty()) {
                    // Keep the initial prefix and every previously covered column.
                    const bool anchored = keepTop ? y - h + 1 == widen.top() && y < widen.bottom()
                                                  : y == widen.bottom();
                    if (!anchored || left > widen.left() || x <= widen.right()
                        || w <= widen.width() || w < region.width()) continue;
                }
                const bool wider = !widen.isEmpty() && w > region.width();
                if (wider || area > bestArea) {
                    region = QRect(left, y - h + 1, w, h);
                    bestArea = area;
                }
            }
            stack.append(x);
        }
    }
    return region;
}

struct ReplayFailure { const char* reason; };

struct PairSource {
    qsizetype count;
    std::function<ScrollContentPair(qsizetype)> read;
};

bool omitsMovingColumns(const PairSource& pairs, const QRect& region, int width)
{
    constexpr int kStripWidth = 32;
    struct Strip {
        QRect rect;
        qsizetype matching = 0;
        bool exactThroughout = true;
        bool observedChange = false;
    };
    QVector<Strip> strips;
    for (const QRect& side : {QRect(0, region.top(), region.left(), region.height()),
                              QRect(region.right() + 1, region.top(), width - region.right() - 1, region.height())}) {
        for (int x = side.left(); x <= side.right(); x += kStripWidth) {
            strips.append(Strip{QRect(x, side.top(), std::min(kStripWidth, side.right() - x + 1), side.height())});
        }
    }
    if (strips.isEmpty()) return false;
    // Decode each pair once per pass, regardless of the number of side strips.
    for (qsizetype i = 0; i < pairs.count; ++i) {
        const auto pair = pairs.read(i);
        for (auto& strip : strips) {
            const auto before = computeRowHashes(pair.before.copy(strip.rect));
            const auto after = computeRowHashes(pair.after.copy(strip.rect));
            if (before.size() != region.height() || after.size() != region.height())
                throw ReplayFailure{"allocation_failed"};
            const auto motion = estimateVerticalShift(before, after);
            int changed = 0;
            int aligned = 0;
            for (int y = 0; y + pair.shift < before.size(); ++y) {
                if (before[y + pair.shift] != after[y]) strip.exactThroughout = false;
                if (before[y] == after[y]) continue;
                ++changed;
                if (before[y + pair.shift] == after[y]) ++aligned;
            }
            const bool enough = changed >= ShiftEstimatorOptions{}.minDistinctMatches;
            strip.observedChange |= enough;
            if ((motion.status == ShiftEstimate::Status::Found && motion.shift == pair.shift)
                || (enough && aligned == changed)) {
                if (++strip.matching > pairs.count / 2) return true;
            }
        }
    }
    // A short final step can break the symmetry of periodic icons. Repeated
    // rows may veto dropping a strip, never establish a displacement.
    return std::any_of(strips.cbegin(), strips.cend(), [](const Strip& strip) {
        return strip.exactThroughout && strip.observedChange;
    });
}

// A mismatch at y forces the crop top below y only when its bottom
// includes y + shift. Zero shift describes continuity between pairs.
bool constrain(QVector<int>& requiredTop, const QImage& before, const QImage& after, int shift,
               const QRect& candidate = {}, QRect* changes = nullptr)
{
    bool invalidated = candidate.isEmpty();
    const int width = before.width();
    for (int y = 0; y < before.height() - shift; ++y) {
        const auto* a = reinterpret_cast<const QRgb*>(before.constScanLine(y + shift));
        const auto* b = reinterpret_cast<const QRgb*>(after.constScanLine(y));
        if (std::memcmp(a, b, size_t(width) * kBytesPerPixel) == 0) continue;
        // Avoid allocating and detaching a viewport-sized vector on
        // every speculative copy of the stream for ordinary exact pages.
        if (requiredTop.isEmpty()) requiredTop.fill(0, qsizetype(width) * before.height());
        int left = 0;
        int right = width - 1;
        while (left < right && a[left] == b[left]) ++left;
        while (right > left && a[right] == b[right]) --right;
        if (changes) *changes |= QRect(left, y, right - left + 1, 1);
        for (int x = left; x <= right; ++x) {
            if (a[x] != b[x]) {
                if (!invalidated && y >= candidate.top() && y + shift <= candidate.bottom()
                    && x >= candidate.left() && x <= candidate.right()) invalidated = true;
                auto& top = requiredTop[(y + shift) * width + x];
                top = std::max(top, y + 1);
            }
        }
    }
    return invalidated;
}

ScrollContentResult render(const PairSource& pairs, const QVector<int>& requiredTop,
                           const QSize& size, qint64 totalShift, qint64 maxOutputPixels,
                           const QColorSpace& colorSpace, const QRect& endpointColumns = {})
{
    const int width = size.width();
    QRect region = largestCommonRegion(requiredTop, size);
    if (region.isEmpty()) return fail("discontinuous_capture");
    const int prefixHeight = region.bottom() + 1;
    if (omitsMovingColumns(pairs, region, width)) {
        QRect wider = largestCommonRegion(requiredTop, size, region);
        if (wider.isEmpty()) {
            // A defect below the seam can leave a wider exact rectangle
            // anchored at the original top. Both ends must be verified below.
            wider = largestCommonRegion(requiredTop, size, region, true);
        }
        if (wider.isEmpty()) return fail("moving_content_outside_crop");
        // The full-width prefix is already part of the output. A transient
        // obstruction there cannot be repaired by shortening later overlaps.
        const auto first = pairs.read(0);
        if (wider.bottom() < region.bottom()) {
            // Rounded corners can be outside the new overlap but inside
            // the original prefix. Extend only across columns proven there.
            const auto a = first.before.convertToFormat(QImage::Format_ARGB32);
            const auto b = first.after.convertToFormat(QImage::Format_ARGB32);
            if (a.isNull() || b.isNull()) return fail("allocation_failed");
            const auto matches = [&](int x) {
                for (int y = region.top(); y + first.shift <= region.bottom(); ++y) {
                    if (a.pixel(x, y + first.shift) != b.pixel(x, y)) return false;
                }
                return true;
            };
            int left = region.left();
            int right = region.right();
            while (left > wider.left() && matches(left - 1)) --left;
            while (right < wider.right() && matches(right + 1)) ++right;
            wider.setLeft(left);
            wider.setRight(right);
            if (wider.width() <= region.width()) return fail("moving_content_outside_crop");
        }
        const QRect prefix(wider.left(), region.top(), wider.width(), region.height());
        const QRect overlap = prefix.adjusted(0, 0, 0, -first.shift);
        const auto before = first.before.copy(overlap.translated(0, first.shift)).convertToFormat(QImage::Format_ARGB32);
        const auto after = first.after.copy(overlap).convertToFormat(QImage::Format_ARGB32);
        if (before.isNull() || after.isNull()) return fail("allocation_failed");
        if (before != after || omitsMovingColumns(pairs, wider, width)
            || omitsMovingColumns(pairs, prefix, width)) {
            return fail("moving_content_outside_crop");
        }
        region = wider;
    }
    // Keep the initial page header/title at its full width. Cropping that to
    // the later body column can cut text spanning above the sidebar. Only the
    // newly revealed content is appended; excluded columns remain transparent.
    const int tail = prefixHeight - region.bottom() - 1;
    if (tail > totalShift) return fail("moving_content_outside_crop");
    QRect endpoint;
    if (!endpointColumns.isEmpty() && prefixHeight < size.height()) {
        endpoint = QRect(endpointColumns.x(), prefixHeight, endpointColumns.width(), size.height() - prefixHeight);
        // Only rows unique to the final observation can be added. Never
        // bypass overlap checks or widen into an unverified side strip.
        if (endpoint.width() <= width / 2 || endpoint.left() < region.left()
            || endpoint.right() > region.right() || endpoint.height() > pairs.read(pairs.count - 1).shift)
            return fail("unverified_endpoint_rows");
    }
    const qint64 outputHeight = qint64(prefixHeight) + totalShift + endpoint.height();
    if (outputHeight > std::numeric_limits<int>::max()
        || outputHeight * width > maxOutputPixels) {
        return fail("pixel_budget_exceeded");
    }
    ScrollContentResult result;
    result.contentRect = region;
    result.endpointRows = endpoint;
    result.image = QImage(width, int(outputHeight), QImage::Format_ARGB32);
    if (result.image.isNull()) return fail("allocation_failed");
    result.image.setColorSpace(colorSpace);
    result.image.fill(Qt::transparent);
    int destinationY = 0;
    const auto append = [&](const QImage& source, int top, int rows, int left, int columns) {
        const auto image = source.convertToFormat(QImage::Format_ARGB32);
        if (image.isNull()) return false;
        for (int y = top; y < top + rows; ++y) {
            std::memcpy(result.image.scanLine(destinationY++) + qsizetype(left) * kBytesPerPixel,
                        image.constScanLine(y) + qsizetype(left) * kBytesPerPixel,
                        size_t(columns) * kBytesPerPixel);
        }
        return true;
    };
    // With a raised seam, the first/last frames cover rows outside the
    // common overlap. Every other observation of those endpoint rows must
    // agree, including the newly recovered columns and inter-pair seams.
    const auto first = tail ? pairs.read(0).before : QImage{};
    const auto last = tail ? pairs.read(pairs.count - 1).after : QImage{};
    const auto agreesWithEnds = [&](const QImage& frame, int offset) {
        const QRect body(region.x(), region.y(), region.width(), region.height() + tail);
        const auto agrees = [&](const QImage& anchor, int anchorOffset) {
            const auto shared = body.translated(0, anchorOffset).intersected(body.translated(0, offset));
            if (shared.isEmpty()) return true;
            const auto a = anchor.copy(shared.translated(0, -anchorOffset)).convertToFormat(QImage::Format_ARGB32);
            const auto b = frame.copy(shared.translated(0, -offset)).convertToFormat(QImage::Format_ARGB32);
            return !a.isNull() && !b.isNull() && a == b;
        };
        return agrees(first, 0) && agrees(last, int(totalShift));
    };
    int offset = 0;
    QImage previous;
    // Independently demand unique row evidence and exact cropped overlap.
    // Also reject content changes between the last settled and next start frame.
    for (qsizetype i = 0; i < pairs.count; ++i) {
        const auto pair = pairs.read(i);
        const auto crop = [&](const QImage& frame) {
            return (region == frame.rect() ? frame : frame.copy(region)).convertToFormat(QImage::Format_ARGB32);
        };
        const auto before = crop(pair.before);
        const auto after = crop(pair.after);
        if (before.isNull() || after.isNull()) return fail("allocation_failed");
        if (!previous.isNull() && previous != before) return fail("discontinuous_capture");
        ShiftEstimatorOptions options;
        options.expectedShift = pair.shift;
        options.searchRadius = 0;
        options.minMatchRatio = 1.0;
        const auto estimate = estimateVerticalShift(computeRowHashes(before), computeRowHashes(after), options);
        if (estimate.status != ShiftEstimate::Status::Found || estimate.shift != pair.shift) {
            return fail("insufficient_content_evidence");
        }
        previous = after;
        if (i == 0 && !append(pair.before, 0, prefixHeight, 0, width)) return fail("allocation_failed");
        if (tail && (!agreesWithEnds(pair.before, offset) || !agreesWithEnds(pair.after, offset + pair.shift)))
            return fail("endpoint_overlap_changed");
        offset += pair.shift;
        // The full initial prefix may already contain some of this strip.
        const int rows = std::max(0, region.bottom() + 1 + offset - destinationY);
        if (rows && !append(pair.after, region.bottom() + 1 - rows, rows, region.x(), region.width()))
            return fail("allocation_failed");
    }
    if (tail && !append(last, region.bottom() + 1, tail, region.x(), region.width()))
        return fail("allocation_failed");
    if (!endpoint.isEmpty() && !append(pairs.read(pairs.count - 1).after, endpoint.y(),
                                       endpoint.height(), endpoint.x(), endpoint.width()))
        return fail("allocation_failed");
    return result;
}

ScrollContentResult assemble(const QVector<ScrollContentPair>& pairs, qint64 maxOutputPixels)
{
    if (pairs.isEmpty() || pairs.first().before.isNull() || maxOutputPixels <= 0) {
        return fail("invalid_input");
    }
    const QSize size = pairs.first().before.size();
    const int width = size.width();
    const int height = size.height();
    if (qint64(width) * height > std::min<qint64>(maxOutputPixels, std::numeric_limits<int>::max())) {
        return fail("pixel_budget_exceeded");
    }
    qint64 totalShift = 0;
    for (const auto& pair : pairs) {
        if (pair.before.size() != size || pair.after.size() != size) {
            return fail("invalid_geometry");
        }
        if (pair.before.colorSpace() != pairs.first().before.colorSpace()
            || pair.after.colorSpace() != pair.before.colorSpace()) return fail("color_space_changed");
        if (pair.shift <= 0) return fail("non_positive_shift");
        if (pair.shift >= height / 2) return fail("shift_too_large");
        totalShift += pair.shift;
    }
    QVector<int> requiredTop;
    for (const auto& pair : pairs) {
        const auto before = pair.before.convertToFormat(QImage::Format_ARGB32);
        const auto after = pair.after.convertToFormat(QImage::Format_ARGB32);
        if (before.isNull() || after.isNull()) return fail("allocation_failed");
        constrain(requiredTop, before, after, pair.shift);
    }
    if (largestCommonRegion(requiredTop, size).isEmpty()) return fail("no_common_content_region");
    for (qsizetype i = 1; i < pairs.size(); ++i) {
        const auto previous = pairs[i - 1].after.convertToFormat(QImage::Format_ARGB32);
        const auto next = pairs[i].before.convertToFormat(QImage::Format_ARGB32);
        if (previous.isNull() || next.isNull()) return fail("allocation_failed");
        constrain(requiredTop, previous, next, 0);
    }
    return render({pairs.size(), [&](qsizetype i) { return pairs[i]; }},
                  requiredTop, size, totalShift, maxOutputPixels, pairs.first().before.colorSpace());
}

} // namespace

ScrollContentStream::ScrollContentStream(qint64 maxPixels)
    : m_limit(std::min(maxPixels, kDefaultMaxScrollContentPixels))
{
}

QString ScrollContentStream::add(const ScrollContentPair& pair)
{
    if (m_error.isEmpty()) {
        try {
            m_error = append(pair);
        } catch (const std::bad_alloc&) {
            m_error = QStringLiteral("allocation_failed");
        }
    }
    return m_error;
}

QString ScrollContentStream::append(const ScrollContentPair& pair)
{
    const auto size = pair.before.size();
    if (pair.before.isNull() || pair.after.size() != size
        || (!m_previous.isNull() && m_previous.size() != size)) return QStringLiteral("invalid_geometry");
    // The compressed payload stores pixels only. Keep a single verified
    // profile for the session and restore it on replay and final output.
    if (pair.before.colorSpace() != pair.after.colorSpace()
        || (!m_previous.isNull() && pair.before.colorSpace() != m_previous.colorSpace()))
        return QStringLiteral("color_space_changed");
    if (pair.shift <= 0) return QStringLiteral("non_positive_shift");
    if (pair.shift >= size.height() / 2) return QStringLiteral("shift_too_large");
    const qint64 pixels = qint64(size.width()) * size.height();
    // Reserve the previous ARGB frame and the per-pixel constraint map.
    if (pixels > m_limit / 2) return QStringLiteral("capture_budget_exceeded");
    if (size.height() / 2 + 1 + m_shift + pair.shift > m_limit / size.width())
        return QStringLiteral("pixel_budget_exceeded");

    const auto before = pair.before.convertToFormat(QImage::Format_ARGB32);
    const auto after = pair.after.convertToFormat(QImage::Format_ARGB32);
    if (before.isNull() || after.isNull()) return QStringLiteral("allocation_failed");
    bool invalidated = constrain(m_requiredTop, before, after, pair.shift, m_candidate);
    QRect patchRect;
    if (m_previous.isNull()) {
        patchRect = before.rect();
    } else {
        invalidated |= constrain(m_requiredTop, m_previous, before, 0, m_candidate, &patchRect);
    }
    if (invalidated) m_candidate = largestCommonRegion(m_requiredTop, size);
    // More constraints cannot restore an empty intersection.
    if (m_candidate.isEmpty())
        return QStringLiteral("no_common_content_region");

    const auto pack = [](const QImage& image) {
        // External QImages may have padding. Only store the visible pixels.
        const auto tight = image.bytesPerLine() == image.width() * kBytesPerPixel ? image : image.copy();
        return tight.isNull() ? QByteArray{} : qCompress(tight.constBits(), int(tight.sizeInBytes()), 1);
    };
    PackedPair packed{patchRect, {}, pack(after), pair.shift};
    if (!patchRect.isEmpty()) {
        packed.patch = pack(patchRect == before.rect() ? before : before.copy(patchRect));
        if (packed.patch.isEmpty()) return QStringLiteral("compression_failed");
        packed.patch.squeeze();
    }
    if (packed.after.isEmpty()) return QStringLiteral("compression_failed");
    packed.after.squeeze();
    const qint64 bytes = packed.patch.size() + packed.after.size();
    const qint64 retained = (m_frames.isEmpty() ? 2 * pixels * kBytesPerPixel : m_retained) + bytes;
    if (retained > m_limit * kBytesPerPixel) return QStringLiteral("capture_budget_exceeded");
    m_frames.append(std::move(packed));
    m_previous = after.copy();
    if (m_previous.isNull()) return QStringLiteral("allocation_failed");
    m_shift += pair.shift;
    m_retained = retained;
    return {};
}

bool ScrollContentStream::mayCoverColumns(int left, int right) const
{
    const int width = m_previous.width();
    const int height = m_previous.height();
    if (!m_error.isEmpty() || left < 0 || right < left || right >= width) return false;
    if (m_candidate.left() <= left && m_candidate.right() >= right) return true;

    // A later pair can only raise the required top for each bottom row.
    // Check the entire mandatory span, not just its ends. A different
    // rectangle from the current maximum-area candidate may still work.
    int top = 0;
    for (int bottom = 0; bottom < height; ++bottom) {
        const auto* row = m_requiredTop.constData() + bottom * width;
        top = std::max(top, *std::max_element(row + left, row + right + 1));
        if (bottom - top + 1 > height / 2) return true;
        if (height - top <= height / 2) break;
    }
    return false;
}

ScrollContentResult ScrollContentStream::finish(const std::function<bool()>& cancelled,
                                                  const QRect& endpointColumns) const
{
    if (!m_error.isEmpty()) return {m_error, {}, {}};
    if (m_frames.isEmpty()) return fail("invalid_input");
    const auto size = m_previous.size();
    const auto colorSpace = m_previous.colorSpace();
    const auto unpack = [&](const QByteArray& bytes, QSize dimensions) {
        const auto raw = qUncompress(bytes);
        if (raw.size() != qint64(dimensions.width()) * dimensions.height() * kBytesPerPixel)
            throw ReplayFailure{"decompression_failed"};
        auto image = QImage(reinterpret_cast<const uchar*>(raw.constData()), dimensions.width(),
                            dimensions.height(), QImage::Format_ARGB32).copy();
        if (image.isNull()) throw ReplayFailure{"allocation_failed"};
        image.setColorSpace(colorSpace);
        return image;
    };
    // Each after is independently decodable. Keep one for a sequential
    // read, but never rely on scan order when the crop search restarts.
    QImage previous;
    qsizetype next = 0;
    const auto read = [&](qsizetype i) {
        if (cancelled && cancelled()) throw ReplayFailure{"interrupted"};
        const auto& frame = m_frames.at(i);
        const QRect rect = frame.patchRect;
        QImage before;
        if (i == 0 || rect.size() == size) {
            before = unpack(frame.patch, size);
        } else {
            before = next == i ? std::move(previous) : unpack(m_frames.at(i - 1).after, size);
            if (!rect.isEmpty()) {
                const auto patch = unpack(frame.patch, rect.size());
                if (!before.bits()) throw ReplayFailure{"allocation_failed"};
                for (int y = 0; y < rect.height(); ++y) {
                    std::memcpy(before.scanLine(y + rect.y()) + rect.x() * kBytesPerPixel,
                                patch.constScanLine(y), size_t(rect.width()) * kBytesPerPixel);
                }
            }
        }
        previous = unpack(frame.after, size);
        next = i + 1;
        return ScrollContentPair{before, previous, frame.shift};
    };
    try {
        return render({count(), read}, m_requiredTop, size, m_shift, m_limit, colorSpace, endpointColumns);
    } catch (const ReplayFailure& error) {
        return fail(error.reason);
    } catch (const std::bad_alloc&) {
        return fail("allocation_failed");
    }
}

ScrollContentResult assembleScrollContent(const QVector<ScrollContentPair>& pairs, qint64 maxOutputPixels)
{
    try {
        return assemble(pairs, maxOutputPixels);
    } catch (const ReplayFailure& error) {
        return fail(error.reason);
    } catch (const std::bad_alloc&) {
        return fail("allocation_failed");
    }
}

} // namespace snaptray::scrollcapture
