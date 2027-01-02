#pragma once

#include "recording/RecordingAudioStatus.h"
#include <optional>
#include <QObject>
#include <QRect>
#include <QPointer>
#include <QString>
#include <QWindow>  // for WId

class QQuickView;
class QQuickItem;
class QShortcut;
class QEvent;

class TestRecordingStartup;
class TestRecordingCaptureExclusion;

namespace SnapTray {

/**
 * @brief QML-based recording control bar.
 *
 * Drop-in replacement for RecordingControlBar (QWidget-based).
 * Uses QQuickView to render the control bar with GPU-accelerated rendering.
 *
 * Features:
 *   - Fixed status, duration and per-source audio summary
 *   - Duration, region size, FPS display
 *   - Pause/Resume and Stop buttons
 *   - Glass effect background
 *   - Drag to reposition
 *   - QML tooltip on button hover
 *
 * Usage:
 *   auto* bar = new QmlRecordingControlBar();
 *   bar->show();
 *   bar->positionNear(recordingRegion);
 */
class QmlRecordingControlBar : public QObject
{
    Q_OBJECT

public:
    enum class LoadMode { Immediate, Deferred };
    explicit QmlRecordingControlBar(QObject* parent = nullptr, LoadMode mode = LoadMode::Immediate);
    void loadAsync();
    bool isReady() const { return m_rootItem != nullptr; }
    ~QmlRecordingControlBar() override;

    void show();
    void hide();
    void close();

    WId winId() const;
    void raiseAboveMenuBar();
    void setExcludedFromCapture(bool excluded);
    // GUI-thread snapshot: CGWindowIDs on macOS, native window IDs elsewhere.
    // macOS needs both windows registered before capture initialization.
    // Windows applies capture exclusion to the tooltip when it is created.
    QList<quintptr> prepareCaptureExclusions();

    void positionNear(const QRect& recordingRegion);
    void updateDuration(qint64 elapsedMs);
    void setPaused(bool paused);
    void setPreparing(bool preparing);
    void setPreparingStatus(const QString& status);
    void updateRegionSize(int width, int height);
    void updateFps(double fps);
    void setAudioStatus(const RecordingAudioStatus& status);
    // Hover tooltips name the stop outcome and the configured global hotkeys.
    void setStopOpensPreview(bool opensPreview);
    void setShortcutHints(const QString& pauseResumeHotkey, const QString& stopHotkey);

signals:
    void loadFinished(bool success);
    void stopRequested();
    void cancelRequested();
    void pauseRequested();
    void resumeRequested();

private slots:
    void onLoadFinished(bool success);
    void onButtonHovered(int buttonId, double anchorX, double anchorY,
                         double anchorW, double anchorH);
    void onButtonUnhovered();
    void onDragStarted();
    void onDragFinished();
    void onDragMoved(double deltaX, double deltaY);
    void onWidthChanged();

private:
    friend class ::TestRecordingStartup;
    friend class ::TestRecordingCaptureExclusion;
    void ensureView();
    void bindView();
    void syncAudio();
    void constrainToScreen(QScreen* screen);
    void ensureTooltipView();
    void applyPlatformWindowFlags();
    void applyTooltipWindowFlags();
    void setupConnections();
    QString formatDuration(qint64 ms) const;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void syncCursorSurface();

    void showTooltip(const QString& text, const QRect& anchorRect);
    void hideTooltip();
    QString tooltipForButton(int buttonId) const;

    QQuickView* m_view = nullptr;
    QQuickItem* m_rootItem = nullptr;
    QShortcut* m_escShortcut = nullptr;
    QQuickView* m_tooltipView = nullptr;
    QQuickItem* m_tooltipRootItem = nullptr;

    QRect m_recordingRegion;
    std::optional<RecordingAudioStatus> m_audioStatus;
    bool m_isPaused = false;
    bool m_preparing = false;
    QString m_preparingStatus;
    qint64 m_elapsedMs = 0;
    QSize m_regionSize;
    double m_fps = 0;
    bool m_sizing = false;
    QMetaObject::Connection m_screenConnection;
    bool m_stopOpensPreview = false;
    QString m_pauseResumeHotkey;
    QString m_stopHotkey;

    // For drag: track where the view started
    QPoint m_dragStartViewPos;
    QPoint m_dragStartCursorPos;

    // For re-centering after width change
    bool m_isDragging = false;
    quint64 m_tooltipRequestId = 0;
    bool m_captureExclusionsPrepared = false;
    QString m_cursorSurfaceId;
    QString m_cursorOwnerId;
};

} // namespace SnapTray
