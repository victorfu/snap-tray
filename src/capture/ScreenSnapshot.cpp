#include "capture/ScreenSnapshot.h"

#include <QByteArray>
#include <QColorSpace>
#include <QImage>
#include <QList>
#include <QMutex>
#include <QMutexLocker>
#include <QScreen>
#include <optional>
#include <utility>

#ifdef Q_OS_MACOS
#include <ApplicationServices/ApplicationServices.h>
#endif

namespace snaptray::capture {

namespace {

#ifdef Q_OS_MACOS
constexpr qsizetype kIccColorSpaceCacheCapacity = 8;
constexpr qsizetype kIccColorSpaceCacheMaxProfileBytes = 2 * 1024 * 1024;

class IccColorSpaceCache
{
public:
    QColorSpace resolve(const QByteArray& iccProfile)
    {
        // Parse unusually large profiles without retaining them. The result is
        // unchanged, while cache memory remains bounded even for malformed data.
        if (iccProfile.size() > kIccColorSpaceCacheMaxProfileBytes) {
            return QColorSpace::fromIccProfile(iccProfile);
        }

        QMutexLocker locker(&m_mutex);
        for (qsizetype index = 0; index < m_entries.size(); ++index) {
            if (m_entries.at(index).iccProfile != iccProfile) {
                continue;
            }

            const QColorSpace colorSpace = m_entries.at(index).colorSpace;
            if (index > 0) {
                m_entries.move(index, 0);
            }
            return colorSpace;
        }

        const QColorSpace colorSpace = QColorSpace::fromIccProfile(iccProfile);
        if (m_entries.size() == kIccColorSpaceCacheCapacity) {
            m_entries.removeLast();
        }
        m_entries.prepend({iccProfile, colorSpace});
        return colorSpace;
    }

private:
    struct Entry {
        QByteArray iccProfile;
        QColorSpace colorSpace;
    };

