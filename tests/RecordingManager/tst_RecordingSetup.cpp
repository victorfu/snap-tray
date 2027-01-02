#include "PlatformFeatures.h"
#include <QAccessible>
#include <QTranslator>
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"
#include <QtTest>

#include "recording/KeyTimeline.h"

#include <QGuiApplication>
#include <QScreen>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QtMath>
#include <QThread>
#include <QScopeGuard>

#include "capture/AudioLevelMonitor.h"
#include "qml/QmlDialog.h"
#include "qml/RecordingRecoveryViewModel.h"
#include "qml/RecordingLibraryViewModel.h"
#include "qml/QuickSaveAction.h"
#include "qml/QmlRecordingAreaSelector.h"
#include "qml/QmlOverlayManager.h"
#include "../ClipboardTestIsolation.h"
#include <QClipboard>
#include <QMimeData>
#include "recording/RecordingProject.h"
#include <QTemporaryDir>
#include "qml/ScreenPickerViewModel.h"
#include "recording/RecordingAudioStatus.h"
#include "settings/RecordingSettingsManager.h"

#include <atomic>
#include <memory>

using SnapTray::AudioLevelMonitor;
using SnapTray::AudioSourceState;
using Permission = IAudioCaptureEngine::MicrophonePermission;

namespace {

struct FakeEngineState {
    int created = 0;
    int destroyed = 0;
    int started = 0;
    bool startSucceeds = true;
    bool systemAudioSupported = true;
    QList<IAudioCaptureEngine::AudioDevice> devices{{"usb-mic", "USB Microphone", false},
                                                    {"built-in", "Built-in Microphone", true}};
};

class FakeLevelEngine final : public IAudioCaptureEngine
{
public:
    explicit FakeLevelEngine(std::shared_ptr<FakeEngineState> state) : m_state(std::move(state))
    {
        ++m_state->created;
    }
    ~FakeLevelEngine() override { ++m_state->destroyed; }
    bool setAudioSource(AudioSource source) override { m_source = source; return true; }
    AudioSource audioSource() const override { return m_source; }
    bool setDevice(const QString& device) override { m_deviceId = device; return true; }
    AudioFormat audioFormat() const override { return {}; }
    QList<AudioDevice> availableInputDevices() const override { return m_state->devices; }
    QString defaultInputDevice() const override { return QStringLiteral("built-in"); }
    bool start() override
    {
        ++m_state->started;
        m_running = m_state->startSucceeds;
        return m_running;
    }
    void stop() override { m_running = false; }
    void pause() override {}
    void resume() override {}
    bool isRunning() const override { return m_running; }
    bool isPaused() const override { return false; }
    QString engineName() const override { return QStringLiteral("fake"); }
    bool isAvailable() const override { return true; }
    bool isSystemAudioSupported() const override { return m_state->systemAudioSupported; }
    QString deviceId() const { return m_deviceId; }

private:
    std::shared_ptr<FakeEngineState> m_state;
    bool m_running = false;
};

QByteArray pcmWithPeak(qint16 peak)
{
    QByteArray data(8, '\0');
    auto* samples = reinterpret_cast<qint16*>(data.data());
    samples[0] = 100;
    samples[1] = static_cast<qint16>(-peak);
    samples[2] = 50;
    samples[3] = 0;
    return data;
}

} // namespace

class TestRecordingSetup : public QObject
{
    Q_OBJECT

private slots:
    void init();

    // Status model
    void requestedStatusFollowsSourceAndFormat_data();
    void requestedStatusFollowsSourceAndFormat();
    void describeNamesEachSource();

    // Level monitor
    void peakOf16BitPcm();
    void permissionDeniedDoesNotOpenDevice();
    void permissionPromptIsAsynchronous();
    void missingDeviceIsReported();
    void startFailureIsUnavailable();
    void levelIsThrottledAndReleasedOnStop();
    void lostMicrophoneEndsTheTest_data();
    void lostMicrophoneEndsTheTest();

    // Picker setup
    void setupTogglesSaveSettings();
    void keyRecordingIsOffUntilSwitchedOn();
    void chooseAndCancelReleaseMicrophone();
    void missingSavedDeviceStaysVisible();
    void outputNotes();
    void dialogShowsSetup();
    void setupEvidence();
    void explicitInputMustRemainAvailable();
    void selectWithKeyboardBeforeStarting();
    void recoveryDialogLists();
    void recoveryDialogScrollsManyRecordings();
    void libraryListsOpensAndDeletesProjects();
    void recordingModeIsTheSameSettingEverywhere();
    void keyToggleNamesThePlatformModifiers();
    void setupFitsAShortScreen();
    void quickSaveActionsDoWhatTheySay();
    void areaSelectorChoosesAnAreaOfOneScreen();
    void quickAreaNeedsExactConfirmation();
    void compactDisclosure_data() { areaDisclosure_data(); }
    void compactDisclosure();
    void areaDisclosure_data();
    void areaDisclosure();

private:
    std::shared_ptr<FakeEngineState> m_engineState;
    AudioLevelMonitor::EngineFactory factory()
    {
        auto state = m_engineState;
        return [state] { return new FakeLevelEngine(state); };
    }
};

void TestRecordingSetup::init()
{
    m_engineState = std::make_shared<FakeEngineState>();
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioEnabled(false);
    settings.setAudioSource(SnapTray::kAudioSourceMicrophone);
    settings.setAudioDevice(QString());
    settings.setOutputFormat(0);
    settings.setShowPreview(true);
    settings.setShowSetupBeforeRecording(false);
}

void TestRecordingSetup::requestedStatusFollowsSourceAndFormat_data()
{
    QTest::addColumn<bool>("enabled");
    QTest::addColumn<int>("source");
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("preview");
    QTest::addColumn<int>("mic");
    QTest::addColumn<int>("system");
    const int off = int(AudioSourceState::Off);
    const int starting = int(AudioSourceState::Starting);
    const int unsupported = int(AudioSourceState::UnsupportedFormat);
    QTest::newRow("disabled") << false << 2 << 0 << true << off << off;
    QTest::newRow("mic-mp4") << true << 0 << 0 << false << starting << off;
    QTest::newRow("system-mp4") << true << 1 << 0 << false << off << starting;
    QTest::newRow("both-gif-preview") << true << 2 << 1 << true << starting << starting;
    QTest::newRow("both-gif-direct") << true << 2 << 1 << false << unsupported << unsupported;
    QTest::newRow("mic-webp-direct") << true << 0 << 2 << false << unsupported << off;
}

void TestRecordingSetup::requestedStatusFollowsSourceAndFormat()
{
    QFETCH(bool, enabled);
    QFETCH(int, source);
    QFETCH(int, format);
    QFETCH(bool, preview);
    QFETCH(int, mic);
    QFETCH(int, system);
    const auto status = SnapTray::requestedAudioStatus(enabled, source, format, preview);
    QCOMPARE(int(status.microphone), mic);
    QCOMPARE(int(status.systemAudio), system);
}

void TestRecordingSetup::describeNamesEachSource()
{
    QVERIFY(SnapTray::describeRecordingAudioStatus({}).isEmpty());
    SnapTray::RecordingAudioStatus status;
    status.microphone = AudioSourceState::PermissionDenied;
    status.systemAudio = AudioSourceState::Active;
    const QString text = SnapTray::describeRecordingAudioStatus(status);
    QVERIFY2(text.contains(QStringLiteral("Microphone: Permission denied")), qPrintable(text));
    QVERIFY2(text.contains(QStringLiteral("System audio: Recording")), qPrintable(text));
    // Every state has its own label; none falls back to empty.
    QSet<QString> labels;
    for (auto state : {AudioSourceState::Off, AudioSourceState::Starting, AudioSourceState::Active,
                       AudioSourceState::PermissionDenied, AudioSourceState::DeviceMissing,
                       AudioSourceState::Unavailable, AudioSourceState::UnsupportedFormat}) {
        const QString label = SnapTray::audioSourceStateText(state);
        QVERIFY(!label.isEmpty());
        labels.insert(label);
    }
    QCOMPARE(labels.size(), 7);
}

void TestRecordingSetup::peakOf16BitPcm()
{
    QCOMPARE(AudioLevelMonitor::peakOf16BitPcm(QByteArray()), 0.0f);
    QCOMPARE(AudioLevelMonitor::peakOf16BitPcm(QByteArray(6, '\0')), 0.0f);
    QCOMPARE(AudioLevelMonitor::peakOf16BitPcm(pcmWithPeak(16384)), 0.5f);
    QCOMPARE(AudioLevelMonitor::peakOf16BitPcm(pcmWithPeak(32767)), 32767.0f / 32768.0f);
    QByteArray extreme(2, '\0');
    reinterpret_cast<qint16*>(extreme.data())[0] = -32768;
    QCOMPARE(AudioLevelMonitor::peakOf16BitPcm(extreme), 1.0f);
}

void TestRecordingSetup::permissionDeniedDoesNotOpenDevice()
{
    AudioLevelMonitor monitor;
    monitor.setEngineFactory(factory());
    int requests = 0;
    monitor.setPermissionFunctions([] { return Permission::Denied; },
                                   [&](auto) { ++requests; });
    monitor.start(QString());
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::PermissionDenied);
    QCOMPARE(m_engineState->created, 0);
    QCOMPARE(requests, 0);
}

