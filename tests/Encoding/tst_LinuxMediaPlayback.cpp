#include "encoding/FFmpegEncoder.h"
#include "video/IVideoPlayer.h"
#include "video/FFmpegMedia.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QLocalServer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <atomic>
#include <memory>

class TestLinuxMediaPlayback : public QObject {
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
};
QTEST_MAIN(TestLinuxMediaPlayback)
#include "tst_LinuxMediaPlayback.moc"
