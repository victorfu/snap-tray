#include "scrollcapture/RegionScrollCapture.h"
#include "PinWindowManager.h"
#include "PlatformFeatures.h"
#include "WindowDetector.h"
#include "hotkey/HotkeyManager.h"
#include "pinwindow/PinWindowPlacement.h"
#include "qml/QmlOverlayManager.h"
#include "qml/QmlToast.h"
#include <QCursor>
#include <QFutureWatcher>
#include <QQuickView>
#include <QtConcurrentRun>
#import <AppKit/AppKit.h>

namespace SnapTray {
using snaptray::scrollcapture::StripCapture;
using snaptray::scrollcapture::AutomaticCapture;
using snaptray::scrollcapture::ManualCapture;
namespace {
constexpr int kArmMs = 400;
constexpr int kWheelMs = 120;
constexpr int kManualMs = 300;
constexpr int kRecheckMs = 240;
constexpr int kWarningMs = 1200;
constexpr int kMaxMisses = 3;
constexpr int kStationaryFrames = 4;
constexpr int kRoundingTolerance = 2;
constexpr int kPointerTolerance = 18;
constexpr int kToolbarWidth = 288;
constexpr int kToolbarHeight = 42;
constexpr int kInset = 12;
struct Source {
    CGWindowID window = 0;
    pid_t pid = 0;
    QRect bounds;
};

// Only the window at the selection centre receives input. Never send
// another wheel event after the target moves, is covered or loses focus.
Source sourceAt(QPoint point, bool verifyHit)
{
    @autoreleasepool {
        NSArray* windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
        bool overlay = false;
        for (NSDictionary* info in windows) {
            const auto pid = [info[(__bridge NSString*)kCGWindowOwnerPID] intValue];
            if (pid == NSProcessInfo.processInfo.processIdentifier
                || [info[(__bridge NSString*)kCGWindowAlpha] doubleValue] <= 0) continue;
            CGRect r;
            if (!CGRectMakeWithDictionaryRepresentation(
                (__bridge CFDictionaryRef)info[(__bridge NSString*)kCGWindowBounds], &r)) continue;
            const auto bounds = QRectF::fromCGRect(r).toAlignedRect();
            if (!bounds.contains(point)) continue;
            // WindowServer may list the cursor itself after we move it to the anchor.
            const int layer = [info[(__bridge NSString*)kCGWindowLayer] intValue];
            if (layer == CGWindowLevelForKey(kCGCursorWindowLevelKey)) continue;
            if (layer != 0) {
                overlay = true;
                continue;
            }
            // Transparent system overlays can span the entire display. Only
            // proceed if macOS hit-testing agrees with the candidate app.
            if (overlay && verifyHit) {
                auto system = AXUIElementCreateSystemWide();
                AXUIElementRef element = nullptr;
                const auto error = AXUIElementCopyElementAtPosition(system, point.x(), point.y(), &element);
                CFRelease(system);
                if (error != kAXErrorSuccess || !element) return {};
                pid_t hit = 0;
                AXUIElementGetPid(element, &hit);
                CFRelease(element);
                if (hit != pid) return {};
            }
            return {[info[(__bridge NSString*)kCGWindowNumber] unsignedIntValue], pid, bounds};
        }
    }
    return {};
}

struct Sample { QImage frame; std::optional<int> shift; };
}

RegionScrollCapture::RegionScrollCapture(PinWindowManager* pins, QObject* parent)
    : QObject(parent), m_pins(pins)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &RegionScrollCapture::sample);
}

RegionScrollCapture::~RegionScrollCapture() { reset(); }

void RegionScrollCapture::hide()
{
    if (auto* old = m_view.data()) {
        m_view = nullptr;
        old->hide();
        old->deleteLater();
    }
}

void RegionScrollCapture::show(QQuickView* view, const QString& name, const QRect& bounds)
{
    hide();
    m_view = view;
    view->setScreen(m_screen);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(this))}});
    view->setSource(QUrl("qrc:/region-scroll/" + name + ".qml"));
    if (view->status() != QQuickView::Ready) {
        requestClose();
        return;
    }
    view->setGeometry(bounds);
    connect(view, &QWindow::visibleChanged, this, [this, view](bool visible) {
        if (!visible && view == m_view) requestClose();
    });
    view->show();
    QmlOverlayManager::preventWindowHideOnDeactivate(view);
    view->raise();
}

