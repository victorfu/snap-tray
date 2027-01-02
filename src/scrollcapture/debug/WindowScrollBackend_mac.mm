#include "WindowScrollBackend.h"
#include "WindowScrollBackend_mac.h"

#include "PlatformFeatures.h"
#include "WindowDetector.h"
#include "../MacScrollPosition.h"
#include "scrollcapture/ScrollInjector.h"

#include <QCursor>
#include <QGuiApplication>
#include <QJsonArray>
#include <QPointer>
#include <QScreen>
#include <QWindow>
#include <algorithm>
#include <QtConcurrentRun>
#import <AppKit/AppKit.h>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
constexpr int kMinSide = 96;
constexpr int kMaxStepPt = 128;
constexpr int kEdgeStrokePt = 1;
constexpr int kManualBottomInsetPt = 2;
constexpr int kSafariToolbarInsetPt = 3;
constexpr int kElasticTravelPt = 64;
constexpr int kHitTolerancePt = 2;

bool scrollTargetActive(qint64 pid);

class MacWindowScrollBackend final : public WindowScrollBackend
{
public:
    ~MacWindowScrollBackend() override;

    QString permissionError() const override;
    void openPermissions() const override;
    ScrollTarget targetAt(const QRect& area, QWindow* overlay = nullptr) const override;
    std::function<QImage()> linkPreviewSample(const QRect& area) const override;
    bool activate(const ScrollTarget& target, QPoint hit, QScreen* screen) override;
    Attachment attach(QWindow* overlay) override;
    std::optional<ScrollPosition> position() const override;
    // During animation AX can update individual rows at different times.
    // Check the whole retained selection again at acceptance and dispatch.
    bool viewportSettling() const override { return m_settling; }
    bool canSample() const override { return m_area && scrollTargetActive(m_target.pid); }
    int minimumScrollRows() const override { return m_screen ? qCeil(m_screen->devicePixelRatio()) : 1; }
    InputResult scroll(bool upward, int maxRows, int revealRows, bool requireAnchors) override;
    ScrollCorners corners() const override { return m_corners; }
    bool isBrowserDocument() const override { return m_browser; }
    bool supportsFixedBands() const override { return m_browser; }
    void reserveFixedRows(int rows) override { m_fixedRows = rows; }
    // Web AX frames and scrollbar thumbs do not independently prove the
    // document height. Keep the default partial coverage even at an edge.

private:
    ScrollTarget visibleTarget(const QRect& area, QWindow* selector, bool* omittedLink) const;
    ScrollTarget m_target;
    QPoint m_hit;
    QPointer<QScreen> m_screen;
    QRect m_screenRect;
    mutable std::optional<QPoint> m_parked;
    bool m_embeddedHit = false;
    std::optional<QPoint> m_pendingEdge;
    bool m_requestedTree = false;
    QRect m_viewport;
    QRect m_crop;
    ScrollCorners m_corners;
    mac::ManualBrowser m_manualBrowser = mac::ManualBrowser::None;
    QFuture<QImage> m_windowImage;
    bool m_browser = false;
    mutable bool m_settling = false;
    mutable bool m_anchored = false;
    int m_fixedRows = 0;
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
    return visibleTarget(area, selector, nullptr);
}

std::function<QImage()> MacWindowScrollBackend::linkPreviewSample(const QRect& area) const
{
    bool omitted = false;
    if (m_manualBrowser == mac::ManualBrowser::None || area != m_crop || !m_screen
        || m_screen->geometry() != m_screenRect || !canSample()
        || !m_target.matches(visibleTarget(area, nullptr, &omitted)) || !omitted) return {};
    const auto scale = m_screen->devicePixelRatio();
    const auto window = m_target.bounds.toAlignedRect();
    const auto local = area.translated(-window.topLeft());
    const QRect pixels(local.topLeft() * scale, local.size() * scale);
    return [id = uint32_t(m_target.window), window, pixels, scale]() -> QImage {
        const auto image = WindowDetector::captureShadowlessWindow(id, false);
        if (image.size() != window.size() * scale || !image.rect().contains(pixels)) return {};
        auto crop = image.copy(pixels).convertToFormat(QImage::Format_ARGB32);
        crop.setDevicePixelRatio(scale);
        return crop;
    };
}

