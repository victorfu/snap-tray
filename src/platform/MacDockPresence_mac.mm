#include "platform/MacDockPresence.h"

#import <AppKit/AppKit.h>

#include <utility>

namespace {

int dockPresenceClaims = 0;

bool hasFocusedWindow()
{
    return NSApp.isActive && NSApp.keyWindow.isVisible;
}

struct PendingRelease
{
    std::unique_ptr<SnapTray::DockPresenceClaim> claim;
    id appObserver = nil;
    id windowObserver = nil;
};

} // namespace

namespace SnapTray {

DockPresenceClaim::DockPresenceClaim()
{
    if (dockPresenceClaims++ == 0) {
        @autoreleasepool {
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        }
    }
}

DockPresenceClaim::~DockPresenceClaim()
{
    if (--dockPresenceClaims == 0) {
        @autoreleasepool {
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        }
    }
}

void releaseDockPresenceWhenUnfocused(std::unique_ptr<DockPresenceClaim> claim)
{
    if (!claim || !hasFocusedWindow()) {
        return;
    }
    @autoreleasepool {
        // The observers keep this alive until the claim ends.
        const auto pending = std::make_shared<PendingRelease>();
        pending->claim = std::move(claim);
        void (^check)(NSNotification*) = ^(NSNotification*) {
            // Focus may be moving to another SnapTray window, so look once it settled.
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!pending->claim || hasFocusedWindow()) {
                    return;
                }
                NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
                [center removeObserver:pending->appObserver];
                [center removeObserver:pending->windowObserver];
                pending->appObserver = nil;
                pending->windowObserver = nil;
                pending->claim.reset();
            });
        };
        NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
        pending->appObserver = [center addObserverForName:NSApplicationDidResignActiveNotification
                                                   object:nil
                                                    queue:nil
                                               usingBlock:check];
        pending->windowObserver = [center addObserverForName:NSWindowDidResignKeyNotification
                                                      object:nil
                                                       queue:nil
                                                  usingBlock:check];
    }
}

} // namespace SnapTray
