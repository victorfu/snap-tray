#include "qml/QmlBeautifyPanel.h"

#include "cursor/CursorSurfaceSupport.h"
#include "qml/BeautifyPanelBackend.h"
#include "qml/QmlOverlayManager.h"

#include <QEvent>
#include <QCursor>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickView>
#include <QQmlContext>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>
#include <QUrl>

namespace SnapTray {

namespace {

QPoint boundedPanelPosition(const QPoint& position, const QSize& size,
                           const QRect& available, int margin)
{
    const QPoint minimum = available.topLeft() + QPoint(margin, margin);
    // QRect's right/bottom are inclusive. If the panel cannot fit, keep its
    // top-left reachable instead of passing reversed bounds to qBound.
    const int maximumX = qMax(minimum.x(), available.right() + 1 - size.width() - margin);
    const int maximumY = qMax(minimum.y(), available.bottom() + 1 - size.height() - margin);
    return QPoint(qBound(minimum.x(), position.x(), maximumX),
                  qBound(minimum.y(), position.y(), maximumY));
}

} // namespace

QmlBeautifyPanel::QmlBeautifyPanel(QObject* parent)
    : QObject(parent)
{
}

QmlBeautifyPanel::~QmlBeautifyPanel()
{
    close();
}

void QmlBeautifyPanel::configureStudio(QObject* toolbar, QWindow* owner, bool region)
{
    ensureView();
    if (!m_rootItem) return;
    m_view->setTransientParent(owner);
    m_rootItem->setProperty("studioToolbar", QVariant::fromValue(toolbar));
    m_rootItem->setProperty("regionMode", region);
    m_rootItem->setProperty("studio", true);
}

void QmlBeautifyPanel::onApply(int tool)
{
    if (!isVisible() || !m_backend->imageReady() || m_backend->replacingImage()
        || m_rootItem->property("outputBusy").toBool()) return;
    emit applied(settings(), tool);
}

void QmlBeautifyPanel::transferTo(BeautifyPanelBackend& destination)
{
    destination.adoptPreview(*m_backend);
    hide();
}

void QmlBeautifyPanel::setOutputBusy(bool busy)
{
    if (m_rootItem) m_rootItem->setProperty("outputBusy", busy);
}

void QmlBeautifyPanel::setSourcePixmap(const QPixmap& pixmap)
{
    ensureView();
    m_backend->setSourcePixmap(pixmap);
}

BeautifySettings QmlBeautifyPanel::settings() const
{
    return m_backend ? m_backend->draftSettings() : BeautifySettings{};
}

void QmlBeautifyPanel::setSettings(const BeautifySettings& settings)
{
    ensureView();
    m_backend->setSettings(settings);
}

void QmlBeautifyPanel::showNear(const QRect& anchorRect)
{
    ensureView();
    QScreen* screen = QGuiApplication::screenAt(anchorRect.center());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    updateScreenLimits(screen);
    if (screen && m_rootItem->property("studio").toBool()) {
        const auto center = screen->availableGeometry().center();
        m_view->setPosition(center - QPoint(m_view->width() / 2, m_view->height() / 2));
        m_rootItem->setProperty("customizeExpanded", true);
        QMetaObject::invokeMethod(m_rootItem, "startStudio");
    } else {
        positionNear(anchorRect);
    }
    m_backend->setPreviewActive(true);
    m_view->show();
    QmlOverlayManager::configureInteractiveOverlayWindow(m_view);
    QmlOverlayManager::preventWindowHideOnDeactivate(m_view);
    QmlOverlayManager::enableNativeShadow(m_view);
    m_view->raise();
    m_view->requestActivate();
    syncCursorSurface();
}

void QmlBeautifyPanel::hide()
{
    if (m_view) {
        m_view->hide();
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
    }
}

void QmlBeautifyPanel::close()
{
    if (!m_view) {
        return;
    }

    m_view->removeEventFilter(this);
    CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
    m_view->close();
    delete m_view;
    m_view = nullptr;
    m_rootItem = nullptr;
}

bool QmlBeautifyPanel::isVisible() const
{
    return m_view && m_view->isVisible();
}

QRect QmlBeautifyPanel::geometry() const
{
    if (!m_view) {
        return QRect();
    }
    return QRect(m_view->position(), m_view->size());
}

QWindow* QmlBeautifyPanel::window() const
{
    return m_view;
}

void QmlBeautifyPanel::onDragStarted()
{
    if (!m_view) {
        return;
    }

    m_dragStartWindowPos = m_view->position();
    m_dragStartCursorPos = QCursor::pos();
    m_isDragging = true;
    syncCursorSurface();
}

void QmlBeautifyPanel::onDragMoved(double deltaX, double deltaY)
{
    Q_UNUSED(deltaX);
    Q_UNUSED(deltaY);

    if (!m_view || !m_isDragging) {
        return;
    }

    QPoint newPos = m_dragStartWindowPos + (QCursor::pos() - m_dragStartCursorPos);
    QScreen* screen = QGuiApplication::screenAt(
        newPos + QPoint(m_view->width() / 2, m_view->height() / 2));
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }

    if (screen) {
        const QRect screenGeom = screen->availableGeometry();
        newPos = boundedPanelPosition(newPos, m_view->size(), screenGeom, 0);
    }

    m_view->setPosition(newPos);
}

void QmlBeautifyPanel::onDragFinished()
{
    m_isDragging = false;
    // The drag may have ended on a shorter screen.
    if (m_view && m_view->isVisible()) {
        updateScreenLimits(m_view->screen());
        keepOnScreen();
    }
    syncCursorSurface();
}

void QmlBeautifyPanel::ensureView()
{
    if (m_view) {
        return;
    }

    m_backend = new BeautifyPanelBackend(this, false);
    m_view = QmlOverlayManager::instance().createToolPanelWindow();
    m_view->setFlag(Qt::WindowDoesNotAcceptFocus, false);
    m_view->rootContext()->setContextProperty(QStringLiteral("beautifyBackend"), m_backend);
    m_view->setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/panels/BeautifyPanel.qml")));
    m_view->installEventFilter(this);
    m_cursorSurfaceId = CursorSurfaceSupport::registerManagedSurface(
        m_view, QStringLiteral("QmlBeautifyPanel"));
    m_cursorOwnerId = CursorSurfaceSupport::defaultOwnerId(QStringLiteral("QmlBeautifyPanel"));

    m_rootItem = m_view->rootObject();
    if (m_view->status() == QQuickView::Error) {
        for (const auto& error : m_view->errors()) {
            qWarning() << "QmlBeautifyPanel QML error:" << error.toString();
        }
    }

    connect(m_backend, &BeautifyPanelBackend::copyRequested,
            this, &QmlBeautifyPanel::copyRequested);
    connect(m_backend, &BeautifyPanelBackend::saveRequested,
            this, &QmlBeautifyPanel::saveRequested);
    connect(m_backend, &BeautifyPanelBackend::exportRequested,
            this, &QmlBeautifyPanel::exportRequested);
    connect(m_backend, &BeautifyPanelBackend::closeRequested,
            this, [this]() {
                hide();
                emit closeRequested();
            });

    if (m_rootItem) {
        connect(m_rootItem, SIGNAL(applyRequested(int)), this, SLOT(onApply(int)));
        connect(m_rootItem, SIGNAL(dragStarted()), this, SLOT(onDragStarted()));
        connect(m_rootItem, SIGNAL(dragMoved(double,double)), this, SLOT(onDragMoved(double,double)));
        connect(m_rootItem, SIGNAL(dragFinished()), this, SLOT(onDragFinished()));
    }

    // Opening Customize grows the panel; keep its bottom on the screen.
    connect(m_view, &QWindow::heightChanged, this, [this]() {
        if (m_view && m_view->isVisible() && !m_isDragging) {
            keepOnScreen();
        }
    });
    connect(m_view, &QWindow::screenChanged, this, [this](QScreen* screen) {
        if (m_view && m_view->isVisible() && !m_isDragging) {
            updateScreenLimits(screen);
            keepOnScreen();
        }
    });
}

