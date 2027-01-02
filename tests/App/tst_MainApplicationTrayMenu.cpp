#include "../ClipboardTestIsolation.h"
#include "MainApplication.h"
#include "ScreenCanvasManager.h"
#include "SnapTrayApplication.h"
#ifdef Q_OS_MACOS
#include <QQmlEngine>
#include "scrollcapture/RegionScrollCapture.h"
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
#ifdef Q_OS_MACOS
    void scrollRegionCancelInFlight();
    void scrollRegionWorkflow_data();
    void scrollRegionWorkflow();
    void scrollCaptureGuards();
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
#ifdef Q_OS_MACOS
    auto* menu = application.m_scrollCaptureMenu;
    QVERIFY(menu);
    QCOMPARE(actions.at(next++), menu->menuAction());
    QCOMPARE(menu->title(), MainApplication::tr("Scrolling Capture"));
    QVERIFY(menu->menuAction()->isVisible());
    QCOMPARE(actions.at(next++), application.m_cancelScrollCaptureAction);
    QVERIFY(!application.m_cancelScrollCaptureAction->isVisible());
    const auto modes = menu->actions();
    QCOMPARE(modes.size(), 3);
    QCOMPARE(modes.first(), application.m_scrollDownAction);
    QVERIFY(modes.first()->text().contains(QCoreApplication::translate("RegionPick", "Auto down")));
    QCOMPARE(modes.at(1)->text(), QCoreApplication::translate("RegionPick", "Auto up"));
    QCOMPARE(modes.at(2)->text(), QCoreApplication::translate("RegionPick", "Manual"));
    QCOMPARE(manager().getConfig(SnapTray::HotkeyAction::ScrollCapture).action, SnapTray::HotkeyAction::ScrollCapture);
#else
    for (const auto* action : actions) {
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

#ifdef Q_OS_MACOS
void tst_MainApplicationTrayMenu::scrollCaptureGuards()
{
    installFakeUpdateService(InstallSource::DirectDownload, false);
    MainApplication app;
    app.initialize();
    QCOMPARE(PlatformFeatures::instance().capabilities().supportsScrollCapture,
             SnapTray::currentPlatformKind() == SnapTray::PlatformKind::MacOS);
    app.m_captureManager->m_delayedCapturePending = true;
    for (auto* mode : app.m_scrollCaptureMenu->actions()) {
        mode->trigger();
        QVERIFY(!app.m_scrollCapture->active());
    }
    app.m_captureManager->m_delayedCapturePending = false;
    auto* scroll = app.m_scrollCapture;
    scroll->m_screen = QGuiApplication::primaryScreen();
    scroll->show(SnapTray::QmlOverlayManager::instance().createScreenOverlay(), "RegionPick", QRect(0, 0, 640, 400));
    emit scroll->activeChanged();
    QVERIFY(!app.m_scrollCaptureMenu->menuAction()->isVisible());
    QVERIFY(app.m_cancelScrollCaptureAction->isVisible());
    QVERIFY(app.m_cancelScrollCaptureAction->text().contains(MainApplication::tr("Cancel Scrolling Capture")));
    QVERIFY(!app.canStartRegionCapture());
    QVERIFY(!app.canShutdownForUpdate());
    app.onScreenCanvas();
    app.onFullScreenRecording();
    QVERIFY(!app.m_screenCanvasManager->isActive());
    QVERIFY(!app.recordingSetupActive());
    QCOMPARE(app.m_recordingManager->state(), RecordingManager::State::Idle);
    app.onHotkeyAction(SnapTray::HotkeyAction::ScrollCapture);
    QVERIFY(!scroll->active());
    QCOMPARE(scroll->pixels(), 0);
    QVERIFY(app.m_scrollCaptureMenu->menuAction()->isVisible());
    QVERIFY(!app.m_cancelScrollCaptureAction->isVisible());
    QVERIFY(app.canStartRegionCapture());
    QVERIFY(app.canShutdownForUpdate());
    // A held cancel shortcut must not reopen the selector.
    app.onHotkeyAction(SnapTray::HotkeyAction::ScrollCapture);
    QVERIFY(!scroll->active());
    scroll->m_screen = QGuiApplication::primaryScreen();
    scroll->show(SnapTray::QmlOverlayManager::instance().createScreenOverlay(), "RegionPick", QRect(0, 0, 640, 400));
    emit scroll->activeChanged();
    app.m_cancelScrollCaptureAction->trigger();
    QVERIFY(!scroll->active());
    QVERIFY(app.m_scrollCaptureMenu->menuAction()->isVisible());
}

void tst_MainApplicationTrayMenu::scrollRegionCancelInFlight()
{
    SnapTray::RegionScrollCapture c(nullptr);
    c.m_screen = QGuiApplication::primaryScreen();
    c.m_screenBounds = c.m_screen->geometry();
    auto* hud = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    c.show(hud, "RegionProgress", QRect(0, 0, 288, 42));
    c.m_valid = [] { return true; };
    c.m_grab = [] {
        QImage frame(150, 180, QImage::Format_ARGB32);
        frame.fill(Qt::white);
        return frame;
    };
    c.sample();
    QVERIFY(c.m_busy);
    // The watcher callback is queued on this thread. Retire this attempt
    // before returning to the event loop, then wait for watcher disposal.
    QPointer<QFutureWatcherBase> watcher = c.findChild<QFutureWatcherBase*>();
    QVERIFY(watcher);
    c.requestClose();
    c.m_screen = QGuiApplication::primaryScreen();
    c.show(new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr),
           "RegionPick", QRect(0, 0, 640, 460));
    QTRY_VERIFY(watcher.isNull());
    QVERIFY(c.active());
    QCOMPARE(c.pixels(), 0);
    QVERIFY(!c.m_timer.isActive());
    c.requestClose();
}

