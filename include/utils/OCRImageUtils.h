#pragma once

#include <QImage>
#include <QRectF>

namespace OCRImageUtils {
#ifdef Q_OS_WIN
// Byte layout for WinRT Rgba8 with BitmapAlphaMode::Premultiplied.
inline QImage winRtPixels(const QImage& image)
{
    return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}
#endif
enum class AlphaMode { Flatten, Preserve };
// Preserve coverage for engines reading premultiplied pixels on black.
QImage withContrast(const QImage& image, AlphaMode mode = AlphaMode::Flatten);
// OCR engines consume physical pixels, independently of the source image DPR.
QImage fitForRecognition(const QImage& image, int maxDimension);
QRectF normalizedBoundingRect(const QRectF& pixelRect, const QSize& recognitionSize);
}
