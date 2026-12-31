#include <QtTest>
#include <QHash>
#include <QSignalSpy>

#include "AutoLaunchManager.h"
#include "hotkey/HotkeyTypes.h"
#include "qml/SettingsBackend.h"
#include "qml/ThemeManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "platform/PlatformCapabilities.h"
#include "settings/AutoLaunchSettingsManager.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/Settings.h"
#include "update/IUpdateService.h"
#include "update/InstallSourceDetector.h"
#include "update/UpdateCoordinator.h"

using SnapTray::SettingsBackend;

Q_DECLARE_METATYPE(AutoLaunchState)

namespace {

class FakeUpdateService final : public IUpdateService
{
public:
    UpdateServiceKind kind() const override { return UpdateServiceKind::Unsupported; }
    InstallSource installSource() const override { return InstallSource::DirectDownload; }
    bool isExternallyManaged() const override { return false; }
    QString managementMessage() const override { return QString(); }

    bool initialize(QString* errorMessage) override
    {
        if (errorMessage) {
            *errorMessage = QString();
        }
        initializeCalled = true;
        return true;
    }

    void startAutomaticChecks() override {}

    void syncSettings(bool autoCheckEnabled, int checkIntervalHours) override
    {
        lastAutoCheckEnabled = autoCheckEnabled;
        lastCheckIntervalHours = checkIntervalHours;
    }

    UpdateCheckResult checkForUpdatesInteractive() override
    {
        ++interactiveCheckCount;
        return interactiveResult;
    }

    UpdateCheckResult interactiveResult = UpdateCheckResult::started();
    bool initializeCalled = false;
    int interactiveCheckCount = 0;
    bool lastAutoCheckEnabled = true;
    int lastCheckIntervalHours = 24;
};

FakeUpdateService* g_fakeUpdateService = nullptr;

struct SettingSnapshot
{
    bool existed = false;
    QVariant value;
};

} // namespace

class tst_SettingsBackend : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testCLICompletion_data();
    void refreshAfterExternalSettingsChange();
    void firstOpenAppliesExternalTheme();
    void refreshSynchronizesAutomaticUpdates();
    void testCLICompletion();
    void testAvailableLanguages_PrioritizesConfiguredAsianLanguages();
    void testCursorCompanionStyle_RoundTripPersistsAndSignals();
    void testMagnifierEnabled_RoundTripPersistsAndSignals();
    void testFullScreenCaptureAction_RoundTripPersistsAndSignals();
    void testNormalizeRecordingAudioSettings_PreservesUnavailableLoadedDevice();
    void clipboardImageMode() {
        SettingsBackend backend;
        QSignalSpy changed(&backend, &SettingsBackend::clipboardImageModeChanged);
        QCOMPARE(backend.clipboardImageMode(), 0);
        for (int value : {-1, 3, 1, 1})
            backend.setClipboardImageMode(value);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(SettingsBackend().clipboardImageMode(), 1);
        backend.resetSetting("clipboardImageMode");
        QCOMPARE(backend.clipboardImageMode(), 0);
        QCOMPARE(changed.count(), 2);
    }
    void testUseLastScreenshotSaveLocation_RoundTripPersistsAndSignals();
    void testCheckForUpdates_Started_EmitsNoTerminalSignals();
    void testCheckForUpdates_Failed_EmitsFailure();
    void testCheckForUpdates_UnsupportedInstallSource_EmitsUnavailable();
    void testLastCheckedTextChanged_WhenCoordinatorRecordsSuccessfulCheck();
    void testHotkeyRegistrationWarningMessage_WindowsPrintScreenUsesGenericFallback();
    void testShouldPromptWindowsPrintScreenDisable_DecisionMatrix();
    void testFeatureSupportPropertiesFollowPlatformCapabilities();
    void testHotkeyCategoriesHideRecordingWhenUnsupported();
    void testStartOnLoginRequestPersistsAcceptedIntent();
    void testStartOnLoginStatusReflectsSystemState_data();
    void testStartOnLoginStatusReflectsSystemState();

