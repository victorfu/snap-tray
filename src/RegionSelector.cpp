#include "RegionSelector.h"
#include "annotation/AnnotationContext.h"
#include "annotation/AnnotationStyleEditor.h"
#include "annotation/AnnotationSelectionController.h"
#include "annotation/ColorPickOverlay.h"
#include "annotations/AnnotationStyle.h"
#include "beautify/BeautifyBackgroundImage.h"
#include "history/AnnotationSerializer.h"
#include "history/HistoryReplayDocument.h"
#include "history/HistoryRecorder.h"
#include "platform/WindowLevel.h"
#include "region/RegionPainter.h"
#include "region/RegionInputHandler.h"
#include "region/RegionToolbarHandler.h"
#include "region/RegionSettingsHelper.h"
#include "region/RegionExportManager.h"
#include "region/MagnifierOverlay.h"
#include "region/CapturePerfRecorder.h"
#include "region/StaticCaptureBackgroundWindow.h"
#include "region/CaptureChromeWindow.h"
#include "region/SelectionDimmingOverlay.h"
#include "region/SelectionDimensionLabel.h"
#include "region/SelectionPreviewOverlay.h"
#include "region/CaptureShortcutHintsOverlay.h"
#include "qml/QmlOverlayPanel.h"
#include "qml/RegionControlViewModel.h"
#include "qml/MultiRegionListViewModel.h"
#include "annotations/AllAnnotations.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "GlassRenderer.h"
#include "ToolbarStyle.h"
#include "IconRenderer.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "colorwidgets/ColorPickerDialogCompat.h"

using snaptray::colorwidgets::ColorPickerDialogCompat;
#include "qml/QmlEmojiPickerPopup.h"
#include "OCRManager.h"
#include "detection/TextLineGeometryCache.h"
#include "tools/handlers/MarkerToolHandler.h"
#include "QRCodeManager.h"
#include "PlatformFeatures.h"
#include "detection/AutoBlurManager.h"
#include "detection/CredentialDetector.h"
#include "qml/RedactionReview.h"
#include "settings/AnnotationSettingsManager.h"
#include "settings/AutoBlurSettingsManager.h"
#include "settings/FileSettingsManager.h"
#include "settings/OCRSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "qml/OCRResultViewModel.h"
#include "qml/QRCodeResultViewModel.h"
#include "qml/QmlDialog.h"
#include "qml/QmlToast.h"
#include "tools/handlers/MosaicToolHandler.h"
#include "tools/handlers/EmojiStickerToolHandler.h"
#include "tools/ToolRepaintHelper.h"
#include "tools/ToolSectionConfig.h"
#include "tools/ToolTraits.h"
#include "utils/CoordinateHelper.h"
#include <QTextEdit>

#include <cstring>
#include <algorithm>
#include <map>
#include <memory>
#include <QPainter>
#include <QPainterPath>
#include <QClipboard>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QScopedValueRollback>
#include <QCloseEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QApplication>
#include <QScreen>
#include <QDebug>
#include <QCursor>
#include <QQuickView>
#include <QMessageBox>
#include <QFile>
#include <QAbstractButton>
#include <QPushButton>
#include <QStandardPaths>
#include <QDateTime>
#include <numeric>
#include <QToolTip>
#include <QPointer>
#include <QColorDialog>
#include <QLabel>
#include <QTimer>
#include <QSettings>
#include <QtMath>
#include <QMenu>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace {

QRect rectFromGlobal(QWidget* widget, const QRect& globalRect)
{
    if (!widget || !globalRect.isValid()) {
        return {};
    }

    return QRect(widget->mapFromGlobal(globalRect.topLeft()), globalRect.size());
}

bool containsGlobalPoint(const QWidget* widget, const QPoint& globalPos)
{
    return widget && widget->isVisible() && widget->frameGeometry().contains(globalPos);
}

CursorStyleSpec cursorSpecForWidget(const QWidget* widget)
{
    return widget ? CursorStyleSpec::fromCursor(widget->cursor())
                  : CursorStyleSpec::fromShape(Qt::ArrowCursor);
}

constexpr int kFloatingAttachmentGap = 8;
constexpr int kFloatingAttachmentInset = 8;
constexpr int kRegionControlPanelFallbackWidth = 200;
constexpr int kRegionControlPanelFallbackHeight = 60;

QSize regionControlPanelSizeHint(const SnapTray::QmlOverlayPanel* panel)
{
    const QSize geometrySize = panel ? panel->geometry().size() : QSize();
    return geometrySize.isValid() && !geometrySize.isEmpty()
        ? geometrySize
        : QSize(kRegionControlPanelFallbackWidth, kRegionControlPanelFallbackHeight);
}

QRect regionControlPanelAnchorRect(const SnapTray::QmlOverlayPanel* panel)
{
    const QRect anchorRect = panel ? panel->anchorRect() : QRect();
    return anchorRect.isValid() && !anchorRect.isEmpty()
        ? anchorRect
        : QRect(QPoint(), regionControlPanelSizeHint(panel));
}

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

bool shouldSuppressCompletedSelectionDragUi(const SelectionStateManager* selectionManager)
{
    return selectionManager &&
           selectionManager->hasSelection() &&
           (selectionManager->isMoving() || selectionManager->isResizing());
}

constexpr int kInitialRevealTimeoutMs = 120;
constexpr int kInitialCursorBootstrapIntervalMs = 16;
constexpr int kInitialCursorBootstrapDurationMs = 160;
constexpr int kAnnotationInteractionVisualMargin = 52;
constexpr int kWindowHighlightRepaintPadding = 2;
SelectionDirtyRegionPlanner g_cursorCompanionDirtyRegionPlanner;

QRect paddedWindowHighlightVisualRect(RegionPainter* painter, const QRect& windowRect)
{
    if (!painter || windowRect.isNull()) {
        return {};
    }

    const QRect visualRect = painter->getWindowHighlightVisualRect(windowRect);
    if (!visualRect.isValid() || visualRect.isEmpty()) {
        return visualRect;
    }

    return visualRect.adjusted(-kWindowHighlightRepaintPadding,
                               -kWindowHighlightRepaintPadding,
                               kWindowHighlightRepaintPadding,
                               kWindowHighlightRepaintPadding);
}

} // namespace

RegionSelector::RegionSelector(QWidget* parent)
    : QWidget(parent)
    , m_currentScreen(nullptr)
    , m_selectionManager(nullptr)
    , m_devicePixelRatio(1.0)
    , m_annotationLayer(nullptr)
    , m_isClosing(false)
    , m_saveDialogOpen(false)
    , m_dropdownOpen(false)
    , m_windowDetector(nullptr)
    , m_ocrManager(nullptr)
    , m_ocrInProgress(false)
    , m_qrCodeManager(nullptr)
    , m_qrCodeInProgress(false)
    , m_autoBlurManager(nullptr)
    , m_autoBlurInProgress(false)
    , m_textEditor(nullptr)
    , m_colorPickerDialog(nullptr)
    , m_magnifierPanel(nullptr)
    , m_shortcutHintsOverlay(nullptr)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    setAttribute(Qt::WA_DeleteOnClose);
#ifdef Q_OS_WIN
    setAttribute(Qt::WA_TranslucentBackground);
#else
    setAttribute(Qt::WA_OpaquePaintEvent);
#endif
    setMouseTracking(true);

    // Initialize selection state manager
    m_selectionManager = new SelectionStateManager(this);
    connect(m_selectionManager, &SelectionStateManager::selectionChanged,
        this, [this](const QRect& rect) {
            if (!m_adjustingSelectionWithKeyboard && !m_selectionManager->isManipulating()) {
                setSelectionWindowMetadata({}, {});
            }
            if (m_markerTextCache) {
                m_markerTextCache->clear();
                static_cast<MarkerToolHandler*>(m_toolManager->handler(ToolId::Marker))->clearHover();
            }
            ++m_autoBlurGeneration;
            if (m_inputState.multiRegionMode && m_multiRegionManager &&
                m_inputState.replaceTargetIndex < 0) {
                int activeIndex = m_multiRegionManager->activeIndex();
                if (activeIndex >= 0) {
                    m_multiRegionManager->updateRegion(activeIndex, rect);
                }
            }
            if (m_inputState.completedSelectionDragUiSuppressed && m_toolbarUserDragged) {
                m_toolbarUserDragged = false;
            }
            syncSelectionPreviewOverlay();
            syncCaptureChromeWindow();
            // Removed update() - repaints now handled by RegionInputHandler's throttled path
        });
    connect(m_selectionManager, &SelectionStateManager::snapGuidesChanged,
        this, [this]() { requestCaptureSceneUpdate(); });
    connect(m_selectionManager, &SelectionStateManager::stateChanged,
        this, [this](SelectionStateManager::State newState) {
            if (newState == SelectionStateManager::State::None
                || newState == SelectionStateManager::State::Selecting) {
                setSelectionWindowMetadata({}, {});
            }
            // Detached capture window handoff is Windows-only. macOS keeps the
            // in-window toolbar path, so this branch must stay inert there.
            const bool enteringCompletedSelectionHandoff =
                usesDetachedCaptureWindows() &&
                newState == SelectionStateManager::State::Complete &&
                (m_lastSelectionState == SelectionStateManager::State::Selecting ||
                 (m_lastSelectionState == SelectionStateManager::State::None &&
                  m_inputState.hasDetectedWindow &&
                  m_inputState.highlightedWindowRect.isValid())) &&
                !m_quickPinMode &&
                !m_exportInProgress &&
                m_captureChromeWindow;
            if (newState != SelectionStateManager::State::Complete) {
                m_selectionCompletionHandoffPending = false;
            }
            if (enteringCompletedSelectionHandoff) {
                m_selectionCompletionHandoffPending = true;
                m_qmlToolbar->recordSelectionTiming("selectionComplete.handoffPending");
            }

            const bool suppressionBefore = m_inputState.completedSelectionDragUiSuppressed;
            const bool suppressionAfter = shouldSuppressCompletedSelectionDragUi(m_selectionManager);

            if (suppressionBefore != suppressionAfter) {
                m_inputState.completedSelectionDragUiSuppressed = suppressionAfter;
                updateCompletedSelectionDragUiSuppression();
            }

            if (m_inputState.multiRegionMode &&
                newState == SelectionStateManager::State::Complete &&
                m_multiRegionListRefreshPending) {
                m_multiRegionListRefreshPending = false;
                refreshMultiRegionListPanel();
            }

            syncSelectionPreviewOverlay();
            if (usesDetachedCaptureWindows() && m_captureChromeWindow) {
                // SelectionStateManager::State changes can alter dimension and
                // annotation chrome even when the selection rect is unchanged.
                m_captureChromeWindow->markDirtyRegion(QRegion(rect()));
            }
            syncCaptureChromeWindow();
            m_lastSelectionState = newState;

            auto& cm = CursorManager::instance();

            // Multi-region mode owns its cursor updates via hover/input-state handling.
            // Only keep explicit selection cursor overrides for active drag operations.
            if (m_inputState.multiRegionMode) {
                if (newState == SelectionStateManager::State::Moving) {
                    cm.pushCursorForWidget(this, CursorContext::Selection, Qt::SizeAllCursor);
                }
                else if (newState == SelectionStateManager::State::ResizingHandle) {
                    SelectionStateManager::ResizeHandle handle =
                        m_selectionManager ? m_selectionManager->activeResizeHandle()
                                           : SelectionStateManager::ResizeHandle::None;
                    const Qt::CursorShape shape = handle != SelectionStateManager::ResizeHandle::None
                        ? CursorManager::cursorForHandle(handle)
                        : Qt::SizeAllCursor;
                    cm.pushCursorForWidget(this, CursorContext::Selection, shape);
                }
                else {
                    cm.popCursorForWidget(this, CursorContext::Selection);
                }
                // QML multi-region panel handles cursor internally
                return;
            }

            // Single-region mode: keep selection cursor fully aligned with state.
            if (newState == SelectionStateManager::State::None ||
                newState == SelectionStateManager::State::Selecting) {
                cm.pushCursorForWidget(this, CursorContext::Selection, Qt::CrossCursor);
            }
            else if (newState == SelectionStateManager::State::Moving) {
                cm.pushCursorForWidget(this, CursorContext::Selection, Qt::SizeAllCursor);
            }
            else if (newState == SelectionStateManager::State::ResizingHandle) {
                SelectionStateManager::ResizeHandle handle =
                    m_selectionManager ? m_selectionManager->activeResizeHandle()
                                       : SelectionStateManager::ResizeHandle::None;
                const Qt::CursorShape shape = handle != SelectionStateManager::ResizeHandle::None
                    ? CursorManager::cursorForHandle(handle)
                    : Qt::SizeAllCursor;
                cm.pushCursorForWidget(this, CursorContext::Selection, shape);
            }
            else {
                cm.popCursorForWidget(this, CursorContext::Selection);
            }
        });

    // Initialize multi-region manager
    m_multiRegionManager = new MultiRegionManager(this);
    // Note: regionAdded/Removed/Updated connections moved after m_painter initialization
    connect(m_multiRegionManager, &MultiRegionManager::activeIndexChanged,
        this, [this](int index) {
            if (!m_inputState.multiRegionMode) return;
            if (m_multiRegionListViewModel) {
                m_multiRegionListViewModel->setActiveIndex(index);
            }
            if (index >= 0) {
                m_selectionManager->setSelectionRect(m_multiRegionManager->regionRect(index));
            }
            else if (!m_selectionManager->isSelecting()) {
                m_selectionManager->clearSelection();
            }
            // Removed update() - setSelectionRect triggers selectionChanged which flows through throttled path
        });

    // Initialize annotation layer
    m_annotationLayer = new AnnotationLayer(this);

    // Load saved annotation settings (or defaults)
    auto& settings = AnnotationSettingsManager::instance();
    m_inputState.annotationColor = settings.loadColor();
    m_inputState.annotationWidth = settings.loadWidthForTool(m_inputState.currentTool);
    m_inputState.arrowStyle = settings.loadArrowStyle();
    m_inputState.lineStyle = settings.loadLineStyle();
    m_stepBadgeSize = settings.loadStepBadgeSize();
    const MosaicBlurType mosaicBlurType = settings.loadMosaicBlurType();

    // Initialize tool manager
    m_toolManager = new ToolManager(this);
    m_toolManager->registerDefaultHandlers();
    m_toolManager->setAnnotationLayer(m_annotationLayer);
    m_toolManager->setColor(m_inputState.annotationColor);
    m_toolManager->setWidth(m_inputState.annotationWidth);
    m_toolManager->setArrowStyle(m_inputState.arrowStyle);
    m_toolManager->setLineStyle(m_inputState.lineStyle);
    m_toolManager->setMosaicBlurType(mosaicBlurType);
    connect(m_toolManager, &ToolManager::needsRepaint, this, [this]() {
        snaptray::region::CapturePerfRecorder::recordValue(
            "ToolManager.needsRepaint.hostReaction",
            QStringLiteral("tool=%1").arg(static_cast<int>(
                m_toolManager ? m_toolManager->currentTool() : ToolId::Selection)));
        const QRect previewRect = snaptray::tools::previewRepaintRect(
            m_toolManager,
            SelectionDirtyRegionPlanner::kAnnotationRepaintMargin);
        if (usesDetachedCaptureWindows()) {
            if (m_captureChromeWindow) {
                const QRegion previewDirtyRegion =
                    previewRect.isValid() && !previewRect.isEmpty()
                    ? QRegion(previewRect)
                    : QRegion();
                const bool pencilToolActive =
                    m_toolManager && m_toolManager->currentTool() == ToolId::Pencil;
                const auto dirtyReason =
                    snaptray::region::captureChromeDirtyReasonForToolPreview(
                        pencilToolActive,
                        previewDirtyRegion);

                // Other previews and annotation interactions keep the
                // conservative Windows full-clear path.
                m_captureChromeWindow->markDirtyRegion(
                    !previewDirtyRegion.isEmpty()
                        ? previewDirtyRegion
                        : QRegion(rect()),
                    dirtyReason);
            }
            syncCaptureChromeWindow();
            return;
        }
        if (previewRect.isValid() && !previewRect.isEmpty()) {
            requestCaptureSceneUpdate(previewRect);
            return;
        }

        if (requestLocalizedAnnotationInteractionUpdate()) {
            return;
        }

        if (m_inputState.isDrawing && m_selectionManager && m_selectionManager->hasSelection()) {
            requestCaptureSceneUpdate(m_selectionManager->selectionRect().adjusted(
                -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                SelectionDirtyRegionPlanner::kAnnotationRepaintMargin));
        }
        else {
            requestCaptureSceneUpdate();
        }
    });

    // Initialize cursor manager for centralized cursor handling
    auto& cursorManager = CursorManager::instance();
    cursorManager.registerWidget(this, m_toolManager);

    // OCR manager is lazy-initialized via ensureOCRManager() when first needed

    // Initialize auto-blur manager (lazy initialization - cascade loaded on first use)
    m_autoBlurManager = new AutoBlurManager(this);

    // Initialize QML toolbar ViewModels
    m_toolbarViewModel = new RegionToolbarViewModel(this);
    m_toolbarViewModel->setAutoBlurProcessing(m_autoBlurInProgress);
    m_toolOptionsViewModel = new PinToolOptionsViewModel(this);
    m_markerTextSnapSupported = PlatformFeatures::instance().isOCRAvailable() && OCRManager::isAvailable();
    m_toolOptionsViewModel->setMarkerTextSnapEnabled(AnnotationSettingsManager::instance().loadMarkerTextSnap());
    m_markerTextCache = new TextLineGeometryCache(
        [this](const QPixmap& image, const QStringList& languages, const OCRCallback& callback) {
            if (auto* manager = ensureOCRManager()) {
                manager->setRecognitionLanguages(languages);
                manager->recognizeText(image, callback);
            } else {
                callback(OCRResult{});
            }
        }, this);
    m_toolManager->context()->markerTextLines = [this]() {
        syncMarkerTextSnap();
        return m_markerTextCache->snapshot();
    };
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::markerTextSnapEnabledChanged, this, [this]() {
        AnnotationSettingsManager::instance().saveMarkerTextSnap(m_toolOptionsViewModel->markerTextSnapEnabled());
        syncMarkerTextSnap();
        static_cast<MarkerToolHandler*>(m_toolManager->handler(ToolId::Marker))->clearHover();
        update();
    });

    // Create QML floating toolbar windows
    m_qmlToolbar = std::make_unique<SnapTray::QmlFloatingToolbar>(
        m_toolbarViewModel, nullptr);
    m_qmlToolbar->setParentWidget(this);
    m_qmlSubToolbar = std::make_unique<SnapTray::QmlFloatingSubToolbar>(m_toolOptionsViewModel, nullptr);
    m_qmlSubToolbar->setParentWidget(this);

    // Connect toolbar ViewModel signals
    connect(m_toolbarViewModel, &RegionToolbarViewModel::toolSelected,
        this, [this](int toolId) { handleToolbarClick(static_cast<ToolId>(toolId)); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::undoClicked,
        this, [this]() { handleToolbarClick(ToolId::Undo); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::redoClicked,
        this, [this]() { handleToolbarClick(ToolId::Redo); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::cancelClicked,
        this, [this]() { handleToolbarClick(ToolId::Cancel); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::pinClicked,
        this, [this]() { handleToolbarClick(ToolId::Pin); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::saveClicked,
        this, [this]() { handleToolbarClick(ToolId::Save); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::copyClicked,
        this, [this]() { handleToolbarClick(ToolId::Copy); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::ocrClicked,
        this, [this]() { handleToolbarClick(ToolId::OCR); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::qrCodeClicked,
        this, [this]() { handleToolbarClick(ToolId::QRCode); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::multiRegionToggled,
        this, [this]() { handleToolbarClick(ToolId::MultiRegion); });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::multiRegionDoneClicked,
        this, [this]() { handleToolbarClick(ToolId::MultiRegionDone); });

    // Initialize inline text editor
    m_textEditor = new InlineTextEditor(this);

    // Initialize text annotation editor component
    m_textAnnotationEditor = new TextAnnotationEditor(this);
    m_shapeAnnotationEditor = std::make_unique<ShapeAnnotationEditor>();
    m_shapeAnnotationEditor->setAnnotationLayer(m_annotationLayer);
    m_annotationLayer->snapController().setEnabled(true);

    // Provide text dependencies to ToolManager (TextToolHandler).
    m_toolManager->setInlineTextEditor(m_textEditor);
    m_toolManager->setTextAnnotationEditor(m_textAnnotationEditor);
    m_toolManager->setShapeAnnotationEditor(m_shapeAnnotationEditor.get());
    m_toolManager->setTextEditingBounds(rect());
    m_toolManager->setTextColorSyncCallback([this](const QColor& color) {
        // Re-edit initialization should update runtime/UI state only.
        // Persisting here would rewrite default color without explicit user change.
        syncColorToRuntimeState(color);
    });
    m_toolManager->setHostFocusCallback([this]() {
        setFocus(Qt::OtherFocusReason);
    });

    // Initialize sub-toolbar ViewModel with persisted state
    m_toolOptionsViewModel->setCurrentColor(m_inputState.annotationColor);
    m_toolOptionsViewModel->setCurrentWidth(m_inputState.annotationWidth);
    m_toolOptionsViewModel->setArrowStyle(static_cast<int>(m_inputState.arrowStyle));
    m_toolOptionsViewModel->setLineStyle(static_cast<int>(m_inputState.lineStyle));
    m_toolOptionsViewModel->setStepBadgeSize(static_cast<int>(m_stepBadgeSize));

    // Centralized annotation/text setup and common signal wiring
    m_annotationContext = std::make_unique<AnnotationContext>(*this);
    m_annotationContext->setupTextAnnotationEditor();
    m_annotationContext->connectTextEditorSignals();

    // Selected-annotation styling (#224): strip edits go to the selection.
    m_styleEditor = new AnnotationStyleEditor(m_annotationLayer, m_toolOptionsViewModel, this);
    m_styleEditor->setInlineEditingPredicate(
        [this] { return m_textEditor && m_textEditor->isEditing(); });
    connect(m_styleEditor, &AnnotationStyleEditor::targetShown, this, [this] {
        syncRegionSubToolbar(false);
    });
    connect(m_styleEditor, &AnnotationStyleEditor::targetCleared, this, [this] {
        syncRegionSubToolbar(true);
    });
    // Inline text editing owns styling while it runs; re-evaluate when it ends.
    connect(m_textAnnotationEditor, &TextAnnotationEditor::editingFinished,
        m_styleEditor, &AnnotationStyleEditor::refreshTarget);
    connect(m_textAnnotationEditor, &TextAnnotationEditor::editingCancelled,
        m_styleEditor, &AnnotationStyleEditor::refreshTarget);

    // Connect sub-toolbar ViewModel signals (replaces connectToolOptionsSignals)
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::colorSelected,
        this, &RegionSelector::onColorSelected);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::customColorPickerRequested,
        this, &RegionSelector::onMoreColorsRequested);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::colorPickRequested,
        this, &RegionSelector::startColorPick);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::widthValueChanged,
        this, &RegionSelector::onLineWidthChanged);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::arrowStyleSelected,
        this, [this](int style) { onArrowStyleChanged(static_cast<LineEndStyle>(style)); });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::lineStyleSelected,
        this, [this](int style) { onLineStyleChanged(static_cast<LineStyle>(style)); });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::fontSizeDropdownRequested,
        this, [this](double globalX, double globalY) {
            onFontSizeDropdownRequested(QPoint(qRound(globalX), qRound(globalY)));
        });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::fontFamilyDropdownRequested,
        this, [this](double globalX, double globalY) {
            onFontFamilyDropdownRequested(QPoint(qRound(globalX), qRound(globalY)));
        });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::arrowStyleDropdownRequested,
        this, [this](double globalX, double globalY) {
            if (!m_settingsHelper) {
                return;
            }
            m_settingsHelper->showArrowStyleDropdown(
                QPoint(qRound(globalX), qRound(globalY)),
                static_cast<LineEndStyle>(m_toolOptionsViewModel->arrowStyle()));
        });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::lineStyleDropdownRequested,
        this, [this](double globalX, double globalY) {
            if (!m_settingsHelper) {
                return;
            }
            m_settingsHelper->showLineStyleDropdown(
                QPoint(qRound(globalX), qRound(globalY)),
                static_cast<LineStyle>(m_toolOptionsViewModel->lineStyle()));
        });

    // Connect text formatting signals
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::boldToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setBold);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::italicToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setItalic);
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::underlineToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setUnderline);

    auto syncTextFormattingToSubToolbar = [this]() {
        if (!m_textAnnotationEditor) {
            return;
        }
        const auto formatting = m_textAnnotationEditor->formatting();
        if (m_textEditor && m_textEditor->isEditing()) {
            m_toolOptionsViewModel->setCurrentColor(m_textEditor->color());
        }
        m_toolOptionsViewModel->setBold(formatting.bold);
        m_toolOptionsViewModel->setItalic(formatting.italic);
        m_toolOptionsViewModel->setUnderline(formatting.underline);
        m_toolOptionsViewModel->setFontSize(formatting.fontSize);
        m_toolOptionsViewModel->setFontFamily(formatting.fontFamily);
    };
    connect(m_textAnnotationEditor, &TextAnnotationEditor::formattingChanged,
        this, syncTextFormattingToSubToolbar);
    syncTextFormattingToSubToolbar();

    // Connect shape/stepBadge/autoBlur signals via sub-toolbar ViewModel
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::shapeTypeSelected,
        this, [this](int type) {
            m_inputState.shapeType = static_cast<ShapeType>(type);
            m_toolManager->setShapeType(type);
        });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::shapeFillModeSelected,
        this, [this](int mode) {
            m_inputState.shapeFillMode = static_cast<ShapeFillMode>(mode);
            m_toolManager->setShapeFillMode(mode);
        });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::stepBadgeSizeSelected,
        this, [this](int size) { onStepBadgeSizeChanged(static_cast<StepBadgeSize>(size)); });
    connect(m_toolOptionsViewModel, &PinToolOptionsViewModel::autoBlurRequested,
        this, &RegionSelector::performAutoBlur);
    // Track user drag to prevent paintEvent from overriding toolbar position
    connect(m_qmlToolbar.get(), &SnapTray::QmlFloatingToolbar::dragFinished,
        this, [this]() { m_toolbarUserDragged = true; });
    // Native placement is asynchronous on X11. Re-anchor after the window
    // manager settles the toolbar, even if no capture repaint follows.
    connect(m_qmlToolbar.get(), &SnapTray::QmlFloatingToolbar::geometryChanged,
        this, [this]() {
            if (!m_qmlToolbar->isVisible()) {
                return;
            }
            if (m_qmlSubToolbar && m_qmlSubToolbar->isVisible()) {
                m_qmlSubToolbar->positionBelow(m_qmlToolbar->geometry());
            }
            if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
                m_emojiPickerPopup->positionAt(m_qmlToolbar->geometry());
            }
        }, Qt::QueuedConnection);

    connect(m_qmlSubToolbar.get(), &SnapTray::QmlFloatingSubToolbar::emojiPickerRequested,
        this, [this]() { showEmojiPickerPopup(); });
    connect(m_annotationLayer, &AnnotationLayer::changed,
        this, [this]() {
            if (m_toolbarViewModel) {
                m_toolbarViewModel->setCanUndo(m_annotationLayer && m_annotationLayer->canUndo());
                m_toolbarViewModel->setCanRedo(m_annotationLayer && m_annotationLayer->canRedo());
            }
            if (m_selectionManager && m_selectionManager->hasSelection()) {
                requestCaptureSceneUpdate(m_selectionManager->selectionRect().adjusted(
                    -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    SelectionDirtyRegionPlanner::kAnnotationRepaintMargin));
            } else {
                requestCaptureSceneUpdate();
            }
        });

    // EmojiPickerPopup is lazy-initialized via showEmojiPickerPopup() when first needed
    // LoadingSpinner is lazy-initialized via ensureLoadingSpinner() when first needed

    // Selection toast (shows OCR/QR/auto-blur results near selection)
    m_selectionToast = new SnapTray::QmlToast(this);

    m_screenSwitchTimer = new QTimer(this);
    m_screenSwitchTimer->setInterval(50);
    connect(m_screenSwitchTimer, &QTimer::timeout,
            this, &RegionSelector::handleCursorScreenSwitch);

    m_initialRevealTimer = new QTimer(this);
    m_initialRevealTimer->setSingleShot(true);
    connect(m_initialRevealTimer, &QTimer::timeout,
            this, &RegionSelector::handleInitialRevealTimeout);

    m_initialCursorBootstrapTimer = new QTimer(this);
    m_initialCursorBootstrapTimer->setTimerType(Qt::PreciseTimer);
    m_initialCursorBootstrapTimer->setInterval(kInitialCursorBootstrapIntervalMs);
    connect(m_initialCursorBootstrapTimer, &QTimer::timeout,
            this, &RegionSelector::handleInitialCursorBootstrapTick);

    // Install application-level event filter to capture ESC even when window loses focus
    qApp->installEventFilter(this);

    // Connect to screen removal signal for graceful handling
    connect(qApp, &QGuiApplication::screenRemoved,
        this, &RegionSelector::onScreenRemoved);

    // Initialize magnifier panel component
    m_magnifierPanel = new MagnifierPanel(this);
    m_magnifierOverlay = std::make_unique<MagnifierOverlay>(m_magnifierPanel);
