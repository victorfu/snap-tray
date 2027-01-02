#include "qml/QmlRecordingAreaSelector.h"

#include "PlatformFeatures.h"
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
    m_view->setGeometry(screen->geometry());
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

void QmlRecordingAreaSelector::onAccepted(qreal x, qreal y, qreal width, qreal height)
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
    const QRect screenGeometry = m_geometry;
    const QPoint origin = m_view->position();
    const QRectF area(origin.x() + x, origin.y() + y, width, height);
    if (!QRectF(screenGeometry).contains(area) || width * m_dpr < VideoCropGeometry::kMinCropSide
        || height * m_dpr < VideoCropGeometry::kMinCropSide) return;
    m_terminal = true;
    emit areaChosen(area);
}

void QmlRecordingAreaSelector::onFullScreenChosen()
{
    onAccepted(0, 0, m_geometry.width(), m_geometry.height());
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
