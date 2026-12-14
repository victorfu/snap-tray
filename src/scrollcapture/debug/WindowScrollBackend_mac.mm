#include "WindowScrollBackend.h"
#include "WindowScrollBackend_mac.h"

#include "PlatformFeatures.h"
#include "scrollcapture/ScrollInjector.h"

#include <QCursor>
#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QScreen>
#include <QWindow>
#import <AppKit/AppKit.h>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
constexpr int kMinSide = 96;
constexpr int kMaxStepPt = 128;

class MacWindowScrollBackend final : public WindowScrollBackend
{
public:
    ~MacWindowScrollBackend() override;

    QString permissionError() const override;
    void openPermissions() const override;
    ScrollTarget targetAt(const QRect& area, QWindow* overlay = nullptr) const override;
    bool activate(const ScrollTarget& target, QPoint hit, QScreen* screen) override;
    Attachment attach(QWindow* overlay) override;
    std::optional<ScrollPosition> position() const override;
    bool scroll(bool upward) override;

private:
    ScrollTarget m_target;
    QPoint m_hit;
    QPointer<QScreen> m_screen;
    QRect m_screenRect;
    std::optional<QPoint> m_parked;
    bool m_requestedTree = false;
    QRect m_viewport;
    QRect m_crop;
    std::unique_ptr<ScrollAreaLocator> m_locator;
    std::unique_ptr<ScrollInjector> m_injector;
    std::unique_ptr<ScrollArea> m_area;
};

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

} // namespace

