#ifndef MOSAICRECTANNOTATION_H
#define MOSAICRECTANNOTATION_H

#include "MosaicBlurType.h"
#include "AnnotationItem.h"
#include <QRect>
#include <QPixmap>
#include <QImage>
#include <memory>

// Shared pixmap type for explicit memory sharing across mosaic annotations
using SharedPixmap = std::shared_ptr<const QPixmap>;

/**
 * @brief Rectangular mosaic annotation with pixelation or Gaussian blur effect.
 *
 * No tool creates these any more; they are kept so that annotations saved by
 * the removed Auto Blur feature still load from capture history and pins.
 * Unlike MosaicStroke (freehand), this fills an entire rectangle.
 */
class MosaicRectAnnotation : public AnnotationItem
{
public:
    using BlurType = MosaicBlurType;

    MosaicRectAnnotation(const QRect& rect, SharedPixmap sourcePixmap,
                         int blockSize = 12, BlurType blurType = BlurType::Pixelate);

    void draw(QPainter& painter) const override;
    QRect boundingRect() const override;
    std::unique_ptr<AnnotationItem> clone() const override;
    void translate(const QPointF& delta) override;
    std::size_t estimatedRetainedBytes() const override
    {
        return sizeof(MosaicRectAnnotation) + estimatedPixmapBytes(m_renderedCache);
    }
    void setSourcePixmap(SharedPixmap pixmap, QSizeF scale = QSizeF(1, 1));

    QRect rect() const { return m_rect; }
    QPointF exactCenter() const { return m_exactRect.center(); }
    QPointF exactOrigin() const { return m_exactRect.topLeft(); }
    int blockSize() const { return m_blockSize; }
    BlurType blurType() const { return m_blurType; }

private:
    QRectF m_exactRect;
    int m_originalBlockSize;
    QSizeF m_zoomScale{1, 1};
    void projectRect();
    QRect m_rect;           // Rectangle in logical coordinates
    SharedPixmap m_sourcePixmap; // Shared to avoid memory duplication
    int m_blockSize;        // Pixelation block size
    BlurType m_blurType;
    qreal m_devicePixelRatio;

    // Performance cache
    mutable QPixmap m_renderedCache;
    mutable QRect m_cachedRect;
    mutable qreal m_cachedDpr = 0.0;

    QImage applyPixelatedMosaic(qreal dpr) const;
    QImage applyGaussianBlur(qreal dpr) const;
    QRgb calculateBlockAverageColor(const QImage& image, int x, int y, int blockW, int blockH) const;
};

#endif // MOSAICRECTANNOTATION_H
