#include "AreaGrab.h"

#include "PlatformFeatures.h"
#include "hotkey/HotkeyManager.h"
#include "qml/QmlOverlayManager.h"

#include <QFutureWatcher>
#include <QQuickView>
#include <QScreen>
#include <QtConcurrentRun>

namespace SnapTray {
namespace {
constexpr int kManualMs = 50;
constexpr int kAutomaticMs = 150;
constexpr int kSettleMs = 240;
constexpr int kNoMovementChecks = 4;
constexpr int kMissNotice = 3;
constexpr int kLargeCapture = 25000;
constexpr int kToolbarWidth = 460;
constexpr int kToolbarHeight = 92;
constexpr int kGap = 10;

struct Update {
    AreaMosaic mosaic;
    AreaMosaic::Result result;
    qreal scale;
    QImage preview;
    QImage unmatched;
};

void dismiss(QPointer<QQuickView>& pointer)
{
    auto* view = pointer.data();
    pointer.clear();
    if (view) {
        view->hide();
        view->deleteLater();
    }
}
} // namespace

AreaGrab::AreaGrab(QScreen* screen, Factory factory, QObject* parent)
    : QObject(parent), m_screen(screen), m_bounds(screen->geometry()), m_factory(std::move(factory))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &AreaGrab::sample);
    connect(screen, &QObject::destroyed, this, &AreaGrab::cancelled);
    connect(screen, &QScreen::geometryChanged, this, &AreaGrab::cancelled);
}

AreaGrab::~AreaGrab()
{
    close();
}

void AreaGrab::close()
{
    m_closed = true;
    m_timer.stop();
    dismiss(m_panel);
    dismiss(m_overlay);
}

bool AreaGrab::show(QQuickView* view, const QString& name, QRect bounds)
{
    view->setScreen(m_screen);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(this))}});
    view->setSource(QUrl("qrc:/scroll/" + name + ".qml"));
    if (view->status() != QQuickView::Ready) {
        emit cancelled();
        return false;
    }
    view->setGeometry(bounds);
    connect(view, &QWindow::visibleChanged, this, [this, view](bool visible) {
        if (!visible && !m_closed && (view == m_overlay || view == m_panel)) emit cancelled();
    });
    view->show();
    QmlOverlayManager::preventWindowHideOnDeactivate(view);
    view->raise();
    return true;
}

void AreaGrab::open()
{
#ifdef Q_OS_MACOS
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (!m_closed) showPicker(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(&PlatformFeatures::hasScreenRecordingPermission));
#else
    showPicker(true);
#endif
}

void AreaGrab::showPicker(bool allowed)
{
    m_permission = !allowed;
    if (m_permission) m_hint = tr("Allow Screen Recording to capture a window.");
    m_overlay = QmlOverlayManager::instance().createScreenOverlay();
    if (show(m_overlay, "AreaSelect", m_bounds)) m_overlay->requestActivate();
}

void AreaGrab::settings()
{
#ifdef Q_OS_MACOS
    if (m_panel) PlatformFeatures::openAccessibilitySettings();
    else {
        emit cancelled();
        PlatformFeatures::openScreenRecordingSettings();
    }
#endif
}

void AreaGrab::updateHint(const QString& message)
{
    m_hint = message;
    emit changed();
}

