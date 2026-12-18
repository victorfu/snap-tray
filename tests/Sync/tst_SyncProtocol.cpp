#include "sync/DeviceGroup.h"
#include "sync/SyncDiscovery.h"
#include "sync/SyncProtocol.h"

#include <QNetworkAddressEntry>

#include <QtTest>

using namespace SnapTray::Sync;

class tst_SyncProtocol : public QObject
{
    Q_OBJECT

private slots:
    void groupBeaconRoundTrip();
    void groupBeaconIsOpaqueToOtherGroups();
    void receiverBeaconRoundTrip();
    void pairingBeaconRoundTrip();
    void probeRoundTrip();
    void parseRejectsForeignDatagrams();
    void preambleRoundTrip();
    void frameReaderHandlesSplitAndCoalescedInput();
    void messageRoundTrip();
    void oversizedPayloadIsNotFramed();
    void subnetHosts();
};

void tst_SyncProtocol::groupBeaconRoundTrip()
{
    const Key32 key = Crypto::randomKey();
    GroupBeacon beacon{Crypto::randomBytes(kDeviceIdSize), 53380, 1700000000};
    const auto datagram = Discovery::parse(Discovery::encodeGroupBeacon(beacon, key));
    QVERIFY(datagram.has_value());
    const auto decoded = Discovery::decodeGroupBeacon(*datagram, key);
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->deviceId, beacon.deviceId);
    QCOMPARE(decoded->port, beacon.port);
    QCOMPARE(decoded->timestamp, beacon.timestamp);
}

void tst_SyncProtocol::groupBeaconIsOpaqueToOtherGroups()
{
    const QByteArray deviceId = Crypto::randomBytes(kDeviceIdSize);
    const QByteArray packet = Discovery::encodeGroupBeacon({deviceId, 53380, 1}, Crypto::randomKey());
    QVERIFY(!packet.contains(deviceId));
    const auto datagram = Discovery::parse(packet);
    QVERIFY(datagram.has_value());
    QVERIFY(!Discovery::decodeGroupBeacon(*datagram, Crypto::randomKey()).has_value());
}

void tst_SyncProtocol::receiverBeaconRoundTrip()
{
    ReceiverBeacon beacon{QStringLiteral("Amy-PC"), KeyPair::generate().publicKey, 50000};
    const auto decoded = Discovery::decodeReceiverBeacon(*Discovery::parse(Discovery::encodeReceiverBeacon(beacon)));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->name, beacon.name);
    QCOMPARE(decoded->publicKey, beacon.publicKey);
    QCOMPARE(decoded->port, beacon.port);
}

void tst_SyncProtocol::pairingBeaconRoundTrip()
{
    PairingBeacon beacon{Crypto::randomBytes(16), QStringLiteral("New Laptop"), 53380};
    const auto decoded = Discovery::decodePairingBeacon(*Discovery::parse(Discovery::encodePairingBeacon(beacon)));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->sessionId, beacon.sessionId);
    QCOMPARE(decoded->name, beacon.name);
}

void tst_SyncProtocol::probeRoundTrip()
{
    const auto datagram = Discovery::parse(Discovery::encodeProbe(kProbeGroup | kProbeReceivers));
    QVERIFY(datagram.has_value());
    QCOMPARE(Discovery::decodeProbe(*datagram), std::uint8_t(kProbeGroup | kProbeReceivers));
}

void tst_SyncProtocol::parseRejectsForeignDatagrams()
{
    QVERIFY(!Discovery::parse("").has_value());
    QVERIFY(!Discovery::parse("STSY").has_value());
    QVERIFY(!Discovery::parse(QByteArray("XXXX\x01\x03\x01", 7)).has_value());
    QVERIFY(!Discovery::parse(QByteArray("STSY\x02\x03\x01", 7)).has_value());  // future version
    QVERIFY(!Discovery::parse(QByteArray("STSY\x01\x09\x01", 7)).has_value());  // unknown type
    QVERIFY(!Discovery::parse(QByteArray(kMaxDatagramSize + 1, 'S')).has_value());
    // A well-framed beacon with a garbage body must not decode.
    QVERIFY(!Discovery::decodeReceiverBeacon(*Discovery::parse(QByteArray("STSY\x01\x02garbage", 13))));
}

