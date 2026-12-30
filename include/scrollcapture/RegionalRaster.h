#pragma once

#include "RegionalDisplacement.h"
#include <QColorSpace>

namespace snaptray::scrollcapture::regional {

// Both samples must be intermediate shades of an edge still visible in
// neighbouring, unchanged pixels. A faint mark on a flat page is content.
inline bool onStableEdge(const QImage& before, const QImage& after, int step, int x, int y)
{
    constexpr int kRadius = 2;
    const auto old = before.pixel(x, y + step);
    const auto now = after.pixel(x, y);
    bool darker = false;
    bool lighter = false;
    const auto below = [](QRgb p, QRgb q) {
        return qRed(p) < qRed(q) && qGreen(p) < qGreen(q) && qBlue(p) < qBlue(q);
    };
    for (int j = (std::max)(0, y - kRadius); j <= (std::min)(y + kRadius, after.height() - step - 1); ++j) {
        for (int i = (std::max)(0, x - kRadius); i <= (std::min)(x + kRadius, after.width() - 1); ++i) {
            const auto pixel = after.pixel(i, j);
            if (pixel != before.pixel(i, j + step) || qAlpha(pixel) != 255) continue;
            darker |= below(pixel, old) && below(pixel, now);
            lighter |= below(old, pixel) && below(now, pixel);
        }
    }
    return darker && lighter;
}

// A small number of isolated, low-amplitude edge redraws can make an
// otherwise exact overlap unusable. The caller requires a second settled
// sample at the same native position. Keep the earlier pixels verbatim.
// Never adjust alpha, change any new row, or relax the strict join itself.
inline QImage reconcileRaster(const QImage& before, const QImage& after, int step)
{
    constexpr int kMaxPixels = 32;
    constexpr int kMaxChannelDelta = 8;
    constexpr int kMinOverlapPerEdit = 4096;
    if (before.isNull() || before.size() != after.size() || step <= 0 || step >= before.height() / 2
        || before.format() != QImage::Format_ARGB32 || before.format() != after.format()
        || before.colorSpace() != after.colorSpace()) return {};

    const int rows = before.height() - step;
    const int budget = int(std::min<qint64>(kMaxPixels, qint64(rows) * before.width() / kMinOverlapPerEdit));
    QVector<QPoint> edits;
    for (int y = 0; y < rows; ++y) {
        const auto* a = reinterpret_cast<const QRgb*>(before.constScanLine(y + step));
        const auto* b = reinterpret_cast<const QRgb*>(after.constScanLine(y));
        if (!std::memcmp(a, b, size_t(before.width()) * sizeof(QRgb))) continue;
        for (int x = 0; x < before.width(); ++x) {
            if (a[x] == b[x]) continue;
            if (edits.size() >= budget || qAlpha(a[x]) != 255 || qAlpha(b[x]) != 255
                || qAbs(qRed(a[x]) - qRed(b[x])) > kMaxChannelDelta
                || qAbs(qGreen(a[x]) - qGreen(b[x])) > kMaxChannelDelta
                || qAbs(qBlue(a[x]) - qBlue(b[x])) > kMaxChannelDelta
                || !onStableEdge(before, after, step, x, y)) return {};
            edits.append({x, y});
        }
    }
    if (edits.isEmpty()
        || estimateRegionalMotion(before, after, step).status != RegionalMotion::Status::Candidate) return {};
    auto aligned = after.copy();
    if (aligned.isNull()) return {};
    for (const auto& p : edits) aligned.setPixel(p, before.pixel(p.x(), p.y() + step));
    return aligned;
}

} // namespace snaptray::scrollcapture::regional
