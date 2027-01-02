#include "WatermarkRenderer.h"
#include "utils/CoordinateHelper.h"

#include <QSizeF>
#include <QTransform>
#include <QtMath>

#include <cmath>

void WatermarkRenderer::render(QPainter &painter, const QRect &targetRect, const Settings &settings)
{
    if (!settings.enabled) {
        return;
    }

    renderImage(painter, targetRect, settings);
}

void WatermarkRenderer::renderImage(QPainter &painter, const QRect &targetRect, const Settings &settings)
{
    if (settings.imagePath.isEmpty()) {
        return;
    }

    QPixmap watermarkImage(settings.imagePath);
    if (watermarkImage.isNull()) {
        return;
    }

    qreal dpr = 1.0;
    if (painter.device()) {
        dpr = painter.device()->devicePixelRatio();
        if (dpr <= 0.0) {
            dpr = 1.0;
        }
    }

    qreal watermarkDpr = watermarkImage.devicePixelRatio();
    if (watermarkDpr <= 0.0) {
        watermarkDpr = 1.0;
    }
    QSizeF watermarkLogicalSize = QSizeF(watermarkImage.size()) / watermarkDpr;
    qreal scale = settings.imageScale / 100.0;
    QSizeF logicalScaledSizeF = watermarkLogicalSize * scale;
    QSize logicalScaledSize = logicalScaledSizeF.toSize();
    if (logicalScaledSize.isEmpty()) {
        return;
    }

    QSize deviceScaledSize = CoordinateHelper::toPhysical(logicalScaledSize, dpr);
    if (deviceScaledSize.isEmpty()) {
        return;
    }

    deviceScaledSize = watermarkImage.size().scaled(deviceScaledSize, Qt::KeepAspectRatio);
    logicalScaledSize = CoordinateHelper::toLogical(deviceScaledSize, dpr);
    if (logicalScaledSize.isEmpty()) {
        return;
    }

    int margin = settings.margin;
    QRect imageRect = calculateWatermarkRect(targetRect, logicalScaledSize, settings.position, margin);

    // Resample once, for the pixels the painter covers. An enlarging painter
    // draws from the image's own pixels, without an oversized copy.
    const QTransform transform = painter.transform();
    const qreal scaleX = std::hypot(transform.m11(), transform.m12());
    const qreal scaleY = std::hypot(transform.m21(), transform.m22());
    const bool scaled = !qFuzzyCompare(scaleX, 1.0) || !qFuzzyCompare(scaleY, 1.0);
    QSize rasterSize = deviceScaledSize;
    if (scaled) {
        rasterSize = QSize(qCeil(deviceScaledSize.width() * scaleX), qCeil(deviceScaledSize.height() * scaleY))
            .boundedTo(watermarkImage.size()).expandedTo(QSize(1, 1));
    }
    QPixmap raster = watermarkImage.scaled(rasterSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (raster.isNull()) {
        return;
    }

    // Apply opacity only to the watermark. Callers may keep using the painter.
    painter.save();
    painter.setOpacity(settings.opacity);
    if (scaled) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        raster.setDevicePixelRatio(1.0);
        painter.drawPixmap(QRectF(imageRect.topLeft(), QSizeF(deviceScaledSize) / dpr),
                           raster, QRectF(raster.rect()));
    } else {
        raster.setDevicePixelRatio(dpr);
        painter.drawPixmap(imageRect.topLeft(), raster);
    }
    painter.restore();
}

QPixmap WatermarkRenderer::applyToPixmap(const QPixmap &source, const Settings &settings)
{
    if (!settings.enabled) {
        return source;
    }

    if (settings.imagePath.isEmpty()) {
        return source;
    }

    QPixmap result = source.copy();
    QPainter painter(&result);

    if (!painter.isActive()) {
        return source;
    }

    painter.setRenderHint(QPainter::Antialiasing);

    qreal dpr = result.devicePixelRatio();
    if (dpr <= 0.0) {
        dpr = 1.0;
    }
    QSize logicalSize = CoordinateHelper::toLogical(result.size(), dpr);
    QRect targetRect(QPoint(0, 0), logicalSize);

    renderImage(painter, targetRect, settings);

    painter.end();

    return result;
}

QImage WatermarkRenderer::applyToImageWithCache(const QImage &source,
                                                  const QImage &cachedWatermark,
                                                  const Settings &settings)
{
    if (!settings.enabled || cachedWatermark.isNull()) {
        return source;
    }

    QImage result = source.copy();
    QPainter painter(&result);

    if (!painter.isActive()) {
        return source;
    }

    painter.setRenderHint(QPainter::Antialiasing);

    QRect targetRect(QPoint(0, 0), result.size());
    QRect imageRect = calculateWatermarkRect(targetRect, cachedWatermark.size(), settings.position, settings.margin);

    painter.setOpacity(settings.opacity);
    painter.drawImage(imageRect.topLeft(), cachedWatermark);
    painter.end();

    return result;
}

QRect WatermarkRenderer::calculateWatermarkRect(const QRect &targetRect, const QSize &size, Position position, int margin)
{
    int x, y;

    switch (position) {
    case TopLeft:
        x = targetRect.left() + margin;
        y = targetRect.top() + margin;
        break;
    case TopRight:
        x = targetRect.right() - size.width() + 1 - margin;
        y = targetRect.top() + margin;
        break;
    case BottomLeft:
        x = targetRect.left() + margin;
        y = targetRect.bottom() - size.height() + 1 - margin;
        break;
    case BottomRight:
    default:
        x = targetRect.right() - size.width() + 1 - margin;
        y = targetRect.bottom() - size.height() + 1 - margin;
        break;
    }

    return QRect(x, y, size.width(), size.height());
}