ScrollTarget MacWindowScrollBackend::visibleTarget(const QRect& area, QWindow* selector, bool* omittedLink) const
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
            if (omittedLink && !*omittedLink && pid == m_target.pid && window && window != m_target.window
                && (macLinkPreviewBounds(m_target.bounds, bounds)
                    || (m_manualBrowser == mac::ManualBrowser::Safari
                        && macHoverTooltipBounds(area, bounds, QCursor::pos())))) {
                *omittedLink = true;
                continue;
            }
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

QRect mac::captureBounds(const QRect& viewport, const QRect& window, const QRect& gutter, int edgeMargin,
                         ManualBrowser manual)
{
    if (!window.contains(viewport)) return {};
    QRect crop = viewport;
    const QRect track = viewport.intersected(gutter);
    if (!track.isEmpty()) {
        if (track.height() < viewport.height() / 2) return {};
        if (track.right() == viewport.right()) crop.setRight(track.left() - 1);
        else if (track.left() == viewport.left()) crop.setLeft(track.right() + 1);
        else return {};
    } else {
        crop.adjust(edgeMargin, 0, -edgeMargin, 0);
    }
    // The row under a toolbar and the window's bottom stroke do not move
    // with the content either.
    // A manual join compares every shared row. The opaque corner stroke
    // survives the alpha mask, and Safari shades the first rows on scroll.
    const bool outer = manual != ManualBrowser::None && viewport.bottom() == window.bottom();
    const int top = outer && manual == ManualBrowser::Safari ? kSafariToolbarInsetPt : kEdgeStrokePt;
    crop.adjust(0, top, 0, outer ? -kManualBottomInsetPt : -kEdgeStrokePt);
    return crop.width() >= kMinSide && crop.height() >= kMinSide ? crop : QRect();
}

