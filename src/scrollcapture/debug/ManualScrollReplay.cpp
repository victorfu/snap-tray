#include "ManualScrollReplay.h"

#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QColorSpace>
#include <QHashFunctions>
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace snaptray::scrollcapture {
namespace {
constexpr int kMaxPendingFrames = 3;
constexpr int kMinOverlapDivisor = 8;
constexpr int kMaxBandDivisor = 3;
constexpr int kMaxRepaintPercent = 2;
constexpr int kMinRepaintPixels = 8;
constexpr int kMinStableTailRows = 8;
constexpr int kBrowserSeamRows = 64;
constexpr int kHoverColumns = 8;
constexpr int kMinStablePercent = 75;
constexpr int kMinMediaStablePercent = 45;
constexpr double kBrowserCandidateRatio = 0.20;
constexpr double kSidebarMotionRatio = 0.30;
constexpr int kMinUnchangedEdgeDivisor = 5;
constexpr int kMaxDynamicAreaDivisor = 4;
constexpr int kMaxDynamicHeightDivisor = 2;
constexpr int kTailDivisor = 8;
constexpr int kMinSidebarPixels = 8;
constexpr int kMaxSidebarDivisor = 3;
constexpr int kMinSidebarDivisor = 16;
constexpr int kMinSidebarTransitions = 8;
constexpr int kDividerCoveragePercent = 75;
constexpr double kRoundingTolerancePx = 0.5;

int minimumOverlap(int rows)
{
    return qMax(ShiftEstimatorOptions{}.minOverlapRows, rows / kMinOverlapDivisor);
}

bool horizontalDivider(const QImage& image, int row, int x, int width)
{
    const auto* above = reinterpret_cast<const QRgb*>(image.constScanLine(row - 1)) + x;
    const auto* below = reinterpret_cast<const QRgb*>(image.constScanLine(row)) + x;
    int changed = 0;
    for (int i = 0; i < width; ++i)
        changed += above[i] != below[i];
    return qint64(changed) * 100 >= qint64(width) * kDividerCoveragePercent;
}

// A stationary run can include blank document rows. Prefer the divider
// closest to the moving text, and never trim an already matching seam.
int fixedBand(const QImage& first, const QImage& next, const QVector<quint64>& before,
              const QVector<quint64>& after, int shift, bool bottom, int x, int width)
{
    const int rows = first.height();
    const int maximum = qMin(rows / kMaxBandDivisor, rows - shift);
    int length = 0;
    int divider = 0;
    bool mismatch = false;
    for (int i = 0; i < maximum; ++i) {
        const int y = bottom ? rows - 1 - i : i;
        if (before[y] != after[y]) break;
        const int source = bottom ? y : y + shift;
        mismatch |= before[source] != after[source - shift];
        length = i + 1;
        const int boundary = bottom ? y : y + 1;
        if (horizontalDivider(first, boundary, x, width)
            && horizontalDivider(next, boundary, x, width))
            divider = length;
    }
    return mismatch ? (divider ? divider : length) : 0;
}

// Look inward from one edge. A plain margin has no vertical detail. A few
// stationary body columns can precede the first moving glyph, so use the
// strongest persistent divider, not the last unchanged column.
QRect stationaryEdge(const QImage& first, const QImage& next, bool right, int top, int bottom)
{
    const int width = first.width();
    const int height = first.height();
    const int minimum = qMax(kMinSidebarPixels, width / kMinSidebarDivisor);
    const int maximum = width / kMaxSidebarDivisor;
    if (minimum > maximum) return {};
    const int direction = right ? -1 : 1;
    QRect best;
    int bestScore = 0;
    bool textured = false;
    const auto* firstPixels = reinterpret_cast<const QRgb*>(first.constBits());
    const auto* nextPixels = reinterpret_cast<const QRgb*>(next.constBits());
    for (int size = 1; size <= maximum; ++size) {
        const int x = right ? width - size : size - 1;
        int divider = 0;
        int changes = 0;
        for (int y = 0; y < height; ++y) {
            const auto i = y * width + x;
            if (firstPixels[i] != nextPixels[i]) return best;
            if (y < top || y >= bottom) continue;
            if (y > top && firstPixels[i] != firstPixels[i - width]) ++changes;
            if (firstPixels[i] != firstPixels[i + direction]
                && nextPixels[i] != nextPixels[i + direction]) ++divider;
        }
        textured |= changes >= kMinSidebarTransitions;
        if (size >= minimum && textured && divider >= bestScore
            && qint64(divider) * 100 >= qint64(bottom - top) * kDividerCoveragePercent) {
            bestScore = divider;
            best = QRect(right ? width - size : 0, 0, size, height);
        }
    }
    return best;
}

bool matchesSidebar(const QImage& frame, const QImage& sidebar, int x)
{
    for (int y = 0; y < frame.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        if (std::memcmp(row + x, sidebar.constScanLine(y), sidebar.bytesPerLine()) != 0)
            return false;
    }
    return true;
}

// Keep the original stride and pixel budget. Only the seed's copy of the
// panel is restored on export. Subsequent rows use the white canvas.
void maskSidebar(QImage& image, const QRect& side)
{
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        std::fill_n(row + side.x(), side.width(), qRgb(255, 255, 255));
    }
}

// Chrome sometimes repaints antialiased text at rest. Ignore sparse rounding
// noise without changing the reference or relaxing any moving seam check.
bool isRoundingRepaint(const QImage& anchor, const QImage& frame)
{
    const auto pixels = qsizetype(frame.width()) * frame.height();
    auto budget = pixels * kMaxRepaintPercent / 100;
    const auto* a = reinterpret_cast<const QRgb*>(anchor.constBits());
    const auto* b = reinterpret_cast<const QRgb*>(frame.constBits());
    for (qsizetype i = 0; i < pixels; ++i) {
        if (a[i] == b[i]) continue;
        if (--budget < 0 || qAbs(qRed(a[i]) - qRed(b[i])) > 1
            || qAbs(qGreen(a[i]) - qGreen(b[i])) > 1
            || qAbs(qBlue(a[i]) - qBlue(b[i])) > 1) return false;
    }
    return true;
}

// Nearest-neighbour scaling can repeat every row. A transition between
// adjacent rows may still occur just once. This only proposes a shift.
QVector<quint64> transitions(const QVector<quint64>& rows)
{
    QVector<quint64> pairs;
    pairs.reserve(rows.size() - 1);
    for (qsizetype i = 1; i < rows.size(); ++i)
        pairs.append(qHashMulti(0, rows[i - 1], rows[i]));
    return pairs;
}

// A competing exact overlap vetoes the estimate even if its rows were too
// repetitive to vote. Hashes can veto a join, but cannot authorize one.
bool competingShift(const QVector<quint64>& before, const QVector<quint64>& after,
                    int header, int footer, int shift, int minOverlap)
{
    const int body = int(before.size()) - header - footer;
    const auto a = before.cbegin() + header;
    const auto b = after.cbegin() + header;
    for (int distance = 1; distance <= body - minOverlap; ++distance) {
        if (shift != distance && std::equal(a + distance, a + body, b)) return true;
        if (shift != -distance && std::equal(b + distance, b + body, a)) return true;
    }
    return false;
}

// A compositor can present the old upper tile and a scrolled lower
// tile together. A matching bottom seam must not promote that mixed
// frame to the next anchor. Ignore fixed edges and blank runs.
bool stationaryBody(const QVector<quint64>& before, const QVector<quint64>& next)
{
    const int margin = int(next.size()) / kMaxBandDivisor;
    QSet<quint64> texture;
    for (int y = margin; y < next.size() - margin; ++y) {
        if (before[y] != next[y]) {
            texture.clear();
            continue;
        }
        texture.insert(next[y]);
        if (texture.size() >= ShiftEstimatorOptions{}.minOverlapRows) return true;
    }
    return false;
}

// Search backwards from the proposed cut. Blank margins can be a part of
// the run, but only distinct rows moving with the document can confirm it.
std::optional<int> verifiedBrowserRun(const QImage& frame, const char* saved,
                                      const QVector<quint64>& before, const QVector<quint64>& next,
                                      int end, int minimumEnd, const ShiftEstimatorOptions& options)
{
    const auto stride = frame.bytesPerLine();
    int run = 0;
    QSet<quint64> support;
    for (int y = end - 1; y >= 0 && end >= minimumEnd; --y) {
        if (std::memcmp(saved + y * stride, frame.constScanLine(y), stride)) {
            end = y;
            run = 0;
            support.clear();
            continue;
        }
        if (next[y] != before[y]) support.insert(next[y]);
        if (++run >= options.minOverlapRows && support.size() >= options.minDistinctMatches)
            return end;
    }
    return std::nullopt;
}

// In a burst the next frame may already be farther down. The shift
// from the pending frame must equal the difference of the two shifts
// from the anchor, with a textured, byte-exact run in the lower half.
bool confirmsPendingShift(const QImage& frame, const QImage& pending,
                          const QVector<quint64>& next, int delta)
{
    const int rows = frame.height();
    const auto prior = computeRowHashes(pending);
    ShiftEstimatorOptions check;
    check.minOverlapRows = rows / 2;
    check.minMatchRatio = kBrowserCandidateRatio;
    const auto motion = estimateVerticalShift(prior, next, check);
    if (motion.status != ShiftEstimate::Status::Found || motion.shift != delta
        || competingShift(prior, next, 0, 0, delta, minimumOverlap(rows))) return false;
    check.minOverlapRows = kBrowserSeamRows;
    const auto* raw = reinterpret_cast<const char*>(pending.constScanLine(delta));
    return verifiedBrowserRun(frame, raw, prior, next, rows - delta, rows / 2, check).has_value();
}

// Require the entire half-viewport immediately before the correction
// to match the saved document, including distinct moving rows.
bool returnedBrowserTail(const QImage& frame, const char* saved, const QVector<quint64>& before,
                         const QVector<quint64>& next, int overlap, int tail)
{
    if (tail < kMinStableTailRows) return false;
    const int start = overlap - tail;
    if (start < frame.height() / kMaxDynamicHeightDivisor) return false;
    const auto stride = frame.bytesPerLine();
    int changed = 0;
    for (int y = start; y < overlap && changed < kMinStableTailRows; ++y)
        changed += std::memcmp(saved + y * stride, frame.constScanLine(y), stride) != 0;
    if (changed < kMinStableTailRows) return false;
    ShiftEstimatorOptions proof;
    proof.minOverlapRows = frame.height() / kMaxDynamicHeightDivisor;
    return verifiedBrowserRun(frame, saved, before, next, start, start, proof).has_value();
}

// Hover previews and ads can straddle the append boundary. Move the cut
// above the repaint only if an uninterrupted side strip still agrees all
// the way to the edge. Do not hide isolated pixel errors or full-width reflow.
bool localizedMedia(const QImage& frame, const char* saved, int start, int end,
                    int minimumRows = kMinStableTailRows)
{
    const int width = frame.width();
    int left = width;
    int right = -1;
    int changed = 0;
    for (int y = start; y < end; ++y) {
        const auto* a = reinterpret_cast<const QRgb*>(saved + y * frame.bytesPerLine());
        const auto* b = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        const int first = int(std::mismatch(a, a + width, b).first - a);
        if (first == width) continue;
        ++changed;
        left = qMin(first, left);
        int last = width - 1;
        while (last > first && a[last] == b[last]) --last;
        right = qMax(last, right);
        if (qMax(left, width - right - 1) < width / kMinUnchangedEdgeDivisor) return false;
    }
    return changed >= minimumRows && right - left + 1 >= kMinRepaintPixels;
}

// The matching column must contain moving texture. A blank gutter or a
// stationary sidebar cannot corroborate an otherwise short join.
bool movingColumn(const QImage& frame, const char* saved, int shift, int end, int columns, int seamRows,
                  int requiredColumns = 1, int minimum = ShiftEstimatorOptions{}.minDistinctMatches)
{
    const int start = end - frame.height() / 2;
    if (shift <= 0 || start < 0 || frame.width() < columns * kMinRepaintPixels) return false;
    const auto stride = frame.bytesPerLine();
    for (int column = 0; column < columns; ++column) {
        const int x = frame.width() * column / columns;
        const int width = frame.width() * (column + 1) / columns - x;
        const auto offset = x * sizeof(QRgb);
        const auto bytes = width * sizeof(QRgb);
        QSet<quint64> texture;
        int y = start;
        for (; y < end; ++y) {
            const auto* row = frame.constScanLine(y) + offset;
            if (std::memcmp(row, saved + y * stride + offset, bytes)) break;
            if (y >= shift && y < end - seamRows && texture.size() < minimum
                && std::memcmp(row, saved + (y - shift) * stride + offset, bytes))
                texture.insert(qHashBits(row, bytes));
        }
        if (y == end && texture.size() >= minimum && --requiredColumns == 0) return true;
    }
    return false;
}

// A frozen card on the canvas can end a few rows below its live
// counterpart. Verify the whole seam in the raw viewport and require
// the opposite half of the page to match through the new card.
bool verifiedCardEdge(const QImage& frame, const char* saved, const char* raw,
                      int shift, int cut, int overlap)
{
    constexpr int seal = ShiftEstimatorOptions{}.minOverlapRows;
    const auto stride = frame.bytesPerLine();
    if (cut < seal || std::memcmp(frame.constScanLine(cut - seal), raw + (cut - seal) * stride, seal * stride)
        || !std::memcmp(frame.constScanLine(cut - seal), saved + (cut - seal) * stride, seal * stride)
        || !localizedMedia(frame, saved, cut, overlap)) return false;
    const auto bytes = (frame.width() / 2) * sizeof(QRgb);
    for (const auto x : {std::size_t(0), std::size_t(stride) - bytes}) {
        QSet<quint64> detail;
        int y = cut - kMinStableTailRows;
        for (; y < overlap; ++y) {
            const auto* row = frame.constScanLine(y) + x;
            if (std::memcmp(row, saved + y * stride + x, bytes)
                || std::memcmp(row, raw + y * stride + x, bytes)) break;
            if (y >= shift && detail.size() < kBrowserSeamRows
                && std::memcmp(row, raw + (y - shift) * stride + x, bytes))
                detail.insert(qHashBits(row, bytes));
        }
        if (y == overlap && detail.size() >= kBrowserSeamRows) return true;
    }
    return false;
}

std::optional<int> browserMediaSeam(const QImage& frame, const char* saved,
                                    const QVector<quint64>& before, const QVector<quint64>& next,
                                    int overlap, const ShiftEstimate& motion, ShiftEstimatorOptions proof)
{
    const int minimumMatches = proof.minOverlapRows;
    proof.minOverlapRows = kBrowserSeamRows;
    const auto cut = verifiedBrowserRun(frame, saved, before, next, overlap, overlap / kMaxBandDivisor, proof);
    if (!cut) return std::nullopt;
    if (*cut < overlap) {
        if (localizedMedia(frame, saved, *cut, overlap)) return cut;
        // A thin slice of an animation can cross the bottom edge.
        // Require a long, exact moving run directly above it. A single
        // damaged row is never enough evidence of an animation.
        constexpr int kMinimumAnimationRows = 2;
        proof.minOverlapRows = qMax(kBrowserSeamRows, minimumMatches);
        if (overlap - *cut < kMinStableTailRows && motion.matchedRows * 100 >= overlap * kMinStablePercent
            && localizedMedia(frame, saved, *cut, overlap, kMinimumAnimationRows)
            && verifiedBrowserRun(frame, saved, before, next, *cut, *cut, proof)) return cut;
        return std::nullopt;
    }

    // A masthead and ad can animate together. Isolated damage is
    // not evidence of an animation.
    if (motion.matchedRows < minimumMatches) return std::nullopt;
    const auto stride = frame.bytesPerLine();
    int changed = 0;
    for (int y = 0; y < overlap && changed < kMinStableTailRows; ++y)
        if (std::memcmp(saved + y * stride, frame.constScanLine(y), stride)) ++changed;
    if (changed < kMinStableTailRows) return std::nullopt;
    proof.minOverlapRows = qMax(kBrowserSeamRows, frame.height() / kMaxDynamicAreaDivisor);
    if (auto sealed = verifiedBrowserRun(frame, saved, before, next, overlap, overlap, proof))
        return sealed;
    proof.minOverlapRows = qMax(kBrowserSeamRows, minimumMatches);
    // A thumbnail can repaint just above an otherwise exact seam.
    if (verifiedBrowserRun(frame, saved, before, next, overlap, overlap, proof)
        && movingColumn(frame, saved, motion.shift, overlap, kHoverColumns, proof.minOverlapRows)) return overlap;
    return std::nullopt;
}

// A sticky composer may shade the bottom of a chat. Only replace the old
// tail when a textured footer stays fixed and a long, exact run of moving
// content meets the saved document just above the shaded region.
std::optional<int> browserFooterSeam(const QImage& frame, const char* saved,
                                     const QVector<quint64>& before, const QVector<quint64>& next,
                                     int overlap, const ShiftEstimatorOptions& options)
{
    const int rows = frame.height();
    int fixed = 0;
    QSet<quint64> footerRows;
    for (int y = rows - 1; y >= 0 && before[y] == next[y]; --y) {
        footerRows.insert(next[y]);
        ++fixed;
    }
    if (fixed < kBrowserSeamRows || footerRows.size() < options.minDistinctMatches)
        return std::nullopt;

    return verifiedBrowserRun(frame, saved, before, next, overlap - fixed,
                              overlap - rows / kMaxDynamicAreaDivisor, options);
}
}

