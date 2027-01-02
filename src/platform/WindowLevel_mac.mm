// Copyright (c) 2026 Victor Fu. All rights reserved.
// Use of this source code is governed by an MIT-style license that can be
// found in the LICENSE file.

#include "WindowLevel.h"
#include "PlatformFeatures.h"
#include "platform/WindowInput.h"

#include <QGuiApplication>
#include <QCursor>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSet>

#include "cursor/CursorSurfaceSupport.h"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/CATransaction.h>
#import <objc/runtime.h>

#if !__has_feature(objc_arc)
#error "WindowLevel_mac.mm requires Objective-C ARC"
#endif

// Sends a window the pointer events that Qt drops while the app is inactive.
@interface SnapTrayInactiveHover : NSObject
- (instancetype)initWithWindow:(QWindow*)window;
@end

@implementation SnapTrayInactiveHover {
    QPointer<QWindow> _window;
}

- (instancetype)initWithWindow:(QWindow*)window
{
    if ((self = [super init])) {
        _window = window;
    }
    return self;
}

- (BOOL)shouldForward
{
    return _window && !NSApp.isActive;
}

- (void)mouseEntered:(NSEvent*)event
{
    Q_UNUSED(event);
    if (![self shouldForward]) return;
    const QPointF global = QCursor::pos();
    const QPointF local = _window->mapFromGlobal(global);
    QEnterEvent enter(local, local, global);
    QCoreApplication::sendEvent(_window, &enter);
}

- (void)mouseMoved:(NSEvent*)event
{
    Q_UNUSED(event);
    if (![self shouldForward]) return;
    const QPointF global = QCursor::pos();
    const QPointF local = _window->mapFromGlobal(global);
    QMouseEvent move(QEvent::MouseMove, local, local, global, Qt::NoButton, Qt::NoButton,
                     QGuiApplication::queryKeyboardModifiers());
    QCoreApplication::sendEvent(_window, &move);
}

- (void)mouseExited:(NSEvent*)event
{
    Q_UNUSED(event);
    if (![self shouldForward]) return;
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(_window, &leave);
}
@end

static void ensureCursorResourcesLoaded()
{
    static const bool loaded = []() {
        Q_INIT_RESOURCE(cursor_resources);
        return true;
    }();
    Q_UNUSED(loaded);
}

namespace {
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
API_AVAILABLE(macos(15.0))
NSCursor* frameResizeCursor(NSCursorFrameResizePosition position)
{
        return [NSCursor frameResizeCursorFromPosition:position
                                     inDirections:NSCursorFrameResizeDirectionsAll];
}
#endif

NSCursor* nsCursorForQtCursor(const QCursor& cursor)
{
    ensureCursorResourcesLoaded();

    QPixmap pixmap;
    QPoint hotspot = cursor.hotSpot();

    switch (cursor.shape()) {
    case Qt::ArrowCursor:
        return [NSCursor arrowCursor];
    case Qt::CrossCursor:
        return [NSCursor crosshairCursor];
    case Qt::PointingHandCursor:
        return [NSCursor pointingHandCursor];
    case Qt::OpenHandCursor:
        return [NSCursor openHandCursor];
    case Qt::ClosedHandCursor:
        return [NSCursor closedHandCursor];
    case Qt::IBeamCursor:
        return [NSCursor IBeamCursor];
    case Qt::SizeAllCursor:
        pixmap = QPixmap(QStringLiteral(":/cursor/sizeallcursor.png"));
        if (pixmap.isNull()) {
            return nil;
        }
        hotspot = QPoint(pixmap.width() / 2, pixmap.height() / 2);
        break;
    case Qt::SizeHorCursor:
        return [NSCursor resizeLeftRightCursor];
    case Qt::SizeVerCursor:
        return [NSCursor resizeUpDownCursor];
    case Qt::SizeFDiagCursor:
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
        if (@available(macOS 15.0, *)) {
            return frameResizeCursor(NSCursorFrameResizePositionTopLeft);
        }
#endif
        break;
    case Qt::SizeBDiagCursor:
#if defined(__MAC_OS_X_VERSION_MAX_ALLOWED) && __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
        if (@available(macOS 15.0, *)) {
            return frameResizeCursor(NSCursorFrameResizePositionTopRight);
        }
#endif
        break;
    default:
        break;
    }

    if (pixmap.isNull()) {
        pixmap = cursor.pixmap();
    }
    if (pixmap.isNull()) {
        const QBitmap bitmap = cursor.bitmap();
        const QBitmap mask = cursor.mask();
        if (!bitmap.isNull() && !mask.isNull()) {
            const QCursor bitmapCursor(bitmap, mask, hotspot.x(), hotspot.y());
            pixmap = bitmapCursor.pixmap();
        }
    }

    if (pixmap.isNull()) {
        return nil;
    }

    const QImage image = pixmap.toImage().convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull()) {
        return nil;
    }

