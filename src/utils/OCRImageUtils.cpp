#include "utils/OCRImageUtils.h"

#include <QPainter>

QImage OCRImageUtils::withContrast(const QImage& image, AlphaMode mode)
{
    if (!image.hasAlphaChannel()) return image;

    QImage pixels = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (pixels.isNull()) return {};
    // Premultiplied luminance weights each pixel by its coverage. Hidden RGB
    // values in fully transparent pixels must not influence the background.
    qint64 luminance = 0;
    qint64 coverage = 0;
    for (int y = 0; y < pixels.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
        for (int x = 0; x < pixels.width(); ++x) {
            luminance += qGray(row[x]);
            coverage += qAlpha(row[x]);
        }
    }
    constexpr int fullAlpha = 255;
    if (coverage == qint64(pixels.width()) * pixels.height() * fullAlpha) return image;
    const bool lightInk = luminance * 2 > coverage;
    if (mode == AlphaMode::Preserve) {
        if (!lightInk) pixels.invertPixels(QImage::InvertRgb);
        return pixels;
    }
    QImage opaque(pixels.size(), QImage::Format_RGB32);
    if (opaque.isNull()) return {};
    opaque.fill(lightInk ? Qt::black : Qt::white);
    QPainter painter(&opaque);
    painter.drawImage(opaque.rect(), pixels, pixels.rect());
    return opaque;
}

QImage OCRImageUtils::fitForRecognition(const QImage& image, int maxDimension)
{
    if (image.isNull() || maxDimension <= 0) {
        return {};
    }
    QImage result = image;
    if (image.width() > maxDimension || image.height() > maxDimension) {
        const QSize size = image.size().scaled(QSize(maxDimension, maxDimension), Qt::KeepAspectRatio)
                               .expandedTo(QSize(1, 1));
        result = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    result.setDevicePixelRatio(1.0);
    return result;
}

QRectF OCRImageUtils::normalizedBoundingRect(const QRectF& pixelRect, const QSize& recognitionSize)
{
    if (recognitionSize.isEmpty()) {
        return {};
    }
    return QRectF(pixelRect.x() / recognitionSize.width(), pixelRect.y() / recognitionSize.height(),
                  pixelRect.width() / recognitionSize.width(), pixelRect.height() / recognitionSize.height())
        .normalized();
}
