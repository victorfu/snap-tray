#include "WindowScrollCapture.h"

#include "PinWindowManager.h"
#include "PlatformFeatures.h"
#include "capture/ScreenSnapshot.h"
#include "hotkey/HotkeyManager.h"
#include "pinwindow/PinWindowPlacement.h"
#include "qml/QmlOverlayManager.h"
#include "qml/QmlToast.h"
#include "region/RegionExportManager.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QCoreApplication>
#include <QCursor>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonArray>
#include <QPainter>
#include <QQuickView>
#include <QScreen>
#include <QtConcurrentRun>
#include <QtQml/qqml.h>

#include <algorithm>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
constexpr int kIntervalMs = 80;
constexpr int kStableMs = 150;
constexpr int kTimeoutMs = 2400;
constexpr int kAttachTimeoutMs = 4500;
constexpr int kNoMotionMs = 1400;
constexpr int kActivateMs = 350;
constexpr int kMaxStepPt = 128;
constexpr int kMaxSteps = 128;
constexpr int kMinSide = 96;
constexpr int kMargin = 14;

void registerScrollRaster()
{
    qmlRegisterType<ScrollRaster>("SnapTray.Scroll", 1, 0, "ScrollRaster");
}
Q_COREAPP_STARTUP_FUNCTION(registerScrollRaster)

QImage extendThumbnail(const QImage& previous, const QImage& frame, int rows, int added)
{
    // Only the thumbnail is rescaled. Assembly always retains original pixels.
    const QSize size = QSize(frame.width(), rows).scaled(144, 160, Qt::KeepAspectRatio)
        .expandedTo(QSize(1, 1));
    QImage thumb(size, QImage::Format_ARGB32);
    if (thumb.isNull()) return {};
    QPainter painter(&thumb);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const int tail = qMax(1, qRound(double(added) * size.height() / rows));
    if (!previous.isNull())
        painter.drawImage(QRect(0, 0, size.width(), size.height() - tail), previous, previous.rect());
    painter.drawImage(QRect(0, size.height() - tail, size.width(), tail), frame,
                      QRect(0, frame.height() - added, frame.width(), added));
    return thumb;
}
}

ScrollRaster::ScrollRaster()
{
    connect(this, &ScrollRaster::imageChanged, this, [this] { update(); });
    connect(this, &ScrollRaster::regionChanged, this, [this] { update(); });
}

void ScrollRaster::paint(QPainter* painter)
{
    if (m_image.isNull()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (!m_region.isEmpty()) {
        painter->drawImage(boundingRect(), m_image, m_region);
        return;
    }
    QRectF fitted(QPointF(), QSizeF(m_image.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio));
    fitted.moveCenter(boundingRect().center());
    painter->drawImage(fitted, m_image, m_image.rect());
}

WindowScrollCapture::WindowScrollCapture(PinWindowManager* pins, QObject* parent)
    : QObject(parent), m_pins(pins)
{
    m_timer.setInterval(kIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &WindowScrollCapture::poll);
}

WindowScrollCapture::~WindowScrollCapture()
{
    resetFrames();
    closeView();
}

QString WindowScrollCapture::status() const
{
    switch (m_phase) {
    case Idle: return "idle";
    case Selecting: return "selecting";
    case Attaching: return "attaching";
    case Permission: return "permission";
    case Arming: return "arming";
    case Capturing: return "capturing";
    case Checking: return "checking";
    case Preview: return "preview";
    case Failed: return "failed";
    }
    return {};
}

void WindowScrollCapture::setPhase(Phase phase, const QString& message)
{
    const bool wasActive = active();
    m_phase = phase;
    m_message = message;
    emit changed();
    if (active() != wasActive) emit activeChanged();
}

bool WindowScrollCapture::canFinish() const
{
    return m_phase == Capturing && m_rows > m_previous.height() && !m_finishRequested;
}

QRect WindowScrollCapture::placeControls(const QRect& available, const QRect& region)
{
    // A maximized browser may only leave its title bar above the selection.
    for (const QSize& size : {QSize(490, 100), QSize(490, 64)}) {
        if (available.width() < size.width() || available.height() < size.height()) continue;
        const int x = qBound(available.left(), region.center().x() - size.width() / 2,
                             available.right() - size.width() + 1);
        const int y = qBound(available.top(), region.center().y() - size.height() / 2,
                             available.bottom() - size.height() + 1);
        const QPoint positions[] = {
            {x, region.bottom() + kMargin}, {x, region.top() - size.height() - kMargin},
            {region.right() + kMargin, y}, {region.left() - size.width() - kMargin, y}
        };
        for (const auto& pos : positions)
            if (available.contains(QRect(pos, size))) return QRect(pos, size);
    }
    return {};
}

void WindowScrollCapture::closeView()
{
    if (!m_view) return;
    auto* view = m_view.data();
    m_view = nullptr;
    view->hide();
    view->deleteLater();
}

bool WindowScrollCapture::showView(QQuickView* view, const QString& file, const QRect& bounds)
{
    closeView();
    m_view = view;
    view->setScreen(m_screen);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(this))}});
    view->setSource(QUrl("qrc:/scroll/" + file + ".qml"));
    if (view->status() != QQuickView::Ready) {
        cancel();
        return false;
    }
    view->setGeometry(bounds);
    connect(view, &QWindow::visibleChanged, this, [this, view](bool visible) {
        if (!visible && m_view == view && !m_delivering) cancel();
    });
    view->show();
    QmlOverlayManager::preventWindowHideOnDeactivate(view);
    view->raise();
    if (m_phase == Selecting || m_phase == Permission || m_phase == Preview) {
        view->requestActivate();
    } else {
        // The source application keeps focus while the HUD is visible.
        HotkeyManager::registerSessionShortcut("Esc", view, [owner=QPointer<WindowScrollCapture>(this), view] {
            if (owner && owner->m_view == view) owner->cancel();
        });
    }
    return true;
}