    NSBitmapImageRep* rep = [[NSBitmapImageRep alloc]
        initWithBitmapDataPlanes:nil
        pixelsWide:image.width()
        pixelsHigh:image.height()
        bitsPerSample:8
        samplesPerPixel:4
        hasAlpha:YES
        isPlanar:NO
        colorSpaceName:NSCalibratedRGBColorSpace
        bytesPerRow:static_cast<NSInteger>(image.bytesPerLine())
        bitsPerPixel:32];
    if (!rep) {
        return nil;
    }

    memcpy([rep bitmapData], image.constBits(), static_cast<size_t>(image.sizeInBytes()));

    const qreal dpr = pixmap.devicePixelRatio() > 0.0 ? pixmap.devicePixelRatio() : 1.0;
    NSImage* nsImage = [[NSImage alloc]
        initWithSize:NSMakeSize(image.width() / dpr, image.height() / dpr)];
    [nsImage addRepresentation:rep];

    return [[NSCursor alloc] initWithImage:nsImage
                                   hotSpot:NSMakePoint(hotspot.x(), hotspot.y())];
}

bool canUseNativeMacWindowApis()
{
    return QGuiApplication::instance() &&
        QGuiApplication::platformName() == QStringLiteral("cocoa");
}

NSView* nsViewForWidget(QWidget* widget)
{
    if (!widget || !canUseNativeMacWindowApis()) {
        return nil;
    }

    const WId wid = widget->winId();
    return wid ? (__bridge NSView *)reinterpret_cast<void *>(wid) : nil;
}

NSView* nsViewForWindow(QWindow* window)
{
    if (!window || !canUseNativeMacWindowApis()) {
        return nil;
    }

    const WId wid = window->winId();
    return wid ? (__bridge NSView *)reinterpret_cast<void *>(wid) : nil;
}
}  // namespace

void flushPendingWindowChanges()
{
    if (canUseNativeMacWindowApis()) {
        [CATransaction flush];
    }
}

void restoreNativeToolWindow(QWidget *widget)
{
    NSWindow *window = [nsViewForWidget(widget) window];
    if (!window || (window.isKeyWindow && window.isVisible && window.isOnActiveSpace)) {
        return;
    }
    if (!NSApp.isActive) {
        PlatformFeatures::activateApp();
    }
    [window makeKeyAndOrderFront:nil];
}

void restoreRecreatedWindowPosition(QWidget *widget, const QPoint &position)
{
    QWindow *handle = widget ? widget->windowHandle() : nullptr;
    NSView *view = nsViewForWindow(handle);
    if (!view) {
        return;
    }
    if (widget->pos() != position) {
        widget->move(position);
    }
    // Qt may have reported the zoomed state before it reset the window state.
    // It does not report it again, so every later show would zoom the window.
    // The native window is already zoomed: this only updates Qt's state.
    if (view.window.zoomed && !handle->windowStates().testFlag(Qt::WindowMaximized)) {
        handle->setWindowStates(handle->windowStates() | Qt::WindowMaximized);
    }
}

void raiseWindowAboveMenuBar(QWidget *widget)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        [window setLevel:kCGScreenSaverWindowLevel]; // level 1000
    }
}

