#include "RegionSelector.h"
#include "qml/InlineBeautify.h"
#include "ui/DesignSystem.h"
#include "qml/QmlBeautifyPanel.h"
#include "beautify/BeautifyRenderer.h"
#include "ImageColorSpaceHelper.h"
#include "annotation/AnnotationContext.h"
#include "annotation/AnnotationStyleEditor.h"
#include "annotation/AnnotationSelectionController.h"
#include "annotation/ColorPickOverlay.h"
#include "annotations/AnnotationStyle.h"
#include "beautify/BeautifyBackgroundImage.h"
#include "history/AnnotationSerializer.h"
#include "history/HistoryReplayDocument.h"
#include "history/HistoryRecorder.h"
#include "platform/CursorConfinement.h"
#include "platform/WindowLevel.h"
#include "region/RegionPainter.h"
#include "region/RegionInputHandler.h"
#include "region/RegionToolbarHandler.h"
#include "region/RegionSettingsHelper.h"
#include "region/RegionExportManager.h"
#include "region/MagnifierOverlay.h"
#include "region/SmartFocus.h"
#include "region/CapturePerfRecorder.h"
#ifdef Q_OS_WIN
#include "platform/WindowElementProbe_win.h"
#endif
#include "region/StaticCaptureBackgroundWindow.h"
#include "region/CaptureChromeWindow.h"
#include "region/SelectionDimmingOverlay.h"
#include "region/SelectionDimensionLabel.h"
#include "region/SelectionPreviewOverlay.h"
#include "region/CaptureShortcutHintsOverlay.h"
#include "qml/QmlOverlayPanel.h"
#include "qml/RegionControlViewModel.h"
#include "annotations/AllAnnotations.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorStyleCatalog.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "colorwidgets/ColorPickerDialogCompat.h"

using snaptray::colorwidgets::ColorPickerDialogCompat;
#include "qml/QmlEmojiPickerPopup.h"
#include "OCRManager.h"
#include "detection/RecognitionSession.h"
#include "detection/TextLineGeometryCache.h"
#include "tools/handlers/MarkerToolHandler.h"
#include "QRCodeManager.h"
#include "PlatformFeatures.h"
#include "settings/AnnotationSettingsManager.h"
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

bool repeatedCaptureAction(const QKeyEvent* key)
{
    return key->isAutoRepeat()
        && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter
            || key->key() == Qt::Key_Escape || key->matches(QKeySequence::Copy)
            || key->matches(QKeySequence::Save));
}

// Quick OCR shows its entry hint only when no gesture starts within the delay.
constexpr int kQuickOCRHintDelayMs = 350;
constexpr int kQuickOCRHintDurationMs = 1600;
// The hint sits in the upper part of the screen, clear of a centered selection.
constexpr int kQuickOCRHintVerticalDivisor = 5;

// Platform clipboards may rewrite line endings on the way in or out.
bool sameTextIgnoringLineEndings(QString left, QString right)
{
    left.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    right.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    return left == right;
}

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
    , m_textEditor(nullptr)
    , m_colorPickerDialog(nullptr)
    , m_magnifierPanel(nullptr)
    , m_shortcutHintsOverlay(nullptr)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
#ifdef Q_OS_MACOS
    // Let our deactivation handler decide when to close. AppKit must not
    // independently hide the tool window while Qt still considers it visible.
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
#endif
    setAttribute(Qt::WA_DeleteOnClose);
#ifdef Q_OS_WIN
    setAttribute(Qt::WA_TranslucentBackground);
#else
    setAttribute(Qt::WA_OpaquePaintEvent);
