#ifndef REGIONLAYOUTMANAGER_H
#define REGIONLAYOUTMANAGER_H

#include <QObject>
#include <QRect>
#include <QPoint>
#include <QSize>
#include <QImage>
#include <QColor>
#include <QVector>
#include <QPixmap>
#include <QVariantList>
#include <QTransform>
#include "pinwindow/PinLayoutGeometry.h"

#include "ResizeHandler.h"

class QPainter;
class AnnotationLayer;
class AnnotationItem;

/**
 * @brief Constants for Region Layout Mode UI and behavior.
 */
namespace LayoutModeConstants {
    constexpr int kMinRegionSize = 50;           // Minimum region dimension in pixels
    constexpr int kHandleSize = 8;               // Resize handle size in pixels
    constexpr int kHandleHitMargin = 4;          // Extra hit area for handles
    constexpr int kBorderWidth = 2;              // Region border thickness
    constexpr int kSelectedBorderWidth = 3;      // Selected region border thickness
    constexpr int kBadgeSize = 24;               // Index badge diameter
    constexpr int kBadgeFontSize = 12;           // Badge font size
    constexpr int kButtonWidth = 80;             // Confirm/Cancel button width
    constexpr int kButtonHeight = 32;            // Button height
    constexpr int kButtonSpacing = 12;           // Space between buttons
    constexpr int kButtonMargin = 16;            // Margin from canvas edge
    constexpr int kMaxCanvasSize = PinLayoutGeometry::MaxCanvasExtent;
    constexpr int kMaxRegionCount = PinLayoutGeometry::MaxSources;
}

/**
 * @brief Data structure representing a single region in layout mode.
 *
 * Extends the basic Region concept with image data and layout state.
 */
struct LayoutRegion {
    QRect rect;              ///< Current bounds in logical coordinates
    QRect originalRect;      ///< Bounds at layout mode entry (for cancel/restore)
    QImage image;            ///< Extracted region image at physical resolution
    QColor color;            ///< Border color (from capture, cycles through palette)
    int index = 0;           ///< 1-based display index
    bool isSelected = false; ///< Whether this region is currently selected
};

/**
 * @brief Internal state for layout mode operations.
 */
struct RegionLayoutState {
    QVector<LayoutRegion> regions;           ///< Current regions
    QVector<LayoutRegion> originalSnapshot;  ///< Snapshot for cancel/restore
    int selectedIndex = -1;                  ///< Currently selected region (-1 = none)
    int hoveredIndex = -1;                   ///< Currently hovered region (-1 = none)
    QSize canvasSize;                        ///< Current canvas size
    QSize originalCanvasSize;                ///< Original canvas size at entry

    // Drag state
    bool isDragging = false;
    QPoint dragStartPos;
    QRect dragStartRect;

    // Resize state
    bool isResizing = false;
    ResizeHandler::Edge resizeEdge = ResizeHandler::Edge::None;
    QPoint resizeStartPos;
    QRect resizeStartRect;
};

/**
 * @brief Manages the Region Layout Mode for repositioning images in merged pins.
 *
 * This class handles:
 * - Layout mode lifecycle (enter/exit)
 * - Region selection, dragging, and resizing
 * - Canvas bounds auto-adjustment
 * - Image recomposition on confirm
 * - Annotation binding and transformation
 */
class RegionLayoutManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int arrangementMode READ arrangementMode NOTIFY layoutChanged)
    Q_PROPERTY(int arrangementGap READ arrangementGap NOTIFY layoutChanged)
    Q_PROPERTY(bool preventUpscale READ preventUpscale NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList arrangementOrder READ arrangementOrder NOTIFY layoutChanged)
    Q_PROPERTY(QString outputDescription READ outputDescription NOTIFY layoutChanged)
    Q_PROPERTY(bool arrangementValid READ arrangementValid NOTIFY layoutChanged)

