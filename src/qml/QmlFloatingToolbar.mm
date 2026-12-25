#include "qml/QmlFloatingToolbar.h"
#include "qml/ToolbarOverflowLayout.h"
#include "qml/ToolbarOverflowPopup.h"
#include "qml/ToolbarViewModelBase.h"
#include "cursor/CursorSurfaceSupport.h"
#include "platform/WindowLevel.h"
#include "qml/OverlayViewPool.h"
#include "qml/QmlOverlayManager.h"

#include <QQuickView>
#include <QQuickItem>
#include <QQmlContext>
#include <QScreen>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QTimer>
#include <QMouseEvent>
#include <QCursor>
#include <QWidget>
#include <QVariant>
#include <QtMath>
#include <QDebug>
#include <QSysInfo>
#include <QPlatformSurfaceEvent>
#include <QSGRendererInterface>

#include <array>
#include <limits>
#include <utility>

#ifdef Q_OS_MACOS
#import <Cocoa/Cocoa.h>
#endif

namespace SnapTray {

struct QmlFloatingToolbar::SelectionTiming
{
    QElapsedTimer timer;
    quint64 id;

    void record(const char* stage) const
    {
        qInfo().noquote() << QStringLiteral("ToolbarTiming id=%1 elapsedMs=%2 stage=%3")
            .arg(id).arg(timer.nsecsElapsed() / 1000000.0, 0, 'f', 3)
            .arg(QString::fromLatin1(stage));
    }
};

void QmlFloatingToolbar::beginSelectionTiming()
{
#ifdef Q_OS_WIN
    static const bool enabled = qEnvironmentVariableIntValue("SNAPTRAY_TOOLBAR_TIMING") > 0;
    if (!enabled || isVisible()) {
        return;
    }
    for (const auto& connection : m_timingConnections) {
        disconnect(connection);
    }
    m_timingConnections.clear();
    static quint64 nextId = 0; // GUI thread only.
    auto timing = std::make_shared<SelectionTiming>();
    timing->id = ++nextId;
    timing->timer.start();
    m_selectionTiming = timing;
    recordSelectionTiming("mouseRelease");
    qInfo().noquote() << "ToolbarTiming id=" << timing->id
        << "os=" << QSysInfo::prettyProductName() << "qt=" << qVersion()
#ifdef QT_NO_DEBUG_OUTPUT
        << "debugOutput=disabled"
#else
        << "debugOutput=enabled"
#endif
        << "viewAlreadyCreated=" << (m_view != nullptr);
    connectSelectionTiming();
#endif
}

void QmlFloatingToolbar::recordSelectionTiming(const char* stage) const
{
    if (m_selectionTiming) {
        m_selectionTiming->record(stage);
    }
}

void QmlFloatingToolbar::connectSelectionTiming()
{
    if (!m_view || !m_selectionTiming) {
        return;
    }
    // Capture immutable timing state, never GUI-owned members, in render-thread
    // callbacks. Single-shot connections avoid logging subsequent frames.
    const auto timing = m_selectionTiming;
    const auto type = Qt::ConnectionType(Qt::DirectConnection | Qt::SingleShotConnection);
    m_timingConnections.append(connect(m_view, &QQuickWindow::sceneGraphInitialized,
        m_view, [timing, view = m_view]() {
            timing->record("sceneGraphInitialized");
            qInfo() << "ToolbarTiming id=" << timing->id << "graphicsApi="
                    << static_cast<int>(view->rendererInterface()->graphicsApi());
        }, type));
    m_timingConnections.append(connect(m_view, &QQuickWindow::beforeRendering,
        m_view, [timing]() { timing->record("firstBeforeRendering"); }, type));
    m_timingConnections.append(connect(m_view, &QQuickWindow::afterRendering,
        m_view, [timing]() { timing->record("firstAfterRendering"); }, type));
    m_timingConnections.append(connect(m_view, &QQuickWindow::frameSwapped,
        m_view, [timing]() { timing->record("firstFrameSwapped"); }, type));
}

namespace {
constexpr char kToolbarSource[] = "qrc:/SnapTrayQml/toolbar/FloatingToolbar.qml";
constexpr int kParentCursorRestoreRetryDelayMs = 16;
constexpr int kParentCursorRestoreMaxAttempts = 6;
constexpr int kToolbarPlacementMargin = 8;
constexpr int kToolbarPlacementViewportInset = 10;
constexpr int kToolbarPlacementInsideInset = 8;

QPoint clampTopLeftToRect(const QPoint& desiredTopLeft,
                         const QSize& windowSize,
                         const QRect& bounds)
{
    if (!bounds.isValid()) {
        return desiredTopLeft;
    }

    const int width = qMax(1, windowSize.width());
    const int height = qMax(1, windowSize.height());
    const int maxX = bounds.right() - width + 1;
    const int maxY = bounds.bottom() - height + 1;

    const int clampedX = (width >= bounds.width())
        ? bounds.left()
        : qBound(bounds.left(), desiredTopLeft.x(), maxX);
    const int clampedY = (height >= bounds.height())
        ? bounds.top()
        : qBound(bounds.top(), desiredTopLeft.y(), maxY);
    return QPoint(clampedX, clampedY);
}

qint64 axisDistanceToRange(int value, int minValue, int maxValue)
{
    if (value < minValue) {
        return static_cast<qint64>(minValue) - value;
    }
    if (value > maxValue) {
        return static_cast<qint64>(value) - maxValue;
    }
    return 0;
}

qint64 squaredDistanceToRect(const QPoint& point, const QRect& rect)
{
    const qint64 dx = axisDistanceToRange(point.x(), rect.left(), rect.right());
    const qint64 dy = axisDistanceToRange(point.y(), rect.top(), rect.bottom());
    return (dx * dx) + (dy * dy);
}

qint64 overlapArea(const QRect& a, const QRect& b)
{
    const QRect intersection = a.intersected(b);
    if (!intersection.isValid() || intersection.isEmpty()) {
        return 0;
    }

    return static_cast<qint64>(intersection.width()) * intersection.height();
}

QRect insetViewportRect(const QRect& viewportRect, int inset)
{
    if (!viewportRect.isValid()) {
        return {};
    }

    const QRect insetRect = viewportRect.adjusted(inset, inset, -inset, -inset);
    return insetRect.isValid() && !insetRect.isEmpty() ? insetRect : viewportRect;
}

QRect insideSafeRect(const QRect& selectionRect)
{
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return {};
    }

