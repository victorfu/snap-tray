#include "WindowScrollBackend.h"
#include "scrollcapture/ScrollInjector.h"
#include "../WinScrollGeometry.h"
#include "../WinScrollTarget.h"

#include <QGuiApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QPointer>
#include <QScreen>
#include <QWindow>
#include <QUrl>
#include <qt_windows.h>
#include <dwmapi.h>

namespace SnapTray {
using namespace snaptray::scrollcapture;
namespace {
constexpr int kMinSide = 96;
constexpr int kCornerInset = 8;
constexpr int kBorderInset = 2;
constexpr int kMaxWindows = 4096;
constexpr int kDiscoveryMs = 300;
constexpr qreal kRestoredChromeScale = 1.5;
constexpr double kEndpointTolerancePx = 0.5;
// Fixed bars are unknown before the first join. Two thirds of the body
// gives a quarter-body step, a majority overlap with bars up to half of it.
constexpr double kFirstStepBodyRatio = 2.0 / 3;

enum class DocumentFrame { Maximized, FullscreenPane, MaximizedPane, RestoredChrome, InsetEdge, RestoredColumn };

QRect documentPixels(HWND root, HWND renderer, QRect uia, DocumentFrame frame, qreal scale, QRect enclosing)
{
    RECT r{};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    DWORD owner = 0, child = 0;
    if (!renderer || GetParent(renderer) != root || !IsWindowVisible(renderer)
        || !GetWindowThreadProcessId(root, &owner) || !GetWindowThreadProcessId(renderer, &child)
        || owner != child || !GetWindowRect(renderer, &r)) return {};
    const auto rect = [](RECT bounds) {
        return QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
    };
    if (frame == DocumentFrame::RestoredColumn) {
        RECT window{};
        if (IsZoomed(root) || scale != 1 || !GetWindowRect(root, &window)) return {};
        return restoredDocumentPixels100(uia, rect(r), rect(window));
    }
    if (frame == DocumentFrame::RestoredChrome) {
        RECT client{};
        POINT origin{};
        if (IsZoomed(root) || !GetClientRect(root, &client) || !ClientToScreen(root, &origin)) return {};
        return restoredChromePixels150(uia, rect(r), rect(client).translated(origin.x, origin.y));
    }
    if (!GetMonitorInfo(MonitorFromWindow(root, MONITOR_DEFAULTTONULL), &info))
        return {};
    RECT window{};
    if (!GetWindowRect(root, &window)) return {};
    if (frame == DocumentFrame::FullscreenPane)
        return fullscreenPanePixels(uia, rect(r), rect(window), rect(info.rcMonitor), enclosing);
    if (EqualRect(&window, &info.rcMonitor))
        return fullscreenDocumentPixels(uia, rect(r), rect(window), rect(info.rcMonitor));
    if (!IsZoomed(root)) return {};
    if (frame == DocumentFrame::MaximizedPane)
        return maximizedPanePixels(uia, rect(r), rect(info.rcWork), enclosing);
    if (frame == DocumentFrame::InsetEdge)
        return insetEdgePixels(uia, rect(r), rect(info.rcWork), scale);
    return verifiedDocumentPixels(uia, rect(r), rect(info.rcWork));
}

class WinWindowScrollBackend final : public WindowScrollBackend
{
public:
    ~WinWindowScrollBackend() override;
    void parkPointer();
    QString permissionError() const override
    {
        if (m_blocked)
            return QCoreApplication::translate("SnapTray::WindowScrollCapture",
                                               "Cannot verify window permissions or the window is elevated. Select a regular window.");
        if (m_locator && m_locator->isAvailable() && m_injector) return {};
        return QCoreApplication::translate("SnapTray::WindowScrollCapture",
                                           "Windows UI Automation is unavailable. Check your accessibility settings.");
    }
    void openPermissions() const override;
    ScrollTarget targetAt(const QRect& area, QWindow* overlay = nullptr) const override;
    bool activate(const ScrollTarget& target, QPoint hit, QScreen* screen) override;
    Attachment attach(QWindow* overlay) override;
    std::optional<ScrollPosition> position() const override { return checkedPosition(false); }
    bool canSample() const override { return m_area && active(); }
    bool pastArticleEnd() const override { return m_pastArticle; }
    bool manualHitObstructed() const override { return m_settling; }
    int minimumScrollRows() const override { return qCeil(scrollQuantum(m_scale)); }
    InputResult scroll(bool upward, int maxRows, int revealRows, bool) override;
    bool confirmsArticleGrowth(const ScrollPosition& after) const override;
    bool atSegmentLimit(bool upward) const override
    {
        const auto room = m_area ? readingRoom(*m_area, upward) : std::nullopt;
        return room && *room >= 0 && *room < scrollQuantum(m_scale);
    }
    void reserveFixedRows(int rows) override { m_fixedRows = rows; }
    ScrollCorners corners() const override { return m_corners; }
    bool hasFullViewport() const override { return m_fullViewport; }
    bool isBrowserDocument() const override { return m_renderer || m_manualWebPane; }
    bool supportsFixedBands() const override { return true; }
    QRect nativePixelCrop() const override { return m_pixels; }
    bool hasHoverSensitiveList() const override { return m_hasFilter; }
    Qt::Edges clippedDocumentEdges() const override { return m_clippedEdges; }

private:
    bool active() const;
    bool articleMatchesPosition(const ScrollPosition& position) const;
    std::optional<ScrollPosition> checkedPosition(bool forInput) const;
    std::optional<QRect> m_initialMain;
    std::optional<ArticleBounds> m_initialArticle;
    std::optional<double> m_initialHeight;
    double m_initialOffset = 0;
    ScrollTarget m_target;
    QPoint m_hit;
    std::optional<QPoint> m_parked;
    QPointer<QScreen> m_screen;
    QRect m_screenRect;
    qreal m_scale = 1;
    QRect m_viewport;
    QRect m_uiaViewport;
    HWND m_renderer = nullptr;
    DocumentFrame m_frame = DocumentFrame::Maximized;
    QRect m_document;
    QRect m_enclosing;
    QRect m_visibleDocument;
    QRect m_pixels;
    QJsonObject m_physical;
    int m_queries = 0;
    QElapsedTimer m_discovery;
    bool m_blocked = false;
    bool m_hasFilter = false;
    bool m_manualWebPane = false;
    mutable bool m_pastArticle = false;
    mutable bool m_settling = false;
    ScrollCorners m_corners;
    Qt::Edges m_clippedEdges;
    bool m_fullViewport = false;
    bool m_integerDip = false;
    double m_bodyPixels = 0;
    std::optional<int> m_fixedRows;
    // Release retained UIA interfaces before the locator uninitializes COM.
    std::unique_ptr<ScrollAreaLocator> m_locator = ScrollAreaLocator::create();
    std::unique_ptr<ScrollInjector> m_injector = ScrollInjector::create();
    std::unique_ptr<ScrollArea> m_area;
};
} // namespace

std::unique_ptr<WindowScrollBackend> WindowScrollBackend::create()
{
    if (QGuiApplication::platformName() != "windows") return {};
    return std::make_unique<WinWindowScrollBackend>();
}

void WinWindowScrollBackend::openPermissions() const
{
    // Windows has no per-app UIA permission switch. Never request elevation.
    QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:easeofaccess")));
}

ScrollTarget WinWindowScrollBackend::targetAt(const QRect& area, QWindow* overlay) const
{
    const auto* screen = QGuiApplication::screenAt(area.center());
    if (!screen || area.isEmpty() || !screen->geometry().contains(area)) return {};
    const QPointF origin = screen->geometry().topLeft();
    const qreal scale = screen->devicePixelRatio();
    const auto ignored = overlay ? reinterpret_cast<HWND>(overlay->winId()) : nullptr;
    // First intersection in Z order must contain the *entire* rectangle.
    // Sampling corners would miss a popup covering only its interior.
    auto hwnd = GetTopWindow(nullptr);
    for (int i = 0; hwnd && i < kMaxWindows; ++i, hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
        if (hwnd == ignored || !IsWindowVisible(hwnd) || IsIconic(hwnd)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))
            && cloaked) continue;
        RECT r{};
        if (!GetWindowRect(hwnd, &r)) return {};
        const QRectF bounds(origin + (QPointF(r.left, r.top) - origin) / scale,
                            origin + (QPointF(r.right, r.bottom) - origin) / scale);
        if (!bounds.intersects(area)) continue;
        DWORD pid = 0;
        // A fullscreen HWND can be 1706 2/3 DIPs wide on a 1707-DIP
        // screen. Only the physical monitor edge can close that fraction.
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        QSize fullscreenPixels;
        if (bounds.topLeft() == origin
            && GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL), &info)
            && EqualRect(&r, &info.rcMonitor))
            fullscreenPixels = QSize(r.right - r.left, r.bottom - r.top);
        if (!bounds.contains(area) && fullscreenPixels.isEmpty()) return {};
        if (!GetWindowThreadProcessId(hwnd, &pid)
            || !pid || pid == GetCurrentProcessId() || hwnd == GetShellWindow()
            || !IsWindowEnabled(hwnd)) return {};
        return {pid, reinterpret_cast<quintptr>(hwnd), bounds, fullscreenPixels};
    }
    return {};
}

