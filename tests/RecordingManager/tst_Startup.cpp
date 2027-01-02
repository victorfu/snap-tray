#include <QtTest>
#include <QFile>
#include <atomic>
#include <QDir>
#include <QScopeGuard>
#include <QSemaphore>
#include <QFutureWatcher>
#include <QUuid>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QScreen>
#include <QGuiApplication>
#include <QTimer>
#include "RecordingManager.h"
#include "settings/FileSettingsManager.h"
#include "qml/RecordingRecoveryViewModel.h"
#include "recording/RecordingProject.h"
#include "recording/RecordingSession.h"
#include "recording/AudioTracks.h"
#include "settings/RecordingSettingsManager.h"
#include "RecordingInitTask.h"
#include "qml/QmlRecordingControlBar.h"
#include "../Encoding/FakeAudioEncoder.h"
#include <QQuickItem>
#include <QQuickView>
#include <QTranslator>
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"
#include "qml/QmlOverlayManager.h"
#include <thread>
#ifdef Q_OS_WIN
#include <QEventLoop>
#include <QWidget>
#include <algorithm>
#include <chrono>
#include <vector>
#endif
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {
struct AudioCaptureTestState {
    int created = 0;
    int destroyed = 0;
    bool asynchronous = false;
    bool failStart = false;
    bool deliverBeforeFailure = false;
    bool sourcePcm = false;
    bool split = false;
    IAudioCaptureEngine::AudioSource initial = IAudioCaptureEngine::AudioSource::Both;
};
class FakeStartupAudio final : public IAudioCaptureEngine
{
public:
    explicit FakeStartupAudio(std::shared_ptr<AudioCaptureTestState> state) : m_state(std::move(state)) { ++m_state->created; }
    ~FakeStartupAudio() override { ++m_state->destroyed; }
    bool setAudioSource(AudioSource source) override { m_source = source; return true; }
    AudioSource audioSource() const override { return m_source; }
    bool setDevice(const QString& device) override { m_deviceId = device; return true; }
    AudioFormat audioFormat() const override { return {}; }
    QList<AudioDevice> availableInputDevices() const override { return {{"saved-device", "Test microphone", true}}; }
    QString defaultInputDevice() const override { return "saved-device"; }
    bool supportsSeparateTracks() const override { return m_state->split; }
    bool start() override {
        m_running = true;
        if (m_state->failStart) {
            if (m_state->deliverBeforeFailure) {
                // Captured silence and mixer padding have identical sample bytes.
                SnapTray::AudioCaptureDiagnostics diagnostics;
                diagnostics.receivedSourcePcm = m_state->sourcePcm;
                emit diagnosticsReady(diagnostics);
                emit audioDataReady(QByteArray(480 * 4, '\0'), 0);
            }
            return false;
        }
        if (m_state->initial != AudioSource::Both) emit activeSourceChanged(m_state->initial);
        return true;
    }
    bool startsAsynchronously() const override { return m_state->asynchronous; }
    bool continueAfterStartTimeout() override {
        if (!m_running || m_source != AudioSource::Both) return false;
        emit activeSourceChanged(AudioSource::Microphone);
        return true;
    }
    bool warnOnStop = false;
    void stop() override {
        if (m_running && warnOnStop) {
            std::thread([this] { emit warning(QStringLiteral("Late packet during drain")); }).join();
        }
        m_running = false;
    }
    void pause() override {}
    void resume() override {}
    bool isRunning() const override { return m_running; }
    bool isPaused() const override { return false; }
    QString engineName() const override { return "test"; }
    bool isAvailable() const override { return true; }
    bool isSystemAudioSupported() const override { return true; }
    void sendPcm() { emit audioDataReady(QByteArray(4, '\0'), 0); }
private:
    std::shared_ptr<AudioCaptureTestState> m_state;
    bool m_running = false;
};
class FakeStartupCapture final : public ICaptureEngine
{
public:
    bool setRegion(const QRect&, QScreen*) override { return true; }
    bool start() override { return true; }
    void stop() override {}
    std::atomic<bool> running{true};
    bool isRunning() const override { return running; }
    int framesRequested = 0;
    QImage captureFrame() override
    {
        ++framesRequested;
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::black);
        return image;
    }
    QString engineName() const override { return "test"; }
};
bool writeFile(const QString& path, const QByteArray& data = "x")
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}

class TestRecordingStartup : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void captureSkipsPollingWithoutEncodingWorker();
    void sessionClockFollowsRecordingLifecycle();
#ifdef Q_OS_WIN
    void liveWindowsStartupUnderLoad();
#endif
    void sustainedFrameLossWarnsOnce();
    void startRefusedWhenDiskIsFull();
    void cancelledDiskCheckCannotStartRecording();
    void diskSamplesWarnAndStopSafely_data();
    void diskSamplesWarnAndStopSafely();
    void finishedRecordingStaysRecoverable_data();
    void finishedRecordingStaysRecoverable();
    void quickModeSavesAndReportsTheFile();
    void sessionManifestFollowsTheRecording();
    void staleCleanupSparesPendingRecoveries();
    void recoveredRecordingOpensInPreview();
    void cleanupPendingCannotBeRecovered();
    void recoveredRecordingKeepsTheChosenArea();
    void savesNeverGoIntoTheProjectsFolder();
    void interruptionsKeepTheRecording_data();
    void interruptionsKeepTheRecording();
    void concurrentStopsEndOnce();
    void interruptionBeforeRecordingCancels();
    void userStopIsNotAnInterruption();
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    void missingProbeAfterEncodingError();
#endif
    void failedFinishSaysWhatWasKept_data();
    void failedFinishSaysWhatWasKept();
    void microphoneLossIsReported();
    void audioDeadline_data();
    void audioDeadline();
    void asynchronousAudioStart_data();
    void asynchronousAudioStart();
    void recoveredAnimationIsSavedDirectly();
    void recoveredRecordingKeepsItsQuality();
    void saveDialogSessionSurvivesANewRecording();
    void bufferedAnimationCountsTowardTheDiskGuard();
    void encoderWrittenBytesFeedTheDiskGuard();
    void controlBarBoundsAndDrag();
    void controlBarAudioMatrix();
    void controlBarEvidence();
    void controlBarOffersPauseResumeAndStop_data();
    void controlBarOffersPauseResumeAndStop();
    void waitingKeepsEventLoopResponsiveAndSettingsSnapshot();
    void permissionPolicy_data();
    void permissionPolicy();
    void staleAndDuplicateRepliesCannotStart();
    void missingScreenAndDestructionRejectReplies();
    void permissionWaitIsOutsideTimelineAndOldTimerIsIgnored();
    void encoderCapabilityControlsAudioPipeline_data();
    void encoderCapabilityControlsAudioPipeline();
    void missingInputBlocksStart();
    void denialBlocksCombinedRecording();
    void stopBeforeQueuedAudioStart_data();
    void stopBeforeQueuedAudioStart();
    void interruptedAudioStartup_data();
    void interruptedAudioStartup();
    void captureLossRecovery_data();
    void captureLossRecovery();
    void initialAudioFallback_data();
    void initialAudioFallback();
    void lostSystemAudioDeviceKeepsTheMicrophone_data();
    void lostSystemAudioDeviceKeepsTheMicrophone();
    void captureExclusionWarning_data();
    void captureExclusionWarning();
    void nativeStreamStopFinishesRecording_data();
    void nativeStreamStopFinishesRecording();
    void streamFailedBeforeHandoff();
    void basicBackendIgnoresUnsupportedPreferences();
private:
    static void beginSession(RecordingManager& manager, const QString& path, const QSize& size, bool audio)
    {
        manager.endSession(true);
        RecordingInitTask::Result result;
        result.session = manager.makeSessionInfo(path, size, audio);
        QVERIFY(result.beginSession());
        manager.m_session = std::move(result.session);
        manager.m_sessionLock = std::move(result.sessionLock);
        manager.m_sessionHeartbeat = 0;
    }
    static QSharedPointer<RecordingInitTask> makeInitTask(std::shared_ptr<AudioEncoderTestState> encoderState,
                                                          const QString& outputPath, bool audioEnabled);
    void prepare(RecordingManager& manager);
    // Brings a prepared `manager` into Recording with fake capture and encoder.
    void startWithFakeEngines(RecordingManager& manager, std::shared_ptr<AudioEncoderTestState> encoderState,
                              const QString& outputPath, bool audioEnabled = false);
    // The same for a silent recording, including the preparation.
    void startFakeRecording(RecordingManager& manager, std::shared_ptr<AudioEncoderTestState> encoderState);
    void startFakeRecordingForDisk(RecordingManager& manager, IVideoEncoder::ByteCounter written = nullptr);
};

void TestRecordingStartup::nativeStreamStopFinishesRecording_data()
{
    QTest::addColumn<bool>("userStopped");
    QTest::addColumn<bool>("paused");
    QTest::newRow("user-recording") << true << false;
    QTest::newRow("user-paused") << true << true;
    QTest::newRow("native-error") << false << false;
}

void TestRecordingStartup::streamFailedBeforeHandoff()
{
    RecordingManager manager;
    prepare(manager);
    auto task = QSharedPointer<RecordingInitTask>::create(RecordingInitTask::Config{});
    auto capture = std::make_unique<FakeStartupCapture>();
    QVERIFY(capture->start());
    std::unique_ptr<QThread> callback(QThread::create([&] {
        capture->running = false;
        emit capture->error(QStringLiteral("lost during initialization"));
    }));
    callback->start();
    callback->wait();
    task->result().captureEngine = std::move(capture);
    task->result().captureEngineStarted = true;
    task->result().success = true;
    manager.m_initTask = task;
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    manager.onInitializationComplete(task, manager.m_initGeneration);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(errors.count(), 1);
    QVERIFY(!manager.m_captureEngine);
    QVERIFY(!manager.m_encodingWorker);
}

void TestRecordingStartup::nativeStreamStopFinishesRecording()
{
    QFETCH(bool, userStopped);
    QFETCH(bool, paused);
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingManager manager;
    prepare(manager);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    startWithFakeEngines(manager, encoderState, "unused-native-stop-test.mp4");
    if (QTest::currentTestFailed()) return;
    if (paused) manager.pauseRecording();
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy cancelled(&manager, &RecordingManager::recordingCancelled);
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);
    if (userStopped) manager.m_captureEngine->stoppedByUser();
    else manager.m_captureEngine->error(QStringLiteral("native stream failed"));
    QCOMPARE(manager.state(), RecordingManager::State::Encoding);
    QVERIFY(!manager.m_captureEngine);
    QVERIFY(!manager.m_captureTimer);
    // Either way the recording is finished and kept: an interruption with
    // its reason, not an error.
    QCOMPARE(errors.count(), 0);
    QCOMPARE(interrupted.count(), 1);
    QCOMPARE(interrupted.first().first().value<SnapTray::RecordingStopReason>(),
             userStopped ? SnapTray::RecordingStopReason::SystemControl : SnapTray::RecordingStopReason::CaptureFailed);
    QCOMPARE(warnings.count(), 1);
    QVERIFY(warnings.first().first().toString().contains(QStringLiteral("Everything recorded so far is kept")));
    if (!userStopped) QVERIFY(warnings.first().first().toString().contains(QStringLiteral("native stream failed")));
    QCOMPARE(cancelled.count(), 0);
    manager.cancelRecording();
}

void TestRecordingStartup::encoderCapabilityControlsAudioPipeline_data()
{
    QTest::addColumn<bool>("requested");
    QTest::addColumn<bool>("acceptsAudio");
    QTest::addColumn<bool>("starts");
    QTest::newRow("audio-ready") << true << true << true;
    QTest::newRow("silent-fallback") << true << false << true;
    QTest::newRow("silent-request") << false << true << true;
    QTest::newRow("encoder-failure") << true << true << false;
}