    const QRect safeRect = selectionRect.adjusted(
        kToolbarPlacementInsideInset,
        kToolbarPlacementInsideInset,
        -kToolbarPlacementInsideInset,
        -kToolbarPlacementInsideInset);
    return safeRect.isValid() && !safeRect.isEmpty() ? safeRect : QRect();
}

qint64 selectionEdgeOverlapArea(const QRect& candidateRect,
                                const QRect& selectionRect,
                                const QRect& safeRect)
{
    const qint64 selectionOverlap = overlapArea(candidateRect, selectionRect);
    const qint64 safeOverlap = safeRect.isValid() ? overlapArea(candidateRect, safeRect) : 0;
    return qMax<qint64>(0, selectionOverlap - safeOverlap);
}

qint64 manhattanDistance(const QPoint& a, const QPoint& b)
{
    return static_cast<qint64>(qAbs(a.x() - b.x())) + qAbs(a.y() - b.y());
}

enum class SelectionToolbarCandidateKind
{
    OutsideBelowRight = 0,
    OutsideAboveSharedRowRight = 1,
    OutsideAboveRight = 2,
    InsideBottomRight = 3,
    InsideTopRight = 4,
};

struct SelectionToolbarCandidate
{
    QPoint desiredTopLeft;
    QRect rect;
    qint64 edgeOverlap = 0;
    qint64 avoidOverlap = 0;
    qint64 obstructionOverlap = 0;
    qint64 anchorDistance = 0;
    SelectionToolbarCandidateKind kind = SelectionToolbarCandidateKind::OutsideBelowRight;
};

int preferredSelectionX(const QRect& selectionRect,
                        const QSize& toolbarSize,
                        QmlFloatingToolbar::HorizontalAlignment alignment)
{
    switch (alignment) {
    case QmlFloatingToolbar::HorizontalAlignment::RightEdge:
        // QRect::right() is inclusive; add 1 to align the toolbar's right edge.
        return selectionRect.right() + 1 - toolbarSize.width();
    case QmlFloatingToolbar::HorizontalAlignment::Center:
    default:
        return selectionRect.center().x() - toolbarSize.width() / 2;
    }
}

SelectionToolbarCandidate buildSelectionToolbarCandidate(
    SelectionToolbarCandidateKind kind,
    const QPoint& desiredTopLeft,
    const QSize& toolbarSize,
    const QRect& boundedViewport,
    const QRect& selectionRect,
    const QRect& safeRect,
    const QRect& avoidRect,
    const QRect& obstructionRect)
{
    SelectionToolbarCandidate candidate;
    candidate.kind = kind;
    candidate.desiredTopLeft = desiredTopLeft;
    candidate.rect = QRect(
        clampTopLeftToRect(desiredTopLeft, toolbarSize, boundedViewport),
        QSize(qMax(1, toolbarSize.width()), qMax(1, toolbarSize.height())));
    candidate.edgeOverlap = selectionEdgeOverlapArea(candidate.rect, selectionRect, safeRect);
    candidate.avoidOverlap = avoidRect.isValid() && !avoidRect.isEmpty()
        ? overlapArea(candidate.rect, avoidRect)
        : 0;
    candidate.obstructionOverlap = overlapArea(candidate.rect, obstructionRect);
    candidate.anchorDistance = manhattanDistance(candidate.rect.topLeft(), desiredTopLeft);
    return candidate;
}

bool isCleanOutsideCandidate(const SelectionToolbarCandidate& candidate,
                             const QRect& boundedViewport,
                             const QRect& obstructionRect)
{
    Q_UNUSED(obstructionRect);
    return boundedViewport.contains(candidate.rect)
        && candidate.edgeOverlap == 0
        && candidate.avoidOverlap == 0;
}

bool canShareTopRowWithAvoidRect(const QRect& avoidRect, const QRect& selectionRect)
{
    return avoidRect.isValid() &&
        !avoidRect.isEmpty() &&
        selectionRect.isValid() &&
        !selectionRect.isEmpty() &&
        avoidRect.bottom() < selectionRect.top();
}

bool isCleanInsideCandidate(const SelectionToolbarCandidate& candidate,
                            const QRect& boundedViewport,
                            const QRect& safeRect)
{
    return safeRect.isValid()
        && boundedViewport.contains(candidate.rect)
        && safeRect.contains(candidate.rect)
        && candidate.edgeOverlap == 0
        && candidate.avoidOverlap == 0;
}

bool isBetterFallbackCandidate(const SelectionToolbarCandidate& lhs,
                               const SelectionToolbarCandidate& rhs)
{
    if (lhs.edgeOverlap != rhs.edgeOverlap) {
        return lhs.edgeOverlap < rhs.edgeOverlap;
    }
    if (lhs.avoidOverlap != rhs.avoidOverlap) {
        return lhs.avoidOverlap < rhs.avoidOverlap;
    }
    if (lhs.obstructionOverlap != rhs.obstructionOverlap) {
        return lhs.obstructionOverlap < rhs.obstructionOverlap;
    }
    if (lhs.anchorDistance != rhs.anchorDistance) {
        return lhs.anchorDistance < rhs.anchorDistance;
    }
    return static_cast<int>(lhs.kind) < static_cast<int>(rhs.kind);
}

void destroyQuickView(QQuickView*& view, QQuickItem*& rootItem)
{
    if (!view)
        return;
    view->close();
    delete view;
    view = nullptr;
    rootItem = nullptr;
}

} // namespace

QmlFloatingToolbar::QmlFloatingToolbar(QObject* viewModel, QObject* parent)
    : QObject(parent)
    , m_viewModel(viewModel)
{
}

