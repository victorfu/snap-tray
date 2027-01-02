#include "AreaGrab.h"

#include "PlatformFeatures.h"
#include "hotkey/HotkeyManager.h"
#include "qml/QmlOverlayManager.h"

#include <QFutureWatcher>
#include <QPainter>
#include <QtQml/qqml.h>
#include <QQuickView>
#include <QScreen>
#include <QtConcurrentRun>

namespace SnapTray {
namespace {
constexpr int kManualMs = 50;
constexpr int kAutomaticMs = 150;
constexpr int kSettleMs = 240;
constexpr int kWheelDivisor = 8;
constexpr int kMissNotice = 15;
constexpr int kLargeCapture = 25000;
constexpr int kWarningMs = 3000;
constexpr int kSlowMs = 2000;
constexpr int kToolbarWidth = 510;
constexpr int kToolbarHeight = 92;
constexpr int kGap = 10;

void registerAreaPreview()
{
    qmlRegisterType<AreaPreview>("SnapTray.Scroll", 1, 0, "AreaPreview");
}
Q_COREAPP_STARTUP_FUNCTION(registerAreaPreview)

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

AreaPreview::AreaPreview()
{
    connect(this, &AreaPreview::imageChanged, this, [this] { update(); });
}

void AreaPreview::paint(QPainter* painter)
{
    if (m_image.isNull()) return;
    QRectF fitted(QPointF(), QSizeF(m_image.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio));
    fitted.moveCenter(boundingRect().center());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(fitted, m_image, m_image.rect());
}

AreaGrab::AreaGrab(QScreen* screen, Factory factory, QObject* parent)
    : QObject(parent), m_screen(screen), m_bounds(screen->geometry()), m_factory(std::move(factory))
{
    m_notice.setSingleShot(true);
    connect(&m_notice, &QTimer::timeout, this, [this] {
        if (!m_closed && !m_done) updateHint({});
    });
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
    m_notice.stop();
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
    m_notice.stop();
    m_hint = message;
    emit changed();
}

void AreaGrab::begin(QRectF local, bool classic, bool autoDown)
{
    if (m_closed || m_permission || m_panel || !m_screen) return;
    const auto box = local.normalized().toAlignedRect();
    const auto region = box.translated(m_bounds.topLeft());
    if (!m_bounds.contains(region) || qMin(box.width(), box.height()) < AreaMosaic::minimumSide)
        return updateHint(tr("Select an area at least 100 × 100 inside one window."));
    auto source = m_factory(region, m_overlay);
    if (!source.grab) return updateHint(tr("Keep the selection inside one visible window."));
    m_classic = classic && !autoDown;
    m_startAutomatic = autoDown;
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
        updateHint(tr("Scroll manually or choose Auto-Scroll."));
    } else {
        if (m_mosaic.moved()) return;
        m_permission = !m_source.canScroll || !m_source.canScroll();
        if (m_permission) return updateHint(tr("Allow Accessibility for Auto-Scroll."));
        m_newSeed = true;
        m_mode = horizontal ? AreaMosaic::Right : AreaMosaic::Down;
        updateHint(tr("Move the pointer inside the selection to scroll."));
    }
    if (!m_busy) m_timer.start(kManualMs);
}

bool AreaGrab::inside() const
{
    const QPoint cursor = m_source.pointer();
    return m_box.translated(m_bounds.topLeft()).contains(cursor)
        && (!m_panel || !m_panel->geometry().contains(cursor));
}

void AreaGrab::sample()
{
    if (m_closed || m_busy || m_done || !m_source.grab) return;
    const auto mode = m_mode;
    const bool automatic = mode != AreaMosaic::Detect;
    if (!valid()) {
        m_partial = true;
        m_mode = AreaMosaic::Detect;
        updateHint(tr("Paused · Return to the selected window."));
        m_timer.start(kSettleMs);
        return;
    }
    if (automatic && !inside()) {
        updateHint(tr("Paused · Move inside the selection to resume."));
        m_timer.start(kManualMs);
        return;
    }
    m_busy = true;
    auto* shot = new QFutureWatcher<QImage>(this);
    connect(shot, &QFutureWatcher<QImage>::finished, this, [this, shot, mode, automatic] {
        shot->deleteLater();
        m_busy = false;
        if (m_closed || m_done) return;
        if (mode != m_mode || !valid()) {
            m_timer.start(kManualMs);
            return;
        }
        const auto image = shot->result();
        if (image.isNull()) {
            m_partial = true;
            if (++m_unreadable == kMissNotice) updateHint(tr("Could not read the window. Check screen recording access."));
            m_timer.start(kSettleMs);
            return;
        }
        m_unreadable = 0;
        auto mosaic = m_mosaic;
        if (automatic) {
            if (!inside()) {
                m_timer.start(kManualMs);
                return;
            }
            // Automatic capture has a new full seed and a single known axis.
            if (m_newSeed) {
                mosaic = {};
                mosaic.choose(mode);
                m_newSeed = false;
            }
            const bool horizontal = mode == AreaMosaic::Right;
            const int extent = horizontal ? m_box.width() : m_box.height();
            const int step = AreaMosaic::workingLength(extent, mode) / kWheelDivisor;
            if (!m_source.wheel || !m_source.wheel(m_overlay, m_source.pointer(), horizontal, step)) {
                m_mode = AreaMosaic::Detect;
                updateHint(tr("Paused · Check the scroll target and permissions."));
                m_timer.start(kSettleMs);
                return;
            }
        }

        // Snapshot first, then post the wheel event, then compare the pre-event frame.
        // Only one calculation owns this generation. Done never samples a new frame.
        struct Update { AreaMosaic mosaic; AreaMosaic::Result result; QImage preview; };
        auto* watcher = new QFutureWatcher<Update>(this);
        m_busy = true;
        connect(watcher, &QFutureWatcher<Update>::finished, this, [this, watcher, mode] {
            watcher->deleteLater();
            m_busy = false;
            if (m_closed || m_done) return;
            if (mode != m_mode) {
                m_timer.start(kManualMs);
                return;
            }
            const auto update = watcher->result();
            accept(update.mosaic, update.result, update.preview);
        });
        const auto estimate = m_classic && !automatic ? AreaMosaic::Estimate{} : m_source.estimate;
        watcher->setFuture(QtConcurrent::run([mosaic, image, estimate, automatic]() mutable {
            const auto before = mosaic.finish().cacheKey();
            const auto result = mosaic.push(image, estimate, automatic);
            const auto preview = before == mosaic.finish().cacheKey() ? QImage{} : mosaic.thumbnail();
            return Update{std::move(mosaic), result, preview};
        }));
    });
    shot->setFuture(QtConcurrent::run(m_source.grab));
}

void AreaGrab::accept(AreaMosaic mosaic, AreaMosaic::Result result, QImage preview)
{
    if (result == AreaMosaic::Limit) {
        m_partial = true;
        m_mode = AreaMosaic::Detect;
        updateHint(tr("Image limit reached. Choose Done to keep this part."));
        return;
    }
    const int previous = length();
    const bool recovery = m_partial;
    m_mosaic = std::move(mosaic);
    if (!preview.isNull()) m_preview = std::move(preview);
    if (m_startAutomatic && result == AreaMosaic::Seed) {
        m_startAutomatic = false;
        automatic(false);
        return;
    }
    const bool automatic = m_mode != AreaMosaic::Detect;
    m_partial = result == AreaMosaic::Lost;
    if (automatic) {
        m_hint = tr("Auto-Scroll · Move outside to pause.");
    } else if (m_partial) {
        if (m_mosaic.misses() && !(m_mosaic.misses() % kMissNotice)) {
            m_hint = tr("Scroll back to the last matching content to resume.");
            m_notice.start(kWarningMs);
        }
    } else if (previous <= kLargeCapture && length() > kLargeCapture) {
        m_hint = tr("Large capture. Choose Done to review the image.");
    } else if (result == AreaMosaic::Advanced && m_mosaic.largeStep()) {
        m_hint = tr("Scroll more slowly to keep the images aligned.");
        m_notice.start(kSlowMs);
    } else if (!m_permission && (result != AreaMosaic::Still || recovery || m_hint.isEmpty())) {
        m_notice.stop();
        m_hint = m_mosaic.moved() ? QString() : tr("Scroll down or right in the selection.");
    }
    emit changed();
    m_timer.start(automatic ? kAutomaticMs : kManualMs);
}

void AreaGrab::finish()
{
    if (m_closed || m_done || !length()) return;
    m_done = true;
    m_timer.stop();
    emit changed();
    emit ready(m_mosaic.finish(), m_partial ? tr("Stopped at the last verified image.") : QString());
}

void AreaGrab::deliveryFailed()
{
    m_done = false;
    updateHint(tr("Could not create the image. Try Done again."));
}
} // namespace SnapTray