void TestRecordingStartup::encoderCapabilityControlsAudioPipeline()
{
    QFETCH(bool, requested);
    QFETCH(bool, acceptsAudio);
    QFETCH(bool, starts);
    RecordingSettingsManager::instance().setAudioEnabled(requested);
    constexpr int kBothSourcesSetting = 2;
    RecordingSettingsManager::instance().setAudioSource(kBothSourcesSetting);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    encoderState->acceptsAudio = acceptsAudio;
    encoderState->starts = starts;
    auto audioState = std::make_shared<AudioCaptureTestState>();
    RecordingManager manager;
    prepare(manager);
    manager.m_createAudioEngine = [audioState] { return new FakeStartupAudio(audioState); };
    auto task = makeInitTask(encoderState, "unused-fake.mp4", requested);
    QCOMPARE(task->initializeEncoder(), starts);
    QCOMPARE(task->result().audioEnabled, starts && requested && acceptsAudio);
    task->result().success = starts;
    if (starts) {
        task->result().captureEngine = std::make_unique<FakeStartupCapture>();
        task->result().captureEngineStarted = true;
    }
    manager.m_controlBar = new SnapTray::QmlRecordingControlBar();
    manager.m_controlBar->ensureView();
    QVERIFY(manager.m_controlBar->m_rootItem);
    manager.m_controlBar->setAudioStatus(manager.audioStatus());
    manager.m_initTask = task;
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    if (starts && requested && !acceptsAudio)
        manager.addStartupAudioWarning("A microphone source was unavailable.");
    manager.onInitializationComplete(task, manager.m_initGeneration);
    if (!starts) {
        QCOMPARE(manager.state(), RecordingManager::State::Idle);
        QCOMPARE(errors.count(), 1);
        QCOMPARE(warnings.count(), 0);
        QCOMPARE(audioState->created, 0);
        QCOMPARE(encoderState->destroyed.load(), 1);
        return;
    }
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    const bool audioEnabled = requested && acceptsAudio;
    using AudioState = SnapTray::AudioSourceState;
    {
        // The tray reads this persistent status; it follows actual results.
        const auto expected = !requested ? AudioState::Off
            : audioEnabled ? AudioState::Active : AudioState::Unavailable;
        QCOMPARE(manager.audioStatus().microphone, expected);
        QCOMPARE(manager.audioStatus().systemAudio, expected);
    }
    QCOMPARE(manager.m_audioEnabled, audioEnabled);
    const auto audioKind = [&] {
        return manager.m_controlBar->m_rootItem->property("audio").toMap().value("kind").toString();
    };
    QCOMPARE(audioKind(), audioEnabled ? "active" : requested ? "failed" : "off");
    QCOMPARE(audioState->created, audioEnabled ? 1 : 0);
    QCOMPARE(warnings.count(), requested && !acceptsAudio ? 1 : 0);
    if (requested && !acceptsAudio) {
        const QString warning = warnings.first().first().toString();
        QVERIFY(warning.contains("microphone source"));
        QVERIFY(warning.contains("silent"));
        manager.applyEncoderAudioResult(false, task->result().audioWarning);
        manager.flushStartupAudioWarnings();
        QCOMPARE(warnings.count(), 1);
    }
    if (audioEnabled) {
        auto* audio = static_cast<FakeStartupAudio*>(manager.m_audioEngine.get());
        audio->sendPcm();
        QTRY_COMPARE(encoderState->audioWrites.load(), 1);
        audio->activeSourceChanged(IAudioCaptureEngine::AudioSource::SystemAudio);
        QCOMPARE(warnings.count(), 1);
        QCOMPARE(manager.audioStatus().microphone, AudioState::Unavailable);
        QCOMPARE(manager.audioStatus().systemAudio, AudioState::Active);
        QCOMPARE(manager.state(), RecordingManager::State::Recording);
        QVERIFY(manager.m_audioEnabled);
        QCOMPARE(audioKind(), "partial");
        audio->sendPcm();
        QTRY_COMPARE(encoderState->audioWrites.load(), 2);
        audio->activeSourceChanged(IAudioCaptureEngine::AudioSource::None);
        QCOMPARE(warnings.count(), 2);
        QCOMPARE(manager.audioStatus().microphone, AudioState::Unavailable);
        QCOMPARE(manager.audioStatus().systemAudio, AudioState::Unavailable);
        emit audio->deviceLost(IAudioCaptureEngine::AudioSource::Microphone);
        // The microphone was no longer recording: nothing new to report.
        QCOMPARE(warnings.count(), 2);
        QCOMPARE(manager.audioStatus().microphone, AudioState::DeviceMissing);
        QCOMPARE(manager.state(), RecordingManager::State::Recording);
        QVERIFY(!manager.m_audioEnabled);
        QCOMPARE(audioKind(), "failed");
        QCOMPARE(RecordingSettingsManager::instance().audioSource(), kBothSourcesSetting);
    } else {
        QVERIFY(!manager.m_audioEngine);
        QCOMPARE(encoderState->audioWrites.load(), 0);
    }
    QCOMPARE(RecordingSettingsManager::instance().audioEnabled(), requested);
    manager.cancelRecording();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_COMPARE(encoderState->destroyed.load(), 1);
    QCOMPARE(audioState->destroyed, audioState->created);
}

void TestRecordingStartup::denialBlocksCombinedRecording()
{
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(2);
    RecordingManager manager;
    prepare(manager);
    manager.m_checkMicrophonePermission = [] { return IAudioCaptureEngine::MicrophonePermission::Denied; };
    manager.m_initializeRecording = [] { QFAIL("Denied microphone must not fall back to system-only"); };
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    manager.prepareAudioPermission();
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(errors.size(), 1);
    QCOMPARE(settings.audioSource(), 2);
}

void TestRecordingStartup::missingInputBlocksStart()
{
    RecordingSettingsManager::instance().setAudioDevice("removed-microphone");
    RecordingManager manager;
    prepare(manager);
    auto state = std::make_shared<AudioCaptureTestState>();
    manager.m_createAudioEngine = [state] { return new FakeStartupAudio(state); };
    auto task = makeInitTask(std::make_shared<AudioEncoderTestState>(), "unused-input.mp4", true);
    QVERIFY(task->initializeEncoder());
    task->result().success = true;
    task->result().captureEngine = std::make_unique<FakeStartupCapture>();
    task->result().captureEngineStarted = true;
    manager.m_initTask = task;
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QSignalSpy started(&manager, &RecordingManager::recordingStarted);
    manager.onInitializationComplete(task, manager.m_initGeneration);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(errors.size(), 1);
    QCOMPARE(started.size(), 0);
    QVERIFY(!manager.m_audioEngine);
}

void TestRecordingStartup::stopBeforeQueuedAudioStart_data()
{
    QTest::addColumn<IAudioCaptureEngine::AudioSource>("source");
    QTest::addColumn<bool>("disconnect");
    using Source = IAudioCaptureEngine::AudioSource;
    QTest::newRow("both") << Source::Both << false;
    QTest::newRow("both-then-disconnect") << Source::Both << true;
    QTest::newRow("system-only") << Source::SystemAudio << false;
    QTest::newRow("mic-only") << Source::Microphone << false;
}

void TestRecordingStartup::stopBeforeQueuedAudioStart()
{
    QFETCH(IAudioCaptureEngine::AudioSource, source);
    QFETCH(bool, disconnect);
    using Source = IAudioCaptureEngine::AudioSource;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("queued.mp4");
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(2);
    settings.setAudioDevice("saved-device");
    auto state = std::make_shared<AudioCaptureTestState>();
    state->asynchronous = state->split = true;
    RecordingManager manager;
    prepare(manager);
    manager.m_session.videoPath = path;
    manager.m_createAudioEngine = [state] { return new FakeStartupAudio(state); };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    startWithFakeEngines(manager, std::make_shared<AudioEncoderTestState>(), path, true);
    if (QTest::currentTestFailed()) return;
    auto* engine = manager.m_audioEngine.get();
    std::thread([engine, source, disconnect] {
        if (source != Source::Both) emit engine->activeSourceChanged(source);
        emit engine->startCompleted(true);
        const QByteArray samples(480 * 4, '\1');
        emit engine->audioDataReady(samples, 0);
        emit engine->sourceAudioReady(samples, samples, 0);
        if (disconnect) emit engine->activeSourceChanged(Source::None);
    }).join();
    QVERIFY(manager.m_audioStartPending);
    manager.stopRecording();
    manager.closeAudioTracks();
    QCOMPARE(SnapTray::AudioTracks::exist(path), source == Source::Both);
    QCoreApplication::sendPostedEvents(&manager, QEvent::MetaCall);
    int notices = 0;
    for (const auto& event : warnings)
        if (event.first().toString().contains("Recording from the default microphone")) ++notices;
    QCOMPARE(notices, 0);
    manager.cancelRecording();
}

void TestRecordingStartup::interruptedAudioStartup_data()
{
    QTest::addColumn<bool>("mic");
    QTest::addColumn<bool>("failed");
    QTest::addColumn<bool>("completed");
    QTest::newRow("stop-with-mic") << true << false << false;
    QTest::newRow("stop-before-mic") << false << false << false;
    QTest::newRow("failed") << false << true << false;
    QTest::newRow("completed") << true << false << true;
    QTest::newRow("failed-after-pcm") << true << true << false;
}

void TestRecordingStartup::interruptedAudioStartup()
{
    QFETCH(bool, mic);
    QFETCH(bool, failed);
    QFETCH(bool, completed);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("SnapTray_Recording_interrupted.mp4");
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(2);
    settings.setAudioDevice("saved-device");
    auto state = std::make_shared<AudioCaptureTestState>();
    state->asynchronous = state->split = true;
    RecordingManager manager;
    prepare(manager);
    beginSession(manager, path, QSize(16, 16), true);
    manager.m_createAudioEngine = [state] { return new FakeStartupAudio(state); };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    startWithFakeEngines(manager, std::make_shared<AudioEncoderTestState>(), path, true);
    if (QTest::currentTestFailed()) return;
    auto* engine = manager.m_audioEngine.get();
    const QByteArray samples(480 * 4, '\1');
    if (mic) {
        emit engine->microphoneStarted();
        emit engine->audioDataReady(samples, 0);
    }
    emit engine->sourceAudioReady(samples, samples, 0);
    if (failed || completed) emit engine->startCompleted(completed);
    if (failed) {
        QVERIFY(!warnings.isEmpty());
        const auto message = warnings.last().first().toString();
        QCOMPARE(message.contains("will be silent"), !mic);
        QCOMPARE(message.contains("from this point"), mic);
        const auto info = SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(path));
        QVERIFY(info);
        QCOMPARE(info->audioCaptureFailed, !mic);
        QCOMPARE(info->audioCaptureInterrupted, mic);
    }
    manager.stopRecording();
    int notices = 0;
    for (const auto& event : warnings)
        if (event.first().toString().contains("Recording from the default microphone")) ++notices;
    QCOMPARE(notices, 0);
    manager.closeAudioTracks();
    QCOMPARE(SnapTray::AudioTracks::exist(path), completed);
    manager.cancelRecording();
}

void TestRecordingStartup::captureLossRecovery_data()
{
    QTest::addColumn<bool>("failStart");
    QTest::addColumn<bool>("pcm");
    QTest::addColumn<bool>("disconnect");
    QTest::addColumn<bool>("queuedDuringStart");
    QTest::newRow("sync-failure") << true << false << false << false;
    QTest::newRow("sync-failure-padding-only") << true << false << false << true;
    QTest::newRow("sync-failure-after-pcm") << true << true << false << true;
    QTest::newRow("last-source-lost") << false << true << true << false;
    QTest::newRow("single-source-loss") << false << true << false << false;
}

void TestRecordingStartup::captureLossRecovery()
{
    QFETCH(bool, failStart);
    QFETCH(bool, pcm);
    QFETCH(bool, disconnect);
    QFETCH(bool, queuedDuringStart);
    using Source = IAudioCaptureEngine::AudioSource;
    namespace Session = SnapTray::RecordingSession;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("SnapTray_Recording_loss.mp4");
    RecordingSettingsManager::instance().setAudioSource(2);
    auto state = std::make_shared<AudioCaptureTestState>();
    state->failStart = failStart;
    state->deliverBeforeFailure = queuedDuringStart;
    state->sourcePcm = pcm;
    RecordingManager manager;
    prepare(manager);
    beginSession(manager, path, QSize(16, 16), true);
    manager.m_createAudioEngine = [state] { return new FakeStartupAudio(state); };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    startWithFakeEngines(manager, std::make_shared<AudioEncoderTestState>(), path, true);
    if (QTest::currentTestFailed()) return;
    const auto manifest = Session::manifestPathFor(path);
    if (queuedDuringStart) QVERIFY(manager.m_health->snapshot(0).audioQueued > 0);
    if (!failStart) {
        auto* engine = manager.m_audioEngine.get();
        QVERIFY(engine);
        emit engine->audioDataReady(QByteArray(480 * 4, '\1'), 0);
        emit engine->activeSourceChanged(Source::Microphone);
        manager.pauseRecording();
        const auto paused = Session::read(manifest);
        QVERIFY(paused && !paused->audioCaptureInterrupted && !paused->audioCaptureFailed);
        manager.resumeRecording();
        if (disconnect) emit engine->activeSourceChanged(Source::None);
    }
    const bool interrupted = disconnect || (failStart && pcm);
    const auto info = Session::read(manifest);
    QVERIFY(info);
    QCOMPARE(info->audioCaptureInterrupted, interrupted);
    QCOMPARE(info->audioCaptureFailed, !pcm);
    if (failStart || disconnect) {
        QVERIFY(!warnings.isEmpty());
        const auto message = warnings.last().first().toString();
        QCOMPARE(message.contains("from this point"), interrupted);
        QCOMPARE(message.contains("will be silent"), !pcm);
    }
    manager.stopRecording();
    manager.endSession(false);
    // Simulate a playable file with an AAC track even on total startup failure.
    QFile video(path);
    QVERIFY(video.open(QIODevice::WriteOnly));
    video.write("video");
    video.close();
    const auto found = Session::scan(dir.path(), [](const QString&) {
        return Session::ProbeResult{true, 1000, true};
    }, {});
    QCOMPARE(found.size(), 1);
    const auto status = SnapTray::RecordingRecoveryViewModel::statusText(found.first());
    QCOMPARE(status.contains("audio recording stopped early"), interrupted);
    QCOMPARE(status.contains("audio is missing"), !pcm);
    manager.cancelRecording();
}