void WindowScrollCapture::start(QScreen* screen)
{
    if (active() || !screen || QGuiApplication::platformName() != "cocoa") return;
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_scale = screen->devicePixelRatio();
    if (!PlatformFeatures::hasScreenRecordingPermission() || !PlatformFeatures::hasAccessibilityPermission()) {
        setPhase(Permission, !PlatformFeatures::hasAccessibilityPermission()
            ? tr("請允許輔助使用以辨識視窗並自動捲動。") : tr("請允許螢幕錄製以讀取畫面。"));
    } else {
        m_locator = ScrollAreaLocator::create();
        m_injector = ScrollInjector::create();
        setPhase(Selecting);
    }
    showView(QmlOverlayManager::instance().createScreenOverlay(), "Select", m_screenRect);
}

void WindowScrollCapture::openPermissions()
{
    if (m_phase != Permission) return;
    cancel();
    if (!PlatformFeatures::hasAccessibilityPermission()) PlatformFeatures::openAccessibilitySettings();
    else PlatformFeatures::openScreenRecordingSettings();
}

QRect WindowScrollCapture::highlight() const
{
    if (!m_view || m_region.isEmpty()) return {};
    return m_region.translated(-m_view->position());
}

QRect WindowScrollCapture::captureBounds(const QRect& viewport, const QRect& window)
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

int WindowScrollCapture::stepSize(int height)
{
    return qBound(1, height / 4, kMaxStepPt);
}

void WindowScrollCapture::hover(QPoint local)
{
    if (m_phase != Selecting || !m_view) return;
    m_target = scrollTarget(QRect(m_view->position() + local, QSize(1, 1)), m_view);
    m_region = m_target.bounds.toAlignedRect().intersected(m_screenRect);
    setPhase(Selecting, m_target.window ? tr("點一下往下擷取 · Shift + 點一下往上擷取")
                                         : tr("請移到未被遮擋的應用程式視窗"));
}

