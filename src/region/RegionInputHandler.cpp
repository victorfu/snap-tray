#include "settings/AnnotationSettingsManager.h"
#include <QGuiApplication>
#include "region/RegionInputHandler.h"
#include "annotation/AnnotationSelectionController.h"
#include "region/SelectionStateManager.h"
#include "region/SelectionResizeHelper.h"
#include "region/TextAnnotationEditor.h"
#include "region/MultiRegionManager.h"
#include "region/UpdateThrottler.h"
#include "annotations/AnnotationLayer.h"
#include "annotations/TextBoxAnnotation.h"
#include "annotations/EmojiStickerAnnotation.h"
#include "annotations/ShapeAnnotation.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/PolylineAnnotation.h"
#include "cursor/CursorManager.h"
#include "tools/ToolManager.h"
#include "InlineTextEditor.h"
#include "TransformationGizmo.h"
#include "tools/ToolTraits.h"
#include "platform/WindowLevel.h"

#include <QMouseEvent>
#include <QWidget>
#include <QDebug>
#include <QApplication>
#include <QTextEdit>
#include <QCursor>
#include <QtGlobal>
#include <QtMath>

namespace {

qreal normalizeAngleDelta(qreal deltaDegrees)
{
    while (deltaDegrees > 180.0) {
        deltaDegrees -= 360.0;
    }
    while (deltaDegrees < -180.0) {
        deltaDegrees += 360.0;
    }
    return deltaDegrees;
}

bool shouldSuppressCompletedSelectionDragUi(const RegionInputState& state,
                                            const SelectionStateManager* selectionManager)
{
    return selectionManager &&
           state.completedSelectionDragUiSuppressed &&
           selectionManager->hasSelection();
}

constexpr int kLiveCursorDriftTolerancePx = 4;
} // namespace

RegionInputHandler::RegionInputHandler(QObject* parent)
    : QObject(parent)
{
    m_dragFrameTimer.setTimerType(Qt::PreciseTimer);
    m_dragFrameTimer.setInterval(SelectionDirtyRegionPlanner::kDragFrameIntervalMs);
    connect(&m_dragFrameTimer, &QTimer::timeout, this, &RegionInputHandler::onDragFrameTick);
}

bool RegionInputHandler::isManipulatingAnnotation() const
{
    return m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating ||
           m_isArrowDragging || m_isPolylineDragging ||
           (m_multiSelection && m_multiSelection->isActive());
}

void RegionInputHandler::setSelectionManager(SelectionStateManager* manager)
{
    if (m_selectionManager) disconnect(m_selectionManager, nullptr, this, nullptr);
    m_selectionManager = manager;
    if (manager) connect(manager, &SelectionStateManager::stateChanged, this,
        [this](SelectionStateManager::State state) {
            m_boundarySnap.reset();
            if (state != SelectionStateManager::State::ResizingHandle) m_snapKeyHeld = false;
        });
}

void RegionInputHandler::setBoundarySnapSource(const QImage& image, qreal dpr)
{
    m_boundarySnap.setSource(image, dpr);
    m_snapKeyHeld = false;
    if (m_selectionManager) m_selectionManager->clearSnapGuides();
}

void RegionInputHandler::setBoundarySnapAllowed(bool allowed)
{
    m_boundarySnapAllowed = allowed;
    if (!allowed) {
        m_boundarySnap.reset();
        if (m_selectionManager) m_selectionManager->clearSnapGuides();
    }
}

bool RegionInputHandler::handleBoundarySnapKey(
    int key, bool pressed, bool autoRepeat, Qt::KeyboardModifiers modifiers)
{
    if (key != Qt::Key_Alt && key != Qt::Key_S) return false;
    const bool resizing = boundarySnapEligible();
    if (key == Qt::Key_S && !resizing && pressed) return false;
    if (key == Qt::Key_S && pressed && modifiers != Qt::NoModifier) return false;
    if (autoRepeat) return resizing;
    m_currentModifiers = modifiers;
    if (key == Qt::Key_Alt) m_currentModifiers.setFlag(Qt::AltModifier, pressed);
    else m_snapKeyHeld = pressed;
    if (resizing && m_state) {
        updateSelectionGesture(state().currentPoint);
        emit updateRequested();
    }
    return resizing;
}

bool RegionInputHandler::cancelSelectionResize()
{
    if (!m_selectionManager || !m_selectionManager->isResizing() || !m_state
        || state().multiRegionMode || !m_boundarySnapAllowed) return false;
    m_boundarySnap.reset();
    m_selectionManager->cancelResizeOrMove();
    clearSelectionDrag();
    emit updateRequested();
    return true;
}

void RegionInputHandler::setAnnotationLayer(AnnotationLayer* layer)
{
    m_annotationLayer = layer;
}

void RegionInputHandler::setToolManager(ToolManager* manager)
{
    m_toolManager = manager;
}

void RegionInputHandler::setTextEditor(InlineTextEditor* editor)
{
    m_textEditor = editor;
}

void RegionInputHandler::setTextAnnotationEditor(TextAnnotationEditor* editor)
{
    m_textAnnotationEditor = editor;
}

void RegionInputHandler::setMultiRegionManager(MultiRegionManager* manager)
{
    m_multiRegionManager = manager;
}

void RegionInputHandler::setUpdateThrottler(UpdateThrottler* throttler)
{
    m_updateThrottler = throttler;
}

void RegionInputHandler::setParentWidget(QWidget* widget)
{
    m_parentWidget = widget;
}

void RegionInputHandler::setSharedState(RegionInputState* state)
{
    m_state = state;
}

void RegionInputHandler::setMagnifierVisibilityProvider(std::function<bool()> provider)
{
    m_shouldRenderMagnifier = std::move(provider);
}

void RegionInputHandler::setSelectionPreviewOverlayActiveProvider(std::function<bool()> provider)
{
    m_isSelectionPreviewOverlayActive = std::move(provider);
}

void RegionInputHandler::setFloatingUiHoverProvider(std::function<bool()> provider)
{
    m_isFloatingUiHovered = std::move(provider);
}

void RegionInputHandler::setSelectionMoveExtensionProvider(std::function<bool(const QPoint&)> provider)
{
    m_isSelectionMoveExtensionAt = std::move(provider);
}

RegionInputState& RegionInputHandler::state()
{
    Q_ASSERT(m_state != nullptr);
    return *m_state;
}

const RegionInputState& RegionInputHandler::state() const
{
    Q_ASSERT(m_state != nullptr);
    return *m_state;
}

void RegionInputHandler::resetDirtyTracking()
{
    m_lastMagnifierRect = QRect();
    m_lastCrosshairPoint = QPoint();
    m_lastSelectionRect = QRect();
    m_lastToolbarRect = QRect();
    m_pendingWindowClickActive = false;
    m_pendingWindowClickRect = QRect();
    m_pendingWindowClickStartPos = QPoint();
    m_dragFrameTimer.stop();
}

// ============================================================================
// Main Event Handlers
// ============================================================================