void TestRecordingSetup::permissionPromptIsAsynchronous()
{
    AudioLevelMonitor monitor;
    monitor.setEngineFactory(factory());
    std::function<void(bool)> reply;
    monitor.setPermissionFunctions([] { return Permission::NotDetermined; },
                                   [&](auto callback) { reply = std::move(callback); });
    monitor.start(QString());
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::WaitingForPermission);
    QVERIFY(reply);
    QCOMPARE(m_engineState->created, 0);
    // The answer may arrive on another thread.
    QThread* thread = QThread::create([&] { reply(true); });
    thread->start();
    thread->wait();
    delete thread;
    QTRY_COMPARE(monitor.state(), AudioLevelMonitor::State::Listening);
    QCOMPARE(m_engineState->started, 1);

    // A late answer for an earlier start is ignored.
    monitor.stop();
    reply(true);
    QTest::qWait(10);
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Idle);
    QCOMPARE(m_engineState->started, 1);
}

void TestRecordingSetup::missingDeviceIsReported()
{
    AudioLevelMonitor monitor;
    monitor.setEngineFactory(factory());
    monitor.setPermissionFunctions([] { return Permission::Authorized; }, {});
    monitor.start(QStringLiteral("unplugged-mic"));
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::DeviceMissing);
    QCOMPARE(m_engineState->started, 0);
    QTRY_COMPARE(m_engineState->destroyed, m_engineState->created);
}

void TestRecordingSetup::startFailureIsUnavailable()
{
    m_engineState->startSucceeds = false;
    AudioLevelMonitor monitor;
    monitor.setEngineFactory(factory());
    monitor.setPermissionFunctions([] { return Permission::Authorized; }, {});
    monitor.start(QStringLiteral("usb-mic"));
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Unavailable);

    AudioLevelMonitor noEngine;
    noEngine.setEngineFactory([] { return nullptr; });
    noEngine.setPermissionFunctions([] { return Permission::Authorized; }, {});
    noEngine.start(QString());
    QCOMPARE(noEngine.state(), AudioLevelMonitor::State::Unavailable);
}

void TestRecordingSetup::levelIsThrottledAndReleasedOnStop()
{
    AudioLevelMonitor monitor;
    FakeLevelEngine* engine = nullptr;
    auto state = m_engineState;
    monitor.setEngineFactory([state, &engine] { return engine = new FakeLevelEngine(state); });
    monitor.setPermissionFunctions([] { return Permission::Authorized; }, {});
    QSignalSpy levelSpy(&monitor, &AudioLevelMonitor::levelChanged);
    QList<float> publishedLevels;
    connect(&monitor, &AudioLevelMonitor::levelChanged, this,
            [&monitor, &publishedLevels] { publishedLevels.append(monitor.level()); });
    monitor.start(QStringLiteral("usb-mic"));
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Listening);
    QVERIFY(engine);
    QCOMPARE(engine->deviceId(), QStringLiteral("usb-mic"));

    // A burst of callbacks from the audio thread produces at most one GUI
    // update per poll interval, not one per callback.
    constexpr int kCallbacks = 2000;
    QThread* audioThread = QThread::create([engine] {
        for (int i = 0; i < kCallbacks; ++i) {
            emit engine->audioDataReady(pcmWithPeak(16384), i);
        }
    });
    audioThread->start();
    audioThread->wait();
    delete audioThread;
    // The peak is published once; the next poll may already report silence,
    // so look at what was published rather than the current value.
    QTRY_VERIFY_WITH_TIMEOUT(publishedLevels.contains(0.5f), 1000);
    QVERIFY2(levelSpy.count() < 10, qPrintable(QString::number(levelSpy.count())));

    // Silence is a level of zero, not an error.
    QTest::qWait(AudioLevelMonitor::kPollIntervalMs * 2);
    QCOMPARE(monitor.level(), 0.0f);
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Listening);

    monitor.stop();
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Idle);
    QVERIFY(!engine->isRunning());
    QTRY_COMPARE(m_engineState->destroyed, m_engineState->created);
}

// #187: keys are never recorded unless switched on here; typed text needs
// its own switch on top.
void TestRecordingSetup::keyRecordingIsOffUntilSwitchedOn()
{
    auto& settings = RecordingSettingsManager::instance();
    const int remembered = settings.keyRecordingMode();
    auto restore = qScopeGuard([&settings, remembered] { settings.setKeyRecordingMode(remembered); });
    settings.setKeyRecordingMode(0);
    SnapTray::ScreenPickerViewModel viewModel;
    QVERIFY(!viewModel.recordShortcutKeys());
    QVERIFY(!viewModel.recordTypedText());
    if (!viewModel.keyRecordingSupported()) {
        viewModel.setRecordShortcutKeys(true);
        QCOMPARE(settings.keyRecordingMode(), 0);
        QSKIP("Key recording is not available on this platform");
    }
    viewModel.setRecordTypedText(true); // not without shortcuts first
    QCOMPARE(settings.keyRecordingMode(), 0);
    viewModel.setRecordShortcutKeys(true);
    QCOMPARE(settings.keyRecordingMode(), int(SnapTray::KeyRecordingMode::Shortcuts));
    viewModel.setRecordTypedText(true);
    QCOMPARE(settings.keyRecordingMode(), int(SnapTray::KeyRecordingMode::AllKeys));
    viewModel.setRecordShortcutKeys(false);
    QCOMPARE(settings.keyRecordingMode(), 0);
    QVERIFY(!viewModel.recordTypedText());
}

void TestRecordingSetup::setupTogglesSaveSettings()
{
    SnapTray::ScreenPickerViewModel viewModel;
    viewModel.setAudioEngineFactory(factory());
    auto& settings = RecordingSettingsManager::instance();
    QVERIFY(!viewModel.microphoneEnabled());
    QVERIFY(!viewModel.systemAudioEnabled());

    viewModel.setMicrophoneEnabled(true);
    QVERIFY(settings.audioEnabled());
    QCOMPARE(settings.audioSource(), SnapTray::kAudioSourceMicrophone);
    viewModel.setSystemAudioEnabled(true);
    QCOMPARE(settings.audioSource(), SnapTray::kAudioSourceBoth);
    viewModel.setMicrophoneEnabled(false);
    QCOMPARE(settings.audioSource(), SnapTray::kAudioSourceSystem);
    viewModel.setSystemAudioEnabled(false);
    QVERIFY(!settings.audioEnabled());

    viewModel.setSelectedDevice(QStringLiteral("usb-mic"));
    QCOMPARE(settings.audioDevice(), QStringLiteral("usb-mic"));

    viewModel.setShowSetupBeforeRecording(true);
    QVERIFY(settings.showSetupBeforeRecording());

    // A new picker reads the saved choices back.
    settings.setAudioEnabled(true);
    settings.setAudioSource(SnapTray::kAudioSourceBoth);
    SnapTray::ScreenPickerViewModel reopened;
    QVERIFY(reopened.microphoneEnabled());
    QVERIFY(reopened.systemAudioEnabled());
    QCOMPARE(reopened.selectedDevice(), QStringLiteral("usb-mic"));
}

void TestRecordingSetup::chooseAndCancelReleaseMicrophone()
{
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!primaryScreen) {
        QSKIP("No screen available");
    }
    qRegisterMetaType<QScreen*>("QScreen*");
    SnapTray::ScreenSource source;
    source.id = QStringLiteral("screen-a");
    source.name = QStringLiteral("Display A");
    source.screen = primaryScreen;

    for (bool choose : {true, false}) {
        m_engineState = std::make_shared<FakeEngineState>();
        RecordingSettingsManager::instance().setAudioEnabled(false);
        SnapTray::ScreenPickerViewModel viewModel({source});
        viewModel.setAudioEngineFactory(factory());
        viewModel.levelMonitor().setPermissionFunctions([] { return Permission::Authorized; }, {});

        // Testing needs the microphone switched on.
        viewModel.toggleMicrophoneTest();
        QVERIFY(!viewModel.microphoneTestActive());
        viewModel.setMicrophoneEnabled(true);
        viewModel.toggleMicrophoneTest();
        QVERIFY(viewModel.microphoneTestActive());
        QCOMPARE(viewModel.microphoneTestStatus(),
                 SnapTray::ScreenPickerViewModel::tr("Speak to test the microphone"));
        QCOMPARE(m_engineState->started, 1);

        // The test microphone is released before the recording is started,
        // so the two captures never overlap.
        bool releasedBeforeSignal = false;
        auto check = [&] { releasedBeforeSignal = !viewModel.microphoneTestActive(); };
        connect(&viewModel, &SnapTray::ScreenPickerViewModel::screenChosen, this, check);
        connect(&viewModel, &SnapTray::ScreenPickerViewModel::cancelled, this, check);
        if (choose) viewModel.chooseScreen(0);
        else viewModel.cancel();
        QVERIFY(releasedBeforeSignal);
        QTRY_COMPARE(m_engineState->destroyed, m_engineState->created);
    }
}

