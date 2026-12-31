#include "qml/QmlDialog.h"
#include "cursor/CursorSurfaceSupport.h"
#include "platform/WindowLevel.h"
#include "qml/QmlOverlayManager.h"

#include <QEvent>
#include <QQuickView>
#include <QScreen>
#include <QGuiApplication>
#include <QVariant>
#include <QWidget>

#ifdef Q_OS_MACOS
#import <Cocoa/Cocoa.h>
#endif

namespace SnapTray {

QPoint QmlDialog::centeredTopLeftForBounds(const QRect& bounds, const QSize& viewSize)
{
    if (!bounds.isValid() || viewSize.isEmpty()) {
        return {};
    }

    return {
        bounds.center().x() - viewSize.width() / 2,
        bounds.center().y() - viewSize.height() / 2
    };
}

QPoint QmlDialog::keptInsideBounds(const QPoint& topLeft, const QSize& viewSize, const QRect& bounds)
{
    if (!bounds.isValid() || viewSize.isEmpty()) {
        return topLeft;
    }

    const auto fit = [](int start, int length, int boundsStart, int boundsLength) {
        return qMax(boundsStart, qMin(start, boundsStart + boundsLength - length));
    };
    return {
        fit(topLeft.x(), viewSize.width(), bounds.x(), bounds.width()),
        fit(topLeft.y(), viewSize.height(), bounds.y(), bounds.height())
    };
}

QmlDialog::QmlDialog(const QUrl& qmlSource, QObject* viewModel,
                     const QString& contextPropertyName, QObject* parent, ViewModelOwnership ownership)
    : QObject(parent)
    , m_qmlSource(qmlSource)
    , m_viewModel(viewModel)
    , m_contextPropertyName(contextPropertyName)
{
    // Take ownership of the ViewModel so it is cleaned up together with this dialog.
    if (viewModel && ownership == ViewModelOwnership::Owned)
        viewModel->setParent(this);
}

QmlDialog::~QmlDialog()
{
    if (m_view) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->close();
        m_view->deleteLater();
        m_view = nullptr;
    }
}

bool QmlDialog::prepare()
{
    ensureView();
    return m_view && m_view->status() == QQuickView::Ready && m_view->rootObject();
}

void QmlDialog::ensureView()
{
    if (m_view)
        return;

    if (!m_viewModel) {
        qWarning("QmlDialog::ensureView: viewModel has been destroyed");
        return;
    }

    m_view = QmlOverlayManager::instance().createScreenOverlay();
    m_view->setModality(m_modal ? Qt::ApplicationModal : Qt::NonModal);
    if (!m_activatesOnShow)
        m_view->setFlag(Qt::WindowDoesNotAcceptFocus, true);

    // Use initial properties so the viewModel QML property is set before component creation.
    // This avoids null-reference errors during initial binding evaluation.
    QVariantMap initialProps;
    initialProps[m_contextPropertyName] = QVariant::fromValue(m_viewModel.data());
    m_view->setInitialProperties(initialProps);
    m_view->setSource(m_qmlSource);
    m_view->installEventFilter(this);
    m_cursorSurfaceId = CursorSurfaceSupport::registerManagedSurface(
        m_view, QStringLiteral("QmlDialog"));
    m_cursorOwnerId = CursorSurfaceSupport::defaultOwnerId(QStringLiteral("QmlDialog"));

    if (m_view->status() == QQuickView::Error) {
        for (const auto& error : m_view->errors())
            qWarning() << "QmlDialog QML error:" << error.toString();
    }

    connect(m_view, &QQuickView::closing, this, [this]() {
        emit closed();
    });
    // The view follows its content's size, which can grow after it is shown
    // (the recording setup lays out and loads devices late). Keep it on the
    // screen instead of letting it grow past the bottom edge.
    connect(m_view, &QWindow::widthChanged, this, &QmlDialog::keepViewOnScreen);
    connect(m_view, &QWindow::heightChanged, this, &QmlDialog::keepViewOnScreen);

    syncTransientParent();
}

QWidget* QmlDialog::hostWidget() const
{
    return qobject_cast<QWidget*>(parent());
}

void QmlDialog::syncTransientParent()
{
    if (!m_view) {
        return;
    }

    QWidget* hostWindow = hostWidget() ? hostWidget()->window() : nullptr;
    if (hostWindow && hostWindow->windowHandle()) {
        m_view->setTransientParent(hostWindow->windowHandle());
    } else {
        m_view->setTransientParent(nullptr);
    }

    QmlOverlayManager::applyShownOverlayWindowPolicy(m_view);

    if (m_view->isVisible()) {
        applyPlatformWindowFlags();
    }
}

void QmlDialog::applyPlatformWindowFlags()
{
#ifdef Q_OS_MACOS
    if (!m_view) {
        return;
    }

    NSView* nsView = reinterpret_cast<NSView*>(m_view->winId());
    if (nsView) {
        NSWindow* nsWindow = [nsView window];
        if (nsWindow) {
            [nsWindow setOpaque:NO];
            [nsWindow setBackgroundColor:[NSColor clearColor]];
            [nsWindow setLevel:kCGScreenSaverWindowLevel + 2];
            if (m_activatesOnShow)
                [nsWindow makeKeyAndOrderFront:nil];
            else
                [nsWindow orderFront:nil];
            if (m_modal) {
                [nsWindow setHidesOnDeactivate:NO];
            }
        }
    }
#endif

    QmlOverlayManager::applyShownOverlayWindowPolicy(m_view);
    raiseTransientWindowAboveParent(m_view, hostWidget());
}