void RegionInputHandler::handleMousePress(QMouseEvent* event)
{
    if (!m_state) {
        qWarning() << "RegionInputHandler: Shared input state not set";
        return;
    }

    m_currentModifiers = event->modifiers();
    if (m_annotationLayer) m_annotationLayer->snapController().setInputModifiers(event->modifiers());
    m_lastToolEventPos = event->position();

    if (event->button() == Qt::LeftButton) {
        if (m_selectionManager->isComplete()) {
            // Handle inline text editing
            if (handleTextEditorPress(event->pos())) {
                return;
            }

            // Erasing must take precedence over selecting or transforming existing items.
            if (state().currentTool == ToolId::Eraser && m_toolManager) {
                m_annotationLayer->clearSelection();
                handleAnnotationToolPress(event->pos());
                emit updateRequested();
                return;
            }

            // Shift+click, a group drag, and (Selection tool, inside the
            // capture area, off its handles) a Shift+drag marquee (#370).
            // An open polyline takes its next point, Shift-constrained or not.
            if (m_multiSelection && !state().multiRegionMode
                && !(m_toolManager && m_toolManager->isDrawing())) {
                const bool marqueeAllowed = state().currentTool == ToolId::Selection
                    && m_selectionManager->selectionRect().contains(event->pos())
                    && m_selectionManager->hitTestHandle(event->pos())
                        == SelectionStateManager::ResizeHandle::None;
                if (m_multiSelection->handlePress(event->pos(), event->modifiers(), marqueeAllowed)) {
                    if (m_parentWidget) m_parentWidget->setFocus();
                    emit updateRequested();
                    return;
                }
            }

            // Finalize polyline when clicking on UI elements
            auto finalizePolylineForUiClick = [&](const QPoint& pos) {
                if (state().currentTool == ToolId::Arrow && m_toolManager->isDrawing()) {
                    m_toolManager->handleDoubleClick(pos);
                    state().isDrawing = m_toolManager->isDrawing();
                    emit drawingStateChanged(state().isDrawing);
                }
                };

            // Text interaction is centralized in TextToolHandler and stays active
            // globally (not only when Text is the current tool).
            if (m_toolManager &&
                m_toolManager->handleTextInteractionPress(event->pos(), event->modifiers())) {
                return;
            }

            // Check emoji sticker annotations
            if (handleEmojiStickerAnnotationPress(event->pos())) {
                return;
            }

            // Check arrow annotations
            if (handleArrowAnnotationPress(event->pos())) {
                return;
            }

            // Check polyline annotations
            if (handlePolylineAnnotationPress(event->pos())) {
                return;
            }

            // Check shape annotations after arrow/polyline so top-most handles win.
            if (m_toolManager &&
                m_toolManager->handleShapeInteractionPress(event->pos(), event->modifiers())) {
                return;
            }

            // Clear selection if clicking elsewhere.
            if (m_annotationLayer->selectedIndex() >= 0) {
                bool clearedSelectedEmojiInEmojiTool = false;
                if (state().currentTool == ToolId::EmojiSticker) {
                    clearedSelectedEmojiInEmojiTool =
                        dynamic_cast<EmojiStickerAnnotation*>(m_annotationLayer->selectedItem()) != nullptr;
                }
                m_annotationLayer->clearSelection();
                emit updateRequested();
                if (clearedSelectedEmojiInEmojiTool) {
                    // Keep this click for deselection only; do not place a new emoji.
                    return;
                }
            }

            // Handle annotation tool inside selection
            if (handleAnnotationToolPress(event->pos())) {
                return;
            }

            // Handle Selection tool
            if (handleSelectionToolPress(event->pos())) {
                return;
            }
        }
        else {
            // Start new selection
            handleNewSelectionPress(event->pos());
        }
        emit updateRequested();
    }
    else if (event->button() == Qt::RightButton) {
        handleRightButtonPress(event->pos());
    }
}

void RegionInputHandler::handleMouseMove(QMouseEvent* event)
{
    if (!m_state) {
        qWarning() << "RegionInputHandler: Shared input state not set";
        return;
    }

    m_currentModifiers = event->modifiers();
    if (m_annotationLayer) m_annotationLayer->snapController().setInputModifiers(event->modifiers());
    m_lastToolEventPos = event->position();
    const bool shouldPreferLiveCursor =
        event->buttons() == Qt::NoButton &&
        !m_pendingWindowClickActive &&
        !m_selectionManager->isSelecting() &&
        !m_selectionManager->isResizing() &&
        !m_selectionManager->isMoving() &&
        !state().isDrawing &&
        !isManipulatingAnnotation();
    QPoint effectivePos = event->pos();
    if (shouldPreferLiveCursor) {
        const QPoint liveCursorPos = currentCursorLocalPos();
        const int drift = (liveCursorPos - event->pos()).manhattanLength();

        // Detached floating UI can hand control back before QCursor::pos() fully
        // converges on the first host move event. In that case trust the event-local
        // position so selection hover/drag resolves against the region, not the stale
        // toolbar position.
        if (drift <= kLiveCursorDriftTolerancePx) {
            effectivePos = liveCursorPos;
        }
    }

    const QPoint previousPoint = state().currentPoint;
    state().currentPoint = effectivePos;
    if (state().currentPoint != previousPoint) {
        emit currentPointUpdated(state().currentPoint);
    }

    // Race condition recovery: mouse button was already pressed when window appeared
    // Qt doesn't fire mousePressEvent for already-pressed buttons, so we detect
    // this broken state here and synthesize the missing selection start
    if (!m_selectionManager->hasActiveSelection() &&
        !m_pendingWindowClickActive &&
        (event->buttons() & Qt::LeftButton)) {
        qDebug() << "RegionInputHandler: Recovering from race condition - "
                 << "starting selection from mouseMoveEvent";
        handleNewSelectionPress(effectivePos);
    }

    // Keep crosshair sticky during pre-selection idle.
    // System hot zones (Dock/Taskbar) may temporarily force Arrow cursor;
    // by re-applying Tool/Cross on every move in this state we restore it.
    if (!m_selectionManager->hasActiveSelection() && !state().isDrawing && m_parentWidget) {
        auto& cm = CursorManager::instance();
        cm.setHoverTargetForWidget(m_parentWidget, HoverTarget::None);
        cm.pushCursorForWidget(m_parentWidget, CursorContext::Tool, Qt::CrossCursor);
    }

    // Handle text editor in confirm mode
    if (handleTextEditorMove(effectivePos)) {
        return;
    }

    if (m_multiSelection && m_multiSelection->handleMove(effectivePos, event->buttons())) {
        if (!m_multiSelection->isActive()) syncHoverCursorAt(effectivePos);
        emit updateRequested();
        return;
    }

    if (m_toolManager &&
        m_toolManager->handleTextInteractionMove(effectivePos, event->modifiers())) {
        return;
    }

    // Handle emoji sticker dragging/scaling
    if (handleEmojiStickerMove(effectivePos)) {
        return;
    }

    if (m_toolManager &&
        m_toolManager->handleShapeInteractionMove(effectivePos, event->modifiers())) {
        return;
    }

    // Handle arrow annotation dragging/handle manipulation
    if (handleArrowAnnotationMove(effectivePos)) {
        return;
    }

    // Handle polyline annotation dragging/vertex manipulation
    if (handlePolylineAnnotationMove(effectivePos)) {
        return;
    }

    const bool selectionGesture = updateSelectionGesture(effectivePos);

    // Window detection during hover
    if (!m_pendingWindowClickActive) {
        handleWindowDetectionMove(effectivePos);
    }

    // Handle selection states
    if (!selectionGesture && state().isDrawing) {
        // Freehand tools need the sub-pixel position; effectivePos is rounded.
        handleAnnotationMove(event->position());
    }
    else if (!selectionGesture && (m_selectionManager->isComplete() ||
        (state().multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 0))) {
        handleHoverMove(effectivePos, event->buttons());
    }

    // Throttled updates
    handleThrottledUpdate();
}

void RegionInputHandler::syncHoverCursorAt(const QPoint& pos)
{
    handleHoverMove(pos, Qt::NoButton);
}

