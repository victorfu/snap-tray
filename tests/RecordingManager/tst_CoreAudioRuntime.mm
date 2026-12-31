#include <QtTest>
#include <QSignalSpy>
#include "capture/CoreAudioCaptureEngine.h"
#import <AVFoundation/AVFoundation.h>
#include <chrono>
#include <thread>

class TestCoreAudioRuntime : public QObject
{
    Q_OBJECT
private slots:
    void separateTracksKeepMixerTimestamp();
    void resumeOverlapPreservesLossWarning();
    void systemStartupTimeoutKeepsMicrophone();
    void failedSystemStartDeliversBufferedMicrophone();
    void lostMicrophoneBeforeSystemFailure_data();
    void lostMicrophoneBeforeSystemFailure();
    void notificationDegradesOnlySelectedSource_data();
    void notificationDegradesOnlySelectedSource();
    void stoppedAndDestroyedEnginesIgnoreQueuedNotifications();
private:
    void arm(CoreAudioCaptureEngine& engine, NSObject* session, NSObject* device, bool systemAudio);
};

void TestCoreAudioRuntime::arm(CoreAudioCaptureEngine& engine, NSObject* session, NSObject* device, bool systemAudio)
{
    // Exercise real NotificationCenter subscriptions without opening hardware
    // or prompting for access to the user's microphone.
    engine.m_source = systemAudio ? IAudioCaptureEngine::AudioSource::Both
                                 : IAudioCaptureEngine::AudioSource::Microphone;
    engine.m_running = true;
    engine.m_paused = false;
    engine.m_starting = false;
    engine.m_stopping = false;
    engine.m_microphoneActive = true;
    engine.m_systemAudioActive = systemAudio;
    engine.m_microphoneFailed = false;
    engine.m_lastNotifiedActiveSource = static_cast<int>(engine.m_source);
    engine.m_startTime = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    engine.m_pausedDuration = 0;
    engine.initializeMixer(true, systemAudio);
    engine.installMicrophoneObservers((__bridge void*)session, (__bridge void*)device);
}

void TestCoreAudioRuntime::resumeOverlapPreservesLossWarning()
{
    CoreAudioCaptureEngine engine;
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    arm(engine, session, device, false);
    QSignalSpy warnings(&engine, &IAudioCaptureEngine::warning);
    const SnapTray::Audio::Pcm16Format format{48000, 2};
    const auto mic = SnapTray::Audio::Source::Microphone;
    constexpr qint64 boundary = 10'000'000;
    engine.processCapturedAudio(mic, QByteArray(576 * 4, '\1'), format, 0, boundary);
    engine.m_mixer->pause(boundary);
    engine.m_mixer->resume(boundary);
    const QByteArray pcm(480 * 4, '\1');
    engine.processCapturedAudio(mic, pcm, format, 3'000'000, 13'000'000);
    QCOMPARE(warnings.size(), 0);
    engine.processCapturedAudio(mic, pcm, format, 3'000'000, 13'000'000);
    QCOMPARE(warnings.size(), 1);
    engine.stop();
}

void TestCoreAudioRuntime::failedSystemStartDeliversBufferedMicrophone()
{
    CoreAudioCaptureEngine engine;
    engine.setSeparateTracks(true);
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    arm(engine, session, device, true);
    engine.m_starting = true;
    engine.m_systemAudioActive = false;
    QSignalSpy audio(&engine, &IAudioCaptureEngine::audioDataReady);
    QSignalSpy tracks(&engine, &IAudioCaptureEngine::sourceAudioReady);
    const SnapTray::Audio::Pcm16Format format{48000, 2};
    const QByteArray pcm(480 * 4, '\1');
    engine.processCapturedAudio(SnapTray::Audio::Source::Microphone, pcm, format, 0, 10000000);
    QVERIFY(audio.isEmpty());
    QVERIFY(engine.finishStart(false));
    QCOMPARE(audio.size(), 1);
    QCOMPARE(audio.first()[0].toByteArray(), pcm);
    QCOMPARE(audio.first()[1].toLongLong(), 0);
    QCOMPARE(tracks.size(), 1);
    QCOMPARE(tracks.first()[0].toByteArray(), pcm);
    QCOMPARE(tracks.first()[1].toByteArray(), QByteArray(pcm.size(), '\0'));
    QCOMPARE(tracks.first()[2].toLongLong(), 0);
    engine.stop();
}

void TestCoreAudioRuntime::lostMicrophoneBeforeSystemFailure_data()
{
    QTest::addColumn<int>("durationMs");
    QTest::addColumn<bool>("timeout");
    QTest::newRow("short") << 100 << false;
    QTest::newRow("long") << 350 << false;
    QTest::newRow("timeout") << 350 << true;
}