private:
    void clearTestSettings();
    void installFakeUpdateService(UpdateCheckResult result);

    QHash<QString, SettingSnapshot> m_settingSnapshots;
};

void tst_SettingsBackend::initTestCase()
{
    auto settings = SnapTray::getSettings();
    const QStringList keys = {
        QStringLiteral("recording/audioDevice"),
        QStringLiteral("recording/framerate"),
        QStringLiteral("general/startOnLogin"),
        QStringLiteral("regionCapture/cursorCompanionStyle"),
        QStringLiteral("regionCapture/fullScreenCaptureAction"),
        QStringLiteral("appearance/toolbarStyle"),
        QStringLiteral("update/autoCheck"),
        QStringLiteral("update/checkIntervalHours"),
        QStringLiteral("update/lastCheckTime"),
        QStringLiteral("files/clipboardImageMode"),
        QStringLiteral("files/filenameTemplate"),
        QStringLiteral("files/useLastScreenshotSaveLocation"),
    };

    for (const QString& key : keys) {
        m_settingSnapshots.insert(key, {settings.contains(key), settings.value(key)});
    }
}

void tst_SettingsBackend::cleanupTestCase()
{
    auto settings = SnapTray::getSettings();
    for (auto it = m_settingSnapshots.cbegin(); it != m_settingSnapshots.cend(); ++it) {
        if (it.value().existed) {
            settings.setValue(it.key(), it.value().value);
        } else {
            settings.remove(it.key());
        }
    }
    settings.sync();
}

void tst_SettingsBackend::init()
{
    clearTestSettings();
    InstallSourceDetector::clearDetectedSourceForTests();
    UpdateCoordinator::resetForTests();
    g_fakeUpdateService = nullptr;
}

void tst_SettingsBackend::cleanup()
{
    clearTestSettings();
    InstallSourceDetector::clearDetectedSourceForTests();
    UpdateCoordinator::resetForTests();
    g_fakeUpdateService = nullptr;
}

void tst_SettingsBackend::clearTestSettings()
{
    auto settings = SnapTray::getSettings();
    settings.remove("recording/audioDevice");
    settings.remove("recording/framerate");
    settings.remove("general/startOnLogin");
    settings.remove("regionCapture/cursorCompanionStyle");
    settings.remove("regionCapture/fullScreenCaptureAction");
    settings.remove("update/autoCheck");
    settings.remove("update/checkIntervalHours");
    settings.remove("update/lastCheckTime");
    settings.remove("files/clipboardImageMode");
    settings.remove("files/filenameTemplate");
    settings.remove("files/useLastScreenshotSaveLocation");
    settings.sync();
}

void tst_SettingsBackend::firstOpenAppliesExternalTheme()
{
    auto settings = SnapTray::getSettings();
    auto& theme = ThemeManager::instance();
    settings.setValue("appearance/toolbarStyle", 1);
    settings.sync();
    theme.refreshTheme();
    const bool previous = theme.isDarkMode();
    settings.setValue("appearance/toolbarStyle", 0);
    settings.sync();
    SettingsBackend backend;
    QCOMPARE(backend.appTheme(), 0);
    QCOMPARE(theme.isDarkMode(), !previous);
}