void tst_SyncProtocol::preambleRoundTrip()
{
    for (SessionMode mode : {SessionMode::Member, SessionMode::Send, SessionMode::Pairing}) {
        const QByteArray preamble = encodePreamble(mode);
        QCOMPARE(preamble.size(), kPreambleSize);
        QCOMPARE(*decodePreamble(preamble), mode);
    }
    QVERIFY(!decodePreamble("GET / HT").has_value());
    QVERIFY(!decodePreamble(QByteArray("STSY\x01\x07\0\0", 8)).has_value());
}

void tst_SyncProtocol::frameReaderHandlesSplitAndCoalescedInput()
{
    const QByteArray stream = frame("first") + frame(QByteArray(3000, 'x')) + frame("");
    FrameReader reader;
    QList<QByteArray> frames;
    for (char byte : stream) {
        reader.append(QByteArrayView(&byte, 1));
        while (auto next = reader.next()) {
            frames.append(*next);
        }
    }
    QCOMPARE(frames.size(), 3);
    QCOMPARE(frames[0], QByteArray("first"));
    QCOMPARE(frames[1].size(), 3000);
    QVERIFY(frames[2].isEmpty());
    QCOMPARE(reader.buffered(), 0);
}

void tst_SyncProtocol::messageRoundTrip()
{
    QCborMap body;
    body[0] = 42;
    const auto message = decodeMessage(encodeMessage(MessageType::Offer, body));
    QVERIFY(message.has_value());
    QCOMPARE(message->type, MessageType::Offer);
    QCOMPARE(message->cbor().value(0).toInteger(), 42);

    const auto chunk = decodeMessage(encodeRawMessage(MessageType::Chunk, "raw"));
    QCOMPARE(chunk->body, QByteArray("raw"));
    QVERIFY(!decodeMessage("").has_value());
}

void tst_SyncProtocol::oversizedPayloadIsNotFramed()
{
    // The length is 16 bits: a longer payload would be written with a wrapped
    // length and the reader would lose its place in the stream.
    QCOMPARE(frame(QByteArray(kMaxFramePayload, 'x')).size(), kMaxFramePayload + 2);
    QTest::ignoreMessage(QtCriticalMsg, QRegularExpression(QStringLiteral("refusing to frame")));
    QVERIFY(frame(QByteArray(kMaxFramePayload + 1, 'x')).isEmpty());
}

void tst_SyncProtocol::subnetHosts()
{
    const auto entry = [](const char* ip, int prefix) {
        QNetworkAddressEntry e;
        e.setIp(QHostAddress(QString::fromLatin1(ip)));
        e.setPrefixLength(prefix);
        return e;
    };
    // A /24: every host but the network address, the broadcast address and us.
    const auto home = SyncDiscovery::subnetHosts(entry("192.168.1.20", 24));
    QCOMPARE(home.size(), 253);
    QVERIFY(home.contains(QHostAddress(QStringLiteral("192.168.1.1"))));
    QVERIFY(home.contains(QHostAddress(QStringLiteral("192.168.1.254"))));
    QVERIFY(!home.contains(QHostAddress(QStringLiteral("192.168.1.20"))));
    QVERIFY(!home.contains(QHostAddress(QStringLiteral("192.168.1.0"))));
    QVERIFY(!home.contains(QHostAddress(QStringLiteral("192.168.1.255"))));

    // A larger network is narrowed to our own /24, never scanned whole.
    const auto office = SyncDiscovery::subnetHosts(entry("10.4.7.9", 16));
    QCOMPARE(office.size(), 253);
    QVERIFY(office.contains(QHostAddress(QStringLiteral("10.4.7.1"))));
    QVERIFY(!office.contains(QHostAddress(QStringLiteral("10.4.8.1"))));

    // A small network keeps its own bounds.
    const auto small = SyncDiscovery::subnetHosts(entry("192.168.1.130", 30));
    QCOMPARE(small.size(), 1);
    QCOMPARE(small.first(), QHostAddress(QStringLiteral("192.168.1.129")));

    // Nothing to scan: point-to-point links, loopback, link-local, IPv6.
    QVERIFY(SyncDiscovery::subnetHosts(entry("192.168.1.130", 31)).isEmpty());
    QVERIFY(SyncDiscovery::subnetHosts(entry("192.168.1.130", 32)).isEmpty());
    QVERIFY(SyncDiscovery::subnetHosts(entry("127.0.0.1", 8)).isEmpty());
    QVERIFY(SyncDiscovery::subnetHosts(entry("169.254.3.4", 16)).isEmpty());
    QVERIFY(SyncDiscovery::subnetHosts(entry("fe80::1", 64)).isEmpty());
}

QTEST_GUILESS_MAIN(tst_SyncProtocol)
#include "tst_SyncProtocol.moc"