void TestRecordingSetup::missingSavedDeviceStaysVisible()
{
    RecordingSettingsManager::instance().setAudioDevice(QStringLiteral("unplugged-mic"));
    SnapTray::ScreenPickerViewModel viewModel;
    viewModel.setAudioEngineFactory(factory());
    QVERIFY(!viewModel.devicesLoaded());
    viewModel.loadDevices();
    QVERIFY(viewModel.devicesLoaded());
    const QVariantList devices = viewModel.inputDevices();
    QCOMPARE(devices.size(), 3);
    const QVariantMap missing = devices.last().toMap();
    QCOMPARE(missing.value(QStringLiteral("value")).toString(), QStringLiteral("unplugged-mic"));
    QVERIFY(missing.value(QStringLiteral("missing")).toBool());
    QCOMPARE(viewModel.selectedDevice(), QStringLiteral("unplugged-mic"));

    m_engineState->systemAudioSupported = false;
    viewModel.loadDevices();
    QVERIFY(!viewModel.systemAudioSupported());
}

void TestRecordingSetup::outputNotes()
{
    auto& settings = RecordingSettingsManager::instance();
    settings.setOutputFormat(0);
    settings.setShowPreview(true);
    {
        SnapTray::ScreenPickerViewModel viewModel;
        QVERIFY(viewModel.outputHasAudio());
        QVERIFY(viewModel.audioNote().isEmpty());
        QVERIFY(viewModel.outputSummary().startsWith(QStringLiteral("MP4")));
    }
    settings.setOutputFormat(1);
    {
        SnapTray::ScreenPickerViewModel viewModel;
        QVERIFY(viewModel.outputHasAudio());
        QVERIFY(viewModel.audioNote().contains(QStringLiteral("silent")));
    }
    settings.setShowPreview(false);
    settings.setCountdownEnabled(false);
    {
        SnapTray::ScreenPickerViewModel viewModel;
        QVERIFY(!viewModel.outputHasAudio());
        QVERIFY(viewModel.audioNote().contains(QStringLiteral("no sound")));
        QVERIFY(viewModel.outputSummary().startsWith(QStringLiteral("GIF")));
        QVERIFY(viewModel.outputSummary().contains(QStringLiteral("No countdown")));
    }
    settings.setCountdownEnabled(true);
}

void TestRecordingSetup::dialogShowsSetup()
{
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!primaryScreen) {
        QSKIP("No screen available");
    }
    SnapTray::ScreenSource source;
    source.id = QStringLiteral("screen-a");
    source.name = QStringLiteral("Display A");
    source.screen = primaryScreen;
    RecordingSettingsManager::instance().setAudioEnabled(true);
    RecordingSettingsManager::instance().setAudioSource(SnapTray::kAudioSourceMicrophone);

    auto* viewModel = new SnapTray::ScreenPickerViewModel({source});
    viewModel->setAudioEngineFactory(factory());
    viewModel->levelMonitor().setPermissionFunctions([] { return Permission::Authorized; }, {});
    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    dialog.showCenteredOnScreen(primaryScreen);
    QQuickView* view = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* candidate = qobject_cast<QQuickView*>(window); candidate && candidate->isVisible())
            view = candidate;
    }
    QVERIFY(view);
    QVERIFY(view->rootObject());
    auto find = [view](const char* name) {
        return view->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name));
    };
    QVERIFY(find("recordingSetup"));
    QVERIFY(find("setupMicrophoneToggle"));
    QVERIFY(find("setupSystemAudioToggle"));
    QVERIFY(find("setupShowBeforeRecordingToggle"));
    auto* reader = find("setupScriptReader");
    auto* editor = find("setupScriptEditor");
    auto* previewToggle = find("setupPreviewScript");
    QVERIFY(reader && editor && previewToggle);
    QVERIFY(!reader->isVisible());
    view->rootObject()->setProperty("expanded", true);
    viewModel->setProperty("prompterDisplay", 0);
    editor->setProperty("text", QStringLiteral("Local script 稿件"));
    QVERIFY(QMetaObject::invokeMethod(previewToggle, "activateToggle"));
    QTRY_VERIFY(reader->isVisible());
    QCOMPARE(reader->property("script").toString(), viewModel->prompterScript());
    reader->setProperty("fontPixels", 36);
    QCOMPARE(viewModel->prompterFontSize(), 36);
    viewModel->setSources({});
    QVERIFY(!reader->isVisible());
    QVERIFY(reader->property("script").toString().isEmpty());
    viewModel->setSources({source});
    QVERIFY(!viewModel->prompterScreen());

    // One screen: an explicit Start button.
    QVERIFY(find("setupStartButton"));
    QVERIFY(find("setupStartButton")->isVisible());
    // Devices load after the dialog is shown, without blocking its creation.
    QTRY_VERIFY(viewModel->devicesLoaded());
    QVERIFY(find("setupMicrophoneTest")->isVisible());

    // One accessible press starts the test; a second handler would stop it again.
    QAccessibleInterface* testButton = QAccessible::queryAccessibleInterface(find("setupMicrophoneTestButton"));
    QVERIFY(testButton && testButton->actionInterface());
    testButton->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QVERIFY(viewModel->microphoneTestActive());
    QTRY_VERIFY(find("setupMicrophoneLevel")->isVisible());
    viewModel->cancel();
    QVERIFY(!viewModel->microphoneTestActive());
}

void TestRecordingSetup::recoveryDialogLists()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_q.mp4"));
    SnapTray::RecordingSession::Recoverable playable;
    playable.info.videoPath = video;
    playable.info.startedAt = QDateTime::currentDateTime();
    playable.decodable = true;
    playable.durationMs = 65000;
    SnapTray::RecordingSession::Recoverable broken = playable;
    broken.decodable = false;

    auto* viewModel = new SnapTray::RecordingRecoveryViewModel;
    viewModel->setRecoveries({playable, broken});
    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/RecordingRecoveryDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    dialog.showCenteredOnScreen(QGuiApplication::primaryScreen());
    QQuickView* view = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* candidate = qobject_cast<QQuickView*>(window); candidate && candidate->isVisible())
            view = candidate;
    }
    QVERIFY(view);
    // Recover only where something can be played; Discard on every row.
    QList<QQuickItem*> actions;
    int discardButtons = 0;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* item) {
        if (item->objectName() == QLatin1String("recoveryRecoverButton") && item->isVisible()) actions.append(item);
        if (item->objectName() == QLatin1String("recoveryDiscardButton")) ++discardButtons;
        for (QQuickItem* child : item->childItems()) walk(child);
    };
    walk(qobject_cast<QQuickItem*>(view->rootObject()));
    QCOMPARE(actions.size(), 1);
    QCOMPARE(discardButtons, 2);
    QSignalSpy recover(viewModel, &SnapTray::RecordingRecoveryViewModel::recoverRequested);
    viewModel->recover(0);
    QCOMPARE(recover.count(), 1);
    QCOMPARE(recover.first().first().toString(), video);

    auto pending = broken;
    pending.probeTimedOut = true;
    viewModel->setRecoveries({pending});
    QVERIFY(viewModel->recordings().first().toMap().value("status").toString().contains("timed out"));
    QSignalSpy retry(viewModel, &SnapTray::RecordingRecoveryViewModel::retryRequested);
    const auto action = [&]() -> QQuickItem* {
        actions.clear();
        walk(qobject_cast<QQuickItem*>(view->rootObject()));
        return actions.value(0);
    };
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QTRY_VERIFY(action() && action()->parentItem()->x() > 0 && action()->parentItem()->parentItem()->height() > 0);
    QCOMPARE(action()->property("text").toString(), QStringLiteral("Retry"));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                      action()->mapToScene(action()->boundingRect().center()).toPoint());
    QTRY_COMPARE(retry.count(), 1);
    QVERIFY(action() && !action()->isEnabled());
    viewModel->recover(0);
    QCOMPARE(retry.count(), 1);
    QCOMPARE(recover.count(), 1);
    viewModel->setRecoveries({playable});
    QTRY_VERIFY(action() && action()->isEnabled());
    QCOMPARE(action()->property("text").toString(), QStringLiteral("Recover"));
    viewModel->recover(0);
    QCOMPARE(recover.count(), 2);
}

void TestRecordingSetup::recoveryDialogScrollsManyRecordings()
{
    // PR #172 review: the list grew with every recording, so enough of them
    // pushed the dialog past the screen and its lower rows and Later out of
    // reach. It is bounded by the screen and scrolls.
    QTemporaryDir dir;
    QList<SnapTray::RecordingSession::Recoverable> many;
    for (int i = 0; i < 40; ++i) {
        SnapTray::RecordingSession::Recoverable item;
        item.info.videoPath = dir.filePath(QStringLiteral("SnapTray_Recording_%1.mp4").arg(i));
        item.info.startedAt = QDateTime::currentDateTime().addSecs(-60 * i);
        item.decodable = true;
        item.durationMs = 1000 * (i + 1);
        many.append(item);
    }
    auto* viewModel = new SnapTray::RecordingRecoveryViewModel;
    viewModel->setRecoveries(many);
    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/RecordingRecoveryDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    QScreen* screen = QGuiApplication::primaryScreen();
    dialog.showCenteredOnScreen(screen);
    QQuickView* view = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* candidate = qobject_cast<QQuickView*>(window); candidate && candidate->isVisible())
            view = candidate;
    }
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    // Laid out (the window follows its content's size), it fits the screen.
    QTest::qWait(100);
    QTRY_COMPARE(view->height(), qRound(view->rootObject()->height()));
    QVERIFY2(view->height() <= screen->availableGeometry().height(),
             qPrintable(QStringLiteral("%1 > %2").arg(view->height()).arg(screen->availableGeometry().height())));
    // Every row is in the list, which scrolls.
    auto* list = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("recoveryList"));
    QVERIFY(list);
    QTRY_VERIFY(list->property("contentHeight").toReal() > list->height() && list->height() > 0);
    auto* later = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("recoveryLaterButton"));
    QVERIFY(later && later->isVisible());
    const QRectF laterRect = later->mapRectToScene(QRectF(0, 0, later->width(), later->height()));
    QVERIFY(laterRect.bottom() <= view->height());
    // The last row comes into view by scrolling.
    list->setProperty("contentY", list->property("contentHeight").toReal() - list->height());
    QQuickItem* lastDiscard = nullptr;
    std::function<void(QQuickItem*)> walk = [&](QQuickItem* item) {
        if (item->objectName() == QLatin1String("recoveryDiscardButton")) lastDiscard = item;
        for (QQuickItem* child : item->childItems()) walk(child);
    };
    walk(list);
    QVERIFY(lastDiscard);
    const QRectF lastRect = lastDiscard->mapRectToItem(list, QRectF(0, 0, lastDiscard->width(), lastDiscard->height()));
    QVERIFY2(lastRect.top() >= 0 && lastRect.bottom() <= list->height(),
             qPrintable(QStringLiteral("last row at %1-%2 of %3").arg(lastRect.top()).arg(lastRect.bottom()).arg(list->height())));
}

