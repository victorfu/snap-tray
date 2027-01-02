#include "CaptureManager.h"
#include "RegionSelector.h"
#include "PinWindowManager.h"
#include "PinWindow.h"
#include "ImageColorSpaceHelper.h"
#include "capture/OwnWindowCaptureHider.h"
#include "capture/ScreenSnapshot.h"
#include "capture/PostCaptureCard.h"
#include "pinwindow/PinWindowPlacement.h"
#include "platform/WindowLevel.h"
#include "WindowDetector.h"
#include "PlatformFeatures.h"
#include "annotations/AnnotationLayer.h"
#include "history/AnnotationSerializer.h"
#include "history/HistoryRecorder.h"
#include "history/HistoryReplayDocument.h"
#include "history/HistoryStore.h"
#include "region/RegionExportManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "region/CapturePerfRecorder.h"
#include "pinwindow/RegionLayoutManager.h"
#include "qml/QmlDelayedCaptureIndicator.h"
#include "qml/QmlToast.h"

#include <QDebug>
#include <QGuiApplication>
#include <QApplication>
#include <QScreen>
#include <QCursor>
#include <QKeyEvent>
#include <QDialog>
#include <QImage>
#include <QTimer>
#include <optional>

namespace {

using FullScreenCaptureAction = RegionCaptureSettingsManager::FullScreenCaptureAction;

QScreen* screenAtCursor()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    return screen;
}

// Close popups/modals only after the frame has been captured so they can be included.
void closeTransientWindows(QWidget* popup, QWidget* modal)
{
    if (popup) {
        popup->close();
    }
    if (modal) {
        if (QDialog* dialog = qobject_cast<QDialog*>(modal)) {
            dialog->reject();
        } else {
            modal->close();
        }
    }
}

QString monitorIdentifier(QScreen* screen)
{
    const int monitorIndex = QGuiApplication::screens().indexOf(screen);
    return monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown");
}

SnapTray::CaptureSessionWriteRequest makeFullScreenHistoryRequest(
    const QPixmap& snapshot, const QImage& resultImage, const QRect& localRect, QScreen* screen)
{
    const AnnotationLayer emptyAnnotations;

    SnapTray::CaptureSessionWriteRequest request;
    request.id = SnapTray::HistoryStore::newEntryId(request.createdAt);
    request.canvasImage = snapshot.toImage();
    request.resultImage = resultImage;
    request.selectionRect = localRect;
    request.annotationsJson = SnapTray::serializeAnnotationLayer(emptyAnnotations);
    request.devicePixelRatio = screen->devicePixelRatio();
    request.canvasLogicalSize = screen->geometry().size();
    request.maxEntries = PinWindowSettingsManager::instance().loadMaxCacheFiles();
    return request;
}

void applyScreenshotOrigin(PinWindow* pin, const ScreenshotOrigin& origin, QScreen* screen)
{
    pin->setHistoryOrigin(origin.id, origin.beautify);
    if (screen && !origin.globalRect.isEmpty() && PlatformFeatures::instance().capabilities().supportsLiveCapture)
        pin->setSourceRegion(origin.globalRect, screen);
    if (!origin.layout.isEmpty())
        pin->setMultiRegionData(origin.layout);
}

QScreen* chooseReplayScreen(const SnapTray::HistoryEntry& entry)
{
    if (entry.canvasLogicalSize.isValid()) {
        const auto screens = QGuiApplication::screens();
        for (QScreen* screen : screens) {
            if (screen && screen->geometry().size() == entry.canvasLogicalSize) {
                return screen;
            }
        }
    }

    return screenAtCursor();
}

} // namespace

CaptureManager::CaptureManager(PinWindowManager *pinManager, QObject *parent)
    : QObject(parent)
    , m_regionSelector(nullptr)
    , m_pinManager(pinManager)
    , m_windowDetector(PlatformFeatures::instance().createWindowDetector(this))
    , m_ownWindowHider(std::make_unique<snaptray::capture::OwnWindowCaptureHider>())
{
    connect(this, &CaptureManager::captureStarted, this, [this] {
        dismissPostCaptureCard();
        m_activeCaptureGeneration = m_postCaptureGeneration;
    });
}

CaptureManager::~CaptureManager()
{
    delete m_postCaptureCard.data();
}

bool CaptureManager::isActive() const
{
    // A full-screen capture owns the screen until it is grabbed and exported, and
    // a delayed capture owns it while counting down, so other capture, canvas and
    // recording entry points must stay out.
    return (m_regionSelector && (m_regionSelector->isVisible() || m_regionSelector->isPausedForSettings()
                                 || m_regionSelector->hasPendingExport()))
        || isFullScreenCaptureInProgress()
        || m_delayedCapturePending;
}

bool CaptureManager::hasCompleteSelection() const
{
    return m_regionSelector && m_regionSelector->isVisible() &&
           m_regionSelector->isSelectionComplete();
}

bool CaptureManager::focusVisibleCapture()
{
    if (!m_regionSelector || !m_regionSelector->isVisible()) {
        return false;
    }
    m_regionSelector->takeKeyboard();
    return true;
}

