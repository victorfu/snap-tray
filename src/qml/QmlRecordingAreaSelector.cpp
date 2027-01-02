#include "qml/QmlRecordingAreaSelector.h"

#include "PlatformFeatures.h"
#include "RecordingRegionNormalizer.h"
#include "capture/ICaptureEngine.h"
#include "recording/RecordingArea.h"
#include "utils/CoordinateHelper.h"
#include "recording/KeyProbe.h"
#include "settings/RecordingSettingsManager.h"
#include "platform/WindowLevel.h"
#include "qml/QmlOverlayManager.h"
#include "utils/VideoCropGeometry.h"

#include <QDebug>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QtMath>

namespace SnapTray {

QmlRecordingAreaSelector::QmlRecordingAreaSelector(QObject* parent)
    : QObject(parent)
{
}

QmlRecordingAreaSelector::~QmlRecordingAreaSelector()
{
    close();
}

void QmlRecordingAreaSelector::start(QScreen* screen, QScreen* prompter)
{
    close();
    if (!screen) return;
    m_terminal = false;
    ++m_generation;
    m_screen = screen;
    m_geometry = screen->geometry();
    m_dpr = screen->devicePixelRatio();
    m_view = QmlOverlayManager::instance().createScreenOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/components/RecordingAreaSelector.qml")));
    m_view->setResizeMode(QQuickView::SizeRootObjectToView);
    m_rootItem = m_view->rootObject();
    if (!m_rootItem) {
        qWarning() << "QmlRecordingAreaSelector: RecordingAreaSelector.qml did not load";
        close();
        emit cancelled();
        return;
    }
    const qreal dpr = screen->devicePixelRatio() > 0.0 ? screen->devicePixelRatio() : 1.0;
    // Keep the disclosed scope stable until the handoff to RecordingManager.
    const auto& settings = RecordingSettingsManager::instance();
    m_editMode = settings.showPreview() && !PlatformFeatures::instance().capabilities().recordingDirectMp4Only;
    m_keyMode = settings.keyRecordingMode();
    m_keepProject = settings.keepProjects();
    m_displays = QGuiApplication::screens();
    const int effectiveKeys = m_editMode && keyRecordingSupported() ? m_keyMode : 0;
    m_rootItem->setProperty("editMode", m_editMode);
    m_rootItem->setProperty("keyMode", effectiveKeys);
    m_rootItem->setProperty("needsPermission", effectiveKeys && keyRecordingNeedsPermission());
    m_rootItem->setProperty("keepProject", m_keepProject);
    m_rootItem->setProperty("sourceName", screen->name());
    if (prompter) m_rootItem->setProperty("prompterName", prompter->name());
    m_rootItem->setProperty("devicePixelRatio", dpr);
    m_rootItem->setProperty("minSide", qCeil(VideoCropGeometry::kMinCropSide / dpr));
    connect(m_rootItem, SIGNAL(selectionSettled()), this, SLOT(settleSelection()));
    connect(m_rootItem, SIGNAL(accepted(qreal,qreal,qreal,qreal)), this, SLOT(onAccepted(qreal,qreal,qreal,qreal)));
    connect(m_rootItem, SIGNAL(setupRequested()), this, SLOT(returnToSetup()));
    connect(m_rootItem, SIGNAL(cancelled()), this, SLOT(cancelOnce()));
    connect(m_rootItem, SIGNAL(fullScreenChosen()), this, SLOT(onFullScreenChosen()));
    // Closed by the window manager (Alt+F4): the same as Cancel, so the
    // recording setup ends instead of holding other captures (PR #205
    // review). Queued: the cancel handler closes this window again.
    m_removed = connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) {
        returnToSetup();
    });
    m_resized = connect(screen, &QScreen::geometryChanged, this, [this] { cancelOnce(); });
    connect(m_view, &QQuickWindow::closing, this, [this]() {
        if (m_terminal) return;
        m_terminal = true;
        QMetaObject::invokeMethod(this, [this, generation = m_generation]() {
            if (generation == m_generation) emit cancelled();
        }, Qt::QueuedConnection);
    });
    m_view->setScreen(screen);
    // X11 can deliver the first Quick resize after the native window already
    // reports the target geometry. Never choose compact mode from a 0x0 root.
    m_rootItem->setSize(m_geometry.size());
    m_view->setGeometry(m_geometry);
#ifdef Q_OS_LINUX
    // Full screen, so a window manager does not keep it clear of its panels.
    m_view->showFullScreen();
#else
    // Not showFullScreen(), like RegionSelector. macOS moves a full screen
    // window to a Space of its own, where the desktop to choose from is black.
    // On Windows the full-screen state change plus the overlay policy's frame
    // update expose the Qt Quick window before it can render, which crashes.
    m_view->show();
    raiseWindowAboveMenuBar(m_view);
    QmlOverlayManager::preventWindowHideOnDeactivate(m_view);
