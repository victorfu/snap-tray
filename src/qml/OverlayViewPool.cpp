#include "qml/OverlayViewPool.h"

#include "platform/QtQuickBackendPolicy.h"
#include "qml/QmlOverlayManager.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QSGRendererInterface>
#include <QScreen>

#include <utility>

#ifdef Q_OS_WIN
#include <d3d11.h>
#include <wrl/client.h>
#endif

namespace SnapTray {

// The device behind the idle view. Written once on the render thread, then read
// on the GUI thread after the queued frameSwapped() that follows.
struct OverlayViewPool::GraphicsDevice
{
#ifdef Q_OS_WIN
    Microsoft::WRL::ComPtr<ID3D11Device> d3d11;

    void read(QQuickWindow* window)
    {
        const auto* renderer = window->rendererInterface();
        if (renderer->graphicsApi() == QSGRendererInterface::Direct3D11) {
            d3d11 = static_cast<ID3D11Device*>(
                renderer->getResource(window, QSGRendererInterface::DeviceResource));
        }
    }
    bool isLost() const { return d3d11 && d3d11->GetDeviceRemovedReason() != S_OK; }
#else
    void read(QQuickWindow*) {}
    bool isLost() const { return false; }
#endif
};

namespace {

constexpr QSize kParkedSize(64, 64);
constexpr int kParkedGap = 256;

bool newViewsAreExpensive()
{
#ifdef Q_OS_WIN
    return QGuiApplication::platformName() == QStringLiteral("windows")
        && currentQtQuickGraphicsBackendPolicy() == QtQuickGraphicsBackendPolicy::PlatformDefault;
#else
    return false;
#endif
}

void destroyView(QQuickView* view)
{
    view->close();
    delete view;
}

} // namespace

OverlayViewPool::OverlayViewPool() = default;
OverlayViewPool::~OverlayViewPool() = default;

OverlayViewPool& OverlayViewPool::instance()
{
    static OverlayViewPool pool;
    return pool;
}

void OverlayViewPool::prewarm(const QUrl& source, const QVariantMap& initialProperties)
{
    if (m_enabled || !newViewsAreExpensive()) {
        return;
    }
    m_enabled = true;
    // The view must go before the platform integration does.
    qAddPostRoutine([] { instance().shutdown(); });

    auto* view = QmlOverlayManager::instance().createScreenOverlay();
    view->setInitialProperties(initialProperties);
    view->setSource(source);
    park(view);
}

QQuickView* OverlayViewPool::acquire(qreal devicePixelRatio)
{
    if (hasIdleView()) {
        QQuickView* view = m_idleView;
        m_idleView = nullptr;
        const auto device = std::exchange(m_device, {});
        // A hidden window keeps the scale of its last display. Start over
        // instead of relying on a DPI change while it is being shown.
        if (view->handle() && !(device && device->isLost())
            && qFuzzyCompare(view->devicePixelRatio(), devicePixelRatio)) {
            return view;
        }
        destroyView(view);
    }
    return QmlOverlayManager::instance().createScreenOverlay();
}

void OverlayViewPool::release(QQuickView* view)
{
    if (!view) {
        return;
    }
    if (!m_enabled || m_idleView || !view->handle()) {
        destroyView(view);
        return;
    }

    view->hide();
    view->setSource(QUrl());
    view->unsetCursor();
    // Leave the transient parent alone. Qt detaches the native owner when that
    // window is destroyed, but only while the relationship is still recorded.
    // Clearing it here would let Windows destroy this window with its owner.
    park(view);
}

void OverlayViewPool::park(QQuickView* view)
{
    m_idleView = view;
    m_parking = true;

    m_device = std::make_shared<GraphicsDevice>();
    QObject::connect(view, &QQuickWindow::afterRendering, view, [device = m_device, view] {
        device->read(view);
    }, Qt::ConnectionType(Qt::DirectConnection | Qt::SingleShotConnection));
    QObject::connect(view, &QQuickWindow::frameSwapped, view, [this, view] {
        view->hide();
        if (view->rootObject()) {
            view->setSource(QUrl());
        }
        m_parking = false;
    }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));

    const QRect desktop = QGuiApplication::primaryScreen()
        ? QGuiApplication::primaryScreen()->virtualGeometry() : QRect();
    view->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    view->resize(kParkedSize);
    view->setPosition(desktop.topLeft()
                      - QPoint(kParkedSize.width() + kParkedGap, kParkedSize.height() + kParkedGap));
    view->show();
}

void OverlayViewPool::shutdown()
{
    m_enabled = false;
    m_parking = false;
    m_device.reset();
    if (QQuickView* view = m_idleView) {
        m_idleView = nullptr;
        destroyView(view);
    }
}

} // namespace SnapTray
