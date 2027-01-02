#include "AreaGrab.h"
#include "PlatformFeatures.h"
#include "WindowDetector.h"

#include <QWindow>
#include <QCursor>
#include <cmath>
#import <AppKit/AppKit.h>
#import <Vision/Vision.h>

namespace SnapTray {
namespace {
constexpr int kScaleRounding = 2;

struct GrabWindow {
    pid_t pid = 0;
    CGWindowID window = 0;
    QRectF bounds;

    bool matches(const GrabWindow& other) const
    {
        return window == other.window && pid == other.pid && bounds == other.bounds;
    }
};

GrabWindow hit(QRect area, QWindow* overlay)
{
    @autoreleasepool {
        if (!CGPreflightScreenCaptureAccess()) return {};
        NSView* view = (__bridge NSView*)reinterpret_cast<void*>(overlay->winId());
        const auto own = NSProcessInfo.processInfo.processIdentifier;
        NSArray* windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
        for (NSDictionary* entry in windows) {
            const auto pid = [entry[(__bridge NSString*)kCGWindowOwnerPID] intValue];
            const auto idNumber = [entry[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
            const int layer = [entry[(__bridge NSString*)kCGWindowLayer] intValue];
            if ((pid == own && idNumber == view.window.windowNumber)
                || layer == CGWindowLevelForKey(kCGCursorWindowLevelKey)
                || [entry[(__bridge NSString*)kCGWindowAlpha] doubleValue] <= 0) continue;
            CGRect rect;
            if (!CGRectMakeWithDictionaryRepresentation(
                    (__bridge CFDictionaryRef)entry[(__bridge NSString*)kCGWindowBounds], &rect)) continue;
            const QRectF bounds(rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
            if (!bounds.intersects(area)) continue;
            if (layer || !idNumber || pid <= 0 || pid == own || !bounds.contains(area)) return {};
            return {pid, idNumber, bounds};
        }
    }
    return {};
}

} // namespace

std::optional<QPoint> macAreaTranslation(const QImage& previous, const QImage& frame)
{
    @autoreleasepool {
        CGImageRef a = previous.toCGImage();
        CGImageRef b = frame.toCGImage();
        std::optional<QPoint> result;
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
    source.estimate = macAreaTranslation;
    source.pointer = [] { return QCursor::pos(); };
    source.canScroll = &PlatformFeatures::hasAccessibilityPermission;
    source.wheel = [target, region](QWindow* overlay, QPoint point, bool horizontal, int step) {
        if (!region.contains(point) || !PlatformFeatures::hasAccessibilityPermission()
            || NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != target.pid)
            return false;
        const auto atPointer = hit(QRect(point, QSize(1, 1)), overlay);
        if (!target.matches(atPointer)) return false;
        CGEventRef event = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel,
                                                         horizontal ? 2 : 1, horizontal ? 0 : -step, horizontal ? -step : 0);
        if (!event) return false;
        CGEventSetLocation(event, CGPointMake(point.x(), point.y()));
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return true;
    };
    return source;
}
} // namespace SnapTray