// A rail can scroll with the page before it sticks. Verify both movements
// separately. No part of the rail is clipped, replaced or copied twice:
// the new rows below its last item must already be clear in the capture.
bool verifiedStickyRail(const QImage& first, const QImage& next, int step)
{
    const int w = first.width(), h = first.height();
    if (step <= 0 || step > h / kMaxBandDivisor || first.size() != next.size()
        || first.format() != next.format() || first.depth() != 32 || first.colorSpace() != next.colorSpace())
        return false;

    // A full-width divider can appear above the moving text after the
    // title scrolls away. It never contributes any newly appended pixels.
    int header = 0;
    if (std::memcmp(first.constScanLine(step), next.constBits(), w * sizeof(QRgb))) {
        for (int y = 1; y <= h / kTailDivisor; ++y)
            if (horizontalDivider(next, y, 0, w)) header = y;
    }
    int split = w;
    for (int y = header; y < h - step; ++y) {
        const auto* a = reinterpret_cast<const QRgb*>(first.constScanLine(y + step));
        const auto* b = reinterpret_cast<const QRgb*>(next.constScanLine(y));
        if (!std::memcmp(a, b, split * sizeof(QRgb))) continue;
        int x = 0;
        while (x < split && a[x] == b[x]) ++x;
        if (x < w / 2) return false;
        split = x;
    }
    if (split > w - w / kMinSidebarDivisor || split < kMinSidebarPixels) return false;
    // A continuous gutter isolates the independently moving region.
    const QRgb ground = next.pixel(split - 1, h - 1);
    for (const auto* image : {&first, &next}) {
        for (int y = header; y < h; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(image->constScanLine(y));
            for (int x = split - kMinSidebarPixels; x < split; ++x)
                if (row[x] != ground) return false;
        }
    }
    const auto hashes = [&](const QImage& image, int x, int width) {
        return computeRowHashes(QImage(image.constScanLine(header) + x * sizeof(QRgb),
                                      width, h - header, image.bytesPerLine(), image.format()));
    };
    const auto body = estimateVerticalShift(hashes(first, 0, split), hashes(next, 0, split));
    if (body.status != ShiftEstimate::Status::Found || body.shift != step) return false;
    const auto before = hashes(first, split, w - split);
    const auto after = hashes(next, split, w - split);
    const auto rail = estimateVerticalShift(before, after);
    if (rail.status != ShiftEstimate::Status::Found || rail.shift < 0 || rail.shift >= step
        || QSet<quint64>(before.cbegin(), before.cend()).size() < kBrowserSeamRows) return false;
    for (int y = header; y < h; ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(next.constScanLine(y));
        if (y < h - rail.shift && std::memcmp(first.constScanLine(y + rail.shift) + split * sizeof(QRgb),
                                               row + split, (w - split) * sizeof(QRgb))) return false;
        if (y >= h - step - kMinStableTailRows
            && !std::all_of(row + split, row + w, [ground](QRgb pixel) { return pixel == ground; }))
            return false;
    }
    return true;
}