void AreaGrab::begin(QRectF local)
{
    if (m_closed || m_permission || m_panel || !m_screen) return;
    const auto box = local.normalized().toAlignedRect();
    const auto region = box.translated(m_bounds.topLeft());
    if (!m_bounds.contains(region) || qMin(box.width(), box.height()) < AreaMosaic::minimumSide)
        return updateHint(tr("Select an area at least 100 × 100 inside one window."));
    auto source = m_factory(region, m_overlay);
    if (!source.grab) return updateHint(tr("Keep the selection inside one visible window."));
    m_box = box;
    m_source = std::move(source);
    dismiss(m_overlay);
    auto& manager = QmlOverlayManager::instance();
    m_overlay = manager.createToolPanelWindow();
    m_overlay->setFlag(Qt::WindowTransparentForInput);
    m_overlay->setFlag(Qt::NoDropShadowWindowHint);
    if (!show(m_overlay, "AreaFrame", m_bounds)) return;

    const auto available = m_screen->availableGeometry();
    QRect bar(0, 0, qMin(kToolbarWidth, available.width()), kToolbarHeight);
    bar.moveCenter(region.center());
    bar.moveLeft(qBound(available.left(), bar.left(), available.right() - bar.width() + 1));
    bar.moveTop(region.bottom() + kGap);
    if (bar.bottom() > available.bottom()) bar.moveBottom(region.top() - kGap);
    if (bar.top() < available.top()) bar.moveBottom(available.bottom());
    m_panel = manager.createToolPanelWindow();
    if (!show(m_panel, "AreaControls", bar)) return;
    HotkeyManager::registerSessionShortcut("Esc", m_panel, [self=QPointer<AreaGrab>(this)] {
        if (self && !self->m_closed) emit self->cancelled();
    });
    updateHint(tr("Preparing capture…"));
    m_timer.start(kSettleMs);
}

bool AreaGrab::valid() const
{
    return m_screen && m_screen->geometry() == m_bounds && m_source.valid && m_source.valid(m_overlay);
}

void AreaGrab::automatic(bool horizontal)
{
    if (m_closed || m_done || !length() || !m_source.pointer) return;
    if (m_mode != AreaMosaic::Detect) {
        m_mode = AreaMosaic::Detect;
        m_pendingWheel = false;
        return updateHint(tr("Scroll manually or choose Auto-Scroll."));
    }
    m_permission = !m_source.canScroll || !m_source.canScroll();
    if (m_permission) return updateHint(tr("Allow Accessibility for Auto-Scroll."));
    const auto requested = horizontal ? AreaMosaic::Right : AreaMosaic::Down;
    if (m_direction != AreaMosaic::Detect && m_direction != requested) return;
    m_mode = requested;
    m_still = 0;
    updateHint(tr("Move the pointer inside the selection to scroll."));
}