void tst_SettingsBackend::refreshAfterExternalSettingsChange()
{
    SettingsBackend backend;
    const int defaultRate = backend.recordingFrameRate();
    const QString defaultTemplate = backend.filenameTemplate();
    QSignalSpy rates(&backend, &SettingsBackend::recordingFrameRateChanged);
    QSignalSpy names(&backend, &SettingsBackend::filenameTemplateChanged);
    auto external = SnapTray::getSettings();
    // config --set writes strings even for numeric settings.
    external.setValue("recording/framerate", QStringLiteral("24"));
    external.setValue("files/filenameTemplate", QStringLiteral("External_{date}"));
    external.sync();
    backend.refreshSettings();
    QCOMPARE(backend.recordingFrameRate(), 24);
    QCOMPARE(backend.filenameTemplate(), QStringLiteral("External_{date}"));
    backend.refreshSettings();
    QCOMPARE(rates.count(), 1);
    QCOMPARE(names.count(), 1);

    backend.setRecordingFrameRate(defaultRate);
    QCOMPARE(RecordingSettingsManager::instance().frameRate(), defaultRate);
    external.remove("files/filenameTemplate");
    external.sync();
    backend.refreshSettings();
    QCOMPARE(backend.filenameTemplate(), defaultTemplate);
    QCOMPARE(names.count(), 2);
}

void tst_SettingsBackend::refreshSynchronizesAutomaticUpdates()
{
    installFakeUpdateService(UpdateCheckResult::started());
    auto external = SnapTray::getSettings();
    external.setValue("update/autoCheck", false);
    external.setValue("update/checkIntervalHours", 72);
    external.sync();
    UpdateCoordinator::instance().initialize();
    QVERIFY(g_fakeUpdateService && !g_fakeUpdateService->lastAutoCheckEnabled);
    external.setValue("update/autoCheck", true);
    external.setValue("update/checkIntervalHours", 24);
    external.sync();
    SettingsBackend backend;
    QVERIFY(g_fakeUpdateService);
    QVERIFY(g_fakeUpdateService->lastAutoCheckEnabled);
    external.setValue("update/autoCheck", false);
    external.sync();
    backend.refreshSettings();
    QVERIFY(!backend.autoCheckUpdates());
    QVERIFY(!g_fakeUpdateService->lastAutoCheckEnabled);
    external.setValue("update/checkIntervalHours", 72);
    external.sync();
    backend.refreshSettings();
    QCOMPARE(g_fakeUpdateService->lastCheckIntervalHours, 72);
    QVERIFY(!g_fakeUpdateService->lastAutoCheckEnabled);
    external.setValue("update/autoCheck", true);
    external.setValue("update/checkIntervalHours", 12);
    external.sync();
    backend.refreshSettings();
    QVERIFY(g_fakeUpdateService->lastAutoCheckEnabled);
    QCOMPARE(g_fakeUpdateService->lastCheckIntervalHours, 12);
}

void tst_SettingsBackend::installFakeUpdateService(UpdateCheckResult result)
{
    InstallSourceDetector::setDetectedSourceForTests(InstallSource::DirectDownload);
    UpdateCoordinator::setServiceFactoryForTests(
        [result](UpdateServiceKind, InstallSource) -> std::unique_ptr<IUpdateService> {
            auto service = std::make_unique<FakeUpdateService>();
            service->interactiveResult = result;
            g_fakeUpdateService = service.get();
            return service;
        });
}

void tst_SettingsBackend::testStartOnLoginRequestPersistsAcceptedIntent()
{
    SettingsBackend backend;
    QTRY_VERIFY_WITH_TIMEOUT(!backend.startOnLoginBusy(), 5000);

    backend.m_startOnLoginCanChange = true;
    const bool requested = !backend.startOnLogin();
    AutoLaunchSettingsManager::instance().savePreferredEnabled(!requested);
    QCOMPARE(
        AutoLaunchSettingsManager::instance().loadPreferredEnabled(),
        std::optional<bool>(!requested));

    bool setterCalled = false;
    backend.setStartOnLoginWithSetter(
        requested,
        [&setterCalled, requested](bool enabled, auto completion) {
            Q_UNUSED(completion);
            setterCalled = true;
            QCOMPARE(enabled, requested);
        });

    QVERIFY(setterCalled);
    QVERIFY(backend.startOnLoginBusy());
    QVERIFY(!backend.startOnLoginCanChange());
    QCOMPARE(
        AutoLaunchSettingsManager::instance().loadPreferredEnabled(),
        std::optional<bool>(requested));
}