QmlFloatingToolbar::QmlFloatingToolbar(QObject* viewModel, const Appearance& appearance, QObject* parent)
    : QObject(parent)
    , m_viewModel(viewModel)
    , m_appearance(appearance)
{
}

QmlFloatingToolbar::~QmlFloatingToolbar()
{
    m_overflow.reset();
    destroyQuickView(m_tooltipView, m_tooltipRootItem);

    if (m_view) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->removeEventFilter(this);
    }
    releaseView();
}

void QmlFloatingToolbar::prewarmSharedView()
{
    OverlayViewPool::instance().prewarm(
        QUrl(QString::fromLatin1(kToolbarSource)),
        {{QStringLiteral("viewModel"), QVariant::fromValue<QObject*>(nullptr)}});
}

void QmlFloatingToolbar::releaseView()
{
    for (const auto& connection : m_timingConnections) {
        disconnect(connection);
    }
    m_timingConnections.clear();
    m_rootItem = nullptr;
    OverlayViewPool::instance().release(std::exchange(m_view, nullptr));
}

void QmlFloatingToolbar::ensureView()
{
    if (m_view)
        return;

    recordSelectionTiming("createView.begin");
    // Go by position: QWidget::screen() is not reliable before the host exists.
    const QScreen* screen = m_parentWidget
        ? QGuiApplication::screenAt(m_parentWidget->mapToGlobal(m_parentWidget->rect().center()))
        : nullptr;
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    m_view = OverlayViewPool::instance().acquire(screen ? screen->devicePixelRatio() : 1.0);
    recordSelectionTiming("createView.end");
    m_view->installEventFilter(this);
    connectSelectionTiming();
    m_view->setFlag(Qt::WindowDoesNotAcceptFocus, true);

    const QVariantMap initialProperties{
        {QStringLiteral("viewModel"),
         QVariant::fromValue(static_cast<QObject*>(m_viewModel))},
    };
    m_view->setInitialProperties(initialProperties);
    recordSelectionTiming("setSource.begin");
    m_view->setSource(
        QUrl(QString::fromLatin1(kToolbarSource)));
    recordSelectionTiming("setSource.end");

    if (m_view->status() == QQuickView::Error) {
        for (const auto& error : m_view->errors())
            qWarning() << "QmlFloatingToolbar QML error:" << error.toString();
    }

    m_rootItem = m_view->rootObject();
    if (m_rootItem) {
        applyAppearance();
    }

    m_cursorSurfaceId = CursorSurfaceSupport::registerManagedSurface(
        m_view, QStringLiteral("QmlFloatingToolbar"));
    m_cursorOwnerId = CursorSurfaceSupport::defaultOwnerId(QStringLiteral("QmlFloatingToolbar"));

    m_overflow = std::make_unique<ToolbarOverflowPopup>(m_viewModel, m_view);
    m_overflow->setCursorOwnerId(m_cursorOwnerId);
    m_overflow->setKeepOpenTest([this](const QPoint& globalPos) {
        auto* more = m_rootItem ? m_rootItem->findChild<QQuickItem*>(QStringLiteral("toolbarMoreButton")) : nullptr;
        if (!more || !m_view) return false;
        const QRectF moreRect = more->mapRectToItem(m_rootItem, more->boundingRect());
        return moreRect.contains(QPointF(globalPos - m_view->position()));
    });
    connect(m_overflow.get(), &ToolbarOverflowPopup::closed, this, [this] {
        if (auto* more = m_rootItem ? m_rootItem->findChild<QQuickItem*>(QStringLiteral("toolbarMoreButton")) : nullptr)
            more->forceActiveFocus(Qt::PopupFocusReason);
        emit overflowVisibilityChanged();
    });

    if (m_rootItem)
        setupConnections();
    recordSelectionTiming("ensureView.end");
}

void QmlFloatingToolbar::applyAppearance()
{
    if (!m_rootItem) {
        return;
    }

    m_rootItem->setProperty("iconPalette",
                            static_cast<int>(m_appearance.iconPalette));
    if (m_appearance.iconNormalColor.isValid()) {
        m_rootItem->setProperty("iconNormalColor", m_appearance.iconNormalColor);
    }
    if (m_appearance.iconActionColor.isValid()) {
        m_rootItem->setProperty("iconActionColor", m_appearance.iconActionColor);
    }
    if (m_appearance.iconCancelColor.isValid()) {
        m_rootItem->setProperty("iconCancelColor", m_appearance.iconCancelColor);
    }
    if (m_appearance.iconActiveColor.isValid()) {
        m_rootItem->setProperty("iconActiveColor", m_appearance.iconActiveColor);
    }
}

void QmlFloatingToolbar::ensureTooltipView()
{
    if (m_tooltipView)
        return;

    m_tooltipView = QmlOverlayManager::instance().createParentOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/components/RecordingTooltip.qml")));
    m_tooltipView->setFlag(Qt::WindowDoesNotAcceptFocus, true);
    m_tooltipView->setResizeMode(QQuickView::SizeRootObjectToView);
    m_tooltipView->setFlag(Qt::WindowTransparentForInput, true);

    if (m_tooltipView->status() == QQuickView::Error) {
        for (const auto& error : m_tooltipView->errors())
            qWarning() << "QmlFloatingToolbar tooltip QML error:" << error.toString();
    }

    m_tooltipRootItem = m_tooltipView->rootObject();
}

