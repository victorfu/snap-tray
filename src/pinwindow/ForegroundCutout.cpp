#include <QCoreApplication>
#include "pinwindow/ForegroundCutout.h"

namespace SnapTray::ForegroundCutout {

struct StatusMessage {
    Status status;
    const char* text;
};

// Every outcome other than Success and Cancelled leaves the image unchanged.
constexpr StatusMessage kStatusMessages[] = {
    {Status::Unsupported,
     QT_TRANSLATE_NOOP("PinWindow", "Remove Background is not supported on this system")},
    {Status::TooLarge,
     QT_TRANSLATE_NOOP("PinWindow", "The image is too large to remove its background")},
    {Status::NoSubject, QT_TRANSLATE_NOOP("PinWindow", "No subject found to keep")},
    {Status::NothingRemoved,
     QT_TRANSLATE_NOOP("PinWindow", "No background found to remove")},
    {Status::TimedOut, QT_TRANSLATE_NOOP("PinWindow", "Background removal timed out")},
    {Status::Failed, QT_TRANSLATE_NOOP("PinWindow", "Unable to remove the background")},
};

const char* statusText(Status status)
{
    for (const StatusMessage& message : kStatusMessages) {
        if (message.status == status) {
            return message.text;
        }
    }
    return nullptr;
}

namespace {

// Premultiplied channels scale together, so a partly covered pixel keeps its
// colour and only loses opacity. Rounded, so 255 keeps a channel exactly.
inline uint scaleChannel(uint channel, uint coverage)
{
    const uint product = channel * coverage + 128;
    return (product + (product >> 8)) >> 8;
}

struct Coverage {
    QImage image;
    bool anyKept = false;
    bool anyChanged = false;
};

// Null image on a size or format mismatch.
Coverage multiplyAlpha(const QImage& source, const QImage& mask)
{
    Coverage result;
    if (source.isNull() || mask.isNull() || mask.size() != source.size()
        || mask.format() != QImage::Format_Grayscale8) {
        return result;
    }

    QImage image = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        return result;
    }

    const int width = image.width();
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        const uchar* coverageRow = mask.constScanLine(y);
        for (int x = 0; x < width; ++x) {
            const QRgb pixel = row[x];
            const uint alpha = qAlpha(pixel);
            if (alpha == 0) {
                continue;
            }
            const uint coverage = coverageRow[x];
            if (coverage == 255) {
                result.anyKept = true;
                continue;
            }
            const QRgb scaled = qRgba(scaleChannel(qRed(pixel), coverage),
                                      scaleChannel(qGreen(pixel), coverage),
                                      scaleChannel(qBlue(pixel), coverage),
                                      scaleChannel(alpha, coverage));
            row[x] = scaled;
            // Near-full coverage can round every channel back to its input.
            result.anyChanged = result.anyChanged || scaled != pixel;
            result.anyKept = result.anyKept || qAlpha(scaled) > 0;
        }
    }
    image.setDevicePixelRatio(source.devicePixelRatio());
    result.image = std::move(image);
    return result;
}

} // namespace

Status validateSize(const QSize& size)
{
    if (size.isEmpty()) {
        return Status::Failed;
    }
    const qint64 pixels = static_cast<qint64>(size.width()) * size.height();
    return pixels > kMaxPixels ? Status::TooLarge : Status::Success;
}

Result applyMask(const QImage& source, const QImage& mask)
{
    Result result;
    Coverage coverage = multiplyAlpha(source, mask);
    if (coverage.image.isNull()) {
        result.status = Status::Failed;
    } else if (!coverage.anyKept) {
        result.status = Status::NoSubject;
    } else if (!coverage.anyChanged) {
        result.status = Status::NothingRemoved;
    } else {
        result.image = std::move(coverage.image);
        result.mask = mask;
        result.status = Status::Success;
    }
    return result;
}

Result run(const QImage& source, const MaskProvider& provider)
{
    Result result;
    result.status = validateSize(source.size());
    if (result.status != Status::Success) {
        return result;
    }
    if (!provider) {
        result.status = Status::Unsupported;
        return result;
    }

    const MaskResult mask = provider(source);
    if (mask.status != Status::Success) {
        result.status = mask.status;
        return result;
    }
    return applyMask(source, mask.mask);
}

} // namespace SnapTray::ForegroundCutout