void TestCoreAudioRuntime::lostMicrophoneBeforeSystemFailure()
{
    QFETCH(int, durationMs);
    QFETCH(bool, timeout);
    CoreAudioCaptureEngine engine;
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    arm(engine, session, device, true);
    engine.m_starting = true;
    engine.m_systemAudioActive = false;
    engine.m_startTime -= durationMs;
    QSignalSpy audio(&engine, &IAudioCaptureEngine::audioDataReady);
    const SnapTray::Audio::Pcm16Format format{48000, 2};
    const QByteArray pcm(durationMs * 48 * 4, '\1');
    engine.processCapturedAudio(SnapTray::Audio::Source::Microphone, pcm, format, 0,
                                durationMs * 1'000'000LL);
    engine.handleMicrophoneCaptureFailure(QStringLiteral("test disconnect"));
    QVERIFY(!engine.m_microphoneActive);
    QVERIFY(!(timeout ? engine.continueAfterStartTimeout() : engine.finishStart(false)));
    QByteArray delivered;
    for (const auto& packet : audio) {
        QCOMPARE(packet[1].toLongLong(), qint64(delivered.size() / 4));
        delivered += packet[0].toByteArray();
    }
    QCOMPARE(delivered, pcm);
}

void TestCoreAudioRuntime::systemStartupTimeoutKeepsMicrophone()
{
    CoreAudioCaptureEngine engine;
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    arm(engine, session, device, true);
    engine.m_starting = true;
    engine.m_systemAudioActive = false;
    const auto pendingGeneration = engine.m_startGeneration;
    QSignalSpy changed(&engine, &IAudioCaptureEngine::activeSourceChanged);
    QSignalSpy audio(&engine, &IAudioCaptureEngine::audioDataReady);

    // The next microphone packet straddles the one-second startup deadline.
    constexpr qint64 kDeadlineMs = 1000;
    constexpr qint64 kNsPerMs = 1000000;
    constexpr qint64 kPrefixMs = kDeadlineMs - 15;
    constexpr qint64 kPacketMs = kDeadlineMs - 5;
    engine.m_startTime -= kDeadlineMs;
    engine.m_mixer->reset(kPrefixMs * kNsPerMs);
    const SnapTray::Audio::Pcm16Format format{48000, 2};
    const QByteArray prefix(480 * 4, '\1');
    engine.processCapturedAudio(SnapTray::Audio::Source::Microphone, prefix, format,
                                kPrefixMs * kNsPerMs, kPacketMs * kNsPerMs);
    QVERIFY(engine.continueAfterStartTimeout());
    QVERIFY(engine.m_startGeneration != pendingGeneration);
    QVERIFY(engine.isRunning());
    QVERIFY(!engine.m_starting.load());
    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed.first()[0].value<IAudioCaptureEngine::AudioSource>(),
             IAudioCaptureEngine::AudioSource::Microphone);
    QVERIFY(!engine.continueAfterStartTimeout());
    QCOMPARE(changed.count(), 1);

    const QByteArray pcm(480 * 4, '\2');
    const auto system = engine.m_mixer->push(SnapTray::Audio::Source::SystemAudio,
        {pcm, 1000000000, format}, 1020000000);
    QCOMPARE(system.code, SnapTray::Audio::TimestampedPcmMixer::ResultCode::SourceDisabled);
    engine.processCapturedAudio(SnapTray::Audio::Source::Microphone, pcm, format,
                                kPacketMs * kNsPerMs, (kPacketMs + 10) * kNsPerMs);
    engine.deliverMixerOutput(engine.m_mixer->advanceTo(1020000000));
    QByteArray delivered;
    for (const auto& event : audio) delivered += event[0].toByteArray();
    QCOMPARE(delivered.left(prefix.size() + pcm.size()), prefix + pcm);
    QCOMPARE(engine.m_mixer->stats().lateFrames, 0);
    engine.stop();
}

void TestCoreAudioRuntime::notificationDegradesOnlySelectedSource_data()
{
    QTest::addColumn<int>("notification");
    QTest::addColumn<bool>("systemAudio");
    QTest::addColumn<bool>("paused");
    for (int notification : {0, 1, 2}) {
        for (bool systemAudio : {false, true}) {
            for (bool paused : {false, true}) {
                QTest::addRow("notification-%d-system-%d-paused-%d", notification, systemAudio, paused)
                    << notification << systemAudio << paused;
            }
        }
    }
}