void RegionScrollCapture::start(QScreen* screen, ScrollMode mode)
{
    if (active() || !screen) return;
    m_manual = mode == ScrollMode::Manual;
    m_upward = mode == ScrollMode::Up;
    m_screen = screen;
    m_screenBounds = screen->geometry();
    m_permission = !PlatformFeatures::hasScreenRecordingPermission();
    if (m_permission) {
        m_message = tr("Allow Screen Recording to capture the screen.");
    } else if (!m_manual && !PlatformFeatures::hasAccessibilityPermission()) {
        m_permission = true;
        m_message = tr("Allow Accessibility for automatic scrolling.");
    }
    show(QmlOverlayManager::instance().createScreenOverlay(), "RegionPick", m_screenBounds);
    if (!m_view) return;
    m_view->requestActivate();
    emit activeChanged();
}

void RegionScrollCapture::hint(const QString& text)
{
    m_message = text;
    emit changed();
}

void RegionScrollCapture::openPermissions()
{
    if (!m_permission) return;
    requestClose();
    if (!PlatformFeatures::hasScreenRecordingPermission()) PlatformFeatures::openScreenRecordingSettings();
    else PlatformFeatures::openAccessibilitySettings();
}

void RegionScrollCapture::select(QRectF local, bool upward, bool manualMode)
{
    if (!active() || m_grab || m_permission) return;
    if (!m_screen || m_screen->geometry() != m_screenBounds) return requestClose();
    const auto region = local.normalized().toAlignedRect().translated(m_screenBounds.topLeft());
    if (!m_screenBounds.contains(region) || region.width() < StripCapture::minimumEdge
        || region.height() < StripCapture::minimumEdge)
        return hint(tr("Drag a larger area inside one window (at least 100 × 100)."));
    if (!manualMode && !PlatformFeatures::hasAccessibilityPermission()) {
        m_permission = true;
        return hint(tr("Allow Accessibility for automatic scrolling."));
    }
    const auto point = region.center();
    // The selector still owns the hit point. Verify against Accessibility
    // after it closes, before taking a frame or sending any wheel event.
    const auto source = sourceAt(point, false);
    if (!source.window || !source.bounds.contains(region))
        return hint(tr("Select the scrolling content inside one window."));
    auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier:source.pid];
    if (!app) return hint(tr("The selected window is unavailable."));
    m_manual = manualMode;
    m_upward = upward && !manualMode;
    m_step = AutomaticCapture::stepPoints(region.height());
    const auto relative = region.translated(-source.bounds.topLeft());
    m_valid = [source, point, manualMode] {
        if (NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != source.pid) return false;
        const auto current = sourceAt(point, !manualMode);
        return current.pid == source.pid && current.window == source.window && current.bounds == source.bounds;
    };
    m_grab = [source, relative] {
        @autoreleasepool {
            const auto full = WindowDetector::captureShadowlessWindow(source.window, false);
            if (full.isNull()) return QImage{};
            const qreal scale = qreal(full.width()) / source.bounds.width();
            if (qAbs(full.height() - source.bounds.height() * scale) > kRoundingTolerance) return QImage{};
            const QRect rect(qRound(relative.x() * scale), qRound(relative.y() * scale),
                             qRound(relative.width() * scale), qRound(relative.height() * scale));
            if (!full.rect().contains(rect)) return QImage{};
            auto part = full.copy(rect).convertToFormat(QImage::Format_ARGB32);
            part.setDevicePixelRatio(scale);
            return part;
        }
    };
    m_scroll = [point](int delta) {
        if ((QCursor::pos() - point).manhattanLength() > kPointerTolerance
            || !PlatformFeatures::hasAccessibilityPermission()) return false;
        auto event = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1, delta);
        if (!event) return false;
        CGEventSetLocation(event, CGPointMake(point.x(), point.y()));
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return true;
    };

    const auto available = m_screen->availableGeometry();
    QRect bar(0, 0, qMin(kToolbarWidth, available.width()), kToolbarHeight);
    bar.moveCenter(available.center());
    if (point.y() < available.center().y()) bar.moveBottom(available.bottom() - kInset);
    else bar.moveTop(available.top() + kInset);
    m_message.clear();
    auto* panel = QmlOverlayManager::instance().createToolPanelWindow();
    show(panel, "RegionProgress", bar);
    if (!active()) return;
    if (!app.active && ![app activateWithOptions:0]) return stop(tr("The selected window is unavailable."));
    if (!manualMode) {
        m_originalCursor = QCursor::pos();
        m_scrollPoint = point;
        QCursor::setPos(point);
    } else {
        // A periodic page can match either direction. Keep only the last
        // vertical wheel hint over this selection, never use it as a join.
        const QPointer<RegionScrollCapture> owner(this);
        const auto pid = source.pid;
        id monitor = [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskScrollWheel
            handler:^(NSEvent* event) {
                if (!owner || !region.contains(QCursor::pos()) || !event.scrollingDeltaY
                    || NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != pid) return;
                const int amount = qMax(1, qRound(qAbs(event.scrollingDeltaY)));
                owner->m_wheelHint = event.scrollingDeltaY > 0 ? -amount : amount;
            }];
        if (monitor) m_removeWheelMonitor = [monitor] { [NSEvent removeMonitor:monitor]; };
    }
    HotkeyManager::registerSessionShortcut("Esc", panel, [owner=QPointer<RegionScrollCapture>(this), panel] {
        if (owner && owner->m_view == panel) owner->finish();
    });
    m_timer.start(kArmMs);
}

