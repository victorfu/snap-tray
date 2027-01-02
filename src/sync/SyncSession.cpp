#include "sync/SyncSession.h"

#include <QTcpSocket>

namespace SnapTray::Sync {

namespace {
int g_handshakeTimeoutMs = SyncSession::kHandshakeTimeoutMs;
int g_keepAliveIntervalMs = SyncSession::kKeepAliveIntervalMs;
int g_idleTimeoutMs = SyncSession::kIdleTimeoutMs;

// Sent in place of the first handshake reply when a nearby send is refused.
// One byte can never be a valid Noise XX message.
const QByteArray& refusalFrame()
{
    static const QByteArray kFrame(1, '\xff');
    return kFrame;
}
} // namespace

QString describeFailure(SessionFailure failure)
{
    switch (failure) {
    case SessionFailure::None: return QStringLiteral("none");
    case SessionFailure::ConnectFailed: return QStringLiteral("connect failed");
    case SessionFailure::Timeout: return QStringLiteral("timeout");
    case SessionFailure::Handshake: return QStringLiteral("handshake failed");
    case SessionFailure::WrongCode: return QStringLiteral("wrong pairing code");
    case SessionFailure::NotAllowed: return QStringLiteral("not allowed");
    case SessionFailure::ConnectionLost: return QStringLiteral("connection lost");
    case SessionFailure::Protocol: return QStringLiteral("protocol error");
    case SessionFailure::Closed: return QStringLiteral("closed");
    }
    return QString();
}

int SyncSession::handshakeTimeoutMs()
{
    return g_handshakeTimeoutMs;
}

void SyncSession::setTimeoutsForTesting(int handshakeMs, int keepAliveMs, int idleMs)
{
    g_handshakeTimeoutMs = handshakeMs;
    g_keepAliveIntervalMs = keepAliveMs;
    g_idleTimeoutMs = idleMs;
}

SyncSession::SyncSession(QObject* parent)
    : QObject(parent)
{
    m_handshakeTimer.setSingleShot(true);
    connect(&m_handshakeTimer, &QTimer::timeout, this, [this] { fail(SessionFailure::Timeout); });
    connect(&m_keepAliveTimer, &QTimer::timeout, this, [this] { send(MessageType::Ping); });
    m_idleTimer.setSingleShot(true);
    connect(&m_idleTimer, &QTimer::timeout, this, [this] { fail(SessionFailure::Timeout); });
    m_closeTimer.setSingleShot(true);
    connect(&m_closeTimer, &QTimer::timeout, this, [this] { fail(SessionFailure::Timeout); });
}

SyncSession::~SyncSession()
{
    m_policy.localStatic.wipe();
    m_initiatorConfig.localStatic.wipe();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
    }
}

SyncSession* SyncSession::connectTo(const QHostAddress& address, quint16 port, InitiatorConfig config,
                                    QObject* parent)
{
    auto* session = new SyncSession(parent);
    session->m_initiator = true;
    session->m_mode = config.mode;
    session->m_initiatorConfig = std::move(config);
    session->m_peerAddress = address;
    session->m_peerPort = port;
    auto* socket = new QTcpSocket(session);
    session->attachSocket(socket);
    connect(socket, &QTcpSocket::connected, session, &SyncSession::onConnected);
    session->m_handshakeTimer.start(g_handshakeTimeoutMs);
    socket->connectToHost(address, port);
    return session;
}

SyncSession* SyncSession::acceptIncoming(QTcpSocket* socket, ResponderPolicy policy, QObject* parent)
{
    auto* session = new SyncSession(parent);
    session->m_policy = std::move(policy);
    socket->setParent(session);
    session->m_peerAddress = socket->peerAddress();
    session->m_peerPort = socket->peerPort();
    session->attachSocket(socket);
    session->m_handshakeTimer.start(g_handshakeTimeoutMs);
    if (socket->bytesAvailable() > 0) {
        QMetaObject::invokeMethod(session, &SyncSession::onReadyRead, Qt::QueuedConnection);
    }
    return session;
}