void WindowScrollCapture::select(QPoint local, bool upward)
{
    if (m_phase != Selecting || !m_view || !m_screen) return;
    const auto shown = m_target;
    hover(local);
    if (!m_target.window || (shown.window && !shown.matches(m_target))) {
        setPhase(Selecting, tr("視窗已變動，請重新點選。"));
        return;
    }
    m_upward = upward;
    m_hit = m_view->position() + local;
    setPhase(Attaching);
    // Keep Cancel and Escape available during Chromium's AX warm-up.
    const auto available = m_screen->availableGeometry();
    QRect pending(0, 0, 490, 64);
    pending.moveCenter(available.center());
    if (m_hit.y() > available.center().y()) pending.moveTop(available.top() + kMargin);
    else pending.moveBottom(available.bottom() - kMargin);
    auto* panel = QmlOverlayManager::instance().createToolPanelWindow();
    panel->setFlag(Qt::NoDropShadowWindowHint);
    if (!showView(panel, "Controls", pending)) return;
    if (!activateScrollTarget(m_target.pid)) {
        fail(tr("無法啟用來源視窗。"));
        return;
    }
    m_unsettled.start();
    m_timer.start();
}

void WindowScrollCapture::attach()
{
    if (!m_screen || m_screen->geometry() != m_screenRect || !m_locator || !m_injector) {
        cancel();
        return;
    }
    // Chrome can return an empty outer scroll area while the selector
    // has focus. Warm its AX tree only after the user chooses this window.
    if (m_unsettled.elapsed() > kAttachTimeoutMs) {
        fail(tr("無法辨識捲動區域，請點選正文或對話內容。"));
        return;
    }
    if (!scrollTargetActive(m_target.pid) || !m_target.matches(scrollTarget(QRect(m_hit, QSize(1, 1)))))
        return;
    LocateOptions options;
    options.retainDocument = true;
    auto hit = m_locator->locateAt(m_hit, options);
    if (!hit.area || hit.processId != m_target.pid) return;
    const auto snapshot = hit.area->snapshot();
    if (snapshot.diagnostics.value("bundleIdentifier") == "com.google.Chrome"
        && !snapshot.diagnostics.value("rolePath").toArray().contains("AXWebArea")
        && snapshot.diagnostics.value("contentsRole") != "AXWebArea") {
        if (!m_requestedTree) {
            m_requestedTree = true;
            m_locator->requestFullAccessibilityTree(m_target.pid, AccessibilityBoost::EnhancedUserInterface);
        }
        return;
    }
    // Keep Chrome link previews away from the measured content. Do not
    // take the pointer back if the user moved it during attachment.
    if (!m_parked && (QCursor::pos() - m_hit).manhattanLength() <= 2) {
        const QPoint margin(snapshot.bounds.left() + 5, m_hit.y());
        if (snapshot.bounds.contains(margin) && m_target.matches(scrollTarget(QRect(margin, QSize(1, 1)), m_view))) {
            QCursor::setPos(margin);
            m_parked = margin;
            return;
        }
    }
    const auto crop = captureBounds(snapshot.bounds, m_target.bounds.toAlignedRect());
    if (crop.isEmpty() || !m_screenRect.contains(snapshot.bounds)
        || !snapshot.bounds.contains(m_hit) || snapshot.processId != m_target.pid) {
        qDebug() << "Scroll capture: unavailable viewport" << snapshot.bounds << m_target.bounds
                 << m_hit << snapshot.role;
        fail(tr("捲動區域太小、跨螢幕或被遮擋。"));
        return;
    }
    // A transient pop-up must actually disappear before we can start.
    if (!m_target.matches(scrollTarget(snapshot.bounds, m_view))) return;
    m_viewport = snapshot.bounds;
    m_region = crop;
    m_area = std::move(hit.area);
    const auto dock = placeControls(m_screen->availableGeometry(), m_viewport);
    if (dock.isEmpty()) {
        fail(tr("工具列空間不足，請縮小來源視窗再選取。"));
        return;
    }
    m_view->setGeometry(dock);
    setPhase(Arming);
    m_attempt = m_session.start(kMaxSteps, 1, false);
    m_stream = std::make_shared<Stream>();
    m_unsettled.start();
}

void WindowScrollCapture::restorePointer()
{
    if (m_parked && QCursor::pos() == *m_parked && m_screen && m_screen->geometry() == m_screenRect)
        QCursor::setPos(m_hit);
    m_parked.reset();
}