void tst_SettingsBackend::testStartOnLoginStatusReflectsSystemState_data()
{
    QTest::addColumn<AutoLaunchState>("state");
    QTest::addColumn<QString>("errorMessage");
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<bool>("canChange");
    QTest::addColumn<bool>("hasDescription");
    QTest::addColumn<bool>("initialPreference");
    QTest::addColumn<bool>("expectedPreference");

    QTest::newRow("disabled")
        << AutoLaunchState::Disabled << QString() << false << true << false
        << true << false;
    QTest::newRow("enabled")
        << AutoLaunchState::Enabled << QString() << true << true << false
        << false << true;
    QTest::newRow("disabled-by-user")
        << AutoLaunchState::DisabledByUser << QString() << false << false << true
        << true << true;
    QTest::newRow("disabled-by-policy")
        << AutoLaunchState::DisabledByPolicy << QString() << false << false << true
        << true << true;
    QTest::newRow("enabled-by-policy")
        << AutoLaunchState::EnabledByPolicy << QString() << true << false << true
        << false << false;
    QTest::newRow("unavailable")
        << AutoLaunchState::Unavailable << QString() << false << false << true
        << true << true;
    QTest::newRow("operation-error")
        << AutoLaunchState::Disabled << QStringLiteral("boom") << false << true << true
        << true << true;
}

void tst_SettingsBackend::testStartOnLoginStatusReflectsSystemState()
{
    QFETCH(AutoLaunchState, state);
    QFETCH(QString, errorMessage);
    QFETCH(bool, enabled);
    QFETCH(bool, canChange);
    QFETCH(bool, hasDescription);
    QFETCH(bool, initialPreference);
    QFETCH(bool, expectedPreference);

    SettingsBackend backend;
    QTRY_VERIFY_WITH_TIMEOUT(!backend.startOnLoginBusy(), 5000);

    AutoLaunchSettingsManager::instance().savePreferredEnabled(initialPreference);
    QCOMPARE(
        AutoLaunchSettingsManager::instance().loadPreferredEnabled(),
        std::optional<bool>(initialPreference));
    backend.applyStartOnLoginStatus({state, errorMessage});

    QCOMPARE(backend.startOnLogin(), enabled);
    QCOMPARE(backend.startOnLoginBusy(), false);
    QCOMPARE(backend.startOnLoginCanChange(), canChange);
    QCOMPARE(!backend.startOnLoginStatusText().isEmpty(), hasDescription);
    if (!errorMessage.isEmpty()) {
        QVERIFY(backend.startOnLoginStatusText().contains(errorMessage));
    }
    QCOMPARE(
        AutoLaunchSettingsManager::instance().loadPreferredEnabled(),
        std::optional<bool>(expectedPreference));
}

void tst_SettingsBackend::testAvailableLanguages_PrioritizesConfiguredAsianLanguages()
{
    const SettingsBackend backend;
    const QVariantList languages = backend.availableLanguages();

    QVERIFY(languages.size() >= 7);

    const QStringList expectedLeadingCodes = {
        QStringLiteral("en"),
        QStringLiteral("zh_TW"),
        QStringLiteral("zh_HK"),
        QStringLiteral("zh_CN"),
        QStringLiteral("ja"),
        QStringLiteral("ko"),
        QStringLiteral("th"),
    };

    QStringList actualCodes;
    actualCodes.reserve(languages.size());
    for (const QVariant& language : languages) {
        actualCodes.append(language.toMap().value(QStringLiteral("code")).toString());
    }

    QCOMPARE(actualCodes.first(expectedLeadingCodes.size()), expectedLeadingCodes);
    QVERIFY(actualCodes.indexOf(QStringLiteral("ar")) < actualCodes.indexOf(QStringLiteral("cs")));
    QVERIFY(actualCodes.indexOf(QStringLiteral("pt")) < actualCodes.indexOf(QStringLiteral("pt_PT")));
    QCOMPARE(actualCodes.last(), QStringLiteral("vi"));
}