void RegionScrollCapture::sample()
{
    if (!active() || m_busy || !m_grab) return;
    if (!m_screen || m_screen->geometry() != m_screenBounds || !m_valid())
        return stop(tr("The selected window changed."));
    m_busy = true;
    m_sampleTime.start();
    const auto generation = m_generation;
    auto* watcher = new QFutureWatcher<Sample>(this);
    connect(watcher, &QFutureWatcher<Sample>::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != m_generation) return;
        m_busy = false;
        const auto sample = watcher->result();
        if (!m_screen || m_screen->geometry() != m_screenBounds || !m_valid())
            return stop(tr("The selected window changed."));
        accept(sample.frame, sample.shift);
    });
    watcher->setFuture(QtConcurrent::run([grab=m_grab, previous=reference(), up=m_upward,
                                          manual=m_manual, step=m_step, hint=m_wheelHint,
                                          settled=m_misses > 0 || m_finishing] {
        auto image = grab();
        if (!manual && up) image = image.flipped(Qt::Vertical);
        std::optional<int> shift = 0;
        if (!previous.isNull()) {
            shift = manual ? ManualCapture::measure(previous, image, hint)
                           : AutomaticCapture::measure(previous, image, step, settled);
        }
        return Sample{std::move(image), shift};
    }));
}

void RegionScrollCapture::waitForManualFrame()
{
    if (m_finalGrabPending) {
        // The current worker captured before Finish. Keep any valid motion
        // it found, then fetch one fresh frame against that new reference.
        m_finalGrabPending = false;
        sample();
        return;
    }
    const int remaining = m_hand.idleMs() - int(m_idle.elapsed());
    if (m_finishing || remaining <= 0) {
        if (m_misses) return stop(tr("Could not align the next frame. Try a smaller area or scroll more slowly."));
        return stop();
    }
    m_timer.start(qBound(1, kManualMs - int(m_sampleTime.elapsed()), remaining));
}