void WindowScrollCapture::resetFrames()
{
    restorePointer();
    m_timer.stop();
    m_attempt.cancel();
    m_stream.reset();
    m_area.reset();
    m_locator.reset();
    m_injector.reset();
    m_target = {};
    m_region = m_viewport = {};
    m_requestedTree = m_finishRequested = m_sent = false;
    m_busy = false;
    m_unsettled.invalidate();
    m_stable.invalidate();
    m_result = m_previous = m_candidate = m_thumb = {};
    m_rows = 0;
}

void WindowScrollCapture::cancel()
{
    if (!active() || m_delivering) return;
    resetFrames();
    closeView();
    setPhase(Idle);
}

void WindowScrollCapture::retry()
{
    if (m_phase != Failed) return;
    const auto screen = m_screen;
    cancel();
    start(screen);
}

void WindowScrollCapture::fail(const QString& reason)
{
    resetFrames();
    setPhase(Failed, reason);
}

bool WindowScrollCapture::validArea() const
{
    if (!m_area || !scrollTargetActive(m_target.pid)) {
        qDebug() << "Scroll capture: inactive source";
        return false;
    }
    const auto area = m_area->snapshot();
    if (area.bounds != m_viewport || area.processId != m_target.pid
        || area.diagnostics.value("documentChanged").toBool()) {
        qDebug() << "Scroll capture: stale document or AX frame" << area.bounds << m_viewport;
        return false;
    }
    return true;
}

void WindowScrollCapture::dispatch()
{
    if (m_finishRequested) {
        stopAtBoundary();
        return;
    }
    if (!validArea() || grab() != m_previous) {
        fail(tr("來源視窗或內容已改變。"));
        return;
    }
    m_before = m_area->snapshot().position;
    if ((m_upward ? m_before.atTop : m_before.atBottom).value_or(false) || !m_session.remaining()) {
        stopAtBoundary();
        return;
    }
    ScrollRequest request;
    request.method = ScrollMethod::WheelPixelsContinuous;
    request.amount = (m_upward ? -1 : 1) * stepSize(m_region.height());
    request.targetPoint = m_hit;
    const auto result = m_injector->scroll(*m_area, request);
    if (!result.ok) {
        fail(tr("無法向選定區域送出捲動，請確認輔助使用權限。"));
        return;
    }
    m_sent = true;
    m_unsettled.start();
    emit changed();
}

void WindowScrollCapture::stopAtBoundary()
{
    if (m_rows <= m_previous.height()) {
        fail(m_upward ? tr("畫面沒有捲動，請確認上方仍有內容。")
                      : tr("畫面沒有捲動。如已在底端，請用 Shift + 點選往上擷取。"));
        return;
    }
    finalize();
}

QImage WindowScrollCapture::grab() const
{
    if (!validArea() || !m_screen || !m_view || !m_view->isVisible() || m_screen->geometry() != m_screenRect
        || m_screen->devicePixelRatio() != m_scale
        || m_view->frameGeometry().adjusted(-8, -8, 8, 8).intersects(m_region)
        || !m_target.matches(scrollTarget(m_region))) return {};
    auto image = snaptray::capture::captureScreenRegionSnapshot(m_screen, m_region);
    if (image.isNull() || image.devicePixelRatio() != m_scale
        || !m_target.matches(scrollTarget(m_region))) return {};
    image.setDevicePixelRatio(1);
    // Normalise the direction for the downward-only exact assembler.
    // Flip back only after checking the last live frame.
    image = image.convertToFormat(QImage::Format_ARGB32);
    return m_upward ? image.flipped(Qt::Vertical) : image;
}

