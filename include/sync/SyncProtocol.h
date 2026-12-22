#pragma once

#include "sync/SyncCrypto.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QCborMap>
#include <QString>

#include <cstdint>
#include <optional>

namespace SnapTray::Sync {

// ---------------------------------------------------------------------------
// Wire constants. Bump kProtocolVersion for any incompatible change.
// ---------------------------------------------------------------------------
inline constexpr std::uint8_t kProtocolVersion = 1;
inline constexpr char kMagic[] = "STSY";
inline constexpr int kMagicSize = 4;

// LocalSend uses 224.0.0.167:53317; a neighbouring group and port keep the two
// apps out of each other's way. 224.0.0.0/24 is link-local, so routers never
// forward these packets beyond the local network.
inline constexpr char kMulticastGroup[] = "224.0.0.169";
inline constexpr quint16 kDefaultPort = 53380;

inline constexpr int kMaxDatagramSize = 1200;
inline constexpr qint64 kMaxImageBytes = 64LL * 1024 * 1024;
inline constexpr int kMaxThumbnailBytes = 48 * 1024;
inline constexpr int kChunkSize = 60000;  // fits a Noise message with headroom
inline constexpr int kPairingCodeValiditySeconds = 120;
inline constexpr int kPairingSessionIdSize = 16;
inline constexpr int kMaxPairingAttempts = 5;  // guesses per shown code, counted when answered
inline constexpr int kMaxImageDimension = 20000;
inline constexpr qint64 kMaxImagePixels = 64LL * 1024 * 1024; // 256 MiB at 32 bits per pixel

// ---------------------------------------------------------------------------
// Discovery datagrams: magic | version | type | body
// ---------------------------------------------------------------------------
enum class DatagramType : std::uint8_t {
    GroupBeacon = 1,     // sealed with the group discovery key
    ReceiverBeacon = 2,  // public; only while "let nearby people send to me" is on
    Probe = 3,           // "please announce yourself now"; answered by unicast
    PairingBeacon = 4,   // public; only while this device shows a pairing code
};

enum ProbeWant : std::uint8_t {
    kProbeGroup = 1,
    kProbeReceivers = 2,
    kProbePairing = 4,
};

struct GroupBeacon {
    QByteArray deviceId;
    quint16 port = 0;
    qint64 timestamp = 0;  // seconds since epoch
};

struct ReceiverBeacon {
    QString name;
    Key32 publicKey{};
    quint16 port = 0;
};

struct PairingBeacon {
    QByteArray sessionId;
    QString name;
    quint16 port = 0;
};

struct Datagram {
    DatagramType type = DatagramType::Probe;
    QByteArray body;  // still sealed for GroupBeacon
};

namespace Discovery {
QByteArray encodeGroupBeacon(const GroupBeacon& beacon, const Key32& discoveryKey);
std::optional<GroupBeacon> decodeGroupBeacon(const Datagram& datagram, const Key32& discoveryKey);

QByteArray encodeReceiverBeacon(const ReceiverBeacon& beacon);
std::optional<ReceiverBeacon> decodeReceiverBeacon(const Datagram& datagram);

QByteArray encodePairingBeacon(const PairingBeacon& beacon);
std::optional<PairingBeacon> decodePairingBeacon(const Datagram& datagram);

QByteArray encodeProbe(std::uint8_t wants);
std::uint8_t decodeProbe(const Datagram& datagram);

std::optional<Datagram> parse(QByteArrayView bytes);
} // namespace Discovery

// ---------------------------------------------------------------------------
// TCP sessions: an 8-byte plaintext preamble selects the mode, then Noise (or
// CPace) messages follow, each prefixed with a 16-bit big-endian length.
// ---------------------------------------------------------------------------
enum class SessionMode : std::uint8_t {
    Member = 1,   // Noise_KK between paired devices
    Send = 2,     // Noise_XX, sending a picture to someone nearby
    Pairing = 3,  // CPace with the six-digit code
};

inline constexpr int kPreambleSize = 8;
QByteArray encodePreamble(SessionMode mode);
std::optional<SessionMode> decodePreamble(QByteArrayView bytes);

QByteArray noisePrologue(SessionMode mode);

// A frame is a 16-bit length and then at most this many bytes.
inline constexpr int kMaxFramePayload = 65535;

// Messages inside an established session: one type byte, then the body.
enum class MessageType : std::uint8_t {
    Hello = 1,       // CBOR: name, roster, TCP port (member sessions only)
    Offer = 2,       // CBOR: id, size, sha256, width, height, thumbnail, name
    Accept = 3,      // CBOR: id
    Reject = 4,      // CBOR: id, reason
    Chunk = 5,       // raw image bytes for the transfer in progress
    Done = 6,        // CBOR: id
    Ack = 7,         // CBOR: id, ok
    Roster = 8,      // CBOR: roster update, TCP port
    Ping = 9,
    Pong = 10,
    Cancel = 11,     // CBOR: id. Handled when received; this version never sends it.

    // 20 is unused: the CPace confirmation tags travel in handshake frames.
    PairIdentity = 21,  // CBOR: device record of the joining device
    PairGroup = 22,     // CBOR: full group state for the joining device, the adder's id and TCP port
    PairDone = 23,
    PairFailed = 24,    // no body
};

enum class RejectReason : int {
    Declined = 1,
    Busy = 2,
    TooLarge = 3,
    NotReceiving = 4,
    Invalid = 5,
    TimedOut = 6,  // the user did not answer in time
};

struct Message {
    MessageType type = MessageType::Ping;
    QByteArray body;

    QCborMap cbor() const;
};

QByteArray encodeMessage(MessageType type, const QCborMap& body = {});
QByteArray encodeRawMessage(MessageType type, QByteArrayView body);
std::optional<Message> decodeMessage(QByteArrayView bytes);

// Incremental reader for length-prefixed frames on a TCP stream.
class FrameReader
{
public:
    void append(QByteArrayView bytes) { m_buffer.append(bytes.data(), bytes.size()); }
    std::optional<QByteArray> next();
    qsizetype buffered() const { return m_buffer.size(); }

private:
    QByteArray m_buffer;
};

QByteArray frame(QByteArrayView payload);

} // namespace SnapTray::Sync