    QMutex m_mutex;
    QList<Entry> m_entries;
};

IccColorSpaceCache& iccColorSpaceCache()
{
    static IccColorSpaceCache cache;
    return cache;
}

QColorSpace qtColorSpaceFromCGColorSpace(CGColorSpaceRef colorSpace)
{
    if (!colorSpace) {
        return {};
    }

    CFDataRef iccData = CGColorSpaceCopyICCData(colorSpace);
    if (!iccData) {
        return {};
    }

    const QByteArray iccProfile(
        reinterpret_cast<const char*>(CFDataGetBytePtr(iccData)),
        static_cast<int>(CFDataGetLength(iccData)));
    CFRelease(iccData);

    return iccColorSpaceCache().resolve(iccProfile);
}

CGColorSpaceRef copySnapshotColorSpace(CGImageRef sourceImage,
                                       std::optional<CGDirectDisplayID> displayId,
                                       QColorSpace* qtColorSpace)
{
    if (CGColorSpaceRef imageColorSpace = CGImageGetColorSpace(sourceImage)) {
        if (qtColorSpace) {
            *qtColorSpace = qtColorSpaceFromCGColorSpace(imageColorSpace);
            if (!qtColorSpace->isValid() && displayId.has_value()) {
                if (CGColorSpaceRef displayColorSpace = CGDisplayCopyColorSpace(*displayId)) {
                    *qtColorSpace = qtColorSpaceFromCGColorSpace(displayColorSpace);
                    CGColorSpaceRelease(displayColorSpace);
                }
            }
        }
        return CGColorSpaceRetain(imageColorSpace);
    }

    if (displayId.has_value()) {
        if (CGColorSpaceRef displayColorSpace = CGDisplayCopyColorSpace(*displayId)) {
            if (qtColorSpace) {
                *qtColorSpace = qtColorSpaceFromCGColorSpace(displayColorSpace);
            }
            return displayColorSpace;
        }
    }

    if (qtColorSpace) {
        const QColorSpace sRgb(QColorSpace::SRgb);
        *qtColorSpace = sRgb.isValid() ? sRgb : QColorSpace();
    }

    CGColorSpaceRef sRgbColorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (sRgbColorSpace) {
        return sRgbColorSpace;
    }
    return CGColorSpaceCreateDeviceRGB();
}

QImage createQImageFromCGImage(CGImageRef sourceImage, std::optional<CGDirectDisplayID> displayId)
{
    if (!sourceImage) {
        return {};
    }

    const size_t width = CGImageGetWidth(sourceImage);
    const size_t height = CGImageGetHeight(sourceImage);
    if (width == 0 || height == 0) {
        return {};
    }

    QImage target(static_cast<int>(width), static_cast<int>(height),
                  QImage::Format_RGBA8888_Premultiplied);
    if (target.isNull()) {
        return {};
    }

    QColorSpace qtColorSpace;
    CGColorSpaceRef colorSpace = copySnapshotColorSpace(sourceImage, displayId, &qtColorSpace);
    if (!colorSpace) {
        return {};
    }

    CGContextRef context = CGBitmapContextCreate(
        target.bits(),
        width,
        height,
        8,
        static_cast<size_t>(target.bytesPerLine()),
        colorSpace,
        kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(colorSpace);

    if (!context) {
        return {};
    }

    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextDrawImage(context,
                       CGRectMake(0.0, 0.0, static_cast<CGFloat>(width), static_cast<CGFloat>(height)),
                       sourceImage);
    CGContextRelease(context);

    if (qtColorSpace.isValid()) {
        target.setColorSpace(qtColorSpace);
    }
    return target;
}

std::optional<CGDirectDisplayID> displayIdForScreen(QScreen* screen)
{
    if (!screen) {
        return std::nullopt;
    }

    uint32_t displayCount = 0;
    CGDirectDisplayID displays[16];
    if (CGGetActiveDisplayList(16, displays, &displayCount) != kCGErrorSuccess) {
        return std::nullopt;
    }

    const QRect targetGeometry = screen->geometry();
    for (uint32_t i = 0; i < displayCount; ++i) {
        const CGRect bounds = CGDisplayBounds(displays[i]);
        if (static_cast<int>(bounds.origin.x) == targetGeometry.x() &&
            static_cast<int>(bounds.origin.y) == targetGeometry.y() &&
            static_cast<int>(bounds.size.width) == targetGeometry.width() &&
            static_cast<int>(bounds.size.height) == targetGeometry.height()) {
            return displays[i];
        }
    }

    return std::nullopt;
}

QPixmap captureScreenViaNativeDisplay(QScreen* screen)
{
    const auto displayId = displayIdForScreen(screen);
    if (!displayId.has_value()) {
        return {};
    }

    CGImageRef displayImage = CGDisplayCreateImage(*displayId);
    if (!displayImage) {
        return {};
    }

    QImage image = createQImageFromCGImage(displayImage, displayId);
    CGImageRelease(displayImage);
    if (image.isNull()) {
        return {};
    }

    QPixmap pixmap = QPixmap::fromImage(std::move(image), Qt::NoOpaqueDetection);
    if (pixmap.isNull()) {
        return {};
    }

    const qreal dpr = screen->devicePixelRatio() > 0.0 ? screen->devicePixelRatio() : 1.0;
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}
#endif

} // namespace

QPixmap captureScreenSnapshot(QScreen* screen)
{
    if (!screen) {
        return {};
    }

#ifdef Q_OS_MACOS
    QPixmap nativePixmap = captureScreenViaNativeDisplay(screen);
    if (!nativePixmap.isNull()) {
        return nativePixmap;
    }
#endif

    return screen->grabWindow(0);
}

QImage captureScreenRegionSnapshot(QScreen* screen, const QRect& bounds)
{
    if (!screen || bounds.isEmpty() || !screen->geometry().contains(bounds)) return {};
    const auto geometry = screen->geometry();
    const QRect local = bounds.translated(-geometry.topLeft());
    const auto pixels = [&](double scale) {
        return QRect(qRound(local.x() * scale), qRound(local.y() * scale),
                     qRound(local.width() * scale), qRound(local.height() * scale));
    };
#ifdef Q_OS_MACOS
    // Crop before allocating a full-size Qt bitmap and pixmap. Use the
    // actual capture dimensions, including on scaled Retina displays.
    if (const auto display = displayIdForScreen(screen)) {
        if (auto full = CGDisplayCreateImage(*display)) {
            const double scale = double(CGImageGetWidth(full)) / geometry.width();
            const QRect rect = pixels(scale);
            auto part = CGImageCreateWithImageInRect(full, CGRectMake(rect.x(), rect.y(),
                                                                      rect.width(), rect.height()));
            CGImageRelease(full);
            if (part) {
                auto image = createQImageFromCGImage(part, display);
                CGImageRelease(part);
                if (!image.isNull() && image.size() == rect.size()) {
                    image.setDevicePixelRatio(scale);
                    return image;
                }
            }
        }
    }
#endif
    const auto full = captureScreenSnapshot(screen);
    if (full.isNull()) return {};
    const double scale = double(full.width()) / geometry.width();
    const QRect rect = pixels(scale);
    if (!full.rect().contains(rect)) return {};
    auto image = full.copy(rect).toImage();
    image.setDevicePixelRatio(scale);
    return image;
}

} // namespace snaptray::capture