#ifdef Q_OS_WIN
    m_staticCaptureBackgroundWindow = std::make_unique<StaticCaptureBackgroundWindow>();
    m_captureChromeWindow = std::make_unique<CaptureChromeWindow>();
#endif
    // Deliberately not a QML overlay window: this hint panel must share the
    // RegionSelector paint/lifecycle path to avoid native window ordering bugs.
    m_shortcutHintsOverlay = std::make_unique<CaptureShortcutHintsOverlay>();
    syncMagnifierEnabledFromSettings();

    // Region control panel (QML - combines radius toggle + aspect ratio lock)
    m_regionControlViewModel = new RegionControlViewModel(this);

    int savedRatioWidth = settings.loadAspectRatioWidth();
    int savedRatioHeight = settings.loadAspectRatioHeight();
    m_regionControlViewModel->setLockedRatio(savedRatioWidth, savedRatioHeight);

    m_cornerRadius = settings.loadCornerRadius();
    m_regionControlViewModel->setCurrentRadius(m_cornerRadius);
    m_regionControlViewModel->setRadiusEnabled(settings.loadCornerRadiusEnabled());

    m_regionControlPanel = std::make_unique<SnapTray::QmlOverlayPanel>(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/panels/RegionControlPanel.qml")),
        m_regionControlViewModel, QStringLiteral("viewModel"));
    m_regionControlPanel->setParentWidget(this);

    connect(m_regionControlViewModel, &RegionControlViewModel::radiusEnabledChanged,
        this, [](bool enabled) {
            AnnotationSettingsManager::instance().saveCornerRadiusEnabled(enabled);
        });

    connect(m_regionControlViewModel, &RegionControlViewModel::lockChanged,
        this, [this](bool locked) {
            auto& settings = AnnotationSettingsManager::instance();
            if (!locked) {
                m_selectionManager->setAspectRatio(0.0);
                update();
                return;
            }

            QRect sel = m_selectionManager->selectionRect();
            int ratioWidth = sel.width();
            int ratioHeight = sel.height();
            if (ratioWidth <= 0 || ratioHeight <= 0) {
                ratioWidth = settings.loadAspectRatioWidth();
                ratioHeight = settings.loadAspectRatioHeight();
            }

            if (ratioWidth <= 0 || ratioHeight <= 0) {
                ratioWidth = 1;
                ratioHeight = 1;
            }

            int gcd = std::gcd(ratioWidth, ratioHeight);
            ratioWidth /= gcd;
            ratioHeight /= gcd;
            m_regionControlViewModel->setLockedRatio(ratioWidth, ratioHeight);
            settings.saveAspectRatio(ratioWidth, ratioHeight);
            m_selectionManager->setAspectRatio(static_cast<qreal>(ratioWidth) /
                static_cast<qreal>(ratioHeight));
            update();
        });

    connect(m_regionControlViewModel, &RegionControlViewModel::radiusChanged,
        this, &RegionSelector::onCornerRadiusChanged);

    // Multi-region list panel (QML - left dock)
    m_multiRegionListViewModel = new MultiRegionListViewModel(this);
    m_multiRegionListPanel = std::make_unique<SnapTray::QmlOverlayPanel>(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/panels/MultiRegionListPanel.qml")),
        m_multiRegionListViewModel, QStringLiteral("viewModel"));
    m_multiRegionListPanel->setParentWidget(this);

    connect(m_multiRegionListViewModel, &MultiRegionListViewModel::regionActivated,
        this, [this](int index) {
            if (!m_inputState.multiRegionMode || !m_multiRegionManager) {
                return;
            }
            if (m_inputState.replaceTargetIndex >= 0 &&
                m_inputState.replaceTargetIndex != index) {
                beginMultiRegionReplace(index);
                return;
            }
            m_multiRegionManager->setActiveIndex(index);
            update();
        });
    connect(m_multiRegionListViewModel, &MultiRegionListViewModel::regionDeleteRequested,
        this, [this](int index) {
            if (!m_inputState.multiRegionMode || !m_multiRegionManager) {
                return;
            }
            if (index < 0 || index >= m_multiRegionManager->count()) {
                return;
            }
            if (m_inputState.replaceTargetIndex == index) {
                cancelMultiRegionReplace(false);
            }
            m_multiRegionManager->removeRegion(index);
            update();
        });
    connect(m_multiRegionListViewModel, &MultiRegionListViewModel::regionReplaceRequested,
        this, &RegionSelector::beginMultiRegionReplace);
    connect(m_multiRegionListViewModel, &MultiRegionListViewModel::regionMoveRequested,
        this, [this](int fromIndex, int toIndex) {
            if (!m_inputState.multiRegionMode || !m_multiRegionManager) {
                return;
            }
            if (!m_multiRegionManager->moveRegion(fromIndex, toIndex)) {
                return;
            }

            if (m_inputState.replaceTargetIndex == fromIndex) {
                m_inputState.replaceTargetIndex = toIndex;
            } else if (fromIndex < toIndex &&
                       m_inputState.replaceTargetIndex > fromIndex &&
                       m_inputState.replaceTargetIndex <= toIndex) {
                m_inputState.replaceTargetIndex -= 1;
            } else if (toIndex < fromIndex &&
                       m_inputState.replaceTargetIndex >= toIndex &&
                       m_inputState.replaceTargetIndex < fromIndex) {
                m_inputState.replaceTargetIndex += 1;
            }
            update();
        });

    // Initialize painting component
    m_painter = new RegionPainter(this);
    m_painter->setSelectionManager(m_selectionManager);
    m_painter->setAnnotationLayer(m_annotationLayer);
    m_multiSelection = std::make_unique<AnnotationSelectionController>(m_annotationLayer);
    m_painter->setMultiSelectionController(m_multiSelection.get());
    m_painter->setToolManager(m_toolManager);
    m_painter->setMultiRegionManager(m_multiRegionManager);
    m_painter->setParentWidget(this);
#ifdef Q_OS_WIN
    if (m_captureChromeWindow) {
        m_captureChromeWindow->setSelectionManager(m_selectionManager);
        m_captureChromeWindow->setAnnotationLayer(m_annotationLayer);
        m_captureChromeWindow->setMultiSelectionController(m_multiSelection.get());
        m_captureChromeWindow->setToolManager(m_toolManager);
        m_captureChromeWindow->setShortcutHintsOverlay(m_shortcutHintsOverlay.get());
        connect(m_captureChromeWindow.get(), &CaptureChromeWindow::framePainted,
                this, &RegionSelector::commitSelectionCompletionHandoffAfterChromePaint);
    }
#endif

    // Connect multi-region signals that depend on m_painter (must be after m_painter init)
    connect(m_multiRegionManager, &MultiRegionManager::regionAdded,
        this, [this](int) {
            refreshMultiRegionListPanel();
        });
    connect(m_multiRegionManager, &MultiRegionManager::regionRemoved,
        this, [this](int removedIndex) {
            if (m_inputState.replaceTargetIndex == removedIndex) {
                cancelMultiRegionReplace(false);
            } else if (m_inputState.replaceTargetIndex > removedIndex) {
                m_inputState.replaceTargetIndex -= 1;
            }
            refreshMultiRegionListPanel();
        });
    connect(m_multiRegionManager, &MultiRegionManager::regionUpdated,
        this, [this](int) {
            const bool isSelectionInteracting = m_selectionManager &&
                (m_selectionManager->isSelecting() ||
                 m_selectionManager->isResizing() ||
                 m_selectionManager->isMoving());
            if (isSelectionInteracting) {
                m_multiRegionListRefreshPending = true;
            } else {
                refreshMultiRegionListPanel();
            }
        });
    connect(m_multiRegionManager, &MultiRegionManager::regionsReordered,
        this, [this]() {
            refreshMultiRegionListPanel();
        });
    connect(m_multiRegionManager, &MultiRegionManager::regionsCleared,
        this, [this]() {
            refreshMultiRegionListPanel();
        });

    // Initialize export manager component
    m_exportManager = new RegionExportManager(this);
    m_exportManager->setAnnotationLayer(m_annotationLayer);
    connect(m_exportManager, &RegionExportManager::saveCompleted,
        this, [this](const QPixmap& pixmap, const QImage& image, const QString& filePath) {
            m_exportInProgress = false;
            if (m_loadingSpinner && !(m_ocrInProgress || m_qrCodeInProgress || m_autoBlurInProgress)) {
                m_loadingSpinner->stop();
            }
            recordCaptureSession(image);
            emit saveCompleted(pixmap, filePath);
            close();
        });
    connect(m_exportManager, &RegionExportManager::saveFailed,
        this, [this](const QString& filePath, const QString& error) {
            m_exportInProgress = false;
            if (m_loadingSpinner && !(m_ocrInProgress || m_qrCodeInProgress || m_autoBlurInProgress)) {
                m_loadingSpinner->stop();
            }
            emit saveFailed(filePath, error);
            restoreAfterDialogCancelled();
        });

    // Initialize input handling component
    m_inputHandler = new RegionInputHandler(this);
    m_inputHandler->setSelectionManager(m_selectionManager);
    m_inputHandler->setAnnotationLayer(m_annotationLayer);
    m_inputHandler->setMultiSelectionController(m_multiSelection.get());
    m_inputHandler->setToolManager(m_toolManager);
    m_inputHandler->setTextEditor(m_textEditor);
    m_inputHandler->setTextAnnotationEditor(m_textAnnotationEditor);
    // EmojiPickerPopup is lazily created via showEmojiPickerPopup() when first needed
    m_inputHandler->setMultiRegionManager(m_multiRegionManager);
    m_inputHandler->setUpdateThrottler(&m_updateThrottler);
    m_inputHandler->setParentWidget(this);
    m_inputHandler->setSharedState(&m_inputState);
    m_inputHandler->setMagnifierVisibilityProvider([this]() {
        return shouldShowCursorCompanion();
    });
    m_inputHandler->setSelectionPreviewOverlayActiveProvider([this]() {
        return usesDetachedCaptureWindows() ||
               (m_captureChromeWindow && m_captureChromeWindow->isVisible()) ||
               (m_selectionPreviewOverlay && m_selectionPreviewOverlay->isVisible());
    });
    m_inputHandler->setFloatingUiHoverProvider([this]() {
        return isGlobalPosOverFloatingUi(QCursor::pos());
    });
    m_inputHandler->setSelectionMoveExtensionProvider([this](const QPoint& localPos) {
        return isSelectionMoveHoverExtensionAt(localPos);
    });

    // Connect input handler signals
    connect(m_inputHandler, &RegionInputHandler::toolCursorRequested,
        this, &RegionSelector::setToolCursor);
    connect(m_inputHandler, &RegionInputHandler::currentPointUpdated,
        this, [this](const QPoint&) {
            syncMagnifierOverlay();
            syncCaptureChromeWindow();
        });
    connect(m_inputHandler, qOverload<>(&RegionInputHandler::updateRequested),
        this, [this]() {
            if (requestLocalizedAnnotationInteractionUpdate()) {
                return;
            }
            requestCaptureSceneUpdate();
        });
    connect(m_inputHandler, qOverload<const QRect&>(&RegionInputHandler::updateRequested),
        this, [this](const QRect& rect) {
            resetAnnotationInteractionTracking();
            requestCaptureSceneUpdate(rect);
        });
    connect(m_inputHandler, &RegionInputHandler::toolbarClickRequested,
        this, [this](int buttonId) { handleToolbarClick(static_cast<ToolId>(buttonId)); });
    connect(m_inputHandler, &RegionInputHandler::windowDetectionRequested,
        this, [this](const QPoint& localPos) {
            if (m_traceProbe) {
                m_traceProbe->windowDetectionRequests.append(localPos);
            }
            updateWindowDetection(localPos);
        });
    connect(m_inputHandler, &RegionInputHandler::selectionFinished,
        this, [this]() {
            if (!m_inputState.multiRegionMode && m_detectedWindow
                && m_inputState.hasDetectedWindow
                && m_selectionManager->selectionRect()
                    == m_inputState.highlightedWindowRect.intersected(rect())) {
                DetectedElement selectedWindow = *m_detectedWindow;
                WindowDetector::populateWindowMetadata(selectedWindow);
                setSelectionWindowMetadata(selectedWindow.windowTitle, selectedWindow.ownerApp);
            }
            m_selectionManager->finishSelection();
            if (!m_inputState.multiRegionMode) {
                CursorManager::instance().popCursorForWidget(this, CursorContext::Selection);
            }
            if (m_inputState.multiRegionMode && m_multiRegionManager) {
                QRect sel = m_selectionManager->selectionRect();
                if (m_inputState.replaceTargetIndex >= 0) {
                    const int replaceIndex = m_inputState.replaceTargetIndex;
                    if (replaceIndex >= 0 && replaceIndex < m_multiRegionManager->count() &&
                        sel.isValid() && sel.width() > 5 && sel.height() > 5) {
                        m_multiRegionManager->updateRegion(replaceIndex, sel);
                        m_multiRegionManager->setActiveIndex(replaceIndex);
                    }
                    m_inputState.replaceTargetIndex = -1;
                    m_replaceOriginalRect = QRect();
                }
                else if (sel.isValid() && sel.width() > 5 && sel.height() > 5 &&
                    m_multiRegionManager->activeIndex() < 0) {
                    m_multiRegionManager->addRegion(sel);
                }
            }
            // Quick Pin mode: directly pin without showing toolbar
            if (m_quickPinMode && !m_inputState.multiRegionMode) {
                finishSelection();
            } else {
                syncCompletedSelectionFloatingUi();
            }
        });
    connect(m_inputHandler, &RegionInputHandler::fullScreenSelectionRequested,
        this, [this]() {
            if (!isScreenValid()) {
                return;
            }
            QRect screenGeom = m_currentScreen->geometry();
            QRect fullScreenRect = QRect(0, 0, screenGeom.width(), screenGeom.height());
            m_selectionManager->setFromDetectedWindow(fullScreenRect);
            if (!m_inputState.multiRegionMode) {
                CursorManager::instance().popCursorForWidget(this, CursorContext::Selection);
            }

            // Add full-screen region in multi-region mode
            if (m_inputState.multiRegionMode && m_multiRegionManager &&
                m_multiRegionManager->activeIndex() < 0) {
                m_multiRegionManager->addRegion(fullScreenRect);
            }

            // Quick Pin mode: directly pin without showing toolbar
            if (m_quickPinMode && !m_inputState.multiRegionMode) {
                finishSelection();
            } else {
                syncCompletedSelectionFloatingUi();
            }
        });
    connect(m_inputHandler, &RegionInputHandler::detectionCleared,
        this, [this](const QRect& previousHighlightRect, bool selectionTransition) {
            m_inputState.highlightedWindowRect = QRect();
            m_inputState.hasDetectedWindow = false;
            m_detectedWindow.reset();
            invalidateWindowHighlightTransition(previousHighlightRect, QRect(), selectionTransition);
            syncCaptureChromeWindow();
        });
    connect(m_inputHandler, &RegionInputHandler::selectionCancelledByRightClick,
        this, [this]() {
            emit selectionCancelled();
            close();
        });
    connect(m_inputHandler, &RegionInputHandler::replaceSelectionCancelled,
        this, [this]() {
            cancelMultiRegionReplace(true);
        });

    // Initialize toolbar handler component
    m_toolbarHandler = new RegionToolbarHandler(this);
    m_toolbarHandler->setToolManager(m_toolManager);
    m_toolbarHandler->setAnnotationLayer(m_annotationLayer);

    // Connect toolbar handler signals (tool state changes)
    connect(m_toolbarHandler, &RegionToolbarHandler::toolChanged,
        this, [this](ToolId tool, bool showSubToolbar) {
            // Picking a tool ends selected-annotation styling (#224).
            if (tool != m_inputState.currentTool || showSubToolbar) {
                m_annotationLayer->clearSelection();
            }
            m_inputState.currentTool = tool;
            m_inputState.showSubToolbar = showSubToolbar;
            m_toolbarViewModel->setActiveTool(showSubToolbar ? static_cast<int>(tool) : -1);
            syncRegionSubToolbar(true);
            QTimer::singleShot(0, this, &RegionSelector::syncFloatingUiCursor);
        });
    connect(m_toolbarHandler, &RegionToolbarHandler::updateRequested,
        this, qOverload<>(&QWidget::update));
    connect(m_toolbarHandler, &RegionToolbarHandler::undoRequested,
        m_annotationLayer, &AnnotationLayer::undo);
    connect(m_toolbarHandler, &RegionToolbarHandler::redoRequested,
        m_annotationLayer, &AnnotationLayer::redo);
    connect(m_toolbarHandler, &RegionToolbarHandler::cancelRequested,
        this, [this]() {
            emit selectionCancelled();
            close();
        });
    connect(m_toolbarHandler, &RegionToolbarHandler::pinRequested,
        this, &RegionSelector::finishSelection);
    connect(m_toolbarHandler, &RegionToolbarHandler::saveRequested,
        this, &RegionSelector::saveToFile);
    connect(m_toolbarHandler, &RegionToolbarHandler::copyRequested,
        this, &RegionSelector::copyToClipboard);
    connect(m_toolbarHandler, &RegionToolbarHandler::ocrRequested,
        this, &RegionSelector::performOCR);
    connect(m_toolbarHandler, &RegionToolbarHandler::qrCodeRequested,
        this, &RegionSelector::performQRCodeScan);
    connect(m_toolbarHandler, &RegionToolbarHandler::multiRegionToggled,
        this, &RegionSelector::setMultiRegionMode);
    connect(m_toolbarHandler, &RegionToolbarHandler::multiRegionDoneRequested,
        this, &RegionSelector::completeMultiRegionCapture);
    connect(m_toolbarHandler, &RegionToolbarHandler::multiRegionCancelRequested,
        this, &RegionSelector::cancelMultiRegionCapture);

    // Initialize settings helper
    m_settingsHelper = new RegionSettingsHelper(this);
    m_settingsHelper->setParentWidget(this);
    connect(m_settingsHelper, &RegionSettingsHelper::dropdownShown,
        this, [this]() {
            m_dropdownOpen = true;
            auto& authority = CursorAuthority::instance();
            if (QWidget* popup = QApplication::activePopupWidget()) {
                authority.submitWidgetRequest(
                    this, QStringLiteral("floating.popup"), CursorRequestSource::Popup,
                    cursorSpecForWidget(popup));
            }
            auto& cursorManager = CursorManager::instance();
            if (authority.modeForWidget(this) == CursorSurfaceMode::Authority) {
                cursorManager.reapplyCursorForWidget(this);
            } else {
                cursorManager.pushCursorForWidget(this, CursorContext::Override, Qt::ArrowCursor);
                cursorManager.reapplyCursorForWidget(this);
            }
        });
    connect(m_settingsHelper, &RegionSettingsHelper::dropdownHidden,
        this, [this]() {
            m_dropdownOpen = false;
            QTimer::singleShot(0, this, &RegionSelector::syncFloatingUiCursor);
        });
    connect(m_settingsHelper, &RegionSettingsHelper::fontSizeSelected,
        this, &RegionSelector::onFontSizeSelected);
    connect(m_settingsHelper, &RegionSettingsHelper::fontFamilySelected,
        this, &RegionSelector::onFontFamilySelected);
    connect(m_settingsHelper, &RegionSettingsHelper::arrowStyleSelected,
        this, &RegionSelector::onArrowStyleChanged);
    connect(m_settingsHelper, &RegionSettingsHelper::lineStyleSelected,
        this, &RegionSelector::onLineStyleChanged);

    // Initialize update throttler
    m_updateThrottler.startAll();

    // 注意: 不在此處初始化螢幕，由 CaptureManager 調用 initializeForScreen()
}

RegionSelector::~RegionSelector()
{
    SnapTray::abandonRedactionReview(m_redactionReview);
    if (m_autoBlurWatcher) {
        m_autoBlurWatcher->waitForFinished();
    }

    if (m_magnifierOverlay) {
        m_magnifierOverlay->hideOverlay();
    }

    // Clean up cursor state before destruction
    CursorManager::instance().clearAllForWidget(this);

    if (m_colorPickerDialog) {
        m_colorPickerDialog->close();
    }

    m_shapeAnnotationEditor.reset();

    // Remove event filter
    qApp->removeEventFilter(this);
}

void RegionSelector::onScreenRemoved(QScreen* screen)
{
    // Check if our current screen was removed
    if (m_currentScreen == screen || m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Current screen disconnected, closing gracefully";
        emit selectionCancelled();
        close();
    }
}

bool RegionSelector::isScreenValid() const
{
    return !m_currentScreen.isNull();
}

QWidget* RegionSelector::annotationHostWidget() const
{
    return const_cast<RegionSelector*>(this);
}

AnnotationLayer* RegionSelector::annotationLayerForContext() const
{
    return m_annotationLayer;
}

InlineTextEditor* RegionSelector::inlineTextEditorForContext() const
{
    return m_textEditor;
}

TextAnnotationEditor* RegionSelector::textAnnotationEditorForContext() const
{
    return m_textAnnotationEditor;
}

void RegionSelector::onContextColorSelected(const QColor& color)
{
    onColorSelected(color);
}

void RegionSelector::onContextMoreColorsRequested()
{
    onMoreColorsRequested();
}

void RegionSelector::onContextLineWidthChanged(int width)
{
    onLineWidthChanged(width);
}

void RegionSelector::onContextArrowStyleChanged(LineEndStyle style)
{
    onArrowStyleChanged(style);
}

void RegionSelector::onContextLineStyleChanged(LineStyle style)
{
    onLineStyleChanged(style);
}

void RegionSelector::onContextFontSizeDropdownRequested(const QPoint& pos)
{
    onFontSizeDropdownRequested(pos);
}

void RegionSelector::onContextFontFamilyDropdownRequested(const QPoint& pos)
{
    onFontFamilyDropdownRequested(pos);
}

void RegionSelector::onContextTextEditingFinished(const QString& text, const QPoint& position)
{
    onTextEditingFinished(text, position);
}

void RegionSelector::onContextTextEditingCancelled()
{
    if (m_textAnnotationEditor) {
        m_textAnnotationEditor->cancelEditing();
    }
}

void RegionSelector::syncColorToAllWidgets(const QColor& color)
{
    syncColorToRuntimeState(color);
    AnnotationSettingsManager::instance().saveColor(color);
}

void RegionSelector::syncColorToRuntimeState(const QColor& color)
{
    m_inputState.annotationColor = color;
    m_toolManager->setColor(color);
    m_toolOptionsViewModel->setCurrentColor(color);
    if (m_textEditor->isEditing()) {
        m_textEditor->setColor(color);
    }
    requestCaptureSceneUpdate();
}