void tst_SettingsBackend::testMagnifierEnabled_RoundTripPersistsAndSignals()
{
    auto settings = SnapTray::getSettings();

    SettingsBackend backend;
    QCOMPARE(backend.magnifierEnabled(), false);

    QSignalSpy changedSpy(&backend, &SettingsBackend::magnifierEnabledChanged);

    backend.setMagnifierEnabled(true);

    QCOMPARE(backend.magnifierEnabled(), true);
    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 1);
    QCOMPARE(changedSpy.count(), 1);

    backend.setMagnifierEnabled(false);

    QCOMPARE(backend.magnifierEnabled(), false);
    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 0);
    QCOMPARE(changedSpy.count(), 2);
}

void tst_SettingsBackend::testCursorCompanionStyle_RoundTripPersistsAndSignals()
{
    auto settings = SnapTray::getSettings();
    SettingsBackend backend;
    QCOMPARE(backend.cursorCompanionStyle(), 0);
    QVERIFY(!settings.contains("regionCapture/cursorCompanionStyle"));

    QSignalSpy styleChangedSpy(&backend, &SettingsBackend::cursorCompanionStyleChanged);
    QSignalSpy magnifierChangedSpy(&backend, &SettingsBackend::magnifierEnabledChanged);

    backend.setCursorCompanionStyle(0);

    QCOMPARE(backend.cursorCompanionStyle(), 0);
    QCOMPARE(backend.magnifierEnabled(), false);
    QVERIFY(!settings.contains("regionCapture/cursorCompanionStyle"));
    QCOMPARE(styleChangedSpy.count(), 0);
    QCOMPARE(magnifierChangedSpy.count(), 0);

    backend.setCursorCompanionStyle(4);

    QCOMPARE(backend.cursorCompanionStyle(), 4);
    QCOMPARE(backend.magnifierEnabled(), false);
    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 4);
    QCOMPARE(styleChangedSpy.count(), 1);
    QCOMPARE(magnifierChangedSpy.count(), 0);

    backend.setCursorCompanionStyle(1);

    QCOMPARE(backend.cursorCompanionStyle(), 1);
    QCOMPARE(backend.magnifierEnabled(), true);
    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 1);
    QCOMPARE(styleChangedSpy.count(), 2);
    QCOMPARE(magnifierChangedSpy.count(), 1);

    backend.setCursorCompanionStyle(2);

    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 2);
    QCOMPARE(backend.cursorCompanionStyle(), 2);
    QCOMPARE(backend.magnifierEnabled(), false);
    QCOMPARE(styleChangedSpy.count(), 3);
    QCOMPARE(magnifierChangedSpy.count(), 2);

    backend.setCursorCompanionStyle(3);

    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 3);
    QCOMPARE(backend.cursorCompanionStyle(), 3);
    QCOMPARE(backend.magnifierEnabled(), false);
    QCOMPARE(styleChangedSpy.count(), 4);
    QCOMPARE(magnifierChangedSpy.count(), 2);

    backend.setCursorCompanionStyle(4);

    QCOMPARE(settings.value("regionCapture/cursorCompanionStyle").toInt(), 4);
    QCOMPARE(backend.cursorCompanionStyle(), 4);
    QCOMPARE(backend.magnifierEnabled(), false);
    QCOMPARE(styleChangedSpy.count(), 5);
    QCOMPARE(magnifierChangedSpy.count(), 2);

    // Values past the last style clamp to it.
    backend.setCursorCompanionStyle(5);
    QCOMPARE(backend.cursorCompanionStyle(), 4);
    QCOMPARE(RegionCaptureSettingsManager::instance().cursorCompanionStyle(),
             RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus);
    QCOMPARE(styleChangedSpy.count(), 5);

    backend.resetSetting("cursorCompanionStyle");
    QCOMPARE(backend.cursorCompanionStyle(), 0);
    QCOMPARE(RegionCaptureSettingsManager::instance().cursorCompanionStyle(),
             RegionCaptureSettingsManager::CursorCompanionStyle::None);
    QCOMPARE(styleChangedSpy.count(), 6);
}