ManualScrollReplay::ManualScrollReplay(qint64 maxPixels)
    : m_limit(qBound<qint64>(0, maxPixels, kDefaultMaxScrollContentPixels))
{
}

int ManualScrollReplay::height() const
{
    return m_anchor.isNull() ? 0 : int(m_output.size() / m_anchor.bytesPerLine());
}

QImage ManualScrollReplay::prefix() const
{
    if (m_anchor.isNull()) return {};
    const int leftWidth = retainedLeftWidth();
    QImage image(m_anchor.width() + leftWidth, height(),
                 leftWidth ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (image.isNull()) return {};
    image.setColorSpace(m_anchor.colorSpace());
    image.setDevicePixelRatio(m_anchor.devicePixelRatio());
    if (leftWidth) {
        const qsizetype stride = leftWidth * sizeof(QRgb);
        for (int y = 0; y < height(); ++y) {
            auto* row = image.scanLine(y);
            std::memcpy(row, m_left.constData() + y * stride, stride);
            std::memcpy(row + stride, m_output.constData() + y * m_anchor.bytesPerLine(), m_anchor.bytesPerLine());
        }
        return image;
    }
    std::memcpy(image.bits(), m_output.constData(), m_output.size());
    for (const auto& side : m_sidebars) {
        // A full-width footer owns its corners. A full-height sidebar
        // instead stays anchored to the first viewport.
        const int rows = side.image.height();
        for (int y = 0; y < rows; ++y) {
            const int dest = y >= rows - side.footer ? y + height() - rows : y;
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(dest));
            std::memcpy(row + side.x, side.image.constScanLine(y), side.image.bytesPerLine());
        }
    }
    return image;
}

// Sample the packed rows directly. Materializing a full prefix for every
// thumbnail would repeatedly copy up to 256 MiB on long documents.
QImage ManualScrollReplay::thumbnail(QSize bounds) const
{
    if (m_anchor.isNull() || bounds.isEmpty()) return {};
    const int rows = height();
    const int width = m_anchor.width();
    const QSize size = QSize(width, rows).scaled(bounds, Qt::KeepAspectRatio).expandedTo({1, 1});
    if (size == QSize(width, rows)) return prefix();

    // Scale a read-only view. The returned thumbnail must own its pixels
    // before another observation can grow or repaint the packed canvas.
    const QImage canvas(reinterpret_cast<const uchar*>(m_output.constData()), width, rows,
                        m_anchor.bytesPerLine(), QImage::Format_RGB32);
    auto image = canvas.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull()) return {};
    image.setColorSpace(m_anchor.colorSpace());
    if (!m_sidebars.isEmpty()) {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.scale(qreal(size.width()) / width, qreal(size.height()) / rows);
        for (const auto& side : m_sidebars) {
            const int body = side.image.height() - side.footer;
            const int w = side.image.width();
            painter.drawImage(QRect(side.x, 0, w, body), side.image, QRect(0, 0, w, body));
            if (side.footer)
                painter.drawImage(QRect(side.x, rows - side.footer, w, side.footer),
                                  side.image, QRect(0, body, w, side.footer));
        }
    }
    return image;
}

ManualScrollReplay::Result ManualScrollReplay::miss(const QImage& frame, std::optional<int> top)
{
    // Revisiting an earlier accepted frame must not clear a hole farther down.
    const MissingFrame missed{frame, top};
    if (!m_untracked && !m_missing.contains(missed)) {
        const qint64 pixels = qint64(frame.width()) * frame.height();
        if (m_missing.size() < kMaxPendingFrames && (m_missing.size() + 1) * pixels <= m_limit)
            m_missing.append(missed);
        else {
            m_untracked = true;
            m_missing.clear();
        }
    }
    return Result::NeedOverlap;
}

// A slow pass can bridge a skipped frame without stopping at precisely
// its offset. Check only windows completed by this append, on row boundaries.
void ManualScrollReplay::resolve(int previousHeight)
{
    if (m_missing.isEmpty()) return;
    const auto stride = m_anchor.bytesPerLine();
    const int bottom = m_anchor.height() - m_footer;
    const auto bodyBytes = (bottom - m_header) * stride;
    m_missing.removeIf([&](const MissingFrame& missing) {
        const auto* data = reinterpret_cast<const char*>(missing.image.constBits());
        if (std::memcmp(m_output.constData(), data, m_header * stride) != 0) return false;
        if (m_footer && std::memcmp(m_anchor.constScanLine(bottom),
                                   data + bottom * stride, m_footer * stride) != 0) return false;
        const auto* body = data + m_header * stride;
        const auto* last = body + bodyBytes - stride;
        const int end = height() - m_footer;
        for (int row = previousHeight - m_footer; row < end; ++row) {
            // Identical blank or repeated frames can occur at several offsets.
            if (missing.top && row + 1 - bottom != *missing.top) continue;
            const auto* candidate = m_output.constData() + row * stride;
            if (std::memcmp(candidate, last, stride) == 0
                && std::memcmp(candidate + stride - bodyBytes, body, bodyBytes) == 0)
                return true;
        }
        return false;
    });
}

