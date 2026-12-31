#ifndef CAPTUREMANAGER_H
#define CAPTUREMANAGER_H

#include <QObject>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>

#include "settings/RegionCaptureSettingsManager.h"
#include "PlatformFeatures.h"
#include "capture/ScreenshotOrigin.h"
#include "platform/PreviousAppFocus.h"
#ifdef Q_OS_MACOS
#include "platform/MacDockPresence.h"
#endif
#include "region/CapturePerfRecorder.h"

class PostCaptureCard;
class RegionSelector;
class RegionExportManager;
namespace snaptray::capture {
class OwnWindowCaptureHider;
}
namespace SnapTray {
class QmlDelayedCaptureIndicator;
}
class QScreen;
class QTimer;
class PinWindowManager;
class WindowDetector;

class CaptureManager : public QObject
{
    Q_OBJECT
    friend class tst_FullScreenCapture;
    friend class tst_DelayedCapture;
    friend class tst_MainApplicationTrayMenu;

public:
    explicit CaptureManager(PinWindowManager *pinManager, QObject *parent = nullptr);
    ~CaptureManager();

    bool isActive() const;
    bool hasCompleteSelection() const;
    void triggerFinishSelection();
    void cancelCapture();
    void setRegionPausedForSettings(bool paused);
    void dismissPostCaptureCard();
    void cycleOrSwitchCaptureScreenByCursor();
    bool startHistoryReplay(const QString& entryId);
    bool isFullScreenCaptureInProgress() const;

    // Delayed capture: a visible countdown, then a normal region capture of the
    // screen under the cursor. Nothing is grabbed until the countdown ends, so
    // menus and hover states opened meanwhile are what gets captured.
    bool isDelayedCapturePending() const;
    int delayedCaptureRemainingSeconds() const;
    void cancelDelayedCapture();
    // Call when the user opens another SnapTray window, so that a capture still
    // saving in the background does not take focus away from it.
    void keepFocusOnChosenWindow() { m_previousAppFocus.noteUserChoice(); }
    // Gives the keyboard back to a region capture still on screen, or to its open dialog.
    bool focusVisibleCapture();

    // A region capture started by `snaptray gui` with script options. When
    // reportResult is set the capture ends with scriptedCaptureFinished or
    // scriptedCaptureCancelled instead of the usual pin, and only pins when
    // pinResult asks for it.
    struct ScriptedCaptureOptions {
        QRect initialGlobalRegion;   // empty: no initial selection
        bool acceptOnSelect = false; // finish on mouse release, no toolbar
        bool reportResult = false;
        bool pinResult = false;
    };
    bool startScriptedRegionCapture(const ScriptedCaptureOptions& options);
    bool isScriptedCapturePending() const { return m_scriptedCapturePending; }

public slots:
    void startRegionCapture(bool showShortcutHintsOnEntry = false);
    void startDelayedRegionCapture(int delaySeconds, bool showShortcutHintsOnEntry = true);
    void startQuickPinCapture();
    // Selects a region and runs OCR on release, without the toolbar.
    // Shows an error toast instead when OCR is unavailable.
    void startQuickOCRCapture();
    void startRegionCaptureWithPreset(const QRect &region, QScreen *screen);
    // Captures the screen under the cursor without region selection.
    void startFullScreenCapture();

signals:
    void captureStarted();
    void captureCompleted(const QPixmap &screenshot);
    void captureCancelled();
    void saveCompleted(const QPixmap &screenshot, const QString &filePath);
    void saveFailed(const QString &filePath, const QString &error);
    void copyCompleted(const QPixmap &screenshot);
    void copyFailed(const QString& message);
    // The full screen capture no longer owns the screen (grabbed and exported,
    // handed to the editor, failed, or cancelled).
    void fullScreenCaptureFinished();
    // A delayed capture countdown started (pending) or ended (finished or cancelled).
    void delayedCaptureStateChanged(bool pending);
    // Seconds left in the delayed capture countdown; emitted on every tick.
    void delayedCaptureCountdownChanged(int remainingSeconds);
    // End of a scripted capture that asked for its result.
    void scriptedCaptureFinished(const QPixmap& screenshot, const QRect& globalRect);
    void scriptedCaptureCancelled();

private slots:
    void prewarmWindowDetector();
    void onRegionSelected(const QPixmap &screenshot, const QPoint &globalPosition, const QRect &globalRect);
    void onSelectionCancelled();

private:
    enum class CaptureEntryMode {
        Region,
        QuickPin,
        QuickOCR
    };