void SyncSession::attachSocket(QTcpSocket* socket)
{
    m_socket = socket;
    connect(socket, &QTcpSocket::readyRead, this, &SyncSession::onReadyRead);
    connect(socket, &QTcpSocket::disconnected, this, &SyncSession::onDisconnected);
    connect(socket, &QTcpSocket::bytesWritten, this, &SyncSession::onBytesWritten);
    connect(socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (m_closing && error == QAbstractSocket::RemoteHostClosedError) {
            return;
        }
        if (m_refused) {
            fail(SessionFailure::NotAllowed);  // the refused sender hung up
            return;
        }
        // The peer's last frame (such as a refusal) may arrive with its close.
        if (drainBufferedFrames()) {
            return;
        }
        if (!m_established && m_initiator && m_socket && m_socket->state() != QAbstractSocket::ConnectedState) {
            fail(SessionFailure::ConnectFailed);
        } else {
            fail(SessionFailure::ConnectionLost);
        }
    });
}

QByteArray SyncSession::prologue() const
{
    QByteArray value = noisePrologue(*m_mode);
    if (*m_mode == SessionMode::Member) {
        value += m_initiator ? m_initiatorConfig.groupId : m_policy.groupId;
    }
    return value;
}

void SyncSession::onConnected()
{
    m_peerAddress = m_socket->peerAddress();
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_socket->write(encodePreamble(*m_mode));

    switch (*m_mode) {
    case SessionMode::Member:
    case SessionMode::Send: {
        const NoisePattern pattern = *m_mode == SessionMode::Member ? NoisePattern::KK : NoisePattern::XX;
        if (pattern == NoisePattern::KK && !m_initiatorConfig.remoteStatic) {
            fail(SessionFailure::Protocol);
            return;
        }
        m_noise = std::make_unique<NoiseHandshake>(
            pattern, NoiseRole::Initiator, m_initiatorConfig.localStatic,
            pattern == NoisePattern::KK ? m_initiatorConfig.remoteStatic : std::nullopt, prologue());
        const auto message = m_noise->writeMessage();
        if (!message) {
            fail(SessionFailure::Handshake);
            return;
        }
        writeFrame(*message);
        break;
    }
    case SessionMode::Pairing:
        m_pairing = std::make_unique<CPacePairing>(PairingRole::Initiator, m_initiatorConfig.pairing.code,
                                                   m_initiatorConfig.pairing.sessionId);
        writeFrame(m_pairing->share());
        break;
    }
}

void SyncSession::onReadyRead()
{
    if (!m_socket || m_finished) {
        return;
    }
    if (m_refused) {
        m_socket->readAll();  // the refused sender's handshake: ignored
        return;
    }
    if (m_closing) {
        // Closing is final: nothing the peer sends from here on is acted on,
        // and it does not keep the connection alive.
        m_socket->readAll();
        return;
    }
    if (!m_mode) {
        // Responder: the first 8 bytes choose the mode.
        const QByteArray bytes = m_socket->read(kPreambleSize - m_preambleBuffer.size());
        m_preambleBuffer.append(bytes);
        if (m_preambleBuffer.size() < kPreambleSize) {
            return;
        }
        if (!processPreamble()) {
            return;
        }
    }
    m_reader.append(m_socket->readAll());
    if (m_established && !m_awaitingPeerProof) {
        m_idleTimer.start(g_idleTimeoutMs);
    }
    // A message handler can close the session while its reply is still queued.
    while (!m_finished && !m_closing) {
        auto next = m_reader.next();
        if (!next) {
            break;
        }
        processFrame(*next);
    }
}

bool SyncSession::processPreamble()
{
    const auto mode = decodePreamble(m_preambleBuffer);
    if (!mode) {
        fail(SessionFailure::Protocol);
        return false;
    }
    m_mode = mode;
    bool allowed = false;
    switch (*mode) {
    case SessionMode::Member:
        allowed = m_policy.memberKeys && !m_policy.memberKeys().isEmpty();
        break;
    case SessionMode::Send:
        allowed = m_policy.acceptsSend && m_policy.acceptsSend();
        break;
    case SessionMode::Pairing:
        allowed = m_policy.pairing && m_policy.pairing().has_value();
        break;
    }
    if (!allowed) {
        if (*mode == SessionMode::Send) {
            // Tell the sender why, so it can say "not receiving" instead of
            // "could not connect". Unauthenticated, so it only picks a message.
            // Then wait for the sender to hang up: closing first would answer
            // its handshake bytes with a reset, which can discard the refusal
            // before it is read. The handshake timeout still bounds the wait.
            writeFrame(refusalFrame());
            m_refused = true;
            return false;
        }
        fail(SessionFailure::NotAllowed);
        return false;
    }
    return true;
}