void QmlFloatingToolbar::setupConnections()
{
    if (!m_rootItem)
        return;

    auto connectOrWarn = [this](const char* signal, const char* slot, const char* description) {
        if (!connect(m_rootItem, signal, this, slot))
            qWarning() << "QmlFloatingToolbar: failed to connect" << description;
    };

    connectOrWarn(SIGNAL(buttonHovered(int,double,double,double,double)),
                  SLOT(onButtonHovered(int,double,double,double,double)),
                  "buttonHovered");
    connectOrWarn(SIGNAL(buttonUnhovered()),
                  SLOT(onButtonUnhovered()),
                  "buttonUnhovered");

    connectOrWarn(SIGNAL(dragStarted()), SLOT(onDragStarted()), "dragStarted");
    connectOrWarn(SIGNAL(dragFinished()), SLOT(onDragFinished()), "dragFinished");
    connectOrWarn(SIGNAL(dragMoved(double,double)),
                  SLOT(onDragMoved(double,double)),
                  "dragMoved");
    connectOrWarn(SIGNAL(overflowRequested(double,double,double,double)),
                  SLOT(onOverflowRequested(double,double,double,double)), "overflowRequested");
    if (auto* vm = qobject_cast<ToolbarViewModelBase*>(m_viewModel)) {
        connect(vm, &ToolbarViewModelBase::suggestionsRequested, this, &QmlFloatingToolbar::hideTooltip);
        // Recompute overflow when the active tool or available buttons change.
        auto relayout = [this] {
            if (!m_overflowBounds.isEmpty()) applyOverflowLayout(m_overflowBounds);
        };
        connect(vm, &ToolbarViewModelBase::activeToolChanged, this, relayout);
        connect(vm, &ToolbarViewModelBase::overflowKeepToolChanged, this, relayout);
        connect(vm, &ToolbarViewModelBase::buttonsChanged, this, relayout);
        connect(vm, &ToolbarViewModelBase::ocrAvailableChanged, this, relayout);
    }
}

void QmlFloatingToolbar::applyOverflowLayout(const QRect& usableBoundsGlobal)
{
    ensureView();
    auto* vm = qobject_cast<ToolbarViewModelBase*>(m_viewModel);
    if (!m_rootItem || !vm || usableBoundsGlobal.isEmpty()) return;
    const bool boundsChanged = usableBoundsGlobal != m_overflowBounds;
    m_overflowBounds = usableBoundsGlobal;
    QVariantList available;
    for (const auto& b : vm->buttons())
        if (!b.toMap().value("isOCR").toBool() || vm->ocrAvailable()) available.append(b);
    const ToolbarLayoutMetrics metrics{
        m_rootItem->property("buttonWidth").toInt(), m_rootItem->property("buttonSpacing").toInt(),
        m_rootItem->property("separatorWidth").toInt(), m_rootItem->property("margin").toInt(),
        m_rootItem->property("dragHandleWidth").toInt(), m_rootItem->property("contentSpacing").toInt(),
        m_rootItem->property("groupGap").toInt()};
    const auto layout = computeToolbarOverflow(available, usableBoundsGlobal.width(),
                                               vm->activeTool(), metrics,
                                               vm->overflowKeepTool());
    if (m_overflow && (boundsChanged
            || m_rootItem->property("overflowButtons").toList() != layout.overflowButtons))
        m_overflow->hide();
    m_rootItem->setProperty("displayButtons", layout.visibleButtons);
    m_rootItem->setProperty("overflowButtons", layout.overflowButtons);
    m_rootItem->setProperty("showDragHandle", layout.showDragHandle);
    m_rootItem->setProperty("constrainedWidth", layout.width);
    const QSize size(layout.width, m_rootItem->property("barHeight").toInt());
    if (m_view->size() != size) m_view->resize(size);
}

void QmlFloatingToolbar::onOverflowRequested(double x, double y, double width, double height)
{
    if (!m_view || !m_rootItem || !m_overflow) return;
    const QVariantList buttons = m_rootItem->property("overflowButtons").toList();
    if (buttons.isEmpty()) return;
    hideTooltip();
    const QRect anchor(m_view->position() + QPoint(qRound(x), qRound(y)),
                       QSize(qRound(width), qRound(height)));
    m_overflow->toggle(buttons, anchor, m_overflowBounds);
    emit overflowVisibilityChanged();
}

QRect QmlFloatingToolbar::overflowGeometry() const
{
    if (!m_overflow || !m_overflow->isVisible() || !m_overflow->window()) return {};
    return m_overflow->window()->frameGeometry();
}

void QmlFloatingToolbar::applyPlatformWindowFlags()
{
#ifdef Q_OS_MACOS
    if (!m_view)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_view->winId());
    if (!view)
        return;

    NSWindow* window = [view window];
    if (!window)
        return;

    // Set toolbar one level above parent so it stays visible over fullscreen widgets
    // (e.g., RegionSelector at kCGScreenSaverWindowLevel covers entire screen)
    NSInteger targetLevel = NSFloatingWindowLevel;
    if (m_parentWidget) {
        NSView* parentView = reinterpret_cast<NSView*>(m_parentWidget->winId());
        if (parentView) {
            NSWindow* parentWindow = [parentView window];
            if (parentWindow) {
                targetLevel = qMax(targetLevel, [parentWindow level] + 1);
            }
        }
    }
    [window setLevel:targetLevel];
    [window setHidesOnDeactivate:NO];
    [window setSharingType:NSWindowSharingNone];

    if ([window isKindOfClass:[NSPanel class]]) {
        [(NSPanel*)window setBecomesKeyOnlyIfNeeded:YES];
    }

    NSUInteger mask = [window styleMask];
    mask &= ~NSWindowStyleMaskResizable;
    [window setStyleMask:mask];
#endif

    QmlOverlayManager::applyShownOverlayWindowPolicy(m_view);
}

void QmlFloatingToolbar::applyTooltipWindowFlags()
{
#ifdef Q_OS_MACOS
    if (!m_tooltipView)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_tooltipView->winId());
    if (!view)
        return;

    NSWindow* window = [view window];
    if (!window)
        return;

    NSInteger targetLevel = NSPopUpMenuWindowLevel;
    if (m_view) {
        NSView* toolbarNsView = reinterpret_cast<NSView*>(m_view->winId());
        if (toolbarNsView) {
            NSWindow* toolbarWindow = [toolbarNsView window];
            if (toolbarWindow) {
                targetLevel = qMax<NSInteger>(targetLevel, [toolbarWindow level] + 1);
            }
        }
    }

    [window setLevel:targetLevel];
    [window setHidesOnDeactivate:NO];
    [window setIgnoresMouseEvents:YES];
    [window setHasShadow:YES];
    [window setSharingType:NSWindowSharingNone];
