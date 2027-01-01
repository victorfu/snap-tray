#include "capture/PulseAudioCaptureEngine.h"
#include "encoding/FFmpegEncoder.h"
#include "video/IVideoPlayer.h"
#include "video/IVideoTranscoder.h"
#include "video/FFmpegMedia.h"
#include "video/AudioFileDecoder.h"
#include "recording/AudioTracks.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QLocalServer>
#include <QProcess>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QtEndian>
#include <atomic>
#include <cmath>

class TestLinuxMedia : public QObject {
    Q_OBJECT
private slots:
    void seekIntoLongHold() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("hold.mp4");
        constexpr qint64 kChangeMs = 10000;
        constexpr qint64 kSeekMs = 8000;
        FFmpegEncoder encoder;
        QImage frame(160, 120, QImage::Format_RGB32);
        QVERIFY(encoder.start(path, frame.size(), 30));
        frame.fill(Qt::red);
        encoder.writeFrame(frame, 0);
        frame.fill(Qt::blue);
        encoder.writeFrame(frame, kChangeMs);
        encoder.finish();
        QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));

        SnapTray::FFmpeg::FrameReader reader(true);
        QVERIFY2(reader.load(path), qPrintable(reader.lastError()));
        // A trim starts inside the hold. Preview can also seek back into it.
        for (int pass = 0; pass < 2; ++pass) {
            const auto held = reader.frameAt(kSeekMs);
            QVERIFY2(!held.isNull(), qPrintable(reader.lastError()));
            QVERIFY(held.pixelColor(0, 0).red() > 200);
            QCOMPARE(reader.nextTimestampMs(), kChangeMs);
            QVERIFY(reader.frameAt(kChangeMs).pixelColor(0, 0).blue() > 200);
        }
    }

    void previewHidesDecoderLog() {
        QTemporaryDir dir;
        const auto file = dir.filePath("broken.mp4");
        FFmpegEncoder encoder;
        QImage frame(128, 96, QImage::Format_RGB32);
        frame.fill(Qt::blue);
        QVERIFY(encoder.start(file, frame.size(), 30));
        encoder.writeFrame(frame, 0);
        encoder.finish();
        QFile script(dir.filePath("ffmpeg"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho '[Parsed_showinfo_1] internal diagnostics' >&2\nexit 1\n");
        script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        const auto path = qgetenv("PATH");
        const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
        qputenv("PATH", dir.path().toUtf8() + ':' + path);
        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create());
        QSignalSpy errors(player.get(), &IVideoPlayer::error);
        QVERIFY(!player->load(file));
        QCOMPARE(errors.count(), 1);
        const auto message = errors.first().first().toString();
        QVERIFY(!message.isEmpty());
        QVERIFY(!message.contains("showinfo"));
    }

    void seekAfterDecoderTimeout_data() {
        QTest::addColumn<QString>("action");
        for (const auto* action : {"seek", "play", "close", "closeDuringProbe"})
            QTest::newRow(action) << QString::fromLatin1(action);
    }

    void seekAfterDecoderTimeout() {
        QFETCH(QString, action);
        QTemporaryDir dir;
        const auto file = dir.filePath("seek.mp4");
        FFmpegEncoder encoder;
        QImage frame(128, 96, QImage::Format_RGB32);
        frame.fill(Qt::red);
        QVERIFY(encoder.start(file, frame.size(), 30));
        encoder.writeFrame(frame, 0);
        encoder.writeFrame(frame, 10000);
        encoder.finish();
        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create());
        QVERIFY(player->load(file));
        QSignalSpy errors(player.get(), &IVideoPlayer::error);
        QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
        QFile script(dir.filePath("ffmpeg"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\n");
        if (action != "closeDuringProbe")
            script.write("case \" $* \" in *' -version '*) exit 1 ;; esac\n");
        script.write("touch \"$0.started\"\nexec /bin/sleep 15\n");
        script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        const auto path = qgetenv("PATH");
        const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
        qputenv("PATH", dir.path().toUtf8() + ':' + path);
        player->seek(8000);
        if (action.startsWith("close")) {
            QTRY_VERIFY(QFile::exists(script.fileName() + ".started"));
            QElapsedTimer elapsed;
            elapsed.start();
            player.reset();
            QCOMPARE_LT(elapsed.elapsed(), 1500);
            return;
        }
        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 10000);
        QVERIFY(errors.first().first().toString().contains("timed out"));
        qputenv("PATH", path);
        if (action == "play") player->play();
        else player->seek(0);
        QTRY_VERIFY(!frames.isEmpty() || errors.size() > 1);
        QCOMPARE(errors.size(), 1);
        if (action == "play") QVERIFY(frames.last().last().toLongLong() >= 8000);
        else QCOMPARE(frames.last().last().toLongLong(), 0);
    }

    void stalledPlaybackServer() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Accept the connection but never answer the PulseAudio handshake.
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath("stalled.sock")));
        const auto original = qgetenv("PULSE_SERVER");
        const auto restore = qScopeGuard([&] { qputenv("PULSE_SERVER", original); });
        QVERIFY(qputenv("PULSE_SERVER", "unix:" + server.fullServerName().toUtf8()));

        const QString path = dir.filePath("audio.mp4");
        FFmpegEncoder encoder;
        encoder.setAudioFormat(48000, 2, 16);
        QVERIFY(encoder.start(path, QSize(160,120), 30));
        QImage frame(160,120,QImage::Format_RGB32);
        frame.fill(Qt::blue);
        constexpr int samplesPerFrame = 48000 / 30;
        for (int i = 0; i < 30; ++i) {
            encoder.writeFrame(frame, qRound(i*1000.0/30));
            encoder.writeAudioSamples(QByteArray(samplesPerFrame * 4, '\0'), i * samplesPerFrame);
        }
        encoder.finish();
        QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));

        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create());
        QVERIFY(player);
        QVERIFY(player->load(path));
        QVERIFY(player->audioPlaybackPending());
        QTRY_VERIFY(server.hasPendingConnections());
        QVERIFY(player->audioPlaybackPending());
        player.reset(); // Close while the server still has not answered.

        player.reset(IVideoPlayer::create());
        QVERIFY(player);
        QSignalSpy errors(player.get(), &IVideoPlayer::error);
        QSignalSpy changes(player.get(), &IVideoPlayer::audioPlaybackSupportedChanged);
        QVERIFY(player->load(path));
        QVERIFY(player->audioPlaybackPending());
        changes.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!player->audioPlaybackPending(), 3500);
        QVERIFY(!changes.isEmpty());
        QVERIFY(!player->supportsAudioPlayback());
        QVERIFY(player->hasVideo());
        changes.clear();
        player->play();
        QTRY_VERIFY(player->position() > 100);
        QVERIFY(!player->supportsAudioPlayback());
        QTRY_VERIFY_WITH_TIMEOUT(!player->audioPlaybackPending(), 3500);
        QCOMPARE(changes.size(), 2); // One attempt, no background retry.
        player->pause();
        qputenv("PULSE_SERVER", original);
        player->play();
        QTRY_VERIFY(player->supportsAudioPlayback());
        QTRY_VERIFY(player->position() > 100);
        QVERIFY(errors.isEmpty());
    }

    void mixedAudioBeforePreviewReady() {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        QTemporaryDir dir;
        const auto path = dir.filePath("mixed.mp4");
        FFmpegEncoder encoder;
        encoder.setAudioFormat(48000, 2, 16);
        QImage frame(160, 120, QImage::Format_RGB32);
        frame.fill(Qt::red);
        QVERIFY(encoder.start(path, frame.size(), 30));
        for (int i = 0; i < 30; ++i) {
            encoder.writeFrame(frame, i * 1000 / 30);
            encoder.writeAudioSamples(QByteArray(1600 * 4, '\0'), i * 1600);
        }
        encoder.finish();
        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create());
        QSignalSpy errors(player.get(), &IVideoPlayer::error);
        QSignalSpy loaded(player.get(), &IVideoPlayer::mediaLoaded);
        QVERIFY(player->loadForPlayback(path));
        QVERIFY(player->setAudioSource([](qint64, int frames) { return QByteArray(frames * 4, '\0'); }));
        player->play();
        QTRY_COMPARE(loaded.size(), 1);
        QTRY_VERIFY(player->position() > 0 || !errors.isEmpty());
        QVERIFY(errors.isEmpty());
    }

    void silentVideoPlaysImportedAudio_data() {
        QTest::addColumn<bool>("retry");
        QTest::newRow("direct") << false;
        QTest::newRow("retry with restored imports") << true;
    }
    void silentVideoPlaysImportedAudio() {
        QFETCH(bool, retry);
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        QTemporaryDir dir;
        const QString path = dir.filePath("silent.mp4");
        FFmpegEncoder encoder;
        QVERIFY(encoder.start(path, QSize(160,120), 30));
        for (int i = 0; i < 30; ++i) {
            QImage image(160,120,QImage::Format_RGB32); image.fill(Qt::red);
            encoder.writeFrame(image, qRound(i*1000.0/30));
        }
        encoder.finish();
        std::atomic<qint64> readFrames{0};
        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create());
        if (retry) {
            QSignalSpy errors(player.get(), &IVideoPlayer::error);
            const auto missing = dir.filePath("retry.mp4");
            QVERIFY(player->loadForPlayback(missing));
            QTRY_COMPARE(errors.size(), 1);
            QVERIFY(QFile::rename(path, missing));
        } else {
            QVERIFY(player->load(path));
        }
        QVERIFY(!player->hasAudio());
        QVERIFY(!player->supportsAudioPlayback());
        QVERIFY(player->setAudioSource([&](qint64, int frames) {
            readFrames += frames;
            return QByteArray(frames * 4, '\1');
        }));
        QTRY_VERIFY(player->supportsAudioPlayback());
        player->play();
        QTRY_VERIFY_WITH_TIMEOUT(readFrames.load() >= 4800, 3000);
        player->pause();
        QVERIFY(player->setAudioSource({}));
        QVERIFY(!player->supportsAudioPlayback());
        player.reset(); // Join the decoder before destroying its callback state.
    }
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
    void truncatedFinalFragment() {
        QTemporaryDir dir;
        const auto path = dir.filePath("partial.mp4");
        FFmpegEncoder encoder;
        QVERIFY(encoder.setFragmentedOutput(true));
        constexpr int fps = 30;
        constexpr int seconds = 6;
        QImage frame(160, 120, QImage::Format_RGB32);
        QVERIFY(encoder.start(path, frame.size(), fps));
        for (int i = 0; i < fps * seconds; ++i) {
            frame.fill(Qt::blue);
            encoder.writeFrame(frame, qRound(i * 1000.0 / fps));
        }
        encoder.finish();
        QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));
        auto transcoder = IVideoTranscoder::create();
        QVERIFY(transcoder->probe(path).durationMs >= 5900);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        auto bytes = file.readAll();
        QVERIFY(bytes.count("moof") >= 3);
        const auto cut = bytes.lastIndexOf("mfra") - 4 - 1;
        QVERIFY(cut > bytes.lastIndexOf("mdat"));
        bytes.truncate(cut);
        QVERIFY(file.resize(cut));
        file.close();
        const auto media = transcoder->probe(path);
        QVERIFY(media.valid);
        QVERIFY(qAbs(media.durationMs - 4000) < 100);
        SnapTray::FFmpeg::FrameReader reader;
        QVERIFY(reader.load(path));
        QVERIFY(!reader.frameAt(media.durationMs - 1).isNull());
        QVERIFY(reader.lastError().isEmpty());
        VideoTranscodeRequest request{path, dir.filePath("recovered.mp4"), 0, media.durationMs, {}};
        const auto result = transcoder->transcode(request, {});
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(qAbs(transcoder->probe(request.outputPath).durationMs - media.durationMs) < 100);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
    }

    void delayedTracks_data() {
        QTest::addColumn<QString>("mode");
        for (const auto* mode : {"preview", "cache", "cacheLegacy", "seek", "nearSeek", "trim", "trimBeforeAudio"})
            QTest::newRow(mode) << QString::fromLatin1(mode);
    }

    void delayedTracks() {
        QFETCH(QString, mode);
        QTemporaryDir dir;
        auto path = dir.filePath("late.mp4");
        FFmpegEncoder encoder;
        encoder.setAudioFormat(48000, 2, 16);
        QVERIFY(encoder.setFragmentedOutput(true));
        QImage frame(160, 120, QImage::Format_RGB32);
        QVERIFY(encoder.start(path, frame.size(), 25));
        constexpr int eventMs = 1500;
        constexpr int framesPerMs = 48;
        for (int ms = 500; ms < 2500; ms += 40) {
            QByteArray samples(40 * framesPerMs * 4, '\0');
            if (ms == eventMs) samples.fill('\x30');
            encoder.writeAudioSamples(samples, ms * framesPerMs);
            if (ms >= 1100) {
                frame.fill(ms < eventMs ? Qt::red : Qt::blue);
                encoder.writeFrame(frame, ms);
            }
        }
        encoder.finish();
        QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));
        auto transcoder = IVideoTranscoder::create();
        QVERIFY(transcoder->probe(path).audioStartMs > 400);
        const bool cached = mode.startsWith("cache");
        const int start = mode == "preview" || cached ? 0
            : mode == "nearSeek" ? 1400 : mode == "trimBeforeAudio" ? 200 : 800;
        if (mode.startsWith("trim")) {
            VideoTranscodeRequest request{path, dir.filePath("trim.mp4"), start, 2200, {}};
            const auto result = transcoder->transcode(request, {});
            QVERIFY2(result.success, qPrintable(result.errorMessage));
            path = request.outputPath;
        }
        const int offset = mode.startsWith("trim") ? 0 : start;
        SnapTray::FFmpeg::FrameReader reader;
        QVERIFY(reader.load(path));
        const int expected = eventMs - start;
        QVERIFY(reader.frameAt(expected + offset - 60).pixelColor(0,0).red() > 200);
        QVERIFY(reader.frameAt(expected + offset + 60).pixelColor(0,0).blue() > 200);
        SnapTray::FFmpeg::AudioReader audio;
        SnapTray::AudioTrackReader cache;
        if (cached) {
            if (mode == "cacheLegacy") {
                // Prior Linux builds stored two seconds of PCM without the
                // initial gap. A readable cache can still have the wrong clock.
                SnapTray::AudioTrackWriter old(path + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix));
                QVERIFY(old.open());
                old.write(QByteArray(2000 * framesPerMs * 4, '\0'), 0);
                old.close();
            }
            QString error;
            QVERIFY2(SnapTray::cacheRecordingAudio(path, transcoder->probe(path), error), qPrintable(error));
            QVERIFY(cache.open(path + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix)));
        } else {
            QVERIFY(audio.load(path));
        }
        QByteArray pcm;
        for (int ms = 0; ms < expected + 100; ms += 400) {
            const auto chunk = cache.isOpen() ? cache.read(ms * framesPerMs, 400 * framesPerMs)
                                             : audio.read((offset + ms) * framesPerMs, 400 * framesPerMs);
            QCOMPARE(chunk.size(), 400 * framesPerMs * 4);
            pcm += chunk;
        }
        int first = 0;
        while (first * 4 < pcm.size() && qAbs(qFromLittleEndian<qint16>(pcm.data() + first * 4)) < 4000) ++first;
        QCOMPARE_LE(qAbs(first / framesPerMs - expected), 30);
    }

    void audioVideoRoundTripAndPlayback_data() {
        QTest::addColumn<bool>("paused");
        QTest::newRow("disconnect-playing") << false;
        QTest::newRow("disconnect-paused") << true;
    }

    void audioVideoRoundTripAndPlayback() {
        QFETCH(bool, paused);
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_AUDIO") != "1") QSKIP("Requires private audio server");
        QTemporaryDir dir;
        const QString path = dir.filePath("av.mp4");
        FFmpegEncoder encoder;
        encoder.setAudioFormat(48000, 2, 16);
        QVERIFY(encoder.start(path, QSize(160,120), 30));
        QVERIFY(encoder.isAudioEnabled());
        for (int i = 0; i < 60; ++i) {
            QImage image(160,120,QImage::Format_RGB32); image.fill(i < 30 ? Qt::red : Qt::blue);
            encoder.writeFrame(image, qRound(i*1000.0/30));
            QByteArray pcm(1600*4, '\0');
            for (int j = 0; j < 1600; ++j) {
                const qint16 value = qRound(12000*std::sin((i*1600+j)*2*3.141592653589793*440/48000));
                qToLittleEndian(value, pcm.data()+j*4); qToLittleEndian(value, pcm.data()+j*4+2);
            }
            encoder.writeAudioSamples(pcm, i*1600);
        }
        encoder.finish(); QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));
        SnapTray::FFmpeg::AudioReader audioReader;
        QVERIFY(audioReader.load(path));
        QByteArray decoded = audioReader.read(0, 48000);
        decoded += audioReader.read(48000, 48000);
        QCOMPARE(decoded.size(), 96000*4);
        int largestJump = 0;
        for (int i = 2049; i < 94000; ++i) {
            const int previous = qFromLittleEndian<qint16>(decoded.constData()+(i-1)*4);
            const int current = qFromLittleEndian<qint16>(decoded.constData()+i*4);
            largestJump = qMax(largestJump, qAbs(current-previous));
        }
        QVERIFY2(largestJump < 3000, qPrintable(QString("PCM discontinuity: %1").arg(largestJump)));
        auto transcoder = IVideoTranscoder::create(); QVERIFY(transcoder);
        const auto probe = transcoder->probe(path); QVERIFY(probe.valid); QVERIFY(probe.hasAudio);
        QVERIFY(qAbs(probe.durationMs-2000) < 60);
        QCOMPARE(probe.audioStartMs, 0);
        SnapTray::AudioTrackWriter shortened(path + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix));
        QVERIFY(shortened.open());
        shortened.write(decoded.left(decoded.size() / 2), 0);
        shortened.close();
        QVERIFY(!SnapTray::recordingAudioCached(path, probe));
        QString cacheError;
        QVERIFY2(SnapTray::cacheRecordingAudio(path, probe, cacheError), qPrintable(cacheError));
        QVERIFY(SnapTray::recordingAudioCached(path, probe));
        // Disconnect an isolated output, then reconnect to the fixture server.
        const auto socket = dir.filePath("output.sock");
        QProcess server;
        server.start("pulseaudio", {
            "-n", "--daemonize=no", "--use-pid-file=no", "--exit-idle-time=-1", "--disable-shm",
            "-L", QStringLiteral("module-native-protocol-unix socket=%1 auth-anonymous=1").arg(socket),
            "-L", "module-null-sink sink_name=preview"});
        QVERIFY(server.waitForStarted());
        const auto previous = qgetenv("PULSE_SERVER");
        const auto restore = qScopeGuard([&] {
            qputenv("PULSE_SERVER", previous);
            if (server.state() != QProcess::NotRunning) {
                server.terminate();
                server.waitForFinished();
            }
        });
        qputenv("PULSE_SERVER", "unix:" + socket.toUtf8());
        QTRY_VERIFY(QFileInfo::exists(socket));
        auto player = std::unique_ptr<IVideoPlayer>(IVideoPlayer::create()); QVERIFY(player);
        QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
        QSignalSpy errors(player.get(), &IVideoPlayer::error);
        QSignalSpy ended(player.get(), &IVideoPlayer::playbackFinished);
        QVERIFY(player->load(path)); QTRY_VERIFY(player->supportsAudioPlayback());
        QVERIFY(!frames.isEmpty());
        QVERIFY(qvariant_cast<QImage>(frames.last().first()).pixelColor(0,0).red() > 200);
        player->seek(1200);
        QTRY_VERIFY(qvariant_cast<QImage>(frames.last().first()).pixelColor(0,0).blue() > 200);
        player->seek(100);
        QTRY_VERIFY(qvariant_cast<QImage>(frames.last().first()).pixelColor(0,0).red() > 200);
        player->play();
        if (paused) player->pause();
        server.terminate();
        QVERIFY(server.waitForFinished());
        qputenv("PULSE_SERVER", previous);
        QTRY_VERIFY(!player->supportsAudioPlayback());
        QCOMPARE(player->state(), IVideoPlayer::State::Paused);
        frames.clear();
        player->seek(500);
        QTRY_VERIFY(!frames.isEmpty());
        QVERIFY(!player->supportsAudioPlayback());
        QVERIFY(errors.isEmpty());
        player->play();
        QTRY_VERIFY(player->supportsAudioPlayback());
        QTRY_VERIFY(player->position() > 650);
        QCOMPARE(player->state(), IVideoPlayer::State::Playing);
        player->pause();
        const auto position = player->position(); QTest::qWait(100); QCOMPARE(player->position(), position);
        player->setPlaybackRate(2.0f); player->setVolume(0.5f); player->setMuted(true);
        player->seek(1800); player->play();
        QTRY_COMPARE_WITH_TIMEOUT(ended.count(), 1, 3000);
        QCOMPARE(errors.count(), 0);
        VideoTranscodeRequest request{path, dir.filePath("crop.mp4"), 500, 1500, QRect(20,20,100,80)};
        const auto exported = transcoder->transcode(request, {});
        QVERIFY2(exported.success, qPrintable(exported.errorMessage)); QVERIFY(exported.audioCopied);
        QCOMPARE(transcoder->probe(request.outputPath).videoSize, QSize(100,80));
        // Cancellation must preserve an existing destination, including at 100%.
        QFile existing(request.outputPath); QVERIFY(existing.open(QIODevice::ReadOnly)); const QByteArray before = existing.readAll(); existing.close();
        const auto cancelled = transcoder->transcode(request, [](int percent) { return percent != 100; });
        QVERIFY(!cancelled.success);
        QVERIFY(existing.open(QIODevice::ReadOnly)); QCOMPARE(existing.readAll(), before);
    }
};
QTEST_MAIN(TestLinuxMedia)
#include "tst_LinuxMedia.moc"