void RegionInputHandler::handleMouseRelease(QMouseEvent* event, ReleaseTarget target)
{
    if (!m_state) {
        qWarning() << "RegionInputHandler: Shared input state not set";
        return;
    }

    m_currentModifiers = event->modifiers();
    if (m_annotationLayer) m_annotationLayer->snapController().setInputModifiers(event->modifiers());
    m_lastToolEventPos = event->position();

    if (event->button() == Qt::LeftButton) {
        if (m_multiSelection && m_multiSelection->handleRelease(event->pos())) {
            syncHoverCursorAt(event->pos());
            emit updateRequested();
            return;
        }

        // Handle text editor drag release
        if (handleTextEditorRelease(event->pos())) {
            return;
        }

        if (m_toolManager &&
            m_toolManager->handleTextInteractionRelease(event->pos(), event->modifiers())) {
            return;
        }

        // Handle emoji sticker drag/scale release
        if (handleEmojiStickerRelease(event->pos())) {
            return;
        }

        if (m_toolManager &&
            m_toolManager->handleShapeInteractionRelease(event->pos(), event->modifiers())) {
            return;
        }

        // Handle arrow annotation drag/handle release
        if (handleArrowAnnotationRelease(event->pos())) {
            return;
        }

        // Handle polyline annotation drag/vertex release
        if (handlePolylineAnnotationRelease(event->pos())) {
            return;
        }

        // Apply the event's final coordinate before finishing the gesture. Do
        // not route through mouseMove's hover or annotation side effects.
        updateSelectionGesture(event->pos());
        if (m_selectionManager->isSelecting()) {
            handleSelectionRelease();
            clearSelectionDrag();
            emit updateRequested();
        }
        else if (m_pendingWindowClickActive) {
            handleSelectionRelease();
            emit updateRequested();
        }
        else if (m_selectionManager->isResizing()) {
            m_selectionManager->finishResize();
            clearSelectionDrag();
            emit updateRequested();
        }
        else if (m_selectionManager->isMoving()) {
            m_selectionManager->finishMove();
            clearSelectionDrag();
            emit updateRequested();
        }
        else if (state().isDrawing) {
            const bool cancelSingleClickPlacement =
                target == ReleaseTarget::FloatingUi &&
                (state().currentTool == ToolId::StepBadge ||
                 state().currentTool == ToolId::EmojiSticker);
            if (cancelSingleClickPlacement) {
                if (m_toolManager) {
                    m_toolManager->cancelDrawing();
                }
                state().isDrawing = false;
                emit drawingStateChanged(false);
            }
            else {
                handleAnnotationRelease();
            }
            emit updateRequested();
        }
    }
}

// ============================================================================
// Mouse Press Helpers
// ============================================================================

bool RegionInputHandler::handleTextEditorPress(const QPoint& pos)
{
    if (!m_textEditor) {
        return false;
    }

    if (!m_textEditor->isEditing()) {
        return false;
    }

    if (m_textEditor->isConfirmMode()) {
        if (!m_textEditor->contains(pos)) {
            m_textEditor->finishEditing();
            return false;
        }
        m_textEditor->handleMousePress(pos);
        return true;
    }

    // In typing mode
    if (!m_textEditor->contains(pos)) {
        if (!m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
            m_textEditor->finishEditing();
        }
        else {
            m_textEditor->cancelEditing();
        }
        return false;
    }

    return true;
}

bool RegionInputHandler::handleEmojiStickerAnnotationPress(const QPoint& pos)
{
    // First check if we're clicking on a gizmo handle of an already-selected emoji
    if (auto* emojiItem = getSelectedEmojiStickerAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(emojiItem, pos);
        if (handle != GizmoHandle::None) {
            m_isEmojiDragging = false;
            m_isEmojiScaling = false;
            m_isEmojiRotating = false;
            if (handle == GizmoHandle::Body) {
                // Start dragging
                m_isEmojiDragging = true;
                m_emojiDragStart = pos;
            m_annotationLayer->snapController().begin(m_annotationLayer, pos);
                CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Moving);
            }
            else if (handle == GizmoHandle::Rotation) {
                m_isEmojiRotating = true;
                m_activeEmojiHandle = handle;
                m_emojiStartCenter = emojiItem->center();
                m_emojiStartRotation = emojiItem->rotation();
                QPointF delta = QPointF(pos) - m_emojiStartCenter;
                m_emojiStartAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
                CursorManager::instance().setHoverTargetForWidget(
                    m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
            }
            else {
                // Start scaling (corner handles)
                m_isEmojiScaling = true;
                m_activeEmojiHandle = handle;
                m_emojiStartCenter = emojiItem->center();
                m_emojiStartScale = emojiItem->scale();
                QPointF delta = QPointF(pos) - m_emojiStartCenter;
                m_emojiStartDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
                CursorManager::instance().setHoverTargetForWidget(m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
            }
            if (m_parentWidget) {
                m_parentWidget->setFocus();
            }
            emit updateRequested();
            return true;
        }
    }

    // Check if clicking on a different emoji sticker
    int hitIndex = m_annotationLayer->hitTestEmojiSticker(pos);
    if (hitIndex < 0) {
        return false;
    }

    // Select this emoji sticker
    m_annotationLayer->setSelectedIndex(hitIndex);

    // Start dragging by default when clicking on the emoji body
    if (auto* emojiItem = getSelectedEmojiStickerAnnotation()) {
        m_isEmojiDragging = false;
        m_isEmojiScaling = false;
        m_isEmojiRotating = false;
        GizmoHandle handle = TransformationGizmo::hitTest(emojiItem, pos);
        if (handle == GizmoHandle::Body || handle == GizmoHandle::None) {
            m_isEmojiDragging = true;
            m_emojiDragStart = pos;
            m_annotationLayer->snapController().begin(m_annotationLayer, pos);
            CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Moving);
        }
        else if (handle == GizmoHandle::Rotation) {
            m_isEmojiRotating = true;
            m_activeEmojiHandle = handle;
            m_emojiStartCenter = emojiItem->center();
            m_emojiStartRotation = emojiItem->rotation();
            QPointF delta = QPointF(pos) - m_emojiStartCenter;
            m_emojiStartAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
            CursorManager::instance().setHoverTargetForWidget(
                m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
        }
        else {
            // Corner handle - start scaling
            m_isEmojiScaling = true;
            m_activeEmojiHandle = handle;
            m_emojiStartCenter = emojiItem->center();
            m_emojiStartScale = emojiItem->scale();
            QPointF delta = QPointF(pos) - m_emojiStartCenter;
            m_emojiStartDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
            CursorManager::instance().setHoverTargetForWidget(m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
        }
    }

    if (m_parentWidget) {
        m_parentWidget->setFocus();
    }
    emit updateRequested();
    return true;
}

bool RegionInputHandler::handleAnnotationToolPress(const QPoint& pos)
{
    QRect sel = m_selectionManager->selectionRect();
    const bool requiresSelectionContainment = (state().currentTool != ToolId::Text);
    const bool insideSelection = sel.contains(pos);
    if (isAnnotationTool(state().currentTool) &&
        state().currentTool != ToolId::Selection &&
        (!requiresSelectionContainment || insideSelection)) {
        startAnnotation(pos);
        return true;
    }
    return false;
}

bool RegionInputHandler::handleSelectionToolPress(const QPoint& pos)
{
    if (state().currentTool != ToolId::Selection) {
        return false;
    }

    if (state().multiRegionMode && m_multiRegionManager) {
        if (state().replaceTargetIndex >= 0) {
            handleNewSelectionPress(pos);
            emit updateRequested();
            return true;
        }

        int hitIndex = m_multiRegionManager->hitTest(pos);
        if (hitIndex >= 0) {
            m_multiRegionManager->setActiveIndex(hitIndex);
            m_selectionManager->setSelectionRect(m_multiRegionManager->regionRect(hitIndex));

            auto handle = m_selectionManager->hitTestHandle(pos);
            if (handle != SelectionStateManager::ResizeHandle::None) {
                m_lastSelectionRect = m_selectionManager->selectionRect();
                clearSelectionDrag();
                state().currentPoint = pos;
                m_selectionManager->startResize(pos, handle);
                emit updateRequested();
                return true;
            }

            const bool moveHit =
                m_selectionManager->hitTestMove(pos) ||
                (m_isSelectionMoveExtensionAt && m_isSelectionMoveExtensionAt(pos));
            if (moveHit) {
                m_lastSelectionRect = m_selectionManager->selectionRect();
                m_selectionManager->startMove(pos);
                beginSelectionDrag();
                emit updateRequested();
                return true;
            }

            return true;
        }

        // Check if clicking on active region's resize handles (handles extend outside rect)
        int activeIndex = m_multiRegionManager->activeIndex();
        if (activeIndex >= 0) {
            QRect activeRect = m_multiRegionManager->regionRect(activeIndex);
            m_selectionManager->setSelectionRect(activeRect);
            auto handle = m_selectionManager->hitTestHandle(pos);
            if (handle != SelectionStateManager::ResizeHandle::None) {
                m_lastSelectionRect = m_selectionManager->selectionRect();
                clearSelectionDrag();
                state().currentPoint = pos;
                m_selectionManager->startResize(pos, handle);
                emit updateRequested();
                return true;
            }
        }

        // In multi-region mode, clicking outside any region starts a new selection
        m_multiRegionManager->setActiveIndex(-1);
        handleNewSelectionPress(pos);
        emit updateRequested();
        return true;
    }

    auto handle = m_selectionManager->hitTestHandle(pos);
    if (handle != SelectionStateManager::ResizeHandle::None) {
        m_lastSelectionRect = m_selectionManager->selectionRect();
        clearSelectionDrag();
        state().currentPoint = pos;
        m_selectionManager->startResize(pos, handle);
        emit updateRequested();
        return true;
    }

    const bool moveHit =
        m_selectionManager->hitTestMove(pos) ||
        (m_isSelectionMoveExtensionAt && m_isSelectionMoveExtensionAt(pos));
    if (moveHit) {
        m_lastSelectionRect = m_selectionManager->selectionRect();
        m_selectionManager->startMove(pos);
        beginSelectionDrag();
        emit updateRequested();
        return true;
    }

    // Click outside - adjust edges
    QRect sel = m_selectionManager->selectionRect();
    SelectionStateManager::ResizeHandle outsideHandle = determineHandleFromOutsideClick(pos, sel);
    if (outsideHandle != SelectionStateManager::ResizeHandle::None) {
        adjustEdgesToPosition(pos, outsideHandle);
        emit updateRequested();
    }
    return true;
}

void RegionInputHandler::handleNewSelectionPress(const QPoint& pos)
{
    clearSelectionDrag();

    // Preserve the highlighted window at press time so minor pointer drift
    // still resolves as window-click instead of falling back to full screen.
    if (state().hasDetectedWindow && state().highlightedWindowRect.isValid()) {
        m_pendingWindowClickActive = true;
        m_pendingWindowClickRect = state().highlightedWindowRect;
        m_pendingWindowClickStartPos = pos;
        m_startPoint = pos;
        state().currentPoint = pos;
        return;
    }

    m_selectionManager->startSelection(pos);
    m_startPoint = pos;
    state().currentPoint = pos;
    m_lastSelectionRect = QRect();
    m_pendingWindowClickActive = false;
    m_pendingWindowClickRect = QRect();
    m_pendingWindowClickStartPos = QPoint();
}

bool RegionInputHandler::cancelAnnotationManipulation()
{
    if (m_multiSelection && m_multiSelection->cancel()) {
        emit updateRequested();
        return true;
    }
    bool cancelled = m_toolManager && m_toolManager->cancelAnnotationInteraction();
    if (m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating
        || m_isArrowDragging || m_isPolylineDragging) {
        m_isEmojiDragging = m_isEmojiScaling = m_isEmojiRotating = false;
        m_activeEmojiHandle = GizmoHandle::None;
        m_emojiStartDistance = 0.0;
        m_isArrowDragging = false;
        m_activeArrowHandle = GizmoHandle::None;
        m_isPolylineDragging = false;
        m_activePolylineVertexIndex = -1;
        cancelled = true;
    }
    // A text re-edit's gesture belongs to the inline editor, not to a drag.
    const bool reEditing = m_textAnnotationEditor && m_textAnnotationEditor->isEditing();
    if (!cancelled || reEditing) return cancelled;
    m_annotationLayer->cancelGesture();
    CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Idle);
    emit updateRequested();
    return true;
}

void RegionInputHandler::handleRightButtonPress(const QPoint& pos)
{
    // A right-click during a drag only puts the annotation back (#237).
    if (cancelAnnotationManipulation()) {
        return;
    }

    if (state().multiRegionMode && m_multiRegionManager) {
        clearSelectionDrag();
        int hitIndex = m_multiRegionManager->hitTest(pos);
        if (hitIndex >= 0) {
            m_multiRegionManager->removeRegion(hitIndex);
            int activeIndex = m_multiRegionManager->activeIndex();
            if (activeIndex >= 0) {
                m_selectionManager->setSelectionRect(m_multiRegionManager->regionRect(activeIndex));
            }
            else {
                m_selectionManager->clearSelection();
            }
            emit updateRequested();
            return;
        }
        return;
    }

    if (m_selectionManager->isResizing() || m_selectionManager->isMoving()) {
        m_boundarySnap.reset();
        m_selectionManager->cancelResizeOrMove();
        clearSelectionDrag();
        emit updateRequested();
        return;
    }

    // Cancel capture if still selecting or not yet started
    if (m_selectionManager->isSelecting() || !m_selectionManager->isComplete()) {
        clearSelectionDrag();
        m_selectionManager->clearSelection();
        m_pendingWindowClickActive = false;
        m_pendingWindowClickRect = QRect();
        m_pendingWindowClickStartPos = QPoint();
        emit selectionCancelledByRightClick();
        return;
    }

    if (m_selectionManager->isComplete()) {
        m_pendingWindowClickActive = false;
        m_pendingWindowClickRect = QRect();
        m_pendingWindowClickStartPos = QPoint();
        if (state().isDrawing) {
            state().isDrawing = false;
            emit drawingStateChanged(false);
            m_toolManager->cancelDrawing();
            emit updateRequested();
            return;
        }
        clearSelectionDrag();
        m_selectionManager->clearSelection();
        m_annotationLayer->clear();
        CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Selecting);
        emit updateRequested();
    }
}