void WindowScrollCapture::poll()
{
    if (m_phase == Attaching) {
        attach();
        return;
    }
    if (m_busy || (m_phase != Arming && m_phase != Capturing)) return;
    if (m_phase == Arming && m_unsettled.elapsed() < kActivateMs) return;
    if (m_phase == Capturing && !m_sent) {
        dispatch();
        return;
    }
    auto frame = grab();
    if (frame.isNull()) {
        fail(tr("視窗被遮擋、移動或無法讀取。"));
        return;
    }
    if (m_unsettled.elapsed() > kTimeoutMs) {
        fail(tr("畫面持續變動，無法確認接縫。"));
        return;
    }
    if (frame != m_candidate) {
        m_candidate = frame;
        m_stable.start();
        return;
    }
    if (m_stable.elapsed() < kStableMs) return;
    if (m_sent && frame == m_previous && m_unsettled.elapsed() < kNoMotionMs) return;
    m_candidate = {};
    m_unsettled.invalidate();
    if (m_phase == Arming) {
        m_previous = frame;
        m_rows = frame.height();
        m_thumb = extendThumbnail({}, frame, m_rows, m_rows);
        setPhase(Capturing);
    } else if (frame == m_previous) {
        const auto atRest = m_area->snapshot().position;
        if (atRest.offset != m_before.offset || atRest.fraction != m_before.fraction
            || atRest.contentHeight != m_before.contentHeight) {
            fail(tr("捲動位置與畫面不符。"));
            return;
        }
        // A stationary frame is a stopping condition only, never a
        // declaration that the entire document has been captured.
        stopAtBoundary();
    } else {
        acceptFrame(std::move(frame));
    }
}

QString WindowScrollCapture::append(ScrollContentStream& stream, const QImage& previous,
                                    const QImage& frame, int& shift)
{
    if (previous.isNull() || previous.size() != frame.size()) return tr("畫面尺寸改變。");
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto oldRows = computeRowHashes(previous);
    const auto newRows = computeRowHashes(frame);
    const auto estimate = estimateVerticalShift(oldRows, newRows, options);
    if (estimate.status != ShiftEstimate::Status::Found || estimate.shift <= 0
        || estimate.shift >= frame.height() / 2)
        return tr("無法核對捲動位移，已停止捲動。");
    shift = estimate.shift;
    const auto rows = frame.height() - shift;
    if (previous.copy(0, shift, frame.width(), rows) != frame.copy(0, 0, frame.width(), rows))
        return tr("接縫不符，請檢查固定標題或動態內容。");
    // A second displacement with identical overlap is not evidence of
    // a unique scroll, even when the dominant vote was strong.
    for (int other = 1; other < frame.height() / 2; ++other) {
        if (other != shift && std::equal(oldRows.cbegin() + other, oldRows.cend(), newRows.cbegin()))
            return tr("重複內容無法確認位移。");
    }
    const auto error = stream.add({previous, frame, shift});
    return error.isEmpty() ? QString() : tr("無法安全拼接 (%1)").arg(error);
}