void TestRecordingSetup::libraryListsOpensAndDeletesProjects()
{
    // #191: the kept projects are listed, opened and deleted; the one open in
    // the preview is protected. The confirmation lives in the Library (#226).
    QTemporaryDir dir;
    SnapTray::RecordingProjects::setRootForTests(dir.filePath(QStringLiteral("projects")));
    auto resetRoot = qScopeGuard([] { SnapTray::RecordingProjects::setRootForTests(QString()); });
    QStringList dirs;
    for (const QString& name : {QStringLiteral("a.mp4"), QStringLiteral("b.mp4")}) {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(2048, 'v'));
        file.close();
        QImage thumbnail(32, 18, QImage::Format_RGB32);
        thumbnail.fill(Qt::blue);
        const auto project = SnapTray::RecordingProjects::create(dir.filePath(name), false, {}, thumbnail, 65000,
                                                                 dir.filePath(QStringLiteral("saved-") + name));
        QVERIFY(project.has_value());
        dirs.prepend(project->dir); // newest first
        QTest::qWait(5);
    }

    auto* viewModel = new SnapTray::RecordingLibraryViewModel;
    QCOMPARE(viewModel->count(), 2);
    const QVariantMap first = viewModel->projects().first().toMap();
    QCOMPARE(first.value(QStringLiteral("title")).toString(), QStringLiteral("saved-b.mp4"));
    QVERIFY(first.value(QStringLiteral("details")).toString().contains(QStringLiteral("1:05")));
    QVERIFY(first.value(QStringLiteral("thumbnail")).toString().startsWith(QStringLiteral("file:")));
    QVERIFY(!viewModel->totalSizeText().isEmpty());

    // The Library window's UI is covered by Qml_LibraryWindow (#226).
    std::unique_ptr<SnapTray::RecordingLibraryViewModel> owner(viewModel);
    QSignalSpy open(viewModel, &SnapTray::RecordingLibraryViewModel::openRequested);
    viewModel->open(0);
    QCOMPARE(open.count(), 1);
    QCOMPARE(open.first().first().toString(), dirs.first());

    viewModel->remove(0);
    QCOMPARE(viewModel->count(), 1);
    QVERIFY(!QFileInfo::exists(dirs.first()));
    QVERIFY(QFileInfo::exists(dirs.last()));

    // The project open in the preview can be neither opened nor deleted.
    viewModel->setOpenProjectDir(dirs.last());
    QVERIFY(viewModel->projects().first().toMap().value(QStringLiteral("open")).toBool());
    open.clear();
    viewModel->open(0);
    viewModel->remove(0);
    QCOMPARE(open.count(), 0);
    QVERIFY(QFileInfo::exists(dirs.last()));
    viewModel->setOpenProjectDir(QString());
    viewModel->remove(0);
    QCOMPARE(viewModel->count(), 0);
}

void TestRecordingSetup::recordingModeIsTheSameSettingEverywhere()
{
    // #193: the setup's mode is Settings > Recording's "After recording"
    // (showPreview); switching it changes what the setup says about audio.
    auto& settings = RecordingSettingsManager::instance();
    const int actionBefore = settings.quickSaveAction();
    auto restore = qScopeGuard([&settings, actionBefore] {
        settings.setShowPreview(true);
        settings.setOutputFormat(0);
        settings.setQuickSaveAction(actionBefore);
    });
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!primaryScreen) QSKIP("No screen available");
    SnapTray::ScreenSource source;
    source.id = QStringLiteral("screen-a");
    source.name = QStringLiteral("Display A");
    source.screen = primaryScreen;
    auto* viewModel = new SnapTray::ScreenPickerViewModel({source});
    viewModel->setAudioEngineFactory(factory());
    if (!viewModel->recordingModeSupported()) {
        QVERIFY(!viewModel->editMode()); // direct MP4 only: always quick
        delete viewModel;
        QSKIP("This platform records direct MP4 only");
    }
    settings.setOutputFormat(1); // GIF: audio only in edit mode
    QVERIFY(viewModel->editMode());
    QVERIFY(viewModel->outputHasAudio());
    const QString editSummary = viewModel->outputSummary();

    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    dialog.showCenteredOnScreen(primaryScreen);
    QQuickView* view = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* candidate = qobject_cast<QQuickView*>(window); candidate && candidate->isVisible())
            view = candidate;
    }
    QVERIFY(view);
    const auto find = [view](const char* name) {
        return view->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name));
    };
    QVERIFY(find("setupRecordingMode") && find("setupRecordingMode")->isVisible());
    QCOMPARE(find("setupRecordingMode")->property("currentIndex").toInt(), 0);
    QVERIFY(!find("setupQuickSaveAction")->isVisible());

    QSignalSpy changed(viewModel, &SnapTray::ScreenPickerViewModel::recordingModeChanged);
    QMetaObject::invokeMethod(find("setupRecordingMode"), "activated", Q_ARG(int, 1));
    QCOMPARE(changed.count(), 1);
    QVERIFY(!settings.showPreview());
    QVERIFY(!viewModel->editMode());
    // Quick GIF: no sound, a different summary, no key tracks.
    QVERIFY(!viewModel->outputHasAudio());
    QVERIFY(viewModel->outputSummary() != editSummary);
    QTRY_VERIFY(find("setupQuickSaveAction")->isVisible());
    QVERIFY(!find("setupMicrophoneToggle")->isEnabled());
    QVERIFY(!find("setupRecordKeysToggle")->isEnabled());
    QMetaObject::invokeMethod(find("setupQuickSaveAction"), "activated", Q_ARG(int, 2));
    QCOMPARE(settings.quickSaveAction(), int(RecordingSettingsManager::QuickSaveShowInFolder));

    // Changed elsewhere (Settings): a new setup shows it.
    settings.setShowPreview(true);
    SnapTray::ScreenPickerViewModel again({source});
    QVERIFY(again.editMode());
    QCOMPARE(again.quickSaveAction(), int(RecordingSettingsManager::QuickSaveShowInFolder));
    // Out-of-range values read as "do nothing".
    settings.setQuickSaveAction(7);
    QCOMPARE(settings.quickSaveAction(), int(RecordingSettingsManager::QuickSaveNothing));
}

// The setup names the modifier keys as this platform's keyboard labels them.
void TestRecordingSetup::keyToggleNamesThePlatformModifiers()
{
    auto& settings = RecordingSettingsManager::instance();
    auto restore = qScopeGuard([&settings] { settings.setShowPreview(true); });
    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!primaryScreen) QSKIP("No screen available");
    SnapTray::ScreenSource source;
    source.id = QStringLiteral("screen-a");
    source.name = QStringLiteral("Display A");
    source.screen = primaryScreen;
    auto* viewModel = new SnapTray::ScreenPickerViewModel({source});
    viewModel->setAudioEngineFactory(factory());
    if (!viewModel->keyRecordingSupported() || !viewModel->editMode()) {
        delete viewModel;
        QSKIP("The key toggle shows another description here");
    }
    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    dialog.showCenteredOnScreen(primaryScreen);
    QQuickItem* toggle = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* view = qobject_cast<QQuickView*>(window); view && view->isVisible() && view->rootObject())
            toggle = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("setupRecordKeysToggle"));
        if (toggle) break;
    }
    QVERIFY(toggle);
    const QString description = toggle->property("description").toString();
#if defined(Q_OS_MACOS)
    const QString expected = QStringLiteral("Control, Option or Command");
#elif defined(Q_OS_WIN)
    const QString expected = QStringLiteral("Ctrl, Alt or Win");
#else
    const QString expected = QStringLiteral("Ctrl, Alt or Super");
#endif
    QVERIFY2(description.contains(expected), qPrintable(description));
}