void raiseWindowAboveMenuBar(QWindow *window)
{
    NSView *view = nsViewForWindow(window);
    if (view) {
        [[view window] setLevel:kCGScreenSaverWindowLevel]; // level 1000
    }
}

void raiseWithoutActivating(QWindow *window)
{
    if (NSView *view = nsViewForWindow(window)) {
        [[view window] orderFrontRegardless];
    } else if (window) {
        window->raise();
    }
}

void enableHoverWhileInactive(QWindow *window)
{
    static const char kHoverKey = 0;
    NSView *view = nsViewForWindow(window);
    if (!view || objc_getAssociatedObject(view, &kHoverKey)) {
        return;
    }
    // The tracking area does not retain its owner.
    SnapTrayInactiveHover *hover = [[SnapTrayInactiveHover alloc] initWithWindow:window];
    objc_setAssociatedObject(view, &kHoverKey, hover, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [view addTrackingArea:[[NSTrackingArea alloc]
        initWithRect:NSZeroRect
             options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways
                     | NSTrackingInVisibleRect
               owner:hover
            userInfo:nil]];
}

bool SnapTray::windowAcceptsPointerInput(QWindow* window)
{
    if (!window || window->flags().testFlag(Qt::WindowTransparentForInput)) return false;
    NSView* view = nsViewForWindow(window);
    return !view || !view.window.ignoresMouseEvents;
}

QRegion SnapTray::windowPointerInputRegion(QWindow* window)
{
    if (!window || !window->isVisible() || !windowAcceptsPointerInput(window)) return {};
    NSView* view = nsViewForWindow(window);
    if (!view.window || !view.window.isOnActiveSpace || view.window.isMiniaturized) return {};
    const auto nativeId = static_cast<CGWindowID>(view.window.windowNumber);
    CFArrayRef windows = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenAboveWindow, nativeId);
    if (!windows) return {};
    QSet<CGWindowID> clickThrough;
    for (QWindow* own : QGuiApplication::topLevelWindows()) {
        if (own->isVisible() && !windowAcceptsPointerInput(own)) {
            NSView* ownView = nsViewForWindow(own);
            if (ownView.window) clickThrough.insert(static_cast<CGWindowID>(ownView.window.windowNumber));
        }
    }
    QRegion exposed(window->frameGeometry());
    for (CFIndex i = 0; i < CFArrayGetCount(windows); ++i) {
        auto info = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(windows, i));
        CGWindowID id = 0;
        auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kCGWindowNumber));
        if (number) CFNumberGetValue(number, kCFNumberSInt32Type, &id);
        if (clickThrough.contains(id)) continue;
        CGRect bounds{};
        auto dict = static_cast<CFDictionaryRef>(CFDictionaryGetValue(info, kCGWindowBounds));
        if (dict && CGRectMakeWithDictionaryRepresentation(dict, &bounds)) {
            // CG window bounds, like Qt global positions, use logical points
            // with the primary display's top-left as the origin.
            exposed -= QRectF(bounds.origin.x, bounds.origin.y,
                              bounds.size.width, bounds.size.height).toAlignedRect();
        }
        if (exposed.isEmpty()) break;
    }
    CFRelease(windows);
    return exposed;
}

void setWindowClickThrough(QWidget *widget, bool enabled)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        [window setIgnoresMouseEvents:enabled];
    }
}

void setWindowFloatingWithoutFocus(QWidget *widget)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        NSInteger targetLevel = NSFloatingWindowLevel;
        if (auto *parentWidget = widget->parentWidget()) {
            NSView *parentView = nsViewForWidget(parentWidget);
            if (parentView) {
                NSWindow *parentWindow = [parentView window];
                if (parentWindow) {
                    targetLevel = [parentWindow level];
                }
            }
        }
        // Match parent window level so it stays visible above the pin window.
        [window setLevel:targetLevel];
        // Set collection behavior to ignore keyboard focus cycle
        NSWindowCollectionBehavior behavior = [window collectionBehavior];
        behavior |= NSWindowCollectionBehaviorIgnoresCycle;
        behavior |= NSWindowCollectionBehaviorStationary;
        behavior |= NSWindowCollectionBehaviorFullScreenAuxiliary;
        [window setCollectionBehavior:behavior];
        // Keep it visible when app is not active
        [window setHidesOnDeactivate:NO];
    }
}