void WindowScrollCapture::acceptFrame(QImage frame)
{
    const auto step = m_session.beginStep(m_attempt);
    if (!step) {
        fail(tr("已達擷取次數上限。"));
        return;
    }
    m_busy = true;
    emit changed();
    using Outcome = QPair<QString, int>;
    auto* watcher = new QFutureWatcher<Outcome>(this);
    connect(watcher, &QFutureWatcher<Outcome>::finished, this, [this, watcher, step, frame] {
        watcher->deleteLater();
        if (!m_session.completeStep(*step)) return;
        const auto [error, shift] = watcher->result();
        if (!error.isEmpty()) {
            fail(error);
            return;
        }
        if (!validArea()) {
            fail(tr("來源已改變，已停止捲動。"));
            return;
        }
        const auto after = m_area->snapshot().position;
        const int direction = m_upward ? -1 : 1;
        if ((m_before.offset && (!after.offset
                || std::abs((*after.offset - *m_before.offset) * m_scale - direction * shift) > 0.5))
            || (m_before.fraction && (!after.fraction || direction * (*after.fraction - *m_before.fraction) < 0))
            || (m_before.contentHeight && after.contentHeight != m_before.contentHeight)) {
            fail(tr("捲動位置與畫面不符。"));
            return;
        }
        m_busy = false;
        m_sent = false;
        m_rows += shift;
        m_thumb = extendThumbnail(m_thumb, frame, m_rows, shift);
        m_previous = frame;
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run([stream=m_stream, previous=m_previous, frame] {
        int shift = 0;
        const auto error = append(*stream, previous, frame, shift);
        return Outcome(error, shift);
    }));
}

void WindowScrollCapture::finish()
{
    if (!canFinish()) return;
    m_finishRequested = true;
    emit changed();
    if (!m_sent && !m_busy) stopAtBoundary();
}

void WindowScrollCapture::finalize()
{
    if (grab() != m_previous || !m_session.beginFinalization(m_attempt)) {
        fail(tr("最後畫面已變動，未產生長圖。"));
        return;
    }
    m_timer.stop();
    setPhase(Checking);
    auto* watcher = new QFutureWatcher<ScrollContentResult>(this);
    connect(watcher, &QFutureWatcher<ScrollContentResult>::finished, this, [this, watcher, attempt=m_attempt] {
        watcher->deleteLater();
        if (attempt.cancelled()) return;
        const auto result = watcher->result();
        if (!result.ok() || result.image.size() != QSize(m_previous.width(), m_rows)
            || result.image.copy(0, m_rows - m_previous.height(), m_previous.width(), m_previous.height()) != m_previous
            || grab() != m_previous) {
            fail(tr("末幀或拼接核對失敗，未產生長圖。"));
            return;
        }
        if (!attempt.beginCommit() || !m_session.finish(attempt, true)) return;
        m_result = m_upward ? result.image.flipped(Qt::Vertical) : result.image;
        restorePointer();
        m_area.reset();
        m_locator.reset();
        m_injector.reset();
        m_result.setDevicePixelRatio(m_scale);
        m_stream.reset();
        m_previous = {};
        setPhase(Preview);
        auto* view = QmlOverlayManager::instance().createUtilityWindow();
        view->setTitle(tr("長截圖片段 · SnapTray"));
        view->setMinimumSize({620, 420});
        const auto available = m_screen->availableGeometry();
        QRect bounds(QPoint(), QSize(950, 760).boundedTo(available.size()));
        bounds.moveCenter(available.center());
        showView(view, "Preview", bounds);
    });
    watcher->setFuture(QtConcurrent::run([stream=m_stream, attempt=m_attempt] {
        return stream->finish([&] { return attempt.cancelled(); });
    }));
}

void WindowScrollCapture::deliverResult(const QString& text)
{
    m_delivering = false;
    m_message = text;
    emit changed();
    if (!m_view || !m_view->isVisible()) cancel();
}

void WindowScrollCapture::copy()
{
    if (m_phase != Preview || m_delivering) return;
    m_delivering = true;
    emit changed();
    const auto request = PlatformFeatures::reserveClipboardRequest();
    PlatformFeatures::instance().copyImageToClipboardForGuiAsync(m_result, this, [this](auto result) {
        deliverResult(result == PlatformFeatures::ClipboardCopyResult::Success
            ? tr("已複製片段") : PlatformFeatures::clipboardErrorMessage(result));
    }, request);
}

void WindowScrollCapture::save()
{
    if (m_phase != Preview || m_delivering) return;
    m_delivering = true;
    emit changed();
    auto* exporter = new RegionExportManager(this);
    exporter->setSourceScreen(m_screen);
    exporter->setDevicePixelRatio(m_scale);
    const auto request = exporter->createSaveRequest(QRect(QPoint(), m_result.deviceIndependentSize().toSize()));
    if (!request.isValid()) {
        exporter->deleteLater();
        deliverResult(request.cancelled ? QString() : request.error);
        return;
    }
    connect(exporter, &RegionExportManager::saveCompleted, this,
            [this, exporter](const QPixmap&, const QImage&, const QString& path) {
        exporter->deleteLater();
        deliverResult(tr("已儲存至 %1").arg(path));
    });
    connect(exporter, &RegionExportManager::saveFailed, this,
            [this, exporter](const QString&, const QString& detail) {
        exporter->deleteLater();
        deliverResult(detail);
    });
    exporter->savePreparedExportAsync({QPixmap::fromImage(m_result), m_result}, request);
}

void WindowScrollCapture::pin()
{
    if (m_phase != Preview || m_delivering || !m_pins || !m_view || !m_view->screen()) return;
    const auto pixmap = QPixmap::fromImage(m_result);
    const auto placement = computeInitialPinWindowPlacement(pixmap, m_view->screen()->availableGeometry());
    if (m_pins->createPinWindow(pixmap, placement.position, true, placement.zoomLevel)) cancel();
    else deliverResult(tr("釘選失敗"));
}
} // namespace SnapTray
