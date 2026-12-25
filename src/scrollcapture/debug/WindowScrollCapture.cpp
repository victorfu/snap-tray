#include "WindowScrollCapture.h"

#include "PinWindowManager.h"
#include "PlatformFeatures.h"
#include "capture/ScreenSnapshot.h"
#include "hotkey/HotkeyManager.h"
#include "pinwindow/PinWindowPlacement.h"
#include "qml/QmlOverlayManager.h"
#include "region/RegionExportManager.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QCoreApplication>
#include <QCursor>
#include <QColorSpace>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPainter>
#include <QQuickView>
#include <QScreen>
#include <QSet>
#include <QtConcurrentRun>
#include <QtQml/qqml.h>

#include <algorithm>
#include <cstring>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
constexpr int kIntervalMs = 80;
constexpr int kStableMs = 150;
constexpr int kTimeoutMs = 2400;
constexpr int kAttachTimeoutMs = 4500;
constexpr int kNoMotionMs = 1400;
// A rejected step is judged once more. An unchanged frame first gets this
// long for a late repaint or position update.
constexpr int kRetryMs = 900;
constexpr int kActivateMs = 350;
constexpr int kMaxSteps = 128;
constexpr int kMargin = 14;

// Look only for a stationary, detailed top band. The moving body must
// independently pass the original exact, unambiguous join checks.
int fixedHeaderRows(const QImage& previous, const QImage& frame, bool upward)
{
    const auto a = computeRowHashes(upward ? frame.flipped(Qt::Vertical) : previous);
    const auto b = computeRowHashes(upward ? previous.flipped(Qt::Vertical) : frame);
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto motion = estimateVerticalShift(a, b, options);
    if (motion.status != ShiftEstimate::Status::Found || motion.shift <= 0
        || motion.shift >= frame.height() / 2) return 0;

    // Choose the smallest prefix that accounts for all shifted mismatches.
    // Identical white space at the start of an article stays in the body.
    int rows = frame.height() - motion.shift;
    while (rows && a[rows - 1 + motion.shift] == b[rows - 1]) --rows;
    if (!rows || rows >= frame.height() / 2) return 0;
    QSet<quint64> detail;
    for (int i = 0; i < rows; ++i) {
        if (a[i] != b[i]) return 0;
        detail.insert(a[i]);
    }
    return detail.size() >= options.minDistinctMatches ? rows : 0;
}

// Both the assembler and grab() use physical ARGB32 pixels. Copy in
// reading order once, including the invariant header from the last frame.
QImage assembleInReadingOrder(const QImage& body, const QImage& last, int header, bool upward)
{
    if (!header) return upward ? body.flipped(Qt::Vertical) : body;
    if (body.format() != QImage::Format_ARGB32 || last.format() != body.format()
        || body.width() != last.width() || header < 0 || header >= last.height()) return {};
    QImage image(body.width(), header + body.height(), body.format());
    if (image.isNull()) return {};
    image.setColorSpace(body.colorSpace());
    for (int y = 0; y < image.height(); ++y) {
        const auto& source = y < header ? last : body;
        const int row = y < header ? y : y - header;
        std::memcpy(image.scanLine(y), source.constScanLine(upward ? source.height() - 1 - row : row),
                    image.width() * sizeof(QRgb));
    }
    return image;
}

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
    if (active() || !screen) return;
    m_backend = WindowScrollBackend::create();
    if (!m_backend) return;
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_scale = screen->devicePixelRatio();
    const auto permissionError = m_backend->permissionError();
    setPhase(permissionError.isEmpty() ? Selecting : Permission, permissionError);
    showView(QmlOverlayManager::instance().createScreenOverlay(), "Select", m_screenRect);
}

void WindowScrollCapture::openPermissions()
{
    if (m_phase != Permission) return;
    auto backend = std::move(m_backend);
    cancel();
    backend->openPermissions();
}

QRect WindowScrollCapture::highlight() const
{
    if (!m_view || m_region.isEmpty()) return {};
    return m_region.translated(-m_view->position());
}