ManualScrollReplay::Result ManualScrollReplay::observe(const QImage& input, const ScrollPosition& viewport)
{
    return sample(input, viewport, Source::Archive);
}

ManualScrollReplay::Result ManualScrollReplay::observeLive(const QImage& input, const ScrollPosition& viewport)
{
    return sample(input, viewport, Source::Live);
}

ManualScrollReplay::Result ManualScrollReplay::observeBrowser(const QImage& frame, const ScrollPosition& viewport)
{
    // Video playback can switch the compositor profile mid-scroll.
    // Keep comparisons and appended rows in the original color space.
    if (!m_anchor.isNull() && frame.size() == m_anchor.size()
        && frame.colorSpace().isValid() && m_anchor.colorSpace().isValid()
        && frame.colorSpace() != m_anchor.colorSpace()) {
        return sampleBrowser(frame.convertedToColorSpace(m_anchor.colorSpace()), viewport);
    }
    return sampleBrowser(frame, viewport);
}

ManualScrollReplay::Result ManualScrollReplay::sampleBrowser(const QImage& frame, const ScrollPosition& viewport)
{
    if (m_anchor.isNull() || height() != m_anchor.height())
        return sample(frame, viewport, Source::Browser);

    // A stale bottom tile is indistinguishable from a fixed footer on
    // the first move. Never publish the trial or confirm it on Finish
    // by observing the same displacement twice.
    auto trial = *this;
    const auto result = trial.sample(frame, viewport, Source::Browser);
    trial.m_footerCandidate = {};
    if (result == Result::Advanced && trial.m_footer
        && (m_footerCandidate.rows != trial.m_footer || m_footerCandidate.position == trial.m_position)) {
        m_footerCandidate = {trial.m_position, trial.m_footer};
        return Result::NeedOverlap;
    }
    *this = std::move(trial);
    return result;
}

ManualScrollReplay::Result ManualScrollReplay::observeRoundedBrowser(
    const QImage& body, const ScrollPosition& viewport, const QImage& left, int topMask, int bottomMask)
{
    const int previous = height();
    const auto result = observeBrowser(body, viewport);
    if (result == Result::NeedOverlap || result == Result::Limit || result == Result::InvalidFrame)
        return result;
    // Fall back to the original rectangular crop if the side has a different
    // motion model, changed color space, or cannot fit the output budget.
    const auto crop = [&] {
        m_left.clear();
        m_leftWidth = 0;
        return result;
    };
    const int rows = body.height();
    const int width = left.width();
    if (left.isNull() || left.format() != QImage::Format_ARGB32 || left.height() != rows
        || left.colorSpace() != m_anchor.colorSpace() || left.devicePixelRatio() != m_anchor.devicePixelRatio()
        || topMask <= 0 || bottomMask <= 0 || topMask >= rows - bottomMask
        || qint64(width + body.width()) * height() > m_limit
        || m_header || m_footer || !m_sidebars.isEmpty() || hasDynamicContent())
        return crop();

    const qsizetype stride = width * sizeof(QRgb);
    if (result == Result::Started) {
        m_leftWidth = width;
        m_topMask = topMask;
        m_bottomMask = bottomMask;
        m_left.resize(rows * stride);
        for (int y = 0; y < rows; ++y)
            std::memcpy(m_left.data() + y * stride, left.constScanLine(y), stride);
        return result;
    }
    if (width != m_leftWidth || topMask != m_topMask || bottomMask != m_bottomMask
        || m_position < 0 || m_position + rows > height() || m_left.size() != previous * stride)
        return crop();

    // Rewinds check the saved strip without replacing the longest prefix.
    // A later view exposes the preceding view's bottom corner. Never put a
    // mask on an internal seam or infer a single occluded pixel from color.
    const int overlapEnd = qMin(previous - m_position, rows) - bottomMask;
    if (overlapEnd - topMask < minimumOverlap(rows)) return crop();
    for (int y = topMask; y < overlapEnd; ++y) {
        if (std::memcmp(m_left.constData() + (m_position + y) * stride, left.constScanLine(y), stride))
            return crop();
    }
    if (height() > previous) {
        if (m_position + rows != height()) return crop();
        m_left.resize(height() * stride);
        for (int y = overlapEnd; y < rows; ++y)
            std::memcpy(m_left.data() + (m_position + y) * stride, left.constScanLine(y), stride);
    }
    return result;
}

ManualScrollReplay::Result ManualScrollReplay::sample(const QImage& input, const ScrollPosition& viewport,
                                                      Source source)
{
    QImage pendingTail;
    pendingTail.swap(m_pendingBrowserTail);
    const auto pendingPosition = m_pendingHoverPosition;
    m_pendingHoverPosition.reset();
    const bool live = source != Source::Archive;
    const bool browser = source == Source::Browser;
    if (input.isNull() || (!m_anchor.isNull() && (input.size() != m_anchor.size()
        || input.colorSpace() != m_anchor.colorSpace()
        || input.devicePixelRatio() != m_anchor.devicePixelRatio()))) {
        return Result::InvalidFrame;
    }
    const int width = input.width();
    const int rows = input.height();
    if (qint64(width) * rows > m_limit) return Result::Limit;
    std::optional<int> top;
    if (viewport.offset) {
        const double offset = *viewport.offset;
        if (!std::isfinite(offset) || offset < 0 || (!m_anchor.isNull() && !m_origin))
            return Result::InvalidFrame;
        if (viewport.contentHeight) {
            const double remaining = (*viewport.contentHeight - offset) * input.devicePixelRatio();
            if (!std::isfinite(remaining) || remaining < rows - kRoundingTolerancePx)
                return Result::InvalidFrame;
        }
        // Scale total travel once. Rounding each wheel step would accumulate
        // drift at fractional DPI. A changing scroll range is not an endpoint.
        const double travel = (offset - m_origin.value_or(offset)) * input.devicePixelRatio();
        if (!std::isfinite(travel) || travel < 0) return Result::InvalidFrame;
        // A large scrollbar jump can point beyond the entire output budget.
        // No rows can be appended without overlap. Keep the live session
        // recoverable until an actual join would exceed the pixel limit.
        if (live && !m_anchor.isNull()) {
            const int lastReachable = m_position + qMax(0, rows - m_header - m_footer - minimumOverlap(rows));
            if (travel >= lastReachable + kRoundingTolerancePx) return Result::NeedOverlap;
        }
        if (travel > m_limit / width) return Result::Limit;
        top = qRound(travel);
        if (qint64(width) * (*top + rows) > m_limit) return Result::Limit;
    }
    // Own the pixels even when the producer reuses an external buffer.
    // Both paths pack the visible RGB32 bytes without scanline padding.
    auto frame = input.format() == QImage::Format_RGB32
        ? input.copy() : input.convertToFormat(QImage::Format_RGB32);
    if (frame.isNull()) return Result::Limit;
    if (m_anchor.isNull()) m_origin = viewport.offset;
    const int previousHeight = height();
    if (!m_sidebars.isEmpty()) {
        for (const auto& side : std::as_const(m_sidebars)) {
            if (!matchesSidebar(frame, side.image, side.x)) {
                // A layout change cannot be verified against the masked canvas.
                if (!live) {
                    m_untracked = true;
                    m_missing.clear();
                }
                return Result::NeedOverlap;
            }
            maskSidebar(frame, side.bounds());
        }
    } else if (height() == rows && (!top || *top != m_position) && m_anchor != frame) {
        // A periodic sidebar may also match at the body's shift. Detect it
        // before accepting a full-width step that would repeat the panel.
        const auto trial = trySidebar(frame, top, browser);
        if (trial == Result::Advanced && browser)
            m_browserAppendRows = qMin(height() - previousHeight, rows / kTailDivisor);
        if (trial != Result::NeedOverlap) return trial;
    }
    // A measured jump back into the prefix does not require overlap
    // with the last viewport. Verify the entire saved body and both bars.
    if (live && top && *top < m_position
        && m_position - *top > rows - m_header - m_footer - minimumOverlap(rows)) {
        const auto stride = frame.bytesPerLine();
        const int end = rows - m_footer;
        if (std::memcmp(frame.constBits(), m_output.constData(), m_header * stride)
            || std::memcmp(frame.constScanLine(m_header), m_output.constData() + (*top + m_header) * stride,
                           (end - m_header) * stride)
            || (m_footer && std::memcmp(frame.constScanLine(end), m_anchor.constScanLine(end), m_footer * stride)))
            return Result::NeedOverlap;
        m_position = *top;
        m_lastGrowth = 0;
        m_anchor = frame;
        m_rows = computeRowHashes(frame);
        return Result::Revisited;
    }
    auto result = observePacked(frame, top);
    if (result == Result::NeedOverlap && top && !hasGap())
        result = tryRepaint(frame, *top);
    if (browser && result == Result::NeedOverlap && top && *top != m_position
        && !m_header && !m_footer && m_sidebars.isEmpty() && !hasGap()) {
        const int step = *top - m_position;
        const bool forward = step > 0;
        const int growth = *top + rows - height();
        if (growth <= 0 || growth == step) {
            if (verifiedStickyRail(forward ? m_anchor : frame, forward ? frame : m_anchor, qAbs(step))) {
                if (growth > 0)
                    m_output.append(reinterpret_cast<const char*>(frame.constScanLine(rows - growth)),
                                    growth * frame.bytesPerLine());
                m_lastGrowth = 0;
                m_browserRepaint = true;
                m_position = *top;
                m_anchor = frame;
                m_rows = computeRowHashes(frame);
                result = growth > 0 ? Result::Advanced : Result::Revisited;
            }
        }
    }
    if (browser && result == Result::NeedOverlap) {
        result = tryBrowserOverlap(frame, top, pendingTail);
        if (result == Result::NeedOverlap && (!top || *top == m_position))
            result = confirmBrowserTail(frame, pendingTail);
        if (result == Result::NeedOverlap && m_pendingBrowserTail.isNull())
            result = tryHoverColumns(frame, top, pendingPosition, pendingTail);
    }
    if (browser && result == Result::Advanced)
        m_browserAppendRows = qMin(height() - previousHeight, rows / kTailDivisor);
    if (result == Result::Refreshed) m_browserAppendRows = 0;
    return !live && result == Result::NeedOverlap ? miss(frame, top) : result;
}