void CaptureManager::triggerFinishSelection()
{
    if (m_regionSelector && m_regionSelector->isVisible()) {
        QKeyEvent event(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(m_regionSelector, &event);
    }
}

void CaptureManager::setRegionPausedForSettings(bool paused)
{
    if (m_regionSelector && (!paused || hasCompleteSelection())) {
#ifdef Q_OS_MACOS
        // Leaving the Dock when Settings closes deactivates the app, which would
        // cancel the capture. Stay there until the capture ends.
        if (paused && !m_dockPresence) {
            m_dockPresence = std::make_unique<SnapTray::DockPresenceClaim>();
        }
#endif
        m_regionSelector->setPausedForSettings(paused);
    }
}

void CaptureManager::cancelCapture()
{
    if (m_delayedCapturePending) {
        qDebug() << "CaptureManager: Cancelling delayed capture countdown";
        cancelDelayedCapture();
    }

    if (m_fullScreenCapturePending) {
        qDebug() << "CaptureManager: Cancelling pending full screen capture";
        abortPendingFullScreenCapture();
    }

    if (m_regionSelector && (m_regionSelector->isVisible() || m_regionSelector->isPausedForSettings())) {
        qDebug() << "CaptureManager: Cancelling active capture via CLI";
        m_regionSelector->close();
    }
}

void CaptureManager::cycleOrSwitchCaptureScreenByCursor()
{
    using snaptray::region::CapturePerfRecorder;
    if (!m_regionSelector || !m_regionSelector->isVisible()) {
        CapturePerfRecorder::recordEvent("RegionHotkey.busy");
        return;
    }

    QScreen* cursorScreen = screenAtCursor();
    if (!cursorScreen) {
        CapturePerfRecorder::recordEvent("RegionHotkey.noScreen");
        return;
    }

    if (m_regionSelector->screen() == cursorScreen) {
        CapturePerfRecorder::recordEvent("RegionHotkey.sameScreen");
    } else {
        CapturePerfRecorder::recordEvent("RegionHotkey.switchRequested");
    }
    // The user may be coming back from the Library or a pin.
    m_regionSelector->returnToCapture(cursorScreen);
}

bool CaptureManager::startHistoryReplay(const QString& entryId)
{
    if (entryId.isEmpty() || isFullScreenCaptureInProgress() || m_delayedCapturePending
        || (m_regionSelector && (m_regionSelector->isPausedForSettings() || m_regionSelector->hasPendingExport()))) {
        return false;
    }

    if (m_regionSelector && m_regionSelector->isVisible()) {
        return m_regionSelector->beginHistoryReplay(entryId);
    }

    if (m_regionSelector) {
        m_regionSelector->close();
    }

    const auto entry = SnapTray::HistoryStore::loadEntry(entryId);
    if (!entry.has_value()) {
        return false;
    }

    // Find out that the entry opens before the screen is grabbed and a
    // selector covers it: a damaged entry starts no capture at all.
    QString replayError;
    if (!SnapTray::loadHistoryReplayDocument(*entry, &replayError)) {
        qWarning() << "CaptureManager: cannot replay history entry" << entryId << "-" << replayError;
        return false;
    }

    emit captureStarted();
    QScreen* targetScreen = chooseReplayScreen(*entry);
    if (!targetScreen) {
        qCritical() << "CaptureManager: No valid screen available for history replay";
        emit captureCancelled();
        return false;
    }

    refreshWindowDetectorForCapture(targetScreen);

    QWidget* popup = QApplication::activePopupWidget();
    QWidget* modal = QApplication::activeModalWidget();
    SnapTray::QmlToast::keepScreenToastOutOfCapture();
    const QPixmap preCapture = snaptray::capture::captureScreenSnapshot(targetScreen);
    closeTransientWindows(popup, modal);

    createRegionSelectorForMode(CaptureEntryMode::Region, false);
    initializeRegionSelector(targetScreen, preCapture, CaptureEntryMode::Region);
    if (!m_regionSelector || !m_regionSelector->beginHistoryReplay(entryId)) {
        if (m_regionSelector) {
            m_regionSelector->close();
        }
        emit captureCancelled();
        return false;
    }

    return true;
}

void CaptureManager::startRegionCapture(bool showShortcutHintsOnEntry)
{
    startCaptureInternal(CaptureEntryMode::Region, showShortcutHintsOnEntry);
}

void CaptureManager::startQuickPinCapture()
{
    startCaptureInternal(CaptureEntryMode::QuickPin, false);
}

void CaptureManager::startQuickOCRCapture()
{
    if (!PlatformFeatures::instance().isOCRAvailable()) {
        // A saved shortcut still fires when OCR later becomes unavailable
        // (for example a removed Windows language pack): say why nothing opens.
        qWarning() << "CaptureManager: Quick OCR requested but OCR is unavailable";
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Error,
            RegionSelector::tr("OCR"), RegionSelector::tr("OCR is unavailable"));
        return;
    }
    startCaptureInternal(CaptureEntryMode::QuickOCR, false);
}

void CaptureManager::startCaptureInternal(CaptureEntryMode mode, bool showShortcutHintsOnEntry)
{
    // Skip if already in capture mode
    if (isActive()) {
        return;
    }

    const auto timeline = snaptray::region::CaptureTimeline::start();
    snaptray::region::CapturePerfScope capturePerfScope("CaptureManager.startCaptureInternal");
    // Clean up any existing selector (QPointer auto-nulls when deleted)
    if (m_regionSelector) {
        m_regionSelector->close();
    }

    emit captureStarted();
    // 1. Determine target screen (the screen where cursor is located)
    QScreen *targetScreen = screenAtCursor();

    if (!targetScreen) {
        if (mode == CaptureEntryMode::QuickPin) {
            qCritical() << "CaptureManager: No valid screen available for quick pin capture";
        } else if (mode == CaptureEntryMode::QuickOCR) {
            qCritical() << "CaptureManager: No valid screen available for quick OCR capture";
        } else {
            qCritical() << "CaptureManager: No valid screen available for region capture";
        }
        return;
    }

    // 2. Keep detector state in sync with the frame we capture.
    {
        snaptray::region::CapturePerfScope detectorPerfScope(
            "CaptureManager.refreshWindowDetectorForCapture");
        refreshWindowDetectorForCapture(targetScreen);
    }
    timeline.mark("Capture.detectorReturned");

    // 3. Capture screenshot while popup/modal is still visible. The selector
    //    and its native windows are created hidden while the frame is copied.
    QWidget *popup = QApplication::activePopupWidget();
    QWidget *modal = QApplication::activeModalWidget();

    QPixmap preCapture;
    const QPointer<QScreen> capturedScreen(targetScreen);
    // A toast from the previous action may still be on screen.
    SnapTray::QmlToast::keepScreenToastOutOfCapture();
    {
        snaptray::region::CapturePerfScope snapshotPerfScope(
            "CaptureManager.captureScreenSnapshot");
        auto snapshot = m_snapshotOverride
            ? snaptray::capture::PendingScreenSnapshot(m_snapshotOverride(targetScreen))
            : snaptray::capture::PendingScreenSnapshot(targetScreen);
        createRegionSelectorForMode(mode, showShortcutHintsOnEntry, timeline);
        m_regionSelector->prepareHiddenWindows(targetScreen, mode == CaptureEntryMode::Region,
                                               [&snapshot] { return !snapshot.isReady(); });
        timeline.mark("Capture.windowsPrepared");
        preCapture = snapshot.take();
    }
    timeline.mark("Capture.snapshotReturned");

    // 4. Close popup/modal AFTER screenshot
    closeTransientWindows(popup, modal);

    if (!capturedScreen) {
        // Creating windows can deliver a display removal.
        qWarning() << "CaptureManager: Target screen disconnected during capture";
        m_regionSelector->close();
        emit captureCancelled();
        return;
    }

    {
        snaptray::region::CapturePerfScope selectorPerfScope(
            "CaptureManager.initializeRegionSelector");
        initializeRegionSelector(targetScreen, preCapture, mode, timeline);
    }
}