// ============================================================================
// Mouse Move Helpers
// ============================================================================

bool RegionInputHandler::handleTextEditorMove(const QPoint& pos)
{
    if (!m_textEditor) {
        return false;
    }

    if (m_textEditor->isEditing() && m_textEditor->isConfirmMode()) {
        m_textEditor->handleMouseMove(pos);
        if (m_textEditor->contains(pos)) {
            CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Moving);
        }
        else {
            CursorManager::instance().setInputStateForWidget(m_parentWidget, InputState::Idle);
        }
        emit updateRequested();
        return true;
    }
    return false;
}


bool RegionInputHandler::handleEmojiStickerMove(const QPoint& pos)
{
    if (m_isEmojiDragging && m_annotationLayer->selectedIndex() >= 0) {
        auto* emojiItem = getSelectedEmojiStickerAnnotation();
        if (emojiItem) {
            QPoint delta = pos - m_emojiDragStart;
            m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)
            if (!m_annotationLayer->snapController().move(pos, QGuiApplication::keyboardModifiers().testFlag(Qt::AltModifier)))
                emojiItem->moveBy(delta);
            m_emojiDragStart = pos;
            emit updateRequested();
            return true;
        }
    }

    if (m_isEmojiRotating && m_annotationLayer->selectedIndex() >= 0) {
        auto* emojiItem = getSelectedEmojiStickerAnnotation();
        if (emojiItem) {
            QPointF delta = QPointF(pos) - m_emojiStartCenter;
            qreal currentAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
            qreal angleDelta = normalizeAngleDelta(currentAngle - m_emojiStartAngle);
            m_annotationLayer->ensureGesture();
            emojiItem->setRotation(m_emojiStartRotation + angleDelta);
            emit updateRequested();
            return true;
        }
    }

    if (m_isEmojiScaling && m_annotationLayer->selectedIndex() >= 0) {
        auto* emojiItem = getSelectedEmojiStickerAnnotation();
        if (emojiItem && m_emojiStartDistance > 0) {
            QPointF delta = QPointF(pos) - m_emojiStartCenter;
            qreal currentDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
            qreal scaleFactor = currentDistance / m_emojiStartDistance;
            qreal newScale = m_emojiStartScale * scaleFactor;
            // setScale already clamps to kMinScale/kMaxScale
            m_annotationLayer->ensureGesture();
            emojiItem->setScale(newScale);
            emit updateRequested();
            return true;
        }
    }

    return false;
}

void RegionInputHandler::handleWindowDetectionMove(const QPoint& pos)
{
    if (!m_selectionManager->hasActiveSelection()) {
        int dx = pos.x() - m_lastWindowDetectionPos.x();
        int dy = pos.y() - m_lastWindowDetectionPos.y();
        if (dx * dx + dy * dy >= WINDOW_DETECTION_MIN_DISTANCE_SQ) {
            emit windowDetectionRequested(pos);
            m_lastWindowDetectionPos = pos;
        }
    }
}

