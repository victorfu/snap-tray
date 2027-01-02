#include "sync/CPacePairing.h"
#include "sync/NoiseHandshake.h"
#include "sync/SyncImageCodec.h"
#include "sync/SyncService.h"
#include "sync/SyncSession.h"
#include "sync/SyncStore.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QNetworkDatagram>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUdpSocket>
#include <QtTest>

#include <memory>
#include <tuple>

using namespace SnapTray::Sync;

Q_DECLARE_METATYPE(SnapTray::Sync::PairingError)
Q_DECLARE_METATYPE(SnapTray::Sync::SendError)
Q_DECLARE_METATYPE(SnapTray::Sync::IncomingRequest)
Q_DECLARE_METATYPE(SnapTray::Sync::ReceivedImage)

namespace {
constexpr int kTimeoutMs = 15000;

// Two distinct free UDP ports. Both sockets stay bound until both numbers are
// known, so the two services can never be handed the same port (their bind
// shares the address, so a clash would not fail and would mix their traffic).
QPair<quint16, quint16> twoFreeUdpPorts()
{
    QUdpSocket first;
    QUdpSocket second;
    first.bind(QHostAddress::AnyIPv4, 0);
    second.bind(QHostAddress::AnyIPv4, 0);
    return {first.localPort(), second.localPort()};
}

// Keep the event loop turning (the services run on this thread) until a
// frame arrives or the socket closes.
std::optional<QByteArray> readFrame(QTcpSocket& socket, FrameReader& reader, int timeoutMs)
{
    QDeadlineTimer deadline(timeoutMs);
    while (!deadline.hasExpired()) {
        reader.append(socket.readAll());
        if (auto frame = reader.next()) {
            return frame;
        }
        if (socket.state() == QAbstractSocket::UnconnectedState) {
            return std::nullopt;
        }
        QTest::qWait(10);
    }
    return std::nullopt;
}

// A hand-driven nearby sender (Noise_XX), so tests can do what a modified
// client could: send chunks before Accept, too many chunks, a wrong SHA.
class RawSender
{
public:
    bool connect(quint16 port)
    {
        m_socket.connectToHost(QHostAddress(QHostAddress::LocalHost), port);
        if (!QTest::qWaitFor([&] { return m_socket.state() == QAbstractSocket::ConnectedState; }, kTimeoutMs)) {
            return false;
        }
        m_noise = std::make_unique<NoiseHandshake>(NoisePattern::XX, NoiseRole::Initiator, KeyPair::generate(),
                                                   std::nullopt, noisePrologue(SessionMode::Send));
        const auto first = m_noise->writeMessage();
        m_socket.write(encodePreamble(SessionMode::Send) + frame(*first));
        const auto reply = readFrame(m_socket, m_reader, kTimeoutMs);
        if (!reply || !m_noise->readMessage(*reply)) {
            return false;
        }
        const auto last = m_noise->writeMessage();
        if (!last) {
            return false;
        }
        m_socket.write(frame(*last));
        m_ciphers = m_noise->split();
        return true;
    }

    void send(MessageType type, QByteArrayView body)
    {
        const auto ciphertext = m_ciphers->send.encryptWithAd({}, encodeRawMessage(type, body));
        m_socket.write(frame(*ciphertext));
    }
    void send(MessageType type, const QCborMap& body) { send(type, QByteArrayView(body.toCborValue().toCbor())); }

    // The next message other than keep-alives.
    std::optional<Message> receive(int timeoutMs = kTimeoutMs)
    {
        QDeadlineTimer deadline(timeoutMs);
        while (!deadline.hasExpired()) {
            const auto bytes = readFrame(m_socket, m_reader, int(deadline.remainingTime()));
            if (!bytes) {
                return std::nullopt;
            }
            const auto plain = m_ciphers->receive.decryptWithAd({}, *bytes);
            const auto message = plain ? decodeMessage(*plain) : std::nullopt;
            if (message && message->type != MessageType::Ping && message->type != MessageType::Pong) {
                return message;
            }
        }
        return std::nullopt;
    }

    // The next message of any kind, keep-alives included.
    std::optional<Message> receiveAny(int timeoutMs)
    {
        const auto bytes = readFrame(m_socket, m_reader, timeoutMs);
        const auto plain = bytes ? m_ciphers->receive.decryptWithAd({}, *bytes) : std::nullopt;
        return plain ? decodeMessage(*plain) : std::nullopt;
    }

    // A frame that is not valid ciphertext, as from a tampering middlebox.
    void sendGarbageFrame() { m_socket.write(frame(Crypto::randomBytes(48))); }
    bool isConnected() const { return m_socket.state() == QAbstractSocket::ConnectedState; }

    bool waitClosed(int timeoutMs = kTimeoutMs)
    {
        return QTest::qWaitFor(
            [&] {
                m_socket.readAll();
                return m_socket.state() == QAbstractSocket::UnconnectedState;
            },
            timeoutMs);
    }

    static QCborMap offer(const QByteArray& id, const QByteArray& png, const QByteArray& sha)
    {
        QCborMap map;
        map[0] = id;
        map[1] = qint64(png.size());
        map[2] = sha;
        map[3] = 16;
        map[4] = 16;
        map[6] = QStringLiteral("Mallory");
        return map;
    }

private:
    QTcpSocket m_socket;
    FrameReader m_reader;
    std::unique_ptr<NoiseHandshake> m_noise;
    std::optional<NoiseHandshake::TransportCiphers> m_ciphers;
};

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