void AreaGrab::sample()
{
    if (m_closed || m_busy || !m_source.grab) return;
    if (!valid()) {
        m_partial = true;
        m_mode = AreaMosaic::Detect;
        m_pendingWheel = false;
        if (m_done) return deliver();
        updateHint(tr("Paused · Return to the selected window."));
        m_timer.start(kSettleMs);
        return;
    }
    m_busy = true;
    const auto mode = m_mode;
    const bool finalSample = m_done;
    auto* watcher = new QFutureWatcher<Update>(this);
    connect(watcher, &QFutureWatcher<Update>::finished, this, [this, watcher, finalSample, mode] {
        watcher->deleteLater();
        m_busy = false;
        if (m_closed) return;
        const auto update = watcher->result();
        if (!valid()) {
            m_partial = true;
            m_mode = AreaMosaic::Detect;
            m_pendingWheel = false;
            if (m_done) return deliver();
            m_timer.start(kSettleMs);
            return;
        }
        m_unmatched = update.unmatched;
        if (update.result == AreaMosaic::Limit || update.result == AreaMosaic::Lost) {
            m_partial = true;
            m_pendingWheel = false;
            m_mode = AreaMosaic::Detect;
            if (m_done) return deliver();
            if (update.result == AreaMosaic::Limit) {
                updateHint(tr("Image limit reached. Choose Done to keep this part."));
                return;
            }
            if (++m_misses >= kMissNotice)
                updateHint(length() ? tr("Scroll back to the last matching content to resume.")
                                    : tr("Could not read the window. Check screen recording access."));
            m_timer.start(kSettleMs);
            return;
        }

        const bool advanced = update.result != AreaMosaic::Still;
        const int previousLength = length();
        m_mosaic = update.mosaic;
        const bool recovered = m_partial;
        m_partial = false;
        m_misses = 0;
        if (advanced) {
            m_scale = update.scale;
            m_preview = update.preview;
            m_pendingWheel = false;
            m_still = 0;
        }
        if (update.result == AreaMosaic::Advanced)
            m_direction = m_mosaic.visibleAxis();
        if (mode != AreaMosaic::Detect && mode == m_mode) m_direction = mode;
        if (m_done) {
            if (finalSample) return deliver();
            return sample();
        }
        if (m_mode == AreaMosaic::Detect) {
            if (previousLength <= kLargeCapture && length() > kLargeCapture)
                m_hint = tr("Large capture. Choose Done to review the image.");
            else if (update.result == AreaMosaic::Advanced && m_mosaic.largeStep())
                m_hint = tr("Scroll more slowly to keep the images aligned.");
            else if (!m_permission && (advanced || recovered || m_hint.isEmpty()))
                m_hint = tr("Scroll down or right in the selection.");
            emit changed();
            m_timer.start(kManualMs);
            return;
        }
        const auto cursor = m_source.pointer();
        if (mode != m_mode || !m_box.translated(m_bounds.topLeft()).contains(cursor)
            || (m_panel && m_panel->geometry().contains(cursor))) {
            updateHint(tr("Paused · Move inside the selection to resume."));
        } else if (m_pendingWheel) {
            if (++m_still >= kNoMovementChecks) {
                m_mode = AreaMosaic::Detect;
                m_pendingWheel = false;
                updateHint(tr("No movement detected. Choose Done or scroll manually."));
            }
        } else {
            const bool horizontal = mode == AreaMosaic::Right;
            const int step = m_mosaic.step(horizontal ? m_box.width() : m_box.height());
            m_pendingWheel = m_source.wheel && m_source.wheel(m_overlay, cursor, horizontal, step);
            if (!m_pendingWheel) m_mode = AreaMosaic::Detect;
            updateHint(m_pendingWheel ? tr("Auto-Scroll · Move outside to pause.")
                                      : tr("Paused · Check the scroll target and permissions."));
        }
        m_timer.start(kAutomaticMs);
    });
    watcher->setFuture(QtConcurrent::run([source=m_source, mosaic=m_mosaic, mode,
                                          unmatched=m_unmatched]() mutable {
        const QImage frame = source.grab();
        if (frame.isNull() || frame == unmatched || (mode != AreaMosaic::Detect && !mosaic.choose(mode)))
            return Update{mosaic, AreaMosaic::Lost, 1, {}, frame};
        QPoint estimate;
        if (source.estimate && mosaic.length()) {
            const auto previous = mosaic.reference();
            if (previous.size() == frame.size() && previous != frame)
                estimate = source.estimate(previous, frame);
        }
        const auto result = mosaic.push(frame, estimate);
        const bool painted = result == AreaMosaic::Advanced || result == AreaMosaic::Seed;
        return Update{mosaic, result, frame.devicePixelRatio(), painted ? mosaic.thumbnail() : QImage(),
                      result == AreaMosaic::Lost ? frame : QImage()};
    }));
}

void AreaGrab::finish()
{
    if (m_closed || m_done || !length()) return;
    m_done = true;
    m_timer.stop();
    updateHint(tr("Finishing…"));
    if (!m_busy) sample();
}

void AreaGrab::deliver()
{
    m_busy = true;
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (m_closed) return;
        auto image = watcher->result();
        if (image.isNull()) {
            m_done = m_busy = false;
            return updateHint(tr("Could not create the image. Try Done again."));
        }
        image.setDevicePixelRatio(m_scale);
        emit ready(image, m_partial ? tr("Stopped at the last verified image.") : QString());
    });
    watcher->setFuture(QtConcurrent::run([mosaic=m_mosaic] { return mosaic.finish(); }));
}
} // namespace SnapTray
