#pragma once

#include <QCoreApplication>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QEnterEvent>
#include <QImage>
#include <QPainter>
#include <QRegion>

#include "detection/OCRTypes.h"
#include "RegionSelector.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/QmlOverlayPanel.h"
#include "region/CaptureChromeWindow.h"
#include "region/RegionInputHandler.h"
#include "region/MagnifierOverlay.h"
#include "region/SelectionDimmingOverlay.h"
#include "region/SelectionPreviewOverlay.h"
#include "region/SelectionStateManager.h"
#include "region/RegionExportManager.h"
#include "annotations/AnnotationLayer.h"
#include "region/StaticCaptureBackgroundWindow.h"

class RegionSelectorTestAccess
{
public:
    using TraceProbe = RegionSelector::RegionSelectorTraceProbe;
    static void setExportInProgress(RegionSelector& selector, bool busy)
    {
        selector.m_exportInProgress = busy;
    }

    static void showOCRResult(RegionSelector& selector, const QString& text)
    {
        OCRResult result;
        result.success = true;
        result.text = text;
        selector.showOCRResultDialog(result);
    }

    static void setCutoutProvider(RegionSelector& selector, SnapTray::ForegroundCutout::MaskProvider provider)
    {
        selector.m_cutoutProvider = std::move(provider);
    }

    static bool cutoutReady(const RegionSelector& selector)
    {
        return selector.m_cutoutState == RegionSelector::CutoutState::Ready;
    }


    static void attachTraceProbe(
        RegionSelector& selector,
        TraceProbe* probe)
    {
        selector.m_traceProbe = probe;
    }

    static void dispatchMouseMove(RegionSelector& selector, const QPoint& localPos)
    {
        QMouseEvent moveEvent(QEvent::MouseMove,
                              QPointF(localPos),
                              QPointF(localPos),
                              Qt::NoButton,
                              Qt::NoButton,
                              Qt::NoModifier);
        selector.m_inputHandler->handleMouseMove(&moveEvent);
    }

    static void dispatchWidgetMouseMove(RegionSelector& selector,
                                        const QPoint& localPos,
                                        Qt::MouseButtons buttons = Qt::NoButton)
    {
        const QPoint globalPos = selector.mapToGlobal(localPos);
        QMouseEvent moveEvent(QEvent::MouseMove,
                              QPointF(localPos),
                              QPointF(localPos),
                              QPointF(globalPos),
                              Qt::NoButton,
                              buttons,
                              Qt::NoModifier);
        selector.mouseMoveEvent(&moveEvent);
    }

    static void dispatchWidgetMousePress(RegionSelector& selector, const QPoint& localPos)
    {
        const QPoint globalPos = selector.mapToGlobal(localPos);
        QMouseEvent pressEvent(QEvent::MouseButtonPress,
                               QPointF(localPos),
                               QPointF(localPos),
                               QPointF(globalPos),
                               Qt::LeftButton,
                               Qt::LeftButton,
                               Qt::NoModifier);
        selector.mousePressEvent(&pressEvent);
    }