void WindowScrollCapture::hover(QPoint local)
{
    if (m_phase != Selecting || !m_view) return;
    m_target = m_backend->targetAt(QRect(m_view->position() + local, QSize(1, 1)), m_view);
    m_region = m_target.bounds.toAlignedRect().intersected(m_screenRect);
    setPhase(Selecting, m_target.window ? tr("Click to capture down · Shift+click to capture up")
                                         : tr("Move the pointer over an unobstructed window"));
}

void WindowScrollCapture::select(QPoint local, bool upward)
{
    if (m_phase != Selecting || !m_view || !m_screen) return;
    const auto shown = m_target;
    hover(local);
    if (!m_target.window || (shown.window && !shown.matches(m_target))) {
        setPhase(Selecting, tr("The window changed. Click again."));
        return;
    }
    m_upward = upward;
    const QPoint hit = m_view->position() + local;
    setPhase(Attaching);
    // Keep Cancel and Escape available while attaching to the source.
    const auto available = m_screen->availableGeometry();
    QRect pending(0, 0, 490, 64);
    pending.moveCenter(available.center());
    if (hit.y() > available.center().y()) pending.moveTop(available.top() + kMargin);
    else pending.moveBottom(available.bottom() - kMargin);
    auto* panel = QmlOverlayManager::instance().createToolPanelWindow();
    panel->setFlag(Qt::NoDropShadowWindowHint);
    if (!showView(panel, "Controls", pending)) return;
    if (!m_backend->activate(m_target, hit, m_screen)) {
        const auto error = m_backend->permissionError();
        fail(error.isEmpty() ? tr("Cannot activate the source window.") : error);
        return;
    }
    m_unsettled.start();
    m_timer.start();
}

void WindowScrollCapture::attach()
{
    if (!m_screen || m_screen->geometry() != m_screenRect || !m_backend || !m_view) {
        cancel();
        return;
    }
    if (m_unsettled.elapsed() > kAttachTimeoutMs) {
        fail(tr("No scrollable area found. Click the main text or chat."));
        return;
    }
    const auto attachment = m_backend->attach(m_view);
    if (attachment.status == WindowScrollBackend::Attachment::Pending) return;
    if (attachment.status != WindowScrollBackend::Attachment::Attached
        || attachment.crop.isEmpty() || !attachment.viewport.contains(attachment.crop)
        || !m_screenRect.contains(attachment.viewport)) {
        fail(tr("The area is too small, spans screens, or is obstructed."));
        return;
    }
    m_region = attachment.crop;
    const auto dock = placeControls(m_screen->availableGeometry(), attachment.viewport);
    if (dock.isEmpty()) {
        fail(tr("No room for the toolbar. Shrink the window and try again."));
        return;
    }
    m_view->setGeometry(dock);
    setPhase(Arming, m_backend->hasHoverSensitiveList()
        ? tr("Move the pointer off the list to avoid highlighting rows.") : QString{});
    m_attempt = m_session.start(kMaxSteps, 1, false);
    m_stream = std::make_shared<Stream>();
    m_unsettled.start();
}