    void startCaptureInternal(CaptureEntryMode mode, bool showShortcutHintsOnEntry);
    void createRegionSelectorForMode(CaptureEntryMode mode, bool showShortcutHintsOnEntry,
                                     snaptray::region::CaptureTimeline timeline = {});
    void initializeRegionSelector(QScreen *targetScreen,
                                  const QPixmap &preCapture,
                                  CaptureEntryMode mode,
                                  snaptray::region::CaptureTimeline timeline = {});
    void showPreparedRegionSelector(QScreen *targetScreen);
    void returnFocusWhenSelectorCloses();
    void refreshWindowDetectorForCapture(QScreen *screen);
    void refreshWindowDetectorAsync(QScreen *screen);
    RegionSelector *createRegionSelector(bool showShortcutHintsOnEntry);
    void startPresetRegionCapture(QScreen *screen, const QRect &region, const QPixmap &preCapture,
                                  bool quickPinMode = false);
    void cancelPendingScriptedCapture();
    void startFullScreenCaptureOnScreen(QScreen *screen);
    void scheduleFullScreenGrab(QScreen *screen, quint64 generation, int settleRound);
    void captureFullScreenAfterHidingOwnWindows(QScreen *screen);
    void abortPendingFullScreenCapture();
    void exportFullScreenCapture(QScreen *screen,
                                 const QPixmap &snapshot,
                                 RegionCaptureSettingsManager::FullScreenCaptureAction action);
    enum class PrimaryAction { Pin, Copy, Save };
    void afterScreenshot(const QPixmap& pixmap, ScreenshotOrigin origin, QScreen* screen,
                         PrimaryAction primary, quint64 generation, const QString& error = {},
                         quint64 automaticCopyRequest = 0);
    void copyScreenshotImage(const QImage& image, PlatformFeatures::ClipboardCopyCompletion done,
                             quint64 reservedRequest = 0);
    QPointer<PostCaptureCard> m_postCaptureCard;
    // Dismissing the card also invalidates presentation by outstanding exports.
    quint64 m_postCaptureGeneration = 0;
    quint64 m_activeCaptureGeneration = 0;
    void finishFullScreenExport();
    QPixmap captureSnapshot(QScreen *screen) const;
    void beginCountdown(QScreen* screen, int seconds, bool showHints, const QRect& localRegion = {});
    void tickDelayedCapture();
    void finishDelayedCaptureCountdown();
    void clearDelayedCaptureState();

    QPointer<RegionSelector> m_regionSelector;
    SnapTray::PreviousAppFocus m_previousAppFocus;
#ifdef Q_OS_MACOS
    std::unique_ptr<SnapTray::DockPresenceClaim> m_dockPresence;
#endif
    QPointer<RegionExportManager> m_fullScreenExport;
    std::unique_ptr<snaptray::capture::OwnWindowCaptureHider> m_ownWindowHider;
    bool m_fullScreenCapturePending = false;
    quint64 m_fullScreenCaptureGeneration = 0;
    std::unique_ptr<SnapTray::QmlDelayedCaptureIndicator> m_delayedCaptureIndicator;
    QTimer* m_delayedCaptureTimer = nullptr;
    QPointer<QScreen> m_delayedRegionScreen;
    QRect m_delayedLocalRegion;
    bool m_delayedCapturePending = false;
    bool m_delayedCaptureShowShortcutHints = true;
    int m_delayedCaptureRemainingSeconds = 0;
    quint64 m_delayedCaptureGeneration = 0;
    // Test hook: shorten the one-second countdown tick.
    int m_delayedCaptureTickIntervalMs = 1000;
    // Test hooks: replace the platform screen grab and clipboard write.
    std::function<QPixmap(QScreen*)> m_snapshotOverride;
    std::function<void(const QImage&, PlatformFeatures::ClipboardCopyCompletion)> m_clipboardWriterOverride;
    ScriptedCaptureOptions m_scriptedCapture;
    bool m_scriptedCapturePending = false;
    PinWindowManager *m_pinManager;
    WindowDetector *m_windowDetector;
};

#endif // CAPTUREMANAGER_H
