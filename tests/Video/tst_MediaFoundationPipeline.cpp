#include <QtTest/QtTest>

#include <QFileInfo>
#include <QFile>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

#include "MediaFoundationTestVideo.h"
#include "video/IVideoPlayer.h"

class TestMediaFoundationPipeline : public QObject
{
    Q_OBJECT

private slots:
    void reloadAndCloseStress();
    void readerErrorStopsAndPlayRetries();
    void pausedSeekProducesFrame();
    void loopingRestartsAfterEndOfStream();
    void playRestartsAfterNonLoopingEnd();
    void audioPlaybackCapabilityIsTruthful();
    void decodedFramesUseDisplayedSize();
};

void TestMediaFoundationPipeline::readerErrorStopsAndPlayRetries()
{
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("playing.mp4");
    const QString offline = dir.filePath("offline.mp4");
    QVERIFY(QFile::copy(QFINDTESTDATA("fixtures/frame-gap.mp4"), path));
    QVERIFY(player->load(path));
    player->seek(1200);
    player->play();
    const auto failReader = [&] {
        return QMetaObject::invokeMethod(player.get(), "onReaderError", Qt::DirectConnection,
                                         Q_ARG(QString, QStringLiteral("test reader failure")));
    };
    QVERIFY(failReader());
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);
    QSignalSpy positions(player.get(), &IVideoPlayer::positionChanged);
    QTest::qWait(250);
    QCOMPARE(positions.size(), 0);
    const qint64 resumePosition = player->position();
    QVERIFY(resumePosition >= 1200);
    QVERIFY(QFile::rename(path, offline));
    player->play();
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);
    QCOMPARE(player->position(), resumePosition);
    QVERIFY(QFile::rename(offline, path));

    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    player->play();
    QCOMPARE(player->state(), IVideoPlayer::State::Playing);
    QTRY_VERIFY(!frames.isEmpty());
    QVERIFY(frames.first().at(1).toLongLong() >= 1200);

    // An explicit source change supersedes the old source even when it fails.
    QVERIFY(failReader());
    QVERIFY(!player->load(offline));
    player->play();
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);
}

void TestMediaFoundationPipeline::audioPlaybackCapabilityIsTruthful()
{
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QVERIFY(!player->supportsAudioPlayback());

    player->setMuted(true);
    player->setVolume(0.0f);
    QVERIFY(player->isMuted());
    QCOMPARE(player->volume(), 0.0f);
    QVERIFY(player->setAudioSource([](qint64, int frames) { return QByteArray(frames * 4, '\0'); }));
    QVERIFY(player->supportsAudioPlayback());
    QVERIFY(player->isMuted()); // Settings survive attaching the editable mix.
    QVERIFY(player->setAudioSource({}));
    QVERIFY(!player->supportsAudioPlayback());
}

// H.264 codes frames in 16-row macroblocks, so a 120-row video is decoded
// into a 128-row buffer with a display aperture. The player must report and
// deliver the displayed 160x120 (the size the crop editor and the transcoder
// work in), never the padded buffer.

void TestMediaFoundationPipeline::decodedFramesUseDisplayedSize()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString inputPath = dir.filePath(QStringLiteral("padded.mp4"));
    QString createError;
    if (!createTestVideo(inputPath, false, &createError, 10, QSize(160, 120))) {
        QSKIP(qPrintable(createError));
    }

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QVERIFY(player->load(inputPath));
    QCOMPARE(player->videoSize(), QSize(160, 120));
    player->pause();
    player->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    const QImage frame = frames.first().first().value<QImage>();
    QCOMPARE(frame.size(), QSize(160, 120));
    // Marker and background are picture; the bottom row is not padding.
    QVERIFY(frame.pixelColor(3, 23).red() > 180);
    const QColor bottom = frame.pixelColor(80, 119);
    QVERIFY2(qAbs(bottom.red() - 40) < 30 && qAbs(bottom.green() - 40) < 30 && qAbs(bottom.blue() - 40) < 30,
             qPrintable(bottom.name()));
}