void WindowScrollCapture::resetFrames()
{
    m_timer.stop();
    m_attempt.cancel();
    m_stream.reset();
    m_backend.reset();
    m_target = {};
    m_region = {};
    m_finishRequested = m_sent = false;
    m_busy = false;
    m_unsettled.invalidate();
    m_stable.invalidate();
    m_result = m_previous = m_candidate = m_rejected = m_thumb = {};
    m_notice.clear();
    m_rows = 0;
    m_headerRows = 0;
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

void WindowScrollCapture::discard(const QString& reason)
{
    resetFrames();
    setPhase(Failed, reason);
}

void WindowScrollCapture::fail(const QString& reason)
{
    // Joins that passed every check stay deliverable. Only the step that
    // failed is dropped, and the preview states why the capture stopped.
    if (m_phase == Capturing && m_rows > m_previous.height()) finalize(reason);
    else discard(reason);
}

void WindowScrollCapture::dispatch()
{
    if (m_finishRequested) {
        stopAtBoundary();
        return;
    }
    if (grab() != m_previous) {
        fail(tr("The source window or its contents changed."));
        return;
    }
    const auto position = m_backend->position();
    if (!position) {
        fail(tr("The source window or its contents changed."));
        return;
    }
    m_before = *position;
    if ((m_upward ? m_before.atTop : m_before.atBottom).value_or(false) || !m_session.remaining()) {
        stopAtBoundary();
        return;
    }
    m_inputClock.start();
    if (!m_backend->scroll(m_upward)) {
        fail(tr("Cannot scroll this area. Check system permissions."));
        return;
    }
    m_sent = true;
    m_unsettled.start();
    emit changed();
}

void WindowScrollCapture::stopAtBoundary()
{
    if (m_rows <= m_previous.height()) {
        fail(m_upward ? tr("No scrolling detected. Check for content above.")
                      : tr("No scrolling detected. At the bottom? Shift+click to capture up."));
        return;
    }
    finalize();
}

QImage WindowScrollCapture::grab() const
{
    if (!m_backend || !m_screen || !m_view || !m_view->isVisible()
        || m_screen->geometry() != m_screenRect || m_screen->devicePixelRatio() != m_scale
        || !m_backend->position()
        || m_view->frameGeometry().adjusted(-8, -8, 8, 8).intersects(m_region)
        || !m_target.matches(m_backend->targetAt(m_region))) return {};
    QImage image;
    const QRect pixels = m_backend->nativePixelCrop();
    if (pixels.isEmpty()) {
        image = snaptray::capture::captureScreenRegionSnapshot(m_screen, m_region);
    } else {
        const auto local = m_region.translated(-m_screenRect.topLeft());
        if (!QRectF(local).contains(QRectF(pixels.x() / m_scale, pixels.y() / m_scale,
                                          pixels.width() / m_scale, pixels.height() / m_scale))) return {};
        const auto full = snaptray::capture::captureScreenSnapshot(m_screen);
        if (!full.rect().contains(pixels) || full.devicePixelRatio() != m_scale) return {};
        image = full.copy(pixels).toImage();
    }
    if (image.isNull() || image.devicePixelRatio() != m_scale
        || !m_target.matches(m_backend->targetAt(m_region))) return {};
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
    if (m_phase == Arming && m_backend && m_backend->hasHoverSensitiveList()
        && m_region.contains(QCursor::pos())) {
        // Keep the original hit for every UIA check. Never warp the cursor.
        if (m_unsettled.elapsed() > kTimeoutMs)
            fail(tr("Pointer over list. Reselect and move it to the toolbar."));
        return;
    }
    if (m_phase == Capturing && !m_sent) {
        dispatch();
        return;
    }
    observe(grab());
}

void WindowScrollCapture::observe(QImage frame)
{
    if (frame.isNull()) {
        fail(tr("The window is obstructed, moved, or unreadable."));
        return;
    }
    if (m_unsettled.elapsed() > kTimeoutMs) {
        fail(tr("Content keeps changing. Cannot verify the overlap."));
        return;
    }
    if (frame != m_candidate) {
        m_candidate = frame;
        if (m_sent) m_firstStableMs = m_inputClock.elapsed();
        m_stable.start();
        return;
    }
    if (m_stable.elapsed() < kStableMs) return;
    if (m_sent && frame == m_previous && m_unsettled.elapsed() < kNoMotionMs) return;
    if (frame == m_rejected && m_unsettled.elapsed() < kRetryMs) return;
    m_candidate = {};
    m_unsettled.invalidate();
    if (m_phase == Arming) {
        m_previous = frame;
        m_rows = frame.height();
        m_thumb = extendThumbnail({}, frame, m_rows, m_rows);
        setPhase(Capturing);
    } else if (frame == m_previous) {
        const auto atRest = m_backend->position();
        if (!atRest || atRest->offset != m_before.offset || atRest->fraction != m_before.fraction
            || atRest->contentHeight != m_before.contentHeight) {
            fail(tr("Scroll position does not match the capture."));
            return;
        }
        // A stationary frame is a stopping condition only, never a
        // declaration that the entire document has been captured.
        stopAtBoundary();
    } else {
        m_confirmedMs = m_inputClock.elapsed();
        acceptFrame(std::move(frame));
    }
}

QString WindowScrollCapture::append(ScrollContentStream& stream, const QImage& previous,
                                    const QImage& frame, int& shift, int* headerRows, bool upward)
{
    if (previous.isNull() || previous.size() != frame.size()) return tr("The capture size changed.");
    if (headerRows && !stream.count()) *headerRows = fixedHeaderRows(previous, frame, upward);
    if (headerRows && *headerRows) {
        const int rows = *headerRows;
        const int height = frame.height() - rows;
        const QRect header(0, upward ? height : 0, frame.width(), rows);
        const QRect body(0, upward ? 0 : rows, frame.width(), height);
        const auto fixed = previous.copy(header);
        if (fixed.isNull() || fixed != frame.copy(header)) return tr("The fixed header changed.");
        return append(stream, previous.copy(body), frame.copy(body), shift);
    }
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto oldRows = computeRowHashes(previous);
    const auto newRows = computeRowHashes(frame);
    const auto estimate = estimateVerticalShift(oldRows, newRows, options);
    if (estimate.status != ShiftEstimate::Status::Found || estimate.shift <= 0
        || estimate.shift >= frame.height() / 2)
        return tr("Scrolling stopped. Cannot verify the scroll distance.");
    shift = estimate.shift;
    const auto rows = frame.height() - shift;
    const auto overlap = previous.copy(0, shift, frame.width(), rows);
    if (overlap.isNull() || overlap != frame.copy(0, 0, frame.width(), rows))
        return tr("Overlap mismatch. Check for fixed headers or moving content.");
    // A second displacement with identical overlap is not evidence of
    // a unique scroll, even when the dominant vote was strong.
    for (int other = 1; other < frame.height() / 2; ++other) {
        if (other != shift && std::equal(oldRows.cbegin() + other, oldRows.cend(), newRows.cbegin()))
            return tr("Repeated content prevents verifying the scroll distance.");
    }
    const auto error = stream.add({previous, frame, shift});
    return error.isEmpty() ? QString() : tr("Cannot stitch images reliably (%1)").arg(error);
}

void WindowScrollCapture::acceptFrame(QImage frame)
{
    const auto step = m_session.beginStep(m_attempt);
    if (!step) {
        fail(tr("Capture limit reached."));
        return;
    }
    m_busy = true;
    emit changed();
    struct Outcome { QString error; int shift; int headerRows; std::shared_ptr<Stream> stream; };
    auto* watcher = new QFutureWatcher<Outcome>(this);
    connect(watcher, &QFutureWatcher<Outcome>::finished, this, [this, watcher, step, frame] {
        watcher->deleteLater();
        if (!m_session.completeStep(*step)) return;
        m_busy = false;
        auto [error, shift, headerRows, stream] = watcher->result();
        const auto after = m_backend->position();
        if (!after) {
            fail(tr("Scrolling stopped because the source changed."));
            return;
        }
        const int direction = m_upward ? -1 : 1;
        if (error.isEmpty() && ((headerRows && !m_before.offset)
            || (m_before.offset && (!after->offset
                || std::abs((*after->offset - *m_before.offset) * m_scale - direction * shift) > 0.5))
            || (m_before.fraction && (!after->fraction || direction * (*after->fraction - *m_before.fraction) < 0))
            || (m_before.contentHeight && after->contentHeight != m_before.contentHeight)))
            error = tr("Scroll position does not match the capture.");
        if (!error.isEmpty()) {
            // A second rejection ends the capture. Until then every check
            // runs again from the last verified frame.
            if (!m_rejected.isNull()) {
                fail(error);
                return;
            }
            m_rejected = frame;
            m_unsettled.start();
            setPhase(Capturing, tr("Checking this step again…"));
            return;
        }
        m_sent = false;
        m_rejected = {};
        m_message.clear();
        m_stream = std::move(stream);
        m_headerRows = headerRows;
        m_rows += shift;
        m_thumb = extendThumbnail(m_thumb, frame, m_rows, shift);
        m_previous = frame;
        emit changed();
    });
    const bool checkHeader = m_backend->supportsFixedHeader() && m_before.offset.has_value();
    watcher->setFuture(QtConcurrent::run([verified=m_stream, previous=m_previous, frame, checkHeader,
                                         header=m_headerRows, upward=m_upward, rows=m_rows] {
        // Judge the step on a copy. The verified joins must survive a
        // rejected pixel or position check unchanged.
        auto stream = std::make_shared<Stream>(*verified);
        int shift = 0;
        int fixed = header;
        auto error = append(*stream, previous, frame, shift, checkHeader ? &fixed : nullptr, upward);
        if (error.isEmpty() && qint64(rows + shift) * frame.width() > kDefaultMaxScrollContentPixels)
            error = tr("Cannot stitch images reliably (%1)").arg("pixel_budget_exceeded");
        return Outcome{error, shift, fixed, std::move(stream)};
    }));
}

void WindowScrollCapture::finish()
{
    if (!canFinish()) return;
    m_finishRequested = true;
    emit changed();
    if (!m_sent && !m_busy) stopAtBoundary();
}

void WindowScrollCapture::finalize(const QString& reason)
{
    const auto unusable = tr("Final frame or overlap check failed. No image was created.");
    if (!m_session.beginFinalization(m_attempt)) {
        discard(reason.isEmpty() ? unusable : reason);
        return;
    }
    // An early stop already names why the source cannot be compared again.
    // Otherwise a view that moved on is reported, not discarded. Every
    // delivered row still comes from frames that passed every check.
    const bool early = !reason.isEmpty();
    bool moved = !early && grab() != m_previous;
    m_timer.stop();
    setPhase(Checking);
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this,
            [this, watcher, attempt=m_attempt, reason, early, moved, unusable]() mutable {
        watcher->deleteLater();
        if (attempt.cancelled()) return;
        auto image = watcher->result();
        // A removed display ends the capture but not the verified rows.
        if (!m_screen) m_screen = QGuiApplication::primaryScreen();
        if (image.isNull() || image.size() != QSize(m_previous.width(), m_rows) || !m_screen) {
            discard(unusable);
            return;
        }
        if (!early && !moved) moved = grab() != m_previous;
        if (!attempt.beginCommit() || !m_session.finish(attempt, true)) return;
        m_result = std::move(image);
        // Reading order: an upward capture grew from its top edge.
        if (early) {
            m_notice = (m_upward ? tr("Stopped early. The top edge is the last verified frame. %1")
                                 : tr("Stopped early. The bottom edge is the last verified frame. %1")).arg(reason);
        } else if (moved) {
            m_notice = m_upward ? tr("The view changed after the last verified frame. Check the top edge.")
                                : tr("The view changed after the last verified frame. Check the bottom edge.");
        }
        const bool clipped = m_backend->hasClippedDocument();
        m_backend.reset();
        m_result.setDevicePixelRatio(m_scale);
        m_stream.reset();
        m_previous = {};
        setPhase(Preview, clipped ? tr("One pixel row is hidden at the bottom of the browser. Check the segment edges.") : QString{});
        auto* view = QmlOverlayManager::instance().createUtilityWindow();
        view->setTitle(tr("Scrolling capture segment · SnapTray"));
        view->setMinimumSize({620, 420});
        const auto available = m_screen->availableGeometry();
        QRect bounds(QPoint(), QSize(950, 760).boundedTo(available.size()));
        bounds.moveCenter(available.center());
        showView(view, "Preview", bounds);
    });
    watcher->setFuture(QtConcurrent::run([stream=m_stream, attempt=m_attempt, last=m_previous,
                                         header=m_headerRows, rows=m_rows, upward=m_upward] {
        const auto result = stream->finish([&] { return attempt.cancelled(); });
        const auto endpoint = header ? last.copy(0, upward ? 0 : header, last.width(), last.height() - header)
                                     : last;
        if (!result.ok() || result.image.size() != QSize(last.width(), rows - header)
            || endpoint.isNull() || attempt.cancelled()
            || result.image.copy(0, rows - last.height(), endpoint.width(), endpoint.height()) != endpoint)
            return QImage{};
        return assembleInReadingOrder(result.image, last, header, upward);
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
            ? tr("Segment copied") : PlatformFeatures::clipboardErrorMessage(result));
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
        deliverResult(tr("Saved to %1").arg(path));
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
    else deliverResult(tr("Failed to pin segment"));
}
} // namespace SnapTray