void RegionSelector::onColorSelected(const QColor& color)
{
    syncColorToAllWidgets(color);
}

void RegionSelector::onMoreColorsRequested()
{
    const bool editingSelection = m_toolOptionsViewModel->editingSelection();
    if (!editingSelection) {
        m_toolOptionsViewModel->setCurrentColor(m_inputState.annotationColor);
    }

    AnnotationContext::showColorPickerDialog(
        this,
        m_colorPickerDialog,
        editingSelection ? m_toolOptionsViewModel->currentColor() : m_inputState.annotationColor,
        geometry().center(),
        [this](const QColor& color) {
            if (m_toolOptionsViewModel->routeToSelection(StyleProperty::Color, color)) {
                return;
            }
            syncColorToAllWidgets(color);
        },
        m_colorPickerDialogFactory);
}

ColorPickSource RegionSelector::colorPickSource() const
{
    ColorPickSource source;
    source.overlayGeometry = QRect(mapToGlobal(QPoint(0, 0)), size());
    source.sampleRect = source.overlayGeometry;
    source.image = m_backgroundPixmap.toImage();
    return source;
}

void RegionSelector::startColorPick()
{
    if (m_colorPickOverlay || !m_selectionManager->isComplete()) {
        return;
    }
    m_colorPickOverlay = ColorPickOverlay::begin(
        this, colorPickSource(), [this](const QColor& color) { applyPickedColor(color); });
}

void RegionSelector::applyPickedColor(const QColor& color)
{
    // Same path as the custom color dialog: a selected annotation takes the
    // color as one undoable change; otherwise it becomes the current color.
    if (m_toolOptionsViewModel->routeToSelection(StyleProperty::Color, color)) {
        return;
    }
    syncColorToAllWidgets(color);
}

void RegionSelector::onLineWidthChanged(int width)
{
    m_inputState.annotationWidth = width;
    m_toolManager->setWidth(width);
    AnnotationSettingsManager::instance().saveWidthForTool(
        m_inputState.currentTool, width);

    if (m_inputState.currentTool == ToolId::Mosaic) {
        // Cursor and painting both read the already-updated Mosaic slot.
        setToolCursor();
    }
    requestCaptureSceneUpdate();
}

void RegionSelector::onStepBadgeSizeChanged(StepBadgeSize size)
{
    m_stepBadgeSize = size;
    // Save to settings - StepBadgeToolHandler reads from AnnotationSettingsManager
    AnnotationSettingsManager::instance().saveStepBadgeSize(size);
    requestCaptureSceneUpdate();
}

void RegionSelector::onCornerRadiusChanged(int radius)
{
    m_cornerRadius = radius;
    AnnotationSettingsManager::instance().saveCornerRadius(radius);
    requestCaptureSceneUpdate();
}

void RegionSelector::showEmojiPickerPopup()
{
    if (!m_emojiPickerPopup) {
        m_emojiPickerPopup = createEmojiPickerPopup();
        m_emojiPickerPopup->setParentWidget(this);
        connect(m_emojiPickerPopup, &SnapTray::QmlEmojiPickerPopup::emojiSelected,
            this, [this](const QString& emoji) {
                if (auto* handler = dynamic_cast<EmojiStickerToolHandler*>(
                    m_toolManager->handler(ToolId::EmojiSticker))) {
                    handler->setCurrentEmoji(emoji);
                }
            });
    }
    QRect anchor = m_qmlToolbar ? m_qmlToolbar->geometry() : QRect();
    m_emojiPickerPopup->showAt(anchor);
}

void RegionSelector::syncMarkerTextSnap()
{
    if (!m_markerTextCache || !m_toolOptionsViewModel) return;
    const bool available = !m_isClosing && m_markerTextSnapSupported && !m_inputState.multiRegionMode &&
        m_inputState.replaceTargetIndex < 0 && m_selectionManager->isComplete();
    m_toolOptionsViewModel->setMarkerTextSnapAvailable(available);
    if (!available || !m_toolOptionsViewModel->markerTextSnapEnabled()) {
        m_markerTextCache->clear();
        return;
    }
    const QRect crop = CoordinateHelper::toPhysical(m_selectionManager->selectionRect(), m_devicePixelRatio)
        .intersected(m_backgroundPixmap.rect());
    TextLineGeometryCache::Key key;
    key.source = m_backgroundPixmap.cacheKey();
    key.crop = crop;
    key.imageSize = m_backgroundPixmap.size();
    key.dpr = m_devicePixelRatio;
    key.languages = OCRSettingsManager::instance().languages();
    m_markerTextCache->request(key, m_backgroundPixmap);
}

OCRManager* RegionSelector::ensureOCRManager()
{
    if (!m_ocrManager) {
        m_ocrManager = PlatformFeatures::instance().createOCRManager(this);
        if (m_ocrManager) {
            m_ocrManager->setRecognitionLanguages(OCRSettingsManager::instance().languages());
        }
    }
    return m_ocrManager;
}

QRCodeManager* RegionSelector::ensureQRCodeManager()
{
    if (!m_qrCodeManager) {
        m_qrCodeManager = new QRCodeManager(this);
    }
    return m_qrCodeManager;
}

LoadingSpinnerRenderer* RegionSelector::ensureLoadingSpinner()
{
    if (!m_loadingSpinner) {
        m_loadingSpinner = new LoadingSpinnerRenderer(this);
        connect(m_loadingSpinner, &LoadingSpinnerRenderer::needsRepaint,
            this, [this]() {
                const QRect spinnerBounds = m_loadingSpinner->bounds(
                    m_selectionManager->selectionRect().center());
                if (usesDetachedCaptureWindows() && m_captureChromeWindow) {
                    m_captureChromeWindow->markDirtyRegion(
                        QRegion(spinnerBounds), snaptray::region::CaptureChromeDirtyReason::BusySpinner);
                    syncCaptureChromeWindow();
                } else {
                    update(spinnerBounds);
                }
            });
    }
    return m_loadingSpinner;
}

int RegionSelector::effectiveCornerRadius() const
{
    QRect sel = m_selectionManager->selectionRect();
    if (sel.isEmpty()) return 0;
    // Cap radius at half the smaller dimension
    int maxRadius = qMin(sel.width(), sel.height()) / 2;
    return qMin(m_cornerRadius, maxRadius);
}

void RegionSelector::setupScreenGeometry(QScreen* screen)
{
    m_currentScreen = screen ? screen : QGuiApplication::primaryScreen();
    if (m_currentScreen.isNull()) {
        qCritical() << "RegionSelector: No valid screen available";
        return;
    }
    m_devicePixelRatio = m_currentScreen->devicePixelRatio();

    QRect screenGeom = m_currentScreen->geometry();
    applyCanvasGeometry(screenGeom.size());

    if (m_exportManager) {
        const int monitorIndex = QGuiApplication::screens().indexOf(m_currentScreen.data());
        m_exportManager->setMonitorIdentifier(
            monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown"));
        m_exportManager->setSourceScreen(m_currentScreen.data());
    }
}

void RegionSelector::applyCanvasGeometry(const QSize& logicalSize)
{
    if (!logicalSize.isValid() || logicalSize.isEmpty()) {
        return;
    }

    if (m_currentScreen) {
        setGeometry(QRect(m_currentScreen->geometry().topLeft(), logicalSize));
    }
    setFixedSize(logicalSize);

    const QRect canvasRect(QPoint(0, 0), logicalSize);
    positionMultiRegionListPanel();
    m_selectionManager->setBounds(canvasRect);
    m_toolManager->setTextEditingBounds(canvasRect);

    m_inputState.currentPoint.setX(qBound(0, m_inputState.currentPoint.x(), qMax(0, logicalSize.width() - 1)));
    m_inputState.currentPoint.setY(qBound(0, m_inputState.currentPoint.y(), qMax(0, logicalSize.height() - 1)));
}

void RegionSelector::applyCaptureContext(const SelectorCaptureContext& context)
{
    ++m_autoBlurGeneration;
    const qreal normalizedDpr = context.devicePixelRatio > 0.0 ? context.devicePixelRatio : 1.0;
    if (m_markerTextCache) {
        m_markerTextCache->clear();
        static_cast<MarkerToolHandler*>(m_toolManager->handler(ToolId::Marker))->clearHover();
    }
    m_backgroundPixmap = context.backgroundPixmap;
    m_inputHandler->setBoundarySnapSource(m_backgroundPixmap.toImage(), normalizedDpr);
    m_inputHandler->setBoundarySnapAllowed(!m_historyReplayActive);
    m_devicePixelRatio = normalizedDpr;
    m_sharedSourcePixmap = context.sharedSourcePixmap
        ? context.sharedSourcePixmap
        : std::make_shared<const QPixmap>(m_backgroundPixmap);
    m_toolManager->setSourcePixmap(m_sharedSourcePixmap);
    m_toolManager->setDevicePixelRatio(m_devicePixelRatio);
    m_exportManager->setBackgroundPixmap(m_backgroundPixmap);
    m_exportManager->setDevicePixelRatio(m_devicePixelRatio);
    m_exportManager->setSourceScreen(context.sourceScreen.data());
    if (m_multiRegionListViewModel) {
        m_multiRegionListViewModel->setCaptureContext(m_backgroundPixmap, m_devicePixelRatio);
    }

    if (m_traceProbe) {
        RegionSelectorTraceProbe::CaptureContextRecord record;
        record.backgroundPixelSize = m_backgroundPixmap.size();
        record.backgroundLogicalSize = CoordinateHelper::toLogical(
            m_backgroundPixmap.size(),
            m_devicePixelRatio);
        record.devicePixelRatio = m_devicePixelRatio;
        record.hasSourceScreen = !context.sourceScreen.isNull();
        m_traceProbe->captureContextEvents.append(record);
    }

    syncStaticCaptureBackgroundWindow();
    syncSelectionPreviewOverlay();
    syncCaptureChromeWindow();
}

void RegionSelector::refreshMagnifierContext(const QPoint& cursorPos)
{
    refreshMagnifierContext(cursorPos, m_backgroundPixmap, m_devicePixelRatio, true);
}

void RegionSelector::refreshMagnifierContext(const QPoint& cursorPos,
                                             const QPixmap& backgroundPixmap,
                                             qreal devicePixelRatio,
                                             bool preWarmCache)
{
    const qreal normalizedDpr = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    m_magnifierPanel->setDevicePixelRatio(normalizedDpr);
    m_magnifierPanel->invalidateCache();
    const bool shouldPreWarmMagnifier =
        preWarmCache &&
        m_cursorCompanionStyle == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    if (shouldPreWarmMagnifier && !backgroundPixmap.isNull()) {
        m_magnifierPanel->preWarmCache(cursorPos, backgroundPixmap);
    }
}

void RegionSelector::initializeForScreen(QScreen* screen, const QPixmap& preCapture)
{
    setSelectionWindowMetadata({}, {});
    m_historyReplayEntries.clear();
    m_historyLiveSlot = {};
    m_historyReplayIndex = -1;
    m_historyReplayActive = false;
    m_historyReplayBeautify.reset();
    m_lastScreenshotOrigin = {};
    resetInitialRevealState();
    clearPreservedSelection();
    hideSelectionPreviewOverlays();
    hideSelectionFloatingUi(false);
    m_shortcutHintsVisible = false;
    m_shortcutHintsTemporarilyHiddenByHover = false;
    if (m_regionControlPanel) m_regionControlPanel->hide();
    if (m_magnifierOverlay) m_magnifierOverlay->hideOverlay();
    setWindowOpacity(0.0);

    setupScreenGeometry(screen);
    if (!isScreenValid()) {
        qWarning() << "RegionSelector: Cannot initialize, no valid screen";
        emit selectionCancelled();
        QTimer::singleShot(0, this, &QWidget::close);
        return;
    }

    // Use pre-captured pixmap if provided, otherwise capture now
    // Pre-capture allows including popup menus in the screenshot (like Snipaste)
    if (!preCapture.isNull()) {
        applyCaptureContext({preCapture, m_devicePixelRatio, m_currentScreen});
    }
    else {
        applyCaptureContext({m_currentScreen->grabWindow(0), m_devicePixelRatio, m_currentScreen});
    }

    // 不預設選取整個螢幕，等待用戶操作
    m_selectionManager->clearSelection();
    m_inputState.highlightedWindowRect = QRect();
    m_inputState.hasDetectedWindow = false;
    m_detectedWindow.reset();
    m_forceFullRepaintOnNextWindowTransition = false;
    m_lastSelectionState = SelectionStateManager::State::None;
    m_detachedWindowDeactivateGuardPending = false;
    syncMagnifierEnabledFromSettings();

    // 將 cursor 全域座標轉換為 widget 本地座標，用於 crosshair/magnifier 初始位置
    QRect screenGeom = m_currentScreen->geometry();
    QPoint globalCursor = QCursor::pos();
    m_inputState.currentPoint = globalCursor - screenGeom.topLeft();
    applyCanvasGeometry(screenGeom.size());

    // Configure magnifier panel with device pixel ratio
    refreshMagnifierContext(m_inputState.currentPoint, m_backgroundPixmap, m_devicePixelRatio, false);

    // Reset dirty tracking for optimized QRegion-based updates
    m_inputHandler->resetDirtyTracking();

    // Note: Cursor initialization is handled by ensureCrossCursor() called from
    // CaptureManager::initializeRegionSelector() AFTER show/activate. This avoids
    // a race condition where Selection context set here would be popped by
    // updateCursorFromStateForWidget() when mouse moves during initialization.

    if (m_screenSwitchTimer && !m_screenSwitchTimer->isActive()) {
        m_screenSwitchTimer->start();
    }

    m_shortcutHintsVisible = !m_quickPinMode &&
        m_showShortcutHintsOnEntry &&
        RegionCaptureSettingsManager::instance().isShortcutHintsEnabled();
    m_shortcutHintsTemporarilyHiddenByHover = false;
    m_initialWindowDetectionMode = WindowDetector::QueryMode::TopLevelOnly;
    beginInitialRevealPreparation(m_initialWindowDetectionMode);
}

void RegionSelector::initializeWithRegion(QScreen* screen,
                                          const QRect& region,
                                          const QPixmap& preCapture)
{
    setSelectionWindowMetadata({}, {});
    m_historyReplayEntries.clear();
    m_historyLiveSlot = {};
    m_historyReplayIndex = -1;
    m_historyReplayActive = false;
    m_historyReplayBeautify.reset();
    m_lastScreenshotOrigin = {};
    resetInitialRevealState();
    clearPreservedSelection();
    hideSelectionPreviewOverlays();
    hideSelectionFloatingUi(false);
    m_shortcutHintsVisible = false;
    m_shortcutHintsTemporarilyHiddenByHover = false;
    if (m_regionControlPanel) m_regionControlPanel->hide();
    if (m_magnifierOverlay) m_magnifierOverlay->hideOverlay();
    setWindowOpacity(0.0);

    setupScreenGeometry(screen);
    if (!isScreenValid()) {
        qWarning() << "RegionSelector: Cannot initialize with region, no valid screen";
        emit selectionCancelled();
        QTimer::singleShot(0, this, &QWidget::close);
        return;
    }

    // Reuse the caller's frame when provided so the preset matches what was captured.
    if (!preCapture.isNull()) {
        applyCaptureContext({preCapture, m_devicePixelRatio, m_currentScreen});
    }
    else {
        applyCaptureContext({m_currentScreen->grabWindow(0), m_devicePixelRatio, m_currentScreen});
    }

    // Convert global region to local coordinates
    QRect screenGeom = m_currentScreen->geometry();
    QRect localRegion = region.translated(-screenGeom.topLeft());

    // Set selection from the region (this marks selection as complete)
    m_selectionManager->setSelectionRect(localRegion);
    m_selectionManager->setFromDetectedWindow(localRegion);
    m_inputState.highlightedWindowRect = QRect();
    m_inputState.hasDetectedWindow = false;
    m_detectedWindow.reset();
    m_forceFullRepaintOnNextWindowTransition = false;
    m_lastSelectionState = m_selectionManager->state();
    m_detachedWindowDeactivateGuardPending = false;
    syncMagnifierEnabledFromSettings();

    // Set cursor position
    QPoint globalCursor = QCursor::pos();
    m_inputState.currentPoint = globalCursor - screenGeom.topLeft();
    applyCanvasGeometry(screenGeom.size());
    refreshMagnifierContext(m_inputState.currentPoint, m_backgroundPixmap, m_devicePixelRatio, false);
    m_inputHandler->resetDirtyTracking();

    if (m_screenSwitchTimer && !m_screenSwitchTimer->isActive()) {
        m_screenSwitchTimer->start();
    }

    beginInitialRevealPreparation(WindowDetector::QueryMode::TopLevelOnly);
}

bool RegionSelector::beginHistoryReplay(const QString& entryId)
{
    const QList<SnapTray::HistoryEntry> entries = SnapTray::HistoryStore::loadEntries();

    int entryIndex = -1;
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).id == entryId) {
            entryIndex = i;
            break;
        }
    }

    if (entryIndex < 0) {
        return false;
    }

    // Nothing of the current edit is given up until the entry is known to load.
    QString errorMessage;
    auto document = SnapTray::loadHistoryReplayDocument(entries.at(entryIndex), &errorMessage);
    if (!document) {
        qWarning() << "RegionSelector: cannot replay history entry" << entryId << "-" << errorMessage;
        return false;
    }

    resetInitialRevealState();
    m_initialRevealState = InitialRevealState::Revealed;

    if (m_historyReplayIndex < 0) {
        snapshotLiveReplaySlot();
    }

    m_historyReplayEntries = entries;
    commitHistoryReplayEntry(entries.at(entryIndex), *document);
    setHistoryReplayIndex(entryIndex);
    return true;
}

bool RegionSelector::canNavigateHistoryReplay() const
{
    if (hasBlockingTransientUiOpen()) {
        return false;
    }
    if (m_textEditor->isEditing() ||
        (m_textAnnotationEditor && m_textAnnotationEditor->isEditing())) {
        return false;
    }
    if (m_selectionManager->isSelecting() ||
        m_selectionManager->isResizing() ||
        m_selectionManager->isMoving() ||
        m_inputState.isDrawing ||
        m_inputState.replaceTargetIndex >= 0) {
        return false;
    }
    return true;
}

void RegionSelector::navigateHistoryReplay(int direction)
{
    if (direction == 0 || !canNavigateHistoryReplay()) {
        return;
    }

    if (m_historyReplayEntries.isEmpty()) {
        m_historyReplayEntries = SnapTray::HistoryStore::loadEntries();
    }
    if (m_historyReplayEntries.isEmpty()) {
        return;
    }

    // Toward older entries with ',' and back toward the live capture with '.'.
    const int step = direction < 0 ? 1 : -1;
    const int lastIndex = static_cast<int>(m_historyReplayEntries.size()) - 1;
    int targetIndex = m_historyReplayIndex + step;
    if (targetIndex < -1 || targetIndex > lastIndex) {
        return;
    }

    // Refresh live edits on every departure, but never snapshot a no-op key
    // press or replace the live slot while browsing historical entries.
    if (m_historyReplayIndex < 0) {
        snapshotLiveReplaySlot();
    }

    // An entry that cannot be reopened is stepped over, so it never cuts off
    // the entries behind it or the way back to the live capture.
    int skipped = 0;
    for (; targetIndex >= 0 && targetIndex <= lastIndex; targetIndex += step) {
        if (loadHistoryReplayIndex(targetIndex)) {
            if (skipped > 0) {
                showHistoryReplayToast(
                    tr("Skipped %n history item(s) that can't be reopened", nullptr, skipped));
            }
            return;
        }
        ++skipped;
    }

    if (targetIndex < 0) {
        restoreLiveReplaySlot();
        if (skipped > 0) {
            showHistoryReplayToast(
                tr("Skipped %n history item(s) that can't be reopened", nullptr, skipped));
        }
        return;
    }

    // Nothing older opens. What is on screen stays exactly as it was.
    const SnapTray::HistoryEntry& next = m_historyReplayEntries.at(m_historyReplayIndex + step);
    showHistoryReplayToast(
        skipped == 1 && next.isFromNewerVersion()
            ? tr("This history item was saved by a newer version of SnapTray")
            : tr("Older history items are missing data or damaged and can't be reopened"));
}

void RegionSelector::showHistoryReplayToast(const QString& message)
{
    if (m_selectionToast) {
        m_selectionToast->showNearRect(
            SnapTray::QmlToast::Level::Error, message, currentHistorySelectionRect());
    }
}

void RegionSelector::snapshotLiveReplaySlot()
{
    m_historyLiveSlot.valid = true;
    m_historyLiveSlot.canvasLogicalSize = size();
    m_historyLiveSlot.backgroundPixmap = m_backgroundPixmap;
    m_historyLiveSlot.devicePixelRatio = m_devicePixelRatio;
    m_historyLiveSlot.selectionRect = currentHistorySelectionRect();
    m_historyLiveSlot.multiRegionMode = m_inputState.multiRegionMode;
    m_historyLiveSlot.multiRegions = currentHistoryCaptureRegions();
    m_historyLiveSlot.annotationsJson = SnapTray::serializeAnnotationLayer(*m_annotationLayer);
    m_historyLiveSlot.cornerRadius = m_cornerRadius;
    m_historyLiveSlot.windowTitle = m_selectionWindowTitle;
    m_historyLiveSlot.ownerApp = m_selectionOwnerApp;
}

void RegionSelector::restoreLiveReplaySlot()
{
    if (!m_historyLiveSlot.valid) {
        return;
    }

    clearHistoryReplaySelectionState();
    applyCanvasGeometry(m_historyLiveSlot.canvasLogicalSize);

    applyCaptureContext(
        {m_historyLiveSlot.backgroundPixmap, m_historyLiveSlot.devicePixelRatio, m_currentScreen});
    refreshMagnifierContext(m_inputState.currentPoint);

    m_cornerRadius = m_historyLiveSlot.cornerRadius;
    m_regionControlViewModel->setCurrentRadius(m_cornerRadius);
    m_painter->setCornerRadius(m_cornerRadius);

    if (m_historyLiveSlot.multiRegionMode) {
        setMultiRegionMode(true);
        if (m_multiRegionManager) {
            m_multiRegionManager->setRegions(m_historyLiveSlot.multiRegions);
            refreshMultiRegionListPanel();
        }
        m_selectionManager->clearSelection();
    }
    else {
        if (m_inputState.multiRegionMode) {
            setMultiRegionMode(false);
        }
        if (m_historyLiveSlot.selectionRect.isValid() && !m_historyLiveSlot.selectionRect.isEmpty()) {
            m_selectionManager->setSelectionRect(m_historyLiveSlot.selectionRect);
            m_selectionManager->setFromDetectedWindow(m_historyLiveSlot.selectionRect);
        }
        else {
            m_selectionManager->clearSelection();
        }
    }

    if (m_historyLiveSlot.annotationsJson.isEmpty()) {
        m_annotationLayer->replaceItems({});
    } else {
        QString errorMessage;
        SnapTray::deserializeAnnotationLayer(
            m_historyLiveSlot.annotationsJson, m_annotationLayer, m_sharedSourcePixmap, &errorMessage);
    }

    m_historyReplayIndex = -1;
    m_historyReplayActive = false;
    m_historyReplayBeautify.reset();
    m_inputHandler->setBoundarySnapAllowed(true);
    setSelectionWindowMetadata(m_historyLiveSlot.windowTitle, m_historyLiveSlot.ownerApp);
    update();
}

bool RegionSelector::loadHistoryReplayIndex(int index)
{
    if (index < 0 || index >= m_historyReplayEntries.size()) {
        return false;
    }

    if (!applyHistoryReplayEntry(m_historyReplayEntries.at(index))) {
        return false;
    }

    setHistoryReplayIndex(index);
    return true;
}

void RegionSelector::setHistoryReplayIndex(int index)
{
    m_historyReplayIndex = index;
    m_historyReplayActive = true;
    m_inputHandler->setBoundarySnapAllowed(false);
}

bool RegionSelector::applyHistoryReplayEntry(const SnapTray::HistoryEntry& entry)
{
    QString errorMessage;
    auto document = SnapTray::loadHistoryReplayDocument(entry, &errorMessage);
    if (!document) {
        qWarning() << "RegionSelector: cannot replay history entry" << entry.id << "-" << errorMessage;
        return false;
    }

    commitHistoryReplayEntry(entry, *document);
    return true;
}

void RegionSelector::commitHistoryReplayEntry(const SnapTray::HistoryEntry& entry,
                                              SnapTray::HistoryReplayDocument& document)
{
    // Everything that can fail has already succeeded; from here the picture changes.
    m_historyReplayBeautify.reset();
    clearHistoryReplaySelectionState();
    applyCanvasGeometry(document.canvasLogicalSize);

    applyCaptureContext(
        {document.canvas, document.devicePixelRatio, m_currentScreen, document.sourcePixmap});
    refreshMagnifierContext(m_inputState.currentPoint);

    m_cornerRadius = entry.cornerRadius;
    m_regionControlViewModel->setCurrentRadius(m_cornerRadius);
    m_painter->setCornerRadius(m_cornerRadius);

    if (!entry.captureRegions.isEmpty()) {
        setMultiRegionMode(true);
        if (m_multiRegionManager) {
            m_multiRegionManager->setRegions(entry.captureRegions);
            refreshMultiRegionListPanel();
        }
        m_selectionManager->clearSelection();
    }
    else {
        if (m_inputState.multiRegionMode) {
            setMultiRegionMode(false);
        }
        if (entry.selectionRect.isValid() && !entry.selectionRect.isEmpty()) {
            m_selectionManager->setSelectionRect(entry.selectionRect);
            m_selectionManager->setFromDetectedWindow(entry.selectionRect);
        }
    }

    m_annotationLayer->replaceItems(std::move(document.annotations));

    setSelectionWindowMetadata(entry.windowTitle, entry.ownerApp);
    m_historyReplayBeautify = entry.beautify;
    if (m_historyReplayBeautify && !m_historyReplayBeautify->historyBackgroundPath.isEmpty()) {
        // Take the background now: pinning or saving records a new entry,
        // which can prune this one before Beautify ever opens.
        m_historyReplayBeautify->backgroundImageData =
            SnapTray::BeautifyBackgroundImage::readOriginal(m_historyReplayBeautify->historyBackgroundPath);
    }
    update();
}