bool WinWindowScrollBackend::activate(const ScrollTarget& target, QPoint hit, QScreen* screen)
{
    if (!screen || !target.matches(targetAt(QRect(hit, QSize(1, 1))))) return false;
    m_blocked = !canControlScrollWindow(target.pid);
    if (m_blocked) return false;
    m_target = target;
    m_hit = hit;
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_scale = screen->devicePixelRatio();
    const auto hwnd = reinterpret_cast<HWND>(target.window);
    return GetForegroundWindow() == hwnd || SetForegroundWindow(hwnd);
}

bool WinWindowScrollBackend::active() const
{
    return m_screen && m_screen->geometry() == m_screenRect && m_screen->devicePixelRatio() == m_scale
        && GetForegroundWindow() == reinterpret_cast<HWND>(m_target.window)
        && m_target.matches(targetAt(QRect(m_hit, QSize(1, 1))));
}

void WinWindowScrollBackend::parkPointer()
{
    // Chromium can retain the hovered file row when the pointer jumps
    // straight to another app. Keep it in the same browser, above the
    // document. UIA still follows the original selection point.
    constexpr int kToolbarInset = 10;
    const QPoint point(m_viewport.left() + m_viewport.width() / 4, m_viewport.top() - kToolbarInset);
    if (!m_screenRect.contains(point) || !active()
        || !m_target.matches(targetAt(QRect(point, QSize(1, 1))))
        || QGuiApplication::mouseButtons() != Qt::NoButton || QCursor::pos() != m_hit) return;
    QCursor::setPos(point);
    if (QCursor::pos() == point) m_parked = point;
}

