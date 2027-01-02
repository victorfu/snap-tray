#ifndef REGIONSELECTOR_H
#define REGIONSELECTOR_H

#include <QWidget>
#include <QImage>
#include <QMetaObject>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QRegion>
#include <QColor>
#include <QSettings>
#include <QPointer>
#include <memory>
#include <optional>
#include <functional>

#include "annotations/AnnotationLayer.h"
#include "annotations/ShapeAnnotation.h"
#include "annotations/LineStyle.h"
#include "annotations/MosaicBlurType.h"
#include "annotations/StepBadgeAnnotation.h"
#include "tools/ToolId.h"
#include "InlineTextEditor.h"
#include "WindowDetector.h"
#include "pinwindow/ForegroundCutoutRunner.h"
#include "region/RegionExportManager.h"
#include "region/CapturePerfRecorder.h"
#include "LoadingSpinnerRenderer.h"
#include "TransformationGizmo.h"
#include "TextFormattingState.h"
#include "annotation/AnnotationHostAdapter.h"
#include "history/HistoryStore.h"
#include "capture/ScreenshotOrigin.h"
#include "sync/DeviceSyncController.h"
#include "tools/ToolId.h"
#include "tools/ToolManager.h"
#include "region/SelectionStateManager.h"
#include "region/MagnifierPanel.h"
#include "region/UpdateThrottler.h"
#include "region/TextAnnotationEditor.h"
#include "region/ShapeAnnotationEditor.h"
#include "region/RegionInputState.h"
#include "settings/RegionCaptureSettingsManager.h"

class QScreen;
class RegionToolbarViewModel;
class PinToolOptionsViewModel;
class AnnotationStyleEditor;
class AnnotationSelectionController;
class ColorPickOverlay;
struct ColorPickSource;
namespace SnapTray {
class CursorConfinement;
struct HistoryReplayDocument;
class InlineBeautify;
class QmlBeautifyPanel;
class QmlFloatingToolbar;
class QmlFloatingSubToolbar;
class QmlOverlayPanel;
class QmlEmojiPickerPopup;
class QmlDialog;
}

namespace snaptray {
namespace colorwidgets {
class ColorPickerDialogCompat;
}
}
class QCloseEvent;
class QResizeEvent;
class QFutureWatcherBase;
class OCRManager;
class RecognitionSession;
class TextLineGeometryCache;
struct OCRResult;
class QRCodeManager;
class QTimer;
class RegionPainter;
class RegionInputHandler;
class RegionToolbarHandler;
class RegionSettingsHelper;
class MagnifierOverlay;
class SelectionPreviewOverlay;
class SelectionDimmingOverlay;
class StaticCaptureBackgroundWindow;
class CaptureChromeWindow;
class AnnotationContext;
class CaptureShortcutHintsOverlay;
class RegionControlViewModel;
namespace SnapTray { class QmlToast; }

// ShapeType and ShapeFillMode are defined in annotations/ShapeAnnotation.h

class RegionSelector : public QWidget, public AnnotationHostAdapter
{
    Q_OBJECT

    friend class tst_RegionSelectorSubToolbar;
    friend class tst_RegionSelectorTransientUiCancelGuard;
    friend class TestRegionSelectorStyleSync;
    friend class tst_RegionSelectorQuickOCR;
    friend class RegionSelectorTestAccess;

public:
    explicit RegionSelector(QWidget *parent = nullptr);
    ~RegionSelector();

    // Call while the frame for initializeForScreen() is still being copied.
    // With detached capture windows, does work that show() and the first
    // selection would otherwise wait for, one step at a time while keepGoing()
    // is true. Nothing becomes visible and skipped steps happen on demand.
    // Application events are ignored until initializeForScreen(): closing the
    // popup that was captured must not count as this selector losing focus.
    void prepareHiddenWindows(QScreen *screen, bool includeToolbar,
                              const std::function<bool()> &keepGoing);

    // Call right after show(), before activating. This window is translucent:
    // until its first paint, clicks go through it to whatever is underneath,
    // and the first activation in a process can take 100 ms. No-op without
    // detached capture windows.
    void paintShownWindowsNow();

    // 初始化指定螢幕的截圖 (由 CaptureManager 調用)
    void initializeForScreen(QScreen *screen, const QPixmap &preCapture = QPixmap());

