#include "region/CaptureChromeWindow.h"

#include "region/CapturePerfRecorder.h"
#include "region/CaptureShortcutHintsOverlay.h"
#include "region/SelectionDirtyRegionPlanner.h"
#include "region/SelectionStateManager.h"
#include "annotations/AnnotationLayer.h"
#include "tools/ToolManager.h"
#include "LoadingSpinnerRenderer.h"
#include "platform/WindowLevel.h"

#include <QPaintEvent>
#include <QPainter>
#include <QShowEvent>

namespace {

constexpr int kActiveVisualRepaintPadding = 2;
constexpr Qt::WindowFlags kStandaloneFlags = Qt::Tool | Qt::FramelessWindowHint |
    Qt::WindowStaysOnTopHint | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint;

bool preferNativeLayeredBackend()
{
#if defined(Q_OS_WIN) && !defined(QT_NO_DEBUG_OUTPUT)
    return qEnvironmentVariableIntValue("SNAPTRAY_CAPTURE_NATIVE_WINDOWS") > 0;
#else
    return false;
#endif
}

QRect activeVisualRect(RegionPainter& painter,
                       const QRect& selectionRect,
                       bool hasActiveSelection,
                       const QRect& highlightedWindowRect)
{
    const QRect activeRect = hasActiveSelection
        ? selectionRect.normalized()
        : highlightedWindowRect.normalized();
    if (!activeRect.isValid() || activeRect.isEmpty()) {
        return {};
    }

    const QRect visualRect = painter.getWindowHighlightVisualRect(activeRect);
    if (!visualRect.isValid() || visualRect.isEmpty()) {
        return visualRect;
    }

    return visualRect.adjusted(-kActiveVisualRepaintPadding,
                               -kActiveVisualRepaintPadding,
                               kActiveVisualRepaintPadding,
                               kActiveVisualRepaintPadding);
}

QRect spinnerRect(const LoadingSpinnerRenderer* spinner,
                  bool showBusySpinner,
                  const QPoint& center)
{
    if (!spinner || !showBusySpinner) {
        return {};
    }

    return spinner->bounds(center);
}

QRect shortcutHintsRect(const CaptureShortcutHintsOverlay* overlay,
                        bool showShortcutHints,
                        const QSize& viewportSize)
{
    if (!overlay || !showShortcutHints) {
        return {};
    }

    return overlay->repaintRectForViewport(viewportSize);
}

} // namespace

namespace snaptray::region {

CaptureChromeDirtyReason captureChromeDirtyReasonForToolPreview(
    bool pencilToolActive,
    const QRegion& previewDirtyRegion)
{
    return pencilToolActive && !previewDirtyRegion.isEmpty()
        ? CaptureChromeDirtyReason::PencilPreview
        : CaptureChromeDirtyReason::Scene;
}

void CaptureChromePendingDirtyRegions::add(const QRegion& region,
                                           CaptureChromeDirtyReason reason)
{
    if (reason == CaptureChromeDirtyReason::PencilPreview) {
        pencilPreview += region;
    } else if (reason == CaptureChromeDirtyReason::BusySpinner) {
        busySpinner += region;
    } else {
        scene += region;
    }
}

void CaptureChromePendingDirtyRegions::clear()
{
    scene = QRegion();
    pencilPreview = QRegion();
    busySpinner = QRegion();
}

CaptureChromePendingDirtyRegions CaptureChromePendingDirtyRegions::take()
{
    CaptureChromePendingDirtyRegions pending = *this;
    clear();
    return pending;
}

QRegion planCaptureChromeDirtyRegion(const CaptureChromeDirtyRegionPlanInput& input)
{
    const QRegion fullRegion(input.windowRect);
    if (input.forceFullRepaint) {
        return fullRegion;
    }

    if (input.conservativeStateCompositing) {
        // Selection and annotation transitions need a full clear. Hover
        // targets have no active selection and include both complete bounds.
        if (input.hoverOnly && input.sceneDirtyRegion.isEmpty() &&
            !input.stateDirtyRegion.isEmpty()) {
            return (input.stateDirtyRegion + input.previewDirtyRegion +
                    input.spinnerDirtyRegion).intersected(fullRegion);
        }
        if (input.renderStateChanged ||
            !input.sceneDirtyRegion.isEmpty() ||
            !input.stateDirtyRegion.isEmpty()) {
            return fullRegion;
        }

        return (input.previewDirtyRegion + input.spinnerDirtyRegion).intersected(fullRegion);
    }

    QRegion dirtyRegion = input.sceneDirtyRegion;
    dirtyRegion += input.previewDirtyRegion;
    dirtyRegion += input.spinnerDirtyRegion;
    dirtyRegion += input.stateDirtyRegion;
    return dirtyRegion.intersected(fullRegion);
}

QRegion planCaptureChromeDirtyRegionForCurrentPlatform(
    CaptureChromeDirtyRegionPlanInput input)
{
#ifdef Q_OS_WIN
    input.conservativeStateCompositing = true;
#else
    input.conservativeStateCompositing = false;
#endif
    return planCaptureChromeDirtyRegion(input);
}

} // namespace snaptray::region