public:
    explicit RegionLayoutManager(QObject* parent = nullptr);
    ~RegionLayoutManager() override = default;

    // ========================================================================
    // Mode Control
    // ========================================================================

    /**
     * @brief Enter layout mode with the given regions and canvas size.
     * @param regions The regions to edit
     * @param canvasSize The initial canvas size
     */
    void enterLayoutMode(const QVector<LayoutRegion>& regions, const QSize& canvasSize,
                         qreal outputDpr = 1.0, const QTransform& outputOrientation = {});

    // 0 is the preserved free layout; 1/2/3 are original/horizontal/vertical.
    int arrangementMode() const { return m_arrangementMode; }
    int arrangementGap() const { return m_arrangementOptions.gap; }
    bool preventUpscale() const { return m_arrangementOptions.preventUpscale; }
    QVariantList arrangementOrder() const;
    QString outputDescription() const;
    bool arrangementValid() const;
    Q_INVOKABLE void setArrangementMode(int mode);
    Q_INVOKABLE void setArrangementGap(int gap);
    Q_INVOKABLE void setPreventUpscale(bool prevent);
    Q_INVOKABLE void moveArrangementItem(int position, int direction);

    /**
     * @brief Exit layout mode.
     * @param applyChanges If true, changes are applied; if false, reverted to original
     */
    void exitLayoutMode(bool applyChanges);

    /**
     * @brief Check if layout mode is currently active.
     */
    bool isActive() const;
    bool hasPendingChanges() const;

    // ========================================================================
    // Region Data Access
    // ========================================================================

    /**
     * @brief Get the current regions (with any modifications).
     */
    QVector<LayoutRegion> regions() const;

    /**
     * @brief Get the current canvas bounding box.
     */
    QRect canvasBounds() const;

    // ========================================================================
    // Interaction / Hit Testing
    // ========================================================================

    /**
     * @brief Find which region contains the given point.
     * @param pos Position in canvas coordinates
     * @return Region index (0-based), or -1 if no region hit
     */
    int hitTestRegion(const QPoint& pos) const;

    /**
     * @brief Find which resize handle is at the given point (for selected region).
     * @param pos Position in canvas coordinates
     * @return The edge/corner handle, or Edge::None if no handle hit
     */
    ResizeHandler::Edge hitTestHandle(const QPoint& pos) const;

    /**
     * @brief Select a region by index.
     * @param index Region index (0-based), or -1 to deselect
     */
    void selectRegion(int index);

    /**
     * @brief Get the currently selected region index.
     * @return Selected index (0-based), or -1 if none selected
     */
    int selectedIndex() const;

    /**
     * @brief Set the hovered region index (for visual feedback).
     * @param index Region index (0-based), or -1 for no hover
     */
    void setHoveredIndex(int index);

    /**
     * @brief Get the currently hovered region index.
     */
    int hoveredIndex() const;

    // ========================================================================
    // Drag Operations
    // ========================================================================

    /**
     * @brief Start dragging the selected region.
     * @param pos Starting position in canvas coordinates
     */
    void startDrag(const QPoint& pos);

    /**
     * @brief Update the drag position.
     * @param pos Current position in canvas coordinates
     */
    void updateDrag(const QPoint& pos);

    /**
     * @brief Finish the drag operation.
     */
    void finishDrag();

    /**
     * @brief Check if currently dragging.
     */
    bool isDragging() const;

    // ========================================================================
    // Resize Operations
    // ========================================================================

    /**
     * @brief Start resizing the selected region.
     * @param edge Which edge/corner to resize from
     * @param pos Starting position in canvas coordinates
     */
    void startResize(ResizeHandler::Edge edge, const QPoint& pos);

    /**
     * @brief Update the resize position.
     * @param pos Current position in canvas coordinates
     * @param maintainAspectRatio If true, maintain aspect ratio (Shift key)
     */
    void updateResize(const QPoint& pos, bool maintainAspectRatio);

    /**
     * @brief Finish the resize operation.
     */
    void finishResize();

    /**
     * @brief Check if currently resizing.
     */
    bool isResizing() const;

    // ========================================================================
    // Rendering
    // ========================================================================

    /**
     * @brief Render the layout mode visualization.
     * @param painter The painter to draw with
     * @param dpr Device pixel ratio for DPI-aware rendering
     */
    void render(QPainter& painter, qreal dpr) const;

    // ========================================================================
    // Image Recomposition
    // ========================================================================

    /**
     * @brief Recompose the regions into a single image.
     * @param dpr Device pixel ratio
     * @param committedRegions Optional normalized snapshot retaining native
     * source pixels for future layouts. Assigned only when composition succeeds.
     * @return The composited pixmap
     */
    QPixmap recomposeImage(
        qreal dpr,
        QVector<LayoutRegion>* committedRegions = nullptr) const;

    // ========================================================================
    // Annotation Integration
    // ========================================================================

    /**
     * @brief Update every owned annotation based on the final region layout.
     * @param layer The annotation layer containing annotations and history
     * @param viewScale Scale from layout model coordinates to annotation
     * coordinates (the PinWindow zoom level)
     */
    void updateAnnotationPositions(AnnotationLayer* layer,
                                   qreal viewScale = 1.0) const;

    /**
     * @brief Translation for one annotation in its current view coordinate space.
     * @param normalizeToRecomposedOrigin Subtract the final region-union
     * origin for committed/export output; false keeps live canvas coordinates
     */
    QPointF annotationTranslation(const AnnotationItem& annotation,
                                  qreal viewScale = 1.0,
                                  bool normalizeToRecomposedOrigin = true) const;
    QPointF modelTranslation(QPointF center, bool normalizeToRecomposedOrigin = true) const;
    static QPointF modelTranslationBetween(
        QPointF center, const QVector<LayoutRegion>& before,
        const QVector<LayoutRegion>& after, bool normalizeToRecomposedOrigin = true);
    static QPointF annotationTranslationBetween(
        const AnnotationItem& annotation, const QVector<LayoutRegion>& before,
        const QVector<LayoutRegion>& after, qreal viewScale,
        bool normalizeToRecomposedOrigin = true);

    // ========================================================================
    // Serialization
    // ========================================================================

    /// Magic number for region metadata files: "SNPR"
    static constexpr quint32 kSerializationMagic = 0x534E5052;
    /// Serialization format version
    static constexpr quint16 kSerializationVersion = 1;

    /**
     * @brief Serialize regions to a byte array.
     * @param regions The regions to serialize
     * @return Serialized data
     */
    static QByteArray serializeRegions(const QVector<LayoutRegion>& regions);

    /**
     * @brief Deserialize regions from a byte array.
     * @param data The serialized data
     * @return Deserialized regions, or empty vector on error
     */
    static QVector<LayoutRegion> deserializeRegions(const QByteArray& data);