void TestCoreAudioRuntime::notificationDegradesOnlySelectedSource()
{
    QFETCH(int, notification);
    QFETCH(bool, systemAudio);
    QFETCH(bool, paused);
    CoreAudioCaptureEngine engine;
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    NSObject* unrelated = [NSObject new];
    arm(engine, session, device, systemAudio);
    if (paused) engine.pause();
    QSignalSpy changed(&engine, &IAudioCaptureEngine::activeSourceChanged);
    QSignalSpy audio(&engine, &IAudioCaptureEngine::audioDataReady);
    NSArray* names = @[AVCaptureDeviceWasDisconnectedNotification,
                       AVCaptureSessionRuntimeErrorNotification,
                       AVCaptureSessionDidStopRunningNotification];
    NSNotificationName name = names[notification];
    [[NSNotificationCenter defaultCenter] postNotificationName:name object:unrelated];
    QCoreApplication::processEvents();
    QCOMPARE(changed.count(), 0);

    NSObject* target = notification == 0 ? device : session;
    std::thread nativeCallback([=] {
        @autoreleasepool {
            [[NSNotificationCenter defaultCenter] postNotificationName:name object:target];
        }
    });
    nativeCallback.join();
    QTRY_COMPARE(changed.count(), 1);
    QCOMPARE(changed.first()[0].value<IAudioCaptureEngine::AudioSource>(),
             systemAudio ? IAudioCaptureEngine::AudioSource::SystemAudio : IAudioCaptureEngine::AudioSource::None);
    QVERIFY(engine.isRunning());
    QCOMPARE(engine.isPaused(), paused);
    QVERIFY(!engine.m_microphoneActive.load());
    QCOMPARE(engine.m_systemAudioActive.load(), systemAudio);
    QCOMPARE(engine.audioSource(), systemAudio ? IAudioCaptureEngine::AudioSource::Both
                                              : IAudioCaptureEngine::AudioSource::Microphone);
    // Subsequent failure and reconnection notifications cannot re-enable or
    // repeatedly report a source already retired for this recording.
    [[NSNotificationCenter defaultCenter] postNotificationName:name object:target];
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureDeviceWasConnectedNotification object:device];
    QCoreApplication::processEvents();
    QCOMPARE(changed.count(), 1);
    if (paused) engine.resume();
    const SnapTray::Audio::Pcm16Format format{48000, 2};
    const QByteArray pcm(480 * 4, '\1');
    const auto micResult = engine.m_mixer->push(SnapTray::Audio::Source::Microphone,
        {pcm, 1000000000, format}, 1020000000);
    QCOMPARE(micResult.code, SnapTray::Audio::TimestampedPcmMixer::ResultCode::SourceDisabled);
    if (systemAudio) {
        engine.processCapturedAudio(SnapTray::Audio::Source::SystemAudio, pcm, format, 1000000000, 1020000000);
        engine.deliverMixerOutput(engine.m_mixer->advanceTo(1020000000));
        bool hasSystemSamples = false;
        for (const auto& event : audio) hasSystemSamples |= event[0].toByteArray().contains('\1');
        QVERIFY(hasSystemSamples);
    }
    engine.stop();
}

void TestCoreAudioRuntime::stoppedAndDestroyedEnginesIgnoreQueuedNotifications()
{
    auto engine = std::make_unique<CoreAudioCaptureEngine>();
    NSObject* session = [NSObject new];
    NSObject* device = [NSObject new];
    arm(*engine, session, device, true);
    QSignalSpy changed(engine.get(), &IAudioCaptureEngine::activeSourceChanged);
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureDeviceWasDisconnectedNotification object:device];
    engine->stop();
    // A new subscription has a distinct bridge, even on the same engine/device.
    arm(*engine, session, device, true);
    QCoreApplication::processEvents();
    QCOMPARE(changed.count(), 0);
    QVERIFY(engine->m_microphoneActive.load());
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureSessionRuntimeErrorNotification object:session];
    engine.reset();
    QCoreApplication::processEvents();
    QCOMPARE(changed.count(), 0);
    // Observer tokens have also been removed; posting again remains harmless.
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureDeviceWasDisconnectedNotification object:device];
    QCoreApplication::processEvents();
}

void TestCoreAudioRuntime::separateTracksKeepMixerTimestamp()
{
    CoreAudioCaptureEngine engine;
    QVERIFY(engine.supportsSeparateTracks());
    engine.setSeparateTracks(true);
    QSignalSpy sources(&engine, &IAudioCaptureEngine::sourceAudioReady);
    QSignalSpy audioSpy(&engine, &IAudioCaptureEngine::audioDataReady);
    SnapTray::Audio::TimestampedPcmMixer::ProcessResult result;
    SnapTray::Audio::OutputChunk chunk;
    chunk.pcm = QByteArray(128, '\0');
    chunk.microphonePcm = QByteArray(128, '\1');
    chunk.systemAudioPcm = QByteArray(128, '\2');
    chunk.startFrame = 512;
    result.output.append(chunk);
    engine.deliverMixerOutput(result);
    QCOMPARE(sources.count(), 1);
    QCOMPARE(sources.first()[0].toByteArray(), chunk.microphonePcm);
    QCOMPARE(sources.first()[1].toByteArray(), chunk.systemAudioPcm);
    QCOMPARE(sources.first()[2].toLongLong(), chunk.startFrame);
    // 11 ms at 48 kHz ends at frame 528, halfway through this packet.
    engine.setEndTimestampNs(11'000'000);
    engine.deliverMixerOutput(result);
    QCOMPARE(audioSpy.count(), 2);
    QCOMPARE(sources.count(), 2);
    QCOMPARE(audioSpy.last()[0].toByteArray(), chunk.pcm.left(64));
    QCOMPARE(sources.last()[0].toByteArray(), chunk.microphonePcm.left(64));
    QCOMPARE(sources.last()[1].toByteArray(), chunk.systemAudioPcm.left(64));
    result.output.front().startFrame = 528;
    engine.deliverMixerOutput(result);
    QCOMPARE(audioSpy.count(), 2);
    QCOMPARE(sources.count(), 2);
}

QTEST_GUILESS_MAIN(TestCoreAudioRuntime)
#include "tst_CoreAudioRuntime.moc"