void RegionSelector::clearHistoryReplaySelectionState()
{
    clearPreservedSelection();
    cancelMultiRegionReplace(false);
    m_inputState.highlightedWindowRect = QRect();
    m_inputState.hasDetectedWindow = false;
    m_detectedWindow.reset();
    if (m_multiRegionManager) {
        m_multiRegionManager->clear();
    }
    m_selectionManager->clearSelection();
}

void RegionSelector::setSelectionWindowMetadata(const QString& title, const QString& ownerApp)
{
    m_selectionWindowTitle = title;
    m_selectionOwnerApp = ownerApp;
    if (m_exportManager) {
        m_exportManager->setWindowMetadata(title, ownerApp);
    }
}

void RegionSelector::rememberLastCaptureRegion(const QRect& globalRect, QScreen* screen) const
{
    // `snaptray gui --last-region` starts from this.
    RegionCaptureSettingsManager::instance().setLastCaptureRegion(
        globalRect, screen ? screen->name() : QString());
}

void RegionSelector::recordCaptureSession(const QPixmap& resultPixmap)
{
    if (resultPixmap.isNull()) {
        return;
    }
    rememberLastCaptureRegion(localToGlobal(currentHistorySelectionRect()), m_currentScreen);

    auto snapshot = makeHistoryCaptureSnapshot();
    if (!snapshot.has_value()) {
        return;
    }

    m_lastScreenshotOrigin = snapshot->origin;
    const QPixmap resultPixmapCopy = resultPixmap;
    QTimer::singleShot(0, qApp, [snapshot = std::move(*snapshot), resultPixmapCopy]() mutable {
        if (resultPixmapCopy.isNull()) {
            return;
        }
        PendingHistorySubmission submission{std::move(snapshot), resultPixmapCopy.toImage()};
        if (submission.resultImage.isNull() || submission.snapshot.backgroundPixmap.isNull()) {
            return;
        }
        SnapTray::HistoryRecorder::instance().submitCaptureSession(
            RegionSelector::buildCaptureSessionWriteRequest(submission));
    });
}

void RegionSelector::recordCaptureSession(const QImage& resultImage)
{
    if (resultImage.isNull()) {
        return;
    }
    rememberLastCaptureRegion(localToGlobal(currentHistorySelectionRect()), m_currentScreen);

    auto snapshot = makeHistoryCaptureSnapshot();
    if (!snapshot.has_value()) {
        return;
    }

    submitPendingHistorySubmission(PendingHistorySubmission{
        std::move(*snapshot),
        resultImage
    });
}

std::optional<RegionSelector::HistoryCaptureSnapshot> RegionSelector::makeHistoryCaptureSnapshot(
    const QDateTime& createdAt) const
{
    if (m_backgroundPixmap.isNull() || !m_annotationLayer) {
        return std::nullopt;
    }

    const QRect selectionRect = currentHistorySelectionRect();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return std::nullopt;
    }

    HistoryCaptureSnapshot snapshot;
    snapshot.origin.id = SnapTray::HistoryStore::newEntryId(createdAt);
    snapshot.backgroundPixmap = m_backgroundPixmap;
    snapshot.selectionRect = selectionRect;
    snapshot.captureRegions = currentHistoryCaptureRegions();
    snapshot.annotationsJson = SnapTray::serializeAnnotationLayer(*m_annotationLayer);
    snapshot.devicePixelRatio = m_devicePixelRatio;
    snapshot.canvasLogicalSize = size();
    snapshot.cornerRadius = m_cornerRadius;
    snapshot.maxEntries = PinWindowSettingsManager::instance().loadMaxCacheFiles();
    snapshot.createdAt = createdAt;
    snapshot.origin.windowTitle = m_selectionWindowTitle;
    snapshot.origin.ownerApp = m_selectionOwnerApp;
    snapshot.origin.regionIndex = m_inputState.multiRegionMode && m_multiRegionManager
        ? m_multiRegionManager->activeIndex() : -1;
    snapshot.origin.globalRect = localToGlobal(selectionRect);
    snapshot.origin.beautify = m_historyReplayBeautify;
    return snapshot;
}

void RegionSelector::submitPendingHistorySubmission(PendingHistorySubmission submission)
{
    m_lastScreenshotOrigin = submission.snapshot.origin;
    QTimer::singleShot(0, qApp, [submission = std::move(submission)]() mutable {
        if (submission.resultImage.isNull() ||
            submission.snapshot.backgroundPixmap.isNull() ||
            !submission.snapshot.selectionRect.isValid() ||
            submission.snapshot.selectionRect.isEmpty()) {
            return;
        }
        SnapTray::HistoryRecorder::instance().submitCaptureSession(
            RegionSelector::buildCaptureSessionWriteRequest(submission));
    });
}

SnapTray::CaptureSessionWriteRequest RegionSelector::buildCaptureSessionWriteRequest(
    const PendingHistorySubmission& submission)
{
    SnapTray::CaptureSessionWriteRequest request;
    request.id = submission.snapshot.origin.id;
    request.canvasImage = submission.snapshot.backgroundPixmap.toImage();
    request.resultImage = submission.resultImage;
    request.selectionRect = submission.snapshot.selectionRect;
    request.captureRegions = submission.snapshot.captureRegions;
    request.annotationsJson = submission.snapshot.annotationsJson;
    request.devicePixelRatio = submission.snapshot.devicePixelRatio;
    request.canvasLogicalSize = submission.snapshot.canvasLogicalSize;
    request.cornerRadius = submission.snapshot.cornerRadius;
    request.maxEntries = submission.snapshot.maxEntries;
    request.createdAt = submission.snapshot.createdAt;
    request.windowTitle = submission.snapshot.origin.windowTitle;
    request.ownerApp = submission.snapshot.origin.ownerApp;
    return request;
}

QRect RegionSelector::currentHistorySelectionRect() const
{
    if (m_inputState.multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 0) {
        return m_multiRegionManager->boundingBox();
    }
    return m_selectionManager->selectionRect();
}

QVector<MultiRegionManager::Region> RegionSelector::currentHistoryCaptureRegions() const
{
    if (m_inputState.multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 0) {
        return m_multiRegionManager->regions();
    }
    return {};
}

QPixmap RegionSelector::capturePlainSelectionPixmap() const
{
    if (!m_selectionManager || m_backgroundPixmap.isNull()) {
        return {};
    }

    const QRect sel = m_selectionManager->selectionRect();
    if (!sel.isValid() || sel.isEmpty()) {
        return {};
    }

    const QRect physicalRect = CoordinateHelper::toPhysicalCoveringRect(sel, m_devicePixelRatio);
    const QRect clampedPhysicalRect = physicalRect.intersected(m_backgroundPixmap.rect());
    if (clampedPhysicalRect.isEmpty()) {
        return {};
    }

    QPixmap selectedRegion = m_backgroundPixmap.copy(clampedPhysicalRect);
    if (selectedRegion.isNull()) {
        return {};
    }

    selectedRegion.setDevicePixelRatio(m_devicePixelRatio);
    return selectedRegion;
}

QImage RegionSelector::capturePlainSelectionImage() const
{
    const QPixmap selectedPixmap = capturePlainSelectionPixmap();
    return selectedPixmap.isNull() ? QImage() : selectedPixmap.toImage();
}

void RegionSelector::setQuickPinMode(bool enabled)
{
    m_quickPinMode = enabled;
    if (enabled) {
        hideShortcutHints();
    }
}

void RegionSelector::setShowShortcutHintsOnEntry(bool enabled)
{
    m_showShortcutHintsOnEntry = enabled;
}

void RegionSelector::syncMagnifierEnabledFromSettings()
{
    m_cursorCompanionStyle =
        RegionCaptureSettingsManager::instance().cursorCompanionStyle();
    m_magnifierEnabled =
        m_cursorCompanionStyle ==
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    if (m_shortcutHintsOverlay) {
        m_shortcutHintsOverlay->setMagnifierEnabled(m_magnifierEnabled);
    }
}

bool RegionSelector::isSelectionComplete() const
{
    return m_selectionManager && m_selectionManager->isComplete();
}

void RegionSelector::setWindowDetector(WindowDetector* detector)
{
    m_windowDetector = detector;
}

void RegionSelector::switchToScreen(QScreen* screen, bool preserveCompletedSelection)
{
    if (m_exportInProgress || m_isClosing) {
        return;
    }

    resetInitialRevealState();
    m_initialRevealState = InitialRevealState::Revealed;
    hideSelectionPreviewOverlays();

    QScreen* targetScreen = screen ? screen : QGuiApplication::primaryScreen();
    if (!targetScreen) {
        return;
    }
    if (m_currentScreen == targetScreen) {
        return;
    }

    if (!m_inputState.multiRegionMode &&
        preserveCompletedSelection &&
        m_selectionManager->isComplete()) {
        preserveCompletedSelectionSnapshot();
    }

    // Grab the target screen before moving this top-level overlay window.
    QPixmap newBackground = targetScreen->grabWindow(0);
    if (newBackground.isNull()) {
        qWarning() << "RegionSelector: Failed to capture target screen";
        return;
    }

    // --- Phase 1: Pre-compute expensive caches BEFORE moving the window ---
    const QRect targetGeometry = targetScreen->geometry();
    const qreal targetDpr = targetScreen->devicePixelRatio();

    QPoint localCursor = QCursor::pos() - targetGeometry.topLeft();
    localCursor.setX(qBound(0, localCursor.x(), qMax(0, targetGeometry.width() - 1)));
    localCursor.setY(qBound(0, localCursor.y(), qMax(0, targetGeometry.height() - 1)));

    refreshMagnifierContext(localCursor, newBackground, targetDpr, true);

    // --- Phase 2: Hide window from DWM, reconfigure geometry + state ---
    // setUpdatesEnabled(false) only suppresses Qt paint events — DWM still composites
    // the old backing-store at the new position when setGeometry() moves the window.
    // Making the window transparent prevents DWM from showing stale content.
    if (m_magnifierOverlay) {
        m_magnifierOverlay->hideOverlay();
    }
    setWindowOpacity(0.0);
    setUpdatesEnabled(false);

    setupScreenGeometry(targetScreen);
    if (!isScreenValid()) {
        qWarning() << "RegionSelector: Screen switch failed, no valid screen";
        setUpdatesEnabled(true);
        setWindowOpacity(1.0);
        return;
    }

    setGeometry(targetGeometry);

    applyCaptureContext({newBackground, m_devicePixelRatio, m_currentScreen});

    if (m_multiRegionManager) {
        m_multiRegionManager->clear();
    }
    if (m_inputState.multiRegionMode) {
        clearPreservedSelection();
        cancelMultiRegionReplace(false);
        refreshMultiRegionListPanel();
    }
    m_annotationLayer->clear();
    m_selectionManager->clearSelection();

    m_inputState.highlightedWindowRect = QRect();
    m_inputState.hasDetectedWindow = false;
    m_detectedWindow.reset();
    m_inputState.currentPoint = localCursor;
    m_inputHandler->resetDirtyTracking();
    m_forceFullRepaintOnNextWindowTransition = false;
    m_lastSelectionState = m_selectionManager ? m_selectionManager->state()
                                              : SelectionStateManager::State::None;
    m_detachedWindowDeactivateGuardPending = false;

    // --- Phase 3: Paint correct content into backing store, then reveal ---
    setUpdatesEnabled(true);
    repaint();
    setWindowOpacity(1.0);

    refreshWindowDetectorForCurrentScreen();
    raiseWindowAboveMenuBar(this);
    activateWindow();
    raise();
    ensureCrossCursor();
}

void RegionSelector::handleCursorScreenSwitch()
{
    if (m_isClosing || !isVisible() || !isScreenValid() || m_historyReplayActive) {
        return;
    }
    if (hasBlockingTransientUiOpen()) {
        return;
    }
    if (m_textEditor->isEditing() ||
        (m_textAnnotationEditor && m_textAnnotationEditor->isEditing())) {
        return;
    }
    if (m_selectionManager->isSelecting() ||
        m_selectionManager->isResizing() ||
        m_selectionManager->isMoving() ||
        m_inputState.isDrawing) {
        return;
    }

    QScreen* cursorScreen = QGuiApplication::screenAt(QCursor::pos());
    if (!cursorScreen) {
        cursorScreen = QGuiApplication::primaryScreen();
    }
    if (!cursorScreen || m_currentScreen == cursorScreen) {
        return;
    }

    const bool preserveSingleSelection =
        !m_inputState.multiRegionMode && m_selectionManager->isComplete();
    switchToScreen(cursorScreen, preserveSingleSelection);
}

void RegionSelector::preserveCompletedSelectionSnapshot()
{
    if (!m_selectionManager->isComplete()) {
        return;
    }

    const QRect selectionRect = m_selectionManager->selectionRect();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return;
    }

    const QPixmap selectedRegion = m_exportManager->getSelectedRegion(
        selectionRect, effectiveCornerRadius());
    if (selectedRegion.isNull()) {
        return;
    }
    auto historySnapshot = makeHistoryCaptureSnapshot();
    if (!historySnapshot) {
        return;
    }

    m_preservedGlobalSelectionRect = QRect(
        localToGlobal(selectionRect.topLeft()),
        selectionRect.size());
    m_preservedSelectionPixmap = selectedRegion;
    m_preservedHistorySnapshot = std::move(historySnapshot);
    m_hasPreservedSelection = m_preservedGlobalSelectionRect.isValid() &&
                              !m_preservedGlobalSelectionRect.isEmpty();
}

void RegionSelector::clearPreservedSelection()
{
    m_hasPreservedSelection = false;
    m_preservedGlobalSelectionRect = QRect();
    m_preservedSelectionPixmap = QPixmap();
    m_preservedHistorySnapshot.reset();
}

void RegionSelector::finishPreservedSelection()
{
    if (m_isClosing || !m_hasPreservedSelection ||
        m_preservedSelectionPixmap.isNull() ||
        !m_preservedGlobalSelectionRect.isValid() ||
        m_preservedGlobalSelectionRect.isEmpty()) {
        return;
    }

    const QPixmap result = m_preservedSelectionPixmap;
    const QRect globalRect = m_preservedGlobalSelectionRect;
    auto snapshot = std::move(m_preservedHistorySnapshot);
    clearPreservedSelection();
    if (snapshot) {
        submitPendingHistorySubmission({std::move(*snapshot), result.toImage()});
    }
    rememberLastCaptureRegion(globalRect, QGuiApplication::screenAt(globalRect.center()));
    emit regionSelected(result, globalRect.topLeft(), globalRect);
    close();
}

void RegionSelector::refreshWindowDetectorForCurrentScreen()
{
    if (!m_windowDetector || !m_windowDetector->isEnabled() || m_currentScreen.isNull()) {
        return;
    }

    m_windowDetector->setScreen(m_currentScreen.data());
    m_windowDetector->refreshWindowListAsync(WindowDetector::QueryMode::TopLevelOnly);

    if (m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly) ||
        m_windowDetector->isRefreshComplete()) {
        refreshWindowDetectionAtCursor(WindowDetector::QueryMode::TopLevelOnly);
    } else {
        connect(m_windowDetector, &WindowDetector::windowListReady,
                this, [this]() {
                    refreshWindowDetectionAtCursor(WindowDetector::QueryMode::TopLevelOnly);
                }, Qt::SingleShotConnection);
    }
}

void RegionSelector::resetInitialRevealState()
{
    ++m_initialRevealToken;
    m_initialRevealState = InitialRevealState::Revealed;
    m_initialRevealCursorPos = QPoint();
    m_forceFullRepaintOnNextWindowTransition = false;
    m_detachedCaptureWindowsNeedFullClear = false;
    m_selectionCompletionHandoffPending = false;
    m_detachedWindowDeactivateGuardPending = false;
    m_hostFallbackCursorCompanionRect = QRect();

    if (m_initialRevealTimer) {
        m_initialRevealTimer->stop();
    }

    if (m_initialRevealWindowListReadyConnection) {
        disconnect(m_initialRevealWindowListReadyConnection);
        m_initialRevealWindowListReadyConnection = {};
    }

    stopInitialCursorBootstrapSync();
}

void RegionSelector::invalidateWindowHighlightTransition(const QRect& previousHighlightRect,
                                                         const QRect& nextHighlightRect,
                                                         bool preferFullRepaint)
{
    if (usesDetachedCaptureWindows()) {
        requestCaptureSceneUpdate();
        return;
    }

    if (shouldForceFullWindowHighlightTransitionRepaint(preferFullRepaint)) {
        m_forceFullRepaintOnNextWindowTransition = true;
        requestCaptureSceneUpdate();
        return;
    }

    const QRect oldVisualRect =
        paddedWindowHighlightVisualRect(m_painter, previousHighlightRect);
    const QRect newVisualRect =
        paddedWindowHighlightVisualRect(m_painter, nextHighlightRect);

    if (!oldVisualRect.isNull()) {
        requestCaptureSceneUpdate(oldVisualRect);
    }
    if (!newVisualRect.isNull()) {
        requestCaptureSceneUpdate(newVisualRect);
    }
}

bool RegionSelector::shouldForceFullWindowHighlightTransitionRepaint(bool preferFullRepaint) const
{
#ifdef Q_OS_WIN
    return !usesDetachedCaptureWindows() &&
           preferFullRepaint &&
           m_selectionManager &&
           (m_selectionManager->isSelecting() ||
            (m_selectionPreviewOverlay && m_selectionPreviewOverlay->isVisible()));
#else
    Q_UNUSED(preferFullRepaint);
    return false;
#endif
}

void RegionSelector::beginInitialRevealPreparation(WindowDetector::QueryMode initialQueryMode)
{
    m_initialRevealState = InitialRevealState::Preparing;
    m_initialWindowDetectionMode = initialQueryMode;
    m_initialRevealCursorPos = m_inputState.currentPoint;

    if (!rect().isNull()) {
        m_initialRevealCursorPos.setX(
            qBound(0, m_initialRevealCursorPos.x(), qMax(0, width() - 1)));
        m_initialRevealCursorPos.setY(
            qBound(0, m_initialRevealCursorPos.y(), qMax(0, height() - 1)));
    }
    m_inputState.currentPoint = m_initialRevealCursorPos;

    if (m_magnifierOverlay) {
        m_magnifierOverlay->hideOverlay();
    }
    if (m_staticCaptureBackgroundWindow) {
        m_staticCaptureBackgroundWindow->hideOverlay();
    }
    if (m_captureChromeWindow) {
        m_captureChromeWindow->hideOverlay();
    }

    refreshMagnifierContext(m_initialRevealCursorPos);

    const bool skipInitialWindowDetection =
        m_historyReplayActive ||
        (m_selectionManager && m_selectionManager->hasSelection()) ||
        !m_windowDetector ||
        !m_windowDetector->isEnabled();

    if (!skipInitialWindowDetection &&
        (m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly) ||
         m_windowDetector->isRefreshComplete())) {
        applyInitialWindowDetection(initialQueryMode);
    }

    m_initialRevealState = InitialRevealState::ReadyToReveal;
    maybeStartInitialRevealWait();
}

void RegionSelector::maybeStartInitialRevealWait()
{
    if (!m_windowDetector || !m_windowDetector->isEnabled() || m_historyReplayActive) {
        return;
    }

    if (m_initialRevealWindowListReadyConnection) {
        disconnect(m_initialRevealWindowListReadyConnection);
        m_initialRevealWindowListReadyConnection = {};
    }

    if (!m_windowDetector->isRefreshComplete()) {
        const quint64 token = m_initialRevealToken;
        m_initialRevealWindowListReadyConnection = connect(
            m_windowDetector,
            &WindowDetector::windowListReady,
            this,
            [this, token]() {
                if (token != m_initialRevealToken) {
                    return;
                }
                handleInitialRevealDetectorReady();
            },
            Qt::SingleShotConnection);
        if (m_initialRevealTimer) {
            m_initialRevealTimer->start(kInitialRevealTimeoutMs);
        }
        return;
    }

    if (m_initialRevealState == InitialRevealState::ReadyToReveal ||
        m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly) ||
        m_windowDetector->isRefreshComplete()) {
        handleInitialRevealDetectorReady();
    } else if (m_initialRevealTimer) {
        m_initialRevealTimer->stop();
    }
}

void RegionSelector::handleInitialRevealDetectorReady()
{
    if (m_isClosing || !isScreenValid()) {
        return;
    }

    if (m_initialRevealState == InitialRevealState::Preparing ||
        m_initialRevealState == InitialRevealState::ReadyToReveal) {
        syncCurrentPointToLiveCursor(true);
        applyInitialWindowDetection(m_initialWindowDetectionMode);
        m_initialRevealState = InitialRevealState::ReadyToReveal;
        commitInitialReveal();
        return;
    }

    if (m_initialRevealState == InitialRevealState::Revealed &&
        !m_historyReplayActive &&
        m_selectionManager &&
        !m_selectionManager->hasSelection()) {
        if (!m_windowDetector->isWindowCacheReady(
                WindowDetector::QueryMode::IncludeChildControls)) {
            if (m_windowDetector->isRefreshComplete()) {
                m_windowDetector->refreshWindowListAsync(
                    WindowDetector::QueryMode::IncludeChildControls);
            }
            maybeStartInitialRevealWait();
            return;
        }
        refreshWindowDetectionAtCursor(WindowDetector::QueryMode::IncludeChildControls);
    }
}

void RegionSelector::handleInitialRevealTimeout()
{
    const bool waitingForReveal =
        m_initialRevealState == InitialRevealState::Preparing ||
        m_initialRevealState == InitialRevealState::ReadyToReveal;
    if (!waitingForReveal ||
        m_isClosing ||
        !isScreenValid()) {
        return;
    }

    if (m_windowDetector &&
        m_windowDetector->isEnabled() &&
        (m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly) ||
         m_windowDetector->isRefreshComplete())) {
        handleInitialRevealDetectorReady();
        return;
    }

    m_initialRevealState = InitialRevealState::ReadyToReveal;
    commitInitialReveal();
}

void RegionSelector::syncCurrentPointToLiveCursor(bool preWarmMagnifierCache)
{
    if (!isScreenValid()) {
        return;
    }

    const QRect screenGeometry = m_currentScreen->geometry();
    QPoint localCursor = QCursor::pos() - screenGeometry.topLeft();
    localCursor.setX(qBound(0, localCursor.x(), qMax(0, width() - 1)));
    localCursor.setY(qBound(0, localCursor.y(), qMax(0, height() - 1)));

    const QPoint previousPoint = m_inputState.currentPoint;
    if (localCursor == previousPoint) {
        return;
    }

    m_inputState.currentPoint = localCursor;
    if (preWarmMagnifierCache) {
        refreshMagnifierContext(localCursor, m_backgroundPixmap, m_devicePixelRatio, true);
    }
}

void RegionSelector::startInitialCursorBootstrapSync()
{
    if (!m_initialCursorBootstrapTimer) {
        return;
    }

    m_initialCursorBootstrapTicksRemaining =
        qMax(1, kInitialCursorBootstrapDurationMs / kInitialCursorBootstrapIntervalMs);
    m_initialCursorBootstrapTimer->start();
}

void RegionSelector::stopInitialCursorBootstrapSync()
{
    m_initialCursorBootstrapTicksRemaining = 0;
    if (m_initialCursorBootstrapTimer) {
        m_initialCursorBootstrapTimer->stop();
    }
}

void RegionSelector::handleInitialCursorBootstrapTick()
{
    if (!m_initialCursorBootstrapTimer ||
        !m_initialCursorBootstrapTimer->isActive() ||
        m_isClosing ||
        !isVisible() ||
        m_initialRevealState != InitialRevealState::Revealed ||
        !isScreenValid()) {
        stopInitialCursorBootstrapSync();
        return;
    }

    const QPoint previousPoint = m_inputState.currentPoint;
    syncCurrentPointToLiveCursor(false);
    if (m_inputState.currentPoint != previousPoint) {
        syncMagnifierOverlay();
        syncCaptureChromeWindow();
        requestCaptureSceneUpdate();
    }

    if (--m_initialCursorBootstrapTicksRemaining <= 0) {
        stopInitialCursorBootstrapSync();
    }
}

void RegionSelector::applyInitialWindowDetection(WindowDetector::QueryMode queryMode)
{
    if (!m_windowDetector || !m_windowDetector->isEnabled() || !m_currentScreen) {
        return;
    }

    const QPoint detectionPos =
        m_inputState.currentPoint != m_initialRevealCursorPos
        ? m_inputState.currentPoint
        : m_initialRevealCursorPos;
    updateWindowDetection(detectionPos, queryMode);
}

void RegionSelector::commitInitialReveal()
{
    if (m_initialRevealState != InitialRevealState::ReadyToReveal ||
        m_isClosing ||
        !isVisible() ||
        !isScreenValid()) {
        return;
    }

    if (m_initialRevealTimer) {
        m_initialRevealTimer->stop();
    }

    syncCurrentPointToLiveCursor(true);
    setWindowOpacity(1.0);
    m_initialRevealState = InitialRevealState::Revealed;
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
    repaint();
    startInitialCursorBootstrapSync();
    QTimer::singleShot(0, this, &RegionSelector::syncFloatingUiCursor);
    scheduleInitialRevealRefinement();
}