// Moving between cards can repaint several columns at once. Use only
// independent textured strips that agree on a single small displacement.
// A separate full-width seal is still required before changing the canvas.
ManualScrollReplay::Result ManualScrollReplay::tryHoverColumns(
    const QImage& frame, std::optional<int> top, std::optional<int> pendingPosition, const QImage& pending)
{
    if (!m_browserRepaint || hasGap() || m_header || m_footer || !m_sidebars.isEmpty()
        || frame.width() < kHoverColumns * kMinRepaintPixels) return Result::NeedOverlap;
    const int rows = frame.height();
    ShiftEstimatorOptions proof;
    proof.minOverlapRows = rows / 2;
    proof.minMatchRatio = kBrowserCandidateRatio;
    proof.minDistinctMatches = kBrowserSeamRows;
    const auto next = computeRowHashes(frame);
    const auto full = estimateVerticalShift(m_rows, next);
    if (full.status == ShiftEstimate::Status::Ambiguous) return Result::NeedOverlap;
    const bool stationary = (!top || *top == m_position)
        && full.distinctMatches < ShiftEstimatorOptions{}.minDistinctMatches
        && full.staticRows >= kBrowserSeamRows && full.staticRows <= rows - kMinStableTailRows;
    if (!stationary && full.staticRows * 2 >= rows) return Result::NeedOverlap;
    int stableColumns = 0;
    bool hasStaticColumn = false;
    const int maxShift = pendingPosition ? rows / 2 : rows / kMaxBandDivisor;
    int shift = 0;
    int votes = 0;
    const auto stride = frame.bytesPerLine();
    const QImage canvas(reinterpret_cast<const uchar*>(m_output.constData() + m_position * stride),
                        frame.width(), rows, stride, QImage::Format_RGB32);
    for (int i = 0; i < kHoverColumns; ++i) {
        const int x = frame.width() * i / kHoverColumns;
        const int width = frame.width() * (i + 1) / kHoverColumns - x;
        const auto strip = [&](const QImage& image) {
            const QImage view(image.constBits() + x * sizeof(QRgb), width, rows,
                              image.bytesPerLine(), QImage::Format_RGB32);
            return computeRowHashes(view);
        };
        const auto current = strip(frame);
        const auto previous = strip(m_anchor);
        auto part = estimateVerticalShift(previous, current, proof);
        // A progress line and a card can repaint different rows at rest.
        // Count only columns with unchanged texture in the middle half.
        if (stationary && part.staticRows * 100 >= rows * kMinStablePercent) {
            QSet<quint64> support;
            const int margin = rows / kMaxDynamicAreaDivisor;
            for (int y = margin; y < rows - margin && support.size() < kBrowserSeamRows; ++y)
                if (previous[y] == current[y]) support.insert(current[y]);
            if (support.size() >= kBrowserSeamRows) ++stableColumns;
        }
        if (part.status == ShiftEstimate::Status::NotFound || part.status == ShiftEstimate::Status::InsufficientDetail)
            part = estimateVerticalShift(strip(canvas), current, proof);
        if (part.status == ShiftEstimate::Status::Ambiguous) return Result::NeedOverlap;
        if (part.status != ShiftEstimate::Status::Found) continue;
        // An exact column is evidence against motion, not against rest.
        // Keep checking the other columns for a scrolling sub-pane.
        if (!part.shift) {
            hasStaticColumn = true;
            continue;
        }
        if (qAbs(part.shift) > maxShift || (votes && shift != part.shift))
            return Result::NeedOverlap;
        shift = part.shift;
        ++votes;
    }
    constexpr int kMinimumStationaryColumns = 3;
    if (!votes && stableColumns >= kMinimumStationaryColumns) return Result::Unchanged;
    if (hasStaticColumn || stationaryBody(m_rows, next)) return Result::NeedOverlap;
    constexpr int kMinimumColumns = 2;
    const int position = m_position + shift;
    if (votes < kMinimumColumns || position < 0 || (top && *top != position)
        || competingShift(m_rows, next, 0, 0, shift, minimumOverlap(rows))) return Result::NeedOverlap;
    const int overlap = qMin(rows, height() - position);
    const auto* saved = m_output.constData() + position * stride;
    constexpr int kWideColumns = 3;
    const bool broadSupport = votes >= kHoverColumns / 2
        || (votes >= kWideColumns && movingColumn(frame, saved, shift, overlap, kWideColumns, 0));
    const bool fullVote = full.distinctMatches >= ShiftEstimatorOptions{}.minDistinctMatches;
    if ((fullVote && full.shift != shift) || (!fullVote && !broadSupport))
        return Result::NeedOverlap;
    const int seal = broadSupport ? ShiftEstimatorOptions{}.minOverlapRows : kBrowserSeamRows;
    int cut = overlap;
    int run = 0;
    int changed = 0;
    bool cardEdge = false;
    for (int y = overlap - 1; y >= 0 && cut >= overlap / kMaxBandDivisor; --y) {
        if (std::memcmp(frame.constScanLine(y), saved + y * stride, stride)) {
            ++changed;
            cut = y;
            run = 0;
        } else if (++run >= seal) {
            break;
        } else if (run == kMinStableTailRows && fullVote && votes >= kHoverColumns / 2
                   && shift > 0 && shift <= rows / kMaxBandDivisor && overlap == rows - shift
                   && changed >= minimumOverlap(rows)) {
            const auto* raw = reinterpret_cast<const char*>(m_anchor.constScanLine(shift));
            cardEdge = verifiedCardEdge(frame, saved, raw, shift, cut, overlap);
            if (cardEdge) break;
        }
    }
    if (run < seal && !cardEdge) return Result::NeedOverlap;
    // A composited thumbnail can round a channel differently by one.
    // Keep the saved pixels. Only tolerate this after an exact seal and
    // broad motion agreement, never as evidence for the displacement.
    if (broadSupport && overlap < rows && cut < overlap && changed < kMinStableTailRows) {
        const auto tail = [&](const uchar* pixels) {
            return QImage(pixels, frame.width(), overlap - cut, stride, QImage::Format_RGB32);
        };
        if (isRoundingRepaint(tail(reinterpret_cast<const uchar*>(saved + cut * stride)),
                              tail(frame.constScanLine(cut)))) cut = overlap;
    }
    // A thumbnail may finish loading while a different card is hovered.
    // A short correction needs the same replacement pixels twice.
    if (overlap < rows && cut < overlap && changed < minimumOverlap(rows)) {
        if (shift > rows / kMaxBandDivisor) return Result::NeedOverlap;
        if (!broadSupport || changed < kMinStableTailRows || overlap - cut > rows / kTailDivisor)
            return Result::NeedOverlap;
        if (position != pendingPosition || pending.isNull()
            || std::memcmp(frame.constScanLine(cut), pending.constScanLine(cut), (overlap - cut) * stride)) {
            m_pendingBrowserTail = frame;
            m_pendingHoverPosition = position;
            return Result::NeedOverlap;
        }
    }
    // A broad shift with moving texture in the raw frames corroborates
    // the canvas seam even when playback has changed the saved pixels.
    constexpr int kStrongColumns = 6;
    bool confirmed = cardEdge || position == pendingPosition;
    if (!confirmed && shift > 0 && shift <= rows / kMaxBandDivisor && overlap == rows - shift
        && votes >= kStrongColumns && full.distinctMatches >= kBrowserSeamRows) {
        proof.minOverlapRows = kBrowserSeamRows;
        const auto* raw = reinterpret_cast<const char*>(m_anchor.constScanLine(shift));
        confirmed = verifiedBrowserRun(frame, raw, m_rows, next, overlap, overlap / 2, proof).has_value();
    }
    // A playing card can leave only a narrow horizontal gap. Require
    // two textured strips to match the saved page through the entire
    // lower half before accepting a localized repaint across the cut.
    constexpr int kStableStrips = 2;
    if (!confirmed && shift > 0 && shift <= rows / kMaxBandDivisor && overlap == rows - shift
        && votes >= kHoverColumns / 2 && cut < overlap && localizedMedia(frame, saved, cut, overlap)
        && movingColumn(frame, saved, shift, overlap, kHoverColumns, 0, kStableStrips, kBrowserSeamRows))
        confirmed = true;
    const int delta = position - pendingPosition.value_or(position);
    if (!confirmed && broadSupport && overlap < rows && delta > 0 && delta < shift && !pending.isNull())
        confirmed = confirmsPendingShift(frame, pending, next, delta);
    if (!confirmed) {
        if (qAbs(shift) > rows / kMaxBandDivisor) return Result::NeedOverlap;
        m_pendingBrowserTail = frame;
        m_pendingHoverPosition = position;
        return Result::NeedOverlap;
    }
    if (overlap < rows) {
        if (qint64(position + rows) * frame.width() > m_limit) return Result::Limit;
        m_output.chop((overlap - cut) * stride);
        m_output.append(reinterpret_cast<const char*>(frame.constScanLine(cut)), (rows - cut) * stride);
    }
    m_position = position;
    m_anchor = frame;
    m_rows = next;
    m_lastGrowth = 0;
    return overlap == rows ? Result::Revisited : Result::Advanced;
}

