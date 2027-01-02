#ifndef ANNOTATIONRASTERSCALE_H
#define ANNOTATIONRASTERSCALE_H

#include <QPainter>
#include <QSizeF>
#include <QtMath>

namespace SnapTray {

// An item's cache counts toward annotation history, so enlarging an item does
// not grow it past 16 MiB. One that needs more at the device pixel ratio gets it.
inline constexpr qreal kMaxAnnotationRasterPixels = 4.0 * 1024.0 * 1024.0;

// Pixels per item unit for a cached glyph bitmap. It is never below the device
// pixel ratio, so reduced items are scaled down from a full-density bitmap.
// Past the pixel limit the bitmap is scaled up when drawn.
inline qreal annotationRasterScale(const QPainter& painter, qreal itemScale, const QSizeF& itemSize)
{
    const qreal deviceRatio = painter.device()->devicePixelRatio();
    const qreal drawn = qSqrt(qAbs(painter.deviceTransform().determinant())) * qAbs(itemScale);
    const qreal area = qMax<qreal>(1.0, itemSize.width() * itemSize.height());
    const qreal limit = qSqrt(kMaxAnnotationRasterPixels / area);
    return qMax(deviceRatio, qMin(drawn, limit));
}

} // namespace SnapTray

#endif // ANNOTATIONRASTERSCALE_H
