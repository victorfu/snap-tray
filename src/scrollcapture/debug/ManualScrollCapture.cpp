#include "ManualScrollCapture.h"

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
#include <QFutureWatcher>
#include <QGuiApplication>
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
constexpr int kTimeoutMs = 1800;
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

ManualScrollCapture::ManualScrollCapture(PinWindowManager* pins, QObject* parent)
    : QObject(parent), m_pins(pins)
{
    m_timer.setInterval(kIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &ManualScrollCapture::poll);
}

ManualScrollCapture::~ManualScrollCapture()
{
    resetFrames();
    closeView();
}

QString ManualScrollCapture::status() const
{
    switch (m_phase) {
    case Idle: return "idle";
    case Selecting: return "selecting";
    case Ready: return "ready";
    case Arming: return "arming";
    case Capturing: return "capturing";
    case Checking: return "checking";
    case Preview: return "preview";
    case Failed: return "failed";
    }
    return {};
}

void ManualScrollCapture::setPhase(Phase phase, const QString& message)
{
    const bool wasActive = active();
    m_phase = phase;
    m_message = message;
    emit changed();
    if (active() != wasActive) emit activeChanged();
}

bool ManualScrollCapture::canFinish() const
{
    return m_phase == Capturing && !m_busy && !m_unsettled.isValid() && m_rows > m_previous.height();
}

QRect ManualScrollCapture::placeControls(const QRect& available, const QRect& region)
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

void ManualScrollCapture::closeView()
{
    if (!m_view) return;
    auto* view = m_view.data();
    m_view = nullptr;
    view->hide();
    view->deleteLater();
}

bool ManualScrollCapture::showView(QQuickView* view, const QString& file, const QRect& bounds)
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
    if (m_phase == Selecting || m_phase == Preview) {
        view->requestActivate();
    } else {
        // The source application keeps focus while the HUD is visible.
        HotkeyManager::registerSessionShortcut("Esc", view, [owner=QPointer<ManualScrollCapture>(this), view] {
            if (owner && owner->m_view == view) owner->cancel();
        });
    }
    return true;
}

void ManualScrollCapture::start(QScreen* screen)
{
    if (active() || !screen || QGuiApplication::platformName() != "cocoa") return;
    if (!PlatformFeatures::hasScreenRecordingPermission()) {
        QmlToast::screenToast().showToast(QmlToast::Level::Error, tr("長截圖"),
                                         tr("請在系統設定允許螢幕錄製，然後重新啟動 SnapTray。"));
        return;
    }
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_scale = screen->devicePixelRatio();
    setPhase(Selecting);
    showView(QmlOverlayManager::instance().createScreenOverlay(), "Select", m_screenRect);
}

void ManualScrollCapture::select(const QRect& local)
{
    if (m_phase != Selecting || !m_view || !m_screen) return;
    m_region = local.translated(m_view->position());
    if (local.width() < kMinSide || local.height() < kMinSide || !m_screenRect.contains(m_region)) {
        setPhase(Selecting, tr("選取範圍太小，請重新框選。"));
        return;
    }
    const auto dock = placeControls(m_screen->availableGeometry(), m_region);
    if (dock.isEmpty()) {
        setPhase(Selecting, tr("請在選取範圍的上方或下方留出工具列空間。"));
        return;
    }
    m_target = scrollTarget(m_region, m_view);
    if (!m_target.window) {
        setPhase(Selecting, tr("請框選單一、未被遮擋的應用程式視窗內部。"));
        return;
    }
    setPhase(Ready);
    auto* panel = QmlOverlayManager::instance().createToolPanelWindow();
    // A native shadow extends outside frameGeometry and can reach the
    // bottom row even when the entire control window is outside the crop.
    panel->setFlag(Qt::NoDropShadowWindowHint);
    showView(panel, "Controls", dock);
}

void ManualScrollCapture::resetFrames()
{
    m_timer.stop();
    m_attempt.cancel();
    m_stream.reset();
    m_busy = false;
    m_unsettled.invalidate();
    m_stable.invalidate();
    m_result = m_previous = m_candidate = m_thumb = {};
    m_rows = 0;
}

void ManualScrollCapture::cancel()
{
    if (!active() || m_delivering) return;
    resetFrames();
    closeView();
    setPhase(Idle);
}