#endif
    m_view->raise();
    m_view->requestActivate();
    m_rootItem->forceActiveFocus();
}

void QmlRecordingAreaSelector::close()
{
    ++m_generation;
    m_terminal = true;
    if (!m_view) return;
    disconnect(m_removed);
    disconnect(m_resized);
    if (m_rootItem) disconnect(m_rootItem, nullptr, this, nullptr);
    disconnect(m_view, nullptr, this, nullptr);
    m_view->close();
    m_view->deleteLater();
    m_view = nullptr;
    m_rootItem = nullptr;
}

void QmlRecordingAreaSelector::settleSelection()
{
    if (m_terminal || m_editMode || !m_screen || !m_rootItem) return;
    const QRectF local(m_rootItem->property("selX").toReal(), m_rootItem->property("selY").toReal(),
                       m_rootItem->property("selW").toReal(), m_rootItem->property("selH").toReal());
    showEffectiveArea(local.translated(m_geometry.topLeft()));
}

bool QmlRecordingAreaSelector::showEffectiveArea(const QRectF& area)
{
    if (!QRectF(m_geometry).contains(area) || area.width() * m_dpr < VideoCropGeometry::kMinCropSide
        || area.height() * m_dpr < VideoCropGeometry::kMinCropSide) return false;
    // Use the recorder's integer logical bounds and the capture engine's
    // native monitor mapping, including non-zero origins at fractional DPI.
    const auto info = CaptureScreenInfo::fromScreen(m_screen);
    const QRect rounded(qRound(area.x()), qRound(area.y()), qRound(area.width()), qRound(area.height()));
    const auto clamped = RecordingArea::clampToScreen(rounded, m_geometry, m_dpr);
    const auto effective = normalizeToEvenPhysicalRegion(clamped, m_geometry, m_dpr, info.physicalGeometry);
    if (effective.isEmpty()) return false;
    const QSize pixels = info.physicalGeometry.isEmpty()
        ? CoordinateHelper::toPhysical(effective.size(), m_dpr)
        : CoordinateHelper::toPhysicalScreenRect(effective, m_geometry, info.physicalGeometry, m_dpr).size();
    if (pixels.width() < VideoCropGeometry::kMinCropSide || pixels.height() < VideoCropGeometry::kMinCropSide
        || pixels.width() % 2 || pixels.height() % 2) return false;
    const bool unchanged = area == QRectF(effective);
    if (!unchanged) {
        const QRect local = effective.translated(-m_geometry.topLeft());
        m_rootItem->setProperty("selX", local.x());
        m_rootItem->setProperty("selY", local.y());
        m_rootItem->setProperty("selW", local.width());
        m_rootItem->setProperty("selH", local.height());
        m_rootItem->setProperty("adjusted", true);
    }
    m_rootItem->setProperty("effectiveSize", pixels);
    return unchanged;
}

void QmlRecordingAreaSelector::onAccepted(qreal x, qreal y, qreal width, qreal height)
{
    submit(QRectF(m_geometry.x() + x, m_geometry.y() + y, width, height), false);
}

void QmlRecordingAreaSelector::submit(const QRectF& area, bool fullScreen)
{
    if (m_terminal || !m_view) return;
    const auto& settings = RecordingSettingsManager::instance();
    const bool edit = settings.showPreview() && !PlatformFeatures::instance().capabilities().recordingDirectMp4Only;
    if (edit != m_editMode || (edit && (settings.keyRecordingMode() != m_keyMode
        || settings.keepProjects() != m_keepProject)) || QGuiApplication::screens() != m_displays
        || !m_screen || m_screen->geometry() != m_geometry || m_screen->devicePixelRatio() != m_dpr
        || m_view->geometry() != m_geometry) {
        cancelOnce();
        return;
    }
    if (!QRectF(m_geometry).contains(area) || area.width() * m_dpr < VideoCropGeometry::kMinCropSide
        || area.height() * m_dpr < VideoCropGeometry::kMinCropSide) return;
    if (!fullScreen && !m_editMode && !showEffectiveArea(area)) {
        // No handoff until the user sees and explicitly accepts all four edges.
        QMetaObject::invokeMethod(m_rootItem, "backToArea");
        return;
    }
    m_terminal = true;
    emit areaChosen(area);
}

void QmlRecordingAreaSelector::onFullScreenChosen()
{
    submit(m_geometry, true);
}

void QmlRecordingAreaSelector::returnToSetup()
{
    if (m_terminal || !m_rootItem) return;
    m_terminal = true;
    const QRectF area(m_rootItem->property("selX").toReal(), m_rootItem->property("selY").toReal(),
                      m_rootItem->property("selW").toReal(), m_rootItem->property("selH").toReal());
    emit setupRequested(area, m_rootItem->property("ratioIndex").toInt());
}

void QmlRecordingAreaSelector::cancelOnce()
{
    if (m_terminal) return;
    m_terminal = true;
    emit cancelled();
}

} // namespace SnapTray
