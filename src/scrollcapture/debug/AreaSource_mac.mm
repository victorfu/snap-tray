#include "AreaGrab.h"
#include "PlatformFeatures.h"
#include "WindowDetector.h"
#include "WindowScrollBackend.h"

#include <QWindow>
#include <QCursor>
#include <cmath>
#import <AppKit/AppKit.h>
#import <Vision/Vision.h>

namespace SnapTray {
namespace {
constexpr int kScaleRounding = 2;

ScrollTarget hit(QRect bounds, QWindow* overlay)
{
    const auto backend = WindowScrollBackend::create();
    return backend ? backend->targetAt(bounds, overlay) : ScrollTarget{};
}

QPoint translation(const QImage& previous, const QImage& frame)
{
    @autoreleasepool {
        CGImageRef a = previous.toCGImage();
        CGImageRef b = frame.toCGImage();
        QPoint result;
        if (a && b) {
            auto* request = [[VNTranslationalImageRegistrationRequest alloc]
                initWithTargetedCGImage:b options:@{}];
            auto* handler = [[VNImageRequestHandler alloc] initWithCGImage:a options:@{}];
            if ([handler performRequests:@[request] error:nullptr]) {
                auto* observation = (VNImageTranslationAlignmentObservation*)request.results.firstObject;
                if (observation) {
                    const auto t = observation.alignmentTransform;
                    if (std::abs(t.tx) < frame.width() && std::abs(t.ty) < frame.height())
                        result = QPoint(int(t.tx), int(-t.ty));
                }
            }
        }
        if (a) CGImageRelease(a);
        if (b) CGImageRelease(b);
        return result;
    }
}
} // namespace

AreaSource macAreaSource(QRect region, QWindow* selector)
{
    const auto target = hit(region, selector);
    if (!target.window) return {};
    auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid_t(target.pid)];
    if (!app || (!app.active && ![app activateWithOptions:0])) return {};

    AreaSource source;
    source.valid = [target, region](QWindow* overlay) {
        if (NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != target.pid) return false;
        const auto current = hit(QRect(region.center(), QSize(1, 1)), overlay);
        return target.matches(current);
    };
    source.grab = [target, region]() -> QImage {
        @autoreleasepool {
            const auto window = WindowDetector::captureShadowlessWindow(uint32_t(target.window));
            if (window.isNull()) return {};
            const qreal scale = window.width() / target.bounds.width();
            if (qAbs(target.bounds.height() * scale - window.height()) > kScaleRounding) return {};
            const QPointF origin = QPointF(region.topLeft()) - target.bounds.topLeft();
            const auto corner = [scale](QPointF point) {
                return QPoint(qRound(point.x() * scale), qRound(point.y() * scale));
            };
            const QPoint start = corner(origin);
            const QPoint end = corner(origin + QPointF(region.width(), region.height()));
            const QRect crop(start, QSize(end.x() - start.x(), end.y() - start.y()));
            if (!window.rect().contains(crop)) return {};
            auto frame = window.copy(crop).convertToFormat(QImage::Format_ARGB32);
            frame.setDevicePixelRatio(scale);
            return frame;
        }
    };
    source.estimate = translation;
    source.pointer = [] { return QCursor::pos(); };
    source.canScroll = &PlatformFeatures::hasAccessibilityPermission;
    source.wheel = [target, region](QWindow* overlay, QPoint point, bool horizontal, int step) {
        if (!region.contains(point) || !PlatformFeatures::hasAccessibilityPermission()
            || NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != target.pid)
            return false;
        const auto atPointer = hit(QRect(point, QSize(1, 1)), overlay);
        if (!target.matches(atPointer)) return false;
        CGEventRef event = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel,
                                                         2, horizontal ? 0 : -step, horizontal ? -step : 0);
        if (!event) return false;
        CGEventSetLocation(event, CGPointMake(point.x(), point.y()));
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return true;
    };
    return source;
}
} // namespace SnapTray