void tst_SettingsBackend::testFullScreenCaptureAction_RoundTripPersistsAndSignals()
{
    auto settings = SnapTray::getSettings();
    SettingsBackend backend;
    QCOMPARE(backend.fullScreenCaptureAction(), 0);

    QSignalSpy changedSpy(&backend, &SettingsBackend::fullScreenCaptureActionChanged);

    backend.setFullScreenCaptureAction(0);
    QCOMPARE(changedSpy.count(), 0);
    QVERIFY(!settings.contains("regionCapture/fullScreenCaptureAction"));

    backend.setFullScreenCaptureAction(2);
    QCOMPARE(backend.fullScreenCaptureAction(), 2);
    QCOMPARE(settings.value("regionCapture/fullScreenCaptureAction").toInt(), 2);
    QCOMPARE(changedSpy.count(), 1);

    backend.setFullScreenCaptureAction(99);
    QCOMPARE(backend.fullScreenCaptureAction(), 2);
    QCOMPARE(changedSpy.count(), 1);

    backend.setFullScreenCaptureAction(1);
    QCOMPARE(backend.fullScreenCaptureAction(), 1);
    QCOMPARE(settings.value("regionCapture/fullScreenCaptureAction").toInt(), 1);
    QCOMPARE(changedSpy.count(), 2);
}

void tst_SettingsBackend::testNormalizeRecordingAudioSettings_PreservesUnavailableLoadedDevice()
{
    RecordingSettingsManager::instance().setAudioDevice(QStringLiteral("stale-device"));

    SettingsBackend backend;
    QCOMPARE(backend.recordingAudioDevice(), QStringLiteral("stale-device"));

    backend.m_recordingAudioDeviceItems = {
        QVariantMap{
            {QStringLiteral("text"), QStringLiteral("Built-in Microphone")},
            {QStringLiteral("value"), QStringLiteral("built-in-mic")},
        },
    };
    backend.m_recordingAudioDevicesLoaded = true;

    QSignalSpy deviceChangedSpy(&backend, &SettingsBackend::recordingAudioDeviceChanged);

    QVERIFY(!backend.normalizeRecordingAudioSettings());
    QCOMPARE(backend.recordingAudioDevice(), QStringLiteral("stale-device"));
    QCOMPARE(deviceChangedSpy.count(), 0);
    const auto missing = backend.recordingAudioDevices().last().toMap();
    QVERIFY(missing.value("missing").toBool());
    QCOMPARE(missing.value("value").toString(), backend.recordingAudioDevice());
    backend.loadRecordingAudioDevices();
    QVERIFY(backend.recordingAudioDevicesLoading());
    QTRY_VERIFY(!backend.recordingAudioDevicesLoading());
}

void tst_SettingsBackend::testUseLastScreenshotSaveLocation_RoundTripPersistsAndSignals()
{
    auto settings = SnapTray::getSettings();

    SettingsBackend backend;
    QVERIFY(!backend.useLastScreenshotSaveLocation());
    QVERIFY(!settings.contains(QStringLiteral("files/useLastScreenshotSaveLocation")));

    QSignalSpy changedSpy(&backend, &SettingsBackend::useLastScreenshotSaveLocationChanged);

    backend.setUseLastScreenshotSaveLocation(false);
    QCOMPARE(changedSpy.count(), 0);
    QVERIFY(!settings.contains(QStringLiteral("files/useLastScreenshotSaveLocation")));

    backend.setUseLastScreenshotSaveLocation(true);
    QVERIFY(backend.useLastScreenshotSaveLocation());
    QCOMPARE(settings.value(QStringLiteral("files/useLastScreenshotSaveLocation")).toBool(), true);
    QCOMPARE(changedSpy.count(), 1);

    backend.setUseLastScreenshotSaveLocation(true);
    QCOMPARE(changedSpy.count(), 1);

    SettingsBackend reloadedBackend;
    QVERIFY(reloadedBackend.useLastScreenshotSaveLocation());

    backend.setUseLastScreenshotSaveLocation(false);
    QVERIFY(!backend.useLastScreenshotSaveLocation());
    QCOMPARE(settings.value(QStringLiteral("files/useLastScreenshotSaveLocation")).toBool(), false);
    QCOMPARE(changedSpy.count(), 2);
}

