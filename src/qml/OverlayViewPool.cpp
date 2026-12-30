#include "qml/OverlayViewPool.h"

#include "platform/QtQuickBackendPolicy.h"
#include "qml/QmlOverlayManager.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QSGRendererInterface>
#include <QScreen>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <d3d11.h>
#include <wrl/client.h>
#endif

namespace SnapTray {

struct OverlayViewPool::ParkedView
{
    QPointer<QQuickView> view;
    qreal scale;
    bool ready = false;

    // The render thread writes the device once. The GUI thread reads it
    // only after the queued frameSwapped() for this particular view.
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
constexpr int kMaxParkedViews = 2;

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

bool OverlayViewPool::hasIdleView(qreal devicePixelRatio) const
{
    for (const auto& entry : m_views) {
        if (entry->ready && entry->view && qFuzzyCompare(entry->scale, devicePixelRatio))
            return true;
    }
    return false;
}

QQuickView* OverlayViewPool::acquire(qreal devicePixelRatio)
{
    for (qsizetype i = 0; i < m_views.size(); ++i) {
        const auto& candidate = m_views.at(i);
        if (!candidate->ready || !qFuzzyCompare(candidate->scale, devicePixelRatio))
            continue;
        const auto entry = m_views.takeAt(i);
        if (QQuickView* view = entry->view) {
            if (view->handle() && !entry->isLost()
                && qFuzzyCompare(view->devicePixelRatio(), devicePixelRatio))
                return view;
            destroyView(view);
        }
        break;
    }
    return QmlOverlayManager::instance().createScreenOverlay();
}

void OverlayViewPool::release(QQuickView* view)
{
    if (!view) {
        return;
    }
    if (!m_enabled || !view->handle()) {
        destroyView(view);
        return;
    }
    // A view rendering its empty frame also reserves its scale.
    const auto scale = view->devicePixelRatio();
    if (std::any_of(m_views.cbegin(), m_views.cend(), [scale](const auto& entry) {
            return entry->view && qFuzzyCompare(entry->scale, scale);
        })) {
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
    // Alternating monitors must not tear down a graphics device on every
    // shortcut. Bound the cost even if displays or their scales change.
    if (m_views.size() >= kMaxParkedViews) {
        const auto oldest = m_views.takeFirst();
        if (oldest->view)
            destroyView(oldest->view);
    }
    const auto entry = std::make_shared<ParkedView>();
    entry->view = view;
    entry->scale = view->devicePixelRatio();
    m_views.append(entry);

    QObject::connect(view, &QQuickWindow::afterRendering, view, [entry, view] {
        entry->read(view);
    }, Qt::ConnectionType(Qt::DirectConnection | Qt::SingleShotConnection));
    QObject::connect(view, &QQuickWindow::frameSwapped, view, [entry, view] {
        view->hide();
        if (view->rootObject()) {
            view->setSource(QUrl());
        }
        entry->ready = true;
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
    for (const auto& entry : std::exchange(m_views, {})) {
        if (entry->view)
            destroyView(entry->view);
    }
}

} // namespace SnapTray