#endif
}

// ── Show / Hide / Close ──

void QmlFloatingToolbar::show()
{
    recordSelectionTiming("show.begin");
    ensureView();

    if (!m_rootItem)
        return;

    recordSelectionTiming("syncTransientParent.begin");
    syncTransientParent();
    recordSelectionTiming("syncTransientParent.end");
    const QSize resolvedSize = sizeHint();
    if (!resolvedSize.isEmpty() && m_view->size() != resolvedSize) {
        m_view->resize(resolvedSize);
    }

    recordSelectionTiming("nativeShow.begin");
    m_view->show();
    recordSelectionTiming("nativeShow.end");
    applyPlatformWindowFlags();
    QmlOverlayManager::enableNativeShadow(m_view);
    m_view->raise();
    syncCursorSurface();
    recordSelectionTiming("show.end");
    // Render callbacks retain their own timing state until the first frame.
    // Later hide/show cycles must not reuse this release timestamp.
    m_selectionTiming.reset();
}

void QmlFloatingToolbar::prewarm()
{
    ensureView();

    if (!m_rootItem) {
        return;
    }

    syncTransientParent();
    const QSize resolvedSize = sizeHint();
    if (!resolvedSize.isEmpty() && m_view->size() != resolvedSize) {
        m_view->resize(resolvedSize);
    }

#ifdef Q_OS_LINUX
    m_view->create();
#endif
}

bool QmlFloatingToolbar::hasKeyboardFocus() const
{
    return isVisible() && m_rootItem && m_rootItem->property("keyboardActive").toBool();
}

void QmlFloatingToolbar::clearKeyboardFocus()
{
    if (m_rootItem)
        m_rootItem->setProperty("keyboardButton", m_rootItem->property("noKeyboardButton"));
}

bool QmlFloatingToolbar::handleNavigationKey(QKeyEvent* event)
{
    if (!isVisible() || !m_rootItem) return false;

    const int key = event->key();
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    const bool tab = (key == Qt::Key_Tab || key == Qt::Key_Backtab)
        && (mods == Qt::NoModifier || mods == Qt::ShiftModifier);
    if (!tab && (!hasKeyboardFocus() || mods != Qt::NoModifier)) return false;

    switch (key) {
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
    case Qt::Key_Left:
    case Qt::Key_Right: {
        // Tab leaves at either end; arrows stay inside and wrap.
        const bool backwards = key == Qt::Key_Backtab || key == Qt::Key_Left || mods == Qt::ShiftModifier;
        if (m_overflow) m_overflow->hide();
        QMetaObject::invokeMethod(m_rootItem, "moveKeyboardFocus",
                                  Q_ARG(QVariant, backwards ? -1 : 1), Q_ARG(QVariant, !tab));
        break;
    }
    case Qt::Key_Escape:
        clearKeyboardFocus();
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        // Accept first: the action can close the host.
        event->accept();
        if (!event->isAutoRepeat())
            QMetaObject::invokeMethod(m_rootItem, "activateKeyboardButton");
        return true;
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
        return false; // Keep focus while a combination such as Shift+Tab starts.
    default:
        clearKeyboardFocus();
        return false;
    }
    event->accept();
    return true;
}

void QmlFloatingToolbar::hide()
{
    clearKeyboardFocus();
    if (m_overflow) m_overflow->hide();
    hideTooltip();
    if (m_view) {
        m_view->hide();
        m_view->unsetCursor();
    }
    CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
    if (m_parentWidget) {
        QTimer::singleShot(0, this, [this]() {
            CursorSurfaceSupport::restoreWidgetCursorIfPointerOver(m_parentWidget);
        });
    }
}

void QmlFloatingToolbar::close()
{
    if (m_overflow) m_overflow->hide();
    hideTooltip();
    if (m_view) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->removeEventFilter(this);
        m_view->unsetCursor();
    }
    if (m_parentWidget) {
        QTimer::singleShot(0, this, [this]() {
            CursorSurfaceSupport::restoreWidgetCursorIfPointerOver(m_parentWidget);
        });
    }
    releaseView();
    destroyQuickView(m_tooltipView, m_tooltipRootItem);
}

bool QmlFloatingToolbar::isVisible() const
{
    return m_view && m_view->isVisible();
}

QRect QmlFloatingToolbar::geometry() const
{
    if (!m_view)
        return QRect();
    return QRect(m_view->position(), m_view->size());
}

int QmlFloatingToolbar::width() const
{
    return m_view ? m_view->width() : 0;
}

int QmlFloatingToolbar::height() const
{
    return m_view ? m_view->height() : 0;
}

QWindow* QmlFloatingToolbar::window() const
{
    return m_view;
}

QWindow* QmlFloatingToolbar::tooltipWindow() const
{
    return m_tooltipView;
}

void QmlFloatingToolbar::setParentWidget(QWidget* parent)
{
    m_parentWidget = parent;
    syncTransientParent();
}

QSize QmlFloatingToolbar::sizeHint()
{
    ensureView();
    if (!m_view) {
        return {};
    }

    QSize size = m_view->size();
    if (!size.isEmpty()) {
        return size;
    }

    if (!m_rootItem) {
        return size;
    }

    size = QSize(qRound(m_rootItem->width()), qRound(m_rootItem->height()));
    if (size.isEmpty()) {
        size = QSize(qRound(m_rootItem->implicitWidth()), qRound(m_rootItem->implicitHeight()));
    }
    if (!size.isEmpty()) {
        m_view->resize(size);
    }
    return size;
}

