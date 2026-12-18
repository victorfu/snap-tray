#include "sync/CPacePairing.h"
#include "sync/SyncService.h"

#include <QSignalSpy>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUdpSocket>
#include <QtTest>

#include <memory>

using namespace SnapTray::Sync;

Q_DECLARE_METATYPE(SnapTray::Sync::PairingError)
Q_DECLARE_METATYPE(SnapTray::Sync::SendError)
Q_DECLARE_METATYPE(SnapTray::Sync::IncomingRequest)
Q_DECLARE_METATYPE(SnapTray::Sync::ReceivedImage)

namespace {
constexpr int kTimeoutMs = 15000;

quint16 freeUdpPort()
{
    QUdpSocket socket;
    socket.bind(QHostAddress::AnyIPv4, 0);
    return socket.localPort();
}

QImage testImage(const QColor& color, const QSize& size = QSize(320, 200))
{
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    for (int x = 0; x < size.width(); x += 7) {
        image.setPixelColor(x, x % size.height(), Qt::black);  // not a flat fill
    }
    return image;
}

const QHostAddress kLoopback(QHostAddress::LocalHost);
} // namespace

class tst_SyncService : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void pairsAndSyncsBothWays();
    void wrongCodeIsRejectedAndCounted();
    void joiningRefusedWhenAlreadyGrouped();
    void eachAnsweredGuessCountsEvenWithoutATag();
    void nearbySendAcceptedAndDeclined();
    void nearbySendRefusedWhenNotReceiving();
    void removedDeviceLeavesGroup();
    void groupSurvivesRestart();

private:
    std::unique_ptr<SyncService> makeService(QTemporaryDir& dir);
    void pair();
    bool waitOnline(SyncService& service, int count);

    QTemporaryDir m_dirA;
    QTemporaryDir m_dirB;
    quint16 m_portA = 0;
    quint16 m_portB = 0;
    std::unique_ptr<SyncService> m_a;
    std::unique_ptr<SyncService> m_b;
};

void tst_SyncService::initTestCase()
{
    qRegisterMetaType<PairingError>();
    qRegisterMetaType<SendError>();
    qRegisterMetaType<IncomingRequest>();
    qRegisterMetaType<ReceivedImage>();
}

std::unique_ptr<SyncService> tst_SyncService::makeService(QTemporaryDir& dir)
{
    SyncServiceConfig config;
    config.storeDirectory = dir.path();
    config.tcpPort = 0;
    config.discoveryPort = &dir == &m_dirA ? m_portA : m_portB;
    config.announcePorts = {m_portA, m_portB};
    config.subnetScan = false;
    return std::make_unique<SyncService>(config);
}

void tst_SyncService::init()
{
    QVERIFY(m_dirA.isValid() && m_dirB.isValid());
    QDir(m_dirA.path()).removeRecursively();
    QDir(m_dirB.path()).removeRecursively();
    m_portA = freeUdpPort();
    m_portB = freeUdpPort();
    m_a = makeService(m_dirA);
    m_b = makeService(m_dirB);
    QVERIFY(m_a->start(QStringLiteral("Desk")));
    QVERIFY(m_b->start(QStringLiteral("Laptop")));
}

void tst_SyncService::cleanup()
{
    m_a.reset();
    m_b.reset();
}

bool tst_SyncService::waitOnline(SyncService& service, int count)
{
    return QTest::qWaitFor([&] { return service.onlineDeviceCount() == count; }, kTimeoutMs);
}

