#include <QtTest/QtTest>

#include <QFileInfo>
#include <QFile>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

#include "MediaFoundationTestVideo.h"
#include "video/IVideoPlayer.h"

// The reader posts its signal to the player before this direct connection
// runs. Wait without pumping the GUI queue so supersession really races a
// pending callback. Declare the observer before the player to outlive it.
class ReaderNotification : public QObject
{
    Q_OBJECT
public:
    bool watch(IVideoPlayer *player)
    {
        auto *reader = player->findChild<QThread*>();
        return reader && connect(reader, SIGNAL(frameReady(QImage,qint64,quint64)),
                                 this, SLOT(received()), Qt::DirectConnection);
    }

    bool watchEnd(IVideoPlayer *player)
    {
        auto *reader = player->findChild<QThread*>();
        return reader && connect(reader, SIGNAL(endOfStream(quint64)),
                                 this, SLOT(received()), Qt::DirectConnection);
    }

    bool pending() { return m_notifications.tryAcquire(1, 3000); }

private slots:
    void received() { m_notifications.release(); }

private:
    QSemaphore m_notifications;
};

class TestMediaFoundationSeek : public QObject
{
    Q_OBJECT

private slots:
    void queuedStepForward_data();
    void queuedStepForward();
    void queuedStepsStopAtEnd();
    void queuedStepsSuperseded_data();
    void queuedStepsSuperseded();
    void seekSupersedesStepForward();
    void terminalSeekSupersededFromFrameCallback();
    void playingSeekSupersedesQueuedEnd();
    void seekSupersedesQueuedFramesAndResumes();
};

void TestMediaFoundationSeek::queuedStepForward_data()
{
    QTest::addColumn<qint64>("startPosition");
    QTest::addColumn<bool>("delayDelivery");
    QTest::newRow("back-to-back") << qint64(0) << false;
    QTest::newRow("decoded-frame-pending") << qint64(0) << true;
    QTest::newRow("timestamp-gap") << qint64(1000) << false;
    QTest::newRow("timestamp-gap-pending") << qint64(1000) << true;
}

void TestMediaFoundationSeek::queuedStepForward()
{
    QFETCH(qint64, startPosition);
    QFETCH(bool, delayDelivery);
    ReaderNotification decoded;
    const QString input = QFINDTESTDATA("fixtures/frame-gap.mp4");
    QVERIFY(!input.isEmpty());
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QSignalSpy errors(player.get(), &IVideoPlayer::error);
    QVERIFY(player->load(input));
    player->pause();
    player->seek(startPosition);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);

    QVERIFY(decoded.watch(player.get()));
    QList<qint64> positions;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&] {
        positions.append(player->position());
    });
    player->stepForward();
    if (delayDelivery) {
        // A decoded frame waiting in Qt's queue must still count as in flight.
        QVERIFY(decoded.pending());
    }
    player->stepForward();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(positions.size(), 3, 3000);
    const QList<qint64> expected = startPosition == 0
        ? QList<qint64>{100, 200, 300} : QList<qint64>{1200, 1300, 1400};
    QCOMPARE(positions, expected);
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);
    QTest::qWait(50);
    QCOMPARE(positions, expected);

    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(positions.size(), 4, 3000);
    QCOMPARE(positions.last(), expected.last() + 100);
    QVERIFY(errors.isEmpty());
}

void TestMediaFoundationSeek::queuedStepsStopAtEnd()
{
    const QString input = QFINDTESTDATA("fixtures/frame-gap.mp4");
    QVERIFY(!input.isEmpty());
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QSignalSpy finished(player.get(), &IVideoPlayer::playbackFinished);
    QVERIFY(player->load(input));
    player->pause();
    player->setLooping(true);
    player->seek(1900);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    auto* reader = player->findChild<QThread*>();
    QVERIFY(reader != nullptr);
    QSignalSpy endOfStream(reader, SIGNAL(endOfStream(quint64)));
    QVERIFY(endOfStream.isValid());

    frames.clear();
    for (int i = 0; i < 5; ++i) player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(endOfStream.count(), 1, 3000);
    QCoreApplication::sendPostedEvents(player.get(), QEvent::MetaCall);
    QCOMPARE(player->position(), qint64(2000));
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);
    // One next frame and one terminal fallback, regardless of the extra presses.
    QCOMPARE(frames.count(), 2);
    QTest::qWait(50);
    QCOMPARE(frames.count(), 2);
    QCOMPARE(endOfStream.count(), 1);
    QVERIFY(finished.isEmpty());

    frames.clear();
    player->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    frames.clear();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(100));
}

void TestMediaFoundationSeek::queuedStepsSuperseded_data()
{
    QTest::addColumn<QString>("action");
    QTest::addColumn<bool>("fromFrameCallback");
    for (const QString& action : {QStringLiteral("seek"), QStringLiteral("stop"),
                                  QStringLiteral("reload")}) {
        QTest::addRow("%s-pending", qPrintable(action)) << action << false;
        QTest::addRow("%s-from-frame", qPrintable(action)) << action << true;
    }
}