    // 初始化指定螢幕並使用預設區域 (用於錄影取消後返回、全螢幕截圖編輯)
    void initializeWithRegion(QScreen *screen,
                              const QRect &region,
                              const QPixmap &preCapture = QPixmap());

    // 設置 Quick Pin 模式 (選擇區域後直接 pin，不顯示 toolbar)
    void setQuickPinMode(bool enabled);
    // Quick OCR 模式 (放開後直接辨識文字，不顯示 toolbar)。單向開啟，
    // 必須在首次顯示前呼叫：進入提示與效能計時都從這裡排程。
    void setQuickOCRMode();
    void setPostCaptureActionsEnabled(bool enabled) { m_postCaptureActionsEnabled = enabled; }
    bool postCaptureActionsEnabled() const { return m_postCaptureActionsEnabled; }
    quint64 postCaptureSaveCopyRequest() const { return m_postCaptureSaveCopyRequest; }

    // Control whether capture shortcut hints are shown on entry.
    void setShowShortcutHintsOnEntry(bool enabled);

#ifdef Q_OS_MACOS
    bool restoreCaptureWindow();
#endif
    // The capture hotkey was pressed while the selector is open: bring it back on this screen.
    void returnToCapture(QScreen* screen);
    // Switch capture context to another screen while selector is active.
    // Returns false when the selector stays where it was.
    bool switchToScreen(QScreen *screen, bool preserveCompletedSelection = true);
    void deferScreenSwitchUntilCursorReturns() { m_waitForCursorOnCaptureScreen = true; }
    bool beginHistoryReplay(const QString& entryId);
    // For the pin made from this selection (#344): the history entry holding
    // its document, and the Beautify settings of the replayed entry it
    // continues from. Empty when the pinned picture is not this selection.
    QString lastRecordedHistoryEntryId() const { return m_lastScreenshotOrigin.id; }
    const ScreenshotOrigin& lastScreenshotOrigin() const { return m_lastScreenshotOrigin; }
    const QPixmap& pinBase() const { return m_pinBase; }
    auto takePinItems() { return std::move(m_pinItems); }
    std::optional<BeautifySettings> activeAppearance() const;
    std::optional<BeautifySettings> historyReplayBeautify() const { return m_historyReplayBeautify; }

    // Check if selection is complete (for external queries)
    bool isSelectionComplete() const;
    bool hasPendingExport() const { return m_saveDialogOpen || m_exportInProgress; }
    bool isPausedForSettings() const { return m_pausedForSettings; }
    void setPausedForSettings(bool paused);
    // An open result dialog gets the keyboard instead of the capture under it.
    void takeKeyboard();

    void setWindowDetector(WindowDetector *detector);
    void setCaptureTimeline(const snaptray::region::CaptureTimeline& timeline);
    void refreshWindowDetectionAtCursor();

    // Restore the region selection crosshair (called after show and on focus/enter events)
    void ensureCrossCursor();