void tst_SyncService::pair()
{
    QSignalSpy addFinished(m_a.get(), &SyncService::pairingFinished);
    QSignalSpy joinFinished(m_b.get(), &SyncService::pairingFinished);
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    QVERIFY(m_a->addDevice(*code));
    m_a->connectToAddress(kLoopback);  // unicast probe; CI runners may drop multicast
    QTRY_COMPARE_WITH_TIMEOUT(addFinished.size(), 1, kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(joinFinished.size(), 1, kTimeoutMs);
    QVERIFY(addFinished.first().at(0).toBool());
    QVERIFY(joinFinished.first().at(0).toBool());
    QCOMPARE(addFinished.first().at(1).toString(), QStringLiteral("Laptop"));
    QCOMPARE(joinFinished.first().at(1).toString(), QStringLiteral("Desk"));
    QVERIFY(!m_b->isJoining());
}

void tst_SyncService::pairsAndSyncsBothWays()
{
    pair();
    QCOMPARE(m_a->devices().size(), 2);
    QCOMPARE(m_b->devices().size(), 2);
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));

    QSignalSpy received(m_b.get(), &SyncService::imageReceived);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    const QImage image = testImage(Qt::red);
    QCOMPARE(m_a->sendToOwnDevices(image), 1);
    QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, kTimeoutMs);
    const auto got = received.first().at(0).value<ReceivedImage>();
    QVERIFY(got.fromOwnDevice);
    QCOMPARE(got.senderName, QStringLiteral("Desk"));
    QCOMPARE(got.image.convertToFormat(QImage::Format_ARGB32), image);
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(sent.first().at(1).toBool());

    // A large image exercises chunking and flow control.
    QSignalSpy receivedByA(m_a.get(), &SyncService::imageReceived);
    QImage large(2400, 1600, QImage::Format_ARGB32);
    for (int y = 0; y < large.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(large.scanLine(y));
        for (int x = 0; x < large.width(); ++x) {
            line[x] = qRgba((x * 7 + y) & 0xff, (x ^ y) & 0xff, (y * 3) & 0xff, 255);
        }
    }
    QCOMPARE(m_b->sendToOwnDevices(large), 1);
    QTRY_COMPARE_WITH_TIMEOUT(receivedByA.size(), 1, kTimeoutMs * 2);
    QCOMPARE(receivedByA.first().at(0).value<ReceivedImage>().image.convertToFormat(QImage::Format_ARGB32), large);
}

void tst_SyncService::wrongCodeIsRejectedAndCounted()
{
    QSignalSpy addFinished(m_a.get(), &SyncService::pairingFinished);
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    const QString wrong = *code == QStringLiteral("000000") ? QStringLiteral("000001") : QStringLiteral("000000");
    QVERIFY(m_a->addDevice(wrong));
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(addFinished.size(), 1, kTimeoutMs);
    QVERIFY(!addFinished.first().at(0).toBool());
    QCOMPARE(addFinished.first().at(2).value<PairingError>(), PairingError::WrongCode);
    QVERIFY(m_b->isJoining());  // one wrong guess does not end the window
    QCOMPARE(m_a->devices().size(), 1);
    QCOMPARE(m_b->devices().size(), 1);
}

void tst_SyncService::eachAnsweredGuessCountsEvenWithoutATag()
{
    // A guesser that reads our reply and hangs up must learn nothing it could
    // check offline, and must still use up one of the code's guesses.
    QSignalSpy joinFinished(m_b.get(), &SyncService::pairingFinished);
    QVERIFY(m_b->startJoining().has_value());
    for (int attempt = 0; attempt < kMaxPairingAttempts; ++attempt) {
        QTcpSocket socket;
        socket.connectToHost(kLoopback, m_b->tcpPort());
        QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
        CPacePairing guess(PairingRole::Initiator, QByteArrayLiteral("000000"), Crypto::randomBytes(16));
        socket.write(encodePreamble(SessionMode::Pairing) + frame(guess.share()));
        FrameReader reader;
        std::optional<QByteArray> reply;
        QDeadlineTimer deadline(kTimeoutMs);
        // The service runs on this thread: keep its event loop turning.
        while (!reply && !deadline.hasExpired()) {
            QTest::qWait(20);
            reader.append(socket.readAll());
            reply = reader.next();
        }
        QVERIFY(reply.has_value());
        QCOMPARE(reply->size(), kKeySize);  // the responder's share only, no tag
        socket.abort();
    }
    QTRY_COMPARE_WITH_TIMEOUT(joinFinished.size(), 1, kTimeoutMs);
    QVERIFY(!joinFinished.first().at(0).toBool());
    QCOMPARE(joinFinished.first().at(2).value<PairingError>(), PairingError::TooManyAttempts);
    QVERIFY(!m_b->isJoining());
}