void QmlFloatingToolbar::syncTransientParent()
{
    if (!m_view) {
        return;
    }

    QWidget* hostWindow = m_parentWidget ? m_parentWidget->window() : nullptr;
    if (hostWindow && hostWindow->windowHandle()) {
        m_view->setTransientParent(hostWindow->windowHandle());
    } else {
        m_view->setTransientParent(nullptr);
    }

    // Owner/transient changes on Windows can reintroduce native caption bits.
    // Reapply frameless tool-window styles after every parent sync.
    QmlOverlayManager::applyShownOverlayWindowPolicy(m_view);
    if (m_view->isVisible()) {
        applyPlatformWindowFlags();
    }
}

// ── Positioning ──

void QmlFloatingToolbar::positionForSelection(const QRect& selectionRect,
                                              int viewportWidth, int viewportHeight,
                                              HorizontalAlignment alignment,
                                              const QRect& avoidRect)
{
    ensureView();
    if (!m_view)
        return;

    // Use the same work area as the options strip. In particular, X11 window
    // managers can move a toolbar out of a reserved panel/dock area after show().
    const QPoint globalOrigin = m_parentWidget
        ? m_parentWidget->mapToGlobal(QPoint()) : QPoint();
    QRect viewport(0, 0, viewportWidth, viewportHeight);
    if (QScreen* screen = QGuiApplication::screenAt(viewport.center() + globalOrigin)) {
        const QRect available = viewport.intersected(
            screen->availableGeometry().translated(-globalOrigin));
        if (!available.isEmpty()) {
            viewport = available;
        }
    }
    applyOverflowLayout(insetViewportRect(viewport, kToolbarPlacementViewportInset)
                            .translated(globalOrigin));

    const int w = m_view->width();
    const int h = m_view->height();
    const QPoint topLeft = resolveTopLeftForSelection(
        selectionRect,
        QSize(w, h),
        viewport,
        alignment,
        avoidRect);

    // Convert from widget-local to screen coordinates if we have a parent widget
    QPoint screenPos = topLeft;
    if (m_parentWidget) {
        screenPos = m_parentWidget->mapToGlobal(topLeft);
    }

    if (m_view->position() != screenPos) {
        m_view->setPosition(screenPos);
    }
    syncCursorSurface();
}

QPoint QmlFloatingToolbar::resolveTopLeftForSelection(const QRect& selectionRect,
                                                      const QSize& toolbarSize,
                                                      const QRect& viewportRect,
                                                      HorizontalAlignment alignment,
                                                      const QRect& avoidRect)
{
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return clampTopLeftToRect(
            QPoint(),
            toolbarSize,
            insetViewportRect(viewportRect, kToolbarPlacementViewportInset));
    }

    const QRect boundedViewport = insetViewportRect(viewportRect, kToolbarPlacementViewportInset);
    const QRect normalizedSelectionRect = selectionRect.normalized();
    const QRect normalizedAvoidRect = avoidRect.isValid() && !avoidRect.isEmpty()
        ? avoidRect.normalized()
        : QRect();
    const QRect obstructionRect = normalizedAvoidRect.isValid()
        ? normalizedSelectionRect.united(normalizedAvoidRect)
        : normalizedSelectionRect;
    const QRect safeRect = insideSafeRect(normalizedSelectionRect);
    const int width = qMax(1, toolbarSize.width());
    const int height = qMax(1, toolbarSize.height());

    const int outsidePreferredX = clampTopLeftToRect(
        QPoint(preferredSelectionX(normalizedSelectionRect, toolbarSize, alignment),
               boundedViewport.top()),
        toolbarSize,
        boundedViewport).x();
    const int insidePreferredX = safeRect.isValid()
        ? clampTopLeftToRect(
            QPoint(preferredSelectionX(normalizedSelectionRect, toolbarSize, alignment),
                   safeRect.top()),
            toolbarSize,
            safeRect).x()
        : preferredSelectionX(normalizedSelectionRect, toolbarSize, alignment);

    const SelectionToolbarCandidate outsideBelow = buildSelectionToolbarCandidate(
        SelectionToolbarCandidateKind::OutsideBelowRight,
        QPoint(outsidePreferredX, normalizedSelectionRect.bottom() + kToolbarPlacementMargin),
        toolbarSize,
        boundedViewport,
        normalizedSelectionRect,
        safeRect,
        normalizedAvoidRect,
        obstructionRect);
    if (isCleanOutsideCandidate(outsideBelow, boundedViewport, obstructionRect)) {
        return outsideBelow.rect.topLeft();
    }

    if (canShareTopRowWithAvoidRect(normalizedAvoidRect, normalizedSelectionRect)) {
        const SelectionToolbarCandidate outsideSharedRow = buildSelectionToolbarCandidate(
            SelectionToolbarCandidateKind::OutsideAboveSharedRowRight,
            QPoint(
                qMax(
                    preferredSelectionX(normalizedSelectionRect, toolbarSize, alignment),
                    normalizedAvoidRect.right() + 1 + kToolbarPlacementMargin),
                normalizedAvoidRect.top() + (normalizedAvoidRect.height() - height) / 2),
            toolbarSize,
            boundedViewport,
            normalizedSelectionRect,
            safeRect,
            normalizedAvoidRect,
            obstructionRect);
        if (isCleanOutsideCandidate(outsideSharedRow, boundedViewport, obstructionRect)) {
            return outsideSharedRow.rect.topLeft();
        }
    }

    const SelectionToolbarCandidate outsideAbove = buildSelectionToolbarCandidate(
        SelectionToolbarCandidateKind::OutsideAboveRight,
        QPoint(outsidePreferredX, obstructionRect.top() - height - kToolbarPlacementMargin),
        toolbarSize,
        boundedViewport,
        normalizedSelectionRect,
        safeRect,
        normalizedAvoidRect,
        obstructionRect);
    if (isCleanOutsideCandidate(outsideAbove, boundedViewport, obstructionRect)) {
        return outsideAbove.rect.topLeft();
    }

    const SelectionToolbarCandidate insideBottom = buildSelectionToolbarCandidate(
        SelectionToolbarCandidateKind::InsideBottomRight,
        QPoint(insidePreferredX,
               normalizedSelectionRect.bottom() + 1 - kToolbarPlacementInsideInset - height),
        toolbarSize,
        boundedViewport,
        normalizedSelectionRect,
        safeRect,
        normalizedAvoidRect,
        obstructionRect);
    if (isCleanInsideCandidate(insideBottom, boundedViewport, safeRect)) {
        return insideBottom.rect.topLeft();
    }

    const SelectionToolbarCandidate insideTop = buildSelectionToolbarCandidate(
        SelectionToolbarCandidateKind::InsideTopRight,
        QPoint(insidePreferredX, normalizedSelectionRect.top() + kToolbarPlacementInsideInset),
        toolbarSize,
        boundedViewport,
        normalizedSelectionRect,
        safeRect,
        normalizedAvoidRect,
        obstructionRect);
    if (isCleanInsideCandidate(insideTop, boundedViewport, safeRect)) {
        return insideTop.rect.topLeft();
    }

    const std::array<SelectionToolbarCandidate, 4> candidates{
        outsideBelow,
        outsideAbove,
        insideBottom,
        insideTop,
    };

    const SelectionToolbarCandidate* bestCandidate = &candidates.front();
    for (const SelectionToolbarCandidate& candidate : candidates) {
        if (isBetterFallbackCandidate(candidate, *bestCandidate)) {
            bestCandidate = &candidate;
        }
    }

    return bestCandidate->rect.topLeft();
}