void QmlBeautifyPanel::updateScreenLimits(QScreen* screen)
{
    if (!m_rootItem || !screen) return;
    disconnect(m_screenConnection);
    m_screenConnection = connect(screen, &QScreen::availableGeometryChanged, m_view, [this, screen] {
        if (!m_isDragging && isVisible()) {
            updateScreenLimits(screen);
            keepOnScreen();
        }
    });
    const QSize available = screen->availableGeometry().size() - QSize(2, 2) * kScreenEdgeMargin;
    m_rootItem->setProperty("maxWidth", available.width());
    m_rootItem->setProperty("maxHeight", available.height());
    m_view->resize(m_rootItem->size().toSize());
}

void QmlBeautifyPanel::keepOnScreen()
{
    if (auto* screen = m_view->screen()) {
        m_view->setPosition(boundedPanelPosition(m_view->position(), m_view->size(),
                                                 screen->availableGeometry(), kScreenEdgeMargin));
    }
}

void QmlBeautifyPanel::positionNear(const QRect& anchorRect)
{
    if (!m_view) {
        return;
    }

    QScreen* screen = QGuiApplication::screenAt(anchorRect.center());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }

    const QRect screenGeom = screen ? screen->availableGeometry() : QRect();
    const QSize panelSize = m_view->size();
    const int gap = 8;

    int x = anchorRect.right() + gap;
    int y = anchorRect.top();
    if (screen && x + panelSize.width() > screenGeom.right() + 1 - kScreenEdgeMargin) {
        x = anchorRect.left() - panelSize.width() - gap;
    }

    const QPoint position(x, y);
    m_view->setPosition(screen
        ? boundedPanelPosition(position, panelSize, screenGeom, kScreenEdgeMargin)
        : position);
}

bool QmlBeautifyPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_view || !m_view) {
        return QObject::eventFilter(watched, event);
    }

    if (event->type() == QEvent::KeyPress && m_view->isVisible()) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            if (keyEvent->isAutoRepeat())
                return true;
            if (m_rootItem && m_rootItem->property("confirming").toBool()) {
                QMetaObject::invokeMethod(m_rootItem, "cancelConfirmation");
                return true;
            }
            // A resize can return native focus to the panel while the menu is open.
            if (m_rootItem && m_rootItem->property("exportMenuVisible").toBool()) {
                QMetaObject::invokeMethod(m_rootItem, "dismissExportMenu");
                return true;
            }
            if (m_rootItem && m_rootItem->property("namingStyle").toBool()) {
                QMetaObject::invokeMethod(m_rootItem, "cancelNaming");
                return true;
            }
            hide();
            emit closeRequested();
            return true;
        }
    }

    if (event->type() == QEvent::Close && m_view->isVisible()) {
        hide();
        emit closeRequested();
        return true;
    }
    if (event->type() == QEvent::Hide || event->type() == QEvent::Close) {
        if (m_rootItem && m_rootItem->property("exportMenuVisible").toBool())
            QMetaObject::invokeMethod(m_rootItem, "dismissExportMenu");
        m_backend->setPreviewActive(false);
        if (m_rootItem) QMetaObject::invokeMethod(m_rootItem, "resetTransientState");
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
    } else if (CursorSurfaceSupport::isPointerRefreshEvent(event->type())) {
        syncCursorSurface();
    }

    return QObject::eventFilter(watched, event);
}

void QmlBeautifyPanel::syncCursorSurface()
{
    if (!m_view || m_cursorSurfaceId.isEmpty() || m_cursorOwnerId.isEmpty()) {
        return;
    }

    if (!m_view->isVisible()) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        return;
    }

    CursorSurfaceSupport::syncWindowSurface(
        m_view, m_cursorSurfaceId, m_cursorOwnerId, CursorRequestSource::Overlay);
}

} // namespace SnapTray