WinWindowScrollBackend::~WinWindowScrollBackend()
{
    if (m_parked && active() && QGuiApplication::mouseButtons() == Qt::NoButton
        && QCursor::pos() == *m_parked)
        QCursor::setPos(m_hit);
}

WindowScrollBackend::Attachment WinWindowScrollBackend::attach(QWindow* overlay)
{
    if (!active()) return {Attachment::Invalid};
    ++m_queries;
    if (!m_discovery.isValid()) m_discovery.start();
    auto hit = m_locator->locateAt(m_hit, {});
    if (hit.status == LocateStatus::NoScrollArea && hit.processId == m_target.pid) return {};
    if (!hit.area || hit.processId != m_target.pid) return {Attachment::Invalid};
    const auto snapshot = hit.area->snapshot();
    const bool edge = snapshot.appName.compare("msedge", Qt::CaseInsensitive) == 0;
    const bool browser = edge || snapshot.appName.compare("chrome", Qt::CaseInsensitive) == 0;
    // A transient control can disappear during discovery but leave a
    // tooltip in the first outgoing rows, beyond the next overlap.
    const auto path = snapshot.diagnostics.value("rolePath").toArray();
    if (browser && hasBrowserOverlayHit(path)) {
        if (path.contains(QStringLiteral("Button")))
            qDebug() << "Scroll capture rejected a document button";
        else
            qDebug() << "Scroll capture rejected a browser overlay";
        return {Attachment::BrowserControl};
    }
    // A cold Chromium tree may initially offer just the outer document.
    // Repeat discovery at the original point before committing to any pane.
    if (m_discovery.elapsed() < kDiscoveryMs || m_queries == 1) return {};
    auto viewport = snapshot.bounds;
    const auto hwnd = reinterpret_cast<HWND>(m_target.window);
    const auto edges = snapshot.diagnostics.value("physicalBounds").toObject();
    const QPoint origin = m_screenRect.topLeft();
    QRect physical(QPoint(edges["left"].toInt(), edges["top"].toInt()),
                   QPoint(edges["right"].toInt() - 1, edges["bottom"].toInt() - 1));
    HWND renderer = nullptr;
    const bool document = browser && snapshot.role == "Document";
    const QRect column = document ? bindArticleColumn(*hit.area) : QRect{};
    const bool fullscreen = !m_target.fullscreenPixels.isEmpty();
    const bool maximized = IsZoomed(hwnd) || fullscreen;
    const bool restoredChrome = document && !edge && !maximized && column.isEmpty()
        && m_scale == kRestoredChromeScale;
    const bool insetEdge = document && edge && !fullscreen && maximized
        && column.isEmpty() && physical.left() > origin.x();
    const bool restoredColumn = document && !maximized && column.isEmpty() && m_scale == 1;
    m_frame = DocumentFrame::Maximized;
    const bool fullscreenPane = fullscreen && document && manualScroll() && column.isEmpty()
        && physical.top() > origin.y();
    const bool insetCandidate = !fullscreen && maximized && !edge && document && manualScroll()
        && column.isEmpty() && physical.left() > origin.x();
    m_enclosing = (fullscreenPane || insetCandidate || (insetEdge && manualScroll()))
        ? enclosingDocumentBounds(*hit.area) : QRect{};
    // An ordinary embedded frame can also start to the right of the monitor.
    // Only treat it as a viewer if it extends to the enclosing document edges.
    const bool insetPane = insetCandidate && !m_enclosing.isEmpty()
        && physical.left() > m_enclosing.left() && physical.top() > m_enclosing.top()
        && physical.bottom() == m_enclosing.bottom() && physical.right() >= m_enclosing.right();
    if (insetCandidate && !insetPane) m_enclosing = {};
    const bool nestedPane = fullscreenPane || insetPane;
    if (insetEdge && (m_enclosing.left() != physical.left() || m_enclosing.right() != physical.right()
        || m_enclosing.top() >= physical.top() || qAbs(m_enclosing.bottom() - physical.bottom()) > kPaneRoundingPixels))
        m_enclosing = {};
    if (fullscreenPane) m_frame = DocumentFrame::FullscreenPane;
    else if (insetPane) m_frame = DocumentFrame::MaximizedPane;
    else if (restoredChrome) m_frame = DocumentFrame::RestoredChrome;
    else if (insetEdge) m_frame = DocumentFrame::InsetEdge;
    else if (restoredColumn) m_frame = DocumentFrame::RestoredColumn;
    if (document && (maximized || restoredChrome || restoredColumn)) {
        renderer = FindWindowExW(hwnd, nullptr, L"Chrome_RenderWidgetHostHWND", nullptr);
        const QRect confirmed = documentPixels(hwnd, renderer, physical, m_frame, m_scale, m_enclosing);
        if (!confirmed.isEmpty()) {
            m_document = physical;
            physical = confirmed;
            viewport = logicalScrollBounds(physical, origin, m_scale, m_screenRect, m_target.fullscreenPixels);
        } else {
            if (restoredChrome || fullscreen || insetPane) return {Attachment::Invalid};
            renderer = nullptr;
        }
    }
    if (!viewport.contains(m_hit) || !m_screenRect.contains(viewport)
        || !m_target.matches(targetAt(viewport, overlay))) {
        qDebug() << "Scroll capture rejected viewport" << edges << viewport << m_screenRect;
        return {Attachment::Invalid};
    }
    QRect reading;
    if (!nestedPane && column.isEmpty() && renderer
        && (restoredColumn || (maximized && (!edge || insetEdge)))) {
        const QRect content = verifiedContentPixels(physical, m_document.width(), origin, m_scale);
        reading = bindReadingColumn(*hit.area, content.translated(origin));
        // Keep the existing rounded document path unless the selection
        // is a retained interior column clear of the left corners.
        if (restoredColumn) {
            if (reading.isEmpty()) renderer = nullptr;
            else if (reading.left() < physical.left() + kCornerInset) return {Attachment::Invalid};
        }
    }
    if (!matchesScrollHit(*hit.area, m_target.window)) return {};
    if (snapshot.diagnostics.value("noScroll").toBool()) return {Attachment::Invalid};
    if (!snapshot.position.offset || !snapshot.position.viewportRatio) return {};

    if (insetEdge && !m_enclosing.isEmpty() && !renderer && *snapshot.position.offset == 0) {
        if (auto total = paneContentPixels(physical.height(), *snapshot.position.viewportRatio, 0)) {
            reading = bindDocumentColumn(*hit.area, *total, m_scale);
            if (!reading.isEmpty())
                reading.setBottom(qMin(physical.bottom(), m_enclosing.bottom()));
        }
    }

    // Reserve the native scrollbar and rounded browser frame before any
    // capture. Never trim an observed mismatch out of the overlap.
    const int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd));
    if (gutter <= 0) return {Attachment::Invalid};
    // Maximized Edge can still inset and round the document. Require the
    // native document to span the monitor before using rectangular edges.
    const bool pane = browser && snapshot.availableLevels > 1 && snapshot.role == "Group";
    const bool rounded = document && (!renderer || restoredChrome || insetEdge) && column.isEmpty();
    if (!column.isEmpty() || pane || renderer || rounded) {
        m_corners = {};
        // Only the reading column is already bounded by the verified
        // renderer. Raw UIA columns can include a fractional browser border.
        if (!column.isEmpty()) {
            m_pixels = column.intersected(physical).translated(-origin).adjusted(0, 0, 0, -qCeil(m_scale));
        } else if (rounded) {
            // Corner masks are required independently of the outer crop.
            const QRect visible = roundedDocumentContentPixels(physical, origin, m_scale, edge,
                renderer ? std::optional<int>(m_document.width()) : std::nullopt);
            // Keep the original UIA column for tracking. Mask only the
            // part of the native corners still present in the export.
            m_pixels = reading.isEmpty() ? visible : reading.translated(-origin).intersected(visible);
            const int radius = qCeil(kCornerInset * m_scale);
            const int width = visible.left() + radius - m_pixels.left();
            if (width > 0) {
                const int top = edge ? qMax(0, visible.top() + radius - m_pixels.top()) : 0;
                const int bottom = qMax(0, m_pixels.bottom() - visible.bottom() + radius);
                if (top || bottom) m_corners = {width, top, bottom};
            }
        } else if (!reading.isEmpty()) {
            m_pixels = reading.translated(-origin);
        } else if (nestedPane) {
            // Reserve the full scrollbar inside the visible pane, even
            // when UIA reports extra columns outside the monitor.
            m_pixels = chromiumContentPixels(physical, origin, m_scale);
        } else if (renderer) {
            m_pixels = verifiedContentPixels(physical, m_document.width(), origin, m_scale);
        } else {
            m_pixels = chromiumContentPixels(physical, origin, m_scale);
        }
        if (pane) {
            const QRect list = bindPaneFilter(*hit.area);
            if (!list.isEmpty()) {
                if (!m_pixels.contains(list.translated(-origin))) return {Attachment::Invalid};
                m_pixels = list.translated(-origin);
                m_pixels.adjust(0, 0, 0, -qCeil(m_scale));
                m_hasFilter = true;
            }
        }
    } else {
        // A status bar below the text pane already clears the lower corners.
        const bool inset = viewport.top() >= m_target.bounds.top() + kCornerInset
            && viewport.bottom() < m_target.bounds.bottom() - kCornerInset;
        const int side = qCeil((inset ? kBorderInset : kCornerInset) * m_scale);
        m_pixels = nativeContentPixels(physical, origin, gutter, side, qCeil(kBorderInset * m_scale));
    }
    if (!reading.isEmpty() && m_scale == kScale125 && !m_corners.width
        && *snapshot.position.offset == 0 && snapshot.position.contentHeight) {
        const double travel = *snapshot.position.contentHeight * (1 - *snapshot.position.viewportRatio) * m_scale;
        m_pixels = alignReadingArticle125(*hit.area, m_pixels.translated(origin), travel).translated(-origin);
    }
    if (m_pixels.isEmpty()) return {Attachment::Invalid};
    const auto crop = logicalScrollBounds(m_pixels.translated(origin), origin, m_scale,
                                          m_screenRect, m_target.fullscreenPixels);
    if (!viewport.contains(crop) || !crop.contains(m_hit) || crop.width() < kMinSide || crop.height() < kMinSide)
        return {Attachment::Invalid};
    // Compare vertical boundaries in screen-local physical pixels. Edge
    // can lose rows to the inset shadow even when UIA and HWND agree.
    // Ignore intentional column crops but report physical clipping of nested panes.
    if (document && column.isEmpty() && (reading.isEmpty() || !m_enclosing.isEmpty())) {
        const QRect original = renderer ? m_document : physical;
        m_clippedEdges = snaptray::scrollcapture::clippedDocumentEdges(original.translated(-origin), m_pixels);
    }
    m_fullViewport = (renderer || pane) && !nestedPane && !rounded
        && column.isEmpty() && reading.isEmpty() && !m_hasFilter;
    m_integerDip = snapshot.appName.compare("notepad", Qt::CaseInsensitive) == 0;
    m_bodyPixels = m_pixels.height() - m_corners.top - m_corners.bottom;
    m_fixedRows.reset();
    m_viewport = viewport;
    m_uiaViewport = snapshot.bounds;
    // A verified Chromium pane or reading column can lack a separate
    // renderer HWND. Manual capture still needs the browser repaint checks.
    m_manualWebPane = manualScroll() && (document || pane);
    m_renderer = renderer;
    m_visibleDocument = physical;
    m_physical = edges;
    m_initialMain = headedBodyBounds(*hit.area);
    m_initialArticle = readingArticleBounds(*hit.area);
    m_initialHeight = snapshot.position.contentHeight;
    m_initialOffset = *snapshot.position.offset;
    m_area = std::move(hit.area);
    if (!manualScroll() && document && !m_hasFilter) parkPointer();
    qDebug() << "Scroll capture UIA queries" << m_queries << m_physical << crop
             << snapshot.role << snapshot.availableLevels << snapshot.position.fraction.value_or(-1)
             << snapshot.position.viewportRatio.value_or(-1);
    return {Attachment::Attached, viewport, crop};
}

