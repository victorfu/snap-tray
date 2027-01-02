#include "../ClipboardTestIsolation.h"
#include "MainApplication.h"
#include "ScreenCanvasManager.h"
#include "scrollcapture/AnimatedSpots.h"
#include "scrollcapture/RegionalRaster.h"
#include "scrollcapture/RegionalColumn.h"
#include "SnapTrayApplication.h"
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
#include "WindowScrollCapture.h"
#include <QQmlEngine>
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"
#ifdef Q_OS_MACOS
#include "WindowScrollBackend_mac.h"
#include "capture/ScreenSnapshot.h"
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <QJsonDocument>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <psapi.h>
#endif
#include "settings/FileSettingsManager.h"
#include "qml/QmlOverlayManager.h"
#include <QtQml/qqmlextensionplugin.h>
Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)
#endif
#include "PlatformFeatures.h"
#include "qml/QmlRecordingAreaSelector.h"
#include "platform/PlatformCapabilities.h"
#include "ImageColorSpaceHelper.h"
#include "utils/CoordinateHelper.h"
#include <QQuickItem>
#include <QQuickView>
#include <QClipboard>
#include <QColorSpace>
#include <QCursor>
#include <QFileDialog>
#include <QWindow>
#include "qml/RecordingPreviewBackend.h"
#include "qml/RecordingRecoveryViewModel.h"
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
#include "qml/FFmpegSetup.h"
#endif
#include "IVideoEncoder.h"

#include "cli/IPCProtocol.h"
#include "capture/PostCaptureCard.h"
#include "cli/CLIResult.h"
#include "cli/commands/GuiCommand.h"
#include "RegionSelector.h"
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "../RegionSelector/RegionSelectorTestAccess.h"
#endif
#include "history/HistoryRecorder.h"
#include "history/HistoryStore.h"
#include "qml/HistoryBackend.h"
#include "hotkey/HotkeyManager.h"
#include "qml/QmlDialog.h"
#include "qml/ScreenPickerViewModel.h"
#include "qml/QmlSettingsWindow.h"
#include "RecordingManager.h"
#include "qml/QmlRecordingBoundary.h"
#include "qml/QmlRecordingControlBar.h"
#include "CaptureManager.h"
#include "qml/QmlHistoryWindow.h"
#include "PinWindowManager.h"
#include "PinWindow.h"
#include "pinwindow/PinWindowPlacement.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/Settings.h"
#include "update/IUpdateService.h"
#include "update/InstallSourceDetector.h"
#include "update/UpdateCoordinator.h"

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QSettings>
#include <QTranslator>
#include <QBuffer>
#include <QDataStream>
#include <QLocalServer>
#include <QLocalSocket>
#include <QUuid>
#include <QImageReader>
#include <QFutureWatcher>
#include <algorithm>
#include <functional>
#include <QMimeData>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QScopeGuard>
#include <QUrl>
#include <QScreen>
#include <QPainter>
#include <QSet>
#include <QSystemTrayIcon>
#include <QtTest>

#ifdef Q_OS_MACOS
#include "FinderClipboard_mac.h"
#endif

namespace {

QString translationFilePath()
{
    return QDir(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR))
        .filePath(QStringLiteral("snaptray_zh_TW.qm"));
}

// A connected CLI <-> main instance socket pair for scripted `gui` tests.
struct CLISocketPair {
    QLocalServer server;
    QLocalSocket client;
    QLocalSocket* serverSide = nullptr;

    bool open()
    {
        const QString name = QStringLiteral("snaptray-test-%1")
                                 .arg(QUuid::createUuid().toString(QUuid::Id128));
        if (!server.listen(name)) return false;
        client.connectToServer(name);
        if (!client.waitForConnected(1000) || !server.waitForNewConnection(1000)) return false;
        serverSide = server.nextPendingConnection();
        return serverSide != nullptr;
    }

    // Reads one length-prefixed response, as IPCProtocol::sendCommand does.
    bool readResponse(SnapTray::CLI::IPCResponse* response)
    {
        QByteArray buffer;
        QDeadlineTimer deadline(5000);
        while (!deadline.hasExpired()) {
            QCoreApplication::processEvents();
            client.waitForReadyRead(10);
            buffer.append(client.readAll());
            if (buffer.size() < static_cast<int>(sizeof(quint32))) continue;
            QDataStream stream(buffer);
            quint32 size = 0;
            stream >> size;
            if (buffer.size() < static_cast<qsizetype>(sizeof(quint32) + size)) continue;
            *response = SnapTray::CLI::IPCResponse::fromJson(buffer.mid(sizeof(quint32), size));
            return true;
        }
        return false;
    }
};

QByteArray scriptedGuiCommand(const QJsonObject& options)
{
    SnapTray::CLI::IPCMessage message;
    message.command = QStringLiteral("gui");
    message.options = options;
    return message.toJson();
}

QPixmap solidScreenSnapshot(QScreen* screen)
{
    const qreal dpr = screen->devicePixelRatio();
    QPixmap pixmap(screen->geometry().size() * dpr);
    pixmap.fill(Qt::darkCyan);
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

class FakeUpdateService final : public IUpdateService
{
public:
    UpdateServiceKind kind() const override
    {
        return m_externallyManaged ? UpdateServiceKind::ExternalManaged
                                   : UpdateServiceKind::Unsupported;
    }

    InstallSource installSource() const override { return m_installSource; }
    bool isExternallyManaged() const override { return m_externallyManaged; }

    QString managementMessage() const override
    {
        return m_externallyManaged
            ? updateManagementMessageForSource(m_installSource)
            : QString();
    }

    bool initialize(QString* errorMessage) override
    {
        initializeCalled = true;
        if (errorMessage) {
            *errorMessage = QString();
        }
        return true;
    }

    void startAutomaticChecks() override
    {
        ++startAutomaticChecksCount;
    }

    void syncSettings(bool autoCheckEnabled, int checkIntervalHours) override
    {
        lastAutoCheckEnabled = autoCheckEnabled;
        lastCheckIntervalHours = checkIntervalHours;
    }

    UpdateCheckResult checkForUpdatesInteractive() override
    {
        ++interactiveCheckCount;
        return interactiveCheckResult;
    }

    InstallSource m_installSource = InstallSource::DirectDownload;
    bool m_externallyManaged = false;
    UpdateCheckResult interactiveCheckResult = UpdateCheckResult::started();
    bool initializeCalled = false;
    int startAutomaticChecksCount = 0;
    int interactiveCheckCount = 0;
    bool lastAutoCheckEnabled = true;
    int lastCheckIntervalHours = 24;
};

FakeUpdateService* g_fakeUpdateService = nullptr;

class DummyScreenPickerDialog final : public SnapTray::QmlDialog
{
public:
    explicit DummyScreenPickerDialog(QObject* viewModel, QObject* parent = nullptr)
        : SnapTray::QmlDialog(QUrl(), viewModel, QStringLiteral("viewModel"), parent)
    {
    }

    void showCenteredOnScreen(QScreen* screen) override
    {
        Q_UNUSED(screen);
    }

    void close() override
    {
        emit closed();
        deleteLater();
    }

    void simulateExternalClose()
    {
        emit closed();
    }
};

} // namespace

struct FrameFedScrollBackend;

class tst_MainApplicationTrayMenu : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void cleanupTestCase();

    void trayMenu_groupsPinActions();
    void deviceSyncMenu_opensSettingsWhenOff();
    void deviceSyncMenu_preservesActionsWhenOpened();
    void updateTrayMenuHotkeyText_updatesPasteAction();
    void updateTrayMenuHotkeyText_updatesFullScreenCaptureAction();
    void fullScreenCapture_usesTranslatedHotkeyAndTrayLabels();
    void updateTrayMenuHotkeyText_updatesDelayedCaptureMenu();
    void initialize_addsDelayedCaptureMenuAfterFullScreenCapture();
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    void scrollCaptureGuards();
    void scrollCaptureModePicker_data();
    void scrollCaptureModePicker();
    void scrollCaptureManualSelection();
    void scrollCaptureLinkPreview();
    void scrollCaptureManualRoundedEdge();
    void scrollCaptureManual_data();
    void scrollCaptureManual();
    void scrollCaptureToolbar_data();
    void scrollCaptureToolbar();
    void scrollBackendLifecycle();
    void regionalDoubleOcclusion_data();
    void regionalDoubleOcclusion();
    void regionalStickyRail();
    void regionalExactOvershoot();
    void regionalDisabledRail();
    void regionalLastFrame_data();
    void regionalLastFrame();
    void regionalUncroppedConflict_data();
    void regionalUncroppedConflict();
    void regionalDeferredRows_data();
    void regionalDeferredRows();
    void regionalIrregularOverlay_data();
    void regionalIrregularOverlay();
    void regionalColumnRecheck_data();
    void regionalColumnRecheck();
    void regionalBlockedRecovery_data();
    void regionalBlockedRecovery();
    void regionalFirstEndpoint();
    void regionalMissingAnchor_data();
    void regionalMissingAnchor();
    void regionalHiddenEdge_data();
    void regionalHiddenEdge();
    void regionalVanishedOverlay_data();
    void regionalVanishedOverlay();
    void regionalShadowRetry();
    void regionalPendingEndpoint();
    void regionalSourceLost();
    void regionalPositionRetry_data();
    void regionalPositionRetry();
    void regionalRedrawRetry();
    void regionalFirstPositionRetry_data();
    void regionalFirstPositionRetry();
    void regionalRangeBudget_data();
    void regionalRangeBudget();
    void regionalRailRetry_data();
    void regionalRailRetry();
    void regionalCheckpointReflow();
    void regionalVisibleBand_data();
    void regionalVisibleBand();
    void regionalMaskedCorner();
    void regionalConflictingColumn();
    void regionalNarrowColumn();
    void regionalColumnContinuation();
    void regionalThumbnail();
    void regionalBudget_data();
    void regionalBudget();
    void regionalStopReason_data();
    void regionalStopReason();
    void regionalCancelAndRestart_data();
    void regionalCancelAndRestart();
    void scrollCaptureRegionalFrames();
    void scrollCaptureRegionalRecovery_data();
    void scrollCaptureRegionalRecovery();
    void scrollCaptureRegionalGuards();
    void scrollCaptureRasterRetry();
    void scrollCaptureRegionalColumn();
    void scrollCaptureKeepsVerifiedSegment();
    void scrollCaptureAtInitialSegmentLimit();
    void scrollCaptureAtSegmentLimitAfterJoin();
    void scrollCaptureToleratesSpotBeforeStep();
    void scrollCaptureRejectsLargeChangeBeforeStep();
    void scrollCaptureAcceptsLateIconAsSpot();
    void scrollCaptureSettlesWithPulsingSpot();
    void scrollCaptureWaitsOutShortTransition();
    void scrollCaptureCountsGrowingSpotOnce();
    void scrollCaptureWaitsOutTransitionBesidePulsingSpot_data();
    void scrollCaptureWaitsOutTransitionBesidePulsingSpot();
    void scrollCaptureRejectsRepairBeyondSpotLimit();
    void scrollCaptureProbeIgnoresCarriedSpot();
    void scrollCaptureKeepsProbeEvidenceForRecheck();
    void scrollCaptureKeepsSettledAndProbedSpots_data();
    void scrollCaptureKeepsSettledAndProbedSpots();
    void scrollCapturePreservesBodyWithKnownSpot_data();
    void scrollCapturePreservesBodyWithKnownSpot();
    void scrollCaptureRejectsMotionWithoutPosition();
    void scrollCaptureRequiresSeparatePulses();
    void scrollCaptureSideEvidence_data();
    void scrollCaptureSideEvidence();
    void scrollCaptureKeepsEditBesideSparseSidebar_data();
    void scrollCaptureKeepsEditBesideSparseSidebar();
    void scrollCaptureLateTopButton_data();
    void scrollCaptureLateTopButton();
    void scrollCaptureProbesTopPulse();
    void scrollCaptureDelayedPosition_data();
    void scrollCaptureDelayedPosition();
    void scrollCaptureRejectsPaddingPulse_data();
    void scrollCaptureRejectsPaddingPulse();
    void scrollCaptureBlinksIntoNewBackground();
    void scrollCaptureStaticBands_data();
    void scrollCaptureStaticBands();
    void scrollCaptureFooterWithUnrelatedSpot_data();
    void scrollCaptureFooterWithUnrelatedSpot();
    void scrollCaptureRejectsMovedSpotBeforeCounting();
    void scrollCaptureRejectsStaleProbe();
    void scrollCaptureRejectsLateProbe();
    void scrollCaptureCancelDuringProbe();
    void scrollCaptureRepairsBeforeLooseBands();
    void scrollCaptureRejectsUnprovenChange_data();
    void scrollCaptureRejectsUnprovenChange();
    void scrollCaptureStopsAtFloatingButton_data();
    void scrollCaptureStopsAtFloatingButton();
    void scrollCaptureRejectsFloatingButtonInsideOverlap();
    void scrollCaptureJoinsSparsePageWithoutPosition();
    void scrollCaptureJoinsThroughKnownSpot();
    void scrollCaptureJoinsWithSpotInFixedHeader();
    void scrollCapturePreservesNewRowsAboveFooter();
    void scrollCaptureDropsSpotsThatLeave();
    void scrollCaptureWithoutSpotsIsByteIdentical();
    void scrollCaptureProbesSpotFirstSeenAtJoin();
    void scrollCaptureRejectsStaticDifferenceAfterProbe();
    void scrollCaptureEndsProbeWhenPageMoves();
    void scrollCaptureProbesOncePerStep();
    void scrollCaptureJoinsSparsePageThatMoved();
    void scrollCaptureSparsePositionLag_data();
    void scrollCaptureSparsePositionLag();
    void scrollCaptureSettledDotsBlinkOff();
    void scrollCaptureClipboard();
    void scrollCaptureLive();
#ifdef Q_OS_MACOS
    void scrollCaptureDesktopReference();
#endif
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    void scrollCaptureRepeatedMemory();
#endif
#endif
    void delayedCapture_trayPresetStartsCountdownAndRemembersDelay();
    void delayedCapture_hotkeyTogglesCountdownWithRememberedDelay();
    void pinFromImageWaitsForCaptureToFinish();
    void updateTrayMenuHotkeyText_marksFailedHotkeyUnavailable();
    void updateTrayMenuHotkeyText_usesTranslatedPasteLabel();
    void initialize_directDownload_addsEnabledCheckForUpdatesActionBeforeSettings();
    void initialize_hidesRecordingActionWhenUnsupported();
    void recordingState_updatesTrayIconAndToolTip();
    void pauseResumeHotkey_ignoresRepeatsAndOnlyActsWhileCapturing();
    void recordingWarnings_stayOffTheRecordedScreen();
    void onCheckForUpdates_usesSharedSettingsWindowFlowWithoutShowingSettings();
    void initialize_externalManaged_disablesCheckForUpdatesAction();
    void dismissCaptureCardAcknowledgedDuringCountdown();
    void handleCLICommand_removedRecordCommandIsIgnored();
    void handleCLICommand_deferredUntilFullScreenExportFinishes();
    void scriptedGui_finishRepliesWithSelectionAndImage();
    void scriptedGui_escapeRepliesCancelled();
    void scriptedGui_pinOptionPinsTheCapture();
    void scriptedGui_rejectedWhileCaptureActive();
#ifdef Q_OS_WIN
    void regionHotkeyAcrossVirtualScreens();
#endif
    void scriptedGui_recordsLastRegion();
    void screenPickerClosed_deletesWrapperAndViewModel();
    void trayDisableClickThroughItem();
    void fileImagePinsKeepSourceResolution();
    void highDpiFilePinPreservesOddPixelDimensions();
    void libraryCaptureRechecksBusyState()
    {
        installFakeUpdateService(InstallSource::DirectDownload, false);
        MainApplication app;
        app.initialize();
        app.onHistoryWindow();
        auto* history = app.m_historyWindow.data();
        QVERIFY(history);
        auto* view = history->view();
        QVERIFY(view && view->rootObject());
        QSignalSpy started(app.m_captureManager, &CaptureManager::captureStarted);
        app.m_captureManager->m_delayedCapturePending = true;
        emit history->captureRequested();
        QVERIFY(view->isVisible());
        QVERIFY(view->rootObject()->property("captureBlocked").toBool());
        app.m_captureManager->m_delayedCapturePending = false;
        view->rootObject()->setProperty("captureBlocked", false);
        emit history->captureRequested();
        QVERIFY(!view->isVisible());
        app.m_captureManager->m_delayedCapturePending = true;
        QTRY_VERIFY(view->isVisible());
        QVERIFY(view->rootObject()->property("captureBlocked").toBool());
        QCOMPARE(started.size(), 0);
        app.m_captureManager->m_delayedCapturePending = false;

        QTRY_VERIFY(!view->rootObject()->property("captureBlocked").toBool());
        emit history->recordingSettingsRequested();
        const bool supported = PlatformFeatures::instance().capabilities().supportsRecording;
        QCOMPARE(bool(app.m_settingsWindow && app.m_settingsWindow->isVisible()), supported);
    }
    void queuedHistoryEntryRechecksCaptureMode();
    void areaSelectorHoldsOtherCaptures();
    void areaSelectorHoldsRecordingRecovery();
    void timedOutRecoveryNotice();
    void recoveryWithoutMediaTools();
#ifdef Q_OS_MACOS
    void recordingSetupReturnsFocus_data();
    void recordingSetupReturnsFocus();
    void libraryCloseReturnsFocus_data();
    void libraryCloseReturnsFocus();
#endif
    void previewRejectsLateAreaSelection();
    void quitPreservesActiveRecording();
    void previewCloseDiscardsTemporaryFile_data();
    void previewCloseDiscardsTemporaryFile();
    void cliClipboardPinPosition_data();
    void cliClipboardPinPosition();
    void cliFilePinUsesImageLoader_data();
    void cliFilePinUsesImageLoader();
    void pasteClipboardFile_data();
    void pasteClipboardFile();

private:
    static QString expectedFinishNotice(const SnapTray::WindowScrollCapture& controller);
    static FrameFedScrollBackend* primeSpotCapture(SnapTray::WindowScrollCapture& controller, const QImage& first,
                                                   std::optional<snaptray::scrollcapture::SpotLimits> limits,
                                                   qreal scale);
    // Scrolls a frame-fed capture to the end of a page of `rows` rows. `view`
    // gives the viewport at an offset in the phase of a frame index. With
    // `learn`, the page shows the next phase once before every step.
    static bool driveSpotCapture(SnapTray::WindowScrollCapture& controller, FrameFedScrollBackend* backend,
                                 const std::function<QImage(int, int)>& view, int rows, bool learn,
                                 int* mostSpots = nullptr, int from = 0);
    // Shows `frame()` to a capture that waits for its step, through the
    // probe when one is active, until `done` or the capture ends.
    static bool showSpotFrames(SnapTray::WindowScrollCapture& controller, const std::function<QImage()>& frame,
                               const std::function<bool()>& done);
    void clearAllTestSettings();
    void clearSetting(const char* key);
    QString registrationOrderKey(const char* key) const;
    void installFakeUpdateService(InstallSource installSource,
                                  bool externallyManaged,
                                  UpdateCheckResult result = UpdateCheckResult::started());

    SnapTray::HotkeyManager& manager() { return SnapTray::HotkeyManager::instance(); }
};

void tst_MainApplicationTrayMenu::init()
{
    manager().shutdown();
    manager().m_registerHotkeyOverride = [](SnapTray::HotkeyAction, const QString&) {
        return true;
    };
    clearAllTestSettings();
    InstallSourceDetector::clearDetectedSourceForTests();
    UpdateCoordinator::resetForTests();
    g_fakeUpdateService = nullptr;
    manager().initialize();
}

void tst_MainApplicationTrayMenu::cleanup()
{
    manager().shutdown();
    manager().m_registerHotkeyOverride = {};
    clearAllTestSettings();
    InstallSourceDetector::clearDetectedSourceForTests();
    UpdateCoordinator::resetForTests();
    g_fakeUpdateService = nullptr;
}

void tst_MainApplicationTrayMenu::cleanupTestCase()
{
    manager().shutdown();
}

void tst_MainApplicationTrayMenu::deviceSyncMenu_opensSettingsWhenOff()
{
    QTranslator translator;
    QVERIFY(translator.load(translationFilePath()));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    MainApplication application;
    QMenu menu;
    application.m_deviceSyncMenu = &menu;
    application.populateDeviceSyncMenu();
    QList<QAction*> visible;
    for (auto* action : menu.actions()) {
        if (action->isVisible()) {
            visible.append(action);
        }
    }
    QCOMPARE(visible.size(), 1);
    QCOMPARE(visible.first()->text(), QStringLiteral("裝置同步設定…"));
    QVERIFY(visible.first()->isEnabled());
    QCoreApplication::removeTranslator(&translator);
}

void tst_MainApplicationTrayMenu::deviceSyncMenu_preservesActionsWhenOpened()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();

    auto* menu = application.m_deviceSyncMenu;
    QVERIFY(menu);
    QVERIFY(!menu->actions().isEmpty());
    QPointer<QAction> settings = menu->actions().last();
    emit menu->aboutToShow();
    QVERIFY(settings);
    QCOMPARE(menu->actions().last(), settings.data());
    QVERIFY(settings->isVisible());
    QVERIFY(settings->isEnabled());
}

void tst_MainApplicationTrayMenu::trayMenu_groupsPinActions()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();

    const auto actions = application.m_trayMenu->actions();
    const int canvas = actions.indexOf(application.m_screenCanvasAction);
    QVERIFY(canvas > 0 && canvas + 2 < actions.size());
    QVERIFY(actions.at(canvas - 1)->isSeparator());
    auto* pins = actions.at(canvas + 1)->menu();
    QVERIFY(pins);
    QCOMPARE(actions.at(canvas + 2), application.m_historyAction);
    const auto pinActions = pins->actions();
    QCOMPARE(pinActions.size(), 6);
    QCOMPARE(pinActions.at(0), application.m_pasteAction);
    QCOMPARE(pinActions.at(1), application.m_pinFromImageAction);
    QVERIFY(pinActions.at(2)->isSeparator());
    QCOMPARE(pinActions.at(3), application.m_togglePinsVisibilityAction);
    QCOMPARE(pinActions.at(4), application.m_closeAllPinsAction);
    QCOMPARE(pinActions.at(5), application.m_disableClickThroughAction);
    for (auto* action : pinActions)
        QVERIFY(!actions.contains(action));
}

void tst_MainApplicationTrayMenu::updateTrayMenuHotkeyText_updatesPasteAction()
{
    MainApplication application;
    QAction pasteAction(&application);
    application.m_pasteAction = &pasteAction;

    application.updateTrayMenuHotkeyText();

    const QString baseName = MainApplication::tr("Paste");
    const QString displayHotkey = SnapTray::HotkeyManager::formatKeySequence(
        manager().getConfig(SnapTray::HotkeyAction::PasteFromClipboard).keySequence);

    QVERIFY(!displayHotkey.isEmpty());
    QCOMPARE(pasteAction.text(), MainApplication::tr("%1 (%2)").arg(baseName, displayHotkey));
}

void tst_MainApplicationTrayMenu::updateTrayMenuHotkeyText_updatesFullScreenCaptureAction()
{
    MainApplication application;
    QAction fullScreenAction(&application);
    application.m_fullScreenCaptureAction = &fullScreenAction;

    application.updateTrayMenuHotkeyText();

    // The hotkey is optional, so the default menu text has no shortcut suffix.
    QCOMPARE(fullScreenAction.text(), MainApplication::tr("Full Screen Capture"));
}

void tst_MainApplicationTrayMenu::fullScreenCapture_usesTranslatedHotkeyAndTrayLabels()
{
    QTranslator translator;
    QVERIFY2(translator.load(translationFilePath()),
             qPrintable(QStringLiteral("Failed to load translation file: %1")
                            .arg(translationFilePath())));
    QVERIFY(QCoreApplication::installTranslator(&translator));

    // Settings > Hotkeys reads labels resolved when the configs are built.
    manager().shutdown();
    manager().initialize();
    const auto config = manager().getConfig(SnapTray::HotkeyAction::CaptureFullScreen);
    QCOMPARE(config.displayName, QString::fromUtf8("全螢幕擷取"));
    QCOMPARE(config.description, QString::fromUtf8("擷取游標所在的螢幕"));

    MainApplication application;
    QAction fullScreenAction(&application);
    application.m_fullScreenCaptureAction = &fullScreenAction;
    application.updateTrayMenuHotkeyText();
    QCOMPARE(fullScreenAction.text(), QString::fromUtf8("全螢幕擷取"));

    QCoreApplication::removeTranslator(&translator);
    manager().shutdown();
    manager().initialize();
}

void tst_MainApplicationTrayMenu::updateTrayMenuHotkeyText_updatesDelayedCaptureMenu()
{
    MainApplication application;
    QMenu delayedCaptureMenu;
    application.m_delayedCaptureMenu = &delayedCaptureMenu;

    application.updateTrayMenuHotkeyText();
    // Optional hotkey: no shortcut suffix until one is bound.
    QCOMPARE(delayedCaptureMenu.menuAction()->text(), MainApplication::tr("Delayed Capture"));

    QVERIFY(manager().updateHotkey(SnapTray::HotkeyAction::DelayedRegionCapture,
                                   QStringLiteral("Ctrl+Shift+D")));
    application.updateTrayMenuHotkeyText();
    const QString displayHotkey = SnapTray::HotkeyManager::formatKeySequence(
        manager().getConfig(SnapTray::HotkeyAction::DelayedRegionCapture).keySequence);
    QVERIFY(!displayHotkey.isEmpty());
    QCOMPARE(delayedCaptureMenu.menuAction()->text(),
             MainApplication::tr("%1 (%2)").arg(MainApplication::tr("Delayed Capture"), displayHotkey));
    application.m_delayedCaptureMenu = nullptr;
}

void tst_MainApplicationTrayMenu::initialize_addsDelayedCaptureMenuAfterFullScreenCapture()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();

    QVERIFY(application.m_delayedCaptureMenu);
    QVERIFY(application.m_cancelDelayedCaptureAction);
    const QList<QAction*> actions = application.m_trayMenu->actions();
    const int fullScreenIndex = actions.indexOf(application.m_fullScreenCaptureAction);
    QVERIFY(fullScreenIndex >= 0);
    int next = fullScreenIndex + 1;
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    QVERIFY(application.m_scrollCaptureAction);
    QVERIFY(application.m_scrollCaptureAction->text().contains(MainApplication::tr("Scrolling Capture (Debug)")));
    QCOMPARE(actions.at(next++), application.m_scrollCaptureAction);
    QCOMPARE(manager().getConfig(SnapTray::HotkeyAction::ScrollCapture).action, SnapTray::HotkeyAction::ScrollCapture);
#else
    for (const auto* action : actions) {
        QVERIFY(!action->text().contains(MainApplication::tr("Scrolling Capture (Debug)")));
        QVERIFY(!action->text().contains(MainApplication::tr("Scrolling Capture")));
    }
#endif
    QCOMPARE(actions.at(next++), application.m_delayedCaptureMenu->menuAction());
    QCOMPARE(actions.at(next), application.m_cancelDelayedCaptureAction);
    QVERIFY(!application.m_cancelDelayedCaptureAction->isVisible());
    QVERIFY(application.m_delayedCaptureMenu->isEnabled());

    // One checkable preset per delay, the remembered (default) delay checked.
    const auto& presets = RegionCaptureSettingsManager::kDelayedCapturePresetSeconds;
    QCOMPARE(application.m_delayedCapturePresetActions.size(), int(presets.size()));
    QCOMPARE(application.m_delayedCaptureMenu->actions().size(), int(presets.size()));
    for (int i = 0; i < int(presets.size()); ++i) {
        QAction* preset = application.m_delayedCapturePresetActions.at(i);
        QCOMPARE(preset->data().toInt(), presets[i]);
        QCOMPARE(preset->text(), MainApplication::tr("%n seconds", nullptr, presets[i]));
        QVERIFY(preset->isCheckable());
        QCOMPARE(preset->isChecked(),
                 presets[i] == RegionCaptureSettingsManager::kDefaultDelayedCaptureSeconds);
    }
}

#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
void tst_MainApplicationTrayMenu::scrollBackendLifecycle()
{
    using SnapTray::WindowScrollCapture;
    struct Calls {
        int released = 0;
        int inputs = 0;
        int settings = 0;
        int positions = 0;
    } calls;
    struct Backend final : SnapTray::WindowScrollBackend {
        explicit Backend(Calls& calls) : calls(calls) {}
        bool browser = false;
        bool full = false;
        bool isBrowserDocument() const override { return browser; }
        bool hasFullViewport() const override { return full; }
        ~Backend() override { ++calls.released; }
        QString permissionError() const override { return {}; }
        void openPermissions() const override { ++calls.settings; }
        SnapTray::ScrollTarget targetAt(const QRect&, QWindow*) const override { return {}; }
        bool activate(const SnapTray::ScrollTarget&, QPoint, QScreen*) override { return true; }
        Attachment attach(QWindow*) override { return next; }
        std::optional<snaptray::scrollcapture::ScrollPosition> position() const override {
            ++calls.positions;
            return std::nullopt; // Target vanished before the first input.
        }
        InputResult scroll(bool, int, int, bool) override { ++calls.inputs; return InputResult::Sent; }
        Attachment next;
        Calls& calls;
    };

    WindowScrollCapture controller(nullptr);
    controller.m_backend = std::make_unique<Backend>(calls);
    controller.setPhase(WindowScrollCapture::Permission);
    controller.openPermissions();
    QCOMPARE(calls.settings, 1);
    QCOMPARE(calls.released, 1);
    QVERIFY(!controller.active());

    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const auto prepare = [&]() {
        auto backend = std::make_unique<Backend>(calls);
        auto* instance = backend.get();
        controller.m_backend = std::move(backend);
        controller.m_screen = screen;
        controller.m_screenRect = screen->geometry();
        controller.m_scale = screen->devicePixelRatio();
        controller.m_view = new QQuickView;
        controller.m_view->setFlag(Qt::WindowDoesNotAcceptFocus);
        controller.m_unsettled.start();
        controller.setPhase(WindowScrollCapture::Attaching);
        return instance;
    };
    auto* target = prepare();
    QCOMPARE(target->maxScrollSteps(), Backend::kDefaultMaxSteps);
    QVERIFY(!target->animatedSpotLimits() && !target->supportsChangingBands());
    target->browser = true;
    QCOMPARE(target->maxScrollSteps(), Backend::kBrowserMaxSteps);
    QVERIFY(target->animatedSpotLimits() && target->supportsChangingBands());
    target->full = true;
    QVERIFY(!target->supportsChangingBands());
    controller.attach();
    QCOMPARE(controller.status(), QStringLiteral("attaching"));
    controller.cancel();
    QCOMPARE(calls.released, 2);

    const QRect viewport(screen->availableGeometry().topLeft(), QSize(240, 150));
    prepare()->next = {Backend::Attachment::Attached, viewport, viewport.adjusted(-1, 0, 0, 0)};
    controller.attach();
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QCOMPARE(calls.released, 3);
    controller.cancel();

    prepare()->next = {Backend::Attachment::Attached, viewport, viewport};
    controller.attach();
    QCOMPARE(controller.status(), QStringLiteral("arming"));
    controller.m_view->show();
    controller.setPhase(WindowScrollCapture::Capturing);
    controller.m_previous = QImage(240, 150, QImage::Format_ARGB32);
    controller.dispatch(controller.grab());
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QCOMPARE(calls.released, 4);
    QCOMPARE(calls.positions, 1);
    QCOMPARE(calls.inputs, 0);
    controller.cancel();
    // Reattach to a short viewport with enough room for an expanded preview below it.
    const QRect shortPage(screen->availableGeometry().topLeft(), QSize(240, 50));
    const auto attachPage = [&] {
        prepare()->next = {Backend::Attachment::Attached, shortPage, shortPage};
        controller.attach();
    };
    attachPage();
    QVERIFY(controller.canExpand());
    QVERIFY(controller.m_view->height() > controller.toolbarHeight());
    controller.toggleThumbnail();
    QCOMPARE(controller.m_view->height(), controller.toolbarHeight());
    controller.cancel();
    attachPage();
    QVERIFY(controller.canExpand());
    QCOMPARE(controller.m_view->height(), controller.toolbarHeight());
    controller.cancel();
}

static QRect liveScrollFixture(const QRect& available)
{
    const QRect fixture(180, 240, 850, 400);
    return fixture.translated(available.topLeft()).intersected(available);
}

void tst_MainApplicationTrayMenu::scrollCaptureToolbar_data()
{
    QTest::addColumn<QString>("locale");
    QTest::addColumn<int>("pageWidth");
    QTest::newRow("traditional-chinese") << QStringLiteral("zh_TW") << 1000;
    QTest::newRow("narrow-dutch") << QStringLiteral("nl") << 1187;
    QTest::newRow("narrow-portuguese") << QStringLiteral("pt") << 1187;
    QTest::newRow("narrow-german") << QStringLiteral("de") << 1187;
}

void tst_MainApplicationTrayMenu::scrollCaptureToolbar()
{
    QFETCH(QString, locale);
    QFETCH(int, pageWidth);
    using SnapTray::WindowScrollCapture;
    const QRect screen(-1600, 20, 1600, 900);
    const QRect page(-1580, 220, pageWidth, 600);
    const auto right = WindowScrollCapture::placeControls(screen, page);
    QVERIFY(screen.contains(right) && right.left() > page.right());
    QCOMPARE(right.bottom(), page.bottom());
    if (pageWidth == 1187) QCOMPARE(right.width(), 380);
    const auto shifted = page.translated(screen.width() - pageWidth - 40, 0);
    const auto left = WindowScrollCapture::placeControls(screen, shifted);
    QVERIFY(screen.contains(left) && left.right() < shifted.left());

    QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/scroll/|Final member).*"));
    WindowScrollCapture c(nullptr);
    QTranslator translator;
    const QDir translations(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    QVERIFY(translator.load(translations.filePath(QStringLiteral("snaptray_%1.qm").arg(locale))));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    c.m_screen = QGuiApplication::primaryScreen();
    c.m_dock = right;
    c.m_dock.moveTopLeft(c.m_screen->availableGeometry().topLeft());
    c.m_thumb = QImage(180, 450, QImage::Format_RGB32);
    c.m_thumb.fill(Qt::white);
    c.m_thumb.setPixelColor(0, 0, Qt::red);
    c.m_thumb.setPixelColor(0, 449, Qt::blue);
    c.m_rows = 6280;
    c.setPhase(WindowScrollCapture::Capturing);
    auto* view = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    c.m_view = view;
    view->setFlags(Qt::FramelessWindowHint);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(&c))}});
    view->setSource(QUrl("qrc:/scroll/Controls.qml"));
    QCOMPARE(view->status(), QQuickView::Ready);
    c.layoutControls(true);
    view->show();
    auto* root = view->rootObject();
    auto* toggle = root->findChild<QQuickItem*>("toggleThumbnail");
    auto* preview = root->findChild<QQuickItem*>("livePreview");
    auto* finish = root->findChild<QQuickItem*>("finish");
    QVERIFY(toggle && preview && finish);
    QTRY_VERIFY(preview->isVisible() && toggle->isVisible());
    auto* thumbnail = root->findChild<QQuickItem*>("liveThumbnail");
    QVERIFY(thumbnail);
    QTRY_VERIFY(thumbnail->height() > thumbnail->width() && thumbnail->width() > 1);
    QVERIFY(toggle->mapToScene(toggle->boundingRect().topRight()).x() <= root->width());
    auto* edge = thumbnail->findChild<QQuickItem*>("growingEdge");
    auto* instruction = root->findChild<QQuickItem*>("captureInstruction");
    auto* actions = root->findChild<QQuickItem*>("captureActions");
    auto* pixels = root->findChild<QQuickItem*>("pixelCount");
    QVERIFY(edge && instruction && actions && pixels);
    const auto readable = [&](const QString& text) {
        QTRY_COMPARE(instruction->property("text").toString(), text);
        QVERIFY(instruction->isVisible());
        QVERIFY(!instruction->property("truncated").toBool());
        QTRY_VERIFY(instruction->property("contentHeight").toReal() <= instruction->height() + 1);
        QVERIFY(instruction->property("contentWidth").toReal() <= instruction->width() + 1);
        QVERIFY(instruction->y() >= 0 && instruction->y() + instruction->height() <= actions->y());
    };
    const auto pointer = WindowScrollCapture::tr("Move the pointer off the list to avoid highlighting rows.");
    const auto warning = QCoreApplication::translate("Controls", "Do not scroll manually or switch windows.");
    const auto recovery = WindowScrollCapture::tr("No scrolling detected. At the bottom? Shift+click to capture up.");
    const auto firstPixel = [&] { return thumbnail->property("image").value<QImage>().pixelColor(0, 0); };
    QCOMPARE(firstPixel(), QColor(Qt::red));
    QCOMPARE(edge->y(), thumbnail->height());
    c.m_upward = true;
    c.setPhase(WindowScrollCapture::Capturing);
    QCOMPARE(firstPixel(), QColor(Qt::blue));
    QCOMPARE(edge->y() + edge->height(), 0);
    readable(warning);
    c.setPhase(WindowScrollCapture::Arming, pointer);
    readable(pointer);
    const auto buttonPosition = finish->mapToGlobal(QPointF());
    const auto clickToggle = [&] {
        QTest::mouseClick(view, Qt::LeftButton, {}, toggle->mapToScene(toggle->boundingRect().center()).toPoint());
    };
    clickToggle();
    QTRY_VERIFY(!preview->isVisible());
    QCOMPARE(view->height(), c.toolbarHeight());
    readable(pointer);
    c.setPhase(WindowScrollCapture::Capturing);
    readable(warning);
    QVERIFY(pixels->isVisible());
    QCOMPARE(finish->mapToGlobal(QPointF()), buttonPosition);
    QCOMPARE(SnapTray::getSettings().value("scrollCapture/showThumbnail"), QVariant(false));
    clickToggle();
    QTRY_VERIFY(preview->isVisible());
    QCOMPARE(finish->mapToGlobal(QPointF()), buttonPosition);
    QCOMPARE(SnapTray::getSettings().value("scrollCapture/showThumbnail"), QVariant(true));

    const QRect narrow(0, 0, 380, 300);
    c.m_dock = WindowScrollCapture::placeControls(narrow, narrow.adjusted(0, 87, 0, 0));
    QVERIFY(narrow.contains(c.m_dock));
    c.m_dock.moveTopLeft(c.m_screen->availableGeometry().topLeft());
    c.layoutControls(true);
    c.setPhase(WindowScrollCapture::Arming, pointer);
    QTRY_VERIFY(!toggle->isVisible() && !preview->isVisible());
    QCOMPARE(SnapTray::getSettings().value("scrollCapture/showThumbnail"), QVariant(true));
    readable(pointer);
    c.setPhase(WindowScrollCapture::Capturing);
    readable(warning);
    QVERIFY(pixels->isVisible());
    c.m_manual = std::make_shared<WindowScrollCapture::Manual>();
    c.setPhase(WindowScrollCapture::Capturing);
    readable(QCoreApplication::translate("Controls", "Scroll down slowly. Stop when ready to finish."));
    c.manualWarning();
    readable(WindowScrollCapture::tr("Scroll back to the last captured section."));
    QVERIFY(!finish->isEnabled() && !finish->isVisible());
    auto* review = root->findChild<QQuickItem*>("reviewSegment");
    QVERIFY(review && review->isVisible());
    c.m_rows = 0;
    c.manualWarning();
    QVERIFY(!review->isVisible());
    QVERIFY(root->findChild<QQuickItem*>("retry")->isVisible());
    c.discard(recovery);
    auto* retry = root->findChild<QQuickItem*>("retry");
    QVERIFY(retry && retry->isVisible() && !finish->isVisible());
    QTRY_VERIFY(root->height() > c.toolbarHeight());
    QCOMPARE(view->y(), c.m_screen->availableGeometry().top());
    auto* title = root->findChild<QQuickItem*>("failureTitle");
    QVERIFY(title && title->isVisible() && !title->property("truncated").toBool());
    QVERIFY(title->y() + title->height() <= instruction->y());
    readable(recovery);
    QVERIFY(!preview->isVisible() && !toggle->isVisible());
    c.cancel();
    QVERIFY(QCoreApplication::removeTranslator(&translator));
}

void tst_MainApplicationTrayMenu::scrollCaptureGuards()
{
    // 1920 x 1200 at 200% with a taskbar on a secondary monitor.
    QCOMPARE(liveScrollFixture(QRect(-960, 0, 960, 560)), QRect(-780, 240, 780, 320));
    using namespace snaptray::scrollcapture;
    using SnapTray::WindowScrollCapture;
#ifdef Q_OS_MACOS
    QCOMPARE(SnapTray::mac::stepSize(577), 128);
    QCOMPARE(SnapTray::mac::stepSize(400), 100);
    const QRect chrome(150, 60, 960, 720);
    QCOMPARE(SnapTray::mac::captureBounds({150, 203, 960, 577}, chrome), QRect(150, 204, 960, 575));
    QCOMPARE(SnapTray::mac::captureBounds({320, 248, 750, 457}, chrome), QRect(320, 249, 750, 455));
    const QRect viewport(150, 203, 960, 577);
    using SnapTray::mac::ManualBrowser;
    QCOMPARE(SnapTray::mac::captureBounds(viewport, chrome, {}, 17, ManualBrowser::Chrome),
             QRect(167, 204, 926, 574));
    QCOMPARE(SnapTray::mac::captureBounds(viewport, chrome, {}, 17, ManualBrowser::Safari),
             QRect(167, 206, 926, 572));
    QCOMPARE(SnapTray::mac::captureBounds({320, 248, 750, 457}, chrome, {}, 0, ManualBrowser::Safari),
             QRect(320, 249, 750, 455));
    QCOMPARE(SnapTray::mac::captureBounds(viewport, chrome, {1095, 203, 15, 577}),
             QRect(150, 204, 945, 575));
    QVERIFY(SnapTray::mac::captureBounds(viewport, chrome, {980, 203, 15, 577}).isEmpty());
    // Overlay scroll bars report no track. Both edges are left out instead.
    QCOMPARE(SnapTray::mac::captureBounds(viewport, chrome, {}, 17), QRect(167, 204, 926, 575));
    QCOMPARE(SnapTray::mac::captureBounds(viewport, chrome, {1095, 203, 15, 577}, 17),
             QRect(150, 204, 945, 575));
    QVERIFY(SnapTray::mac::captureBounds({350, 270, 120, 200}, chrome, {}, 17).isEmpty());
    QImage surface(chrome.size() * 2, QImage::Format_RGBA8888_Premultiplied);
    surface.fill(Qt::white);
    const QRect crop(0, 286, 1920, 1154);
    const auto square = SnapTray::mac::measureCorners(surface, crop);
    QVERIFY(square);
    QCOMPARE(square->width, 0);
    surface.setPixelColor(0, surface.height() - 21, Qt::transparent);
    surface.setPixelColor(surface.width() - 19, surface.height() - 1, QColor(0, 0, 0, 254));
    const auto mask = SnapTray::mac::measureCorners(surface, crop);
    QVERIFY(mask);
    QCOMPARE(mask->width, 19);
    QCOMPARE(mask->rightWidth, 19);
    QCOMPARE(mask->bottom, 21);
    QCOMPARE(mask->top, 0);
    surface.setPixelColor(crop.center(), Qt::transparent);
    QVERIFY(!SnapTray::mac::measureCorners(surface, crop));
    QVERIFY(SnapTray::mac::captureBounds({110, 60, 960, 720}, chrome).isEmpty());
    QVERIFY(SnapTray::mac::captureBounds({350, 270, 70, 64}, chrome).isEmpty());
#endif
    WindowScrollCapture cancelled(nullptr);
    cancelled.m_attempt = cancelled.m_session.start(128, 1, false);
    cancelled.setPhase(WindowScrollCapture::Capturing);
    cancelled.m_sent = true;
    cancelled.m_rows = 480;
    cancelled.m_previous = QImage(400, 320, QImage::Format_ARGB32);
    const auto old = cancelled.m_attempt;
    cancelled.finish();
    QVERIFY(!cancelled.canFinish());
    QVERIFY(cancelled.active());
    cancelled.cancel();
    QVERIFY(old.cancelled());
    QVERIFY(!cancelled.active());
    QVERIFY(!cancelled.m_sent);
    QVERIFY(cancelled.image().isNull());
    const QRect display(-1280, 24, 1280, 800);
    constexpr int wide = 4096;
    constexpr int fullRows = kDefaultMaxScrollContentPixels / wide;
    QCOMPARE(WindowScrollCapture::remainingRows(wide, fullRows - 1), 1);
    QCOMPARE(WindowScrollCapture::remainingRows(wide, fullRows), 0);
    QCOMPARE(WindowScrollCapture::remainingRows(wide, fullRows + 1), 0);
    QCOMPARE(WindowScrollCapture::remainingRows(wide + 1, fullRows - 1), 0);
    const QRect bottomSpace(0, 0, 380, 400);
    const QRect topPage(0, 0, 380, 163);
    const auto bottomDock = WindowScrollCapture::placeControls(bottomSpace, topPage);
    QCOMPARE(bottomDock, QRect(0, 176, 380, 224));
    QCOMPARE(WindowScrollCapture::placeControls(bottomSpace, topPage.adjusted(0, 0, 0, 1)).height(), 64);
    QVERIFY(WindowScrollCapture::placeControls(bottomSpace.adjusted(0, 0, -1, 0), topPage).isEmpty());
    const QRect area(-1170, 54, 870, 500);
    const auto dock = WindowScrollCapture::placeControls(display, area);
    QVERIFY(display.contains(dock));
    QVERIFY(!area.intersects(dock));
    QVERIFY(WindowScrollCapture::placeControls(display, display).isEmpty());
    const auto verticalTabs = display.adjusted(0, 72, 0, 0);
    const auto flush = WindowScrollCapture::placeControls(display, verticalTabs);
    QCOMPARE(flush.top(), display.top());
    QCOMPARE(flush.height(), 64);
    QVERIFY(display.contains(flush));
    QVERIFY(!flush.adjusted(-8, -8, 8, 8).intersects(verticalTabs));
    QVERIFY(WindowScrollCapture::placeControls(display, verticalTabs.adjusted(0, -1, 0, 0)).isEmpty());
    const auto maximized = display.adjusted(0, 87, 0, 0);
    const auto compact = WindowScrollCapture::placeControls(display, maximized);
    QVERIFY(!compact.isEmpty() && display.contains(compact) && !compact.intersects(maximized));

    QImage doc(400, 820, QImage::Format_ARGB32);
    for (int y = 0; y < doc.height(); ++y)
        for (int x = 0; x < doc.width(); ++x)
            doc.setPixel(x, y, qRgb(y % 256, y / 256, x % 256));
    const auto a = doc.copy(0, 0, 400, 480);
    const auto b = doc.copy(0, 125, 400, 480);
    int shift = 0;
    ScrollContentStream stream;
    QCOMPARE(WindowScrollCapture::append(stream, a, b, shift), QString());
    QCOMPARE(shift, 125);
    QCOMPARE(stream.finish().image, doc.copy(0, 0, 400, 605));
    auto broken = b;
    broken.setPixel(399, 18, qRgb(11, 37, 90));
    for (const auto& bad : {a, broken, doc.copy(0, 240, 400, 480)}) {
        ScrollContentStream reject;
        QVERIFY(!WindowScrollCapture::append(reject, a, bad, shift).isEmpty());
        QCOMPARE(reject.count(), 0);
    }
    // Even the reserved rows must agree everywhere outside the mask.
    auto bandError = b;
    bandError.setPixel(10, 1, qRgb(11, 37, 90));
    ScrollContentStream candidate;
    QVERIFY(!WindowScrollCapture::append(candidate, a, bandError, shift, nullptr,
                                         {10, 10, 10}).isEmpty());
    QCOMPARE(candidate.count(), 0);
    ScrollContentStream reverse;
    QVERIFY(!WindowScrollCapture::append(reverse, b, a, shift).isEmpty());

    // A sticky header is allowed only on the opt-in position-checked path.
    constexpr int headerHeight = 48;
    // A section toolbar initially travels with the page, then pins to
    // the top. Preserve its original location once, including on a short
    // final step where the movement is smaller than the toolbar.
    const auto pinned = [&](int offset) {
        auto frame = doc.copy(0, offset, 400, 480);
        QPainter painter(&frame);
        painter.drawImage(0, 0, doc, 0, 90, 400, headerHeight);
        painter.end();
        return frame;
    };
    int pinnedRows = 0;
    QVERIFY(WindowScrollCapture::uncoverHeader(a, broken, a, pinnedRows).isNull());
    auto invalid = pinned(125);
    invalid.setPixel(1, 20, qRgb(22, 33, 44));
    QVERIFY(WindowScrollCapture::uncoverHeader(a, invalid, a, pinnedRows).isNull());
    QCOMPARE(pinnedRows, 0);
    const auto raw = pinned(125);
    const auto uncovered = WindowScrollCapture::uncoverHeader(a, raw, a, pinnedRows);
    QCOMPARE(pinnedRows, headerHeight);
    QCOMPARE(uncovered, b);
    QCOMPARE(WindowScrollCapture::uncoverHeader(uncovered, pinned(140), raw, pinnedRows),
             doc.copy(0, 140, 400, 480));
    QVERIFY(WindowScrollCapture::uncoverHeader(uncovered, invalid, raw, pinnedRows).isNull());
    const auto withHeader = [&](int offset) {
        QImage frame(400, 480, QImage::Format_ARGB32);
        QPainter painter(&frame);
        painter.drawImage(0, 0, doc, 0, 700, 400, headerHeight);
        painter.drawImage(0, headerHeight, doc, 0, offset, 400, 480 - headerHeight);
        painter.end();
        return frame;
    };
    const auto top = withHeader(0);
    const auto mid = withHeader(125);
    const auto bottom = withHeader(250);
    ScrollContentStream ordinary;
    QVERIFY(!WindowScrollCapture::append(ordinary, top, mid, shift).isEmpty());
    for (bool up : {false, true}) {
        const auto orient = [up](const QImage& image) {
            return up ? image.flipped(Qt::Vertical) : image;
        };
        ScrollContentStream body;
        WindowScrollCapture::FixedBands fixed;
        const auto first = orient(up ? bottom : top);
        const auto second = orient(mid);
        const auto third = orient(up ? top : bottom);
        QCOMPARE(WindowScrollCapture::append(body, first, second, shift, &fixed), QString());
        QCOMPARE(up ? fixed.trailing : fixed.leading, headerHeight);
        QCOMPARE(shift, 125);
        auto changed = third;
        changed.setPixel(0, up ? 479 : 0, qRgb(12, 23, 34));
        QVERIFY(!WindowScrollCapture::append(body, second, changed, shift, &fixed).isEmpty());
        // A relaxed caller lets a proven bar change. The body may not.
        auto relabelled = body;
        auto relaxed = fixed;
        relaxed.relaxed = true;
        QCOMPARE(WindowScrollCapture::append(relabelled, second, changed, shift, &relaxed), QString());
        QCOMPARE(relabelled.count(), 2);
        changed = third;
        changed.setPixel(399, 200, qRgb(12, 23, 34));
        QVERIFY(!WindowScrollCapture::append(body, second, changed, shift, &fixed).isEmpty());
        QCOMPARE(body.count(), 1);
        QCOMPARE(WindowScrollCapture::append(body, second, third, shift, &fixed), QString());
        QCOMPARE(orient(body.finish().image), doc.copy(0, 0, 400, 480 - headerHeight + 250));
    }

    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication app;
    app.initialize();
    QVERIFY(!PlatformFeatures::instance().capabilities().supportsScrollCapture);
    app.m_captureManager->m_delayedCapturePending = true;
    app.m_scrollCaptureAction->trigger();
    QVERIFY(!app.m_scrollCapture->active());
    app.m_captureManager->m_delayedCapturePending = false;
    auto* scroll = app.m_scrollCapture;
    scroll->setPhase(WindowScrollCapture::Selecting);
    QVERIFY(app.m_scrollCaptureAction->text().contains(MainApplication::tr("Cancel Scrolling Capture")));
    QVERIFY(!app.canStartRegionCapture());
    QVERIFY(!app.canShutdownForUpdate());
    app.onScreenCanvas();
    app.onFullScreenRecording();
    QVERIFY(!app.m_screenCanvasManager->isActive());
    QVERIFY(!app.recordingSetupActive());
    QCOMPARE(app.m_recordingManager->state(), RecordingManager::State::Idle);
    app.onHotkeyAction(SnapTray::HotkeyAction::ScrollCapture);
    QVERIFY(!scroll->active());
    QVERIFY(scroll->image().isNull());
    QVERIFY(app.canStartRegionCapture());
    QVERIFY(app.canShutdownForUpdate());
    // A held cancel shortcut must not reopen the selector.
    app.onHotkeyAction(SnapTray::HotkeyAction::ScrollCapture);
    QVERIFY(!scroll->active());
    QVERIFY(app.m_scrollCaptureAction->text().contains(MainApplication::tr("Scrolling Capture (Debug)")));
    QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/scroll/|Final member).*"));
    for (const auto* name : {"Select", "Controls", "Preview"}) {
        QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        view.setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(app.m_scrollCapture))}});
        view.setSource(QUrl(QStringLiteral("qrc:/scroll/%1.qml").arg(QString::fromLatin1(name))));
        QCOMPARE(view.status(), QQuickView::Ready);
    }
}

// An unknown target makes every live grab empty. The test supplies the
// frames and the reported position instead.
struct FrameFedScrollBackend final : SnapTray::WindowScrollBackend {
    QString permissionError() const override { return {}; }
    void openPermissions() const override {}
    SnapTray::ScrollTarget target;
    Attachment attachment;
    SnapTray::ScrollTarget targetAt(const QRect&, QWindow*) const override { return target; }
    bool activate(const SnapTray::ScrollTarget&, QPoint, QScreen*) override { return true; }
    Attachment attach(QWindow*) override { return attachment; }
    std::function<QImage()> isolated;
    std::function<QImage()> linkPreviewSample(const QRect&) const override { return isolated; }
    bool settling = false;
    bool viewportSettling() const override { return settling; }
    bool pastEnd = false;
    bool pastArticleEnd() const override { return pastEnd; }
    bool obstructed = false;
    bool manualHitObstructed() const override { return obstructed; }
    std::optional<snaptray::scrollcapture::ScrollPosition> position() const override
    {
        if (settling || obstructed || pastEnd) return std::nullopt;
        return current;
    }
    bool atSegmentLimit(bool upward) const override { return limitedDirection == upward; }
    std::optional<bool> limitedDirection;
    bool regional = false;
    int lastLimit = 0;
    int sentCount = 0;
    bool isBrowserDocument() const override { return regional; }
    QRect nativePixelCrop() const override { return crop; }
    QRect crop;
    int quantum = 1;
    int lastReveal = 0;
    bool noRoom = false;
    bool lostAnchors = false;
    int minimumScrollRows() const override { return quantum; }
    InputResult scroll(bool upward, int limit, int reveal, bool requireAnchors) override
    {
        if (noRoom || atSegmentLimit(upward)) return InputResult::Limit;
        if (requireAnchors && lostAnchors) return InputResult::LostPosition;
        lastLimit = limit;
        lastReveal = reveal;
        ++sentCount;
        return InputResult::Sent;
    }
    bool supportsFixedBands() const override { return true; }
    bool supportsChangingBands() const override { return changing; }
    bool hasFullViewport() const override { return full; }
    Qt::Edges clippedDocumentEdges() const override { return clipped; }
    bool confirmsArticleGrowth(const snaptray::scrollcapture::ScrollPosition&) const override { return growth; }
    int maxScrollSteps() const override { return steps; }
    std::optional<snaptray::scrollcapture::SpotLimits> animatedSpotLimits() const override { return spots; }
    std::optional<snaptray::scrollcapture::SpotLimits> spots;
    int steps = kDefaultMaxSteps;
    bool growth = false;
    bool changing = false;
    bool full = true;
    Qt::Edges clipped;
    snaptray::scrollcapture::ScrollPosition current;
};

namespace {
// A page of unique rows, with dots that are drawn in one of two colours.
struct SpotPage {
    static constexpr int kWidth = 400;
    static constexpr int kHeight = 480;
    static constexpr int kStep = 100;
    explicit SpotPage(int rows = 1500) : doc(kWidth, rows, QImage::Format_ARGB32)
    {
        for (int y = 0; y < doc.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(doc.scanLine(y));
            for (int x = 0; x < kWidth; ++x) {
                const quint32 value = quint32(y * 2654435761U + x * 40503U);
                line[x] = qRgb(value & 255, (value >> 8) & 255, (value >> 16) & 255);
            }
        }
    }
    static QColor colour(int phase)
    {
        return phase % 2 ? QColor(30, 30, 200) : QColor(200, 30, 30);
    }
    static QImage painted(QImage image, const QRect& rect, int phase)
    {
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect, colour(phase));
        return image;
    }
    // The viewport at `offset`. Each dot is given in document coordinates.
    QImage view(int offset, int phase = 0) const
    {
        auto frame = doc.copy(0, offset, kWidth, kHeight);
        for (const auto& dot : dots) frame = painted(frame, dot.translated(0, -offset), phase);
        return frame;
    }
    QImage doc;
    QVector<QRect> dots;
};
} // namespace

// Puts the controller in the state it has after its first frame was accepted.
FrameFedScrollBackend* tst_MainApplicationTrayMenu::primeSpotCapture(
    SnapTray::WindowScrollCapture& controller, const QImage& first,
    std::optional<snaptray::scrollcapture::SpotLimits> limits, qreal scale)
{
    auto owned = std::make_unique<FrameFedScrollBackend>();
    auto* backend = owned.get();
    backend->spots = limits;
    backend->current.relativeOffset = 0;
    auto* screen = QGuiApplication::primaryScreen();
    controller.m_backend = std::move(owned);
    controller.m_screen = screen;
    controller.m_screenRect = screen->geometry();
    controller.m_scale = scale;
    controller.m_view = new QQuickView;
    controller.m_stream = std::make_shared<snaptray::scrollcapture::ScrollContentStream>();
    controller.m_attempt = controller.m_session.start(128, 1, false);
    controller.setPhase(SnapTray::WindowScrollCapture::Capturing);
    controller.m_previous = first;
    controller.m_hit = first.rect().center() / scale;
    controller.m_rows = first.height();
    controller.m_verified = controller.m_start = backend->current;
    return backend;
}

void tst_MainApplicationTrayMenu::scrollCaptureModePicker_data()
{
    QTest::addColumn<QString>("locale");
    QTest::addColumn<int>("width");
    QTest::newRow("compact-german") << QStringLiteral("de") << 380;
    QTest::newRow("compact-chinese") << QStringLiteral("zh_TW") << 380;
    QTest::newRow("compact-portuguese") << QStringLiteral("pt") << 380;
    QTest::newRow("wide-german") << QStringLiteral("de") << 960;
}

void tst_MainApplicationTrayMenu::scrollCaptureModePicker()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(QString, locale);
    QFETCH(int, width);
    QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/scroll/|Final member).*"));
    QTranslator translator;
    const QDir translations(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    QVERIFY(translator.load(translations.filePath(QStringLiteral("snaptray_%1.qm").arg(locale))));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    WindowScrollCapture c(nullptr);
    c.m_screen = QGuiApplication::primaryScreen();
    c.m_backend = std::make_unique<FrameFedScrollBackend>();
    c.setPhase(WindowScrollCapture::Selecting);
    auto* picker = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    QVERIFY(c.showView(picker, "Select", QRect(0, 0, width, 320)));
    QTRY_VERIFY(picker->isExposed());
    auto* root = picker->rootObject();
    auto* panel = root->findChild<QQuickItem*>("modePanel");
    auto* hint = root->findChild<QQuickItem*>("selectionHint");
    QVERIFY(panel && hint);
    QTRY_VERIFY(root->boundingRect().contains(panel->mapRectToScene(panel->boundingRect())));
    QVERIFY(hint->property("contentWidth").toReal() <= hint->width() + 1);
    QVERIFY(hint->property("contentHeight").toReal() <= hint->height() + 1);
    QList<QRectF> bounds;
    for (const auto* name : {"manualMode", "autoDown", "autoUp"}) {
        auto* button = root->findChild<QQuickItem*>(name);
        QVERIFY(button && button->isVisible());
        QVERIFY(button->width() + 1 >= button->implicitWidth());
        QVERIFY(button->height() >= 24);
        const auto rect = button->mapRectToScene(button->boundingRect());
        QVERIFY(panel->mapRectToScene(panel->boundingRect()).contains(rect));
        for (const auto& other : bounds) QVERIFY(!rect.intersects(other));
        bounds.append(rect);
    }
    const auto rendered = picker->grabWindow();
    QVERIFY(!rendered.isNull());
    QTest::keyClick(picker, Qt::Key_Escape);
    QVERIFY(!c.active());
    QVERIFY(QCoreApplication::removeTranslator(&translator));
}

void tst_MainApplicationTrayMenu::scrollCaptureManualSelection()
{
    using Capture = SnapTray::WindowScrollCapture;
    auto* screen = QGuiApplication::primaryScreen();
    const auto available = screen->availableGeometry();
    QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/scroll/|Final member).*"));
    struct Selection {
        const char* button;
        Qt::KeyboardModifier modifier;
        bool manual;
        bool up;
    };
    const Selection cases[] = {
        {nullptr, Qt::NoModifier, false, false},
        {"autoDown", Qt::NoModifier, false, false},
        {"autoUp", Qt::NoModifier, false, true},
        {"manualMode", Qt::NoModifier, true, false},
        {nullptr, Qt::ShiftModifier, false, true},
        {"autoUp", Qt::AltModifier, true, false}
    };
    for (const auto& choice : cases) {
        Capture c(nullptr);
        c.m_screen = screen;
        c.m_screenRect = screen->geometry();
        c.m_scale = screen->devicePixelRatio();
        auto source = std::make_unique<FrameFedScrollBackend>();
        auto* backend = source.get();
        const QRect area(available.topLeft(), QSize(240, 150));
        backend->target = {1, 1, QRectF(area)};
        backend->attachment = {FrameFedScrollBackend::Attachment::Attached, area, area};
        c.m_backend = std::move(source);
        c.setPhase(Capture::Selecting);
        auto* picker = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        QVERIFY(c.showView(picker, "Select", available));
        QTRY_VERIFY(picker->isExposed());
        auto* root = picker->rootObject();
        auto* manual = root->findChild<QQuickItem*>("manualMode");
        auto* panel = root->findChild<QQuickItem*>("modePanel");
        QVERIFY(manual && panel);
        auto* hint = root->findChild<QQuickItem*>("selectionHint");
        auto* down = root->findChild<QQuickItem*>("autoDown");
        QVERIFY(hint && down && down->property("selected").toBool());
        QVERIFY(!manual->property("selected").toBool());
        const auto initialHint = hint->property("text").toString();
        QVERIFY(!initialHint.isEmpty());
        const auto clickMode = [picker](QQuickItem* item) {
            QTest::mouseClick(picker, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        };
        QTest::mouseClick(picker, Qt::LeftButton, {}, panel->mapToScene(QPointF(8, 8)).toPoint());
        QCOMPARE(c.m_phase, Capture::Selecting);
        if (choice.button) {
            auto* button = root->findChild<QQuickItem*>(choice.button);
            QVERIFY(button && button->isVisible());
            if (button == manual) {
                clickMode(manual);
                QVERIFY(manual->property("selected").toBool());
                down->forceActiveFocus();
                QTest::keyClick(picker, Qt::Key_Space);
                QVERIFY(!manual->property("selected").toBool());
            }
            clickMode(button);
            QCOMPARE(c.m_phase, Capture::Selecting);
            QVERIFY(button->property("selected").toBool());
            QCOMPARE(hint->property("text").toString() == initialHint, button == down);
        }
        QTest::mouseClick(picker, Qt::LeftButton, choice.modifier, QPoint(80, 220));
        c.m_timer.stop();
        QCOMPARE(c.m_phase, Capture::Attaching);
        QCOMPARE(c.manual(), choice.manual);
        QCOMPARE(c.upward(), choice.up);
        c.attach();
        QCOMPARE(c.m_phase, Capture::Arming);
        if (c.manual()) {
            SpotPage page;
            c.m_sampleFrame = [&] { return page.view(0); };
            c.pollManual();
            QTRY_COMPARE(c.m_phase, Capture::Capturing);
            QVERIFY(!c.thumbnail().isNull());
            QCOMPARE(backend->sentCount, 0);
        }
        c.cancel();
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureLinkPreview()
{
    using Capture = SnapTray::WindowScrollCapture;
    Capture c(nullptr);
    SpotPage page;
    const auto scale = QGuiApplication::primaryScreen()->devicePixelRatio();
    auto* backend = primeSpotCapture(c, {}, std::nullopt, scale);
    backend->regional = true;
    c.m_manual = std::make_shared<Capture::Manual>();
    c.m_stream.reset();
    c.m_region = QRect(QPoint(0, 0), page.view(0).size() / scale);
    c.m_view->setGeometry(c.m_region.right() + 30, 0, 20, 20);
    c.m_view->show();
    c.m_sampleFrame = [&] { return page.view(0); };
    c.setPhase(Capture::Arming);
    c.pollManual();
    QTRY_VERIFY(!c.m_busy);
    c.m_sampleFrame = [] { return QImage{}; };
    auto next = page.view(SpotPage::kStep);
    next.setDevicePixelRatio(scale);
    const auto isolated = [next] { return next; };
    backend->isolated = isolated;
    c.pollManual();
    QVERIFY(c.m_busy);
    // A different occluder arrived before the window-only sample returned.
    backend->isolated = {};
    QTRY_VERIFY(!c.m_busy);
    QVERIFY(!c.canFinish());
    QCOMPARE(c.pixels(), SpotPage::kHeight);
    backend->isolated = isolated;
    c.pollManual();
    QTRY_VERIFY(!c.m_busy);
    QVERIFY(c.canFinish());
    QCOMPARE(c.pixels(), SpotPage::kHeight + SpotPage::kStep);
    c.pollManual();
    c.cancel();
    QTRY_VERIFY(c.findChildren<QFutureWatcherBase*>().isEmpty());
    QVERIFY(!c.active());
}

void tst_MainApplicationTrayMenu::scrollCaptureManualRoundedEdge()
{
    using Capture = SnapTray::WindowScrollCapture;
    constexpr qreal scale = 1.5;
    constexpr int radius = 12;
    SpotPage page;
    Capture c(nullptr);
    auto* backend = primeSpotCapture(c, {}, std::nullopt, scale);
    backend->regional = true;
    backend->crop = page.view(0).rect();
    backend->clipped = Qt::TopEdge;
    c.m_corners = {radius, radius, radius};
    c.m_manual = std::make_shared<Capture::Manual>();
    c.m_stream.reset();
    const auto masked = [](QImage image) {
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(0, 0, radius, radius, Qt::transparent);
        painter.fillRect(0, image.height() - radius, radius, radius, Qt::transparent);
        painter.end();
        return image;
    };
    int offset = 0;
    c.m_sampleFrame = [&] { return masked(page.view(offset)); };
    c.setPhase(Capture::Arming);
    for (int top : {0, 180, 360}) {
        offset = top;
        backend->current.offset = top / scale;
        c.pollManual();
        QTRY_VERIFY(!c.m_busy);
    }
    QVERIFY(c.canFinish());
    c.finish();
    QTRY_COMPARE(c.m_phase, Capture::Preview);
    auto expected = masked(page.doc.copy(0, 0, SpotPage::kWidth, offset + SpotPage::kHeight));
    expected.setDevicePixelRatio(scale);
    QCOMPARE(c.image(), expected);
    QVERIFY(!c.complete());
    QCOMPARE(c.clippingWarning(), Capture::tr("Top edge clipped."));
    c.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureManual_data()
{
    QTest::addColumn<qreal>("scale");
    QTest::addColumn<bool>("measured");
    QTest::newRow("visual") << 1.0 << false;
    QTest::newRow("fractional") << 1.5 << true;
    QTest::newRow("retina") << 2.0 << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureManual()
{
    QFETCH(qreal, scale);
    QFETCH(bool, measured);
    using Capture = SnapTray::WindowScrollCapture;
    SpotPage page;
    Capture c(nullptr);
    int offset = 0;
    auto* backend = primeSpotCapture(c, {}, std::nullopt, scale);
    c.m_manual = std::make_shared<Capture::Manual>();
    c.m_stream.reset();
    c.m_sampleFrame = [&] { return page.view(offset); };
    c.setPhase(Capture::Arming);
    const auto sample = [&](int top) {
        offset = top;
        if (measured) backend->current.offset = 30 + top / scale;
        c.pollManual();
        QTRY_VERIFY(!c.m_busy);
    };
    sample(0);
    QVERIFY(c.manual());
    QVERIFY(!c.canFinish());
    QVERIFY(!c.thumbnail().isNull());
    // A transient browser popup must not become a frame or end the session.
    const auto grab = c.m_sampleFrame;
    const bool regional = backend->regional;
    const int idleInterval = c.m_timer.interval();
    backend->regional = true;
    backend->settling = true;
    c.pollManual();
    QCOMPARE(c.m_phase, Capture::Capturing);
    QVERIFY(!c.m_busy);
    backend->settling = false;
    // The hit can become ambiguous between the two position reads.
    // Neither the sampled frame nor an input request may escape.
    const auto initialThumb = c.thumbnail();
    c.m_sampleFrame = [&] {
        backend->settling = true;
        return page.view(100);
    };
    c.pollManual();
    QVERIFY(backend->settling);
    QVERIFY(!c.m_busy);
    QCOMPARE(c.m_phase, Capture::Capturing);
    QCOMPARE(c.thumbnail(), initialThumb);
    QCOMPARE(backend->sentCount, 0);
    backend->settling = false;
    if (measured) {
        backend->pastEnd = true;
        c.pollManual();
        QCOMPARE(c.m_phase, Capture::Capturing);
        QVERIFY(c.recovering() && !c.canFinish());
        QCOMPARE(c.thumbnail(), initialThumb);
        QCOMPARE(backend->sentCount, 0);
        backend->pastEnd = false;
    } else {
        // A player can cover the original hit longer than the 900 ms
        // repaint retry. Keep the prefix frozen and allow a rewind.
        backend->obstructed = true;
        QTRY_VERIFY(c.m_stable.elapsed() >= 950);
        c.pollManual();
        QCOMPARE(c.m_phase, Capture::Capturing);
        QVERIFY(c.recovering() && !c.canFinish());
        QCOMPARE(c.thumbnail(), initialThumb);
        QCOMPARE(backend->sentCount, 0);
        backend->obstructed = false;
    }
    c.m_sampleFrame = [&] {
        auto frame = grab();
        frame.setColorSpace(frame.colorSpace().isValid() ? QColorSpace{} : QColorSpace(QColorSpace::SRgb));
        return frame;
    };
    c.pollManual();
    QVERIFY(!c.m_busy);
    QCOMPARE(c.m_phase, Capture::Capturing);
    c.m_sampleFrame = [] { return QImage{}; };
    c.pollManual();
    QCOMPARE(c.m_phase, Capture::Capturing);
    QVERIFY(c.m_stable.isValid());
    c.m_sampleFrame = grab;
    backend->regional = regional;
    sample(100);
    QVERIFY(c.m_timer.interval() < idleInterval);
    sample(100);
    QCOMPARE(c.m_timer.interval(), idleInterval);
    QVERIFY(!c.m_stable.isValid());
    QVERIFY(c.canFinish());
    const auto thumb = c.thumbnail();
    if (measured) {
        // Dragging the scrollbar far beyond the image budget must not
        // finalize a short prefix before the user can return to it.
        constexpr int distantOffset = 500000;
        backend->current.offset = distantOffset;
        offset = 900;
        c.pollManual();
        QTRY_VERIFY(!c.m_busy);
        QCOMPARE(c.m_phase, Capture::Capturing);
        QVERIFY(c.recovering() && !c.canFinish());
        QCOMPARE(c.thumbnail(), thumb);
    }
    for (int top : {700, 800, 900, 1000, 850}) {
        sample(top);
        QVERIFY(c.recovering());
        QVERIFY(!c.canFinish());
        QVERIFY(!c.message().isEmpty());
        QCOMPARE(c.thumbnail(), thumb);
        QCOMPARE(c.pixels(), SpotPage::kHeight + 100);
        c.finish();
        QCOMPARE(c.m_phase, Capture::Capturing);
    }
    sample(50);
    QVERIFY(!c.recovering());
    QVERIFY(c.message().isEmpty());
    QCOMPARE(c.thumbnail(), thumb);
    for (int top : {150, 300, 450, 600, 750, 900}) sample(top);
    QVERIFY(c.canFinish());
    QVERIFY(c.thumbnail() != thumb);
    QCOMPARE(backend->sentCount, 0);
    backend->clipped = Qt::TopEdge;
    // Finish during pending work must still sample the last scroll.
    c.pollManual();
    offset = 950;
    if (measured) backend->current.offset = 30 + offset / scale;
    c.finish();
    QTRY_COMPARE(c.m_phase, Capture::Preview);
    QVERIFY(!c.complete());
    QCOMPARE(c.clippingWarning(), Capture::tr("Top edge clipped."));
    QCOMPARE(c.image().devicePixelRatio(), scale);
    auto expected = page.doc.copy(0, 0, SpotPage::kWidth, offset + SpotPage::kHeight)
        .convertToFormat(QImage::Format_RGB32);
    expected.setDevicePixelRatio(scale);
    QCOMPARE(c.image(), expected);
    c.cancel();

    // The explicit recovery action keeps only the last accepted segment,
    // including when another rejected frame is still being processed.
    primeSpotCapture(c, {}, std::nullopt, scale);
    c.m_manual = std::make_shared<Capture::Manual>();
    c.m_sampleFrame = grab;
    c.setPhase(Capture::Arming);
    offset = 0;
    c.pollManual();
    QTRY_VERIFY(!c.m_busy);
    offset = 100;
    c.pollManual();
    QTRY_VERIFY(!c.m_busy);
    QVERIFY(c.canFinish());
    offset = 900;
    c.pollManual();
    QTRY_VERIFY(!c.m_busy);
    QVERIFY(c.recovering());
    c.pollManual();
    c.reviewSegment();
    QTRY_COMPARE(c.m_phase, Capture::Preview);
    QVERIFY(!c.complete() && !c.notice().isEmpty());
    QCOMPARE(c.image().height(), SpotPage::kHeight + 100);
    c.cancel();

    primeSpotCapture(c, {}, std::nullopt, scale);
    c.m_manual = std::make_shared<Capture::Manual>();
    c.setPhase(Capture::Arming);
    c.pollManual();
    QVERIFY(c.m_busy);
    c.cancel();
    QTRY_VERIFY(c.findChildren<QFutureWatcherBase*>().isEmpty());
    QVERIFY(!c.active() && !c.manual() && !c.recovering());
    QVERIFY(c.thumbnail().isNull() && c.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureAtInitialSegmentLimit()
{
    using SnapTray::WindowScrollCapture;
    const auto frame = SpotPage().view(0);
    for (bool upward : {true, false}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, frame, std::nullopt, 1.5);
        controller.m_upward = upward;
        backend->limitedDirection = upward;
        controller.dispatch(frame);
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QCOMPARE(controller.message(), upward
            ? WindowScrollCapture::tr("No scrolling detected. Check for content above.")
            : WindowScrollCapture::tr("No scrolling detected. At the bottom? Shift+click to capture up."));
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureAtSegmentLimitAfterJoin()
{
    SnapTray::WindowScrollCapture controller(nullptr);
    SpotPage page;
    auto* backend = primeSpotCapture(controller, page.view(0), std::nullopt, 1);
    const auto frame = [&](int offset, int) {
        if (offset > 0) backend->limitedDirection = false;
        return page.view(offset);
    };
    QVERIFY(driveSpotCapture(controller, backend, frame, page.doc.height(), false));
    QVERIFY(!controller.complete());
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32),
             page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + SpotPage::kStep));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureToleratesSpotBeforeStep()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    page.dots = {QRect(300, 40, 36, 36)};
    for (const bool allowed : {true, false}) {
        WindowScrollCapture controller(nullptr);
        primeSpotCapture(controller, page.view(0, 0), allowed ? std::make_optional(snaptray::scrollcapture::SpotLimits{})
                                                              : std::nullopt, 2);
        controller.dispatch(page.view(0, 1));
        if (allowed) {
            QCOMPARE(controller.status(), QStringLiteral("capturing"));
            QVERIFY(controller.m_sent);
            QCOMPARE(controller.m_spots, QVector<QRect>{QRect(298, 38, 40, 40)});
            QCOMPARE(controller.m_spotCount, 1);
        } else {
            QCOMPARE(controller.status(), QStringLiteral("failed"));
            QCOMPARE(controller.message(), WindowScrollCapture::tr("The source window or its contents changed."));
        }
        controller.cancel();
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsLargeChangeBeforeStep()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    // 48 pt is 96 px at this scale.
    page.dots = {QRect(100, 100, 100, 100)};
    WindowScrollCapture controller(nullptr);
    primeSpotCapture(controller, page.view(0, 0), snaptray::scrollcapture::SpotLimits{}, 2);
    controller.dispatch(page.view(0, 1));
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QCOMPARE(controller.message(), WindowScrollCapture::tr("The source window or its contents changed."));
    QCOMPARE(controller.m_spotCount, 0);
}

void tst_MainApplicationTrayMenu::scrollCaptureAcceptsLateIconAsSpot()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    WindowScrollCapture controller(nullptr);
    primeSpotCapture(controller, page.view(0), snaptray::scrollcapture::SpotLimits{}, 2);
    // An icon that loads once and stays is a change at rest like any other.
    const auto loaded = SpotPage::painted(page.view(0), QRect(60, 200, 24, 24), 0);
    controller.dispatch(loaded);
    QVERIFY(controller.m_sent);
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureSettlesWithPulsingSpot()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    page.dots = {QRect(300, 40, 36, 36)};
    for (const bool allowed : {true, false}) {
        WindowScrollCapture controller(nullptr);
        primeSpotCapture(controller, {}, allowed ? std::make_optional(snaptray::scrollcapture::SpotLimits{})
                                                 : std::nullopt, 2);
        controller.setPhase(WindowScrollCapture::Arming);
        controller.m_unsettled.start();
        QElapsedTimer limit;
        limit.start();
        for (int poll = 0; controller.m_phase == WindowScrollCapture::Arming && limit.elapsed() < 5000; ++poll) {
            controller.observe(page.view(0, poll));
            QTest::qWait(20);
        }
        if (allowed) {
            QCOMPARE(controller.status(), QStringLiteral("capturing"));
            QCOMPARE(controller.m_spots, QVector<QRect>{QRect(298, 38, 40, 40)});
            QCOMPARE(controller.m_spotCount, 1);
        } else {
            QCOMPARE(controller.status(), QStringLiteral("failed"));
            QCOMPARE(controller.message(), WindowScrollCapture::tr("Content keeps changing. Cannot verify the overlap."));
        }
        controller.cancel();
    }
}

// A button that fades in under the pointer is a transition, not an animation:
// the capture waits for it to end and records no animated area.
void tst_MainApplicationTrayMenu::scrollCaptureWaitsOutShortTransition()
{
    using SnapTray::WindowScrollCapture;
    constexpr int kFadePolls = 10;
    const SpotPage page;
    const auto view = [&](int poll) {
        auto frame = page.view(0);
        QPainter painter(&frame);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        const int shade = 20 * qMin(poll, kFadePolls);
        painter.fillRect(QRect(300, 40, 36, 36), QColor(shade, shade, shade));
        return frame;
    };
    WindowScrollCapture controller(nullptr);
    primeSpotCapture(controller, {}, snaptray::scrollcapture::SpotLimits{}, 2);
    controller.setPhase(WindowScrollCapture::Arming);
    controller.m_unsettled.start();
    QElapsedTimer limit;
    limit.start();
    for (int poll = 0; controller.m_phase == WindowScrollCapture::Arming && limit.elapsed() < 5000; ++poll) {
        controller.observe(view(poll));
        QTest::qWait(20);
    }
    QCOMPARE(controller.status(), QStringLiteral("capturing"));
    QCOMPARE(controller.m_spots, QVector<QRect>{});
    QCOMPARE(controller.m_spotCount, 0);
    QCOMPARE(controller.m_previous, view(kFadePolls));
    controller.cancel();
}

// A pulse that is larger in a later state is still one animated area.
void tst_MainApplicationTrayMenu::scrollCaptureCountsGrowingSpotOnce()
{
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    const auto rest = page.view(0);
    WindowScrollCapture controller(nullptr);
    primeSpotCapture(controller, rest, snaptray::scrollcapture::SpotLimits{}, 2);
    QVERIFY(controller.sameAtRest(SpotPage::painted(rest, QRect(300, 40, 30, 30), 1), rest, controller.m_spots));
    QVERIFY(controller.sameAtRest(SpotPage::painted(rest, QRect(296, 36, 38, 38), 1), rest, controller.m_spots));
    QCOMPARE(controller.m_spots, QVector<QRect>{QRect(294, 34, 42, 42)});
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

bool tst_MainApplicationTrayMenu::driveSpotCapture(SnapTray::WindowScrollCapture& controller,
                                                   FrameFedScrollBackend* backend,
                                                   const std::function<QImage(int, int)>& view, int rows,
                                                   bool learn, int* mostSpots, int from)
{
    const auto capturing = [&] { return controller.status() == QStringLiteral("capturing"); };
    const int height = controller.m_previous.height();
    int offset = from;
    int index = from / SpotPage::kStep;
    while (capturing()) {
        controller.dispatch(view(offset, learn ? index + 1 : index));
        if (mostSpots) *mostSpots = qMax(*mostSpots, int(controller.m_spots.size()));
        if (!controller.m_sent) break;
        offset += SpotPage::kStep;
        ++index;
        backend->current.relativeOffset = offset;
        backend->current.atBottom = offset + height >= rows;
        const auto frame = view(offset, index);
        QElapsedTimer limit;
        limit.start();
        while (controller.pixels() != height + offset && capturing() && limit.elapsed() < 10000) {
            if (controller.m_sent && !controller.m_busy) controller.observe(frame);
            QTest::qWait(10);
        }
        if (controller.pixels() != height + offset) break;
    }
    return QTest::qWaitFor([&] { return controller.status() == QStringLiteral("preview"); }, 10000);
}

void tst_MainApplicationTrayMenu::scrollCaptureJoinsThroughKnownSpot()
{
    using SnapTray::WindowScrollCapture;
    using snaptray::scrollcapture::SpotLimits;
    constexpr int rows = 780;
    const QRect dot(300, 200, 24, 24);
    QString plainNotice, plainCoverage;
    for (const bool animated : {false, true}) {
        SpotPage page(rows);
        if (animated) page.dots = {dot};
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, page.view(0, 0), SpotLimits{}, 1);
        const auto view = [&](int offset, int phase) { return page.view(offset, phase); };
        QVERIFY2(driveSpotCapture(controller, backend, view, rows, animated), qPrintable(controller.message()));
        const auto image = controller.image();
        QCOMPARE(image.size(), QSize(SpotPage::kWidth, rows));
        // The dot keeps the state of the frame that first showed it.
        QCOMPARE(image.convertToFormat(QImage::Format_ARGB32),
                 animated ? SpotPage::painted(page.doc, dot, 0) : page.doc);
        if (!animated) {
            plainNotice = controller.notice();
            plainCoverage = controller.coverage();
            QCOMPARE(controller.m_spotCount, 0);
        } else {
            QCOMPARE(controller.m_spotCount, 1);
            QCOMPARE(controller.coverage(), plainCoverage);
            QCOMPARE(controller.notice(), (plainNotice.isEmpty() ? QString() : plainNotice + QLatin1Char(' '))
                + QStringLiteral("Contains 1 animated area(s) that were not verified."));
        }
        controller.cancel();
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureJoinsWithSpotInFixedHeader()
{
    using SnapTray::WindowScrollCapture;
    using snaptray::scrollcapture::SpotLimits;
    constexpr int rows = 780;
    constexpr int bar = 40;
    const QRect dot(50, 10, 16, 16);
    SpotPage page(rows);
    const auto view = [&](int offset, int phase) {
        auto frame = page.view(offset);
        QPainter painter(&frame);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(0, 0, SpotPage::kWidth, bar, QColor(40, 90, 60));
        painter.end();
        return SpotPage::painted(frame, dot, phase);
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0, 0), SpotLimits{}, 1);
    backend->changing = true;
    QVERIFY2(driveSpotCapture(controller, backend, view, rows, true), qPrintable(controller.message()));
    const auto image = controller.image().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(image.size(), QSize(SpotPage::kWidth, rows));
    // The bar as first shown, then every row of the page below it.
    QCOMPARE(image.copy(0, 0, SpotPage::kWidth, bar), view(0, 0).copy(0, 0, SpotPage::kWidth, bar));
    QCOMPARE(image.copy(0, bar, SpotPage::kWidth, rows - bar), page.doc.copy(0, bar, SpotPage::kWidth, rows - bar));
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCapturePreservesNewRowsAboveFooter()
{
    using SnapTray::WindowScrollCapture;
    constexpr int footer = 40;
    constexpr int rows = SpotPage::kHeight + 2 * SpotPage::kStep;
    constexpr int bodyEnd = SpotPage::kHeight - footer;
    // The first scroll reveals the dot right above the footer. On the second
    // scroll its padded rectangle extends into two newly exposed rows.
    const QRect dot(100, bodyEnd + SpotPage::kStep - 16, 16, 16);
    SpotPage page(rows);
    page.dots = {dot};
    const auto view = [&](int offset, int phase) {
        auto frame = page.view(offset, phase);
        QPainter painter(&frame);
        painter.drawImage(0, bodyEnd, page.doc, 0, rows - footer, SpotPage::kWidth, footer);
        painter.end();
        return frame;
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0, 0), snaptray::scrollcapture::SpotLimits{}, 1);
    backend->changing = true;
    QVERIFY2(driveSpotCapture(controller, backend, view, rows, true), qPrintable(controller.message()));
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32), SpotPage::painted(page.doc, dot, 1));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureDropsSpotsThatLeave()
{
    using SnapTray::WindowScrollCapture;
    using snaptray::scrollcapture::SpotLimits;
    constexpr int rows = 880;
    SpotPage page(rows);
    // One more than the limit allows at once. The second first appears,
    // whole, in the new rows of a frame the first has already left.
    page.dots = {QRect(300, 100, 24, 24), QRect(300, 700, 24, 24)};
    SpotLimits limits;
    limits.maxSpots = 1;
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0, 0), limits, 1);
    const auto view = [&](int offset, int phase) { return page.view(offset, phase); };
    int mostSpots = 0;
    QVERIFY2(driveSpotCapture(controller, backend, view, rows, true, &mostSpots), qPrintable(controller.message()));
    QCOMPARE(controller.image().height(), rows);
    QCOMPARE(controller.m_spotCount, 2);
    QCOMPARE(mostSpots, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureWithoutSpotsIsByteIdentical()
{
    using SnapTray::WindowScrollCapture;
    using snaptray::scrollcapture::SpotLimits;
    constexpr int rows = 780;
    SpotPage page(rows);
    const auto view = [&](int offset, int phase) { return page.view(offset, phase); };
    QImage images[2];
    QString notices[2];
    for (const bool allowed : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, page.view(0),
                                         allowed ? std::make_optional(SpotLimits{}) : std::nullopt, 1);
        QVERIFY2(driveSpotCapture(controller, backend, view, rows, false), qPrintable(controller.message()));
        images[allowed] = controller.image();
        notices[allowed] = controller.notice();
        QCOMPARE(controller.m_spotCount, 0);
        controller.cancel();
    }
    QVERIFY(!images[0].isNull());
    QCOMPARE(images[1], images[0]);
    QCOMPARE(notices[1], notices[0]);
}

bool tst_MainApplicationTrayMenu::showSpotFrames(SnapTray::WindowScrollCapture& controller,
                                                 const std::function<QImage()>& frame,
                                                 const std::function<bool()>& done)
{
    QElapsedTimer limit;
    limit.start();
    while (!done() && controller.status() == QStringLiteral("capturing") && limit.elapsed() < 10000) {
        if (controller.m_probe.step) controller.probe(frame());
        else if (controller.m_sent && !controller.m_busy) controller.observe(frame());
        QTest::qWait(10);
    }
    return done();
}

namespace {
constexpr int kTestProbeMs = 50;
snaptray::scrollcapture::SpotLimits quickProbe()
{
    snaptray::scrollcapture::SpotLimits limits;
    limits.probeMs = kTestProbeMs;
    return limits;
}
} // namespace

static bool stationaryStop(const QString& ending, const QString& pending)
{
    using SnapTray::WindowScrollCapture;
    return (!pending.isEmpty() && ending == pending)
        || ending.endsWith(WindowScrollCapture::tr("No further movement detected. The endpoint is unverified."))
        || ending.endsWith(WindowScrollCapture::tr("Capture limit reached."));
}

static bool stepLimitReached(int remaining, bool needsPair)
{
    return remaining == 0 || (needsPair && remaining == 1);
}

QString tst_MainApplicationTrayMenu::expectedFinishNotice(const SnapTray::WindowScrollCapture& controller)
{
    using SnapTray::WindowScrollCapture;
    if (controller.m_witness.step)
        return WindowScrollCapture::tr("The last step was not included. %1").arg(controller.m_witness.reason).trimmed();
    if (!controller.m_sequence.covered()) return {};
    return (controller.m_upward ? WindowScrollCapture::tr("Stopped early. The top edge is the last verified frame. %1")
                                : WindowScrollCapture::tr("Stopped early. The bottom edge is the last verified frame. %1"))
        .arg(QString()).trimmed();
}

// Opt-in replay of lossless, already settled browser crops through the real
// controller. Lines are absolute offset in pixels and a PNG path, in order.
void tst_MainApplicationTrayMenu::scrollCaptureRegionalFrames()
{
    const auto path = qEnvironmentVariable("SNAPTRAY_REGIONAL_SEQUENCE");
    if (path.isEmpty()) QSKIP("Requires a disposable browser frame sequence");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
    SnapTray::WindowScrollCapture controller(nullptr);
    FrameFedScrollBackend* backend = nullptr;
    QImage last;
    const auto visible = [&](const QImage& raw) {
        return controller.m_columnCount
            ? raw.copy(controller.m_columnStart, 0, controller.m_columnCount, raw.height()) : raw;
    };
    int offset = 0;
    const int scale = (std::max)(1, qEnvironmentVariableIntValue("SNAPTRAY_REGIONAL_SCALE"));
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        const auto delimiter = line.indexOf(' ');
        QVERIFY(delimiter > 0);
        bool ok = false;
        const int at = line.left(delimiter).toInt(&ok);
        QVERIFY(ok);
        auto frame = QImage(line.mid(delimiter + 1)).convertToFormat(QImage::Format_ARGB32);
        QVERIFY(!frame.isNull());
        frame.setDevicePixelRatio(1);
        if (!backend) {
            QCOMPARE(at, 0);
            backend = primeSpotCapture(controller, frame, quickProbe(), scale);
            backend->regional = backend->changing = true;
            controller.m_hit = frame.rect().center() / scale;
            last = frame;
            continue;
        }
        QCOMPARE(frame.size(), last.size());
        controller.dispatch(visible(last));
        QVERIFY(controller.m_sent);
        QVERIFY(at > offset && at - offset <= backend->lastLimit);
        backend->current.relativeOffset = double(at) / scale;
        QVERIFY2(showSpotFrames(controller, [&] { return visible(frame); }, [&] { return !controller.m_sent; }),
                 qPrintable(controller.message()));
        qInfo() << "regional step" << at << "rows" << controller.pixels()
                << "pending" << controller.m_witness.step << "covered" << controller.m_sequence.covered()
                << "columns" << controller.m_columnCount;
        QCOMPARE(controller.status(), QStringLiteral("capturing"));
        last = frame;
        offset = at;
    }
    QVERIFY(controller.canFinish());
    const auto expectedNotice = expectedFinishNotice(controller);
    controller.m_sampleFrame = [&] { return visible(last); };
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    QCOMPARE(controller.notice(), expectedNotice);
    QImage reference(qEnvironmentVariable("SNAPTRAY_REGIONAL_REFERENCE"));
    QVERIFY(!reference.isNull());
    reference.setDevicePixelRatio(scale);
    QVERIFY(controller.image().height() >= reference.height());
    QCOMPARE(controller.image().copy(0, 0, controller.image().width(), reference.height()),
             reference.convertToFormat(QImage::Format_ARGB32));
    controller.cancel();
}

namespace {
constexpr int kRegionalStep = 60;
constexpr int kTrim = 22;
constexpr int kFirstVerifiedHeight = SpotPage::kHeight + kRegionalStep - kTrim;

QImage fixedButtonView(const SpotPage& page, int offset)
{
    return SpotPage::painted(page.view(offset), QRect(365, 460, 20, 20), 0);
}

QImage railView(const SpotPage& page, int pos, int rail, int railOffset = 0)
{
    auto image = page.view(pos);
    QPainter painter(&image);
    painter.drawImage(0, 0, page.doc, 0, railOffset, rail, SpotPage::kHeight);
    painter.fillRect(rail, 0, 24, SpotPage::kHeight, Qt::white);
    painter.end();
    return image;
}
} // namespace

void tst_MainApplicationTrayMenu::regionalDoubleOcclusion_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<int>("change");
    for (bool up : {false, true}) {
        QTest::newRow(up ? "initial-up" : "initial") << up << 0;
        QTest::newRow(up ? "panel-up" : "panel") << up << 1;
        QTest::newRow(up ? "blue-up" : "blue") << up << 2;
    }
}

void tst_MainApplicationTrayMenu::regionalDoubleOcclusion()
{
    QFETCH(bool, up);
    QFETCH(int, change);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto previous = fixedButtonView(page, 0);
    auto* backend = primeSpotCapture(c, previous, std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int at : {60, 120, 200, 280}) {
        c.dispatch(previous);
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = up ? -at : at;
        auto next = fixedButtonView(page, at);
        if (!change && at == 120)
            next = SpotPage::painted(next, QRect(365, 450, 20, 30), 0);
        if (change == 2 && at >= 200)
            next = SpotPage::painted(next, QRect(365, 460, 20, 20), 1);
        if (at == 280)
            next = SpotPage::painted(next, QRect(365, 380, 20, 80), 1);
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        if (!change && at == 120) break;
        if (c.status() != "capturing") break;
        previous = next;
    }
    if (c.canFinish()) c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, c.image().height());
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    QCOMPARE(c.image().height(), change ? SpotPage::kHeight + 200 - kTrim : kFirstVerifiedHeight);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalStickyRail()
{
    constexpr int width = 640, height = 400, step = 60;
    const auto view = [](int top) {
        QImage image(width, height, QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        for (int y = 0; y < height; ++y)
            painter.fillRect(0, y, 460, 1, QColor((y + top) % 256, (y + top) / 256, 70));
        for (int y = 130; y < 365; ++y)
            painter.fillRect(480, y - qMin(top, 90), 120, 1, QColor(20, y % 256, 60));
        painter.end();
        return image;
    };
    SnapTray::RegionalSequence sequence;
    const auto first = view(step);
    const auto next = view(2 * step);
    auto conflict = next;
    conflict.setPixelColor(100, 330, Qt::red);
    QVERIFY(!sequence.appendStickyRail(first, conflict, step));
    QVERIFY(!sequence.active());
    QVERIFY(sequence.appendStickyRail(first, next, step));
    const auto result = sequence.finish(false, [] { return false; });
    QCOMPARE(result.size(), QSize(width, height + step));
    QCOMPARE(result.copy(first.rect()), first);
    QCOMPARE(result.copy(0, height, width, step), next.copy(0, height - step, width, step));
}

void tst_MainApplicationTrayMenu::regionalExactOvershoot()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, page.view(0), std::nullopt, 1);
    backend->regional = true;
    c.dispatch(page.view(0));
    QCOMPARE(backend->lastLimit, kRegionalStep);
    backend->current.relativeOffset = 80;
    const auto next = page.view(80);
    showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
    QCOMPARE(c.status(), QStringLiteral("failed"));
    QVERIFY(c.image().isNull());
}

void tst_MainApplicationTrayMenu::regionalDisabledRail()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    const auto first = railView(page, 0, 80);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_corners = {10, 0, 10, 0};
    c.dispatch(first);
    backend->current.relativeOffset = kRegionalStep;
    const auto next = railView(page, kRegionalStep, 80);
    showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent || c.m_columnCount; });
    QCOMPARE(c.m_columnCount, 0);
    QVERIFY(!c.canFinish());
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalLastFrame_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<bool>("changedColor");
    QTest::addColumn<bool>("conflict");
    QTest::addColumn<int>("growth");
    for (bool up : {false, true}) {
        QTest::newRow(up ? "color-up" : "color") << up << true << false << 0;
        QTest::newRow(up ? "growth-up" : "growth") << up << false << false << 10;
        QTest::newRow(up ? "overlap-up" : "overlap") << up << false << false << 80;
        QTest::newRow(up ? "repeat-up" : "repeat") << up << false << true << 0;
    }
}

void tst_MainApplicationTrayMenu::regionalLastFrame()
{
    QFETCH(bool, up);
    QFETCH(bool, changedColor);
    QFETCH(bool, conflict);
    QFETCH(int, growth);
    SpotPage page;
    const QRect button(365, 460, 20, 20);
    if (changedColor) page.doc = SpotPage::painted(page.doc, button.translated(0, kRegionalStep), 0);
    SnapTray::WindowScrollCapture c(nullptr);
    auto previous = fixedButtonView(page, 0);
    auto* backend = primeSpotCapture(c, previous, std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    const QList<int> offsets = changedColor ? QList<int>{60, 120} : QList<int>{60, 120, 200, 280};
    for (int at : offsets) {
        c.dispatch(previous);
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = up ? -at : at;
        auto next = fixedButtonView(page, at);
        if (changedColor && at == 120) next = SpotPage::painted(next, button, 1);
        if (at == 280) {
            if (conflict) {
                QPainter painter(&next);
                painter.drawImage(150, 430, previous, 150, 20, 50, 16);
            } else {
                next = SpotPage::painted(next, button.adjusted(0, -growth, 0, 0), 0);
            }
        }
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        previous = next;
    }
    if (changedColor && c.status() == "failed") {
        QVERIFY(c.image().isNull());
        return;
    }
    if (c.canFinish()) c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    if (conflict || growth == 80) QCOMPARE(c.image().height(), kFirstVerifiedHeight);
    else if (!changedColor) QCOMPARE(c.image().height(), SpotPage::kHeight + 200 - kTrim);
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, c.image().height());
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalUncroppedConflict_data()
{
    QTest::addColumn<bool>("fromMiddle");
    QTest::newRow("full") << false;
    QTest::newRow("second-step") << true;
}

void tst_MainApplicationTrayMenu::regionalUncroppedConflict()
{
    QFETCH(bool, fromMiddle);
    using namespace snaptray::scrollcapture::regional;
    const SpotPage page;
    constexpr int rail = 80;
    auto first = railView(page, 0, rail);
    const auto middle = railView(page, kRegionalStep, rail);
    if (fromMiddle) {
        // A duplicate in the first view suppresses only the full-step
        // vote. The second leg must still veto the cropped join.
        QPainter painter(&first);
        painter.drawImage(150, 20, middle, 150, 20, 50, 16);
    }
    auto end = railView(page, 2 * kRegionalStep, rail);
    const auto& source = fromMiddle ? middle : first;
    {
        QPainter painter(&end);
        painter.drawImage(150, 430, source, 150, 20, 50, 16);
    }
    const int shift = fromMiddle ? kRegionalStep : 2 * kRegionalStep;
    QCOMPARE(estimateRegionalMotion(source, end, shift).status, RegionalMotion::Status::Conflict);
    if (fromMiddle)
        QVERIFY(estimateRegionalMotion(first, end, 2 * kRegionalStep).status != RegionalMotion::Status::Conflict);
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.dispatch(first);
    backend->current.relativeOffset = kRegionalStep;
    QVERIFY(showSpotFrames(c, [&] { return middle; }, [&] { return !c.m_sent; }));
    c.dispatch(middle);
    backend->current.relativeOffset = 2 * kRegionalStep;
    showSpotFrames(c, [&] { return end; }, [&] { return !c.m_sent; });
    QCOMPARE(c.status(), QStringLiteral("failed"));
    QCOMPARE(c.m_columnCount, 0);
    QVERIFY(c.image().isNull());
}

void tst_MainApplicationTrayMenu::regionalDeferredRows_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<int>("row");
    for (bool up : {false, true}) {
        QTest::newRow(up ? "hole-up" : "hole") << up << 520;
        QTest::newRow(up ? "visible-up" : "visible") << up << 530;
        QTest::newRow(up ? "second-up" : "second") << up << 682;
        QTest::newRow(up ? "clean-second-up" : "clean-second") << up << 0;
    }
}

void tst_MainApplicationTrayMenu::regionalDeferredRows()
{
    QFETCH(bool, up);
    QFETCH(int, row);
    const SpotPage page;
    const bool twice = row == 682 || row == 0;
    const int trim = twice ? 112 : 92;
    const QRect button(365, SpotPage::kHeight - trim + 2, 20, 20);
    const auto view = [&](int at) {
        auto frame = SpotPage::painted(page.view(at), button, 0);
        const int x = row == 530 ? 10 : 375;
        if ((row == 530 && at == 60) || (row == 520 && at >= 212) || (row == 682 && at >= 415))
            frame.setPixel(x, row - at, frame.pixel(x, row - at) ^ 1);
        return frame;
    };
    const QList<int> offsets = twice ? QList<int>{60, 120, 232, 303, 415, 486}
                                     : QList<int>{60, 120, 212, 292};
    SnapTray::WindowScrollCapture c(nullptr);
    auto previous = view(0);
    auto* backend = primeSpotCapture(c, previous, std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int at : offsets) {
        c.dispatch(previous);
        if (!c.m_sent) break;
        backend->current.relativeOffset = up ? -at : at;
        const auto next = view(at);
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        if (c.status() != "capturing") break;
        previous = next;
    }
    if (c.canFinish()) c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    // With the taller control, the donor ends at 232 + 480 - 112.
    const int donor = row == 0 ? 415 : twice ? 232 : 120;
    const int kept = SpotPage::kHeight + donor - trim;
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, kept);
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalIrregularOverlay_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<QRect>("extension");
    QTest::addColumn<bool>("changes");
    for (bool up : {false, true}) {
        QTest::newRow(up ? "left-up" : "left") << up << QRect(360, 450, 5, 30) << false;
        QTest::newRow(up ? "right-up" : "right") << up << QRect(385, 450, 5, 30) << false;
        QTest::newRow(up ? "blend-up" : "blend") << up << QRect(365, 460, 20, 8) << false;
        QTest::newRow(up ? "red-white-red-up" : "red-white-red") << up << QRect(365, 460, 20, 20) << true;
    }
}

void tst_MainApplicationTrayMenu::regionalIrregularOverlay()
{
    QFETCH(bool, up);
    QFETCH(QRect, extension);
    QFETCH(bool, changes);
    SpotPage page;
    {
        QPainter painter(&page.doc);
        if (!changes) painter.fillRect(extension, Qt::white);
        painter.fillRect(extension.translated(0, kRegionalStep), Qt::white);
    }
    const auto view = [&](int at) {
        const bool blend = extension.height() == 8;
        auto frame = page.view(at);
        QPainter painter(&frame);
        const QRect button(365, 460, 20, 20);
        painter.fillRect(blend ? button.adjusted(0, 8, 0, 0) : button, Qt::red);
        if (!changes || at == kRegionalStep)
            painter.fillRect(extension, QColor(255, 255, 255, blend ? 128 : 255));
        painter.end();
        return frame;
    };
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, view(0), std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int at : {60, 120}) {
        c.dispatch(view(at - kRegionalStep));
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = up ? -at : at;
        const auto next = view(at);
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
    }
    if (changes && c.status() == "failed") {
        QVERIFY(c.image().isNull());
        return;
    }
    c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, c.image().height());
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    QVERIFY(c.image().height() <= 2 * kRegionalStep + extension.top());
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalColumnRecheck_data()
{
    QTest::addColumn<int>("column");
    QTest::newRow("moving-rail") << -1;
    QTest::newRow("one-pixel") << 10;
    QTest::newRow("body") << 300;
}

void tst_MainApplicationTrayMenu::regionalColumnRecheck()
{
    QFETCH(int, column);
    const SpotPage page;
    constexpr int rail = 80;
    SnapTray::WindowScrollCapture c(nullptr);
    const auto first = railView(page, 0, rail);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_hit = first.rect().center();
    c.dispatch(first);
    backend->current.relativeOffset = kRegionalStep;
    const auto middle = railView(page, kRegionalStep, rail);
    QVERIFY(showSpotFrames(c, [&] { return middle; }, [&] { return !c.m_sent; }));
    QCOMPARE(c.m_witness.step, kRegionalStep);
    c.dispatch(middle);
    backend->current.relativeOffset = 2 * kRegionalStep;
    const auto last = railView(page, 2 * kRegionalStep, rail);
    auto rejected = railView(page, 2 * kRegionalStep, rail, column < 0 ? 30 : 0);
    if (column >= 0) {
        const int y = column == 300 ? 380 : 300;
        rejected.setPixel(column, y, rejected.pixel(column, y) ^ 1);
    }
    c.acceptFrame(rejected);
    QTRY_VERIFY(!c.m_busy);
    QVERIFY(!c.m_rejected.isNull());
    c.acceptFrame(last);
    QTRY_VERIFY(!c.m_busy);
    QCOMPARE(c.m_columnStart, column == 300 ? 92 : 0);
    QCOMPARE(c.canFinish(), column == 300);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalBlockedRecovery_data()
{
    QTest::addColumn<int>("top");
    QTest::newRow("both-ends") << 0;
    QTest::newRow("interior") << 210;
}

void tst_MainApplicationTrayMenu::regionalBlockedRecovery()
{
    QFETCH(int, top);
    const SpotPage page;
    const auto view = [&](int at) {
        return SpotPage::painted(fixedButtonView(page, at), QRect(30, top, 20, 20), 0);
    };
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, view(0), std::nullopt, 1);
    backend->regional = true;
    for (int at : {60, 120}) {
        c.dispatch(view(at - kRegionalStep));
        backend->current.relativeOffset = at;
        const auto next = view(at);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QVERIFY(c.m_sequence.covered());
    const int prior = c.pixels();
    c.dispatch(view(120));
    QCOMPARE(backend->sentCount, 2);
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.image().height(), prior);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalFirstEndpoint()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.dispatch(fixedButtonView(page, 0));
    backend->current.relativeOffset = kRegionalStep;
    backend->current.atBottom = true;
    const auto next = fixedButtonView(page, kRegionalStep);
    QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    const auto reason = c.m_witness.reason;
    QVERIFY(!reason.isEmpty());
    c.dispatch(next);
    QCOMPARE(c.status(), QStringLiteral("failed"));
    QCOMPARE(c.message(), reason);
}

void tst_MainApplicationTrayMenu::regionalMissingAnchor_data()
{
    QTest::addColumn<bool>("lost");
    QTest::addColumn<int>("hit");
    QTest::addColumn<int>("rail");
    QTest::addColumn<bool>("moving");
    QTest::addColumn<bool>("accept");
    QTest::newRow("lost") << true << 300 << 20 << false << true;
    QTest::newRow("lost-hit") << true << 5 << 20 << false << false;
    QTest::newRow("lost-wide") << true << 300 << 80 << false << false;
    QTest::newRow("absent-hit") << false << 5 << 20 << false << false;
    QTest::newRow("absent") << false << 300 << 20 << false << true;
    QTest::newRow("absent-moving") << false << 300 << 20 << true << false;
    QTest::newRow("absent-wide") << false << 300 << 80 << false << false;
}

void tst_MainApplicationTrayMenu::regionalMissingAnchor()
{
    QFETCH(bool, lost);
    QFETCH(int, hit);
    QFETCH(int, rail);
    QFETCH(bool, moving);
    QFETCH(bool, accept);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    const auto first = railView(page, 0, rail);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_hit = QPoint(hit, 200);
    if (!lost) {
        backend->current.relativeOffset.reset();
        c.m_verified = c.m_start = backend->current;
    }
    c.dispatch(first);
    backend->current.relativeOffset.reset();
    const auto next = railView(page, kRegionalStep, rail, moving ? 30 : 0);
    showSpotFrames(c, [&] {
        return c.m_columnCount ? next.copy(c.m_columnStart, 0, c.m_columnCount, next.height()) : next;
    }, [&] { return !c.m_sent; });
    QCOMPARE(c.canFinish(), accept);
    QCOMPARE(c.m_columnStart, accept ? rail : 0);
    if (accept) QCOMPARE(c.pixels(), SpotPage::kHeight + kRegionalStep);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalHiddenEdge_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<int>("phase");
    QTest::newRow("down") << false << 0;
    QTest::newRow("up") << true << 0;
    QTest::newRow("two-tone") << false << 1;
    QTest::newRow("middle-white") << false << 2;
    QTest::newRow("middle-white-up") << true << 2;
    QTest::newRow("white-margin") << false << 3;
    QTest::newRow("white-margin-up") << true << 3;
}

void tst_MainApplicationTrayMenu::regionalHiddenEdge()
{
    QFETCH(bool, up);
    QFETCH(int, phase);
    SpotPage page;
    const QRect button(365, 460, 20, 20);
    const QRect cap(365, 460, 20, 8);
    const bool whiteButton = phase == 2;
    const bool whiteMargin = phase == 3;
    const QColor edge = phase >= 2 ? QColor(Qt::white) : SpotPage::colour(phase);
    {
        QPainter painter(&page.doc);
        if (whiteButton) {
            painter.fillRect(button.translated(0, kRegionalStep), edge);
        } else {
            const QRect background = whiteMargin ? cap.adjusted(-2, 0, 2, 0) : cap;
            for (int offset : {0, kRegionalStep})
                painter.fillRect(background.translated(0, offset), edge);
        }
    }
    auto view = [&](int offset) {
        auto frame = fixedButtonView(page, offset);
        QPainter painter(&frame);
        painter.fillRect(whiteButton ? button : cap, edge);
        painter.end();
        return frame;
    };
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, view(0), std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(view((i - 1) * kRegionalStep));
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = (up ? -1 : 1) * i * kRegionalStep;
        const auto next = view(i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, c.image().height());
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    QVERIFY(c.image().height() <= button.top() + 2 * kRegionalStep);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalVanishedOverlay_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<bool>("contradiction");
    QTest::addColumn<bool>("hole");
    QTest::newRow("down") << false << true << false;
    QTest::newRow("up") << true << true << false;
    QTest::newRow("clean") << false << false << false;
    QTest::newRow("hole") << false << true << true;
    QTest::newRow("hole-up") << true << true << true;
}

void tst_MainApplicationTrayMenu::regionalVanishedOverlay()
{
    QFETCH(bool, up);
    QFETCH(bool, contradiction);
    QFETCH(bool, hole);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto previous = fixedButtonView(page, 0);
    auto* backend = primeSpotCapture(c, previous, std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int at : {60, 120, 200, 280}) {
        c.dispatch(previous);
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = up ? -at : at;
        auto next = at <= 120 ? fixedButtonView(page, at) : page.view(at);
        if (hole && at >= 120) {
            // Both new views contradict the single pixel that was already
            // visible through a hole at (375, 470) in the previous view.
            next.setPixel(375, 590 - at, page.doc.pixel(375, 590) ^ (at == 120 ? 0 : 1));
        } else if (at == 280 && contradiction) {
            next.setPixel(375, 390, next.pixel(375, 390) ^ 1);
        }
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        previous = next;
    }
    if (c.canFinish()) c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const int height = contradiction ? kFirstVerifiedHeight : SpotPage::kHeight + 200 - kTrim;
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, height);
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalShadowRetry()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto previous = fixedButtonView(page, 0);
    auto* backend = primeSpotCapture(c, previous, std::nullopt, 1);
    backend->regional = true;
    for (int at : {60, 120, 200, 280, 340}) {
        c.dispatch(previous);
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = at;
        auto next = fixedButtonView(page, at);
        if (at == 200) next.setPixel(375, 470, next.pixel(375, 470) ^ 1);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
        if (at == 280) {
            // A changed shadow cannot authorize a disagreement. Wait for
            // a second clean copy before publishing the additional rows.
            QCOMPARE(c.pixels(), kFirstVerifiedHeight);
            QCOMPARE(c.m_witness.step, 160);
        }
        previous = next;
    }
    c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.image(), page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + 280 - kTrim));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalPendingEndpoint()
{
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, page.view(0), std::nullopt, 1);
    backend->regional = true;
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(page.view((i - 1) * kRegionalStep));
        backend->current.relativeOffset = i * kRegionalStep;
        backend->current.atBottom = i == 2;
        auto frame = page.view(i * kRegionalStep);
        if (i == 2) frame.setPixel(42, 50, frame.pixel(42, 50) ^ 255);
        QVERIFY(showSpotFrames(c, [&] { return frame; }, [&] { return !c.m_sent; }));
    }
    QCOMPARE(c.m_witness.step, kRegionalStep);
    const auto reason = c.m_witness.reason;
    QVERIFY(!reason.isEmpty());
    c.m_sampleFrame = [&] { return c.m_witness.frame; };
    const auto pending = expectedFinishNotice(c);
    c.dispatch(c.m_witness.frame);
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.coverage(), WindowScrollCapture::tr("Stopped early"));
    QCOMPARE(c.notice(), WindowScrollCapture::tr("The last step was not included. %1").arg(reason));
    QVERIFY(stationaryStop(c.notice(), pending));
    QVERIFY(!stationaryStop(c.notice(), {}));
    QVERIFY(!stationaryStop(c.notice() + QStringLiteral(" changed"), pending));
    auto* notice = c.m_view->rootObject()->findChild<QQuickItem*>("notice");
    QVERIFY(notice);
    QCOMPARE(notice->property("text").toString(), c.notice());
    QCOMPARE(c.image(), page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + kRegionalStep));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalSourceLost()
{
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        backend->current.relativeOffset = i * kRegionalStep;
        const auto next = fixedButtonView(page, i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QVERIFY(c.m_sequence.covered());
    int samples = 0;
    c.m_sampleFrame = [&] {
        return ++samples == 1 ? fixedButtonView(page, 2 * kRegionalStep) : QImage{};
    };
    c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(samples, 2);
    QVERIFY(c.notice().contains(WindowScrollCapture::tr("The view changed after the last verified frame. Check the bottom edge.")));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalPositionRetry_data()
{
    QTest::addColumn<bool>("catchesUp");
    QTest::newRow("late") << true;
    QTest::newRow("stale") << false;
}

void tst_MainApplicationTrayMenu::regionalPositionRetry()
{
    QFETCH(bool, catchesUp);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.dispatch(fixedButtonView(page, 0));
    backend->current.relativeOffset = kRegionalStep;
    const auto witness = fixedButtonView(page, kRegionalStep);
    QVERIFY(showSpotFrames(c, [&] { return witness; }, [&] { return !c.m_sent; }));
    c.dispatch(witness);
    const auto next = fixedButtonView(page, 2 * kRegionalStep);
    c.acceptFrame(next);
    QVERIFY(!c.m_rejected.isNull());
    QCOMPARE(backend->sentCount, 2);
    if (catchesUp) backend->current.relativeOffset = 2 * kRegionalStep;
    c.acceptFrame(next);
    QTRY_VERIFY(!c.m_busy);
    if (catchesUp) {
        QCOMPARE(backend->sentCount, 2);
        QCOMPARE(c.pixels(), kFirstVerifiedHeight);
    } else {
        QCOMPARE(c.status(), QStringLiteral("failed"));
    }
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalRedrawRetry()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.dispatch(fixedButtonView(page, 0));
    backend->current.relativeOffset = kRegionalStep;
    const auto middle = fixedButtonView(page, kRegionalStep);
    QVERIFY(showSpotFrames(c, [&] { return middle; }, [&] { return !c.m_sent; }));
    c.dispatch(middle);
    backend->current.relativeOffset = 2 * kRegionalStep;
    const auto next = fixedButtonView(page, 2 * kRegionalStep);
    auto partial = next;
    partial.setPixel(17, 120, partial.pixel(17, 120) ^ 1);
    c.acceptFrame(partial);
    QTRY_VERIFY(!c.m_busy);
    QCOMPARE(c.status(), QStringLiteral("capturing"));
    QVERIFY(!c.m_rejected.isNull());
    QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    QCOMPARE(backend->sentCount, 2);
    QCOMPARE(c.pixels(), kFirstVerifiedHeight);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalFirstPositionRetry_data()
{
    QTest::addColumn<bool>("rail");
    QTest::newRow("overlay") << false;
    QTest::newRow("rail") << true;
}

void tst_MainApplicationTrayMenu::regionalFirstPositionRetry()
{
    QFETCH(bool, rail);
    const SpotPage page;
    const auto view = [&](int offset) {
        return rail ? railView(page, offset, 20) : fixedButtonView(page, offset);
    };
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, view(0), std::nullopt, 1);
    backend->regional = true;
    c.m_hit = QPoint(330, 240);
    c.dispatch(view(0));
    const auto next = view(kRegionalStep);
    c.acceptFrame(next);
    QTRY_VERIFY(!c.m_rejected.isNull());
    backend->current.relativeOffset = kRegionalStep;
    c.acceptFrame(next);
    QTRY_VERIFY(!c.m_busy);
    QCOMPARE(c.status(), QStringLiteral("capturing"));
    QCOMPARE(backend->sentCount, 1);
    if (rail) QCOMPARE(c.m_columnStart, 20);
    else QCOMPARE(c.m_witness.step, kRegionalStep);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalRangeBudget_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<bool>("relative");
    QTest::addColumn<int>("room");
    QTest::addColumn<bool>("articleLimit");
    QTest::addColumn<bool>("lost");
    QTest::newRow("down") << false << false << 55 << false << false;
    QTest::newRow("up") << true << false << 55 << false << false;
    QTest::newRow("ax-fraction") << false << true << 55 << false << false;
    QTest::newRow("insufficient") << false << false << 10 << false << false;
    QTest::newRow("article-limit") << false << false << 100 << true << false;
    QTest::newRow("lost-anchors") << false << true << 100 << false << true;
}

void tst_MainApplicationTrayMenu::regionalRangeBudget()
{
    QFETCH(bool, up);
    QFETCH(bool, relative);
    QFETCH(int, room);
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    const int travel = 2 * kRegionalStep + room;
    const auto move = [&](int at) {
        auto& p = backend->current;
        const int offset = up ? travel - at : at;
        p.fraction = double(offset) / travel;
        if (relative) {
            p.relativeOffset = up ? -at : at;
        } else {
            p.relativeOffset.reset();
            p.offset = offset;
            p.contentHeight = SpotPage::kHeight + travel;
            p.viewportRatio = SpotPage::kHeight / *p.contentHeight;
        }
    };
    move(0);
    c.m_verified = c.m_start = backend->current;
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        move(i * kRegionalStep);
        const auto next = fixedButtonView(page, i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QCOMPARE(c.m_sequence.covered(), kTrim);
    const auto last = fixedButtonView(page, 2 * kRegionalStep);
    c.m_sampleFrame = [last] { return last; };
    QFETCH(bool, lost);
    QFETCH(bool, articleLimit);
    backend->lostAnchors = lost;
    backend->noRoom = articleLimit;
    c.dispatch(last);
    if (lost || articleLimit || room < kTrim) {
        QCOMPARE(backend->sentCount, 2);
        QTRY_COMPARE(c.status(), QStringLiteral("preview"));
        const auto expected = lost ? WindowScrollCapture::tr("Scroll position does not match the capture.")
                                   : WindowScrollCapture::tr("Capture limit reached.");
        QVERIFY(c.notice().contains(expected));
        auto* notice = c.m_view->rootObject()->findChild<QQuickItem*>("notice");
        QVERIFY(notice);
        QCOMPARE(notice->property("text").toString(), c.notice());
        QVERIFY(!c.notice().contains(WindowScrollCapture::tr("Cannot scroll this area. Check system permissions.")));
    } else {
        QCOMPARE(backend->sentCount, 3);
        QCOMPARE(backend->lastLimit, kTrim);
        QCOMPARE(backend->lastReveal, kTrim);
        const int donor = 2 * kRegionalStep + kTrim;
        const auto middle = fixedButtonView(page, donor);
        move(donor);
        QVERIFY(showSpotFrames(c, [&] { return middle; }, [&] { return !c.m_sent; }));
        c.dispatch(middle);
        QCOMPARE(backend->sentCount, 4);
        QCOMPARE(backend->lastLimit, room - kTrim);
        move(travel);
        const auto end = fixedButtonView(page, travel);
        QVERIFY(showSpotFrames(c, [&] { return end; }, [&] { return !c.m_sent; }));
        QCOMPARE(c.pixels(), SpotPage::kHeight + donor - kTrim);
        QCOMPARE(c.m_sequence.covered(), kTrim);
        QCOMPARE(c.m_sequence.withheld(), travel - donor + kTrim);
    }
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalRailRetry_data()
{
    QTest::addColumn<int>("rail");
    QTest::addColumn<int>("changeX");
    QTest::addColumn<bool>("accept");
    QTest::newRow("too-wide") << 220 << -1 << false;
    QTest::newRow("limit") << 24 << -1 << false;
    QTest::newRow("settled-body") << 20 << 300 << true;
    QTest::newRow("changed-rail") << 20 << 10 << false;
}

void tst_MainApplicationTrayMenu::regionalRailRetry()
{
    QFETCH(int, rail);
    QFETCH(int, changeX);
    QFETCH(bool, accept);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    const auto first = railView(page, 0, rail);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_hit = QPoint(330, 240);
    c.dispatch(first);
    backend->current.relativeOffset = kRegionalStep;
    auto next = railView(page, kRegionalStep, rail);
    auto rejected = next;
    if (changeX >= 0) rejected.setPixel(changeX, 300, next.pixel(changeX, 300) ^ 255);
    c.acceptFrame(rejected);
    QTRY_VERIFY(!c.m_rejected.isNull());
    c.acceptFrame(next);
    QTRY_VERIFY(!c.m_busy);
    if (accept) {
        QVERIFY(c.canFinish());
        QCOMPARE(c.m_columnStart, rail);
        QCOMPARE(backend->sentCount, 1);
    } else {
        QCOMPARE(c.m_columnCount, 0);
        QVERIFY(!c.canFinish());
    }
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalCheckpointReflow()
{
    // A real document button scrolls exactly into its sticky position
    // and then stays at the top. The next layout change shifts by 1 px.
    SpotPage page;
    const QRect sticky(365, 0, 20, 20);
    page.doc = SpotPage::painted(page.doc, sticky.translated(0, kRegionalStep), 0);
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, page.view(0), std::nullopt, 1);
    backend->regional = true;
    auto previous = page.view(0);
    for (int i = 1; i <= 4; ++i) {
        c.dispatch(previous);
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = i * kRegionalStep;
        auto next = page.view(i * kRegionalStep + (i == 4 ? 1 : 0));
        if (i >= 2) next = SpotPage::painted(next, sticky, 0);
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        if (i == 1) QVERIFY(c.canFinish() && !c.m_sequence.active());
        if (i == 2) QCOMPARE(c.m_witness.step, kRegionalStep);
        if (i == 3) QVERIFY(c.m_sequence.active());
        previous = next;
    }
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.image(), page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + 3 * kRegionalStep));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalVisibleBand_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<int>("column");
    QTest::newRow("down") << false << 10;
    QTest::newRow("up") << true << 10;
    QTest::newRow("padding") << false << 364;
}

void tst_MainApplicationTrayMenu::regionalVisibleBand()
{
    QFETCH(bool, up);
    QFETCH(int, column);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.m_upward = up;
    for (int i = 1; i <= 4; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = (up ? -1 : 1) * i * kRegionalStep;
        auto next = fixedButtonView(page, i * kRegionalStep);
        if (i == 4) next.setPixel(column, 410, next.pixel(column, 410) ^ 1);
        showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
        if (i == 2) QCOMPARE(c.m_sequence.covered(), kTrim);
    }
    if (c.canFinish()) c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth, kFirstVerifiedHeight);
    QCOMPARE(c.image(), up ? expected.flipped(Qt::Vertical) : expected);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalMaskedCorner()
{
    const SpotPage page;
    const auto view = [&](int y) {
        auto image = page.view(y);
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(0, 470, 10, 10, Qt::transparent);
        painter.end();
        return image;
    };
    auto first = view(0);
    first.setPixel(20, 475, first.pixel(20, 475) ^ 255);
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_corners = {10, 0, 10, 0};
    c.dispatch(first);
    backend->current.relativeOffset = 50;
    const auto next = view(50);
    showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
    QCOMPARE(c.status(), QStringLiteral("failed"));
    QVERIFY(c.image().isNull());
}

void tst_MainApplicationTrayMenu::regionalConflictingColumn()
{
    const SpotPage page;
    constexpr int rail = 80;
    const auto first = railView(page, 0, rail);
    const auto next = railView(page, kRegionalStep, rail, kRegionalStep / 2);
    const auto final = railView(page, 2 * kRegionalStep, rail, kRegionalStep / 2);
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, first, std::nullopt, 1);
    backend->regional = true;
    c.m_hit = first.rect().center();
    c.dispatch(first);
    backend->current.relativeOffset = kRegionalStep;
    showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; });
    QCOMPARE(c.status(), QStringLiteral("failed"));
    QCOMPARE(c.m_columnCount, 0);
    QVERIFY(!snaptray::scrollcapture::regional::detectArticleColumn(first, next, final, first.rect().center(), kRegionalStep));
}

void tst_MainApplicationTrayMenu::regionalNarrowColumn()
{
    const SpotPage page;
    constexpr int rail = 20;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, railView(page, 0, rail), std::nullopt, 1);
    backend->regional = true;
    c.m_hit = c.m_previous.rect().center();
    for (int i = 1; i <= 2 && !c.canFinish(); ++i) {
        c.dispatch(railView(page, (i - 1) * kRegionalStep, rail));
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = i * kRegionalStep;
        const auto next = railView(page, i * kRegionalStep, rail);
        showSpotFrames(c, [&] {
            return c.m_columnCount ? next.copy(c.m_columnStart, 0, c.m_columnCount, next.height()) : next;
        }, [&] { return !c.m_sent; });
    }
    QVERIFY(c.canFinish());
    QCOMPARE(c.m_columnStart, rail);
    c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    const int w = SpotPage::kWidth - rail - 24;
    QCOMPARE(c.image().copy(24, 0, w, c.image().height()), page.doc.copy(rail + 24, 0, w, c.image().height()));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalColumnContinuation()
{
    const SpotPage page;
    constexpr int rail = 80;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, railView(page, 0, rail), std::nullopt, 1);
    backend->regional = true;
    c.m_hit = c.m_previous.rect().center();
    const auto view = [&](int pos) {
        const auto raw = railView(page, pos, rail);
        return c.m_columnCount ? raw.copy(c.m_columnStart, 0, c.m_columnCount, raw.height()) : raw;
    };
    for (int i = 1; i <= 3; ++i) {
        c.dispatch(view((i - 1) * kRegionalStep));
        QVERIFY(c.m_sent);
        backend->current.relativeOffset = i * kRegionalStep;
        backend->current.atBottom = i == 3;
        const auto next = view(i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QCOMPARE(c.pixels(), SpotPage::kHeight + 3 * kRegionalStep);
    c.dispatch(view(3 * kRegionalStep));
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.image().height(), SpotPage::kHeight + 3 * kRegionalStep);
    QVERIFY(!c.complete());
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalThumbnail()
{
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    // A conspicuous old thumbnail must not be used as the first regional prefix.
    c.m_thumb = QImage(100, 120, QImage::Format_ARGB32);
    c.m_thumb.fill(Qt::magenta);
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        backend->current.relativeOffset = i * kRegionalStep;
        auto next = fixedButtonView(page, i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QVERIFY(c.m_sequence.active());
    QVERIFY(!c.thumbnail().isNull());
    QVERIFY(c.thumbnail().pixelColor(5, 5) != QColor(Qt::magenta));
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalBudget_data()
{
    QTest::addColumn<int>("steps");
    QTest::addColumn<int>("room");
    QTest::newRow("one-step-left") << 3 << 1000;
    QTest::newRow("no-confirmation-row") << 10 << kTrim;
}

void tst_MainApplicationTrayMenu::regionalBudget()
{
    QFETCH(int, steps);
    QFETCH(int, room);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.m_attempt.cancel();
    c.m_attempt = c.m_session.start(steps, 1, false);
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        backend->current.relativeOffset = i * kRegionalStep;
        auto next = fixedButtonView(page, i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    QCOMPARE(c.m_sequence.covered(), kTrim);
    QCOMPARE(stepLimitReached(c.m_session.remaining(), true), steps == 3);
    QVERIFY(!stepLimitReached(c.m_session.remaining(), false));
    if (room == kTrim)
        c.m_rows = int(snaptray::scrollcapture::kDefaultMaxScrollContentPixels / SpotPage::kWidth) - room;
    c.dispatch(fixedButtonView(page, 2 * kRegionalStep));
    QCOMPARE(backend->sentCount, 2);
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QCOMPARE(c.image().height(), kFirstVerifiedHeight);
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalStopReason_data()
{
    QTest::addColumn<bool>("endpoint");
    QTest::newRow("finish") << false;
    QTest::newRow("bottom") << true;
}

void tst_MainApplicationTrayMenu::regionalStopReason()
{
    QFETCH(bool, endpoint);
    const SpotPage page;
    using SnapTray::WindowScrollCapture;
    WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    if (endpoint) {
        // Supply a full set of absolute UIA-style endpoint measurements.
        backend->current.relativeOffset.reset();
        backend->current.offset = 0;
        backend->current.fraction = 0;
        backend->current.atTop = true;
        backend->current.atBottom = false;
        backend->current.contentHeight = SpotPage::kHeight + 2 * kRegionalStep;
        backend->current.viewportRatio = SpotPage::kHeight / *backend->current.contentHeight;
        c.m_verified = c.m_start = backend->current;
    }
    for (int i = 1; i <= 2; ++i) {
        c.dispatch(fixedButtonView(page, (i - 1) * kRegionalStep));
        if (endpoint) {
            backend->current.offset = i * kRegionalStep;
            backend->current.fraction = i / 2.0;
            backend->current.atTop = false;
            backend->current.atBottom = i == 2;
        } else {
            backend->current.relativeOffset = i * kRegionalStep;
        }
        auto next = fixedButtonView(page, i * kRegionalStep);
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
    }
    c.m_sampleFrame = [&] { return fixedButtonView(page, 2 * kRegionalStep); };
    if (endpoint) c.dispatch(fixedButtonView(page, 2 * kRegionalStep));
    else c.finish();
    QTRY_COMPARE(c.status(), QStringLiteral("preview"));
    QVERIFY(!c.notice().contains(WindowScrollCapture::tr("Overlap mismatch. Check for fixed headers or moving content.")));
    QCOMPARE(c.coverage(), endpoint ? WindowScrollCapture::tr("Reached the bottom · partial capture")
                                    : WindowScrollCapture::tr("Stopped early"));
    QVERIFY(!c.complete());
    if (!endpoint)
        QCOMPARE(c.notice(), WindowScrollCapture::tr("Stopped early. The bottom edge is the last verified frame. %1")
                                 .arg(QString()).trimmed());
    auto* scope = c.m_view->rootObject()->findChild<QQuickItem*>("coverage");
    QVERIFY(scope);
    QCOMPARE(scope->property("text").toString(), c.coverage());
    auto* label = c.m_view->rootObject()->findChild<QQuickItem*>("notice");
    QVERIFY(label);
    QCOMPARE(label->property("text").toString(), c.notice());
    c.cancel();
}

void tst_MainApplicationTrayMenu::regionalCancelAndRestart_data()
{
    QTest::addColumn<bool>("regional");
    QTest::newRow("exact-worker") << false;
    QTest::newRow("regional-worker") << true;
}

void tst_MainApplicationTrayMenu::regionalCancelAndRestart()
{
    QFETCH(bool, regional);
    const SpotPage page;
    SnapTray::WindowScrollCapture c(nullptr);
    auto* backend = primeSpotCapture(c, fixedButtonView(page, 0), std::nullopt, 1);
    backend->regional = true;
    c.dispatch(fixedButtonView(page, 0));
    backend->current.relativeOffset = kRegionalStep;
    const auto next = fixedButtonView(page, kRegionalStep);
    if (regional) {
        QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
        QCOMPARE(c.m_witness.step, kRegionalStep);
        c.dispatch(next);
        backend->current.relativeOffset = 2 * kRegionalStep;
        c.acceptFrame(fixedButtonView(page, 2 * kRegionalStep));
    } else {
        c.acceptFrame(next);
        QTRY_VERIFY(!c.m_rejected.isNull());
        c.acceptFrame(next);
    }
    QVERIFY(c.m_busy);
    c.cancel();
    primeSpotCapture(c, page.view(0), std::nullopt, 1);
    QTRY_VERIFY(!c.findChild<QFutureWatcherBase*>());
    QVERIFY(!c.m_busy);
    QVERIFY(!c.m_witness.step);
    QCOMPARE(c.m_previous, page.view(0));
    QCOMPARE(c.pixels(), SpotPage::kHeight);
    c.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRegionalRecovery_data()
{
    QTest::addColumn<bool>("up");
    QTest::addColumn<bool>("cancel");
    QTest::addColumn<int>("covered");
    QTest::addColumn<int>("quantum");
    QTest::newRow("rolling") << false << false << 22 << 1;
    QTest::newRow("larger-than-normal-step") << false << false << 92 << 1;
    QTest::newRow("125-percent-quantum") << false << false << 92 << 5;
    QTest::newRow("short-confirmation") << true << false << 112 << 1;
    QTest::newRow("up") << true << false << 22 << 1;
    QTest::newRow("cancel-after-witness") << false << true << 22 << 1;
}

void tst_MainApplicationTrayMenu::scrollCaptureRegionalRecovery()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(bool, up);
    QFETCH(bool, cancel);
    QFETCH(int, covered);
    QFETCH(int, quantum);
    const SpotPage page;
    constexpr int initialStep = 60;
    const QRect button(365, SpotPage::kHeight - covered + quickProbe().paddingPx, 20, 20);
    auto frame = [&](int y) { return SpotPage::painted(page.view(y), button, 0); };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, frame(0), quickProbe(), 1);
    backend->regional = backend->changing = true;
    backend->quantum = quantum;
    controller.m_hit = frame(0).rect().center();
    controller.m_upward = up;
    int offset = 0;
    int donorEnd = 0;
    for (int i = 0; i < 4; ++i) {
        controller.dispatch(frame(offset));
        QVERIFY(controller.m_sent);
        const int increment = i < 2 ? initialStep : backend->lastLimit / quantum * quantum;
        QVERIFY(increment > 0 && backend->lastLimit >= increment);
        if (i == 2) {
            QVERIFY(backend->lastReveal >= covered);
            QVERIFY(increment >= backend->lastReveal);
        } else {
            QCOMPARE(backend->lastReveal, 0);
        }
        offset += increment;
        if (i == 2) donorEnd = offset;
        if (i == 3) QVERIFY(offset - 2 * initialStep < (SpotPage::kHeight - covered) / 2);
        backend->current.relativeOffset = (up ? -1 : 1) * offset;
        auto next = frame(offset);
        QVERIFY2(showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; }),
                 qPrintable(controller.message()));
        QCOMPARE(controller.status(), QStringLiteral("capturing"));
        if (!(i % 2)) {
            QCOMPARE(controller.m_witness.step, increment);
            if (cancel) {
                controller.cancel();
                QVERIFY(!controller.active());
                QVERIFY(controller.m_witness.frame.isNull());
                QVERIFY(!controller.m_sequence.active());
                return;
            }
        } else {
            QCOMPARE(controller.m_witness.step, 0);
            const int firstEnd = covered < initialStep ? initialStep : 2 * initialStep;
            const int delivered = (i == 1 ? firstEnd : donorEnd) - covered;
            QCOMPARE(controller.m_sequence.covered(), covered);
            QCOMPARE(controller.m_sequence.withheld(), offset - delivered);
            QCOMPARE(controller.pixels(), SpotPage::kHeight + delivered);
        }
    }
    QCOMPARE(backend->sentCount, 4);
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    const auto expected = page.doc.copy(0, 0, SpotPage::kWidth,
                                        SpotPage::kHeight + donorEnd - covered);
    QCOMPARE(controller.image(), up ? expected.flipped(Qt::Vertical) : expected);
    QVERIFY(!controller.complete());
    QVERIFY(!controller.notice().isEmpty());
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRegionalGuards()
{
    using SnapTray::WindowScrollCapture;
    constexpr int increment = 60;
    const SpotPage page;
    const QRect button(350, 460, 20, 20);
    auto first = SpotPage::painted(page.view(0), button, 0);
    auto next = SpotPage::painted(page.view(increment), button, 0);
    for (bool moved : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, first, std::nullopt, 1);
        backend->regional = true;
        controller.dispatch(first);
        backend->current.relativeOffset = increment;
        controller.acceptFrame(next);
        QTRY_VERIFY(!controller.m_rejected.isNull());
        controller.acceptFrame(next);
        QTRY_VERIFY(!controller.m_busy);
        QCOMPARE(controller.m_witness.step, increment);
        if (moved) backend->current.relativeOffset = increment + 1;
        else next.setPixel(10, 10, qRgb(1, 2, 3));
        controller.dispatch(next);
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QVERIFY(controller.image().isNull());
        if (!moved) next = SpotPage::painted(page.view(increment), button, 0);
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureRasterRetry()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    constexpr int step = 60;
    const QPoint sample(100, 230);
    const QPoint original = sample + QPoint(0, step);
    page.doc.setPixel(original, qRgb(120, 120, 120));
    page.doc.setPixel(original + QPoint(-1, 0), qRgb(96, 96, 96));
    page.doc.setPixel(original + QPoint(1, 0), qRgb(144, 144, 144));
    auto current = page.view(step);
    current.setPixel(sample, qRgb(121, 120, 120));
    auto changed = current;
    changed.setPixel(sample, qRgb(129, 120, 120));
    using snaptray::scrollcapture::regional::reconcileRaster;
    QVERIFY(reconcileRaster(page.view(0), changed, step).isNull());
    const QRect patch(96, 226, 10, 10);
    auto flat = SpotPage::painted(current, patch, 0);
    flat.setPixel(sample, SpotPage::colour(0).rgba() ^ 1);
    QVERIFY(reconcileRaster(SpotPage::painted(page.view(0), patch.translated(0, step), 0), flat, step).isNull());
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), std::nullopt, 1);
    backend->regional = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = step;
    controller.acceptFrame(current);
    QTRY_VERIFY(!controller.m_rejected.isNull());
    QCOMPARE(controller.pixels(), SpotPage::kHeight);
    controller.acceptFrame(current);
    QTRY_VERIFY(!controller.m_busy);
    QVERIFY(controller.m_rasterAdjusted);
    QCOMPARE(controller.m_rawPrevious, current);
    QCOMPARE(controller.m_previous, page.view(step));
    QVERIFY(controller.matchesLastFrame(current));
    QVERIFY(!controller.matchesLastFrame(page.view(step)));
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    QCOMPARE(controller.image(), page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + step));
    QVERIFY(!controller.complete());
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRegionalColumn()
{
    using SnapTray::WindowScrollCapture;
    constexpr int rail = 80;
    constexpr int gap = 24;
    constexpr int increment = 60;
    const SpotPage page;
    const auto sample = [&](int y) {
        auto frame = page.view(y);
        QPainter painter(&frame);
        painter.drawImage(0, 0, page.doc, 0, 0, rail, SpotPage::kHeight);
        painter.fillRect(rail, 0, gap, SpotPage::kHeight, Qt::white);
        painter.end();
        return frame;
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, sample(0), std::nullopt, 1);
    backend->regional = true;
    controller.m_hit = sample(0).rect().center();
    for (int i = 1; i <= 2; ++i) {
        controller.dispatch(sample((i - 1) * increment));
        QVERIFY(controller.m_sent);
        backend->current.relativeOffset = i * increment;
        const auto next = sample(i * increment);
        QVERIFY(showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; }));
        QCOMPARE(controller.status(), QStringLiteral("capturing"));
    }
    QCOMPARE(controller.m_columnStart, rail + gap / 2);
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    const int width = SpotPage::kWidth - rail - gap;
    const int rows = SpotPage::kHeight + 2 * increment;
    QCOMPARE(controller.image().copy(gap / 2, 0, width, rows), page.doc.copy(rail + gap, 0, width, rows));
    QVERIFY(!controller.complete());
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureProbesSpotFirstSeenAtJoin()
{
    using SnapTray::WindowScrollCapture;
    constexpr int rows = 780;
    const QRect dot(300, 300, 24, 24);
    SpotPage page(rows);
    page.dots = {dot};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0, 0), quickProbe(), 1);
    // The dot holds still before the step, so nothing is known about it.
    controller.dispatch(page.view(0, 0));
    QVERIFY(controller.m_sent);
    QCOMPARE(controller.m_spotCount, 0);
    backend->current.relativeOffset = SpotPage::kStep;
    const auto probing = [&] { return controller.m_probe.step.has_value(); };
    QVERIFY(showSpotFrames(controller, [&] { return page.view(SpotPage::kStep, 1); }, probing));
    QCOMPARE(controller.pixels(), SpotPage::kHeight);
    QCOMPARE(controller.m_stream->count(), 0);
    // It changes while the page rests: that is the evidence.
    const auto joined = [&] { return controller.pixels() == SpotPage::kHeight + SpotPage::kStep; };
    QVERIFY2(showSpotFrames(controller, [&] { return page.view(SpotPage::kStep, 0); }, joined),
             qPrintable(controller.message()));
    QVERIFY(!controller.m_probe.step);
    QCOMPARE(controller.m_spotCount, 1);
    const auto view = [&](int offset, int phase) { return page.view(offset, phase); };
    QVERIFY2(driveSpotCapture(controller, backend, view, rows, true, nullptr, SpotPage::kStep),
             qPrintable(controller.message()));
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32), SpotPage::painted(page.doc, dot, 0));
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsStaticDifferenceAfterProbe()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    // A block that is in the second frame only and never changes.
    const auto second = SpotPage::painted(page.view(SpotPage::kStep), QRect(200, 200, 20, 20), 0);
    QString messages[2];
    for (const bool allowed : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, page.view(0),
                                         allowed ? std::make_optional(quickProbe()) : std::nullopt, 1);
        controller.dispatch(page.view(0));
        QVERIFY(controller.m_sent);
        backend->current.relativeOffset = SpotPage::kStep;
        bool probed = false;
        bool rechecked = false;
        showSpotFrames(controller, [&] { return second; }, [&] {
            probed |= controller.m_probe.step.has_value();
            rechecked |= controller.message() == WindowScrollCapture::tr("Checking this step again…");
            return false;
        });
        QCOMPARE(probed, allowed);
        QVERIFY(rechecked);
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QCOMPARE(controller.m_spotCount, 0);
        messages[allowed] = controller.message();
    }
    // Without evidence the step ends exactly as it does without spots.
    QVERIFY(!messages[0].isEmpty());
    QCOMPARE(messages[1], messages[0]);
}

void tst_MainApplicationTrayMenu::scrollCaptureEndsProbeWhenPageMoves()
{
    using SnapTray::WindowScrollCapture;
    constexpr int kDrift = 10;
    SpotPage page;
    page.dots = {QRect(300, 300, 24, 24)};
    QString messages[2];
    for (const bool allowed : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, page.view(0, 0),
                                         allowed ? std::make_optional(quickProbe()) : std::nullopt, 1);
        controller.dispatch(page.view(0, 0));
        QVERIFY(controller.m_sent);
        backend->current.relativeOffset = SpotPage::kStep;
        bool drifted = false;
        showSpotFrames(controller, [&] {
            // The page moves on once the first settled frame was judged.
            if (controller.m_probe.step || !controller.m_rejected.isNull()) {
                drifted = true;
                backend->current.relativeOffset = SpotPage::kStep + kDrift;
            }
            return page.view(drifted ? SpotPage::kStep + kDrift : SpotPage::kStep, 1);
        }, [] { return false; });
        QVERIFY(drifted);
        QVERIFY(!controller.m_probe.step);
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QCOMPARE(controller.m_spotCount, 0);
        messages[allowed] = controller.message();
    }
    QVERIFY(!messages[0].isEmpty());
    QCOMPARE(messages[1], messages[0]);
}

void tst_MainApplicationTrayMenu::scrollCaptureProbesOncePerStep()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    const QRect pulsing(300, 300, 24, 24);
    const QRect still(100, 250, 24, 24);
    const auto shown = [&](int offset, int pulse, int other) {
        return SpotPage::painted(SpotPage::painted(page.view(offset), pulsing.translated(0, -offset), pulse),
                                 still.translated(0, -offset), other);
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, shown(0, 0, 0), quickProbe(), 1);
    controller.dispatch(shown(0, 0, 0));
    QVERIFY(controller.m_sent);
    backend->current.relativeOffset = SpotPage::kStep;
    int probes = 0;
    bool wasProbing = false;
    int polls = 0;
    showSpotFrames(controller, [&] {
        const bool probing = controller.m_probe.step.has_value();
        probes += probing && !wasProbing;
        wasProbing = probing;
        // Two differences, and only one of them ever changes at rest.
        return shown(SpotPage::kStep, probing ? ++polls % 2 : 1, 1);
    }, [] { return false; });
    QCOMPARE(probes, 1);
    // The ending of a step that fails without spots, as the test above compares.
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QCOMPARE(controller.message(), WindowScrollCapture::tr("Scrolling stopped. Cannot verify the scroll distance."));
    QCOMPARE(controller.m_spotCount, 0);
}

void tst_MainApplicationTrayMenu::scrollCaptureJoinsSparsePageThatMoved()
{
    using SnapTray::WindowScrollCapture;
    // A blank page with one icon: after a step the frames differ only in
    // two small areas, like a page at rest whose spots changed.
    const auto shown = [](int offset) {
        QImage frame(SpotPage::kWidth, SpotPage::kHeight, QImage::Format_ARGB32);
        frame.fill(Qt::white);
        return SpotPage::painted(frame, QRect(300, 300 - offset, 24, 24), 0);
    };
    QString messages[2];
    for (const bool allowed : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, shown(0),
                                         allowed ? std::make_optional(quickProbe()) : std::nullopt, 1);
        controller.dispatch(shown(0));
        QVERIFY(controller.m_sent);
        backend->current.relativeOffset = SpotPage::kStep;
        showSpotFrames(controller, [&] { return shown(SpotPage::kStep); }, [] { return false; });
        QCOMPARE(controller.m_spotCount, 0);
        messages[allowed] = controller.message();
    }
    QVERIFY(!messages[0].isEmpty());
    QCOMPARE(messages[1], messages[0]);
}

void tst_MainApplicationTrayMenu::scrollCaptureSparsePositionLag_data()
{
    QTest::addColumn<bool>("edit");
    QTest::newRow("unchanged-icon") << false;
    QTest::newRow("one-pixel-edit") << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureSparsePositionLag()
{
    QFETCH(bool, edit);
    constexpr int step = SpotPage::kStep;
    constexpr int correctionMs = 500;
    SpotPage page;
    const QRect icon(100, 300, 24, 24);
    const auto detail = page.doc.copy(icon);
    page.doc.fill(Qt::white);
    QPainter(&page.doc).drawImage(icon.topLeft(), detail);
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    controller.dispatch(page.view(0));
    auto next = page.view(step);
    if (edit) next.setPixelColor(icon.topLeft() - QPoint(0, step), Qt::black);
    showSpotFrames(controller, [&] {
        if (controller.m_inputClock.elapsed() >= correctionMs) backend->current.relativeOffset = step;
        return next;
    }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.m_spotCount, 0);
    if (edit) {
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QVERIFY(controller.image().isNull());
    } else {
        QCOMPARE(controller.pixels(), SpotPage::kHeight + step);
        QCOMPARE(controller.m_previous, next);
    }
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureSettledDotsBlinkOff()
{
    SpotPage page;
    QPainter(&page.doc).fillRect(180, 0, 40, page.doc.height(), Qt::white);
    const QRect a(190, 215, 20, 20), b(190, 345, 20, 20);
    constexpr int step = SpotPage::kStep;
    page.dots = {a, b};
    const auto first = page.view(0);
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, first, quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(first);
    backend->current.relativeOffset = step;
    controller.m_candidateSpots = {a.translated(0, -step), b.translated(0, -step)};
    controller.acceptFrame(page.doc.copy(0, step, SpotPage::kWidth, SpotPage::kHeight));
    QTRY_VERIFY(!controller.m_busy);
    QCOMPARE(controller.pixels(), SpotPage::kHeight + step);
    QCOMPARE(controller.m_spotCount, 2);
    QCOMPARE(controller.m_previous, page.view(step));
    controller.cancel();
}

// A dot that already pulses does not vouch for a fade that starts later.
void tst_MainApplicationTrayMenu::scrollCaptureWaitsOutTransitionBesidePulsingSpot_data()
{
    QTest::addColumn<QRect>("button");
    QTest::newRow("separate") << QRect(60, 200, 36, 36);
    QTest::newRow("within-merge-gap") << QRect(344, 40, 36, 36);
}

void tst_MainApplicationTrayMenu::scrollCaptureWaitsOutTransitionBesidePulsingSpot()
{
    using SnapTray::WindowScrollCapture;
    constexpr int kFadeStartMs = 500;
    constexpr int kFadeEndMs = 800;
    SpotPage page;
    page.dots = {QRect(300, 40, 36, 36)};
    QFETCH(QRect, button);
    QElapsedTimer shown;
    const auto view = [&](int poll) {
        auto frame = page.view(0, poll);
        QPainter painter(&frame);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        const int shade = 10 + 200 * qBound(0, int(shown.elapsed()) - kFadeStartMs, kFadeEndMs - kFadeStartMs)
            / (kFadeEndMs - kFadeStartMs);
        painter.fillRect(button, QColor(shade, shade, shade));
        return frame;
    };
    WindowScrollCapture controller(nullptr);
    primeSpotCapture(controller, {}, snaptray::scrollcapture::SpotLimits{}, 2);
    controller.setPhase(WindowScrollCapture::Arming);
    controller.m_unsettled.start();
    shown.start();
    for (int poll = 0; controller.m_phase == WindowScrollCapture::Arming && shown.elapsed() < 5000; ++poll) {
        controller.observe(view(poll));
        QTest::qWait(20);
    }
    QCOMPARE(controller.status(), QStringLiteral("capturing"));
    QVERIFY(shown.elapsed() > kFadeEndMs);
    QCOMPARE(controller.m_spots, QVector<QRect>{QRect(298, 38, 40, 40)});
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

namespace {
// Two dots of a SpotPage in separate states.
QImage twoDots(const SpotPage& page, int offset, const QRect& a, int phaseA, const QRect& b, int phaseB)
{
    return SpotPage::painted(SpotPage::painted(page.view(offset), a.translated(0, -offset), phaseA),
                             b.translated(0, -offset), phaseB);
}
} // namespace

// A frame is not joined with an animated area in it that the notice would
// not count.
void tst_MainApplicationTrayMenu::scrollCaptureRejectsRepairBeyondSpotLimit()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    const QRect first(100, 250, 24, 24);
    const QRect second(300, 300, 24, 24);
    auto limits = quickProbe();
    limits.maxSpots = 1;
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, twoDots(page, 0, first, 0, second, 0), limits, 1);
    controller.dispatch(twoDots(page, 0, first, 1, second, 0));
    QVERIFY(controller.m_sent);
    QCOMPARE(controller.m_spotCount, 1);
    backend->current.relativeOffset = SpotPage::kStep;
    int polls = 0;
    // The first dot rests and the second one pulses between two states the
    // previous frame did not show: one area too many, and it needs repair.
    showSpotFrames(controller, [&] {
        auto frame = twoDots(page, SpotPage::kStep, first, 0, second, 0);
        QPainter painter(&frame);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(second.translated(0, -SpotPage::kStep), ++polls % 2 ? QColor(0, 200, 0) : QColor(200, 200, 0));
        return frame;
    }, [] { return false; });
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QCOMPARE(controller.message(), WindowScrollCapture::tr("Overlap mismatch. Check for fixed headers or moving content."));
}

// An area learned before the step may change while another is probed.
void tst_MainApplicationTrayMenu::scrollCaptureProbeIgnoresCarriedSpot()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    const QRect carried(100, 250, 24, 24);
    const QRect fresh(300, 300, 24, 24);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, twoDots(page, 0, carried, 0, fresh, 0), quickProbe(), 1);
    controller.dispatch(twoDots(page, 0, carried, 1, fresh, 0));
    QVERIFY(controller.m_sent);
    QCOMPARE(controller.m_spotCount, 1);
    backend->current.relativeOffset = SpotPage::kStep;
    int polls = 0;
    bool probed = false;
    const auto joined = [&] { return controller.pixels() == SpotPage::kHeight + SpotPage::kStep; };
    // Both rest while the frame settles. During the probe both change.
    QVERIFY2(showSpotFrames(controller, [&] {
        const bool probing = controller.m_probe.step.has_value();
        probed |= probing;
        const int phase = probing ? ++polls % 2 : 1;
        return twoDots(page, SpotPage::kStep, carried, phase, fresh, phase);
    }, joined), qPrintable(controller.message()));
    QVERIFY(probed);
    QCOMPARE(controller.m_spotCount, 2);
    controller.cancel();
}

// What a probe has shown holds for the second check of the same step.
void tst_MainApplicationTrayMenu::scrollCaptureKeepsProbeEvidenceForRecheck()
{
    using SnapTray::WindowScrollCapture;
    constexpr int kOff = 30;
    SpotPage page;
    page.dots = {QRect(300, 300, 24, 24)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0, 0), quickProbe(), 1);
    controller.dispatch(page.view(0, 0));
    QVERIFY(controller.m_sent);
    // The first report of the position is off, so the first check fails
    // after the probe has done its work.
    backend->current.relativeOffset = SpotPage::kStep + kOff;
    int polls = 0;
    int probes = 0;
    bool wasProbing = false;
    const auto joined = [&] { return controller.pixels() == SpotPage::kHeight + SpotPage::kStep; };
    QVERIFY2(showSpotFrames(controller, [&] {
        const bool probing = controller.m_probe.step.has_value();
        probes += probing && !wasProbing;
        wasProbing = probing;
        if (!controller.m_rejected.isNull()) backend->current.relativeOffset = SpotPage::kStep;
        // The dot changes during the probe only.
        return page.view(SpotPage::kStep, probing ? ++polls % 2 : 1);
    }, joined), qPrintable(controller.message()));
    QCOMPARE(probes, 1);
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsStaleProbe()
{
    using SnapTray::WindowScrollCapture;
    constexpr int moved = 160;
    SpotPage page;
    const QRect dot(100, 200, 20, 20);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto first = page.view(SpotPage::kStep);
    QVERIFY(showSpotFrames(controller, [&] { return first; }, [&] { return !controller.m_sent; }));
    controller.dispatch(first);
    backend->current.relativeOffset = SpotPage::kStep + moved;
    const auto second = SpotPage::painted(page.view(2 * SpotPage::kStep), dot, 1);
    QVERIFY(showSpotFrames(controller, [&] { return second; }, [&] { return controller.m_probe.step.has_value(); }));
    controller.probe(SpotPage::painted(second, dot, 0));
    QTRY_VERIFY(!controller.m_rejected.isNull());
    QVERIFY(!controller.m_probeSpots.isEmpty());
    const auto retry = SpotPage::painted(page.view(SpotPage::kStep + moved), dot, 1);
    showSpotFrames(controller, [&] { return retry; }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.pixels(), SpotPage::kHeight + SpotPage::kStep);
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsLateProbe()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    page.dots = {QRect(100, 300, 20, 20)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto frame = page.view(SpotPage::kStep, 1);
    QVERIFY(showSpotFrames(controller, [&] { return frame; }, [&] { return controller.m_probe.step.has_value(); }));
    QTest::qWait(kTestProbeMs);
    controller.probe(page.view(SpotPage::kStep, 0));
    QVERIFY(controller.m_probeSpots.isEmpty());
    QTRY_VERIFY(!controller.m_rejected.isNull());
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureCancelDuringProbe()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    page.dots = {QRect(100, 300, 20, 20)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto frame = page.view(SpotPage::kStep, 1);
    QVERIFY(showSpotFrames(controller, [&] { return frame; }, [&] { return controller.m_probe.step.has_value(); }));
    controller.cancel();
    primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    controller.probe(frame);
    QTest::qWait(kTestProbeMs);
    QCOMPARE(controller.status(), QStringLiteral("capturing"));
    QCOMPARE(controller.pixels(), SpotPage::kHeight);
    QVERIFY(!controller.m_probe.step && !controller.m_busy && controller.m_probeSpots.isEmpty());
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRepairsBeforeLooseBands()
{
    using SnapTray::WindowScrollCapture;
    constexpr int shift = 120;
    SpotPage page;
    page.dots = {QRect(100, 320, 24, 24)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0, 1));
    backend->current.relativeOffset = shift;
    const auto frame = page.view(shift, 1);
    QVERIFY(showSpotFrames(controller, [&] { return frame; }, [&] { return !controller.m_sent; }));
    QCOMPARE(controller.m_bands.end(), 0);
    QCOMPARE(controller.m_previous, page.view(shift, 0));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsUnprovenChange_data()
{
    QTest::addColumn<QRect>("change");
    QTest::newRow("adjacent") << QRect(204, 130, 8, 12);
    QTest::newRow("old-position") << QRect(180, 230, 20, 20);
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsUnprovenChange()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(QRect, change);
    SpotPage page;
    page.dots = {QRect(180, 230, 20, 20)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0, 1));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto frame = SpotPage::painted(page.view(SpotPage::kStep, 1), change, 1);
    QVERIFY(showSpotFrames(controller, [&] { return frame; }, [&] { return controller.m_probe.step.has_value(); }));
    QCOMPARE(controller.m_probe.rects.size(), 1);
    QVERIFY(controller.m_probe.rects.first().contains(change));
    // The known dot keeps changing. The unrelated change never does.
    const auto pulse = SpotPage::painted(page.view(SpotPage::kStep, 0), change, 1);
    showSpotFrames(controller, [&] { return controller.m_probe.step ? pulse : frame; },
                   [&] { return !controller.m_sent; });
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureStopsAtFloatingButton_data()
{
    QTest::addColumn<QColor>("colour");
    QTest::addColumn<bool>("blink");
    QTest::newRow("captured-phase") << SpotPage::colour(0) << false;
    QTest::newRow("pre-scroll-phase") << SpotPage::colour(1) << false;
    QTest::newRow("third-colour") << QColor(Qt::green) << false;
    QTest::newRow("off-then-green") << QColor(Qt::green) << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureStopsAtFloatingButton()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(QColor, colour);
    QFETCH(bool, blink);
    SpotPage page;
    const QRect button(100, 430, 20, 20);
    if (blink) QPainter(&page.doc).fillRect(90, 0, 40, page.doc.height(), Qt::white);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto first = SpotPage::painted(page.view(SpotPage::kStep), button, 0);
    QVERIFY(showSpotFrames(controller, [&] { return first; }, [&] { return !controller.m_sent; }));
    controller.dispatch(blink ? page.view(SpotPage::kStep) : SpotPage::painted(first, button, 1));
    backend->current.relativeOffset = 2 * SpotPage::kStep;
    auto next = page.view(2 * SpotPage::kStep);
    QPainter(&next).fillRect(button, colour);
    showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.pixels(), SpotPage::kHeight + SpotPage::kStep);
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32),
             SpotPage::painted(page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + SpotPage::kStep),
                               button.translated(0, SpotPage::kStep), 0));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureKeepsSettledAndProbedSpots_data()
{
    QTest::addColumn<bool>("probe");
    QTest::newRow("settled-and-probed") << true;
    QTest::newRow("settled-only") << false;
}

void tst_MainApplicationTrayMenu::scrollCaptureKeepsSettledAndProbedSpots()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(bool, probe);
    const SpotPage page;
    const QRect a(100, 200, 20, 20), b = probe ? QRect(200, 250, 20, 20) : QRect();
    WindowScrollCapture controller(nullptr);
    const auto first = twoDots(page, 0, a, 0, b, 0);
    auto* backend = primeSpotCapture(controller, first, snaptray::scrollcapture::SpotLimits{}, 1);
    controller.dispatch(first);
    constexpr int step = SpotPage::kStep;
    backend->current.relativeOffset = step + 30;
    const auto settled = twoDots(page, step, a, 1, b, 1);
    // A was confirmed during settling and pauses. Only B changes in the probe.
    controller.m_candidateSpots = {a.translated(0, -step)};
    controller.acceptFrame(settled);
    if (probe) {
        QTRY_VERIFY(controller.m_probe.step.has_value());
        QCOMPARE(controller.m_probe.rects.size(), 1);
        controller.probe(twoDots(page, step, a, 1, b, 0));
    }
    QTRY_VERIFY(!controller.m_rejected.isNull());
    backend->current.relativeOffset = step;
    QVERIFY(showSpotFrames(controller, [&] { return settled; }, [&] {
        return !controller.m_sent || controller.m_probe.step.has_value();
    }));
    QVERIFY(!controller.m_probe.step);
    QCOMPARE(controller.pixels(), SpotPage::kHeight + step);
    QCOMPARE(controller.m_spotCount, probe ? 2 : 1);
    QCOMPARE(controller.m_previous, twoDots(page, step, a, 0, b, 0));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRequiresSeparatePulses()
{
    SpotPage page;
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto changed = SpotPage::painted(page.view(SpotPage::kStep), QRect(120, 130, 8, 12), 1);
    showSpotFrames(controller, [&] {
        return SpotPage::painted(changed, QRect(100, 130, 16, 16), controller.m_probe.step ? 0 : 1);
    }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureSideEvidence_data()
{
    QTest::addColumn<bool>("local");
    QTest::addColumn<bool>("ragged");
    QTest::addColumn<bool>("spots");
    QTest::addColumn<bool>("twoLines");
    QTest::newRow("short-local") << true << false << true << false;
    QTest::newRow("sparse") << false << false << false << false;
    QTest::newRow("sparse-spots") << false << false << true << false;
    QTest::newRow("ragged") << false << true << false << false;
    QTest::newRow("ragged-spots") << false << true << true << false;
    QTest::newRow("two-lines") << false << false << false << true;
    QTest::newRow("two-lines-spots") << false << false << true << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureSideEvidence()
{
    QFETCH(bool, local);
    QFETCH(bool, ragged);
    QFETCH(bool, spots);
    QFETCH(bool, twoLines);
    const SpotPage page;
    const int height = local ? 160 : SpotPage::kHeight;
    const int step = local ? 40 : SpotPage::kStep;
    constexpr int width = 640;
    constexpr int side = 24;
    const auto doc = page.doc.scaled(width, page.doc.height());
    const auto view = [&](int offset) {
        auto frame = doc.copy(0, offset, width, height);
        QPainter painter(&frame);
        if (local) {
            if (offset) painter.fillRect(5, 45, 20, 40, Qt::black);
        } else {
            painter.fillRect(0, 0, side, height, Qt::white);
            for (int y = twoLines ? 169 : 10; y < (twoLines ? 250 : height); y += 80)
                painter.fillRect(0, y, ragged && y != 170 ? 12 : side, 5, Qt::black);
        }
        painter.end();
        return frame;
    };
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0), spots ? std::make_optional(quickProbe()) : std::nullopt, 1);
    backend->changing = true;
    controller.dispatch(view(0));
    backend->current.relativeOffset = step;
    showSpotFrames(controller, [&] { return view(step); }, [&] { return controller.m_columnCount || !controller.m_sent; });
    QCOMPARE(controller.m_columnStart, local ? 0 : side);
    if (local) {
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QVERIFY(controller.image().isNull());
        controller.cancel();
        return;
    }
    const auto body = view(step).copy(side, 0, width - side, height);
    QVERIFY(showSpotFrames(controller, [&] { return body; }, [&] { return !controller.m_sent; }));
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32), doc.copy(side, 0, width - side, height + step));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureKeepsEditBesideSparseSidebar_data()
{
    QTest::addColumn<int>("row");
    QTest::newRow("same-section") << 200;
    QTest::newRow("last-section") << 300;
}

void tst_MainApplicationTrayMenu::scrollCaptureKeepsEditBesideSparseSidebar()
{
    QFETCH(int, row);
    constexpr int side = 24;
    constexpr int step = SpotPage::kStep;
    const SpotPage page;
    const auto doc = page.doc.scaled(640, page.doc.height());
    const auto view = [&](int offset) {
        auto frame = doc.copy(0, offset, doc.width(), SpotPage::kHeight);
        QPainter painter(&frame);
        painter.fillRect(0, 0, side, frame.height(), Qt::white);
        for (int y : {169, 249}) painter.fillRect(0, y, side, 5, Qt::black);
        if (offset) painter.fillRect(side, row, 12, 12, Qt::black);
        painter.end();
        return frame;
    };
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(view(0));
    backend->current.relativeOffset = step;
    const auto frame = view(step);
    QVERIFY(showSpotFrames(controller, [&] { return frame; }, [&] { return controller.m_columnCount; }));
    QCOMPARE(controller.m_columnStart, side);
    const auto body = frame.copy(side, 0, frame.width() - side, frame.height());
    showSpotFrames(controller, [&] { return body; }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureLateTopButton_data()
{
    QTest::addColumn<int>("steps");
    QTest::addColumn<bool>("blink");
    QTest::newRow("first") << 1 << false;
    QTest::newRow("later") << 2 << false;
    QTest::newRow("blink-on-retry") << 1 << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureLateTopButton()
{
    QFETCH(int, steps);
    QFETCH(bool, blink);
    const SpotPage page;
    const QRect dot(240, 240, 20, 20);
    constexpr int height = 600;
    constexpr int step = SpotPage::kStep;
    QImage baseline;
    for (bool enabled : {false, true}) {
        SnapTray::WindowScrollCapture controller(nullptr);
        auto frame = page.doc.copy(0, 0, SpotPage::kWidth, height);
        if (blink) frame = SpotPage::painted(frame, dot, 0);
        auto* backend = primeSpotCapture(controller, frame,
            enabled ? std::make_optional(snaptray::scrollcapture::SpotLimits{}) : std::nullopt, 1);
        backend->changing = true;
        for (int i = 1; i <= steps; ++i) {
            controller.dispatch(blink && enabled ? SpotPage::painted(frame, dot, 1) : frame);
            backend->current.relativeOffset = i * step;
            frame = page.doc.copy(0, i * step, SpotPage::kWidth, height);
            const auto moved = dot.translated(0, -i * step);
            if (blink) frame = SpotPage::painted(frame, moved, 0);
            if (i == steps) frame = SpotPage::painted(frame, QRect(80, 10, 20, 20), 0);
            showSpotFrames(controller, [&] {
                return blink && enabled && !controller.m_rejected.isNull()
                    ? SpotPage::painted(frame, moved, 1) : frame;
            }, [&] { return !controller.m_sent; });
            QCOMPARE(controller.pixels(), height + i * step);
        }
        controller.finish();
        QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
        if (!enabled) baseline = controller.image();
        QCOMPARE(controller.image(), baseline);
        QCOMPARE(controller.m_spotCount, blink && enabled ? 1 : 0);
        controller.cancel();
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureProbesTopPulse()
{
    SpotPage page;
    page.dots = {QRect(80, SpotPage::kStep + 10, 20, 20)};
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    QVERIFY(showSpotFrames(controller, [&] {
        return page.view(SpotPage::kStep, controller.m_probe.step ? 0 : 1);
    }, [&] { return !controller.m_sent; }));
    QCOMPARE(controller.m_spotCount, 1);
    QCOMPARE(controller.m_bands.start(), 0);
    QCOMPARE(controller.m_previous, page.view(SpotPage::kStep));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureDelayedPosition_data()
{
    QTest::addColumn<bool>("newDot");
    QTest::addColumn<bool>("carried");
    QTest::newRow("probe-on-recheck") << true << false;
    QTest::newRow("blink-before-correction") << false << false;
    QTest::newRow("carried-blink") << false << true;
}

void tst_MainApplicationTrayMenu::scrollCaptureDelayedPosition()
{
    QFETCH(bool, newDot);
    QFETCH(bool, carried);
    const SpotPage page;
    constexpr int step = SpotPage::kStep;
    const QRect a(100, 200, 20, 20), b(200, 250, 20, 20);
    const auto first = twoDots(page, 0, a, 0, b, 0);
    SnapTray::WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, first, snaptray::scrollcapture::SpotLimits{}, 1);
    controller.dispatch(first);
    backend->current.relativeOffset = step + 30;
    if (carried) {
        controller.m_spots = {a};
        controller.m_spotCount = 1;
    } else {
        controller.m_candidateSpots = {a.translated(0, -step)};
    }
    controller.acceptFrame(twoDots(page, step, a, 1, b, 0));
    QTRY_VERIFY(!controller.m_rejected.isNull());
    int probes = 0;
    bool probing = false;
    constexpr int correctionMs = 500;
    showSpotFrames(controller, [&] {
        if (newDot || controller.m_unsettled.elapsed() >= correctionMs) backend->current.relativeOffset = step;
        if (!probing && controller.m_probe.step) ++probes;
        probing = controller.m_probe.step.has_value();
        return twoDots(page, step, a, newDot && !probing, b, newDot && !probing);
    }, [&] { return !controller.m_sent; });
    QCOMPARE(probes, newDot ? 1 : 0);
    QCOMPARE(controller.pixels(), SpotPage::kHeight + step);
    QCOMPARE(controller.m_spotCount, newDot ? 2 : 1);
    QCOMPARE(controller.m_previous, twoDots(page, step, a, 0, b, 0));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsPaddingPulse_data()
{
    QTest::addColumn<int>("pulseX");
    QTest::addColumn<int>("row");
    QTest::addColumn<int>("left");
    QTest::newRow("padding-intersection") << 203 << 130 << 180;
    QTest::newRow("inside-padding") << 200 << 130 << 180;
    QTest::newRow("blank-source-is-not-a-footer") << 203 << 330 << 180;
    QTest::newRow("edge-is-not-a-sidebar") << 23 << 130 << 0;
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsPaddingPulse()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(int, pulseX);
    QFETCH(int, row);
    QFETCH(int, left);
    SpotPage page;
    const int source = row + SpotPage::kStep;
    if (source >= SpotPage::kHeight - SpotPage::kStep)
        QPainter(&page.doc).fillRect(0, source, SpotPage::kWidth, SpotPage::kStep + 20, Qt::white);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto frame = SpotPage::painted(page.view(SpotPage::kStep), QRect(left, row, 20, 20), 1);
    auto pulse = frame;
    pulse.setPixel(pulseX, row, qRgb(0, 255, 0));
    showSpotFrames(controller, [&] { return controller.m_probe.step ? pulse : frame; },
                   [&] { return !controller.m_sent || controller.m_columnCount; });
    QCOMPARE(controller.m_columnCount, 0);
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureBlinksIntoNewBackground()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    const QRect dot(100, 430, 20, 20);
    QPainter(&page.doc).fillRect(90, 0, 40, page.doc.height(), Qt::white);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, SpotPage::painted(page.view(0), dot, 0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto next = page.view(SpotPage::kStep);
    QVERIFY(showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; }));
    QCOMPARE(controller.pixels(), SpotPage::kHeight + SpotPage::kStep);
    QCOMPARE(controller.m_previous, SpotPage::painted(next, dot.translated(0, -SpotPage::kStep), 0));
    QCOMPARE(controller.m_spotCount, 1);
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureStaticBands_data()
{
    QTest::addColumn<bool>("header");
    QTest::addColumn<bool>("late");
    QTest::addColumn<int>("x");
    QTest::addColumn<bool>("sparse");
    QTest::newRow("button") << false << false << 100 << false;
    QTest::newRow("button-wide-background") << false << false << 100 << true;
    QTest::newRow("left-edge") << false << false << 0 << false;
    QTest::newRow("right-edge") << false << false << (SpotPage::kWidth - 20) << false;
    QTest::newRow("late-button") << false << true << 100 << false;
    QTest::newRow("late-button-over-text") << false << true << 100 << true;
    QTest::newRow("header-new-text") << true << false << 100 << false;
}

void tst_MainApplicationTrayMenu::scrollCaptureStaticBands()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(bool, header);
    QFETCH(bool, late);
    QFETCH(int, x);
    QFETCH(bool, sparse);
    constexpr int step = SpotPage::kStep;
    constexpr int bar = 40;
    const QRect patch(x, 430, 20, 20);
    SpotPage page;
    if (sparse && !late) {
        QPainter(&page.doc).fillRect(60, 430, 120, 120, Qt::white);
    } else if (sparse) {
        QPainter painter(&page.doc);
        painter.fillRect(patch, Qt::white);
        painter.fillRect(patch.translated(0, step), Qt::white);
        painter.fillRect(patch.adjusted(8, 0, -8, 0).translated(0, step), Qt::black);
    }
    if (header) {
        QPainter painter(&page.doc);
        painter.fillRect(0, patch.y(), SpotPage::kWidth, step + patch.height(), Qt::white);
        painter.fillRect(patch.translated(0, step), Qt::black);
    }
    const auto view = [&](int offset) {
        auto frame = page.view(offset);
        if (header) QPainter(&frame).fillRect(0, 0, frame.width(), bar, Qt::gray);
        else if (!late || offset) QPainter(&frame).fillRect(patch, Qt::blue);
        return frame;
    };
    QImage baseline;
    for (bool enabled : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, view(0),
            enabled ? std::make_optional(snaptray::scrollcapture::SpotLimits{}) : std::nullopt, 1);
        backend->changing = true;
        for (int offset = 0; offset <= (late ? step : 0); offset += step) {
            controller.dispatch(view(offset));
            backend->current.relativeOffset = offset + step;
            const auto frame = view(offset + step);
            showSpotFrames(controller, [&] { return frame; }, [&] {
                return !controller.m_sent || controller.m_columnCount;
            });
            QCOMPARE(controller.m_columnCount, 0);
            QCOMPARE(controller.pixels(), SpotPage::kHeight + offset + step);
        }
        QCOMPARE(controller.m_bands.leading, header ? bar : 0);
        QCOMPARE(controller.m_bands.trailing, header ? 0 : SpotPage::kHeight - patch.y());
        controller.finish();
        QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
        QCOMPARE(controller.m_spotCount, 0);
        if (!enabled) baseline = controller.image();
        else QCOMPARE(controller.image(), baseline);
        if (!header && !late)
            QCOMPARE(controller.image().pixelColor(patch.topLeft()), page.doc.pixelColor(patch.topLeft()));
        QCOMPARE(controller.image().pixelColor(patch.topLeft() + QPoint(0, late ? 2 * step : step)),
                 QColor(header ? Qt::black : Qt::blue));
        controller.cancel();
    }
}

void tst_MainApplicationTrayMenu::scrollCaptureFooterWithUnrelatedSpot_data()
{
    QTest::addColumn<int>("row");
    QTest::addColumn<int>("phase");
    QTest::newRow("departed") << 40 << 0;
    QTest::newRow("still-visible") << 240 << 0;
    QTest::newRow("needs-repair") << 240 << 1;
}

void tst_MainApplicationTrayMenu::scrollCaptureFooterWithUnrelatedSpot()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(int, row);
    QFETCH(int, phase);
    constexpr int step = SpotPage::kStep;
    const QRect button(100, 430, 20, 20);
    const QRect dot(240, row, 20, 20);
    SpotPage page;
    page.dots = {dot};
    const auto view = [&](int offset, int phase) {
        return SpotPage::painted(page.view(offset, phase), button, 1);
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0, 0), quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(view(0, 1));
    QCOMPARE(controller.m_spotCount, 1);
    backend->current.relativeOffset = step;
    const auto next = view(step, phase);
    showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; });
    QCOMPARE(controller.pixels(), SpotPage::kHeight + step);
    QCOMPARE(controller.m_bands.trailing, SpotPage::kHeight - button.y());
    QVERIFY(!controller.m_probed);
    QCOMPARE(controller.m_spots.size(), row < step ? 0 : 1);
    controller.finish();
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    auto expected = page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + step);
    expected = SpotPage::painted(expected, dot, 0);
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32),
             SpotPage::painted(expected, button.translated(0, step), 1));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsMovedSpotBeforeCounting()
{
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    controller.dispatch(page.view(0));
    backend->current.relativeOffset = SpotPage::kStep;
    const auto next = page.view(SpotPage::kStep);
    QVERIFY(showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; }));
    backend->current.relativeOffset = 2 * SpotPage::kStep;
    controller.dispatch(SpotPage::painted(next, QRect(180, 130, 20, 20), 1));
    QTRY_COMPARE(controller.status(), QStringLiteral("preview"));
    QCOMPARE(controller.m_spotCount, 0);
    QVERIFY(!controller.notice().contains(QStringLiteral("animated")));
    QCOMPARE(controller.image().convertToFormat(QImage::Format_ARGB32),
             page.doc.copy(0, 0, SpotPage::kWidth, SpotPage::kHeight + SpotPage::kStep));
    controller.cancel();
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsFloatingButtonInsideOverlap()
{
    using SnapTray::WindowScrollCapture;
    const SpotPage page;
    const QRect button(100, 200, 20, 20);
    const auto first = SpotPage::painted(page.view(0), button, 0);
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, first, quickProbe(), 1);
    backend->changing = true;
    controller.dispatch(SpotPage::painted(first, button, 1));
    QVERIFY(controller.m_sent);
    backend->current.relativeOffset = SpotPage::kStep;
    const auto next = page.view(SpotPage::kStep);
    const auto settled = SpotPage::painted(next, button, 1);
    const auto pulse = SpotPage::painted(next, button, 0);
    // Probing the stationary button must not authorize a second repair
    // one step higher, where there is only page content.
    showSpotFrames(controller, [&] { return controller.m_probe.step ? pulse : settled; },
                   [&] { return !controller.m_sent; });
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
}

void tst_MainApplicationTrayMenu::scrollCaptureRejectsMotionWithoutPosition()
{
    using SnapTray::WindowScrollCapture;
    SpotPage page;
    page.doc.fill(Qt::white);
    page.dots = {QRect(300, 300, 24, 24)};
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, page.view(0), quickProbe(), 1);
    backend->current = {};
    controller.m_verified = controller.m_start = backend->current;
    controller.dispatch(page.view(SpotPage::kStep));
    QVERIFY(!controller.m_sent);
    QCOMPARE(controller.m_spotCount, 0);
    QCOMPARE(controller.status(), QStringLiteral("failed"));
}

void tst_MainApplicationTrayMenu::scrollCapturePreservesBodyWithKnownSpot_data()
{
    QTest::addColumn<bool>("corners");
    QTest::newRow("new-icon") << false;
    QTest::newRow("rounded-corners") << true;
}

void tst_MainApplicationTrayMenu::scrollCapturePreservesBodyWithKnownSpot()
{
    using SnapTray::WindowScrollCapture;
    QFETCH(bool, corners);
    constexpr int step = SpotPage::kStep;
    constexpr int radius = 10;
    SpotPage page;
    page.dots = {QRect(100, 300, 20, 20)};
    if (!corners) {
        QPainter painter(&page.doc);
        painter.fillRect(0, 430, SpotPage::kWidth, 120, Qt::white);
        painter.fillRect(200, 530, 20, 20, Qt::black);
    }
    const auto view = [&](int offset, int phase) {
        auto frame = page.view(offset, phase);
        if (corners) {
            QPainter painter(&frame);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            for (int x : {0, frame.width() - radius})
                painter.fillRect(x, frame.height() - radius, radius, radius, Qt::transparent);
        }
        return frame;
    };
    WindowScrollCapture controller(nullptr);
    auto* backend = primeSpotCapture(controller, view(0, 0), quickProbe(), 1);
    backend->changing = true;
    if (corners) controller.m_corners = {radius, 0, radius, radius};
    for (int offset = 0; offset <= (corners ? step : 0); offset += step) {
        controller.dispatch(view(offset, 1));
        backend->current.relativeOffset = offset + step;
        const auto next = view(offset + step, 1);
        showSpotFrames(controller, [&] { return next; }, [&] { return !controller.m_sent; });
        QCOMPARE(controller.pixels(), SpotPage::kHeight + offset + step);
        QCOMPARE(controller.m_previous, view(offset + step, 0));
        QCOMPARE(controller.m_spotCount, 1);
    }
    controller.cancel();
}

// A position that says nothing cannot show that the page stayed where it was.
void tst_MainApplicationTrayMenu::scrollCaptureJoinsSparsePageWithoutPosition()
{
    using SnapTray::WindowScrollCapture;
    const auto shown = [](int offset) {
        QImage frame(SpotPage::kWidth, SpotPage::kHeight, QImage::Format_ARGB32);
        frame.fill(Qt::white);
        return SpotPage::painted(frame, QRect(300, 300 - offset, 24, 24), 0);
    };
    QString messages[2];
    QString statuses[2];
    for (const bool allowed : {false, true}) {
        WindowScrollCapture controller(nullptr);
        auto* backend = primeSpotCapture(controller, shown(0),
                                         allowed ? std::make_optional(quickProbe()) : std::nullopt, 1);
        backend->current = {};
        controller.m_verified = controller.m_start = backend->current;
        controller.dispatch(shown(0));
        QVERIFY(controller.m_sent);
        showSpotFrames(controller, [&] { return shown(SpotPage::kStep); }, [] { return false; });
        QCOMPARE(controller.m_spotCount, 0);
        messages[allowed] = controller.message();
        statuses[allowed] = controller.status();
    }
    QCOMPARE(statuses[1], statuses[0]);
    QCOMPARE(messages[1], messages[0]);
}

void tst_MainApplicationTrayMenu::scrollCaptureKeepsVerifiedSegment()
{
    using namespace snaptray::scrollcapture;
    using SnapTray::WindowScrollCapture;
    using Backend = FrameFedScrollBackend;
    constexpr int width = 400;
    constexpr int height = 480;
    constexpr int step = 125;
    QImage doc(width, 1000, QImage::Format_ARGB32);
    for (int y = 0; y < doc.height(); ++y)
        for (int x = 0; x < doc.width(); ++x)
            doc.setPixel(x, y, qRgb(y % 256, y / 256, x % 256));
    const auto viewAt = [&](int offset) { return doc.copy(0, offset, width, height); };
    // One changed pixel inside the overlap. No join may accept this frame.
    const auto tornAt = [&](int offset, int row = 18) {
        auto frame = viewAt(offset);
        frame.setPixel(width - 1, row, qRgb(11, 37, 90));
        return frame;
    };

    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    WindowScrollCapture controller(nullptr);
    Backend* backend = nullptr;
    const auto begin = [&] {
        auto owned = std::make_unique<Backend>();
        backend = owned.get();
        controller.m_backend = std::move(owned);
        controller.m_screen = screen;
        controller.m_screenRect = screen->geometry();
        controller.m_scale = 1;
        controller.m_view = new QQuickView;
        controller.m_stream = std::make_shared<ScrollContentStream>();
        controller.m_attempt = controller.m_session.start(128, 1, false);
        controller.setPhase(WindowScrollCapture::Capturing);
        controller.m_previous = viewAt(0);
        controller.m_rows = height;
    };
    const auto sendInput = [&] {
        if (controller.m_rows == height) controller.m_start = backend->current;
        controller.m_before = backend->current;
        controller.m_sent = true;
        controller.m_inputClock.start();
        controller.m_unsettled.start();
    };
    // The source keeps showing one frame while the controller waits for it.
    const auto show = [&](const QImage& frame, const std::function<bool()>& done) {
        QElapsedTimer limit;
        limit.start();
        while (!done() && limit.elapsed() < 5000) {
            if (controller.m_sent && !controller.m_busy && controller.status() == QStringLiteral("capturing"))
                controller.observe(frame);
            QTest::qWait(20);
        }
        return done();
    };
    const auto rejected = [&] { return !controller.m_rejected.isNull(); };
    const auto rows = [&](int expected) { return [&controller, expected] { return controller.pixels() == expected; }; };
    const auto status = [&](const char* expected) {
        return [&controller, expected] { return controller.status() == QLatin1String(expected); };
    };

    // Check the extent in reading order. A matching final image height
    // cannot compensate for missing end evidence or a clipped viewport.
    begin();
    ScrollPosition top, bottom;
    top.fraction = top.offset = 0;
    top.atTop = true;
    bottom.fraction = 1;
    bottom.atBottom = true;
    bottom.offset = doc.height() - height;
    top.contentHeight = bottom.contentHeight = doc.height();
    top.viewportRatio = bottom.viewportRatio = double(height) / doc.height();
    controller.m_rows = doc.height();
    for (bool up : {false, true}) {
        controller.m_upward = up;
        controller.m_start = up ? bottom : top;
        controller.m_verified = up ? top : bottom;
        QVERIFY(controller.verifiesFullRange());
        controller.m_spotCount = 1;
        QVERIFY(!controller.verifiesFullRange());
        controller.m_spotCount = 0;
        controller.m_columnCount = width;
        QVERIFY(!controller.verifiesFullRange());
        controller.m_columnCount = 0;
        backend->clipped = Qt::TopEdge;
        QVERIFY(!controller.verifiesFullRange());
        backend->clipped = {};
        backend->full = false;
        QVERIFY(!controller.verifiesFullRange());
        backend->full = true;
        --controller.m_rows;
        QVERIFY(!controller.verifiesFullRange());
        ++controller.m_rows;
        controller.m_start.fraction = 0.1;
        QVERIFY(!controller.verifiesFullRange());
        controller.m_start = up ? bottom : top;
        controller.m_start.viewportRatio.reset();
        QVERIFY(!controller.verifiesFullRange());
        controller.m_start = up ? bottom : top;
        controller.m_start.atTop = controller.m_start.atBottom = true;
        QVERIFY(!controller.verifiesFullRange());

        // At 125%, the total and the scroll distance each round to the
        // expected row count, but their difference is 0.8 px too tall.
        constexpr double scale = 1.25;
        constexpr double rounding = 0.4;
        controller.m_scale = scale;
        auto first = top;
        auto last = bottom;
        first.contentHeight = last.contentHeight = (doc.height() + rounding) / scale;
        last.offset = (doc.height() - height - rounding) / scale;
        first.viewportRatio = last.viewportRatio = (height + 2 * rounding) / (doc.height() + rounding);
        controller.m_start = up ? last : first;
        controller.m_verified = up ? first : last;
        QVERIFY(!controller.verifiesFullRange());
        first.viewportRatio = last.viewportRatio = double(height) / (doc.height() + rounding);
        last.offset = (doc.height() - height + rounding) / scale;
        controller.m_start = up ? last : first;
        controller.m_verified = up ? first : last;
        QVERIFY(controller.verifiesFullRange());
        controller.m_scale = 1;
    }
    controller.m_upward = false;
    controller.cancel();

    // A tooltip on row 18 would scroll out of the overlap after 125 rows.
    // Even a stable position must not let it reach the exported image.
    for (bool moved : {false, true}) {
        begin();
        backend->current = moved ? bottom : top;
        controller.m_verified = controller.m_start = top;
        controller.m_unsettled.start();
        controller.dispatch(moved ? viewAt(0) : tornAt(0, 18));
        QCOMPARE(controller.status(), QStringLiteral("failed"));
        QVERIFY(!controller.m_sent);
        QVERIFY(controller.image().isNull());
        QCOMPARE(controller.pixels(), 0);
        controller.cancel();
    }

    // An AX anchor cannot prove an endpoint. A stale or contradictory
    // outer position must veto even a perfect image join.
    enum class Failure { StaleAnchor, OuterFraction, HeightChange };
    for (const auto failure : {Failure::StaleAnchor, Failure::OuterFraction, Failure::HeightChange}) {
        begin();
        backend->current.relativeOffset = 0;
        backend->current.fraction = 0;
        sendInput();
        backend->current.relativeOffset = step;
        backend->current.fraction = 0.25;
        if (failure == Failure::StaleAnchor) backend->current.relativeOffset = step - 1;
        if (failure == Failure::OuterFraction) backend->current.fraction = 0;
        if (failure == Failure::HeightChange) backend->current.contentHeight = doc.height() + 1;
        QVERIFY(show(viewAt(step), rejected));
        QCOMPARE(controller.pixels(), height);
        QVERIFY(controller.image().isNull());
        controller.cancel();
    }
    // A backend may stop reporting the relative position. The pixel checks
    // then carry the join, and the result stays partial.
    begin();
    backend->current.relativeOffset = 0;
    sendInput();
    backend->current.relativeOffset.reset();
    QVERIFY(show(viewAt(step), rows(height + step)));
    controller.finish();
    QTRY_VERIFY(status("preview")());
    QVERIFY(!controller.complete());
    QCOMPARE(controller.image(), doc.copy(0, 0, width, height + step));
    controller.cancel();
    begin();
    backend->current.relativeOffset = 0;
    sendInput();
    QVERIFY(show(viewAt(step), rejected));
    backend->current.relativeOffset = step;
    QVERIFY(show(viewAt(step), rows(height + step)));
    controller.finish();
    QTRY_VERIFY(status("preview")());
    QVERIFY(!controller.complete());
    QCOMPARE(controller.image(), doc.copy(0, 0, width, height + step));
    controller.cancel();

    // Two individually acceptable half-pixel discrepancies must not
    // accumulate into a full pixel of unverified travel.
    const auto checkCumulativeDrift = [&](bool up, bool absolute) {
        begin();
        controller.m_upward = up;
        controller.m_scale = 2;
        auto& position = absolute ? backend->current.offset : backend->current.relativeOffset;
        const double origin = up && absolute ? doc.height() : 0;
        position = origin;
        const double measuredStep = (up ? -1 : 1) * (step + 0.5) / controller.m_scale;
        sendInput();
        position = origin + measuredStep;
        QVERIFY(show(viewAt(step), rows(height + step)));
        sendInput();
        position = origin + 2 * measuredStep;
        QVERIFY(show(viewAt(2 * step), [&] { return rejected() || controller.pixels() > height + step; }));
        QCOMPARE(controller.pixels(), height + step);
        QVERIFY(rejected());
        controller.cancel();
    };
    for (bool up : {false, true}) {
        checkCumulativeDrift(up, false);
        checkCumulativeDrift(up, true);
    }
    controller.m_upward = false;

    // A changing document can keep moving in the right direction while
    // its fraction ceases to agree with the measured AX displacement.
    begin();
    backend->current.fraction = 0;
    backend->current.relativeOffset = 0;
    sendInput();
    backend->current.fraction = 0.25;
    backend->current.relativeOffset = step;
    QVERIFY(show(viewAt(step), rows(height + step)));
    sendInput();
    backend->current.fraction = 0.4;
    backend->current.relativeOffset = 2 * step;
    QVERIFY(show(viewAt(2 * step), rejected));
    QCOMPARE(controller.pixels(), height + step);
    controller.cancel();

    // Height changes still need the same exact shift and position. Only
    // independently confirmed article growth on a partial crop is allowed.
    begin();
    backend->current = top;
    backend->current.viewportRatio = double(height) / doc.height();
    sendInput();
    backend->current.offset = step;
    backend->current.atTop = false;
    backend->current.contentHeight = doc.height() + 12;
    backend->current.viewportRatio = double(height) / *backend->current.contentHeight;
    backend->current.fraction = step / (*backend->current.contentHeight - height);
    backend->full = false;
    QVERIFY(show(viewAt(step), rejected));
    QCOMPARE(controller.pixels(), height);
    backend->growth = true;
    QVERIFY(show(viewAt(step), rows(height + step)));
    controller.cancel();

    // A frame caught before a late repaint is judged again with a later one.
    begin();
    const int initialBudget = controller.m_session.remaining();
    sendInput();
    QVERIFY(show(tornAt(step), rejected));
    QCOMPARE(controller.status(), QStringLiteral("capturing"));
    QCOMPARE(controller.pixels(), height);
    QCOMPARE(controller.m_stream->count(), 0);
    QVERIFY(!controller.message().isEmpty());
    QVERIFY(show(viewAt(step), rows(height + step)));
    QVERIFY(!rejected());
    QCOMPARE(controller.m_session.remaining(), initialBudget - 1);
    QVERIFY(controller.message().isEmpty());
    QCOMPARE(controller.m_stream->count(), 1);

    // A second rejection stops the capture. The verified join is delivered.
    sendInput();
    QVERIFY(show(tornAt(2 * step), rejected));
    QVERIFY(show(tornAt(2 * step, 30), status("preview")));
    QVERIFY(!rejected());
    QCOMPARE(controller.image(), doc.copy(0, 0, width, height + step));
    const auto stopped = WindowScrollCapture::tr("Stopped early. The bottom edge is the last verified frame. %1");
    QVERIFY2(controller.notice().startsWith(stopped.arg(QString())), qPrintable(controller.notice()));
    QVERIFY(controller.notice().size() > stopped.arg(QString()).size());
    QCOMPARE(controller.coverage(), WindowScrollCapture::tr("Stopped early"));
    QVERIFY(controller.message().isEmpty());
    QVERIFY(!controller.m_backend);
    controller.cancel();
    QVERIFY(!controller.active());
    QVERIFY(controller.notice().isEmpty());

    // A reported position that trails the pixels is read again for the same
    // frame. The first verdict must not leave its pair in the verified stream.
    begin();
    backend->current.offset = 0;
    sendInput();
    backend->current.offset = step - 1;
    QVERIFY(show(viewAt(step), rejected));
    QCOMPARE(controller.pixels(), height);
    QCOMPARE(controller.m_stream->count(), 0);
    backend->current.offset = step;
    QVERIFY(show(viewAt(step), rows(height + step)));
    QCOMPARE(controller.m_stream->count(), 1);

    // Finish now still delivers when the last frame cannot be seen again.
    QTranslator translator;
    QVERIFY(translator.load(translationFilePath()));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    backend->clipped = Qt::BottomEdge;
    controller.finish();
    QTRY_VERIFY(status("preview")());
    QCOMPARE(controller.image(), doc.copy(0, 0, width, height + step));
    QCOMPARE(controller.notice(),
             WindowScrollCapture::tr("The view changed after the last verified frame. Check the bottom edge."));
    // A failed save must leave the preview and clipping warning available
    // for a retry, even if the native close button is pressed mid-write.
    QTemporaryDir output;
    QVERIFY(output.isValid());
    QFile blocked(output.filePath("not-a-directory"));
    QVERIFY(blocked.open(QIODevice::WriteOnly));
    blocked.close();
    auto& settings = FileSettingsManager::instance();
    settings.saveAutoSaveScreenshots(true);
    settings.saveScreenshotPath(blocked.fileName());
    const auto segment = controller.image();
    auto* preview = controller.m_view.data();
    QVERIFY(preview && preview->rootObject());
    auto* warning = preview->rootObject()->findChild<QQuickItem*>("notice");
    auto* feedback = preview->rootObject()->findChild<QQuickItem*>("deliveryStatus");
    QVERIFY(warning && feedback);
    // All four actions must fit at the minimum preview size.
    QVERIFY(QTest::qWaitForWindowExposed(preview));
    preview->resize(preview->minimumSize());
    QTRY_COMPARE(preview->rootObject()->width(), qreal(preview->minimumWidth()));
    auto* viewport = preview->rootObject()->findChild<QQuickItem*>("previewViewport");
    auto* closeButton = preview->rootObject()->findChild<QQuickItem*>("close");
    auto* pinButton = preview->rootObject()->findChild<QQuickItem*>("pin");
    auto* saveButton = preview->rootObject()->findChild<QQuickItem*>("save");
    auto* copyButton = preview->rootObject()->findChild<QQuickItem*>("copy");
    QVERIFY(viewport && closeButton && pinButton && saveButton && copyButton);
    auto* keep = preview->rootObject()->findChild<QQuickItem*>("keep");
    auto* discard = preview->rootObject()->findChild<QQuickItem*>("discard");
    QVERIFY(keep && discard);
    closeButton->forceActiveFocus();
    QVERIFY(!preview->close());
    QTRY_VERIFY(keep->isVisible() && keep->hasActiveFocus());
    QVERIFY(!saveButton->isVisible());
    QTest::keyClick(preview, Qt::Key_Return);
    QTRY_VERIFY(closeButton->isVisible() && closeButton->hasActiveFocus());
    QCOMPARE(controller.image(), segment);
    QTest::keyClick(preview, Qt::Key_Escape);
    QTRY_VERIFY(discard->isVisible());
    QTest::keyClick(preview, Qt::Key_Escape);
    QTRY_VERIFY(!discard->isVisible());
    QCOMPARE(controller.image(), segment);
    preview->engine()->retranslate();
    QCOMPARE(controller.coverage(), QStringLiteral("已提前停止"));
    QTRY_COMPARE(copyButton->property("text").toString(), QStringLiteral("複製片段"));
    QCOMPARE(keep->property("text").toString(), QStringLiteral("繼續檢視"));
    const auto savedStyle = ToolbarStyleConfig::loadStyle();
    const auto restoreStyle = qScopeGuard([savedStyle] {
        ToolbarStyleConfig::saveStyle(savedStyle);
        DesignSystem::instance().refreshTheme();
    });
    for (auto style : {ToolbarStyleType::Light, ToolbarStyleType::Dark}) {
        ToolbarStyleConfig::saveStyle(style);
        DesignSystem::instance().refreshTheme();
        QTRY_COMPARE(warning->property("color").value<QColor>(), DesignSystem::instance().textWarning());
        const auto& theme = DesignSystem::instance();
        const auto fill = closeButton->property("color").value<QColor>();
        QVERIFY(fill == theme.buttonSecondaryBackground() || fill == theme.buttonSecondaryBackgroundHover());
        auto* label = closeButton->findChild<QQuickItem*>("dialogButtonLabel");
        QVERIFY(label);
        QCOMPARE(label->property("color").value<QColor>(), theme.buttonSecondaryText());
        QCOMPARE(controller.image(), segment);
        const auto directory = qEnvironmentVariable("SNAPTRAY_SCROLL_DESIGN_DIR");
        if (!directory.isEmpty()) {
            QTest::qWait(200);
            const auto name = style == ToolbarStyleType::Light ? "light.png" : "dark.png";
            QVERIFY(preview->grabWindow().save(QDir(directory).filePath(name)));
        }
    }
    pinButton->setProperty("text", QStringLiteral("Bildschirmausschnitt anheften"));
    saveButton->setProperty("text", QStringLiteral("Bildschirmausschnitt speichern"));
    copyButton->setProperty("text", QStringLiteral("Bildschirmausschnitt kopieren"));
    // Qt Quick can defer layout while the test window is obscured.
    // Render the translated controls before checking their scene bounds.
    const auto translated = preview->grabWindow();
    QVERIFY(!translated.isNull());
    const auto designDir = qEnvironmentVariable("SNAPTRAY_SCROLL_DESIGN_DIR");
    if (!designDir.isEmpty())
        QVERIFY(translated.save(QDir(designDir).filePath("long-actions.png")));
    QTRY_VERIFY(saveButton->y() >= closeButton->y() + closeButton->height());
    const QRectF available(QPointF(), QSizeF(preview->size()));
    for (auto* button : {closeButton, pinButton, saveButton, copyButton}) {
        QVERIFY(available.contains(button->mapRectToScene(button->boundingRect())));
        QVERIFY(button->width() >= button->implicitWidth());
    }
    // Exercise the one-column fallback independently of the installed fonts.
    auto* jump = preview->rootObject()->findChild<QQuickItem*>("jumpToBottom");
    QVERIFY(jump);
    copyButton->setImplicitWidth(preview->width() / 2);
    QVERIFY(!preview->grabWindow().isNull());
    QTRY_VERIFY(pinButton->y() >= closeButton->y() + closeButton->height());
    QVERIFY(jump->mapRectToScene(jump->boundingRect()).bottom()
            <= closeButton->mapRectToScene(closeButton->boundingRect()).top());
    QVERIFY(available.contains(copyButton->mapRectToScene(copyButton->boundingRect())));
    QVERIFY(copyButton->width() >= copyButton->implicitWidth());
    // Paging also works when Tab has placed focus on a command. It must
    // neither activate that command nor steal its keyboard focus.
    saveButton->forceActiveFocus();
    QTest::keyClick(preview, Qt::Key_PageDown);
    QVERIFY(viewport->property("contentY").toReal() > 0);
    QVERIFY(viewport->property("contentY").toReal() < viewport->height());
    QTest::keyClick(preview, Qt::Key_PageUp);
    QCOMPARE(viewport->property("contentY").toReal(), 0.0);
    QCOMPARE(preview->activeFocusItem(), saveButton);
    QVERIFY(!controller.delivering());
    const auto clipped = WindowScrollCapture::tr("Bottom edge clipped.");
    // A Release worker can finish before keyClick returns. Check Close
    // synchronously when delivery starts, including that it starts once.
    int saveAttempts = 0;
    const auto delivery = connect(&controller, &WindowScrollCapture::changed, preview, [&] {
        if (!controller.delivering()) return;
        ++saveAttempts;
        QVERIFY(!preview->close());
    });
    QTest::keyClick(preview, Qt::Key_Return);
    disconnect(delivery);
    QCOMPARE(saveAttempts, 1);
    QTRY_VERIFY(!controller.delivering());
    QVERIFY(preview->isVisible());
    QVERIFY(!controller.message().isEmpty());
    QCOMPARE(feedback->property("text").toString(), controller.message());
    QVERIFY(controller.saveFailed());
    QVERIFY(warning->property("text").toString().contains(clipped));
    QCOMPARE(controller.image(), segment);
    settings.saveScreenshotPath(output.path());
    controller.save();
    QTRY_VERIFY(!controller.delivering());
    QVERIFY(!controller.saveFailed());
    const auto files = QDir(output.path()).entryList({"*.png"}, QDir::Files);
    QCOMPARE(files.size(), 1);
    QCOMPARE(QImage(output.filePath(files.first())).size(), segment.size());
    QVERIFY(warning->property("text").toString().contains(clipped));
    QVERIFY(preview->close());
    QVERIFY(!controller.active());
    QVERIFY(controller.clippingWarning().isEmpty());
    QCoreApplication::removeTranslator(&translator);
    preview->engine()->retranslate();

    // Two stationary bars must each appear once, including in reverse.
    // A one-pixel edit inside either fixed band invalidates the join.
    constexpr int header = 40;
    constexpr int footer = 28;
    const auto bars = [&](int offset, int rows) {
        QImage frame(width, rows, QImage::Format_ARGB32);
        QPainter painter(&frame);
        painter.drawImage(0, 0, doc, 0, 800, width, header);
        painter.drawImage(0, header, doc, 0, offset, width, rows - header - footer);
        painter.drawImage(0, rows - footer, doc, 0, 900, width, footer);
        painter.end();
        return frame;
    };
    const auto checkBands = [&](bool up, bool relative) {
        begin();
        controller.m_upward = up;
        const auto sample = [&](int y) {
            auto frame = bars(y, height);
            return up ? frame.flipped(Qt::Vertical) : frame;
        };
        controller.m_previous = sample(up ? step : 0);
        auto& displacement = relative ? backend->current.relativeOffset : backend->current.offset;
        displacement = up && !relative ? step : 0;
        sendInput();
        displacement = up ? (relative ? -step : 0) : step;
        QVERIFY(show(sample(up ? 0 : step), rows(height + step)));
        QCOMPARE(controller.m_bands.leading, up ? footer : header);
        QCOMPARE(controller.m_bands.trailing, up ? header : footer);
        controller.finish();
        QTRY_VERIFY(status("preview")());
        QCOMPARE(controller.image(), bars(0, height + step));
        controller.cancel();
    };
    for (bool up : {false, true}) {
        checkBands(up, false);
        checkBands(up, true);
    }
    for (int y : {header / 2, height - footer / 2}) {
        ScrollContentStream stream;
        WindowScrollCapture::FixedBands fixed;
        int shift = 0;
        auto bad = bars(step, height);
        bad.setPixel(0, y, qRgb(12, 34, 56));
        QVERIFY(!WindowScrollCapture::append(stream, bars(0, height), bad, shift, &fixed).isEmpty());
        QCOMPARE(stream.count(), 0);
    }

    // A bar can shade the rows beside it. They are left out of every
    // comparison and shown once. No reported position is needed.
    constexpr int shade = 6;
    const auto shaded = [&](QImage frame) {
        QPainter painter(&frame);
        painter.fillRect(0, header, width, shade, QColor(0, 0, 0, 64));
        painter.end();
        return frame;
    };
    for (bool up : {false, true}) {
        begin();
        controller.m_upward = up;
        const auto sample = [&](int y) {
            auto frame = shaded(bars(y, height));
            return up ? frame.flipped(Qt::Vertical) : frame;
        };
        controller.m_previous = sample(up ? step : 0);
        sendInput();
        QVERIFY(show(sample(up ? 0 : step), rows(height + step)));
        QCOMPARE(controller.m_bands.start() + controller.m_bands.end(), header + footer + shade);
        controller.finish();
        QTRY_VERIFY(status("preview")());
        QCOMPARE(controller.image(), shaded(bars(0, height + step)));
        controller.cancel();
    }
    // After the first join a bar may change or slide away. The result
    // shows the leading bar as it first appeared and the trailing bar as
    // it last appeared. The body is still compared in full.
    const QRect label(20, 4, 9, 5);
    for (bool up : {false, true}) {
        for (bool gone : {false, true}) {
            begin();
            backend->changing = true;
            controller.m_upward = up;
            const auto sample = [&](int y, bool late = false) {
                auto frame = bars(y, height);
                if (late) {
                    QPainter painter(&frame);
                    if (!gone)
                        painter.fillRect(label.translated(0, up ? height - footer : 0), Qt::red);
                    else if (up)
                        painter.drawImage(0, height - footer, doc, 0, y + height - header - footer, width, footer);
                    else
                        painter.drawImage(0, 0, doc, 0, y - header, width, header);
                    painter.fillRect(label.translated(0, up ? 0 : height - footer), Qt::blue);
                }
                return up ? frame.flipped(Qt::Vertical) : frame;
            };
            controller.m_previous = sample(up ? 2 * step : 0);
            sendInput();
            QVERIFY(show(sample(step), rows(height + step)));
            sendInput();
            QVERIFY2(show(sample(up ? 0 : 2 * step, true), rows(height + 2 * step)),
                     qPrintable(controller.message() + controller.notice()));
            QVERIFY(!rejected());
            controller.finish();
            QTRY_VERIFY(status("preview")());
            auto expected = bars(0, height + 2 * step);
            QPainter painter(&expected);
            painter.fillRect(label.translated(0, up ? 0 : expected.height() - footer), Qt::blue);
            painter.end();
            QCOMPARE(controller.image(), expected);
            controller.cancel();
        }
    }
    controller.m_upward = false;

    // A progress strip that changes and a floating button are neither
    // stationary rows nor travelling ones. A relaxed backend keeps the
    // strip from the first frame and the button from the last. A strict
    // backend refuses the step.
    constexpr int strip = 6;
    const QRect button(width - 40, height - 60, 30, 30);
    const auto floating = [&](int y, int rows) {
        auto frame = doc.copy(0, y, width, rows);
        QPainter painter(&frame);
        painter.fillRect(0, 0, width, strip, Qt::white);
        painter.fillRect(0, 0, 40 + y, strip, Qt::red);
        painter.fillRect(button.translated(0, rows - height), Qt::blue);
        painter.end();
        return frame;
    };
    for (bool changing : {false, true}) {
        begin();
        backend->changing = changing;
        controller.m_previous = floating(0, height);
        sendInput();
        if (!changing) {
            QVERIFY(show(floating(step, height), rejected));
            QVERIFY(show(floating(step, height), status("failed")));
            controller.cancel();
            continue;
        }
        QVERIFY(show(floating(step, height), rows(height + step)));
        QCOMPARE(controller.m_bands.leading, strip);
        QCOMPARE(controller.m_bands.trailing, height - button.top());
        sendInput();
        QVERIFY(show(floating(2 * step, height), rows(height + 2 * step)));
        controller.finish();
        QTRY_VERIFY(status("preview")());
        auto expected = floating(0, height + 2 * step);
        QCOMPARE(controller.image(), expected);
        controller.cancel();
    }

    // A bar that arrives after the first join narrows the body. Rows
    // verified before it stay, and the bar itself is left out.
    for (bool up : {false, true}) {
        begin();
        backend->changing = true;
        controller.m_upward = up;
        const auto sample = [&](int y, bool bar) {
            auto frame = viewAt(y);
            if (bar) {
                QPainter painter(&frame);
                painter.drawImage(0, up ? height - header : 0, doc, 0, 900, width, header);
            }
            return up ? frame.flipped(Qt::Vertical) : frame;
        };
        const auto at = [&](int index) { return (up ? 3 - index : index) * step; };
        controller.m_previous = sample(at(0), false);
        sendInput();
        QVERIFY(show(sample(at(1), false), rows(height + step)));
        sendInput();
        QVERIFY(show(sample(at(2), true), rows(height + 2 * step)));
        QVERIFY(!rejected());
        QCOMPARE(controller.m_bands.leading, header);
        sendInput();
        QVERIFY(show(sample(at(3), true), rows(height + 3 * step)));
        controller.finish();
        QTRY_VERIFY(status("preview")());
        QCOMPARE(controller.image(), doc.copy(0, 0, width, height + 3 * step));
        controller.cancel();
    }
    controller.m_upward = false;

    // A side column that does not travel with the article is cut off
    // at the first step. The blank margin beside it is kept.
    constexpr int side = 24;
    constexpr int margin = 8;
    const auto beside = [&](int y, int rows) {
        QImage frame(width + side + margin, rows, QImage::Format_ARGB32);
        frame.fill(Qt::white);
        QPainter painter(&frame);
        for (int stripe = 0; stripe < rows; stripe += 10) painter.fillRect(0, stripe, side, 5, Qt::black);
        painter.drawImage(side + margin, 0, doc, 0, y, width, rows);
        painter.end();
        return frame;
    };
    // With an absolute provider position the original width is binding.
    // A second mismatch must refuse the frame instead of hiding the side.
    begin();
    controller.m_previous = beside(0, height);
    backend->current.offset = 0;
    sendInput();
    backend->current.offset = step;
    QVERIFY(show(beside(step, height), rejected));
    QVERIFY(show(beside(step, height), status("failed")));
    QCOMPARE(controller.m_columnCount, 0);
    QVERIFY(controller.image().isNull());
    controller.cancel();
    for (bool up : {false, true}) {
        begin();
        controller.m_upward = up;
        const auto sample = [&](int y) {
            auto frame = beside(y, height);
            return up ? frame.flipped(Qt::Vertical) : frame;
        };
        controller.m_previous = sample(up ? step : 0);
        controller.m_hit = controller.m_previous.rect().center();
        controller.m_thumb = {};
        sendInput();
        QVERIFY(show(sample(up ? 0 : step), rejected));
        // The recheck still carries probe evidence in the original frame.
        backend->spots = SpotLimits{};
        const QRect kept(side + margin, 10, 8, 8);
        const QRect crossing(side - 4, 40, 8, 8);
        controller.m_probeSpots = {QRect(0, 10, 8, 8), crossing, kept};
        controller.m_probeShift = step;
        controller.m_probed = true;
        QVERIFY(show(sample(up ? 0 : step), [&] { return controller.m_columnCount == width + margin; }));
        QCOMPARE(controller.m_columnStart, side);
        QCOMPARE(controller.m_probeSpots, (QVector<QRect>{QRect(0, 40, 4, 8), kept.translated(-side, 0)}));
        QVERIFY(show(sample(up ? 0 : step).copy(side, 0, width + margin, height), rows(height + step)));
        QCOMPARE(controller.m_spotCount, 2);
        controller.finish();
        QTRY_VERIFY(status("preview")());
        QCOMPARE(controller.image(), beside(0, height + step).copy(side, 0, width + margin, height + step));
        controller.cancel();
    }
    controller.m_upward = false;

    // Rounded corner masks belong only at the very ends. The middle
    // must retain the full width even on a short last step.
    constexpr int radius = 10;
    const auto masked = [&](QImage frame, bool first, bool last, bool right) {
        QPainter painter(&frame);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        if (first) painter.fillRect(0, 0, radius, radius, Qt::transparent);
        if (last) painter.fillRect(0, frame.height() - radius, radius, radius, Qt::transparent);
        if (last && right) painter.fillRect(frame.width() - radius, frame.height() - radius,
                                             radius, radius, Qt::transparent);
        painter.end();
        return frame;
    };
    // Restarting below a late header must still check visible pixels
    // in the old viewport's bottom corner rows, outside the mask.
    begin();
    backend->changing = true;
    controller.m_corners = {radius, 0, radius};
    controller.m_previous = masked(viewAt(0), false, true, false);
    sendInput();
    QVERIFY(show(masked(viewAt(step), false, true, false), rows(height + step)));
    auto late = masked(viewAt(2 * step), false, true, false);
    {
        QPainter painter(&late);
        painter.drawImage(0, 0, doc, 0, 900, width, header);
    }
    auto torn = late;
    torn.setPixel(radius, height - step - 1, qRgb(11, 37, 90));
    sendInput();
    QVERIFY(show(torn, rejected));
    QVERIFY(controller.m_kept.isNull());
    QVERIFY(show(late, rows(height + 2 * step)));
    QCOMPARE(controller.m_bands.leading, header);
    controller.finish();
    QTRY_VERIFY(status("preview")());
    QCOMPARE(controller.image(), masked(doc.copy(0, 0, width, height + 2 * step), false, true, false));
    controller.cancel();

    // Chrome has only a bottom mask. Reversing it must not invent a
    // second corner or drop the first rows from the other end.
    const auto checkCorners = [&](bool up, bool maskTop, bool right = false) {
        begin();
        const auto orient = [up](const QImage& frame) { return up ? frame.flipped(Qt::Vertical) : frame; };
        const auto sample = [&](int y) { return orient(masked(viewAt(y), maskTop, true, right)); };
        controller.m_upward = up;
        controller.m_corners = {radius, maskTop || up ? radius : 0, maskTop || !up ? radius : 0, right ? radius : 0};
        controller.m_previous = sample(up ? step + 3 : 0);
        if (controller.m_corners.top)
            controller.m_prefix = controller.m_previous.copy(0, 0, width, radius);
        sendInput();
        QVERIFY(show(sample(up ? 3 : step), rows(height + step)));
        sendInput();
        QVERIFY(show(sample(up ? 0 : step + 3), rows(height + step + 3)));
        controller.finish();
        QTRY_VERIFY(status("preview")());
        QCOMPARE(controller.image(), masked(doc.copy(0, 0, width, height + step + 3), maskTop, true, right));
        controller.cancel();
    };
    for (bool up : {false, true}) {
        checkCorners(up, true);
        checkCorners(up, false);
        checkCorners(up, false, true);
    }
    controller.m_upward = false;

    // A stationary view away from an endpoint must carry a warning.
    begin();
    sendInput();
    QVERIFY(show(viewAt(step), rows(height + step)));
    sendInput();
    QVERIFY(show(viewAt(step), status("preview")));
    QCOMPARE(controller.coverage(), WindowScrollCapture::tr("Stopped early"));
    QVERIFY(controller.notice().contains(WindowScrollCapture::tr(
        "No further movement detected. The endpoint is unverified.")));
    controller.cancel();

    // Nothing was verified. There is no segment to keep.
    begin();
    controller.dispatch(controller.grab());
    QCOMPARE(controller.status(), QStringLiteral("failed"));
    QVERIFY(controller.image().isNull());
    QVERIFY(controller.notice().isEmpty());
    QVERIFY(!controller.m_backend);
    controller.cancel();
    QVERIFY(!controller.active());
}

void tst_MainApplicationTrayMenu::scrollCaptureClipboard()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    FileSettingsManager::instance().setClipboardImageMode(FileSettingsManager::ClipboardImageMode::ImageOnly);
    SnapTray::WindowScrollCapture scroll(nullptr);
    QImage doc(96, 480, QImage::Format_ARGB32);
    doc.fill(Qt::darkGreen);
    scroll.m_result = doc;
    scroll.setPhase(SnapTray::WindowScrollCapture::Preview);
    scroll.copy();
    QTRY_VERIFY(!scroll.delivering());
    QCOMPARE(QGuiApplication::clipboard()->image().convertToFormat(QImage::Format_ARGB32), doc);
}

#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
// Measurement, not a regression test: run several captures to a limit in
// one process and report the footprint before, during and after each.
void tst_MainApplicationTrayMenu::scrollCaptureRepeatedMemory()
{
    using namespace snaptray::scrollcapture;
    using SnapTray::WindowScrollCapture;
    const int repeats = qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_MEMORY");
    // Three captures take over five minutes: raise QTEST_FUNCTION_TIMEOUT as well.
    const int regionalRuns = qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_REGIONAL_MEMORY");
    if (repeats <= 0 && regionalRuns <= 0) QSKIP("Set SNAPTRAY_SCROLL_TEST_MEMORY or SNAPTRAY_SCROLL_TEST_REGIONAL_MEMORY");
    constexpr qint64 kMiB = 1024 * 1024;
    // One leaked result at the pixel limit is 256 MiB.
    constexpr qint64 kRetainedTolerance = 64 * kMiB;
    // Compare like counters within one process. Windows private commit
    // includes allocator caches and is not the macOS live heap counter.
    struct Memory { qint64 retained; qint64 resident; qint64 peak; };
#ifdef Q_OS_WIN
    constexpr auto retainedLabel = "private_commit_MiB";
    constexpr auto residentLabel = "working_set_MiB";
    const auto footprint = [] {
        PROCESS_MEMORY_COUNTERS_EX usage{};
        if (!K32GetProcessMemoryInfo(GetCurrentProcess(),
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage), sizeof(usage)))
            return Memory{-1, -1, -1};
        return Memory{qint64(usage.PrivateUsage), qint64(usage.WorkingSetSize),
                      qint64(usage.PeakWorkingSetSize)};
    };
#else
    constexpr auto retainedLabel = "allocated_MiB";
    constexpr auto residentLabel = "footprint_MiB";
    const auto footprint = [] {
        task_vm_info_data_t info{};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        const auto status = task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count);
        malloc_statistics_t heap{};
        malloc_zone_statistics(nullptr, &heap);
        return status == KERN_SUCCESS ? Memory{qint64(heap.size_in_use), qint64(info.phys_footprint),
                                               qint64(info.ledger_phys_footprint_peak)}
                                      : Memory{-1, -1, -1};
    };
#endif
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    if (regionalRuns > 0) {
        // Feed the exact stream directly up to the last two observations.
        // At that point a document button sticks to the top of the view.
        constexpr int width = 2048;
        constexpr int height = 1024;
        constexpr int exactStep = 496;
        constexpr int observation = 160;
        constexpr int rows = kDefaultMaxScrollContentPixels / width;
        constexpr int checkpoint = rows - height - 2 * observation;
        const auto view = [](int at) {
            QImage frame(width, height, QImage::Format_ARGB32);
            for (int y = 0; y < height; ++y) {
                auto* line = reinterpret_cast<QRgb*>(frame.scanLine(y));
                const int row = at + y;
                for (int x = 0; x < width; ++x) line[x] = qRgb(row % 256, row / 256, x / 64);
            }
            return SpotPage::painted(frame, QRect(40, qMax(0, checkpoint - at), 20, 20), 0);
        };
        WindowScrollCapture c(nullptr);
        qint64 firstReleased = 0;
        for (int run = 1; run <= regionalRuns; ++run) {
            for (bool interrupt : {true, false}) {
                auto* backend = primeSpotCapture(c, view(0), std::nullopt, 1);
                backend->regional = true;
                for (int at = 0; at < checkpoint;) {
                    const int step = qMin(exactStep, checkpoint - at);
                    const auto next = view(at + step);
                    QVERIFY(c.m_stream->add({c.m_previous, next, step}).isEmpty());
                    c.m_previous = next;
                    c.m_rows += step;
                    at += step;
                }
                backend->current.relativeOffset = checkpoint;
                c.m_verified = backend->current;
                for (int at : {checkpoint + observation, checkpoint + 2 * observation}) {
                    c.dispatch(c.m_witness.step ? c.m_witness.frame : c.m_previous);
                    QVERIFY(c.m_sent);
                    backend->current.relativeOffset = at;
                    const auto next = view(at);
                    QVERIFY(showSpotFrames(c, [&] { return next; }, [&] { return !c.m_sent; }));
                }
                QVERIFY(c.m_sequence.active());
                QCOMPARE(c.pixels(), rows);
                c.m_sampleFrame = [&] { return c.m_previous; };
                c.finish();
                QCOMPARE(c.status(), QStringLiteral("checking"));
                if (interrupt) {
                    c.cancel();
                    primeSpotCapture(c, view(0), std::nullopt, 1);
                    QTRY_VERIFY_WITH_TIMEOUT(!c.findChild<QFutureWatcherBase*>(), 30000);
                    QCOMPARE(c.status(), QStringLiteral("capturing"));
                    QVERIFY(c.image().isNull());
                    QCOMPARE(c.pixels(), height);
                } else {
                    QTRY_COMPARE_WITH_TIMEOUT(c.status(), QStringLiteral("preview"), 30000);
                    QCOMPARE(c.image().size(), QSize(width, rows));
                    QCOMPARE(c.image().copy(0, checkpoint, width, height), view(checkpoint));
                    QCOMPARE(c.image().pixel(40, rows - 1), qRgb((rows - 1) % 256, (rows - 1) / 256, 0));
                }
                c.cancel();
                QVERIFY(!c.active() && c.image().isNull());
                QTRY_VERIFY(!c.findChild<QFutureWatcherBase*>());
            }
            QTest::qWait(200);
            const auto released = footprint();
            QVERIFY(released.retained >= 0);
            if (run == 1) firstReleased = released.retained;
            qInfo() << "SCROLL_TEST_REGIONAL_MEMORY" << run << "released MiB" << released.retained / kMiB
                    << "process peak MiB" << released.peak / kMiB;
            QVERIFY(released.retained - firstReleased < kRetainedTolerance);
        }
        return;
    }
    enum class Stop { Steps, Pixels, Payload };
    const auto measure = [&](const char* label, int width, int height, int step, int block, int stepLimit,
                             Stop stop) {
        // Every row is distinct, so each join has exactly one valid shift.
        // Wider blocks of one color compress like text on a flat background.
        const auto line = [&](int row, QRgb* out) {
            for (int x = 0; x < width; ++x) out[x] = qRgb(row % 256, row / 256, x / block % 256);
        };
        const auto viewAt = [&](int offset) {
            QImage frame(width, height, QImage::Format_ARGB32);
            for (int y = 0; y < height; ++y) line(offset + y, reinterpret_cast<QRgb*>(frame.scanLine(y)));
            return frame;
        };
        // Derive the payload boundary from the input, outside the timed captures.
        // The previous ARGB frame and per-pixel constraint map are always resident.
        // Each before frame is the preceding after, so only the seed needs a patch.
        constexpr qint64 kPayloadLimit = kDefaultMaxScrollContentPixels * qint64(sizeof(QRgb));
        QVector<qint64> payloadBytes;
        if (stop == Stop::Payload) {
            qint64 bytes = qint64(width) * height * (sizeof(QRgb) + sizeof(int));
            for (int i = 0; i <= stepLimit; ++i) {
                const auto frame = viewAt(i * step);
                const auto packed = qCompress(frame.constBits(), int(frame.sizeInBytes()), 1);
                QVERIFY(!packed.isEmpty());
                bytes += packed.size();
                payloadBytes.append(bytes);
                if (bytes > kPayloadLimit) break;
            }
            QVERIFY(payloadBytes.last() > kPayloadLimit);
        }
        qint64 firstReleased = 0;
        for (int capture = 1; capture <= repeats; ++capture) {
            WindowScrollCapture controller(nullptr);
            auto owned = std::make_unique<FrameFedScrollBackend>();
            auto* backend = owned.get();
            backend->steps = stepLimit;
            backend->current.relativeOffset = 0;
            controller.m_backend = std::move(owned);
            controller.m_screen = screen;
            controller.m_screenRect = screen->geometry();
            controller.m_scale = 1;
            controller.m_view = new QQuickView;
            controller.m_stream = std::make_shared<ScrollContentStream>();
            controller.m_attempt = controller.m_session.start(stepLimit, 1, false);
            controller.setPhase(WindowScrollCapture::Capturing);
            controller.m_previous = viewAt(0);
            controller.m_rows = height;
            controller.m_verified = controller.m_start = backend->current;
            QElapsedTimer clock;
            clock.start();
            int offset = 0;
            int joins = 0;
            while (controller.status() == QStringLiteral("capturing")) {
                // The production path: check both limits, then request a step.
                controller.dispatch(viewAt(offset));
                if (!controller.m_sent) break;
                offset += step;
                backend->current.relativeOffset = offset;
                const auto frame = viewAt(offset);
                QElapsedTimer limit;
                limit.start();
                while (controller.pixels() != height + offset && controller.status() == QStringLiteral("capturing")
                       && limit.elapsed() < 10000) {
                    if (controller.m_sent && !controller.m_busy) controller.observe(frame);
                    QTest::qWait(20);
                }
                if (controller.pixels() != height + offset) break;
                ++joins;
                if (stop == Stop::Payload) {
                    QVERIFY(joins < payloadBytes.size());
                    QVERIFY(payloadBytes.at(joins) <= kPayloadLimit);
                    QVERIFY(controller.m_stream);
                    QCOMPARE(controller.m_stream->retainedBytes(), payloadBytes.at(joins));
                }
            }
            QTRY_VERIFY2_WITH_TIMEOUT(controller.status() == QStringLiteral("preview"),
                                      qPrintable(controller.message()), 120000);
            const auto captured = footprint();
            QVERIFY(captured.retained >= 0);
            QVERIFY2(controller.notice().endsWith(WindowScrollCapture::tr("Capture limit reached.")),
                     qPrintable(controller.notice()));
            QVERIFY(!controller.complete());
            auto image = controller.image();
            qInfo() << "SCROLL_TEST_STOP" << label << image.size() << "joins" << joins << controller.notice();
            QCOMPARE(image.size(), QSize(width, height + joins * step));
            const int unusedRows = WindowScrollCapture::remainingRows(width, image.height());
            QVERIFY(qint64(width) * image.height() <= kDefaultMaxScrollContentPixels);
            QCOMPARE(joins == stepLimit, stop == Stop::Steps);
            QCOMPARE(unusedRows < step, stop == Stop::Pixels);
            if (stop == Stop::Payload) {
                QCOMPARE(offset, (joins + 1) * step);
                QCOMPARE(joins + 1, payloadBytes.size() - 1);
                qInfo() << "SCROLL_TEST_PAYLOAD_BYTES" << payloadBytes.at(joins)
                        << "next" << payloadBytes.at(joins + 1) << "limit" << kPayloadLimit;
            }
            QVector<QRgb> expected(width);
            for (int y = 0; y < image.height(); ++y) {
                line(y, expected.data());
                QVERIFY2(!memcmp(image.constScanLine(y), expected.constData(), width * sizeof(QRgb)),
                         qPrintable(QStringLiteral("row %1 differs").arg(y)));
            }
            const auto elapsed = clock.elapsed();
            const auto rows = image.height();
            // The copy would otherwise be counted as memory the controller kept.
            image = {};
            controller.cancel();
            QVERIFY(!controller.active());
            QVERIFY(controller.image().isNull());
            QTest::qWait(200);
            const auto released = footprint();
            QVERIFY(released.retained >= 0);
            if (capture == 1) firstReleased = released.retained;
            qInfo().noquote() << "SCROLL_TEST_MEMORY" << label << "capture" << capture << "size"
                              << QStringLiteral("%1x%2").arg(width).arg(rows) << "joins" << joins << "ms" << elapsed
                              << retainedLabel << captured.retained / kMiB << "released_to_MiB"
                              << released.retained / kMiB << residentLabel << captured.resident / kMiB
                              << "after_release_MiB" << released.resident / kMiB << "process_peak_MiB"
                              << released.peak / kMiB;
            // Later captures must not keep what the first one released.
            QVERIFY2(released.retained - firstReleased < kRetainedTolerance,
                     qPrintable(QStringLiteral("retained %1 MiB more than after the first capture")
                                    .arg((released.retained - firstReleased) / kMiB)));
        }
    };
    constexpr int kFlatBlock = 64;
    // A small frame runs out of steps first.
    measure("steps", 400, 480, 16, 1, SnapTray::WindowScrollBackend::kDefaultMaxSteps, Stop::Steps);
    if (QTest::currentTestFailed()) return;
#ifdef Q_OS_WIN
    // Reach the pixel limit exactly in 64 joins, before the Windows step cap.
    constexpr int kWidth = 2048;
    constexpr int kHeight = 1024;
    constexpr int kStep = 496;
    constexpr int kSteps = SnapTray::WindowScrollBackend::kDefaultMaxSteps;
    static_assert(kWidth * (kHeight + 64 * kStep) == kDefaultMaxScrollContentPixels);
    measure("pixels", kWidth, kHeight, kStep, kFlatBlock, kSteps, Stop::Pixels);
    if (QTest::currentTestFailed()) return;
    measure("payload", kWidth, kHeight, 128, 1, kSteps, Stop::Payload);
#else
    // A Retina frame of the 926 x 631 pt viewport used for the public pages,
    // with the shared browser step budget. Flat content
    // reaches the 64 Mi-pixel output limit.
    constexpr int kBrowserSteps = SnapTray::WindowScrollBackend::kBrowserMaxSteps;
    measure("pixels", 1852, 1262, 256, kFlatBlock, kBrowserSteps, Stop::Pixels);
    if (QTest::currentTestFailed()) return;
    // Content that barely compresses fills the retained-frame budget first.
    measure("payload", 1852, 1262, 256, 1, kBrowserSteps, Stop::Payload);
#endif
}
#endif

#ifdef Q_OS_MACOS
// Capture an independently positioned, disposable browser without running
// the controller, its input, AX geometry or the stitcher.
void tst_MainApplicationTrayMenu::scrollCaptureDesktopReference()
{
    const auto path = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_REFERENCE");
    if (path.isEmpty()) QSKIP("Requires an explicit desktop reference path");
    const auto pid = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_PID").toLongLong();
    QVERIFY(pid > 0);
    QVERIFY(!QFileInfo::exists(path));
    auto* screen = QGuiApplication::screens().value(qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_SCREEN"));
    QVERIFY(screen);
    const auto fields = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_REGION").split(',');
    QCOMPARE(fields.size(), 4);
    QList<int> coords;
    for (const auto& field : fields) {
        bool ok = false;
        coords << field.toInt(&ok);
        QVERIFY(ok);
    }
    const QRect crop(coords[0], coords[1], coords[2], coords[3]);
    QVERIFY(!crop.isEmpty() && screen->geometry().contains(crop));
    const auto platform = SnapTray::WindowScrollBackend::create();
    QVERIFY(platform);
    const auto target = platform->targetAt(crop);
    QCOMPARE(target.pid, pid);
    const auto frame = snaptray::capture::captureScreenRegionSnapshot(screen, crop);
    QVERIFY(!frame.isNull());
    QTest::qWait(250);
    QVERIFY(target.matches(platform->targetAt(crop)));
    QCOMPARE(frame, snaptray::capture::captureScreenRegionSnapshot(screen, crop));
    QVERIFY(target.matches(platform->targetAt(crop)));
    const QJsonObject geometry{{"x", crop.x()}, {"y", crop.y()}, {"width", crop.width()},
                               {"height", crop.height()}, {"scale", frame.devicePixelRatio()}};
    QFile metadata(path + ".json");
    QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    const auto bytes = QJsonDocument(geometry).toJson();
    QCOMPARE(metadata.write(bytes), bytes.size());
    QVERIFY(frame.save(path, "PNG"));
}
#endif

// Opt-in native smoke test. Only sample an explicitly identified fixture.
void tst_MainApplicationTrayMenu::scrollCaptureLive()
{
    const auto pid = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_PID").toLongLong();
    if (pid <= 0) QSKIP("Requires an explicitly supplied disposable test window");
    const int screenIndex = qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_SCREEN");
    const auto* screen = QGuiApplication::screens().value(screenIndex);
    QVERIFY(screen);
    const auto available = screen->availableGeometry();
    QRect region = liveScrollFixture(available);
    QVERIFY(!region.isEmpty());
    auto hit = region.center();
    if (qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_Y")) {
        hit.setY(qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_Y"));
        if (hit.y() < region.top()) region.moveTop(hit.y());
        if (hit.y() > region.bottom()) region.moveBottom(hit.y());
        QVERIFY(available.contains(region));
    }
    if (qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_X")) {
        hit.setX(qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_X"));
        // At 100% a centered article on a wide screen can start beyond
        // the default fixture. Keep the entire preflight inside the screen.
        if (hit.x() > region.right()) region.moveRight(hit.x());
        QVERIFY(available.contains(region));
        QVERIFY(region.contains(hit));
    }
    const auto platform = SnapTray::WindowScrollBackend::create();
    QVERIFY(platform);
    const auto permission = platform->permissionError();
    QVERIFY2(permission.isEmpty(), qPrintable(permission));
    QCOMPARE(platform->targetAt(region).pid, pid);
    QTemporaryDir output;
    QVERIFY(output.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication app;
    app.initialize();
    auto* scroll = app.m_scrollCapture;
    const auto find = [](const QString& file) -> QQuickView* {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            auto* view = qobject_cast<QQuickView*>(window);
            if (view && view->isVisible() && view->source().fileName() == file + ".qml") return view;
        }
        return nullptr;
    };
    const auto click = [](QQuickView* view, const QString& name) {
        auto* button = view->rootObject()->findChild<QQuickItem*>(name);
        QVERIFY(button && button->isVisible() && button->isEnabled());
        QTest::mouseClick(view, Qt::LeftButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
    };
    const auto cursor = QCursor::pos();
    const auto restoreCursor = qScopeGuard([cursor] { QCursor::setPos(cursor); });
    QCursor::setPos(region.center());
    app.m_scrollCaptureAction->trigger();
    QTRY_VERIFY(find("Select"));
    auto* picker = find("Select");
    QVERIFY(QTest::qWaitForWindowExposed(picker));
    QVERIFY(!app.canStartRegionCapture());
    const bool leftPane = qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_LEFT_PANE");
    if (leftPane) hit.setX(region.left());
    const auto point = hit - picker->position();
    QCursor::setPos(hit);
    QTest::mouseMove(picker, point);
    QTRY_VERIFY2_WITH_TIMEOUT(!scroll->highlight().isEmpty(), qPrintable(scroll->message()), 3500);
    QCOMPARE(platform->targetAt(region, picker).pid, pid);
    const bool upward = qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_UP");
    const auto stop = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_STOP");
    if (stop == "button")
        QTest::ignoreMessage(QtDebugMsg, "Scroll capture rejected a document button");
    const int manualTravel = qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_MANUAL_TRAVEL");
    if (manualTravel > 0) {
        auto* manual = picker->rootObject()->findChild<QQuickItem*>("manualMode");
        QVERIFY(manual);
        QTest::mouseClick(picker, Qt::LeftButton, {}, manual->mapToScene(manual->boundingRect().center()).toPoint());
    }
    QTest::mouseClick(picker, Qt::LeftButton, upward ? Qt::ShiftModifier : Qt::NoModifier, point);
    QCOMPARE(scroll->manual(), manualTravel > 0);
    QCOMPARE(scroll->upward(), upward);
    QTRY_VERIFY2(find("Controls"), qPrintable(scroll->message()));
    auto* controls = find("Controls");
    QVERIFY(QTest::qWaitForWindowExposed(controls));
    const auto park = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_PARK");
    if (park == "title") {
        // Leave the link before discovery. Chrome can show a temporary
        // status popup over the lower edge while a link is hovered.
        constexpr int titleInset = 30;
        const auto bounds = scroll->m_target.bounds;
        const auto point = (bounds.topLeft() + QPointF(bounds.width() / 3, titleInset)).toPoint();
        QVERIFY(bounds.contains(point));
        QVERIFY(!controls->frameGeometry().contains(point));
        QCursor::setPos(point);
    }
    QTRY_VERIFY_WITH_TIMEOUT(scroll->status() != "attaching", 6000);
    if (stop == "button") {
        QCOMPARE(scroll->status(), QStringLiteral("failed"));
        QCOMPARE(scroll->message(), SnapTray::WindowScrollCapture::tr(
            "Select page text away from buttons and popups."));
        QVERIFY(!scroll->m_backend);
        QCOMPARE(scroll->pixels(), 0);
        QVERIFY(scroll->image().isNull());
        QVERIFY(!find("Preview"));
        qInfo() << "SCROLL_TEST_REJECTED" << scroll->message();
        click(controls, "retry");
        QTRY_VERIFY(find("Select"));
        QTest::keyClick(find("Select"), Qt::Key_Escape);
        QTRY_VERIFY(!scroll->active());
        return;
    }
    QVERIFY2(scroll->status() != "failed", qPrintable(scroll->message()));
    const auto attached = scroll->m_region;
    qInfo() << "SCROLL_TEST_TARGET" << attached;
    const auto nativeCrop = scroll->m_backend->nativePixelCrop();
    const auto clipped = scroll->m_backend->clippedDocumentEdges();
    qInfo() << "SCROLL_TEST_NATIVE" << nativeCrop;
    const auto expected = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_REGION");
    if (!expected.isEmpty()) {
        const auto actual = QString("%1,%2,%3,%4").arg(attached.x()).arg(attached.y())
                                .arg(attached.width()).arg(attached.height());
        QCOMPARE(actual, expected);
    }
    if (leftPane) {
        QVERIFY(attached.contains(hit));
        QVERIFY(attached.right() < region.center().x());
    }
    QVERIFY(!controls->frameGeometry().intersects(attached));
    const QPoint afterAttach = QCursor::pos();
    qInfo() << "SCROLL_TEST_POINTER" << park << hit << afterAttach;
    if (park == "title") {
        QVERIFY(!attached.contains(afterAttach));
        QVERIFY(!controls->frameGeometry().contains(afterAttach));
    } else if (park == "automatic") {
#ifdef Q_OS_MACOS
        QCOMPARE(afterAttach.y(), hit.y());
        QVERIFY(afterAttach.x() < attached.left() || afterAttach.x() > attached.right());
#else
        QVERIFY(afterAttach.y() < attached.top());
#endif
        QCOMPARE(platform->targetAt(QRect(afterAttach, QSize(1, 1))).pid, pid);
    } else if (qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_PARK"))
        QCursor::setPos(controls->frameGeometry().center());
    QVERIFY(controls->flags().testFlag(Qt::NoDropShadowWindowHint));
    const auto logDir = qEnvironmentVariable("SNAPTRAY_SCROLL_TEST_EVIDENCE");
    if (manualTravel > 0) {
        // The fixture drives its own scroll, including a gap and a rewind.
        QVERIFY(scroll->manual());
        QTRY_VERIFY_WITH_TIMEOUT(scroll->pixels() > 0, 5000);
        const int seed = scroll->pixels();
        QVERIFY(!scroll->thumbnail().isNull());
        auto* root = controls->rootObject();
        auto* thumbnail = root->findChild<QQuickItem*>("liveThumbnail");
        auto* instruction = root->findChild<QQuickItem*>("captureInstruction");
        auto* finish = root->findChild<QQuickItem*>("finish");
        QVERIFY(thumbnail && instruction && finish);
        const auto checkToolbar = [&](const QString& stage) {
            QTRY_COMPARE(thumbnail->property("image").value<QImage>(), scroll->thumbnail());
            QVERIFY(!instruction->property("truncated").toBool());
            QCOMPARE(finish->isEnabled(), scroll->canFinish());
            if (!logDir.isEmpty())
                QVERIFY(controls->grabWindow().save(QDir(logDir).filePath(stage + ".png")));
        };
        QTRY_VERIFY_WITH_TIMEOUT(scroll->recovering(), 15000);
        QVERIFY(!scroll->canFinish());
        QVERIFY(scroll->pixels() > seed);
        QVERIFY(!scroll->message().isEmpty());
        const auto held = scroll->thumbnail();
        checkToolbar("warning");
        const int expectedRows = seed + qRound(manualTravel * screen->devicePixelRatio());
        QTRY_VERIFY_WITH_TIMEOUT(scroll->canFinish() && scroll->pixels() == expectedRows, 20000);
        QVERIFY(!scroll->recovering());
        QVERIFY(scroll->message().isEmpty());
        QVERIFY(scroll->thumbnail() != held);
        checkToolbar("recovered");
        click(controls, "finish");
        QTRY_VERIFY(find("Preview"));
        QCOMPARE(scroll->image().height(), expectedRows);
        QVERIFY(!scroll->complete());
        if (!logDir.isEmpty())
            QVERIFY(scroll->image().save(QDir(logDir).filePath("manual.png")));
        scroll->cancel();
        return;
    }
    int last = 0;
    int joins = 0;
    bool sentInput = false;
    int inputs = 0;
    int inputOrigin = 0;
    bool pendingInput = false;
    bool savedPair = false;
    bool savedRejection = false;
    QString finishNotice;
    QString pendingNotice;
    bool needsPair = false;
    QObject evidenceLifetime;
    connect(scroll, &SnapTray::WindowScrollCapture::changed, &evidenceLifetime, [&] {
        sentInput |= scroll->m_sent;
        // A native input can supply a witness without extending the export.
        // The request limit and measured displacement are physical pixels.
        const int at = scroll->m_rows + scroll->m_witness.step;
        if (scroll->m_sent && !pendingInput) {
            inputOrigin = at;
            const auto& request = scroll->m_backend->lastRequest();
            qInfo() << "SCROLL_TEST_INPUT" << ++inputs << scroll->m_requestedRows
                    << snaptray::scrollcapture::scrollMethodName(request.method)
                    << request.amount << QString::number(request.percent, 'g', 17);
        } else if (pendingInput && !scroll->m_sent && scroll->status() == "capturing") {
            qInfo() << "SCROLL_TEST_MOVE" << inputs << at - inputOrigin;
            QVERIFY(scroll->m_confirmedMs >= scroll->m_firstStableMs + 150);
            qInfo() << "SCROLL_TEST_SETTLE" << scroll->m_firstStableMs << scroll->m_confirmedMs;
        }
        pendingInput = scroll->m_sent;
        if (scroll->status() == "checking") {
            if (scroll->m_finishRequested) finishNotice = expectedFinishNotice(*scroll);
            if (scroll->m_witness.step) pendingNotice = expectedFinishNotice(*scroll);
            needsPair = scroll->m_sequence.covered() && !scroll->m_witness.step;
        }
        if (!savedRejection && !logDir.isEmpty() && !scroll->m_rejected.isNull()) {
            savedRejection = true;
            QVERIFY(scroll->m_rejected.save(QDir(logDir).filePath("rejected.png")));
        }
        if (scroll->m_busy && !savedPair && !logDir.isEmpty()) {
            savedPair = true;
            scroll->m_previous.save(QDir(logDir).filePath("before.png"));
            scroll->grab().save(QDir(logDir).filePath("after.png"));
        }
        if (scroll->pixels() > last) {
            if (last > 0) ++joins;
            last = scroll->pixels();
            qInfo() << "SCROLL_TEST_ROWS" << last;
            const int tail = scroll->m_sequence.withheld();
            for (const auto& rect : scroll->m_sequence.overlays()) {
                qInfo() << "SCROLL_TEST_OVERLAY" << rect.x() << rect.y() << rect.width() << rect.height();
            }
            qInfo() << "SCROLL_TEST_GEOMETRY" << scroll->m_rows - scroll->m_previous.height()
                    << scroll->m_rows - last - tail << tail;
            if (scroll->m_verified)
                qInfo() << "SCROLL_TEST_POSITION" << snaptray::scrollcapture::toJson(*scroll->m_verified);
            if (!logDir.isEmpty())
                QVERIFY(scroll->m_previous.save(QDir(logDir).filePath(QString("accepted-%1.png").arg(last))));
        }
    });
    // A public page can change between trials. Classify its first step
    // with the same assertions as a known refusal or a short export.
    const bool classify = stop == "classify";
    const bool pixelLimit = stop == "pixels";
    const bool publicPage = stop == "public" || pixelLimit;
    const bool finishEarly = stop == "finish" || classify;
    // A rounded first frame can already exceed the fractional device height.
    // Wait for an accepted join before testing either interruption.
    if (stop == "reject") {
        QTRY_COMPARE_WITH_TIMEOUT(scroll->status(), QStringLiteral("failed"), 6500);
    } else {
        // A short document can reach its endpoint on the first join.
        // It may already be finalizing when the event loop returns.
        // A page that stops after one join is already in the preview.
        QTRY_VERIFY2_WITH_TIMEOUT(scroll->canFinish() || scroll->status() == "failed"
                                  || scroll->status() == "preview" || (publicPage && joins > 0),
                                  qPrintable(scroll->message()), 6500);
    }
    if (stop == "reject" || (classify && scroll->status() == "failed")) {
        // A preflight error is not proof of a post-input guard.
        QVERIFY2(sentInput, qPrintable(scroll->message()));
        QCOMPARE(joins, 0);
        QVERIFY(!scroll->m_backend);
        QVERIFY(scroll->image().isNull());
        QVERIFY(!find("Preview"));
        qInfo() << "SCROLL_TEST_REJECTED" << scroll->message();
        click(controls, "retry");
        QTRY_VERIFY(find("Select"));
        scroll->cancel();
        QVERIFY(!scroll->active());
        return;
    }
    QVERIFY2(scroll->status() != "failed", qPrintable(scroll->message()));
    // A page that ends on its first join is already in the preview, and
    // the controls are gone with the capture.
    if (!logDir.isEmpty() && find("Controls") == controls && (!publicPage || scroll->canFinish()))
        QVERIFY(controls->grabWindow().save(QDir(logDir).filePath("hud.png")));
    if (stop == "cover" || stop == "focus") {
        // Separate a small interior occlusion from losing the foreground.
        // Neither window covers the original click or the entire viewport.
        const bool cover = stop == "cover";
        QWindow blocker;
        blocker.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        blocker.setFlag(Qt::WindowDoesNotAcceptFocus, cover);
        const QPoint origin = cover ? attached.topLeft() : controls->geometry().topLeft();
        blocker.setGeometry(QRect(origin + QPoint(12, 12), QSize(32, 32)));
        QVERIFY(!blocker.geometry().contains(region.center()));
        QCOMPARE(blocker.geometry().intersects(attached), cover);
        blocker.show();
        if (!cover) blocker.requestActivate();
        QVERIFY(QTest::qWaitForWindowExposed(&blocker));
#ifdef Q_OS_WIN
        // Windows may decline requestActivate(). Never count an active
        // Qt tool group as evidence of an actual foreground change.
        const auto foreground = [&] {
            return GetForegroundWindow() == reinterpret_cast<HWND>(blocker.winId());
        };
        QTRY_COMPARE(foreground(), !cover);
#else
        QTRY_COMPARE(blocker.isActive(), !cover);
#endif
        // The interruption ends the capture. Joins verified before it stay.
        QTRY_VERIFY2_WITH_TIMEOUT(find("Preview") || scroll->status() == "failed",
                                  qPrintable(scroll->message()), 6500);
        QVERIFY2(find("Preview"), qPrintable(scroll->message()));
        QVERIFY(!scroll->m_backend);
        QVERIFY(!scroll->notice().isEmpty());
        QCOMPARE(scroll->image().height(), last);
        qInfo() << "SCROLL_TEST_STOPPED" << scroll->notice() << scroll->image().size();
        blocker.hide();
        scroll->cancel();
        QVERIFY(!scroll->active());
        return;
    }
    if (stop == "cancel") {
        click(controls, "cancel");
        QTest::qWait(500);
        QVERIFY(!scroll->active());
        QVERIFY(scroll->image().isNull());
        QVERIFY(!find("Preview"));
        return;
    }
    const bool column = stop == "column";
    const bool articleLimit = stop == "article-limit";
    if (column || articleLimit) {
        QVERIFY(!nativeCrop.isEmpty());
        QVERIFY(scroll->m_backend);
        QVERIFY(!scroll->m_backend->hasFullViewport());
    }
    // In article-limit mode don't click Finish. The article must stop the input.
    if (stop == "sequence" || column) {
        const int minimum = qEnvironmentVariableIntValue("SNAPTRAY_SCROLL_TEST_JOINS");
        // Short articles may end before the ten-step timing trial.
        if (column) QVERIFY(minimum >= 2);
        else QVERIFY(minimum >= 10);
        QTRY_VERIFY_WITH_TIMEOUT(joins >= minimum || scroll->status() == "failed", 30000);
        QVERIFY2(scroll->canFinish(), qPrintable(scroll->message()));
        click(controls, "finish");
    }
    if (finishEarly) click(controls, "finish");
    // An uninterrupted public page can run to the controller's step
    // budget with raw PNG evidence enabled on every join.
    constexpr int publicTimeoutMs = 240000;
    QTRY_VERIFY_WITH_TIMEOUT(find("Preview") || scroll->status() == "failed",
                             publicPage || stop == "stationary" ? publicTimeoutMs : 45000);
    QVERIFY2(find("Preview"), qPrintable(scroll->message()));
    auto* preview = find("Preview");
    QVERIFY(QTest::qWaitForWindowExposed(preview));
    QTest::qWait(200);
    const auto image = scroll->image();
    if (park == "automatic") QCOMPARE(QCursor::pos(), hit);
    // Animated areas are reported in addition to how the run ended.
    auto ending = scroll->notice();
    const auto animated = SnapTray::WindowScrollCapture::tr("Contains %n animated area(s) that were not verified.",
                                                            nullptr, scroll->m_spotCount);
    if (scroll->m_spotCount > 0 && ending.endsWith(animated)) ending = ending.chopped(animated.size()).trimmed();
    if (stop == "stationary") qInfo() << "SCROLL_TEST_SPOTS" << scroll->m_spotCount;
    // An uninterrupted run ends at a frame that is still on screen.
    if (stop == "stationary" && ending.isEmpty()) {
        // A source that reports its endpoint stops there without a notice.
        QCOMPARE(scroll->coverage(), upward ? SnapTray::WindowScrollCapture::tr("Reached the top · partial capture")
                                            : SnapTray::WindowScrollCapture::tr("Reached the bottom · partial capture"));
        if (!scroll->notice().isEmpty()) qInfo() << "SCROLL_TEST_NOTICE" << scroll->notice();
    } else if (stop == "stationary") {
        // The run ends where the page stops moving or at the size limit.
        QCOMPARE(scroll->coverage(), SnapTray::WindowScrollCapture::tr("Stopped early"));
        QVERIFY2(stationaryStop(ending, pendingNotice), qPrintable(scroll->notice()));
        qInfo() << "SCROLL_TEST_NOTICE" << scroll->notice();
    } else if (finishEarly || stop == "sequence" || column || articleLimit) {
        QCOMPARE(ending, finishNotice);
    } else if (pixelLimit || (publicPage && !scroll->notice().isEmpty())) {
        QCOMPARE(scroll->coverage(), SnapTray::WindowScrollCapture::tr("Stopped early"));
        qInfo() << "SCROLL_TEST_NOTICE" << scroll->notice();
        QVERIFY2(scroll->notice().endsWith(SnapTray::WindowScrollCapture::tr("Capture limit reached.")),
                 qPrintable(scroll->notice()));
        if (pixelLimit) {
            QVERIFY(scroll->m_session.remaining() > 0);
            constexpr int gridRowsAt125 = 5;
            QCOMPARE(image.devicePixelRatio(), 1.25);
            const auto unused = snaptray::scrollcapture::kDefaultMaxScrollContentPixels
                - qint64(image.width()) * image.height();
            QVERIFY(unused >= 0 && unused < qint64(gridRowsAt125) * image.width());
            qInfo() << "SCROLL_TEST_UNUSED_PIXELS" << unused;
        }
#ifdef Q_OS_WIN
        else {
            QVERIFY(stepLimitReached(scroll->m_session.remaining(), needsPair));
            if (scroll->m_session.remaining() == 1) qInfo() << "SCROLL_TEST_PAIR_LIMIT";
        }
#endif
    } else {
        QVERIFY2(scroll->notice().isEmpty(), qPrintable(scroll->notice()));
    }
    if (clipped) {
        QCOMPARE(scroll->clippingWarning().contains(SnapTray::WindowScrollCapture::tr("Top edge clipped.")),
                 clipped.testFlag(Qt::TopEdge));
        QCOMPARE(scroll->clippingWarning().contains(SnapTray::WindowScrollCapture::tr("Bottom edge clipped.")),
                 clipped.testFlag(Qt::BottomEdge));
        qInfo() << "SCROLL_TEST_CLIPPED" << scroll->clippingWarning();
        if (!logDir.isEmpty())
            QVERIFY(preview->grabWindow().save(QDir(logDir).filePath("clipped.png")));
    }
    const auto scale = image.devicePixelRatio();
    const int fullWidth = nativeCrop.isEmpty() ? qRound(attached.width() * scale) : nativeCrop.width();
    if (scroll->m_columnCount) qInfo() << "SCROLL_TEST_COLUMNS" << scroll->m_columnStart << scroll->m_columnCount;
    QCOMPARE(image.width(), scroll->m_columnCount ? scroll->m_columnCount : fullWidth);
    QCOMPARE(image.height(), last);
    if (finishEarly) QVERIFY(image.height() < attached.height() * scale * 2);
    QVERIFY(image.height() > qRound(attached.height() * scale));
    qInfo() << "SCROLL_TEST_COVERAGE" << scroll->coverage();
    if (articleLimit) QVERIFY(joins >= 2);
    if (finishEarly || stop == "sequence" || column || articleLimit)
        QCOMPARE(scroll->coverage(), SnapTray::WindowScrollCapture::tr("Stopped early"));
    if (qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_TEST_FULL")) {
        QVERIFY(scroll->complete());
        QCOMPARE(scroll->coverage(), SnapTray::WindowScrollCapture::tr("Full scroll range verified"));
    }
    auto* copyButton = preview->rootObject()->findChild<QQuickItem*>("copy");
    QVERIFY(copyButton);
    QCOMPARE(copyButton->property("text").toString(),
             QCoreApplication::translate("Preview", scroll->complete() ? "Copy" : "Copy segment"));
    qInfo() << "SCROLL_TEST_RESULT" << image.size() << scale;
    FileSettingsManager::instance().saveScreenshotPath(output.path());
    FileSettingsManager::instance().saveAutoSaveScreenshots(true);
    click(preview, "save");
    QTRY_VERIFY(!scroll->delivering());
    const auto files = QDir(output.path()).entryList({"*.png"}, QDir::Files);
    QCOMPARE(files.size(), 1);
    auto saved = QImage(output.filePath(files.first())).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(saved.size(), image.size());
    QVERIFY(saved.constBits());
    QVERIFY(std::equal(saved.constBits(), saved.constBits() + saved.sizeInBytes(), image.constBits()));
    if (!logDir.isEmpty()) {
        QTest::qWait(240);
        QVERIFY(saved.save(QDir(logDir).filePath("segment.png")));
        QVERIFY(preview->grabWindow().save(QDir(logDir).filePath("preview.png")));
    }
    saved = {};
    if (hasDisposableClipboard()) {
        click(preview, "copy");
        QTRY_VERIFY(!scroll->delivering());
        QCOMPARE(QGuiApplication::clipboard()->image().size(), image.size());
    }
    click(preview, "pin");
    QTRY_COMPARE(app.m_pinWindowManager->windowCount(), 1);
    QVERIFY(!scroll->active());
    QVERIFY(app.canStartRegionCapture());
}
#endif

void tst_MainApplicationTrayMenu::delayedCapture_trayPresetStartsCountdownAndRemembersDelay()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();
    CaptureManager* captureManager = application.m_captureManager;
    QSignalSpy cancelled(captureManager, &CaptureManager::captureCancelled);
    QSignalSpy started(captureManager, &CaptureManager::captureStarted);

    QAction* fiveSeconds = application.m_delayedCapturePresetActions.at(1);
    QCOMPARE(fiveSeconds->data().toInt(), 5);
    fiveSeconds->trigger();

    QVERIFY(captureManager->isDelayedCapturePending());
    QCOMPARE(captureManager->delayedCaptureRemainingSeconds(), 5);
    QCOMPARE(RegionCaptureSettingsManager::instance().delayedCaptureSeconds(), 5);
    QVERIFY(fiveSeconds->isChecked());
    QVERIFY(application.m_cancelDelayedCaptureAction->isVisible());
    QVERIFY(!application.m_delayedCaptureMenu->isEnabled());
    QCOMPARE(started.count(), 0);

    // Another preset during the countdown is ignored and must not move the check mark.
    QAction* tenSeconds = application.m_delayedCapturePresetActions.at(2);
    tenSeconds->trigger();
    QCOMPARE(captureManager->delayedCaptureRemainingSeconds(), 5);
    QCOMPARE(RegionCaptureSettingsManager::instance().delayedCaptureSeconds(), 5);
    QVERIFY(fiveSeconds->isChecked());
    QVERIFY(!tenSeconds->isChecked());

    // Region and full screen capture stay out while the countdown owns the screen.
    application.onRegionCapture();
    application.onFullScreenCapture();
    QCOMPARE(started.count(), 0);
    QVERIFY(!captureManager->isFullScreenCaptureInProgress());

    application.m_cancelDelayedCaptureAction->trigger();
    QVERIFY(!captureManager->isDelayedCapturePending());
    QVERIFY(!captureManager->isActive());
    QCOMPARE(cancelled.count(), 1);
    QVERIFY(!application.m_cancelDelayedCaptureAction->isVisible());
    QVERIFY(application.m_delayedCaptureMenu->isEnabled());
    QCOMPARE(started.count(), 0);
}

void tst_MainApplicationTrayMenu::pinFromImageWaitsForCaptureToFinish()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication app;
    app.initialize();
    const bool previous = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([previous] {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previous);
    });
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    int opened = 0;
    QTimer dismiss;
    connect(&dismiss, &QTimer::timeout, &app, [&] {
        if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            ++opened;
            dialog->reject();
        }
    });
    dismiss.start(0);
    app.m_captureManager->m_delayedCapturePending = true;
    app.onHotkeyAction(SnapTray::HotkeyAction::PinFromImage);
    app.m_pinFromImageAction->trigger();
    app.m_captureManager->m_delayedCapturePending = false;
    QCOMPARE(opened, 0);
    app.onHotkeyAction(SnapTray::HotkeyAction::PinFromImage);
    QCOMPARE(opened, 1);
}

void tst_MainApplicationTrayMenu::delayedCapture_hotkeyTogglesCountdownWithRememberedDelay()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    RegionCaptureSettingsManager::instance().setDelayedCaptureSeconds(10);

    MainApplication application;
    application.initialize();
    CaptureManager* captureManager = application.m_captureManager;
    QSignalSpy cancelled(captureManager, &CaptureManager::captureCancelled);

    application.onHotkeyAction(SnapTray::HotkeyAction::DelayedRegionCapture);
    QVERIFY(captureManager->isDelayedCapturePending());
    QCOMPARE(captureManager->delayedCaptureRemainingSeconds(), 10);
    QVERIFY(application.m_cancelDelayedCaptureAction->isVisible());

    // Pressing the hotkey again cancels the countdown.
    application.onHotkeyAction(SnapTray::HotkeyAction::DelayedRegionCapture);
    QVERIFY(!captureManager->isDelayedCapturePending());
    QCOMPARE(cancelled.count(), 1);
    QVERIFY(!application.m_cancelDelayedCaptureAction->isVisible());

    // CLI commands preempt a pending countdown like any other active capture.
    application.onHotkeyAction(SnapTray::HotkeyAction::DelayedRegionCapture);
    QVERIFY(captureManager->isDelayedCapturePending());
    SnapTray::CLI::IPCMessage command;
    command.command = QStringLiteral("pin");  // no file/clipboard option: nothing to pin
    application.handleCLICommand(command.toJson());
    QVERIFY(!captureManager->isDelayedCapturePending());
    QCOMPARE(cancelled.count(), 2);
}

void tst_MainApplicationTrayMenu::updateTrayMenuHotkeyText_marksFailedHotkeyUnavailable()
{
    using namespace SnapTray;

    manager().shutdown();
    clearAllTestSettings();
    manager().m_registerHotkeyOverride = [](HotkeyAction, const QString&) {
        return true;
    };
    manager().initialize();

    QVERIFY(manager().updateHotkey(HotkeyAction::PinFromImage, QStringLiteral("F9")));
    QVERIFY(!manager().updateHotkey(HotkeyAction::RegionCapture, QStringLiteral("F9")));
    QCOMPARE(manager().getConfig(HotkeyAction::RegionCapture).status, HotkeyStatus::Failed);

    MainApplication application;
    QAction regionAction(&application);
    application.m_regionCaptureAction = &regionAction;

    application.updateTrayMenuHotkeyText();

    QCOMPARE(regionAction.text(),
             MainApplication::tr("%1 (%2)")
                 .arg(MainApplication::tr("Region Capture"), QStringLiteral("F9 unavailable")));
}

void tst_MainApplicationTrayMenu::updateTrayMenuHotkeyText_usesTranslatedPasteLabel()
{
    QTranslator translator;
    QVERIFY2(translator.load(translationFilePath()),
             qPrintable(QStringLiteral("Failed to load translation file: %1")
                            .arg(translationFilePath())));
    QVERIFY(QCoreApplication::installTranslator(&translator));

    MainApplication application;
    QAction pasteAction(&application);
    application.m_pasteAction = &pasteAction;

    application.updateTrayMenuHotkeyText();

    const QString translatedBaseName = QCoreApplication::translate("MainApplication", "Paste");
    const QString displayHotkey = SnapTray::HotkeyManager::formatKeySequence(
        manager().getConfig(SnapTray::HotkeyAction::PasteFromClipboard).keySequence);

    QCOMPARE(translatedBaseName, QString::fromUtf8("貼上"));
    QVERIFY(!displayHotkey.isEmpty());
    QCOMPARE(pasteAction.text(),
             QCoreApplication::translate("MainApplication", "%1 (%2)")
                 .arg(translatedBaseName, displayHotkey));

    QCoreApplication::removeTranslator(&translator);
}

void tst_MainApplicationTrayMenu::initialize_directDownload_addsEnabledCheckForUpdatesActionBeforeSettings()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();

    QVERIFY(g_fakeUpdateService != nullptr);
    QVERIFY(g_fakeUpdateService->initializeCalled);
    QVERIFY(application.m_checkForUpdatesAction != nullptr);
    QVERIFY(application.m_checkForUpdatesAction->isEnabled());
    QCOMPARE(application.m_checkForUpdatesAction->text(),
             MainApplication::tr("Check for Updates"));

    const QList<QAction*> actions = application.m_trayMenu->actions();
    const int checkIndex = actions.indexOf(application.m_checkForUpdatesAction);
    int settingsIndex = -1;
    for (int i = 0; i < actions.size(); ++i) {
        if (actions.at(i) && actions.at(i)->text() == MainApplication::tr("Settings")) {
            settingsIndex = i;
            break;
        }
    }

    QVERIFY(checkIndex >= 0);
    QVERIFY(settingsIndex >= 0);
    QCOMPARE(checkIndex + 1, settingsIndex);
}

void tst_MainApplicationTrayMenu::initialize_hidesRecordingActionWhenUnsupported()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();

    const bool supported = SnapTray::currentPlatformCapabilities().supportsRecording;
    QCOMPARE(application.m_fullScreenRecordingAction != nullptr, supported);
    if (supported) {
        QVERIFY(application.m_trayMenu->actions().contains(application.m_fullScreenRecordingAction));
        QVERIFY(application.m_fullScreenRecordingAction->text().contains(MainApplication::tr("Record Screen")));
    }
    QCOMPARE(application.m_showRecordingControlsAction != nullptr,
             supported && !SnapTray::currentPlatformCapabilities().recordingControlsInTray);
    if (application.m_showRecordingControlsAction) {
        QVERIFY(!application.m_showRecordingControlsAction->isVisible());
    }
    if (supported) {
        QVERIFY(application.m_pauseRecordingAction);
        QVERIFY(!application.m_pauseRecordingAction->isVisible());
        application.m_recordingManager->m_elapsedTimer.start();
        application.m_recordingManager->m_state = RecordingManager::State::Recording;
        application.updateRecordingActionText();
        QVERIFY(application.m_pauseRecordingAction->isVisible());
        if (application.m_showRecordingControlsAction) {
            QVERIFY(application.m_showRecordingControlsAction->isVisible());
        }
        QCOMPARE(application.m_pauseRecordingAction->text(), QCoreApplication::translate("RecordingControlBar", "Pause Recording"));
        application.m_pauseRecordingAction->trigger();
        QCOMPARE(application.m_recordingManager->state(), RecordingManager::State::Paused);
        QCOMPARE(application.m_pauseRecordingAction->text(), QCoreApplication::translate("RecordingControlBar", "Resume Recording"));
        application.m_recordingManager->m_state = RecordingManager::State::Idle;
        application.updateRecordingActionText();
        QVERIFY(!application.m_pauseRecordingAction->isVisible());
    }

}

void tst_MainApplicationTrayMenu::pauseResumeHotkey_ignoresRepeatsAndOnlyActsWhileCapturing()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    using State = RecordingManager::State;
    RecordingManager* recording = application.m_recordingManager;

    // Idle, preparing or finishing: the hotkey does nothing.
    for (State state : {State::Idle, State::Preparing, State::Countdown, State::Encoding}) {
        recording->m_state = state;
        application.m_hotkeyHolds = {};
        application.onHotkeyAction(SnapTray::HotkeyAction::PauseResumeRecording);
        QCOMPARE(recording->state(), state);
    }

    recording->m_elapsedTimer.start();
    recording->m_state = State::Recording;
    application.m_hotkeyHolds = {};
    application.onHotkeyAction(SnapTray::HotkeyAction::PauseResumeRecording);
    QCOMPARE(recording->state(), State::Paused);
    // Holding the key: auto-repeat for longer than the old 400 ms throttle
    // must not resume (PR #165 review).
    constexpr int kRepeatMs = 40;
    for (int i = 0; i < 15; ++i) {
        QTest::qWait(kRepeatMs);
        application.onHotkeyAction(SnapTray::HotkeyAction::PauseResumeRecording);
        QCOMPARE(recording->state(), State::Paused);
    }
    // Released, then a deliberate second press resumes.
    emit SnapTray::HotkeyManager::instance().actionReleased(SnapTray::HotkeyAction::PauseResumeRecording);
    QTest::qWait(int(SnapTray::HotkeyHoldFilter::kMinIntervalMs) + 50);
    application.onHotkeyAction(SnapTray::HotkeyAction::PauseResumeRecording);
    QCOMPARE(recording->state(), State::Recording);

    // Show Recording Controls has nothing to show without a control bar.
    QVERIFY(!recording->showRecordingControls());
    application.onHotkeyAction(SnapTray::HotkeyAction::ShowRecordingControls);
    QCOMPARE(recording->state(), State::Recording);
    recording->m_state = State::Idle;
}

void tst_MainApplicationTrayMenu::recordingState_updatesTrayIconAndToolTip()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();
    QVERIFY(application.m_trayIcon);
    QVERIFY(!application.m_trayBasePixmap.isNull());

    using State = RecordingManager::State;
    using Status = SnapTray::TrayRecordingStatus;
    RecordingManager* recording = application.m_recordingManager;
    const qint64 idleIconKey = application.m_trayIcon->icon().cacheKey();
    const QString idleToolTip = application.m_trayIcon->toolTip();
    QVERIFY(!idleToolTip.contains(MainApplication::tr("Recording")));

    struct Expectation {
        State state;
        Status status;
        QString text;
    };
    const QList<Expectation> expectations{
        {State::Preparing, Status::Preparing, MainApplication::tr("Preparing to record")},
        {State::Countdown, Status::Countdown, MainApplication::tr("Recording starts soon")},
        {State::Recording, Status::Recording, MainApplication::tr("Recording")},
        {State::Paused, Status::Paused, MainApplication::tr("Recording paused")},
        {State::Encoding, Status::Finalizing, MainApplication::tr("Finishing recording")},
    };

    QSet<qint64> activeIconKeys;
    for (const auto& expected : expectations) {
        recording->setState(expected.state);
        QCOMPARE(application.m_trayRecordingStatus, expected.status);
        const qint64 iconKey = application.m_trayIcon->icon().cacheKey();
        QVERIFY2(iconKey != idleIconKey, "an active recording state must badge the tray icon");
        activeIconKeys.insert(iconKey);
        QVERIFY2(application.m_trayIcon->toolTip().contains(expected.text),
                 qPrintable(application.m_trayIcon->toolTip()));
    }
    QCOMPARE(activeIconKeys.size(), expectations.size());

    // Elapsed time is pause-excluded (RecordingManager computes it) and shown
    // only while recording or paused.
    recording->setState(State::Recording);
    emit recording->durationChanged(83'400);
    QVERIFY2(application.m_trayIcon->toolTip().contains(QStringLiteral("1:23")),
             qPrintable(application.m_trayIcon->toolTip()));
    recording->setState(State::Paused);
    QVERIFY(application.m_trayIcon->toolTip().contains(QStringLiteral("1:23")));
    // Audio is listed per source while recording, but not while finishing.
    SnapTray::RecordingAudioStatus audio;
    audio.microphone = SnapTray::AudioSourceState::PermissionDenied;
    audio.systemAudio = SnapTray::AudioSourceState::Active;
    recording->setAudioStatus(audio);
    QVERIFY2(application.m_trayIcon->toolTip().contains(SnapTray::describeRecordingAudioStatus(audio)),
             qPrintable(application.m_trayIcon->toolTip()));
    recording->setState(State::Encoding);
    QVERIFY(!application.m_trayIcon->toolTip().contains(QStringLiteral("1:23")));
    QVERIFY(!application.m_trayIcon->toolTip().contains(SnapTray::describeRecordingAudioStatus(audio)));

    // The preview window is its own indicator; the tray returns to normal.
    recording->setState(State::Previewing);
    QCOMPARE(application.m_trayRecordingStatus, Status::Idle);
    QCOMPARE(application.m_trayIcon->toolTip(), idleToolTip);
    recording->setState(State::Idle);
    QCOMPARE(application.m_trayRecordingStatus, Status::Idle);
    QCOMPARE(application.m_trayIcon->toolTip(), idleToolTip);
}

void tst_MainApplicationTrayMenu::onCheckForUpdates_usesSharedSettingsWindowFlowWithoutShowingSettings()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();

    QVERIFY(application.m_settingsWindow.isNull());

    application.onCheckForUpdates();

    QVERIFY(g_fakeUpdateService != nullptr);
    QCOMPARE(g_fakeUpdateService->interactiveCheckCount, 1);
    QVERIFY(!application.m_settingsWindow.isNull());
    QVERIFY(!application.m_settingsWindow->isVisible());
}

void tst_MainApplicationTrayMenu::initialize_externalManaged_disablesCheckForUpdatesAction()
{
    installFakeUpdateService(InstallSource::MicrosoftStore, true);

    MainApplication application;
    application.initialize();

    QVERIFY(application.m_checkForUpdatesAction != nullptr);
    QVERIFY(!application.m_checkForUpdatesAction->isEnabled());
}

void tst_MainApplicationTrayMenu::dismissCaptureCardAcknowledgedDuringCountdown()
{
    using namespace SnapTray::CLI;
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    auto* manager = application.m_captureManager;
    auto& prefs = RegionCaptureSettingsManager::instance();
    prefs.setPostCaptureCard(true);
    auto restore = qScopeGuard([&prefs] { prefs.setPostCaptureCard(false); });
    QPixmap sample(48, 32);
    sample.fill(Qt::blue);
    manager->afterScreenshot(sample, ScreenshotOrigin{QStringLiteral("cli-card")}, QGuiApplication::primaryScreen(),
                             CaptureManager::PrimaryAction::Pin, manager->m_postCaptureGeneration);
    QPointer<PostCaptureCard> card = manager->m_postCaptureCard;
    QVERIFY(card && card->isVisible());
    manager->startDelayedRegionCapture(10);
    CLISocketPair pair;
    QVERIFY(pair.open());
    const IPCMessage dismiss{IPCProtocol::kDismissCaptureCard, {}};
    application.handleCLICommand(dismiss.toJson(), pair.serverSide);
    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(response.success);
    QVERIFY(!card || !card->isVisible());
    QVERIFY(manager->isDelayedCapturePending());
    manager->cancelCapture();
}

void tst_MainApplicationTrayMenu::handleCLICommand_deferredUntilFullScreenExportFinishes()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    RegionCaptureSettingsManager::instance().setFullScreenCaptureAction(
        RegionCaptureSettingsManager::FullScreenCaptureAction::CopyToClipboard);

    MainApplication application;
    application.initialize();

    // Hold the full screen capture in its copy phase, after the grab.
    CaptureManager* captureManager = application.m_captureManager;
    captureManager->m_snapshotOverride = [](QScreen* screen) {
        QPixmap pixmap(screen->geometry().size() * screen->devicePixelRatio());
        pixmap.fill(Qt::darkCyan);
        pixmap.setDevicePixelRatio(screen->devicePixelRatio());
        return pixmap;
    };
    PlatformFeatures::ClipboardCopyCompletion finishClipboardWrite;
    captureManager->m_clipboardWriterOverride =
        [&finishClipboardWrite](const QImage&, PlatformFeatures::ClipboardCopyCompletion done) {
            finishClipboardWrite = std::move(done);
        };
    captureManager->startFullScreenCaptureOnScreen(QGuiApplication::primaryScreen());
    QTRY_VERIFY(finishClipboardWrite);
    QVERIFY(captureManager->isFullScreenCaptureInProgress());

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("deferred.png"));
    QImage image(40, 30, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));

    SnapTray::CLI::IPCMessage command;
    command.command = QStringLiteral("pin");
    command.options = {{QStringLiteral("file"), path}};
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);
    application.handleCLICommand(command.toJson());

    // Not dropped, and not run while the export still owns the capture state.
    QTest::qWait(100);
    QCOMPARE(created.count(), 0);
    QCOMPARE(application.m_deferredCLICommands.size(), 1);

    finishClipboardWrite(PlatformFeatures::ClipboardCopyResult::Success);
    QVERIFY(!captureManager->isFullScreenCaptureInProgress());
    QTRY_COMPARE(created.count(), 1);
    QVERIFY(application.m_deferredCLICommands.isEmpty());

    application.m_pinWindowManager->closeAllWindows();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

namespace {

// Finishing a capture records history on a worker thread: keep it out of the
// user's history and drain it before the test ends.
class ScopedTestHistory
{
public:
    ScopedTestHistory()
        : m_previous(qgetenv("SNAPTRAY_HISTORY_DIR"))
        , m_hadPrevious(qEnvironmentVariableIsSet("SNAPTRAY_HISTORY_DIR"))
    {
        qputenv("SNAPTRAY_HISTORY_DIR", m_directory.path().toLocal8Bit());
    }
    ~ScopedTestHistory()
    {
        SnapTray::HistoryRecorder::instance().waitForIdleForTests();
        if (m_hadPrevious) {
            qputenv("SNAPTRAY_HISTORY_DIR", m_previous);
        } else {
            qunsetenv("SNAPTRAY_HISTORY_DIR");
        }
    }
    bool isValid() const { return m_directory.isValid(); }

private:
    QTemporaryDir m_directory;
    QByteArray m_previous;
    bool m_hadPrevious = false;
};

QJsonObject initialRegionJson(const QRect& rect)
{
    return {{SnapTray::CLI::GuiCommand::kResultX, rect.x()},
            {SnapTray::CLI::GuiCommand::kResultY, rect.y()},
            {SnapTray::CLI::GuiCommand::kResultWidth, rect.width()},
            {SnapTray::CLI::GuiCommand::kResultHeight, rect.height()}};
}

QRect testRegionOnPrimaryScreen()
{
    const QRect screen = QGuiApplication::primaryScreen()->geometry();
    return QRect(screen.topLeft() + QPoint(40, 30), QSize(120, 80));
}

} // namespace

void tst_MainApplicationTrayMenu::scriptedGui_finishRepliesWithSelectionAndImage()
{
    using namespace SnapTray::CLI;
    ScopedTestHistory history;
    QVERIFY(history.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.m_captureManager->m_snapshotOverride = solidScreenSnapshot;
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);

    CLISocketPair pair;
    QVERIFY(pair.open());
    const QRect region = testRegionOnPrimaryScreen();
    application.handleCLICommand(
        scriptedGuiCommand({{GuiCommand::kOptionWaitResult, true},
                            {GuiCommand::kOptionWantImage, true},
                            {GuiCommand::kOptionInitialRegion, initialRegionJson(region)}}),
        pair.serverSide);

    QPointer<RegionSelector> selector = application.m_captureManager->m_regionSelector;
    QVERIFY(selector);
    QVERIFY(application.m_captureManager->isScriptedCapturePending());
    // Nothing is answered until the user finishes.
    QTest::qWait(50);
    QCOMPARE(pair.client.bytesAvailable(), qint64(0));
    // Processing events may close the selector (for example, when the desktop
    // is locked). Report a failed precondition instead of aborting the suite
    // inside QTest::keyClick with a null widget.
    QVERIFY2(selector, "Region selector closed while waiting for user input; check desktop availability");

    QTest::keyClick(selector.data(), Qt::Key_Return);

    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(response.success);
    QCOMPARE(response.code, static_cast<int>(CLIResult::Code::Success));
    QCOMPARE(QRect(response.result[GuiCommand::kResultX].toInt(),
                   response.result[GuiCommand::kResultY].toInt(),
                   response.result[GuiCommand::kResultWidth].toInt(),
                   response.result[GuiCommand::kResultHeight].toInt()),
             region);
    QCOMPARE(response.result[GuiCommand::kResultScreen].toInt(),
             QGuiApplication::screens().indexOf(QGuiApplication::primaryScreen()));
    QImage image;
    QVERIFY(image.loadFromData(response.data, "PNG"));
    const qreal dpr = response.result[GuiCommand::kResultDevicePixelRatio].toDouble();
    // Fractional-DPI capture covers both pixel edges, including a fractional
    // origin. Scaling only the size misses the extra edge row at 125%.
    const QRect localRegion = region.translated(-QGuiApplication::primaryScreen()->geometry().topLeft());
    QCOMPARE(image.size(), CoordinateHelper::toPhysicalCoveringRect(localRegion, dpr).size());

    // Script destinations replace the default pin.
    QTRY_VERIFY(!selector);
    QCOMPARE(created.count(), 0);
    QVERIFY(!application.m_captureManager->isScriptedCapturePending());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::scriptedGui_escapeRepliesCancelled()
{
    using namespace SnapTray::CLI;
    ScopedTestHistory history;
    QVERIFY(history.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.m_captureManager->m_snapshotOverride = solidScreenSnapshot;
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);

    CLISocketPair pair;
    QVERIFY(pair.open());
    application.handleCLICommand(
        scriptedGuiCommand({{GuiCommand::kOptionWaitResult, true},
                            {GuiCommand::kOptionWantImage, true},
                            {GuiCommand::kOptionAcceptOnSelect, true}}),
        pair.serverSide);

    QPointer<RegionSelector> selector = application.m_captureManager->m_regionSelector;
    QVERIFY(selector);
    QTest::keyClick(selector.data(), Qt::Key_Escape);

    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(!response.success);
    QCOMPARE(response.code, static_cast<int>(CLIResult::Code::Cancelled));
    QVERIFY(response.data.isEmpty());
    QTRY_VERIFY(!selector);
    QCOMPARE(created.count(), 0);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::scriptedGui_pinOptionPinsTheCapture()
{
    using namespace SnapTray::CLI;
    ScopedTestHistory history;
    QVERIFY(history.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.m_captureManager->m_snapshotOverride = solidScreenSnapshot;
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);

    CLISocketPair pair;
    QVERIFY(pair.open());
    application.handleCLICommand(
        scriptedGuiCommand({{GuiCommand::kOptionWaitResult, true},
                            {GuiCommand::kOptionPin, true},
                            {GuiCommand::kOptionInitialRegion,
                             initialRegionJson(testRegionOnPrimaryScreen())}}),
        pair.serverSide);

    QPointer<RegionSelector> selector = application.m_captureManager->m_regionSelector;
    QVERIFY(selector);
    QTest::keyClick(selector.data(), Qt::Key_Return);

    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(response.success);
    // Only --pin: no image travels back to the CLI.
    QVERIFY(response.data.isEmpty());
    QTRY_COMPARE(created.count(), 1);

    application.m_pinWindowManager->closeAllWindows();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

#ifdef Q_OS_WIN
void tst_MainApplicationTrayMenu::regionHotkeyAcrossVirtualScreens()
{
    const auto screens = QGuiApplication::screens();
    if (QGuiApplication::platformName() != "offscreen" || screens.size() != 2)
        QSKIP("Requires two virtual screens");
    QCOMPARE(screens.first()->devicePixelRatio(), 1.25);
    QCOMPARE(screens.last()->devicePixelRatio(), 1.5);
    MainApplication app;
    auto* manager = new CaptureManager(nullptr, &app);
    app.m_captureManager = manager;
    manager->m_windowDetector = nullptr;
    manager->m_snapshotOverride = solidScreenSnapshot;
    QSignalSpy starts(manager, &CaptureManager::captureStarted);
    QSignalSpy cancels(manager, &CaptureManager::captureCancelled);
    // #534 was observed after 8–11 rounds. Exercise both screens beyond
    // that point without waiting for deferred deletion before reopening.
    constexpr int kRounds = 24;
    for (int i = 0; i < kRounds; ++i) {
        auto* target = screens.at(i % screens.size());
        QCursor::setPos(target->geometry().center());
        QCOMPARE(QGuiApplication::screenAt(QCursor::pos()), target);
        app.onHotkeyAction(SnapTray::HotkeyAction::RegionCapture);
        QPointer<RegionSelector> selector = manager->m_regionSelector;
        QVERIFY(selector && selector->isVisible());
        QCOMPARE(selector->geometry(), target->geometry());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(selector && manager->isActive());
        app.onHotkeyAction(SnapTray::HotkeyAction::RegionCapture);
        QCOMPARE(manager->m_regionSelector.data(), selector.data());
        QCOMPARE(starts.count(), i + 1);
        // After one ordinary drag on each screen, switch the open selector
        // in both directions. Do not let the cursor timer do the switch.
        auto* dragScreen = target;
        if (i >= screens.size() && i < 2 * screens.size()) {
            dragScreen = screens.at((i + 1) % screens.size());
            QCursor::setPos(dragScreen->geometry().center());
            QCOMPARE(QGuiApplication::screenAt(QCursor::pos()), dragScreen);
            QCOMPARE(selector->geometry(), target->geometry());
            app.onHotkeyAction(SnapTray::HotkeyAction::RegionCapture);
            QCOMPARE(manager->m_regionSelector.data(), selector.data());
            QCOMPARE(starts.count(), i + 1);
            QCOMPARE(selector->geometry(), dragScreen->geometry());
            QCOMPARE(RegionSelectorTestAccess::devicePixelRatio(*selector), dragScreen->devicePixelRatio());
        }
        if (i < 2 * screens.size()) {
            // Let the offscreen platform deliver the initial paint on each
            // display. Keep the remaining rounds on the rapid reopen path.
            QVERIFY(QTest::qWaitForWindowExposed(selector.data()));
            // An exposed window alone does not prove it can take input.
            const QPoint anchor(80, 80);
            const QPoint end(320, 240);
            QTest::mousePress(selector.data(), Qt::LeftButton, Qt::NoModifier, anchor);
            QTest::mouseMove(selector.data(), end);
            QTest::mouseRelease(selector.data(), Qt::LeftButton, Qt::NoModifier, end);
            QVERIFY(manager->hasCompleteSelection());
            QCOMPARE(RegionSelectorTestAccess::selectionRect(*selector), QRect(anchor, end));
        }
        QTest::keyClick(selector.data(), Qt::Key_Escape);
        QVERIFY(!manager->isActive());
        QCOMPARE(cancels.count(), i + 1);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
#endif

void tst_MainApplicationTrayMenu::scriptedGui_rejectedWhileCaptureActive()
{
    using namespace SnapTray::CLI;
    ScopedTestHistory history;
    QVERIFY(history.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.m_captureManager->m_snapshotOverride = solidScreenSnapshot;

    application.m_captureManager->startRegionCapture(false);
    QPointer<RegionSelector> existing = application.m_captureManager->m_regionSelector;
    QVERIFY(existing);
    QVERIFY(application.m_captureManager->isActive());

    CLISocketPair pair;
    QVERIFY(pair.open());
    application.handleCLICommand(
        scriptedGuiCommand({{GuiCommand::kOptionWaitResult, true},
                            {GuiCommand::kOptionWantImage, true}}),
        pair.serverSide);

    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(!response.success);
    QCOMPARE(response.code, static_cast<int>(CLIResult::Code::GeneralError));
    QVERIFY2(response.error.contains(QStringLiteral("already in progress")),
             qPrintable(response.error));
    // The open capture is left alone, and no second selector opened.
    QCOMPARE(application.m_captureManager->m_regionSelector.data(), existing.data());

    existing->close();
    QTRY_VERIFY(!existing);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::scriptedGui_recordsLastRegion()
{
    using namespace SnapTray::CLI;
    ScopedTestHistory history;
    QVERIFY(history.isValid());
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.m_captureManager->m_snapshotOverride = solidScreenSnapshot;

    CLISocketPair pair;
    QVERIFY(pair.open());
    const QRect region = testRegionOnPrimaryScreen();
    application.handleCLICommand(
        scriptedGuiCommand({{GuiCommand::kOptionWaitResult, true},
                            {GuiCommand::kOptionInitialRegion, initialRegionJson(region)}}),
        pair.serverSide);
    QPointer<RegionSelector> selector = application.m_captureManager->m_regionSelector;
    QVERIFY(selector);
    QTest::keyClick(selector.data(), Qt::Key_Return);

    IPCResponse response;
    QVERIFY(pair.readResponse(&response));
    QVERIFY(response.success);
    const auto stored = RegionCaptureSettingsManager::instance().lastCaptureRegion();
    QVERIFY(stored.has_value());
    QCOMPARE(stored->globalRect, region);
    QCOMPARE(stored->screenName, QGuiApplication::primaryScreen()->name());
    QTRY_VERIFY(!selector);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::handleCLICommand_removedRecordCommandIsIgnored()
{
    using namespace SnapTray::CLI;

    installFakeUpdateService(InstallSource::DirectDownload, false);

    MainApplication application;
    application.initialize();
    application.m_screenPickerDialog = new DummyScreenPickerDialog(new QObject(), &application);

    IPCMessage message;
    message.command = QStringLiteral("record");
    message.options = QJsonObject{{QStringLiteral("action"), QStringLiteral("toggle")}};

    application.handleCLICommand(message.toJson());

    QVERIFY(application.m_screenPickerDialog != nullptr);
    QCOMPARE(application.m_recordingManager->state(), RecordingManager::State::Idle);

    application.closeScreenPicker();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// PR #205 review: while the recording area selector is open (the recording
// manager is still idle and the screen picker gone), screenshots, canvas
// and pins wait, as they do for the screen picker.
void tst_MainApplicationTrayMenu::areaSelectorHoldsOtherCaptures()
{
    MainApplication application;
    application.m_captureManager = new CaptureManager(nullptr, &application);
    application.m_recordingManager = new RecordingManager(&application);
    QVERIFY(application.canStartRegionCapture());
    QVERIFY(application.canShutdownForUpdate());
    application.m_areaSelector = new SnapTray::QmlRecordingAreaSelector(&application);
    QVERIFY(application.recordingSetupActive());
    QVERIFY(!application.canStartRegionCapture());
    QVERIFY(!application.canShutdownForUpdate());
    QSignalSpy captureStarted(application.m_captureManager, &CaptureManager::captureStarted);
    application.onHotkeyAction(SnapTray::HotkeyAction::RegionCapture);
    application.onHotkeyAction(SnapTray::HotkeyAction::CaptureFullScreen);
    QCOMPARE(captureStarted.count(), 0);
    application.closeAreaSelector();
    QVERIFY(!application.recordingSetupActive());
    QVERIFY(application.canStartRegionCapture());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

#ifdef Q_OS_MACOS
// Earlier cases can leave this app in front with nothing to return to, so CTest
// runs the focus cases on their own.
static bool selectedByName(const QString& function)
{
    const QStringList arguments = QCoreApplication::arguments();
    return std::any_of(arguments.cbegin(), arguments.cend(),
                       [&](const QString& argument) { return argument.startsWith(function); });
}

void tst_MainApplicationTrayMenu::recordingSetupReturnsFocus_data()
{
    QTest::addColumn<bool>("picker");
    QTest::addColumn<bool>("records");
    QTest::newRow("picker cancelled") << true << false;
    QTest::newRow("picker, then recording") << true << true;
    QTest::newRow("area cancelled") << false << false;
    QTest::newRow("area, then recording") << false << true;
}

// #532: the setup takes the keyboard, and its windows are gone before the
// countdown, so the app to return to must be known before they open.
void tst_MainApplicationTrayMenu::recordingSetupReturnsFocus()
{
    QFETCH(bool, picker);
    QFETCH(bool, records);
    if (!selectedByName(QStringLiteral("recordingSetupReturnsFocus")))
        QSKIP("Runs on its own as App_RecordingSetupFocus");
    const auto active = [] { return QGuiApplication::applicationState() == Qt::ApplicationActive; };
    if (QGuiApplication::platformName() != QStringLiteral("cocoa") || active())
        QSKIP("Needs another app in front");

    MainApplication application;
    application.m_captureManager = new CaptureManager(nullptr, &application);
    auto* manager = new RecordingManager(&application);
    application.m_recordingManager = manager;
    RecordingSettingsManager::instance().setPreselectArea(true);
    QScreen* screen = QGuiApplication::primaryScreen();
    if (picker) {
        auto* model = new SnapTray::ScreenPickerViewModel({}, &application);
        auto* dialog = new SnapTray::QmlDialog(
            QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
            model, QStringLiteral("viewModel"), &application);
        application.attachScreenPicker(dialog, model);
        dialog->showCenteredOnScreen(screen);
    } else {
        application.startRecordingOn(screen);
    }
    QTRY_VERIFY(active());

    picker ? application.closeScreenPicker() : application.closeAreaSelector();
    if (records) {
        // Preparation runs without the setup's windows, and the countdown is off.
        manager->m_targetScreen = screen;
        manager->setState(RecordingManager::State::Preparing);
        manager->m_preselectedArea = QRect(screen->geometry().center(), QSize(200, 200));
        manager->showAreaBoundary();
        manager->m_controlBar = new SnapTray::QmlRecordingControlBar(manager);
        manager->m_controlBar->show();
        QTest::qWait(100);
        QVERIFY(active());
        // macOS gives the keyboard to the recording's own window once the
        // countdown closes.
        const WId bar = manager->m_controlBar->winId();
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->handle() && window->winId() == bar) window->requestActivate();
        }
        QTRY_VERIFY(QGuiApplication::focusWindow() && QGuiApplication::focusWindow()->winId() == bar);
        manager->startRecordingAfterCountdown();
        QCOMPARE(manager->state(), RecordingManager::State::Recording);
    }
    QTRY_VERIFY(!active());
    manager->cancelRecording();
}

namespace {
enum class LibraryUse {
    Close, CloseWithOlderPin, CloseAfterCapture, CloseDuringCapture, CloseDuringDialog,
    Capture, Reedit, PinDuringCapture, Pin
};
}
Q_DECLARE_METATYPE(LibraryUse)

void tst_MainApplicationTrayMenu::libraryCloseReturnsFocus_data()
{
    QTest::addColumn<LibraryUse>("use");
    QTest::newRow("closed") << LibraryUse::Close;
    QTest::newRow("closed with an older pin open") << LibraryUse::CloseWithOlderPin;
    QTest::newRow("opened during a capture, closed after it") << LibraryUse::CloseAfterCapture;
    QTest::newRow("closed while the capture is open") << LibraryUse::CloseDuringCapture;
    QTest::newRow("closed while a capture dialog is open") << LibraryUse::CloseDuringDialog;
    QTest::newRow("starts a capture") << LibraryUse::Capture;
    QTest::newRow("reedits an entry") << LibraryUse::Reedit;
    QTest::newRow("pins an entry during a capture") << LibraryUse::PinDuringCapture;
    // Last: the new pin keeps focus, so this app stays in front.
    QTest::newRow("pins an entry") << LibraryUse::Pin;
}

void tst_MainApplicationTrayMenu::libraryCloseReturnsFocus()
{
    QFETCH(LibraryUse, use);
    if (!selectedByName(QStringLiteral("libraryCloseReturnsFocus")))
        QSKIP("Runs on its own as App_LibraryFocus");
    const auto active = [] { return QGuiApplication::applicationState() == Qt::ApplicationActive; };
    if (QGuiApplication::platformName() != QStringLiteral("cocoa") || active())
        QSKIP("Needs another app in front");

    ScopedTestHistory history;
    QVERIFY(history.isValid());
    SnapTray::CaptureSessionWriteRequest entry;
    entry.canvasImage = QImage(200, 120, QImage::Format_RGB32);
    entry.canvasImage.fill(Qt::darkCyan);
    entry.resultImage = entry.canvasImage;
    entry.selectionRect = entry.canvasImage.rect();
    entry.canvasLogicalSize = entry.canvasImage.size();
    entry.annotationsJson = QByteArrayLiteral("{\"items\":[]}");
    QVERIFY(SnapTray::HistoryStore::writeCaptureSession(entry));

    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    auto* captures = application.m_captureManager;
    captures->m_snapshotOverride = solidScreenSnapshot;
    const auto selectorHasFocus = [captures] {
        const auto& selector = captures->m_regionSelector;
        return selector && selector->isVisible() && selector->isActiveWindow();
    };

    const bool duringCapture = use == LibraryUse::CloseAfterCapture || use == LibraryUse::CloseDuringCapture
        || use == LibraryUse::CloseDuringDialog || use == LibraryUse::PinDuringCapture;
    if (use == LibraryUse::CloseWithOlderPin) {
        QPixmap image(80, 80);
        image.fill(Qt::darkCyan);
        QVERIFY(QTest::qWaitForWindowExposed(
            application.m_pinWindowManager->createPinWindow(image, QPoint(100, 100))));
    }
    if (duringCapture) {
        captures->startRegionCapture();
        QTRY_VERIFY(selectorHasFocus());
    }
    QPointer<QWindow> dialog;
    if (use == LibraryUse::CloseDuringDialog) {
        RegionSelectorTestAccess::showOCRResult(*captures->m_regionSelector, QStringLiteral("text"));
        QTRY_VERIFY(QGuiApplication::focusWindow()
                    && QGuiApplication::focusWindow() != captures->m_regionSelector->windowHandle());
        dialog = QGuiApplication::focusWindow();
    }
    application.onHistoryWindow();
    auto* library = application.m_historyWindow.data();
    QTRY_VERIFY(active() && QGuiApplication::focusWindow() == library->view());
    auto* backend = library->findChild<SnapTray::HistoryBackend*>();
    QVERIFY(backend);

    switch (use) {
    case LibraryUse::Close:
    case LibraryUse::CloseWithOlderPin:
        library->view()->close();
        break;
    case LibraryUse::CloseAfterCapture:
        captures->cancelCapture();
        QTRY_VERIFY(!captures->m_regionSelector);
        QTest::qWait(100);
        QCOMPARE(QGuiApplication::focusWindow(), library->view());
        library->view()->close();
        break;
    case LibraryUse::CloseDuringCapture:
        library->view()->close();
        QTRY_VERIFY(selectorHasFocus());
        captures->cancelCapture();
        break;
    case LibraryUse::CloseDuringDialog:
        library->view()->close();
        QTest::qWait(300);
        QCOMPARE(QGuiApplication::focusWindow(), dialog.data());
        QTest::keyClick(QGuiApplication::focusWindow(), Qt::Key_Escape);
        QTRY_VERIFY(!dialog || !dialog->isVisible());
        QTRY_VERIFY(selectorHasFocus());
        captures->cancelCapture();
        break;
    case LibraryUse::Capture:
        emit library->captureRequested();
        QTRY_VERIFY(selectorHasFocus());
        captures->cancelCapture();
        break;
    case LibraryUse::Reedit:
        backend->edit(0);
        QTRY_VERIFY(!library->isVisible() && selectorHasFocus());
        QTest::qWait(100);
        QVERIFY(selectorHasFocus());
        captures->cancelCapture();
        break;
    case LibraryUse::PinDuringCapture: {
        backend->pin(0);
        QTRY_VERIFY(!library->isVisible());
        QTest::qWait(300);
        auto* pin = qobject_cast<PinWindow*>(QApplication::activeWindow());
        QVERIFY(pin && captures->m_regionSelector && captures->m_regionSelector->isVisible());
        pin->close();
        captures->cancelCapture();
        break;
    }
    case LibraryUse::Pin:
        backend->pin(0);
        QTRY_VERIFY(!library->isVisible());
        QTest::qWait(300);
        QVERIFY(active() && qobject_cast<PinWindow*>(QApplication::activeWindow()));
        return;
    }
    QTRY_VERIFY(!active());
}
#endif

void tst_MainApplicationTrayMenu::timedOutRecoveryNotice()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    QStringList shown;
    application.m_recordingWarningToast = [&shown](const QString&, const QString& text) { shown.append(text); };
    // The offscreen Qt platform does not advertise X11 recording.
    if (!application.m_recoverRecordingsAction)
        application.m_recoverRecordingsAction = new QAction(&application);
    application.m_recoverRecordingsAction->setVisible(false);
    SnapTray::RecordingSession::Recoverable pending;
    pending.info.videoPath = "pending.mp4";
    pending.probeTimedOut = true;
    emit application.m_recordingManager->recoveriesFound({pending});
    QCOMPARE(shown.size(), 1);
    QVERIFY(shown.first().contains("timed out"));
    QVERIFY(application.m_recoverRecordingsAction->isVisible());
    pending.probeTimedOut = false;
    pending.probeUnavailable = true;
    emit application.m_recordingManager->recoveriesFound({pending});
    QCOMPARE(shown.size(), 2);
    QVERIFY(shown.last().contains("FFmpeg"));
    QVERIFY(application.m_recoverRecordingsAction->isVisible());
}

void tst_MainApplicationTrayMenu::recoveryWithoutMediaTools()
{
    QTemporaryDir dir;
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    MainApplication application;
    auto* manager = new RecordingManager(&application);
    application.m_recordingManager = manager;
    application.showRecoveryDialog();
    auto* model = application.findChild<SnapTray::RecordingRecoveryViewModel*>();
    QVERIFY(model);
    SnapTray::RecordingSession::Recoverable animation;
    animation.info.videoPath = dir.filePath("SnapTray_Recording_still.gif");
    animation.decodable = true;
    SnapTray::RecordingSession::Recoverable video;
    video.info.videoPath = dir.filePath("SnapTray_Recording_broken.mp4");
    emit manager->recoveriesFound({animation, video});
    QVERIFY(model->recordings().first().toMap().value("canRecover").toBool());
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    QVERIFY(model->recordings().last().toMap().value("needsSetup").toBool());
    QSignalSpy setup(model, &SnapTray::RecordingRecoveryViewModel::setupRequested);
    model->recover(1);
    QCOMPARE(setup.count(), 1);
    auto* installer = model->findChild<SnapTray::FFmpegSetup*>();
    QVERIFY(installer);
    qputenv("PATH", path);
    emit installer->ready();
    QCoreApplication::sendPostedEvents(model, QEvent::MetaCall);
    QVERIFY(model->recordings().first().toMap().value("retrying").toBool());
    model->discard(0);
    QCOMPARE(model->count(), 2);
    emit manager->recoveriesFound({animation, video});
#endif
    QSignalSpy discarded(model, &SnapTray::RecordingRecoveryViewModel::discarded);
    model->discard(1);
    QCOMPARE(discarded.size(), 1);
    QCOMPARE(model->count(), 1);
}

void tst_MainApplicationTrayMenu::areaSelectorHoldsRecordingRecovery()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile video(dir.filePath("recover.mp4"));
    QVERIFY(video.open(QIODevice::WriteOnly));
    video.close();
    MainApplication application;
    auto* manager = new RecordingManager(&application);
    application.m_recordingManager = manager;
    application.showRecoveryDialog();
    auto* model = application.findChild<SnapTray::RecordingRecoveryViewModel*>();
    QVERIFY(model);
    application.m_areaSelector = new SnapTray::QmlRecordingAreaSelector(&application);
    QSignalSpy requested(manager, &RecordingManager::previewRequested);
    emit model->recoverRequested(video.fileName());
    QCOMPARE(requested.count(), 0);
    QCOMPARE(manager->state(), RecordingManager::State::Idle);
    QVERIFY(application.recordingSetupActive());
    application.closeAreaSelector();
    emit model->recoverRequested(video.fileName());
    QCOMPARE(requested.count(), 1);
    QCOMPARE(manager->state(), RecordingManager::State::Previewing);
}

void tst_MainApplicationTrayMenu::previewRejectsLateAreaSelection()
{
    RecordingManager manager;
    manager.setState(RecordingManager::State::Previewing);
    QSignalSpy error(&manager, &RecordingManager::recordingError);
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    // An invalid prompter display would fail validation if the stale request
    // reached setup. Never start a real capture in this regression test.
    manager.startScreenRecording(screen, QRectF(0, 0, 100, 100), screen, QStringLiteral("script"));
    QCOMPARE(error.count(), 0);
    QCOMPARE(manager.state(), RecordingManager::State::Previewing);
}

void tst_MainApplicationTrayMenu::queuedHistoryEntryRechecksCaptureMode()
{
    MainApplication application;
    application.m_captureManager = new CaptureManager(nullptr, &application);
    application.m_recordingManager = new RecordingManager(&application);
    int replayCalls = 0;
    application.m_historyReplayStarter = [&](const QString&) { ++replayCalls; return true; };
    QVERIFY(application.canStartRegionCapture());
    bool queuedResult = true;
    QMetaObject::invokeMethod(&application, [&] {
        queuedResult = application.startHistoryReplay("test-entry");
    }, Qt::QueuedConnection);
    auto* viewModel = new SnapTray::ScreenPickerViewModel();
    auto* picker = new DummyScreenPickerDialog(viewModel, &application);
    application.attachScreenPicker(picker, viewModel);
    QTRY_VERIFY(!queuedResult);
    QCOMPARE(replayCalls, 0);
    QSignalSpy captureStarted(application.m_captureManager, &CaptureManager::captureStarted);
    application.onHotkeyAction(SnapTray::HotkeyAction::RegionCapture);
    application.onHotkeyAction(SnapTray::HotkeyAction::CaptureFullScreen);
    application.onHotkeyAction(SnapTray::HotkeyAction::DelayedRegionCapture);
    QCOMPARE(captureStarted.count(), 0);
    QVERIFY(!application.m_captureManager->isDelayedCapturePending());
    application.closeScreenPicker();
    QVERIFY(application.startHistoryReplay("test-entry"));
    QCOMPARE(replayCalls, 1);
    using State = RecordingManager::State;
    for (State state : {State::Preparing, State::Countdown, State::Recording,
                        State::Paused, State::Encoding}) {
        application.m_recordingManager->m_state = state;
        QVERIFY(!application.canStartRegionCapture());
        QVERIFY(!application.startHistoryReplay("test-entry"));
        application.onRegionCapture();
        application.onFullScreenCapture();
        application.onDelayedCaptureHotkey();
        QCOMPARE(captureStarted.count(), 0);
        QVERIFY(!application.m_captureManager->isDelayedCapturePending());
        QCOMPARE(replayCalls, 1);
    }
    // The preview window is an ordinary window: captures and history replay stay available.
    application.m_recordingManager->m_state = State::Previewing;
    QVERIFY(application.canStartRegionCapture());
    QVERIFY(application.startHistoryReplay("test-entry"));
    QCOMPARE(replayCalls, 2);
    application.m_recordingManager->m_state = State::Idle;
}

void tst_MainApplicationTrayMenu::screenPickerClosed_deletesWrapperAndViewModel()
{
    MainApplication application;
    auto* viewModel = new SnapTray::ScreenPickerViewModel();
    auto* dialog = new DummyScreenPickerDialog(viewModel, &application);

    QPointer<SnapTray::ScreenPickerViewModel> viewModelGuard(viewModel);
    QPointer<DummyScreenPickerDialog> dialogGuard(dialog);

    application.attachScreenPicker(dialog, viewModel);
    dialog->simulateExternalClose();

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QVERIFY(application.m_screenPickerDialog.isNull());
    QVERIFY(application.m_screenPickerViewModel.isNull());
    QVERIFY(dialogGuard.isNull());
    QVERIFY(viewModelGuard.isNull());
}

void tst_MainApplicationTrayMenu::clearAllTestSettings()
{
    clearSetting(SnapTray::kSettingsKeyHotkey);
    clearSetting(SnapTray::kSettingsKeyScreenCanvasHotkey);
    clearSetting(SnapTray::kSettingsKeyPasteHotkey);
    clearSetting(SnapTray::kSettingsKeyQuickPinHotkey);
    clearSetting(SnapTray::kSettingsKeyPinFromImageHotkey);
    clearSetting(SnapTray::kSettingsKeyHistoryWindowHotkey);
    clearSetting(SnapTray::kSettingsKeyTogglePinsVisibilityHotkey);
    clearSetting(SnapTray::kSettingsKeyRecordFullScreenHotkey);
    clearSetting(SnapTray::kSettingsKeyPauseResumeRecordingHotkey);
    clearSetting(SnapTray::kSettingsKeyShowRecordingControlsHotkey);
    clearSetting(SnapTray::kSettingsKeyDelayedRegionCaptureHotkey);
    clearSetting(SnapTray::kSettingsKeySendToDeviceHotkey);
    clearSetting(SnapTray::kSettingsKeyPasteFromDeviceHotkey);

    auto settings = SnapTray::getSettings();
    settings.remove(QString::fromLatin1(SnapTray::kSettingsKeyHotkeyRegistrationCounter));
    settings.remove(QStringLiteral("regionCapture/delayedCaptureSeconds"));
    settings.remove(QStringLiteral("regionCapture/lastRegion"));
    settings.remove(QStringLiteral("regionCapture/lastRegionScreen"));
    settings.remove(QStringLiteral("update/autoCheck"));
    settings.remove(QStringLiteral("update/checkIntervalHours"));
    settings.remove(QStringLiteral("update/lastCheckTime"));
    settings.sync();
}

void tst_MainApplicationTrayMenu::clearSetting(const char* key)
{
    auto settings = SnapTray::getSettings();
    settings.remove(key);
    settings.remove(QString::fromUtf8(key) + QString::fromLatin1(SnapTray::kSettingsKeyHotkeyEnabledSuffix));
    settings.remove(registrationOrderKey(key));
}

QString tst_MainApplicationTrayMenu::registrationOrderKey(const char* key) const
{
    return QString::fromUtf8(key)
        + QString::fromLatin1(SnapTray::kSettingsKeyHotkeyRegistrationOrderSuffix);
}

void tst_MainApplicationTrayMenu::installFakeUpdateService(InstallSource installSource,
                                                           bool externallyManaged,
                                                           UpdateCheckResult result)
{
    InstallSourceDetector::setDetectedSourceForTests(installSource);
    UpdateCoordinator::setServiceFactoryForTests(
        [installSource, externallyManaged, result](UpdateServiceKind, InstallSource) {
            auto service = std::make_unique<FakeUpdateService>();
            service->m_installSource = installSource;
            service->m_externallyManaged = externallyManaged;
            service->interactiveCheckResult = result;
            g_fakeUpdateService = service.get();
            return service;
        });
}

void tst_MainApplicationTrayMenu::cliFilePinUsesImageLoader_data()
{
    QTest::addColumn<int>("orientation");
    QTest::addColumn<bool>("large");
    QTest::addColumn<bool>("positioned");
    QTest::addColumn<bool>("clipboardFile");
    QTest::newRow("rotate90") << 6 << false << false << false;
    QTest::newRow("rotate270") << 8 << false << false << false;
    QTest::newRow("mirror") << 2 << false << true << false;
    QTest::newRow("large") << 1 << true << false << false;
    QTest::newRow("large-positioned") << 1 << true << true << false;
    QTest::newRow("clipboard-rotate90") << 6 << false << false << true;
    QTest::newRow("clipboard-large-positioned") << 1 << true << true << true;
}

void tst_MainApplicationTrayMenu::cliFilePinUsesImageLoader()
{
    QFETCH(int, orientation);
    QFETCH(bool, large);
    QFETCH(bool, positioned);
    QFETCH(bool, clipboardFile);
    if (clipboardFile) REQUIRE_ISOLATED_QT_CLIPBOARD();
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    QScreen* screen = clipboardFile && !positioned ? QGuiApplication::screenAt(QCursor::pos()) : nullptr;
    if (!screen) screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QSize size = large ? screen->availableGeometry().size() * 2 : QSize(120, 80);
    QImage input(size, QImage::Format_RGB32);
    input.fill(Qt::red);
    { QPainter painter(&input); painter.fillRect(QRect(0, 0, size.width()/2, size.height()/2), Qt::blue); }
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(input.save(&buffer, "JPEG", 100));
    QByteArray exif = QByteArray::fromHex("45786966000049492a0008000000010012010300010000000100000000000000");
    exif[24] = char(orientation);
    QByteArray segment = QByteArray::fromHex("ffe10022") + exif;
    jpeg.insert(2, segment);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("oriented \u5716\u7247.jpg"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(jpeg), qint64(jpeg.size()));
    file.close();
    QImageReader reader(path);
    reader.setAutoTransform(false);
    QImage expected = reader.read();
    if (orientation == 6) expected = expected.transformed(QTransform().rotate(90));
    if (orientation == 8) expected = expected.transformed(QTransform().rotate(-90));
    if (orientation == 2) expected = expected.mirrored(true, false);
    expected = convertImageForDisplay(expected);
    const QPoint position = screen->availableGeometry().topLeft() + QPoint(37, 43);
    SnapTray::CLI::IPCMessage command;
    command.command = "pin";
    auto* clipboard = QGuiApplication::clipboard();
    if (clipboardFile) {
        const QString removedPath = dir.filePath("removed.jpg");
        QImage sibling(24, 18, QImage::Format_RGB32);
        sibling.fill(Qt::green);
        QVERIFY(sibling.save(removedPath + QStringLiteral(".png")));
        const QString corruptPath = dir.filePath("corrupt.jpg");
        QFile corrupt(corruptPath);
        QVERIFY(corrupt.open(QIODevice::WriteOnly));
        QVERIFY(corrupt.write("Not a JPEG") > 0);
        corrupt.close();
        QUrl fileUrl = QUrl::fromLocalFile(path);
        if (positioned) {
            fileUrl.setHost(QStringLiteral("localhost"));
        }
        auto* mime = new QMimeData;
        mime->setUrls({QUrl(QStringLiteral("https://example.invalid/image.jpg")),
                       QUrl(QStringLiteral("file://example.invalid/share/image.jpg")),
                       QUrl(QStringLiteral("file::/icons/icons/snaptray.png")),
                       QUrl::fromLocalFile(removedPath),
                       QUrl::fromLocalFile(dir.path()), QUrl::fromLocalFile(corruptPath),
                       fileUrl});
        clipboard->setMimeData(mime);
        command.options = {{"clipboard", true}};
    } else {
        command.options = {{"file", path}};
    }
    if (positioned) { command.options["x"] = position.x(); command.options["y"] = position.y(); }
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);
    // A pin first shown at its unzoomed size can reach a neighbouring monitor;
    // Qt then creates it at that monitor's DPI and misplaces it on mixed-DPI desktops.
    QSize sizeWhenShown;
    connect(application.m_pinWindowManager, &PinWindowManager::windowCreated, application.m_pinWindowManager,
            [&sizeWhenShown](PinWindow* window) { if (window->isVisible()) sizeWhenShown = window->size(); });
    application.handleCLICommand(command.toJson());
    if (clipboardFile) clipboard->setText(QStringLiteral("Replacement clipboard contents"));
    QTRY_COMPARE(created.count(), 1);
    if (clipboardFile) clipboard->clear();
    PinWindow* pin = application.m_pinWindowManager->windows().first();
    const auto placement = computeInitialPinWindowPlacement(QPixmap::fromImage(expected), screen->availableGeometry());
    QCOMPARE(sizeWhenShown, placement.displaySize);
    QCOMPARE(pin->zoomLevel(), placement.zoomLevel);
    QCOMPARE(pin->size(), placement.displaySize);
    QCOMPARE(pin->pos(), positioned ? position : placement.position);
    if (!large) {
        const QImage pixels = pin->exportPixmapForMerge().toImage();
        QCOMPARE(pixels.size(), expected.size());
        for (const QPoint point : {QPoint(10,10), QPoint(expected.width()-11,10),
                                   QPoint(10,expected.height()-11), QPoint(expected.width()-11,expected.height()-11)}) {
            QCOMPARE(pixels.pixelColor(point), expected.pixelColor(point));
        }
    }
    application.m_pinWindowManager->closeAllWindows();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::cliClipboardPinPosition_data()
{
    QTest::addColumn<bool>("text");
    QTest::addColumn<int>("coordinates");
    for (bool text : {false, true}) {
        for (int coordinates = 0; coordinates < 4; ++coordinates) {
            QTest::newRow(qPrintable(QString("%1-%2").arg(text ? "text" : "image").arg(coordinates)))
                << text << coordinates;
        }
    }
}

void tst_MainApplicationTrayMenu::cliClipboardPinPosition()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QFETCH(bool, text);
    QFETCH(int, coordinates);
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    auto* clipboard = QGuiApplication::clipboard();
    if (text) {
        clipboard->setText("Clipboard pin position");
    } else {
        QPixmap image(120, 80);
        image.fill(Qt::green);
        image.setDevicePixelRatio(2.0);
        clipboard->setPixmap(image);
    }
    SnapTray::CLI::IPCMessage command;
    command.command = "pin";
    command.options = {{"clipboard", true}};
    const QPoint requested(-240, -120);
    if (coordinates & 1) command.options["x"] = requested.x();
    if (coordinates & 2) command.options["y"] = requested.y();
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QSignalSpy created(application.m_pinWindowManager, &PinWindowManager::windowCreated);
    application.handleCLICommand(command.toJson());
    QCOMPARE(created.count(), 1);
    auto* pin = application.m_pinWindowManager->windows().first();
    const QPoint centered = screen->geometry().center() - QPoint(pin->width()/2, pin->height()/2);
    QCOMPARE(pin->pos(), coordinates == 3 ? requested : centered);
    application.m_pinWindowManager->closeAllWindows();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    clipboard->clear();
}

void tst_MainApplicationTrayMenu::pasteClipboardFile_data()
{
    QTest::addColumn<bool>("hasPixels");
    QTest::addColumn<bool>("fileRemoved");
    QTest::addColumn<bool>("quitDuringLoad");
    QTest::addColumn<bool>("secondaryScreen");
    QTest::addColumn<bool>("finderCopy");
    QTest::newRow("transparent-png") << false << false << false << false << false;
    QTest::newRow("pixels-url-and-text") << true << false << false << false << false;
    QTest::newRow("removed-file-and-text") << false << true << false << false << false;
    QTest::newRow("quit-during-load") << false << false << true << false << false;
    QTest::newRow("secondary-screen-pixels") << true << false << false << true << false;
    QTest::newRow("secondary-screen-file") << false << false << false << true << false;
    // Finder adds the file type icon (com.apple.icns): the file is pinned, not its icon (#414).
    QTest::newRow("finder-file-icon") << false << false << false << false << true;
}

void tst_MainApplicationTrayMenu::pasteClipboardFile()
{
    QFETCH(bool, hasPixels);
    QFETCH(bool, fileRemoved);
    QFETCH(bool, quitDuringLoad);
    QFETCH(bool, secondaryScreen);
    QFETCH(bool, finderCopy);
    if (finderCopy) REQUIRE_DISPOSABLE_CLIPBOARD();
    REQUIRE_ISOLATED_QT_CLIPBOARD();
#ifndef Q_OS_MACOS
    if (finderCopy) {
        QSKIP("Finder pasteboard contents are macOS only");
    }
#endif
    QScreen* targetScreen = nullptr;
    const QPoint originalCursorPosition = QCursor::pos();
    const auto restoreCursor = qScopeGuard([&] {
        if (targetScreen) {
            QCursor::setPos(originalCursorPosition);
        }
    });
    if (secondaryScreen) {
        for (QScreen* screen : QGuiApplication::screens()) {
            if (screen != QGuiApplication::primaryScreen()) {
                targetScreen = screen;
                break;
            }
        }
        if (!targetScreen) {
            QSKIP("This case requires a second screen");
        }
        QCursor::setPos(targetScreen->geometry().center());
        QTRY_COMPARE(QGuiApplication::screenAt(QCursor::pos()), targetScreen);
    }
    installFakeUpdateService(InstallSource::DirectDownload, false);
    auto application = std::make_unique<MainApplication>();
    application->initialize();

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("transparent.png");
    const QSize fileSize = targetScreen && !hasPixels
        ? targetScreen->availableGeometry().size() * 2
        : QSize(96, 72);
    QImage fileImage(fileSize, QImage::Format_ARGB32);
    fileImage.fill(Qt::transparent);
    fileImage.setPixelColor(20, 20, Qt::red);
    QVERIFY(fileImage.save(path));
    auto* mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(path)});
    mime->setText(QStringLiteral("Clipboard file description"));
    if (hasPixels) {
        QPixmap clipboardPixels(fileSize);
        clipboardPixels.fill(Qt::green);
        mime->setImageData(clipboardPixels);
    }
    auto* clipboard = QGuiApplication::clipboard();
    if (finderCopy) {
        delete mime;
#ifdef Q_OS_MACOS
        writeFinderFileCopyToPasteboard(path);
#endif
        QVERIFY(clipboard->mimeData()->hasImage());
        QVERIFY(clipboard->mimeData()->hasUrls());
    } else {
        clipboard->setMimeData(mime);
    }
    if (fileRemoved) {
        QVERIFY(QFile::remove(path));
    }

    QSignalSpy created(application->m_pinWindowManager, &PinWindowManager::windowCreated);
    application->onPasteFromClipboard();
    if (secondaryScreen && !hasPixels) {
        QCursor::setPos(QGuiApplication::primaryScreen()->geometry().center());
    }
    clipboard->clear();
    if (hasPixels) {
        QCOMPARE(created.count(), 1);
    } else {
        QVERIFY(application->findChild<QFutureWatcherBase*>());
        if (quitDuringLoad) {
            application.reset();
            QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
            QCOMPARE(created.count(), 0);
            return;
        }
        QTRY_VERIFY(!application->findChild<QFutureWatcherBase*>());
        QCOMPARE(created.count(), fileRemoved ? 0 : 1);
    }
    if (!fileRemoved) {
        const auto* pin = application->m_pinWindowManager->windows().first();
        if (targetScreen) {
            QCOMPARE(QGuiApplication::screenAt(pin->geometry().center()), targetScreen);
            if (!hasPixels) {
                const auto placement = computeInitialPinWindowPlacement(
                    QPixmap::fromImage(fileImage), targetScreen->availableGeometry());
                QCOMPARE(pin->pos(), placement.position);
                QCOMPARE(pin->size(), placement.displaySize);
                QCOMPARE(pin->zoomLevel(), placement.zoomLevel);
            }
        }
        const QImage pixels = pin->exportPixmapForMerge().toImage();
        const QColor expectedColor = hasPixels
            ? QColor(Qt::green)
            : convertImageForDisplay(fileImage).pixelColor(20, 20);
        QCOMPARE(pixels.size(), fileImage.size());
        QCOMPARE(pixels.pixelColor(20, 20), expectedColor);
        QCOMPARE(pixels.pixelColor(0, 0).alpha(), hasPixels ? 255 : 0);
    }
    application->m_pinWindowManager->closeAllWindows();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_MainApplicationTrayMenu::recordingWarnings_stayOffTheRecordedScreen()
{
    // PR #170 review: the whole screen is captured and the toast cannot be
    // excluded everywhere (X11 never, Windows only from 10 2004), so a
    // warning toast during recording ended up in the video. Every platform
    // holds warnings until capture ends.
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    QStringList shown;
    application.m_recordingWarningToast = [&shown](const QString&, const QString& text) { shown.append(text); };
    using State = RecordingManager::State;
    RecordingManager* recording = application.m_recordingManager;
    recording->setState(State::Recording);
    emit recording->recordingWarning(QStringLiteral("Frames are being dropped."));
    emit recording->recordingWarning(QStringLiteral("Disk space is low."));
    QVERIFY2(shown.isEmpty(), "a warning toast would be recorded");
    QVERIFY(application.m_trayIcon->toolTip().contains(QStringLiteral("Disk space is low.")));
    // Once the recording stops, everything held is shown, once.
    recording->setState(State::Encoding);
    QCOMPARE(shown.size(), 1);
    QVERIFY(shown.first().contains(QStringLiteral("Frames are being dropped.")));
    QVERIFY(shown.first().contains(QStringLiteral("Disk space is low.")));
    QVERIFY(!application.m_trayIcon->toolTip().contains(QStringLiteral("Disk space is low.")));
    recording->setState(State::Idle);
    QCOMPARE(shown.size(), 1);
    // Outside a recording, warnings show immediately.
    emit recording->recordingWarning(QStringLiteral("Later warning."));
    QCOMPARE(shown.size(), 2);
}

// #225: a tray exit for click-through, shown only when a pin uses it.
void tst_MainApplicationTrayMenu::trayDisableClickThroughItem()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    QVERIFY(application.m_disableClickThroughAction);
    emit application.m_trayMenu->aboutToShow();
    QVERIFY(!application.m_disableClickThroughAction->isVisible());
    if (!PlatformFeatures::instance().capabilities().supportsClickThrough)
        return;
    QPixmap pixmap(120, 80);
    pixmap.fill(Qt::red);
    PinWindow* pin = application.m_pinWindowManager->createPinWindow(pixmap, QPoint(100, 100));
    QVERIFY(pin);
    pin->setClickThrough(true);
    emit application.m_trayMenu->aboutToShow();
    QVERIFY(application.m_disableClickThroughAction->isVisible());
    application.m_disableClickThroughAction->trigger();
    QVERIFY(!pin->isClickThrough());
    application.m_pinWindowManager->closeAllWindows();
}

void tst_MainApplicationTrayMenu::fileImagePinsKeepSourceResolution()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    // Larger than any test screen, so the pin opens below 100%.
    QImage image(6000, 3000, QImage::Format_RGB32);
    image.fill(Qt::red);
    application.onImageLoaded(QStringLiteral("photo.png"), image, std::nullopt, nullptr);
    QCOMPARE(application.m_pinWindowManager->windowCount(), 1);
    PinWindow* pin = application.m_pinWindowManager->windows().first();
    QVERIFY(pin->zoomLevel() < 1.0);
    QVERIFY(pin->keepsSourceResolution());
    application.m_pinWindowManager->closeAllWindows();
}

void tst_MainApplicationTrayMenu::highDpiFilePinPreservesOddPixelDimensions()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("photo@2x.png"));
    QImage image(401, 201, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(path));

    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    application.loadImageForPin(path);
    QTRY_COMPARE(application.m_pinWindowManager->windowCount(), 1);
    PinWindow* pin = application.m_pinWindowManager->windows().first();
    QVERIFY(pin->keepsSourceResolution());
    const QImage decoded = QImageReader(path).read();
    QVERIFY(!decoded.isNull());
    const auto placement = computeInitialPinWindowPlacement(
        QPixmap::fromImage(convertImageForDisplay(decoded)), QGuiApplication::primaryScreen()->availableGeometry());
    QCOMPARE(pin->size(), placement.displaySize);
    pin->setZoomLevel(0.75);
    const QPixmap exported = pin->exportPixmapForMerge();
    QCOMPARE(exported.size(), image.size());
    QCOMPARE(exported.devicePixelRatio(), 1.0);
    application.m_pinWindowManager->closeAllWindows();
}

void tst_MainApplicationTrayMenu::quitPreservesActiveRecording()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    using State = RecordingManager::State;
    auto* recording = application.m_recordingManager;
    for (const auto state : {State::Recording, State::Paused, State::Encoding}) {
        recording->m_state = state;
        QEvent quit(QEvent::Quit);
        QApplication::sendEvent(qApp, &quit);
        QVERIFY(!quit.isAccepted());
        QCOMPARE(recording->state(), State::Encoding);
    }
    recording->m_state = State::Idle;
}

QTEST_MAIN_WRAPPER(tst_MainApplicationTrayMenu, QTEST_QAPP_SETUP(SnapTrayApplication))
#include "tst_MainApplicationTrayMenu.moc"

void tst_MainApplicationTrayMenu::previewCloseDiscardsTemporaryFile_data()
{
    QTest::addColumn<bool>("escape");
    QTest::addColumn<bool>("validVideo");
    QTest::newRow("window-close") << false << true;
    QTest::newRow("escape") << true << true;
    QTest::newRow("invalid-window-close") << false << false;
    QTest::newRow("invalid-escape") << true << false;
}

void tst_MainApplicationTrayMenu::previewCloseDiscardsTemporaryFile()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QFETCH(bool, escape);
    QFETCH(bool, validVideo);
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication application;
    application.initialize();
    QTemporaryDir dir;
    const QString path = dir.filePath("temporary.mp4");
    if (validVideo) {
        std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
        QVERIFY(encoder);
        QVERIFY2(encoder->start(path, QSize(64, 48), 10), qPrintable(encoder->lastError()));
        QImage frame(64, 48, QImage::Format_ARGB32);
        frame.fill(Qt::blue);
        for (int i = 0; i < 3; ++i) {
            QElapsedTimer wait;
            wait.start();
            while (encoder->framesWritten() <= i && wait.elapsed() < 2000) {
                encoder->writeFrame(frame, i * 100);
                if (encoder->framesWritten() <= i) QTest::qWait(5);
            }
            QCOMPARE(encoder->framesWritten(), qint64(i + 1));
        }
        QSignalSpy finished(encoder.get(), &IVideoEncoder::finished);
        encoder->finish();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY(finished.first().first().toBool());
    } else {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("Incomplete recording") > 0);
        file.close();
    }
    application.showRecordingPreview(path, 0, true);
    QVERIFY(application.m_previewBackend);
    QPointer<RecordingPreviewBackend> backend(application.m_previewBackend);
    if (validVideo) QTRY_VERIFY(backend->duration() > 0);
    QSignalSpy discarded(backend, &RecordingPreviewBackend::discardRequested);
    QSignalSpy closed(backend, &RecordingPreviewBackend::closed);
    QWindow* preview = nullptr;
    for (auto* window : QGuiApplication::topLevelWindows()) {
        if (window->title() == "Recording Preview" && window->isVisible()) preview = window;
    }
    QVERIFY(preview);
    // show()/requestActivate() complete asynchronously on Windows. Key events
    // sent before exposure have no active QML focus item to receive Escape.
    QVERIFY(QTest::qWaitForWindowExposed(preview));
#ifdef Q_OS_WIN
    if (escape) {
        preview->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(preview));
    }
#endif
    // Esc and the title-bar close ask first; nothing is deleted yet.
    if (escape) {
        QTest::keyClick(preview, Qt::Key_Escape);
    } else {
        QVERIFY(!preview->close());
    }
    QVERIFY(backend->discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);
    QVERIFY(QFileInfo::exists(path));
    // Confirm with the keyboard: Tab to "Discard", then Enter.
    if (escape) {
        QTest::keyClick(preview, Qt::Key_Tab);
        QTest::keyClick(preview, Qt::Key_Return);
    } else {
        backend->discard();
    }
    QCOMPARE(discarded.count(), 1);
    QCOMPARE(discarded.first().first().toString(), path);
    QCOMPARE(closed.count(), 1);
    QTRY_VERIFY(backend.isNull());
    QTRY_VERIFY(!QFileInfo::exists(path));
#else
    QSKIP("Recording is unsupported on Linux");
#endif
}
