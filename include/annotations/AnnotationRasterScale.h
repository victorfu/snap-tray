#ifndef ANNOTATIONRASTERSCALE_H
#define ANNOTATIONRASTERSCALE_H

#include <QPainter>
#include <QSizeF>
#include <QtMath>

namespace SnapTray {

// An item's cache counts toward annotation history, so keep it to 16 MiB.
inline constexpr qreal kMaxAnnotationRasterPixels = 4.0 * 1024.0 * 1024.0;

// Pixels per item unit for a cached glyph bitmap. It is never below the device
// pixel ratio, so reduced items keep their existing rendering. Past the pixel
// limit the bitmap is enlarged, as every enlarged item was before.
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