void RegionSelector::scheduleInitialRevealRefinement()
{
    if (m_historyReplayActive ||
        !m_windowDetector ||
        !m_windowDetector->isEnabled() ||
        !m_selectionManager ||
        m_selectionManager->hasSelection()) {
        return;
    }

    const quint64 token = m_initialRevealToken;
    QTimer::singleShot(0, this, [this, token]() {
        if (token != m_initialRevealToken ||
            m_isClosing ||
            m_initialRevealState != InitialRevealState::Revealed ||
            !isVisible() ||
            !isScreenValid() ||
            !m_windowDetector ||
            !m_windowDetector->isEnabled() ||
            !m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly)) {
            return;
        }

        if (shouldKeepTopLevelWindowDetection(m_inputState.currentPoint)) {
            return;
        }

        if (!m_windowDetector->isWindowCacheReady(
                WindowDetector::QueryMode::IncludeChildControls)) {
            if (m_windowDetector->isRefreshComplete()) {
                m_windowDetector->refreshWindowListAsync(
                    WindowDetector::QueryMode::IncludeChildControls);
            }
            maybeStartInitialRevealWait();
            return;
        }

        refreshWindowDetectionAtCursor(WindowDetector::QueryMode::IncludeChildControls);
    });
}

void RegionSelector::refreshMultiRegionListPanel()
{
    if (!m_multiRegionListViewModel || !m_multiRegionManager) {
        return;
    }

    m_multiRegionListRefreshPending = false;
    m_multiRegionListViewModel->setCaptureContext(m_backgroundPixmap, m_devicePixelRatio);
    m_multiRegionListViewModel->setRegions(m_multiRegionManager->regions());
    m_multiRegionListViewModel->setActiveIndex(m_multiRegionManager->activeIndex());
}

void RegionSelector::beginMultiRegionReplace(int index)
{
    if (!m_inputState.multiRegionMode || !m_multiRegionManager) {
        return;
    }
    if (index < 0 || index >= m_multiRegionManager->count()) {
        return;
    }
    if (m_inputState.replaceTargetIndex >= 0 && m_inputState.replaceTargetIndex != index) {
        cancelMultiRegionReplace(false);
    }

    m_inputState.currentTool = ToolId::Selection;
    if (m_toolManager) {
        m_toolManager->setCurrentTool(ToolId::Selection);
    }
    m_inputState.showSubToolbar = false;
    m_inputState.replaceTargetIndex = index;
    syncRegionSubToolbar(true);
    m_replaceOriginalRect = m_multiRegionManager->regionRect(index);

    m_multiRegionManager->setActiveIndex(index);
    m_selectionManager->clearSelection();
    m_selectionManager->setSelectionRect(m_replaceOriginalRect);
    syncFloatingUiCursor();
    update();
}

void RegionSelector::cancelMultiRegionReplace(bool restoreSelection)
{
    const int replaceIndex = m_inputState.replaceTargetIndex;
    if (replaceIndex < 0) {
        return;
    }

    if (restoreSelection && m_multiRegionManager &&
        replaceIndex < m_multiRegionManager->count()) {
        const QRect restoreRect = m_replaceOriginalRect.isValid()
            ? m_replaceOriginalRect
            : m_multiRegionManager->regionRect(replaceIndex);
        m_multiRegionManager->setActiveIndex(replaceIndex);
        m_selectionManager->clearSelection();
        if (restoreRect.isValid() && !restoreRect.isEmpty()) {
            m_selectionManager->setSelectionRect(restoreRect);
        }
    }

    m_inputState.replaceTargetIndex = -1;
    m_replaceOriginalRect = QRect();
    update();
}

void RegionSelector::refreshWindowDetectionAtCursor()
{
    refreshWindowDetectionAtCursor(WindowDetector::QueryMode::IncludeChildControls);
}

void RegionSelector::refreshWindowDetectionAtCursor(WindowDetector::QueryMode queryMode)
{
    if (!m_windowDetector || !m_windowDetector->isEnabled() || !m_currentScreen) {
        return;
    }

    const auto globalPos = QCursor::pos();
    const auto localPos = globalToLocal(globalPos);
    updateWindowDetection(localPos, queryMode);
}

void RegionSelector::updateWindowDetection(const QPoint& localPos)
{
    updateWindowDetection(localPos, WindowDetector::QueryMode::IncludeChildControls);
}

void RegionSelector::updateWindowDetection(const QPoint& localPos,
                                           WindowDetector::QueryMode queryMode)
{
    if (!m_windowDetector || !m_windowDetector->isEnabled() || !m_currentScreen) {
        return;
    }

    const WindowDetector::QueryMode effectiveQueryMode =
        effectiveWindowDetectionQueryMode(localPos, queryMode);

    if (effectiveQueryMode == WindowDetector::QueryMode::IncludeChildControls &&
        !m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::IncludeChildControls) &&
        m_windowDetector->isRefreshComplete()) {
        m_windowDetector->refreshWindowListAsync(
            WindowDetector::QueryMode::IncludeChildControls);
    }

    snaptray::region::CapturePerfScope perfScope("RegionSelector.updateWindowDetection");
    auto detected = m_windowDetector->detectWindowAt(localToGlobal(localPos), effectiveQueryMode);

    if (detected.has_value()) {
        m_inputState.hasDetectedWindow = true;
        const QRect localBounds = globalToLocal(detected->bounds).intersected(rect());

        if (localBounds != m_inputState.highlightedWindowRect) {
            const QRect previousHighlightRect = m_inputState.highlightedWindowRect;
            m_inputState.highlightedWindowRect = localBounds;
            m_detectedWindow = detected;
            invalidateWindowHighlightTransition(
                previousHighlightRect,
                m_inputState.highlightedWindowRect,
                false);
        }
    }
    else {
        m_inputState.hasDetectedWindow = false;
        if (!m_inputState.highlightedWindowRect.isNull()) {
            const QRect previousHighlightRect = m_inputState.highlightedWindowRect;
            m_inputState.highlightedWindowRect = QRect();
            m_detectedWindow.reset();
            invalidateWindowHighlightTransition(previousHighlightRect, QRect(), false);
        }
    }

    syncCaptureChromeWindow();
}

bool RegionSelector::isTransientTopLevelElementType(ElementType elementType) const
{
    switch (elementType) {
    case ElementType::ContextMenu:
    case ElementType::PopupMenu:
    case ElementType::StatusBarItem:
        return true;
    case ElementType::Window:
    case ElementType::Dialog:
    case ElementType::Unknown:
        return false;
    }

    return false;
}

bool RegionSelector::shouldKeepTopLevelWindowDetection(const QPoint &localPos) const
{
    if (!m_detectedWindow.has_value() ||
        !isTransientTopLevelElementType(m_detectedWindow->elementType) ||
        !m_inputState.highlightedWindowRect.isValid() ||
        m_inputState.highlightedWindowRect.isEmpty()) {
        return false;
    }

    return m_inputState.highlightedWindowRect.contains(localPos);
}

WindowDetector::QueryMode RegionSelector::effectiveWindowDetectionQueryMode(
    const QPoint &localPos,
    WindowDetector::QueryMode requestedMode) const
{
    if (requestedMode == WindowDetector::QueryMode::IncludeChildControls &&
        shouldKeepTopLevelWindowDetection(localPos)) {
        return WindowDetector::QueryMode::TopLevelOnly;
    }

    return requestedMode;
}

void RegionSelector::paintSelectorScene(QPainter& painter, const QRegion& dirtyRegion)
{
    painter.setClipRegion(dirtyRegion);

    // Disable SmoothPixmapTransform for background blit — the background pixmap
    // is at native device pixel ratio, so smooth scaling adds CPU cost with no visual benefit.
    // Antialiasing is enabled for selection handles, borders, and UI elements drawn after.
    painter.setRenderHint(QPainter::Antialiasing);

    // Update painter state before painting
    m_painter->setHighlightedWindowRect(m_inputState.highlightedWindowRect);
    m_painter->setCornerRadius(m_cornerRadius);
    m_painter->setShowSubToolbar(m_inputState.showSubToolbar);
    m_painter->setCurrentTool(static_cast<int>(m_inputState.currentTool));
    m_painter->setDevicePixelRatio(m_devicePixelRatio);
    m_painter->setMultiRegionMode(m_inputState.multiRegionMode);
    m_painter->setSelectionPreviewActive(m_selectionPreviewOverlay && m_selectionPreviewOverlay->isVisible());
    m_painter->setCaptureChromeActive(m_captureChromeWindow && m_captureChromeWindow->isVisible());
    m_painter->setAnnotationViewport(QRect());
    const bool showReplacePreview = m_inputState.multiRegionMode &&
        m_inputState.replaceTargetIndex >= 0 &&
        m_selectionManager->isSelecting();
    m_painter->setReplacePreview(
        showReplacePreview ? m_inputState.replaceTargetIndex : -1,
        showReplacePreview ? m_selectionManager->selectionRect().normalized() : QRect());

    // Delegate core painting (background, overlay, selection, annotations)
    m_painter->paint(painter, m_backgroundPixmap, dirtyRegion);
}

QRect RegionSelector::currentSelectionDimensionInfoRect() const
{
    if (!m_selectionManager || m_inputState.multiRegionMode) {
        return {};
    }

    const QRect selectionRect = m_selectionManager->selectionRect();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return {};
    }

    QFont font;
    font.setPointSize(12);
    font.setBold(true);

    return SelectionDimensionLabel::selectionPanelLayout(
        selectionRect,
        SelectionDimensionLabel::widgetLabel(selectionRect, m_devicePixelRatio),
        font,
        size(),
        SelectionDimensionLabel::controlAnchorSize(m_selectionManager->aspectRatio() > 0.0)).panelRect;
}

void RegionSelector::syncDetachedSelectionUiDuringPaint(const QRect& dimensionInfoRectOverride)
{
    QRect selectionRect = m_selectionManager->selectionRect();
    const bool initialRevealVisible = m_initialRevealState == InitialRevealState::Revealed;
    const bool hasSelectableCapture =
        m_selectionManager->hasActiveSelection() &&
        selectionRect.isValid() &&
        m_selectionManager->hasSelection();
    // The toolbar can be positioned from the current selection before the
    // detached chrome paints. Keep the chrome handoff for the control panel,
    // but do not put toolbar creation and its first frame behind that paint.
    const bool suppressSelectionFloatingUi = completedSelectionDragUiSuppressed();
    // Quick Pin mode finishes on release and never shows annotation controls,
    // even when it starts from an already completed preset selection.
    const bool shouldShowSelectionUi =
        initialRevealVisible &&
        hasSelectableCapture &&
        !m_quickPinMode &&
        !m_exportInProgress;

    if (shouldShowSelectionUi && !suppressSelectionFloatingUi) {
        if (m_qmlToolbar) {
            if (!m_toolbarUserDragged) {
                const QRect dimensionInfoRect =
                    m_selectionCompletionHandoffPending
                        ? currentSelectionDimensionInfoRect()
                        : dimensionInfoRectOverride.isValid() && !dimensionInfoRectOverride.isEmpty()
                        ? dimensionInfoRectOverride
                        : (m_captureChromeWindow && m_captureChromeWindow->isVisible()
                            ? m_captureChromeWindow->lastDimensionInfoRect()
                            : m_painter->lastDimensionInfoRect());
                m_qmlToolbar->positionForSelection(
                    selectionRect,
                    width(),
                    height(),
                    SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
                    dimensionInfoRect);
            }
            m_toolbarViewModel->setCanUndo(m_annotationLayer && m_annotationLayer->canUndo());
            m_toolbarViewModel->setCanRedo(m_annotationLayer && m_annotationLayer->canRedo());
            m_toolbarViewModel->setAutoBlurProcessing(m_autoBlurInProgress);
            // Map the native window only after its final position and button
            // state are ready, so the first frame appears in the right place.
            if (!m_qmlToolbar->isVisible()) {
                m_qmlToolbar->show();
            }
            if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
                m_emojiPickerPopup->positionAt(m_qmlToolbar->geometry());
            }
        }

        syncRegionSubToolbar(false);

        if (m_inputState.currentTool != ToolId::EmojiSticker &&
            m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
            m_emojiPickerPopup->hide();
        }
    }
    else {
        m_cursorOverSelectionToolbar = false;
        if (!hasSelectableCapture || m_exportInProgress) {
            m_toolbarUserDragged = false;
        }
        if (m_toolOptionsViewModel && (!hasSelectableCapture || m_exportInProgress)) {
            m_toolOptionsViewModel->clearSections();
        }
        hideSelectionFloatingUi(hasSelectableCapture && !m_exportInProgress);
    }
}

void RegionSelector::syncCompletedSelectionFloatingUi()
{
    syncDetachedSelectionUiDuringPaint(currentSelectionDimensionInfoRect());
    syncFloatingUiCursor();
}

void RegionSelector::restoreDetachedSelectionFloatingUiIfNeeded()
{
    if (!usesDetachedCaptureWindows() ||
        m_isClosing ||
        m_selectionCompletionHandoffPending ||
        !m_selectionManager ||
        !m_selectionManager->isComplete() ||
        !m_selectionManager->hasSelection() ||
        completedSelectionDragUiSuppressed() ||
        m_exportInProgress) {
        return;
    }

    syncDetachedSelectionUiDuringPaint();
    syncRegionControlPanelDuringPaint();
    syncFloatingUiCursor();
}

void RegionSelector::syncMagnifierOverlayDuringPaint()
{
    syncMagnifierOverlay();
}

bool RegionSelector::usesDetachedCaptureWindows() const
{
#ifdef Q_OS_WIN
    return m_staticCaptureBackgroundWindow &&
           m_captureChromeWindow &&
           !m_inputState.multiRegionMode;
#else
    return false;
#endif
}

void RegionSelector::requestCaptureSceneUpdate()
{
    if (usesDetachedCaptureWindows()) {
        if (m_captureChromeWindow) {
            m_captureChromeWindow->markDirtyRegion(QRegion(rect()));
        }
        syncCaptureChromeWindow();
        return;
    }

    update();
}

void RegionSelector::requestCaptureSceneUpdate(const QRect& rect)
{
    if (usesDetachedCaptureWindows()) {
        if (m_captureChromeWindow) {
            m_captureChromeWindow->markDirtyRegion(
                rect.isValid() && !rect.isEmpty() ? QRegion(rect) : QRegion(this->rect()));
        }
        syncCaptureChromeWindow();
        return;
    }

    if (rect.isValid() && !rect.isEmpty()) {
        update(rect);
    } else {
        update();
    }
}

void RegionSelector::hideSelectionPreviewOverlays()
{
    if (m_selectionDimmingOverlay) {
        m_selectionDimmingOverlay->hideOverlay();
    }
    if (m_selectionPreviewOverlay) {
        m_selectionPreviewOverlay->hideOverlay();
    }
}

void RegionSelector::syncSelectionPreviewOverlay()
{
    if (!m_selectionPreviewOverlay && !m_selectionDimmingOverlay) {
        return;
    }

    if (usesDetachedCaptureWindows()) {
        hideSelectionPreviewOverlays();
        return;
    }

    if (m_captureChromeWindow && m_captureChromeWindow->isVisible()) {
        hideSelectionPreviewOverlays();
        return;
    }

    const bool shouldShow =
        m_initialRevealState == InitialRevealState::Revealed &&
        m_selectionManager &&
        m_selectionManager->isSelecting() &&
        m_selectionManager->selectionRect().isValid() &&
        !m_backgroundPixmap.isNull();

    const QRect selectionRect = m_selectionManager ? m_selectionManager->selectionRect() : QRect();
    if (m_selectionDimmingOverlay) {
        m_selectionDimmingOverlay->syncToHost(this, selectionRect, shouldShow);
    }
    if (m_selectionPreviewOverlay) {
        m_selectionPreviewOverlay->syncToHost(
            this,
            selectionRect,
            &m_backgroundPixmap,
            m_devicePixelRatio,
            m_cornerRadius,
            m_selectionManager && m_selectionManager->aspectRatio() > 0.0,
            shouldShow);
    }
}

void RegionSelector::syncStaticCaptureBackgroundWindow()
{
    snaptray::region::CapturePerfScope perfScope("RegionSelector.syncStaticCaptureBackgroundWindow");
    if (!m_staticCaptureBackgroundWindow) {
        return;
    }

    const bool shouldShow =
        usesDetachedCaptureWindows() &&
        m_initialRevealState == InitialRevealState::Revealed &&
        !m_backgroundPixmap.isNull();
    const bool wasVisible = m_staticCaptureBackgroundWindow->isVisible();
    const QRect previousGeometry = m_staticCaptureBackgroundWindow->geometry();
    m_staticCaptureBackgroundWindow->syncToHost(this, m_backgroundPixmap, shouldShow);
    if (shouldShow &&
        (!wasVisible || previousGeometry != m_staticCaptureBackgroundWindow->geometry())) {
        m_detachedCaptureWindowsNeedFullClear = true;
        update();
        armDetachedWindowDeactivateGuard();
    }
}

void RegionSelector::syncCaptureChromeWindow()
{
    snaptray::region::CapturePerfScope perfScope("RegionSelector.syncCaptureChromeWindow");
    if (!m_captureChromeWindow) {
        return;
    }

    if (!usesDetachedCaptureWindows()) {
        m_captureChromeWindow->hideOverlay();
        return;
    }

    const bool shouldShow =
        m_initialRevealState == InitialRevealState::Revealed &&
        !m_exportInProgress &&
        !m_backgroundPixmap.isNull();

    QRect selectionRect = m_selectionManager ? m_selectionManager->selectionRect() : QRect();
    const bool hasSelectableCapture =
        m_selectionManager &&
        m_selectionManager->hasActiveSelection() &&
        selectionRect.isValid() &&
        m_selectionManager->hasSelection();
    const bool shouldDrawBusySpinner = hasSelectableCapture &&
        (m_ocrInProgress || m_qrCodeInProgress || m_autoBlurInProgress ||
         m_exportInProgress);

    const bool wasVisible = m_captureChromeWindow->isVisible();
    const QRect previousGeometry = m_captureChromeWindow->geometry();
    m_captureChromeWindow->syncToHost(
        this,
        selectionRect,
        m_selectionManager && m_selectionManager->hasActiveSelection(),
        m_inputState.highlightedWindowRect,
        m_devicePixelRatio,
        m_cornerRadius,
        static_cast<int>(m_inputState.currentTool),
        m_shortcutHintsVisible,
        m_loadingSpinner,
        shouldDrawBusySpinner,
        selectionRect.center(),
        shouldShow);
    if (shouldShow &&
        (!wasVisible || previousGeometry != m_captureChromeWindow->geometry())) {
        m_detachedCaptureWindowsNeedFullClear = true;
        update();
        armDetachedWindowDeactivateGuard();
    }
}

void RegionSelector::commitSelectionCompletionHandoffAfterChromePaint()
{
    if (!m_selectionCompletionHandoffPending ||
        !usesDetachedCaptureWindows() ||
        !m_selectionManager ||
        !m_selectionManager->isComplete() ||
        !m_selectionManager->hasSelection()) {
        return;
    }

    m_qmlToolbar->recordSelectionTiming("chromePaint.callback");
    m_selectionCompletionHandoffPending = false;
    QTimer::singleShot(0, this, [this]() {
        if (m_isClosing || !isVisible()) {
            return;
        }

        m_qmlToolbar->recordSelectionTiming("handoff.queuedCallback");
        syncDetachedSelectionUiDuringPaint();
        syncRegionControlPanelDuringPaint();
        syncFloatingUiCursor();
    });
}

void RegionSelector::armDetachedWindowDeactivateGuard()
{
#ifdef Q_OS_WIN
    if (!usesDetachedCaptureWindows() || m_isClosing) {
        return;
    }

    m_detachedWindowDeactivateGuardPending = true;
    const quint64 token = ++m_detachedWindowDeactivateGuardToken;
    QTimer::singleShot(0, this, [this, token]() {
        if (m_detachedWindowDeactivateGuardToken == token) {
            m_detachedWindowDeactivateGuardPending = false;
        }
    });
#endif
}

void RegionSelector::syncRegionControlPanelDuringPaint()
{
    positionRegionControlPanel();

    if (!m_traceProbe) {
        return;
    }

    RegionSelectorTraceProbe::FloatingUiSnapshot snapshot;
    snapshot.toolbarVisible = m_qmlToolbar && m_qmlToolbar->isVisible();
    snapshot.toolbarGeometry = m_qmlToolbar ? m_qmlToolbar->geometry() : QRect();
    snapshot.subToolbarVisible = m_qmlSubToolbar && m_qmlSubToolbar->isVisible();
    snapshot.subToolbarGeometry = m_qmlSubToolbar ? m_qmlSubToolbar->geometry() : QRect();
    snapshot.regionControlVisible = m_regionControlPanel && m_regionControlPanel->isVisible();
    snapshot.regionControlGeometry = m_regionControlPanel ? m_regionControlPanel->geometry() : QRect();
    snapshot.magnifierVisible = m_magnifierOverlay && m_magnifierOverlay->isVisible();
    snapshot.magnifierGeometry = m_magnifierOverlay ? m_magnifierOverlay->geometry() : QRect();
    m_traceProbe->floatingUiSnapshots.append(snapshot);
}

void RegionSelector::paintEvent(QPaintEvent* event)
{
    snaptray::region::CapturePerfScope perfScope("RegionSelector.paintEvent");
    QPainter painter(this);

    // Use QRegion-based clipping for efficient partial repainting.
    // When update(QRegion) is used, QPaintEvent::region() contains the individual rects
    // rather than inflating to a bounding box. This dramatically reduces repaint area
    // for crosshair strips on high-DPI screens.
    QRegion dirtyRegion = event->region();
#ifdef Q_OS_WIN
    if (m_forceFullRepaintOnNextWindowTransition) {
        dirtyRegion = QRegion(rect());
        m_forceFullRepaintOnNextWindowTransition = false;
    }
    if (m_detachedCaptureWindowsNeedFullClear) {
        dirtyRegion = QRegion(rect());
        m_detachedCaptureWindowsNeedFullClear = false;
    }
#endif
    // Keep the logical repaint clip visible to annotation renderers. Pencil's
    // incremental preview uses it to avoid resubmitting locked segments that
    // are outside the current dirty tail.
    painter.setClipRegion(dirtyRegion);
    if (m_traceProbe) {
        RegionSelectorTraceProbe::PaintEventRecord record;
        record.dirtyRegion = dirtyRegion;
        record.boundingRect = dirtyRegion.boundingRect();
        m_traceProbe->paintEvents.append(record);
    }
    snaptray::region::CapturePerfRecorder::recordRegion("RegionSelector.paintEvent.region", dirtyRegion);

    const bool detachedCaptureWindowsActive =
        usesDetachedCaptureWindows() &&
        m_staticCaptureBackgroundWindow &&
        m_staticCaptureBackgroundWindow->isVisible() &&
        m_captureChromeWindow &&
        m_captureChromeWindow->isVisible();
    if (detachedCaptureWindowsActive) {
        syncStaticCaptureBackgroundWindow();
        syncCaptureChromeWindow();
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(dirtyRegion.boundingRect(), QColor(0, 0, 0, 1));
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    } else {
        paintSelectorScene(painter, dirtyRegion);
    }

    syncDetachedSelectionUiDuringPaint();

    QRect selectionRect = m_selectionManager->selectionRect();
    const bool initialRevealVisible = m_initialRevealState == InitialRevealState::Revealed;
    const bool hasSelectableCapture =
        m_selectionManager->hasActiveSelection() &&
        selectionRect.isValid() &&
        m_selectionManager->hasSelection();
    const bool suppressSelectionFloatingUi =
        completedSelectionDragUiSuppressed() || m_selectionCompletionHandoffPending;
    const bool shouldShowSelectionUi =
        initialRevealVisible &&
        hasSelectableCapture &&
        !m_exportInProgress;
    const bool shouldDrawBusySpinner = hasSelectableCapture &&
        (m_ocrInProgress || m_qrCodeInProgress || m_autoBlurInProgress ||
         m_exportInProgress);
    if (shouldShowSelectionUi && !suppressSelectionFloatingUi) {
        if (m_inputState.multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 0) {
            const int regionCount = m_multiRegionManager->count();
            QString countText = (regionCount == 1)
                ? tr("%1 region").arg(regionCount)
                : tr("%1 regions").arg(regionCount);
            QFont countFont = painter.font();
            countFont.setPointSize(11);
            painter.setFont(countFont);

            QFontMetrics fm(countFont);
            QRect countRect = fm.boundingRect(countText);
            countRect.adjust(-8, -4, 8, 4);

            QRect toolbarRect = floatingToolbarRectInLocalCoords();
            int countX = toolbarRect.right() - countRect.width();
            int countY = toolbarRect.top() - countRect.height() - 6;
            if (countY < 5) {
                countY = toolbarRect.bottom() + 6;
            }
            countRect.moveTo(countX, countY);

            auto styleConfig = ToolbarStyleConfig::getStyle(ToolbarStyleConfig::loadStyle());
            GlassRenderer::drawGlassPanel(painter, countRect, styleConfig, 6);
            painter.setPen(styleConfig.textColor);
            painter.drawText(countRect, Qt::AlignCenter, countText);
        }
    }

    if (!detachedCaptureWindowsActive && shouldDrawBusySpinner && m_loadingSpinner) {
        m_loadingSpinner->draw(painter, selectionRect.center());
    }

    // Position region control panel after paint (painter computes dimension info rect)
    syncRegionControlPanelDuringPaint();

    // Resolve all detached surfaces before choosing the host fallback. The
    // fallback is then painted last, matching the established top-level
    // magnifier's stacking above every host-rendered overlay.
    syncMagnifierOverlayDuringPaint();
    paintHostForegroundOverlays(painter, detachedCaptureWindowsActive);
}

void RegionSelector::paintHostForegroundOverlays(QPainter& painter,
                                                 bool detachedCaptureWindowsActive)
{
    // Shortcut hints remain painter-based in the RegionSelector host window.
    if (!detachedCaptureWindowsActive && m_shortcutHintsVisible && m_shortcutHintsOverlay) {
        m_shortcutHintsOverlay->draw(painter, size());
    }

    if (m_magnifierOverlay &&
        !m_magnifierOverlay->hasPaintedSinceShow() &&
        m_initialRevealState == InitialRevealState::Revealed &&
        shouldShowCursorCompanion()) {
        if (m_hostFallbackCursorCompanionRect.isValid()) {
            painter.save();
            painter.setClipRect(m_hostFallbackCursorCompanionRect, Qt::IntersectClip);
            m_magnifierOverlay->paintFallback(painter, size());
            painter.restore();
        }
    } else if (m_hostFallbackCursorCompanionRect.isValid()) {
        const QRect fallbackRect = m_hostFallbackCursorCompanionRect;
        m_hostFallbackCursorCompanionRect = QRect();
        requestCaptureSceneUpdate(fallbackRect);
    }
}