CaptureChromeWindow::CaptureChromeWindow(QWidget* parent)
    : QWidget(parent, parent ? Qt::WindowFlags{} : kStandaloneFlags)
    , m_regionPainter(this)
    , m_useNativeLayeredBackend(!parent && preferNativeLayeredBackend())
{
    if (m_useNativeLayeredBackend) {
        setAttribute(Qt::WA_NativeWindow);
    }

    if (isWindow()) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    m_regionPainter.setParentWidget(this);
    hide();
}

void CaptureChromeWindow::setSelectionManager(SelectionStateManager* manager)
{
    m_selectionManager = manager;
    m_regionPainter.setSelectionManager(manager);
}

void CaptureChromeWindow::setMultiSelectionController(AnnotationSelectionController* controller)
{
    m_regionPainter.setMultiSelectionController(controller);
}

void CaptureChromeWindow::setAnnotationLayer(AnnotationLayer* layer)
{
    m_annotationLayer = layer;
    m_regionPainter.setAnnotationLayer(layer);
}

void CaptureChromeWindow::setToolManager(ToolManager* manager)
{
    m_toolManager = manager;
    m_regionPainter.setToolManager(manager);
}

void CaptureChromeWindow::setShortcutHintsOverlay(CaptureShortcutHintsOverlay* overlay)
{
    m_shortcutHintsOverlay = overlay;
}

void CaptureChromeWindow::markDirtyRegion(
    const QRegion& region,
    snaptray::region::CaptureChromeDirtyReason reason)
{
    if (region.isEmpty()) {
        return;
    }

    m_pendingDirtyRegions.add(region, reason);
}