void QmlFloatingToolbar::positionAt(int centerX, int bottomY)
{
    ensureView();
    if (!m_view)
        return;

    const int w = m_view->width();
    const int h = m_view->height();

    QPoint pos(centerX - w / 2, bottomY - h);

    if (m_parentWidget) {
        pos = m_parentWidget->mapToGlobal(pos);
    }

    if (m_view->position() != pos) {
        m_view->setPosition(pos);
    }
    syncCursorSurface();
}

void QmlFloatingToolbar::setPosition(const QPoint& pos)
{
    ensureView();
    if (!m_view) {
        return;
    }

    const QSize resolvedSize = sizeHint();
    if (!resolvedSize.isEmpty() && m_view->size() != resolvedSize) {
        m_view->resize(resolvedSize);
    }

    if (m_view->position() != pos) {
        m_view->setPosition(pos);
    }
    syncCursorSurface();
}

void QmlFloatingToolbar::setDragBounds(const QList<QRect>& bounds)
{
    m_dragBounds = bounds;
}

void QmlFloatingToolbar::clearDragBounds()
{
    m_dragBounds.clear();
}

QPoint QmlFloatingToolbar::clampTopLeftToBounds(const QPoint& desiredTopLeft,
                                                const QSize& windowSize,
                                                const QList<QRect>& bounds)
{
    QPoint bestPosition = desiredTopLeft;
    qint64 bestDistance = std::numeric_limits<qint64>::max();
    bool foundBounds = false;

    const QSize normalizedSize(qMax(1, windowSize.width()), qMax(1, windowSize.height()));
    const QPoint desiredCenter(
        desiredTopLeft.x() + normalizedSize.width() / 2,
        desiredTopLeft.y() + normalizedSize.height() / 2);

    for (const QRect& boundsRect : bounds) {
        if (!boundsRect.isValid()) {
            continue;
        }

        const qint64 distance = squaredDistanceToRect(desiredCenter, boundsRect);
        if (!foundBounds || distance < bestDistance) {
            bestDistance = distance;
            bestPosition = clampTopLeftToRect(desiredTopLeft, normalizedSize, boundsRect);
            foundBounds = true;

            if (distance == 0) {
                break;
            }
        }
    }

    return foundBounds ? bestPosition : desiredTopLeft;
}

void QmlFloatingToolbar::syncCursorSurface(const CursorStyleSpec* explicitStyle)
{
    if (!m_view || m_cursorSurfaceId.isEmpty() || m_cursorOwnerId.isEmpty()) {
        return;
    }

    if (!m_view->isVisible()) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->unsetCursor();
        return;
    }

    const QRect bounds(m_view->position(), m_view->size());
    if (!bounds.contains(QCursor::pos())) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->unsetCursor();
        return;
    }

    cancelParentCursorRestore();

    const CursorStyleSpec dragStyle = CursorStyleSpec::fromShape(Qt::ClosedHandCursor);
    const CursorStyleSpec* resolvedStyle = explicitStyle ? explicitStyle
                                                         : (m_isDragging ? &dragStyle : nullptr);
    CursorSurfaceSupport::syncWindowSurface(
        m_view, m_cursorSurfaceId, m_cursorOwnerId, CursorRequestSource::Overlay, resolvedStyle);
}

void QmlFloatingToolbar::cancelParentCursorRestore()
{
    ++m_parentCursorRestoreToken;
}

void QmlFloatingToolbar::scheduleParentCursorRestore()
{
    if (!m_parentWidget) {
        return;
    }

    const quint64 token = ++m_parentCursorRestoreToken;
    QTimer::singleShot(0, this, [this, token]() {
        attemptParentCursorRestore(token, kParentCursorRestoreMaxAttempts);
    });
}

void QmlFloatingToolbar::attemptParentCursorRestore(quint64 token, int remainingAttempts)
{
    if (token != m_parentCursorRestoreToken || !m_parentWidget) {
        return;
    }

    const bool pointerStillWithinToolbar =
        m_view &&
        m_view->isVisible() &&
        QRect(m_view->position(), m_view->size()).contains(QCursor::pos());
    if (pointerStillWithinToolbar) {
        if (remainingAttempts > 0) {
            QTimer::singleShot(kParentCursorRestoreRetryDelayMs, this, [this, token, remainingAttempts]() {
                attemptParentCursorRestore(token, remainingAttempts - 1);
            });
        }
        return;
    }

    CursorSurfaceSupport::restoreWidgetCursorIfPointerOver(m_parentWidget);
}

// ── Event filter (cursor management) ──

