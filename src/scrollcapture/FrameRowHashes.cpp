#include "scrollcapture/FrameRowHashes.h"

#include <QHashFunctions>

namespace snaptray::scrollcapture {

namespace {

constexpr int kComparableDepth = 32;

} // namespace

QImage toComparableFormat(const QImage& image)
{
    if (image.isNull() || image.depth() == kComparableDepth) {
        return image;
    }
    return image.convertToFormat(QImage::Format_RGB32);
}

QVector<quint64> computeRowHashes(const QImage& image, int horizontalInset)
{
    const QImage comparable = toComparableFormat(image);
    QVector<quint64> hashes;
    if (comparable.isNull() || horizontalInset < 0
        || horizontalInset > (comparable.width() - 1) / 2) {
        return hashes;
    }

    // Hash only the visible pixels: scanline padding is undefined memory.
    const qsizetype pixelBytes = kComparableDepth / 8;
    const qsizetype rowBytes = static_cast<qsizetype>(comparable.width() - 2 * horizontalInset) * pixelBytes;
    const qsizetype offset = static_cast<qsizetype>(horizontalInset) * pixelBytes;
    hashes.reserve(comparable.height());
    for (int y = 0; y < comparable.height(); ++y) {
        hashes.append(qHashBits(comparable.constScanLine(y) + offset, rowBytes, 0));
    }
    return hashes;
}

} // namespace snaptray::scrollcapture