void RegionInputHandler::clearDetectionAndNotify(bool selectionTransition)
{
    if (!m_state) {
        return;
    }

    if (!state().hasDetectedWindow && state().highlightedWindowRect.isNull()) {
        return;
    }

    const QRect previousHighlightRect = state().highlightedWindowRect;
    state().highlightedWindowRect = QRect();
    state().hasDetectedWindow = false;
    emit detectionCleared(previousHighlightRect, selectionTransition);
}

void RegionInputHandler::handleAnnotationMove(const QPoint& pos)
{
    handleAnnotationMove(QPointF(pos));
}

void RegionInputHandler::handleAnnotationMove(const QPointF& pos)
{
    updateAnnotation(pos);

    if (state().currentTool == ToolId::Mosaic) {
        emit toolCursorRequested();
    }
}

void RegionInputHandler::handleHoverMove(const QPoint& pos, Qt::MouseButtons buttons)
{
    auto& cm = CursorManager::instance();

    // Multi-region mode cursor handling - MUST be checked FIRST and return early
    if (state().multiRegionMode && m_multiRegionManager && m_parentWidget) {
        int activeIndex = m_multiRegionManager->activeIndex();

        // Active region: only show resize cursors on 8 handles
        if (activeIndex >= 0) {
            QRect activeRect = m_multiRegionManager->regionRect(activeIndex);
            m_selectionManager->setSelectionRect(activeRect);

            // Check handles - only these show resize cursors
            auto handle = SelectionResizeHelper::hitTestHandle(activeRect, pos);
            if (handle != SelectionStateManager::ResizeHandle::None) {
                cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::ResizeHandle, static_cast<int>(handle));
                return;
            }
        }

        // Everything else in multi-region mode: reset hover and let input state control
        cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::None);
        cm.setInputStateForWidget(m_parentWidget,InputState::Selecting);
        return;
    }

    // === Single-region mode handling below ===
    // Check gizmo handles first (highest priority for selected items)
    if (auto* textItem = getSelectedTextAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(textItem, pos);
        if (handle != GizmoHandle::None) {
            cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::GizmoHandle, static_cast<int>(handle));
            return;
        }
    }

    // Check shape gizmo handles first, then fall back to the shared
    // annotation hover path used by PinWindow and ScreenCanvas.
    if (auto* shapeItem = getSelectedShapeAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(shapeItem, pos);
        if (handle != GizmoHandle::None) {
            cm.setHoverTargetForWidget(m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
            return;
        }
    }

    const auto annotationHit = CursorManager::hitTestAnnotations(
        pos,
        m_annotationLayer,
        getSelectedEmojiStickerAnnotation(),
        getSelectedArrowAnnotation(),
        getSelectedPolylineAnnotation(),
        state().currentTool != ToolId::EmojiSticker);
    if (annotationHit.hit) {
        cm.setHoverTargetForWidget(
            m_parentWidget, annotationHit.target, annotationHit.handleIndex);
        return;
    }

    if (m_annotationLayer->hitTestShape(pos) >= 0) {
        cm.setHoverTargetForWidget(m_parentWidget, HoverTarget::Annotation);
        return;
    }

    // Check resize handles for selection tool
    if (state().currentTool == ToolId::Selection) {
        auto handle = m_selectionManager->hitTestHandle(pos);
        if (handle != SelectionStateManager::ResizeHandle::None) {
            cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::ResizeHandle, static_cast<int>(handle));
            return;
        }

        // Check if hovering inside selection for move (displays SizeAllCursor)
        const bool moveHit =
            m_selectionManager->hitTestMove(pos) ||
            (m_isSelectionMoveExtensionAt && m_isSelectionMoveExtensionAt(pos));
        if (moveHit) {
            cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::SelectionBody);
            return;
        }
    }

    // No special hover target - reset and let tool cursor show
    cm.setHoverTargetForWidget(m_parentWidget,HoverTarget::None);
    emit toolCursorRequested();

    // Handle eraser tool mouse move for hover highlighting
    if (state().currentTool == ToolId::Eraser && m_toolManager) {
        m_toolManager->handleMouseMove(pos, m_currentModifiers);
    }
}

void RegionInputHandler::handleThrottledUpdate()
{
    if (!m_updateThrottler || !m_parentWidget || !m_selectionManager) {
        return;
    }

    updateDragFramePump();
    const bool selectionPreviewOverlayActive =
        m_isSelectionPreviewOverlayActive && m_isSelectionPreviewOverlayActive();

    // First frame after initialization: the initial show() painted magnifier + crosshair
    // at the initial cursor position, but m_lastMagnifierRect is still null (unset).
    // Do a full widget repaint to clear the initial content, then initialize tracking state.
    if (m_lastMagnifierRect.isNull()) {
        const bool shouldRenderMagnifier =
            !m_shouldRenderMagnifier || m_shouldRenderMagnifier();
        m_lastCrosshairPoint = state().currentPoint;
        m_lastSelectionRect = m_selectionManager->selectionRect().normalized();
        m_lastMagnifierRect = shouldRenderMagnifier
            ? m_dirtyRegionPlanner.magnifierRectForCursor(
                state().currentPoint, m_parentWidget->size())
            : QRect();
        const bool hasRenderableSelection =
            m_selectionManager->hasSelection() && m_lastSelectionRect.isValid();
        // QML toolbar and region control panel position themselves in separate windows
        m_lastToolbarRect = QRect();

        if (!selectionPreviewOverlayActive) {
            m_parentWidget->update();  // Full repaint for first frame
        }
        return;
    }

    if (selectionPreviewOverlayActive) {
        m_lastSelectionRect = m_selectionManager->selectionRect().normalized();
        m_lastMagnifierRect = QRect();
        m_lastToolbarRect = QRect();
        m_lastCrosshairPoint = state().currentPoint;
        return;
    }

    if (m_selectionManager->isSelecting() || m_selectionManager->isResizing() || m_selectionManager->isMoving()) {
        const QRect currentSelectionRect = m_selectionManager->selectionRect().normalized();
        const bool suppressFloatingUi =
            shouldSuppressCompletedSelectionDragUi(state(), m_selectionManager);
        const bool shouldRenderMagnifier =
            !m_shouldRenderMagnifier || m_shouldRenderMagnifier();
        const QRect currentMagnifierRect = (suppressFloatingUi || !shouldRenderMagnifier)
            ? QRect()
            : m_dirtyRegionPlanner.magnifierRectForCursor(state().currentPoint, m_parentWidget->size());
        QRect currentToolbarRect;
        QRect currentRegionControlRect;

        SelectionDirtyRegionPlanner::SelectionDragParams params;
        params.currentSelectionRect = currentSelectionRect;
        params.lastSelectionRect = m_lastSelectionRect;
        params.currentToolbarRect = currentToolbarRect;
        params.lastToolbarRect = m_lastToolbarRect;
        params.currentRegionControlRect = currentRegionControlRect;
        params.lastRegionControlRect = QRect();
        params.currentMagnifierRect = currentMagnifierRect;
        params.lastMagnifierRect = m_lastMagnifierRect;
        params.currentCursorPos = state().currentPoint;
        params.lastCursorPos = m_lastCrosshairPoint;
        params.viewportSize = m_parentWidget->size();
        params.devicePixelRatio = m_parentWidget ? m_parentWidget->devicePixelRatioF() : 1.0;
        params.ratioLocked = m_selectionManager && m_selectionManager->aspectRatio() > 0.0;
        params.suppressFloatingUi = suppressFloatingUi;
        params.includeMagnifier = !suppressFloatingUi && shouldRenderMagnifier;
        const QRegion dirtyRegion = m_dirtyRegionPlanner.planSelectionDragRegion(params);
        if (!dirtyRegion.isEmpty()) {
            m_parentWidget->update(dirtyRegion);
        }
        m_lastSelectionRect = currentSelectionRect;
        m_lastMagnifierRect = currentMagnifierRect;
        m_lastToolbarRect = currentToolbarRect;
        m_lastCrosshairPoint = state().currentPoint;
    }
    else if (state().isDrawing) {
        const ToolId currentTool =
            m_toolManager ? m_toolManager->currentTool() : ToolId::Selection;
        const bool previewOwnsRepaint =
            currentTool == ToolId::Pencil || currentTool == ToolId::Marker;
        if (previewOwnsRepaint) {
            return;
        }
        if (m_updateThrottler->shouldUpdate(UpdateThrottler::ThrottleType::Annotation)) {
            m_updateThrottler->reset(UpdateThrottler::ThrottleType::Annotation);
            if (m_selectionManager && m_selectionManager->hasSelection()) {
                emit updateRequested(m_selectionManager->selectionRect().adjusted(
                    -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
                    SelectionDirtyRegionPlanner::kAnnotationRepaintMargin));
            } else {
                emit updateRequested();
            }
        }
    }
    else if (m_selectionManager->isComplete()) {
        if (m_updateThrottler->shouldUpdate(UpdateThrottler::ThrottleType::Hover)) {
            m_updateThrottler->reset(UpdateThrottler::ThrottleType::Hover);
            const bool shouldRenderMagnifier =
                !m_shouldRenderMagnifier || m_shouldRenderMagnifier();
            const QRect currentMagnifierRect = shouldRenderMagnifier
                ? m_dirtyRegionPlanner.magnifierRectForCursor(state().currentPoint, m_parentWidget->size())
                : QRect();

            SelectionDirtyRegionPlanner::HoverParams params;
            params.currentMagnifierRect = currentMagnifierRect;
            params.lastMagnifierRect = m_lastMagnifierRect;
            params.currentCursorPos = state().currentPoint;
            params.lastCursorPos = m_lastCrosshairPoint;
            params.viewportSize = m_parentWidget->size();
            const QRegion dirtyRegion = m_dirtyRegionPlanner.planHoverRegion(params);
            if (!dirtyRegion.isEmpty()) {
                m_parentWidget->update(dirtyRegion);
            }
            m_lastMagnifierRect = currentMagnifierRect;
            m_lastCrosshairPoint = state().currentPoint;
        }
    }
    else {
        // No throttle — update on every mouse move for instant magnifier feedback
        const bool shouldRenderMagnifier =
            !m_shouldRenderMagnifier || m_shouldRenderMagnifier();
        const QRect currentMagnifierRect = shouldRenderMagnifier
            ? m_dirtyRegionPlanner.magnifierRectForCursor(state().currentPoint, m_parentWidget->size())
            : QRect();

        SelectionDirtyRegionPlanner::HoverParams params;
        params.currentMagnifierRect = currentMagnifierRect;
        params.lastMagnifierRect = m_lastMagnifierRect;
        params.currentCursorPos = state().currentPoint;
        params.lastCursorPos = m_lastCrosshairPoint;
        params.viewportSize = m_parentWidget->size();
        const QRegion dirtyRegion = m_dirtyRegionPlanner.planHoverRegion(params);
        if (!dirtyRegion.isEmpty()) {
            m_parentWidget->update(dirtyRegion);
        }
        m_lastMagnifierRect = currentMagnifierRect;
        m_lastCrosshairPoint = state().currentPoint;
    }
}