void tst_MainApplicationTrayMenu::scrollRegionWorkflow_data()
{
    QTest::addColumn<QString>("locale");
    QTest::addColumn<bool>("manual");
    QTest::addColumn<bool>("finishDuringGrab");
    QTest::newRow("auto-finish-before-paint") << QStringLiteral("zh_TW") << false << true;
    QTest::newRow("manual-finish-during-grab") << QStringLiteral("de") << true << true;
    QTest::newRow("auto-stop") << QStringLiteral("zh_TW") << false << false;
    QTest::newRow("manual-finish") << QStringLiteral("de") << true << false;
}

void tst_MainApplicationTrayMenu::scrollRegionWorkflow()
{
    QFETCH(QString, locale);
    QFETCH(bool, manual);
    QFETCH(bool, finishDuringGrab);
    QTranslator translator;
    const QDir translations(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    QVERIFY(translator.load(translations.filePath(QStringLiteral("snaptray_%1.qm").arg(locale))));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    const auto remove = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
    QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/region-scroll/|Final member).*"));
    PinWindowManager pins;
    SnapTray::RegionScrollCapture c(&pins);
    c.m_screen = QGuiApplication::primaryScreen();
    c.m_screenBounds = c.m_screen->geometry();
    auto* picker = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    c.show(picker, "RegionPick", QRect(0, 0, 380, 360));
    QTRY_VERIFY(picker->isExposed());
    auto* root = picker->rootObject();
    QVERIFY(!root->findChild<QQuickItem*>("modePanel"));
    auto* tip = root->findChild<QQuickItem*>("selectionHint");
    auto* label = root->findChild<QQuickItem*>("hintText");
    QVERIFY(tip && label);
    c.m_manual = manual;
    c.m_upward = !manual;
    emit c.changed();
    QTest::mouseMove(picker, QPoint(372, 354));
    QTRY_VERIFY(root->boundingRect().contains(tip->mapRectToScene(tip->boundingRect())));
    QVERIFY(label->property("text").toString().contains(QCoreApplication::translate(
        "RegionPick", manual ? "Manual" : "Auto up")));
    QVERIFY(!picker->grabWindow().isNull());
    c.m_upward = false;
    emit c.changed();
    QTest::mousePress(picker, Qt::LeftButton, {}, QPoint(250, 280));
    QTest::mouseMove(picker, QPoint(40, 45));
    QTRY_VERIFY(label->property("text").toString().endsWith(" px"));
    auto* box = root->findChild<QQuickItem*>("selectionBox");
    QVERIFY(box);
    QVERIFY(!box->mapRectToScene(box->boundingRect()).intersects(tip->mapRectToScene(tip->boundingRect())));
    QTest::mouseMove(picker, QPoint(200, 230));
    QTest::mouseRelease(picker, Qt::LeftButton, {}, QPoint(200, 230));
    QVERIFY(c.message().contains("100"));
    QTest::keyClick(picker, Qt::Key_Escape);
    QVERIFY(!c.active());

    c.m_screen = QGuiApplication::primaryScreen();
    auto* hud = new QQuickView(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    c.m_manual = manual;
    c.show(hud, "RegionProgress", QRect(0, 0, 288, 42));
    QTRY_VERIFY(hud->isExposed());
    auto* finish = hud->rootObject()->findChild<QQuickItem*>("finish");
    QVERIFY(finish && !finish->isEnabled());
    int sent = 0;
    c.m_step = 44;
    c.m_valid = [] { return true; };
    c.m_scroll = [&](int delta) { ++sent; return delta == -44; };
    QImage page(150, 224, QImage::Format_ARGB32);
    for (int y = 0; y < page.height(); ++y)
        std::fill_n(reinterpret_cast<QRgb*>(page.scanLine(y)), page.width(), qRgb(y, y, y));
    c.m_grab = [page] { return page.copy(0, 0, 150, 180); };
    c.sample();
    QTRY_COMPARE(c.pixels(), 180);
    QCOMPARE(sent, manual ? 0 : 1);
    QVERIFY(finish->isEnabled());
    auto* cancel = hud->rootObject()->findChild<QQuickItem*>("cancel");
    QVERIFY(cancel && cancel->width() >= 24 && cancel->height() >= 24);
    QVERIFY(hud->rootObject()->boundingRect().contains(cancel->mapRectToScene(cancel->boundingRect())));
    auto* status = hud->rootObject()->findChild<QQuickItem*>("progressText");
    QVERIFY(status);
    QCOMPARE(status->property("lineCount").toInt(), 1);
    QVERIFY(!status->property("truncated").toBool());
    QVERIFY(!hud->grabWindow().isNull());
    // One failed capture and two stale browser repaints must not end the
    // session or cause another wheel event before the page catches up.
    if (!manual) {
        c.accept({}, std::nullopt);
        c.accept(c.reference(), 0);
        c.accept(c.reference(), 0);
        QVERIFY(c.active());
        QCOMPARE(c.pixels(), 180);
        QCOMPARE(sent, 1);
    }
    if (finishDuringGrab) {
        // sample() copies the old grabber. Finish before the queued callback
        // can run, then expose the final paint to the next sample.
        c.m_timer.stop();
        c.sample();
        QVERIFY(c.m_busy);
        c.finish();
    }
    c.m_grab = [page] { return page.copy(0, 44, 150, 180); };
    if (manual && !finishDuringGrab) {
        QTest::mouseClick(hud, Qt::LeftButton, {}, finish->mapToScene(finish->boundingRect().center()).toPoint());
    } else if (!finishDuringGrab) {
        QTRY_COMPARE(c.pixels(), page.height());
    }
    QTRY_VERIFY(!c.active());
    QCOMPARE(sent, manual ? 0 : (finishDuringGrab ? 1 : 2));
    QCOMPARE(pins.windowCount(), 1);
    QCOMPARE(pins.windows().first()->exportPixmapForMerge().toImage().convertToFormat(QImage::Format_ARGB32), page);
    QCOMPARE(c.pixels(), 0);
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