void SyncSession::processFrame(const QByteArray& frame)
{
    if (m_established) {
        handleTransportFrame(frame);
    } else if (!m_initiator && !m_noise && !m_pairing) {
        handleResponderFirstFrame(frame);
    } else {
        handleHandshakeFrame(frame);
    }
}

void SyncSession::handleResponderFirstFrame(const QByteArray& frame)
{
    switch (*m_mode) {
    case SessionMode::Member: {
        // KK needs the initiator's static key up front. Rather than reveal who
        // is connecting in the clear, try each member; only the right one
        // decrypts the first message.
        const QList<Key32> candidates = m_policy.memberKeys();
        for (const Key32& candidate : candidates) {
            auto handshake = std::make_unique<NoiseHandshake>(NoisePattern::KK, NoiseRole::Responder,
                                                              m_policy.localStatic, candidate, prologue());
            if (handshake->readMessage(frame)) {
                m_noise = std::move(handshake);
                m_peerStatic = candidate;
                break;
            }
        }
        if (!m_noise) {
            fail(SessionFailure::Handshake);
            return;
        }
        const auto reply = m_noise->writeMessage();
        if (!reply) {
            fail(SessionFailure::Handshake);
            return;
        }
        writeFrame(*reply);
        establishWith(m_noise->split());
        return;
    }
    case SessionMode::Send: {
        m_noise = std::make_unique<NoiseHandshake>(NoisePattern::XX, NoiseRole::Responder, m_policy.localStatic,
                                                   std::nullopt, prologue());
        const auto read = m_noise->readMessage(frame);
        const auto reply = read ? m_noise->writeMessage() : std::nullopt;
        if (!reply) {
            fail(SessionFailure::Handshake);
            return;
        }
        writeFrame(*reply);
        return;
    }
    case SessionMode::Pairing: {
        const auto secret = m_policy.pairing();
        if (!secret) {
            fail(SessionFailure::NotAllowed);
            return;
        }
        // Each share answered is one guess at the code, whether or not the
        // peer ever sends a tag, so it is counted before we answer.
        if (!m_policy.claimPairingAttempt || !m_policy.claimPairingAttempt()) {
            fail(SessionFailure::NotAllowed);
            return;
        }
        m_pairing = std::make_unique<CPacePairing>(PairingRole::Responder, secret->code, secret->sessionId);
        if (!m_pairing->receivePeerShare(frame)) {
            fail(SessionFailure::Handshake);
            return;
        }
        // Only our share: the initiator confirms first. CPace already limits a
        // guesser to one online guess per connection; this order also means we
        // never confirm anything to a peer that has not proven the code.
        writeFrame(m_pairing->share());
        m_pairingAwaitingTag = true;
        return;
    }
    }
}