void RegionInputHandler::updateDragFramePump()
{
    if (!m_selectionManager || !m_parentWidget) {
        m_dragFrameTimer.stop();
        return;
    }

    const bool shouldPollHoverCursor =
        m_state &&
        QApplication::mouseButtons() == Qt::NoButton &&
        !m_selectionManager->isSelecting() &&
        !m_selectionManager->isResizing() &&
        !m_selectionManager->isMoving() &&
        !m_pendingWindowClickActive &&
        !state().isDrawing &&
        !isManipulatingAnnotation();

    const bool shouldRun = m_selectionManager->isSelecting() ||
                           m_selectionManager->isResizing() ||
                           m_selectionManager->isMoving() ||
                           shouldPollHoverCursor;
    if (shouldRun) {
        if (!m_dragFrameTimer.isActive()) {
            m_dragFrameTimer.start();
        }
        return;
    }

    if (m_dragFrameTimer.isActive()) {
        m_dragFrameTimer.stop();
    }
}

void RegionInputHandler::onDragFrameTick()
{
    if (!m_parentWidget || !m_selectionManager || !m_state) {
        m_dragFrameTimer.stop();
        return;
    }

    const bool isSelectionInteraction =
        m_selectionManager->isSelecting() ||
        m_selectionManager->isResizing() ||
        m_selectionManager->isMoving();
    const bool shouldPollHoverCursor =
        QApplication::mouseButtons() == Qt::NoButton &&
        !m_pendingWindowClickActive &&
        !state().isDrawing &&
        !isManipulatingAnnotation();

    if (!isSelectionInteraction && !shouldPollHoverCursor) {
        m_dragFrameTimer.stop();
        return;
    }

    if (!isSelectionInteraction &&
        m_isFloatingUiHovered &&
        m_isFloatingUiHovered()) {
        return;
    }

    const QPoint localPos = currentCursorLocalPos();
    if (localPos == state().currentPoint) {
        return;
    }

    state().currentPoint = localPos;
    emit currentPointUpdated(localPos);
    if (!updateSelectionGesture(localPos)) {
        if (!m_pendingWindowClickActive) {
            handleWindowDetectionMove(localPos);
        }

        if (m_selectionManager->isComplete() ||
            (state().multiRegionMode && m_multiRegionManager && m_multiRegionManager->count() > 0)) {
            handleHoverMove(localPos, Qt::NoButton);
        }
    }

    handleThrottledUpdate();
}

QPoint RegionInputHandler::currentCursorLocalPos() const
{
    if (!m_parentWidget) {
        return QPoint();
    }

    QPoint localPos = m_parentWidget->mapFromGlobal(QCursor::pos());
    const int maxX = qMax(0, m_parentWidget->width() - 1);
    const int maxY = qMax(0, m_parentWidget->height() - 1);
    localPos.setX(qBound(0, localPos.x(), maxX));
    localPos.setY(qBound(0, localPos.y(), maxY));
    return localPos;
}

// ============================================================================
// Mouse Release Helpers
// ============================================================================

bool RegionInputHandler::handleTextEditorRelease(const QPoint& pos)
{
    if (!m_textEditor) {
        return false;
    }

    if (m_textEditor->isEditing() && m_textEditor->isConfirmMode()) {
        m_textEditor->handleMouseRelease(pos);
        return true;
    }
    return false;
}

bool RegionInputHandler::handleEmojiStickerRelease(const QPoint& pos)
{
    if (m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating) {
        if (m_isEmojiDragging) handleEmojiStickerMove(pos);
        m_annotationLayer->snapController().end();
        m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
        m_isEmojiDragging = false;
        m_isEmojiScaling = false;
        m_isEmojiRotating = false;
        m_activeEmojiHandle = GizmoHandle::None;
        m_emojiStartDistance = 0.0;
        m_emojiStartAngle = 0.0;
        // Reset input state to let hover logic take over (consistent with arrow/polyline)
        CursorManager::instance().setInputStateForWidget(m_parentWidget,InputState::Idle);
        syncHoverCursorAt(pos);
        return true;
    }
    return false;
}

void RegionInputHandler::clearPendingWindowClick()
{
    m_pendingWindowClickActive = false;
    m_pendingWindowClickRect = QRect();
    m_pendingWindowClickStartPos = QPoint();
}

bool RegionInputHandler::boundarySnapEligible() const
{
    return m_selectionManager && m_state && m_selectionManager->isResizing()
        && m_boundarySnapAllowed && !state().multiRegionMode && state().replaceTargetIndex < 0
        && m_selectionManager->aspectRatio() <= 0;
}