void RegionSelector::syncMagnifierOverlay()
{
    if (!m_magnifierOverlay) {
        return;
    }

    snaptray::region::CapturePerfScope perfScope("RegionSelector.syncMagnifierOverlay");

    QPoint companionCursorPos = m_inputState.currentPoint;
#ifdef Q_OS_LINUX
    // A grabbed cursor can leave the capture screen. Bound the companion
    // snapshot once so host clipping and rendering agree at screen edges.
    companionCursorPos.setX(qBound(0, companionCursorPos.x(), qMax(0, width() - 1)));
    companionCursorPos.setY(qBound(0, companionCursorPos.y(), qMax(0, height() - 1)));
#endif

    const bool shouldShow =
        m_initialRevealState == InitialRevealState::Revealed &&
        shouldShowCursorCompanion();
    const bool requiresOverlay = shouldShow && cursorCompanionRequiresOverlay();
    const bool shouldTrackHostFallback =
        shouldShow &&
        (!requiresOverlay || !m_magnifierOverlay->hasPaintedSinceShow());
    const QRect currentFallbackRect = shouldTrackHostFallback
        ? g_cursorCompanionDirtyRegionPlanner.cursorCompanionRectForCursor(
            m_cursorCompanionStyle, companionCursorPos, size())
        : QRect();
    if (currentFallbackRect != m_hostFallbackCursorCompanionRect) {
        QRect dirtyRect = currentFallbackRect;
        if (m_hostFallbackCursorCompanionRect.isValid()) {
            dirtyRect = dirtyRect.isValid()
                ? dirtyRect.united(m_hostFallbackCursorCompanionRect)
                : m_hostFallbackCursorCompanionRect;
        }
        if (dirtyRect.isValid() && !dirtyRect.isEmpty()) {
            requestCaptureSceneUpdate(dirtyRect);
        }
        m_hostFallbackCursorCompanionRect = currentFallbackRect;
    }

    if (m_initialRevealState != InitialRevealState::Revealed) {
        m_magnifierOverlay->hideOverlay();
        m_hostFallbackCursorCompanionRect = QRect();
        return;
    }

    m_magnifierOverlay->syncToHost(
        this,
        companionCursorPos,
        &m_backgroundPixmap,
        m_cursorCompanionStyle,
        requiresOverlay);
}

void RegionSelector::positionRegionControlPanel()
{
    if (!m_regionControlPanel)
        return;

    if (m_initialRevealState != InitialRevealState::Revealed) {
        m_regionControlPanel->hide();
        return;
    }

    bool shouldShow = m_selectionManager &&
                      m_selectionManager->hasSelection() &&
                      !m_exportInProgress &&
                      !completedSelectionDragUiSuppressed() &&
                      !m_selectionCompletionHandoffPending;
    const QRect selectionRect = m_selectionManager
        ? m_selectionManager->selectionRect().normalized()
        : QRect();
    const QString dimensions = SelectionDimensionLabel::widgetLabel(selectionRect, m_devicePixelRatio);
    const QSize controlAnchorSize = SelectionDimensionLabel::controlAnchorSize(
        m_selectionManager && m_selectionManager->aspectRatio() > 0.0);
    QFont font;
    font.setPointSize(12);
    font.setBold(true);
    const auto attachmentLayout = SelectionDimensionLabel::selectionPanelLayout(
        selectionRect,
        dimensions,
        font,
        size(),
        controlAnchorSize);
    const bool narrowWidthForControl =
        selectionRect.isValid() &&
        !selectionRect.isEmpty() &&
        selectionRect.width() < attachmentLayout.panelRect.width() + kFloatingAttachmentGap + controlAnchorSize.width();
    shouldShow = shouldShow && !attachmentLayout.compactRegion && !narrowWidthForControl;

    if (shouldShow != m_regionControlPanel->isVisible()) {
        shouldShow ? m_regionControlPanel->show() : m_regionControlPanel->hide();
    }
    if (!shouldShow)
        return;

    const QRect dimRect = m_captureChromeWindow && m_captureChromeWindow->isVisible()
        ? m_captureChromeWindow->lastDimensionInfoRect()
        : m_painter->lastDimensionInfoRect();
    if (!dimRect.isValid())
        return;

    const QRect panelAnchorRect = regionControlPanelAnchorRect(m_regionControlPanel.get());
    const QSize panelAnchorSize = panelAnchorRect.size();
    const QPoint panelAnchorOffset = panelAnchorRect.topLeft();
    int gap = kFloatingAttachmentGap;
    const QPoint preferredAnchorLocalPos(
        dimRect.right() + gap,
        dimRect.top() + (dimRect.height() - panelAnchorSize.height()) / 2);
    const QRect preferredAnchorLocalRect(preferredAnchorLocalPos, panelAnchorSize);
    const QRect toolbarLocalRect = floatingToolbarRectInLocalCoords();
    const bool toolbarOnTopRow =
        toolbarLocalRect.isValid() &&
        selectionRect.isValid() &&
        toolbarLocalRect.bottom() < selectionRect.top();
    const bool controlWouldOverlapToolbar =
        toolbarOnTopRow && preferredAnchorLocalRect.intersects(toolbarLocalRect);

    QPoint pos = mapToGlobal(preferredAnchorLocalPos - panelAnchorOffset);

    if (controlWouldOverlapToolbar && selectionRect.isValid() && !selectionRect.isEmpty()) {
        const QRect insideBounds = selectionRect.adjusted(
            kFloatingAttachmentInset,
            kFloatingAttachmentInset,
            -kFloatingAttachmentInset,
            -kFloatingAttachmentInset);
        const QRect clampBounds = insideBounds.isValid() && !insideBounds.isEmpty()
            ? insideBounds
            : selectionRect;
        const QPoint insideAnchorTopRight(
            selectionRect.right() + 1 - kFloatingAttachmentInset - panelAnchorSize.width(),
            selectionRect.top() + kFloatingAttachmentInset);
        const QPoint insideAnchorLocalPos = clampTopLeftToRect(
            insideAnchorTopRight,
            panelAnchorSize,
            clampBounds);
        pos = mapToGlobal(insideAnchorLocalPos - panelAnchorOffset);
    }

    // Fallback if off-screen right
    if (!controlWouldOverlapToolbar &&
        preferredAnchorLocalRect.right() >= width()) {
        const QPoint belowAnchorLocalPos(dimRect.left(), dimRect.bottom() + 4);
        pos = mapToGlobal(belowAnchorLocalPos - panelAnchorOffset);
    }
    m_regionControlPanel->setPosition(pos);
}

void RegionSelector::positionMultiRegionListPanel()
{
    if (!m_multiRegionListPanel || !m_multiRegionListPanel->isVisible())
        return;
    int margin = 12;
    QPoint pos = mapToGlobal(QPoint(margin, margin));
    m_multiRegionListPanel->setPosition(pos);
    m_multiRegionListPanel->resize(QSize(280, height() - 2 * margin));
}

void RegionSelector::hideSelectionFloatingUi(bool preserveToolState)
{
    if (m_qmlToolbar) {
        m_qmlToolbar->hide();
    }
    if (m_qmlSubToolbar) {
        m_qmlSubToolbar->hide();
    }
    if (m_regionControlPanel) {
        m_regionControlPanel->hide();
    }
    if (!preserveToolState && m_toolOptionsViewModel) {
        m_toolOptionsViewModel->clearSections();
    }
    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
        m_emojiPickerPopup->hide();
    }
    m_cursorOverSelectionToolbar = false;
    m_lastMagnifierRect = QRect();
}

void RegionSelector::updateCompletedSelectionDragUiSuppression()
{
    if (m_inputState.completedSelectionDragUiSuppressed) {
        hideSelectionFloatingUi(true);
    }

    requestCaptureSceneUpdate();
    syncMagnifierOverlay();
    syncCaptureChromeWindow();

    if (!m_inputState.completedSelectionDragUiSuppressed) {
        if (usesDetachedCaptureWindows()) {
            QTimer::singleShot(0, this, [this]() {
                restoreDetachedSelectionFloatingUiIfNeeded();
            });
        } else if (!m_isClosing) {
            // Moving/resizing has the same latency requirement as the initial
            // selection. Do not wait for the full-screen host to repaint.
            syncCompletedSelectionFloatingUi();
        }
    }
}

bool RegionSelector::completedSelectionDragUiSuppressed() const
{
    return m_inputState.completedSelectionDragUiSuppressed;
}

void RegionSelector::hideShortcutHints()
{
    if (!m_shortcutHintsVisible) {
        m_shortcutHintsTemporarilyHiddenByHover = false;
        return;
    }

    m_shortcutHintsVisible = false;
    m_shortcutHintsTemporarilyHiddenByHover = false;
    requestCaptureSceneUpdate();
}

void RegionSelector::maybeDismissShortcutHintsAfterSelectionCompleted()
{
    if (!m_shortcutHintsVisible || !m_selectionManager) {
        return;
    }

    if (!m_selectionManager->isComplete()) {
        return;
    }

    hideShortcutHints();
}

void RegionSelector::updateShortcutHintsHoverVisibilityDuringSelection(const QPoint& localPos)
{
    if (!m_shortcutHintsOverlay || !m_selectionManager) {
        return;
    }

    const QRect panelRect = m_shortcutHintsOverlay->panelRectForViewport(size());
    const QRect repaintRect = m_shortcutHintsOverlay->repaintRectForViewport(size());
    if (!panelRect.isValid() || !repaintRect.isValid()) {
        return;
    }

    const bool isHoveringPanel = panelRect.contains(localPos);
    const QRect selectionRect = m_selectionManager->selectionRect().normalized();
    const bool isSelectionOverlappingPanel =
        m_selectionManager->hasActiveSelection() &&
        selectionRect.isValid() &&
        !selectionRect.isEmpty() &&
        selectionRect.intersects(panelRect);
    const bool shouldTemporarilyHide = isHoveringPanel || isSelectionOverlappingPanel;

    if (m_shortcutHintsTemporarilyHiddenByHover) {
        if (!shouldTemporarilyHide && !m_shortcutHintsVisible) {
            m_shortcutHintsVisible = true;
            m_shortcutHintsTemporarilyHiddenByHover = false;
            requestCaptureSceneUpdate(repaintRect);
        }
        return;
    }

    if (shouldTemporarilyHide && m_shortcutHintsVisible) {
        m_shortcutHintsVisible = false;
        m_shortcutHintsTemporarilyHiddenByHover = true;
        requestCaptureSceneUpdate(repaintRect);
    }
}

bool RegionSelector::isPureModifierKey(int key)
{
    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
        return true;
    default:
        return false;
    }
}

void RegionSelector::setToolCursor()
{
    auto& cursorManager = CursorManager::instance();

    // Special handling for text tool during editing
    if (m_inputState.currentTool == ToolId::Text && m_textEditor->isEditing()) {
        return;
    }

    // Use CursorManager's unified tool cursor update
    // This delegates to IToolHandler::cursor() for proper cursor behavior
    cursorManager.updateToolCursorForWidget(this);
    cursorManager.reapplyCursorForWidget(this);
}

bool RegionSelector::isGlobalPosOverFloatingUi(const QPoint& globalPos) const
{
    if (m_qmlToolbar && m_qmlToolbar->isVisible() && m_qmlToolbar->geometry().contains(globalPos)) {
        return true;
    }

    if (m_qmlSubToolbar && m_qmlSubToolbar->isVisible() &&
        m_qmlSubToolbar->geometry().contains(globalPos)) {
        return true;
    }

    if (m_regionControlPanel && m_regionControlPanel->containsGlobalPoint(globalPos)) {
        return true;
    }

    if (m_multiRegionListPanel && m_multiRegionListPanel->containsGlobalPoint(globalPos)) {
        return true;
    }

    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible() &&
        m_emojiPickerPopup->geometry().contains(globalPos)) {
        return true;
    }

    if (QWidget* popup = QApplication::activePopupWidget(); containsGlobalPoint(popup, globalPos)) {
        return true;
    }

    return false;
}

void RegionSelector::restoreRegionCursorAt(const QPoint& localPos)
{
    auto& cursorManager = CursorManager::instance();
    cursorManager.popCursorForWidget(this, CursorContext::Override);

    if (!rect().contains(localPos)) {
        cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
        cursorManager.reapplyCursorForWidget(this);
        return;
    }

    if (m_inputHandler) {
        m_inputHandler->syncHoverCursorAt(localPos);
    } else {
        cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
        setToolCursor();
    }

    cursorManager.reapplyCursorForWidget(this);
}

void RegionSelector::hideDetachedFloatingUi()
{
    if (m_qmlToolbar) {
        m_qmlToolbar->hide();
    }
    if (m_qmlSubToolbar) {
        m_qmlSubToolbar->hide();
    }
    if (m_regionControlPanel) {
        m_regionControlPanel->hide();
    }
    if (m_multiRegionListPanel) {
        m_multiRegionListPanel->hide();
    }
    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
        m_emojiPickerPopup->hide();
    }
    if (m_magnifierOverlay) {
        m_magnifierOverlay->hideOverlay();
    }
    hideSelectionPreviewOverlays();
}

void RegionSelector::restoreAfterDialogCancelled()
{
    if (m_restoreAfterDialogCancelledHook) {
        m_restoreAfterDialogCancelledHook();
        return;
    }

    const bool hasScreens = !QGuiApplication::screens().isEmpty();
    if (hasScreens) {
        show();
        activateWindow();
        raise();
    }
    if (m_inputState.multiRegionMode && m_multiRegionListPanel) {
        m_multiRegionListPanel->show();
        positionMultiRegionListPanel();
    }
    requestCaptureSceneUpdate();
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
    syncFloatingUiCursor();
}

bool RegionSelector::hasBlockingTransientUiOpen() const
{
    if (m_saveDialogOpen || m_dropdownOpen || m_openBlockingDialogCount > 0) {
        return true;
    }

    if (m_colorPickerDialog && m_colorPickerDialog->isVisible()) {
        return true;
    }

    // The eyedropper owns Esc and focus while it runs.
    if (m_colorPickOverlay) {
        return true;
    }

    if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) {
        return true;
    }

    return false;
}

SnapTray::QmlDialog* RegionSelector::createTransientDialog(const QUrl& qmlSource,
                                                           QObject* viewModel,
                                                           const QString& contextPropertyName)
{
    if (m_dialogFactory) {
        return m_dialogFactory(qmlSource, viewModel, contextPropertyName, this);
    }

    return new SnapTray::QmlDialog(qmlSource, viewModel, contextPropertyName, this);
}

SnapTray::QmlEmojiPickerPopup* RegionSelector::createEmojiPickerPopup()
{
    if (m_emojiPickerFactory) {
        return m_emojiPickerFactory(this);
    }

    return new SnapTray::QmlEmojiPickerPopup(this);
}

void RegionSelector::trackBlockingDialog(SnapTray::QmlDialog* dialog)
{
    if (!dialog) {
        return;
    }

    ++m_openBlockingDialogCount;
    auto released = std::make_shared<bool>(false);
    auto release = [this, released]() {
        if (*released) {
            return;
        }

        *released = true;
        if (m_openBlockingDialogCount > 0) {
            --m_openBlockingDialogCount;
        }
    };

    connect(dialog, &SnapTray::QmlDialog::closed, this, release);
    connect(dialog, &QObject::destroyed, this, release);
}

bool RegionSelector::shouldShowCursorCompanion() const
{
    if (m_cursorCompanionStyle ==
        RegionCaptureSettingsManager::CursorCompanionStyle::None) {
        return false;
    }

    if (m_exportInProgress) {
        return false;
    }

    if (completedSelectionDragUiSuppressed()) {
        return false;
    }

    if (m_inputState.isDrawing || isAnnotationTool(m_inputState.currentTool)) {
        return false;
    }

    if (isGlobalPosOverFloatingUi(QCursor::pos())) {
        return false;
    }

    if (!m_selectionManager || !m_selectionManager->isComplete()) {
        return !m_cursorOverSelectionToolbar;
    }

    const QRect selectionRect = m_selectionManager->selectionRect();
    return selectionRect.contains(m_inputState.currentPoint) &&
           !m_cursorOverSelectionToolbar;
}

bool RegionSelector::cursorCompanionRequiresOverlay() const
{
#ifdef Q_OS_LINUX
    // GNOME can stack independent tool windows below the focused full-screen
    // capture host, even with WindowStaysOnTopHint. Keep the companion in the
    // host paint path so it remains visible after the overlay's first paint.
    return false;
#elif defined(Q_OS_MACOS)
    // Before detached QML surfaces exist, drawing through the host is visually
    // identical and avoids creating/repainting a second full-screen top-level
    // surface during the initial reveal. Restore the overlay as soon as any
    // detached capture UI needs the established above-QML stacking behavior.
    return (m_qmlToolbar && m_qmlToolbar->isVisible()) ||
           (m_qmlSubToolbar && m_qmlSubToolbar->isVisible()) ||
           (m_regionControlPanel && m_regionControlPanel->isVisible()) ||
           (m_multiRegionListPanel && m_multiRegionListPanel->isVisible()) ||
           (m_emojiPickerPopup && m_emojiPickerPopup->isVisible());
#else
    return true;
#endif
}

bool RegionSelector::shouldShowMagnifier() const
{
    return m_magnifierEnabled && shouldShowCursorCompanion();
}

bool RegionSelector::hasActiveAnnotationInteraction() const
{
    const bool inputHandlerInteraction =
        m_inputHandler && m_inputHandler->isManipulatingAnnotation();
    const bool textInteraction =
        m_textAnnotationEditor &&
        (m_textAnnotationEditor->isDragging() || m_textAnnotationEditor->isTransforming());
    const bool shapeInteraction =
        m_shapeAnnotationEditor &&
        (m_shapeAnnotationEditor->isDragging() || m_shapeAnnotationEditor->isTransforming());

    return inputHandlerInteraction || textInteraction || shapeInteraction;
}

QRect RegionSelector::selectedAnnotationInteractionVisualRect() const
{
    return snaptray::tools::selectedAnnotationRepaintRect(
        m_annotationLayer,
        kAnnotationInteractionVisualMargin)
        .united(m_multiSelection ? m_multiSelection->visualRect() : QRect())   // #370
        .united(m_annotationLayer ? m_annotationLayer->snapController().guideBounds().united(m_annotationLayer->bindingHintBounds()).united(m_annotationLayer->bindingDirtyBounds()) : QRect());
}

bool RegionSelector::requestLocalizedAnnotationInteractionUpdate()
{
    if (usesDetachedCaptureWindows()) {
        if (m_captureChromeWindow) {
            const QRect currentVisualRect = selectedAnnotationInteractionVisualRect();
            QRect dirtyRect = currentVisualRect;
            if (m_lastAnnotationInteractionVisualRect.isValid()) {
                dirtyRect = dirtyRect.united(m_lastAnnotationInteractionVisualRect);
            }
            if (dirtyRect.isValid() && !dirtyRect.isEmpty()) {
                m_captureChromeWindow->markDirtyRegion(QRegion(dirtyRect));
            }
            m_lastAnnotationInteractionVisualRect = currentVisualRect;
        }
        syncCaptureChromeWindow();
        return true;
    }

    if (!hasActiveAnnotationInteraction()) {
        resetAnnotationInteractionTracking();
        return false;
    }

    const QRect currentVisualRect = selectedAnnotationInteractionVisualRect();
    QRect dirtyRect = currentVisualRect;
    if (m_lastAnnotationInteractionVisualRect.isValid()) {
        dirtyRect = dirtyRect.united(m_lastAnnotationInteractionVisualRect);
    }

    m_lastAnnotationInteractionVisualRect = currentVisualRect;
    if (!dirtyRect.isValid() || dirtyRect.isEmpty()) {
        return false;
    }

    update(dirtyRect);
    return true;
}

void RegionSelector::resetAnnotationInteractionTracking()
{
    m_lastAnnotationInteractionVisualRect = QRect();
}

void RegionSelector::syncSelectionToolbarHoverState(const QPoint& globalPos)
{
    const bool cursorOverSelectionToolbar = isCursorOverSelectionToolbar(globalPos);
    if (m_cursorOverSelectionToolbar == cursorOverSelectionToolbar) {
        return;
    }

    m_cursorOverSelectionToolbar = cursorOverSelectionToolbar;

    requestCaptureSceneUpdate(m_lastMagnifierRect);
    syncMagnifierOverlay();
    syncCaptureChromeWindow();
}

bool RegionSelector::isCursorOverSelectionToolbar(const QPoint& globalPos) const
{
    return m_qmlToolbar &&
           m_qmlToolbar->isVisible() &&
           m_selectionManager &&
           m_selectionManager->hasSelection() &&
           m_qmlToolbar->geometry().contains(globalPos);
}

bool RegionSelector::isSelectionMoveHoverExtensionAt(const QPoint& localPos) const
{
    if (!m_selectionManager || !m_selectionManager->hasSelection()) {
        return false;
    }

    const QRect selectionRect = m_selectionManager->selectionRect().normalized();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return false;
    }

    const auto bridgeToFloatingRect = [&](const QRect& floatingGlobalRect) {
        if (!floatingGlobalRect.isValid() || floatingGlobalRect.isEmpty()) {
            return QRect();
        }

        const QRect floatingRect = globalToLocal(floatingGlobalRect).normalized();
        const int bridgeLeft = qMax(selectionRect.left(), floatingRect.left());
        const int bridgeRight = qMin(selectionRect.right(), floatingRect.right());
        if (bridgeLeft > bridgeRight) {
            return QRect();
        }

        if (floatingRect.top() > selectionRect.bottom() + 1) {
            const int bridgeTop = selectionRect.bottom() + 1;
            const int bridgeBottom = floatingRect.top() - 1;
            if (bridgeTop <= bridgeBottom) {
                return QRect(QPoint(bridgeLeft, bridgeTop), QPoint(bridgeRight, bridgeBottom));
            }
        }

        if (floatingRect.bottom() < selectionRect.top() - 1) {
            const int bridgeTop = floatingRect.bottom() + 1;
            const int bridgeBottom = selectionRect.top() - 1;
            if (bridgeTop <= bridgeBottom) {
                return QRect(QPoint(bridgeLeft, bridgeTop), QPoint(bridgeRight, bridgeBottom));
            }
        }

        return QRect();
    };

    const QRect toolbarBridge =
        bridgeToFloatingRect(m_qmlToolbar ? m_qmlToolbar->geometry() : QRect());
    if (toolbarBridge.contains(localPos)) {
        return true;
    }

    const QRect subToolbarBridge =
        bridgeToFloatingRect(m_qmlSubToolbar ? m_qmlSubToolbar->geometry() : QRect());
    return subToolbarBridge.contains(localPos);
}

void RegionSelector::syncFloatingUiCursor()
{
    auto& cursorManager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();
    const QPoint globalPos = QCursor::pos();

    syncSelectionToolbarHoverState(globalPos);

    bool popupMatched = false;
    if (QWidget* popup = QApplication::activePopupWidget();
        containsGlobalPoint(popup, globalPos)) {
        authority.submitWidgetRequest(
            this,
            QStringLiteral("floating.popup"),
            CursorRequestSource::Popup,
            cursorSpecForWidget(popup));
        popupMatched = true;
    } else {
        authority.clearWidgetRequest(this, QStringLiteral("floating.popup"));
    }

    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.toolbar"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.subtoolbar"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.regioncontrol"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.multiregion"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.emoji"));

    if (isGlobalPosOverFloatingUi(globalPos)) {
        if (m_magnifierOverlay) {
            m_magnifierOverlay->hideOverlay();
        }
        cursorManager.popCursorForWidget(this, CursorContext::Override);
        return;
    }

    if (!popupMatched) {
        authority.clearWidgetRequest(this, QStringLiteral("floating.popup"));
        authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.emoji"));
    }

    restoreRegionCursorAt(globalToLocal(globalPos));
}


void RegionSelector::handleToolbarClick(ToolId tool)
{
    if (m_exportInProgress) {
        return;
    }

    finalizePolylineForToolbarInteraction();

    // Sync current state to handler
    m_toolbarHandler->setCurrentTool(m_inputState.currentTool);
    m_toolbarHandler->setShowSubToolbar(m_inputState.showSubToolbar);
    m_toolbarHandler->setStepBadgeSize(m_stepBadgeSize);
    m_toolbarHandler->setMultiRegionMode(m_inputState.multiRegionMode);

    // Delegate to handler
    m_toolbarHandler->handleToolbarClick(tool);
}

bool RegionSelector::ensureAutoBlurReadyForExport()
{
    if (!m_autoBlurInProgress) {
        return true;
    }

    if (m_selectionToast && m_selectionManager) {
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            tr("Please wait for auto-blur to finish"),
            m_selectionManager->selectionRect());
    }
    return false;
}

void RegionSelector::updateToolbarAutoBlurState()
{
    if (m_toolbarViewModel) {
        m_toolbarViewModel->setAutoBlurProcessing(m_autoBlurInProgress);
    }
}

