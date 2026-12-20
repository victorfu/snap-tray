#include "region/MagnifierPanel.h"
#include "region/CapturePerfRecorder.h"
#include "utils/CoordinateHelper.h"
#include <QPainter>
#include <QElapsedTimer>
#include <QDebug>
#include <cstring>

namespace {
constexpr int kReadoutPixels = 13;
constexpr int kMinimumCoordinatePixels = 9;
constexpr int kCoordinateSideInset = 2;
constexpr int kHintPixels = 11;
constexpr qint64 kSlowToImageWarningThresholdMs = 8;
constexpr qreal kBytesPerMiB = 1024.0 * 1024.0;
}

MagnifierPanel::MagnifierPanel(QObject* parent)
    : QObject(parent)
{
    initializeGridCache();
}

void MagnifierPanel::initializeGridCache()
{
    const int pixelSizeX = kWidth / kGridCountX;
    const int pixelSizeY = kHeight / kGridCountY;

    m_gridOverlayCache = QPixmap(kWidth, kHeight);
    m_gridOverlayCache.fill(Qt::transparent);

    QPainter gridPainter(&m_gridOverlayCache);
    gridPainter.setRenderHint(QPainter::Antialiasing, false);

    // Draw grid lines (separators between each pixel cell)
    QPen gridPen(QColor(80, 80, 80, 100), 1);
    gridPainter.setPen(gridPen);

    // Vertical grid lines
    for (int i = 0; i <= kGridCountX; ++i) {
        int x = i * pixelSizeX;
        gridPainter.drawLine(x, 0, x, kHeight);
    }

    // Horizontal grid lines
    for (int j = 0; j <= kGridCountY; ++j) {
        int y = j * pixelSizeY;
        gridPainter.drawLine(0, y, kWidth, y);
    }

    const int cx = kWidth / 2;
    const int cy = kHeight / 2;
    const int halfCellX = pixelSizeX / 2;
    const int halfCellY = pixelSizeY / 2;

    const int centerLeft = cx - halfCellX;
    const int centerTop = cy - halfCellY;

    // Blue crosshair stripes (filled rectangles)
    QColor crosshairColor(70, 130, 180, 100);

    // Horizontal stripe (full width, one cell height)
    gridPainter.fillRect(0, centerTop, kWidth, pixelSizeY, crosshairColor);

    // Vertical stripe (full height, one cell width)
    gridPainter.fillRect(centerLeft, 0, pixelSizeX, kHeight, crosshairColor);

    // Note: Center pixel box is now drawn dynamically in draw() based on background brightness
}

void MagnifierPanel::invalidateCache()
{
    // Only invalidate when the captured background snapshot changes.
    // A null cache forces a full QPixmap::toImage conversion on next draw/update.
    m_cacheValid = false;
    m_backgroundImageCache = QImage();  // Clear cached image to force re-conversion
}

void MagnifierPanel::ensureBackgroundImageCache(const QPixmap& backgroundPixmap,
                                                bool logIfSlow,
                                                const char* context)
{
    if (!m_backgroundImageCache.isNull()) {
        return;
    }

    QElapsedTimer timer;
    if (logIfSlow) {
        timer.start();
    }

    m_backgroundImageCache = backgroundPixmap.toImage();

    if (!logIfSlow) {
        return;
    }

    const qint64 elapsedMs = timer.elapsed();
    if (elapsedMs < kSlowToImageWarningThresholdMs) {
        return;
    }

    const qint64 bytesPerPixel = backgroundPixmap.depth() / 8;
    const qint64 estimatedBytes =
        static_cast<qint64>(backgroundPixmap.width()) *
        static_cast<qint64>(backgroundPixmap.height()) *
        bytesPerPixel;
    const qreal estimatedMiB = static_cast<qreal>(estimatedBytes) / kBytesPerMiB;

    qWarning().nospace()
        << "MagnifierPanel: slow QPixmap::toImage"
        << " context=" << (context ? context : "unknown")
        << " elapsedMs=" << elapsedMs
        << " size=" << backgroundPixmap.width() << "x" << backgroundPixmap.height()
        << " dpr=" << backgroundPixmap.devicePixelRatio()
        << " estimatedCopyMiB=" << QString::number(estimatedMiB, 'f', 1);
}

