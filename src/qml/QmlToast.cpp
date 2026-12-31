#include "qml/QmlToast.h"
#include "qml/QmlOverlayManager.h"
#include "platform/PlatformCapabilities.h"
#include "platform/WindowLevel.h"

#include <QApplication>
#include <QAccessible>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QWindow>
#include <QWidget>

namespace SnapTray {

constexpr int kParentInset = 4;
constexpr int kMinimumWidth = 100;
constexpr int kMinimumHeight = 30;
constexpr int kMinimumDurationMs = 100;
namespace {
constexpr int kBriefSuccessMs = 1800;
constexpr int kWarningMs = 4500;
constexpr int kErrorMs = 5500;
constexpr int kMaximumAutomaticMs = 9500;
constexpr int kReadingMsPerCharacter = 45;

int displayDuration(QmlToast::Level level, const QString& title, const QString& message, int requested)
{
    if (requested != QmlToast::kAutomaticDuration)
        return qMax(requested, kMinimumDurationMs);

    int base = QmlToast::kDefaultDurationMs;
    switch (level) {
    case QmlToast::Level::Success:
        if (message.isEmpty()) base = kBriefSuccessMs;
        break;
    case QmlToast::Level::Info: break;
    case QmlToast::Level::Warning: base = kWarningMs; break;
    case QmlToast::Level::Error: base = kErrorMs; break;
    }
    const auto readingTime = (title.size() + message.size()) * kReadingMsPerCharacter;
    return int(qBound(qsizetype(base), readingTime, qsizetype(kMaximumAutomaticMs)));
}
} // namespace

static const QUrl kToastQmlUrl(QStringLiteral("qrc:/SnapTrayQml/components/Toast.qml"));

// ============================================================================
// Screen-level singleton
// ============================================================================

QmlToast& QmlToast::screenToast()
{
    static QmlToast* instance = []() {
        auto* toast = new QmlToast();
        if (auto* app = QCoreApplication::instance()) {
            QObject::connect(app, &QCoreApplication::aboutToQuit,
                             toast, &QmlToast::cleanupForShutdown,
                             Qt::DirectConnection);
        }
        return toast;
    }();
    return *instance;
}

// Private constructor for screen-level toast
QmlToast::QmlToast()
    : QObject(nullptr)
    , m_anchorMode(AnchorMode::ScreenTopRight)
    , m_defaultAnchorMode(AnchorMode::ScreenTopRight)
    , m_isScreenLevel(true)
{
}

// Parent-anchored constructor
QmlToast::QmlToast(QWidget* parent, int shadowMargin)
    : QObject(parent)
    , m_anchorMode(AnchorMode::ParentTopCenter)
    , m_defaultAnchorMode(AnchorMode::ParentTopCenter)
    , m_shadowMargin(shadowMargin)
    , m_isScreenLevel(false)
    , m_parentWidget(parent)
{
}

QmlToast::~QmlToast()
{
    if (!m_view) {
        return;
    }

    // Screen-level toasts are cleaned up from aboutToQuit while Qt/Cocoa are
    // still intact. During global/static teardown, skip deleting native windows.
    if (m_shutdownCleanupStarted ||
        !QCoreApplication::instance() || QCoreApplication::closingDown()) {
        m_view = nullptr;
        m_rootItem = nullptr;
        return;
    }

    destroyView();
}

void QmlToast::cleanupForShutdown()
{
    m_shutdownCleanupStarted = true;
    if (m_view) {
        m_view->hide();
    }
    m_view = nullptr;
    m_rootItem = nullptr;
}

void QmlToast::hideNativeWindow()
{
    if (m_view) {
        m_view->hide();
    }
}

bool QmlToast::closeNow()
{
    if (!m_view || !m_view->isVisible()) {
        return false;
    }
    m_view->hide();
    return true;
}

void QmlToast::keepScreenToastOutOfCapture()
{
    keepScreenToastOutOfCapture(currentPlatformCapabilities().supportsCaptureExclusion);
}

void QmlToast::keepScreenToastOutOfCapture(bool platformExcludesToast)
{
    if (platformExcludesToast || !screenToast().closeNow()) {
        return;
    }
    // Leave the compositor time to present a frame without the toast. Hiding
    // already sent the request to the window system. No application events
    // are dispatched here (so no QGuiApplication::sync()): a queued capture
    // hotkey would otherwise start a second capture inside this one.
    QThread::msleep(kCaptureSettleDelayMs);
}

void QmlToast::destroyView()
{
    if (!m_view) {
        return;
    }

    QQuickView* view = m_view.data();
    m_view = nullptr;
    m_rootItem = nullptr;
    if (!view) {
        return;
    }

    view->close();
    view->deleteLater();
}

QRect QmlToast::preferredScreenGeometryForScreenToast(const QRect& activeWindowGeometry,
                                                      const QRect& cursorScreenGeometry,
                                                      const QRect& primaryScreenGeometry)
{
    if (activeWindowGeometry.isValid()) {
        return activeWindowGeometry;
    }
    if (cursorScreenGeometry.isValid()) {
        return cursorScreenGeometry;
    }
    return primaryScreenGeometry;
}

QPoint QmlToast::screenTopRightPositionForGeometry(const QRect& geometry,
                                                   const QSize& toastSize,
                                                   int margin)
{
    if (!geometry.isValid() || !toastSize.isValid()) {
        return {};
    }

    return {
        geometry.right() - toastSize.width() - margin,
        geometry.top() + margin
    };
}

// ============================================================================
// Public API
// ============================================================================

void QmlToast::showToast(Level level, const QString& title,
                         const QString& message, int durationMs, Announcement announcement)
{
    m_anchorMode = m_defaultAnchorMode;
    m_anchorRect = QRect();

    ensureView();
    setQmlProperties(level, title, message, durationMs);
    positionAndShow(announcement);
}

void QmlToast::showNearRect(Level level, const QString& title,
                            const QRect& anchorRect, int durationMs)
{
    m_anchorMode = AnchorMode::NearRect;
    m_anchorRect = anchorRect;

    ensureView();
    setQmlProperties(level, title, QString(), durationMs);
    positionAndShow();
}

// ============================================================================
// Internal
// ============================================================================

void QmlToast::ensureView()
{
    if (m_view)
        return;

    if (m_isScreenLevel) {
        m_view = QmlOverlayManager::instance().createScreenOverlay(kToastQmlUrl);
    } else {
        m_view = QmlOverlayManager::instance().createParentOverlay(kToastQmlUrl, m_parentWidget);
    }

    m_view->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    m_view->setFlag(Qt::WindowTransparentForInput, true);

    connect(m_view, &QObject::destroyed, this, [this]() {
        m_view = nullptr;
        m_rootItem = nullptr;
    });

    if (m_view->status() != QQuickView::Ready) {
        qWarning() << "QmlToast: Failed to load Toast.qml:" << m_view->errors();
    }

    m_rootItem = m_view->rootObject();
    if (!m_rootItem) {
        qWarning() << "QmlToast: rootObject is null after loading Toast.qml";
        return;
    }

    connect(m_rootItem, SIGNAL(hideFinished()),
            this, SLOT(hideNativeWindow()));
}

void QmlToast::setQmlProperties(Level level, const QString& title,
                                const QString& message, int durationMs)
{
    if (!m_rootItem)
        return;

    if (!QMetaObject::invokeMethod(m_rootItem, "cancelPendingHide"))
        qWarning() << "QmlToast: missing cancelPendingHide";
    const int preferred = m_rootItem->property("preferredWidth").toInt();
    const auto* screen = QGuiApplication::screenAt(QCursor::pos());
    const int available = m_parentWidget ? m_parentWidget->width() - 2 * kParentInset
        : (screen ? screen->availableGeometry().width() - 2 * kScreenMargin : preferred);
    m_rootItem->setProperty("maximumWidth", qBound(kMinimumWidth, available, preferred));
    const bool isScreenLevel = (m_anchorMode == AnchorMode::ScreenTopRight);
    m_rootItem->setProperty("level", static_cast<int>(level));
    m_rootItem->setProperty("title", title);
    m_rootItem->setProperty("message", message);
    m_rootItem->setProperty("anchorMode", static_cast<int>(m_anchorMode));
    m_rootItem->setProperty("displayDuration", displayDuration(level, title, message, durationMs));
    m_rootItem->setProperty("fixedWidth", isScreenLevel);
}

void QmlToast::positionAndShow(Announcement announcement)
{
    if (!m_view || !m_rootItem)
        return;

    // Defer positioning to let QML process property bindings (title, fixedWidth,
    // etc.) so width/height are up to date.  This avoids processEvents() which
    // can cause reentrancy issues.
    m_rootItem->polish();
    const auto generation = ++m_generation;
    QTimer::singleShot(0, this, [this, generation, announcement]() {
        if (generation != m_generation || !m_view || !m_rootItem)
            return;

        int toastW = qMax(qRound(m_rootItem->width()), kMinimumWidth);
        int toastH = qMax(qRound(m_rootItem->height()), kMinimumHeight);

        switch (m_anchorMode) {
        case AnchorMode::ScreenTopRight:
            positionScreenTopRight();
            break;
        case AnchorMode::ParentTopCenter:
            positionParentTopCenter();
            break;
        case AnchorMode::NearRect:
            positionNearRect();
            break;
        }

        m_view->resize(toastW, toastH);
        m_view->show();
        if (m_isScreenLevel) {
            // Needs the native window, which a hidden view may not have yet.
            setWindowExcludedFromCapture(m_view, true);
        }
        QmlOverlayManager::enableNativeShadow(m_view);
        // Most toasts appear while another app is in front.
        QmlOverlayManager::preventWindowHideOnDeactivate(m_view);
        raiseWithoutActivating(m_view);

        // Trigger the QML show() function
        if (!QMetaObject::invokeMethod(m_rootItem, "show")) {
            qWarning() << "QmlToast: missing show";
            return;
        }
        if (generation != m_generation || !QAccessible::isActive()) return;
        const auto level = static_cast<Level>(m_rootItem->property("level").toInt());
        QAccessibleAnnouncementEvent event(m_rootItem.data(), m_rootItem->property("announcementText").toString());
        if (announcement == Announcement::Assertive || level == Level::Error || level == Level::Warning)
            event.setPoliteness(QAccessible::AnnouncementPoliteness::Assertive);
        QAccessible::updateAccessibility(&event);
    });
}

void QmlToast::positionScreenTopRight()
{
    int toastW = qRound(m_rootItem->width());
    int toastH = qRound(m_rootItem->height());

    QRect activeWindowGeometry;
    if (QWindow* activeWindow = QGuiApplication::focusWindow()) {
        if (QScreen* activeScreen = activeWindow->screen()) {
            activeWindowGeometry = activeScreen->availableGeometry();
        }
    } else if (QWidget* activeWidget = QApplication::activeWindow()) {
        if (QWindow* activeWindow = activeWidget->windowHandle();
            activeWindow && activeWindow->screen()) {
            QScreen* activeScreen = activeWindow->screen();
            activeWindowGeometry = activeScreen->availableGeometry();
        }
    }

    QRect cursorScreenGeometry;
    if (QScreen* cursorScreen = QGuiApplication::screenAt(QCursor::pos())) {
        cursorScreenGeometry = cursorScreen->availableGeometry();
    }

    QRect primaryScreenGeometry;
    if (QScreen* primaryScreen = QGuiApplication::primaryScreen()) {
        primaryScreenGeometry = primaryScreen->availableGeometry();
    }

    const QRect targetGeometry = preferredScreenGeometryForScreenToast(
        activeWindowGeometry,
        cursorScreenGeometry,
        primaryScreenGeometry);
    if (!targetGeometry.isValid()) {
        return;
    }

    m_view->setPosition(screenTopRightPositionForGeometry(
        targetGeometry,
        QSize(toastW, toastH),
        kScreenMargin));
}

void QmlToast::positionParentTopCenter()
{
    if (!m_parentWidget) return;

    int toastW = qRound(m_rootItem->width());
    QPoint parentTopLeft = m_parentWidget->mapToGlobal(QPoint(0, 0));
    int x = parentTopLeft.x() + (m_parentWidget->width() - toastW) / 2;
    int y = parentTopLeft.y() + m_shadowMargin + 12;
    m_view->setPosition(x, y);
}

void QmlToast::positionNearRect()
{
    if (!m_parentWidget) return;

    int toastW = qRound(m_rootItem->width());
    int toastH = qRound(m_rootItem->height());

    if (m_anchorRect.isNull()) {
        // Fall back to parent center
        QPoint parentTopLeft = m_parentWidget->mapToGlobal(QPoint(0, 0));
        int x = parentTopLeft.x() + (m_parentWidget->width() - toastW) / 2;
        int y = parentTopLeft.y() + 12;
        m_view->setPosition(x, y);
        return;
    }

    // Map anchor rect to global coordinates
    QPoint anchorGlobal = m_parentWidget->mapToGlobal(m_anchorRect.topLeft());
    QRect globalAnchor(anchorGlobal, m_anchorRect.size());

    int x = globalAnchor.center().x() - toastW / 2;
    int y = globalAnchor.top() + 12;

    // Clamp within parent bounds (in global coordinates)
    QPoint parentTopLeft = m_parentWidget->mapToGlobal(QPoint(0, 0));
    int parentRight = parentTopLeft.x() + m_parentWidget->width();
    int parentBottom = parentTopLeft.y() + m_parentWidget->height();

    x = qBound(parentTopLeft.x() + kParentInset, x, qMax(parentTopLeft.x() + kParentInset, parentRight - toastW - kParentInset));
    y = qBound(parentTopLeft.y() + kParentInset, y, qMax(parentTopLeft.y() + kParentInset, parentBottom - toastH - kParentInset));

    m_view->setPosition(x, y);
}

} // namespace SnapTray