// A video grid may fill in thumbnails after the scroll stops. Only refresh
// the last append after two identical samples. Preserve the seed and every
// previous join. A simultaneous hover repaint needs a matching top band,
// a stable side strip and two identical observations of the whole viewport.
ManualScrollReplay::Result ManualScrollReplay::confirmBrowserTail(const QImage& frame, const QImage& pending)
{
    const int rows = frame.height();
    const int tail = m_browserAppendRows;
    if (hasGap() || m_header || m_footer || tail < kMinStableTailRows || m_position + rows != height())
        return Result::NeedOverlap;
    const auto stride = frame.bytesPerLine();
    const auto* prior = reinterpret_cast<const char*>(m_anchor.constBits());
    const int top = rows / kMaxBandDivisor;
    const int middle = rows - tail - rows / 2;
    const bool stableBody = middle >= 0
        && !std::memcmp(prior + middle * stride, frame.constScanLine(middle), (rows / 2) * stride);
    if (!stableBody && std::memcmp(prior, frame.constBits(), top * stride)) return Result::NeedOverlap;
    const bool hover = std::memcmp(prior, frame.constBits(), (rows - tail) * stride) != 0;
    if (!stableBody && hover && !localizedMedia(frame, prior, top, rows - tail)) return Result::NeedOverlap;

    auto hashes = computeRowHashes(frame);
    const int minimum = ShiftEstimatorOptions{}.minDistinctMatches;
    if (hover && estimateVerticalShift(m_rows, hashes).distinctMatches >= minimum)
        return Result::NeedOverlap;
    QSet<quint64> support;
    const int stable = hover && !stableBody ? top : rows - tail;
    for (int y = stableBody ? middle : 0; y < stable && support.size() < minimum; ++y)
        support.insert(hashes[y]);
    int changed = 0;
    for (int y = rows - tail; y < rows; ++y) changed += hashes[y] != m_rows[y];
    if (changed < kMinStableTailRows || support.size() < minimum) return Result::NeedOverlap;

    if (frame != pending) {
        m_pendingBrowserTail = frame;
        return Result::NeedOverlap;
    }
    return refreshBrowserTail(frame, std::move(hashes), tail);
}

ManualScrollReplay::Result ManualScrollReplay::refreshBrowserTail(const QImage& frame, QVector<quint64> hashes, int tail)
{
    const auto bytes = tail * frame.bytesPerLine();
    std::memcpy(m_output.data() + m_output.size() - bytes, frame.constScanLine(frame.height() - tail), bytes);
    m_position = height() - frame.height();
    m_anchor = frame;
    m_rows = std::move(hashes);
    m_browserRepaint = true;
    m_lastGrowth = 0;
    return Result::Refreshed;
}

