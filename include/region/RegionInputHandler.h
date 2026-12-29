#ifndef REGIONINPUTHANDLER_H
#define REGIONINPUTHANDLER_H

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QCursor>
#include <QTimer>
#include <functional>
#include "TransformationGizmo.h"
#include "region/RegionInputState.h"
#include "region/BoundarySnapController.h"
#include "region/SelectionStateManager.h"
#include "region/SelectionDirtyRegionPlanner.h"
#include "tools/ToolId.h"

class QMouseEvent;
class QWidget;
class AnnotationLayer;
class AnnotationSelectionController;
class ToolManager;
class InlineTextEditor;
class TextAnnotationEditor;
class UpdateThrottler;
class TextBoxAnnotation;
class EmojiStickerAnnotation;
class ShapeAnnotation;
class ArrowAnnotation;
class PolylineAnnotation;

/**
 * @brief Handles mouse input for RegionSelector.
 *
 * Processes mouse press, move, and release events, delegating to
 * appropriate handlers for selection, annotation, and UI interaction.
 * Uses signals for operations that require RegionSelector context.
 */
class RegionInputHandler : public QObject
{
    Q_OBJECT

public:
    enum class ReleaseTarget {
        Canvas,
        FloatingUi
    };

    explicit RegionInputHandler(QObject* parent = nullptr);

    // Dependency injection
    void setSelectionManager(SelectionStateManager* manager);
    void setAnnotationLayer(AnnotationLayer* layer);
    // Multi-object selection input (#370); owned by the host.
    void setMultiSelectionController(AnnotationSelectionController* controller) { m_multiSelection = controller; }
    void setToolManager(ToolManager* manager);
    void setTextEditor(InlineTextEditor* editor);
    void setTextAnnotationEditor(TextAnnotationEditor* editor);
    void setUpdateThrottler(UpdateThrottler* throttler);
    void setParentWidget(QWidget* widget);
    void setSharedState(RegionInputState* state);
    void setMagnifierVisibilityProvider(std::function<bool()> provider);
    void setSelectionPreviewOverlayActiveProvider(std::function<bool()> provider);
    void setFloatingUiHoverProvider(std::function<bool()> provider);
    void setSelectionMoveExtensionProvider(std::function<bool(const QPoint&)> provider);