std::optional<ScrollCorners> mac::measureCorners(const QImage& window, const QRect& crop)
{
    if (!window.hasAlphaChannel() || crop.isEmpty() || !window.rect().contains(crop)) return std::nullopt;
    ScrollCorners mask;
    // Measure translucent pixels on a shadowless, isolated image. Never
    // sample desktop colours to decide whether another window is showing.
    const auto pixels = window.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (pixels.isNull()) return std::nullopt;
    for (int y = crop.top(); y <= crop.bottom(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
        for (int x = crop.left(); x <= crop.right(); ++x) {
            if (qAlpha(line[x]) == 255) continue;
            const int dx = qMin(x - crop.left(), crop.right() - x) + 1;
            const int dy = qMin(y - crop.top(), crop.bottom() - y) + 1;
            if (dx > crop.width() / 4 || dy > crop.height() / 4) return std::nullopt;
            mask.width = qMax(mask.width, dx);
            auto& rows = y <= crop.center().y() ? mask.top : mask.bottom;
            rows = qMax(rows, dy);
        }
    }
    mask.rightWidth = mask.width;
    return mask;
}

// The browser is frontmost. Qt may not have received a button press in it.
static bool pointerIdleAt(const QPoint& point, int tolerance = 0)
{
    return [NSEvent pressedMouseButtons] == 0
        && (QCursor::pos() - point).manhattanLength() <= tolerance;
}

static void postPointerMove(QPoint point)
{
    if (CGEventRef moved = CGEventCreateMouseEvent(nullptr, kCGEventMouseMoved,
                                                   CGPointMake(point.x(), point.y()), kCGMouseButtonLeft)) {
        CGEventPost(kCGHIDEventTap, moved);
        CFRelease(moved);
    }
}

// The fading overlay thumb can be on either side. Safari can also mark
// the edge under the parked pointer. Both stay fixed while scrolling.
static int overlayEdgeMargin()
{
    if (NSScroller.preferredScrollerStyle != NSScrollerStyleOverlay) return 0;
    return qCeil([NSScroller scrollerWidthForControlSize:NSControlSizeRegular
                                           scrollerStyle:NSScrollerStyleOverlay]);
}

static QRect scrollbarGutter(const ScrollAreaSnapshot& snapshot)
{
    if (NSScroller.preferredScrollerStyle == NSScrollerStyleOverlay) return {};
    const auto bar = snapshot.diagnostics.value("scrollBarFrame").toObject();
    return QRectF(bar.value("x").toDouble(), bar.value("y").toDouble(),
                  bar.value("width").toDouble(), bar.value("height").toDouble()).toAlignedRect();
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
    // Pin the first usable AX hit before parking the pointer or waiting
    // for ScreenCaptureKit. Re-locating after either can select an ancestor.
    if (!m_area) {
        LocateOptions options;
        options.retainDocument = true;
        auto hit = m_locator->locateAt(m_hit, options);
        if (hit.status == LocateStatus::Unsupported) return {Attachment::Invalid, {}, {}};
        if (!hit.area || hit.processId != m_target.pid) return {};
        auto snapshot = hit.area->snapshot();
        const auto bundle = snapshot.diagnostics.value("bundleIdentifier").toString();
        const auto path = snapshot.diagnostics.value("rolePath").toArray();
        const bool web = path.contains("AXWebArea") || snapshot.diagnostics.value("contentsRole") == "AXWebArea";
        if (bundle == "com.google.Chrome" && !web) {
            // The first Chromium hit can be an empty outer placeholder.
            if (!m_requestedTree) {
                m_requestedTree = true;
                m_locator->requestFullAccessibilityTree(m_target.pid, AccessibilityBoost::EnhancedUserInterface);
            }
            return {};
        }
        m_browser = bundle == "com.google.Chrome" || bundle == "com.apple.Safari";
        if (m_browser && path.contains("AXButton")) {
            qDebug() << "Scroll capture rejected a document button";
            return {Attachment::Invalid, {}, {}};
        }
        if (manualScroll() && macEmbeddedWebPanel(snapshot, m_target.bounds.toAlignedRect())) {
            // Safari can return the iframe bounds even for an ancestor
            // queried at the ad. Verify the enclosing page independently.
            const auto edge = macBrowserEdge(m_target.bounds.toAlignedRect(), m_hit, Qt::RightEdge);
            if (snapshot.bounds.contains(edge) || !m_target.matches(targetAt(QRect(edge, QSize(1, 1)), overlay)))
                return {Attachment::Invalid, {}, {}};
            auto parent = m_locator->locateAt(edge, options);
            if (!parent.area || parent.processId != m_target.pid) return {};
            auto outer = parent.area->snapshot();
            if (!macWebPanelParent(snapshot, outer))
                return {Attachment::Invalid, {}, {}};
            snapshot = std::move(outer);
            hit = std::move(parent);
            m_embeddedHit = true;
        }
        if (m_browser && (!web || (snapshot.availableLevels > 1 && !snapshot.position.fraction)))
            return {Attachment::Invalid, {}, {}};
        if (manualScroll() && m_browser)
            m_manualBrowser = bundle == "com.apple.Safari" ? mac::ManualBrowser::Safari : mac::ManualBrowser::Chrome;
        m_area = std::move(hit.area);
        m_viewport = snapshot.bounds;
        m_crop = mac::captureBounds(m_viewport, m_target.bounds.toAlignedRect(), scrollbarGutter(snapshot),
                                    overlayEdgeMargin(), m_manualBrowser);
        if (m_crop.isEmpty() || !m_screenRect.contains(m_viewport) || !m_crop.contains(m_hit))
            return {Attachment::Invalid, {}, {}};
        // Try only when the AX area is first bound. A later attach poll
        // must not take the pointer back from the user.
        std::optional<QPoint> margin;
        if (!manualScroll()) {
            margin = macPointerParkingPoint(m_viewport, m_crop, m_hit);
        } else if (m_browser && pointerIdleAt(m_hit, kHitTolerancePt)) {
            for (const auto side : {Qt::RightEdge, Qt::LeftEdge}) {
                auto edge = macPointerEdge(m_viewport, m_crop, m_hit, side);
                if (edge && macAreaStillAt(*m_area, *edge)) {
                    margin = edge;
                    break;
                }
            }
        }
        if (margin && m_target.matches(targetAt(QRect(*margin, QSize(1, 1)), overlay))
            && pointerIdleAt(m_hit, kHitTolerancePt)) {
            QCursor::setPos(*margin);
            if (manualScroll() && !pointerIdleAt(*margin)) {
                // macOS may publish the new cursor position on the next tick.
                m_pendingEdge = margin;
                return {};
            }
            if (pointerIdleAt(*margin)) {
                // Warping alone leaves Safari hovering at the original hit.
                postPointerMove(*margin);
                m_parked = margin;
                return {};
            }
        }
    }
    const auto window = m_target.bounds.toAlignedRect();
    if (m_pendingEdge) {
        if (pointerIdleAt(*m_pendingEdge)) {
            m_parked = m_pendingEdge;
            postPointerMove(*m_parked);
        }
        m_pendingEdge.reset();
    }
    if (m_embeddedHit && !m_parked) return {Attachment::Invalid, {}, {}};
    if (!m_target.matches(targetAt(m_viewport, overlay))) return {};
    if (!m_windowImage.isValid()) {
        m_windowImage = QtConcurrent::run(&WindowDetector::captureShadowlessWindow, uint32_t(m_target.window), true);
        return {};
    }
    if (!m_windowImage.isFinished()) return {};
    const auto image = m_windowImage.result();
    const auto scale = m_screen->devicePixelRatio();
    const auto local = m_crop.translated(-window.topLeft());
    if (image.size() != window.size() * scale) return {Attachment::Invalid, {}, {}};
    const auto mask = mac::measureCorners(image, QRect(local.topLeft() * scale, local.size() * scale));
    if (!mask || !macAreaStillAt(*m_area, m_embeddedHit ? *m_parked : m_hit)) return {Attachment::Invalid, {}, {}};
    // Many pages expose too few text frames to measure travel through AX.
    // Capture those from pixels alone, as for other applications.
    m_anchored = m_browser && bindMacWebAnchors(*m_area, m_crop, 0);
    if (!position()) return {Attachment::Invalid, {}, {}};
    m_corners = *mask;
    m_windowImage = {};
    return {Attachment::Attached, m_viewport, m_crop};
}

MacWindowScrollBackend::~MacWindowScrollBackend()
{
    if (m_parked && pointerIdleAt(*m_parked)
        && m_screen && m_screen->geometry() == m_screenRect)
        QCursor::setPos(m_hit);
}

std::optional<ScrollPosition> MacWindowScrollBackend::position() const
{
    // Relinquish the parked cursor permanently once the user takes over,
    // even if it later happens to cross the same edge again.
    if (manualScroll() && m_parked && !pointerIdleAt(*m_parked)) m_parked.reset();
    m_settling = false;
    if (!m_area || !scrollTargetActive(m_target.pid)) {
        qDebug() << "Scroll capture: inactive source";
        return std::nullopt;
    }
    const auto area = m_area->snapshot();
    // AX may time out during a busy repaint. Retry the same retained
    // element without sampling pixels or choosing a new document.
    if (m_manualBrowser != mac::ManualBrowser::None && area.processId == m_target.pid
        && !area.diagnostics.value("frameReadable").toBool(true)
        && !area.diagnostics.value("documentChanged").toBool()) {
        m_settling = true;
        return std::nullopt;
    }
    // Safari can briefly translate the retained AX viewport during elastic scrolling.
    if (m_manualBrowser == mac::ManualBrowser::Safari && area.processId == m_target.pid
        && !area.diagnostics.value("documentChanged").toBool() && area.bounds.size() == m_viewport.size()
        && area.bounds.x() == m_viewport.x() && area.bounds.y() != m_viewport.y()
        && qAbs(area.bounds.y() - m_viewport.y()) <= kElasticTravelPt) {
        m_settling = true;
        return std::nullopt;
    }
    if (area.bounds != m_viewport || area.processId != m_target.pid
        || area.diagnostics.value("documentChanged").toBool()) {
        qDebug() << "Scroll capture: stale document or AX frame" << area.bounds << m_viewport;
        return std::nullopt;
    }
    if (mac::captureBounds(area.bounds, m_target.bounds.toAlignedRect(), scrollbarGutter(area),
                           overlayEdgeMargin(), m_manualBrowser) != m_crop
        || (m_browser && area.availableLevels > 1 && !area.position.fraction)) {
        qDebug() << "Scroll capture: crop changed or nested scrollbar unavailable";
        return std::nullopt;
    }
    if (m_anchored && !area.position.relativeOffset) {
        // The anchors no longer agree, as when one sits in a fixed side
        // column. The pixel checks carry the remaining steps.
        qDebug() << "Scroll capture: web anchors disagree, released";
        releaseMacWebAnchors(*m_area);
        m_anchored = false;
    }
    auto position = area.position;
    if (m_browser && position.fraction) {
        const auto raw = area.diagnostics.value("scrollBarValue");
        if (!raw.isDouble() || raw.toDouble() != *position.fraction) {
            qDebug() << "Scroll capture: invalid browser scrollbar value";
            return std::nullopt;
        }
        // A near-end fraction on a long page can still hide many rows.
        position.atTop = *position.fraction == 0;
        position.atBottom = *position.fraction == 1;
    }
    return position;
}

WindowScrollBackend::InputResult MacWindowScrollBackend::scroll(bool upward, int maxRows, int revealRows,
                                                                bool requireAnchors)
{
    const auto before = position();
    if (!m_injector || !before || !m_screen) return InputResult::Failed;
    if (m_anchored && !bindMacWebAnchors(*m_area, m_crop, *before->relativeOffset)) {
        // Only the ordinary exact path can continue without a position.
        qDebug() << "Scroll capture: web anchors released at" << *before->relativeOffset;
        releaseMacWebAnchors(*m_area);
        m_anchored = false;
    }
    if (requireAnchors && !m_anchored) return InputResult::LostPosition;
    ScrollRequest request;
    request.method = ScrollMethod::WheelPixelsContinuous;
    const int reserved = m_fixedRows + m_corners.top + m_corners.bottom;
    const int movingHeight = m_crop.height() - qCeil(reserved / m_screen->devicePixelRatio());
    if (movingHeight <= 0) return InputResult::Limit;
    const int budgetPt = qFloor(maxRows / m_screen->devicePixelRatio());
    const int revealPt = qCeil(revealRows / m_screen->devicePixelRatio());
    if (budgetPt <= 0 || revealPt > budgetPt) return InputResult::Limit;
    request.amount = (upward ? -1 : 1) * std::clamp(mac::stepSize(movingHeight), revealPt, budgetPt);
    request.targetPoint = m_hit;
    if (!m_injector->scroll(*m_area, request).ok) return InputResult::Failed;
    m_lastRequest = request;
    // Safari takes the wheel location as the pointer and restyles what
    // scrolls under it. Tell it where the pointer really is.
    if (m_parked) {
        if (pointerIdleAt(*m_parked)) postPointerMove(*m_parked);
        else m_parked.reset();
    }
    return InputResult::Sent;
}

} // namespace SnapTray