bool CaptureManager::isDelayedCapturePending() const
{
    return m_delayedCapturePending;
}

int CaptureManager::delayedCaptureRemainingSeconds() const
{
    return m_delayedCapturePending ? m_delayedCaptureRemainingSeconds : 0;
}

void CaptureManager::startDelayedRegionCapture(int delaySeconds, bool showShortcutHintsOnEntry)
{
    // Skip if already in capture mode (including another countdown)
    if (isActive()) {
        return;
    }

    if (!RegionCaptureSettingsManager::isValidDelayedCaptureSeconds(delaySeconds)) {
        qWarning() << "CaptureManager: Invalid delayed capture delay" << delaySeconds
                   << "- using default";
        delaySeconds = RegionCaptureSettingsManager::kDefaultDelayedCaptureSeconds;
    }

    QScreen* indicatorScreen = screenAtCursor();
    if (!indicatorScreen) {
        qCritical() << "CaptureManager: No valid screen available for delayed capture";
        return;
    }

    if (m_regionSelector) {
        m_regionSelector->close();
    }

    beginCountdown(indicatorScreen, delaySeconds, showShortcutHintsOnEntry);
}

void CaptureManager::beginCountdown(QScreen* indicatorScreen, int delaySeconds,
                                    bool showShortcutHintsOnEntry, const QRect& localRegion)
{
    m_delayedRegionScreen = indicatorScreen;
    m_delayedLocalRegion = localRegion;
    if (!m_delayedCaptureTimer) {
        m_delayedCaptureTimer = new QTimer(this);
        connect(m_delayedCaptureTimer, &QTimer::timeout,
                this, &CaptureManager::tickDelayedCapture);
    }
    if (!m_delayedCaptureIndicator) {
        m_delayedCaptureIndicator = std::make_unique<SnapTray::QmlDelayedCaptureIndicator>();
    }

    ++m_delayedCaptureGeneration;
    m_delayedCapturePending = true;
    m_delayedCaptureShowShortcutHints = showShortcutHintsOnEntry;
    m_delayedCaptureRemainingSeconds = delaySeconds;

    // Only a toolbar countdown locks the target to the original display.
    m_delayedCaptureIndicator->show(indicatorScreen, m_delayedCaptureRemainingSeconds);
    m_delayedCaptureTimer->start(m_delayedCaptureTickIntervalMs);

    emit delayedCaptureStateChanged(true);
    emit delayedCaptureCountdownChanged(m_delayedCaptureRemainingSeconds);
}

void CaptureManager::tickDelayedCapture()
{
    if (!m_delayedCapturePending) {
        return;
    }

    --m_delayedCaptureRemainingSeconds;
    if (m_delayedCaptureRemainingSeconds > 0) {
        m_delayedCaptureIndicator->setRemainingSeconds(m_delayedCaptureRemainingSeconds);
        emit delayedCaptureCountdownChanged(m_delayedCaptureRemainingSeconds);
        return;
    }

    m_delayedCaptureTimer->stop();
    emit delayedCaptureCountdownChanged(0);

    // The indicator must not appear in the capture: hide it, then give the
    // compositor a frame to present without it before grabbing the screen.
    m_delayedCaptureIndicator->hide();
    const quint64 generation = m_delayedCaptureGeneration;
    QTimer::singleShot(snaptray::capture::OwnWindowCaptureHider::kSettleDelayMs, this,
                       [this, generation]() {
        if (!m_delayedCapturePending || generation != m_delayedCaptureGeneration) {
            return;  // Cancelled while waiting for the compositor.
        }
        finishDelayedCaptureCountdown();
    });
}

void CaptureManager::finishDelayedCaptureCountdown()
{
    const auto screen = m_delayedRegionScreen;
    const QRect localRegion = m_delayedLocalRegion;
    const bool showShortcutHints = m_delayedCaptureShowShortcutHints;
    clearDelayedCaptureState();
    emit delayedCaptureStateChanged(false);

    if (localRegion.isValid()) {
        // A disconnected or resized display must not redirect a preset to another monitor.
        if (!screen || !QRect(QPoint(), screen->size()).contains(localRegion)) {
            emit captureCancelled();
            return;
        }
        SnapTray::QmlToast::keepScreenToastOutOfCapture();
        const auto snapshot = captureSnapshot(screen);
        if (!snapshot.isNull() && screen) {
            closeTransientWindows(QApplication::activePopupWidget(), QApplication::activeModalWidget());
        }
        // Dismissing a dialog can deliver a screen removal before the selector opens.
        if (snapshot.isNull() || !screen) {
            emit captureCancelled();
            return;
        }
        startPresetRegionCapture(screen, localRegion.translated(screen->geometry().topLeft()), snapshot);
        // The cursor may have moved to another display during the countdown.
        if (m_regionSelector)
            m_regionSelector->deferScreenSwitchUntilCursorReturns();
        return;
    }

    // Tray and hotkey captures still follow the cursor.
    startCaptureInternal(CaptureEntryMode::Region, showShortcutHints);
}