void TestRecordingStartup::initialAudioFallback_data()
{
    using Source = IAudioCaptureEngine::AudioSource;
    QTest::addColumn<Source>("initial");
    QTest::newRow("microphone-only") << Source::Microphone;
    QTest::newRow("system-only") << Source::SystemAudio;
    QTest::newRow("both-then-loss") << Source::Both;
}

void TestRecordingStartup::initialAudioFallback()
{
    using Source = IAudioCaptureEngine::AudioSource;
    QFETCH(Source, initial);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(QStringLiteral("fallback.mp4"));
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(2);
    settings.setAudioDevice("saved-device");
    auto state = std::make_shared<AudioCaptureTestState>();
    state->initial = initial;
    state->split = true;
    RecordingManager manager;
    prepare(manager);
    manager.m_session.videoPath = path;
    manager.m_createAudioEngine = [state] { return new FakeStartupAudio(state); };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    startWithFakeEngines(manager, std::make_shared<AudioEncoderTestState>(), path, true);
    if (QTest::currentTestFailed()) return;
    QStringList messages;
    for (const auto& event : warnings) messages.append(event.first().toString());
    const auto warning = messages.join(' ');
    QVERIFY(!warning.contains("Recording from the default microphone"));
    QCOMPARE(warning.contains("Recording system audio only"), initial == Source::SystemAudio);
    const QByteArray samples(480 * 4, '\1');
    auto* engine = manager.m_audioEngine.get();
    emit engine->sourceAudioReady(samples, samples, 0);
    if (initial == Source::Both) emit engine->activeSourceChanged(Source::Microphone);
    manager.closeAudioTracks();
    QCOMPARE(SnapTray::AudioTracks::exist(path), initial == Source::Both);
    manager.cancelRecording();
}

void TestRecordingStartup::lostSystemAudioDeviceKeepsTheMicrophone_data()
{
    QTest::addColumn<bool>("cancel");
    QTest::newRow("stop-and-drain") << false;
    QTest::newRow("discard") << true;
}

void TestRecordingStartup::lostSystemAudioDeviceKeepsTheMicrophone()
{
    // Both sources; the playback endpoint fails (Windows reports deviceLost
    // for it too). The microphone is still recording and must not read as missing.
    RecordingSettingsManager::instance().setAudioEnabled(true);
    constexpr int kBothSourcesSetting = 2;
    RecordingSettingsManager::instance().setAudioSource(kBothSourcesSetting);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    auto audioState = std::make_shared<AudioCaptureTestState>();
    RecordingManager manager;
    prepare(manager);
    manager.m_createAudioEngine = [audioState] { return new FakeStartupAudio(audioState); };
    startWithFakeEngines(manager, encoderState, "unused-device-lost.mp4", true);
    if (QTest::currentTestFailed()) return;
    using AudioState = SnapTray::AudioSourceState;
    QCOMPARE(manager.audioStatus().microphone, AudioState::Active);
    auto* audio = static_cast<FakeStartupAudio*>(manager.m_audioEngine.get());
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    emit audio->deviceLost(IAudioCaptureEngine::AudioSource::SystemAudio);
    audio->activeSourceChanged(IAudioCaptureEngine::AudioSource::Microphone);
    QCOMPARE(manager.audioStatus().microphone, AudioState::Active);
    // PR #173 review: no "microphone was disconnected" for a system-audio loss.
    for (const auto& args : warnings) {
        QVERIFY2(!args.first().toString().contains(QStringLiteral("microphone was disconnected")),
                 qPrintable(args.first().toString()));
    }
    QCOMPARE(manager.audioStatus().systemAudio, AudioState::DeviceMissing);
    QFETCH(bool, cancel);
    warnings.clear();
    audio->warnOnStop = true;
    if (cancel) manager.cancelRecording();
    else manager.stopRecording();
    QCoreApplication::sendPostedEvents(&manager, QEvent::MetaCall);
    QCOMPARE(warnings.count(), cancel ? 0 : 1);
    if (!cancel) {
        QVERIFY(warnings.first().first().toString().contains("missing audio"));
        manager.cancelRecording();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_COMPARE(encoderState->destroyed.load(), 1);
}

void TestRecordingStartup::captureSkipsPollingWithoutEncodingWorker()
{
    RecordingManager manager;
    manager.m_targetScreen = QGuiApplication::primaryScreen();
    QVERIFY(manager.m_targetScreen);
    auto* capture = new FakeStartupCapture;
    manager.m_captureEngine.reset(capture);
    QVERIFY(!manager.m_encodingWorker);
    manager.setState(RecordingManager::State::Recording);

    manager.captureFrame();

    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    QCOMPARE(capture->framesRequested, 0);
    manager.setState(RecordingManager::State::Idle);
}

void TestRecordingStartup::bufferedAnimationCountsTowardTheDiskGuard()
{
    // PR #171 review: with preview off, a GIF/WebP recording has no file
    // until it ends; its buffered size must still count.
    RecordingManager manager;
    startFakeRecordingForDisk(manager);
    constexpr qint64 kMiB = 1024 * 1024;
    const quint64 generation = manager.m_startGeneration;
    QSignalSpy interrupted(&manager, &RecordingManager::recordingWarning);
    // 400 MiB free, no file on disk, 500 MiB of animation in memory.
    manager.onDiskSample(generation, 400 * kMiB, 0, 1000, 500 * kMiB);
    QCOMPARE(manager.state(), RecordingManager::State::Encoding); // stopped safely, kept
    QVERIFY(interrupted.count() >= 1);
    manager.cancelRecording();
}

void TestRecordingStartup::encoderWrittenBytesFeedTheDiskGuard()
{
    // PR #171 review: the Linux encoder writes a temporary file until it
    // finishes, so the destination's size read 0 all recording long and the
    // guard reserved nothing for it. The encoder's own count is used.
    constexpr qint64 kMiB = 1024 * 1024;
    auto written = std::make_shared<std::atomic<qint64>>(10240 * kMiB);
    RecordingManager manager;
    manager.m_freeBytesForPath = [](const QString&) { return 150 * kMiB; };
    startFakeRecordingForDisk(manager, written);
    // 150 MiB free: enough for an empty file, not for finishing 10 GiB.
    manager.checkDiskSpace();
    // Deliver only the probe's result; a full event loop would also run the
    // stopped recording's save, which opens a dialog without a real file.
    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QCoreApplication::sendPostedEvents(QCoreApplication::instance(), QEvent::MetaCall);
    QCOMPARE(manager.state(), RecordingManager::State::Encoding); // stopped safely, kept
    manager.cancelRecording();
}

void TestRecordingStartup::startFakeRecordingForDisk(RecordingManager& manager, IVideoEncoder::ByteCounter written)
{
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingSettingsManager::instance().setShowPreview(false);
    prepare(manager);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    encoderState->written = written;
    manager.m_recordingFilePath = QStringLiteral("unused-buffered-disk-test.mp4");
    startWithFakeEngines(manager, encoderState, "unused-buffered-disk-test.mp4");
}

void TestRecordingStartup::recoveredRecordingKeepsItsQuality()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_q.mp4"));
    QVERIFY(writeFile(video));
    SnapTray::RecordingSessionInfo info;
    info.videoPath = video;
    info.frameSize = QSize(640, 480);
    info.intermediate = false; // recorded at the selected quality
    QVERIFY(SnapTray::RecordingSession::write(info));
    RecordingManager manager;
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    manager.m_recordingRegion = QRect(0, 0, 1440, 900);
    manager.m_targetScreen = QGuiApplication::primaryScreen();
    QVERIFY(manager.openRecoveredRecording(video));
    QVERIFY(manager.m_recordingRegion.isEmpty());
    QVERIFY(!manager.m_targetScreen);
    QCOMPARE(preview.first().at(2).toBool(), false);

    QTemporaryDir out;
    QVERIFY(out.isValid());
    auto& files = FileSettingsManager::instance();
    const auto oldTemplate = files.loadFilenameTemplate();
    const auto oldPath = files.loadRecordingPath();
    const bool oldAutoSave = files.loadAutoSaveRecordings();
    const auto restore = qScopeGuard([&] {
        files.saveFilenameTemplate(oldTemplate);
        files.saveRecordingPath(oldPath);
        files.saveAutoSaveRecordings(oldAutoSave);
    });
    files.saveRecordingPath(out.path());
    files.saveAutoSaveRecordings(true);
    files.saveFilenameTemplate("{w}x{h}_{monitor}.{ext}");
    QString savedPath;
    QCOMPARE(manager.triggerSaveDialog(video, {}, &savedPath), RecordingManager::SaveOutcome::Saved);
    QCOMPARE(QFileInfo(savedPath).fileName(), QStringLiteral("640x480_unknown.mp4"));
    manager.onPreviewClosed(true);
}

void TestRecordingStartup::saveDialogSessionSurvivesANewRecording()
{
    // PR #172 review: with preview off, a recording started while the first
    // one's save dialog is open lost its manifest when that dialog returned.
    QTemporaryDir dir;
    const QString first = dir.filePath(QStringLiteral("SnapTray_Recording_first.mp4"));
    const QString second = dir.filePath(QStringLiteral("SnapTray_Recording_second.mp4"));
    QVERIFY(writeFile(first));
    RecordingManager manager;
    manager.m_startSettings.showPreview = false;
    beginSession(manager, first, QSize(16, 16), false);
    manager.m_state = RecordingManager::State::Encoding;
    // Finished: the save dialog is queued (not run here) and owns this session now.
    manager.onEncodingFinished(true, first);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QVERIFY(manager.m_session.videoPath.isEmpty());
    QVERIFY(SnapTray::RecordingSession::hasSession(first));
    QVERIFY(RecordingManager::isSessionActive(first)); // still locked by its dialog
    // A second recording starts meanwhile: both sessions stay.
    beginSession(manager, second, QSize(16, 16), false);
    QVERIFY(SnapTray::RecordingSession::hasSession(first));
    QVERIFY(SnapTray::RecordingSession::hasSession(second));
    QCOMPARE(manager.m_session.videoPath, second);
    manager.endSession(true);
}