bool RegionInputHandler::updateSelectionGesture(const QPoint& pos)
{
    if (!m_selectionManager || !m_state) return false;
    if (!m_pendingWindowClickActive && !m_selectionManager->isSelecting()
        && !m_selectionManager->isResizing() && !m_selectionManager->isMoving())
        return false;
    if (state().currentPoint != pos) {
        state().currentPoint = pos;
        emit currentPointUpdated(pos);
    }
    if (m_pendingWindowClickActive && !m_selectionManager->hasActiveSelection()) {
        const qreal dx = qreal(pos.x()) - m_pendingWindowClickStartPos.x();
        const qreal dy = qreal(pos.y()) - m_pendingWindowClickStartPos.y();
        if (dx * dx + dy * dy > WINDOW_CLICK_MAX_DISTANCE_SQ) {
            m_selectionManager->startSelection(m_pendingWindowClickStartPos);
            m_lastSelectionRect = {};
            clearDetectionAndNotify(true);
            clearPendingWindowClick();
        }
    }
    if (m_selectionManager->isSelecting()) {
        clearDetectionAndNotify();
        m_selectionManager->updateSelection(pos);
    }
    else if (m_selectionManager->isResizing()) {
        const bool enabled = boundarySnapEligible()
            && ((m_snapKeyHeld && m_currentModifiers == Qt::NoModifier)
                || m_currentModifiers.testFlag(Qt::AltModifier));
        if (enabled) {
            m_selectionManager->updateResize(pos, [this](const QRect& raw, Qt::Edges edges) {
                const auto result = m_boundarySnap.snap(raw, edges);
                return SelectionStateManager::ResizePreview{result.rect, result.edges};
            });
            if (!m_selectionManager->snappedEdges()) m_boundarySnap.reset();
        } else {
            m_boundarySnap.reset();
            m_selectionManager->updateResize(pos);
        }
    }
    else if (m_selectionManager->isMoving()) m_selectionManager->updateMove(pos);
    return true;
}

void RegionInputHandler::handleSelectionRelease()
{

    QRect sel = m_selectionManager->selectionRect();
    const bool canUsePendingWindowClick =
        m_pendingWindowClickActive && m_pendingWindowClickRect.isValid();

    if (state().multiRegionMode) {
        const bool replacingRegion = (state().replaceTargetIndex >= 0);
        if (sel.width() > 5 && sel.height() > 5) {
            m_selectionManager->finishSelection();
            emit selectionFinished();
        }
        else if (state().hasDetectedWindow && state().highlightedWindowRect.isValid()) {
            m_selectionManager->setFromDetectedWindow(state().highlightedWindowRect);
            emit selectionFinished();

            clearDetectionAndNotify();
        }
        else if (canUsePendingWindowClick) {
            m_selectionManager->setFromDetectedWindow(m_pendingWindowClickRect);
            emit selectionFinished();

            clearDetectionAndNotify();
        }
        else if (replacingRegion) {
            m_selectionManager->clearSelection();
            emit replaceSelectionCancelled();
        }
        clearPendingWindowClick();
        return;
    }

    if (sel.width() > 5 && sel.height() > 5) {
        m_selectionManager->finishSelection();
        emit selectionFinished();
    }
    else if (state().hasDetectedWindow && state().highlightedWindowRect.isValid()) {
        m_selectionManager->setFromDetectedWindow(state().highlightedWindowRect);
        emit selectionFinished();

        clearDetectionAndNotify();
    }
    else if (canUsePendingWindowClick) {
        m_selectionManager->setFromDetectedWindow(m_pendingWindowClickRect);
        emit selectionFinished();

        clearDetectionAndNotify();
    }
    else {
        emit fullScreenSelectionRequested();
        emit selectionFinished();
    }
    clearPendingWindowClick();
}

void RegionInputHandler::handleAnnotationRelease()
{
    finishAnnotation();
}

// ============================================================================
// Annotation Helpers
// ============================================================================

void RegionInputHandler::startAnnotation(const QPoint& pos)
{
    startAnnotation(m_lastToolEventPos.isNull() ? QPointF(pos) : m_lastToolEventPos);
}

void RegionInputHandler::startAnnotation(const QPointF& pos)
{
    if (ToolTraits::isToolManagerHandledTool(state().currentTool)) {
        // Width routing depends on the active tool, so select it before
        // applying that tool's current style values.
        m_toolManager->setCurrentTool(state().currentTool);
        m_toolManager->setColor(state().annotationColor);
        // Don't overwrite width for StepBadge - it uses a separate radius setting
        if (state().currentTool != ToolId::StepBadge) {
            m_toolManager->setWidth(state().annotationWidth);
        }
        m_toolManager->setArrowStyle(static_cast<LineEndStyle>(state().arrowStyle));
        m_toolManager->setLineStyle(static_cast<LineStyle>(state().lineStyle));
        m_toolManager->setShapeType(static_cast<int>(state().shapeType));
        m_toolManager->setShapeFillMode(static_cast<int>(state().shapeFillMode));

        m_toolManager->handleMousePress(pos, m_currentModifiers);
        state().isDrawing = m_toolManager->isDrawing();

        if (!state().isDrawing && (state().currentTool == ToolId::StepBadge ||
            state().currentTool == ToolId::EmojiSticker)) {
            state().isDrawing = true;
        }
        emit drawingStateChanged(state().isDrawing);
        return;
    }
}

void RegionInputHandler::updateAnnotation(const QPoint& pos)
{
    updateAnnotation(m_lastToolEventPos.isNull() ? QPointF(pos) : m_lastToolEventPos);
}

void RegionInputHandler::updateAnnotation(const QPointF& pos)
{
    if (ToolTraits::isToolManagerHandledTool(state().currentTool)) {
        m_toolManager->handleMouseMove(pos, m_currentModifiers);
    }
}

void RegionInputHandler::finishAnnotation()
{
    if (ToolTraits::isToolManagerHandledTool(state().currentTool)) {
        const QPointF releasePos =
            m_lastToolEventPos.isNull() ? QPointF(state().currentPoint) : m_lastToolEventPos;
        m_toolManager->handleMouseRelease(releasePos, m_currentModifiers);
        state().isDrawing = m_toolManager->isDrawing();
    }
    else {
        state().isDrawing = false;
    }
    emit drawingStateChanged(state().isDrawing);
}

void RegionInputHandler::beginSelectionDrag()
{
    if (!m_parentWidget) {
        return;
    }

    CursorManager::instance().setDragStateForWidget(
        m_parentWidget, DragState::SelectionDrag);
}

void RegionInputHandler::clearSelectionDrag()
{
    if (!m_parentWidget) {
        return;
    }

    CursorManager::instance().setDragStateForWidget(
        m_parentWidget, DragState::None);
}

// ============================================================================
// Selection Helpers
// ============================================================================

SelectionStateManager::ResizeHandle RegionInputHandler::determineHandleFromOutsideClick(
    const QPoint& pos, const QRect& sel) const
{
    return SelectionResizeHelper::determineHandleFromOutsideClick(pos, sel);
}

void RegionInputHandler::adjustEdgesToPosition(const QPoint& pos,
    SelectionStateManager::ResizeHandle handle)
{
    m_selectionManager->resizeToPosition(pos, handle);
}

// ============================================================================
// Utility Methods
// ============================================================================

TextBoxAnnotation* RegionInputHandler::getSelectedTextAnnotation() const
{
    if (!m_annotationLayer) {
        return nullptr;
    }
    if (m_annotationLayer->selectedIndex() >= 0) {
        return dynamic_cast<TextBoxAnnotation*>(m_annotationLayer->selectedItem());
    }
    return nullptr;
}

EmojiStickerAnnotation* RegionInputHandler::getSelectedEmojiStickerAnnotation() const
{
    if (!m_annotationLayer) {
        return nullptr;
    }
    if (m_annotationLayer->selectedIndex() >= 0) {
        return dynamic_cast<EmojiStickerAnnotation*>(m_annotationLayer->selectedItem());
    }
    return nullptr;
}

ShapeAnnotation* RegionInputHandler::getSelectedShapeAnnotation() const
{
    if (!m_annotationLayer) {
        return nullptr;
    }
    if (m_annotationLayer->selectedIndex() >= 0) {
        return dynamic_cast<ShapeAnnotation*>(m_annotationLayer->selectedItem());
    }
    return nullptr;
}

bool RegionInputHandler::isAnnotationTool(ToolId tool) const
{
    return ToolTraits::isAnnotationTool(tool);
}

// ============================================================================
// Arrow Annotation Handlers
// ============================================================================

ArrowAnnotation* RegionInputHandler::getSelectedArrowAnnotation() const
{
    if (!m_annotationLayer) return nullptr;
    if (m_annotationLayer->selectedIndex() >= 0) {
        return dynamic_cast<ArrowAnnotation*>(m_annotationLayer->selectedItem());
    }
    return nullptr;
}

