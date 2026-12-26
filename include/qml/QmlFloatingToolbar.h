#pragma once

#include <QObject>
#include <QRect>
#include <QPoint>
#include <QElapsedTimer>
#include <QList>
#include <QSize>
#include <QWindow>
#include <QColor>
#include <QString>
#include <memory>

#include "cursor/CursorTypes.h"
#include "qml/ToolbarTooltipController.h"

class QKeyEvent;
class RegionControlViewModel;
class QQuickView;
class QQuickItem;
class QWidget;
class QWindow;

namespace SnapTray {

class ToolbarOverflowPopup;
class QmlFloatingSubToolbar;

/**
 * @brief Generic QML-based floating toolbar overlay.
 *
 * Creates a frameless, transparent QQuickView window that renders
 * FloatingToolbar.qml. Used by RegionSelector and ScreenCanvas as the
 * shared floating toolbar overlay for full-screen capture surfaces.
 *
 * Unlike QmlWindowedToolbar (PinWindow), this class does NOT implement
 * click-outside detection. The full-screen host widget handles all input
 * management.
 *
 * Pattern: QmlOverlayManager::createScreenOverlay() for the QQuickView,
 * any QObject* ViewModel as context property, QML renders autonomously.
 */
class QmlFloatingToolbar : public QObject
{
    Q_OBJECT

public:
    enum class HorizontalAlignment
    {
        Center,
        RightEdge,
    };

    enum class IconPalette
    {
        Default = 0,
        CaptureOverlay,
    };

    struct Appearance
    {
        IconPalette iconPalette = IconPalette::Default;
        QColor iconNormalColor;
        QColor iconActionColor;
        QColor iconCancelColor;
        QColor iconActiveColor;
    };

    /**
     * @param viewModel The toolbar ViewModel (RegionToolbarViewModel or CanvasToolbarViewModel).
     *                  Must have the properties/slots expected by FloatingToolbar.qml.
     *                  Ownership is NOT transferred.
     */
    explicit QmlFloatingToolbar(QObject* viewModel, QObject* parent = nullptr);
    QmlFloatingToolbar(QObject* viewModel, const Appearance& appearance, QObject* parent = nullptr);
    ~QmlFloatingToolbar() override;

    void show();
    void hide();
    void close();
    void prewarm();

    /** Prepare the view that successive toolbars share (see OverlayViewPool). */
    static void prewarmSharedView();

    // Opt-in Windows diagnostics; no-op on other platforms.
    void beginSelectionTiming();
    void recordSelectionTiming(const char* stage) const;

    bool isVisible() const;

    // The nonactivating window relies on the owning widget for key events.
    bool handleNavigationKey(QKeyEvent* event, QmlFloatingSubToolbar* options = nullptr,
                             RegionControlViewModel* region = nullptr);
    bool hasKeyboardFocus() const;
    void clearKeyboardFocus();

    /**
     * @brief Position toolbar below a selection rect with viewport boundary checks.
     */
    void positionForSelection(const QRect& selectionRect,
                              int viewportWidth, int viewportHeight,
                              HorizontalAlignment alignment = HorizontalAlignment::Center,
                              const QRect& avoidRect = QRect());

    /**
     * @brief Resolve a toolbar top-left that prefers staying visible and not
     *        overlapping the selection when alternatives exist.
     */
    static QPoint resolveTopLeftForSelection(const QRect& selectionRect,
                                             const QSize& toolbarSize,
                                             const QRect& viewportRect,
                                             HorizontalAlignment alignment = HorizontalAlignment::Center,
                                             const QRect& avoidRect = QRect());

    /**
     * @brief Position toolbar at a specific point (centered horizontally).
     */
    void positionAt(int centerX, int bottomY);

    /**
     * @brief Move the toolbar to a screen position.
     */
    void setPosition(const QPoint& pos);
    QSize sizeHint();
    void setDragBounds(const QList<QRect>& bounds);
    void clearDragBounds();
    static QPoint clampTopLeftToBounds(const QPoint& desiredTopLeft,
                                       const QSize& windowSize,
                                       const QList<QRect>& bounds);

    QRect geometry() const;
    int width() const;
    int height() const;
    QWindow* window() const;
    QWindow* tooltipWindow() const;

    /**
     * @brief Set the parent widget to keep the toolbar above it.
     */
    void setParentWidget(QWidget* parent);

    /**
     * @brief Collapse low-priority buttons into More so the toolbar fits
     *        `usableBoundsGlobal` (global coordinates). Hides an open More menu
     *        when the bounds or the collapsed set change.
     */
    void applyOverflowLayout(const QRect& usableBoundsGlobal);

    /**
     * @brief Global frame geometry of the open More menu, or an empty rect
     *        when it is closed. Hosts that mask input around floating UI
     *        (Linux X11 canvas) must leave this area clickable.
     */
    QRect overflowGeometry() const;

signals:
    void pointerPressed();
    void geometryChanged();
    void overflowVisibilityChanged();
    void dragStarted();
    void dragFinished();
    void dragMoved(double deltaX, double deltaY);

private slots:
    void onDragStarted();
    void onDragFinished();
    void onDragMoved(double deltaX, double deltaY);
    void onButtonHovered(int buttonId, double anchorX, double anchorY,
                         double anchorW, double anchorH);
    void onButtonUnhovered();
    void onOverflowRequested(double anchorX, double anchorY, double anchorW, double anchorH);

private:
    friend class TestToolbarOverflow;
    struct SelectionTiming;
    void connectSelectionTiming();
    std::shared_ptr<SelectionTiming> m_selectionTiming;
    QList<QMetaObject::Connection> m_timingConnections;

    void ensureView();
    void releaseView();
    void setupConnections();
    void applyAppearance();
    void applyPlatformWindowFlags();
    void syncTransientParent();
    void syncCursorSurface(const CursorStyleSpec* explicitStyle = nullptr);
    void cancelParentCursorRestore();
    void scheduleParentCursorRestore();
    void attemptParentCursorRestore(quint64 token, int remainingAttempts);

    void showTooltip(const QString& text, const QRect& anchorRect);
    void hideTooltip();

    bool eventFilter(QObject* obj, QEvent* event) override;

    QObject* m_viewModel = nullptr;
    Appearance m_appearance;
    QQuickView* m_view = nullptr;
    QQuickItem* m_rootItem = nullptr;
    ToolbarTooltipController m_tooltip;
    QWidget* m_parentWidget = nullptr;
    QList<QRect> m_dragBounds;

    // Drag state
    QPoint m_dragStartViewPos;
    QPoint m_dragStartCursorPos;
    bool m_isDragging = false;

    quint64 m_parentCursorRestoreToken = 0;
    QString m_cursorSurfaceId;
    QString m_cursorOwnerId;
    std::unique_ptr<ToolbarOverflowPopup> m_overflow;
    QRect m_overflowBounds;   // global
};

} // namespace SnapTray
