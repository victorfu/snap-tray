#ifndef MAGNIFIEROVERLAY_H
#define MAGNIFIEROVERLAY_H

#include <QElapsedTimer>
#include <QRegion>
#include <QPoint>
#include <QTimer>
#include <QRect>
#include <QSize>
#include <QWidget>

#include "region/CursorColorDotPainter.h"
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
                    const QRect& selectionRect = QRect());
    void hideOverlay();
    bool hasPaintedSinceShow() const { return m_hasPaintedSinceShow; }
    void paintFallback(QPainter& painter, const QSize& viewportSize);

    // Color Dot label format, switched with Shift. Starts as hex.
    CursorColorDotPainter::LabelFormat colorDotLabelFormat() const { return m_colorDotLabelFormat; }
    void toggleColorDotLabelFormat();

signals:
    // The companion changed without the cursor moving (the Color Dot label
    // fading in or switching format). A host painting the companion itself
    // should repaint it.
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
    void drawColorDot(QPainter& painter, const QSize& viewportSize);
    void updateColorLabelState();
    void advanceColorLabelFade();
    void requestCompanionRepaint();

    MagnifierPanel* m_panel = nullptr;
    QWidget* m_host = nullptr;
    const QPixmap* m_backgroundPixmap = nullptr;
    QPoint m_cursorPos;
    QRegion m_lastCompanionRegion;
    QRect m_selectionRect;  // Shaded on the rulers
    RegionCaptureSettingsManager::CursorCompanionStyle m_style =
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    QPixmap m_beaverPixmap;
    SelectionDirtyRegionPlanner m_dirtyRegionPlanner;
    bool m_hasPaintedSinceShow = false;

    // Color Dot label: hidden while the cursor moves, grows in at rest.
    CursorColorDotPainter::LabelFormat m_colorDotLabelFormat =
        CursorColorDotPainter::LabelFormat::Hex;
    QTimer m_colorLabelDwellTimer;
    QTimer m_colorLabelFadeTimer;
    QElapsedTimer m_colorLabelFadeClock;
    QPoint m_colorLabelCursorPos;
    bool m_hasColorLabelCursorPos = false;
    qreal m_colorLabelProgress = 0.0;
};

#endif // MAGNIFIEROVERLAY_H