bool RegionInputHandler::handleArrowAnnotationPress(const QPoint& pos)
{
    // First check if we're clicking on a gizmo handle of an already-selected arrow
    if (auto* arrowItem = getSelectedArrowAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(arrowItem, pos);
        if (handle != GizmoHandle::None) {
            m_isArrowDragging = true;
            m_activeArrowHandle = handle;
            m_arrowDragStart = pos;

            auto& cm = CursorManager::instance();
            if (handle == GizmoHandle::Body) {
                cm.setInputStateForWidget(m_parentWidget, InputState::Moving);
            } else if (handle == GizmoHandle::ArrowControl) {
                cm.setHoverTargetForWidget(
                    m_parentWidget, HoverTarget::GizmoHandle, static_cast<int>(handle));
            } else {
                cm.setInputStateForWidget(m_parentWidget, InputState::Selecting);
            }

            if (m_parentWidget) {
                m_parentWidget->setFocus();
            }
            emit updateRequested();
            return true;
        }
    }

    // Check if clicking on a different arrow annotation
    int hitIndex = m_annotationLayer->hitTestArrow(pos);
    if (hitIndex < 0) {
        return false;
    }

    // Select this arrow annotation
    m_annotationLayer->setSelectedIndex(hitIndex);

    // Start dragging by default when clicking on the arrow body
    if (auto* arrowItem = getSelectedArrowAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(arrowItem, pos);
        m_isArrowDragging = true;
        m_activeArrowHandle = (handle != GizmoHandle::None) ? handle : GizmoHandle::Body;
        m_arrowDragStart = pos;
        CursorManager::instance().setInputStateForWidget(m_parentWidget,InputState::Moving);
    }

    if (m_parentWidget) {
        m_parentWidget->setFocus();
    }
    emit updateRequested();
    return true;
}

bool RegionInputHandler::handleArrowAnnotationMove(const QPoint& pos)
{
    if (!m_isArrowDragging || m_annotationLayer->selectedIndex() < 0) {
        return false;
    }

    auto* arrowItem = getSelectedArrowAnnotation();
    if (!arrowItem) {
        return false;
    }
    const QPoint delta = pos - m_arrowDragStart;
    if (delta.isNull()) return true;
    m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)

    switch (m_activeArrowHandle) {
    case GizmoHandle::ArrowStart:
        // Move start point directly
        m_annotationLayer->editArrowEndpoint(*arrowItem, false,
            AnnotationSettingsManager::instance().loadArrowBinding() ? pos : arrowItem->start() + delta);
        break;

    case GizmoHandle::ArrowEnd:
        // Move end point directly
        m_annotationLayer->editArrowEndpoint(*arrowItem, true,
            AnnotationSettingsManager::instance().loadArrowBinding() ? pos : arrowItem->end() + delta);
        break;

    case GizmoHandle::ArrowControl:
        // User drags the curve midpoint (t=0.5), calculate actual Bézier control point
        // If B(0.5) = 0.25*P0 + 0.5*P1 + 0.25*P2, then:
        // P1 = 2*B(0.5) - 0.5*(P0 + P2) = 2*pos - 0.5*(start + end)
        {
            QPointF start = arrowItem->start();
            QPointF end = arrowItem->end();
            QPointF newControl = 2.0 * QPointF(pos) - 0.5 * (start + end);
            arrowItem->setControlPoint(newControl);
        }
        break;

    case GizmoHandle::Body:
        // Move entire arrow
        if (!delta.isNull()) arrowItem->detachBindings();
        arrowItem->moveBy(delta);
        break;

    default:
        return false;
    }

    m_arrowDragStart = pos;
    emit updateRequested();
    return true;
}

bool RegionInputHandler::handleArrowAnnotationRelease(const QPoint& pos)
{
    if (!m_isArrowDragging) {
        return false;
    }

    // Resolve endpoint drop targets at release without changing curve/body drag semantics.
    if (m_activeArrowHandle == GizmoHandle::ArrowStart || m_activeArrowHandle == GizmoHandle::ArrowEnd) {
        handleArrowAnnotationMove(pos);
    }
    m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
    m_isArrowDragging = false;
    m_activeArrowHandle = GizmoHandle::None;
    // Reset input state to let hover logic take over
    CursorManager::instance().setInputStateForWidget(m_parentWidget,InputState::Idle);
    syncHoverCursorAt(pos);
    return true;
}

// ============================================================================
// Polyline Annotation Handlers
// ============================================================================

PolylineAnnotation* RegionInputHandler::getSelectedPolylineAnnotation() const {
    if (!m_annotationLayer) return nullptr;
    if (m_annotationLayer->selectedIndex() < 0) return nullptr;
    return dynamic_cast<PolylineAnnotation*>(m_annotationLayer->selectedItem());
}

bool RegionInputHandler::handlePolylineAnnotationPress(const QPoint& pos) {
    auto& cm = CursorManager::instance();

    if (auto* polylineItem = getSelectedPolylineAnnotation()) {
        int vertexIndex = TransformationGizmo::hitTestVertex(polylineItem, pos);
        if (vertexIndex >= 0) {
            // Vertex hit
            m_isPolylineDragging = true;
            m_activePolylineVertexIndex = vertexIndex;
            m_polylineDragStart = pos;
            cm.setInputStateForWidget(m_parentWidget,InputState::Selecting);
            if (m_parentWidget) m_parentWidget->setFocus();
            emit updateRequested();
            return true;
        } else if (vertexIndex == -1) {
             // Body hit
             m_isPolylineDragging = true;
             m_activePolylineVertexIndex = -1;
             m_polylineDragStart = pos;
             cm.setInputStateForWidget(m_parentWidget,InputState::Moving);
             if (m_parentWidget) m_parentWidget->setFocus();
             emit updateRequested();
             return true;
        }
    }

    // Check hit test for unselected items
    int hitIndex = m_annotationLayer->hitTestPolyline(pos);
    if (hitIndex >= 0) {
        m_annotationLayer->setSelectedIndex(hitIndex);

        // Default to dragging body on initial selection
        m_isPolylineDragging = true;
        m_activePolylineVertexIndex = -1;  // Start with body drag
        m_polylineDragStart = pos;

        // Check if we actually hit a vertex though, to be precise
        if (auto* polylineItem = getSelectedPolylineAnnotation()) {
             int vertexIndex = TransformationGizmo::hitTestVertex(polylineItem, pos);
             if (vertexIndex >= 0) {
                 m_activePolylineVertexIndex = vertexIndex;
                 cm.setInputStateForWidget(m_parentWidget,InputState::Selecting);
             } else {
                 cm.setInputStateForWidget(m_parentWidget,InputState::Moving);
             }
        }

        if (m_parentWidget) m_parentWidget->setFocus();
        emit updateRequested();
        return true;
    }
    return false;
}

bool RegionInputHandler::handlePolylineAnnotationMove(const QPoint& pos) {
    if (m_isPolylineDragging && m_annotationLayer->selectedIndex() >= 0) {
        auto* polylineItem = getSelectedPolylineAnnotation();
        if (polylineItem) {
             QPoint delta = pos - m_polylineDragStart;
             m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)
             
             if (m_activePolylineVertexIndex >= 0) {
                 // Move specific vertex
                 QPoint currentPos = polylineItem->points()[m_activePolylineVertexIndex];
                 polylineItem->setPoint(m_activePolylineVertexIndex, currentPos + delta);
             } else {
                 // Move entire polyline
                 polylineItem->moveBy(delta);
             }
             
             m_polylineDragStart = pos;
             emit updateRequested();
             return true;
        }
    }
    return false;
}

bool RegionInputHandler::handlePolylineAnnotationRelease(const QPoint& pos) {
    if (m_isPolylineDragging) {
        m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
        m_isPolylineDragging = false;
        m_activePolylineVertexIndex = -1;
        // Reset input state to let hover logic take over
        CursorManager::instance().setInputStateForWidget(m_parentWidget,InputState::Idle);
        syncHoverCursorAt(pos);
        emit updateRequested();
        return true;
    }
    return false;
}
