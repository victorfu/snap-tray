#ifndef MAGNIFIEROVERLAY_H
#define MAGNIFIEROVERLAY_H

#include "region/SmartFocus.h"
#include <QRegion>
#include <QPoint>
#include <QVariantAnimation>
#include <QElapsedTimer>
#include <QRect>
#include <QSize>
#include <QWidget>

#include "region/SelectionDirtyRegionPlanner.h"
#include "settings/RegionCaptureSettingsManager.h"

class MagnifierPanel;
class QPixmap;
class QPainter;
class TestRegionSelectorStyleSync;

/**
 * @brief Transparent top-level window that renders the RegionSelector magnifier.
 *
 * The RegionSelector toolbar became a detached top-level QQuickView in
 * fdac97c3721e5d02710a2796e4295d873e32c840, which changed the visual stacking
 * order compared to the old in-window painter path. This overlay restores the
 * previous UX by rendering the magnifier above detached floating toolbars while
 * keeping the magnifier appearance and positioning unchanged.
 */
class MagnifierOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit MagnifierOverlay(MagnifierPanel* panel, QWidget* parent = nullptr);
    ~MagnifierOverlay() override = default;

    void syncToHost(QWidget* host,
                    const QPoint& cursorPos,
                    const QPixmap* backgroundPixmap,
                    RegionCaptureSettingsManager::CursorCompanionStyle style,
                    bool shouldShow,
                    const QRect& selectionRect = QRect(),
                    const QRect& focusTarget = {},
                    qreal captureDpr = 1.0);
    void setHintExclusion(const QRect& rect) { m_hintExclusion = rect; }
    QRegion companionRegion() const;
    void hideOverlay();
    bool hasPaintedSinceShow() const { return m_hasPaintedSinceShow; }
    void paintFallback(QPainter& painter, const QSize& viewportSize);

signals:
    void firstFramePainted();
    // Recompute both host and detached dirty regions during a focus transition.
    void companionRepaintRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    friend class TestRegionSelectorStyleSync;

    QRect hostGlobalRect() const;
    QPoint currentHostCursorPos() const;
    void drawBeaver(QPainter& painter, const QSize& viewportSize);
    void paintCurrentStyle(QPainter& painter, const QSize& viewportSize);
    void updateSpotlight(const QRect& target);
    void paintSpotlight(QPainter& painter);
    QRectF spotlightRect() const;
    void drawFocusFrame(QPainter& painter);

    MagnifierPanel* m_panel = nullptr;
    QWidget* m_host = nullptr;
    const QPixmap* m_backgroundPixmap = nullptr;
    QPoint m_cursorPos;
    QRegion m_lastCompanionRegion;
    QRect m_selectionRect;
    QRect m_hintExclusion;
    QRect m_lastHintExclusion;
    QRect m_focusTarget;
    QRectF m_transitionStart;
    QVariantAnimation m_transition;
    QElapsedTimer m_motionClock;
    QPoint m_motionOrigin;
    int m_spotRadius = SmartFocus::kSpotRadius;
    qreal m_captureDpr = 1.0;
    RegionCaptureSettingsManager::CursorCompanionStyle m_style =
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    QPixmap m_beaverPixmap;
    SelectionDirtyRegionPlanner m_dirtyRegionPlanner;
    bool m_hasPaintedSinceShow = false;
};

#endif // MAGNIFIEROVERLAY_H