#ifdef Q_OS_WIN
void TestRecordingStartup::liveWindowsStartupUnderLoad()
{
    if (!qEnvironmentVariableIsSet("SNAPTRAY_TEST_WINDOWS_RECORDING_LOAD"))
        QSKIP("Opt-in Release test: records the primary display and saturates the CPU for ten seconds");
    QTemporaryDir output;
    QVERIFY(output.isValid());
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(false);
    settings.setFrameRate(30);
    settings.setWindowsGraphicsCapture(true);
    settings.setNativeFrameEncoding(true);
    settings.setAudioDevice({});
    settings.setAudioSource(2); // Microphone and system audio, as in the hardware acceptance run.
    FileSettingsManager::instance().saveAutoSaveRecordings(true);
    FileSettingsManager::instance().saveRecordingPath(output.path());

    QWidget target;
    target.setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    target.setScreen(QGuiApplication::primaryScreen());
    target.showFullScreen();
    QVERIFY(QTest::qWaitForWindowExposed(&target));

    RecordingManager manager;
    manager.prewarmRecordingControls();
    QTest::qWait(2500);
    QVERIFY(manager.m_standbyControlBar && manager.m_standbyControlBar->isReady());

    using Clock = std::chrono::steady_clock;
    const auto loadEnd = Clock::now() + std::chrono::seconds(10);
    std::thread load([loadEnd] {
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i) {
            workers.emplace_back([loadEnd] {
                volatile unsigned value = 1;
                while (Clock::now() < loadEnd) {
                    for (int j = 0; j < 2000; ++j) value = value * 1664525u + 1013904223u;
                }
            });
        }
        for (auto& worker : workers) worker.join();
    });
    const auto joinLoad = qScopeGuard([&] { load.join(); });

    QEventLoop loop;
    QTimer heartbeat, timeout;
    heartbeat.setTimerType(Qt::PreciseTimer);
    heartbeat.setInterval(5);
    QElapsedTimer interval;
    constexpr auto guiBudget = std::chrono::milliseconds(50);
    qint64 maxGapNs = 0;
    bool measuring = false, started = false, saved = false;
    QString failure;

    // Windows can leave a precise Qt timer late while its GUI thread is
    // asleep in MsgWaitForMultipleObjectsEx. Also time a real queued call
    // from another thread. Keep at most one in flight to avoid a backlog.
    std::atomic<bool> probeActive{false}, finishProbe{false}, pending{false};
    Clock::duration maxDispatch{}, maxSubmissionGap{};
    unsigned delivered = 0;
    QObject probeTarget;
    std::thread probe([&] {
        auto previous = Clock::now();
        while (!finishProbe.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            const auto now = Clock::now();
            if (probeActive.load()) {
                maxSubmissionGap = std::max(maxSubmissionGap, now - previous);
                if (!pending.exchange(true)) {
                    QMetaObject::invokeMethod(&probeTarget, [&, now] {
                        maxDispatch = std::max(maxDispatch, Clock::now() - now);
                        ++delivered;
                        pending = false;
                    }, Qt::QueuedConnection);
                }
            }
            previous = now;
        }
    });
    connect(&heartbeat, &QTimer::timeout, &loop, [&] {
        if (!measuring) return;
        maxGapNs = qMax(maxGapNs, interval.nsecsElapsed());
        interval.restart();
        // Include the first event-loop turn after recordingStarted returns.
        if (started) {
            measuring = false;
            probeActive = false;
        }
    });
    connect(&manager, &RecordingManager::recordingStarted, &loop, [&] {
        started = true;
        QTimer::singleShot(1000, &manager, &RecordingManager::stopRecording);
    });
    connect(&manager, &RecordingManager::quickRecordingSaved, &loop, [&](const QString& path) {
        saved = QFileInfo(path).size() > 0;
        loop.quit();
    });
    connect(&manager, &RecordingManager::recordingError, &loop, [&](const QString& error) {
        failure = error;
        loop.quit();
    });
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.setSingleShot(true);
    timeout.start(60000);
    heartbeat.start();
    QTimer::singleShot(1200, &loop, [&] {
        interval.start();
        measuring = true;
        probeActive = true;
        manager.startScreenRecording(target.screen());
    });
    loop.exec();
    finishProbe = true;
    probe.join();
    QVERIFY2(failure.isEmpty(), qPrintable(failure));
    QVERIFY(started && saved && !measuring);
    QVERIFY(delivered > 0);
    using Milliseconds = std::chrono::duration<double, std::milli>;
    qInfo() << "Windows startup maxima (ms): heartbeat" << maxGapNs / 1e6
            << "posted event" << Milliseconds(maxDispatch).count()
            << "probe thread interval" << Milliseconds(maxSubmissionGap).count();
    QVERIFY2(maxSubmissionGap < guiBudget, "Probe thread missed the sampling budget under load");
    QVERIFY2(maxDispatch < guiBudget, "GUI did not service a queued event within 50 ms");
    QVERIFY2(std::chrono::nanoseconds(maxGapNs) < guiBudget, "GUI heartbeat interval reached 50 ms");
}
#endif

void TestRecordingStartup::init()
{
    auto& settings = RecordingSettingsManager::instance();
    settings.setOutputFormat(0);
    settings.setShowPreview(true);
    settings.setQuality(83);
    settings.setAudioEnabled(true);
    settings.setAudioSource(0);
    settings.setAudioDevice("saved-device");
    settings.setCountdownEnabled(false);
    settings.setCountdownSeconds(3);
}

void TestRecordingStartup::prepare(RecordingManager& manager)
{
    // These tests exercise the full audio/preview flow with injected engines.
    manager.m_requiresDirectMp4Recording = [] { return false; };
    manager.m_targetScreen = QGuiApplication::primaryScreen();
    QVERIFY(manager.m_targetScreen);
    manager.m_recordingRegion = manager.m_targetScreen->geometry();
    manager.initializeStartState();
}

QSharedPointer<RecordingInitTask> TestRecordingStartup::makeInitTask(
    std::shared_ptr<AudioEncoderTestState> encoderState, const QString& outputPath, bool audioEnabled)
{
    RecordingInitTask::Config config;
    config.region = QRect(0, 0, 16, 16);
    config.screenInfo.geometry = config.region;
    config.frameSize = QSize(16, 16);
    config.audioEnabled = audioEnabled;
    config.outputPath = outputPath;
    auto task = QSharedPointer<RecordingInitTask>::create(config);
    task->m_createEncoder = [encoderState](const auto& options, QObject* parent) {
        return EncoderFactoryTestAccess::create(options, parent, encoderState);
    };
    return task;
}

void TestRecordingStartup::startWithFakeEngines(RecordingManager& manager,
                                                std::shared_ptr<AudioEncoderTestState> encoderState,
                                                const QString& outputPath, bool audioEnabled)
{
    auto task = makeInitTask(encoderState, outputPath, audioEnabled);
    QVERIFY(task->initializeEncoder());
    task->result().success = true;
    task->result().captureEngine = std::make_unique<FakeStartupCapture>();
    task->result().captureEngineStarted = true;
    manager.m_initTask = task;
    manager.onInitializationComplete(task, manager.m_initGeneration);
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
}

void TestRecordingStartup::basicBackendIgnoresUnsupportedPreferences()
{
    auto& settings = RecordingSettingsManager::instance();
    settings.setOutputFormat(2);
    settings.setShowPreview(true);
    settings.setAudioEnabled(true);
    RecordingManager manager;
    manager.m_requiresDirectMp4Recording = [] { return true; };
    manager.initializeStartState();
    QCOMPARE(manager.m_startSettings.outputFormat, 0);
    QVERIFY(!manager.m_startSettings.showPreview);
    QVERIFY(!manager.m_audioEnabled);
    QVERIFY(manager.generateOutputPath().endsWith(".mp4"));
    QCOMPARE(settings.outputFormat(), 2);
    QVERIFY(settings.showPreview());
    QVERIFY(settings.audioEnabled());
}

void TestRecordingStartup::waitingKeepsEventLoopResponsiveAndSettingsSnapshot()
{
    RecordingManager manager;
    std::function<void(bool)> reply;
    int initialized = 0;
    manager.m_checkMicrophonePermission = [] { return IAudioCaptureEngine::MicrophonePermission::NotDetermined; };
    manager.m_requestMicrophonePermission = [&](auto callback) { reply = std::move(callback); };
    manager.m_initializeRecording = [&] { ++initialized; };
    manager.m_elapsedTimer.start(); // A previous recording's clock must be discarded.
    prepare(manager);
    manager.prepareAudioPermission();
    QVERIFY(reply);
    int heartbeat = 0;
    QTimer timer;
    connect(&timer, &QTimer::timeout, [&] { ++heartbeat; });
    timer.start(1);
    QTRY_VERIFY(heartbeat >= 3);
    QCOMPARE(manager.state(), RecordingManager::State::Preparing);
    QCOMPARE(initialized, 0);
    QVERIFY(!manager.m_elapsedTimer.isValid());
    QVERIFY(!manager.m_initTask);
    QVERIFY(!manager.m_countdownOverlay);
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(1);
    settings.setAudioEnabled(false);
    settings.setQuality(10);
    settings.setShowPreview(false);
    reply(true);
    QTRY_COMPARE(initialized, 1);
    QCOMPARE(manager.m_audioSource, 0);
    QVERIFY(manager.m_audioEnabled);
    QCOMPARE(manager.m_startSettings.quality, 83);
    QVERIFY(manager.m_startSettings.showPreview);
    QCOMPARE(manager.m_audioDevice, QString("saved-device"));
}

void TestRecordingStartup::permissionPolicy_data()
{
    QTest::addColumn<int>("permission");
    QTest::addColumn<int>("source");
    QTest::addColumn<bool>("requested");
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("preview");
    for (int permission = 0; permission <= 3; ++permission)
        for (int source = 0; source <= 2; ++source)
            QTest::newRow(qPrintable(QString("permission-%1-source-%2").arg(permission).arg(source)))
                << permission << source << true << 0 << true;
    QTest::newRow("disabled") << 1 << 0 << false << 0 << true;
    QTest::newRow("gif-direct") << 1 << 0 << true << 1 << false;
    QTest::newRow("webp-direct") << 1 << 0 << true << 2 << false;
    QTest::newRow("gif-preview-mp4") << 1 << 0 << true << 1 << true;
}

void TestRecordingStartup::permissionPolicy()
{
    QFETCH(int, permission);
    QFETCH(int, source);
    QFETCH(bool, requested);
    QFETCH(int, format);
    QFETCH(bool, preview);
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioEnabled(requested);
    settings.setAudioSource(source);
    settings.setOutputFormat(format);
    settings.setShowPreview(preview);
    RecordingManager manager;
    int checks = 0, prompts = 0, initialized = 0;
    manager.m_checkMicrophonePermission = [&] {
        ++checks;
        return static_cast<IAudioCaptureEngine::MicrophonePermission>(permission);
    };
    manager.m_requestMicrophonePermission = [&](auto callback) { ++prompts; callback(false); };
    manager.m_initializeRecording = [&] { ++initialized; };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    prepare(manager);
    manager.prepareAudioPermission();

    const bool audioSupported = requested && (preview || format == 0);
    const bool microphone = audioSupported && source != 1;
    const bool denied = microphone && permission != int(IAudioCaptureEngine::MicrophonePermission::Authorized);
    QCOMPARE(checks, microphone ? 1 : 0);
    QCOMPARE(prompts, microphone && permission == int(IAudioCaptureEngine::MicrophonePermission::NotDetermined) ? 1 : 0);
    if (denied) {
        QTRY_COMPARE(manager.state(), RecordingManager::State::Idle);
        QCOMPARE(initialized, 0);
        QCOMPARE(settings.audioSource(), source);
        QCOMPARE(settings.audioEnabled(), requested);
        return;
    }
    QTRY_COMPARE(initialized, 1);
    QCOMPARE(manager.m_audioEnabled, audioSupported);
    QCOMPARE(manager.m_audioSource, source);
    manager.flushStartupAudioWarnings();
    manager.flushStartupAudioWarnings();
    QCOMPARE(warnings.count(), 0);
    QCOMPARE(settings.audioSource(), source);
    QCOMPARE(settings.audioEnabled(), requested);
    using AudioState = SnapTray::AudioSourceState;
    const auto requestedState = !requested ? AudioState::Off
        : audioSupported ? AudioState::Starting : AudioState::UnsupportedFormat;
    const auto expectedMic = source == 1 ? AudioState::Off
        : requestedState;
    const auto expectedSystem = source == 0 ? AudioState::Off : requestedState;
    QCOMPARE(manager.audioStatus().microphone, expectedMic);
    QCOMPARE(manager.audioStatus().systemAudio, expectedSystem);
    manager.cancelRecording();
    QCOMPARE(manager.audioStatus(), SnapTray::RecordingAudioStatus{});
}

void TestRecordingStartup::staleAndDuplicateRepliesCannotStart()
{
    RecordingManager manager;
    QList<std::function<void(bool)>> replies;
    int initialized = 0;
    manager.m_checkMicrophonePermission = [] { return IAudioCaptureEngine::MicrophonePermission::NotDetermined; };
    manager.m_requestMicrophonePermission = [&](auto callback) { replies.append(std::move(callback)); };
    manager.m_initializeRecording = [&] { ++initialized; };
    prepare(manager);
    manager.prepareAudioPermission();
    manager.stopRecording(); // Escape/stop while preparing cancels this request.
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    replies[0](true);
    QCoreApplication::processEvents();
    QCOMPARE(initialized, 0);
    prepare(manager);
    manager.prepareAudioPermission();
    replies[0](false);
    replies[1](true);
    replies[1](false);
    QTRY_COMPARE(initialized, 1);
    QVERIFY(manager.m_audioEnabled);
    QVERIFY(manager.m_startupAudioWarnings.isEmpty());
}

void TestRecordingStartup::missingScreenAndDestructionRejectReplies()
{
    std::function<void(bool)> reply;
    int initialized = 0;
    auto manager = std::make_unique<RecordingManager>();
    manager->m_checkMicrophonePermission = [] { return IAudioCaptureEngine::MicrophonePermission::NotDetermined; };
    manager->m_requestMicrophonePermission = [&](auto callback) { reply = std::move(callback); };
    manager->m_initializeRecording = [&] { ++initialized; };
    prepare(*manager);
    manager->prepareAudioPermission();
    manager->m_targetScreen.clear();
    QSignalSpy errors(manager.get(), &RecordingManager::recordingError);
    reply(true);
    QTRY_COMPARE(errors.count(), 1);
    QCOMPARE(initialized, 0);
    QCOMPARE(manager->state(), RecordingManager::State::Idle);
    prepare(*manager);
    manager->prepareAudioPermission();
    manager.reset();
    reply(true);
    QCoreApplication::processEvents();
    QCOMPARE(initialized, 0);
}