void SyncSession::handleHandshakeFrame(const QByteArray& frame)
{
    if (m_initiator && *m_mode == SessionMode::Send && frame == refusalFrame()) {
        fail(SessionFailure::NotAllowed);  // the other side is not receiving
        return;
    }
    if (m_pairing) {
        // Initiator: share -> (responder share) -> our tag -> (responder tag).
        if (m_initiator && !m_pairingAwaitingTag) {
            if (frame.size() != kKeySize || !m_pairing->receivePeerShare(frame)) {
                fail(SessionFailure::Handshake);
                return;
            }
            writeFrame(m_pairing->confirmationTag());
            m_pairingAwaitingTag = true;
        } else if (m_initiator) {
            if (!m_pairing->verifyPeerConfirmation(frame)) {
                fail(SessionFailure::WrongCode);
                return;
            }
            establishWith(m_pairing->ciphers());
        } else if (m_pairingAwaitingTag) {
            // A wrong code ends the session without our tag: a peer that has
            // not proven the code gets no confirmation from us.
            if (!m_pairing->verifyPeerConfirmation(frame)) {
                fail(SessionFailure::WrongCode);
                return;
            }
            writeFrame(m_pairing->confirmationTag());
            establishWith(m_pairing->ciphers());
        } else {
            fail(SessionFailure::Protocol);
        }
        return;
    }

    if (!m_noise || !m_noise->readMessage(frame)) {
        fail(SessionFailure::Handshake);
        return;
    }
    // Checked before our last message goes out: it carries our own key, which
    // only the receiver we picked should learn.
    if (m_initiator && m_initiatorConfig.remoteStatic && m_noise->remoteStatic()
        && m_noise->remoteStatic() != m_initiatorConfig.remoteStatic) {
        fail(SessionFailure::Handshake);  // the receiver is not the one we saw announced
        return;
    }
    if (m_noise->isMyTurn()) {
        const auto reply = m_noise->writeMessage();
        if (!reply) {
            fail(SessionFailure::Handshake);
            return;
        }
        writeFrame(*reply);
    }
    if (!m_noise->isFinished()) {
        return;
    }
    m_peerStatic = m_noise->remoteStatic();
    if (m_initiator && m_initiatorConfig.remoteStatic && m_peerStatic != m_initiatorConfig.remoteStatic) {
        // The receiver is not the one we saw announced.
        fail(SessionFailure::Handshake);
        return;
    }
    establishWith(m_noise->split());
}

void SyncSession::establishWith(std::optional<NoiseHandshake::TransportCiphers> ciphers)
{
    if (!ciphers) {
        fail(SessionFailure::Handshake);
        return;
    }
    becomeEstablished(std::move(*ciphers));
}

void SyncSession::becomeEstablished(NoiseHandshake::TransportCiphers ciphers)
{
    m_ciphers = std::move(ciphers);
    m_noise.reset();
    m_pairing.reset();
    m_established = true;
    if (!m_initiator && *m_mode == SessionMode::Member) {
        // A recorded KK first message can be replayed, and we would answer
        // it. Only a peer holding the keys can send the next message, so
        // wait for it (the handshake timeout still applies) before telling
        // anyone this session is real.
        m_awaitingPeerProof = true;
        return;
    }
    finishEstablishing();
}

void SyncSession::finishEstablishing()
{
    m_awaitingPeerProof = false;
    m_handshakeTimer.stop();
    m_idleTimer.start(g_idleTimeoutMs);
    if (*m_mode == SessionMode::Member) {
        m_keepAliveTimer.start(g_keepAliveIntervalMs);
    }
    emit established();
}

void SyncSession::handleTransportFrame(const QByteArray& frame)
{
    auto plaintext = m_ciphers->receive.decryptWithAd({}, frame);
    if (!plaintext) {
        fail(SessionFailure::Protocol);
        return;
    }
    auto message = decodeMessage(*plaintext);
    if (!message) {
        fail(SessionFailure::Protocol);
        return;
    }
    if (m_awaitingPeerProof) {
        finishEstablishing();
        if (m_finished || m_closing) {
            return;  // whoever heard established() did not want this peer
        }
    }
    if (message->type == MessageType::Ping) {
        // Only member sessions keep each other alive. A peer that sends Pings
        // without reading the answers must not grow our write buffer.
        if (*m_mode == SessionMode::Member && pendingBytes() < kDrainThreshold) {
            send(MessageType::Pong);
        }
        return;
    }
    if (message->type == MessageType::Pong) {
        return;
    }
    emit messageReceived(*message);
}

void SyncSession::writeFrame(const QByteArray& payload)
{
    if (m_socket) {
        m_socket->write(frame(payload));
    }
}

bool SyncSession::send(MessageType type, const QCborMap& body)
{
    return sendRaw(type, body.isEmpty() ? QByteArray() : body.toCborValue().toCbor());
}

