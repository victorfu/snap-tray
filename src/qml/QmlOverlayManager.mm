#include "qml/QmlOverlayManager.h"
#include "qml/DialogImageProvider.h"
#include "qml/ThemeManager.h"
#include "platform/WindowLevel.h"

#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickView>
#include <QScreen>
#include <QWidget>

#ifdef Q_OS_MACOS
#import <Cocoa/Cocoa.h>
#endif

namespace SnapTray {

namespace {

constexpr QSize kSettingsPreferredMinimum(860, 560);

void fitSettingsWindow(QQuickView* view)
{
    if (!view->screen() || view->visibility() != QWindow::Windowed)
        return;

    // Qt sizes the client area. Leave room for the native title bar and borders.
    const QRect available = view->screen()->availableGeometry().marginsRemoved(view->frameMargins());
    if (available.isEmpty())
        return;

    const QSize minimum = kSettingsPreferredMinimum.boundedTo(available.size());
    view->setMinimumSize(minimum);
    QRect geometry = view->geometry();
    geometry.setSize(geometry.size().expandedTo(minimum).boundedTo(available.size()));
    geometry.moveLeft(qBound(available.left(), geometry.left(), available.right() - geometry.width() + 1));
    geometry.moveTop(qBound(available.top(), geometry.top(), available.bottom() - geometry.height() + 1));
    if (geometry != view->geometry())
        view->setGeometry(geometry);
}

enum class WindowPolicyKind {
    Overlay,
    Standard
};

void attachShownWindowPolicy(QQuickView* view, WindowPolicyKind policyKind)
{
    if (!view) {
        return;
    }

    QObject::connect(view, &QWindow::visibleChanged, view,
                     [view, policyKind](bool visible) {
        if (!visible) {
            return;
        }

        switch (policyKind) {
        case WindowPolicyKind::Overlay:
            QmlOverlayManager::applyShownOverlayWindowPolicy(view);
            break;
        case WindowPolicyKind::Standard:
            QmlOverlayManager::applyShownStandardWindowPolicy(view);
            break;
        }
    });
}

} // namespace

QmlOverlayManager::QmlOverlayManager(QObject* parent)
    : QObject(parent)
{
}

QmlOverlayManager& QmlOverlayManager::instance()
{
    // Deliberately process-lifetime. QQmlEngine owns a type-loader thread, and
    // destroying it from static teardown can happen after QApplication is gone
    // (or while QQuickViews are still alive when exit() is used). In either
    // case QQmlEngine teardown can wait forever for its worker thread. Let the
    // operating system reclaim the manager and shared engine at process exit.
    static auto* inst = new QmlOverlayManager();
    return *inst;
}

void QmlOverlayManager::ensureEngine()
{
    if (m_engine)
        return;

    // Use Basic style so TextField/TextArea background customization works.
    // The native macOS style does not support custom background properties.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    m_engine = new QQmlEngine(this);

    // For static QML modules linked via qt_add_qml_module, add the resource
    // root as an import path so the engine can resolve the SnapTrayQml module.
    m_engine->addImportPath(QStringLiteral("qrc:/"));

    // Expose ThemeManager as a context property so QML singletons (SemanticTokens,
    // ComponentTokens) can always resolve it, regardless of module loading order.
    m_engine->rootContext()->setContextProperty(
        QStringLiteral("ThemeManager"), &ThemeManager::instance());

    // Register image provider for dialog thumbnails/previews
    m_engine->addImageProvider(QStringLiteral("dialog"), new DialogImageProvider());
}

QQmlEngine* QmlOverlayManager::engine() const
{
    // const_cast to allow lazy initialization from const getter
    const_cast<QmlOverlayManager*>(this)->ensureEngine();
    return m_engine;
}

QQuickView* QmlOverlayManager::createScreenOverlay()
{
    ensureEngine();

    auto* view = new QQuickView(m_engine, nullptr);
    view->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    view->setColor(Qt::transparent);
    view->setResizeMode(QQuickView::SizeViewToRootObject);
    attachShownWindowPolicy(view, WindowPolicyKind::Overlay);

    return view;
}

QQuickView* QmlOverlayManager::createToolPanelWindow()
{
    auto* view = createScreenOverlay();
    view->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    view->setFlag(Qt::WindowTransparentForInput, false);
    return view;
}

QQuickView* QmlOverlayManager::createPopupWindow()
{
    ensureEngine();

    auto* view = new QQuickView(m_engine, nullptr);
    view->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    view->setColor(Qt::transparent);
    view->setResizeMode(QQuickView::SizeViewToRootObject);
    view->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    attachShownWindowPolicy(view, WindowPolicyKind::Overlay);

    return view;
}

QQuickView* QmlOverlayManager::createScreenOverlay(const QUrl& qmlUrl)
{
    auto* view = createScreenOverlay();
    view->setSource(qmlUrl);

    return view;
}

QQuickView* QmlOverlayManager::createParentOverlay(const QUrl& qmlUrl, QWidget* parent)
{
    ensureEngine();

    auto* view = new QQuickView(m_engine, nullptr);
    view->setFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    view->setColor(Qt::transparent);
    view->setResizeMode(QQuickView::SizeViewToRootObject);
    if (parent) {
        QWidget* hostWindow = parent->window();
        if (hostWindow && hostWindow->windowHandle()) {
            view->setTransientParent(hostWindow->windowHandle());
        }
    }
    view->setSource(qmlUrl);
    attachShownWindowPolicy(view, WindowPolicyKind::Overlay);

    return view;
}

QQuickView* QmlOverlayManager::createSettingsWindow()
{
    ensureEngine();

    auto* view = new QQuickView(m_engine, nullptr);
    view->setFlags(Qt::Window);
    view->setMinimumSize(kSettingsPreferredMinimum);
    // The native frame is known after show and can change when restoring or switching screens.
    const auto fit = [view] { fitSettingsWindow(view); };
    connect(view, &QWindow::visibilityChanged, view, fit, Qt::QueuedConnection);
    auto watchScreen = [view, fit, connection = QMetaObject::Connection{}]() mutable {
        QObject::disconnect(connection);
        if (auto* screen = view->screen()) {
            connection = QObject::connect(screen, &QScreen::availableGeometryChanged,
                                          view, fit, Qt::QueuedConnection);
        }
        fit();
    };
    watchScreen();
    connect(view, &QWindow::screenChanged, view, watchScreen, Qt::QueuedConnection);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    attachShownWindowPolicy(view, WindowPolicyKind::Standard);
    // Note: setSource() is NOT called here. The caller (QmlSettingsWindow::ensureView)
    // must set context properties first, then call setSource() to avoid
    // "settingsBackend is not defined" errors during QML component creation.

    return view;
}

QQuickView* QmlOverlayManager::createUtilityWindow()
{
    ensureEngine();

    auto* view = new QQuickView(m_engine, nullptr);
    view->setFlags(Qt::Window);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    attachShownWindowPolicy(view, WindowPolicyKind::Standard);

    return view;
}

void QmlOverlayManager::applyShownStandardWindowPolicy(QQuickView* view)
{
    hideNativeWindowTitleBarIcon(view);
}

void QmlOverlayManager::applyShownOverlayWindowPolicy(QQuickView* view)
{
    reinforceFramelessToolWindow(view);
}

void QmlOverlayManager::preventWindowHideOnDeactivate(QQuickView* view)
{
#ifdef Q_OS_MACOS
    // LSUIElement apps hide all windows when the app deactivates (e.g. when
    // opening System Settings via NSWorkspace).  Apply this AFTER show() so
    // that Qt's platform integration does not reset the flag.
    // winId() is an NSView only on the cocoa platform plugin.
    if (!view || QGuiApplication::platformName() != QStringLiteral("cocoa"))
        return;
    NSView* nsView = reinterpret_cast<NSView*>(view->winId());
    if (!nsView) {
        qWarning("preventWindowHideOnDeactivate: failed to obtain NSView from winId");
        return;
    }
    NSWindow* nsWindow = [nsView window];
    if (!nsWindow) {
        qWarning("preventWindowHideOnDeactivate: NSView has no parent NSWindow");
        return;
    }
    [nsWindow setHidesOnDeactivate:NO];
#else
    Q_UNUSED(view);
#endif
}

void QmlOverlayManager::enableNativeShadow(QQuickView* view)
{
#ifdef Q_OS_MACOS
    // winId() is an NSView only on the cocoa platform plugin.
    if (!view || QGuiApplication::platformName() != QStringLiteral("cocoa"))
        return;
    NSView* nsView = reinterpret_cast<NSView*>(view->winId());
    if (!nsView)
        return;
    NSWindow* nsWindow = [nsView window];
    if (!nsWindow)
        return;
    [nsWindow setHasShadow:YES];
#else
    Q_UNUSED(view);
#endif
}

void QmlOverlayManager::configureInteractiveOverlayWindow(QQuickView* view)
{
#ifdef Q_OS_MACOS
    if (!view)
        return;

    NSView* nsView = reinterpret_cast<NSView*>(view->winId());
    if (!nsView)
        return;

    NSWindow* window = [nsView window];
    if (!window)
        return;

    [window setLevel:NSFloatingWindowLevel];
    [window setHidesOnDeactivate:NO];
    [window setOpaque:NO];
    [window setBackgroundColor:[NSColor clearColor]];

    if ([window isKindOfClass:[NSPanel class]]) {
        [(NSPanel*)window setBecomesKeyOnlyIfNeeded:YES];
    }

    NSUInteger mask = [window styleMask];
    mask &= ~NSWindowStyleMaskResizable;
    [window setStyleMask:mask];
#else
    Q_UNUSED(view);
#endif
}

} // namespace SnapTray