    // Reset dirty tracking state (call when starting a new capture)
    void resetDirtyTracking();
    void setBoundarySnapSource(const QImage& image, qreal dpr);
    const BoundarySnapIndex& boundaryIndex() const { return m_boundarySnap.index(); }
    void setBoundarySnapAllowed(bool allowed);
    bool handleBoundarySnapKey(int key, bool pressed, bool autoRepeat = false,
                               Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    bool cancelSelectionResize();

    // Event handlers (called from RegionSelector)
    void handleMousePress(QMouseEvent* event, const QRect& focusTarget = {});
    // A press over a detected window that is neither a click nor a drag yet.
    bool hasPendingWindowClick() const { return m_pendingWindowClickActive; }
    bool hasPendingFocusClick() const { return m_pendingWindowClickActive && m_focusClick; }
    void handleMouseMove(QMouseEvent* event);
    void handleMouseRelease(QMouseEvent* event,
                            ReleaseTarget target = ReleaseTarget::Canvas);
    void syncHoverCursorAt(const QPoint& pos);

    // State accessors
    QPoint currentPoint() const { return m_state ? m_state->currentPoint : QPoint(); }
    QPoint startPoint() const { return m_startPoint; }
    bool isDrawing() const { return m_state && m_state->isDrawing; }
    bool isManipulatingAnnotation() const;
    // Escape or right-click during a drag of an existing annotation (#237):
    // puts it back without an undo step. Returns true if one was in progress.
    bool cancelAnnotationManipulation();
    QRect lastMagnifierRect() const { return m_lastMagnifierRect; }

signals:
    void toolCursorRequested();
    void currentPointUpdated(const QPoint& point);

    // Repaint requests
    void updateRequested();
    void updateRequested(const QRect& rect);

    // Action requests (need RegionSelector context)
    void toolbarClickRequested(int buttonId);
    void windowDetectionRequested(const QPoint& pos);
    void selectionFinished();
    void fullScreenSelectionRequested();

    // State change notifications
    void drawingStateChanged(bool isDrawing);
    void detectionCleared(const QRect& previousHighlightRect, bool selectionTransition);
    void selectionCancelledByRightClick();

private:
    // Mouse press helpers
    bool handleTextEditorPress(const QPoint& pos);
    bool handleEmojiStickerAnnotationPress(const QPoint& pos);
    bool handleArrowAnnotationPress(const QPoint& pos);
    bool handleAnnotationToolPress(const QPoint& pos);
    bool handleSelectionToolPress(const QPoint& pos);
    void handleNewSelectionPress(const QPoint& pos, const QRect& focusTarget = {});
    void handleRightButtonPress();

    // Mouse move helpers
    bool handleTextEditorMove(const QPoint& pos);
    void releaseTextEditorMoveCursor();
    bool handleEmojiStickerMove(const QPoint& pos);
    bool handleArrowAnnotationMove(const QPoint& pos);
    void handleWindowDetectionMove(const QPoint& pos);
    void clearDetectionAndNotify(bool selectionTransition = false);
    bool updateSelectionGesture(const QPoint& pos);
    bool boundarySnapEligible() const;
    void clearPendingWindowClick();
    void handleAnnotationMove(const QPoint& pos);
    void handleAnnotationMove(const QPointF& pos);
    void handleHoverMove(const QPoint& pos, Qt::MouseButtons buttons);
    void handleThrottledUpdate();
    void updateDragFramePump();
    void onDragFrameTick();
    QPoint currentCursorLocalPos() const;

    // Mouse release helpers
    bool handleTextEditorRelease(const QPoint& pos);
    bool handleEmojiStickerRelease(const QPoint& pos);
    bool handleArrowAnnotationRelease(const QPoint& pos);
    void handleSelectionRelease();
    void handleAnnotationRelease();

    // Annotation helpers
    void startAnnotation(const QPoint& pos);
    void startAnnotation(const QPointF& pos);
    void updateAnnotation(const QPoint& pos);
    void updateAnnotation(const QPointF& pos);
    void finishAnnotation();
    void beginSelectionDrag();
    void clearSelectionDrag();

    // Selection helpers
    SelectionStateManager::ResizeHandle determineHandleFromOutsideClick(
        const QPoint& pos, const QRect& sel) const;
    void adjustEdgesToPosition(const QPoint& pos, SelectionStateManager::ResizeHandle handle);

    // Utility
    TextBoxAnnotation* getSelectedTextAnnotation() const;
    EmojiStickerAnnotation* getSelectedEmojiStickerAnnotation() const;
    ShapeAnnotation* getSelectedShapeAnnotation() const;
    ArrowAnnotation* getSelectedArrowAnnotation() const;
    bool isAnnotationTool(ToolId tool) const;
    RegionInputState& state();
    const RegionInputState& state() const;

    // Dependencies (non-owning pointers)
    SelectionStateManager* m_selectionManager = nullptr;
    AnnotationLayer* m_annotationLayer = nullptr;
    AnnotationSelectionController* m_multiSelection = nullptr;
    ToolManager* m_toolManager = nullptr;
    InlineTextEditor* m_textEditor = nullptr;
    // True while hovering a confirm-mode text editor set InputState::Moving.
    bool m_textEditorMoveCursorActive = false;
    TextAnnotationEditor* m_textAnnotationEditor = nullptr;
    UpdateThrottler* m_updateThrottler = nullptr;
    QWidget* m_parentWidget = nullptr;
    RegionInputState* m_state = nullptr;
    std::function<bool()> m_shouldRenderMagnifier;
    std::function<bool()> m_isSelectionPreviewOverlayActive;
    std::function<bool()> m_isFloatingUiHovered;
    std::function<bool(const QPoint&)> m_isSelectionMoveExtensionAt;

    BoundarySnapController m_boundarySnap;
    bool m_boundarySnapAllowed = true;
    bool m_snapKeyHeld = false;

    // State
    QPoint m_startPoint;
    QPoint m_lastWindowDetectionPos;
    QPoint m_pendingWindowClickStartPos;
    QPoint m_lastCrosshairPoint;  // Previous pointer position (retained for repaint tracking state)
    QRect m_pendingWindowClickRect;
    QRect m_lastSelectionRect;
    bool m_dirtyTrackingInitialized = false;
    QRect m_lastMagnifierRect;
    QRect m_lastToolbarRect;
    bool m_pendingWindowClickActive = false;
    bool m_focusClick = false;
    QPointF m_lastToolEventPos;

    // Emoji sticker transformation state
    bool m_isEmojiDragging = false;
    bool m_isEmojiScaling = false;
    bool m_isEmojiRotating = false;
    GizmoHandle m_activeEmojiHandle = GizmoHandle::None;
    QPoint m_emojiDragStart;
    qreal m_emojiStartScale = 1.0;
    qreal m_emojiStartDistance = 0.0;
    QPointF m_emojiStartCenter;
    qreal m_emojiStartRotation = 0.0;
    qreal m_emojiStartAngle = 0.0;

    // Arrow annotation transformation state
    bool m_isArrowDragging = false;
    GizmoHandle m_activeArrowHandle = GizmoHandle::None;
    QPoint m_arrowDragStart;

    // Polyline annotation transformation state
    bool m_isPolylineDragging = false;
    int m_activePolylineVertexIndex = -1; // -1 for body move, >= 0 for vertex move
    QPoint m_polylineDragStart;

    // Utility
    PolylineAnnotation* getSelectedPolylineAnnotation() const;
    bool handlePolylineAnnotationPress(const QPoint& pos);
    bool handlePolylineAnnotationMove(const QPoint& pos);
    bool handlePolylineAnnotationRelease(const QPoint& pos);

    // Keyboard modifiers from current event (for angle snapping)
    Qt::KeyboardModifiers m_currentModifiers = Qt::NoModifier;

    // Constants
    static constexpr int WINDOW_DETECTION_MIN_DISTANCE_SQ = 64;  // 8px threshold squared (improved for high-DPI)
    static constexpr int WINDOW_CLICK_MAX_DISTANCE_SQ = 64;      // 8px drift still counts as click

    // Drag smoothing / repaint planning
    SelectionDirtyRegionPlanner m_dirtyRegionPlanner;
    QTimer m_dragFrameTimer;
};

#endif // REGIONINPUTHANDLER_H
