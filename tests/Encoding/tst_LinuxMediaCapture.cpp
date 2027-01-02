#include "capture/PulseAudioCaptureEngine.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QProcess>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QtEndian>
#include <atomic>
#include <memory>

class TestLinuxMediaCapture : public QObject {
    Q_OBJECT
private slots:
    void monitorCannotBeAMicrophone() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        const QString monitor = QStringLiteral("snaptray_system.monitor");
        const QString microphone = QStringLiteral("snaptray_microphone");
        const auto setDefault = [](const QString& name) {
            return QProcess::execute(QStringLiteral("pactl"), {QStringLiteral("set-default-source"), name});
        };
        QCOMPARE(setDefault(monitor), 0);
        const auto restore = qScopeGuard([&] { setDefault(microphone); });
        PulseAudioCaptureEngine engine;
        QVERIFY(engine.isAvailable());
        QVERIFY(engine.defaultInputDevice().isEmpty());
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::Microphone));
        QSignalSpy diagnostics(&engine, &IAudioCaptureEngine::diagnosticsReady);
        QVERIFY(!engine.start());
        // Flushing the elapsed setup interval produces padding without any source.
        QVERIFY(!diagnostics.isEmpty());
        QVERIFY(diagnostics.last().first().value<SnapTray::AudioCaptureDiagnostics>().receivedSourcePcm == false);
        QVERIFY(engine.setDevice(monitor));
        QVERIFY(!engine.start());
        QVERIFY(engine.setDevice(microphone));
        QVERIFY(engine.start());
        engine.stop();
        QVERIFY(engine.setDevice({}));
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::Both));
        QSignalSpy changed(&engine, &IAudioCaptureEngine::activeSourceChanged);
        std::atomic<bool> receivedSystemOnly{false};
        engine.setSeparateTracks(true);
        connect(&engine, &IAudioCaptureEngine::sourceAudioReady, &engine,
                [&](const QByteArray& mic, const QByteArray& system, qint64) {
                    const QByteArray silence(system.size(), '\0');
                    if (mic == silence && system != silence) receivedSystemOnly = true;
                }, Qt::DirectConnection);
        const auto stop = qScopeGuard([&] { engine.stop(); });
        QVERIFY(engine.start());
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(changed.first().first().value<IAudioCaptureEngine::AudioSource>(),
                 IAudioCaptureEngine::AudioSource::SystemAudio);
        QTRY_VERIFY_WITH_TIMEOUT(receivedSystemOnly.load(), 6000);
        engine.stop();
        QVERIFY(diagnostics.last().first().value<SnapTray::AudioCaptureDiagnostics>().receivedSourcePcm == true);
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::SystemAudio));
        QVERIFY(engine.start());
        engine.stop();
    }

    void microphoneSurvivesMissingMonitor() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        // A server with just a synthetic microphone has no sink monitor.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socket = dir.filePath(QStringLiteral("mic.sock"));
        QProcess server;
        server.start(QStringLiteral("pulseaudio"), {
            "-n", "--daemonize=no", "--use-pid-file=no", "--exit-idle-time=-1", "--disable-shm",
            "-L", QStringLiteral("module-native-protocol-unix socket=%1 auth-anonymous=1").arg(socket),
            "-L", "module-sine-source source_name=mic"});
        QVERIFY(server.waitForStarted());
        const auto previous = qgetenv("PULSE_SERVER");
        const auto restore = qScopeGuard([&] {
            qputenv("PULSE_SERVER", previous);
            server.terminate();
            server.waitForFinished();
        });
        qputenv("PULSE_SERVER", "unix:" + socket.toUtf8());
        QTRY_VERIFY(QFileInfo::exists(socket));
        PulseAudioCaptureEngine engine;
        QTRY_COMPARE(engine.defaultInputDevice(), QStringLiteral("mic"));
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::SystemAudio));
        QVERIFY(!engine.start());
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::Both));
        QSignalSpy changed(&engine, &IAudioCaptureEngine::activeSourceChanged);
        auto active = IAudioCaptureEngine::AudioSource::Both;
        connect(&engine, &IAudioCaptureEngine::activeSourceChanged, &engine,
                [&](IAudioCaptureEngine::AudioSource source) { active = source; });
        std::atomic<bool> received{false};
        engine.setSeparateTracks(true);
        connect(&engine, &IAudioCaptureEngine::sourceAudioReady, &engine,
                [&](const QByteArray& mic, const QByteArray& system, qint64) {
                    const QByteArray silence(system.size(), '\0');
                    if (mic != silence && system == silence) received = true;
                }, Qt::DirectConnection);
        const auto stop = qScopeGuard([&] { engine.stop(); });
        QVERIFY(engine.start());
        // RecordingManager publishes recordingStarted before processing queued signals.
        QCOMPARE(active, IAudioCaptureEngine::AudioSource::Microphone);
        QCOMPARE(changed.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(received.load(), 6000);
    }

    void pauseDuringDelivery() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        QSemaphore delivering, release;
        std::atomic<bool> stall{false};
        std::atomic<qint64> endFrame{0}, audibleFrames{0};
        PulseAudioCaptureEngine engine;
        QVERIFY(engine.setAudioSource(IAudioCaptureEngine::AudioSource::SystemAudio));
        connect(&engine, &IAudioCaptureEngine::audioDataReady, this,
                [&](const QByteArray& pcm, qint64 start) {
                    endFrame = start + pcm.size() / 4;
                    for (qsizetype i = 0; i < pcm.size(); i += 4)
                        if (qAbs(int(qFromLittleEndian<qint16>(pcm.constData() + i))) > 100)
                            ++audibleFrames;
                    if (stall.exchange(false)) {
                        delivering.release();
                        release.tryAcquire(1, 3000);
                    }
                }, Qt::DirectConnection);
        QElapsedTimer clock;
        clock.start();
        QVERIFY(engine.start());
        constexpr int framesPerMs = 48;
        constexpr int toleranceMs = 100;
        QTRY_VERIFY_WITH_TIMEOUT(audibleFrames.load() > toleranceMs * framesPerMs, 6000);
        stall = true;
        QVERIFY(delivering.tryAcquire(1, 5000));
        engine.pause();
        const auto pausedAt = clock.elapsed();
        // Simulate a busy output consumer. Stalled time is already paused.
        QTest::qWait(350);
        release.release();
        QTest::qWait(200);
        QVERIFY2(endFrame.load() <= (pausedAt + toleranceMs) * framesPerMs,
                 qPrintable(QString("end %1 ms, paused at %2 ms").arg(endFrame.load() / framesPerMs).arg(pausedAt)));
        const auto beforeResume = audibleFrames.load();
        engine.resume();
        QTRY_VERIFY_WITH_TIMEOUT(audibleFrames.load() > beforeResume + toleranceMs * framesPerMs, 3000);
        engine.stop();
    }

    void disposeDrainsMixedAndSeparateTracks_data() {
        QTest::addColumn<bool>("freeze");
        QTest::addColumn<int>("pauseCount");
        QTest::newRow("dispose") << false << 0;
        QTest::newRow("video-end") << true << 0;
        QTest::newRow("stop-after-two-pauses") << true << 2;
    }

    void disposeDrainsMixedAndSeparateTracks() {
        QFETCH(bool, freeze);
        QFETCH(int, pauseCount);
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        std::atomic<qint64> mixedEnd{0}, separateEnd{0}, audibleSystemFrames{0};
        auto engine = std::make_unique<PulseAudioCaptureEngine>();
        QVERIFY(engine->setAudioSource(IAudioCaptureEngine::AudioSource::Both));
        engine->setSeparateTracks(true);
        constexpr int kBytesPerFrame = 4;
        connect(engine.get(), &IAudioCaptureEngine::audioDataReady, this,
                [&](const QByteArray& pcm, qint64 start) { mixedEnd = start + pcm.size() / kBytesPerFrame; },
                Qt::DirectConnection);
        connect(engine.get(), &IAudioCaptureEngine::sourceAudioReady, this,
                [&](const QByteArray& mic, const QByteArray& sys, qint64 start) {
                    separateEnd = start + qMin(mic.size(), sys.size()) / kBytesPerFrame;
                    for (qsizetype i = 0; i < sys.size(); i += kBytesPerFrame)
                        if (qAbs(int(qFromLittleEndian<qint16>(sys.constData() + i))) > 100)
                            ++audibleSystemFrames;
                }, Qt::DirectConnection);
        QVERIFY(engine->start());
        constexpr int kMinimumTailFrames = 4800; // 100 ms of the 250 ms skew buffer
        QTRY_VERIFY_WITH_TIMEOUT(audibleSystemFrames.load() > kMinimumTailFrames, 6000);
        for (int i = 0; i < pauseCount; ++i) {
            engine->pause();
            QTest::qWait(100);
            engine->resume();
            const qint64 resumed = mixedEnd.load();
            QTRY_VERIFY_WITH_TIMEOUT(mixedEnd.load() > resumed + kMinimumTailFrames, 3000);
        }
        // Stall one source so the mixer has a pending tail when disposed.
        const auto suspend = [](bool value) {
            return QProcess::execute(QStringLiteral("pactl"),
                {QStringLiteral("suspend-source"), QStringLiteral("snaptray_microphone"),
                 QString::number(int(value))});
        };
        QCOMPARE(suspend(true), 0);
        const auto restore = qScopeGuard([&] { suspend(false); });
        QTest::qWait(350);
        const qint64 before = mixedEnd.load();
        const qint64 audibleBefore = audibleSystemFrames.load();
        constexpr qint64 kTailFrames = 7200; // 150 ms, including any quiet samples
        const qint64 endFrame = before + kTailFrames;
        if (freeze) {
            constexpr qint64 kNsPerSecond = 1'000'000'000;
            engine->setEndTimestampNs(endFrame * kNsPerSecond / 48000);
            if (!pauseCount) QTest::qWait(200); // more callbacks before disposal
        }
        engine.release()->disposeAsync();
        if (freeze) QCOMPARE(mixedEnd.load(), endFrame);
        QVERIFY(mixedEnd.load() >= before + kMinimumTailFrames);
        QVERIFY(audibleSystemFrames.load() >= audibleBefore + kMinimumTailFrames);
        QCOMPARE(separateEnd.load(), mixedEnd.load());
    }

    void captureAudio_data() {
        QTest::addColumn<int>("source");
        QTest::newRow("microphone") << int(IAudioCaptureEngine::AudioSource::Microphone);
        QTest::newRow("system") << int(IAudioCaptureEngine::AudioSource::SystemAudio);
        QTest::newRow("mixed") << int(IAudioCaptureEngine::AudioSource::Both);
    }
    void captureAudio() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private generated audio server");
        QFETCH(int, source);
        std::atomic<qint64> samples{0}, loud{0}, lastEnd{-1};
        std::atomic<bool> monotonic{true};
        PulseAudioCaptureEngine engine;
        QVERIFY(engine.isAvailable());
        QVERIFY(!engine.availableInputDevices().isEmpty());
        QCOMPARE(engine.defaultInputDevice(), QString("snaptray_microphone"));
        QVERIFY(engine.setAudioSource(static_cast<IAudioCaptureEngine::AudioSource>(source)));
        connect(&engine, &IAudioCaptureEngine::audioDataReady, &engine, [&](const QByteArray& pcm, qint64 start) {
            if (lastEnd > start) monotonic = false;
            lastEnd = start+pcm.size()/4;
            samples += pcm.size()/4;
            for (qsizetype i = 0; i < pcm.size(); i += 4)
                if (qAbs(int(qFromLittleEndian<qint16>(pcm.constData()+i))) > 100) ++loud;
        }, Qt::DirectConnection);
        QVERIFY(engine.start());
        QTRY_VERIFY_WITH_TIMEOUT(loud.load() > 4800, 6000);
        // Span multiple PulseAudio timing updates after the server warms up.
        // Counting output alone would also count silence inserted for gaps.
        constexpr int kObservationMs = 4000;
        constexpr int kFramesPerMs = 48;
        constexpr int kMinAudiblePercent = 80;
        const qint64 before = loud.load();
        QTest::qWait(kObservationMs);
        const qint64 audible = loud.load() - before;
        QVERIFY2(audible >= kObservationMs * kFramesPerMs * kMinAudiblePercent / 100,
                 qPrintable(QStringLiteral("Only %1 audible frames in %2 ms").arg(audible).arg(kObservationMs)));
        engine.pause(); QTest::qWait(100);
        const qint64 paused = samples;
        QTest::qWait(200); QCOMPARE(samples.load(), paused);
        engine.resume();
        QTRY_VERIFY_WITH_TIMEOUT(samples.load() > paused+4800, 3000);
        engine.stop();
        QVERIFY(monotonic);
        QVERIFY(!engine.isRunning());
        const qint64 stopped = samples;
        QTest::qWait(30); QCOMPARE(samples.load(), stopped);
    }
};
QTEST_MAIN(TestLinuxMediaCapture)
#include "tst_LinuxMediaCapture.moc"