void tst_SyncService::joiningRefusedWhenAlreadyGrouped()
{
    pair();
    PairingError error = PairingError::None;
    QVERIFY(!m_a->startJoining(&error).has_value());
    QCOMPARE(error, PairingError::AlreadyGrouped);
}

void tst_SyncService::nearbySendAcceptedAndDeclined()
{
    m_b->setReceiveMode(10);
    QVERIFY(m_b->isReceiving());
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(m_a->nearbyReceivers().size(), 1, kTimeoutMs);
    const NearbyReceiver receiver = m_a->nearbyReceivers().first();
    QCOMPARE(receiver.name, QStringLiteral("Laptop"));
    QCOMPARE(receiver.fingerprint, m_b->selfFingerprint());

    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy received(m_b.get(), &SyncService::imageReceived);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    QVERIFY(m_a->sendToNearby(receiver.id, testImage(Qt::blue)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);
    const auto request = requests.first().at(0).value<IncomingRequest>();
    QCOMPARE(request.senderName, QStringLiteral("Desk"));
    QCOMPARE(request.fingerprint, m_a->selfFingerprint());
    QVERIFY(!request.thumbnail.isNull());
    m_b->respondToIncoming(request.id, true);
    QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, kTimeoutMs);
    QVERIFY(!received.first().at(0).value<ReceivedImage>().fromOwnDevice);
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(sent.first().at(1).toBool());

    QVERIFY(m_a->sendToNearby(receiver.id, testImage(Qt::green)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 2, kTimeoutMs);
    m_b->respondToIncoming(requests.at(1).at(0).value<IncomingRequest>().id, false);
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 2, kTimeoutMs);
    QVERIFY(!sent.at(1).at(1).toBool());
    QCOMPARE(sent.at(1).at(2).value<SendError>(), SendError::Rejected);
    QCOMPARE(received.size(), 1);
}

void tst_SyncService::nearbySendRefusedWhenNotReceiving()
{
    m_b->setReceiveMode(10);
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(m_a->nearbyReceivers().size(), 1, kTimeoutMs);
    const QString id = m_a->nearbyReceivers().first().id;
    m_b->setReceiveMode(0);

    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    QVERIFY(m_a->sendToNearby(id, testImage(Qt::yellow)));
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(!sent.first().at(1).toBool());
    QCOMPARE(requests.size(), 0);
}

void tst_SyncService::removedDeviceLeavesGroup()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QSignalSpy removed(m_b.get(), &SyncService::removedFromGroup);
    QVERIFY(m_a->removeDevice(m_b->deviceId()));
    QCOMPARE(m_a->devices().size(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(removed.size(), 1, kTimeoutMs);
    QCOMPARE(m_b->devices().size(), 1);
    QVERIFY(!m_b->hasOtherDevices());
}

void tst_SyncService::groupSurvivesRestart()
{
    pair();
    const QByteArray idA = m_a->deviceId();
    m_a.reset();
    m_a = makeService(m_dirA);
    QVERIFY(m_a->start(QStringLiteral("Desk")));
    QCOMPARE(m_a->deviceId(), idA);
    QCOMPARE(m_a->devices().size(), 2);
    // The last-known address lets the devices reconnect without discovery.
    m_a->refresh();
    QVERIFY(waitOnline(*m_a, 1));
}

QTEST_GUILESS_MAIN(tst_SyncService)
#include "tst_SyncService.moc"
