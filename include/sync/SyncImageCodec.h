#pragma once

#include "sync/SyncProtocol.h"

#include <QByteArray>
#include <QImage>
#include <QSize>

#include <optional>

namespace SnapTray::Sync::ImageCodec {

QByteArray encodePng(const QImage& image);

struct FittedPng {
    QByteArray png;   // empty when encoding failed or nothing fitted
    QSize size;
    bool tooLarge = false;
};
// Encodes the image, reduced only as far as the size limits require.
FittedPng encodePngToFit(const QImage& image, qint64 maxBytes = kMaxImageBytes);
QByteArray makeThumbnail(const QImage& image);   // small JPEG for the accept prompt
QByteArray sha256(const QByteArray& data);

// Decode a received PNG defensively: the header is checked against the size
// limits before any pixel memory is allocated, so a tiny file that claims
// enormous dimensions (a decompression bomb) is rejected cheaply.
std::optional<QImage> decodeReceivedPng(const QByteArray& png);
std::optional<QImage> decodeThumbnail(const QByteArray& jpeg);

bool isAcceptableDimensions(const QSize& size, bool highDepth = false);

} // namespace SnapTray::Sync::ImageCodec