void CaptureManager::cancelDelayedCapture()
{
    if (!m_delayedCapturePending) {
        return;
    }

    clearDelayedCaptureState();
    emit delayedCaptureStateChanged(false);
    emit captureCancelled();
}

void CaptureManager::clearDelayedCaptureState()
{
    ++m_delayedCaptureGeneration;
    m_delayedRegionScreen.clear();
    m_delayedLocalRegion = {};
    m_delayedCapturePending = false;
    m_delayedCaptureRemainingSeconds = 0;
    if (m_delayedCaptureTimer) {
        m_delayedCaptureTimer->stop();
    }
    if (m_delayedCaptureIndicator) {
        m_delayedCaptureIndicator->hide();
    }
}

void CaptureManager::onRegionSelected(const QPixmap &screenshot, const QPoint &globalPosition, const QRect &globalRect)
{
    // m_regionSelector will auto-null via QPointer when WA_DeleteOnClose triggers

    const bool scripted = m_scriptedCapturePending;
    const bool createPin = !scripted || m_scriptedCapture.pinResult;

    ScreenshotOrigin origin = m_regionSelector ? m_regionSelector->lastScreenshotOrigin() : ScreenshotOrigin{};
    origin.globalRect = globalRect;
    QScreen* targetScreen = globalRect.isEmpty() ? nullptr : QGuiApplication::screenAt(globalRect.center());
    if (!targetScreen)
        targetScreen = QGuiApplication::screenAt(globalPosition);
    if (!targetScreen && m_regionSelector)
        targetScreen = m_regionSelector->screen();

    if (m_pinManager && createPin) {
        const auto look = m_regionSelector ? m_regionSelector->activeAppearance() : std::nullopt;
        const bool layered = look && !m_regionSelector->pinBase().isNull();
        PinWindow* window = m_pinManager->createPinWindow(layered ? m_regionSelector->pinBase() : screenshot,
                                                         globalPosition, false);
        if (window) {
            applyScreenshotOrigin(window, origin, targetScreen);
            if (layered) window->applyCaptureAppearance(*look, m_regionSelector->takePinItems());
            window->showPreparedWindow();
            if (m_pinManager->arePinsHidden()) {
                m_pinManager->setAllPinsVisible(true);
            }
        }
    }

    if (!scripted && m_regionSelector && !globalRect.isEmpty()) {
        afterScreenshot(screenshot, origin, targetScreen, PrimaryAction::Pin, m_activeCaptureGeneration);
    }
    if (scripted) {
        m_scriptedCapturePending = false;
        emit scriptedCaptureFinished(screenshot, globalRect);
    }
    emit captureCompleted(screenshot);
}

void CaptureManager::onSelectionCancelled()
{
    // m_regionSelector will auto-null via QPointer when WA_DeleteOnClose triggers
    cancelPendingScriptedCapture();
    emit captureCancelled();
}

void CaptureManager::cancelPendingScriptedCapture()
{
    if (!m_scriptedCapturePending) {
        return;
    }
    m_scriptedCapturePending = false;
    emit scriptedCaptureCancelled();
}

bool CaptureManager::startScriptedRegionCapture(const ScriptedCaptureOptions& options)
{
    if (isActive()) {
        return false;
    }
    if (m_regionSelector) {
        m_regionSelector->close();
    }

    if (options.initialGlobalRegion.isEmpty()) {
        startCaptureInternal(
            options.acceptOnSelect ? CaptureEntryMode::QuickPin : CaptureEntryMode::Region,
            !options.acceptOnSelect);
    }
    else {
        QScreen* screen = QGuiApplication::screenAt(options.initialGlobalRegion.center());
        if (!screen) {
            qWarning() << "CaptureManager: No screen contains the scripted initial region"
                       << options.initialGlobalRegion;
            return false;
        }
        emit captureStarted();
        QWidget* popup = QApplication::activePopupWidget();
        QWidget* modal = QApplication::activeModalWidget();
        SnapTray::QmlToast::keepScreenToastOutOfCapture();
        const QPixmap preCapture = captureSnapshot(screen);
        closeTransientWindows(popup, modal);
        startPresetRegionCapture(screen,
                                 options.initialGlobalRegion.intersected(screen->geometry()),
                                 preCapture,
                                 options.acceptOnSelect);
    }

    if (!m_regionSelector) {
        return false;
    }

    m_scriptedCapture = options;
    m_scriptedCapturePending = options.reportResult;
    if (m_scriptedCapturePending) {
        m_regionSelector->setPostCaptureActionsEnabled(false);
        // Copy, Save and other actions also close the selector; the script
        // then gets no capture, which is reported like a cancel.
        connect(m_regionSelector, &QObject::destroyed, this, [this]() {
            cancelPendingScriptedCapture();
        });
    }
    return true;
}

void CaptureManager::startRegionCaptureWithPreset(const QRect &region, QScreen *screen)
{
    // If already in capture mode, ignore
    if (isActive()) {
        return;
    }

    // Clean up any existing selector
    if (m_regionSelector) {
        m_regionSelector->close();
    }

    emit captureStarted();
    startPresetRegionCapture(screen, region, QPixmap());
}

