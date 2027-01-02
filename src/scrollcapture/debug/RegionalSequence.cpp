#include "RegionalSequence.h"
#include "ManualScrollReplay.h"

#include <cstring>

namespace SnapTray {
using namespace snaptray::scrollcapture;

bool RegionalSequence::seed(QImage image)
{
    if (active() || image.isNull() || image.format() != QImage::Format_ARGB32) return false;
    m_last.image = std::move(image);
    return true;
}

RegionalSequence::Recovery RegionalSequence::advanceCovered(const QImage& previous, int step,
                                                            const QImage& middle, int intermediate,
                                                            const QImage& end)
{
    const int trim = withheld();
    const int reveal = covered();
    const int h = end.height();
    const int clean = h - reveal;
    if (!reveal || intermediate < reveal || step <= intermediate
        || qint64(height() + trim + step) * width() > kDefaultMaxScrollContentPixels) return Recovery::Rejected;

    if (regional::conflictsBeforeJoin(previous, middle, end, step, intermediate,
                                      regional::DuplicatePolicy::CheckExposedCopies))
        return Recovery::Rejected;

    // The control may change against a new background. Require the next
    // two views to reveal the entire missing edge, then compare all their
    // common, unobstructed rows. Reserve the covered band again at the end.
    auto recovered = m_last;
    if (!regional::recoverCoveredEdge(recovered, m_step,
            {middle, m_step + intermediate}, {end, m_step + step})) return Recovery::Rejected;
    if (previous.size() != end.size() || previous.format() != end.format()) return Recovery::Rejected;
    const size_t bytes = size_t(width()) * sizeof(QRgb);
    // The rectangular trim is an output boundary, not a visibility mask.
    // Check each earlier view through the last row visible in the later
    // view. Only the previously proved footprint can hide a disagreement.
    auto repeated = m_last.obscured;
    QSet<QPoint> used;
    const auto matches = [&](const QImage& a, const QImage& b, int delta, int start, bool fresh) {
        const int stop = (std::min)(h, clean + delta);
        for (int y = start; y < stop; ++y) {
            const auto* old = reinterpret_cast<const QRgb*>(a.constScanLine(y));
            const auto* now = reinterpret_cast<const QRgb*>(b.constScanLine(y - delta));
            if (y < clean) {
                if (std::memcmp(old, now, bytes)) return false;
                continue;
            }
            for (int x = 0; x < width(); ++x) {
                // A pixel which has become visible cannot exempt a later
                // change at that location on the strength of an old mask.
                const QPoint point(x, y);
                if (old[x] == now[x]) {
                    // If the donor still shows the old control, a matching
                    // shifted sample may be the same control growing into
                    // the overlap. There is no clean copy of this pixel.
                    if (fresh && m_last.obscured.contains(point) && previous.pixel(point) == old[x])
                        return false;
                    repeated.remove(point);
                } else if (!repeated.contains(point)) {
                    return false;
                } else if (fresh) {
                    used.insert(point);
                }
            }
        }
        return true;
    };
    const int delta = step - intermediate;
    if (!matches(previous, middle, intermediate, h - trim, false)
        || !matches(previous, end, step, h - trim, false)
        || !matches(middle, end, delta, delta, true)) return Recovery::Rejected;
    // Never publish a disagreement on the strength of a previous mask.
    // If part of the control remains but a shadow changed, keep only the
    // newer observation as a possible donor. Another independent check
    // must pass within the original overlap and session budgets.
    const auto changed = [&](QPoint point) {
        return previous.pixel(point) != middle.pixel(point) || middle.pixel(point) != end.pixel(point);
    };
    repeated.removeIf(changed);
    if (std::any_of(used.cbegin(), used.cend(), changed)) {
        // Retiring the middle view is safe only if the newer observation
        // already covers its full edge. Otherwise keep the old segment.
        return repeated.isEmpty() || delta < reveal ? Recovery::Rejected : Recovery::Pending;
    }
    Seam next;
    next.overlays = m_last.overlays;
    next.revealRows = reveal;
    next.trimBottom = regional::witnessedTrim(next.overlays, h, step, intermediate, reveal, false);
    next.obscured = std::move(repeated);
    next.checkDeferredRows(middle, end, delta, next.obscured);
    next.image = QImage(width(), h + step - next.trimBottom, QImage::Format_ARGB32);
    if (next.image.isNull()) return Recovery::Rejected;
    next.image.setColorSpace(end.colorSpace());
    next.image.setDevicePixelRatio(end.devicePixelRatio());
    for (int y = 0; y < next.image.height(); ++y) {
        const auto* source = y < h ? recovered.image.constScanLine(recovered.image.height() - h + y)
                                   : end.constScanLine(y - step);
        const auto* pixels = reinterpret_cast<const QRgb*>(source);
        if (std::any_of(pixels, pixels + width(), [](QRgb p) { return qAlpha(p) != 255; })) return Recovery::Rejected;
        std::memcpy(next.image.scanLine(y), source, bytes);
    }
    // Work on a private candidate: a failed continuation must not replace
    // even a single row of the user's last committed preview.
    auto candidate = *this;
    candidate.m_last = std::move(recovered);
    if (!candidate.append(std::move(next), step, h)) return Recovery::Rejected;
    *this = std::move(candidate);
    return Recovery::Verified;
}

bool RegionalSequence::appendStickyRail(const QImage& previous, const QImage& frame, int step)
{
    const int h = frame.height();
    if (covered() || withheld() || frame.format() != QImage::Format_ARGB32
        || (active() && (width() != frame.width() || last().height() < h))
        || !verifiedStickyRail(previous, frame, step)) return false;

    // Keep every accepted row, including the original title and rail.
    // Only copy newly exposed rows from the bottom of the raw viewport.
    Seam next;
    next.image = QImage(frame.width(), h + step, frame.format());
    if (next.image.isNull()) return false;
    next.image.setColorSpace(frame.colorSpace());
    next.image.setDevicePixelRatio(frame.devicePixelRatio());
    const auto& prefix = active() ? last() : previous;
    const auto bytes = next.image.bytesPerLine();
    for (int y = 0; y < h + step; ++y) {
        const auto* source = y < h ? prefix.constScanLine(prefix.height() - h + y)
                                   : frame.constScanLine(y - step);
        const auto* row = reinterpret_cast<const QRgb*>(source);
        if (std::any_of(row, row + frame.width(), [](QRgb p) { return qAlpha(p) != 255; })) return false;
        std::memcpy(next.image.scanLine(y), source, bytes);
    }
    return append(std::move(next), step, h);
}

bool RegionalSequence::append(Seam next, int step, int h)
{
    // At most one strip per committed step, bounded even if a future
    // backend increases its own step budget.
    constexpr int kMaxStrips = 512;
    if (m_strips.size() >= kMaxStrips) return false;
    const int w = next.image.width();
    if (!next.error.isEmpty() || next.image.isNull() || covered()
        || next.image.format() != QImage::Format_ARGB32 || next.trimTop < 0 || next.trimBottom < 0
        || step <= 0 || step >= h / 2 || qint64(w) * (h + qint64(step)) > kDefaultMaxScrollContentPixels
        || next.image.height() + next.trimTop + next.trimBottom != h + step)
        return false;
    if (active()) {
        if (width() != w || m_last.image.colorSpace() != next.image.colorSpace()) return false;
        const int overlap = h - next.trimTop;
        const int closeRows = m_last.image.height() - overlap;
        // A recovery can add only the previously withheld rows. The
        // newest viewport then contributes evidence but no extra rows.
        if (closeRows <= 0 || overlap <= h / 2 || next.image.height() < overlap
            || (next.image.height() == overlap && !next.revealRows)
            || qint64(height() + step) * w > kDefaultMaxScrollContentPixels) return false;
        for (int y = 0; y < overlap; ++y) {
            if (std::memcmp(m_last.image.constScanLine(closeRows + y), next.image.constScanLine(y),
                            size_t(w) * sizeof(QRgb))) return false;
        }
        const auto strip = m_last.image.copy(0, 0, w, closeRows);
        if (strip.isNull()) return false;
        m_strips.append(strip);
        m_closed += closeRows;
    }
    m_last = std::move(next);
    m_step = step;
    return true;
}

QImage RegionalSequence::finish(bool upward, const std::function<bool()>& cancelled) const
{
    if (!active() || cancelled()) return {};
    if (m_strips.isEmpty()) return upward ? last().flipped(Qt::Vertical) : last();
    QImage output(width(), height(), QImage::Format_ARGB32);
    if (output.isNull()) return {};
    output.setColorSpace(last().colorSpace());
    int row = 0;
    const auto appendPart = [&](const QImage& part) {
        for (int i = 0; i < part.height(); ++i, ++row)
            std::memcpy(output.scanLine(upward ? height() - 1 - row : row), part.constScanLine(i),
                        size_t(width()) * sizeof(QRgb));
    };
    for (const auto& part : m_strips) {
        if (cancelled()) return {};
        appendPart(part);
    }
    appendPart(last());
    return output;
}

} // namespace SnapTray
