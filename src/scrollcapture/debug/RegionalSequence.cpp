#include "RegionalSequence.h"

#include <cstring>

namespace SnapTray {
using namespace snaptray::scrollcapture;

bool RegionalSequence::seed(QImage image)
{
    if (active() || image.isNull() || image.format() != QImage::Format_ARGB32) return false;
    m_last.image = std::move(image);
    return true;
}

bool RegionalSequence::advanceCovered(int step, const QImage& middle, int intermediate, const QImage& end)
{
    const int trim = covered();
    const int h = end.height();
    const int clean = h - trim;
    if (!trim || intermediate <= 0 || step <= intermediate || step <= trim
        || qint64(height() + trim + step) * width() > kDefaultMaxScrollContentPixels) return false;

    // The control may change against a new background. Require the next
    // two views to reveal the entire missing edge, then compare all their
    // common, unobstructed rows. Reserve the covered band again at the end.
    auto recovered = m_last;
    if (!regional::recoverCoveredEdge(recovered, m_step,
            {middle, m_step + intermediate}, {end, m_step + step})) return false;
    const int delta = step - intermediate;
    const size_t bytes = size_t(width()) * sizeof(QRgb);
    for (int y = delta; y < clean; ++y) {
        if (std::memcmp(middle.constScanLine(y), end.constScanLine(y - delta), bytes)) return false;
    }
    Seam next;
    next.trimBottom = trim;
    next.overlays = m_last.overlays;
    next.image = QImage(width(), clean + step, QImage::Format_ARGB32);
    if (next.image.isNull()) return false;
    next.image.setColorSpace(end.colorSpace());
    next.image.setDevicePixelRatio(end.devicePixelRatio());
    for (int y = 0; y < clean + step; ++y) {
        const auto* source = y < h ? recovered.image.constScanLine(recovered.image.height() - h + y)
                                   : end.constScanLine(y - step);
        const auto* pixels = reinterpret_cast<const QRgb*>(source);
        if (std::any_of(pixels, pixels + width(), [](QRgb p) { return qAlpha(p) != 255; })) return false;
        std::memcpy(next.image.scanLine(y), source, bytes);
    }
    // Work on a private candidate: a failed continuation must not replace
    // even a single row of the user's last committed preview.
    auto candidate = *this;
    candidate.m_last = std::move(recovered);
    if (!candidate.append(std::move(next), step, h)) return false;
    *this = std::move(candidate);
    return true;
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
        if (closeRows <= 0 || overlap <= h / 2 || next.image.height() <= overlap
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