void CaptureManager::startPresetRegionCapture(QScreen *screen,
                                              const QRect &region,
                                              const QPixmap &preCapture,
                                              bool quickPinMode)
{
    // Create RegionSelector
    m_regionSelector = createRegionSelector(false);
    if (quickPinMode) {
        m_regionSelector->setQuickPinMode(true);
    }

    // Keep detector state aligned with the prepared reveal flow used by normal region entry.
    if (m_windowDetector && screen) {
        refreshWindowDetectorForCapture(screen);
        m_regionSelector->setWindowDetector(m_windowDetector);
    }

    // Initialize with preset region
    m_regionSelector->initializeWithRegion(screen, region, preCapture);

    connect(m_regionSelector, &RegionSelector::regionSelected,
            this, &CaptureManager::onRegionSelected);
    connect(m_regionSelector, &RegionSelector::selectionCancelled,
            this, &CaptureManager::onSelectionCancelled);
    connect(m_regionSelector, &RegionSelector::saveCompleted,
            this, &CaptureManager::saveCompleted);
    connect(m_regionSelector, &RegionSelector::saveFailed,
            this, &CaptureManager::saveFailed);

    showPreparedRegionSelector(screen);
}

bool CaptureManager::isFullScreenCaptureInProgress() const
{
    return m_fullScreenCapturePending || !m_fullScreenExport.isNull();
}

void CaptureManager::startFullScreenCapture()
{
    startFullScreenCaptureOnScreen(screenAtCursor());
}

void CaptureManager::startFullScreenCaptureOnScreen(QScreen* screen)
{
    if (isActive()) {
        return;
    }
    if (!screen) {
        qCritical() << "CaptureManager: No valid screen available for full screen capture";
        return;
    }

    if (m_regionSelector) {
        m_regionSelector->close();
    }

    emit captureStarted();
    m_fullScreenCapturePending = true;
    const quint64 generation = ++m_fullScreenCaptureGeneration;

    // SnapTray's own UI must not appear in the capture. Give the compositor a
    // frame to drop the hidden windows before grabbing the screen.
    // Qt may already have closed the tray menu before triggering this action.
    // Even if no windows remain visible, its last frame needs time to disappear.
    m_ownWindowHider->hide();
    scheduleFullScreenGrab(screen, generation, 1);
}

void CaptureManager::scheduleFullScreenGrab(QScreen* screen, quint64 generation, int settleRound)
{
    using snaptray::capture::OwnWindowCaptureHider;

    const QPointer<QScreen> targetScreen(screen);
    QTimer::singleShot(OwnWindowCaptureHider::kSettleDelayMs, this,
                      [this, targetScreen, generation, settleRound]() {
        if (!m_fullScreenCapturePending || generation != m_fullScreenCaptureGeneration) {
            return;  // Cancelled while waiting for the compositor.
        }

        // Windows can appear while waiting (a pasted pin, a toast, a CLI
        // command). Hide them too and give the compositor another frame.
        if (m_ownWindowHider->hide() > 0) {
            if (settleRound < OwnWindowCaptureHider::kMaxSettleRounds) {
                scheduleFullScreenGrab(targetScreen.data(), generation, settleRound + 1);
            } else {
                // Grabbing now could still show the window just hidden.
                qWarning() << "CaptureManager: SnapTray windows kept appearing;"
                           << "full screen capture cancelled";
                abortPendingFullScreenCapture();
            }
            return;
        }
        captureFullScreenAfterHidingOwnWindows(targetScreen.data());
    });
}

void CaptureManager::abortPendingFullScreenCapture()
{
    ++m_fullScreenCaptureGeneration;
    m_fullScreenCapturePending = false;
    m_ownWindowHider->restore();
    emit captureCancelled();
    emit fullScreenCaptureFinished();
}

void CaptureManager::captureFullScreenAfterHidingOwnWindows(QScreen* screen)
{
    const QPixmap snapshot = screen ? captureSnapshot(screen) : QPixmap();

    // Dismiss popups/modals the same way region capture does, then bring the
    // remaining windows back.
    closeTransientWindows(QApplication::activePopupWidget(), QApplication::activeModalWidget());
    m_ownWindowHider->restore();
    m_fullScreenCapturePending = false;

    if (snapshot.isNull()) {
        qWarning() << "CaptureManager: Failed to capture screen for full screen capture";
        emit captureCancelled();
        emit fullScreenCaptureFinished();
        return;
    }

    const FullScreenCaptureAction action =
        RegionCaptureSettingsManager::instance().fullScreenCaptureAction();
    if (action == FullScreenCaptureAction::Edit) {
        // From here on the editor is an ordinary region capture session.
        startPresetRegionCapture(screen, screen->geometry(), snapshot);
        emit fullScreenCaptureFinished();
        return;
    }

    exportFullScreenCapture(screen, snapshot, action);
}

QPixmap CaptureManager::captureSnapshot(QScreen* screen) const
{
    if (m_snapshotOverride) {
        return m_snapshotOverride(screen);
    }
    return snaptray::capture::captureScreenSnapshot(screen);
}