void paintShownWindowNow(QWidget *)
{
    // The detached capture background that needs this exists only on Windows.
}

void setWindowExcludedFromCapture(QWidget *widget, bool excluded)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        if (window) {
            // NSWindowSharingNone excludes window from CGWindowListCreateImage
            // and other CoreGraphics capture APIs (used by Qt's grabWindow).
            // This works on macOS 10.5+.
            // Note: On macOS 15+, ScreenCaptureKit ignores this flag, but SCK has
            // its own exclusion mechanism via SCContentFilter's excludingWindows.
            [window setSharingType:excluded ? NSWindowSharingNone : NSWindowSharingReadOnly];
        }
    }
}

void setWindowExcludedFromCapture(QWindow *window, bool excluded)
{
    NSView *view = nsViewForWindow(window);
    if (view) {
        NSWindow *nsWindow = [view window];
        if (nsWindow) {
            [nsWindow setSharingType:excluded ? NSWindowSharingNone : NSWindowSharingReadOnly];
        }
    }
}

void setWindowVisibleOnAllWorkspaces(QWidget *widget, bool enabled)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        NSWindowCollectionBehavior behavior = [window collectionBehavior];
        if (enabled) {
            behavior |= NSWindowCollectionBehaviorCanJoinAllSpaces;
            behavior &= ~NSWindowCollectionBehaviorMoveToActiveSpace;
        } else {
            behavior &= ~NSWindowCollectionBehaviorCanJoinAllSpaces;
        }
        [window setCollectionBehavior:behavior];
    }
}

void preventWindowHideOnDeactivate(QWidget *widget)
{
    NSView *view = nsViewForWidget(widget);
    if (!view) {
        return;
    }

    NSWindow *window = [view window];
    if (!window) {
        return;
    }

    [window setHidesOnDeactivate:NO];
}

void forceNativeCursor(const QCursor& cursor, QWidget *widget)
{
    if (widget &&
        CursorSurfaceSupport::isPointerOverOtherVisibleTopLevelWindow(
            widget->windowHandle(),
            QCursor::pos())) {
        return;
    }

    if (NSCursor* nsCursor = nsCursorForQtCursor(cursor)) {
        [nsCursor set];
    }
}

void raiseWindowAboveOverlays(QWidget *widget)
{
    NSView *view = nsViewForWidget(widget);
    if (view) {
        NSWindow *window = [view window];
        // RegionSelector / ScreenCanvas live at kCGScreenSaverWindowLevel and
        // their floating toolbar overlays use +1. Native transient popups
        // (QMenu, dialogs) must sit above both layers to remain usable.
        [window setLevel:kCGScreenSaverWindowLevel + 2];
    }
}

void keepWindowAboveOwnWindows(QWidget *widget)
{
    // The window level set by raiseWindowAboveOverlays() already orders it.
    Q_UNUSED(widget)
}

void raiseTransientWindowAboveParent(QWindow *window, QWidget *parentWidget)
{
    NSView *view = nsViewForWindow(window);
    if (!view) {
        return;
    }

    NSWindow *nsWindow = [view window];
    if (!nsWindow) {
        return;
    }

    NSInteger targetLevel = NSFloatingWindowLevel;
    if (parentWidget) {
        NSView *parentView = nsViewForWidget(parentWidget);
        if (parentView) {
            NSWindow *parentWindow = [parentView window];
            if (parentWindow) {
                targetLevel = qMax<NSInteger>(targetLevel, [parentWindow level] + 1);
            }
        }
    }

    [nsWindow setLevel:targetLevel];
    [nsWindow setHidesOnDeactivate:NO];
}

void reinforceFramelessToolWindow(QWindow *window)
{
    Q_UNUSED(window)
}

void hideNativeWindowTitleBarIcon(QWindow *window)
{
    Q_UNUSED(window)
}

void hideNativeWindowTitleBarIcon(QWidget *widget)
{
    Q_UNUSED(widget)
}