void TestRecordingStartup::permissionWaitIsOutsideTimelineAndOldTimerIsIgnored()
{
    RecordingManager manager;
    std::function<void(bool)> reply;
    manager.m_checkMicrophonePermission = [] { return IAudioCaptureEngine::MicrophonePermission::NotDetermined; };
    manager.m_requestMicrophonePermission = [&](auto callback) { reply = std::move(callback); };
    manager.m_initializeRecording = [&] {
        manager.m_audioEngine.reset(new FakeStartupAudio(std::make_shared<AudioCaptureTestState>()));
        manager.startRecordingAfterCountdown();
    };
    prepare(manager);
    manager.prepareAudioPermission();
    QTest::qWait(50);
    QVERIFY(!manager.m_elapsedTimer.isValid());
    reply(true);
    QTRY_COMPARE(manager.state(), RecordingManager::State::Recording);
    QVERIFY(manager.m_elapsedTimer.isValid());
    manager.cancelRecording();
    prepare(manager);
    manager.setState(RecordingManager::State::Recording);
    QTest::qWait(150); // The previous session's delayed capture startup must do nothing.
    QVERIFY(!manager.m_captureTimer);
    QVERIFY(!manager.m_durationTimer);
}

void TestRecordingStartup::captureExclusionWarning_data()
{
    QTest::addColumn<bool>("legacy");
    QTest::newRow("modern") << false;
    QTest::newRow("legacy") << true;
}

void TestRecordingStartup::captureExclusionWarning()
{
    QFETCH(bool, legacy);
    RecordingManager manager;
    manager.m_captureControlsMayBeVisible = [legacy] { return legacy; };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    prepare(manager);
    manager.warnAboutVisibleCaptureControls();
    manager.warnAboutVisibleCaptureControls();
    QCOMPARE(warnings.count(), legacy ? 1 : 0);
    QVERIFY(!manager.m_elapsedTimer.isValid());
    manager.cancelRecording();
    prepare(manager);
    manager.warnAboutVisibleCaptureControls();
    QCOMPARE(warnings.count(), legacy ? 2 : 0);
    manager.cancelRecording();
}

void TestRecordingStartup::controlBarOffersPauseResumeAndStop_data()
{
    QTest::addColumn<bool>("deferred");
    QTest::newRow("immediate") << false;
#ifdef Q_OS_WIN
    QTest::newRow("standby") << true;
#endif
}

void TestRecordingStartup::controlBarBoundsAndDrag()
{
    using Bar = SnapTray::QmlRecordingControlBar;
    Bar cancelled(nullptr, Bar::LoadMode::Deferred);
    QSignalSpy stale(&cancelled, &Bar::loadFinished);
    cancelled.loadAsync();
    cancelled.close();

    Bar bar;
    bar.show();
    QVERIFY(QTest::qWaitForWindowExposed(bar.m_view));
    const auto bounds = bar.m_view->screen()->availableGeometry();
    const auto nativeId = bar.winId();
    for (const auto point : {bounds.topLeft(), bounds.topRight(), bounds.bottomLeft(), bounds.bottomRight()}) {
        QRect region(QPoint(), QSize(120, 80));
        region.moveCenter(point);
        bar.positionNear(region.intersected(bounds));
        QTRY_VERIFY(bounds.contains(bar.m_view->geometry()));
    }
    QSignalSpy stop(&bar, &Bar::stopRequested);
    auto* button = bar.m_rootItem->findChild<QQuickItem*>("stopButton");
    QVERIFY(button);
    const auto center = button->mapToScene(button->boundingRect().center()).toPoint();
    bar.setPreparing(true);
    QTest::mouseClick(bar.m_view, Qt::LeftButton, Qt::NoModifier, center);
    QCOMPARE(stop.count(), 0);
    bar.setPreparing(false);
    QTest::mousePress(bar.m_view, Qt::LeftButton, Qt::NoModifier, center);
    QVERIFY(!bar.m_isDragging);
    QTest::mouseRelease(bar.m_view, Qt::LeftButton, Qt::NoModifier, center);
    QCOMPARE(stop.count(), 1);
    QTest::mousePress(bar.m_view, Qt::LeftButton, Qt::NoModifier, QPoint(12, 22));
    QVERIFY(bar.m_isDragging);
    QTest::mouseRelease(bar.m_view, Qt::LeftButton, Qt::NoModifier, QPoint(12, 22));
    QVERIFY(!bar.m_isDragging);
    QCOMPARE(bar.winId(), nativeId);
    QCOMPARE(stale.size(), 0);
    QVERIFY(!cancelled.isReady());
}

void TestRecordingStartup::controlBarAudioMatrix()
{
    using Bar = SnapTray::QmlRecordingControlBar;
    using State = SnapTray::AudioSourceState;
    Bar bar(nullptr, Bar::LoadMode::Deferred);
    bar.updateRegionSize(1440, 900);
    bar.updateFps(30);
    bar.setAudioStatus({State::Active, State::Starting});
    bar.updateDuration(3599000);
    QSignalSpy ready(&bar, &Bar::loadFinished);
    bar.loadAsync();
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(bar.isReady());
    auto* root = bar.m_rootItem;
    const auto summary = [root] { return root->property("audio").toMap(); };
    QCOMPARE(summary().value("kind").toString(), "starting");
    QCOMPARE(root->property("duration").toString(), "00:59:59");
    QVERIFY(!root->property("regionSize").toString().isEmpty());
    bar.show();
    bar.positionNear(QGuiApplication::primaryScreen()->geometry());
    QVERIFY(QTest::qWaitForWindowExposed(bar.m_view));
    const auto bounds = bar.m_view->screen()->availableGeometry();
    QVERIFY(bounds.contains(bar.m_view->geometry()));
    QList<QQuickItem*> items;
    for (auto name : {"durationLabel", "recordingFirstDivider", "recordingLastDivider",
                      "pauseResumeButton", "stopButton"}) {
        auto* item = root->findChild<QQuickItem*>(name);
        QVERIFY(item);
        items << item;
    }
    const auto positions = [&] {
        QList<qreal> result;
        for (auto* item : items)
            result << item->mapToGlobal(item->boundingRect().center()).x();
        return result;
    };
    for (int width : {734, 560, 422, 320}) {
        root->setProperty("preferredWidth", width);
        QTRY_COMPARE(bar.m_view->width(), width);
        QCOMPARE(bar.m_view->height(), 44);
        const auto baseline = positions();
        QCOMPARE(baseline.last() - baseline.at(3), 40);
        bar.updateDuration(3600000);
        bar.setPaused(true);
        QCOMPARE(root->property("duration").toString(), "01:00:00");
        QCOMPARE(positions(), baseline);
        bar.setPaused(false);
        for (int m = 0; m <= int(State::UnsupportedFormat); ++m) {
            for (int s = 0; s <= int(State::UnsupportedFormat); ++s) {
                const SnapTray::RecordingAudioStatus status{State(m), State(s)};
                bar.setAudioStatus(status);
                const auto kind = summary().value("kind").toString();
                const bool error = m >= int(State::PermissionDenied) || s >= int(State::PermissionDenied);
                const bool active = m == int(State::Active) || s == int(State::Active);
                const bool pending = m == int(State::Starting) || s == int(State::Starting);
                const bool formatOnly = (m == 0 || m == int(State::UnsupportedFormat))
                    && (s == 0 || s == int(State::UnsupportedFormat));
                const QString expected = !status.anyRequested() ? "off" : formatOnly ? "format"
                    : error ? (active || pending ? "partial" : "failed") : pending ? "starting" : "active";
                QCOMPARE(kind, expected);
                QVERIFY(!bar.tooltipForButton(3).isEmpty());
                if (status.anyRequested()) QCOMPARE(bar.tooltipForButton(3), describeRecordingAudioStatus(status));
                QCOMPARE(positions(), baseline);
            }
        }
        bar.updateDuration(3599000);
    }
    bar.hide();
    bar.setAudioStatus({State::Unavailable, State::Active});
    bar.show();
    QCOMPARE(summary().value("kind").toString(), "partial");
    bar.close();
    bar.show();
    QVERIFY(!bar.m_rootItem->property("audio").toMap().contains("kind"));
}

void TestRecordingStartup::controlBarEvidence()
{
    using State = SnapTray::AudioSourceState;
    const auto dir = qEnvironmentVariable("SNAPTRAY_BAR_EVIDENCE");
    if (dir.isEmpty()) QSKIP("Set SNAPTRAY_BAR_EVIDENCE to capture the native control bar");
    const auto qm = qEnvironmentVariable("SNAPTRAY_BAR_QM");
    QTranslator translator;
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
    SnapTray::QmlRecordingControlBar bar;
    bar.updateRegionSize(1440, 900);
    bar.updateFps(30);
    bar.setStopOpensPreview(true);
    bar.setShortcutHints("F9", "F10");
    bar.show();
    bar.positionNear(QGuiApplication::primaryScreen()->geometry());
    QVERIFY(QTest::qWaitForWindowExposed(bar.m_view));
    auto* root = bar.m_rootItem;
    root->setProperty("reducedMotion", true);
    for (bool dark : {false, true}) {
        ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
        DesignSystem::instance().refreshTheme();
        const QString suffix = dark ? "-dark.png" : "-light.png";
        const auto save = [&](const QString& name, QQuickView* window = nullptr) {
            if (!window) window = bar.m_view;
            QTest::qWait(95);
            const auto image = window->grabWindow();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(QDir(dir).filePath(name + suffix)));
        };
        root->setProperty("preferredWidth", 560);
        bar.setPreparing(true);
        bar.setPreparingStatus(RecordingManager::tr("Waiting for microphone permission..."));
        bar.m_audioStatus.reset();
        root->setProperty("audio", QVariant());
        save("01-prepare");
        bar.setPreparing(false);
        bar.setAudioStatus({State::Starting, State::Starting});
        save("02-starting");
        bar.setAudioStatus({State::Active, State::Active});
        bar.updateDuration(206000);
        save("03-recording");
        bar.setPaused(true);
        save("04-paused");
        bar.setPaused(false);
        bar.setAudioStatus({State::Active, State::Off});
        save("05-microphone");
        bar.setAudioStatus({State::Off, State::Active});
        save("06-system");
        bar.setAudioStatus({});
        save("07-muted");
        bar.setAudioStatus({State::UnsupportedFormat, State::UnsupportedFormat});
        save("08-format");
        bar.setAudioStatus({State::DeviceMissing, State::Active});
        save("09-mic-lost");
        bar.setAudioStatus({State::Active, State::Unavailable});
        save("10-system-lost");
        bar.setAudioStatus({State::PermissionDenied, State::Starting});
        save("11-pending");
        bar.setAudioStatus({State::Unavailable, State::DeviceMissing});
        save("12-failed");
        bar.setAudioStatus({State::Active, State::Active});
        root->setProperty("preferredWidth", 734);
        bar.updateDuration(3599000);
        save("13-wide");
        bar.updateDuration(3600000);
        bar.setPaused(true);
        save("14-hour");
        bar.setPaused(false);
        root->setProperty("preferredWidth", 422);
        save("15-compact");
        bar.setAudioStatus({State::Active, State::Unavailable});
        save("16-compact-loss");
        bar.setPaused(true);
        root->setProperty("preferredWidth", 320);
        save("17-minimum");
        for (int code : {0, 1, 3, 4}) {
            bar.showTooltip(bar.tooltipForButton(code), bar.m_view->geometry());
            QTRY_VERIFY(bar.m_tooltipRootItem->isVisible());
            save(QStringLiteral("%1-tip").arg(18 + (code > 1 ? code - 1 : code)), bar.m_tooltipView);
            bar.hideTooltip();
        }
        QQuickView countdown(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        countdown.setResizeMode(QQuickView::SizeRootObjectToView);
        countdown.setSource(QUrl("qrc:/SnapTrayQml/components/Countdown.qml"));
        QVERIFY(countdown.rootObject());
        countdown.resize(320, 180);
        countdown.rootObject()->setProperty("reducedMotion", true);
        countdown.show();
        QVERIFY(QTest::qWaitForWindowExposed(&countdown));
        QVERIFY(QMetaObject::invokeMethod(countdown.rootObject(), "start"));
        save("22-countdown", &countdown);
        countdown.close();
    }
}