// PR #204 review: with every option shown the setup was taller than a short
// screen, pushing Start/Cancel off it. It is bounded by the screen and scrolls.
void TestRecordingSetup::setupFitsAShortScreen()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) QSKIP("No screen available");
    auto& settings = RecordingSettingsManager::instance();
    auto restore = qScopeGuard([&settings] {
        settings.setAudioEnabled(false);
        settings.setKeyRecordingMode(0);
    });
    settings.setShowPreview(true);
    settings.setAudioEnabled(true);
    settings.setAudioSource(SnapTray::kAudioSourceMicrophone);
    SnapTray::ScreenSource source;
    source.id = QStringLiteral("screen-a");
    source.name = QStringLiteral("Display A");
    source.screen = screen;
    auto* viewModel = new SnapTray::ScreenPickerViewModel({source});
    viewModel->setAudioEngineFactory(factory());
    if (viewModel->keyRecordingSupported()) viewModel->setRecordTypedText(true);
    SnapTray::QmlDialog dialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
                               viewModel, QStringLiteral("viewModel"));
    viewModel->setParent(&dialog);
    dialog.showCenteredOnScreen(screen);
    QQuickView* view = nullptr;
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (auto* candidate = qobject_cast<QQuickView*>(window); candidate && candidate->isVisible()
            && candidate->rootObject()
            && candidate->rootObject()->property("viewModel").value<QObject*>() == viewModel)
            view = candidate;
    }
    QVERIFY(view);
    QTRY_VERIFY(viewModel->devicesLoaded());
    // A short screen, shorter than the setup on every system.
    constexpr int kShortScreen = 360;
    view->rootObject()->setProperty("availableScreenHeight", kShortScreen);
    QTRY_VERIFY2(view->height() > 0 && qAbs(view->height() - view->rootObject()->height()) < 1,
                 qPrintable(QString("window %1, root %2").arg(view->height()).arg(view->rootObject()->height())));
    QVERIFY2(view->height() <= kShortScreen,
             qPrintable(QStringLiteral("%1 > %2").arg(view->height()).arg(kShortScreen)));
    auto* scroller = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("setupScroller"));
    QVERIFY(scroller);
    auto* start = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("setupStartButton"));
    QVERIFY(start && start->isVisible());
    // Start and Cancel stay in the window (after the layout settles).
    QTRY_VERIFY2(start->mapRectToScene(QRectF(0, 0, start->width(), start->height())).bottom() <= view->height(),
                 qPrintable(QString::number(start->mapRectToScene(QRectF(0, 0, start->width(), start->height())).bottom())));
    // Everything does not fit: the rest scrolls into view.
    QTRY_VERIFY(scroller->property("contentHeight").toReal() > scroller->height());
    scroller->setProperty("contentY", scroller->property("contentHeight").toReal() - scroller->height());
    auto* last = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("setupShowBeforeRecordingToggle"));
    QVERIFY(last);
    QVERIFY(last->mapToScene(QPointF()).y() >= scroller->mapToScene(QPointF(0, scroller->height())).y());
    QVERIFY(last->mapToScene(QPointF(0, last->height())).y() <= view->height());

    // The complete summary, including its actions, must remain reachable
    // when even the fixed footer would be taller than the display.
    constexpr int kExtremeHeight = 182;
    view->rootObject()->setProperty("availableScreenHeight", kExtremeHeight);
    QTRY_VERIFY2(view->height() <= kExtremeHeight,
                 qPrintable(QString("window %1, root %2, footer %3").arg(view->height())
                     .arg(view->rootObject()->height()).arg(view->rootObject()->property("footerHeight").toReal())));
    QTRY_VERIFY(scroller->property("contentHeight").toReal() > scroller->height());
    auto* compactStart = scroller->findChild<QQuickItem*>("setupStartButton");
    QVERIFY(compactStart && compactStart->isVisible());
    scroller->setProperty("contentY", 0);
    compactStart->forceActiveFocus();
    QTRY_VERIFY(compactStart->mapToScene(QPointF(0, compactStart->height())).y() <= view->height());
    QVERIFY(compactStart->mapToScene(QPointF()).y() >= scroller->mapToScene(QPointF()).y());
}

void TestRecordingSetup::quickSaveActionsDoWhatTheySay()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("saved.mp4"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    }
    QList<QUrl> opened;
    const auto openUrl = [&opened](const QUrl& url) {
        opened.append(url);
        return true;
    };
    QVERIFY(!SnapTray::QuickSaveAction::apply(RecordingSettingsManager::QuickSaveNothing, path, openUrl));
    QVERIFY(opened.isEmpty());
    QVERIFY(SnapTray::QuickSaveAction::apply(RecordingSettingsManager::QuickSaveShowInFolder, path, openUrl));
    QCOMPARE(opened.size(), 1);
    QCOMPARE(opened.first(), QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    // A file that is gone: nothing is opened or copied.
    QVERIFY(!SnapTray::QuickSaveAction::apply(RecordingSettingsManager::QuickSaveShowInFolder,
                                              dir.filePath(QStringLiteral("missing.mp4")), openUrl));
    QCOMPARE(opened.size(), 1);

    std::unique_ptr<QMimeData> data(SnapTray::QuickSaveAction::fileMimeData(path));
    QCOMPARE(data->urls(), QList<QUrl>{QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath())});
    QCOMPARE(data->text(), QFileInfo(path).absoluteFilePath());
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QVERIFY(SnapTray::QuickSaveAction::apply(RecordingSettingsManager::QuickSaveCopyFile, path, openUrl));
    const QMimeData* copied = QGuiApplication::clipboard()->mimeData();
    QVERIFY(copied);
    if (copied->hasUrls()) {
        QCOMPARE(copied->urls().first(), QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()));
    } else {
        // Some offscreen/X11 test clipboards keep only the text.
        QCOMPARE(copied->text(), QFileInfo(path).absoluteFilePath());
    }
}

void TestRecordingSetup::compactDisclosure()
{
    QFETCH(bool, edit);
    QFETCH(bool, dark);
    QTest::failOnWarning(QRegularExpression(".*Binding loop.*"));
    const auto original = ToolbarStyleConfig::loadStyle();
    QTranslator translator;
    const auto qm = qEnvironmentVariable("SNAPTRAY_SETUP_QM");
    if (!qm.isEmpty()) {
        QVERIFY(translator.load(qm));
        QCoreApplication::installTranslator(&translator);
    }
    const auto restore = qScopeGuard([&] {
        QCoreApplication::removeTranslator(&translator);
        ToolbarStyleConfig::saveStyle(original);
        DesignSystem::instance().refreshTheme();
    });
    ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    DesignSystem::instance().refreshTheme();
    QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl("qrc:/SnapTrayQml/components/RecordingAreaSelector.qml"));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.resize(520, 292);
    auto* root = view.rootObject();
    root->setProperty("editMode", edit);
    root->setProperty("keyMode", edit ? 2 : 0);
    root->setProperty("sourceName", "Display 1");
    root->setProperty("prompterName", "Display 2");
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const auto out = qEnvironmentVariable("SNAPTRAY_AREA_EVIDENCE");
    const auto shot = [&](const QString& state) {
        if (out.isEmpty()) return;
        QSignalSpy frame(&view, &QQuickWindow::afterAnimating);
        view.requestUpdate();
        QVERIFY(frame.wait());
        QVERIFY(view.grabWindow().save(QDir(out).filePath(state + "-" + QTest::currentDataTag() + ".png")));
    };
    QSignalSpy chosen(root, SIGNAL(accepted(qreal,qreal,qreal,qreal)));
    QSignalSpy full(root, SIGNAL(fullScreenChosen()));
    QSignalSpy fallback(root, SIGNAL(setupRequested()));
    QTRY_VERIFY(root->property("compact").toBool());
    QVERIFY(QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, 20), Q_ARG(QVariant, 30),
                                     Q_ARG(QVariant, 220), Q_ARG(QVariant, 120)));
    root->forceActiveFocus();
    QTest::keyClick(&view, Qt::Key_Return);
    auto* back = root->findChild<QQuickItem*>("areaBackButton");
    auto* start = root->findChild<QQuickItem*>("areaConfirmSelectionButton");
    QVERIFY(back && start);
    QTRY_VERIFY(back->hasActiveFocus());
    QTRY_VERIFY(start->isEnabled());
    QVERIFY(view.rootObject()->boundingRect().contains(start->mapToScene(start->boundingRect().center())));
    shot("review");
    QTest::keyClick(&view, Qt::Key_Escape);
    QCOMPARE(fallback.count(), 0);
    QCOMPARE(chosen.count(), 0);
    QCOMPARE(root->property("selW").toInt(), 200);
    QVERIFY(!root->property("reviewing").toBool());
    // The macOS backing surface snaps odd physical heights to a pair of
    // pixels. Use a stricter, exactly representable height at fractional DPR.
    const int shortHeight = qFuzzyCompare(view.devicePixelRatio(), qreal(qRound(view.devicePixelRatio())))
        ? 182 : 176;
    view.resize(440, shortHeight);
    root->setProperty("prompterName", QStringLiteral("External Display 2 — Studio Monitor (3840 × 2160)"));
    QTRY_COMPARE(root->height(), qreal(shortHeight));
    QVERIFY(QMetaObject::invokeMethod(root, "confirm"));
    QTRY_COMPARE(fallback.count(), 1);
    QCOMPARE(chosen.count(), 0);
    QCOMPARE(full.count(), 0);
    QVERIFY(QMetaObject::invokeMethod(root, "backToArea"));
    root->setProperty("returnedFromSetup", true);
    QVERIFY(QMetaObject::invokeMethod(root, "confirm"));
    auto* scroll = root->findChild<QQuickItem*>("areaNoticeScroll");
    QVERIFY(scroll);
    QTRY_VERIFY(scroll->property("contentHeight").toReal() > scroll->height());
    QVERIFY(!start->isEnabled());
    shot("scroll");
    for (int i = 0; i < 12 && !start->isEnabled(); ++i)
        QTest::keyClick(&view, Qt::Key_PageDown);
    QTRY_VERIFY(start->isEnabled());
    shot("ready");
    QCOMPARE(fallback.count(), 1);
    start->forceActiveFocus();
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(chosen.count(), 1);
    QCOMPARE(chosen.first(), QVariantList({20., 30., 200., 90.}));
    QCOMPARE(full.count(), 0);
}