bool QmlFloatingToolbar::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == m_view && event->type() == QEvent::PlatformSurface) {
        const auto* surfaceEvent = static_cast<QPlatformSurfaceEvent*>(event);
        if (surfaceEvent->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated) {
            recordSelectionTiming("nativeSurface.created");
        }
    }
    if (obj == m_view) {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
            emit geometryChanged();
            syncCursorSurface();
            break;
        case QEvent::Enter:
        case QEvent::HoverEnter:
        case QEvent::HoverMove:
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::Show:
            syncCursorSurface();
            break;
        case QEvent::Leave:
        case QEvent::Hide:
        case QEvent::Close:
            hideTooltip();
            CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
            m_view->unsetCursor();
            scheduleParentCursorRestore();
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(obj, event);
}

// ── Tooltip management ──

void QmlFloatingToolbar::onButtonHovered(int buttonId, double anchorX, double anchorY,
                                         double anchorW, double anchorH)
{
    if (!m_view || !m_viewModel)
        return;

    syncCursorSurface();

    // Find tooltip text from ViewModel's button list
    QString tip;
    QVariantList buttons = m_viewModel->property("buttons").toList();
    for (const auto& btn : buttons) {
        QVariantMap map = btn.toMap();
        if (map["id"].toInt() == buttonId) {
            tip = map["tooltip"].toString();
            if (m_viewModel->property("suggestedTools").toList().contains(buttonId))
                tip += QStringLiteral(" · ") + tr("Right-click for actions") + QStringLiteral(" (Shift+F10)");
            break;
        }
    }

    if (tip.isEmpty()) {
        hideTooltip();
        return;
    }

    QPoint globalPos(m_view->x() + qRound(anchorX),
                     m_view->y() + qRound(anchorY));
    QRect anchorRect(globalPos, QSize(qRound(anchorW), qRound(anchorH)));

    showTooltip(tip, anchorRect);
}

void QmlFloatingToolbar::onButtonUnhovered()
{
    hideTooltip();
}

void QmlFloatingToolbar::showTooltip(const QString& text, const QRect& anchorRect)
{
    ensureTooltipView();
    if (!m_tooltipView || !m_tooltipRootItem || !m_view)
        return;

    const quint64 requestId = ++m_tooltipRequestId;
    m_tooltipRootItem->setProperty("tooltipText", text);
    m_tooltipRootItem->polish();

    QTimer::singleShot(0, this, [this, requestId, anchorRect]() {
        if (requestId != m_tooltipRequestId || !m_tooltipView || !m_tooltipRootItem || !m_view)
            return;

        const int tipWidth = qMax(1, qCeil(m_tooltipRootItem->implicitWidth()));
        const int tipHeight = qMax(1, qCeil(m_tooltipRootItem->implicitHeight()));
        const QPoint anchorCenter = anchorRect.center();
        const int barTop = m_view->y();

        auto positionTooltip = [this, tipWidth, tipHeight](const QPoint& anchorEdge, bool above) {
            int x = anchorEdge.x() - tipWidth / 2;
            int y = above ? anchorEdge.y() - tipHeight - 6 : anchorEdge.y() + 6;

            if (QScreen* screen = QGuiApplication::screenAt(anchorEdge)) {
                const QRect bounds = screen->availableGeometry();
                x = qBound(bounds.left() + 5, x, bounds.right() - tipWidth - 5);
            }

            m_tooltipView->setGeometry(x, y, tipWidth, tipHeight);
        };

        positionTooltip(QPoint(anchorCenter.x(), barTop), true);
        m_tooltipView->show();
        applyTooltipWindowFlags();
        m_tooltipView->raise();

        // Fallback: if above goes off screen, show below
        QScreen* screen = QGuiApplication::screenAt(anchorCenter);
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        if (screen) {
            const QRect bounds = screen->availableGeometry();
            const QRect tipGeom = m_tooltipView->geometry();
            if (tipGeom.top() < bounds.top() + 5) {
                const int barBottom = m_view->y() + m_view->height();
                positionTooltip(QPoint(anchorCenter.x(), barBottom), false);
            }
        }
    });
}

void QmlFloatingToolbar::hideTooltip()
{
    ++m_tooltipRequestId;
    if (m_tooltipView)
        m_tooltipView->hide();
}

// ── Drag handling ──

void QmlFloatingToolbar::onDragStarted()
{
    m_isDragging = true;
    if (m_view)
        m_dragStartViewPos = m_view->position();
    m_dragStartCursorPos = QCursor::pos();
    hideTooltip();
    syncCursorSurface();
    emit dragStarted();
}

void QmlFloatingToolbar::onDragFinished()
{
    m_isDragging = false;
    QTimer::singleShot(0, this, [this]() {
        const CursorStyleSpec idleStyle = CursorStyleSpec::fromShape(Qt::ArrowCursor);
        syncCursorSurface(&idleStyle);
        if (m_parentWidget) {
            CursorSurfaceSupport::restoreWidgetCursorIfPointerOver(m_parentWidget);
        }
    });
    emit dragFinished();
}

void QmlFloatingToolbar::onDragMoved(double deltaX, double deltaY)
{
    Q_UNUSED(deltaX)
    Q_UNUSED(deltaY)

    if (!m_view || !m_isDragging)
        return;

    QPoint newPos = m_dragStartViewPos + (QCursor::pos() - m_dragStartCursorPos);

    if (!m_dragBounds.isEmpty()) {
        newPos = clampTopLeftToBounds(newPos, m_view->size(), m_dragBounds);
    } else {
        QScreen* screen = QGuiApplication::screenAt(
            newPos + QPoint(m_view->width() / 2, m_view->height() / 2));
        if (screen) {
            const QRect screenGeom = screen->geometry();
            newPos.setX(qBound(screenGeom.left(), newPos.x(), screenGeom.right() - m_view->width()));
            newPos.setY(qBound(screenGeom.top(), newPos.y(), screenGeom.bottom() - m_view->height()));
        }
    }

    m_view->setPosition(newPos);
    syncCursorSurface();
    hideTooltip();
    const QPoint cursorDelta = QCursor::pos() - m_dragStartCursorPos;
    emit dragMoved(cursorDelta.x(), cursorDelta.y());
}

} // namespace SnapTray
