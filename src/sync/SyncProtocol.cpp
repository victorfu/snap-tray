#include "sync/SyncProtocol.h"

#include "sync/DeviceGroup.h"

#include <QCborValue>
#include <QtEndian>

#include <cstring>

namespace SnapTray::Sync {

namespace {
constexpr int kDatagramHeaderSize = kMagicSize + 2;

QByteArray datagramHeader(DatagramType type)
{
    QByteArray header(kMagic, kMagicSize);
    header.append(char(kProtocolVersion));
    header.append(char(type));
    return header;
}

QByteArray beaconKey(const Key32& discoveryKey)
{
    return Crypto::blake2bKeyed(Crypto::fromKey(discoveryKey), "snaptray-group-beacon", kKeySize);
}

std::optional<QCborMap> cborBody(const QByteArray& body)
{
    QCborParserError error;
    const QCborValue value = QCborValue::fromCbor(body, &error);
    if (error.error != QCborError::NoError || !value.isMap()) {
        return std::nullopt;
    }
    return value.toMap();
}

bool validPort(qint64 port)
{
    return port > 0 && port <= 65535;
}
} // namespace

namespace Discovery {

QByteArray encodeGroupBeacon(const GroupBeacon& beacon, const Key32& discoveryKey)
{
    QCborMap map;
    map[0] = beacon.deviceId;
    map[1] = beacon.port;
    map[2] = beacon.timestamp;
    const QByteArray header = datagramHeader(DatagramType::GroupBeacon);
    QByteArray key = beaconKey(discoveryKey);
    const QByteArray sealed = Crypto::sealPacket(Crypto::toKey(key), header, map.toCborValue().toCbor());
    Crypto::wipe(key);
    return header + sealed;
}

std::optional<GroupBeacon> decodeGroupBeacon(const Datagram& datagram, const Key32& discoveryKey)
{
    if (datagram.type != DatagramType::GroupBeacon) {
        return std::nullopt;
    }
    QByteArray key = beaconKey(discoveryKey);
    auto opened = Crypto::openPacket(Crypto::toKey(key), datagramHeader(DatagramType::GroupBeacon),
                                     datagram.body);
    Crypto::wipe(key);
    if (!opened) {
        return std::nullopt;
    }
    auto map = cborBody(*opened);
    if (!map) {
        return std::nullopt;
    }
    GroupBeacon beacon;
    beacon.deviceId = map->value(0).toByteArray();
    const qint64 port = map->value(1).toInteger();
    beacon.timestamp = map->value(2).toInteger();
    if (beacon.deviceId.size() != kDeviceIdSize || !validPort(port)) {
        return std::nullopt;
    }
    beacon.port = quint16(port);
    return beacon;
}

QByteArray encodeReceiverBeacon(const ReceiverBeacon& beacon)
{
    QCborMap map;
    map[0] = sanitizeDeviceName(beacon.name);
    map[1] = Crypto::fromKey(beacon.publicKey);
    map[2] = beacon.port;
    return datagramHeader(DatagramType::ReceiverBeacon) + map.toCborValue().toCbor();
}

std::optional<ReceiverBeacon> decodeReceiverBeacon(const Datagram& datagram)
{
    if (datagram.type != DatagramType::ReceiverBeacon) {
        return std::nullopt;
    }
    auto map = cborBody(datagram.body);
    if (!map) {
        return std::nullopt;
    }
    ReceiverBeacon beacon;
    beacon.name = sanitizeDeviceName(map->value(0).toString());
    const QByteArray key = map->value(1).toByteArray();
    const qint64 port = map->value(2).toInteger();
    if (beacon.name.isEmpty() || key.size() != kKeySize || !validPort(port)) {
        return std::nullopt;
    }
    beacon.publicKey = Crypto::toKey(key);
    beacon.port = quint16(port);
    return beacon;
}

QByteArray encodePairingBeacon(const PairingBeacon& beacon)
{
    QCborMap map;
    map[0] = beacon.sessionId;
    map[1] = sanitizeDeviceName(beacon.name);
    map[2] = beacon.port;
    return datagramHeader(DatagramType::PairingBeacon) + map.toCborValue().toCbor();
}

std::optional<PairingBeacon> decodePairingBeacon(const Datagram& datagram)
{
    if (datagram.type != DatagramType::PairingBeacon) {
        return std::nullopt;
    }
    auto map = cborBody(datagram.body);
    if (!map) {
        return std::nullopt;
    }
    PairingBeacon beacon;
    beacon.sessionId = map->value(0).toByteArray();
    beacon.name = sanitizeDeviceName(map->value(1).toString());
    const qint64 port = map->value(2).toInteger();
    if (beacon.sessionId.size() != kPairingSessionIdSize || !validPort(port)) {
        return std::nullopt;
    }
    beacon.port = quint16(port);
    return beacon;
}

QByteArray encodeProbe(std::uint8_t wants)
{
    return datagramHeader(DatagramType::Probe) + QByteArray(1, char(wants));
}

std::uint8_t decodeProbe(const Datagram& datagram)
{
    if (datagram.type != DatagramType::Probe || datagram.body.size() != 1) {
        return 0;
    }
    return std::uint8_t(datagram.body.at(0));
}

std::optional<Datagram> parse(QByteArrayView bytes)
{
    if (bytes.size() < kDatagramHeaderSize || bytes.size() > kMaxDatagramSize
        || std::memcmp(bytes.data(), kMagic, kMagicSize) != 0
        || std::uint8_t(bytes[kMagicSize]) != kProtocolVersion) {
        return std::nullopt;
    }
    const auto type = std::uint8_t(bytes[kMagicSize + 1]);
    if (type < std::uint8_t(DatagramType::GroupBeacon) || type > std::uint8_t(DatagramType::PairingBeacon)) {
        return std::nullopt;
    }
    Datagram datagram;
    datagram.type = DatagramType(type);
    datagram.body = bytes.sliced(kDatagramHeaderSize).toByteArray();
    return datagram;
}

} // namespace Discovery

QByteArray encodePreamble(SessionMode mode)
{
    QByteArray preamble(kMagic, kMagicSize);
    preamble.append(char(kProtocolVersion));
    preamble.append(char(mode));
    preamble.append(2, '\0');
    return preamble;
}

std::optional<SessionMode> decodePreamble(QByteArrayView bytes)
{
    if (bytes.size() != kPreambleSize || std::memcmp(bytes.data(), kMagic, kMagicSize) != 0
        || std::uint8_t(bytes[kMagicSize]) != kProtocolVersion) {
        return std::nullopt;
    }
    const auto mode = std::uint8_t(bytes[kMagicSize + 1]);
    if (mode < std::uint8_t(SessionMode::Member) || mode > std::uint8_t(SessionMode::Pairing)) {
        return std::nullopt;
    }
    return SessionMode(mode);
}

QByteArray noisePrologue(SessionMode mode)
{
    return QByteArrayLiteral("SnapTray device sync v1 mode ") + QByteArray::number(int(mode));
}

QCborMap Message::cbor() const
{
    return cborBody(body).value_or(QCborMap());
}

QByteArray encodeMessage(MessageType type, const QCborMap& body)
{
    return encodeRawMessage(type, body.isEmpty() ? QByteArray() : body.toCborValue().toCbor());
}

QByteArray encodeRawMessage(MessageType type, QByteArrayView body)
{
    QByteArray out;
    out.reserve(1 + body.size());
    out.append(char(type));
    out.append(body.data(), body.size());
    return out;
}

std::optional<Message> decodeMessage(QByteArrayView bytes)
{
    if (bytes.isEmpty()) {
        return std::nullopt;
    }
    Message message;
    // Not checked against the known types: a newer peer may send one this
    // version does not know, and every handler ignores those.
    message.type = MessageType(std::uint8_t(bytes[0]));
    message.body = bytes.sliced(1).toByteArray();
    return message;
}

std::optional<QByteArray> FrameReader::next()
{
    if (m_buffer.size() < 2) {
        return std::nullopt;
    }
    const quint16 length = qFromBigEndian<quint16>(m_buffer.constData());
    if (m_buffer.size() < 2 + length) {
        return std::nullopt;
    }
    QByteArray payload = m_buffer.mid(2, length);
    m_buffer.remove(0, 2 + length);
    return payload;
}

QByteArray frame(QByteArrayView payload)
{
    if (payload.size() > kMaxFramePayload) {
        // The length would wrap and the reader lose its place in the stream:
        // write nothing instead. Callers keep messages below this size.
        qCritical() << "DeviceSync: refusing to frame" << payload.size() << "bytes";
        return {};
    }
    QByteArray out(2, Qt::Uninitialized);
    qToBigEndian<quint16>(quint16(payload.size()), out.data());
    out.append(payload.data(), payload.size());
    return out;
}

} // namespace SnapTray::Sync