    const QPixmap& backgroundPixmap() const { return m_backgroundPixmap; }
signals:
    void regionSelected(const QPixmap &screenshot, const QPoint &globalPosition, const QRect &globalRect);
    void selectionCancelled();
    // The user is back in the capture after a dialog, Settings, a failed export or the hotkey.
    void captureResumed();
    void delayedCaptureRequested(int seconds, QScreen* screen, const QRect& localRegion);
    void saveRequested(const QPixmap &screenshot);
    void saveCompleted(const QPixmap &screenshot, const QString &filePath);
    void saveFailed(const QString &filePath, const QString &error);
    void copyRequested(const QPixmap &screenshot);

protected:
#ifdef Q_OS_MACOS
    bool event(QEvent* event) override;
#endif
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent* event) override;
    void enterEvent(QEnterEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    bool cancelSelectionResizeGesture();
    // AnnotationHostAdapter implementation
    QWidget* annotationHostWidget() const override;
    AnnotationLayer* annotationLayerForContext() const override;
    InlineTextEditor* inlineTextEditorForContext() const override;
    TextAnnotationEditor* textAnnotationEditorForContext() const override;
    void onContextColorSelected(const QColor& color) override;
    void onContextMoreColorsRequested() override;
    void onContextLineWidthChanged(int width) override;
    void onContextArrowStyleChanged(LineEndStyle style) override;
    void onContextLineStyleChanged(LineStyle style) override;
    void onContextFontSizeDropdownRequested(const QPoint& pos) override;
    void onContextFontFamilyDropdownRequested(const QPoint& pos) override;
    void onContextTextEditingFinished(const QString& text, const QPoint& position) override;
    void onContextTextEditingCancelled() override;

    void syncMagnifierOverlay();
    void syncStaticCaptureBackgroundWindow();
    void syncCaptureChromeWindow();
    bool usesDetachedCaptureWindows() const;
    void requestCaptureSceneUpdate();
    void requestCaptureSceneUpdate(const QRect& rect);
    void requestCaptureSceneUpdate(const QRegion& region);
    QRegion hostFallbackCursorCompanionRegion() const;

    // Corner radius helpers
    void onCornerRadiusChanged(int radius);
    int effectiveCornerRadius() const;

    // Toolbar helpers
    void handleToolbarClick(ToolId tool);

    // Color and style actions
    void onColorSelected(const QColor &color);
    void onMoreColorsRequested();
    // Eyedropper (#271): picks from the frozen screenshot, not annotations.
    void startColorPick();
    ColorPickSource colorPickSource() const;
    void applyPickedColor(const QColor& color);
    void syncColorToRuntimeState(const QColor& color);
    void syncColorToAllWidgets(const QColor &color);

    // Line width callback
    void onLineWidthChanged(int width);

    // Lazy component creation
    bool canDelayCapture() const;
    void showEmojiPickerPopup();
    OCRManager* ensureOCRManager();
    void syncMarkerTextSnap();
    TextLineGeometryCache* m_markerTextCache = nullptr;
    bool m_markerTextSnapSupported = false;
    QRCodeManager* ensureQRCodeManager();
    LoadingSpinnerRenderer* ensureLoadingSpinner();

    // Step Badge size handling
    void onStepBadgeSizeChanged(StepBadgeSize size);

    // Annotation settings handlers
    void onArrowStyleChanged(LineEndStyle style);
    void onLineStyleChanged(LineStyle style);

    // Window detection
    void applyWindowTarget(const std::optional<DetectedElement>& target);
#ifdef Q_OS_WIN
    enum class TargetMode { Automatic, Element, Window, Manual };
    TargetMode m_targetMode = TargetMode::Automatic;
    QTimer* m_elementTimer = nullptr;
    quint64 m_elementGeneration = 0;
    bool m_elementBusy = false;
    bool m_elementPending = false;
    // True while the highlight is a native element hit, not a cached target.
    bool m_elementRefined = false;
    void cancelElementProbe();
    void probeElementAtCursor();
    void cycleTargetMode();
#endif
    void updateWindowDetection(const QPoint &localPos);
    bool isTransientTopLevelElementType(ElementType elementType) const;
    bool shouldKeepTopLevelWindowDetection(const QPoint &localPos) const;
    WindowDetector::QueryMode effectiveWindowDetectionQueryMode(
        const QPoint &localPos,
        WindowDetector::QueryMode requestedMode) const;
    void copyToClipboard();
    void showSendToDeviceMenu();
    void sendSelectionToDevice(const SnapTray::DeviceSyncController::SendTarget& target);
    void saveToFile();
    void finishSelection();
    void finishPendingTextEdit();
    void finalizePolylineForToolbarInteraction();

    // Cursor helpers
    void setToolCursor();
    void hideShortcutHints();
    void positionRegionControlPanel();
    void hideRegionControlPanel();
    void hideSelectionFloatingUi(bool preserveToolState);
    void updateCompletedSelectionDragUiSuppression();
    bool completedSelectionDragUiSuppressed() const;
    void applyCanvasGeometry(const QSize& logicalSize, const QPoint& canvasOffset = {});
    void maybeDismissShortcutHintsAfterSelectionCompleted();
    void updateShortcutHintsHoverVisibilityDuringSelection(const QPoint& localPos);
    void syncMagnifierEnabledFromSettings();
    static bool isPureModifierKey(int key);
    bool canNavigateHistoryReplay() const;
    void navigateHistoryReplay(int direction);
    void snapshotLiveReplaySlot();
    void restoreLiveReplaySlot();
    bool loadHistoryReplayIndex(int index);
    // Replay is validate-then-commit: SnapTray::loadHistoryReplayDocument
    // touches nothing here, and committing a loaded document cannot fail.
    void commitHistoryReplayEntry(const SnapTray::HistoryEntry& entry,
                                  SnapTray::HistoryReplayDocument& document);
    void showSelectionError(const QString& message);
    void resetHistoryForNewCapture();
    void setHistoryReplayIndex(int index);
    bool applyHistoryReplayEntry(const SnapTray::HistoryEntry& entry);
    void clearHistoryReplaySelectionState();
    void setSelectionWindowMetadata(const QString& title, const QString& ownerApp);
    void rememberLastCaptureRegion(const QRect& globalRect, QScreen* screen) const;
    void recordCaptureSession(const QPixmap& resultPixmap);
    void recordCaptureSession(const QImage& resultImage);
    struct SelectorCaptureContext;
    struct HistoryCaptureSnapshot;
    struct PendingHistorySubmission;
    struct RegionSelectorTraceProbe;
    std::optional<HistoryCaptureSnapshot> makeHistoryCaptureSnapshot(
        const QDateTime& createdAt = QDateTime::currentDateTime()) const;
    void submitPendingHistorySubmission(PendingHistorySubmission submission);
    QPixmap capturePlainSelectionPixmap() const;
    QImage capturePlainSelectionImage() const;
    void applyCaptureContext(const SelectorCaptureContext& context);
    void refreshMagnifierContext(const QPoint& cursorPos);
    void refreshMagnifierContext(const QPoint& cursorPos,
                                 const QPixmap& backgroundPixmap,
                                 qreal devicePixelRatio,
                                 bool preWarmCache);
    static SnapTray::CaptureSessionWriteRequest buildCaptureSessionWriteRequest(
        const PendingHistorySubmission& submission);

    // Initialization helpers
    void setupScreenGeometry(QScreen* screen);
    void handleCursorScreenSwitch();
    bool applyScreenSwitch(QScreen* targetScreen, const QPixmap& newBackground, bool preserveCompletedSelection);
    bool preserveCompletedSelectionSnapshot();
    void clearPreservedSelection();
    void finishPreservedSelection();
    void refreshWindowDetectorForCurrentScreen();
    void syncRegionSubToolbar(bool refreshContent);
    void resetInitialRevealState();
    void beginInitialRevealPreparation(WindowDetector::QueryMode initialQueryMode);
    void maybeStartInitialRevealWait();
    void handleInitialRevealDetectorReady();
    void handleInitialRevealTimeout();
    void syncCurrentPointToLiveCursor(bool preWarmMagnifierCache);
    void startInitialCursorBootstrapSync();
    void stopInitialCursorBootstrapSync();
    void handleInitialCursorBootstrapTick();
    void invalidateWindowHighlightTransition(const QRect& previousHighlightRect,
                                             const QRect& nextHighlightRect,
                                             bool preferFullRepaint);
    bool shouldForceFullWindowHighlightTransitionRepaint(bool preferFullRepaint) const;
    void applyInitialWindowDetection(WindowDetector::QueryMode queryMode);
    void commitInitialReveal();
    void scheduleInitialRevealRefinement();
    void refreshWindowDetectionAtCursor(WindowDetector::QueryMode queryMode);
    void updateWindowDetection(const QPoint &localPos, WindowDetector::QueryMode queryMode);

    // Screen lifecycle management
    void onScreenRemoved(QScreen *screen);
    void onScreenGeometryChanged();
    bool isScreenValid() const;

    // Annotation helpers
    bool isAnnotationTool(ToolId tool) const;
    bool shouldShowCursorCompanion() const;
    bool smartFocusEnabled() const;
    void resetFocusLevels();
    void resolveFocusLevels(QPoint cursor);
    QRect currentFocusTarget() const;
    bool focusContains(QPoint cursor) const;
    bool stepFocusLevel(QWheelEvent* event);
    bool cursorCompanionRequiresOverlay() const;
    bool shouldShowMagnifier() const;
    bool hasActiveAnnotationInteraction() const;
    QRect selectedAnnotationInteractionVisualRect() const;
    bool requestLocalizedAnnotationInteractionUpdate();
    void resetAnnotationInteractionTracking();
    void syncFloatingUiCursor();
    void paintSelectorScene(QPainter& painter, const QRegion& dirtyRegion);
    QRect currentSelectionDimensionInfoRect() const;
    void syncDetachedSelectionUiDuringPaint(const QRect& dimensionInfoRectOverride = QRect());
    void syncCompletedSelectionFloatingUi();
    void restoreDetachedSelectionFloatingUiIfNeeded();
    void syncMagnifierOverlayDuringPaint();
    void paintHostForegroundOverlays(QPainter& painter, bool detachedCaptureWindowsActive);
    void syncSelectionPreviewOverlay();
    void hideSelectionPreviewOverlays();
    void commitSelectionCompletionHandoffAfterChromePaint();
    void armDetachedWindowDeactivateGuard();
    void syncRegionControlPanelDuringPaint();
    void restoreRegionCursorAt(const QPoint& localPos);
    void hideDetachedFloatingUi();
    void restoreAfterDialogCancelled();
    bool hasBlockingTransientUiOpen() const;
    void trackBlockingDialog(SnapTray::QmlDialog* dialog);
    SnapTray::QmlDialog* createTransientDialog(const QUrl& qmlSource,
                                               QObject* viewModel,
                                               const QString& contextPropertyName);
    SnapTray::QmlEmojiPickerPopup* createEmojiPickerPopup();
    void syncSelectionToolbarHoverState(const QPoint& globalPos);
    bool forwardToolbarMouseEvent(QMouseEvent* event);
    bool isCursorOverSelectionToolbar(const QPoint& globalPos) const;
    bool isSelectionMoveHoverExtensionAt(const QPoint& localPos) const;
    bool isGlobalPosOverFloatingUi(const QPoint& globalPos) const;

    // Inline text editing handlers
    void onTextEditingFinished(const QString &text, const QPoint &position);

    // Text formatting signal handlers
    void onFontSizeDropdownRequested(const QPoint& pos);
    void onFontFamilyDropdownRequested(const QPoint& pos);
    void onFontSizeSelected(int size);
    void onFontFamilySelected(const QString& family);

    // Screen coordinate conversion helpers
    QPoint localToGlobal(const QPoint& localPos) const;
    QPoint globalToLocal(const QPoint& globalPos) const;
    QRect localToGlobal(const QRect& localRect) const;
    QRect globalToLocal(const QRect& globalRect) const;
    QRect floatingToolbarRectInLocalCoords() const;

    QPixmap m_backgroundPixmap;
    SharedPixmap m_sharedSourcePixmap;  // Shared for mosaic tool memory efficiency

    bool m_postCaptureActionsEnabled = true;
    quint64 m_postCaptureSaveCopyRequest = 0;
    RegionInputState m_inputState;
    QPointer<QScreen> m_currentScreen;
    QMetaObject::Connection m_screenGeometryConnection;
    // The screen changed or was removed during an export; cancel if the export does not finish.
    bool m_cancelAfterExport = false;
    QPoint m_canvasOffset;

    // Selection state manager
    SelectionStateManager *m_selectionManager;
    qreal m_devicePixelRatio;

    // QML toolbar (floating QQuickView windows)
    RegionToolbarViewModel* m_toolbarViewModel = nullptr;
    PinToolOptionsViewModel* m_toolOptionsViewModel = nullptr;
    AnnotationStyleEditor* m_styleEditor = nullptr;   // Qt parent owns lifetime
    std::unique_ptr<AnnotationSelectionController> m_multiSelection;   // #370
    std::unique_ptr<SnapTray::QmlFloatingToolbar> m_qmlToolbar;
    std::unique_ptr<SnapTray::QmlFloatingSubToolbar> m_qmlSubToolbar;
    QPointer<QWindow> m_forwardedToolbarPress;
    bool m_toolbarUserDragged = false;
    bool m_cursorOverSelectionToolbar = false;

    // Emoji picker (QML popup)
    SnapTray::QmlEmojiPickerPopup *m_emojiPickerPopup = nullptr;

    // Annotation layer and tool manager
    AnnotationLayer *m_annotationLayer; // Qt parent owns lifetime
    ToolManager *m_toolManager;
    StepBadgeSize m_stepBadgeSize = StepBadgeSize::Medium;

    // Selection state flags
    bool m_isClosing;
    bool m_saveDialogOpen;
    void refreshToolbarVisibility();
    bool m_toolbarRefreshPending = false;
    bool m_pausedForSettings = false;
    bool m_dropdownOpen;
    int m_openBlockingDialogCount = 0;
    QPointer<SnapTray::QmlDialog> m_blockingDialog;
    bool m_adjustingSelectionWithKeyboard = false;

    // Window detection state
    WindowDetector *m_windowDetector;
    std::optional<DetectedElement> m_detectedWindow;
    QString m_selectionWindowTitle;
    QString m_selectionOwnerApp;

    // OCR state
    OCRManager *m_ocrManager;
    RecognitionSession* m_recognition = nullptr;
    enum class CutoutState { Off, Computing, Ready };
    CutoutState m_cutoutState = CutoutState::Off;
    RegionExportManager::Cutout m_cutout;
    quint64 m_cutoutGeneration = 0;
    std::unique_ptr<SnapTray::ForegroundCutoutRunner> m_cutoutRunner;
    SnapTray::ForegroundCutout::MaskProvider m_cutoutProvider;
    bool cutoutFrozen() const { return m_cutoutState != CutoutState::Off; }
    bool cutoutBusy() const { return m_cutoutState == CutoutState::Computing; }
    void toggleCutout();
    void setCutoutState(CutoutState state);
    bool cancelCutout();
    bool rejectFrozenChange();
    void syncCutoutTools();
    RegionExportManager::PreparedExport prepareSelectionExport(bool styled = true);
    void toggleBeautify();
    void disableBeautify();
    void openBeautifyEditor();
    void returnFromBeautify();
    bool m_ocrInProgress;
    using OCRCompletion = std::function<void(const OCRResult&)>;
    // Test seam: when set, replaces OCRManager::recognizeText and no
    // OCRManager is created.
    std::function<void(const QPixmap&, const OCRCompletion&)> m_ocrRunnerOverride;
    // Started by setQuickOCRMode(); feeds the CapturePerf QuickOCR stages.
    QElapsedTimer m_quickOCRTimer;
    void recordQuickOCRStage(const char* stage) const;
    void finishQuickOCR(const QString& error = {});
    // True once a gesture, a selection or closing makes the entry hint moot.
    bool quickOCRHintSuppressed() const;
    QString quickOCRHintText() const;
    bool m_exportInProgress = false;
    LoadingSpinnerRenderer *m_loadingSpinner = nullptr;
    SnapTray::QmlToast *m_selectionToast = nullptr;

    void performOCR();
    void onOCRComplete(const OCRResult &result, const QPixmap &source = QPixmap());
    void showOCRResultDialog(const OCRResult &result, const QPixmap &source = QPixmap());

    // QR Code state
    QRCodeManager *m_qrCodeManager;
    bool m_qrCodeInProgress;

    void performQRCodeScan();
    void onQRCodeComplete(bool success, const QString &text, const QString &format, const QString &error, const QPixmap &sourceImage);

    // Inline text editing
    InlineTextEditor *m_textEditor;

    // Text annotation editor component (handles editing, transformation, formatting, dragging)
    TextAnnotationEditor *m_textAnnotationEditor;

    // Shape annotation editor component (handles transform/drag interactions).
    std::unique_ptr<ShapeAnnotationEditor> m_shapeAnnotationEditor;

    // Color picker dialog
    std::unique_ptr<snaptray::colorwidgets::ColorPickerDialogCompat> m_colorPickerDialog;
    QPointer<ColorPickOverlay> m_colorPickOverlay;

    // Startup protection - track window activation for robust deactivate handling
    int m_activationCount = 0;
    bool m_awaitingFrame = false;

    // Holds the pointer on the capture screen while the selection is dragged.
    std::unique_ptr<SnapTray::CursorConfinement> m_cursorConfinement;

    // Magnifier panel component
    MagnifierPanel* m_magnifierPanel;
    std::unique_ptr<MagnifierOverlay> m_magnifierOverlay;
    std::unique_ptr<SelectionPreviewOverlay> m_selectionPreviewOverlay;
    std::unique_ptr<SelectionDimmingOverlay> m_selectionDimmingOverlay;
    std::unique_ptr<StaticCaptureBackgroundWindow> m_staticCaptureBackgroundWindow;
    std::unique_ptr<CaptureChromeWindow> m_captureChromeWindow;
    RegionCaptureSettingsManager::CursorCompanionStyle m_cursorCompanionStyle =
        RegionCaptureSettingsManager::kDefaultCursorCompanionStyle;
    bool m_magnifierEnabled =
        m_cursorCompanionStyle == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;

    // Keep shortcut hints painter-based and in-window. A prior QML top-level
    // overlay version regressed on macOS by flashing and disappearing during
    // RegionSelector activation/screen-overlay transitions.
    enum class InitialRevealState {
        Preparing,
        ReadyToReveal,
        Revealed
    };

    bool m_showShortcutHintsOnEntry = false;
    bool m_shortcutHintsVisible = false;
    bool m_shortcutHintsTemporarilyHiddenByHover = false;
    std::unique_ptr<CaptureShortcutHintsOverlay> m_shortcutHintsOverlay;
    InitialRevealState m_initialRevealState = InitialRevealState::Revealed;
    WindowDetector::QueryMode m_initialWindowDetectionMode = WindowDetector::QueryMode::IncludeChildControls;
    QPoint m_initialRevealCursorPos;
    quint64 m_initialRevealToken = 0;
    QTimer* m_initialRevealTimer = nullptr;
    QElapsedTimer m_firstPaintTimer;
    snaptray::region::CaptureTimeline m_captureTimeline;
    QTimer* m_focusTimer = nullptr;
    std::optional<QPoint> m_focusAnchor;
    QVector<QRect> m_focusLevels;
    QRegion m_focusWindowRegion;
    int m_focusLevel = 0;
    int m_focusScroll = 0;
    QMetaObject::Connection m_initialRevealWindowListReadyConnection;

    // Update throttling component
    UpdateThrottler m_updateThrottler;

    // Dirty region tracking for partial updates
    QRect m_lastSelectionRect;  // Previous selection rect for dirty region calculation
    QRect m_lastMagnifierRect;  // Previous magnifier rect
    QRect m_hostFallbackCursorCompanionRect;    // Bounding rect of the region below
    QRegion m_hostFallbackCursorCompanionRegion;
    QPoint m_hostFallbackCursorCompanionPos;
    QRect m_hostFallbackCursorCompanionSelection;
    QRect m_lastAnnotationInteractionVisualRect;
    bool m_forceFullRepaintOnNextWindowTransition = false;
    bool m_detachedCaptureWindowsNeedFullClear = false;
    bool m_selectionCompletionHandoffPending = false;
    SelectionStateManager::State m_lastSelectionState = SelectionStateManager::State::None;
    bool m_detachedWindowDeactivateGuardPending = false;
    quint64 m_detachedWindowDeactivateGuardToken = 0;

    // Screen switch monitoring
    bool m_waitForCursorOnCaptureScreen = false;
    QTimer* m_screenSwitchTimer = nullptr;
    QTimer* m_initialCursorBootstrapTimer = nullptr;
    int m_initialCursorBootstrapTicksRemaining = 0;

    struct SelectorCaptureContext {
        QPixmap backgroundPixmap;
        qreal devicePixelRatio = 1.0;
        QPointer<QScreen> sourceScreen;
        // Set when annotations were already decoded against this capture, so
        // the selector and those annotations share one source pixmap.
        SharedPixmap sharedSourcePixmap;
    };

    struct RegionSelectorTraceProbe {
        struct PaintEventRecord {
            QRegion dirtyRegion;
            QRect boundingRect;
        };

        struct CaptureContextRecord {
            QSize backgroundPixelSize;
            QSize backgroundLogicalSize;
            qreal devicePixelRatio = 1.0;
            bool hasSourceScreen = false;
        };

        struct FloatingUiSnapshot {
            bool toolbarVisible = false;
            QRect toolbarGeometry;
            bool subToolbarVisible = false;
            QRect subToolbarGeometry;
            bool regionControlVisible = false;
            QRect regionControlGeometry;
            bool magnifierVisible = false;
            QRect magnifierGeometry;
        };

        QVector<PaintEventRecord> paintEvents;
        QStringList selectionErrors;
        QVector<CaptureContextRecord> captureContextEvents;
        QVector<QPoint> windowDetectionRequests;
        QVector<FloatingUiSnapshot> floatingUiSnapshots;
    };

    struct HistoryCaptureSnapshot {
        bool frameApplied = false;
        bool resultOnly = false;
        ScreenshotOrigin origin;
        QPixmap backgroundPixmap;
        QRect selectionRect;
        QByteArray annotationsJson;
        qreal devicePixelRatio = 1.0;
        QSize canvasLogicalSize;
        QPoint canvasOffset;
        int cornerRadius = 0;
        int maxEntries = 20;
        QDateTime createdAt;
    };

    struct PendingHistorySubmission {
        HistoryCaptureSnapshot snapshot;
        QImage resultImage;
    };

    struct HistoryLiveSlot {
        bool valid = false;
        QSize canvasLogicalSize;
        QPoint canvasOffset;
        QPixmap backgroundPixmap;
        qreal devicePixelRatio = 1.0;
        QRect selectionRect;
        QByteArray annotationsJson;
        int cornerRadius = 0;
        QString windowTitle;
        QString ownerApp;
    };

    QList<SnapTray::HistoryEntry> m_historyReplayEntries;
    HistoryLiveSlot m_historyLiveSlot;
    int m_historyReplayIndex = -1;  // -1 = current live slot
    bool m_historyReplayActive = false;
    std::unique_ptr<SnapTray::InlineBeautify> m_inlineLook;
    std::unique_ptr<SnapTray::QmlBeautifyPanel> m_beautifyEditor;
    bool m_showQuickLook = false;
    QPixmap m_pinBase;
    std::vector<std::unique_ptr<AnnotationItem>> m_pinItems;
    std::optional<BeautifySettings> m_historyReplayBeautify;
    ScreenshotOrigin m_lastScreenshotOrigin;

    // Preserve completed selection when cursor switches to another screen.
    bool m_hasPreservedSelection = false;
    QRect m_preservedGlobalSelectionRect;
    QPixmap m_preservedSelectionPixmap;
    std::optional<HistoryCaptureSnapshot> m_preservedHistorySnapshot;

    // Region control panel (QML - radius + aspect ratio)
    RegionControlViewModel* m_regionControlViewModel = nullptr;
    std::unique_ptr<SnapTray::QmlOverlayPanel> m_regionControlPanel;
    int m_cornerRadius = 0;  // Current corner radius in logical pixels


    // Quick Pin mode (select region and pin immediately, skip toolbar)
    bool m_quickPinMode = false;
    bool m_quickPinPressOnCompletedSelection = false;

    // Quick OCR mode (recognize the selection on release, then close; no toolbar)
    bool m_quickOCRMode = false;

    // Painting component
    RegionPainter* m_painter;

    // Input handling component
    RegionInputHandler* m_inputHandler;

    // Toolbar handling component
    RegionToolbarHandler* m_toolbarHandler;

    // Settings helper component
    RegionSettingsHelper* m_settingsHelper;

    // Export manager component
    RegionExportManager* m_exportManager = nullptr;

    // Shared annotation setup/signals helper
    std::unique_ptr<AnnotationContext> m_annotationContext;

    std::function<SnapTray::QmlDialog*(const QUrl&, QObject*, const QString&, QObject*)>
        m_dialogFactory;
    std::function<SnapTray::QmlEmojiPickerPopup*(QObject*)> m_emojiPickerFactory;
    std::function<std::unique_ptr<snaptray::colorwidgets::ColorPickerDialogCompat>()>
        m_colorPickerDialogFactory;
    std::function<void()> m_restoreAfterDialogCancelledHook;
    std::function<bool(const SnapTray::DeviceSyncController::SendTarget&, const QImage&)> m_sendImage =
        [](const auto& target, const QImage& image) { return SnapTray::DeviceSyncController::instance().send(target, image); };
    std::function<void(const QImage&, std::function<void(bool)>)> m_guiClipboardWriter;
    RegionSelectorTraceProbe* m_traceProbe = nullptr;
};

#endif // REGIONSELECTOR_H