    void pairUsingAddress();
    void pairsAndSyncsBothWays();
    void oneReportPerSendAcrossDevices();
    void pendingSendEndsBeforeRestart();
    void pendingReceiveEndsBeforeRestart();
    void wrongCodeIsRejectedAndCounted();
    void joiningRefusedWhenAlreadyGrouped();
    void eachAnsweredGuessCountsEvenWithoutATag();
    void nearbySendAcceptedAndDeclined();
    void nearbySendRefusedWhenNotReceiving();
    void removedDeviceLeavesGroup();
    void groupSurvivesRestart();
    void pairingResponderClosedWhenJoiningRestarts();
    void receiverAnnouncementsAreBounded();
    void receiverDiscoveryFallback_data()
    {
        QTest::addColumn<bool>("multicast");
        QTest::newRow("known-unicast-receiver") << false;
        QTest::newRow("recent-multicast-announcement") << true;
    }
    void receiverDiscoveryFallback()
    {
        QFETCH(bool, multicast);
        QUdpSocket receiver;
        QVERIFY(receiver.bind(kLoopback, 0));
        m_a.reset();
        const ReceiverBeacon first{QStringLiteral("First"), KeyPair::generate().publicKey, 4242};
        const ReceiverBeacon second{QStringLiteral("Second"), KeyPair::generate().publicKey, 4243};
        int scans = 0;
        SyncServiceConfig config;
        config.storeDirectory = m_dirA.path();
        config.tcpPort = 0;
        config.discoveryPort = m_portA;
        config.announcePorts = {m_portA};
        // Only the fallback can reach the second receiver. Keep it on loopback.
        config.subnetScanOverride = [&](const QByteArray& probe) {
            ++scans;
            QCOMPARE(probe, Discovery::encodeProbe(kProbeGroup | kProbeReceivers));
            receiver.writeDatagram(Discovery::encodeReceiverBeacon(second), kLoopback, m_portA);
        };
        SyncService service(config);
        QVERIFY(service.start(QStringLiteral("Desk")));
        const auto announcement = Discovery::encodeReceiverBeacon(first);
        if (multicast) {
            auto* discovery = service.findChild<SyncDiscovery*>();
            QVERIFY(discovery);
            discovery->datagramReceived(*Discovery::parse(announcement), kLoopback, receiver.localPort(), true);
        }
        receiver.writeDatagram(announcement, kLoopback, m_portA);
        QTRY_COMPARE(service.nearbyReceivers().size(), 1);
        service.refresh();
        if (multicast) {
            // Allow both startup and refresh to evaluate the delayed fallback.
            QTest::qWait(2000);
        } else {
            QTRY_COMPARE(service.nearbyReceivers().size(), 2);
        }
        QCOMPARE(scans, multicast ? 0 : 1);
        QCOMPARE(service.nearbyReceivers().size(), multicast ? 1 : 2);
    }
    void unicastReceiverGetsRefreshed()
    {
        QUdpSocket receiver;
        QVERIFY(receiver.bind(QHostAddress::LocalHost, 0));
        ReceiverBeacon beacon{QStringLiteral("Receiver"), KeyPair::generate().publicKey, 4242};
        const auto announcement = Discovery::encodeReceiverBeacon(beacon);
        receiver.writeDatagram(announcement, kLoopback, m_portA);
        QTRY_COMPARE(m_a->nearbyReceivers().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(receiver.hasPendingDatagrams(), 8000);
        const auto request = receiver.receiveDatagram();
        QCOMPARE(request.data(), Discovery::encodeProbe(kProbeReceivers));
        receiver.writeDatagram(announcement, kLoopback, m_portA);
        QTest::qWait(6500);
        QCOMPARE(m_a->nearbyReceivers().size(), 1);
    }
    void pendingRequestClosedWhenReceiveModeEnds();
    void chunksBeforeAcceptCloseTheSession();
    void oversizedOfferIsRejected();
    void damagedPictureIsReported();
    void tooManyChunksCloseAndReport();
    void strangerSessionsAreCapped();
    void idleStrangerIsClosedUnlessWaitingForTheUser();
    void fourthOfferFromOneHostIsBusy();
    void tamperedFrameClosesTheSession();
    void removedDeviceIsLockedOut();
    void cancelledAddDoesNotPair();
    void cancelAfterGroupOfferIsRefused();
    void wrongTagGetsNoConfirmation();
    void nearbySendToAnImpostorFails();
    void replayedMemberHandshakeIsNotOnline();
    void silentConnectionsAreDropped();
    void pairedDevicesStayOnlineWhileIdle();
    void unansweredKeepAlivesExpire();
    void closeStopsBufferedMessagesWhileReplyDrains();
    void strangersGetNoKeepAliveAnswers();
    void messagesOfTheWrongKindAreIgnored();
    void requestEndsWhenReceiveModeRunsOut();
    void expiredCodeIsRefused();
    void dialToAWrongAddressDoesNotBlockReconnecting();
    void parallelMemberDialRetiresPendingAttempt();
    void closingMemberIsNotASendTarget();
    void memberRedialReplacesHalfOpenConnection_data()
    {
        QTest::addColumn<bool>("smallerIdCalls");
        QTest::addColumn<bool>("staleIsRecent");
        QTest::addColumn<bool>("replaced");
        QTest::newRow("smaller-id-redials") << true << true << true;
        QTest::newRow("larger-id-redials") << false << false << true;
        // Could still be both sides dialling at once, so the id decides.
        QTest::newRow("larger-id-dials-at-once") << false << true << false;
    }
    void memberRedialReplacesHalfOpenConnection()
    {
        QFETCH(bool, smallerIdCalls);
        QFETCH(bool, staleIsRecent);
        QFETCH(bool, replaced);
        pair();
        QVERIFY(waitOnline(*m_a, 1));
        QVERIFY(waitOnline(*m_b, 1));
        const bool aHasSmallerId = m_a->deviceId() < m_b->deviceId();
        auto* caller = aHasSmallerId == smallerIdCalls ? m_a.get() : m_b.get();
        auto* peer = caller == m_a.get() ? m_b.get() : m_a.get();
        // Simulate a lost disconnect notification on the answering side.
        auto member = [](SyncService* service) -> SyncSession* {
            for (auto* session : service->findChildren<SyncSession*>())
                if (session->mode() == SessionMode::Member && session->isEstablished()
                    && !session->isFinished()) return session;
            return nullptr;
        };
        // The smaller id dialled the stale connection, whichever side paired.
        const bool staleIsOutbound = !smallerIdCalls;
        if (member(peer) && member(peer)->isInitiator() != staleIsOutbound) {
            member(peer)->close();
            QTRY_VERIFY(!member(caller) && !member(peer));
            auto* dialler = staleIsOutbound ? peer : caller;
            dialler->connectToAddress(kLoopback, (staleIsOutbound ? caller : peer)->tcpPort());
        }
        QTRY_VERIFY(member(caller) && member(peer) && member(peer)->isInitiator() == staleIsOutbound);
        QPointer<SyncSession> stale = member(peer);
        auto* socket = stale->findChild<QTcpSocket*>();
        QVERIFY(socket);
        QVERIFY(QObject::disconnect(socket, nullptr, stale.data(), nullptr));
        member(caller)->close();
        QTRY_VERIFY(!member(caller));
        if (!staleIsRecent) {
            constexpr int kShortHandshakeMs = 1000;
            SyncSession::setTimeoutsForTesting(kShortHandshakeMs, SyncSession::kKeepAliveIntervalMs,
                                               SyncSession::kIdleTimeoutMs);
            QTest::qWait(kShortHandshakeMs + 200);
        }
        QSignalSpy callerChanged(caller, &SyncService::devicesChanged);
        caller->connectToAddress(kLoopback, peer->tcpPort());
        if (!replaced) {
            QTRY_VERIFY(!callerChanged.isEmpty() && !member(caller));
            QCOMPARE(member(peer), stale.data());
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(member(peer) && member(peer) != stale, 4000);
        QVERIFY(waitOnline(*caller, 1));
        QSignalSpy sent(peer, &SyncService::sendFinished);
        QCOMPARE(peer->sendToOwnDevices(testImage(Qt::green)), 1);
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
        QVERIFY(sent.first().at(1).toBool());
    }
    void onlyOwnDevicesMayReachTheClipboard();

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
    std::tie(m_portA, m_portB) = twoFreeUdpPorts();
    m_a = makeService(m_dirA);
    m_b = makeService(m_dirB);
    QVERIFY(m_a->start(QStringLiteral("Desk")));
    QVERIFY(m_b->start(QStringLiteral("Laptop")));
}

void tst_SyncService::cleanup()
{
    SyncService::setStrangerIdleMsForTesting(0);
    SyncSession::setTimeoutsForTesting(SyncSession::kHandshakeTimeoutMs, SyncSession::kKeepAliveIntervalMs,
                                       SyncSession::kIdleTimeoutMs);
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

void tst_SyncService::pairUsingAddress()
{
    QSignalSpy finished(m_a.get(), &SyncService::pairingFinished);
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    QVERIFY(m_a->addDevice(*code, kLoopback));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
    QVERIFY(finished.first().at(0).toBool());
    QCOMPARE(finished.first().at(1).toString(), QStringLiteral("Laptop"));
}

void tst_SyncService::pendingSendEndsBeforeRestart()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QSignalSpy transfers(m_a.get(), &SyncService::sendFinished);
    QSignalSpy reports(m_a.get(), &SyncService::sendCompleted);
    QCOMPARE(m_a->sendToOwnDevices(testImage(Qt::blue)), 1);
    // No event loop turn between sending, stopping and starting again.
    m_a->stop();
    QCOMPARE(transfers.size(), 1);
    QCOMPARE(reports.size(), 1);
    QVERIFY(!transfers.first().at(1).toBool());
    QVERIFY(m_a->start(QStringLiteral("Desk")));
    QVERIFY(waitOnline(*m_a, 1));
    QCOMPARE(transfers.size(), 1);
    QCOMPARE(reports.size(), 1);
}

void tst_SyncService::oneReportPerSendAcrossDevices()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SyncServiceConfig config;
    config.storeDirectory = dir.path();
    config.tcpPort = 0;
    config.discoveryPort = 0;
    config.announcePorts = {m_portA, m_portB};
    config.subnetScan = false;
    QList<QList<SendResult>> reports;
    SyncService sender(config);
    QVERIFY(sender.start(QStringLiteral("Sender")));
    for (auto* receiver : {m_a.get(), m_b.get()}) {
        QSignalSpy paired(&sender, &SyncService::pairingFinished);
        const auto code = receiver->startJoining();
        QVERIFY(code);
        QVERIFY(sender.addDevice(*code, kLoopback));
        QTRY_COMPARE_WITH_TIMEOUT(paired.size(), 1, kTimeoutMs);
        QVERIFY(paired.first().first().toBool());
    }
    QVERIFY(waitOnline(sender, 2));

    connect(&sender, &SyncService::sendCompleted, this, [&](const QList<SendResult>& results) {
        reports.append(results);
    });
    QSignalSpy transfers(&sender, &SyncService::sendFinished);
    // Interleaved preparation failures must not be grouped with successful deliveries.
    QCOMPARE(sender.sendToOwnDevices(testImage(Qt::cyan)), 2);
    QCOMPARE(sender.sendToOwnDevices(QImage()), 2);
    QTRY_COMPARE_WITH_TIMEOUT(reports.size(), 2, kTimeoutMs);
    QCOMPARE(transfers.count(), 4);
    QSet<SendError> outcomes;
    for (const auto& report : reports) {
        QCOMPARE(report.size(), 2);
        QCOMPARE(report[0].error, report[1].error);
        QVERIFY(report[0].target != report[1].target);
        outcomes.insert(report[0].error);
    }
    QCOMPARE(outcomes, QSet<SendError>({SendError::None, SendError::EncodingFailed}));

    // Disconnect one recipient during preparation. The other still receives the picture.
    QCOMPARE(sender.sendToOwnDevices(testImage(Qt::green)), 2);
    m_b->stop();
    QTRY_COMPARE_WITH_TIMEOUT(reports.size(), 3, kTimeoutMs);
    const auto& partial = reports.last();
    QCOMPARE(partial.size(), 2);
    for (const auto& result : partial) {
        if (result.target == QStringLiteral("Desk")) QCOMPARE(result.error, SendError::None);
        else {
            QCOMPARE(result.target, QStringLiteral("Laptop"));
            QVERIFY(result.error != SendError::None);
        }
    }
    QCOMPARE(transfers.count(), 6);
}

void tst_SyncService::pendingReceiveEndsBeforeRestart()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    QSignalSpy received(m_b.get(), &SyncService::imageReceived);
    // Restart on the first queued decoder event, before finished is delivered.
    struct RestartOnDecode : QObject {
        SyncService* receiver = nullptr;
        bool restarted = false;
        bool finished = false;
        bool eventFilter(QObject* object, QEvent* event) override
        {
            if (restarted || event->type() != QEvent::FutureCallOut || object->parent() != receiver)
                return false;
            auto* watcher = qobject_cast<QFutureWatcherBase*>(object);
            if (!watcher) return false;
            connect(watcher, &QFutureWatcherBase::finished, this, [this] { finished = true; });
            receiver->stop();
            restarted = receiver->start(QStringLiteral("Laptop"));
            return false;
        }
    } filter;
    filter.receiver = m_b.get();
    qApp->installEventFilter(&filter);
    QCOMPARE(m_a->sendToOwnDevices(testImage(Qt::red)), 1);
    QTRY_VERIFY_WITH_TIMEOUT(filter.finished, kTimeoutMs);
    QVERIFY(filter.restarted);
    QCOMPARE(received.size(), 0);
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

