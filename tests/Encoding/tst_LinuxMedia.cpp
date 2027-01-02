#include "encoding/FFmpegEncoder.h"
#include "video/IVideoPlayer.h"
#include "video/IVideoTranscoder.h"
#include "video/FFmpegMedia.h"
#include "video/AudioFileDecoder.h"
#include "recording/AudioTracks.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QtEndian>
#include <cmath>
#include <memory>

class TestLinuxMedia : public QObject {
    Q_OBJECT
private slots:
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