void QmlDialog::showAt(const QPoint& pos)
{
    ensureView();

    if (!m_view)
        return;

    if (pos.isNull()) {
        // Center on primary screen
        m_centeredOn = QGuiApplication::primaryScreen();
        if (m_centeredOn) {
            placeView(centeredTopLeftForBounds(m_centeredOn->availableGeometry(), m_view->size()));
        }
    } else {
        m_centeredOn = nullptr;
        placeView(pos);
    }

    showPreparedView();
}

void QmlDialog::showCenteredOnScreen(QScreen* screen)
{
    ensureView();

    if (!m_view) {
        return;
    }

    m_centeredOn = screen ? screen : QGuiApplication::primaryScreen();
    if (m_centeredOn) {
        placeView(centeredTopLeftForBounds(m_centeredOn->availableGeometry(), m_view->size()));
    }

    showPreparedView();
}

void QmlDialog::showPreparedView()
{
    if (!m_view) {
        return;
    }

    syncTransientParent();
    m_view->show();
    applyPlatformWindowFlags();

    QmlOverlayManager::enableNativeShadow(m_view);
    QmlOverlayManager::preventWindowHideOnDeactivate(m_view);

    m_view->raise();
    if (m_activatesOnShow)
        m_view->requestActivate();
    syncCursorSurface();
}

void QmlDialog::close()
{
    if (m_view && m_view->isVisible()) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->close(); // triggers QQuickView::closing -> emit closed()
    } else {
        emit closed();
    }
    deleteLater();
}

void QmlDialog::activate()
{
    if (m_view && m_view->isVisible() && m_activatesOnShow) {
        m_view->requestActivate();
    }
}

void QmlDialog::setModal(bool modal)
{
    if (m_modal == modal) return;
    const bool visible = m_view && m_view->isVisible();
    const QRect geometry = m_view ? m_view->geometry() : QRect();
    // Qt registers modal blocking when a window is shown. Hide using the old
    // modality first so switching a visible dialog also updates that registry.
    if (visible) m_view->hide();
    m_modal = modal;
    if (m_view) m_view->setModality(modal ? Qt::ApplicationModal : Qt::NonModal);
    if (visible) {
        m_view->setGeometry(geometry);
        showPreparedView();
    }
}

void QmlDialog::placeView(const QPoint& topLeft)
{
    if (!m_view) {
        return;
    }

    QScreen* screen = m_centeredOn ? m_centeredOn.data() : QGuiApplication::screenAt(topLeft);
    if (!screen) {
        screen = m_view->screen() ? m_view->screen() : QGuiApplication::primaryScreen();
    }
    m_placedAt = screen ? keptInsideBounds(topLeft, m_view->size(), screen->availableGeometry()) : topLeft;
    m_placedSize = m_view->size();
    m_view->setPosition(m_placedAt);
}

void QmlDialog::keepViewOnScreen()
{
    if (!m_view || !m_view->isVisible()) {
        return;
    }

    // A window manager can constrain the old position to the new size before
    // delivering the resize notification (e.g. Mutter on X11). That is still
    // our centered placement, not a user move. Other moves keep the user's
    // position and only constrain it to the screen.
    const QPoint constrainedPlacement = m_centeredOn
        ? keptInsideBounds(m_placedAt, m_view->size(), m_centeredOn->availableGeometry())
        : m_placedAt;
    if (m_view->position() != m_placedAt && m_view->position() != constrainedPlacement) {
        m_centeredOn = nullptr;
    }
    placeView(m_centeredOn
        ? centeredTopLeftForBounds(m_centeredOn->availableGeometry(), m_view->size())
        : m_view->position());
}

void QmlDialog::syncCursorSurface()
{
    if (!m_view || m_cursorSurfaceId.isEmpty() || m_cursorOwnerId.isEmpty()) {
        return;
    }

    if (!m_view->isVisible()) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        return;
    }

    CursorSurfaceSupport::syncWindowSurface(
        m_view, m_cursorSurfaceId, m_cursorOwnerId, CursorRequestSource::Popup);
}

bool QmlDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && event) {
        // A move at the last placed size is independent of content growth.
        // Remember it now, before a later resize can constrain it to the same
        // screen edge as our former centered position.
        if (event->type() == QEvent::Move && m_view->isVisible()
            && m_view->size() == m_placedSize && m_view->position() != m_placedAt) {
            m_centeredOn = nullptr;
        }
        if (event->type() == QEvent::Hide || event->type() == QEvent::Close) {
            CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        } else if (CursorSurfaceSupport::isPointerRefreshEvent(event->type())) {
            syncCursorSurface();
        }
    }

    return QObject::eventFilter(watched, event);
}

} // namespace SnapTray