void TestRecordingStartup::controlBarOffersPauseResumeAndStop()
{
    QFETCH(bool, deferred);
    using Bar = SnapTray::QmlRecordingControlBar;
    Bar bar(nullptr, deferred ? Bar::LoadMode::Deferred : Bar::LoadMode::Immediate);
    if (deferred) {
        QSignalSpy ready(&bar, &Bar::loadFinished);
        bar.loadAsync();
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 5000);
        QVERIFY(ready.first().first().toBool());
        QVERIFY(!bar.m_view->isVisible());
    }
    QVERIFY(bar.m_rootItem);
    auto* pauseButton = bar.m_rootItem->findChild<QQuickItem*>(QStringLiteral("pauseResumeButton"));
    auto* stopButton = bar.m_rootItem->findChild<QQuickItem*>(QStringLiteral("stopButton"));
    QVERIFY(pauseButton);
    QVERIFY(stopButton);

    QSignalSpy pause(&bar, &SnapTray::QmlRecordingControlBar::pauseRequested);
    QSignalSpy resume(&bar, &SnapTray::QmlRecordingControlBar::resumeRequested);
    QSignalSpy stop(&bar, &SnapTray::QmlRecordingControlBar::stopRequested);
    bar.setPreparing(false);
    QVERIFY(QMetaObject::invokeMethod(pauseButton, "activated"));
    QCOMPARE(pause.count(), 1);
    bar.setPaused(true);
    QVERIFY(QMetaObject::invokeMethod(pauseButton, "activated"));
    QCOMPARE(resume.count(), 1);
    QVERIFY(QMetaObject::invokeMethod(stopButton, "activated"));
    QCOMPARE(stop.count(), 1);

    // Paused shows a label next to the frozen time.
    bar.updateDuration(65'000);
    auto* label = bar.m_rootItem->findChild<QQuickItem*>(QStringLiteral("durationLabel"));
    QVERIFY(label);
    QVERIFY(label->property("text").toString().contains(QStringLiteral("00:01:05")));
    auto* state = bar.m_rootItem->findChild<QQuickItem*>("recordingState");
    QVERIFY(state);
    QCOMPARE(state->property("text").toString(), QStringLiteral("Paused"));
    const auto timerPosition = label->mapToScene(QPointF());
    bar.setPaused(false);
    QCOMPARE(label->property("text").toString(), QStringLiteral("00:01:05"));

    QCOMPARE(label->mapToScene(QPointF()), timerPosition);

    // Tooltips name the outcome of Stop and the configured hotkeys.
    QCOMPARE(bar.tooltipForButton(0), QStringLiteral("Stop Recording"));
    bar.setStopOpensPreview(true);
    QCOMPARE(bar.tooltipForButton(0), QStringLiteral("Stop and Review"));
    QCOMPARE(bar.tooltipForButton(1), QStringLiteral("Pause Recording"));
    bar.setShortcutHints(QStringLiteral("F9"), QStringLiteral("F10"));
    QCOMPARE(bar.tooltipForButton(1), QStringLiteral("Pause Recording (F9)"));
    QCOMPARE(bar.tooltipForButton(0), QStringLiteral("Stop and Review (F10)"));
    bar.setPaused(true);
    QCOMPARE(bar.tooltipForButton(1), QStringLiteral("Resume Recording (F9)"));
}

void TestRecordingStartup::sessionClockFollowsRecordingLifecycle()
{
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingManager manager;
    prepare(manager);
    // Preparation: frames from now on are before the recording starts.
    const qint64 beforeStartNs = SnapTray::captureClockNowNs();
    QVERIFY(!manager.m_sessionClock.isStarted());

    auto encoderState = std::make_shared<AudioEncoderTestState>();
    startWithFakeEngines(manager, encoderState, "unused-session-clock-test.mp4");
    if (QTest::currentTestFailed()) return;
    QVERIFY(manager.m_sessionClock.isStarted());

    qint64 ms = -1;
    {
        QMutexLocker lock(&manager.m_durationMutex);
        // A frame captured before the start gate (preparation, countdown) is not recorded.
        QVERIFY(!manager.admitFrameLocked(beforeStartNs, true, &ms));
        // Frames carry their own capture time, whatever thread delivers them.
        const qint64 now = SnapTray::captureClockNowNs();
        QVERIFY(manager.admitFrameLocked(now, true, &ms));
        QVERIFY(ms >= 0 && ms < 5000);
        // A copy of the same frame, or one older than it, is rejected.
        QVERIFY(!manager.admitFrameLocked(now, true, &ms));
    }

    manager.pauseRecording();
    QVERIFY(manager.m_sessionClock.isPaused());
    // The delayed capture startup fires while paused.
    QTRY_VERIFY(manager.m_durationTimer && manager.m_durationTimer->isActive());
    QVERIFY(manager.m_captureTimer && !manager.m_captureTimer->isActive());
    manager.resumeRecording();
    QVERIFY(manager.m_captureTimer->isActive());
    QVERIFY(!manager.m_sessionClock.isPaused());

    manager.stopRecording();
    QVERIFY(!manager.m_sessionClock.isStarted());
    {
        QMutexLocker lock(&manager.m_durationMutex);
        QVERIFY(!manager.admitFrameLocked(SnapTray::captureClockNowNs(), true, &ms));
    }
    manager.cancelRecording();
}

void TestRecordingStartup::sustainedFrameLossWarnsOnce()
{
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingManager manager;
    prepare(manager);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    startWithFakeEngines(manager, encoderState, "unused-health-test.mp4");
    if (QTest::currentTestFailed()) return;
    QVERIFY(manager.m_health);

    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy dropping(&manager, &RecordingManager::droppingFramesChanged);
    // Three seconds in which half of the offered frames are lost.
    for (int second = 1; second <= 3; ++second) {
        for (int i = 0; i < 30; ++i) manager.m_health->frameOffered();
        for (int i = 0; i < 15; ++i) manager.m_health->frameDropped(SnapTray::RecordingHealth::FrameDrop::QueueFull);
        manager.checkHealth(second * 1000);
    }
    QCOMPARE(warnings.count(), 1);
    QVERIFY(warnings.first().first().toString().contains(QStringLiteral("dropping frames")));
    QCOMPARE(dropping.count(), 1);
    QVERIFY(manager.isDroppingFrames());
    // More bad seconds do not repeat the message.
    for (int i = 0; i < 30; ++i) manager.m_health->frameOffered();
    for (int i = 0; i < 15; ++i) manager.m_health->frameDropped(SnapTray::RecordingHealth::FrameDrop::QueueFull);
    manager.checkHealth(4000);
    QCOMPARE(warnings.count(), 1);

    // Stopping clears the state for the tray.
    manager.stopRecording();
    QVERIFY(!manager.isDroppingFrames());
    QCOMPARE(dropping.count(), 2);
    manager.cancelRecording();
}

void TestRecordingStartup::startRefusedWhenDiskIsFull()
{
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingManager manager;
    QThread* guiThread = QThread::currentThread();
    std::atomic<bool> queriedOffGui{false};
    manager.m_freeBytesForPath = [&](const QString&) {
        queriedOffGui = QThread::currentThread() != guiThread;
        return qint64(10 * 1024 * 1024);
    };
    prepare(manager);
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    manager.beginAsyncInitialization();
    QTRY_COMPARE(errors.count(), 1);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QVERIFY(queriedOffGui);
    QVERIFY(errors.first().first().toString().contains(QStringLiteral("Not enough free disk space")));
    QVERIFY(!manager.m_initTask);

    // Unknown free space does not block a start.
    RecordingManager unknown;
    unknown.m_freeBytesForPath = [](const QString&) { return qint64(-1); };
    unknown.m_initializeRecording = [] {};
    prepare(unknown);
    QSignalSpy unknownErrors(&unknown, &RecordingManager::recordingError);
    unknown.beginAsyncInitialization();
    QTRY_VERIFY(unknown.m_initTask || unknown.isRecording() || !unknownErrors.isEmpty());
    for (const auto& error : unknownErrors)
        QVERIFY(!error.first().toString().contains(QStringLiteral("Not enough free disk space")));
    unknown.cancelRecording();
}

void TestRecordingStartup::cancelledDiskCheckCannotStartRecording()
{
    RecordingManager manager;
    prepare(manager);
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    manager.m_freeBytesForPath = [entered, release](const QString&) {
        entered->release();
        release->tryAcquire(1, 5000);
        return qint64(0);
    };
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    manager.beginAsyncInitialization();
    const bool started = entered->tryAcquire(1, 2000);
    manager.cancelRecording();
    release->release();
    QVERIFY(started);
    QTRY_VERIFY(manager.findChildren<QFutureWatcherBase*>().isEmpty());
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(errors.count(), 0);
    QVERIFY(!manager.m_initTask);
}

void TestRecordingStartup::diskSamplesWarnAndStopSafely_data()
{
    // #193: quick (preview off) and edit (preview on) mode alike.
    QTest::addColumn<bool>("editMode");
    QTest::newRow("quick mode") << false;
    QTest::newRow("edit mode") << true;
}

void TestRecordingStartup::diskSamplesWarnAndStopSafely()
{
    QFETCH(bool, editMode);
    RecordingSettingsManager::instance().setAudioEnabled(false);
    RecordingSettingsManager::instance().setShowPreview(editMode);
    RecordingManager manager;
    prepare(manager);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    manager.m_recordingFilePath = QStringLiteral("unused-disk-test.mp4");
    startWithFakeEngines(manager, encoderState, "unused-disk-test.mp4");
    if (QTest::currentTestFailed()) return;
    QCOMPARE(manager.recordingOpensPreview(), editMode);
    QVERIFY(manager.m_diskTimer);  // monitoring runs while recording

    constexpr qint64 kMiB = 1024 * 1024;
    const quint64 generation = manager.m_startGeneration;
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy low(&manager, &RecordingManager::lowDiskSpaceChanged);
    // Plenty of room, a growing file at 1 MiB/s.
    manager.onDiskSample(generation, 100000 * kMiB, 0, 0);
    manager.onDiskSample(generation, 100000 * kMiB, 1 * kMiB, 1000);
    QCOMPARE(warnings.count(), 0);
    // Into the warning band: one warning with an estimated time left.
    manager.onDiskSample(generation, 150 * kMiB, 2 * kMiB, 2000);
    QCOMPARE(warnings.count(), 1);
    QVERIFY(warnings.last().first().toString().contains(QStringLiteral("estimate")));
    QVERIFY(manager.isLowOnDiskSpace());
    manager.onDiskSample(generation, 140 * kMiB, 3 * kMiB, 3000);
    QCOMPARE(warnings.count(), 1);  // no repeat
    // A sample from an older session is ignored.
    manager.onDiskSample(generation - 1, 0, 0, 3500);
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    // Space freed: the warning clears.
    manager.onDiskSample(generation, 100000 * kMiB, 4 * kMiB, 4000);
    QVERIFY(!manager.isLowOnDiskSpace());
    // The probe fails: reported once, the recording continues.
    manager.onDiskSample(generation, -1, 5 * kMiB, 5000);
    manager.onDiskSample(generation, -1, 6 * kMiB, 6000);
    QCOMPARE(warnings.count(), 2);
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    // Nearly full: the recording is stopped through the normal stop path
    // (finalize, then save), never discarded.
    QSignalSpy cancelled(&manager, &RecordingManager::recordingCancelled);
    manager.onDiskSample(generation, 70 * kMiB, 7 * kMiB, 7000);
    QCOMPARE(manager.state(), RecordingManager::State::Encoding);
    QCOMPARE(warnings.count(), 3);
    QVERIFY(warnings.last().first().toString().contains(QStringLiteral("disk is almost full")));
    QCOMPARE(cancelled.count(), 0);
    QVERIFY(!manager.m_diskTimer);
    manager.cancelRecording();
}

void TestRecordingStartup::sessionManifestFollowsTheRecording()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_s.mp4"));
    RecordingManager manager;
    beginSession(manager, video, QSize(1920, 1080), true);
    QVERIFY(SnapTray::RecordingSession::hasSession(video));
    // Live: a scan (this or another SnapTray) must leave it alone.
    QVERIFY(RecordingManager::isSessionActive(video));
    auto info = SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(video));
    QVERIFY(info);
    QCOMPARE(info->state, SnapTray::RecordingSessionInfo::State::Recording);
    QVERIFY(info->audioRequired);
    manager.updateSession(SnapTray::RecordingSessionInfo::State::Finished);
    QCOMPARE(SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(video))->state,
             SnapTray::RecordingSessionInfo::State::Finished);
    // Ending without removing (encoder failure, quit with the file kept):
    // the manifest stays for recovery, the lock goes.
    manager.endSession(false);
    QVERIFY(SnapTray::RecordingSession::hasSession(video));
    QVERIFY(!RecordingManager::isSessionActive(video));
    // Saved or discarded: both go.
    beginSession(manager, video, QSize(1920, 1080), false);
    manager.endSession(true);
    QVERIFY(!SnapTray::RecordingSession::hasSession(video));
}

void TestRecordingStartup::finishedRecordingStaysRecoverable_data()
{
    QTest::addColumn<bool>("editMode");
    QTest::newRow("quick mode") << false;
    QTest::newRow("edit mode") << true;
}