std::optional<ScrollPosition> WinWindowScrollBackend::checkedPosition(bool forInput) const
{
    m_pastArticle = false;
    m_settling = false;
    if (!m_area || !active()) {
        qDebug() << "Scroll capture lost foreground or window geometry";
        return std::nullopt;
    }
    if (!matchesScrollHit(*m_area, m_target.window)) {
        // A nested player or ad can pass under the original hit while
        // the document scrolls. Drop this sample and let the bounded
        // manual retry revalidate the same retained UIA element. Never
        // switch panes or dispatch input on an ambiguous hit.
        m_settling = !forInput && m_manualWebPane && active();
        // Keep the crop frozen when the verified article has moved above
        // its lower boundary. Revalidate the original hit before resuming.
        if (m_settling && m_initialArticle && readingRoom(*m_area, false).value_or(0) < 0) {
            const auto snapshot = m_area->snapshot();
            m_pastArticle = snapshot.processId == m_target.pid && snapshot.bounds == m_uiaViewport
                && articleMatchesPosition(snapshot.position) && active()
                && m_target.matches(targetAt(m_viewport));
        }
        qDebug() << "Scroll capture lost innermost UIA hit";
        return std::nullopt;
    }
    const auto snapshot = m_area->snapshot();
    if (snapshot.processId != m_target.pid || snapshot.bounds != m_uiaViewport
        || (!m_enclosing.isEmpty() && enclosingDocumentBounds(*m_area) != m_enclosing)
        || (m_renderer && documentPixels(reinterpret_cast<HWND>(m_target.window), m_renderer,
                                         m_document, m_frame, m_scale, m_enclosing) != m_visibleDocument)
        || snapshot.diagnostics.value("physicalBounds").toObject() != m_physical
        || !snapshot.diagnostics.value("verticallyScrollable").toBool()
        || snapshot.diagnostics.value("noScroll").toBool() || !active()) {
        qDebug() << "Scroll capture lost UIA bounds or scroll pattern" << snapshot.bounds;
        return std::nullopt;
    }
    // The probe's percentage epsilon can span many rows in a long
    // document. The live controller accepts an endpoint only within
    // half a physical pixel of the remaining travel.
    auto position = snapshot.position;
    if (!position.fraction || !position.offset || !position.contentHeight
        || !position.viewportRatio) return std::nullopt;
    if (!m_enclosing.isEmpty() && !m_initialMain && !m_initialArticle) {
        const int height = m_physical["bottom"].toInt() - m_physical["top"].toInt();
        if (const auto total = paneContentPixels(height, *position.viewportRatio, *position.fraction)) {
            position.contentHeight = *total / m_scale;
            position.offset = *position.fraction * (*total - std::round(*total * *position.viewportRatio)) / m_scale;
        }
    }
    // Recheck the original article before input as well as after every
    // step. A stale bottom would let readingRoom scroll into the footer.
    if (m_initialArticle && !articleMatchesPosition(position)) {
        qDebug() << "Scroll capture lost article geometry";
        return std::nullopt;
    }
    const double travel = *position.contentHeight * (1 - *position.viewportRatio) * m_scale;
    position.atTop = *position.fraction * travel <= kEndpointTolerancePx;
    position.atBottom = (1 - *position.fraction) * travel <= kEndpointTolerancePx;
    if (m_initialMain) {
        const auto main = headedBodyBounds(*m_area);
        const double delta = (*position.offset - m_initialOffset) * m_scale;
        if (!main || !tracksDocument(*m_initialMain, *main, delta)) return std::nullopt;
        // SetPercent always addresses the live document. For verification
        // report the selected main's own position and extent, so resizing
        // content below it cannot change the range being verified.
        if (!forInput) {
            const QRect crop = m_pixels.translated(m_screenRect.topLeft());
            const int range = main->height() - crop.height();
            if (range <= 0 || !main->contains(crop)) return std::nullopt;
            const int offset = crop.top() - main->top();
            position.offset = offset / m_scale;
            position.contentHeight = main->height() / m_scale;
            position.viewportRatio = double(crop.height()) / main->height();
            position.fraction = double(offset) / range;
            position.atTop = offset == 0;
            position.atBottom = offset == range;
            position.sources << QStringLiteral("UIA.Main.BoundingRectangle");
        }
    }
    return position;
}

