#include "sync/SyncImageCodec.h"

#include "sync/SyncProtocol.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>

namespace SnapTray::Sync::ImageCodec {

namespace {
constexpr int kThumbnailEdge = 360;
constexpr int kThumbnailQuality = 70;
constexpr int kMinThumbnailQuality = 30;
constexpr int kMaxThumbnailEdge = 1024;
} // namespace

QByteArray encodePng(const QImage& image)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    if (!writer.write(image)) {
        return {};
    }
    return png;
}

QByteArray makeThumbnail(const QImage& image)
{
    if (image.isNull()) {
        return {};
    }
    QImage scaled = image.width() > kThumbnailEdge || image.height() > kThumbnailEdge
        ? image.scaled(kThumbnailEdge, kThumbnailEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : image;
    // JPEG has no alpha; flatten onto white so transparent areas stay readable.
    QImage flattened(scaled.size(), QImage::Format_RGB32);
    flattened.fill(Qt::white);
    {
        QPainter painter(&flattened);
        painter.drawImage(0, 0, scaled);
    }
    for (int quality = kThumbnailQuality; quality >= kMinThumbnailQuality; quality -= 10) {
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, "jpeg");
        writer.setQuality(quality);
        if (writer.write(flattened) && jpeg.size() <= kMaxThumbnailBytes) {
            return jpeg;
        }
    }
    return {};
}

QByteArray sha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

bool isAcceptableDimensions(const QSize& size, bool highDepth)
{
    const qint64 pixels = qint64(size.width()) * size.height();
    const qint64 bytesPerPixel = highDepth ? 8 : 4;
    const qint64 limitMiB = QImageReader::allocationLimit();
    return size.width() > 0 && size.height() > 0 && size.width() <= kMaxImageDimension
        && size.height() <= kMaxImageDimension && pixels <= kMaxImagePixels * 4 / bytesPerPixel
        && (limitMiB <= 0 || pixels <= limitMiB * 1024 * 1024 / bytesPerPixel);
}

std::optional<QImage> decodeReceivedPng(const QByteArray& png)
{
    static const QByteArray kPngSignature("\x89PNG\r\n\x1a\n", 8);
    if (png.size() > kMaxImageBytes || !png.startsWith(kPngSignature)) {
        return std::nullopt;
    }
    QBuffer buffer;
    buffer.setData(png);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    reader.setDecideFormatFromContent(false);
    // IHDR bit depth follows the signature, chunk header, width and height.
    constexpr int depthOffset = 24;
    if (png.size() <= depthOffset || !isAcceptableDimensions(reader.size(), png.at(depthOffset) == 16)) {
        return std::nullopt;
    }
    QImage image = reader.read();
    if (image.isNull() || !isAcceptableDimensions(image.size())) {
        return std::nullopt;
    }
    return image;
}

std::optional<QImage> decodeThumbnail(const QByteArray& jpeg)
{
    if (jpeg.isEmpty() || jpeg.size() > kMaxThumbnailBytes) {
        return std::nullopt;
    }
    QBuffer buffer;
    buffer.setData(jpeg);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    const QSize size = reader.size();
    if (size.width() <= 0 || size.height() <= 0 || size.width() > kMaxThumbnailEdge
        || size.height() > kMaxThumbnailEdge) {
        return std::nullopt;
    }
    QImage image = reader.read();
    if (image.isNull()) {
        return std::nullopt;
    }
    return image;
}

} // namespace SnapTray::Sync::ImageCodec
