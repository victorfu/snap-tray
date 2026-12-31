#pragma once

#include "utils/ImageBlur.h"
#include <QPainter>
#include <QPixmap>
#include <algorithm>
#include <cstring>

namespace SnapTray::Mosaic {

constexpr int kMinBlockSize = 8;

// Samples are clipped to the patch before averaging straight ARGB channels.
inline QRgb average(const QImage& patch, const QRect& sample)
{
    // Read and write in native byte order so the same loop works on either endian.
    qint64 sums[sizeof(QRgb)] = {};
    for (int y = sample.top(); y <= sample.bottom(); ++y) {
        const uchar* pixel = patch.constScanLine(y) + sample.left() * sizeof(QRgb);
        const uchar* end = pixel + sample.width() * sizeof(QRgb);
        for (; pixel != end; pixel += sizeof(QRgb)) {
            sums[0] += pixel[0];
            sums[1] += pixel[1];
            sums[2] += pixel[2];
            sums[3] += pixel[3];
        }
    }
    const qint64 count = qint64(sample.width()) * sample.height();
    QRgb color;
    auto* channels = reinterpret_cast<uchar*>(&color);
    for (size_t i = 0; i < sizeof(color); ++i) channels[i] = uchar(sums[i] / count);
    return color;
}

inline QImage pixelate(const QPixmap& source, const QRect& bounds, int block)
{
    // Align to the source grid, including strokes that extend past the canvas.
    const auto align = [block](int x) { return x - (x % block + block) % block; };
    const QPoint start(align(bounds.left()), align(bounds.top()));
    const QPoint last(align(bounds.right()), align(bounds.bottom()));
    const QRect grid(start, last + QPoint(block - 1, block - 1));
    const QRect fetch = grid.intersected(source.rect());
    if (fetch.isEmpty()) return {};

    QImage patch = source.toImage();
    QPoint origin;
    if (patch.format() != QImage::Format_RGB32 && patch.format() != QImage::Format_ARGB32) {
        patch = patch.copy(fetch).convertToFormat(QImage::Format_ARGB32);
        origin = fetch.topLeft();
    }
    QImage result(bounds.size(), QImage::Format_ARGB32);
    if (patch.isNull() || result.isNull()) return {};
    result.fill(Qt::transparent);
    for (int y = start.y(); y <= bounds.bottom(); y += block) {
        // Every scanline in the same block row has identical colors.
        const int first = qMax(y, bounds.top()) - bounds.top();
        const int lastRow = qMin(y + block - 1, bounds.bottom()) - bounds.top();
        auto* line = reinterpret_cast<QRgb*>(result.scanLine(first));
        for (int x = start.x(); x <= bounds.right(); x += block) {
            const QRect cell(x, y, block, block);
            const QRect sample = cell.intersected(fetch);
            if (sample.isEmpty()) continue;
            const QRgb color = average(patch, sample.translated(-origin));
            const QRect target = cell.intersected(bounds);
            std::fill_n(line + (target.left() - bounds.left()), target.width(), color);
        }
        for (int row = first + 1; row <= lastRow; ++row) {
            std::memcpy(result.scanLine(row), line, result.bytesPerLine());
        }
    }
    return result;
}

inline QImage blur(const QPixmap& source, const QRect& bounds, double sigma)
{
    const QRect crop = bounds.intersected(source.rect());
    if (crop.isEmpty()) return {};
    QImage rgb = source.copy(crop).toImage().convertToFormat(QImage::Format_RGB32);
    // Keep both canvases in physical pixels until the cache restores the DPR.
    rgb.setDevicePixelRatio(1.0);
    gaussianBlur(rgb, qMax(1.0, sigma));
    QImage result(bounds.size(), QImage::Format_ARGB32);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.drawImage(crop.topLeft() - bounds.topLeft(), rgb);
    painter.end();
    return result;
}

} // namespace SnapTray::Mosaic
