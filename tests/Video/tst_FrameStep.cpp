#include "video/IVideoPlayer.h"
#include <QtTest>
#include <memory>

class TestFrameStep : public QObject
{
    Q_OBJECT

private slots:
    void stepAcrossTimestampGap()
    {
        std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
        QVERIFY(player);
        QSignalSpy loaded(player.get(), &IVideoPlayer::mediaLoaded);
        QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
        QVERIFY(player->load(QFINDTESTDATA("fixtures/frame-gap.mp4")));
        QTRY_VERIFY(!loaded.isEmpty());
        player->pause();
        player->seek(1050); // Inside the 200 ms red frame.
        player->stepForward();
        QTRY_COMPARE(player->position(), 1200);
        QTRY_VERIFY(!frames.isEmpty() && frames.last().at(1).toLongLong() == 1200);
        const auto image = frames.last().at(0).value<QImage>();
        QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(32, 32).green() > 100);
        QCOMPARE(player->state(), IVideoPlayer::State::Paused);

        player->stepForward();
        player->stepForward();
        QTRY_COMPARE(player->position(), 1400);
    }
};

QTEST_MAIN(TestFrameStep)
#include "tst_FrameStep.moc"