void tst_SettingsBackend::testCheckForUpdates_Started_EmitsNoTerminalSignals()
{
    installFakeUpdateService(UpdateCheckResult::started());
    SettingsBackend backend;

    QSignalSpy unavailableSpy(&backend, &SettingsBackend::updateCheckUnavailable);
    QSignalSpy failedSpy(&backend, &SettingsBackend::updateCheckFailed);

    backend.checkForUpdates();

    QVERIFY(g_fakeUpdateService != nullptr);
    QVERIFY(g_fakeUpdateService->initializeCalled);
    QCOMPARE(g_fakeUpdateService->interactiveCheckCount, 1);
    QCOMPARE(unavailableSpy.count(), 0);
    QCOMPARE(failedSpy.count(), 0);
    QVERIFY(!backend.isCheckingForUpdates());
}

void tst_SettingsBackend::testCheckForUpdates_Failed_EmitsFailure()
{
    installFakeUpdateService(UpdateCheckResult::failed(QStringLiteral("Native updater unavailable")));
    SettingsBackend backend;

    QSignalSpy unavailableSpy(&backend, &SettingsBackend::updateCheckUnavailable);
    QSignalSpy failedSpy(&backend, &SettingsBackend::updateCheckFailed);

    backend.checkForUpdates();

    QVERIFY(g_fakeUpdateService != nullptr);
    QVERIFY(g_fakeUpdateService->initializeCalled);
    QCOMPARE(g_fakeUpdateService->interactiveCheckCount, 1);
    QCOMPARE(unavailableSpy.count(), 0);
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(failedSpy.at(0).at(0).toString(), QStringLiteral("Native updater unavailable"));
    QVERIFY(!backend.isCheckingForUpdates());
}

void tst_SettingsBackend::testCheckForUpdates_UnsupportedInstallSource_EmitsUnavailable()
{
    InstallSourceDetector::setDetectedSourceForTests(InstallSource::MicrosoftStore);
    UpdateCoordinator::resetForTests();

    SettingsBackend backend;

    QSignalSpy unavailableSpy(&backend, &SettingsBackend::updateCheckUnavailable);
    QSignalSpy failedSpy(&backend, &SettingsBackend::updateCheckFailed);

    QVERIFY(backend.updatesExternallyManaged());
    QCOMPARE(backend.updateChannelLabel(), QStringLiteral("Microsoft Store"));
    QCOMPARE(backend.updateStatusMessage(),
             updateManagementMessageForSource(InstallSource::MicrosoftStore));

    backend.checkForUpdates();

    QCOMPARE(unavailableSpy.count(), 1);
    QCOMPARE(failedSpy.count(), 0);
    QCOMPARE(unavailableSpy.at(0).at(0).toString(),
             updateManagementMessageForSource(InstallSource::MicrosoftStore));
    QVERIFY(!backend.isCheckingForUpdates());
}

void tst_SettingsBackend::testLastCheckedTextChanged_WhenCoordinatorRecordsSuccessfulCheck()
{
    SettingsBackend backend;

    QSignalSpy lastCheckedSpy(&backend, &SettingsBackend::lastCheckedTextChanged);

    UpdateCoordinator::instance().recordSuccessfulCheck();

    QCOMPARE(lastCheckedSpy.count(), 1);
    QVERIFY(backend.lastCheckedText() != QStringLiteral("Never"));
}