signals:
    /**
     * @brief Emitted when the layout has changed (region moved/resized).
     */
    void layoutChanged();

    /**
     * @brief Emitted when the selection has changed.
     * @param index The newly selected region index (-1 if deselected)
     */
    void selectionChanged(int index);

    /**
     * @brief Emitted when the canvas size has changed.
     * @param newSize The new canvas size
     */
    void canvasSizeChanged(const QSize& newSize);

    /**
     * @brief Emitted when user requests to confirm (Enter key or button).
     */
    void confirmRequested();

    /**
     * @brief Emitted when user requests to cancel (Escape key or button).
     */
    void cancelRequested();

private:
    void updateArrangement();
    QVector<LayoutRegion> m_freeRegions;
    PinLayoutGeometry::Options m_arrangementOptions;
    int m_arrangementMode = 0;
    qreal m_outputDpr = 1.0;
    QTransform m_outputOrientation;
    bool m_arrangementValid = true;
    /**
     * @brief Recalculate canvas bounds based on current region positions.
     */
    void recalculateBounds();

    /**
     * @brief Get handle rect for a given edge of the selected region.
     */
    QRect handleRectForEdge(ResizeHandler::Edge edge) const;

    bool m_active = false;
    RegionLayoutState m_state;
};

#endif // REGIONLAYOUTMANAGER_H