// Browser overlays (hovered rows, floating menus, sticky headers) can
// repaint already committed pixels. Only reuse them when the raw image
// establishes motion and a textured, byte-exact band seals the join.
ManualScrollReplay::Result ManualScrollReplay::tryBrowserOverlap(const QImage& frame, std::optional<int> top,
                                                                  const QImage& pending)
{
    if (hasGap()) return Result::NeedOverlap;
    const int rows = frame.height();
    const auto stride = frame.bytesPerLine();
    auto next = computeRowHashes(frame);
    ShiftEstimatorOptions options;
    options.minOverlapRows = minimumOverlap(rows);
    // A low vote ratio nominates a displacement only. Weak candidates
    // must also pass the full-width moving run check below.
    options.minMatchRatio = kBrowserCandidateRatio;
    const auto motion = estimateVerticalShift(m_rows, next, options);
    const bool moving = motion.status == ShiftEstimate::Status::Found && motion.shift != 0;
    const int shift = moving ? motion.shift : 0;
    const int position = m_position + shift;
    if (position < 0 || (top && position != *top)
        || motion.status == ShiftEstimate::Status::Ambiguous
        || (!moving && motion.staticRows * 100 < rows * kMinMediaStablePercent)
        || (moving && (stationaryBody(m_rows, next)
                       || competingShift(m_rows, next, 0, 0, shift, options.minOverlapRows))))
        return Result::NeedOverlap;

    const int overlap = qMin(rows, height() - position);
    const int seam = overlap - kBrowserSeamRows;
    if (seam < 0) return Result::NeedOverlap;
    // A stationary repaint is relative to the last raw view. The canvas
    // can already contain frozen pixels from several older overlays.
    const auto* saved = moving ? m_output.constData() + position * stride
                               : reinterpret_cast<const char*>(m_anchor.constBits());
    const bool stationary = !moving && motion.distinctMatches < options.minDistinctMatches;
    if (stationary && motion.staticRows * 100 >= rows * kMinStablePercent
        && (m_footer || !m_sidebars.isEmpty()) && m_position + rows == height()) {
        // Streaming replies repaint a small region above the fixed composer.
        // Reuse the bounded stationary update only at the live edge.
        const auto update = tryRepaint(frame, m_position);
        if (update == Result::Refreshed) return update;
    }
    if (m_footer || m_header) return Result::NeedOverlap;
    if (moving) {
        std::optional<int> end;
        if (!m_sidebars.isEmpty() && motion.matchedRows >= motion.overlapRows * kSidebarMotionRatio)
            end = browserFooterSeam(frame, saved, m_rows, next, overlap, options);
        if (!end && qAbs(shift) <= rows / kMaxBandDivisor)
            end = browserMediaSeam(frame, saved, m_rows, next, overlap, motion, options);
        // A second card can start playing below a previously frozen one.
        // Confirm the cut against both the last raw viewport and the canvas.
        if (!end && m_browserRepaint && shift > 0 && shift <= rows / kMaxBandDivisor
            && m_position + rows == height() && motion.matchedRows >= options.minOverlapRows) {
            const auto* raw = reinterpret_cast<const char*>(m_anchor.constScanLine(shift));
            auto proof = options;
            proof.minOverlapRows = kBrowserSeamRows;
            const auto cut = verifiedBrowserRun(frame, raw, m_rows, next, overlap, overlap / 2, proof);
            constexpr int kStableColumns = 3;
            const int seal = ShiftEstimatorOptions{}.minOverlapRows;
            if (cut && *cut >= seal && *cut < overlap && localizedMedia(frame, saved, *cut, overlap)
                && !std::memcmp(saved + (*cut - seal) * stride, frame.constScanLine(*cut - seal), seal * stride)
                && movingColumn(frame, saved, shift, overlap, kStableColumns, 0))
                end = cut;
        }
        // Returning to the live edge after a jump can expose a late
        // thumbnail. The previous anchor belongs to the rewound view.
        if (shift > 0 && position + rows >= height() && (!end || overlap == rows)
            && returnedBrowserTail(frame, saved, m_rows, next, overlap, m_browserAppendRows)) {
            if (frame != pending) {
                m_pendingBrowserTail = frame;
                return Result::NeedOverlap;
            }
            if (overlap == rows)
                return refreshBrowserTail(frame, std::move(next), m_browserAppendRows);
            // The user can scroll past the old frontier before the repaint settles.
            end = overlap - m_browserAppendRows;
        }
        if (end) {
            if (qint64(position + rows) * frame.width() > m_limit) return Result::Limit;
            if (overlap < rows) {
                m_output.chop((overlap - *end) * stride);
                const auto* body = reinterpret_cast<const char*>(frame.constScanLine(*end));
                m_output.append(body, (rows - *end) * stride);
            }
            m_position = position;
            m_anchor = frame;
            m_rows = std::move(next);
            m_browserRepaint = true;
            m_lastGrowth = *end == overlap ? rows - overlap : 0;
            return overlap == rows ? Result::Revisited : Result::Advanced;
        }
        if (motion.matchedRows < motion.overlapRows * ShiftEstimatorOptions{}.minMatchRatio)
            return Result::NeedOverlap;
    }
    const bool seamChanged = std::memcmp(saved + seam * stride, frame.constScanLine(seam),
                                         kBrowserSeamRows * stride) != 0;
    if (seamChanged || (!moving && motion.staticRows * 100 < rows * kMinStablePercent)) {
        const int tail = qMin(m_lastGrowth, rows / kTailDivisor);
        if (!stationary || (tail && !std::memcmp(saved, frame.constBits(), (rows - tail) * stride))
            || !localizedMedia(frame, saved, 0, rows)) return Result::NeedOverlap;
        // Freeze playback only with stationary texture outside the video.
        QSet<quint64> unchanged;
        for (int y = 0; y < rows && unchanged.size() < options.minDistinctMatches; ++y)
            if (m_rows[y] == next[y]) unchanged.insert(next[y]);
        if (unchanged.size() < options.minDistinctMatches) return Result::NeedOverlap;
        m_browserRepaint = true;
        return Result::Unchanged;
    }

    int changedRows = 0;
    int lastChanged = -1;
    qint64 changedPixels = 0;
    QSet<quint64> detail;
    for (int y = 0; y < overlap; ++y) {
        const auto* prior = reinterpret_cast<const QRgb*>(saved + y * stride);
        const auto* raw = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        if (!std::memcmp(prior, raw, stride)) {
            if (y >= overlap / 2 && (!moving || next[y] != m_rows[y]))
                detail.insert(next[y]);
            continue;
        }
        ++changedRows;
        lastChanged = y;
        for (int x = 0; x < frame.width(); ++x)
            changedPixels += prior[x] != raw[x];
    }
    // A collapsing news masthead can cover a third of the overlap.
    // Only permit that larger area with a fully matching lower body.
    const int areaDivisor = moving && lastChanged < overlap / kMaxBandDivisor
        ? kMaxBandDivisor : kMaxDynamicAreaDivisor;
    if (detail.size() < options.minDistinctMatches || changedRows > overlap / kMaxDynamicHeightDivisor
        || changedPixels < kMinRepaintPixels
        || changedPixels * areaDivisor > qint64(overlap) * frame.width())
        return Result::NeedOverlap;

    if (moving) {
        QImage frozen = frame;
        std::memcpy(frozen.bits(), saved, overlap * stride);
        const auto result = observePacked(frozen, position);
        if (result != Result::Advanced && result != Result::Revisited) return result;
    }
    m_browserRepaint = true;
    m_anchor = frame;
    m_rows = std::move(next);
    if (!moving) return Result::Unchanged;
    return overlap == rows ? Result::Revisited : Result::Advanced;
}

// Only try this after the exact join failed. Never infer motion from pixels
// we replace, and never repair across the seam into newly exposed rows.
ManualScrollReplay::Result ManualScrollReplay::tryRepaint(const QImage& frame, int top)
{
    const int shift = top - m_position;
    const int width = frame.width();
    const int rows = frame.height();
    const int end = qMin(rows, height() - top) - m_footer;
    const auto stride = frame.bytesPerLine();
    const ShiftEstimatorOptions options;
    if (shift < 0 || end - m_header < options.minOverlapRows) return Result::NeedOverlap;
    const auto hashes = computeRowHashes(frame);
    if (shift) {
        const auto motion = estimateVerticalShift(m_rows, hashes, options);
        if (motion.status != ShiftEstimate::Status::Found || motion.shift != shift)
            return Result::NeedOverlap;
    }

    QRect changed;
    int pixels = 0;
    for (int y = m_header; y < end; ++y) {
        const auto* saved = reinterpret_cast<const QRgb*>(m_output.constData() + (top + y) * stride);
        const auto* incoming = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        if (!std::memcmp(saved, incoming, stride)) continue;
        if (y >= end - kMinStableTailRows) return Result::NeedOverlap;
        int left = 0;
        int right = width - 1;
        while (saved[left] == incoming[left]) ++left;
        while (saved[right] == incoming[right]) --right;
        changed |= QRect(left, y, right - left + 1, 1);
        if (changed.width() == width
            || changed.height() * kMaxDynamicHeightDivisor > end - m_header
            || qint64(changed.width()) * changed.height() * kMaxDynamicAreaDivisor
                > qint64(width) * (end - m_header))
            return Result::NeedOverlap;
        for (int x = left; x <= right && pixels < kMinRepaintPixels; ++x)
            pixels += saved[x] != incoming[x];
    }
    // A previously observed caret can leave just one pixel at the top.
    const QRect document = changed.translated(0, top);
    if (changed.isEmpty() || (pixels < kMinRepaintPixels && !m_dynamic.contains(document)))
        return Result::NeedOverlap;

    QSet<quint64> stable;
    for (int y = m_header; y < end && stable.size() < options.minDistinctMatches; ++y) {
        if (y < changed.top() || y > changed.bottom()) stable.insert(hashes[y]);
    }
    if (stable.size() < options.minDistinctMatches) return Result::NeedOverlap;

    const bool clipped = changed.top() == m_header
        || (document.intersects(m_dynamic) && m_dynamic.top() < top + m_header);
    if (clipped && !document.intersects(m_dynamic)) return Result::NeedOverlap;
    if (!shift) {
        // Refresh only a complete stationary observation. Fixed bands and
        // all other pixels must still agree with the committed viewport.
        if (std::memcmp(m_anchor.constBits(), frame.constBits(), m_header * stride)
            || (m_footer && std::memcmp(m_anchor.constScanLine(end), frame.constScanLine(end),
                                        m_footer * stride)))
            return Result::NeedOverlap;
        if (clipped) return Result::Unchanged;
        std::memcpy(m_output.data() + (top + changed.y()) * stride,
                    frame.constScanLine(changed.y()), changed.height() * stride);
        m_anchor = frame;
        m_rows = hashes;
        m_dynamic = document;
        m_lastGrowth = 0;
        return Result::Refreshed;
    }

    // Freeze the overlap at its last complete sample. Retry on a copy so
    // a failed join still records the original pixels as missing evidence.
    QImage frozen = frame;
    std::memcpy(frozen.scanLine(changed.y()), m_output.constData() + (top + changed.y()) * stride,
                changed.height() * stride);
    const auto result = observePacked(frozen, top);
    if (!clipped && (result == Result::Advanced || result == Result::Revisited))
        m_dynamic = document;
    return result;
}