// #193 / #157: a finished recording keeps its manifest, locked, until the
// preview (edit) or the save dialog (quick) is done with it, so a crash at
// that point leaves it to be recovered.
void TestRecordingStartup::finishedRecordingStaysRecoverable()
{
    QFETCH(bool, editMode);
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_m.mp4"));
    QVERIFY(writeFile(video));
    RecordingManager manager;
    manager.m_startSettings.showPreview = editMode;
    beginSession(manager, video, QSize(16, 16), false);
    manager.m_state = RecordingManager::State::Encoding;
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    manager.onEncodingFinished(true, video);
    QVERIFY(SnapTray::RecordingSession::hasSession(video));
    QVERIFY(RecordingManager::isSessionActive(video));
    QCOMPARE(SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(video))->state,
             SnapTray::RecordingSessionInfo::State::Finished);
    if (editMode) {
        QTRY_COMPARE(preview.count(), 1);
        QCOMPARE(manager.state(), RecordingManager::State::Previewing);
        // Quitting with the preview open keeps it for the next launch.
        manager.onPreviewClosed(false);
        QVERIFY(SnapTray::RecordingSession::hasSession(video));
    } else {
        // The save dialog owns it now (queued, not run here).
        QCOMPARE(manager.state(), RecordingManager::State::Idle);
        QCOMPARE(preview.count(), 0);
    }
    SnapTray::RecordingSession::discard(video);
}

// #193: quick mode saves the file without a preview and reports where it went.
void TestRecordingStartup::quickModeSavesAndReportsTheFile()
{
    QTemporaryDir dir;
    QTemporaryDir out;
    auto& files = FileSettingsManager::instance();
    const bool autoSave = files.loadAutoSaveRecordings();
    const QString path = files.loadRecordingPath();
    auto restore = qScopeGuard([&files, autoSave, path] {
        files.saveAutoSaveRecordings(autoSave);
        files.saveRecordingPath(path);
    });
    files.saveAutoSaveRecordings(true);
    files.saveRecordingPath(out.path());
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_q193.mp4"));
    QVERIFY(writeFile(video));
    RecordingManager manager;
    manager.m_startSettings.showPreview = false;
    beginSession(manager, video, QSize(16, 16), false);
    manager.m_state = RecordingManager::State::Encoding;
    QSignalSpy quick(&manager, &RecordingManager::quickRecordingSaved);
    QSignalSpy stopped(&manager, &RecordingManager::recordingStopped);
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    manager.onEncodingFinished(true, video);
    QTRY_COMPARE(quick.count(), 1);
    const QString saved = quick.first().first().toString();
    QVERIFY(saved.startsWith(out.path()));
    QVERIFY(QFileInfo::exists(saved));
    QVERIFY(!QFileInfo::exists(video));
    QCOMPARE(stopped.count(), 1);
    QCOMPARE(preview.count(), 0);
    // Saved: nothing left to recover.
    QVERIFY(!SnapTray::RecordingSession::hasSession(video));
}

void TestRecordingStartup::staleCleanupSparesPendingRecoveries()
{
    const QDir temp(SnapTray::RecordingSession::tempDirectory());
    const QString tag = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString pending = temp.filePath(QStringLiteral("SnapTray_Recording_t157_%1_a.mp4").arg(tag));
    const QString stale = temp.filePath(QStringLiteral("SnapTray_Recording_t157_%1_b.mp4").arg(tag));
    auto cleanup = qScopeGuard([&] {
        SnapTray::RecordingSession::discard(pending);
        SnapTray::RecordingSession::discard(stale);
    });
    for (const QString& path : {pending, stale}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-3), QFileDevice::FileModificationTime));
    }
    SnapTray::RecordingSessionInfo info;
    info.videoPath = pending;
    QVERIFY(SnapTray::RecordingSession::write(info));

    RecordingManager manager;  // its constructor runs the old 24-hour cleanup
    QVERIFY2(QFileInfo::exists(pending), "a recording waiting for recovery must not be cleaned up");
    QVERIFY(!QFileInfo::exists(stale));
}

void TestRecordingStartup::cleanupPendingCannotBeRecovered()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_pending.mp4"));
    QVERIFY(writeFile(video, "data"));
    SnapTray::RecordingSessionInfo info;
    info.videoPath = video;
    info.cleanupPending = true;
    QVERIFY(SnapTray::RecordingSession::write(info));
    RecordingManager manager;
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    QVERIFY(!manager.openRecoveredRecording(video));
    QCOMPARE(preview.count(), 0);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QVERIFY(!RecordingManager::isSessionActive(video));
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(SnapTray::RecordingSession::hasSession(video));
}

void TestRecordingStartup::recoveredRecordingOpensInPreview()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_r.mp4"));
    QVERIFY(writeFile(video));
    SnapTray::RecordingSessionInfo info;
    info.videoPath = video;
    QVERIFY(SnapTray::RecordingSession::write(info));

    RecordingManager manager;
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    QVERIFY(manager.openRecoveredRecording(video));
    QCOMPARE(manager.state(), RecordingManager::State::Previewing);
    QCOMPARE(preview.count(), 1);
    QCOMPARE(preview.first().first().toString(), video);
    // PR #172 review: a recovered intermediate keeps its quality check on Save.
    QCOMPARE(preview.first().at(2).toBool(), true);
    QVERIFY(RecordingManager::isSessionActive(video));
    // Busy: a second one cannot open, and neither can another instance.
    QVERIFY(!manager.openRecoveredRecording(video));
    RecordingManager other;
    QVERIFY(!other.openRecoveredRecording(video));

    // Closing the preview while the file is still there (SnapTray quitting)
    // keeps it for the next launch.
    manager.onPreviewClosed(false);
    QVERIFY(SnapTray::RecordingSession::hasSession(video));
    QVERIFY(!RecordingManager::isSessionActive(video));
}

// #194 / #157: a recording made with an area chosen beforehand opens, after a
// crash, with that area as its crop; the recovery list says the file is the
// whole screen.
void TestRecordingStartup::recoveredRecordingKeepsTheChosenArea()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_area.mp4"));
    QVERIFY(writeFile(video));
    SnapTray::RecordingSessionInfo info;
    info.videoPath = video;
    info.frameSize = QSize(1920, 1080);
    info.initialCrop = QRect(200, 100, 1280, 720);
    QVERIFY(SnapTray::RecordingSession::write(info));
    SnapTray::RecordingSession::Recoverable item;
    item.info = *SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(video));
    item.decodable = true;
    item.complete = true;
    QVERIFY(SnapTray::RecordingRecoveryViewModel::statusText(item).contains(QStringLiteral("whole screen")));

    RecordingManager manager;
    QVERIFY(manager.openRecoveredRecording(video));
    QCOMPARE(manager.previewInitialCrop(), QRect(200, 100, 1280, 720));
    manager.onPreviewClosed(false);
    SnapTray::RecordingSession::discard(video);
}

// PR #203 review: a save (dialog or auto-save) into the Recording Library's
// folder could replace a project's source recording; it is refused.
void TestRecordingStartup::savesNeverGoIntoTheProjectsFolder()
{
    QTemporaryDir dir;
    const QString root = dir.filePath(QStringLiteral("projects"));
    SnapTray::RecordingProjects::setRootForTests(root);
    auto reset = qScopeGuard([] { SnapTray::RecordingProjects::setRootForTests(QString()); });
    QVERIFY(!RecordingManager::isAllowedSaveDestination(root + QStringLiteral("/20261103-1/recording.mp4")));
    QVERIFY(!RecordingManager::isAllowedSaveDestination(root + QStringLiteral("/other.mp4")));
    QVERIFY(!RecordingManager::isAllowedSaveDestination(QString()));
    QVERIFY(RecordingManager::isAllowedSaveDestination(dir.filePath(QStringLiteral("saved.mp4"))));
    QVERIFY(RecordingManager::isAllowedSaveDestination(root + QStringLiteral("-elsewhere/saved.mp4")));
    const QString project = root + QStringLiteral("/existing");
    QVERIFY(QDir().mkpath(project));
#ifdef Q_OS_UNIX
    const QString alias = dir.filePath(QStringLiteral("alias"));
    QVERIFY(QFile::link(project, alias));
    QVERIFY(!RecordingManager::isAllowedSaveDestination(alias + QStringLiteral("/new.mp4")));
#endif
    if (QFileInfo::exists(root.toUpper()))
        QVERIFY(!RecordingManager::isAllowedSaveDestination(root.toUpper() + QStringLiteral("/new.mp4")));
}

void TestRecordingStartup::startFakeRecording(RecordingManager& manager,
                                              std::shared_ptr<AudioEncoderTestState> encoderState)
{
    RecordingSettingsManager::instance().setAudioEnabled(false);
    prepare(manager);
    startWithFakeEngines(manager, encoderState, "unused-interruption-test.mp4");
}

void TestRecordingStartup::interruptionsKeepTheRecording_data()
{
    QTest::addColumn<int>("cause");
    QTest::addColumn<bool>("editMode");
    // #193: every cause in quick and edit mode.
    for (const bool edit : {true, false}) {
        const char* mode = edit ? "edit" : "quick";
        QTest::addRow("screen removed (async backends), %s", mode) << 0 << edit;
        QTest::addRow("screen gone (polling backends), %s", mode) << 1 << edit;
        QTest::addRow("screen geometry changed, %s", mode) << 2 << edit;
        QTest::addRow("screen scale changed, %s", mode) << 3 << edit;
        QTest::addRow("disk almost full, %s", mode) << 4 << edit;
    }
}

void TestRecordingStartup::interruptionsKeepTheRecording()
{
    QFETCH(int, cause);
    QFETCH(bool, editMode);
    RecordingSettingsManager::instance().setShowPreview(editMode);
    RecordingManager manager;
    startFakeRecording(manager, std::make_shared<AudioEncoderTestState>());
    QCOMPARE(manager.recordingOpensPreview(), editMode);
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy cancelled(&manager, &RecordingManager::recordingCancelled);
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QScreen* screen = manager.m_targetScreen.data();
    QVERIFY(screen);
    SnapTray::RecordingStopReason expected = SnapTray::RecordingStopReason::ScreenDisconnected;
    switch (cause) {
    case 0: emit qGuiApp->screenRemoved(screen); break;
    case 1:
        manager.m_targetScreen = nullptr;  // what isScreenAvailable() sees after an unplug
        manager.captureFrame();
        break;
    case 2:
        emit screen->geometryChanged(screen->geometry().adjusted(0, 0, 10, 10));
        expected = SnapTray::RecordingStopReason::ScreenChanged;
        break;
    case 3:
        emit screen->physicalDotsPerInchChanged(screen->physicalDotsPerInch() * 2);
        expected = SnapTray::RecordingStopReason::ScreenChanged;
        break;
    case 4: {
        const quint64 generation = manager.m_startGeneration;
        manager.onDiskSample(generation, 1, 0, 0);
        expected = SnapTray::RecordingStopReason::DiskFull;
        break;
    }
    }
    // Finished normally (Encoding, then preview or save) - never cancelled.
    QCOMPARE(manager.state(), RecordingManager::State::Encoding);
    QCOMPARE(cancelled.count(), 0);
    QCOMPARE(errors.count(), 0);
    QCOMPARE(interrupted.count(), 1);
    QCOMPARE(interrupted.first().first().value<SnapTray::RecordingStopReason>(), expected);
    QCOMPARE(warnings.count(), 1);
    QVERIFY(warnings.first().first().toString().contains(QStringLiteral("Everything recorded so far is kept")));
    // The screen watch is gone with the recording.
    QVERIFY(manager.m_screenWatch.isEmpty());
    manager.cancelRecording();
}

void TestRecordingStartup::concurrentStopsEndOnce()
{
    RecordingManager manager;
    startFakeRecording(manager, std::make_shared<AudioEncoderTestState>());
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    // Pause, then several causes at once: the first one wins, once.
    manager.pauseRecording();
    QCOMPARE(manager.state(), RecordingManager::State::Paused);
    manager.m_captureEngine->error(QStringLiteral("stream lost"));
    emit qGuiApp->screenRemoved(manager.m_targetScreen.data());
    manager.stopRecording();
    manager.interruptRecording(SnapTray::RecordingStopReason::DiskFull);
    QCOMPARE(manager.state(), RecordingManager::State::Encoding);
    QCOMPARE(interrupted.count(), 1);
    QCOMPARE(interrupted.first().first().value<SnapTray::RecordingStopReason>(),
             SnapTray::RecordingStopReason::CaptureFailed);
    QCOMPARE(warnings.count(), 1);
    manager.cancelRecording();
}