void CaptureChromeWindow::syncToHost(QWidget* host,
                                     const QRect& selectionRect,
                                     bool hasActiveSelection,
                                     const QRect& highlightedWindowRect,
                                     qreal devicePixelRatio,
                                     const QSize& backgroundPixels,
                                     int cornerRadius,
                                     int currentTool,
                                     bool showShortcutHints,
                                     LoadingSpinnerRenderer* loadingSpinner,
                                     bool showBusySpinner,
                                     const QPoint& busySpinnerCenter,
                                     bool shouldShow)
{
    snaptray::region::CapturePerfScope perfScope("CaptureChromeWindow.syncToHost");

    const QRect previousSelectionRect = m_selectionRect;
    const bool previousHasActiveSelection = m_hasActiveSelection;
    const QRect previousHighlightedWindowRect = m_highlightedWindowRect;
    QWidget* const previousHost = m_host;
    const qreal previousDevicePixelRatio = m_devicePixelRatio;
    const bool backgroundSizeChanged = m_backgroundPixels != backgroundPixels;
    const int previousCornerRadius = m_cornerRadius;
    const int previousCurrentTool = m_currentTool;
    const bool previousShowShortcutHints = m_showShortcutHints;
    const LoadingSpinnerRenderer* previousLoadingSpinner = m_loadingSpinner;
    const bool previousShowBusySpinner = m_showBusySpinner;
    const QPoint previousBusySpinnerCenter = m_busySpinnerCenter;
    const QRect previousGeometry = geometry();
    const bool wasVisible = isVisible();

    const qreal normalizedDevicePixelRatio =
        devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;

    m_host = host;
    m_selectionRect = selectionRect.normalized();
    m_hasActiveSelection = hasActiveSelection;
    // A live selection takes precedence over hover. Clearing the detector
    // after starting a drag must not invalidate the same highlight twice.
    m_highlightedWindowRect = hasActiveSelection ? QRect() : highlightedWindowRect;
    m_devicePixelRatio = normalizedDevicePixelRatio;
    m_backgroundPixels = backgroundPixels;
    m_cornerRadius = cornerRadius;
    m_currentTool = currentTool;
    m_showShortcutHints = showShortcutHints;
    m_loadingSpinner = loadingSpinner;
    m_showBusySpinner = showBusySpinner;
    m_busySpinnerCenter = busySpinnerCenter;

    if (!m_host || !m_host->isVisible() || !shouldShow || !m_selectionManager) {
        hideOverlay();
        return;
    }

    const QRect target = isWindow()
        ? QRect(m_host->mapToGlobal(QPoint(0, 0)), m_host->size())
        : parentWidget()->rect();
    const bool geometryChanged = previousGeometry != target;
    if (geometryChanged) {
        setGeometry(target);
    }

    bool becameVisible = false;
    if (!isVisible()) {
        show();
        becameVisible = true;
    }

    m_regionPainter.setParentWidget(this);
    m_regionPainter.setDevicePixelRatio(m_devicePixelRatio);
    m_regionPainter.setCornerRadius(m_cornerRadius);

    const snaptray::region::CaptureChromePendingDirtyRegions pendingDirtyRegions =
        m_pendingDirtyRegions.take();

    const bool shortcutHintsChanged = previousShowShortcutHints != m_showShortcutHints;
    const bool broadRenderStateChanged =
        previousHost != m_host ||
        backgroundSizeChanged ||
        !qFuzzyCompare(previousDevicePixelRatio, m_devicePixelRatio) ||
        previousCurrentTool != m_currentTool;
    const bool forceFullRepaint = geometryChanged || becameVisible || !wasVisible ||
        shortcutHintsChanged || broadRenderStateChanged;

    // The first drag frame replaces a hover target or plain dimming.
    // Subsequent drag frames share a transparent interior.
    const bool boundedDrag = !forceFullRepaint &&
        m_hasActiveSelection && m_selectionManager->isSelecting() && m_selectionRect.isValid() &&
        (!previousHasActiveSelection ||
         (previousSelectionRect.isValid() && previousSelectionRect != m_selectionRect)) &&
        previousCornerRadius == m_cornerRadius &&
        m_cornerRadius <= SelectionDirtyRegionPlanner::kSelectionHandleMargin &&
        !previousShowBusySpinner && !m_showBusySpinner &&
        (!m_annotationLayer || m_annotationLayer->isEmpty()) &&
        pendingDirtyRegions.scene.isEmpty() && pendingDirtyRegions.pencilPreview.isEmpty() &&
        pendingDirtyRegions.busySpinner.isEmpty();
    if (boundedDrag) {
        SelectionDirtyRegionPlanner::SelectionDragParams params;
        params.lastSelectionRect = previousHasActiveSelection ? previousSelectionRect : QRect();
        params.currentSelectionRect = m_selectionRect;
        params.viewportSize = size();
        params.devicePixelRatio = m_devicePixelRatio;
        params.ratioLocked = m_selectionManager->aspectRatio() > 0.0;
        auto dirty = SelectionDirtyRegionPlanner().planSelectionDragRegion(params);
        if (!previousHasActiveSelection) {
            dirty += activeVisualRect(m_regionPainter, {}, false, previousHighlightedWindowRect);
        }
        update(dirty);
        return;
    }

    const bool selectionVisualStateChanged =
        previousSelectionRect != m_selectionRect ||
        previousHasActiveSelection != m_hasActiveSelection ||
        previousHighlightedWindowRect != m_highlightedWindowRect ||
        previousCornerRadius != m_cornerRadius;
    const bool spinnerStateChanged =
        previousLoadingSpinner != m_loadingSpinner ||
        previousShowBusySpinner != m_showBusySpinner ||
        previousBusySpinnerCenter != m_busySpinnerCenter;
    const bool renderStateChanged =
        selectionVisualStateChanged || spinnerStateChanged ||
        shortcutHintsChanged || broadRenderStateChanged;

    QRegion stateDirtyRegion;
    if (selectionVisualStateChanged) {
        const QRect oldActiveRect = activeVisualRect(
            m_regionPainter,
            previousSelectionRect,
            previousHasActiveSelection,
            previousHighlightedWindowRect);
        const QRect newActiveRect = activeVisualRect(
            m_regionPainter,
            m_selectionRect,
            m_hasActiveSelection,
            m_highlightedWindowRect);
        if (oldActiveRect.isValid() && !oldActiveRect.isEmpty()) {
            stateDirtyRegion += oldActiveRect;
        }
        if (newActiveRect.isValid() && !newActiveRect.isEmpty()) {
            stateDirtyRegion += newActiveRect;
        }
    }

    if (spinnerStateChanged) {
        const QRect oldSpinnerRect = spinnerRect(
            previousLoadingSpinner,
            previousShowBusySpinner,
            previousBusySpinnerCenter);
        const QRect newSpinnerRect = spinnerRect(
            m_loadingSpinner,
            m_showBusySpinner,
            m_busySpinnerCenter);
        if (oldSpinnerRect.isValid() && !oldSpinnerRect.isEmpty()) {
            stateDirtyRegion += oldSpinnerRect;
        }
        if (newSpinnerRect.isValid() && !newSpinnerRect.isEmpty()) {
            stateDirtyRegion += newSpinnerRect;
        }
    }

    if (shortcutHintsChanged) {
        const QRect oldShortcutHintsRect = shortcutHintsRect(
            m_shortcutHintsOverlay,
            previousShowShortcutHints,
            size());
        const QRect newShortcutHintsRect = shortcutHintsRect(
            m_shortcutHintsOverlay,
            m_showShortcutHints,
            size());
        if (oldShortcutHintsRect.isValid() && !oldShortcutHintsRect.isEmpty()) {
            stateDirtyRegion += oldShortcutHintsRect;
        }
        if (newShortcutHintsRect.isValid() && !newShortcutHintsRect.isEmpty()) {
            stateDirtyRegion += newShortcutHintsRect;
        }
    }

    snaptray::region::CaptureChromeDirtyRegionPlanInput planInput;
    planInput.windowRect = rect();
    planInput.sceneDirtyRegion = pendingDirtyRegions.scene;
    planInput.previewDirtyRegion = pendingDirtyRegions.pencilPreview;
    planInput.spinnerDirtyRegion = pendingDirtyRegions.busySpinner;
    planInput.stateDirtyRegion = stateDirtyRegion;
    planInput.forceFullRepaint = forceFullRepaint;
    planInput.renderStateChanged = renderStateChanged;
    planInput.hoverOnly = !previousHasActiveSelection && !m_hasActiveSelection &&
        previousHighlightedWindowRect != m_highlightedWindowRect &&
        previousCornerRadius == m_cornerRadius && !spinnerStateChanged &&
        previousSelectionRect == m_selectionRect;
    const QRegion dirtyRegion =
        snaptray::region::planCaptureChromeDirtyRegionForCurrentPlatform(planInput);

    if (!dirtyRegion.isEmpty()) {
        update(dirtyRegion);
    }
}