ScrollTarget MacWindowScrollBackend::targetAt(const QRect& area, QWindow* selector) const
{
    if (!CGPreflightScreenCaptureAccess()) return {};
    @autoreleasepool {
        const auto own = NSProcessInfo.processInfo.processIdentifier;
        NSView* view = selector ? (__bridge NSView*)reinterpret_cast<void*>(selector->winId()) : nil;
        const auto overlay = view.window.windowNumber;
        NSArray* windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
        // Quartz and Qt both use logical coordinates relative to the
        // upper-left of the main display. Ignore only the supplied overlay.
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

std::unique_ptr<WindowScrollBackend> WindowScrollBackend::create()
{
    if (QGuiApplication::platformName() != "cocoa") return {};
    return std::make_unique<MacWindowScrollBackend>();
}

QString MacWindowScrollBackend::permissionError() const
{
    const bool recording = PlatformFeatures::hasScreenRecordingPermission();
    if (!PlatformFeatures::hasAccessibilityPermission())
        return QCoreApplication::translate("SnapTray::WindowScrollCapture", "Allow Accessibility access to identify windows and scroll automatically.");
    if (!recording)
        return QCoreApplication::translate("SnapTray::WindowScrollCapture", "Allow Screen Recording to capture the screen.");
    return {};
}

void MacWindowScrollBackend::openPermissions() const
{
    if (!PlatformFeatures::hasAccessibilityPermission()) PlatformFeatures::openAccessibilitySettings();
    else PlatformFeatures::openScreenRecordingSettings();
}

bool MacWindowScrollBackend::activate(const ScrollTarget& target, QPoint hit, QScreen* screen)
{
    if (!screen || !target.window || !target.pid || !target.bounds.contains(hit)) return false;
    m_target = target;
    m_hit = hit;
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_locator = ScrollAreaLocator::create();
    m_injector = ScrollInjector::create();
    return m_locator && m_injector && activateScrollTarget(target.pid);
}

QRect mac::captureBounds(const QRect& viewport, const QRect& window)
{
    if (!window.contains(viewport)) return {};
    // Keep the system scrollbar gutter and rounded window corners
    // outside the advertised crop. Never discard pixels after matching.
    constexpr int edge = 8;
    const int left = qMax(0, window.left() + edge - viewport.left());
    const int right = qMax(16, viewport.right() - window.right() + edge);
    // On macOS the Chrome toolbar shadow covers the first 7 pt,
    // and the frame/rounded corners interfere at the bottom edge.
    const int bottom = qMax(0, viewport.bottom() - window.bottom() + edge);
    const int top = viewport.width() == window.width() ? 7 : 0;
    const QRect inner = viewport.adjusted(left, top, -right, -bottom);
    return inner.width() >= kMinSide && inner.height() >= kMinSide ? inner : QRect();
}

int mac::stepSize(int height)
{
    return qBound(1, height / 4, kMaxStepPt);
}

WindowScrollBackend::Attachment MacWindowScrollBackend::attach(QWindow* overlay)
{
    if (!m_locator || !m_injector || !m_screen) return {Attachment::Invalid, {}, {}};
    if (!scrollTargetActive(m_target.pid) || !m_target.matches(targetAt(QRect(m_hit, QSize(1, 1)))))
        return {};
    LocateOptions options;
    options.retainDocument = true;
    auto hit = m_locator->locateAt(m_hit, options);
    if (!hit.area || hit.processId != m_target.pid) return {};
    const auto snapshot = hit.area->snapshot();
    // A cold Chromium hit can be an empty outer scroll area. Ask once,
    // then wait for the inner target instead of scrolling the placeholder.
    if (snapshot.diagnostics.value("bundleIdentifier") == "com.google.Chrome"
        && !snapshot.diagnostics.value("rolePath").toArray().contains("AXWebArea")
        && snapshot.diagnostics.value("contentsRole") != "AXWebArea") {
        if (!m_requestedTree) {
            m_requestedTree = true;
            m_locator->requestFullAccessibilityTree(m_target.pid, AccessibilityBoost::EnhancedUserInterface);
        }
        return {};
    }
    // Keep Chrome link previews away from the measured content. Do not
    // take the pointer back if the user moved it during attachment.
    if (!m_parked && (QCursor::pos() - m_hit).manhattanLength() <= 2) {
        const QPoint margin(snapshot.bounds.left() + 5, m_hit.y());
        if (snapshot.bounds.contains(margin) && m_target.matches(targetAt(QRect(margin, QSize(1, 1)), overlay))) {
            QCursor::setPos(margin);
            m_parked = margin;
            return {};
        }
    }
    const auto crop = mac::captureBounds(snapshot.bounds, m_target.bounds.toAlignedRect());
    if (crop.isEmpty() || !m_screenRect.contains(snapshot.bounds)
        || !snapshot.bounds.contains(m_hit) || snapshot.processId != m_target.pid) {
        qDebug() << "Scroll capture: unavailable viewport" << snapshot.bounds << m_target.bounds
                 << m_hit << snapshot.role;
        return {Attachment::Invalid, {}, {}};
    }
    // A transient pop-up must actually disappear before we can start.
    if (!m_target.matches(targetAt(snapshot.bounds, overlay))) return {};
    m_viewport = snapshot.bounds;
    m_crop = crop;
    m_area = std::move(hit.area);
    return {Attachment::Attached, m_viewport, m_crop};
}

MacWindowScrollBackend::~MacWindowScrollBackend()
{
    if (m_parked && QCursor::pos() == *m_parked && m_screen && m_screen->geometry() == m_screenRect)
        QCursor::setPos(m_hit);
}

std::optional<ScrollPosition> MacWindowScrollBackend::position() const
{
    if (!m_area || !scrollTargetActive(m_target.pid)) {
        qDebug() << "Scroll capture: inactive source";
        return std::nullopt;
    }
    const auto area = m_area->snapshot();
    if (area.bounds != m_viewport || area.processId != m_target.pid
        || area.diagnostics.value("documentChanged").toBool()) {
        qDebug() << "Scroll capture: stale document or AX frame" << area.bounds << m_viewport;
        return std::nullopt;
    }
    return area.position;
}

bool MacWindowScrollBackend::scroll(bool upward)
{
    if (!m_injector || !position()) return false;
    ScrollRequest request;
    request.method = ScrollMethod::WheelPixelsContinuous;
    request.amount = (upward ? -1 : 1) * mac::stepSize(m_crop.height());
    request.targetPoint = m_hit;
    return m_injector->scroll(*m_area, request).ok;
}

} // namespace SnapTray