bool SyncSession::sendRaw(MessageType type, QByteArrayView body)
{
    if (!isEstablished() || m_finished || m_closing || !m_socket) {
        return false;
    }
    const QByteArray plaintext = encodeRawMessage(type, body);
    if (plaintext.size() + kMacSize > kNoiseMaxMessageSize) {
        // The peer may be waiting for this message: end the session rather
        // than leave it waiting.
        qWarning() << "DeviceSync: a message of" << plaintext.size() << "bytes is too large to send";
        fail(SessionFailure::Protocol);
        return false;
    }
    auto ciphertext = m_ciphers->send.encryptWithAd({}, plaintext);
    if (!ciphertext) {
        fail(SessionFailure::Protocol);
        return false;
    }
    writeFrame(*ciphertext);
    if (*m_mode == SessionMode::Member && type != MessageType::Ping) {
        m_keepAliveTimer.start(g_keepAliveIntervalMs);
    }
    return true;
}

qint64 SyncSession::pendingBytes() const
{
    return m_socket ? m_socket->bytesToWrite() : 0;
}

void SyncSession::onBytesWritten()
{
    if (!m_socket) {
        return;
    }
    if (m_closing) {
        if (m_socket->bytesToWrite() == 0) {
            m_socket->disconnectFromHost();
        } else {
            m_closeTimer.start(g_handshakeTimeoutMs);  // still draining
        }
        return;
    }
    // Members send keep-alives in both directions. A local socket buffer
    // accepting our ping says nothing about whether the peer is still there.
    // Nearby transfers have no keep-alives and can be silent while draining.
    if (isEstablished() && m_mode != SessionMode::Member) {
        m_idleTimer.start(g_idleTimeoutMs);
    }
    if (isEstablished() && m_socket->bytesToWrite() < kDrainThreshold) {
        emit drained();
    }
}

void SyncSession::close()
{
    if (m_finished || m_closing) {
        return;
    }
    m_closing = true;
    m_keepAliveTimer.stop();
    m_idleTimer.stop();
    // A peer that stops reading would hold the connection open for ever, so
    // the wait for queued data to leave is bounded.
    m_closeTimer.start(g_handshakeTimeoutMs);
    if (m_socket && m_socket->bytesToWrite() > 0) {
        return;  // onBytesWritten finishes the close
    }
    if (m_socket) {
        m_socket->disconnectFromHost();
    }
    if (!m_socket || m_socket->state() == QAbstractSocket::UnconnectedState) {
        fail(SessionFailure::Closed);
    }
}

bool SyncSession::drainBufferedFrames()
{
    if (m_socket && !m_finished && m_socket->bytesAvailable() > 0) {
        onReadyRead();
    }
    return m_finished;
}

void SyncSession::onDisconnected()
{
    if (m_refused) {
        fail(SessionFailure::NotAllowed);
        return;
    }
    if (drainBufferedFrames()) {
        return;
    }
    fail(m_closing ? SessionFailure::Closed : SessionFailure::ConnectionLost);
}

void SyncSession::fail(SessionFailure failure)
{
    if (m_finished) {
        return;
    }
    if (failure == SessionFailure::ConnectionLost && m_initiator && m_pairing && m_pairingAwaitingTag
        && !m_established) {
        // The responder hangs up instead of answering a wrong tag.
        failure = SessionFailure::WrongCode;
    }
    m_finished = true;
    m_handshakeTimer.stop();
    m_keepAliveTimer.stop();
    m_idleTimer.stop();
    m_closeTimer.stop();
    m_noise.reset();
    m_pairing.reset();
    if (m_socket) {
        m_socket->disconnect(this);
        if (failure == SessionFailure::Closed || failure == SessionFailure::NotAllowed) {
            // Graceful: lets a refusal frame reach the peer.
            m_socket->disconnectFromHost();
        } else {
            m_socket->abort();
        }
    }
    // Emit later: callers often close a session while walking their own
    // session lists, and a synchronous signal would let them be mutated.
    QMetaObject::invokeMethod(
        this, [this, failure] { emit finished(failure); }, Qt::QueuedConnection);
}

} // namespace SnapTray::Sync