void CaptureManager::exportFullScreenCapture(QScreen* screen,
                                             const QPixmap& snapshot,
                                             FullScreenCaptureAction action)
{
    auto* exporter = new RegionExportManager(this);
    m_fullScreenExport = exporter;
    exporter->setBackgroundPixmap(snapshot);
    exporter->setDevicePixelRatio(screen->devicePixelRatio());
    exporter->setSourceScreen(screen);
    exporter->setMonitorIdentifier(monitorIdentifier(screen));

    // The whole screen in screen-local logical coordinates. The exporter
    // preserves the snapshot's full pixel bounds for a full-background selection.
    const QRect localRect(QPoint(0, 0), screen->geometry().size());
    RegionExportManager::PreparedExport prepared = exporter->prepareExport(localRect);
    if (!prepared.isValid()) {
        qWarning() << "CaptureManager: Failed to prepare full screen capture" << localRect;
        finishFullScreenExport();
        emit captureCancelled();
        return;
    }

    SnapTray::CaptureSessionWriteRequest historyRequest =
        makeFullScreenHistoryRequest(snapshot, prepared.image, localRect, screen);

    // Retain the same image and history ID across the primary export, including
    // a failed export when the user wants a retry card or another automatic action.
    const QPixmap pixmap = prepared.pixmap;
    auto complete = [this, pixmap, source = QPointer<QScreen>(screen), geometry = screen->geometry(),
                     generation = m_activeCaptureGeneration, historyRequest = std::move(historyRequest)](
                         PrimaryAction primary, const QString& error = {}, quint64 automaticCopyRequest = 0) {
        const auto& settings = RegionCaptureSettingsManager::instance();
        if (!error.isEmpty() && !settings.postCaptureCard() && !settings.postCaptureSave()
            && !settings.postCaptureCopy())
            return;
        SnapTray::HistoryRecorder::instance().submitCaptureSession(historyRequest);
        ScreenshotOrigin origin;
        origin.id = historyRequest.id;
        origin.globalRect = geometry;
        afterScreenshot(pixmap, origin, source, primary, generation, error, automaticCopyRequest);
    };

    if (action == FullScreenCaptureAction::CopyToClipboard) {
        auto finishCopy = [this, pixmap, complete](
                              PlatformFeatures::ClipboardCopyResult result) mutable {
            finishFullScreenExport();
            switch (result) {
            case PlatformFeatures::ClipboardCopyResult::Success:
                complete(PrimaryAction::Copy);
                emit copyCompleted(pixmap);
                emit captureCompleted(pixmap);
                break;
            case PlatformFeatures::ClipboardCopyResult::Incomplete:
            case PlatformFeatures::ClipboardCopyResult::Failed:
                qWarning() << "CaptureManager: Failed to copy full screen capture to clipboard";
                complete(PrimaryAction::Copy, PlatformFeatures::clipboardErrorMessage(result));
                emit copyFailed(PlatformFeatures::clipboardErrorMessage(result));
                break;
            case PlatformFeatures::ClipboardCopyResult::Superseded: {
                const auto& settings = RegionCaptureSettingsManager::instance();
                if (settings.postCaptureCard() || settings.postCaptureSave())
                    complete(PrimaryAction::Copy);
                emit captureCancelled();
                break;
            }
            }
        };

        copyScreenshotImage(prepared.image, std::move(finishCopy));
        return;
    }

    const RegionExportManager::SaveRequest saveRequest =
        exporter->createSaveRequest(localRect, nullptr, RegionCaptureSettingsManager::instance().postCaptureSave());
    if (saveRequest.cancelled) {
        finishFullScreenExport();
        emit captureCancelled();
        return;
    }
    const quint64 automaticCopyRequest = RegionCaptureSettingsManager::instance().postCaptureCopy()
        ? PlatformFeatures::reserveClipboardRequest() : 0;
    if (!saveRequest.error.isEmpty()) {
        finishFullScreenExport();
        complete(PrimaryAction::Save, saveRequest.error, automaticCopyRequest);
        emit saveFailed(saveRequest.filePath, saveRequest.error);
        return;
    }

    connect(exporter, &RegionExportManager::saveCompleted, this,
        [this, complete, automaticCopyRequest](const QPixmap& pixmap, const QImage&, const QString& filePath) {
            finishFullScreenExport();
            complete(PrimaryAction::Save, {}, automaticCopyRequest);
            emit saveCompleted(pixmap, filePath);
            emit captureCompleted(pixmap);
        });
    connect(exporter, &RegionExportManager::saveFailed, this,
        [this, complete, automaticCopyRequest](const QString& filePath, const QString& error) {
            finishFullScreenExport();
            complete(PrimaryAction::Save, error, automaticCopyRequest);
            emit saveFailed(filePath, error);
        });
    exporter->savePreparedExportAsync(std::move(prepared), saveRequest);
}

void CaptureManager::finishFullScreenExport()
{
    if (m_fullScreenExport) {
        m_fullScreenExport->deleteLater();
        m_fullScreenExport = nullptr;
        emit fullScreenCaptureFinished();
    }
}

void CaptureManager::createRegionSelectorForMode(CaptureEntryMode mode,
                                                 bool showShortcutHintsOnEntry,
                                                 snaptray::region::CaptureTimeline timeline)
{
    m_regionSelector = createRegionSelector(showShortcutHintsOnEntry);
    m_regionSelector->setCaptureTimeline(timeline);

    if (mode == CaptureEntryMode::QuickOCR) {
        m_regionSelector->setQuickOCRMode();
    } else if (mode == CaptureEntryMode::QuickPin) {
        m_regionSelector->setQuickPinMode(true);
    }

    if (m_windowDetector) {
        m_regionSelector->setWindowDetector(m_windowDetector);
    }
}

void CaptureManager::initializeRegionSelector(QScreen *targetScreen,
                                              const QPixmap &preCapture,
                                              CaptureEntryMode mode,
                                              snaptray::region::CaptureTimeline timeline)
{
    m_regionSelector->initializeForScreen(targetScreen, preCapture);

    // Core signals (always connected)
    connect(m_regionSelector, &RegionSelector::regionSelected,
            this, &CaptureManager::onRegionSelected);
    connect(m_regionSelector, &RegionSelector::selectionCancelled,
            this, &CaptureManager::onSelectionCancelled);

    // Additional signals for full region capture mode
    if (mode == CaptureEntryMode::Region) {
        connect(m_regionSelector, &RegionSelector::saveCompleted,
                this, &CaptureManager::saveCompleted);
        connect(m_regionSelector, &RegionSelector::saveFailed,
                this, &CaptureManager::saveFailed);
    }

    showPreparedRegionSelector(targetScreen);
    timeline.mark("Capture.showReturned");
}

