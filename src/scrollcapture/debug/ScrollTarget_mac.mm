#include "WindowScrollCapture.h"

#include <QQuickView>
#import <AppKit/AppKit.h>

namespace SnapTray {
bool activateScrollTarget(qint64 pid)
{
    @autoreleasepool {
        auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
        return app && (app.active || [app activateWithOptions:0]);
    }
}

bool scrollTargetActive(qint64 pid)
{
    return NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier == pid;
}

ScrollTarget scrollTarget(const QRect& area, QQuickView* selector)
{
    if (!CGPreflightScreenCaptureAccess()) return {};
    @autoreleasepool {
        const auto own = NSProcessInfo.processInfo.processIdentifier;
        const auto overlay = selector ? ((__bridge NSView*)reinterpret_cast<void*>(selector->winId())).window.windowNumber : 0;
        NSArray* windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
        // Quartz and Qt both use logical coordinates relative to the
        // upper-left of the main display. Only the picker may be ignored.
        for (NSDictionary* entry in windows) {
            const auto pid = [entry[(__bridge NSString*)kCGWindowOwnerPID] intValue];
            const auto window = [entry[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
            if ((pid == own && window == overlay)
                || [entry[(__bridge NSString*)kCGWindowAlpha] doubleValue] <= 0) continue;
            CGRect rect;
            if (!CGRectMakeWithDictionaryRepresentation(
                    (__bridge CFDictionaryRef)entry[(__bridge NSString*)kCGWindowBounds], &rect)) return {};
            const QRectF bounds(rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
            if (!bounds.intersects(area)) continue;
            if (!bounds.contains(area) || pid == own || !window || pid <= 0
                || [entry[(__bridge NSString*)kCGWindowLayer] intValue] != 0) return {};
            return {pid, window, bounds};
        }
    }
    return {};
}
} // namespace SnapTray