#endif
    setMouseTracking(true);

    // Initialize selection state manager
    m_selectionManager = new SelectionStateManager(this);
    m_cursorConfinement = std::make_unique<SnapTray::CursorConfinement>();
    connect(m_selectionManager, &SelectionStateManager::geometryChangeBlocked,
            this, &RegionSelector::rejectFrozenChange);
    connect(m_selectionManager, &SelectionStateManager::selectionChanged,
        this, [this]() {
            if (!m_adjustingSelectionWithKeyboard && !m_selectionManager->isManipulating()) {
                setSelectionWindowMetadata({}, {});
            }
            if (m_markerTextCache) {
                m_markerTextCache->clear();
                static_cast<MarkerToolHandler*>(m_toolManager->handler(ToolId::Marker))->clearHover();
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
    connect(m_selectionManager, &SelectionStateManager::stateChanged, this, [this] {
        if (m_selectionManager->isSelecting() || m_selectionManager->isManipulating()) {
            m_selectionManager->setPointerConfined(m_cursorConfinement->confineTo(m_currentScreen.data()));
        } else {
            m_cursorConfinement->release();
        }
    });
    connect(m_selectionManager, &SelectionStateManager::stateChanged,
        this, [this](SelectionStateManager::State newState) {
            if (newState == SelectionStateManager::State::None && cutoutFrozen())
                setCutoutState(CutoutState::Off);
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
                  (m_inputHandler->hasPendingFocusClick() ||
                   (m_inputState.hasDetectedWindow && m_inputState.highlightedWindowRect.isValid())))) &&
                !m_quickPinMode && !m_quickOCRMode &&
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

            syncSelectionPreviewOverlay();
            // The first drag has no established selection to clear. The
            // chrome window can invalidate the old hover and new drag bounds.
            const bool startingDrag =
                m_lastSelectionState == SelectionStateManager::State::None &&
                newState == SelectionStateManager::State::Selecting;
            if (usesDetachedCaptureWindows() && m_captureChromeWindow && !startingDrag) {
                // Other state changes can affect the chrome even when the
                // selection rectangle is unchanged.
                m_captureChromeWindow->markDirtyRegion(QRegion(rect()));
            }
            syncCaptureChromeWindow();
            m_lastSelectionState = newState;

            auto& cm = CursorManager::instance();

            if (newState == SelectionStateManager::State::None ||
                newState == SelectionStateManager::State::Selecting) {
                cm.pushCursorForWidget(this, CursorContext::Selection,
                    CursorStyleCatalog::instance().regionSelectionCursor());
            }
            else if (newState == SelectionStateManager::State::Moving) {
                cm.pushCursorForWidget(this, CursorContext::Selection, Qt::ArrowCursor);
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
    m_toolManager->registerDefaultHandlers(CursorStyleCatalog::instance().regionSelectionCursor());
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

    // Initialize QML toolbar ViewModels
    m_toolbarViewModel = new RegionToolbarViewModel(this);
    connect(&RegionCaptureSettingsManager::instance(), &RegionCaptureSettingsManager::toolbarVisibilityChanged,
            this, &RegionSelector::refreshToolbarVisibility);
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

    connect(m_toolbarViewModel, &RegionToolbarViewModel::beautifyClicked,
            this, &RegionSelector::toggleBeautify);
    // Connect toolbar ViewModel signals
    connect(m_toolbarViewModel, &RegionToolbarViewModel::removeBackgroundClicked,
            this, &RegionSelector::toggleCutout);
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
    connect(m_toolbarViewModel, &ToolbarViewModelBase::liveTextRequested, this, [this] {
        if (m_isClosing || m_exportInProgress || cutoutBusy() || m_quickPinMode || m_quickOCRMode ||
            !isSelectionComplete() || m_textEditor->isEditing() || m_ocrInProgress ||
            m_qrCodeInProgress || hasBlockingTransientUiOpen()) return;
        finalizePolylineForToolbarInteraction();
        m_recognition->startLiveText(m_selectionManager->selectionRect());
    });
    connect(m_toolbarViewModel, &RegionToolbarViewModel::qrCodeClicked,
        this, [this]() { handleToolbarClick(ToolId::QRCode); });

    connect(m_toolbarViewModel, &RegionToolbarViewModel::sendToDeviceClicked,
        this, &RegionSelector::showSendToDeviceMenu);

    connect(m_toolbarViewModel, &RegionToolbarViewModel::delayedCaptureClicked,
        this, [this]() {
            if (canDelayCapture())
                m_settingsHelper->showCaptureDelayDropdown(QCursor::pos());
        });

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

    // Connect shape/stepBadge signals via sub-toolbar ViewModel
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
                syncCutoutTools();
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

    // Selection toast (shows OCR/QR results near selection)
    m_selectionToast = new SnapTray::QmlToast(this);
#ifdef Q_OS_WIN
    constexpr int kElementDwellMs = 25;
    m_elementTimer = new QTimer(this);
    m_elementTimer->setSingleShot(true);
    m_elementTimer->setInterval(kElementDwellMs);
    connect(m_elementTimer, &QTimer::timeout, this, &RegionSelector::probeElementAtCursor);
#endif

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

    m_focusTimer = new QTimer(this);
    m_focusTimer->setSingleShot(true);
    m_focusTimer->setInterval(SmartFocus::kDwellMs);
    connect(m_focusTimer, &QTimer::timeout, this, [this] {
        if (!m_focusAnchor || m_isClosing || !smartFocusEnabled() ||
            m_selectionManager->hasActiveSelection() || !shouldShowCursorCompanion()) return;
        resolveFocusLevels(m_inputState.currentPoint);
        syncMagnifierOverlay();
    });

    // Initialize magnifier panel component
    m_magnifierPanel = new MagnifierPanel(this);
    m_magnifierOverlay = std::make_unique<MagnifierOverlay>(m_magnifierPanel);
    connect(m_magnifierOverlay.get(), &MagnifierOverlay::companionRepaintRequested,
            this, &RegionSelector::syncMagnifierOverlay);
    connect(m_magnifierOverlay.get(), &MagnifierOverlay::firstFramePainted, this, [this] {
        // Retire the host copy even if the cursor stops after crossing screens.
        if (m_magnifierOverlay->hasPaintedSinceShow() && m_hostFallbackCursorCompanionRect.isValid()) {
            update(hostFallbackCursorCompanionRegion());
        }
    }, Qt::QueuedConnection);
#ifdef Q_OS_WIN
    m_staticCaptureBackgroundWindow = std::make_unique<StaticCaptureBackgroundWindow>();
    // Keep input on the selector, but present the frozen frame and its
    // decorations together. A native chrome window needs a second full-screen
    // layered backing store and a separate submission on every reveal.
    m_captureChromeWindow = std::make_unique<CaptureChromeWindow>(m_staticCaptureBackgroundWindow.get());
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
    m_regionControlViewModel->restoreRadius(m_cornerRadius);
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

    // Initialize painting component
    m_painter = new RegionPainter(this);
    m_painter->setSelectionManager(m_selectionManager);
    m_painter->setAnnotationLayer(m_annotationLayer);
    m_multiSelection = std::make_unique<AnnotationSelectionController>(m_annotationLayer);
    m_painter->setMultiSelectionController(m_multiSelection.get());
    m_painter->setToolManager(m_toolManager);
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


    // Initialize export manager component
    m_exportManager = new RegionExportManager(this);
    m_recognition = new RecognitionSession(this, [this] {
        const auto native = CoordinateHelper::toPhysicalCoveringRect(
            m_selectionManager->selectionRect(), m_devicePixelRatio);
        return RecognitionSession::Key{m_backgroundPixmap.cacheKey(), m_annotationLayer->revision(),
            native, OCRSettingsManager::instance().languages(), effectiveCornerRadius()};
    }, [this] {
        if (m_annotationLayer->isEmpty() && !effectiveCornerRadius())
            return capturePlainSelectionPixmap();
        return m_exportManager->getSelectedRegion(m_selectionManager->selectionRect(), effectiveCornerRadius());
    }, [this](const QPixmap& image, const OCRCallback& done) {
        recordQuickOCRStage("QuickOCR.recognitionStarted");
        if (m_ocrRunnerOverride) {
            m_ocrRunnerOverride(image, done);
        } else if (auto* manager = ensureOCRManager()) {
            manager->setRecognitionLanguages(OCRSettingsManager::instance().languages());
            manager->recognizeText(image, done);
        } else {
            OCRResult error;
            error.error = tr("OCR is unavailable");
            done(error);
        }
    }, [this](const QPixmap& image, const QRDecodeCallback& done) {
        ensureQRCodeManager()->decode(image, done);
    });
    m_recognition->attach(m_toolbarViewModel, [this] {
        return isVisible() && !m_isClosing && !m_quickPinMode && !m_quickOCRMode &&
            !m_exportInProgress && !m_inputState.isDrawing && m_selectionManager->isComplete() &&
            m_qmlToolbar->isVisible() && !m_textEditor->isEditing();
    });
    connect(m_recognition, &RecognitionSession::invalidated, this, [this] {
        if (!m_ocrInProgress && !m_qrCodeInProgress) return;
        m_ocrInProgress = m_qrCodeInProgress = false;
        if (m_loadingSpinner && !m_exportInProgress) m_loadingSpinner->stop();
        update();
    });
    auto changed = [this] {
        if (m_quickOCRMode || m_quickPinMode) return;
        m_recognition->invalidate();
        if (m_selectionManager->isComplete()) m_recognition->schedule();
    };
    connect(m_annotationLayer, &AnnotationLayer::changed, this, changed);
    connect(m_selectionManager, &SelectionStateManager::selectionChanged, this, changed);
    connect(m_selectionManager, &SelectionStateManager::stateChanged, this, changed);
    m_exportManager->setAnnotationLayer(m_annotationLayer);
    connect(m_exportManager, &RegionExportManager::saveCompleted,
        this, [this](const QPixmap& pixmap, const QImage& image, const QString& filePath) {
            m_exportInProgress = false;
            if (m_loadingSpinner && !(m_ocrInProgress || m_qrCodeInProgress)) {
                m_loadingSpinner->stop();
            }
            recordCaptureSession(image);
            emit saveCompleted(pixmap, filePath);
            close();
        });
    connect(m_exportManager, &RegionExportManager::saveFailed,
        this, [this](const QString& filePath, const QString& error) {
            m_exportInProgress = false;
            if (m_loadingSpinner && !(m_ocrInProgress || m_qrCodeInProgress)) {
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
            if (smartFocusEnabled() && focusContains(localPos)) return;
            if (m_traceProbe) {
                m_traceProbe->windowDetectionRequests.append(localPos);
            }
            updateWindowDetection(localPos);
        });
    connect(m_inputHandler, &RegionInputHandler::selectionFinished,
        this, [this]() {
            if (!m_quickOCRMode && m_detectedWindow
                && m_inputState.hasDetectedWindow
                && m_selectionManager->selectionRect()
                    == m_inputState.highlightedWindowRect.intersected(rect())) {
                DetectedElement selectedWindow = *m_detectedWindow;
                WindowDetector::populateWindowMetadata(selectedWindow);
                setSelectionWindowMetadata(selectedWindow.windowTitle, selectedWindow.ownerApp);
            }
            m_selectionManager->finishSelection();
            CursorManager::instance().popCursorForWidget(this, CursorContext::Selection);
            if (m_quickOCRMode) {
                performOCR();
            } else if (m_quickPinMode) {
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
            m_selectionManager->setFromDetectedWindow(rect());
            CursorManager::instance().popCursorForWidget(this, CursorContext::Selection);
            // RegionInputHandler also emits selectionFinished for this click.
            if (m_quickOCRMode) return;
            if (m_quickPinMode) {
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
    // Let the popup finish closing before tearing down its parent selector.
    connect(m_settingsHelper, &RegionSettingsHelper::captureDelaySelected,
        this, [this](int seconds) {
            if (canDelayCapture())
                emit delayedCaptureRequested(seconds, m_currentScreen, m_selectionManager->selectionRect());
        }, Qt::QueuedConnection);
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
    if (m_awaitingFrame) {
        return; // No screen yet. The caller checks its target after the copy.
    }
    if (m_isClosing) {
        return;
    }
    // Check if our current screen was removed
    if (m_currentScreen == screen || m_currentScreen.isNull()) {
        // closeEvent() refuses to close during an export, so cancel afterwards.
        if (m_exportInProgress) {
            m_cancelAfterExport = true;
            return;
        }
        qWarning() << "RegionSelector: Current screen disconnected, closing gracefully";
        emit selectionCancelled();
        close();
    }
}

void RegionSelector::onScreenGeometryChanged()
{
    if (m_isClosing) {
        return;
    }
    // The image being saved or copied is already frozen, so let that finish.
    if (hasPendingExport()) {
        m_cancelAfterExport = true;
        return;
    }
    qWarning() << "RegionSelector: Screen geometry changed, cancelling the capture";
    emit selectionCancelled();
    close();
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
        this, colorPickSource(), [this](const QColor& color) { applyPickedColor(color); },
        /*embedInHost=*/true);
    if (!m_colorPickOverlay) {
        return;
    }
    hideDetachedFloatingUi();
    connect(m_colorPickOverlay, &QObject::destroyed, this, [this] {
        if (!m_isClosing && isVisible()) {
            requestCaptureSceneUpdate();
        }
    });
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
    m_recognition->invalidate();
    m_recognition->schedule();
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
    const bool available = !m_isClosing && m_markerTextSnapSupported &&
        m_selectionManager->isComplete();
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

    // The frozen image and the selection only fit the geometry they started with.
    disconnect(m_screenGeometryConnection);
    m_screenGeometryConnection = connect(m_currentScreen, &QScreen::geometryChanged,
        this, &RegionSelector::onScreenGeometryChanged);

    QRect screenGeom = m_currentScreen->geometry();
    applyCanvasGeometry(screenGeom.size());

    if (m_exportManager) {
        const int monitorIndex = QGuiApplication::screens().indexOf(m_currentScreen.data());
        m_exportManager->setMonitorIdentifier(
            monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown"));
        m_exportManager->setSourceScreen(m_currentScreen.data());
    }
}

void RegionSelector::applyCanvasGeometry(const QSize& logicalSize, const QPoint& canvasOffset)
{
    if (!logicalSize.isValid() || logicalSize.isEmpty()) {
        return;
    }

    m_canvasOffset = canvasOffset;
    if (m_currentScreen) {
        setGeometry(QRect(localToGlobal(QPoint()), logicalSize));
    }
    setFixedSize(logicalSize);

    const QRect canvasRect(QPoint(0, 0), logicalSize);
    m_selectionManager->setBounds(canvasRect);
    m_toolManager->setTextEditingBounds(canvasRect);

    m_inputState.currentPoint.setX(qBound(0, m_inputState.currentPoint.x(), qMax(0, logicalSize.width() - 1)));
    m_inputState.currentPoint.setY(qBound(0, m_inputState.currentPoint.y(), qMax(0, logicalSize.height() - 1)));
}

void RegionSelector::applyCaptureContext(const SelectorCaptureContext& context)
{
    if (cutoutFrozen()) setCutoutState(CutoutState::Off);
    const qreal normalizedDpr = context.devicePixelRatio > 0.0 ? context.devicePixelRatio : 1.0;
    if (m_markerTextCache) {
        m_markerTextCache->clear();
        static_cast<MarkerToolHandler*>(m_toolManager->handler(ToolId::Marker))->clearHover();
    }
    if (m_recognition) m_recognition->invalidate();
    m_backgroundPixmap = context.backgroundPixmap;
    m_inputHandler->setBoundarySnapSource(m_backgroundPixmap.toImage(), normalizedDpr);
    resetFocusLevels();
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
    const bool shouldPreWarmMagnifier = preWarmCache && m_magnifierEnabled;
    if (shouldPreWarmMagnifier && !backgroundPixmap.isNull()) {
        m_magnifierPanel->preWarmCache(cursorPos, backgroundPixmap);
    }
}

void RegionSelector::prepareHiddenWindows(QScreen* screen, bool includeToolbar,
                                          const std::function<bool()>& keepGoing)
{
    m_awaitingFrame = true;
    if (!screen || !usesDetachedCaptureWindows()) {
        return;
    }
    // Place the host first: the toolbar goes by it to find the target screen.
    const QRect geometry = screen->geometry();
    setGeometry(geometry);
    // The desktop copy holds up the first native window for most of its
    // duration, but not QML, so load the toolbar before creating windows.
    if (includeToolbar && keepGoing()) {
        m_qmlToolbar->prewarm();
    }
    // In the order they appear. winId() creates a hidden window in place.
    for (QWidget* window : std::initializer_list<QWidget*>{
             this, m_staticCaptureBackgroundWindow.get()}) {
        if (!keepGoing()) {
            return;
        }
        window->setGeometry(geometry);
        window->winId();
    }
}

void RegionSelector::initializeForScreen(QScreen* screen, const QPixmap& preCapture)
{
    m_awaitingFrame = false;
    if (snaptray::region::CapturePerfRecorder::enabled()) {
        m_firstPaintTimer.start();
    }
    resetHistoryForNewCapture();
    resetInitialRevealState();
    clearPreservedSelection();
    hideSelectionPreviewOverlays();
    hideSelectionFloatingUi(false);
    m_shortcutHintsVisible = false;
    m_shortcutHintsTemporarilyHiddenByHover = false;
    hideRegionControlPanel();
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
        SnapTray::QmlToast::keepScreenToastOutOfCapture();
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

    m_shortcutHintsVisible = !m_quickPinMode && !m_quickOCRMode &&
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
    resetHistoryForNewCapture();
    resetInitialRevealState();
    clearPreservedSelection();
    hideSelectionPreviewOverlays();
    hideSelectionFloatingUi(false);
    m_shortcutHintsVisible = false;
    m_shortcutHintsTemporarilyHiddenByHover = false;
    hideRegionControlPanel();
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
        SnapTray::QmlToast::keepScreenToastOutOfCapture();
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

static QList<SnapTray::HistoryEntry> editableHistoryCandidates()
{
    auto entries = SnapTray::HistoryStore::loadEntries();
    // Damaged documents still participate in the existing skip diagnostics.
    entries.removeIf([](const auto& entry) { return entry.resultOnly; });
    return entries;
}

bool RegionSelector::beginHistoryReplay(const QString& entryId)
{
    if (rejectFrozenChange()) return false;
    const auto entries = editableHistoryCandidates();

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
    if (cutoutFrozen()) return false;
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
        m_inputState.isDrawing) {
        return false;
    }
    return true;
}

void RegionSelector::navigateHistoryReplay(int direction)
{
    if (rejectFrozenChange()) return;
    if (direction == 0 || !canNavigateHistoryReplay()) {
        return;
    }

    if (m_historyReplayEntries.isEmpty()) {
        m_historyReplayEntries = editableHistoryCandidates();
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
                showSelectionError(
                    tr("Skipped %n history item(s) that can't be reopened", nullptr, skipped));
            }
            return;
        }
        ++skipped;
    }

    if (targetIndex < 0) {
        restoreLiveReplaySlot();
        if (skipped > 0) {
            showSelectionError(
                tr("Skipped %n history item(s) that can't be reopened", nullptr, skipped));
        }
        return;
    }

    // Nothing older opens. What is on screen stays exactly as it was.
    const SnapTray::HistoryEntry& next = m_historyReplayEntries.at(m_historyReplayIndex + step);
    showSelectionError(
        skipped == 1 && next.isFromNewerVersion()
            ? tr("This history item was saved by a newer version of SnapTray")
            : tr("Older history items are missing data or damaged and can't be reopened"));
}

void RegionSelector::showSelectionError(const QString& message)
{
    if (m_traceProbe) m_traceProbe->selectionErrors.append(message);
    if (m_selectionToast) {
        m_selectionToast->showNearRect(
            SnapTray::QmlToast::Level::Error, message, m_selectionManager->selectionRect());
    }
}

void RegionSelector::snapshotLiveReplaySlot()
{
    m_historyLiveSlot.valid = true;
    m_historyLiveSlot.canvasLogicalSize = size();
    m_historyLiveSlot.canvasOffset = m_canvasOffset;
    m_historyLiveSlot.backgroundPixmap = m_backgroundPixmap;
    m_historyLiveSlot.devicePixelRatio = m_devicePixelRatio;
    m_historyLiveSlot.selectionRect = m_selectionManager->selectionRect();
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
    applyCanvasGeometry(m_historyLiveSlot.canvasLogicalSize, m_historyLiveSlot.canvasOffset);

    applyCaptureContext(
        {m_historyLiveSlot.backgroundPixmap, m_historyLiveSlot.devicePixelRatio, m_currentScreen});
    refreshMagnifierContext(m_inputState.currentPoint);

    m_cornerRadius = m_historyLiveSlot.cornerRadius;
    m_regionControlViewModel->restoreRadius(m_cornerRadius);
    m_painter->setCornerRadius(m_cornerRadius);

    if (m_historyLiveSlot.selectionRect.isValid()) {
        m_selectionManager->setFromDetectedWindow(m_historyLiveSlot.selectionRect);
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
    syncCutoutTools();
    disableBeautify();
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

void RegionSelector::resetHistoryForNewCapture()
{
    if (m_historyReplayActive && m_historyLiveSlot.valid) {
        m_cornerRadius = m_historyLiveSlot.cornerRadius;
        m_regionControlViewModel->restoreRadius(m_cornerRadius);
        m_painter->setCornerRadius(m_cornerRadius);
    }
    setSelectionWindowMetadata({}, {});
    m_historyReplayEntries.clear();
    m_historyLiveSlot = {};
    m_historyReplayIndex = -1;
    m_historyReplayActive = false;
    syncCutoutTools();
    disableBeautify();
    m_historyReplayBeautify.reset();
    m_lastScreenshotOrigin = {};
}

void RegionSelector::setHistoryReplayIndex(int index)
{
    m_historyReplayIndex = index;
    m_historyReplayActive = true;
    syncCutoutTools();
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
    disableBeautify();
    m_historyReplayBeautify.reset();
    clearHistoryReplaySelectionState();
    applyCanvasGeometry(document.canvasLogicalSize, document.canvasOffset);

    applyCaptureContext(
        {document.canvas, document.devicePixelRatio, m_currentScreen, document.sourcePixmap});
    refreshMagnifierContext(m_inputState.currentPoint);

    m_cornerRadius = entry.captureRegions.isEmpty() ? entry.cornerRadius : 0;
    m_regionControlViewModel->restoreRadius(m_cornerRadius);
    m_painter->setCornerRadius(m_cornerRadius);

    m_selectionManager->setFromDetectedWindow(document.selectionRect);

    m_annotationLayer->replaceItems(std::move(document.annotations));

    setSelectionWindowMetadata(entry.windowTitle, entry.ownerApp);
    if (entry.captureRegions.isEmpty()) {
        m_historyReplayBeautify = entry.beautify;
    }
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
    m_inputState.highlightedWindowRect = QRect();
    m_inputState.hasDetectedWindow = false;
    m_detectedWindow.reset();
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
    rememberLastCaptureRegion(localToGlobal(m_selectionManager->selectionRect()), m_currentScreen);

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
        if (submission.resultImage.isNull() || (!submission.snapshot.resultOnly && submission.snapshot.backgroundPixmap.isNull())) {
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
    rememberLastCaptureRegion(localToGlobal(m_selectionManager->selectionRect()), m_currentScreen);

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

    const QRect selectionRect = m_selectionManager->selectionRect();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return std::nullopt;
    }

    HistoryCaptureSnapshot snapshot;
    snapshot.origin.id = SnapTray::HistoryStore::newEntryId(createdAt);
    snapshot.resultOnly = m_cutoutState == CutoutState::Ready;
    if (!snapshot.resultOnly) {
        snapshot.backgroundPixmap = m_backgroundPixmap;
        snapshot.annotationsJson = SnapTray::serializeAnnotationLayer(*m_annotationLayer);
    }
    snapshot.selectionRect = selectionRect;
    snapshot.devicePixelRatio = m_devicePixelRatio;
    snapshot.canvasLogicalSize = size();
    snapshot.canvasOffset = m_canvasOffset;
    snapshot.cornerRadius = m_cornerRadius;
    snapshot.maxEntries = PinWindowSettingsManager::instance().loadMaxCacheFiles();
    snapshot.createdAt = createdAt;
    snapshot.origin.windowTitle = m_selectionWindowTitle;
    snapshot.origin.ownerApp = m_selectionOwnerApp;
    snapshot.origin.globalRect = localToGlobal(selectionRect);
    snapshot.frameApplied = bool(m_inlineLook);
    snapshot.origin.beautify = m_inlineLook ? activeAppearance() : m_historyReplayBeautify;
    return snapshot;
}

void RegionSelector::submitPendingHistorySubmission(PendingHistorySubmission submission)
{
    m_lastScreenshotOrigin = submission.snapshot.origin;
    QTimer::singleShot(0, qApp, [submission = std::move(submission)]() mutable {
        if (submission.resultImage.isNull() ||
            (!submission.snapshot.resultOnly && submission.snapshot.backgroundPixmap.isNull()) ||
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
    request.resultOnly = submission.snapshot.resultOnly;
    request.canvasImage = submission.snapshot.backgroundPixmap.toImage();
    request.resultImage = submission.resultImage;
    request.selectionRect = submission.snapshot.selectionRect;
    request.annotationsJson = submission.snapshot.annotationsJson;
    if (submission.snapshot.frameApplied && !submission.snapshot.resultOnly)
        request.beautify = submission.snapshot.origin.beautify;
    request.devicePixelRatio = submission.snapshot.devicePixelRatio;
    request.canvasLogicalSize = submission.snapshot.canvasLogicalSize;
    request.canvasOffset = submission.snapshot.canvasOffset;
    request.cornerRadius = submission.snapshot.cornerRadius;
    request.maxEntries = submission.snapshot.maxEntries;
    request.createdAt = submission.snapshot.createdAt;
    request.windowTitle = submission.snapshot.origin.windowTitle;
    request.ownerApp = submission.snapshot.origin.ownerApp;
    return request;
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

void RegionSelector::setQuickOCRMode()
{
    m_quickOCRMode = true;
    hideShortcutHints();
    if (snaptray::region::CapturePerfRecorder::enabled()) m_quickOCRTimer.start();
}

bool RegionSelector::quickOCRHintSuppressed() const
{
    return m_isClosing || m_selectionManager->hasActiveSelection()
        || m_inputHandler->hasPendingWindowClick()
        || QGuiApplication::mouseButtons() != Qt::NoButton;
}

QString RegionSelector::quickOCRHintText() const
{
    return OCRSettingsManager::instance().behavior() == OCRBehavior::ShowEditor
        ? tr("Select text to edit · Esc to cancel")
        : tr("Select text to copy · Esc to cancel");
}

void RegionSelector::recordQuickOCRStage(const char* stage) const
{
    if (m_quickOCRTimer.isValid()) {
        snaptray::region::CapturePerfRecorder::recordValue(stage,
            QStringLiteral("elapsedMs=%1").arg(m_quickOCRTimer.nsecsElapsed() / 1'000'000.0, 0, 'f', 3));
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
        m_cursorCompanionStyle == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    if (m_shortcutHintsOverlay) {
        m_shortcutHintsOverlay->setMagnifierEnabled(m_magnifierEnabled);
        m_shortcutHintsOverlay->setSmartFocusEnabled(smartFocusEnabled());
    }
}

bool RegionSelector::rejectFrozenChange()
{
    if (!cutoutFrozen()) return false;
    showSelectionError(tr("Turn off Remove Background first."));
    return true;
}

void RegionSelector::syncCutoutTools()
{
    m_toolbarViewModel->setCutoutState(cutoutFrozen(), cutoutBusy(), !m_historyReplayActive);
    m_toolbarViewModel->setCanDelayCapture(canDelayCapture());
    m_toolbarViewModel->setCanUndo(!cutoutBusy() && m_annotationLayer->canUndo());
    m_toolbarViewModel->setCanRedo(!cutoutBusy() && m_annotationLayer->canRedo());
}

void RegionSelector::setCutoutState(CutoutState state)
{
    m_cutoutState = state;
    if (!cutoutFrozen()) {
        ++m_cutoutGeneration;
        if (m_cutoutRunner) m_cutoutRunner->cancel();
        m_cutout = {};
    }
    m_selectionManager->setGeometryLocked(cutoutFrozen());
    m_annotationLayer->setMosaicRestoreBlocked(cutoutFrozen());
    m_painter->setCutoutPreview(m_cutout.foreground,
        QPointF(m_cutout.pixels.topLeft()) / m_devicePixelRatio);
    if (cutoutBusy()) ensureLoadingSpinner()->start();
    else if (m_loadingSpinner && !m_ocrInProgress && !m_qrCodeInProgress && !m_exportInProgress)
        m_loadingSpinner->stop();
    syncCutoutTools();
    requestCaptureSceneUpdate();
}

bool RegionSelector::cancelCutout()
{
    if (!cutoutBusy()) return false;
    setCutoutState(CutoutState::Off);
    return true;
}

void RegionSelector::toggleCutout()
{
    if (m_isClosing || m_exportInProgress || m_saveDialogOpen) return;
    if (cutoutFrozen()) {
        setCutoutState(CutoutState::Off);
        return;
    }
    if (!isSelectionComplete() || m_historyReplayActive || m_quickPinMode || m_quickOCRMode) return;
    if (m_inputState.isDrawing || m_toolManager->isDrawing() || m_textEditor->isEditing()
        || m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive()) {
        showSelectionError(tr("Finish editing before removing the background."));
        return;
    }
    if (m_ocrInProgress || m_qrCodeInProgress) {
        showSelectionError(tr("Wait for recognition to finish before removing the background."));
        return;
    }
    if (m_annotationLayer->hasMosaic()) {
        showSelectionError(tr("Remove mosaic annotations before removing the background."));
        return;
    }
    namespace Cutout = SnapTray::ForegroundCutout;
    const QRect pixels = CoordinateHelper::selectionPixels(m_selectionManager->selectionRect(),
                                                           m_devicePixelRatio, m_backgroundPixmap.size());
    if (const auto* error = Cutout::statusText(Cutout::validateSize(pixels.size()))) {
        showSelectionError(QCoreApplication::translate("PinWindow", error));
        return;
    }
    if (m_inputState.currentTool == ToolId::Mosaic) handleToolbarClick(ToolId::Selection);
    if (m_emojiPickerPopup) m_emojiPickerPopup->hide();
    if (!m_cutoutRunner) {
        m_cutoutRunner = std::make_unique<SnapTray::ForegroundCutoutRunner>(m_cutoutProvider);
    }
    const auto generation = ++m_cutoutGeneration;
    const auto sourceKey = m_backgroundPixmap.cacheKey();
    const QImage source = m_backgroundPixmap.copy(pixels).toImage();
    const bool started = m_cutoutRunner->start(source,
        [this, generation, sourceKey, pixels](const Cutout::Result& result) {
            if (generation != m_cutoutGeneration || !cutoutBusy() || m_isClosing) return;
            const auto fail = [this](Cutout::Status status) {
                setCutoutState(CutoutState::Off);
                if (const auto* text = Cutout::statusText(status))
                    showSelectionError(QCoreApplication::translate("PinWindow", text));
            };
            if (result.status != Cutout::Status::Success) {
                if (result.status == Cutout::Status::Failed)
                    qWarning() << "RegionSelector: foreground segmentation or masking failed for" << pixels.size();
                return fail(result.status);
            }
            const auto discardStale = [this] {
                setCutoutState(CutoutState::Off);
                showSelectionError(QCoreApplication::translate(
                    "PinWindow", "The image changed, so its background was not removed"));
            };
            if (m_backgroundPixmap.cacheKey() != sourceKey) {
                qWarning() << "RegionSelector: cutout source changed" << sourceKey << "to" << m_backgroundPixmap.cacheKey();
                return discardStale();
            }
            const auto currentPixels = CoordinateHelper::selectionPixels(
                m_selectionManager->selectionRect(), m_devicePixelRatio, m_backgroundPixmap.size());
            if (currentPixels != pixels) {
                qWarning() << "RegionSelector: cutout crop changed" << pixels << "to" << currentPixels;
                return discardStale();
            }
            // The runner already applied the validated mask on its worker.
            auto foreground = QPixmap::fromImage(result.image, Qt::NoOpaqueDetection);
            if (foreground.isNull()) {
                qWarning() << "RegionSelector: cannot create cutout pixmap" << result.image.size() << result.image.format();
                return fail(Cutout::Status::Failed);
            }
            foreground.setDevicePixelRatio(m_devicePixelRatio);
            m_cutout = {sourceKey, pixels, result.mask, foreground};
            setCutoutState(CutoutState::Ready);
        });
    if (started) setCutoutState(CutoutState::Computing);
}

std::optional<BeautifySettings> RegionSelector::activeAppearance() const
{
    if (!m_inlineLook || !m_inlineLook->imageReady()) return std::nullopt;
    return m_inlineLook->draftSettings();
}

void RegionSelector::disableBeautify()
{
    if (!m_inlineLook) return;
    m_showQuickLook = false;
    m_toolbarViewModel->setBeautifyActive(false);
    m_toolOptionsViewModel->bindBeautify(nullptr);
    m_inlineLook.reset();
    syncRegionSubToolbar(true);
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    update();
}

void RegionSelector::toggleBeautify()
{
    if (m_exportInProgress || m_isClosing || cutoutBusy() || !isSelectionComplete()
        || m_toolManager->isDrawing() || m_annotationLayer->isAnyGestureActive()) return;
    if (m_showQuickLook) {
        disableBeautify();
        return;
    }
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();
    if (!m_inlineLook) {
        m_inlineLook = std::make_unique<SnapTray::InlineBeautify>(this);
        if (m_historyReplayBeautify) m_inlineLook->setSettings(*m_historyReplayBeautify);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::customizeRequested,
                this, &RegionSelector::openBeautifyEditor, Qt::QueuedConnection);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::disableRequested,
                this, &RegionSelector::disableBeautify, Qt::QueuedConnection);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::settingsStateChanged,
                this, [this] { update(); });
        m_toolOptionsViewModel->bindBeautify(m_inlineLook.get());
        m_toolbarViewModel->setBeautifyActive(true);
        syncStaticCaptureBackgroundWindow();
        syncCaptureChromeWindow();
    }
    m_showQuickLook = true;
    syncRegionSubToolbar(true);
    update();
}

void RegionSelector::returnFromBeautify()
{
    if (m_isClosing || !isVisible()) return;
    activateWindow();
    setFocus();
    syncCompletedSelectionFloatingUi();
    update();
}

void RegionSelector::openBeautifyEditor()
{
    if (!m_inlineLook || m_exportInProgress || m_isClosing || !isSelectionComplete()) return;
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();
    const auto raw = prepareSelectionExport(false);
    if (!raw.isValid()) return;
    if (!m_beautifyEditor) {
        using Panel = SnapTray::QmlBeautifyPanel;
        m_beautifyEditor = std::make_unique<Panel>(this);
        auto* panel = m_beautifyEditor.get();
        connect(panel, &Panel::closeRequested, this, &RegionSelector::returnFromBeautify);
        connect(panel, &Panel::applied, this, [this](const BeautifySettings&, int tool) {
            if (!m_inlineLook || m_isClosing) return;
            m_beautifyEditor->transferTo(*m_inlineLook);
            returnFromBeautify();
            if (tool == -2) finishSelection();
            else if (tool >= 0) m_toolbarViewModel->handleButtonClicked(tool);
        });
        const auto output = [this](bool copy) {
            if (!m_inlineLook || m_isClosing || m_exportInProgress) return;
            m_beautifyEditor->transferTo(*m_inlineLook);
            returnFromBeautify();
            if (copy) copyToClipboard();
            else saveToFile();
        };
        connect(panel, &Panel::copyRequested, this, [output] { output(true); });
        connect(panel, &Panel::saveRequested, this, [output] { output(false); });
    }
    m_beautifyEditor->configureStudio(m_toolbarViewModel, windowHandle(), true);
    m_beautifyEditor->setSourcePixmap(raw.pixmap);
    m_beautifyEditor->setSettings(m_inlineLook->draftSettings());
    hideDetachedFloatingUi();
    m_beautifyEditor->showNear(frameGeometry());
    update();
}

RegionExportManager::PreparedExport RegionSelector::prepareSelectionExport(bool styled)
{
    // Callers have already committed text and click-built arrow polylines.
    // A drag still belongs to the tool until mouse release commits its pixels.
    if (cutoutBusy() || m_toolManager->isDrawing() || m_annotationLayer->isHistoryLocked()
        || m_annotationLayer->isAnyGestureActive()) return {};
    const auto* cutout = cutoutFrozen() ? &m_cutout : nullptr;
    auto prepared = m_exportManager->prepareExport(m_selectionManager->selectionRect(),
                                                  effectiveCornerRadius(), cutout);
    if (styled && m_inlineLook && prepared.isValid()) {
        const auto look = activeAppearance();
        if (!look) {
            showSelectionError(m_inlineLook->imageStatus());
            return {};
        }
        prepared.pixmap = BeautifyRenderer::applyToPixmap(prepared.pixmap, *look);
        prepared.image = normalizeImageForExport(prepared.pixmap.toImage(), m_currentScreen);
    }
    if (!prepared.isValid()) {
        showSelectionError(cutout ? tr("Cannot apply the mask. Turn off Remove Background and try again.")
                                      : tr("Failed to process selected region"));
    }
    return prepared;
}

bool RegionSelector::canDelayCapture() const
{
    if (cutoutFrozen()) return false;
    // Replacing the frame must never discard edits or a scripted result.
    return isVisible() && !m_isClosing && isSelectionComplete() && m_currentScreen
        && m_postCaptureActionsEnabled && !m_historyReplayActive && !m_quickPinMode && !m_quickOCRMode
        && !m_exportInProgress && !m_ocrInProgress && !m_qrCodeInProgress
        && !m_textEditor->isEditing() && m_annotationLayer->isEmpty()
        && !m_annotationLayer->canUndo() && !m_annotationLayer->canRedo();
}

bool RegionSelector::isSelectionComplete() const
{
    return m_selectionManager && m_selectionManager->isComplete();
}

void RegionSelector::setCaptureTimeline(const snaptray::region::CaptureTimeline& timeline)
{
    m_captureTimeline = timeline;
    if (m_staticCaptureBackgroundWindow) {
        m_staticCaptureBackgroundWindow->setCaptureTimeline(timeline);
    }
}

void RegionSelector::setWindowDetector(WindowDetector* detector)
{
    m_windowDetector = detector;
}

#ifdef Q_OS_MACOS
bool RegionSelector::restoreCaptureWindow()
{
    if (!isVisible() || m_isClosing || m_awaitingFrame || hasPendingExport() ||
        hasBlockingTransientUiOpen()) {
        return false;
    }
    restoreNativeToolWindow(this);
    return true;
}
#endif

void RegionSelector::returnToCapture(QScreen* target)
{
    // A dialog or a running export still has the user, even if the screen changes.
    const bool blocked = hasPendingExport() || hasBlockingTransientUiOpen();
    bool returned = false;
    if (screen() != target) {
        returned = switchToScreen(target, true);
    }
#ifdef Q_OS_MACOS
    else {
        returned = restoreCaptureWindow();
    }
#endif
    if (returned && !blocked) {
        emit captureResumed();
    }
}

bool RegionSelector::switchToScreen(QScreen* screen, bool preserveCompletedSelection)
{
    if (rejectFrozenChange() || hasActiveAnnotationInteraction() || m_inputHandler->hasPendingWindowClick())
        return false;
    if (m_selectionManager->isSelecting() ||
        m_selectionManager->isResizing() ||
        m_selectionManager->isMoving() ||
        m_inputState.isDrawing) {
        return false;
    }
    if (m_exportInProgress || m_isClosing || (m_quickOCRMode && m_selectionManager->isComplete())) {
        return false;
    }

    QScreen* targetScreen = screen ? screen : QGuiApplication::primaryScreen();
    if (!targetScreen || m_currentScreen == targetScreen) return false;

    SnapTray::QmlToast::keepScreenToastOutOfCapture();
    return applyScreenSwitch(targetScreen, targetScreen->grabWindow(0), preserveCompletedSelection);
}

bool RegionSelector::applyScreenSwitch(QScreen* targetScreen, const QPixmap& newBackground,
                                       bool preserveCompletedSelection)
{
    // Keep the current preview, recognition and editable selection intact
    // until both the new capture and the requested fallback are available.
    if (newBackground.isNull()) {
        qWarning() << "RegionSelector: Failed to capture target screen";
        return false;
    }
    finishPendingTextEdit();
    if (preserveCompletedSelection && m_selectionManager->isComplete()
        && !preserveCompletedSelectionSnapshot()) {
        return false;
    }
    resetInitialRevealState();
    hideSelectionPreviewOverlays();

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
        return false;
    }

    setGeometry(targetGeometry);

    resetHistoryForNewCapture();
    applyCaptureContext({newBackground, m_devicePixelRatio, m_currentScreen});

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
    return true;
}

void RegionSelector::handleCursorScreenSwitch()
{
    if (m_isClosing || !isVisible() || !isScreenValid() || m_historyReplayActive || cutoutFrozen()) {
        return;
    }
    if (hasBlockingTransientUiOpen()) {
        return;
    }
    if (m_textEditor->isEditing() ||
        (m_textAnnotationEditor && m_textAnnotationEditor->isEditing())) {
        return;
    }

    QScreen* cursorScreen = QGuiApplication::screenAt(QCursor::pos());
    if (!cursorScreen) {
        cursorScreen = QGuiApplication::primaryScreen();
    }
    if (m_waitForCursorOnCaptureScreen) {
        if (cursorScreen != m_currentScreen) return;
        m_waitForCursorOnCaptureScreen = false;
    }
    if (!cursorScreen || m_currentScreen == cursorScreen) {
        return;
    }

    const bool preserveSingleSelection =
        m_selectionManager->isComplete();
    switchToScreen(cursorScreen, preserveSingleSelection);
}

bool RegionSelector::preserveCompletedSelectionSnapshot()
{
    if (cutoutFrozen()) return false;
    if (!m_selectionManager->isComplete()) {
        return false;
    }

    const QRect selectionRect = m_selectionManager->selectionRect();
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return false;
    }

    const QPixmap selectedRegion = m_exportManager->getSelectedRegion(
        selectionRect, effectiveCornerRadius());
    if (selectedRegion.isNull()) {
        return false;
    }
    auto historySnapshot = makeHistoryCaptureSnapshot();
    if (!historySnapshot) {
        return false;
    }

    m_preservedGlobalSelectionRect = QRect(
        localToGlobal(selectionRect.topLeft()),
        selectionRect.size());
    m_preservedSelectionPixmap = selectedRegion;
    m_preservedHistorySnapshot = std::move(historySnapshot);
    m_hasPreservedSelection = m_preservedGlobalSelectionRect.isValid() &&
                              !m_preservedGlobalSelectionRect.isEmpty();
    return m_hasPreservedSelection;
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
    if (cutoutBusy()) return;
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

#ifdef Q_OS_WIN
    maybeStartInitialRevealWait();
#else
    if (m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly) ||
        m_windowDetector->isRefreshComplete()) {
        refreshWindowDetectionAtCursor(WindowDetector::QueryMode::TopLevelOnly);
    } else {
        connect(m_windowDetector, &WindowDetector::windowListReady,
                this, [this]() {
                    refreshWindowDetectionAtCursor(WindowDetector::QueryMode::TopLevelOnly);
                }, Qt::SingleShotConnection);
    }
#endif
}

void RegionSelector::resetInitialRevealState()
{
    if (m_recognition) m_recognition->invalidate();
#ifdef Q_OS_WIN
    cancelElementProbe();
#endif
    ++m_initialRevealToken;
    m_initialRevealState = InitialRevealState::Revealed;
    m_initialRevealCursorPos = QPoint();
    m_forceFullRepaintOnNextWindowTransition = false;
    m_detachedCaptureWindowsNeedFullClear = false;
    m_selectionCompletionHandoffPending = false;
    m_detachedWindowDeactivateGuardPending = false;
    m_hostFallbackCursorCompanionRect = QRect();
    m_hostFallbackCursorCompanionRegion = QRegion();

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
        // The chrome tracks old and new highlight bounds. Avoid submitting
        // an extra full scene invalidation for the same transition.
        syncCaptureChromeWindow();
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

    requestCaptureSceneUpdate(QRegion(oldVisualRect) + newVisualRect);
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

    m_initialRevealState = InitialRevealState::ReadyToReveal;
    // A hidden selector will check readiness in showEvent with the latest
    // cursor position. Checking here too repeats the same cached hit.
    if (isVisible()) {
        maybeStartInitialRevealWait();
        commitInitialReveal();
    }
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
        // A child refresh keeps the top-level snapshot usable. Show its
        // outline now and keep the connection for the later refinement.
        if (m_initialRevealState == InitialRevealState::ReadyToReveal &&
            m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly)) {
            handleInitialRevealDetectorReady();
        } else if (m_initialRevealTimer) {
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
        if (!m_selectionManager->hasActiveSelection()) {
            applyInitialWindowDetection(m_initialWindowDetectionMode);
        }
        m_initialRevealState = InitialRevealState::ReadyToReveal;
        commitInitialReveal();
        return;
    }

    if (m_initialRevealState == InitialRevealState::Revealed &&
        !m_historyReplayActive &&
        m_selectionManager &&
        !m_selectionManager->hasActiveSelection()) {
#ifdef Q_OS_WIN
        // Publish the top-level hit immediately while child controls load.
        if (!m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::IncludeChildControls)) {
            refreshWindowDetectionAtCursor(WindowDetector::QueryMode::TopLevelOnly);
            if (m_targetMode == TargetMode::Manual || m_targetMode == TargetMode::Window ||
                shouldKeepTopLevelWindowDetection(m_inputState.currentPoint)) {
                return;
            }
        }
#endif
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

    QPoint localCursor = globalToLocal(QCursor::pos());
    localCursor.setX(qBound(0, localCursor.x(), qMax(0, width() - 1)));
    localCursor.setY(qBound(0, localCursor.y(), qMax(0, height() - 1)));

    const QPoint previousPoint = m_inputState.currentPoint;
    if (localCursor == previousPoint) {
        return;
    }

    m_inputState.currentPoint = localCursor;
    if (preWarmMagnifierCache && m_magnifierEnabled) {
        m_magnifierPanel->preWarmCache(localCursor, m_backgroundPixmap);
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
    m_captureTimeline.mark("Capture.revealed");
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
    repaint();
    startInitialCursorBootstrapSync();
    QTimer::singleShot(0, this, &RegionSelector::syncFloatingUiCursor);
    scheduleInitialRevealRefinement();
    if (m_quickOCRMode) {
        recordQuickOCRStage("QuickOCR.revealed");
        // Let immediate gestures skip the hint and its QML creation entirely.
        // A press over a detected window starts no selection until it is
        // released or dragged, so a pressed button counts as a gesture too.
        QTimer::singleShot(kQuickOCRHintDelayMs, this, [this] {
            if (!isVisible() || quickOCRHintSuppressed()) return;
            const QString hint = quickOCRHintText();
            m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Info, hint,
                QRect(width() / 2, height() / kQuickOCRHintVerticalDivisor, 1, 1),
                kQuickOCRHintDurationMs);
        });
    }
}

void RegionSelector::paintShownWindowsNow()
{
    if (m_staticCaptureBackgroundWindow && m_staticCaptureBackgroundWindow->isVisible()) {
        paintShownWindowNow(m_staticCaptureBackgroundWindow.get());
    }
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

        if (m_selectionManager->hasActiveSelection() ||
            shouldKeepTopLevelWindowDetection(m_inputState.currentPoint)) {
            return;
        }
#ifdef Q_OS_WIN
        if (m_targetMode == TargetMode::Window || m_targetMode == TargetMode::Manual) {
            return;
        }
#endif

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

#ifdef Q_OS_WIN
    if (m_targetMode == TargetMode::Manual) {
        applyWindowTarget(std::nullopt);
        return;
    }
    if (m_targetMode == TargetMode::Window) {
        queryMode = WindowDetector::QueryMode::TopLevelOnly;
    }
#endif
    const WindowDetector::QueryMode effectiveQueryMode =
        effectiveWindowDetectionQueryMode(localPos, queryMode);

    if (effectiveQueryMode == WindowDetector::QueryMode::IncludeChildControls &&
        !m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::IncludeChildControls) &&
        m_windowDetector->isRefreshComplete()) {
        m_windowDetector->refreshWindowListAsync(
            WindowDetector::QueryMode::IncludeChildControls);
#ifdef Q_OS_WIN
        maybeStartInitialRevealWait();
#endif
    }

    snaptray::region::CapturePerfScope perfScope("RegionSelector.updateWindowDetection");
    const auto cached = m_windowDetector->detectWindowAt(localToGlobal(localPos), effectiveQueryMode);
#ifdef Q_OS_WIN
    if (m_targetMode == TargetMode::Element) {
        // The cached target is the broader Win32 outline. While the cursor
        // stays inside a refined element that it encloses, keep the element
        // and let the next probe replace it, so the outline does not flicker.
        const QRect refined = m_inputState.highlightedWindowRect;
        const bool keepRefined = m_elementRefined && refined.contains(localPos) && cached &&
            globalToLocal(cached->bounds).contains(refined);
        if (!keepRefined) {
            applyWindowTarget(cached);
        }
        cancelElementProbe();
        m_elementTimer->start();
        return;
    }
#endif
    applyWindowTarget(cached);
}

void RegionSelector::applyWindowTarget(const std::optional<DetectedElement>& target)
{
    const QRect previous = m_inputState.highlightedWindowRect;
    const QRect next = target ? globalToLocal(target->bounds).intersected(rect()) : QRect();
    m_detectedWindow = target;
#ifdef Q_OS_WIN
    m_elementRefined = false;
#endif
    m_inputState.hasDetectedWindow = next.isValid();
    m_inputState.highlightedWindowRect = next;
    if (next != previous) {
        invalidateWindowHighlightTransition(previous, next, false);
    }
}

#ifdef Q_OS_WIN
void RegionSelector::cancelElementProbe()
{
    ++m_elementGeneration;
    m_elementTimer->stop();
    m_elementPending = false;
}

void RegionSelector::probeElementAtCursor()
{
    if (m_targetMode != TargetMode::Element || !m_windowDetector || !isScreenValid() ||
        m_isClosing || !isVisible() || m_historyReplayActive ||
        m_selectionManager->hasActiveSelection() || QApplication::mouseButtons() != Qt::NoButton) {
        return;
    }
    if (m_elementBusy) {
        m_elementPending = true;
        return;
    }
    const QPoint point = QCursor::pos();
    const auto top = m_windowDetector->detectWindowAt(point, WindowDetector::QueryMode::TopLevelOnly);
    if (!top || isTransientTopLevelElementType(top->elementType)) {
        return;
    }
    // Windows preserves native monitor origins even when Qt scales the size.
    const QPoint origin = m_currentScreen->geometry().topLeft();
    const QPoint physical = origin + CoordinateHelper::toPhysical(point - origin, m_devicePixelRatio);
    const auto generation = m_elementGeneration;
    auto* watcher = new QFutureWatcher<QRect>(this);
    QElapsedTimer elapsed;
    if (snaptray::region::CapturePerfRecorder::enabled()) {
        elapsed.start();
    }
    m_elementBusy = true;
    connect(watcher, &QFutureWatcher<QRect>::finished, this, [this, watcher, generation, point, top, elapsed] {
        watcher->deleteLater();
        m_elementBusy = false;
        if (elapsed.isValid()) {
            snaptray::region::CapturePerfRecorder::recordValue("RegionSelector.elementRoundTrip",
                QStringLiteral("elapsedMs=%1").arg(elapsed.nsecsElapsed() / 1'000'000.0, 0, 'f', 3));
        }
        if (m_elementPending) {
            m_elementPending = false;
            probeElementAtCursor();
            return;
        }
        if (generation != m_elementGeneration || !m_windowDetector || !m_windowDetector->isEnabled() ||
            m_isClosing || !isVisible() ||
            !isScreenValid() || m_historyReplayActive || m_selectionManager->hasActiveSelection() ||
            QApplication::mouseButtons() != Qt::NoButton || point != QCursor::pos()) {
            return;
        }
        const QRect native = watcher->result();
        if (native.isEmpty()) {
            return;
        }
        const QRect bounds = CoordinateHelper::physicalToQtLogical(native).intersected(top->bounds);
        const auto cached = m_windowDetector->detectWindowAt(point);
        // Do not replace a more specific cached Win32 hit with a broad client pane.
        if (!bounds.contains(point) || bounds == top->bounds ||
            !cached || !cached->bounds.contains(bounds)) {
            return;
        }
        auto element = *top;
        element.bounds = bounds;
        element.nativePhysicalBounds = native;
        applyWindowTarget(element);
        m_elementRefined = true;
    });
    watcher->setFuture(QtConcurrent::run(snaptray::platform::probeWindowElement,
                                          top->windowId, top->ownerPid, physical));
}

void RegionSelector::cycleTargetMode()
{
    cancelElementProbe();
    resetFocusLevels();
    QString label;
    switch (m_targetMode) {
    case TargetMode::Automatic:
        m_targetMode = TargetMode::Element;
        label = tr("UI element");
        break;
    case TargetMode::Element:
        m_targetMode = TargetMode::Window;
        label = tr("Window");
        break;
    case TargetMode::Window:
        m_targetMode = TargetMode::Manual;
        label = tr("Manual");
        break;
    case TargetMode::Manual:
        m_targetMode = TargetMode::Automatic;
        label = tr("Automatic");
        break;
    }
    applyWindowTarget(std::nullopt);
    refreshWindowDetectionAtCursor();
    syncMagnifierOverlay();
    constexpr int kModeHintMs = 1100;
    m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Info,
        QStringLiteral("F6 · %1").arg(label), QRect(rect().center().x(), height() / 5, 1, 1), kModeHintMs);
}
#endif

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
    m_painter->setHighlightedWindowRect(smartFocusEnabled() ? QRect() : m_inputState.highlightedWindowRect);
    m_painter->setCornerRadius(m_cornerRadius);
    m_painter->setShowSubToolbar(m_inputState.showSubToolbar);
    m_painter->setCurrentTool(static_cast<int>(m_inputState.currentTool));
    m_painter->setDevicePixelRatio(m_devicePixelRatio);
    m_painter->setSelectionPreviewActive(m_selectionPreviewOverlay && m_selectionPreviewOverlay->isVisible());
    m_painter->setCaptureChromeActive(m_captureChromeWindow && m_captureChromeWindow->isVisible());
    m_painter->setAnnotationViewport(QRect());

    // Delegate core painting (background, overlay, selection, annotations)
    if (m_beautifyEditor && m_beautifyEditor->isVisible()) {
        m_painter->drawFramedBackdrop(painter, m_backgroundPixmap, dirtyRegion);
        painter.fillRect(rect(), QColor(0, 0, 0, 100));
    } else if (m_inlineLook && isSelectionComplete() && m_inlineLook->imageReady()
        && !(m_textEditor && m_textEditor->isEditing())) {
        const auto sel = m_selectionManager->selectionRect();
        const auto source = cutoutFrozen() ? m_cutout.foreground
            : m_inlineLook->selection(m_backgroundPixmap, sel, m_devicePixelRatio);
        const auto frame = m_inlineLook->fitFrame(sel, rect());
        const auto pixels = BeautifyRenderer::calculateOutputSize(source.deviceIndependentSize().toSize(),
                                                                  m_inlineLook->settings());
        const int zoom = qRound(100.0 * frame.width() / qMax(1, pixels.width()));
        const QSize output = CoordinateHelper::toPhysical(pixels, m_devicePixelRatio);
        m_painter->drawFramedBackdrop(painter, m_backgroundPixmap, dirtyRegion);
        painter.save();
        painter.fillRect(frame, DesignSystem::instance().backgroundPrimary());
        m_inlineLook->paint(painter, sel, source, source.deviceIndependentSize().toSize(), frame);
        m_painter->drawFramedAnnotations(painter);
        painter.restore();
        m_painter->drawFramedChrome(painter, frame, QStringLiteral("%1 × %2 px   ·   %3%")
            .arg(output.width()).arg(output.height()).arg(zoom));
    } else {
        m_painter->paint(painter, m_backgroundPixmap, dirtyRegion);
    }
}

QRect RegionSelector::currentSelectionDimensionInfoRect() const
{
    if (!m_selectionManager) {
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
        SelectionDimensionLabel::widgetLabel(selectionRect, m_devicePixelRatio, m_backgroundPixmap.size()),
        font,
        size(),
        SelectionDimensionLabel::controlAnchorSize(m_selectionManager->aspectRatio() > 0.0)).panelRect;
}

void RegionSelector::syncDetachedSelectionUiDuringPaint(const QRect& dimensionInfoRectOverride)
{
    QRect selectionRect = m_selectionManager->selectionRect();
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
        !(m_beautifyEditor && m_beautifyEditor->isVisible()) &&
        m_initialRevealState == InitialRevealState::Revealed &&
        hasSelectableCapture &&
        !m_quickPinMode && !m_quickOCRMode &&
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
                    m_inlineLook && m_inlineLook->imageReady()
                        ? m_inlineLook->fitFrame(selectionRect, rect()) : selectionRect,
                    width(),
                    height(),
                    SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
                    dimensionInfoRect);
            }
            syncCutoutTools();
            // Map the native window only after its final position and button
            // state are ready, so the first frame appears in the right place.
            if (!m_qmlToolbar->isVisible()) {
                m_qmlToolbar->show();
                m_recognition->schedule();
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
        // A temporary export hide must preserve the selected item's style strip.
        hideSelectionFloatingUi(hasSelectableCapture &&
                                (!m_exportInProgress || (m_styleEditor && m_styleEditor->hasTarget())));
    }
}

void RegionSelector::syncCompletedSelectionFloatingUi()
{
    snaptray::region::CapturePerfScope perfScope("RegionSelector.syncCompletedSelectionFloatingUi");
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
    return !m_inlineLook && m_staticCaptureBackgroundWindow &&
           m_captureChromeWindow;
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

void RegionSelector::requestCaptureSceneUpdate(const QRegion& region)
{
    if (m_inlineLook) { update(); return; }
    if (region.isEmpty()) {
        return;
    }

    if (usesDetachedCaptureWindows()) {
        if (m_captureChromeWindow) {
            m_captureChromeWindow->markDirtyRegion(region);
        }
        syncCaptureChromeWindow();
        return;
    }

    update(region);
}

QRegion RegionSelector::hostFallbackCursorCompanionRegion() const
{
    // Tests and older paths may set only the bounding rect.
    if (!m_hostFallbackCursorCompanionRegion.isEmpty()) {
        return m_hostFallbackCursorCompanionRegion;
    }
    return m_hostFallbackCursorCompanionRect.isValid()
        ? QRegion(m_hostFallbackCursorCompanionRect)
        : QRegion();
}

void RegionSelector::requestCaptureSceneUpdate(const QRect& rect)
{
    if (m_inlineLook) { update(); return; }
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
        (m_ocrInProgress || m_qrCodeInProgress || m_exportInProgress || cutoutBusy());

    const bool wasVisible = m_captureChromeWindow->isVisible();
    const QRect previousGeometry = m_captureChromeWindow->geometry();
    m_captureChromeWindow->syncToHost(
        this,
        selectionRect,
        m_selectionManager && m_selectionManager->hasActiveSelection(),
        smartFocusEnabled() ? QRect() : m_inputState.highlightedWindowRect,
        m_devicePixelRatio,
        m_backgroundPixmap.size(),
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

#ifdef Q_OS_MACOS
bool RegionSelector::event(QEvent* event)
{
    if (m_beautifyEditor && m_beautifyEditor->isVisible()) {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
            return true;
        default:
            break;
        }
    }
    if (m_inlineLook && m_inlineLook->imageReady() && isSelectionComplete()
        && !(m_textEditor && m_textEditor->isEditing()) && m_inlineLook->dispatchMouse(event, this,
        m_inputState.currentTool != ToolId::Selection && !m_colorPickOverlay)) return true;
    // Wait for QWidget to flush its backing store. Inside paintEvent the
    // new pixels are still being drawn. Keep Qt's normal update coalescing.
    if (event->type() == QEvent::UpdateRequest && m_selectionManager &&
        m_selectionManager->isSelecting() && isVisible()) {
        const bool handled = QWidget::event(event);
        flushPendingWindowChanges();
        return handled;
    }

    // Submit the newly shown toolbar before the next host repaint. Until
    // then macOS can still route a fast click to the selector underneath.
    if (event->type() == QEvent::MouseButtonRelease && m_qmlToolbar &&
        !m_qmlToolbar->isVisible()) {
        const QPointer<RegionSelector> guard(this);
        const bool handled = QWidget::event(event);
        if (guard && m_qmlToolbar && m_qmlToolbar->isVisible()) {
            flushPendingWindowChanges();
        }
        return handled;
    }
    return QWidget::event(event);
}
#endif

void RegionSelector::paintEvent(QPaintEvent* event)
{
    snaptray::region::CapturePerfScope perfScope("RegionSelector.paintEvent");
    const bool firstPaint = m_firstPaintTimer.isValid() && m_initialRevealState == InitialRevealState::Revealed;
    if (firstPaint) {
        m_captureTimeline.mark("Capture.hostPaintStarted");
        snaptray::region::CapturePerfRecorder::recordValue("RegionSelector.initializeToFirstPaint",
            QStringLiteral("elapsedMs=%1").arg(m_firstPaintTimer.nsecsElapsed() / 1'000'000.0, 0, 'f', 3));
        m_firstPaintTimer.invalidate();
    }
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
        if (firstPaint) {
            m_captureTimeline.mark("Capture.backgroundPainted");
        }
    }

    if (m_colorPickOverlay && m_colorPickOverlay->isVisible()) {
        return;
    }
    syncDetachedSelectionUiDuringPaint();

    QRect selectionRect = m_selectionManager->selectionRect();
    const bool hasSelectableCapture =
        m_selectionManager->hasActiveSelection() &&
        selectionRect.isValid() &&
        m_selectionManager->hasSelection();
    const bool shouldDrawBusySpinner = hasSelectableCapture &&
        (m_ocrInProgress || m_qrCodeInProgress || m_exportInProgress || cutoutBusy());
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
            painter.setClipRegion(hostFallbackCursorCompanionRegion(), Qt::IntersectClip);
            m_magnifierOverlay->paintFallback(painter, size());
            painter.restore();
        }
    } else if (m_hostFallbackCursorCompanionRect.isValid()) {
        const QRegion fallbackRegion = hostFallbackCursorCompanionRegion();
        m_hostFallbackCursorCompanionRect = QRect();
        m_hostFallbackCursorCompanionRegion = QRegion();
        update(fallbackRegion);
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
    const bool smartFocus = smartFocusEnabled();
    if (!shouldShow || !smartFocus || m_selectionManager->hasActiveSelection()) {
        resetFocusLevels();
    } else if (!m_inputHandler->hasPendingFocusClick()) {
        constexpr int kDrift = 4;
        // Drift only restarts an unresolved dwell. Once focused, movement
        // inside the visible target must not return to the circular spotlight.
        const bool restart = currentFocusTarget().isValid()
            ? !focusContains(companionCursorPos)
            : !m_focusAnchor || (companionCursorPos - *m_focusAnchor).manhattanLength() > kDrift;
        if (restart) {
            resetFocusLevels();
            m_focusAnchor = companionCursorPos;
            m_focusTimer->start();
        }
    }
    const QRect companionSelectionRect =
        m_selectionManager && (smartFocus ? m_selectionManager->hasActiveSelection()
                                          : m_selectionManager->hasSelection())
            ? m_selectionManager->selectionRect().normalized()
            : QRect();
    if (m_initialRevealState != InitialRevealState::Revealed) {
        m_magnifierOverlay->hideOverlay();
        m_hostFallbackCursorCompanionRect = QRect();
        m_hostFallbackCursorCompanionRegion = QRegion();
        return;
    }

    m_magnifierOverlay->setHintExclusion(smartFocus && m_shortcutHintsVisible
        ? m_shortcutHintsOverlay->repaintRectForViewport(size()) : QRect());
    m_magnifierOverlay->syncToHost(
        this,
        companionCursorPos,
        &m_backgroundPixmap,
        m_cursorCompanionStyle,
        requiresOverlay,
        companionSelectionRect,
        currentFocusTarget(), m_devicePixelRatio);
    const QRegion currentFallbackRegion = shouldTrackHostFallback
        ? m_magnifierOverlay->companionRegion() : QRegion();
    const QRect currentFallbackRect = currentFallbackRegion.boundingRect();
    // Rulers keep one region while their marks follow the cursor and selection.
    const bool fallbackContentChanged =
        !currentFallbackRegion.isEmpty() &&
        ((!currentFocusTarget().isValid() && companionCursorPos != m_hostFallbackCursorCompanionPos) ||
         companionSelectionRect != m_hostFallbackCursorCompanionSelection);
    if (currentFallbackRect != m_hostFallbackCursorCompanionRect ||
        currentFallbackRegion != m_hostFallbackCursorCompanionRegion ||
        fallbackContentChanged) {
        const QRegion dirtyRegion =
            currentFallbackRegion.united(hostFallbackCursorCompanionRegion());
        if (!dirtyRegion.isEmpty()) {
            // The fallback lives on this widget, even with detached Windows chrome.
            update(dirtyRegion);
        }
        m_hostFallbackCursorCompanionRect = currentFallbackRect;
        m_hostFallbackCursorCompanionRegion = currentFallbackRegion;
    }
    m_hostFallbackCursorCompanionPos = companionCursorPos;
    m_hostFallbackCursorCompanionSelection = companionSelectionRect;
}

void RegionSelector::hideRegionControlPanel()
{
    if (m_regionControlViewModel) m_regionControlViewModel->clearKeyboardFocus();
    if (m_regionControlPanel) m_regionControlPanel->hide();
}

void RegionSelector::positionRegionControlPanel()
{
    if (!m_regionControlPanel)
        return;

    if (m_initialRevealState != InitialRevealState::Revealed || m_inlineLook) {
        hideRegionControlPanel();
        return;
    }

    // Quick OCR keeps the selector open while it recognizes or shows the
    // editor; the radius and aspect controls have nothing to act on there.
    bool shouldShow = m_selectionManager &&
                      m_selectionManager->hasSelection() &&
                      !m_quickOCRMode &&
                      !m_exportInProgress &&
                      !completedSelectionDragUiSuppressed() &&
                      !m_selectionCompletionHandoffPending;
    const QRect selectionRect = m_selectionManager
        ? m_selectionManager->selectionRect().normalized()
        : QRect();
    const QString dimensions = SelectionDimensionLabel::widgetLabel(selectionRect, m_devicePixelRatio, m_backgroundPixmap.size());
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
        shouldShow ? m_regionControlPanel->show() : hideRegionControlPanel();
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

    QPoint anchorPos = preferredAnchorLocalPos;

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
        anchorPos = clampTopLeftToRect(
            insideAnchorTopRight,
            panelAnchorSize,
            clampBounds);
    }

    // Fallback if off-screen right
    if (!controlWouldOverlapToolbar &&
        preferredAnchorLocalRect.right() >= width()) {
        anchorPos = QPoint(dimRect.left(), dimRect.bottom() + 4);
    }

    // Use the same local viewport as the dimension label. The host window
    // may have been moved by the desktop after the selection was drawn.
    const int popupSpace = m_regionControlPanel->geometry().height() - panelAnchorSize.height();
    m_regionControlViewModel->setPopupBelow(anchorPos.y() < popupSpace);
    m_regionControlPanel->setPosition(
        mapToGlobal(anchorPos) - regionControlPanelAnchorRect(m_regionControlPanel.get()).topLeft());
}