    // The receiving session must pick up a roster rename without reconnecting.
    m_b->setDeviceName(QStringLiteral("Renamed laptop"));
    QTRY_COMPARE_WITH_TIMEOUT(m_a->devices().last().name, QStringLiteral("Renamed laptop"), kTimeoutMs);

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
    QCOMPARE(receivedByA.first().at(0).value<ReceivedImage>().senderName, QStringLiteral("Renamed laptop"));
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
        const auto reply = readFrame(socket, reader, kTimeoutMs);
        QVERIFY(reply.has_value());
        QCOMPARE(reply->size(), kKeySize);
        // The responder's share and nothing else. A tag here (it is the same
        // size as a share) would let the guesser test codes offline.
        QTest::qWait(200);
        reader.append(socket.readAll());
        QCOMPARE(reader.buffered(), qsizetype(0));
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
    // The sender learns why, rather than "could not connect".
    QCOMPARE(sent.first().at(2).value<SendError>(), SendError::NotReceiving);
    QCOMPARE(requests.size(), 0);
}

void tst_SyncService::removedDeviceLeavesGroup()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QSignalSpy removed(m_b.get(), &SyncService::removedFromGroup);
    QSignalSpy identity(m_b.get(), &SyncService::identityChanged);
    const QByteArray oldId = m_b->deviceId();
    QVERIFY(m_a->removeDevice(m_b->deviceId()));
    QCOMPARE(m_a->devices().size(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(removed.size(), 1, kTimeoutMs);
    QCOMPARE(m_b->devices().size(), 1);
    // A new identity, announced so the shown fingerprint follows it.
    QCOMPARE(identity.size(), 1);
    QVERIFY(m_b->deviceId() != oldId);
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

void tst_SyncService::pairingResponderClosedWhenJoiningRestarts()
{
    // A peer that proved the old code and holds back PairGroup must not be
    // able to use that session after a new code is shown.
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    QTcpSocket socket;
    socket.connectToHost(kLoopback, m_b->tcpPort());
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::ConnectedState, kTimeoutMs);

    // Learn the session id the way an adder does: from B's pairing beacon.
    QUdpSocket probe;
    QVERIFY(probe.bind(QHostAddress::LocalHost, 0));
    probe.writeDatagram(Discovery::encodeProbe(kProbePairing), kLoopback, m_portB);
    QByteArray sessionId;
    QVERIFY(QTest::qWaitFor(
        [&] {
            while (probe.hasPendingDatagrams()) {
                const QNetworkDatagram datagram = probe.receiveDatagram();
                const auto parsed = Discovery::parse(datagram.data());
                const auto beacon = parsed ? Discovery::decodePairingBeacon(*parsed) : std::nullopt;
                if (beacon) {
                    sessionId = beacon->sessionId;
                }
            }
            return !sessionId.isEmpty();
        },
        kTimeoutMs));

    CPacePairing pairing(PairingRole::Initiator, code->toLatin1(), sessionId);
    socket.write(encodePreamble(SessionMode::Pairing) + frame(pairing.share()));
    FrameReader reader;
    const auto share = readFrame(socket, reader, kTimeoutMs);
    QVERIFY(share.has_value());
    QVERIFY(pairing.receivePeerShare(*share));
    socket.write(frame(pairing.confirmationTag()));
    const auto tag = readFrame(socket, reader, kTimeoutMs);
    QVERIFY(tag.has_value());
    QVERIFY(pairing.verifyPeerConfirmation(*tag));  // established with the old code

    m_b->cancelJoining();
    QVERIFY(m_b->startJoining().has_value());
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::UnconnectedState, kTimeoutMs);
    QCOMPARE(m_b->devices().size(), 1);
}