    static void dispatchWidgetMouseRelease(RegionSelector& selector, const QPoint& localPos)
    {
        const QPoint globalPos = selector.mapToGlobal(localPos);
        QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                                 QPointF(localPos),
                                 QPointF(localPos),
                                 QPointF(globalPos),
                                 Qt::LeftButton,
                                 Qt::NoButton,
                                 Qt::NoModifier);
        selector.mouseReleaseEvent(&releaseEvent);
    }

    static void dispatchWindowEnter(QWindow* window, const QPoint& globalPos)
    {
        if (!window) {
            return;
        }

        const QPoint localPos = window->mapFromGlobal(globalPos);
        const QPointF localPosF(localPos);
        const QPointF globalPosF(globalPos);
        QEnterEvent enterEvent{localPosF, localPosF, globalPosF};
        QCoreApplication::sendEvent(window, &enterEvent);
    }

    static void dispatchMousePress(RegionSelector& selector,
                                   const QPoint& localPos,
                                   Qt::MouseButton button = Qt::LeftButton,
                                   Qt::MouseButtons buttons = Qt::LeftButton)
    {
        QMouseEvent pressEvent(QEvent::MouseButtonPress,
                               QPointF(localPos),
                               QPointF(localPos),
                               QPointF(localPos),
                               button,
                               buttons,
                               Qt::NoModifier);
        selector.m_inputHandler->handleMousePress(&pressEvent);
    }

    static void dispatchMouseRelease(RegionSelector& selector,
                                     const QPoint& localPos,
                                     Qt::MouseButton button = Qt::LeftButton,
                                     Qt::MouseButtons buttons = Qt::NoButton)
    {
        QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                                 QPointF(localPos),
                                 QPointF(localPos),
                                 QPointF(localPos),
                                 button,
                                 buttons,
                                 Qt::NoModifier);
        selector.m_inputHandler->handleMouseRelease(&releaseEvent);
    }

    static void seedDetectedWindowHighlight(RegionSelector& selector, const QRect& rect)
    {
        selector.m_inputState.highlightedWindowRect = rect;
        selector.m_inputState.hasDetectedWindow = rect.isValid() && !rect.isEmpty();
    }

    static void seedDetectedWindow(RegionSelector& selector, const QRect& rect,
                                   const QString& title, const QString& app)
    {
        seedDetectedWindowHighlight(selector, rect);
        DetectedElement element;
        element.bounds = rect;
        element.windowTitle = title;
        element.ownerApp = app;
        selector.m_detectedWindow = element;
    }

    static std::optional<SnapTray::CaptureSessionWriteRequest> currentHistoryRequest(RegionSelector& selector)
    {
        auto snapshot = selector.makeHistoryCaptureSnapshot();
        if (!snapshot) return {};
        return selector.buildCaptureSessionWriteRequest({*snapshot, QImage()});
    }

    static QPixmap exportSelection(RegionSelector& selector)
    {
        return selector.m_exportManager->getSelectedRegion(selector.m_selectionManager->selectionRect());
    }

    static RegionExportManager::SaveRequest createSaveRequest(RegionSelector& selector)
    {
        return selector.m_exportManager->createSaveRequest(selector.m_selectionManager->selectionRect());
    }

    static void moveSelection(RegionSelector& selector, const QPoint& delta)
    {
        const QPoint from = selector.m_selectionManager->selectionRect().center();
        selector.m_selectionManager->startMove(from);
        selector.m_selectionManager->updateMove(from + delta);
        selector.m_selectionManager->finishMove();
    }

    static void preserveCompletedSelection(RegionSelector& selector)
    {
        selector.preserveCompletedSelectionSnapshot();
    }

    static QPixmap preservedSelectionPixmap(const RegionSelector& selector)
    {
        return selector.m_preservedSelectionPixmap;
    }

    static QRect preservedGlobalRect(const RegionSelector& selector)
    {
        return selector.m_preservedGlobalSelectionRect;
    }

    static void replaceCanvasAfterPreservingSelection(RegionSelector& selector, const QPixmap& capture)
    {
        selector.applyCaptureContext({capture, capture.devicePixelRatio(), selector.m_currentScreen});
        selector.m_selectionManager->clearSelection();
        selector.m_annotationLayer->clear();
        selector.applyCanvasGeometry(capture.deviceIndependentSize().toSize());
    }

    static void finishPreservedSelection(RegionSelector& selector)
    {
        selector.finishPreservedSelection();
    }

    static void clearPreservedSelection(RegionSelector& selector)
    {
        selector.clearPreservedSelection();
    }

    static void setSelectionRect(RegionSelector& selector, const QRect& rect)
    {
        selector.m_selectionManager->setSelectionRect(rect);
    }

    static void setCurrentTool(RegionSelector& selector, ToolId tool)
    {
        selector.m_inputState.currentTool = tool;
        if (selector.m_toolManager) {
            selector.m_toolManager->setCurrentTool(tool);
        }
    }

    static void markInitialRevealRevealed(RegionSelector& selector)
    {
        selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    }

    static void markInitialRevealPreparing(RegionSelector& selector)
    {
        selector.m_initialRevealState = RegionSelector::InitialRevealState::Preparing;
    }

    static void markInitialRevealReadyToReveal(RegionSelector& selector)
    {
        selector.m_initialRevealState = RegionSelector::InitialRevealState::ReadyToReveal;
    }

    static void syncFloatingUiLayoutFromPaint(RegionSelector& selector, const QRegion& dirtyRegion)
    {
        const QSize paintSize = selector.size().expandedTo(QSize(1, 1));
        QImage target(paintSize, QImage::Format_ARGB32_Premultiplied);
        target.fill(Qt::transparent);

        // Attachment-layout tests need RegionPainter's layout side effects, not
        // a native QWidget paint delivery. Painting offscreen avoids invalid
        // QPainter(this) calls on Qt/macOS when no paint event is active.
        QPainter painter(&target);
        selector.paintSelectorScene(painter, dirtyRegion);
        painter.end();

        selector.syncDetachedSelectionUiDuringPaint();
        selector.syncRegionControlPanelDuringPaint();
    }

    static void invokeHandleInitialRevealTimeout(RegionSelector& selector)
    {
        selector.handleInitialRevealTimeout();
    }

    static bool initialRevealStateIsRevealed(const RegionSelector& selector)
    {
        return selector.m_initialRevealState == RegionSelector::InitialRevealState::Revealed;
    }

    static void showForRevealTests(RegionSelector& selector)
    {
        selector.show();
    }

    static int captureContextEventCount(const TraceProbe& probe)
    {
        return probe.captureContextEvents.size();
    }

    static SnapTray::CaptureSessionWriteRequest buildCaptureSessionWriteRequest(
        RegionSelector& selector,
        const QPixmap& backgroundPixmap,
        const QImage& resultImage,
        const QRect& selectionRect,
        const QByteArray& annotationsJson,
        qreal devicePixelRatio,
        const QSize& canvasLogicalSize,
        int cornerRadius,
        int maxEntries,
        const QDateTime& createdAt)
    {
        RegionSelector::PendingHistorySubmission submission;
        submission.snapshot.backgroundPixmap = backgroundPixmap;
        submission.snapshot.selectionRect = selectionRect;
        submission.snapshot.annotationsJson = annotationsJson;
        submission.snapshot.devicePixelRatio = devicePixelRatio;
        submission.snapshot.canvasLogicalSize = canvasLogicalSize;
        submission.snapshot.cornerRadius = cornerRadius;
        submission.snapshot.maxEntries = maxEntries;
        submission.snapshot.createdAt = createdAt;
        submission.resultImage = resultImage;
        return selector.buildCaptureSessionWriteRequest(submission);
    }

    static void setHistoryLiveSlot(RegionSelector& selector,
                                   const QPixmap& backgroundPixmap,
                                   qreal devicePixelRatio,
                                   const QSize& canvasLogicalSize,
                                   const QRect& selectionRect,
                                   int cornerRadius)
    {
        selector.m_historyLiveSlot.valid = true;
        selector.m_historyLiveSlot.canvasLogicalSize = canvasLogicalSize;
        selector.m_historyLiveSlot.backgroundPixmap = backgroundPixmap;
        selector.m_historyLiveSlot.devicePixelRatio = devicePixelRatio;
        selector.m_historyLiveSlot.selectionRect = selectionRect;
        selector.m_historyLiveSlot.cornerRadius = cornerRadius;
    }

    static void invokeRestoreLiveReplaySlot(RegionSelector& selector)
    {
        selector.restoreLiveReplaySlot();
    }

    static bool invokeApplyHistoryReplayEntry(
        RegionSelector& selector,
        const SnapTray::HistoryEntry& entry)
    {
        return selector.applyHistoryReplayEntry(entry);
    }

    static bool loadSingleReplayEntry(RegionSelector& selector, const SnapTray::HistoryEntry& entry)
    {
        selector.m_historyReplayEntries = {entry};
        return selector.loadHistoryReplayIndex(0);
    }

    static int historyReplayIndex(const RegionSelector& selector)
    {
        return selector.m_historyReplayIndex;
    }

    static bool historyReplayActive(const RegionSelector& selector)
    {
        return selector.m_historyReplayActive;
    }

    static QImage backgroundImage(const RegionSelector& selector)
    {
        return selector.m_backgroundPixmap.toImage();
    }

    static Qt::Edges snappedEdges(const RegionSelector& selector)
    {
        return selector.m_selectionManager->snappedEdges();
    }

    static void dispatchClose(RegionSelector& selector)
    {
        QCloseEvent event;
        selector.closeEvent(&event);
    }

    static void dispatchEscapePress(RegionSelector& selector, bool viaFilter)
    {
        QKeyEvent event(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        if (viaFilter) selector.eventFilter(&selector, &event);
        else selector.keyPressEvent(&event);
    }

    static AnnotationLayer* annotationLayer(RegionSelector& selector)
    {
        return selector.m_annotationLayer;
    }

    static QRect selectionRect(const RegionSelector& selector)
    {
        return selector.m_selectionManager->selectionRect();
    }

    static QSize backgroundPixelSize(const RegionSelector& selector)
    {
        return selector.m_backgroundPixmap.size();
    }

    static qreal devicePixelRatio(const RegionSelector& selector)
    {
        return selector.m_devicePixelRatio;
    }

    static bool toolbarVisible(const RegionSelector& selector)
    {
        return selector.m_qmlToolbar && selector.m_qmlToolbar->isVisible();
    }

    static QRect toolbarGeometry(const RegionSelector& selector)
    {
        return selector.m_qmlToolbar ? selector.m_qmlToolbar->geometry() : QRect();
    }

    static QWindow* toolbarWindow(const RegionSelector& selector)
    {
        return selector.m_qmlToolbar ? selector.m_qmlToolbar->window() : nullptr;
    }

    static bool subToolbarVisible(const RegionSelector& selector)
    {
        return selector.m_qmlSubToolbar && selector.m_qmlSubToolbar->isVisible();
    }

    static bool regionControlVisible(const RegionSelector& selector)
    {
        return selector.m_regionControlPanel && selector.m_regionControlPanel->isVisible();
    }

    static QQuickView* regionControlView(const RegionSelector& selector)
    {
        return selector.m_regionControlPanel ? selector.m_regionControlPanel->view() : nullptr;
    }

    static QRect regionControlGeometry(const RegionSelector& selector)
    {
        return selector.m_regionControlPanel ? selector.m_regionControlPanel->geometry() : QRect();
    }

    static QRect regionControlAnchorRect(const RegionSelector& selector)
    {
        return selector.m_regionControlPanel ? selector.m_regionControlPanel->anchorRect() : QRect();
    }

    static QRect dimensionInfoRect(const RegionSelector& selector)
    {
        if (selector.m_captureChromeWindow && selector.m_captureChromeWindow->isVisible()) {
            return selector.m_captureChromeWindow->lastDimensionInfoRect();
        }
        return selector.m_painter ? selector.m_painter->lastDimensionInfoRect() : QRect();
    }

    static bool magnifierVisible(const RegionSelector& selector)
    {
        return selector.m_magnifierOverlay && selector.m_magnifierOverlay->isVisible();
    }

    static QRect magnifierGeometry(const RegionSelector& selector)
    {
        return selector.m_magnifierOverlay ? selector.m_magnifierOverlay->geometry() : QRect();
    }

    static bool selectionPreviewVisible(const RegionSelector& selector)
    {
        return selector.m_selectionPreviewOverlay && selector.m_selectionPreviewOverlay->isVisible();
    }

    static bool selectionDimmingVisible(const RegionSelector& selector)
    {
        return selector.m_selectionDimmingOverlay && selector.m_selectionDimmingOverlay->isVisible();
    }

    static bool usesDetachedCaptureWindows(const RegionSelector& selector)
    {
        return selector.usesDetachedCaptureWindows();
    }

    static bool captureChromeVisible(const RegionSelector& selector)
    {
        return selector.m_captureChromeWindow && selector.m_captureChromeWindow->isVisible();
    }

    static bool selectionCompletionHandoffPending(const RegionSelector& selector)
    {
        return selector.m_selectionCompletionHandoffPending;
    }

    static bool isClosing(const RegionSelector& selector)
    {
        return selector.m_isClosing;
    }

    static void saveToFile(RegionSelector& selector)
    {
        selector.saveToFile();
    }

    static void finishSelection(RegionSelector& selector)
    {
        selector.finishSelection();
    }

    static void setGuiClipboardWriter(
        RegionSelector& selector,
        std::function<void(const QImage&, std::function<void(bool)>)> writer)
    {
        selector.m_guiClipboardWriter = std::move(writer);
    }

    static void setRestoreAfterDialogCancelledHook(
        RegionSelector& selector,
        std::function<void()> hook)
    {
        selector.m_restoreAfterDialogCancelledHook = std::move(hook);
    }

    static void invokeCopyToClipboard(RegionSelector& selector)
    {
        selector.copyToClipboard();
    }

    static bool staticCaptureBackgroundVisible(const RegionSelector& selector)
    {
        return selector.m_staticCaptureBackgroundWindow &&
               selector.m_staticCaptureBackgroundWindow->isVisible();
    }

    static CaptureChromeWindow* captureChromeWindow(RegionSelector& selector)
    {
        return selector.m_captureChromeWindow.get();
    }

    static void setOcrBusy(RegionSelector& selector, bool busy)
    {
        selector.m_ocrInProgress = busy;
        auto* spinner = selector.ensureLoadingSpinner();
        if (busy) {
            spinner->start();
        } else {
            spinner->stop();
        }
    }

    static LoadingSpinnerRenderer* loadingSpinner(RegionSelector& selector)
    {
        return selector.ensureLoadingSpinner();
    }
};