void RegionSelector::hideSelectionFloatingUi(bool preserveToolState)
{
    if (m_qmlToolbar) {
        m_qmlToolbar->hide();
    }
    if (m_qmlSubToolbar) {
        m_qmlSubToolbar->hide();
    }
    hideRegionControlPanel();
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
    hideRegionControlPanel();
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
    if (m_cancelAfterExport) {
        m_cancelAfterExport = false;
        onScreenGeometryChanged();
        return;
    }
    emit captureResumed();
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
    requestCaptureSceneUpdate();
    syncStaticCaptureBackgroundWindow();
    syncCaptureChromeWindow();
    syncMagnifierOverlay();
    syncFloatingUiCursor();
}

bool RegionSelector::hasBlockingTransientUiOpen() const
{
    if (m_beautifyEditor && m_beautifyEditor->isVisible()) return true;
    if (m_pausedForSettings || m_saveDialogOpen || m_dropdownOpen || m_openBlockingDialogCount > 0) {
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

void RegionSelector::takeKeyboard()
{
    if (!hasBlockingTransientUiOpen()) {
        activateWindow();
    } else if (m_blockingDialog) {
        m_blockingDialog->activate();
    }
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
    m_blockingDialog = dialog;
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

bool RegionSelector::smartFocusEnabled() const
{
#ifdef Q_OS_WIN
    if (m_targetMode != TargetMode::Automatic) return false;
#endif
    return m_cursorCompanionStyle == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus;
}

void RegionSelector::resetFocusLevels()
{
    m_focusTimer->stop();
    m_focusAnchor.reset();
    m_focusLevels.clear();
    m_focusWindowRegion = {};
    m_focusLevel = 0;
    m_focusScroll = 0;
}

void RegionSelector::resolveFocusLevels(QPoint cursor)
{
    m_focusTimer->stop();
    m_focusAnchor = cursor;
    m_focusWindowRegion = rect();
    QRect window;
    if (m_windowDetector && m_windowDetector->isEnabled() && m_currentScreen) {
        const auto top = m_windowDetector->detectWindowAt(localToGlobal(cursor),
                                                          WindowDetector::QueryMode::TopLevelOnly);
        if (top) {
            window = globalToLocal(top->bounds);
            m_focusWindowRegion = m_windowDetector->visibleTopLevelRegion(*top)
                                      .translated(-localToGlobal(QPoint()));
        }
    }
    const QRect control = m_inputState.hasDetectedWindow ? m_inputState.highlightedWindowRect : QRect();
    m_focusLevels = SmartFocus::levels(m_inputHandler->boundaryIndex(), m_devicePixelRatio,
                                       cursor, rect(), control, window);
    // Never auto-focus a bare desktop. An explicitly chosen screen, however,
    // stays selected even when zooming in finds no smaller candidates.
    if (m_focusLevels.size() == 1) m_focusLevels.clear();
    m_focusLevel = 0;
}

QRect RegionSelector::currentFocusTarget() const
{
    return m_focusLevels.value(m_focusLevel);
}

bool RegionSelector::focusContains(QPoint cursor) const
{
    const QRect target = currentFocusTarget();
    return target.contains(cursor) && (target == rect() || m_focusWindowRegion.contains(cursor));
}

bool RegionSelector::stepFocusLevel(QWheelEvent* event)
{
    if (!smartFocusEnabled() || m_selectionManager->hasActiveSelection() || m_inputHandler->hasPendingFocusClick() ||
        event->buttons() != Qt::NoButton || event->modifiers() != Qt::NoModifier ||
        !shouldShowCursorCompanion() || m_initialRevealState != InitialRevealState::Revealed)
        return false;

    const bool precise = event->pixelDelta().y() != 0;
    const int delta = precise ? event->pixelDelta().y() : event->angleDelta().y();
    if (!delta) return false;
    const QPoint pos = event->position().toPoint();
    m_inputState.currentPoint = pos;
    if (!focusContains(pos)) {
        m_focusScroll = 0;
        resolveFocusLevels(pos);
    }
    if (m_focusLevels.isEmpty()) return false;
    constexpr int kTrackpadStep = 40;
    constexpr int kWheelStep = 120;
    const int threshold = precise ? kTrackpadStep : kWheelStep;
    if (event->phase() == Qt::ScrollBegin || (m_focusScroll < 0) != (delta < 0)) m_focusScroll = 0;
    m_focusScroll += delta;
    if (qAbs(m_focusScroll) >= threshold) {
        // A smaller level under the old pointer may no longer contain the
        // cursor. Rebuild only on explicit zoom-in, retaining the chosen parent.
        if (m_focusScroll > 0 && m_focusAnchor != pos) {
            const QRect parent = currentFocusTarget();
            const auto outer = m_focusLevels.mid(m_focusLevel);
            updateWindowDetection(pos);
            resolveFocusLevels(pos);
            m_focusLevels.removeIf([&](const QRect& r) { return r == parent || !parent.contains(r); });
            m_focusLevel = m_focusLevels.size();
            m_focusLevels += outer;
        }
        m_focusLevel = qBound(0, m_focusLevel - m_focusScroll / threshold, int(m_focusLevels.size()) - 1);
        m_focusScroll %= threshold;
    }
    syncMagnifierOverlay();
    return true;
}

bool RegionSelector::shouldShowCursorCompanion() const
{
#ifdef Q_OS_WIN
    if (m_cursorCompanionStyle == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus &&
        !smartFocusEnabled()) return false;
#endif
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

    if (smartFocusEnabled() && (m_isClosing || m_ocrInProgress || m_qrCodeInProgress ||
                                m_selectionManager->hasSelection())) {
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

    // Hidden toolbars keep their last geometry; only a visible one may extend
    // the selection's move hover area.
    const QRect toolbarBridge = bridgeToFloatingRect(
        m_qmlToolbar && m_qmlToolbar->isVisible() ? m_qmlToolbar->geometry() : QRect());
    if (toolbarBridge.contains(localPos)) {
        return true;
    }

    const QRect subToolbarBridge = bridgeToFloatingRect(
        m_qmlSubToolbar && m_qmlSubToolbar->isVisible() ? m_qmlSubToolbar->geometry() : QRect());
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
    if (cutoutBusy() || (cutoutFrozen() && tool == ToolId::Mosaic)) return;
    if (m_showQuickLook && (ToolTraits::isAnnotationTool(tool) || tool == ToolId::Selection)) {
        m_showQuickLook = false;
        m_toolOptionsViewModel->clearSections();
        if (tool == m_inputState.currentTool) {
            m_inputState.showSubToolbar = true;
            syncRegionSubToolbar(true);
            return;
        }
    }
    if (m_exportInProgress) {
        return;
    }

    finalizePolylineForToolbarInteraction();

    // Sync current state to handler
    m_toolbarHandler->setCurrentTool(m_inputState.currentTool);
    m_toolbarHandler->setShowSubToolbar(m_inputState.showSubToolbar);
    m_toolbarHandler->setStepBadgeSize(m_stepBadgeSize);

    // Delegate to handler
    m_toolbarHandler->handleToolbarClick(tool);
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

    if (m_showQuickLook && m_inlineLook && !cutoutBusy() && !completedSelectionDragUiSuppressed()) {
        if (refreshContent || !m_qmlSubToolbar->isVisible() || !m_toolOptionsViewModel->quickBeautify())
            m_qmlSubToolbar->showForTool(int(ToolId::Beautify));
        if (m_qmlToolbar && m_qmlToolbar->isVisible())
            m_qmlSubToolbar->positionBelow(m_qmlToolbar->geometry());
        return;
    }
    const bool allowSubToolbar = !cutoutBusy() && m_inputState.showSubToolbar &&
                                 !completedSelectionDragUiSuppressed();
    if (!allowSubToolbar) {
        if (!completedSelectionDragUiSuppressed() && !(m_styleEditor && m_styleEditor->hasTarget())) {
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
        m_qmlSubToolbar->showForTool(static_cast<int>(m_inputState.currentTool));
    }

    if (m_qmlToolbar && m_qmlToolbar->isVisible() && m_qmlSubToolbar->isVisible()) {
        m_qmlSubToolbar->positionBelow(m_qmlToolbar->geometry());
    }
}

void RegionSelector::finishPendingTextEdit()
{
    if (!m_textEditor || !m_textEditor->isEditing()) return;
    if (m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
        m_textEditor->cancelEditing();
    } else {
        m_textEditor->finishEditing();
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

void RegionSelector::copyToClipboard()
{
    if (cutoutBusy()) return;
    if (m_exportInProgress) {
        return;
    }
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();

    const auto prepared = prepareSelectionExport();
    if (!prepared.isValid()) return;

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
                !(safeThis->m_ocrInProgress || safeThis->m_qrCodeInProgress)) {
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
                if (safeThis->m_cancelAfterExport) {
                    // The selector is about to close and would take its own toast with it.
                    SnapTray::QmlToast::screenToast().showToast(
                        SnapTray::QmlToast::Level::Error,
                        PlatformFeatures::clipboardErrorMessage(result));
                } else if (safeThis->m_selectionToast) {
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

void RegionSelector::refreshToolbarVisibility()
{
    if (m_quickPinMode || m_quickOCRMode || m_isClosing) return;
    m_toolbarRefreshPending = m_pausedForSettings;
    if (m_toolbarRefreshPending) return;

    m_toolbarViewModel->refreshButtons();
    if (!m_toolbarViewModel->isToolVisible(ToolId::Beautify)) disableBeautify();
    if (!m_toolbarViewModel->isToolVisible(m_inputState.currentTool)
        || !m_toolbarViewModel->isToolVisible(m_toolManager->currentTool())) {
        m_toolManager->cancelDrawing();
        m_inputState.isDrawing = false;
        if (m_textEditor->isEditing()) m_textEditor->cancelEditing();
        if (m_emojiPickerPopup) m_emojiPickerPopup->hide();
        m_inputState.currentTool = ToolId::Selection;
        m_inputState.showSubToolbar = false;
        m_toolManager->setCurrentTool(ToolId::Selection);
        if (m_toolbarViewModel->activeTool() != int(ToolId::LiveText))
            m_toolbarViewModel->setActiveTool(-1);
        syncRegionSubToolbar(true);
        setToolCursor();
    }
    update();
}

void RegionSelector::setPausedForSettings(bool paused)
{
    if (m_isClosing || m_pausedForSettings == paused) {
        return;
    }
    m_pausedForSettings = paused;
    if (paused) {
        hideDetachedFloatingUi();
        if (m_staticCaptureBackgroundWindow) {
            m_staticCaptureBackgroundWindow->hideOverlay();
        }
        if (m_captureChromeWindow) {
            m_captureChromeWindow->hideOverlay();
        }
        hide();
    } else {
        if (m_toolbarRefreshPending) refreshToolbarVisibility();
        restoreAfterDialogCancelled();
    }
}

void RegionSelector::showSendToDeviceMenu()
{
    if (cutoutBusy()) return;
    if (m_exportInProgress || !m_selectionManager->hasSelection()) {
        return;
    }
    finalizePolylineForToolbarInteraction();
    QPointer<RegionSelector> safeThis(this);
    m_settingsHelper->showDropdown(QCursor::pos(), [safeThis](QMenu* menu) {
        SnapTray::DeviceSyncController::instance().populateSendMenu(
            menu, [safeThis](const SnapTray::DeviceSyncController::SendTarget& target) {
                if (safeThis) {
                    safeThis->sendSelectionToDevice(target);
                }
            });
    });
}

void RegionSelector::sendSelectionToDevice(const SnapTray::DeviceSyncController::SendTarget& target)
{
    if (cutoutBusy()) return;
    if (m_exportInProgress) {
        return;
    }
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();
    const auto prepared = prepareSelectionExport();
    if (!prepared.isValid()) return;
    if (!m_sendImage(target, prepared.image)) return;
    recordCaptureSession(prepared.image);
    close();
}

void RegionSelector::saveToFile()
{
    if (cutoutBusy()) return;
    if (m_exportInProgress) {
        return;
    }
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();

    if (m_exportManager) {
        m_exportManager->setWindowMetadata(m_selectionWindowTitle, m_selectionOwnerApp);
    }

    // Validate while the selector is visible. Preparation reports its own
    // selection error; saveFailed is reserved for path and write failures.
    auto prepared = prepareSelectionExport();
    if (!prepared.isValid()) return;

    const QRect selectionRect = m_selectionManager->selectionRect();
    const bool autoSave = m_postCaptureActionsEnabled && RegionCaptureSettingsManager::instance().postCaptureSave();
    const bool usesDialog = !autoSave && !FileSettingsManager::instance().loadAutoSaveScreenshots();
    if (usesDialog) {
        m_saveDialogOpen = true;
        hideDetachedFloatingUi();
        hide();
    }

    // A nested file dialog can process screen removal and delete this selector.
    const QPointer<RegionSelector> guard(this);
    const RegionExportManager::SaveRequest saveRequest =
        m_exportManager->createSaveRequest(m_inlineLook
            ? QRect(selectionRect.topLeft(), prepared.pixmap.deviceIndependentSize().toSize())
            : selectionRect, nullptr, autoSave);
    if (!guard || m_isClosing) return;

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
    if (cutoutBusy()) return;
    if (m_isClosing || m_exportInProgress) {
        return;
    }
    finishPendingTextEdit();
    finalizePolylineForToolbarInteraction();

    const auto prepared = prepareSelectionExport();
    if (!prepared.isValid()) return;
    // Claim completion before emitting signals, which can synchronously reenter
    // this method. Quick Pin's full-screen fallback also emits two input signals.
    m_isClosing = true;
    QRect sel = m_selectionManager->selectionRect();
    const auto& selectedRegion = prepared.pixmap;
    if (m_inlineLook) {
        // Do not expose source pixels hidden by a mosaic, mask or crop corners.
        // Those cases transfer a flattened foreground, still with editable frame.
        if (cutoutFrozen() || effectiveCornerRadius() || m_annotationLayer->hasMosaic()) {
            m_pinBase = prepareSelectionExport(false).pixmap;
        } else {
            const auto pixels = CoordinateHelper::selectionPixels(sel, m_devicePixelRatio, m_backgroundPixmap.size());
            m_pinBase = m_backgroundPixmap.copy(pixels);
            m_pinBase.setDevicePixelRatio(m_devicePixelRatio);
            for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
                auto item = m_annotationLayer->itemAt(int(i))->clone();
                item->translate(-QPointF(pixels.topLeft()) / m_devicePixelRatio);
                m_pinItems.push_back(std::move(item));
            }
        }
    }

    QRect globalRect(localToGlobal(sel.topLeft()), sel.size());
    recordCaptureSession(selectedRegion);
    emit regionSelected(selectedRegion, localToGlobal(sel.topLeft()), globalRect);
    close();
}

bool RegionSelector::forwardToolbarMouseEvent(QMouseEvent* event)
{
    // AppKit can deliver a click to the selector while the new toolbar
    // becomes hittable. Keep the whole gesture with the same Quick window.
    const QPointF global = event->globalPosition();
    if (event->type() == QEvent::MouseButtonPress) {
        if (event->button() != Qt::LeftButton ||
            SnapTray::currentPlatformKind() != SnapTray::PlatformKind::MacOS) {
            return false;
        }
        m_forwardedToolbarPress.clear();
        if (!isCursorOverSelectionToolbar(global.toPoint()) || hasBlockingTransientUiOpen())
            return false;
        QWindow* toolbar = m_qmlToolbar->window();
        if (!toolbar || !toolbar->isExposed())
            return false;
        m_forwardedToolbarPress = toolbar;
    }

    QWindow* window = m_forwardedToolbarPress.data();
    if (!window)
        return false;
    if (event->type() == QEvent::MouseButtonRelease) {
        if (event->button() != Qt::LeftButton)
            return false;
        m_forwardedToolbarPress.clear();
    } else if (!(event->buttons() & Qt::LeftButton) || !window->isVisible()) {
        m_forwardedToolbarPress.clear();
        return false;
    }

    event->accept();
    if (window->isVisible()) {
        const QPointF local = window->mapFromGlobal(global);
        QMouseEvent forwarded(event->type(), local, local, global, event->button(),
                              event->buttons(), event->modifiers(), event->pointingDevice());
        forwarded.setTimestamp(event->timestamp());
        QCoreApplication::sendEvent(window, &forwarded);
    }
    return true;
}

void RegionSelector::mousePressEvent(QMouseEvent* event)
{
    if (cutoutBusy() && event->button() != Qt::RightButton) {
        rejectFrozenChange();
        event->accept();
        return;
    }
    if (m_quickOCRMode && m_selectionManager->isComplete()) {
        event->accept();
        return;
    }
    if (m_exportInProgress) {
        event->ignore();
        return;
    }
    if (forwardToolbarMouseEvent(event)) {
        return;
    }

    if (isGlobalPosOverFloatingUi(event->globalPosition().toPoint())) {
        return;
    }

    maybeDismissShortcutHintsAfterSelectionCompleted();

    if (m_hasPreservedSelection &&
        event->button() == Qt::LeftButton) {
        clearPreservedSelection();
        m_selectionManager->clearSelection();
        m_annotationLayer->clear();
    }

    // A preset selection (scripted --region/--last-region) is already complete,
    // so moving, resizing or edge-adjusting it never emits selectionFinished.
    // In Quick Pin mode the release must still accept the selection.
    if (event->button() == Qt::LeftButton) {
        m_quickPinPressOnCompletedSelection =
            m_quickPinMode &&
            m_selectionManager->isComplete();
    }

    QRect focusTarget;
    if (event->button() == Qt::LeftButton && smartFocusEnabled() &&
        !m_selectionManager->hasActiveSelection() && shouldShowCursorCompanion()) {
        if (!focusContains(event->pos())) resolveFocusLevels(event->pos());
        focusTarget = currentFocusTarget();
    }
#ifdef Q_OS_WIN
    cancelElementProbe();
#endif
    // A press may arm a window click before a drag changes the selection.
    // Time only a new press that the handler actually took.
    const bool measurePress = snaptray::region::CapturePerfRecorder::enabled()
        && event->button() == Qt::LeftButton && !m_selectionManager->hasActiveSelection()
        && !m_inputHandler->hasPendingWindowClick();
    m_inputHandler->handleMousePress(event, focusTarget);
    if (measurePress && (m_selectionManager->isSelecting() || m_inputHandler->hasPendingWindowClick()))
        m_captureTimeline.mark("Capture.selectionPressAccepted");
#ifdef Q_OS_MACOS
    // Loading QML on show competes with the first capture frame. Start
    // only after a selection press, while the toolbar is still hidden.
    if (event->button() == Qt::LeftButton && !m_quickPinMode && !m_quickOCRMode &&
        m_qmlToolbar && !m_qmlToolbar->window()) {
        QTimer::singleShot(0, this, [this] {
            if (!m_isClosing && isVisible() && m_qmlToolbar && !m_qmlToolbar->window() &&
                (m_selectionManager->isSelecting() || m_inputHandler->hasPendingWindowClick())) {
                m_qmlToolbar->prewarm();
            }
        });
    }
#endif
    m_lastMagnifierRect = m_inputHandler->lastMagnifierRect();
}

void RegionSelector::mouseMoveEvent(QMouseEvent* event)
{
    if (cutoutBusy()) {
        event->accept();
        return;
    }
    snaptray::region::CapturePerfScope perfScope("RegionSelector.mouseMoveEvent");
    if (m_exportInProgress) {
        event->ignore();
        return;
    }
    if (forwardToolbarMouseEvent(event)) {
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
#ifdef Q_OS_WIN
    const auto generationBeforeMove = m_elementGeneration;
#endif
    m_inputHandler->handleMouseMove(event);
#ifdef Q_OS_WIN
    // windowDetectionRequested calls updateWindowDetection synchronously,
    // advancing the generation. If it didn't run (e.g. below the distance
    // threshold), even a one-pixel move across an edge must supersede the hit.
    if (m_targetMode == TargetMode::Element && generationBeforeMove == m_elementGeneration &&
        !m_selectionManager->hasActiveSelection() &&
        event->buttons() == Qt::NoButton) {
        if (!m_inputState.highlightedWindowRect.contains(event->pos())) {
            updateWindowDetection(event->pos());
        } else {
            cancelElementProbe();
            m_elementTimer->start();
        }
    }
#endif
    updateShortcutHintsHoverVisibilityDuringSelection(event->pos());
    m_lastMagnifierRect = m_inputHandler->lastMagnifierRect();
}

void RegionSelector::mouseReleaseEvent(QMouseEvent* event)
{
    if (cutoutBusy()) {
        event->accept();
        return;
    }
    if (m_exportInProgress) {
        event->ignore();
        return;
    }
    if (forwardToolbarMouseEvent(event)) {
        return;
    }

    const bool releasedOverFloatingUi =
        isGlobalPosOverFloatingUi(event->globalPosition().toPoint());
    if (event->button() == Qt::LeftButton && !releasedOverFloatingUi &&
        !m_quickPinMode && !m_quickOCRMode &&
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
}

void RegionSelector::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (cutoutBusy()) {
        event->accept();
        return;
    }
    if (m_quickOCRMode) return;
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

    if (m_toolManager && !m_toolManager->isDrawing() &&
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
    if (m_exportInProgress || cutoutBusy()) {
        event->ignore();
        return;
    }

    maybeDismissShortcutHintsAfterSelectionCompleted();

    if (stepFocusLevel(event)) {
        event->accept();
        return;
    }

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
        m_inputState.showSubToolbar;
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
    if (repeatedCaptureAction(event)) {
        event->accept();
        return;
    }
    if (cutoutBusy()) {
        if (event->key() == Qt::Key_Escape) cancelCutout();
        else if (event->key() == Qt::Key_Comma || event->key() == Qt::Key_Period
                 || (event->key() >= Qt::Key_Left && event->key() <= Qt::Key_Down))
            rejectFrozenChange();
        event->accept();
        return;
    }
    // The floating toolbar doesn't take focus. Route its menu key through the host.
    if (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier
        && m_qmlToolbar && m_qmlToolbar->isVisible() && !m_toolbarViewModel->suggestedTools().isEmpty()
        && !(m_textEditor && m_textEditor->isEditing())) {
        event->accept();
        if (!event->isAutoRepeat())
            emit m_toolbarViewModel->suggestionsRequested();
        return;
    }
    // Quick OCR has one outcome, so the capture shortcuts (Enter, Ctrl+C,
    // arrows...) must not copy an image or pin over it. Escape still cancels
    // and F6 still cycles the detection target on Windows.
    if (m_quickOCRMode && event->key() != Qt::Key_Escape && event->key() != Qt::Key_F6) {
        event->accept();
        return;
    }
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

#ifdef Q_OS_WIN
    if (event->key() == Qt::Key_F6 && !event->modifiers() && !m_historyReplayActive &&
        !m_selectionManager->hasActiveSelection() && m_windowDetector && m_windowDetector->isEnabled() &&
        QApplication::mouseButtons() == Qt::NoButton) {
        if (!event->isAutoRepeat()) cycleTargetMode();
        event->accept();
        return;
    }
#endif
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
    if (m_selectionManager->isComplete() && m_multiSelection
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
            m_inputState.isDrawing = m_toolManager->isDrawing();
            event->accept();
            return;
        }

        // Then Esc ends a group selection (#370) instead of leaving capture.
        if (m_multiSelection && m_multiSelection->handleKey(event)) {
            requestCaptureSceneUpdate();
            event->accept();
            return;
        }

        emit selectionCancelled();
        close();
    }
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (m_selectionManager->isComplete()) {
            finishSelection();
        }
        else if (m_hasPreservedSelection) {
            finishPreservedSelection();
        }
    }
    else if (event->matches(QKeySequence::Copy)) {
        if (m_selectionManager->isComplete()) {
            copyToClipboard();
        }
    }
    else if (event->matches(QKeySequence::Save)) {
        if (m_selectionManager->isComplete()) {
            saveToFile();
        }
    }
    else if (event->key() == Qt::Key_I && !event->modifiers()
             && m_toolOptionsViewModel->showColorSection()) {
        startColorPick();
    }
    else if (event->key() == Qt::Key_Shift) {
        // Switch RGB/HEX color format display (only while a color companion is shown)
        if (shouldShowMagnifier()) {
            m_magnifierPanel->toggleColorFormat();
            syncMagnifierOverlay();
            update();
        }
    }
    else if (event->key() == Qt::Key_C && m_magnifierEnabled && !m_selectionManager->isComplete()) {
        // Copy color to clipboard (only when selection not complete)
        // The paint event for the latest move may still be queued.
        m_magnifierPanel->preWarmCache(m_inputState.currentPoint, m_backgroundPixmap);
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
    else if (m_selectionManager->isComplete()
             && m_styleEditor && m_styleEditor->handleZOrderKey(event)) {
        requestCaptureSceneUpdate();
    }
    else if (event->matches(QKeySequence::Undo)) {
        if (m_selectionManager->isComplete() && m_annotationLayer->canUndo()) {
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
        if (m_selectionManager->isComplete() && m_annotationLayer->selectedIndex() >= 0) {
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
    if (m_beautifyEditor) m_beautifyEditor->hide();
    if (m_exportInProgress) {
        event->ignore();
        return;
    }

    m_isClosing = true;
    m_cursorConfinement->release();
    if (cutoutFrozen()) setCutoutState(CutoutState::Off);
    m_pausedForSettings = false;
    m_inputHandler->setBoundarySnapSource({}, 1.0);
    resetFocusLevels();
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
        this, CursorContext::Override, CursorStyleCatalog::instance().regionSelectionCursor());

    // After initialization stabilizes, transition to normal Tool context.
    // This allows normal state-driven cursor updates to work properly.
    QTimer::singleShot(100, this, [this]() {
        if (!m_isClosing) {
            CursorManager::instance().popCursorForWidget(this, CursorContext::Override);
            setToolCursor();
        }
    });
}

bool RegionSelector::eventFilter(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool escape = key->key() == Qt::Key_Escape;
        // Escape also reaches this application filter through the native window.
        // Leave keys owned by dialogs and inline editors with those controls.
        if ((obj == this || escape) && repeatedCaptureAction(key)) {
            return !m_isClosing && !hasBlockingTransientUiOpen() && !m_textEditor->isEditing();
        }
        if (escape && !m_pausedForSettings && cancelCutout()) return true;
    }
    if (m_isClosing || m_awaitingFrame) {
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

    if (event->type() == QEvent::MouseButtonPress
        || (obj == this && event->type() == QEvent::WindowDeactivate)) {
        if (m_regionControlViewModel) m_regionControlViewModel->clearKeyboardFocus();
        if (m_qmlSubToolbar) m_qmlSubToolbar->clearKeyboardFocus();
        if (m_qmlToolbar) m_qmlToolbar->clearKeyboardFocus();
    }
    if (obj == this && event->type() == QEvent::KeyPress && !m_quickOCRMode
        && !m_exportInProgress && !(m_textEditor && m_textEditor->isEditing()) && !hasBlockingTransientUiOpen()
        && m_qmlToolbar) {
        auto* controls = m_regionControlPanel && m_regionControlPanel->isVisible() && m_selectionManager->isComplete()
            ? m_regionControlViewModel : nullptr;
        if (m_qmlToolbar->handleNavigationKey(static_cast<QKeyEvent*>(event), m_qmlSubToolbar.get(), controls))
            return true;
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

            // The window gets Esc before the widget's key routing above, so
            // leave keyboard navigation here instead of ending the capture.
            const bool navigatingToolbar = (m_qmlToolbar && m_qmlToolbar->hasKeyboardFocus())
                || (m_qmlSubToolbar && m_qmlSubToolbar->hasKeyboardFocus())
                || (m_regionControlViewModel && m_regionControlViewModel->hasKeyboardFocus());
            if (navigatingToolbar) {
                if (m_regionControlViewModel) m_regionControlViewModel->clearKeyboardFocus();
                if (m_qmlToolbar) m_qmlToolbar->clearKeyboardFocus();
                if (m_qmlSubToolbar) m_qmlSubToolbar->clearKeyboardFocus();
                return true;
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
                m_inputState.isDrawing = m_toolManager->isDrawing();
                return true; // Event handled, don't close
            }

            if (m_multiSelection && m_multiSelection->handleKey(keyEvent)) {
                requestCaptureSceneUpdate();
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
        if (testAttribute(Qt::WA_WState_InPaintEvent)) {
            // Showing the toolbar while painting can deliver this event.
            // Closing now would destroy the window that is being painted.
            QTimer::singleShot(0, this, [this]() {
                if (!m_isClosing && !m_exportInProgress && !hasBlockingTransientUiOpen()) {
                    emit selectionCancelled();
                    close();
                }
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
    if (cutoutBusy()) return;
    if (m_isClosing || m_exportInProgress || m_ocrInProgress) {
        return;
    }
    if (!m_selectionManager->isComplete()) {
        // Quick OCR has no toolbar to fall back to: a release that produced
        // no selection (the screen went away) must not leave the overlay idle.
        if (m_quickOCRMode) {
            qWarning() << "RegionSelector: Quick OCR selection unavailable";
            finishQuickOCR(tr("Failed to process selected region"));
        }
        return;
    }

    recordQuickOCRStage("QuickOCR.selectionFinished");
    if (!m_ocrRunnerOverride && !ensureOCRManager()) {
        qWarning() << "RegionSelector: OCR requested but no OCR engine is available";
        if (m_quickOCRMode) finishQuickOCR(tr("OCR is unavailable"));
        return;
    }
    m_ocrInProgress = true;
    ensureLoadingSpinner()->start();
    update();
    m_recognition->requestText([this](const OCRResult& result, const QPixmap& pixels) {
        if (!m_isClosing) onOCRComplete(result, pixels);
    });
}

void RegionSelector::finishQuickOCR(const QString& error)
{
    if (m_isClosing) return;
    // Log only the failure category at the call site, never engine diagnostics.
    close();
    if (!error.isEmpty()) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Error, tr("OCR"), error);
    }
}

void RegionSelector::onOCRComplete(const OCRResult& result, const QPixmap& source)
{
    m_ocrInProgress = false;
    if (m_loadingSpinner && !m_qrCodeInProgress && !m_exportInProgress) {
        m_loadingSpinner->stop();
    }

    const bool showEditor = OCRSettingsManager::instance().behavior() == OCRBehavior::ShowEditor;
    // Native OCR often finds nothing in vertical CJK text; the editor still
    // opens so the vertical retry stays reachable.
    if (showEditor && !source.isNull() && result.error == ocrNoTextDetectedError()) {
        showOCRResultDialog(result, source);
        return;
    }

    if (result.success && !result.text.isEmpty() && (!m_quickOCRMode || !result.text.trimmed().isEmpty())) {
        if (showEditor) {
            showOCRResultDialog(result, source);
            return;  // Dialog will handle the rest
        }

        QClipboard* clipboard = QGuiApplication::clipboard();
        clipboard->setText(result.text);
        // setText reports nothing; another process can hold the clipboard.
        if (!sameTextIgnoringLineEndings(clipboard->text(), result.text)) {
            qWarning() << "RegionSelector: OCR text did not reach the clipboard";
            const QString copyError = tr("Failed to copy text to clipboard");
            if (m_quickOCRMode) {
                finishQuickOCR(copyError);
                return;
            }
            m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
                copyError, m_selectionManager->selectionRect());
            update();
            return;
        }
        if (m_quickOCRMode) {
            recordQuickOCRStage("QuickOCR.copied");
            const QString feedback = tr("Copied %1 characters").arg(result.text.length());
            finishQuickOCR();
            SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Success,
                tr("OCR"), feedback, SnapTray::QmlToast::kDefaultDurationMs,
                SnapTray::QmlToast::Announcement::Assertive);
            return;
        }
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Success,
            tr("Copied %1 characters").arg(result.text.length()),
            m_selectionManager->selectionRect());
    }
    else {
        const bool noText = result.error.isEmpty() || result.error == ocrNoTextDetectedError();
        const QString msg = noText ? tr("No text found") : tr("Failed to process selected region");
        if (!noText)
            qWarning() << "RegionSelector: OCR engine failure";
        if (m_quickOCRMode) {
            finishQuickOCR(msg);
            return;
        }
        m_selectionToast->showNearRect(SnapTray::QmlToast::Level::Error,
            msg, m_selectionManager->selectionRect());
    }

    update();
}

void RegionSelector::showOCRResultDialog(const OCRResult& result, const QPixmap& source)
{
    auto* vm = new OCRResultViewModel(this);
    vm->setOCRResult(result, m_recognition->analysisFor(result));
    if (!m_quickOCRMode) m_recognition->followResult(vm);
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
        if (!m_quickOCRMode) restoreAfterDialogCancelled();
    });

    if (m_quickOCRMode) {
        // The editor is the only output here: a dialog that cannot load must
        // not look like the user closing it.
        if (!dialog->prepare()) {
            dialog->deleteLater();
            qWarning() << "RegionSelector: OCR editor unavailable";
            finishQuickOCR(tr("Failed to open OCR editor"));
            return;
        }
        connect(dialog, &SnapTray::QmlDialog::closed, this, [this] { finishQuickOCR(); });
    }
    dialog->showCenteredOnScreen(m_currentScreen.data());
    recordQuickOCRStage("QuickOCR.editorShown");
}

void RegionSelector::performQRCodeScan()
{
    if (cutoutBusy()) return;
    if (m_isClosing || m_exportInProgress || m_qrCodeInProgress || !m_selectionManager->isComplete()) return;
    m_qrCodeInProgress = true;
    ensureLoadingSpinner()->start();
    update();
    m_recognition->requestCode([this](const QRDecodeResult& result, const QPixmap& pixels) {
        if (!m_isClosing)
            onQRCodeComplete(result.success, result.text, result.format, result.error, pixels);
    });
}

void RegionSelector::onQRCodeComplete(bool success, const QString& text, const QString& format, const QString& error, const QPixmap &sourceImage)
{
    m_qrCodeInProgress = false;
    if (m_loadingSpinner && !m_ocrInProgress && !m_exportInProgress) {
        m_loadingSpinner->stop();
    }

    if (success && !text.isEmpty()) {
        auto* vm = new QRCodeResultViewModel(this);
        vm->setPinActionAvailable(true);
        vm->setResult(text, format, sourceImage);
        m_recognition->followResult(vm);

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
            [this, dialog](const QPixmap& pixmap) {
                // Generated QR codes are synthetic content, so they have no source-region
                // metadata. Open the pin near the current selection instead of (0, 0).
                const QRect globalRect;
                // Not this selection's picture: no history document to continue.
                m_lastScreenshotOrigin = {};
                disableBeautify();
                m_historyReplayBeautify.reset();
                emit regionSelected(pixmap, localToGlobal(m_selectionManager->selectionRect().topLeft()), globalRect);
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

QPoint RegionSelector::localToGlobal(const QPoint& localPos) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in localToGlobal";
        return localPos;
    }
    return m_currentScreen->geometry().topLeft() + m_canvasOffset + localPos;
}

QPoint RegionSelector::globalToLocal(const QPoint& globalPos) const
{
    if (m_currentScreen.isNull()) {
        qWarning() << "RegionSelector: Screen null in globalToLocal";
        return globalPos;
    }
    return globalPos - localToGlobal(QPoint());
}

QRect RegionSelector::localToGlobal(const QRect& localRect) const
{
    return localRect.translated(localToGlobal(QPoint()));
}

QRect RegionSelector::globalToLocal(const QRect& globalRect) const
{
    return globalRect.translated(-localToGlobal(QPoint()));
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