ManualScrollReplay::Result ManualScrollReplay::trySidebar(const QImage& frame, std::optional<int> measuredTop, bool browser)
{
    // Full-width bars interrupt the vertical divider. Score it where the
    // document moves, while checking stationarity over the entire panel.
    const auto unchanged = [&](int y) {
        return std::memcmp(m_anchor.constScanLine(y), frame.constScanLine(y), frame.bytesPerLine()) == 0;
    };
    int top = 0;
    int bottom = frame.height();
    while (top < bottom && unchanged(top)) ++top;
    while (bottom > top && unchanged(bottom - 1)) --bottom;
    const auto left = stationaryEdge(m_anchor, frame, false, top, bottom);
    const auto right = stationaryEdge(m_anchor, frame, true, top, bottom);
    if (left.isEmpty() && right.isEmpty()) return Result::NeedOverlap;
    // Keep at least half of the original width for independent body evidence.
    if (left.width() + right.width() > frame.width() / 2) return Result::NeedOverlap;

    // Commit the split only when the normal matcher verifies an actual
    // advance. A rejected proposal must not alter the anchor or gap history.
    ManualScrollReplay trial(m_limit);
    auto seed = m_anchor;
    auto current = frame;
    trial.m_missing = m_missing;
    for (const auto& side : {left, right}) {
        if (side.isEmpty()) continue;
        const auto panel = m_anchor.copy(side);
        if (panel.isNull()) return Result::Limit;
        trial.m_sidebars.append(Sidebar{panel, side.x()});
        maskSidebar(seed, side);
        maskSidebar(current, side);
        for (auto& missed : trial.m_missing) {
            if (!matchesSidebar(missed.image, panel, side.x())) return Result::NeedOverlap;
            maskSidebar(missed.image, side);
        }
    }
    trial.m_footerCandidate = m_footerCandidate;
    trial.m_origin = m_origin;
    trial.m_dynamic = m_dynamic;
    trial.m_browserRepaint = m_browserRepaint;
    trial.observePacked(seed, std::nullopt);
    trial.m_untracked = m_untracked;
    auto result = trial.observePacked(current, measuredTop);
    // With two stationary edges, require the normal exact body join
    // before committing either mask.
    if (browser && trial.m_sidebars.size() == 1 && result == Result::NeedOverlap)
        result = trial.tryBrowserOverlap(current, measuredTop);
    // A stationary edit cannot establish a fixed sidebar. Commit the
    // repaint against the unmasked seed and leave the split undecided.
    if (result == Result::Refreshed) return tryRepaint(frame, m_position);
    if (result == Result::Advanced) *this = std::move(trial);
    return result;
}

ManualScrollReplay::Result ManualScrollReplay::observePacked(const QImage& frame, std::optional<int> top)
{
    const int width = frame.width();
    const int rows = frame.height();
    const auto stride = frame.bytesPerLine();
    if (m_anchor.isNull()) {
        m_anchor = frame;
        m_rows = computeRowHashes(frame);
        m_output.append(reinterpret_cast<const char*>(frame.constBits()), rows * stride);
        return Result::Started;
    }
    if ((!top || *top == m_position) && (m_anchor == frame || isRoundingRepaint(m_anchor, frame)))
        return Result::Unchanged;

    auto next = computeRowHashes(frame);
    ShiftEstimatorOptions options;
    options.minOverlapRows = minimumOverlap(rows);
    auto estimate = estimateVerticalShift(m_rows, next, options);
    if (estimate.status == ShiftEstimate::Status::InsufficientDetail)
        estimate = estimateVerticalShift(transitions(m_rows), transitions(next), options);
    const bool visual = estimate.status == ShiftEstimate::Status::Found && estimate.shift != 0;
    const int shift = top ? *top - m_position : estimate.shift;
    // An absolute offset can disambiguate a textureless overlap. It cannot
    // override a conflicting visual displacement, bridge a jump or skip pixels.
    if ((!top && !visual) || (visual && estimate.shift != shift) || !shift || shift < -m_position
        || rows - qAbs(shift) < options.minOverlapRows)
        return Result::NeedOverlap;

    const int position = m_position + shift;
    const int previousHeight = height();
    const int overlap = qMin(rows, previousHeight - position);
    const auto* prior = m_output.constData() + position * stride;
    const auto* current = reinterpret_cast<const char*>(frame.constBits());
    int header = m_header;
    int footer = m_footer;
    // Lock both boundaries at the first verified advance. Re-estimating
    // them on later frames could conceal changed document content.
    if (visual && previousHeight == rows && std::memcmp(prior, current, overlap * stride) != 0) {
        int bodyX = 0;
        int bodyWidth = frame.width();
        for (const auto& side : std::as_const(m_sidebars)) {
            if (side.x == 0) bodyX = side.image.width();
            bodyWidth -= side.image.width();
        }
        header = fixedBand(m_anchor, frame, m_rows, next, shift, false, bodyX, bodyWidth);
        footer = fixedBand(m_anchor, frame, m_rows, next, shift, true, bodyX, bodyWidth);
    }
    // A longer second step can put the whole footer beyond the overlap.
    // Check the candidate bytes against the original seed even in that case.
    if (!footer && visual && previousHeight == rows && m_footerCandidate.rows
        && shift >= m_footerCandidate.rows) {
        const int start = rows - m_footerCandidate.rows;
        if (!std::memcmp(m_anchor.constScanLine(start), frame.constScanLine(start),
                         m_footerCandidate.rows * stride))
            footer = m_footerCandidate.rows;
    }
    const int bottom = rows - footer;
    if (bottom - header - qAbs(shift) < options.minOverlapRows
        || std::memcmp(m_output.constData(), current, header * stride) != 0
        || (footer && std::memcmp(m_anchor.constScanLine(bottom), current + bottom * stride, footer * stride) != 0)
        || (!top && competingShift(m_rows, next, header, footer, shift, options.minOverlapRows)))
        return Result::NeedOverlap;

    const int sharedRows = overlap - header - footer;
    const auto overlapBytes = sharedRows * stride;
    const bool repaint = std::memcmp(prior + header * stride, current + header * stride, overlapBytes) != 0;
    const int tail = qMin(m_lastGrowth, rows / kTailDivisor);
    if (repaint) {
        // A browser can paint the bottom strip late. Only reconsider pixels
        // from the last append, never the seed or a previously verified seam.
        // Require a stationary correction and a second, shifted observation.
        if (!visual || !tail || shift <= 0 || sharedRows - tail < options.minOverlapRows
            || m_missing.size() != 1)
            return Result::NeedOverlap;
        if (m_missing.first().top && *m_missing.first().top != m_position) return Result::NeedOverlap;
        const auto& correction = m_missing.first().image;
        const auto* pixels = reinterpret_cast<const char*>(correction.constBits());
        if (std::memcmp(pixels, m_anchor.constBits(), (bottom - tail) * stride) != 0
            || (footer && std::memcmp(pixels + bottom * stride, current + bottom * stride, footer * stride) != 0)
            || std::memcmp(pixels + (shift + header) * stride, current + header * stride, overlapBytes) != 0
            || competingShift(computeRowHashes(correction), next, header, footer, shift, options.minOverlapRows))
            return Result::NeedOverlap;
    }
    if (qint64(width) * (position + rows) > m_limit) return Result::Limit;
    if (repaint) {
        std::memcpy(m_output.data() + (previousHeight - footer - tail) * stride,
                    current + (overlap - footer - tail) * stride, tail * stride);
        m_missing.clear();
    }
    if (overlap < rows) {
        // Replace the old footer with the new body rows followed by one footer.
        m_output.chop(footer * stride);
        m_output.append(current + (overlap - footer) * stride, (rows - overlap + footer) * stride);
    }
    if (previousHeight == rows && footer) {
        for (auto& side : m_sidebars) {
            if (horizontalDivider(side.image, bottom, 0, side.image.width()))
                side.footer = footer;
        }
    }
    m_position = position;
    m_header = header;
    m_footer = footer;
    m_rows = std::move(next);
    m_anchor = frame;
    if (overlap < rows) resolve(previousHeight);
    // An older unresolved jump is never evidence of a new stationary paint.
    m_lastGrowth = hasGap() ? 0 : rows - overlap;
    return overlap < rows ? Result::Advanced : Result::Revisited;
}

} // namespace snaptray::scrollcapture
