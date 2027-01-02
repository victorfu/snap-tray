#include <QtTest/QtTest>

#include <QFileInfo>
#include <QFile>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

#include "MediaFoundationTestVideo.h"
#include "video/IVideoPlayer.h"

class TestMediaFoundationStepping : public QObject
{
    Q_OBJECT

private slots:
    void stepForwardFollowsDecodedFrames_data();
    void stepForwardFollowsDecodedFrames();
    void stepForwardAcrossTimestampGap();
    void playbackPreservesTimestampGap_data();
    void playbackPreservesTimestampGap();
};

void TestMediaFoundationStepping::stepForwardFollowsDecodedFrames_data()
{
    QTest::addColumn<int>("frameRate");
    for (int fps : {10, 15, 24, 30, 60}) {
        QTest::newRow(qPrintable(QString::number(fps) + "fps")) << fps;
    }
}

void TestMediaFoundationStepping::stepForwardFollowsDecodedFrames()
{
    QFETCH(int, frameRate);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString input = dir.filePath("stepping.mp4");
    QString createError;
    if (!createTestVideo(input, false, &createError, frameRate)) {
        QSKIP(qPrintable(createError));
    }

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QSignalSpy finished(player.get(), &IVideoPlayer::playbackFinished);
    QSignalSpy errors(player.get(), &IVideoPlayer::error);
    QVERIFY(player->load(input));
    player->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);

    // Compare stepping against sequential decoding, not nominal FPS arithmetic:
    // native PTS can include fractional milliseconds and irregular intervals.
    QList<qint64> positions{player->position()};
    QList<QImage> images{frames.first().first().value<QImage>()};
    const auto collect = connect(player.get(), &IVideoPlayer::frameReady, player.get(),
                                 [&](const QImage& image) {
        positions.append(player->position());
        images.append(image);
    });
    player->play();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    disconnect(collect);
    QCOMPARE(positions.size(), 10);

    player->pause();
    frames.clear();
    player->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    finished.clear();
    QSignalSpy positionChanges(player.get(), &IVideoPlayer::positionChanged);
    for (int i = 1; i < positions.size(); ++i) {
        frames.clear();
        positionChanges.clear();
        player->stepForward();
        QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
        QCOMPARE(player->position(), positions.at(i));
        QCOMPARE(frames.first().first().value<QImage>(), images.at(i));
        QCOMPARE(player->state(), IVideoPlayer::State::Paused);
        QVERIFY(!positionChanges.isEmpty());
        QCOMPARE(positionChanges.last().first().toLongLong(), positions.at(i));
        QTest::qWait(30);
        QCOMPARE(frames.count(), 1);
    }

    // At EOF, stepping keeps the final image, even with looping enabled.
    player->setLooping(true);
    auto* reader = player->findChild<QThread*>();
    QVERIFY(reader != nullptr);
    QSignalSpy endOfStream(reader, SIGNAL(endOfStream(quint64)));
    QVERIFY(endOfStream.isValid());
    for (int i = 0; i < 2; ++i) {
        frames.clear();
        endOfStream.clear();
        player->stepForward();
        QTRY_COMPARE_WITH_TIMEOUT(endOfStream.count(), 1, 3000);
        QCoreApplication::sendPostedEvents(player.get(), QEvent::MetaCall);
        QCOMPARE(frames.count(), 1);
        QCOMPARE(player->position(), positions.last());
        QCOMPARE(frames.first().first().value<QImage>(), images.last());
        QCOMPARE(player->state(), IVideoPlayer::State::Paused);
        QVERIFY(finished.isEmpty());
    }
    QVERIFY(errors.isEmpty());

    // Playback still restarts after a terminal step.
    frames.clear();
    qint64 firstResumedPosition = -1;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&] {
        if (firstResumedPosition < 0) firstResumedPosition = player->position();
        player->pause();
    });
    player->play();
    QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty(), 3000);
    QCOMPARE(firstResumedPosition, positions.first());
}

void TestMediaFoundationStepping::stepForwardAcrossTimestampGap()
{
    const QString input = QFINDTESTDATA("fixtures/frame-gap.mp4");
    QVERIFY(!input.isEmpty());
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QVERIFY(player->load(input));
    // MF may infer an average FPS from the track duration. Its nominal
    // interval still cannot cross this 200 ms gap in one time-based step.
    QVERIFY(player->frameIntervalMs() > 0);
    QVERIFY(player->frameIntervalMs() < 200);
    player->pause();

    // This fixture has no frame at 1100 ms. Time seeks must still round down.
    player->seek(1100);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(1000));
    QVERIFY(frames.first().first().value<QImage>().pixelColor(32, 32).red() > 180);

    frames.clear();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(1200));
    QVERIFY(frames.first().first().value<QImage>().pixelColor(32, 32).green() > 100);
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);

    frames.clear();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(1300));
}

void TestMediaFoundationStepping::playbackPreservesTimestampGap_data()
{
    QTest::addColumn<float>("rate");
    QTest::newRow("normal") << 1.0f;
    QTest::newRow("slower") << 0.5f;
}

void TestMediaFoundationStepping::playbackPreservesTimestampGap()
{
    QFETCH(float, rate);
    const QString input = QFINDTESTDATA("fixtures/frame-gap.mp4");
    QVERIFY(!input.isEmpty());
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QSignalSpy errors(player.get(), &IVideoPlayer::error);
    QVERIFY(player->load(input));
    player->seek(1000);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    player->setPlaybackRate(rate);
    QElapsedTimer wall;
    qint64 nextFrameAt = -1;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&](const QImage&, qint64 pts) {
        if (pts >= 1200 && nextFrameAt < 0) nextFrameAt = wall.elapsed();
    });
    wall.start();
    player->play();
    QTRY_VERIFY_WITH_TIMEOUT(nextFrameAt >= 0, 3000);
    player->pause();
    // Fixed sleeps after emitting each decoded frame show 1200 immediately,
    // skipping the source gap and making the remix jump ahead with it.
    QVERIFY2(nextFrameAt >= qRound(200 / rate) - 40, qPrintable(QString::number(nextFrameAt)));
    QVERIFY(errors.isEmpty());
}

QTEST_MAIN(TestMediaFoundationStepping)
#include "tst_MediaFoundationStepping.moc"
