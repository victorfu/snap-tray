#include "annotations/MosaicRectAnnotation.h"
#include "MosaicRendering.h"

MosaicRectAnnotation::MosaicRectAnnotation(const QRect& rect, SharedPixmap sourcePixmap,
                                           int blockSize, BlurType blurType)
    : m_rect(rect)
    , m_sourcePixmap(std::move(sourcePixmap))
    , m_blockSize(blockSize)
    , m_blurType(blurType)
    , m_devicePixelRatio(m_sourcePixmap ? m_sourcePixmap->devicePixelRatio() : 1.0)
{
}

void MosaicRectAnnotation::draw(QPainter& painter) const
{
    if (m_rect.isEmpty()) return;

    // Check if cache is valid - use source DPR since that's what we render with
    bool cacheValid = !m_renderedCache.isNull()
        && m_cachedRect == m_rect
        && m_cachedDpr == m_devicePixelRatio;

    if (!cacheValid) {
        // Rectangle tools truncate each component independently at fractional DPR.
        const qreal dpr = m_devicePixelRatio;
        const QRect pixels(int(m_rect.x() * dpr), int(m_rect.y() * dpr),
                           int(m_rect.width() * dpr), int(m_rect.height() * dpr));
        if (!m_sourcePixmap || pixels.isEmpty()) return;
        const qreal block = m_blockSize * dpr;
        QImage mosaicImage = m_blurType == BlurType::Gaussian
            ? SnapTray::Mosaic::blur(*m_sourcePixmap, pixels, block / 2.0)
            : SnapTray::Mosaic::pixelate(*m_sourcePixmap, pixels, qMax(SnapTray::Mosaic::kMinBlockSize, int(block)));
        if (mosaicImage.isNull()) {
            m_renderedCache = QPixmap();
            return;
        }

        m_renderedCache = QPixmap::fromImage(mosaicImage);
        // Use source DPR so Qt scales correctly when drawing
        m_renderedCache.setDevicePixelRatio(m_devicePixelRatio);

        m_cachedRect = m_rect;
        m_cachedDpr = m_devicePixelRatio;
    }

    // Draw cached result at logical coordinates
    painter.drawPixmap(m_rect.topLeft(), m_renderedCache);
}

QRect MosaicRectAnnotation::boundingRect() const
{
    return m_rect;
}

std::unique_ptr<AnnotationItem> MosaicRectAnnotation::clone() const
{
    // SharedPixmap copy is cheap - just increments reference count
    return std::make_unique<MosaicRectAnnotation>(m_rect, m_sourcePixmap, m_blockSize, m_blurType);
}

void MosaicRectAnnotation::translate(const QPointF& delta)
{
    m_rect.translate(delta.toPoint());
}

void MosaicRectAnnotation::setSourcePixmap(SharedPixmap pixmap)
{
    m_sourcePixmap = std::move(pixmap);
    m_devicePixelRatio = m_sourcePixmap ? m_sourcePixmap->devicePixelRatio() : 1.0;
    if (m_devicePixelRatio <= 0.0) {
        m_devicePixelRatio = 1.0;
    }

    m_renderedCache = QPixmap();
    m_cachedRect = QRect();
    m_cachedDpr = 0.0;
}