void TestRecordingSetup::areaDisclosure_data()
{
    QTest::addColumn<bool>("edit");
    QTest::addColumn<bool>("dark");
    QTest::newRow("quick-light") << false << false;
    QTest::newRow("quick-dark") << false << true;
    QTest::newRow("edit-light") << true << false;
    QTest::newRow("edit-dark") << true << true;
}

void TestRecordingSetup::areaDisclosure()
{
    QFETCH(bool, edit);
    QFETCH(bool, dark);
    auto* screen = QGuiApplication::primaryScreen();
    if (!screen) QSKIP("No screen available");
    auto& settings = RecordingSettingsManager::instance();
    const auto previous = ToolbarStyleConfig::loadStyle();
    const bool preview = settings.showPreview();
    const int keys = settings.keyRecordingMode();
    QTranslator translator;
    const auto qm = qEnvironmentVariable("SNAPTRAY_SETUP_QM");
    if (!qm.isEmpty()) {
        QVERIFY(translator.load(qm));
        QCoreApplication::installTranslator(&translator);
    }
    const auto restore = qScopeGuard([&] {
        QCoreApplication::removeTranslator(&translator);
        ToolbarStyleConfig::saveStyle(previous);
        DesignSystem::instance().refreshTheme();
        settings.setShowPreview(preview);
        settings.setKeyRecordingMode(keys);
    });
    ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    DesignSystem::instance().refreshTheme();
    settings.setShowPreview(edit);
    settings.setKeyRecordingMode(2);
    SnapTray::QmlRecordingAreaSelector selector;
    QSignalSpy chosen(&selector, &SnapTray::QmlRecordingAreaSelector::areaChosen);
    QSignalSpy cancelled(&selector, &SnapTray::QmlRecordingAreaSelector::cancelled);
    selector.start(screen);
    auto* root = selector.rootItem();
    QVERIFY(root);
    QTRY_COMPARE(root->window()->geometry(), screen->geometry());
    QVERIFY(QTest::qWaitForWindowExposed(root->window()));
    if (edit && PlatformFeatures::instance().capabilities().recordingDirectMp4Only) {
        QVERIFY(!root->property("editMode").toBool());
        QCOMPARE(root->property("keyMode").toInt(), 0);
        return;
    }
    QCOMPARE(root->property("editMode").toBool(), edit);
    if (!edit) QCOMPARE(root->property("keyMode").toInt(), 0);
    const auto out = qEnvironmentVariable("SNAPTRAY_AREA_EVIDENCE");
    const auto capture = [&](const QString& state) {
        if (out.isEmpty()) return;
        root->setProperty("sourceName", QStringLiteral("Display 1"));
        QSignalSpy frame(root->window(), &QQuickWindow::afterAnimating);
        root->window()->requestUpdate();
        QVERIFY(frame.wait());
        const auto name = state + "-" + QTest::currentDataTag() + ".png";
        QVERIFY(root->window()->grabWindow().save(QDir(out).filePath(name)));
        auto* panel = root->findChild<QQuickItem*>("areaToolbar");
        QVERIFY(panel);
        const auto grab = panel->grabToImage();
        QVERIFY(grab);
        QTRY_VERIFY(!grab->image().isNull());
        QVERIFY(grab->image().save(QDir(out).filePath("panel-" + name)));
    };
    auto* notice = root->findChild<QQuickItem*>("areaScopeNotice");
    QVERIFY(notice && notice->isVisible());
    const auto expected = QCoreApplication::translate("ScreenPickerDialog", edit
        ? "The whole screen is still recorded; the preview opens cropped to the area."
        : "Only the area is recorded.");
    QCOMPARE(notice->property("text").toString(), expected);
    auto* record = root->findChild<QQuickItem*>("areaRecordButton");
    QVERIFY(record && !record->isEnabled());
    capture("empty");
    QVERIFY(QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, 60), Q_ARG(QVariant, 80),
                                     Q_ARG(QVariant, 400), Q_ARG(QVariant, 260)));
    QVERIFY(record->isEnabled());
    capture("selected");
    root->forceActiveFocus();
    QTest::keyClick(root->window(), Qt::Key_Right);
    QCOMPARE(root->property("selX").toReal(), 60.0 + 1.0 / screen->devicePixelRatio());
    QTest::keyClick(root->window(), Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(root->property("selH").toReal(), 180.0 + 1.0 / screen->devicePixelRatio());
    if (!edit) {
        QVERIFY(QMetaObject::invokeMethod(root, "chooseFullScreen"));
        QCOMPARE(chosen.count(), 0);
        QVERIFY(root->property("confirmingFull").toBool());
        capture("confirm");
        QTest::keyClick(root->window(), Qt::Key_Escape);
        QVERIFY(!root->property("confirmingFull").toBool());
        QCOMPARE(root->property("selW").toInt(), 340);
        QCOMPARE(cancelled.count(), 0);
        QVERIFY(QMetaObject::invokeMethod(root, "chooseFullScreen"));
        auto* confirm = root->findChild<QQuickItem*>("areaConfirmFullButton");
        QVERIFY(confirm && confirm->isVisible());
        confirm->forceActiveFocus();
        QTest::keyClick(root->window(), Qt::Key_Return);
        QCOMPARE(chosen.count(), 1);
        QCOMPARE(chosen.first().first().toRect(), screen->geometry());
    } else {
        settings.setShowPreview(false);
        QVERIFY(QMetaObject::invokeMethod(root, "confirm"));
        QCOMPARE(chosen.count(), 0);
        QCOMPARE(cancelled.count(), 1);
    }
}

void TestRecordingSetup::quickAreaNeedsExactConfirmation()
{
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    auto& settings = RecordingSettingsManager::instance();
    const bool original = settings.showPreview();
    const auto restore = qScopeGuard([&] { settings.setShowPreview(original); });
    settings.setShowPreview(false);
    SnapTray::QmlRecordingAreaSelector selector;
    QSignalSpy chosen(&selector, &SnapTray::QmlRecordingAreaSelector::areaChosen);
    selector.start(screen);
    auto* root = selector.rootItem();
    QVERIFY(root);
    QTRY_COMPARE(root->window()->geometry(), screen->geometry());
    // A half-logical origin cannot be passed unchanged to the integer capture
    // API. At 1x the odd width and height must be expanded as well.
    const QRectF draft(20.5, 30.5, 101, 101);
    QVERIFY(QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, draft.left()),
        Q_ARG(QVariant, draft.top()), Q_ARG(QVariant, draft.right()), Q_ARG(QVariant, draft.bottom())));
    const auto submit = [&] {
        return QMetaObject::invokeMethod(root, "accepted", Q_ARG(qreal, root->property("selX").toReal()),
            Q_ARG(qreal, root->property("selY").toReal()), Q_ARG(qreal, root->property("selW").toReal()),
            Q_ARG(qreal, root->property("selH").toReal()));
    };
    QVERIFY(submit());
    QCOMPARE(chosen.count(), 0);
    const QRectF adjusted(root->property("selX").toReal(), root->property("selY").toReal(),
                          root->property("selW").toReal(), root->property("selH").toReal());
    QVERIFY(adjusted != draft);
    QVERIFY(root->property("adjusted").toBool());
    const auto pixels = root->property("effectiveSize").toSize();
    QVERIFY(pixels.width() >= 64 && pixels.height() >= 64);
    QCOMPARE(pixels.width() % 2, 0);
    QCOMPARE(pixels.height() % 2, 0);
    if (qFuzzyCompare(screen->devicePixelRatio(), 1.0))
        QCOMPARE(adjusted, QRectF(21, 31, 102, 102));
    QVERIFY(submit());
    QCOMPARE(chosen.count(), 1);
    QCOMPARE(chosen.first().first().toRectF(), adjusted.translated(screen->geometry().topLeft()));
}

void TestRecordingSetup::areaSelectorChoosesAnAreaOfOneScreen()
{
    // #194: a recording-only overlay on one screen; the area is reported in
    // global logical coordinates and never smaller than 64 video pixels.
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) QSKIP("No screen available");
    SnapTray::QmlRecordingAreaSelector selector;
    QSignalSpy chosen(&selector, &SnapTray::QmlRecordingAreaSelector::areaChosen);
    QSignalSpy cancelled(&selector, &SnapTray::QmlRecordingAreaSelector::cancelled);
    selector.start(screen);
    QQuickItem* root = selector.rootItem();
    QVERIFY(root);
    QTRY_VERIFY(root->width() > 0);
    const qreal dpr = screen->devicePixelRatio();
    QCOMPARE(root->property("minSide").toInt(), qCeil(64 / dpr));
    auto* toolbar = root->findChild<QQuickItem*>(QStringLiteral("areaToolbar"));
    QVERIFY(toolbar);
    // It covers the screen it chooses on.
    QTRY_COMPARE(root->window()->geometry(), screen->geometry());