void ManualScrollCapture::retry()
{
    if (m_phase != Failed && m_phase != Ready) return;
    const auto screen = m_screen;
    cancel();
    start(screen);
}

void ManualScrollCapture::fail(const QString& reason)
{
    resetFrames();
    setPhase(Failed, reason);
}

void ManualScrollCapture::begin()
{
    if (m_phase != Ready) return;
    m_attempt = m_session.start(kMaxSteps, 1, false);
    m_stream = std::make_shared<Stream>();
    setPhase(Arming);
    m_unsettled.start();
    m_timer.start();
}

QImage ManualScrollCapture::grab() const
{
    if (!m_screen || !m_view || !m_view->isVisible() || m_screen->geometry() != m_screenRect
        || m_screen->devicePixelRatio() != m_scale
        || m_view->frameGeometry().adjusted(-8, -8, 8, 8).intersects(m_region)
        || !m_target.matches(scrollTarget(m_region))) return {};
    auto image = snaptray::capture::captureScreenRegionSnapshot(m_screen, m_region);
    if (image.isNull() || image.devicePixelRatio() != m_scale
        || !m_target.matches(scrollTarget(m_region))) return {};
    image.setDevicePixelRatio(1);
    return image.convertToFormat(QImage::Format_ARGB32);
}

void ManualScrollCapture::poll()
{
    if (m_busy || (m_phase != Arming && m_phase != Capturing)) return;
    auto frame = grab();
    if (frame.isNull()) {
        fail(tr("視窗被遮擋、移動或無法讀取。"));
        return;
    }
    if (!m_unsettled.isValid() && frame == m_previous) return;
    if (!m_unsettled.isValid()) {
        m_unsettled.start();
        emit changed();
    }
    if (m_unsettled.elapsed() > kTimeoutMs) {
        fail(tr("畫面持續變動，請分段慢慢捲動。"));
        return;
    }
    if (frame != m_candidate) {
        m_candidate = frame;
        m_stable.start();
        return;
    }
    if (m_stable.elapsed() < kStableMs) return;
    m_candidate = {};
    m_unsettled.invalidate();
    if (m_phase == Arming) {
        m_previous = frame;
        m_rows = frame.height();
        m_thumb = extendThumbnail({}, frame, m_rows, m_rows);
        setPhase(Capturing);
    } else if (frame == m_previous) {
        emit changed();
    } else {
        acceptFrame(std::move(frame));
    }
}

QString ManualScrollCapture::append(ScrollContentStream& stream, const QImage& previous,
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
        return tr("無法確認向下位移，請縮小每次捲動距離。");
    shift = estimate.shift;
    const auto rows = frame.height() - shift;
    if (previous.copy(0, shift, frame.width(), rows) != frame.copy(0, 0, frame.width(), rows))
        return tr("接縫不符，請避開固定標題、側欄與捲軸。");
    // A second displacement with identical overlap is not evidence of
    // a unique scroll, even when the dominant vote was strong.
    for (int other = 1; other < frame.height() / 2; ++other) {
        if (other != shift && std::equal(oldRows.cbegin() + other, oldRows.cend(), newRows.cbegin()))
            return tr("重複內容無法確認位移。");
    }
    const auto error = stream.add({previous, frame, shift});
    return error.isEmpty() ? QString() : tr("無法安全拼接 (%1)").arg(error);
}

void ManualScrollCapture::acceptFrame(QImage frame)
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
        m_busy = false;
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

void ManualScrollCapture::finish()
{
    if (!canFinish()) return;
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
        m_result = result.image;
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

void ManualScrollCapture::deliverResult(const QString& text)
{
    m_delivering = false;
    m_message = text;
    emit changed();
    if (!m_view || !m_view->isVisible()) cancel();
}

void ManualScrollCapture::copy()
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

void ManualScrollCapture::save()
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

void ManualScrollCapture::pin()
{
    if (m_phase != Preview || m_delivering || !m_pins || !m_view || !m_view->screen()) return;
    const auto pixmap = QPixmap::fromImage(m_result);
    const auto placement = computeInitialPinWindowPlacement(pixmap, m_view->screen()->availableGeometry());
    if (m_pins->createPinWindow(pixmap, placement.position, true, placement.zoomLevel)) cancel();
    else deliverResult(tr("釘選失敗"));
}
} // namespace SnapTray