void RegionSelector::syncRegionSubToolbar(bool refreshContent)
{
    syncMarkerTextSnap();
    if (!m_toolOptionsViewModel) {
        return;
    }

    const auto syncActiveToolWidth = [this]() {
        const int toolWidth =
            AnnotationSettingsManager::instance().loadWidthForTool(
                m_inputState.currentTool);
        m_inputState.annotationWidth = toolWidth;
        m_toolManager->setWidth(toolWidth);
        m_toolOptionsViewModel->setCurrentWidth(toolWidth);

        if (m_inputState.currentTool == ToolId::Mosaic) {
            setToolCursor();
        }
    };

    // Keep runtime and ViewModel state synchronized even when no floating
    // sub-toolbar surface is available (for example during headless tests).
    if (!m_qmlSubToolbar) {
        if (refreshContent) {
            syncActiveToolWidth();
        }
        return;
    }

    const bool allowSubToolbar = m_inputState.showSubToolbar &&
                                 !completedSelectionDragUiSuppressed() &&
                                 !m_inputState.multiRegionMode &&
                                 m_inputState.replaceTargetIndex < 0;
    if (!allowSubToolbar) {
        if (!completedSelectionDragUiSuppressed()) {
            m_toolOptionsViewModel->showForTool(-1);
        }
        m_qmlSubToolbar->hide();
        return;
    }

    if (m_styleEditor && m_styleEditor->hasTarget()) {
        // The strip shows the selected annotation; keep it, don't reset to the tool.
        if (!m_qmlSubToolbar->isVisible()) {
            m_qmlSubToolbar->show();
        }
        if (m_qmlToolbar && m_qmlToolbar->isVisible()) {
            m_qmlSubToolbar->positionBelow(m_qmlToolbar->geometry());
        }
        return;
    }

    const bool shouldRefreshContent = refreshContent ||
                                      !m_qmlSubToolbar->isVisible() ||
                                      !m_toolOptionsViewModel->hasContent();
    if (shouldRefreshContent) {
        syncActiveToolWidth();

        if (m_inputState.currentTool == ToolId::Mosaic) {
            m_toolOptionsViewModel->setAutoBlurEnabled(m_autoBlurManager != nullptr);
        }
        m_qmlSubToolbar->showForTool(static_cast<int>(m_inputState.currentTool));
    }

    if (m_qmlToolbar && m_qmlToolbar->isVisible() && m_qmlSubToolbar->isVisible()) {
        m_qmlSubToolbar->positionBelow(m_qmlToolbar->geometry());
    }
}

void RegionSelector::finalizePolylineForToolbarInteraction()
{
    if (!m_toolManager ||
        m_toolManager->currentTool() != ToolId::Arrow ||
        !m_toolManager->isDrawing()) {
        return;
    }

    const QPoint toolbarClickPos = globalToLocal(QCursor::pos());
    m_toolManager->handleDoubleClick(toolbarClickPos);
    m_inputState.isDrawing = m_toolManager->isDrawing();
}

void RegionSelector::setMultiRegionMode(bool enabled)
{
    if (m_inputState.multiRegionMode == enabled) {
        return;
    }
    // A marquee or group drag does not carry over into multi-region capture.
    if (m_multiSelection) m_multiSelection->cancel();

    cancelMultiRegionReplace(false);
    m_inputState.multiRegionMode = enabled;
    m_painter->setMultiRegionMode(enabled);
    m_toolbarHandler->setMultiRegionMode(enabled);
    m_toolbarViewModel->setMultiRegionMode(enabled);

    if (enabled) {
        clearPreservedSelection();

        m_multiRegionManager->clear();
        QRect existingSelection = m_selectionManager->selectionRect();
        if (m_selectionManager->hasSelection() && existingSelection.isValid()) {
            m_multiRegionManager->addRegion(existingSelection);
        }
        else {
            m_multiRegionManager->setActiveIndex(-1);
            m_selectionManager->clearSelection();
        }
        m_annotationLayer->clear();
        m_inputState.currentTool = ToolId::Selection;
        if (m_toolManager) {
            m_toolManager->setCurrentTool(ToolId::Selection);
        }
        m_inputState.showSubToolbar = false;
        syncRegionSubToolbar(true);
        if (m_multiRegionListViewModel) {
            m_multiRegionListViewModel->setCaptureContext(m_backgroundPixmap, m_devicePixelRatio);
        }
        if (m_multiRegionListPanel) {
            m_multiRegionListPanel->show();
            positionMultiRegionListPanel();
        }
        refreshMultiRegionListPanel();
        syncFloatingUiCursor();
    }
    else {
        m_multiRegionManager->clear();
        m_selectionManager->clearSelection();
        m_inputState.showSubToolbar = true;
        syncRegionSubToolbar(true);
        if (m_multiRegionListPanel) {
            m_multiRegionListPanel->hide();
        }
        if (m_multiRegionListViewModel) {
            m_multiRegionListViewModel->setRegions(QVector<MultiRegionManager::Region>());
        }
    }

    update();
}

void RegionSelector::completeMultiRegionCapture()
{
    if (!m_inputState.multiRegionMode || !m_multiRegionManager || m_multiRegionManager->count() == 0) {
        return;
    }

    // Merge regions from current screen only.
    QImage merged = m_multiRegionManager->mergeToSingleImage(m_backgroundPixmap, m_devicePixelRatio);
    if (merged.isNull()) {
        qWarning() << "RegionSelector: Failed to merge multi-region capture";
        QMessageBox::warning(this, tr("Error"), tr("Failed to merge regions. Please try again."));
        return;
    }
    QPixmap pixmap = QPixmap::fromImage(merged, Qt::NoOpaqueDetection);
    pixmap.setDevicePixelRatio(m_devicePixelRatio);
    QRect bounds = m_multiRegionManager->boundingBox();
    QRect globalBounds(localToGlobal(bounds.topLeft()), bounds.size());
    recordCaptureSession(pixmap);
    emit regionSelected(pixmap, localToGlobal(bounds.topLeft()), globalBounds);
    close();
}

void RegionSelector::cancelMultiRegionCapture()
{
    setMultiRegionMode(false);
}

bool RegionSelector::isMultiRegionCapture() const
{
    return m_inputState.multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 1;
}

void RegionSelector::copyToClipboard()
{
    if (m_exportInProgress || !ensureAutoBlurReadyForExport()) {
        return;
    }

    const RegionExportManager::PreparedExport prepared = m_exportManager->prepareExport(
        m_selectionManager->selectionRect(), effectiveCornerRadius());
    if (!prepared.isValid()) {
        if (m_selectionToast) {
            m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
                tr("Failed to process selected region"), m_selectionManager->selectionRect());
        }
        return;
    }

    const QImage clipboardImage = prepared.image;
    const qreal copiedPixmapDevicePixelRatio = prepared.pixmap.devicePixelRatio();
    m_exportInProgress = true;
    ensureLoadingSpinner()->start();
    requestCaptureSceneUpdate();

    QPointer<RegionSelector> safeThis(this);
    auto finishClipboardCopy =
        [safeThis, clipboardImage, copiedPixmapDevicePixelRatio](
            PlatformFeatures::ClipboardCopyResult result) {
            if (!safeThis) {
                return;
            }

            safeThis->m_exportInProgress = false;
            if (safeThis->m_loadingSpinner &&
                !(safeThis->m_ocrInProgress || safeThis->m_qrCodeInProgress ||
                  safeThis->m_autoBlurInProgress)) {
                safeThis->m_loadingSpinner->stop();
            }

            if (result == PlatformFeatures::ClipboardCopyResult::Success) {
                QPixmap copiedPixmap = QPixmap::fromImage(
                    clipboardImage, Qt::NoOpaqueDetection);
                copiedPixmap.setDevicePixelRatio(copiedPixmapDevicePixelRatio);
                safeThis->recordCaptureSession(clipboardImage);
                emit safeThis->copyRequested(copiedPixmap);
                safeThis->close();
                return;
            }

            if (result != PlatformFeatures::ClipboardCopyResult::Superseded) {
                qWarning() << "RegionSelector: Failed to copy image to clipboard";
                if (safeThis->m_selectionToast) {
                    safeThis->m_selectionToast->showNearRect(
                        SnapTray::QmlToast::Level::Error,
                        PlatformFeatures::clipboardErrorMessage(result),
                        safeThis->m_selectionManager->selectionRect());
                }
            }

            safeThis->restoreAfterDialogCancelled();
        };

    const auto clipboardWriter = m_guiClipboardWriter;
    if (clipboardWriter) {
        clipboardWriter(
            clipboardImage,
            [finishClipboardCopy = std::move(finishClipboardCopy)](bool success) mutable {
                finishClipboardCopy(success
                        ? PlatformFeatures::ClipboardCopyResult::Success
                        : PlatformFeatures::ClipboardCopyResult::Failed);
            });
    } else {
        PlatformFeatures::instance().copyImageToClipboardForGuiAsync(
            clipboardImage, qApp, std::move(finishClipboardCopy));
    }
}

void RegionSelector::saveToFile()
{
    if (m_exportInProgress || !ensureAutoBlurReadyForExport()) {
        return;
    }

    if (m_exportManager) {
        const int regionIndex = (m_inputState.multiRegionMode && m_multiRegionManager)
            ? m_multiRegionManager->activeIndex()
            : -1;
        m_exportManager->setRegionIndex(regionIndex);
        m_exportManager->setWindowMetadata(m_selectionWindowTitle, m_selectionOwnerApp);
    }

    const QRect selectionRect = m_selectionManager->selectionRect();
    const bool autoSave = m_postCaptureActionsEnabled && RegionCaptureSettingsManager::instance().postCaptureSave();
    const bool usesDialog = !autoSave && !FileSettingsManager::instance().loadAutoSaveScreenshots();
    if (usesDialog) {
        m_saveDialogOpen = true;
        hideDetachedFloatingUi();
        hide();
    }

    const RegionExportManager::SaveRequest saveRequest =
        m_exportManager->createSaveRequest(selectionRect, nullptr, autoSave);

    if (usesDialog) {
        m_saveDialogOpen = false;
    }

    if (saveRequest.cancelled) {
        restoreAfterDialogCancelled();
        return;
    }

    if (!saveRequest.error.isEmpty()) {
        emit saveFailed(saveRequest.filePath, saveRequest.error);
        restoreAfterDialogCancelled();
        return;
    }

    RegionExportManager::PreparedExport prepared =
        m_exportManager->prepareExport(selectionRect, effectiveCornerRadius());
    if (!prepared.isValid()) {
        emit saveFailed(
            saveRequest.filePath,
            tr("Failed to save screenshot: unable to process selection"));
        restoreAfterDialogCancelled();
        return;
    }

    // A newer copy may arrive while this save is writing in the background.
    m_postCaptureSaveCopyRequest =
        m_postCaptureActionsEnabled && RegionCaptureSettingsManager::instance().postCaptureCopy()
        ? PlatformFeatures::reserveClipboardRequest() : 0;
    m_exportInProgress = true;
    hideDetachedFloatingUi();
    // A manual save already hid the fullscreen selector before opening the dialog.
    // Keep it hidden while saving so it cannot flash briefly before close().
    if (!usesDialog) {
        ensureLoadingSpinner()->start();
        update();
    }

    m_exportManager->savePreparedExportAsync(std::move(prepared), saveRequest);
}

void RegionSelector::finishSelection()
{
    if (m_isClosing || m_exportInProgress) {
        return;
    }
    if (!ensureAutoBlurReadyForExport()) {
        return;
    }

    // Claim completion before emitting signals, which can synchronously reenter
    // this method. Quick Pin's full-screen fallback also emits two input signals.
    m_isClosing = true;
    QRect sel = m_selectionManager->selectionRect();
    QPixmap selectedRegion = m_exportManager->getSelectedRegion(sel, effectiveCornerRadius());

    QRect globalRect(localToGlobal(sel.topLeft()), sel.size());
    recordCaptureSession(selectedRegion);
    emit regionSelected(selectedRegion, localToGlobal(sel.topLeft()), globalRect);
    close();
}

void RegionSelector::mousePressEvent(QMouseEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    if (isGlobalPosOverFloatingUi(event->globalPosition().toPoint())) {
        return;
    }

    maybeDismissShortcutHintsAfterSelectionCompleted();

    if (!m_inputState.multiRegionMode &&
        m_hasPreservedSelection &&
        event->button() == Qt::LeftButton) {
        clearPreservedSelection();
        m_selectionManager->clearSelection();
        m_annotationLayer->clear();
        if (m_multiRegionManager) {
            m_multiRegionManager->clear();
        }
    }

    // A preset selection (scripted --region/--last-region) is already complete,
    // so moving, resizing or edge-adjusting it never emits selectionFinished.
    // In Quick Pin mode the release must still accept the selection.
    if (event->button() == Qt::LeftButton) {
        m_quickPinPressOnCompletedSelection =
            m_quickPinMode && !m_inputState.multiRegionMode &&
            m_selectionManager->isComplete();
    }

    m_inputHandler->handleMousePress(event);
    m_lastMagnifierRect = m_inputHandler->lastMagnifierRect();
    // QML multi-region panel handles cursor internally
}

void RegionSelector::mouseMoveEvent(QMouseEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    stopInitialCursorBootstrapSync();

    if (isGlobalPosOverFloatingUi(event->globalPosition().toPoint())) {
        syncFloatingUiCursor();
        return;
    }

    if (m_inputState.currentTool == ToolId::Marker && !m_toolManager->isDrawing()) {
        m_toolManager->handleMouseMove(event->position(), event->modifiers());
    }
    m_inputHandler->handleMouseMove(event);
    updateShortcutHintsHoverVisibilityDuringSelection(event->pos());
    m_lastMagnifierRect = m_inputHandler->lastMagnifierRect();
    // QML multi-region panel handles cursor internally
}

void RegionSelector::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    const bool releasedOverFloatingUi =
        isGlobalPosOverFloatingUi(event->globalPosition().toPoint());
    if (event->button() == Qt::LeftButton && !releasedOverFloatingUi &&
        !m_inputState.multiRegionMode && !m_quickPinMode &&
        !m_selectionManager->isComplete() && m_qmlToolbar) {
        m_qmlToolbar->beginSelectionTiming();
    }
    const bool acceptAdjustedSelectionOnRelease =
        event->button() == Qt::LeftButton && !releasedOverFloatingUi &&
        m_quickPinPressOnCompletedSelection;
    if (event->button() == Qt::LeftButton) {
        m_quickPinPressOnCompletedSelection = false;
    }
    m_inputHandler->handleMouseRelease(
        event,
        releasedOverFloatingUi
            ? RegionInputHandler::ReleaseTarget::FloatingUi
            : RegionInputHandler::ReleaseTarget::Canvas);
    if (releasedOverFloatingUi) {
        syncFloatingUiCursor();
        return;
    }
    if (acceptAdjustedSelectionOnRelease && m_selectionManager->isComplete()) {
        finishSelection();
        return;
    }
    updateShortcutHintsHoverVisibilityDuringSelection(event->pos());
    // QML multi-region panel handles cursor internally
}

void RegionSelector::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    if (event->button() != Qt::LeftButton) {
        return;
    }

    if (!m_selectionManager->isComplete()) {
        return;
    }

    if (m_toolManager &&
        m_toolManager->handleTextInteractionDoubleClick(event->pos())) {
        update();
        return;
    }

    // Forward other double-clicks to tool manager
    m_toolManager->handleDoubleClick(event->pos());
    update();
}

void RegionSelector::wheelEvent(QWheelEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    maybeDismissShortcutHintsAfterSelectionCompleted();

    int delta = event->angleDelta().y();
    if (delta == 0) {
        event->ignore();
        return;
    }

    // Handle scroll wheel for StepBadge size adjustment
    if (m_inputState.currentTool == ToolId::StepBadge) {
        // Scroll up = larger, down = smaller; stops at Small and Large.
        m_toolOptionsViewModel->handleStepBadgeSizeWheelDelta(delta);
        event->accept();
        return;
    }

    const bool allowWidthWheelAdjustment =
        m_selectionManager &&
        m_selectionManager->isComplete() &&
        m_inputState.showSubToolbar &&
        !m_inputState.multiRegionMode &&
        m_inputState.replaceTargetIndex < 0;
    if (allowWidthWheelAdjustment && m_toolOptionsViewModel->handleWidthWheelDelta(delta)) {
        event->accept();
        return;
    }

    event->ignore();
}

bool RegionSelector::cancelSelectionResizeGesture()
{
    if (!m_inputHandler->cancelSelectionResize()) return false;
    m_quickPinPressOnCompletedSelection = false;
    return true;
}

void RegionSelector::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Alt && m_annotationLayer && m_annotationLayer->snapController().active()) {
        m_annotationLayer->snapController().setSuspended(false);
        if (!requestLocalizedAnnotationInteractionUpdate()) update();
        event->accept();
        return;
    }

    if (m_inputHandler->handleBoundarySnapKey(
            event->key(), false, event->isAutoRepeat(), event->modifiers())) {
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void RegionSelector::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Alt && m_annotationLayer && m_annotationLayer->snapController().active()) {
        m_annotationLayer->snapController().setSuspended(true);
        if (!requestLocalizedAnnotationInteractionUpdate()) update();
        event->accept();
        return;
    }

    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    if (!isPureModifierKey(event->key())) {
        maybeDismissShortcutHintsAfterSelectionCompleted();
    }

    // Handle inline text editing keys first
    if (m_textEditor->isEditing()) {
        if (event->key() == Qt::Key_Escape) {
            m_textEditor->cancelEditing();
            return;
        }
        if (m_textEditor->isConfirmMode()) {
            // In confirm mode: Enter finishes editing
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
                m_textEditor->finishEditing();
                return;
            }
        }
        else {
            // In typing mode: Ctrl+Enter or Shift+Enter enters confirm mode
            if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
                (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))) {
                if (!m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
                    m_textEditor->enterConfirmMode();
                }
                return;
            }
            // Let QTextEdit handle other keys (including Enter for newlines)
        }
        return;
    }

    if (m_inputHandler->handleBoundarySnapKey(
            event->key(), true, event->isAutoRepeat(), event->modifiers())) {
        event->accept();
        return;
    }

    if (!event->modifiers() && event->key() == Qt::Key_Comma) {
        navigateHistoryReplay(-1);
        event->accept();
        return;
    }

    if (!event->modifiers() && event->key() == Qt::Key_Period) {
        navigateHistoryReplay(1);
        event->accept();
        return;
    }

    // Multi-object selection keys (#370): Esc, Select All, Delete, and arrow
    // nudges of a group, ahead of the capture-area shortcuts they share.
    // Esc comes later, after drags and an open polyline.
    if (!m_inputState.multiRegionMode && m_selectionManager->isComplete() && m_multiSelection
        && event->key() != Qt::Key_Escape
        && m_multiSelection->handleKey(event)) {
        requestCaptureSceneUpdate();
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        if (hasBlockingTransientUiOpen()) {
            event->ignore();
            return;
        }

        // Escape during a drag puts the annotation back (#237).
        if (m_inputHandler && m_inputHandler->cancelAnnotationManipulation()) {
            update();
            event->accept();
            return;
        }

        if (cancelSelectionResizeGesture()) {
            event->accept();
            return;
        }

        // Try to handle escape in tool first (e.g. finish polyline)
        if (m_toolManager && m_toolManager->handleEscape()) {
            event->accept();
            return;
        }

        // Then Esc ends a group selection (#370) instead of leaving capture.
        if (!m_inputState.multiRegionMode && m_multiSelection && m_multiSelection->handleKey(event)) {
            requestCaptureSceneUpdate();
            event->accept();
            return;
        }

        // ESC 直接離開 capture mode
        if (m_inputState.multiRegionMode) {
            if (m_inputState.replaceTargetIndex >= 0) {
                cancelMultiRegionReplace(true);
            } else {
                cancelMultiRegionCapture();
            }
        }
        else {
            emit selectionCancelled();
            close();
        }
    }
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (m_inputState.multiRegionMode) {
            completeMultiRegionCapture();
        }
        else if (m_selectionManager->isComplete()) {
            finishSelection();
        }
        else if (!m_inputState.multiRegionMode && m_hasPreservedSelection) {
            finishPreservedSelection();
        }
    }
    else if (event->matches(QKeySequence::Copy)) {
        if (!m_inputState.multiRegionMode && m_selectionManager->isComplete()) {
            copyToClipboard();
        }
    }
    else if (event->matches(QKeySequence::Save)) {
        if (!m_inputState.multiRegionMode && m_selectionManager->isComplete()) {
            saveToFile();
        }
    }
    else if (event->key() == Qt::Key_M) {
        setMultiRegionMode(!m_inputState.multiRegionMode);
    }
    else if (event->key() == Qt::Key_I && !event->modifiers()
             && m_toolOptionsViewModel->showColorSection()) {
        startColorPick();
    }
    else if (event->key() == Qt::Key_Shift) {
        // Switch RGB/HEX color format display (only when magnifier is shown)
        if (shouldShowMagnifier()) {
            m_magnifierPanel->toggleColorFormat();
            syncMagnifierOverlay();
            update();
        }
    }
    else if (event->key() == Qt::Key_C && m_magnifierEnabled && !m_selectionManager->isComplete()) {
        // Copy color to clipboard (only when selection not complete)
        // Use the color already calculated by MagnifierPanel
        QString colorText = m_magnifierPanel->colorString();
        // Adjust format for clipboard (use parentheses for RGB)
        if (!m_magnifierPanel->showHexColor()) {
            QColor c = m_magnifierPanel->currentColor();
            colorText = QString("rgb(%1, %2, %3)")
                .arg(c.red())
                .arg(c.green())
                .arg(c.blue());
        }
        QGuiApplication::clipboard()->setText(colorText);
    }
    // Drawing order of the selected annotation (#268).
    else if (!m_inputState.multiRegionMode && m_selectionManager->isComplete()
             && m_styleEditor && m_styleEditor->handleZOrderKey(event)) {
        requestCaptureSceneUpdate();
    }
    else if (event->matches(QKeySequence::Undo)) {
        if (m_inputState.multiRegionMode && m_multiRegionManager) {
            if (m_multiRegionManager->count() > 0) {
                m_multiRegionManager->removeRegion(m_multiRegionManager->count() - 1);
            }
        }
        else if (m_selectionManager->isComplete() && m_annotationLayer->canUndo()) {
            m_annotationLayer->undo();
            requestCaptureSceneUpdate();
        }
    }
    else if (event->matches(QKeySequence::Redo)) {
        if (m_selectionManager->isComplete() && m_annotationLayer->canRedo()) {
            m_annotationLayer->redo();
            requestCaptureSceneUpdate();
        }
    }
    else if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        if (m_inputState.multiRegionMode && m_multiRegionManager) {
            int activeIndex = m_multiRegionManager->activeIndex();
            if (activeIndex >= 0) {
                m_multiRegionManager->removeRegion(activeIndex);
            }
        }
        // Delete selected text annotation
        else if (m_selectionManager->isComplete() && m_annotationLayer->selectedIndex() >= 0) {
            m_annotationLayer->removeSelectedItem();
            requestCaptureSceneUpdate();
        }
    }
    // Arrow keys for precise selection adjustment
    else if (m_selectionManager->isComplete() && !m_selectionManager->selectionRect().isEmpty()) {
        // Keyboard adjustments keep the completed selection's window context,
        // just like mouse movement and resizing.
        const QScopedValueRollback<bool> adjustingSelection(m_adjustingSelectionWithKeyboard, true);
        bool handled = true;
        QRect sel = m_selectionManager->selectionRect();

        if (event->modifiers() & Qt::ShiftModifier) {
            // Shift + Arrow: Resize selection (adjust corresponding edge)
            QPoint edgeDelta;
            switch (event->key()) {
            case Qt::Key_Left:  edgeDelta.setX(-1); break;
            case Qt::Key_Right: edgeDelta.setX(1); break;
            case Qt::Key_Up:    edgeDelta.setY(-1); break;
            case Qt::Key_Down:  edgeDelta.setY(1); break;
            default: handled = false; break;
            }
            if (handled && m_selectionManager->resizeFromBottomRight(edgeDelta)) {
                requestCaptureSceneUpdate();
            }
        }
        else {
            // Arrow only: Move selection
            QRect newRect = sel;
            switch (event->key()) {
            case Qt::Key_Left:  newRect.translate(-1, 0); break;
            case Qt::Key_Right: newRect.translate(1, 0);  break;
            case Qt::Key_Up:    newRect.translate(0, -1); break;
            case Qt::Key_Down:  newRect.translate(0, 1);  break;
            default: handled = false; break;
            }
            if (handled) {
                // Clamp to screen bounds
                QRect bounds = m_selectionManager->bounds();
                if (!bounds.isEmpty()) {
                    if (newRect.left() < bounds.left())
                        newRect.moveLeft(bounds.left());
                    if (newRect.top() < bounds.top())
                        newRect.moveTop(bounds.top());
                    if (newRect.right() > bounds.right())
                        newRect.moveRight(bounds.right());
                    if (newRect.bottom() > bounds.bottom())
                        newRect.moveBottom(bounds.bottom());
                }
                m_selectionManager->setSelectionRect(newRect);
                requestCaptureSceneUpdate();
            }
        }
    }
    }

void RegionSelector::closeEvent(QCloseEvent* event)
{
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    m_isClosing = true;
    SnapTray::abandonRedactionReview(m_redactionReview);
    ++m_autoBlurGeneration;
    m_inputHandler->setBoundarySnapSource({}, 1.0);
    if (m_markerTextCache) m_markerTextCache->clear();
    if (auto* marker = m_toolManager->handler(ToolId::Marker)) marker->cancelDrawing();
    if (m_colorPickOverlay) {
        m_colorPickOverlay->cancel();
    }
    resetInitialRevealState();
    m_initialRevealState = InitialRevealState::Revealed;
    m_selectionCompletionHandoffPending = false;
    m_detachedWindowDeactivateGuardPending = false;
    if (m_qmlToolbar) m_qmlToolbar->hide();
    if (m_qmlSubToolbar) m_qmlSubToolbar->hide();
    if (m_magnifierOverlay) m_magnifierOverlay->hideOverlay();
    if (m_staticCaptureBackgroundWindow) m_staticCaptureBackgroundWindow->hideOverlay();
    if (m_captureChromeWindow) m_captureChromeWindow->hideOverlay();
    hideSelectionPreviewOverlays();
    if (m_emojiPickerPopup) {
        m_emojiPickerPopup->close();
        delete m_emojiPickerPopup;
        m_emojiPickerPopup = nullptr;
    }
    if (m_screenSwitchTimer) {
        m_screenSwitchTimer->stop();
    }
    QWidget::closeEvent(event);
}

