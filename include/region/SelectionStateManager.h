#ifndef SELECTIONSTATEMANAGER_H
#define SELECTIONSTATEMANAGER_H

#include <QObject>
#include <QRect>
#include <QPoint>
#include <functional>

/**
 * @brief Selection state and operation management
 *
 * Responsible for:
 * - Selection rectangle creation and modification
 * - Resize handle hit testing
 * - Move operations
 * - Bounds clamping
 */
class SelectionStateManager : public QObject {
    Q_OBJECT

public:
    enum class State {
        None,           // No selection
        Selecting,      // Dragging to create selection
        Complete,       // Selection complete
        ResizingHandle, // Resizing in progress
        Moving          // Moving in progress
    };
    Q_ENUM(State)

    enum class ResizeHandle {
        None,
        TopLeft, Top, TopRight,
        Left, Right,
        BottomLeft, Bottom, BottomRight
    };
    Q_ENUM(ResizeHandle)

    explicit SelectionStateManager(QObject* parent = nullptr);

    // State queries
    State state() const { return m_state; }
    bool isComplete() const { return m_state == State::Complete; }
    bool isSelecting() const { return m_state == State::Selecting; }
    bool isResizing() const { return m_state == State::ResizingHandle; }
    bool isMoving() const { return m_state == State::Moving; }

    // Compound state queries for common patterns
    // Has a completed selection (including while being manipulated)
    bool hasSelection() const {
        return m_state == State::Complete ||
               m_state == State::ResizingHandle ||
               m_state == State::Moving;
    }
    // Has any selection activity (including creation in progress)
    bool hasActiveSelection() const { return m_state != State::None; }
    // Currently manipulating the selection (resize or move)
    bool isManipulating() const { return isResizing() || isMoving(); }

    // Selection rectangle
    QRect selectionRect() const { return m_selectionRect.normalized(); }
    void setSelectionRect(const QRect& rect);

    // Aspect ratio lock (0 = free)
    void setAspectRatio(qreal ratio) { m_aspectRatio = ratio; }
    qreal aspectRatio() const { return m_aspectRatio; }

    // Bounds setting
    void setBounds(const QRect& bounds);
    QRect bounds() const { return m_bounds; }
    // Applies to the current drag only. Every state change clears it, so set it
    // from stateChanged.
    void setPointerConfined(bool confined) { m_pointerConfined = confined; }

    // Selection operations
    void startSelection(const QPoint& pos);
    void updateSelection(const QPoint& pos);
    void finishSelection();
    void setGeometryLocked(bool locked) { m_geometryLocked = locked; }
    bool geometryLocked() const { return m_geometryLocked; }
    void clearSelection();

    // Resize operations
    ResizeHandle hitTestHandle(const QPoint& pos, int handleSize = 16) const;
    ResizeHandle activeResizeHandle() const { return m_activeHandle; }
    void startResize(const QPoint& pos, ResizeHandle handle);
    struct ResizePreview { QRect rect; Qt::Edges snappedEdges; };
    using ResizeTransform = std::function<ResizePreview(const QRect&, Qt::Edges)>;
    void updateResize(const QPoint& pos, const ResizeTransform& transform = {});
    Qt::Edges snappedEdges() const { return m_snappedEdges; }
    void clearSnapGuides();
    void finishResize();
    // Apply an outside click with the same constraints as a handle drag.
    void resizeToPosition(const QPoint& pos, ResizeHandle handle);

    // Keyboard resize keeps top/left fixed and adjusts the inclusive
    // bottom-right edges while honoring the ratio, bounds and minimum size.
    bool resizeFromBottomRight(const QPoint& edgeDelta, int minimumSize = 10);

    // Move operations
    bool hitTestMove(const QPoint& pos) const;
    void startMove(const QPoint& pos);
    void updateMove(const QPoint& pos);
    void finishMove();

    // Set selection from detected window
    void setFromDetectedWindow(const QRect& windowRect);

    // Cancel resize/move and restore original rect
    void cancelResizeOrMove();

    // Get original rect (for restoration on cancel)
    QRect originalRect() const { return m_originalRect; }

signals:
    void geometryChangeBlocked();
    void snapGuidesChanged();
    void stateChanged(State newState);
    void selectionChanged(const QRect& rect);

private:
    bool m_geometryLocked = false;
    bool rejectGeometryChange();
    void setState(State state);
    void clampToBounds();
    QPoint dragDelta(const QPoint& pos) const;
    QRect resizedRect(const QRect& originalRect, ResizeHandle handle, const QPoint& delta) const;
    QPoint clampPointToBounds(const QPoint& point) const;
    QRect selectionRectForDrag(const QPoint& anchor, const QPoint& point) const;
    QPoint adjustDeltaForAspectRatio(const QPoint& delta) const;
    bool isCornerHandle(ResizeHandle handle) const;
    void updateHandleRectsCache(int handleSize) const;

    Qt::Edges m_snappedEdges;
    State m_state = State::None;
    QRect m_selectionRect;
    QRect m_bounds;
    qreal m_aspectRatio = 0.0;

    // Operation temporaries
    bool m_pointerConfined = false;
    bool m_resizeMoved = false;  // The pointer has left the press point.
    QPoint m_startPoint;
    QRect m_originalRect;  // For resize/move restoration
    ResizeHandle m_activeHandle = ResizeHandle::None;

    // Handle hit-test cache (avoid creating 8 QRects per mouse move)
    mutable QRect m_cachedHandleRects[8];  // Order: TopLeft, Top, TopRight, Left, Right, BottomLeft, Bottom, BottomRight
    mutable QRect m_cachedSelectionForHandles;
    mutable int m_cachedHandleSize = 0;
    mutable bool m_handleCacheValid = false;
};

#endif // SELECTIONSTATEMANAGER_H