void TestMediaFoundationSeek::queuedStepsSuperseded()
{
    QFETCH(QString, action);
    QFETCH(bool, fromFrameCallback);
    ReaderNotification decoded;
    const QString input = QFINDTESTDATA("fixtures/frame-gap.mp4");
    QVERIFY(!input.isEmpty());
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QVERIFY(player->load(input));
    player->pause();
    player->seek(0);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    frames.clear();

    QVERIFY(decoded.watch(player.get()));
    const auto supersede = [&] {
        if (action == QStringLiteral("seek")) player->seek(550);
        else if (action == QStringLiteral("stop")) player->stop();
        else QVERIFY(player->load(input));
    };
    bool superseded = false;
    if (fromFrameCallback) {
        connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&] {
            if (!superseded) {
                superseded = true;
                supersede();
            }
        });
    }
    for (int i = 0; i < 3; ++i) player->stepForward();
    if (!fromFrameCallback) {
        QVERIFY(decoded.pending());
        supersede();
    }
    const int expectedFrames = fromFrameCallback ? 2 : 1;
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), expectedFrames, 3000);
    const qint64 targetPosition = action == QStringLiteral("seek") ? 500 : 0;
    QCOMPARE(player->position(), targetPosition);
    QTest::qWait(100);
    QCOMPARE(frames.count(), expectedFrames);

    frames.clear();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), targetPosition + 100);
    QTest::qWait(50);
    QCOMPARE(frames.count(), 1);
}

void TestMediaFoundationSeek::seekSupersedesStepForward()
{
    QTemporaryDir dir;
    ReaderNotification decoded, resumed;
    const QString input = dir.filePath("superseded-step.mp4");
    QString createError;
    if (!createTestVideo(input, false, &createError)) QSKIP(qPrintable(createError));
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    QVERIFY(player->load(input));
    player->seek(200);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);

    frames.clear();
    QVERIFY(decoded.watch(player.get()));
    player->stepForward();
    QVERIFY(decoded.pending());
    player->seek(550);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(500));
    QTest::qWait(150);
    QCOMPARE(frames.count(), 1);

    frames.clear();
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(600));
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);

    frames.clear();
    QVERIFY(resumed.watch(player.get()));
    player->play();
    QVERIFY(resumed.pending());
    player->stepForward();
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(700));
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);
    QTest::qWait(150);
    QCOMPARE(frames.count(), 1);
}

void TestMediaFoundationSeek::terminalSeekSupersededFromFrameCallback()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString input = dir.filePath("superseded-terminal-seek.mp4");
    QString error;
    if (!createTestVideo(input, false, &error)) QSKIP(qPrintable(error));

    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player != nullptr);
    QVERIFY(player->load(input));
    player->pause();
    QSignalSpy finished(player.get(), &IVideoPlayer::playbackFinished);
    QList<qint64> positions;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&] {
        positions.append(player->position());
        if (positions.size() == 1) {
            // Supersede the terminal seek before its queued EOS is dispatched.
            player->seek(550);
        }
    });
    player->seek(950);
    QTRY_COMPARE_WITH_TIMEOUT(positions.size(), 2, 3000);
    QCOMPARE(positions.at(0), qint64(900));
    QCOMPARE(positions.at(1), qint64(500));
    QCOMPARE(player->state(), IVideoPlayer::State::Paused);
    QCOMPARE(finished.count(), 0);

    player->play();
    QTRY_VERIFY_WITH_TIMEOUT(positions.size() >= 3, 3000);
    QCOMPARE(positions.at(2), qint64(600));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 4000);
    QCOMPARE(player->state(), IVideoPlayer::State::Stopped);
}

void TestMediaFoundationSeek::playingSeekSupersedesQueuedEnd()
{
    ReaderNotification end;
    QTemporaryDir dir;
    QString error;
    const QString input = dir.filePath("queued-end.mp4");
    if (!createTestVideo(input, false, &error)) QSKIP(qPrintable(error));
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player->load(input));
    QVERIFY(end.watchEnd(player.get()));
    player->setLooping(false);
    player->play();
    player->seek(player->duration() - 100);
    // Wait for EOF without dispatching its queued signal to the player.
    QVERIFY(end.pending());
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    player->seek(300);
    QTRY_VERIFY_WITH_TIMEOUT(frames.count() >= 2, 3000);
}

void TestMediaFoundationSeek::seekSupersedesQueuedFramesAndResumes()
{
    QTemporaryDir dir;
    QString error;
    const QString input = dir.filePath("queued-seek.mp4");
    if (!createTestVideo(input, false, &error)) QSKIP(qPrintable(error));
    std::unique_ptr<IVideoPlayer> player(IVideoPlayer::create());
    QVERIFY(player->load(input));
    player->pause();
    // Let the old preview reach Qt's event queue without dispatching it.
    QThread::msleep(150);
    QSignalSpy frames(player.get(), &IVideoPlayer::frameReady);
    player->seek(550);
    QTRY_COMPARE_WITH_TIMEOUT(frames.count(), 1, 3000);
    QCOMPARE(player->position(), qint64(500));
    QTest::qWait(150);
    QCOMPARE(frames.count(), 1);
    frames.clear();
    qint64 firstResumedPosition = -1;
    connect(player.get(), &IVideoPlayer::frameReady, player.get(), [&] {
        if (firstResumedPosition < 0) firstResumedPosition = player->position();
    });
    player->play();
    QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty(), 3000);
    QCOMPARE(firstResumedPosition, qint64(600));
}

QTEST_MAIN(TestMediaFoundationSeek)
#include "tst_MediaFoundationSeek.moc"
