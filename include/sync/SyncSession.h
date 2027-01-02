#pragma once

#include "sync/CPacePairing.h"
#include "sync/NoiseHandshake.h"
#include "sync/SyncProtocol.h"

#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class QTcpSocket;

namespace SnapTray::Sync {

enum class SessionFailure {
    None,
    ConnectFailed,
    Timeout,
    Handshake,
    WrongCode,
    NotAllowed,
    ConnectionLost,
    Protocol,
    Closed,  // closed on purpose by this side
};

struct PairingSecret {
    QByteArray code;
    QByteArray sessionId;
};

// What an incoming connection may do, decided per connection.
struct ResponderPolicy {
    KeyPair localStatic;
    QByteArray groupId;
    std::function<QList<Key32>()> memberKeys;                    // Member mode
    std::function<bool()> acceptsSend;                           // Send mode
    std::function<std::optional<PairingSecret>()> pairing;       // Pairing mode
    // Pairing mode: called when a peer's share arrives, i.e. once per guess at
    // the code. Returning false refuses the guess (attempts used up).
    std::function<bool()> claimPairingAttempt;
};

struct InitiatorConfig {
    SessionMode mode = SessionMode::Member;
    KeyPair localStatic;
    std::optional<Key32> remoteStatic;  // required for Member; checked for Send
    QByteArray groupId;                 // Member
    PairingSecret pairing;              // Pairing
};

// One TCP connection: preamble, then a Noise_KK / Noise_XX / CPace handshake,
// then encrypted messages. It knows nothing about pictures or rosters; that
// is SyncService's job.
class SyncSession : public QObject
{
    Q_OBJECT

public:
    static SyncSession* connectTo(const QHostAddress& address, quint16 port, InitiatorConfig config,
                                  QObject* parent = nullptr);
    static SyncSession* acceptIncoming(QTcpSocket* socket, ResponderPolicy policy,
                                       QObject* parent = nullptr);
    ~SyncSession() override;

    std::optional<SessionMode> mode() const { return m_mode; }
    bool isInitiator() const { return m_initiator; }
    // True once the peer has proven its keys (for a Member responder, after
    // its first transport message).
    bool isEstablished() const { return m_established && !m_awaitingPeerProof; }
    bool isFinished() const { return m_finished; }
    // A graceful close can still have queued writes, but accepts no new work.
    bool isClosingOrFinished() const { return m_closing || m_finished; }
    std::optional<Key32> peerStatic() const { return m_peerStatic; }
    QHostAddress peerAddress() const { return m_peerAddress; }
    quint16 peerPort() const { return m_peerPort; }

    bool send(MessageType type, const QCborMap& body = {});
    bool sendRaw(MessageType type, QByteArrayView body);
    qint64 pendingBytes() const;

    // Close gracefully once queued data is written, or after the handshake
    // timeout without progress. From this call on, nothing more is read from
    // the peer and no further messageReceived() is emitted.
    void close();

    static constexpr int kHandshakeTimeoutMs = 10000;
    static constexpr int kKeepAliveIntervalMs = 30000;
    static constexpr int kIdleTimeoutMs = 90000;
    static constexpr qint64 kDrainThreshold = 1024 * 1024;

    // The handshake timeout in effect, including a test override.
    static int handshakeTimeoutMs();

    // Shorter timeouts for tests.
    static void setTimeoutsForTesting(int handshakeMs, int keepAliveMs, int idleMs);

signals:
    void established();
    void messageReceived(const SnapTray::Sync::Message& message);
    void drained();
    void finished(SnapTray::Sync::SessionFailure failure);

private:
    explicit SyncSession(QObject* parent);
    void attachSocket(QTcpSocket* socket);
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    // Process frames that arrived just before a close or error; true if that
    // finished the session.
    bool drainBufferedFrames();
    void onBytesWritten();
    void processFrame(const QByteArray& frame);
    bool processPreamble();
    void handleHandshakeFrame(const QByteArray& frame);
    void handleResponderFirstFrame(const QByteArray& frame);
    void handleTransportFrame(const QByteArray& frame);
    void writeFrame(const QByteArray& payload);
    void establishWith(std::optional<NoiseHandshake::TransportCiphers> ciphers);
    void becomeEstablished(NoiseHandshake::TransportCiphers ciphers);
    void finishEstablishing();
    void fail(SessionFailure failure);
    QByteArray prologue() const;

    QPointer<QTcpSocket> m_socket;
    QHostAddress m_peerAddress;
    quint16 m_peerPort = 0;
    bool m_initiator = false;
    std::optional<SessionMode> m_mode;
    InitiatorConfig m_initiatorConfig;
    ResponderPolicy m_policy;
    QByteArray m_preambleBuffer;
    FrameReader m_reader;
    std::unique_ptr<NoiseHandshake> m_noise;
    std::unique_ptr<CPacePairing> m_pairing;
    bool m_pairingAwaitingTag = false;
    std::optional<NoiseHandshake::TransportCiphers> m_ciphers;
    std::optional<Key32> m_peerStatic;
    bool m_established = false;
    bool m_awaitingPeerProof = false;
    bool m_finished = false;
    bool m_closing = false;
    bool m_refused = false;  // responder: sent a refusal, waiting for the peer to hang up
    QTimer m_handshakeTimer;
    QTimer m_keepAliveTimer;
    QTimer m_idleTimer;
    QTimer m_closeTimer;  // bounds how long close() waits for queued data to leave
};

QString describeFailure(SessionFailure failure);

} // namespace SnapTray::Sync