#ifdef Q_OS_MACOS
    // Not a macOS full screen window: that Space of its own hides the desktop
    // being chosen from behind a black background.
    QTest::qWait(500);
    QVERIFY(!(root->window()->windowStates() & Qt::WindowFullScreen));
    QCOMPARE(root->window()->geometry(), screen->geometry());
#endif

    // Nothing drawn: Record does nothing.
    QMetaObject::invokeMethod(root, "confirm");
    QCOMPARE(chosen.count(), 0);
    QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, 10), Q_ARG(QVariant, 20), Q_ARG(QVariant, 330),
                              Q_ARG(QVariant, 200));
    QVERIFY(root->property("hasSelection").toBool());
    QVERIFY(QTest::qWaitForWindowExposed(root->window()));
    // Drawing changes the hint width. The Flow may still have its pre-selection
    // positions even on an exposed window, especially when Record wraps.
    auto* button = root->findChild<QQuickItem*>(QStringLiteral("areaRecordButton"));
    QVERIFY(button && button->isEnabled());
    button->parentItem()->ensurePolished();
    // The hint and the toolbar padding both sit above the drawing surface.
    for (const QPointF pos : {QPointF(18, 20), QPointF(3, toolbar->height() / 2)}) {
        QTest::mouseClick(root->window(), Qt::LeftButton, Qt::NoModifier, toolbar->mapToScene(pos).toPoint());
        QVERIFY(root->property("hasSelection").toBool());
        QCOMPARE(chosen.count(), 0);
    }
    const auto recordCenter = button->mapToScene(button->boundingRect().center());
    QVERIFY(root->boundingRect().contains(recordCenter));
    QTest::mouseClick(root->window(), Qt::LeftButton, Qt::NoModifier, recordCenter.toPoint());
    QCOMPARE(chosen.count(), 1);
    // Global: from where the overlay window is.
    const QPoint origin = root->window()->position();
    QCOMPARE(chosen.last().first().toRect(), QRect(origin + QPoint(10, 20), QSize(320, 180)));

    // A ratio fits inside the drawn area.
    QMetaObject::invokeMethod(root, "applyRatio", Q_ARG(QVariant, 3)); // 1:1
    QCOMPARE(root->property("selW").toReal(), root->property("selH").toReal());
    QCOMPARE(root->property("selH").toReal(), 180.0);
    const qreal minSide = root->property("minSide").toReal();
    root->setProperty("selW", minSide);
    root->setProperty("selH", minSide);
    QVERIFY(QMetaObject::invokeMethod(root, "applyRatio", Q_ARG(QVariant, 1)));
    QCOMPARE(root->property("selH").toReal(), minSide);
    QVERIFY(qFuzzyCompare(root->property("selW").toReal() / minSide, 16.0 / 9.0));
    // Drawn past the edge: kept on this screen.
    QMetaObject::invokeMethod(root, "applyRatio", Q_ARG(QVariant, 0));
    QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, root->width() - 50), Q_ARG(QVariant, 10),
                              Q_ARG(QVariant, root->width() + 500), Q_ARG(QVariant, 300));
    QCOMPARE(root->property("selX").toReal() + root->property("selW").toReal(), root->width());
    // Too small to record: no area.
    QMetaObject::invokeMethod(root, "drawTo", Q_ARG(QVariant, 0), Q_ARG(QVariant, 0), Q_ARG(QVariant, 5),
                              Q_ARG(QVariant, 5));
    QVERIFY(!root->property("hasSelection").toBool());
    // Only one terminal result per presentation.
    QMetaObject::invokeMethod(root, "chooseFullScreen");
    QCOMPARE(chosen.count(), 1);
    selector.start(screen);
    root = selector.rootItem();
    QVERIFY(root);
    QTRY_COMPARE(root->window()->geometry(), screen->geometry());
    QVERIFY(QTest::qWaitForWindowExposed(root->window()));
    QTRY_COMPARE(root->size(), QSizeF(screen->size()));
    auto* full = root->findChild<QQuickItem*>("areaFullScreenButton");
    QVERIFY(full && full->isEnabled() && full->isVisible());
    full->forceActiveFocus();
    QTest::keyClick(root->window(), Qt::Key_Return);
    QCOMPARE(chosen.count(), 2);
    QCOMPARE(chosen.last().first().toRect(), screen->geometry());
    // Esc cancels.
    selector.start(screen);
    root = selector.rootItem();
    QVERIFY(root);
    QQuickWindow* window = root->window();
    QVERIFY(window);
    root->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_COMPARE(cancelled.count(), 1);
    selector.close();
    QVERIFY(!selector.rootItem());
    QTest::qWait(50);
    QCOMPARE(cancelled.count(), 1); // closing it ourselves is not a cancel

    // A narrow screen (a portrait display at 200%): the toolbar wraps and
    // Record stays on screen (PR #205 review).
    selector.start(screen);
    root = selector.rootItem();
    QVERIFY(root);
    constexpr int kNarrow = 720;
    // macOS applies showFullScreen() asynchronously: let it land first, or it
    // undoes the narrow size below once it does.
    QTRY_COMPARE(root->window()->geometry(), screen->geometry());
    root->window()->showNormal();
    QTRY_VERIFY(!(root->window()->windowStates() & Qt::WindowFullScreen));
    root->window()->resize(kNarrow, 600);
    QTRY_COMPARE(int(root->width()), kNarrow);
    QQuickItem* record = root->findChild<QQuickItem*>(QStringLiteral("areaRecordButton"));
    QVERIFY(record);
    QTRY_VERIFY(record->mapRectToScene(QRectF(0, 0, record->width(), record->height())).right() <= kNarrow);
    QVERIFY(record->mapRectToScene(QRectF(0, 0, record->width(), record->height())).left() >= 0);

    // Closed by the window manager (Alt+F4): the setup is cancelled, once.
    root->window()->close();
    QTRY_COMPARE(cancelled.count(), 2);
    selector.close();
    QTest::qWait(50);
    QCOMPARE(cancelled.count(), 2);
}

void TestRecordingSetup::lostMicrophoneEndsTheTest_data()
{
    QTest::addColumn<int>("failure");
    QTest::addColumn<int>("expected");
    // Windows reports deviceLost; macOS and PulseAudio report no active source.
    QTest::newRow("deviceLost") << 0 << int(AudioLevelMonitor::State::DeviceMissing);
    QTest::newRow("async startup") << 1 << int(AudioLevelMonitor::State::Unavailable);
    QTest::newRow("no active source") << 2 << int(AudioLevelMonitor::State::Unavailable);
}

void TestRecordingSetup::lostMicrophoneEndsTheTest()
{
    QFETCH(int, failure);
    QFETCH(int, expected);
    AudioLevelMonitor monitor;
    FakeLevelEngine* engine = nullptr;
    auto state = m_engineState;
    monitor.setEngineFactory([state, &engine] { return engine = new FakeLevelEngine(state); });
    monitor.setPermissionFunctions([] { return Permission::Authorized; }, {});
    monitor.start(QString());
    QCOMPARE(monitor.state(), AudioLevelMonitor::State::Listening);
    if (failure == 1) {
        emit engine->startCompleted(false);
    } else if (failure == 0) {
        emit engine->deviceLost(IAudioCaptureEngine::AudioSource::Microphone);
    } else {
        emit engine->activeSourceChanged(IAudioCaptureEngine::AudioSource::None);
    }
    // Not "Speak to test the microphone" at a silent zero: an error state, engine released.
    QTRY_COMPARE(int(monitor.state()), expected);
    QCOMPARE(monitor.level(), 0.0f);
    QTRY_COMPARE(m_engineState->destroyed, m_engineState->created);
}

void TestRecordingSetup::selectWithKeyboardBeforeStarting()
{
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    SnapTray::ScreenSource a;
    a.screen = screen;
    a.name = "Display";
    a.geometry = QRect(-1280, 0, 1280, 720);
    auto b = a;
    b.geometry.moveLeft(0);
    auto* vm = new SnapTray::ScreenPickerViewModel({b, a});
    vm->setAudioEngineFactory(factory());
    SnapTray::QmlDialog dialog(QUrl("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml"), vm, "viewModel");
    dialog.showCenteredOnScreen(screen);
    QQuickView* view = nullptr;
    for (auto* window : QGuiApplication::topLevelWindows()) {
        auto* candidate = qobject_cast<QQuickView*>(window);
        if (candidate && candidate->rootObject() && candidate->rootObject()->property("viewModel").value<QObject*>() == vm)
            view = candidate;
    }
    QVERIFY(view && QTest::qWaitForWindowExposed(view));
    const auto findCard = [](auto&& self, QQuickItem* item) -> QQuickItem* {
        if (item->objectName() == "setupScreen0") return item;
        for (auto* child : item->childItems())
            if (auto* card = self(self, child)) return card;
        return nullptr;
    };
    auto* card = findCard(findCard, view->rootObject());
    QVERIFY(card);
    QSignalSpy chosen(vm, &SnapTray::ScreenPickerViewModel::screenChosen);
    QCOMPARE(vm->selectedIndex(), -1);
    card->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QCOMPARE(vm->selectedIndex(), 0);
    QTest::keyClick(view, Qt::Key_Right);
    QCOMPARE(vm->selectedIndex(), 1);
    QTest::keyClick(view, Qt::Key_Space);
    QCOMPARE(chosen.size(), 0);
    vm->identify();
    QVERIFY(vm->identifying());
    QTest::keyClick(view, Qt::Key_Escape);
    QVERIFY(!vm->identifying());
    QVERIFY(view->isVisible());
    vm->setEditMode(true);
    if (vm->editMode() && vm->keyRecordingSupported()) {
        vm->setRecordShortcutKeys(true);
        vm->setRecordTypedText(true);
        auto* privacy = view->rootObject()->findChild<QQuickItem*>("setupPrivacy");
        QVERIFY(privacy);
        QVERIFY(privacy->property("text").toString().contains("passwords"));
        vm->setEditMode(false);
        QCOMPARE(privacy->property("text").toString(), QStringLiteral("Keys off for this recording"));
        QVERIFY(vm->recordTypedText());
        QCOMPARE(vm->selectedIndex(), 1);
        vm->setRecordShortcutKeys(false);
    }
}