bool WinWindowScrollBackend::confirmsArticleGrowth(const ScrollPosition& after) const
{
    return m_initialHeight && after.contentHeight && *after.contentHeight > *m_initialHeight
        && articleMatchesPosition(after);
}

bool WinWindowScrollBackend::articleMatchesPosition(const ScrollPosition& after) const
{
    if (!m_area || !m_initialArticle || !m_initialHeight || !after.offset || !after.contentHeight)
        return false;
    const auto article = readingArticleBounds(*m_area);
    if (!article) return false;
    const double delta = (*after.offset - m_initialOffset) * m_scale;
    const double growth = (*after.contentHeight - *m_initialHeight) * m_scale;
    return tracksReadingArticle(m_initialArticle->article, article->article,
                                m_initialArticle->main, article->main, delta, growth, m_scale);
}

WindowScrollBackend::InputResult WinWindowScrollBackend::scroll(bool upward, int maxRows, int revealRows, bool)
{
    const auto current = checkedPosition(true);
    if (!current || !current->offset || !current->fraction || !current->viewportRatio || !current->contentHeight
        || !canControlScrollWindow(m_target.pid) || !m_target.matches(targetAt(m_viewport))) return InputResult::Failed;
    // The optional corner grid and the smaller first-step budget must
    // not round a recovery donor down below the band it needs to reveal.
    const int band = m_renderer && m_frame == DocumentFrame::InsetEdge && m_corners.top == m_corners.bottom
        ? m_corners.top : 0;
    const double body = m_fixedRows ? m_bodyPixels - *m_fixedRows : m_bodyPixels * kFirstStepBodyRatio;
    const auto percent = nextScrollPercent(*current->fraction, *current->viewportRatio,
        *current->contentHeight * *current->viewportRatio * m_scale, upward,
        revealRows ? m_bodyPixels : body, m_scale, m_integerDip,
        readingRoom(*m_area, upward), band, maxRows, revealRows);
    if (!percent) return InputResult::Limit;
    ScrollRequest request;
    request.method = ScrollMethod::PatternSetPercent;
    request.percent = *percent;
    if (!active() || !m_injector->scroll(*m_area, request).ok) return InputResult::Failed;
    m_lastRequest = request;
    return InputResult::Sent;
}
} // namespace SnapTray
