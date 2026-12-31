#include "qml/ToolbarTooltipController.h"
#include "qml/QmlOverlayManager.h"
#include "platform/WindowLevel.h"

#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <QtMath>

#ifdef Q_OS_MACOS
#import <Cocoa/Cocoa.h>
#endif

namespace SnapTray {

namespace {

constexpr int kFirstHoverDelayMs = 350;
constexpr int kAdjacentHoverWindowMs = 400;
constexpr int kTooltipGap = 6;
constexpr int kScreenEdgeMargin = 5;
constexpr int kMaximumTooltipWidth = 360;

int boundedCoordinate(int requested, int minimum, int maximum)
{
    return maximum < minimum ? minimum : qBound(minimum, requested, maximum);
}

#ifdef Q_OS_MACOS
NSWindow* nsWindowForWidget(const QWidget* widget)
{
    if (!widget || QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return nil;
    }

    NSView* view = reinterpret_cast<NSView*>(widget->winId());
    return view ? [view window] : nil;
}

NSWindow* nsWindowForWindow(const QWindow* view)
{
    if (!view || QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return nil;
    }

    NSView* nsView = reinterpret_cast<NSView*>(view->winId());
    return nsView ? [nsView window] : nil;
}
#endif

} // namespace

ToolbarTooltipController::ToolbarTooltipController(QObject* parent)
    : QObject(parent)
{
}

ToolbarTooltipController::~ToolbarTooltipController()
{
    close();
}

void ToolbarTooltipController::close()
{
    ++m_requestId;
    m_lastHoverExit.invalidate();
    m_captureExclusionPrepared = false;
    if (!m_view) {
        return;
    }

    m_view->close();
    delete m_view;
    m_view = nullptr;
    m_rootItem = nullptr;
}

void ToolbarTooltipController::ensureView()
{
    if (m_view) {
        return;
    }

    m_view = QmlOverlayManager::instance().createParentOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/components/RecordingTooltip.qml")));
    m_view->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    m_view->setFlag(Qt::WindowTransparentForInput, true);
    m_view->setResizeMode(QQuickView::SizeRootObjectToView);

    if (m_view->status() == QQuickView::Error) {
        for (const auto& error : m_view->errors()) {
            qWarning() << "Toolbar tooltip QML error:" << error.toString();
        }
    }

    m_rootItem = m_view->rootObject();
    setWindowExcludedFromCapture(m_view, true);
}

QWindow* ToolbarTooltipController::prepareCaptureExclusion(QWindow* owner)
{
    if (!owner) return nullptr;
    ensureView();
    if (!m_rootItem) return nullptr;

    if (!m_captureExclusionPrepared) {
        m_captureExclusionPrepared = true;
        m_view->setTransientParent(owner);
        if (!m_view->isVisible()) {
            // SCK must discover this window before the first hover. Keep its
            // native surface registered, with no content or input interception.
            m_rootItem->setVisible(false);
            m_view->setPosition(owner->position());
            m_view->show();
        }
        applyWindowFlags(owner);
    }
    return m_view;
}

void ToolbarTooltipController::showOnHover(const QString& text, const QRect& anchorGlobalRect,
                                           QWindow* owner, TooltipPlacement preferred)
{
    if (!owner || !owner->isVisible() || text.isEmpty() || anchorGlobalRect.isEmpty()) {
        hide();
        return;
    }
    if ((m_view && m_view->isVisible() && m_rootItem && m_rootItem->isVisible())
        || (m_lastHoverExit.isValid() && m_lastHoverExit.elapsed() < kAdjacentHoverWindowMs)) {
        showFor(text, anchorGlobalRect, owner, preferred);
        return;
    }
    const quint64 request = ++m_requestId;
    const QPointer<QWindow> guard(owner);
    QTimer::singleShot(kFirstHoverDelayMs, this, [this, request, text, anchorGlobalRect, guard, preferred] {
        if (request == m_requestId && guard && guard->isVisible())
            showFor(text, anchorGlobalRect, guard, preferred);
    });
}

void ToolbarTooltipController::showFor(const QString& text,
                                       const QRect& anchorGlobalRect,
                                       QWindow* owner,
                                       TooltipPlacement preferred)
{
    if (text.isEmpty() || anchorGlobalRect.isEmpty() || !owner) {
        hide();
        return;
    }

    ensureView();
    if (!m_view || !m_rootItem) {
        return;
    }

    m_view->setTransientParent(owner);
    m_rootItem->setProperty("tooltipText", text);
    m_rootItem->polish();

    const quint64 requestId = ++m_requestId;
    const QPointer<QWindow> ownerGuard(owner);
    QTimer::singleShot(0, this,
        [this, requestId, anchorGlobalRect, ownerGuard, preferred]() {
            if (requestId != m_requestId || !m_view || !m_rootItem || !ownerGuard) {
                return;
            }

            QScreen* screen = QGuiApplication::screenAt(anchorGlobalRect.center());
            if (!screen) {
                screen = ownerGuard->screen();
            }
            if (!screen) {
                screen = QGuiApplication::primaryScreen();
            }
            if (!screen) {
                return;
            }

            const QRect screenBounds = screen->availableGeometry().isValid()
                ? screen->availableGeometry()
                : screen->geometry();
            const int usableLeft = screenBounds.left() + kScreenEdgeMargin;
            const int usableTop = screenBounds.top() + kScreenEdgeMargin;
            const int usableRightExclusive = screenBounds.right() + 1 - kScreenEdgeMargin;
            const int usableBottomExclusive = screenBounds.bottom() + 1 - kScreenEdgeMargin;
            const int usableWidth = qMax(1, usableRightExclusive - usableLeft);
            const int usableHeight = qMax(1, usableBottomExclusive - usableTop);

            m_rootItem->setProperty("maximumWidth", qMin(usableWidth, kMaximumTooltipWidth));
            m_rootItem->polish();
            const int tipWidth = qMin(usableWidth,
                qMax(1, qCeil(m_rootItem->implicitWidth())));
            const int tipHeight = qMin(usableHeight,
                qMax(1, qCeil(m_rootItem->implicitHeight())));

            auto yFor = [&](TooltipPlacement placement) {
                return placement == TooltipPlacement::Above
                    ? anchorGlobalRect.top() - kTooltipGap - tipHeight
                    : anchorGlobalRect.bottom() + 1 + kTooltipGap;
            };
            auto fitsVertically = [&](TooltipPlacement placement) {
                const int y = yFor(placement);
                return y >= usableTop && y + tipHeight <= usableBottomExclusive;
            };

            TooltipPlacement placement = preferred;
            if (!fitsVertically(preferred)) {
                const TooltipPlacement fallback = preferred == TooltipPlacement::Above
                    ? TooltipPlacement::Below
                    : TooltipPlacement::Above;
                if (fitsVertically(fallback)) {
                    placement = fallback;
                }
            }

            const int requestedX = anchorGlobalRect.center().x() - tipWidth / 2;
            const int x = boundedCoordinate(requestedX,
                                            usableLeft,
                                            usableRightExclusive - tipWidth);
            const int y = boundedCoordinate(yFor(placement),
                                            usableTop,
                                            usableBottomExclusive - tipHeight);
            m_view->setGeometry(x, y, tipWidth, tipHeight);
            m_rootItem->setVisible(true);
            m_view->show();
            applyWindowFlags(ownerGuard.data());
            raiseWithoutActivating(m_view);
        });
}

void ToolbarTooltipController::hide()
{
    ++m_requestId;
    if (m_view && m_view->isVisible() && m_rootItem && m_rootItem->isVisible())
        m_lastHoverExit.start();
    if (m_captureExclusionPrepared && m_rootItem) {
        m_rootItem->setVisible(false);
        applyWindowFlags(m_view->transientParent());
    } else if (m_view) {
        m_view->hide();
    }
}

void ToolbarTooltipController::setAssociatedWidget(QWidget* widget)
{
    m_associatedWidget = widget;
}

QWindow* ToolbarTooltipController::window() const
{
    return m_view;
}

void ToolbarTooltipController::applyWindowFlags(QWindow* owner)
{
#ifdef Q_OS_MACOS
    if (NSWindow* window = nsWindowForWindow(m_view)) {
        NSInteger targetLevel = NSPopUpMenuWindowLevel;
        if (NSWindow* ownerWindow = nsWindowForWindow(owner)) {
            targetLevel = qMax<NSInteger>(targetLevel, [ownerWindow level] + 1);
        }
        if (NSWindow* associatedWindow = nsWindowForWidget(m_associatedWidget.data())) {
            targetLevel = qMax<NSInteger>(targetLevel, [associatedWindow level] + 1);
        }

        [window setLevel:targetLevel];
        [window setHidesOnDeactivate:NO];
        [window setIgnoresMouseEvents:YES];
        [window setHasShadow:m_rootItem && m_rootItem->isVisible()];
    }
#else
    Q_UNUSED(owner)
#endif

    QmlOverlayManager::applyShownOverlayWindowPolicy(m_view);
    setWindowExcludedFromCapture(m_view, true);
}

} // namespace SnapTray