void TestRecordingSetup::explicitInputMustRemainAvailable()
{
    SnapTray::ScreenSource source;
    source.screen = QGuiApplication::primaryScreen();
    SnapTray::ScreenPickerViewModel model({source});
    model.setAudioEngineFactory(factory());
    model.setMicrophoneEnabled(true);
    model.setSelectedDevice("usb-mic");
    QVERIFY(!model.canStart());
    model.loadDevices();
    QVERIFY(model.canStart());
    m_engineState->devices.removeFirst();
    QSignalSpy chosen(&model, &SnapTray::ScreenPickerViewModel::screenChosen);
    model.confirm();
    QCOMPARE(chosen.size(), 0);
    QVERIFY(model.deviceMissing());
    QVERIFY(!model.canStart());
    QCOMPARE(model.selectedDevice(), QStringLiteral("usb-mic"));
    model.setSelectedDevice({});
    QVERIFY(model.canStart());
    model.confirm();
    model.confirm();
    QCOMPARE(chosen.size(), 1);
}

void TestRecordingSetup::setupEvidence()
{
    const auto output = qEnvironmentVariable("SNAPTRAY_SETUP_EVIDENCE");
    if (output.isEmpty()) QSKIP("Set SNAPTRAY_SETUP_EVIDENCE for native captures");
    QTranslator translator;
    const auto qm = qEnvironmentVariable("SNAPTRAY_SETUP_QM");
    if (!qm.isEmpty()) {
        QVERIFY(translator.load(qm));
        QCoreApplication::installTranslator(&translator);
    }
    const auto original = ToolbarStyleConfig::loadStyle();
    const auto restore = qScopeGuard([&] {
        ToolbarStyleConfig::saveStyle(original);
        DesignSystem::instance().refreshTheme();
        QCoreApplication::removeTranslator(&translator);
    });
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    SnapTray::ScreenSource left;
    left.name = "Studio Display";
    left.resolutionText = "5120 × 2880";
    left.geometry = QRect(-2560, 0, 2560, 1440);
    left.isPrimary = true;
    left.screen = screen;
    left.thumbnail = QImage(QFINDTESTDATA("../../src/qml/settings/PreviewLake.jpg"));
    QVERIFY(!left.thumbnail.isNull());
    auto right = left;
    right.isPrimary = false;
    right.geometry.moveLeft(0);
    // Visual fixtures share one native screen. Ambiguous objects cannot be submitted.
    auto* model = new SnapTray::ScreenPickerViewModel(QVector<SnapTray::ScreenSource>{});
    FakeLevelEngine* engine = nullptr;
    model->setAudioEngineFactory([this, &engine] { return engine = new FakeLevelEngine(m_engineState); });
    model->levelMonitor().setPermissionFunctions([] { return Permission::Authorized; }, {});
    SnapTray::QmlDialog dialog(QUrl("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml"), model, "viewModel");
    dialog.showCenteredOnScreen(screen);
    QQuickView* view = nullptr;
    for (auto* window : QGuiApplication::topLevelWindows()) {
        auto* candidate = qobject_cast<QQuickView*>(window);
        if (candidate && candidate->rootObject() && candidate->rootObject()->property("viewModel").value<QObject*>() == model)
            view = candidate;
    }
    QVERIFY(view && QTest::qWaitForWindowExposed(view));
    auto* root = view->rootObject();
    auto* scroller = root->findChild<QQuickItem*>("setupScroller");
    auto* action = root->findChild<QQuickItem*>("setupStartButton");
    QVERIFY(scroller && action);
    QTRY_VERIFY(model->devicesLoaded());
    const auto save = [&](const QString& name) {
        QTest::mouseMove(view, {2, 2});
        QTest::qWait(260);
        QVERIFY(action->mapToScene(QPointF(0, action->height())).y() <= view->height() + 1);
        QVERIFY(view->height() <= root->property("availableScreenHeight").toInt());
        const auto frame = view->grabWindow();
        QVERIFY(!frame.isNull());
        QVERIFY(frame.save(QDir(output).filePath(name + ".png")));
    };
    auto missing = left;
    missing.thumbnail = {};
    auto second = right;
    second.thumbnail = {};
    const bool dark = qEnvironmentVariableIsSet("SNAPTRAY_SETUP_DARK");
    {
        ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
        DesignSystem::instance().refreshTheme();
        const QString suffix = dark ? "-dark" : "-light";
        root->setProperty("availableScreenWidth", 1100);
        root->setProperty("availableScreenHeight", 1000);
        root->setProperty("expanded", false);
        scroller->setProperty("contentY", 0);
        model->setSources({left, right});
        model->setEditMode(true);
        model->setPreselectArea(false);
        model->setMicrophoneEnabled(false);
        model->setRecordShortcutKeys(false);
        QVERIFY(!action->isEnabled());
        save("01-select" + suffix);
        model->selectScreen(0);
        model->setRecordShortcutKeys(true);
        model->setRecordTypedText(true);
        model->setSelectedDevice("built-in");
        model->setMicrophoneEnabled(true);
        model->toggleMicrophoneTest();
        QVERIFY(engine && model->listening());
        QTimer samples;
        connect(&samples, &QTimer::timeout, engine, [&] { emit engine->audioDataReady(pcmWithPeak(19700), 0); });
        samples.start(20);
        save("02-edit" + suffix);
        samples.stop();
        model->stopMicrophoneTest();
        model->setMicrophoneEnabled(false);
        model->setSources({missing, second});
        model->selectScreen(1);
        model->setEditMode(false);
        save("03-quick" + suffix);
        model->setPreselectArea(true);
        save("04-area" + suffix);
        model->setSources({left});
        model->selectScreen(0);
        model->setEditMode(true);
        model->setPreselectArea(false);
        model->setRecordTypedText(false);
        save("05-single" + suffix);
        root->setProperty("expanded", true);
        QTest::qWait(120);
        scroller->setProperty("contentY", qMax(0., scroller->property("contentHeight").toReal() - scroller->height()));
        save("06-more" + suffix);
        root->setProperty("expanded", false);
        model->setSelectedDevice("USB-C");
        model->setMicrophoneEnabled(true);
        scroller->setProperty("contentY", 0);
        QVERIFY(model->deviceMissing());
        QCOMPARE(model->inputDevices().last().toMap().value("value").toString(), "USB-C");
        save("07-missing" + suffix);
        model->setMicrophoneEnabled(false);
        model->setRecordTypedText(true);
        model->setPreselectArea(true);
        root->setProperty("availableScreenWidth", 452);
        root->setProperty("availableScreenHeight", 560);
        save("08-short" + suffix);
        root->setProperty("summaryOnly", true);
        save("09-summary" + suffix);
        root->setProperty("summaryOnly", false);
        root->setProperty("availableScreenWidth", 1100);
        root->setProperty("availableScreenHeight", 1000);
        model->setPreselectArea(false);
        model->setRecordShortcutKeys(false);
        model->setSelectedDevice("usb-mic");
        model->setMicrophoneEnabled(true);
        auto* meter = root->findChild<QQuickItem*>("setupMicrophoneLevel");
        QVERIFY(meter);
        std::function<void(bool)> reply;
        model->levelMonitor().setPermissionFunctions([] { return Permission::NotDetermined; },
            [&](auto callback) { reply = std::move(callback); });
        model->toggleMicrophoneTest();
        QVERIFY(model->waiting() && !action->isEnabled() && !meter->isVisible());
        save("10-waiting" + suffix);
        QVERIFY(reply);
        reply(false);
        QTRY_VERIFY(model->permissionDenied());
        QVERIFY(!action->isEnabled() && !meter->isVisible());
        save("11-denied" + suffix);
        model->setMicrophoneEnabled(false);
        auto third = right;
        third.geometry.moveLeft(2560);
        model->setSources({left, right, third});
        model->selectScreen(1);
        save("12-three" + suffix);
        model->setPreselectArea(true);
        root->setProperty("availableScreenWidth", 552);
        root->setProperty("availableScreenHeight", 182);
        QTRY_VERIFY(view->height() <= 182);
        action = scroller->findChild<QQuickItem*>("setupStartButton");
        QVERIFY(action);
        QTRY_VERIFY(scroller->property("contentHeight").toReal() > scroller->height());
        scroller->setProperty("contentY", scroller->property("contentHeight").toReal() - scroller->height());
        save("13-return" + suffix);
    }
}

QTEST_MAIN(TestRecordingSetup)
#include "tst_RecordingSetup.moc"