void RegionSelector::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    // Set cursor immediately on show (replaces unreliable 100ms timer)
    ensureCrossCursor();

#ifdef Q_OS_LINUX
    QTimer::singleShot(0, this, [this]() {
        if (m_isClosing || !m_qmlToolbar) {
            return;
        }
        m_qmlToolbar->prewarm();
    });
#endif

    if (m_initialRevealState != InitialRevealState::Revealed) {
        setWindowOpacity(0.0);
        maybeStartInitialRevealWait();
        commitInitialReveal();
        return;
    }

    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
}

void RegionSelector::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    positionMultiRegionListPanel();
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
}

void RegionSelector::enterEvent(QEnterEvent* event)
{
    QWidget::enterEvent(event);

    // macOS resets cursor when mouse enters a window, so we need to set it here
    // Only set if not in selection/drawing mode (those have their own cursor logic)
    if (!m_selectionManager->hasSelection() && !m_inputState.isDrawing) {
        ensureCrossCursor();
    }
}

void RegionSelector::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);

    // Ensure cursor is correct when window regains focus
    if (!m_selectionManager->hasSelection() && !m_inputState.isDrawing) {
        ensureCrossCursor();
    }
}

void RegionSelector::ensureCrossCursor()
{
    // Use Override context (highest priority 500) to guarantee cross cursor
    // during initialization. This prevents race conditions where:
    // 1. Mouse movement triggers updateCursorFromStateForWidget()
    // 2. inputState == Idle causes Selection context to be popped
    // 3. Hover context (150) overrides Tool context (100) with ArrowCursor
    // Override context beats all other contexts, ensuring cross cursor is shown.
    CursorManager::instance().pushCursorForWidget(
        this, CursorContext::Override, Qt::CrossCursor);

    // After initialization stabilizes, transition to normal Tool context.
    // This allows normal state-driven cursor updates to work properly.
    QTimer::singleShot(100, this, [this]() {
        if (!m_isClosing) {
            CursorManager::instance().popCursorForWidget(this, CursorContext::Override);
            CursorManager::instance().pushCursorForWidget(
                this, CursorContext::Tool, Qt::CrossCursor);
        }
    });
}

bool RegionSelector::eventFilter(QObject* obj, QEvent* event)
{
    if (m_isClosing) {
        return QWidget::eventFilter(obj, event);
    }

    if (m_exportInProgress) {
        if (event->type() == QEvent::KeyPress &&
            static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            return true;
        }
        if (event->type() == QEvent::ApplicationDeactivate) {
            return false;
        }
    }

    // Capture ESC key at application level to handle when window loses focus
    // (e.g., user clicks on macOS menu bar)
    if (event->type() == QEvent::KeyPress) {
        QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Escape) {
            // Let the active dialog (save/OCR/QR) consume Esc so this
            // global handler does not cancel the entire capture session.
            if (hasBlockingTransientUiOpen()) {
                return false;
            }

            // If editing text, let keyPressEvent handle Esc
            if (m_textEditor->isEditing()) {
                return false;
            }

            // Escape during a drag puts the annotation back (#237).
            if (m_inputHandler && m_inputHandler->cancelAnnotationManipulation()) {
                update();
                return true;
            }

            if (cancelSelectionResizeGesture()) return true;

            // Try to handle escape in tool first (e.g. finish polyline)
            // Note: eventFilter sees keys before keyPressEvent
            if (m_toolManager && m_toolManager->handleEscape()) {
                return true; // Event handled, don't close
            }

            if (!m_inputState.multiRegionMode && m_multiSelection && m_multiSelection->handleKey(keyEvent)) {
                requestCaptureSceneUpdate();
                return true;
            }

            if (m_inputState.multiRegionMode) {
                if (m_inputState.replaceTargetIndex >= 0) {
                    cancelMultiRegionReplace(true);
                } else {
                    cancelMultiRegionCapture();
                }
                return true;
            }

            emit selectionCancelled();
            close();
            return true;  // Event handled
        }
    }
    else if (event->type() == QEvent::WindowActivate) {
        m_activationCount++;
    }
    else if (event->type() == QEvent::ApplicationDeactivate) {
        // Don't cancel if a dialog is open (e.g., save dialog)
        if (hasBlockingTransientUiOpen()) {
            return false;
        }
        if (m_detachedWindowDeactivateGuardPending) {
            m_detachedWindowDeactivateGuardPending = false;
            QTimer::singleShot(0, this, [this]() {
                if (m_isClosing || !isVisible()) {
                    return;
                }
                activateWindow();
                raise();
            });
            return false;
        }
        // Startup protection: ignore deactivation if window hasn't been activated yet
        // This prevents false cancellation when popup menus close during startup or
        // when window manager focus changes are still settling
        if (m_activationCount == 0) {
            // Restore focus to re-enable mouse event delivery
            // Without this, Qt stops delivering mouse events to deactivated windows
            QTimer::singleShot(0, this, [this]() {
                activateWindow();
                raise();
                });

            return false;
        }
        emit selectionCancelled();
        close();
        return false;
    }
    return QWidget::eventFilter(obj, event);
}

// ============================================================================
// Annotation Helper Functions
// ============================================================================

bool RegionSelector::isAnnotationTool(ToolId tool) const
{
    return ToolTraits::isAnnotationTool(tool);
}

void RegionSelector::onTextEditingFinished(const QString& text, const QPoint& position)
{
    m_textAnnotationEditor->finishEditing(text, position, m_inputState.annotationColor);
}

void RegionSelector::performOCR()
{
    OCRManager* ocrMgr = ensureOCRManager();
    if (!ocrMgr || m_exportInProgress || m_ocrInProgress ||
        !m_selectionManager->isComplete()) {
        return;
    }

    m_ocrInProgress = true;
    ensureLoadingSpinner()->start();
    update();

    const QPixmap selectedRegion = capturePlainSelectionPixmap();
    if (selectedRegion.isNull()) {
        m_ocrInProgress = false;
        if (m_loadingSpinner) {
            m_loadingSpinner->stop();
        }
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            tr("Failed to process selected region"), m_selectionManager->selectionRect());
        update();
        return;
    }

    QPointer<RegionSelector> safeThis = this;
    ocrMgr->recognizeText(selectedRegion,
        [safeThis, selectedRegion](const OCRResult& result) {
            if (safeThis) {
                safeThis->onOCRComplete(result, selectedRegion);
            }
        });
}

void RegionSelector::onOCRComplete(const OCRResult& result, const QPixmap& source)
{
    m_ocrInProgress = false;
    if (m_loadingSpinner) {
        m_loadingSpinner->stop();
    }

    const bool showEditor = OCRSettingsManager::instance().behavior() == OCRBehavior::ShowEditor;
    // Native OCR often finds nothing in vertical CJK text; the editor still
    // opens so the vertical retry stays reachable.
    if (showEditor && !source.isNull() && result.error == ocrNoTextDetectedError()) {
        showOCRResultDialog(result, source);
        return;
    }

    if (result.success && !result.text.isEmpty()) {
        if (showEditor) {
            showOCRResultDialog(result, source);
            return;  // Dialog will handle the rest
        }

        QGuiApplication::clipboard()->setText(result.text);
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Success,
            tr("Copied %1 characters").arg(result.text.length()),
            m_selectionManager->selectionRect());
    }
    else {
        QString msg = result.error.isEmpty() ? tr("No text found") : result.error;
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            msg, m_selectionManager->selectionRect());
    }

    update();
}

void RegionSelector::showOCRResultDialog(const OCRResult& result, const QPixmap& source)
{
    auto* vm = new OCRResultViewModel(this);
    vm->setOCRResult(result);
    if (!source.isNull()) {
        QPointer<RegionSelector> safeThis = this;
        vm->setVerticalRetrySource(source,
            [safeThis](const QImage& image, const OCRResultViewModel::OCRResultCallback& done) {
                OCRManager* manager = safeThis ? safeThis->ensureOCRManager() : nullptr;
                if (!manager) {
                    done(OCRResult{});
                    return;
                }
                manager->recognizeText(QPixmap::fromImage(image), done);
            });
    }

    auto* dialog = createTransientDialog(
        QUrl("qrc:/SnapTrayQml/dialogs/OCRResultDialog.qml"),
        vm, "viewModel");
    trackBlockingDialog(dialog);

    connect(vm, &OCRResultViewModel::textCopied, this, [this](const QString& copiedText) {
        qDebug() << "OCR text copied:" << copiedText.length() << "characters";

        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Success,
            tr("OCR"),
            tr("Copied %1 characters").arg(copiedText.length())
        );
    });

    connect(vm, &OCRResultViewModel::dialogClosed, this, [this, dialog]() {
        dialog->close();
        restoreAfterDialogCancelled();
    });

    dialog->showCenteredOnScreen(m_currentScreen.data());
}

void RegionSelector::performQRCodeScan()
{
    QRCodeManager* qrMgr = ensureQRCodeManager();
    if (!qrMgr || m_exportInProgress || m_qrCodeInProgress ||
        !m_selectionManager->isComplete()) {
        return;
    }

    m_qrCodeInProgress = true;
    ensureLoadingSpinner()->start();
    update();

    const QPixmap selectedRegion = capturePlainSelectionPixmap();
    if (selectedRegion.isNull()) {
        m_qrCodeInProgress = false;
        if (m_loadingSpinner) {
            m_loadingSpinner->stop();
        }
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            tr("Failed to process selected region"), m_selectionManager->selectionRect());
        update();
        return;
    }

    QPointer<RegionSelector> safeThis = this;
    qrMgr->decode(selectedRegion,
        [safeThis, selectedRegion](const QRDecodeResult& result) {
            if (safeThis) {
                safeThis->onQRCodeComplete(result.success, result.text, result.format, result.error, selectedRegion);
            }
        });
}

void RegionSelector::onQRCodeComplete(bool success, const QString& text, const QString& format, const QString& error, const QPixmap &sourceImage)
{
    m_qrCodeInProgress = false;
    if (m_loadingSpinner) {
        m_loadingSpinner->stop();
    }

    if (success && !text.isEmpty()) {
        auto* vm = new QRCodeResultViewModel(this);
        vm->setPinActionAvailable(true);
        vm->setResult(text, format, sourceImage);
        const QPoint selectionGlobalTopLeft =
            localToGlobal(m_selectionManager->selectionRect().topLeft());

        auto* dialog = createTransientDialog(
            QUrl("qrc:/SnapTrayQml/dialogs/QRCodeResultDialog.qml"),
            vm, "viewModel");
        trackBlockingDialog(dialog);

        connect(vm, &QRCodeResultViewModel::textCopied, this, [](const QString& copiedText) {
            qDebug() << "QR Code text copied:" << copiedText.length() << "characters";
        });

        connect(vm, &QRCodeResultViewModel::urlOpened, this, [](const QString& url) {
            qDebug() << "URL opened:" << url;
        });

        connect(vm, &QRCodeResultViewModel::qrCodeGenerated, this,
            [](const QImage& image, const QString& encodedText) {
                qDebug() << "QR Code generated:" << image.size() << "for" << encodedText.length() << "characters";
            });

        connect(vm, &QRCodeResultViewModel::pinGeneratedRequested, this,
            [this, dialog, selectionGlobalTopLeft](const QPixmap& pixmap) {
                // Generated QR codes are synthetic content, so they have no source-region
                // metadata. Open the pin near the current selection instead of (0, 0).
                const QRect globalRect;
                // Not this selection's picture: no history document to continue.
                m_lastScreenshotOrigin = {};
                m_historyReplayBeautify.reset();
                emit regionSelected(pixmap, selectionGlobalTopLeft, globalRect);
                dialog->close();
                close();
            });

        connect(vm, &QRCodeResultViewModel::dialogClosed, this, [this, dialog]() {
            dialog->close();
            restoreAfterDialogCancelled();
        });

        dialog->showCenteredOnScreen(m_currentScreen.data());
    }
    else {
        QString msg = error.isEmpty() ? tr("No QR code found") : error;
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            msg, m_selectionManager->selectionRect());
    }

    update();
}

void RegionSelector::performAutoBlur()
{
    if (!m_autoBlurManager || m_exportInProgress || m_autoBlurInProgress ||
        !m_selectionManager->isComplete()) {
        return;
    }

    const quint64 requestGeneration = ++m_autoBlurGeneration;
    m_activeAutoBlurGeneration = requestGeneration;
    m_autoBlurInProgress = true;
    updateToolbarAutoBlurState();
    m_toolOptionsViewModel->setAutoBlurProcessing(true);
    ensureLoadingSpinner()->start();
    update();

    // Reload latest settings before detection
    m_autoBlurManager->setOptions(AutoBlurSettingsManager::instance().load());

    const QRect sel = m_selectionManager->selectionRect();
    const qreal requestDpr = m_devicePixelRatio;
    const SharedPixmap requestSource = m_sharedSourcePixmap;
    const QRect physicalRect = CoordinateHelper::toPhysicalCoveringRect(sel, requestDpr);
    const QRect clampedPhysicalRect = requestSource
        ? physicalRect.intersected(requestSource->rect())
        : QRect();
    QPixmap selectedPixmap = requestSource
        ? requestSource->copy(clampedPhysicalRect)
        : QPixmap();
    if (!selectedPixmap.isNull()) {
        selectedPixmap.setDevicePixelRatio(requestDpr);
    }
    const QImage selectedImage = selectedPixmap.toImage();
    if (selectedImage.isNull() || clampedPhysicalRect.isEmpty()) {
        onAutoBlurComplete(requestGeneration, false, 0, 0,
                           tr("Failed to process selected region"));
        return;
    }
    const QSize selectedImageSize = selectedImage.size();

    const auto opts = m_autoBlurManager->options();
    AutoBlurRequestSnapshot snapshot;
    snapshot.generation = requestGeneration;
    snapshot.selectionRect = sel;
    snapshot.clampedPhysicalRect = clampedPhysicalRect;
    snapshot.devicePixelRatio = requestDpr;
    snapshot.sourcePixmap = requestSource;
    snapshot.sourceScreen = m_currentScreen;
    snapshot.annotationLayer = m_annotationLayer;
    snapshot.blockSize = AutoBlurManager::intensityToBlockSize(opts.blurIntensity);
    snapshot.blurType = opts.blurType;
    const auto request =
        std::make_shared<const AutoBlurRequestSnapshot>(std::move(snapshot));

    const bool wantsFaceDetection = opts.detectFaces;
    bool runFaceDetection = false;
    if (wantsFaceDetection) {
        runFaceDetection = m_autoBlurManager->isInitialized() || m_autoBlurManager->initialize();
    }
    const QString faceUnavailableError =
        (wantsFaceDetection && !runFaceDetection) ? tr("Face detection unavailable") : QString();

    OCRManager* ocrManager = ensureOCRManager();
    const bool runCredentialDetection = (ocrManager != nullptr);

    if (!runFaceDetection && !runCredentialDetection) {
        onAutoBlurComplete(
            requestGeneration, false, 0, 0,
            faceUnavailableError.isEmpty() ? tr("Detection unavailable") : faceUnavailableError);
        return;
    }

    struct AggregatedResult {
        QVector<QRect> faceRegions;
        QVector<QRect> credentialRegions;
        bool facePending = false;
        bool ocrPending = false;
        bool faceAttempted = false;
        bool ocrAttempted = false;
        QString faceError;
        QString ocrError;
    };

    auto aggregated = std::make_shared<AggregatedResult>();
    aggregated->facePending = runFaceDetection;
    aggregated->ocrPending = runCredentialDetection;
    aggregated->faceAttempted = wantsFaceDetection;
    aggregated->ocrAttempted = runCredentialDetection;
    aggregated->faceError = faceUnavailableError;

    QPointer<RegionSelector> safeThis = this;
    auto finishIfReady = [safeThis, aggregated, request, selectedImage] {
        if (!safeThis || aggregated->facePending || aggregated->ocrPending)
            return;
        QStringList warnings{aggregated->faceError, aggregated->ocrError};
        warnings.removeAll(QString());
        safeThis->reviewAutoBlurResult(*request, selectedImage, aggregated->faceRegions,
                                       aggregated->credentialRegions, warnings.join("; "));
    };

    m_autoBlurWatcher = nullptr;

    if (runFaceDetection) {
        auto* watcher = new QFutureWatcher<AutoBlurManager::DetectionResult>(this);
        m_autoBlurWatcher = watcher;
        connect(watcher, &QFutureWatcher<AutoBlurManager::DetectionResult>::finished,
                this, [this, watcher, aggregated, finishIfReady]() {
            const auto result = watcher->result();
            m_autoBlurWatcher = nullptr;
            watcher->deleteLater();

            if (result.success) {
                aggregated->faceRegions = result.faceRegions;
            } else {
                aggregated->faceError = result.errorMessage;
            }

            aggregated->facePending = false;
            finishIfReady();
        });

        AutoBlurManager* manager = m_autoBlurManager;
        watcher->setFuture(QtConcurrent::run([manager, selectedImage]() {
            return manager->detect(selectedImage);
        }));
    }

    if (runCredentialDetection) {
        QPixmap ocrSource = selectedPixmap;
        ocrSource.setDevicePixelRatio(1.0);
        ocrManager->recognizeText(ocrSource,
            [safeThis, aggregated, finishIfReady, selectedImageSize, categories = opts.sensitiveCategories](const OCRResult& result) {
                if (!safeThis) {
                    return;
                }

                if (result.success && !result.blocks.isEmpty()) {
                    aggregated->credentialRegions =
                        CredentialDetector::detect(result.blocks, selectedImageSize, categories);
                } else if (!result.success && !result.error.isEmpty()
                           && result.error != ocrNoTextDetectedError()) {
                    aggregated->ocrError = result.error;
                }

                aggregated->ocrPending = false;
                finishIfReady();
            });
    } else {
        aggregated->ocrPending = false;
        if (!runFaceDetection) {
            finishIfReady();
        }
    }
}

bool RegionSelector::isAutoBlurRequestCurrent(const AutoBlurRequestSnapshot& request) const
{
    return request.generation == m_autoBlurGeneration &&
           m_selectionManager &&
           m_selectionManager->selectionRect() == request.selectionRect &&
           qFuzzyCompare(m_devicePixelRatio, request.devicePixelRatio) &&
           m_sharedSourcePixmap == request.sourcePixmap &&
           m_currentScreen.data() == request.sourceScreen.data() &&
           m_annotationLayer == request.annotationLayer.data() &&
           request.sourcePixmap &&
           request.sourceScreen &&
           request.annotationLayer;
}

void RegionSelector::reviewAutoBlurResult(const AutoBlurRequestSnapshot& request, const QImage& image,
                                          const QVector<QRect>& faces, const QVector<QRect>& text,
                                          const QString& warning)
{
    const auto current = [this, request] {
        if (isAutoBlurRequestCurrent(request))
            return true;
        if (m_activeAutoBlurGeneration == request.generation && !m_isClosing) {
            onAutoBlurComplete(request.generation, false, 0, 0,
                QCoreApplication::translate("PinWindow", "Image changed; auto-blur result discarded"));
        } else {
            clearAutoBlurProgress(request.generation);
        }
        return false;
    };
    if (!current())
        return;
    if (faces.isEmpty() && text.isEmpty()) {
        onAutoBlurComplete(request.generation, warning.isEmpty(), 0, 0, warning);
        return;
    }
    m_redactionReview = SnapTray::reviewRedactions(this, image, faces, text,
        [this, request, current, warning](bool accepted, QVector<QRect> chosenFaces, QVector<QRect> chosenText) {
            if (!accepted || (chosenFaces.isEmpty() && chosenText.isEmpty())) {
                clearAutoBlurProgress(request.generation);
                return;
            }
            if (!current())
                return;
            const int faceCount = addAutoBlurRegions(request, chosenFaces);
            const int textCount = addAutoBlurRegions(request, chosenText);
            const QString message = warning.isEmpty() ? QString()
                : SnapTray::redactionSummary(faceCount, textCount) + QLatin1Char(' ') + warning;
            onAutoBlurComplete(request.generation, warning.isEmpty(), faceCount, textCount, message);
        }, warning);
    if (!m_redactionReview) {
        onAutoBlurComplete(request.generation, false, 0, 0, tr("Detection failed"));
        return;
    }
    trackBlockingDialog(m_redactionReview);
    m_redactionReview->showCenteredOnScreen(screen());
}

int RegionSelector::addAutoBlurRegions(const AutoBlurRequestSnapshot& request,
                                        const QVector<QRect>& regions)
{
    if (!request.sourcePixmap || !request.annotationLayer) {
        return 0;
    }

    int count = 0;
    for (const QRect& region : regions) {
        const QRect absolutePhysicalRect =
            region.translated(request.clampedPhysicalRect.topLeft());
        const QRect logicalRect =
            QRectF(absolutePhysicalRect.x() / request.devicePixelRatio,
                   absolutePhysicalRect.y() / request.devicePixelRatio,
                   absolutePhysicalRect.width() / request.devicePixelRatio,
                   absolutePhysicalRect.height() / request.devicePixelRatio).toAlignedRect()
                .intersected(request.selectionRect);
        if (logicalRect.isEmpty()) {
            continue;
        }

        auto mosaic = std::make_unique<MosaicRectAnnotation>(
            logicalRect, request.sourcePixmap, request.blockSize, request.blurType);
        request.annotationLayer->addItem(std::move(mosaic));
        ++count;
    }
    return count;
}

void RegionSelector::clearAutoBlurProgress(quint64 generation)
{
    if (m_activeAutoBlurGeneration != generation) {
        return;
    }

    m_activeAutoBlurGeneration = 0;
    m_autoBlurInProgress = false;
    updateToolbarAutoBlurState();
    m_toolOptionsViewModel->setAutoBlurProcessing(false);
    if (m_loadingSpinner) {
        m_loadingSpinner->stop();
    }
    update();
}

void RegionSelector::onAutoBlurComplete(quint64 generation, bool success, int faceCount,
                                        int credentialCount, const QString& error)
{
    if (m_activeAutoBlurGeneration != generation) {
        return;
    }

    clearAutoBlurProgress(generation);

    QString msg;
    auto level = SnapTray::QmlToast::Level::Info;
    if (success) {
        msg = SnapTray::redactionSummary(faceCount, credentialCount);
        if (faceCount || credentialCount)
            level = SnapTray::QmlToast::Level::Success;
    } else {
        msg = error.isEmpty() ? tr("Detection failed") : error;
        level = SnapTray::QmlToast::Level::Error;
    }

    m_selectionToast->showNearRect(level, msg, m_selectionManager->selectionRect());

    update();
}


QPoint RegionSelector::localToGlobal(const QPoint& localPos) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in localToGlobal";
        return localPos;
    }
    return m_currentScreen->geometry().topLeft() + localPos;
}

QPoint RegionSelector::globalToLocal(const QPoint& globalPos) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in globalToLocal";
        return globalPos;
    }
    return globalPos - m_currentScreen->geometry().topLeft();
}

QRect RegionSelector::localToGlobal(const QRect& localRect) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in localToGlobal(QRect)";
        return localRect;
    }
    return localRect.translated(m_currentScreen->geometry().topLeft());
}

QRect RegionSelector::globalToLocal(const QRect& globalRect) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in globalToLocal(QRect)";
        return globalRect;
    }
    return globalRect.translated(-m_currentScreen->geometry().topLeft());
}

QRect RegionSelector::floatingToolbarRectInLocalCoords() const
{
    return rectFromGlobal(const_cast<RegionSelector*>(this),
                          m_qmlToolbar ? m_qmlToolbar->geometry() : QRect());
}

void RegionSelector::onArrowStyleChanged(LineEndStyle style)
{
    if (m_toolOptionsViewModel
        && m_toolOptionsViewModel->routeToSelection(StyleProperty::ArrowStyle, static_cast<int>(style))) {
        return;
    }
    if (m_toolOptionsViewModel) {
        m_toolOptionsViewModel->setArrowStyle(static_cast<int>(style));
    }
    m_inputState.arrowStyle = style;
    m_toolManager->setArrowStyle(style);
    AnnotationSettingsManager::instance().saveArrowStyle(style);
    update();
}

void RegionSelector::onLineStyleChanged(LineStyle style)
{
    if (m_toolOptionsViewModel
        && m_toolOptionsViewModel->routeToSelection(StyleProperty::LineStyle, static_cast<int>(style))) {
        return;
    }
    if (m_toolOptionsViewModel) {
        m_toolOptionsViewModel->setLineStyle(static_cast<int>(style));
    }
    m_inputState.lineStyle = style;
    m_toolManager->setLineStyle(style);
    AnnotationSettingsManager::instance().saveLineStyle(style);
    update();
}

void RegionSelector::onFontSizeDropdownRequested(const QPoint& pos)
{
    if (m_annotationContext && m_settingsHelper) {
        m_annotationContext->showTextFontSizeDropdown(*m_settingsHelper, pos);
    }
}

void RegionSelector::onFontFamilyDropdownRequested(const QPoint& pos)
{
    if (m_annotationContext && m_settingsHelper) {
        m_annotationContext->showTextFontFamilyDropdown(*m_settingsHelper, pos);
    }
}

void RegionSelector::onFontSizeSelected(int size)
{
    if (m_toolOptionsViewModel
        && m_toolOptionsViewModel->routeToSelection(StyleProperty::FontSize, size)) {
        return;
    }
    if (m_toolOptionsViewModel) {
        m_toolOptionsViewModel->setFontSize(size);
    }
    if (m_annotationContext) {
        m_annotationContext->applyTextFontSize(size);
    }
}

void RegionSelector::onFontFamilySelected(const QString& family)
{
    if (m_toolOptionsViewModel
        && m_toolOptionsViewModel->routeToSelection(StyleProperty::FontFamily, family)) {
        return;
    }
    if (m_toolOptionsViewModel) {
        m_toolOptionsViewModel->setFontFamily(family);
    }
    if (m_annotationContext) {
        m_annotationContext->applyTextFontFamily(family);
    }
}