void tst_SettingsBackend::testHotkeyRegistrationWarningMessage_WindowsPrintScreenUsesGenericFallback()
{
    SnapTray::HotkeyConfig config;
    config.displayName = QStringLiteral("Region Capture");
    config.keySequence = QStringLiteral("Print");
    config.status = SnapTray::HotkeyStatus::Failed;

    const QString message = SettingsBackend::hotkeyRegistrationWarningMessage(
        config,
        QString(),
        true);

    QVERIFY(message.contains(QStringLiteral("Region Capture")));
    QVERIFY(message.contains(QStringLiteral(
        "the shortcut is already in use by another app or the system")));
    QVERIFY(!message.contains(QStringLiteral("Snipping Tool")));
    QVERIFY(!message.contains(QStringLiteral("SnapTray can turn off this Windows setting")));
}

void tst_SettingsBackend::testShouldPromptWindowsPrintScreenDisable_DecisionMatrix()
{
    // Prompt only on Windows, when snipping is still enabled, and the user has
    // not dismissed the prompt before.
    QVERIFY(SettingsBackend::shouldPromptWindowsPrintScreenSnippingDisable(true, true, false));

    // Snipping already disabled — nothing to offer.
    QVERIFY(!SettingsBackend::shouldPromptWindowsPrintScreenSnippingDisable(true, false, false));

    // User chose "don't ask again".
    QVERIFY(!SettingsBackend::shouldPromptWindowsPrintScreenSnippingDisable(true, true, true));

    // Non-Windows platforms never prompt.
    QVERIFY(!SettingsBackend::shouldPromptWindowsPrintScreenSnippingDisable(false, true, false));
}

void tst_SettingsBackend::testFeatureSupportPropertiesFollowPlatformCapabilities()
{
    SettingsBackend backend;

    const auto caps = SnapTray::currentPlatformCapabilities();
    QCOMPARE(backend.recordingSupported(), caps.supportsRecording);
    QCOMPARE(backend.ocrSettingsVisible(), caps.supportsOCR);
}

void tst_SettingsBackend::testHotkeyCategoriesHideRecordingWhenUnsupported()
{
    SettingsBackend backend;
    const QVariantList categories = backend.hotkeyCategories();

    bool sawRecording = false;
    for (const QVariant& item : categories) {
        const auto map = item.toMap();
        if (map.value(QStringLiteral("category")).toInt()
            == static_cast<int>(SnapTray::HotkeyCategory::Recording)) {
            sawRecording = true;
        }
    }

    QCOMPARE(sawRecording, backend.recordingSupported());
}

QTEST_MAIN(tst_SettingsBackend)
#include "tst_SettingsBackend.moc"

void tst_SettingsBackend::testCLICompletion_data()
{
    QTest::addColumn<bool>("initial");
    QTest::addColumn<bool>("requested");
    QTest::addColumn<bool>("success");
    for (bool initial : {false, true})
        for (bool requested : {false, true})
            for (bool success : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2-%3").arg(initial).arg(requested).arg(success)))
                    << initial << requested << success;
}

void tst_SettingsBackend::testCLICompletion()
{
    QFETCH(bool, initial);
    QFETCH(bool, requested);
    QFETCH(bool, success);
    SettingsBackend backend;
    backend.m_cliInstalled = initial;
    QSignalSpy changed(&backend, &SettingsBackend::cliInstalledChanged);
    QSignalSpy finished(&backend, &SettingsBackend::cliOperationFinished);
    int calls = 0;
    backend.changeCLIInstallation(requested, [&] { ++calls; return success; });
    QCOMPARE(calls, 1);
    QCOMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toBool(), success);
    QCOMPARE(finished.first().at(1).toString().isEmpty(), success);
    QCOMPARE(backend.cliInstalled(), success ? requested : initial);
    QCOMPARE(changed.count(), int(success && initial != requested));
}