void TestMediaFoundationPipeline::pausedSeekProducesFrame()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString inputPath = dir.filePath(QStringLiteral("seek.mp4"));
    QString createError;
    if (!createTestVideo(inputPath, false, &createError)) {
        QSKIP(qPrintable(createError));
    }

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy loadedSpy(player.get(), &IVideoPlayer::mediaLoaded);
    QSignalSpy frameSpy(player.get(), &IVideoPlayer::frameReady);

    QVERIFY(player->load(inputPath));
    QCOMPARE(loadedSpy.count(), 1);
    player->pause();

    const qint64 seekPositions[] = { 200, 550, 800, 999, 1000, 0 };
    for (qint64 positionMs : seekPositions) {
        frameSpy.clear();
        player->seek(positionMs);

        QTRY_VERIFY_WITH_TIMEOUT(frameSpy.count() > 0, 3000);
        QVERIFY(!frameSpy.last().at(0).value<QImage>().isNull());
        const qint64 expectedTime = qMin<qint64>(900, (positionMs / 100) * 100);
        QCOMPARE(player->position(), expectedTime);
        const QImage frame = frameSpy.last().at(0).value<QImage>();
        const int expectedX = int(expectedTime / 100) * 4;
        QVERIFY(frame.pixelColor(expectedX + 3, 23).red() > 180);
        if (expectedX >= 8) {
            QVERIFY(frame.pixelColor(2, 23).red() < 100);
        }
        QCOMPARE(player->state(), IVideoPlayer::State::Paused);
    }
}

void TestMediaFoundationPipeline::loopingRestartsAfterEndOfStream()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString inputPath = dir.filePath(QStringLiteral("loop.mp4"));
    QString createError;
    if (!createTestVideo(inputPath, false, &createError)) {
        QSKIP(qPrintable(createError));
    }

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QVERIFY(player->load(inputPath));

    const qint64 lateFrameThreshold = qMax<qint64>(200, player->duration() / 2);
    qint64 previousPosition = -1;
    bool sawLateFrame = false;
    bool sawWrappedFrame = false;
    bool sawFrameAfterWrap = false;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(),
            [&](const QImage &frame) {
        QVERIFY(!frame.isNull());
        const qint64 position = player->position();
        if (position >= lateFrameThreshold) {
            sawLateFrame = true;
        }
        if (sawLateFrame && previousPosition >= lateFrameThreshold
            && position < previousPosition) {
            sawWrappedFrame = true;
        } else if (sawWrappedFrame && position > 0) {
            sawFrameAfterWrap = true;
        }
        previousPosition = position;
    });

    QSignalSpy finishedSpy(player.get(), &IVideoPlayer::playbackFinished);
    player->setLooping(true);
    player->play();

    QTRY_VERIFY_WITH_TIMEOUT(sawFrameAfterWrap, 6000);
    QCOMPARE(finishedSpy.count(), 0);
    QCOMPARE(player->state(), IVideoPlayer::State::Playing);
}

void TestMediaFoundationPipeline::playRestartsAfterNonLoopingEnd()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString inputPath = dir.filePath(QStringLiteral("replay.mp4"));
    QString createError;
    if (!createTestVideo(inputPath, false, &createError)) {
        QSKIP(qPrintable(createError));
    }

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frameSpy(player.get(), &IVideoPlayer::frameReady);
    QSignalSpy finishedSpy(player.get(), &IVideoPlayer::playbackFinished);
    QVERIFY(player->load(inputPath));
    frameSpy.clear();

    player->play();
    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 4000);
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);

    frameSpy.clear();
    player->play();
    QCOMPARE(player->state(), IVideoPlayer::State::Playing);
    QCOMPARE(player->position(), qint64(0));
    QTRY_VERIFY_WITH_TIMEOUT(frameSpy.count() > 0, 3000);
    QVERIFY(!frameSpy.first().at(0).value<QImage>().isNull());
    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 2, 4000);
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);
}

void TestMediaFoundationPipeline::reloadAndCloseStress()
{
    QTemporaryDir dir;
    const QString input = dir.filePath("shutdown.mp4");
    QString error;
    if (!createTestVideo(input, false, &error)) QSKIP(qPrintable(error));
    const QString invalid = dir.filePath("truncated.mp4");
    QFile corrupt(invalid);
    QVERIFY(corrupt.open(QIODevice::WriteOnly));
    QVERIFY(corrupt.write("Truncated recording") > 0);
    corrupt.close();
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 30; ++i) {
        std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
        QVERIFY(player->load(input));
        if (i % 2) player->play();
        player->seek((i % 8) * 100);
        QVERIFY(!player->load(invalid));
        QVERIFY(player->load(input));
        player->seek(500);
        const QPointer<QThread> reader = player->findChild<QThread*>();
        QVERIFY(reader);
        player.reset(); // May still be awaiting its first async decoder sample.
        QVERIFY(reader.isNull());
        QCoreApplication::processEvents();
    }
    const auto elapsedMs = timer.elapsed();
    qInfo() << "30 Media Foundation reload/close cycles (ms):" << elapsedMs;
    if (qEnvironmentVariableIntValue("SNAPTRAY_TEST_MEDIA_PERFORMANCE") == 1)
        QVERIFY(elapsedMs < 15000);
}

QTEST_MAIN(TestMediaFoundationPipeline)
#include "tst_MediaFoundationPipeline.moc"