void CaptureChromeWindow::hideOverlay()
{
    m_lastDimensionInfoRect = QRect();
    m_pendingDirtyRegions.clear();
    hide();
}

void CaptureChromeWindow::paintEvent(QPaintEvent* event)
{
    const QRegion dirtyRegion = event ? event->region() : QRegion(rect());
    QPainter painter(this);
    painter.setClipRegion(dirtyRegion);
    if (!m_selectionManager && isWindow()) {
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(dirtyRegion.boundingRect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }

    m_regionPainter.setParentWidget(this);
    m_regionPainter.setHighlightedWindowRect(m_highlightedWindowRect);
    m_regionPainter.setCornerRadius(m_cornerRadius);
    m_regionPainter.setShowSubToolbar(false);
    m_regionPainter.setCurrentTool(m_currentTool);
    m_regionPainter.setDevicePixelRatio(m_devicePixelRatio);
    m_regionPainter.setSelectionPreviewActive(false);
    m_regionPainter.setCaptureChromeActive(false);
    const QRect annotationViewport =
        m_hasActiveSelection
        ? m_selectionRect.adjusted(-64, -64, 64, 64).intersected(rect())
        : QRect();
    m_regionPainter.setAnnotationViewport(annotationViewport);
    m_regionPainter.paint(painter, QPixmap(), dirtyRegion, m_backgroundPixels);
    m_lastDimensionInfoRect = m_regionPainter.lastDimensionInfoRect();

    if (m_showBusySpinner && m_loadingSpinner) {
        m_loadingSpinner->draw(painter, m_busySpinnerCenter);
    }

    if (m_showShortcutHints && m_shortcutHintsOverlay) {
        m_shortcutHintsOverlay->draw(painter, size());
    }

    emit framePainted();
}

void CaptureChromeWindow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    if (!isWindow()) {
        // The background window already handles capture exclusion and input.
        // Calling winId() here would promote this child to a native window.
        return;
    }

    setWindowClickThrough(this, true);
    setWindowFloatingWithoutFocus(this);
    setWindowExcludedFromCapture(this, true);
    setWindowVisibleOnAllWorkspaces(this, true);
    raiseWindowAboveOverlays(this);
    raise();
    snaptray::region::CapturePerfRecorder::recordValue(
        "CaptureChromeWindow.backend",
        m_useNativeLayeredBackend ? QStringLiteral("native-layered-gate")
                                  : QStringLiteral("qt-top-level"));
}