void RegionScrollCapture::accept(const QImage& frame, std::optional<int> shift)
{
    if (frame.isNull() || (!m_manual && !shift)) {
        if (++m_misses >= kMaxMisses) {
            if (frame.isNull()) return stop(tr("Could not capture this window."));
            return stop(tr("Could not align the next frame. Try a smaller area or scroll more slowly."));
        }
        m_timer.start(kRecheckMs);
        return;
    }
    if (m_manual) {
        if (!shift || qAbs(*shift) > frame.height() / 3) m_warning.start();
        m_tooFast = m_warning.isValid() && m_warning.elapsed() < kWarningMs;
        if (shift) {
            m_misses = 0;
            const auto result = m_hand.push(frame, *shift);
            if (result == ManualCapture::Result::Limit) return stop(tr("Image size limit reached."));
            if (result == ManualCapture::Result::Seed || result == ManualCapture::Result::Moved) {
                m_upward = m_hand.upward();
                m_idle.start();
            }
        } else {
            ++m_misses;
        }
        emit changed();
        if (active()) waitForManualFrame();
        return;
    }
    m_misses = 0;
    if (reference().isNull() || *shift > 0) {
        if (!m_auto.push(frame, *shift)) return stop(tr("Image size limit reached."));
        m_unchanged = 0;
        emit changed();
        if (!active()) return;
    } else {
        // Even after Finish the last wheel event may still be waiting
        // for Safari to paint. Recheck without issuing another event.
        if (++m_unchanged >= kStationaryFrames) return stop();
        m_timer.start(kRecheckMs);
        return;
    }
    if (m_finishing) return stop();
    if (!m_scroll(m_upward ? m_step : -m_step)) return stop(tr("Scrolling interrupted."));
    m_timer.start(kWheelMs);
}

void RegionScrollCapture::finish()
{
    if (!m_grab || m_finishing) return;
    if (reference().isNull()) return requestClose();
    // Keep the last displacement even when Finish arrives between the
    // wheel event and the next frame. Never send another event afterwards.
    m_finishing = true;
    if (m_manual) {
        m_timer.stop();
        if (m_busy) m_finalGrabPending = true;
        else sample();
    }
}

void RegionScrollCapture::stop(const QString& reason)
{
    const auto screen = m_screen ? m_screen.data() : QGuiApplication::primaryScreen();
    const bool hasFrame = !reference().isNull();
    auto image = m_manual ? m_hand.finish() : m_auto.finish(m_upward, m_step);
    const bool single = !image.isNull() && image.height() == reference().height();
    reset();
    emit activeChanged();
    QString warning = reason;
    if (hasFrame && (image.isNull() || !screen)) warning = tr("Could not open the screenshot.");
    if (!image.isNull() && m_pins && screen) {
        const auto pixmap = QPixmap::fromImage(std::move(image));
        const auto placement = computeInitialPinWindowPlacement(pixmap, screen->availableGeometry());
        if (!m_pins->createPinWindow(pixmap, placement.position, true, placement.zoomLevel))
            warning = tr("Could not open the screenshot.");
        else if (single && warning.isEmpty()) warning = tr("No movement detected. Only the first frame was captured.");
    }
    if (!warning.isEmpty()) QmlToast::screenToast().showToast(QmlToast::Level::Warning, tr("Scrolling Capture"), warning);
}

void RegionScrollCapture::requestClose()
{
    if (!active()) return;
    reset();
    emit activeChanged();
}

void RegionScrollCapture::reset()
{
    ++m_generation;
    m_finalGrabPending = false;
    // Do not pull the pointer back if the user has already moved it.
    if (m_originalCursor && QCursor::pos() == m_scrollPoint && QGuiApplication::screenAt(*m_originalCursor))
        QCursor::setPos(*m_originalCursor);
    m_originalCursor.reset();
    if (m_removeWheelMonitor) m_removeWheelMonitor();
    m_removeWheelMonitor = {};
    m_wheelHint = 0;
    m_timer.stop();
    hide();
    m_auto = {};
    m_hand = {};
    m_idle.invalidate();
    m_warning.invalidate();
    m_tooFast = false;
    m_valid = {};
    m_scroll = {};
    m_grab = {};
    m_screen = nullptr;
    m_message.clear();
    m_manual = m_upward = m_busy = m_finishing = m_permission = false;
    m_unchanged = m_misses = 0;
}
} // namespace SnapTray