void CaptureManager::showPreparedRegionSelector(QScreen *targetScreen)
{
    snaptray::region::CapturePerfScope perfScope("CaptureManager.showPreparedRegionSelector");

    if (!m_regionSelector || !targetScreen) {
        return;
    }

    returnFocusWhenSelectorCloses();
    m_regionSelector->setGeometry(targetScreen->geometry());
#ifdef Q_OS_LINUX
    // Keep the window manager in control on GNOME/X11; bypass windows can render
    // as a black ARGB fullscreen surface instead of the captured desktop image.
    m_regionSelector->showFullScreen();
#else
    m_regionSelector->show();
#endif
    m_regionSelector->paintShownWindowsNow();
    if (!m_regionSelector || !m_regionSelector->isVisible()) {
        return; // Painting can deliver a display removal, which cancels.
    }
    raiseWindowAboveMenuBar(m_regionSelector);

    m_regionSelector->activateWindow();
    m_regionSelector->raise();

    // Ensure cursor is set AFTER show/activate to fix race condition where
    // cursor was set before widget visibility, then Qt reset it to ArrowCursor
    m_regionSelector->ensureCrossCursor();
}

void CaptureManager::returnFocusWhenSelectorCloses()
{
    m_previousAppFocus.remember();
    connect(m_regionSelector, &RegionSelector::captureResumed,
            this, [this] { m_previousAppFocus.clearUserChoice(); });
    // Wait for the event loop, so a pin or result window opened by this capture
    // has taken focus and is left alone.
    connect(m_regionSelector, &QObject::destroyed, this, [this] {
        QTimer::singleShot(0, this, [this] {
            if (!m_regionSelector) {
                m_previousAppFocus.giveBack();
#ifdef Q_OS_MACOS
                SnapTray::releaseDockPresenceWhenUnfocused(std::move(m_dockPresence));
#endif
            }
        });
    });
}

void CaptureManager::prewarmWindowDetector()
{
    if (!m_windowDetector) {
        return;
    }

    QScreen *targetScreen = screenAtCursor();
    if (!targetScreen) {
        return;
    }

    refreshWindowDetectorAsync(targetScreen);
}

void CaptureManager::refreshWindowDetectorForCapture(QScreen *screen)
{
    if (!m_windowDetector || !screen) {
        return;
    }

    m_windowDetector->setScreen(screen);
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    // Activating the selector dismisses menus and other transient popups.
    // Collect the top-level targets now, so they still match the captured
    // frame. Child controls are refined later on a worker.
    m_windowDetector->refreshWindowList(WindowDetector::QueryMode::TopLevelOnly);
#else
    m_windowDetector->refreshWindowListAsync(WindowDetector::QueryMode::TopLevelOnly);
#endif
}

void CaptureManager::refreshWindowDetectorAsync(QScreen *screen)
{
    if (!m_windowDetector || !screen) {
        return;
    }

    m_windowDetector->setScreen(screen);
    m_windowDetector->refreshWindowListAsync(WindowDetector::QueryMode::TopLevelOnly);
}

RegionSelector *CaptureManager::createRegionSelector(bool showShortcutHintsOnEntry)
{
    auto *selector = new RegionSelector();
    connect(selector, &RegionSelector::delayedCaptureRequested, this,
            [this, selector](int seconds, QScreen* screen, const QRect& localRegion) {
        if (selector != m_regionSelector || !selector->isVisible() || !screen
            || !localRegion.isValid() || m_scriptedCapturePending || m_delayedCapturePending
            || !RegionCaptureSettingsManager::isValidDelayedCaptureSeconds(seconds)) {
            return;
        }
        if (selector->close())
            beginCountdown(screen, seconds, false, localRegion);
    });
    const quint64 generation = m_activeCaptureGeneration;
    connect(selector, &RegionSelector::copyRequested, this, [this, selector, generation](const QPixmap& pixmap) {
        if (selector->postCaptureActionsEnabled())
            afterScreenshot(pixmap, selector->lastScreenshotOrigin(), selector->screen(), PrimaryAction::Copy, generation);
    });
    connect(selector, &RegionSelector::saveCompleted, this, [this, selector, generation](const QPixmap& pixmap) {
        if (selector->postCaptureActionsEnabled())
            afterScreenshot(pixmap, selector->lastScreenshotOrigin(), selector->screen(),
                            PrimaryAction::Save, generation, {}, selector->postCaptureSaveCopyRequest());
    });
    selector->setShowShortcutHintsOnEntry(showShortcutHintsOnEntry);
    return selector;
}

void CaptureManager::copyScreenshotImage(const QImage& image, PlatformFeatures::ClipboardCopyCompletion done,
                                         quint64 reservedRequest)
{
    if (m_clipboardWriterOverride) {
        if (reservedRequest && !PlatformFeatures::isLatestClipboardRequest(reservedRequest)) {
            done(PlatformFeatures::ClipboardCopyResult::Superseded);
            return;
        }
        m_clipboardWriterOverride(image, [guard = QPointer<CaptureManager>(this), done = std::move(done)](PlatformFeatures::ClipboardCopyResult result) {
            if (guard)
                done(result);
        });
    } else {
        PlatformFeatures::instance().copyImageToClipboardForGuiAsync(image, this, std::move(done), reservedRequest);
    }
}

void CaptureManager::dismissPostCaptureCard()
{
    ++m_postCaptureGeneration;
    if (m_postCaptureCard) {
        m_postCaptureCard->close();
        m_postCaptureCard.clear();
        // Flush the native unmap before an immediately following desktop grab.
        QGuiApplication::sync();
    }
}