void MagnifierPanel::preWarmCache(const QPoint& cursorPos, const QPixmap& backgroundPixmap)
{
    // Pre-convert the background pixmap to QImage.
    // Keep startup quiet: skip slow-path warning here.
    ensureBackgroundImageCache(backgroundPixmap, false, "preWarmCache");

    // Pre-compute the magnifier cache for the initial position
    updateMagnifierCache(CoordinateHelper::toPhysical(cursorPos, m_devicePixelRatio),
                         backgroundPixmap);
}

QString MagnifierPanel::colorString() const
{
    if (m_showHexColor) {
        return QString("#%1%2%3")
            .arg(m_currentColor.red(), 2, 16, QChar('0'))
            .arg(m_currentColor.green(), 2, 16, QChar('0'))
            .arg(m_currentColor.blue(), 2, 16, QChar('0'));
    } else {
        return tr("RGB: %1,%2,%3")
            .arg(m_currentColor.red())
            .arg(m_currentColor.green())
            .arg(m_currentColor.blue());
    }
}

QString MagnifierPanel::coordinateString() const
{
    return QString("(%1 , %2)").arg(m_currentDevicePos.x()).arg(m_currentDevicePos.y());
}

void MagnifierPanel::setHintLines(const QString& first, const QString& second)
{
    m_hintLine1 = first;
    m_hintLine2 = second;
}

void MagnifierPanel::updateMagnifierCache(const QPoint& devicePos, const QPixmap& backgroundPixmap)
{
    // 1. Check position cache FIRST to avoid unnecessary work
    const QPoint currentDevicePos = devicePos;
    const int deviceX = currentDevicePos.x();
    const int deviceY = currentDevicePos.y();
    if (m_cacheValid && m_cachedDevicePosition == currentDevicePos) {
        return;  // Cache still valid, skip all work
    }

    snaptray::region::CapturePerfScope perfScope("MagnifierPanel.rebuildSample");
    // 2. Only convert to QImage when background has changed (cache invalidated)
    // Draw path logs if conversion unexpectedly becomes expensive.
    ensureBackgroundImageCache(backgroundPixmap, true, "updateMagnifierCache");

    const QSize deviceGridCount = CoordinateHelper::toPhysical(QSize(kGridCountX, kGridCountY), m_devicePixelRatio);
    const int deviceGridCountX = qMax(1, deviceGridCount.width());
    const int deviceGridCountY = qMax(1, deviceGridCount.height());
    int sampleX = deviceX - deviceGridCountX / 2;
    int sampleY = deviceY - deviceGridCountY / 2;

    // Use cached QImage for pixel access
    const QImage& backgroundImage = m_backgroundImageCache;

    // Reuse the small pixel buffer while moving across the same screen.
    const QSize sampleSize(deviceGridCountX, deviceGridCountY);
    if (m_sampleImage.size() != sampleSize || m_sampleImage.format() != backgroundImage.format()) {
        m_sampleImage = QImage(sampleSize, backgroundImage.format());
    }
    QImage& sampleImage = m_sampleImage;

    // Calculate valid source rect
    QRect srcRect(sampleX, sampleY, deviceGridCountX, deviceGridCountY);
    QRect validSrcRect = srcRect.intersected(backgroundImage.rect());

    // At screen edges the copy covers only part of the previous sample.
    if (validSrcRect != srcRect) {
        sampleImage.fill(Qt::black);
    }

    if (!validSrcRect.isEmpty()) {
        // Direct pixel copy - avoid QPainter entirely to prevent any painter state issues
        int dstX = validSrcRect.x() - sampleX;
        int dstY = validSrcRect.y() - sampleY;
        int bytesPerPixel = backgroundImage.depth() / 8;

        for (int y = 0; y < validSrcRect.height(); ++y) {
            const uchar* srcLine = backgroundImage.constScanLine(validSrcRect.y() + y);
            uchar* dstLine = sampleImage.scanLine(dstY + y);

            std::memcpy(
                dstLine + (dstX * bytesPerPixel),
                srcLine + (validSrcRect.x() * bytesPerPixel),
                validSrcRect.width() * bytesPerPixel
            );
        }
    }

    // Update current color from center pixel
    int centerX = deviceGridCountX / 2;
    int centerY = deviceGridCountY / 2;
    if (centerX >= 0 && centerX < sampleImage.width() &&
        centerY >= 0 && centerY < sampleImage.height()) {
        m_currentColor = sampleImage.pixelColor(centerX, centerY);
    } else {
        m_currentColor = Qt::black;
    }

    // Scale directly into a reusable raster target. Replace transparent pixels
    // as well, so no part of the previous sample survives a move.
    if (m_magnifierPixmapCache.isNull()) {
        m_magnifierPixmapCache = QPixmap(kWidth, kHeight);
        m_magnifierPixmapCache.fill(Qt::transparent);
    }
    QPainter magnified(&m_magnifierPixmapCache);
    magnified.setCompositionMode(QPainter::CompositionMode_Source);
    magnified.drawImage(m_magnifierPixmapCache.rect(), sampleImage);

    m_cachedDevicePosition = currentDevicePos;
    m_cacheValid = true;
}