void TestRecordingStartup::interruptionBeforeRecordingCancels()
{
    RecordingManager manager;
    prepare(manager);
    QCOMPARE(manager.state(), RecordingManager::State::Preparing);
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);
    manager.interruptRecording(SnapTray::RecordingStopReason::ScreenDisconnected);
    // Nothing was recorded yet: cancel, say why, no "kept" message.
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(errors.count(), 1);
    QCOMPARE(errors.first().first().toString(),
             QStringLiteral("Recording could not start. The recorded screen was disconnected."));
    QCOMPARE(interrupted.count(), 0);
    manager.interruptRecording(SnapTray::RecordingStopReason::ScreenDisconnected);
    QCOMPARE(errors.count(), 1);
}

void TestRecordingStartup::userStopIsNotAnInterruption()
{
    RecordingManager manager;
    startFakeRecording(manager, std::make_shared<AudioEncoderTestState>());
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    manager.stopRecording();
    QCOMPARE(manager.state(), RecordingManager::State::Encoding);
    QCOMPARE(*manager.m_stopReason, SnapTray::RecordingStopReason::User);
    // A source error after the user stopped is not reported as the cause.
    manager.interruptRecording(SnapTray::RecordingStopReason::CaptureFailed);
    QCOMPARE(interrupted.count(), 0);
    QCOMPARE(warnings.count(), 0);
    manager.cancelRecording();
}

#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
void TestRecordingStartup::missingProbeAfterEncodingError()
{
    QTemporaryDir dir;
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    RecordingManager manager;
    const auto file = dir.filePath("SnapTray_Recording_missing.mp4");
    QVERIFY(writeFile(file, "partial"));
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QSignalSpy scans(&manager, &RecordingManager::recoveriesFound);
    manager.reportEncodingFailure(file, true, "encoding failed");
    QTRY_COMPARE(errors.count(), 1);
    QVERIFY(errors.first().first().toString().contains("FFmpeg"));
    QTRY_COMPARE(scans.count(), 1);
    QVERIFY(QFileInfo::exists(file));
}
#endif

void TestRecordingStartup::failedFinishSaysWhatWasKept_data()
{
    QTest::addColumn<bool>("fragmented");
    QTest::addColumn<bool>("playable");
    QTest::addColumn<bool>("partKept");
    QTest::addColumn<bool>("workerError");
    QTest::addColumn<bool>("timedOut");
    QTest::newRow("crash-safe, playable") << true << true << true << false << false;
    QTest::newRow("worker error") << true << true << true << true << false;
    QTest::newRow("finish probe timed out") << true << false << false << false << true;
    QTest::newRow("worker probe timed out") << true << false << false << true << true;
    // PR #173 review: a non-empty but unplayable file (headers only) is not
    // a kept part: recovery would refuse it.
    QTest::newRow("crash-safe, unplayable") << true << false << false << false << false;
    QTest::newRow("unfinished regular file") << false << true << false << false << false;
}

void TestRecordingStartup::failedFinishSaysWhatWasKept()
{
    QFETCH(bool, fragmented);
    QFETCH(bool, playable);
    QFETCH(bool, partKept);
    QFETCH(bool, workerError);
    QFETCH(bool, timedOut);
    QTemporaryDir dir;
    const QString output = dir.filePath(QStringLiteral("SnapTray_Recording_f.mp4"));
    QVERIFY(writeFile(output, "partial"));
    RecordingManager manager;
    manager.m_probeRecording = [playable, timedOut](const QString&) {
        SnapTray::RecordingSession::ProbeResult result;
        result.decodable = playable;
        result.probeTimedOut = timedOut;
        return result;
    };
    QSignalSpy scans(&manager, &RecordingManager::recoveriesFound);
    manager.m_session.fragmented = fragmented;
    manager.m_session.videoPath = output;
    manager.m_state = RecordingManager::State::Encoding;
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    if (workerError) {
        manager.onEncodingError(QStringLiteral("Video encoding failed"));
        QVERIFY(manager.m_session.videoPath.isEmpty());
    } else {
        manager.onEncodingFinished(false, output);
    }
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QTRY_COMPARE(errors.count(), 1);
    const QString message = errors.first().first().toString();
    if (timedOut) {
        QVERIFY2(message.contains("timed out") && message.contains("tray menu"), qPrintable(message));
        QVERIFY(QFileInfo::exists(output));
        QTRY_COMPARE(scans.count(), 1);
    } else if (partKept) {
        QVERIFY2(message.contains(QStringLiteral("recover it from the tray menu")), qPrintable(message));
    } else {
        QVERIFY2(message.contains(QStringLiteral("Nothing usable could be kept")), qPrintable(message));
    }
}

void TestRecordingStartup::microphoneLossIsReported()
{
    RecordingSettingsManager::instance().setAudioEnabled(true);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    auto audioState = std::make_shared<AudioCaptureTestState>();
    RecordingManager manager;
    prepare(manager);
    manager.m_createAudioEngine = [audioState] { return new FakeStartupAudio(audioState); };
    startWithFakeEngines(manager, encoderState, "unused-mic-loss.mp4", true);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Active);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QSignalSpy interrupted(&manager, &RecordingManager::recordingInterrupted);

    emit static_cast<FakeStartupAudio*>(manager.m_audioEngine.get())->deviceLost(IAudioCaptureEngine::AudioSource::Microphone);
    // Recording goes on without the microphone, and the user is told so.
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    QCOMPARE(interrupted.count(), 0);
    QCOMPARE(warnings.count(), 1);
    QVERIFY(warnings.first().first().toString().contains(QStringLiteral("microphone was disconnected")));
    QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::DeviceMissing);
    manager.cancelRecording();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_COMPARE(encoderState->destroyed.load(), 1);
}

void TestRecordingStartup::recoveredAnimationIsSavedDirectly()
{
    // PR #172 review: a recovered GIF/WebP went to the preview, which plays
    // video only. A finished animation is the output already: Recover saves
    // it (here through auto-save) and its manifest goes once it is saved.
    QTemporaryDir dir;
    QTemporaryDir out;
    const QString gif = dir.filePath(QStringLiteral("SnapTray_Recording_a.gif"));
    QVERIFY(writeFile(gif, "GIF89a"));
    SnapTray::RecordingSessionInfo info;
    info.videoPath = gif;
    info.format = QStringLiteral("gif");
    info.state = SnapTray::RecordingSessionInfo::State::Finished;
    QVERIFY(SnapTray::RecordingSession::write(info));
    auto& settings = FileSettingsManager::instance();
    settings.saveAutoSaveRecordings(true);
    settings.saveRecordingPath(out.path());
    settings.saveFilenameTemplate("recovered.{ext}");
    auto restore = qScopeGuard([&settings] { settings.saveAutoSaveRecordings(false); });

    RecordingManager manager;
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    QSignalSpy saved(&manager, &RecordingManager::recordingStopped);
    QVERIFY(manager.openRecoveredRecording(gif));
    QTRY_COMPARE(saved.count(), 1);
    QCOMPARE(preview.count(), 0);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    QCOMPARE(saved.first().first().toString(), QDir(out.path()).filePath(QStringLiteral("recovered.gif")));
    QVERIFY(!QFileInfo::exists(gif));
    QVERIFY(!SnapTray::RecordingSession::hasSession(gif));
    QVERIFY(!RecordingManager::isSessionActive(gif));
}

QTEST_MAIN(TestRecordingStartup)
#include "tst_Startup.moc"

void TestRecordingStartup::audioDeadline_data()
{
    QTest::addColumn<int>("arrivalMs");
    for (int ms : {0, 999, 1000, 1001})
        QTest::newRow(qPrintable(QString::number(ms))) << ms;
}

void TestRecordingStartup::audioDeadline()
{
    QFETCH(int, arrivalMs);
    using State = SnapTray::AudioSourceState;
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioSource(SnapTray::kAudioSourceBoth);
    auto audio = std::make_shared<AudioCaptureTestState>();
    audio->asynchronous = true;
    std::atomic<qint64> now{0};
    RecordingManager manager;
    manager.m_audioNowNs = [&now] { return now.load() * 1'000'000; };
    manager.m_createAudioEngine = [audio] { return new FakeStartupAudio(audio); };
    prepare(manager);
    manager.m_controlBar = new SnapTray::QmlRecordingControlBar(&manager);
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    startWithFakeEngines(manager, std::make_shared<AudioEncoderTestState>(), "unused-deadline.mp4", true);
    if (QTest::currentTestFailed()) return;
    auto* engine = manager.m_audioEngine.get();
    QVERIFY(engine);
    emit engine->microphoneStarted();
    QCOMPARE(manager.audioStatus().microphone, State::Active);
    QCOMPARE(manager.audioStatus().systemAudio, State::Starting);
    auto* root = manager.m_controlBar->m_rootItem;
    const auto kind = [root] { return root->property("audio").toMap().value("kind").toString(); };
    QCOMPARE(kind(), "starting");
    now = arrivalMs;
    // The GUI is busy until after the deadline. Arrival on the engine thread wins.
    std::thread([engine] { emit engine->startCompleted(true); }).join();
    now = 1010;
    manager.audioStartTimedOut();
    QCoreApplication::sendPostedEvents(&manager, QEvent::MetaCall);
    QVERIFY(!manager.m_audioStartPending);
    QCOMPARE(manager.audioStatus().microphone, State::Active);
    QCOMPARE(manager.audioStatus().systemAudio, arrivalMs < 1000 ? State::Active : State::Unavailable);
    QCOMPARE(kind(), arrivalMs < 1000 ? "active" : "partial");
    QCOMPARE(warnings.count(), int(arrivalMs >= 1000));
    emit engine->startCompleted(false);
    QCOMPARE(warnings.count(), int(arrivalMs >= 1000));
    manager.cancelRecording();
}

void TestRecordingStartup::asynchronousAudioStart_data()
{
    QTest::addColumn<int>("result");
    QTest::addColumn<bool>("both");
    QTest::newRow("success") << 1 << false;
    QTest::newRow("failure while recording") << 0 << false;
    QTest::newRow("driver never replies") << -1 << false;
    QTest::newRow("system timeout keeps microphone") << -1 << true;
    QTest::newRow("cancel during startup") << -2 << false;
}
void TestRecordingStartup::asynchronousAudioStart()
{
    QFETCH(int, result);
    QFETCH(bool, both);
    RecordingSettingsManager::instance().setAudioEnabled(true);
    constexpr int kBothSourcesSetting = 2;
    RecordingSettingsManager::instance().setAudioSource(both ? kBothSourcesSetting : 0);
    auto encoderState = std::make_shared<AudioEncoderTestState>();
    encoderState->acceptsFrames = true;
    auto audioState = std::make_shared<AudioCaptureTestState>();
    audioState->asynchronous = true;
    RecordingManager manager;
    prepare(manager);
    manager.m_createAudioEngine = [audioState] { return new FakeStartupAudio(audioState); };
    QSignalSpy warnings(&manager, &RecordingManager::recordingWarning);
    QTemporaryDir dir;
    const auto video = dir.filePath("SnapTray_Recording_async.mp4");
    beginSession(manager, video, QSize(16, 16), true);
    startWithFakeEngines(manager, encoderState, video, true);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Starting);
    QPointer<IAudioCaptureEngine> audio(manager.m_audioEngine.get());
    if (result == -2) {
        QVERIFY(manager.m_audioStartTimer.isActive());
        manager.cancelRecording();
        QVERIFY(!manager.m_audioStartTimer.isActive());
        QVERIFY(!manager.m_audioStartPending);
        QCOMPARE(warnings.count(), 0);
        return;
    }
    if (result >= 0) emit audio->startCompleted(result == 1);
    if (result == 1) {
        QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Active);
        QTest::qWait(1200); // A completed start must cancel its timeout.
        QCOMPARE(warnings.count(), 0);
        QVERIFY(manager.m_audioEngine);
    } else if (both) {
        QTRY_COMPARE_WITH_TIMEOUT(warnings.count(), 1, 1800);
        QVERIFY(audio && audio->isRunning());
        QCOMPARE(manager.m_audioEngine.get(), audio.data());
        QVERIFY(manager.m_audioEnabled);
        QVERIFY(!manager.m_audioStartPending);
        QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Active);
        QCOMPARE(manager.audioStatus().systemAudio, SnapTray::AudioSourceState::Unavailable);
        emit audio->startCompleted(false);
        QVERIFY(manager.m_audioEnabled);
        QCOMPARE(warnings.count(), 1);
    } else {
        QTRY_COMPARE_WITH_TIMEOUT(warnings.count(), 1, 1800);
        QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Unavailable);
        QVERIFY(!manager.m_audioEnabled);
        QVERIFY(!manager.m_audioEngine);
        if (audio) emit audio->startCompleted(true); // Stale completion cannot reactivate it.
        QCOMPARE(manager.audioStatus().microphone, SnapTray::AudioSourceState::Unavailable);
    }
    const auto info = SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(video));
    QVERIFY(info);
    QCOMPARE(info->audioCaptureFailed, result != 1 && !both);
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    manager.cancelRecording();
}