void CaptureManager::afterScreenshot(const QPixmap& pixmap, ScreenshotOrigin origin, QScreen* screen,
                                     PrimaryAction primary, quint64 generation, const QString& error,
                                     quint64 automaticCopyRequest)
{
    using Action = PostCaptureCard::Action;
    const auto& settings = RegionCaptureSettingsManager::instance();
    const bool copy = settings.postCaptureCopy() &&
        (primary == PrimaryAction::Pin || (primary == PrimaryAction::Save && automaticCopyRequest));
    const bool save = settings.postCaptureSave() && primary != PrimaryAction::Save;
    const bool showCard = settings.postCaptureCard() && generation == m_postCaptureGeneration;
    if ((!showCard && !copy && !save) || pixmap.isNull())
        return;

    const QPointer<QScreen> source(screen);
    QPointer<PostCaptureCard> card;
    QScreen* display = source ? source.data() : QGuiApplication::primaryScreen();
    if (showCard && display) {
        if (m_postCaptureCard)
            m_postCaptureCard->close();
        card = new PostCaptureCard(pixmap, display);
        m_postCaptureCard = card;
    }

    // Each callback addresses only its original window. An evicted card's
    // save may finish on disk, without changing the replacement card.
    auto finish = [card, hadCard = bool(card)](Action action, const std::optional<QString>& message) {
        if (!hadCard)
            return true; // Automatic actions without a card use normal notifications.
        if (!card || !card->isVisible())
            return false;
        if (message)
            card->setError(action, *message);
        card->setBusy(action, false);
        return true;
    };

    const QImage image = normalizeImageForExport(pixmap.toImage(), source);
    auto copyImage = [this, card, pixmap, image, finish](quint64 reservedRequest) {
        if (card)
            card->setBusy(Action::Copy, true);
        copyScreenshotImage(image,
            [this, finish, pixmap](PlatformFeatures::ClipboardCopyResult result) {
                using Result = PlatformFeatures::ClipboardCopyResult;
                if (result == Result::Success) {
                    if (finish(Action::Copy, QString()))
                        emit copyCompleted(pixmap);
                } else if (result == Result::Superseded) {
                    finish(Action::Copy, std::nullopt);
                } else {
                    const QString detail = PlatformFeatures::clipboardErrorMessage(result);
                    if (finish(Action::Copy, detail))
                        emit copyFailed(detail);
                }
            }, reservedRequest);
    };
    auto saveImage = [this, card, pixmap, image, source, origin, finish](bool automatic) {
        if (card)
            card->setBusy(Action::Save, true);
        auto* exporter = new RegionExportManager(this);
        exporter->setSourceScreen(source);
        exporter->setWindowMetadata(origin.windowTitle, origin.ownerApp);
        exporter->setRegionIndex(origin.regionIndex);
        exporter->setMonitorIdentifier(monitorIdentifier(source));
        const QRect bounds(QPoint(), pixmap.deviceIndependentSize().toSize());
        // The dialog runs a nested event loop. A new capture can evict the
        // card during that loop, so the card cannot own the dialog.
        const auto request = exporter->createSaveRequest(bounds, nullptr, automatic);
        if (!request.isValid()) {
            exporter->deleteLater();
            if (request.cancelled) {
                finish(Action::Save, std::nullopt);
            } else if (finish(Action::Save, request.error)) {
                emit saveFailed(request.filePath, request.error);
            }
            return;
        }
        connect(exporter, &RegionExportManager::saveCompleted, this,
            [this, exporter, finish](const QPixmap& saved, const QImage&, const QString& path) {
                exporter->deleteLater();
                if (finish(Action::Save, QString()))
                    emit saveCompleted(saved, path);
            });
        connect(exporter, &RegionExportManager::saveFailed, this,
            [this, exporter, finish](const QString& path, const QString& detail) {
                exporter->deleteLater();
                if (finish(Action::Save, detail))
                    emit saveFailed(path, detail);
            });
        exporter->savePreparedExportAsync({pixmap, image}, request);
    };
    if (card) {
        // Region captures can queue the history submission until after the
        // selector closes. Enable Edit only once this exact document is ready.
        connect(&SnapTray::HistoryRecorder::instance(), &SnapTray::HistoryRecorder::captureSessionWritten,
                card, [card, id = origin.id](const QString& writtenId, bool success) {
                    if (writtenId != id || !card) return;
                    const auto written = success ? SnapTray::HistoryStore::loadEntry(id) : std::nullopt;
                    card->setReplayAvailable(written && written->replayAvailable);
                }, Qt::QueuedConnection);
        const auto entry = SnapTray::HistoryStore::loadEntry(origin.id);
        card->setReplayAvailable(entry && entry->replayAvailable);
        if (!error.isEmpty())
            card->setError(primary == PrimaryAction::Save ? Action::Save : Action::Copy, error);
        connect(card, &PostCaptureCard::actionRequested, this,
            [this, card, source, pixmap, origin, copyImage, saveImage](Action action) {
                if (!card || card != m_postCaptureCard || !card->isVisible())
                    return;
                switch (action) {
                case Action::Copy: copyImage(0); return;
                case Action::Save: saveImage(false); return;
                case Action::Edit:
                    if (!startHistoryReplay(origin.id) && card && card->isVisible())
                        card->setError(action, QCoreApplication::translate("PinHistoryWindow", "Failed to load cached screenshot."));
                    return;
                case Action::Pin:
                case Action::Beautify:
                    if (m_pinManager) {
                        const auto placement = computeInitialPinWindowPlacement(
                            pixmap, card->screen()->availableGeometry());
                        auto* pin = m_pinManager->createPinWindow(pixmap, placement.position, true, placement.zoomLevel);
                        if (pin) {
                            applyScreenshotOrigin(pin, origin, source);
                            if (action == Action::Beautify)
                                pin->showBeautifyPanel();
                            card->close();
                            return;
                        }
                    }
                    card->setError(action, QCoreApplication::translate("PinHistoryWindow", "Pin Failed"));
                    return;
                }
            });
    }
    if (copy)
        copyImage(automaticCopyRequest);
    if (save)
        saveImage(true);
}
