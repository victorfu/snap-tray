#ifndef REGIONPAINTER_H
#define REGIONPAINTER_H

#include <QObject>
#include <QRect>
#include <QColor>
#include <QPixmap>
#include <QString>
#include <QFont>
#include <QRectF>
#include <QRegion>
#include <QSize>
#include <QtGlobal>

class QPainter;
class QWidget;
class SelectionStateManager;
class AnnotationLayer;
class AnnotationSelectionController;
class ToolManager;
class TextBoxAnnotation;
class EmojiStickerAnnotation;
class ShapeAnnotation;
class ArrowAnnotation;
class PolylineAnnotation;
class tst_RegionPainterChrome;

/**
 * @brief Handles all painting operations for RegionSelector.
 *
 * Extracted from RegionSelector to reduce file size and improve maintainability.
 * This class is responsible for drawing overlays, selection rectangles,
 * dimension info, detected windows, and annotations.
 */
class RegionPainter : public QObject
{
    Q_OBJECT

public:
    explicit RegionPainter(QObject* parent = nullptr);
    ~RegionPainter() override = default;

    // Dependency injection
    void setSelectionManager(SelectionStateManager* manager);
    void setAnnotationLayer(AnnotationLayer* layer);
    void setMultiSelectionController(AnnotationSelectionController* controller) { m_multiSelection = controller; }
    void setToolManager(ToolManager* manager);
    void setParentWidget(QWidget* widget);

    /**
     * @brief Main paint method called from RegionSelector::paintEvent.
     *
     * Draws overlay, detected window, selection, dimension info,
     * annotations, and current annotation preview.
     *
     * @param painter The painter to draw with
     * @param background The captured background pixmap
     * @param dirtyRegion Optional dirty region for partial updates (empty = full repaint)
     * @param detachedPixels Native capture size when another window draws the background
     */
    void paint(QPainter& painter, const QPixmap& background, const QRegion& dirtyRegion = QRegion(),
               const QSize& detachedPixels = {});

    void drawFramedBackdrop(QPainter& painter, const QPixmap& background, const QRegion& dirty);
    void drawFramedChrome(QPainter& painter, const QRect& frame, const QString& sizeLabel);
    void drawFramedAnnotations(QPainter& painter)
    {
        drawAnnotations(painter);
        drawCurrentAnnotation(painter);
    }

    // Configuration setters (call before paint)
    void setHighlightedWindowRect(const QRect& rect);
    void setCutoutPreview(const QPixmap& foreground, QPointF origin)
    {
        m_cutoutForeground = foreground;
        m_cutoutOrigin = origin;
    }
    void setCornerRadius(int radius);
    void setShowSubToolbar(bool show);
    void setCurrentTool(int tool);
    void setDevicePixelRatio(qreal ratio);
    void setSelectionPreviewActive(bool active) { m_selectionPreviewActive = active; }
    void setCaptureChromeActive(bool active) { m_captureChromeActive = active; }
    void setAnnotationViewport(const QRect& viewport) { m_annotationViewport = viewport; }

    /**
     * @brief Calculate the visual bounding rect of a window highlight (including the hint label).
     */
    QRect getWindowHighlightVisualRect(const QRect& windowRect) const;

    QRect lastDimensionInfoRect() const { return m_lastDimensionInfoRect; }

private:
    friend class tst_RegionPainterChrome;

    enum class DimmingComposition {
        PlatformDefault,
        Cached,
        Direct,
    };

    // Drawing methods (extracted from RegionSelector)
    void drawOverlay(QPainter& painter);
    void drawDimmingOverlay(QPainter& painter, const QRect& clearRect, const QColor& dimColor);
    void drawDimensionInfo(QPainter& painter);
    void drawDetectedWindow(QPainter& painter);
    void drawAnnotations(QPainter& painter);
    void drawCurrentAnnotation(QPainter& painter);
    void drawSelectionChrome(QPainter& painter, const QRect& selectionRect) const;
    QRect drawDimensionInfoPanel(QPainter& painter, const QRect& selectionRect, const QString& label) const;
    QRect dimensionInfoPanelRect(const QRect& selectionRect, const QString& label,
                                 const QFont& baseFont) const;
    QRect selectionChromeBounds(const QRect& selectionRect) const;
    QRectF alignedSelectionBorderRect(const QRect& selectionRect, qreal penWidth) const;

    // Helper methods
    int effectiveCornerRadius(const QRect& selectionRect) const;
    TextBoxAnnotation* getSelectedTextAnnotation() const;
    EmojiStickerAnnotation* getSelectedEmojiStickerAnnotation() const;
    ShapeAnnotation* getSelectedShapeAnnotation() const;
    ArrowAnnotation* getSelectedArrowAnnotation() const;
    PolylineAnnotation* getSelectedPolylineAnnotation() const;

    // Dependencies (non-owning pointers)
    SelectionStateManager* m_selectionManager = nullptr;
    AnnotationLayer* m_annotationLayer = nullptr;
    AnnotationSelectionController* m_multiSelection = nullptr;
    ToolManager* m_toolManager = nullptr;
    QWidget* m_parentWidget = nullptr;

    // State
    QRect m_highlightedWindowRect;
    QPixmap m_checkerboard;
    QPixmap m_cutoutForeground;
    QPointF m_cutoutOrigin;
    int m_cornerRadius = 0;
    bool m_showSubToolbar = true;
    int m_currentTool = 0;
    qreal m_devicePixelRatio = 1.0;
    QSize m_backgroundPixels;
    bool m_selectionPreviewActive = false;
    bool m_captureChromeActive = false;
    QRect m_annotationViewport;

    QRect m_lastDimensionInfoRect;
    DimmingComposition m_dimmingComposition = DimmingComposition::PlatformDefault;

    mutable QPixmap m_dimmedBackgroundCache;
    mutable qint64 m_dimmedBackgroundCacheKey = 0;
    mutable qreal m_dimmedBackgroundCacheDpr = 0.0;

    void ensureDimmedBackgroundCache(const QPixmap& background) const;
    void drawDimmingTiles(QPainter& painter, const QRegion& updateRegion) const;
    void drawBackgroundTiles(QPainter& painter, const QPixmap& background,
                             const QRegion& updateRegion) const;
};

#endif // REGIONPAINTER_H