void MagnifierPanel::draw(QPainter& painter, const QPoint& cursorPos,
                          const QSize& viewportSize, const QPixmap& backgroundPixmap)
{
    drawAt(painter, cursorPos, CoordinateHelper::toPhysical(cursorPos, m_devicePixelRatio),
           viewportSize, backgroundPixmap);
}

void MagnifierPanel::drawAt(QPainter& painter, const QPoint& anchorPos, const QPoint& devicePos,
                            const QSize& viewportSize, const QPixmap& backgroundPixmap)
{
    m_currentDevicePos = devicePos;

    // Calculate panel position (anchor at top-left corner, like Snipaste/PixPin)
    int panelWidth = kWidth;
    int offset = 20;  // Small offset from cursor
    int panelX = anchorPos.x() + offset;
    int panelY = anchorPos.y() + offset;

    // Calculate total panel height (magnifier + coordinates + color + hotkey instructions)
    int totalHeight = kHeight + 85;  // magnifier + coords + color + 2 lines of hotkey hints

    // Boundary checking - flip to other side if near edges
    if (panelX + panelWidth + 10 > viewportSize.width()) {
        panelX = anchorPos.x() - panelWidth - offset;  // Place to left of cursor
    }
    if (panelY + totalHeight + 10 > viewportSize.height()) {
        panelY = anchorPos.y() - totalHeight - offset;  // Place above cursor
    }
    // Ensure minimum margins
    panelX = qMax(10, panelX);
    panelY = qMax(10, panelY);

    // Calculate magnifier display area
    int magX = panelX;
    int magY = panelY;

    // Draw bottom info area background - black, no border
    int infoAreaY = magY + kHeight;
    int infoAreaHeight = totalHeight - kHeight;
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(30, 35, 45, 240));
    painter.drawRect(panelX, infoAreaY, panelWidth, infoAreaHeight);

    // Update magnifier cache if needed
    // This will also update m_currentColor
    updateMagnifierCache(devicePos, backgroundPixmap);

    // Draw cached magnified pixmap
    painter.drawPixmap(magX, magY, m_magnifierPixmapCache);

    // Draw cached grid overlay
    painter.drawPixmap(magX, magY, m_gridOverlayCache);

    // Draw dynamic center pixel box based on background brightness
    const int pixelSizeX = kWidth / kGridCountX;
    const int pixelSizeY = kHeight / kGridCountY;
    const int cx = kWidth / 2;
    const int cy = kHeight / 2;
    const int halfCellX = pixelSizeX / 2;
    const int halfCellY = pixelSizeY / 2;
    const int centerLeft = magX + cx - halfCellX;
    const int centerTop = magY + cy - halfCellY;

    // Calculate center pixel brightness
    int brightness = (m_currentColor.red() + m_currentColor.green() + m_currentColor.blue()) / 3;
    bool isDarkBackground = brightness < 128;

    if (isDarkBackground) {
        // Dark background: white outline only
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(Qt::NoBrush);
    } else {
        // Light background: black outline with white fill
        painter.setPen(QPen(Qt::black, 2));
        painter.setBrush(Qt::white);
    }
    painter.drawRect(centerLeft, centerTop, pixelSizeX, pixelSizeY);

    // Draw magnifier area border (color based on background brightness)
    painter.setPen(QPen(isDarkBackground ? Qt::white : QColor(80, 80, 80), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(magX, magY, kWidth, kHeight);

    // Draw info panel
    drawInfoPanel(painter, panelX, magY + kHeight + 6, panelWidth);
}

void MagnifierPanel::drawInfoPanel(QPainter& painter, int panelX, int infoY, int panelWidth)
{
    // 1. Coordinate info (centered)
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPixelSize(kReadoutPixels);
    font.setFeature(QFont::Tag("tnum"), 1);
    const QString coordinates = coordinateString();
    while (font.pixelSize() > kMinimumCoordinatePixels && QFontMetrics(font).horizontalAdvance(coordinates) > panelWidth - 2 * kCoordinateSideInset)
        font.setPixelSize(font.pixelSize() - 1);
    painter.setFont(font);

    painter.drawText(panelX, infoY, panelWidth, 20, Qt::AlignCenter, coordinates);
    font.setPixelSize(kReadoutPixels);
    font.setBold(true);
    painter.setFont(font);

    // 2. Color preview + RGB/HEX (centered)
    infoY += 20;
    int colorBoxSize = 14;
    int colorTextGap = 8;

    // Calculate total width of color swatch + gap + text to center them
    QFontMetrics fm(font);
    QString colorText = colorString();
    const int textWidth = qMin(panelWidth - colorBoxSize - colorTextGap,
        qMax(fm.horizontalAdvance(tr("RGB: %1,%2,%3").arg(255).arg(255).arg(255)),
             fm.horizontalAdvance(QStringLiteral("#FFFFFF"))));
    int totalColorWidth = colorBoxSize + colorTextGap + textWidth;
    int colorStartX = panelX + (panelWidth - totalColorWidth) / 2;

    // Draw color swatch
    painter.fillRect(colorStartX, infoY, colorBoxSize, colorBoxSize, m_currentColor);
    painter.setPen(QPen(QColor(200, 200, 200), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(colorStartX, infoY, colorBoxSize, colorBoxSize);

    // Draw color text
    painter.setPen(Qt::white);
    painter.drawText(colorStartX + colorBoxSize + colorTextGap, infoY,
                     textWidth, colorBoxSize,
                     Qt::AlignVCenter, colorText);

    // 3. Hotkey instructions (centered, smaller font)
    infoY += 18;
    QFont smallFont = font;
    smallFont.setBold(false);
    smallFont.setPixelSize(kHintPixels);
    painter.setFont(smallFont);
    painter.setPen(QColor(200, 200, 200));

    const QString instruction1 =
        m_hintLine1.isEmpty() ? tr("Shift: Switch color format") : m_hintLine1;
    painter.drawText(panelX, infoY, panelWidth, 14, Qt::AlignCenter, instruction1);

    infoY += 14;
    const QString instruction2 = m_hintLine2.isEmpty() ? tr("C: Copy color value") : m_hintLine2;
    painter.drawText(panelX, infoY, panelWidth, 14, Qt::AlignCenter, instruction2);
}