void tst_SyncService::receiverAnnouncementsAreBounded()
{
    // Anyone can announce receiver keys; one host floods A with many.
    QUdpSocket flood;
    QVERIFY(flood.bind(QHostAddress::LocalHost, 0));
    for (int i = 0; i < 200; ++i) {
        ReceiverBeacon beacon{QStringLiteral("Fake %1").arg(i), KeyPair::generate().publicKey, 4242};
        flood.writeDatagram(Discovery::encodeReceiverBeacon(beacon), kLoopback, m_portA);
    }
    QSignalSpy changed(m_a.get(), &SyncService::nearbyReceiversChanged);
    QTRY_VERIFY_WITH_TIMEOUT(!m_a->nearbyReceivers().isEmpty(), kTimeoutMs);
    QTest::qWait(500);
    QVERIFY(m_a->nearbyReceivers().size() <= 2);  // a per-host cap
    QVERIFY(changed.size() <= 2);                  // updates are coalesced, not one per datagram
}

void tst_SyncService::pendingRequestClosedWhenReceiveModeEnds()
{
    m_b->setReceiveMode(10);
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(m_a->nearbyReceivers().size(), 1, kTimeoutMs);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy closed(m_b.get(), &SyncService::incomingRequestClosed);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    QVERIFY(m_a->sendToNearby(m_a->nearbyReceivers().first().id, testImage(Qt::cyan)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);

    m_b->setReceiveMode(0);
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(!sent.first().at(1).toBool());
}

void tst_SyncService::chunksBeforeAcceptCloseTheSession()
{
    m_b->setReceiveMode(10);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    sender.send(MessageType::Chunk, QByteArrayView("unasked-for bytes"));
    QVERIFY(sender.waitClosed());

    // Same after an offer the user has not answered yet.
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    RawSender second;
    QVERIFY(second.connect(m_b->tcpPort()));
    const QByteArray png = ImageCodec::encodePng(testImage(Qt::red, QSize(16, 16)));
    second.send(MessageType::Offer, RawSender::offer(Crypto::randomBytes(16), png, ImageCodec::sha256(png)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);
    second.send(MessageType::Chunk, QByteArrayView(png));
    QVERIFY(second.waitClosed());
}

void tst_SyncService::oversizedOfferIsRejected()
{
    m_b->setReceiveMode(10);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    QCborMap offer = RawSender::offer(Crypto::randomBytes(16), QByteArray(1, 'x'), QByteArray(32, 'x'));
    offer[1] = qint64(kMaxImageBytes) + 1;
    sender.send(MessageType::Offer, offer);
    const auto reply = sender.receive();
    QVERIFY(reply.has_value());
    QCOMPARE(reply->type, MessageType::Reject);
    QCOMPARE(reply->cbor().value(1).toInteger(), qint64(RejectReason::TooLarge));
    QCOMPARE(requests.size(), 0);  // the user is never asked
    // One answer, then we hang up: a sender cannot make us queue a reply for
    // every offer it cares to send.
    QVERIFY(sender.waitClosed());
}

void tst_SyncService::damagedPictureIsReported()
{
    m_b->setReceiveMode(10);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy received(m_b.get(), &SyncService::imageReceived);
    QSignalSpy failed(m_b.get(), &SyncService::receiveFailed);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    const QByteArray id = Crypto::randomBytes(16);
    QByteArray png = ImageCodec::encodePng(testImage(Qt::red, QSize(16, 16)));
    sender.send(MessageType::Offer, RawSender::offer(id, png, ImageCodec::sha256(png)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);
    m_b->respondToIncoming(requests.first().at(0).value<IncomingRequest>().id, true);
    const auto accept = sender.receive();
    QVERIFY(accept.has_value());
    QCOMPARE(accept->type, MessageType::Accept);

    png[png.size() / 2] = char(png[png.size() / 2] ^ 0x01);  // one flipped bit
    sender.send(MessageType::Chunk, QByteArrayView(png));
    QCborMap done;
    done[0] = id;
    sender.send(MessageType::Done, done);
    const auto ack = sender.receive();
    QVERIFY(ack.has_value());
    QCOMPARE(ack->type, MessageType::Ack);
    QVERIFY(!ack->cbor().value(1).toBool());
    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, kTimeoutMs);
    QCOMPARE(failed.first().at(0).toString(), QStringLiteral("Mallory"));
    QCOMPARE(received.size(), 0);
}

void tst_SyncService::tooManyChunksCloseAndReport()
{
    m_b->setReceiveMode(10);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy failed(m_b.get(), &SyncService::receiveFailed);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    const QByteArray png = ImageCodec::encodePng(testImage(Qt::red, QSize(16, 16)));
    sender.send(MessageType::Offer, RawSender::offer(Crypto::randomBytes(16), png, ImageCodec::sha256(png)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);
    m_b->respondToIncoming(requests.first().at(0).value<IncomingRequest>().id, true);
    QVERIFY(sender.receive().has_value());  // Accept
    sender.send(MessageType::Chunk, QByteArrayView(png));
    sender.send(MessageType::Chunk, QByteArrayView("one byte too many"));
    QVERIFY(sender.waitClosed());
    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, kTimeoutMs);
}

void tst_SyncService::strangerSessionsAreCapped()
{
    m_b->setReceiveMode(10);
    std::vector<std::unique_ptr<RawSender>> senders;
    for (int i = 0; i < 8; ++i) {
        senders.push_back(std::make_unique<RawSender>());
        QVERIFY(senders.back()->connect(m_b->tcpPort()));
    }
    RawSender extra;
    QVERIFY(extra.connect(m_b->tcpPort()));  // the handshake completes, then the session is dropped
    QVERIFY(extra.waitClosed());
    for (const auto& sender : senders) {
        QVERIFY(sender->isConnected());
    }
}

void tst_SyncService::idleStrangerIsClosedUnlessWaitingForTheUser()
{
    constexpr int idleMs = 300;
    SyncService::setStrangerIdleMsForTesting(idleMs);
    m_b->setReceiveMode(10);
    RawSender idle;
    QVERIFY(idle.connect(m_b->tcpPort()));
    QVERIFY(idle.waitClosed(3000));

    // An offer the user has not answered yet is not idle.
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    RawSender asking;
    QVERIFY(asking.connect(m_b->tcpPort()));
    const QByteArray png = ImageCodec::encodePng(testImage(Qt::red, QSize(16, 16)));
    asking.send(MessageType::Offer, RawSender::offer(Crypto::randomBytes(16), png, ImageCodec::sha256(png)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);
    QTest::qWait(idleMs + idleMs / 2);  // one idle check while waiting for the user
    QVERIFY(asking.isConnected());
    // The service restarts its idle timer at acceptance, before the reply
    // crosses the socket. Include delivery time even on a busy runner.
    QElapsedTimer sinceAcceptance;
    sinceAcceptance.start();
    m_b->respondToIncoming(requests.first().first().value<IncomingRequest>().id, true);
    const auto reply = asking.receive();
    QVERIFY(reply.has_value());
    QCOMPARE(reply->type, MessageType::Accept);
    QVERIFY(asking.waitClosed(3000));
    // Qt's default coarse timer may fire up to 5% early.
    constexpr int earlyToleranceMs = idleMs / 20;
    QCOMPARE_GE(sinceAcceptance.elapsed(), idleMs - earlyToleranceMs);
}

void tst_SyncService::fourthOfferFromOneHostIsBusy()
{
    m_b->setReceiveMode(10);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    const QByteArray png = ImageCodec::encodePng(testImage(Qt::red, QSize(16, 16)));
    for (int i = 0; i < 3; ++i) {
        RawSender sender;
        QVERIFY(sender.connect(m_b->tcpPort()));
        sender.send(MessageType::Offer, RawSender::offer(Crypto::randomBytes(16), png, ImageCodec::sha256(png)));
        QTRY_COMPARE_WITH_TIMEOUT(requests.size(), i + 1, kTimeoutMs);
        m_b->respondToIncoming(requests.last().first().value<IncomingRequest>().id, false);
        const auto reply = sender.receive();
        QVERIFY(reply.has_value());
        QCOMPARE(reply->type, MessageType::Reject);
    }
    RawSender fourth;
    QVERIFY(fourth.connect(m_b->tcpPort()));
    fourth.send(MessageType::Offer, RawSender::offer(Crypto::randomBytes(16), png, ImageCodec::sha256(png)));
    const auto reply = fourth.receive();
    QVERIFY(reply.has_value());
    QCOMPARE(reply->type, MessageType::Reject);
    const auto body = QCborValue::fromCbor(reply->body).toMap();
    QCOMPARE(RejectReason(body.value(1).toInteger()), RejectReason::Busy);
    QCOMPARE(requests.size(), 3);  // the user is not asked again
}

void tst_SyncService::tamperedFrameClosesTheSession()
{
    m_b->setReceiveMode(10);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    sender.sendGarbageFrame();
    QVERIFY(sender.waitClosed());
}

void tst_SyncService::removedDeviceIsLockedOut()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    // A copy of the laptop's files, as a removed device that refuses to leave would keep.
    QTemporaryDir copy;
    QVERIFY(copy.isValid());
    for (const QString& name : QDir(m_dirB.path()).entryList(QDir::Files)) {
        QVERIFY(QFile::copy(QDir(m_dirB.path()).filePath(name), QDir(copy.path()).filePath(name)));
    }
    QVERIFY(m_a->removeDevice(m_b->deviceId()));
    m_b.reset();

    const quint16 discoveryPort = twoFreeUdpPorts().first;
    SyncServiceConfig config;
    config.storeDirectory = copy.path();
    config.tcpPort = 0;
    config.discoveryPort = discoveryPort;
    config.announcePorts = {m_portA, discoveryPort};
    config.subnetScan = false;
    SyncService stale(config);
    QVERIFY(stale.start(QStringLiteral("Laptop")));
    QCOMPARE(stale.devices().size(), 2);  // it still believes it is paired
    QSignalSpy removed(&stale, &SyncService::removedFromGroup);
    QTest::qWait(200);  // let A finish with the connection that just went away
    QSignalSpy onlineAtA(m_a.get(), &SyncService::devicesChanged);
    stale.connectToAddress(kLoopback, m_a->tcpPort());
    // Its old key gets it one thing: the news that it was removed. It was
    // away when that happened and would otherwise keep calling for ever.
    QTRY_COMPARE_WITH_TIMEOUT(removed.size(), 1, kTimeoutMs);
    QCOMPARE(stale.devices().size(), 1);
    QVERIFY(!stale.hasOtherDevices());
    QCOMPARE(stale.onlineDeviceCount(), 0);
    // To the device that removed it, it was never a member again.
    QCOMPARE(m_a->onlineDeviceCount(), 0);
    QCOMPARE(m_a->devices().size(), 1);
    QCOMPARE(onlineAtA.size(), 0);
}

void tst_SyncService::cancelledAddDoesNotPair()
{
    QSignalSpy joinFinished(m_b.get(), &SyncService::pairingFinished);
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    QVERIFY(m_a->addDevice(*code));
    m_a->cancelAdding();
    QVERIFY(!m_a->isAdding());
    m_a->connectToAddress(kLoopback);
    // Longer than an attempt left running would need to collect the
    // joiner's announcement (2.5 s) and finish pairing.
    QTest::qWait(4500);
    QCOMPARE(joinFinished.size(), 0);
    QCOMPARE(m_a->devices().size(), 1);
    QCOMPARE(m_b->devices().size(), 1);
}

void tst_SyncService::cancelAfterGroupOfferIsRefused()
{
    QSignalSpy addFinished(m_a.get(), &SyncService::pairingFinished);
    QSignalSpy joinFinished(m_b.get(), &SyncService::pairingFinished);
    // Try to cancel at the moment the group is offered to the joiner.
    std::optional<bool> cancelled;
    QObject context;  // ends the connection with this test, before `cancelled` goes away
    connect(m_a.get(), &SyncService::pairingStateChanged, &context, [&] {
        if (!cancelled && m_a->isAdding() && !m_a->canCancelAdding()) {
            cancelled = m_a->cancelAdding();
        }
    });
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    QVERIFY(m_a->addDevice(*code));
    QVERIFY(m_a->canCancelAdding());
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(addFinished.size(), 1, kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(joinFinished.size(), 1, kTimeoutMs);
    QVERIFY(cancelled.has_value());
    QVERIFY(!*cancelled);
    // Both sides agree: paired.
    QVERIFY(addFinished.first().at(0).toBool());
    QVERIFY(joinFinished.first().at(0).toBool());
    QCOMPARE(m_a->devices().size(), 2);
    QCOMPARE(m_b->devices().size(), 2);
}

void tst_SyncService::wrongTagGetsNoConfirmation()
{
    // A guesser that sends a tag for the wrong code must get nothing back:
    // our tag would confirm or refute its guess without another connection.
    QVERIFY(m_b->startJoining().has_value());
    QTcpSocket socket;
    socket.connectToHost(kLoopback, m_b->tcpPort());
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
    CPacePairing guess(PairingRole::Initiator, QByteArrayLiteral("000000"), Crypto::randomBytes(16));
    socket.write(encodePreamble(SessionMode::Pairing) + frame(guess.share()));
    FrameReader reader;
    const auto share = readFrame(socket, reader, kTimeoutMs);
    QVERIFY(share.has_value());
    QVERIFY(guess.receivePeerShare(*share));
    socket.write(frame(guess.confirmationTag()));
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::UnconnectedState, kTimeoutMs);
    reader.append(socket.readAll());
    QCOMPARE(reader.buffered(), qsizetype(0));
    QCOMPARE(m_b->devices().size(), 1);
    QVERIFY(m_b->isJoining());  // one wrong guess does not end the window
}

void tst_SyncService::nearbySendToAnImpostorFails()
{
    // B really is receiving, but the announcement A hears names another key
    // at B's address: the picture must go to the key the user picked or to
    // nobody, and B's user is never asked.
    m_b->setReceiveMode(10);
    QUdpSocket forger;
    QVERIFY(forger.bind(QHostAddress::LocalHost, 0));
    const Key32 announcedKey = KeyPair::generate().publicKey;
    const QString announcedId = QString::fromLatin1(Crypto::fromKey(announcedKey).toHex());
    const ReceiverBeacon beacon{QStringLiteral("Friend"), announcedKey, m_b->tcpPort()};
    QVERIFY(QTest::qWaitFor(
        [&] {
            forger.writeDatagram(Discovery::encodeReceiverBeacon(beacon), kLoopback, m_portA);
            QTest::qWait(50);
            const auto nearby = m_a->nearbyReceivers();
            return std::any_of(nearby.cbegin(), nearby.cend(),
                               [&](const NearbyReceiver& receiver) { return receiver.id == announcedId; });
        },
        kTimeoutMs));

    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy received(m_b.get(), &SyncService::imageReceived);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    QVERIFY(m_a->sendToNearby(announcedId, testImage(Qt::magenta)));
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(!sent.first().at(1).toBool());
    QCOMPARE(sent.first().at(2).value<SendError>(), SendError::VerificationFailed);
    QTest::qWait(300);
    QCOMPARE(requests.size(), 0);
    QCOMPARE(received.size(), 0);
}

void tst_SyncService::replayedMemberHandshakeIsNotOnline()
{
    // The first message between paired devices can be recorded and sent
    // again, and it is answered. That alone must not make the device count
    // as connected: only the next message proves the sender holds the key.
    pair();
    QVERIFY(waitOnline(*m_b, 1));
    const QByteArray idB = m_b->deviceId();
    m_a.reset();
    QVERIFY(waitOnline(*m_b, 0));
    SyncStore storeA(m_dirA.path());
    QCOMPARE(storeA.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    const auto group = storeA.loadGroup();
    QVERIFY(group.has_value() && group->device(idB).has_value());

    SyncSession::setTimeoutsForTesting(1500, SyncSession::kKeepAliveIntervalMs, SyncSession::kIdleTimeoutMs);
    QTest::qWait(200);  // let B finish with the connection that just went away
    QSignalSpy devicesChanged(m_b.get(), &SyncService::devicesChanged);
    QTcpSocket socket;
    socket.connectToHost(kLoopback, m_b->tcpPort());
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
    NoiseHandshake initiator(NoisePattern::KK, NoiseRole::Initiator, storeA.keyPair(),
                             group->device(idB)->publicKey, noisePrologue(SessionMode::Member) + group->groupId());
    const auto first = initiator.writeMessage();
    QVERIFY(first.has_value());
    socket.write(encodePreamble(SessionMode::Member) + frame(*first));
    FrameReader reader;
    const auto reply = readFrame(socket, reader, kTimeoutMs);
    QVERIFY(reply.has_value());
    QVERIFY(initiator.readMessage(*reply).has_value());  // a genuine answer

    // Silence, as from a replayer without the key.
    QTest::qWait(400);
    QCOMPARE(m_b->onlineDeviceCount(), 0);
    QCOMPARE(devicesChanged.size(), 0);
    // And the half-open session does not stay.
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QAbstractSocket::UnconnectedState, kTimeoutMs);
    QCOMPARE(m_b->onlineDeviceCount(), 0);
}

void tst_SyncService::silentConnectionsAreDropped()
{
    // A connection that says nothing, or stops after choosing a mode, holds
    // one of a limited number of places only until the handshake timeout.
    SyncSession::setTimeoutsForTesting(400, SyncSession::kKeepAliveIntervalMs, SyncSession::kIdleTimeoutMs);
    m_b->setReceiveMode(10);
    QTcpSocket silent;
    silent.connectToHost(kLoopback, m_b->tcpPort());
    QTcpSocket preambleOnly;
    preambleOnly.connectToHost(kLoopback, m_b->tcpPort());
    QTRY_COMPARE_WITH_TIMEOUT(silent.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(preambleOnly.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
    preambleOnly.write(encodePreamble(SessionMode::Send));
    QTRY_COMPARE_WITH_TIMEOUT(silent.state(), QAbstractSocket::UnconnectedState, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(preambleOnly.state(), QAbstractSocket::UnconnectedState, 5000);
}

void tst_SyncService::pairedDevicesStayOnlineWhileIdle()
{
    // With nothing to send, keep-alives are all that separates a quiet
    // connection from a dead one.
    SyncSession::setTimeoutsForTesting(SyncSession::kHandshakeTimeoutMs, 100, 500);
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    QSignalSpy changedA(m_a.get(), &SyncService::devicesChanged);
    QTest::qWait(2000);  // several idle timeouts
    QCOMPARE(m_a->onlineDeviceCount(), 1);
    QCOMPARE(m_b->onlineDeviceCount(), 1);
    QCOMPARE(changedA.size(), 0);  // the same connection throughout
}

void tst_SyncService::closeStopsBufferedMessagesWhileReplyDrains()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    InitiatorConfig config;
    config.mode = SessionMode::Send;
    config.localStatic = KeyPair::generate();
    auto* sender = SyncSession::connectTo(QHostAddress::LocalHost, server.serverPort(), config, &server);
    QTRY_VERIFY(server.hasPendingConnections());
    ResponderPolicy policy;
    policy.localStatic = KeyPair::generate();
    policy.acceptsSend = [] { return true; };
    auto* socket = server.nextPendingConnection();
    auto* receiver = SyncSession::acceptIncoming(socket, policy, &server);
    QTRY_VERIFY(receiver->isEstablished() && sender->isEstablished());

    int received = 0;
    int replies = 0;
    connect(sender, &SyncSession::messageReceived, &server, [&](const Message& message) {
        if (message.type == MessageType::Ack)
            ++replies;
    });
    connect(receiver, &SyncSession::messageReceived, &server, [&] {
        if (++received == 1) {
            QVERIFY(receiver->send(MessageType::Ack));
            receiver->close();
        }
    });
    // Deliver both messages in one read, independent of TCP packet boundaries.
    QSignalBlocker hold(socket);
    QVERIFY(sender->sendRaw(MessageType::Chunk, "first"));
    QVERIFY(sender->sendRaw(MessageType::Chunk, "second"));
    const auto queued = sender->pendingBytes();
    QVERIFY(queued > 0);
    QTRY_COMPARE(socket->bytesAvailable(), queued);
    hold.unblock();
    emit socket->readyRead();
    QTRY_COMPARE(replies, 1);
    QTRY_VERIFY(receiver->isFinished());
    QCOMPARE(received, 1);
}

void tst_SyncService::unansweredKeepAlivesExpire()
{
    constexpr int pingMs = 100;
    constexpr int idleMs = 500;
    SyncSession::setTimeoutsForTesting(SyncSession::kHandshakeTimeoutMs, pingMs, idleMs);
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    for (auto* session : m_a->findChildren<SyncSession*>()) {
        if (session->mode() != SessionMode::Member || !session->isEstablished() || session->isFinished())
            continue;
        // Simulate a lost return path. Local writes still drain as usual.
        auto* socket = session->findChild<QTcpSocket*>();
        QVERIFY(socket);
        QVERIFY(QObject::disconnect(socket, &QTcpSocket::readyRead, session, nullptr));
        QSignalSpy writes(socket, &QTcpSocket::bytesWritten);
        QSignalSpy ended(session, &SyncSession::finished);
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 1, 3 * idleMs);
        QCOMPARE(ended.first().first().value<SessionFailure>(), SessionFailure::Timeout);
        QVERIFY(!writes.isEmpty());
        QCOMPARE(m_a->onlineDeviceCount(), 0);
        return;
    }
    QFAIL("Missing online member session");
}

void tst_SyncService::strangersGetNoKeepAliveAnswers()
{
    // Only paired devices keep each other alive. Someone nearby who sends
    // Pings without reading must not make us queue an answer for each.
    m_b->setReceiveMode(10);
    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    for (int i = 0; i < 5; ++i) {
        sender.send(MessageType::Ping, QByteArrayView());
    }
    QVERIFY(!sender.receiveAny(500).has_value());
    QVERIFY(sender.isConnected());
}

void tst_SyncService::messagesOfTheWrongKindAreIgnored()
{
    // Group and pairing messages mean something only on the sessions that
    // authenticated for them: someone nearby cannot use them.
    pair();
    QVERIFY(waitOnline(*m_b, 1));
    m_b->setReceiveMode(10);
    QSignalSpy removed(m_b.get(), &SyncService::removedFromGroup);
    QSignalSpy changed(m_b.get(), &SyncService::devicesChanged);
    const auto before = m_b->devices();

    // B's own group, with B removed from it: what a real member would send.
    SyncStore storeB(m_dirB.path());
    QCOMPARE(storeB.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    DeviceGroup forged = *storeB.loadGroup();
    QVERIFY(forged.remove(m_b->deviceId()));
    QCborMap body;
    body[0] = QStringLiteral("Mallory");
    body[1] = forged.toCbor();
    body[2] = 4242;

    RawSender sender;
    QVERIFY(sender.connect(m_b->tcpPort()));
    sender.send(MessageType::Hello, body);
    sender.send(MessageType::Roster, body);
    sender.send(MessageType::PairGroup, body);
    sender.send(MessageType::PairDone, QByteArrayView());
    QTest::qWait(500);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(changed.size(), 0);
    QCOMPARE(m_b->devices().size(), before.size());
    QCOMPARE(m_b->onlineDeviceCount(), 1);
}

void tst_SyncService::requestEndsWhenReceiveModeRunsOut()
{
    m_b->setReceiveMode(10);
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(m_a->nearbyReceivers().size(), 1, kTimeoutMs);
    QSignalSpy requests(m_b.get(), &SyncService::incomingRequest);
    QSignalSpy closed(m_b.get(), &SyncService::incomingRequestClosed);
    QSignalSpy sent(m_a.get(), &SyncService::sendFinished);
    QVERIFY(m_a->sendToNearby(m_a->nearbyReceivers().first().id, testImage(Qt::darkCyan)));
    QTRY_COMPARE_WITH_TIMEOUT(requests.size(), 1, kTimeoutMs);

    // The time runs out by itself while the question is still open.
    m_b->setReceiveModeSecondsForTesting(1);
    QTRY_VERIFY_WITH_TIMEOUT(!m_b->isReceiving(), kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, kTimeoutMs);
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(!sent.first().at(1).toBool());

    // Whoever connects now is told that nobody is receiving.
    QTcpSocket late;
    late.connectToHost(kLoopback, m_b->tcpPort());
    QTRY_COMPARE_WITH_TIMEOUT(late.state(), QAbstractSocket::ConnectedState, kTimeoutMs);
    NoiseHandshake noise(NoisePattern::XX, NoiseRole::Initiator, KeyPair::generate(), std::nullopt,
                         noisePrologue(SessionMode::Send));
    late.write(encodePreamble(SessionMode::Send) + frame(*noise.writeMessage()));
    FrameReader reader;
    const auto refusal = readFrame(late, reader, kTimeoutMs);
    QVERIFY(refusal.has_value());
    QCOMPARE(*refusal, QByteArray(1, '\xff'));
    QCOMPARE(requests.size(), 1);
}

void tst_SyncService::expiredCodeIsRefused()
{
    QSignalSpy joinFinished(m_b.get(), &SyncService::pairingFinished);
    QSignalSpy addFinished(m_a.get(), &SyncService::pairingFinished);
    const auto code = m_b->startJoining();
    QVERIFY(code.has_value());
    m_b->expireJoiningForTesting();
    QTRY_COMPARE_WITH_TIMEOUT(joinFinished.size(), 1, kTimeoutMs);
    QVERIFY(!joinFinished.first().at(0).toBool());
    QCOMPARE(joinFinished.first().at(2).value<PairingError>(), PairingError::Expired);
    QVERIFY(!m_b->isJoining());

    // The right code, too late.
    QVERIFY(m_a->addDevice(*code));
    m_a->connectToAddress(kLoopback);
    QTRY_COMPARE_WITH_TIMEOUT(addFinished.size(), 1, kTimeoutMs);
    QVERIFY(!addFinished.first().at(0).toBool());
    QCOMPARE(m_a->devices().size(), 1);
    QCOMPARE(m_b->devices().size(), 1);
}

void tst_SyncService::parallelMemberDialRetiresPendingAttempt()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    auto* caller = m_a->deviceId() < m_b->deviceId() ? m_a.get() : m_b.get();
    auto* peer = caller == m_a.get() ? m_b.get() : m_a.get();
    QTcpServer slow;
    QVERIFY(slow.listen(kLoopback));

    // Start both dials before processing any responses. The slow endpoint
    // holds its handshake until the working connection has won.
    caller->stop();
    QVERIFY(caller->start(QStringLiteral("Caller")));
    caller->connectToAddress(kLoopback, slow.serverPort());
    caller->connectToAddress(kLoopback, peer->tcpPort());
    QPointer<SyncSession> pending;
    for (auto* session : caller->findChildren<SyncSession*>()) {
        if (session->isInitiator() && session->peerPort() == slow.serverPort())
            pending = session;
    }
    QVERIFY(pending);
    QVERIFY(waitOnline(*caller, 1));
    QSignalSpy sent(caller, &SyncService::sendFinished);
    QCOMPARE(caller->sendToOwnDevices(testImage(Qt::blue)), 1);
    // Retire the parallel dial before it can replace the active transfer.
    QVERIFY(!pending || pending->isClosingOrFinished());
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kTimeoutMs);
    QVERIFY(sent.first().at(1).toBool());
}

void tst_SyncService::closingMemberIsNotASendTarget()
{
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    for (auto* session : m_a->findChildren<SyncSession*>()) {
        if (session->mode() != SessionMode::Member || !session->isEstablished() || session->isFinished())
            continue;
        // Queue a write and close without giving the socket a turn to drain.
        QVERIFY(session->send(MessageType::Ping));
        QVERIFY(session->pendingBytes() > 0);
        session->close();
        QVERIFY(!session->isFinished());
        QCOMPARE(m_a->sendToOwnDevices(testImage(Qt::blue)), 0);
        QCOMPARE(m_a->onlineDeviceCount(), 0);
        return;
    }
    QFAIL("Missing online member session");
}

void tst_SyncService::dialToAWrongAddressDoesNotBlockReconnecting()
{
    // An announcement can be replayed from any address, which sends a device
    // dialing there. Such a dial waits out its handshake timeout (10 s); it
    // must not keep the device from reaching its partner in the meantime.
    pair();
    QVERIFY(waitOnline(*m_a, 1));
    QVERIFY(waitOnline(*m_b, 1));
    QTcpServer silent;  // connects, then never says a word
    QVERIFY(silent.listen(QHostAddress::LocalHost, 0));

    m_a.reset();
    m_b.reset();
    m_a = makeService(m_dirA);
    QVERIFY(m_a->start(QStringLiteral("Desk")));
    m_a->connectToAddress(kLoopback, silent.serverPort());
    m_b = makeService(m_dirB);
    QVERIFY(m_b->start(QStringLiteral("Laptop")));
    m_b->connectToAddress(kLoopback, silent.serverPort());

    QVERIFY(QTest::qWaitFor(
        [&] { return m_a->onlineDeviceCount() == 1 && m_b->onlineDeviceCount() == 1; }, 7000));
}

void tst_SyncService::onlyOwnDevicesMayReachTheClipboard()
{
    ReceivedImage fromStranger;
    fromStranger.fromOwnDevice = false;
    ReceivedImage fromMine;
    fromMine.fromOwnDevice = true;
    // Whatever the setting, a picture from someone nearby is never copied
    // by itself.
    QCOMPARE(handlingFor(fromStranger, true), ReceivedHandling::SaveAndShowCard);
    QCOMPARE(handlingFor(fromStranger, false), ReceivedHandling::SaveAndShowCard);
    QCOMPARE(handlingFor(fromMine, true), ReceivedHandling::CopyToClipboard);
    QCOMPARE(handlingFor(fromMine, false), ReceivedHandling::ShowCard);
}

QTEST_GUILESS_MAIN(tst_SyncService)
#include "tst_SyncService.moc"
