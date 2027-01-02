#include "sync/SyncService.h"

#include "sync/CPacePairing.h"
#include "sync/SyncImageCodec.h"

#include <QCborArray>
#include <QFutureWatcher>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtConcurrent/QtConcurrentRun>

namespace SnapTray::Sync {

namespace {
constexpr int kGroupBeaconIntervalMs = 20000;
constexpr int kReceiverBeaconIntervalMs = 2000;
constexpr int kPairingBeaconIntervalMs = 1000;
constexpr int kNearbyExpiryCheckMs = 2000;
constexpr qint64 kNearbyLifetimeMs = 8000;
constexpr int kRetryIntervalMs = 60000;
constexpr int kPairingCollectMs = 2500;
constexpr int kMemberConnectDelayMs = 3000;
// Dials to one device that have not finished their handshake. More than one
// is allowed so that a dial to a wrong address (a replayed announcement)
// cannot hold back the dial to the right one.
constexpr int kMaxPendingDialsPerDevice = 3;
constexpr int kPromptTimeoutMs = 60000;
constexpr int kSenderAcceptTimeoutMs = 75000;
constexpr int kSubnetScanDelayMs = 1500;
constexpr qint64 kSubnetScanCooldownMs = 60000;
constexpr int kTransferIdSize = 16;
constexpr int kSha256Size = 32;

constexpr int kReceiveModeTickMs = 1000;
constexpr int kReceiveModeExpired = -1;  // setReceiveMode(): the time ran out
constexpr int kNearbyChangedCoalesceMs = 250;

// Rate limits for things strangers can trigger. Each kind has its own table,
// and each table forgets a host once its own window has passed.
constexpr int kMaxProbeRepliesPerWindow = 4;
constexpr qint64 kProbeWindowMs = 2000;
constexpr int kMaxConnectionsPerWindow = 30;
constexpr qint64 kConnectionWindowMs = 60000;
constexpr int kMaxSendRequestsPerWindow = 3;
constexpr qint64 kSendRequestWindowMs = 60000;
constexpr int kMaxRateKeys = 1024;
// Connections that have not finished their handshake; each may hold a socket
// for the handshake timeout.
constexpr int kMaxUnauthenticatedSessions = 32;
// Nearby senders whose handshake finished: each holds a socket, so cap them
// and close any that do not keep a transfer moving.
constexpr int kMaxStrangerSessions = 8;
constexpr int kStrangerIdleMs = 15000;
int g_strangerIdleMs = kStrangerIdleMs;
// Pairing announcements are unauthenticated: take at most one per host.
constexpr int kMaxPairingCandidates = 16;
// Receiver announcements are unauthenticated too: bound the list.
constexpr int kMaxNearbyReceivers = 64;
constexpr int kMaxNearbyReceiversPerHost = 2;
constexpr qint64 kMaxBeaconAgeSeconds = 300;  // allows for clock drift between devices

enum OfferField : int {
    kOfferId = 0, kOfferSize = 1, kOfferSha = 2, kOfferWidth = 3, kOfferHeight = 4, kOfferThumb = 5, kOfferName = 6,
};
enum HelloField : int { kHelloName = 0, kHelloGroup = 1, kHelloPort = 2 };
enum PairGroupField : int { kPairGroup = 0, kPairAdderId = 1, kPairPort = 2 };

QCborMap idBody(const QByteArray& id)
{
    QCborMap map;
    map[0] = id;
    return map;
}

SendError rejectReasonToError(qint64 reason)
{
    switch (RejectReason(reason)) {
    case RejectReason::Declined: return SendError::Rejected;
    case RejectReason::Busy: return SendError::Busy;
    case RejectReason::TooLarge: return SendError::TooLarge;
    case RejectReason::NotReceiving: return SendError::NotReceiving;
    case RejectReason::Invalid: return SendError::Failed;
    case RejectReason::TimedOut: return SendError::Timeout;
    }
    return SendError::Failed;
}

// Why a send session ended before the transfer finished, as the sender sees it.
SendError sessionFailureToSendError(SessionFailure failure, bool wasEstablished)
{
    switch (failure) {
    case SessionFailure::Handshake:
    case SessionFailure::Protocol:
        return SendError::VerificationFailed;
    case SessionFailure::NotAllowed:
        return SendError::NotReceiving;
    case SessionFailure::Timeout:
        return wasEstablished ? SendError::Timeout : SendError::ConnectionFailed;
    case SessionFailure::ConnectFailed:
        return SendError::ConnectionFailed;
    case SessionFailure::WrongCode:
    case SessionFailure::ConnectionLost:
    case SessionFailure::Closed:
    case SessionFailure::None:
        break;
    }
    return wasEstablished ? SendError::Failed : SendError::ConnectionFailed;
}
} // namespace

SyncService::SyncService(SyncServiceConfig config, QObject* parent)
    : QObject(parent)
    , m_config(std::move(config))
    , m_store(m_config.storeDirectory, m_config.codec)
    , m_probeLimiter(kMaxProbeRepliesPerWindow, kProbeWindowMs, kMaxRateKeys)
    , m_connectionLimiter(kMaxConnectionsPerWindow, kConnectionWindowMs, kMaxRateKeys)
    , m_sendRequestLimiter(kMaxSendRequestsPerWindow, kSendRequestWindowMs, kMaxRateKeys)
{
    m_clock.start();
    m_nearbyChangedTimer.setSingleShot(true);
    m_nearbyChangedTimer.setInterval(kNearbyChangedCoalesceMs);
    connect(&m_nearbyChangedTimer, &QTimer::timeout, this, &SyncService::nearbyReceiversChanged);
    connect(&m_groupBeaconTimer, &QTimer::timeout, this, [this] {
        if (m_discovery && !m_discovery->isRunning()) {
            refresh();
        } else if (hasOtherDevices()) {
            sendGroupBeacon();
        } else if (m_discovery && !m_joining && !isReceiving()) {
            // Keep discovery responsive to permission and interface changes even before pairing.
            m_discovery->broadcast(Discovery::encodeProbe(kProbeReceivers));
        }
    });
    connect(&m_receiverBeaconTimer, &QTimer::timeout, this, [this] { sendReceiverBeacon(); });
    connect(&m_pairingBeaconTimer, &QTimer::timeout, this, [this] {
        if (m_joining && QDateTime::currentDateTimeUtc() >= m_joining->expiresAt) {
            finishJoining(false, {}, PairingError::Expired);
            return;
        }
        sendPairingBeacon();
        emit pairingStateChanged();
    });
    connect(&m_nearbyExpiryTimer, &QTimer::timeout, this, &SyncService::expireNearby);
    connect(&m_retryTimer, &QTimer::timeout, this, &SyncService::retryOfflineMembers);
    connect(&m_receiveModeTimer, &QTimer::timeout, this, [this] {
        if (!isReceiving()) {
            setReceiveMode(kReceiveModeExpired);
        } else {
            emit receiveModeChanged();
        }
    });
}

SyncService::~SyncService()
{
    stop();
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

std::optional<DeviceRecord> SyncService::selfRecord() const
{
    if (m_store.deviceId().isEmpty()) {
        return std::nullopt;
    }
    DeviceRecord record;
    record.deviceId = m_store.deviceId();
    record.publicKey = m_store.keyPair().publicKey;
    record.name = m_deviceName;
    return record;
}

bool SyncService::start(const QString& deviceName)
{
    if (m_running) {
        return true;
    }
    m_deviceName = sanitizeDeviceName(deviceName);
    if (m_deviceName.isEmpty()) {
        m_deviceName = QStringLiteral("SnapTray");
    }
    m_startError = StartError::None;
    // A reset is announced as soon as it happens: if a later step fails, the
    // next attempt loads the new files normally and would never mention it.
    bool resetAnnounced = false;
    const auto announceReset = [this, &resetAnnounced] {
        if (!resetAnnounced) {
            resetAnnounced = true;
            emit storageReset();
        }
    };
    switch (m_store.loadOrCreateIdentity()) {
    case SyncStore::IdentityLoad::Loaded:
    case SyncStore::IdentityLoad::Created:
        break;
    case SyncStore::IdentityLoad::Recreated:
        announceReset();
        break;
    case SyncStore::IdentityLoad::Failed:
        m_startError = storeStartError();
        return false;
    }
    const DeviceRecord self = *selfRecord();
    StoreRead groupRead = StoreRead::Missing;
    auto loaded = m_store.loadGroup(&groupRead);
    if (groupRead == StoreRead::Unreadable) {
        // Maybe temporary: do not replace a pairing we could not read.
        m_startError = storeStartError();
        return false;
    }
    if (groupRead == StoreRead::Corrupt) {
        if (!m_store.setAsideGroup()) {
            m_startError = StartError::Storage;
            return false;
        }
        announceReset();
    }
    const bool usable = loaded && loaded->isValid() && loaded->isActiveMember(self.deviceId)
        && loaded->device(self.deviceId)->publicKey == self.publicKey;
    if (usable) {
        m_group = *loaded;
        if (m_group.device(self.deviceId)->name != m_deviceName) {
            m_group.upsert(self);
        }
    } else {
        if (loaded) {
            // A group this identity is not part of (the identity file was
            // lost or replaced): keep it, like any file we cannot use.
            qCritical() << "DeviceSync: the saved group does not include this device's identity";
            if (!m_store.setAsideGroup()) {
                m_startError = StartError::Storage;
                return false;
            }
            announceReset();
        }
        m_group = DeviceGroup::create(self);
    }
    if (!m_store.saveGroup(m_group)) {
        m_startError = StartError::Storage;
        return false;
    }
    m_addresses = m_store.loadAddresses();

    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::AnyIPv4, m_config.tcpPort)) {
        const QString reason = m_server->errorString();
        if (!m_server->listen(QHostAddress::AnyIPv4, 0)) {
            qWarning() << "DeviceSync: cannot listen for connections" << m_server->errorString();
            delete m_server;
            m_server = nullptr;
            m_startError = StartError::Network;
            return false;
        }
        if (m_config.tcpPort != 0) {
            // Devices still find this port through announcements, but a
            // manually entered address must then name it.
            qWarning() << "DeviceSync: port" << m_config.tcpPort << "is not available (" << reason
                       << "); listening on" << m_server->serverPort();
        }
    }
    connect(m_server, &QTcpServer::newConnection, this, &SyncService::onNewConnection);

    m_discovery = new SyncDiscovery(m_config.multicastGroup, m_config.discoveryPort, m_config.announcePorts, this);
    if (!m_discovery->start()) {
        // Without UDP, devices can still connect through known addresses.
        qWarning() << "DeviceSync: discovery unavailable";
    }
    connect(m_discovery, &SyncDiscovery::datagramReceived, this, &SyncService::onDatagram);
    connect(m_discovery, &SyncDiscovery::healthChanged, this, &SyncService::discoveryAvailableChanged);

    m_groupBeaconTimer.start(kGroupBeaconIntervalMs);
    m_nearbyExpiryTimer.start(kNearbyExpiryCheckMs);
    m_retryTimer.start(kRetryIntervalMs);
    m_running = true;
    emit runningChanged(true);
    emit devicesChanged();
    refresh();
    return true;
}

void SyncService::expireJoiningForTesting()
{
    if (m_joining) {
        m_joining->expiresAt = QDateTime::currentDateTimeUtc();
    }
}

void SyncService::setStrangerIdleMsForTesting(int ms)
{
    g_strangerIdleMs = ms > 0 ? ms : kStrangerIdleMs;
}

StartError SyncService::storeStartError() const
{
    if (m_store.keyDamaged()) {
        return StartError::KeyDamaged;
    }
    return m_store.keyUnavailable() ? StartError::KeyUnavailable : StartError::Storage;
}

bool SyncService::isDiscoveryAvailable() const
{
    return m_discovery && m_discovery->isHealthy();
}

void SyncService::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    ++m_receiveGeneration;
    if (m_joining) {
        m_joining.reset();
        m_pairingBeaconTimer.stop();
    }
    m_adding.reset();
    m_receiveUntil = {};
    m_receiverBeaconTimer.stop();
    m_receiveModeTimer.stop();
    m_groupBeaconTimer.stop();
    m_nearbyExpiryTimer.stop();
    m_nearbyChangedTimer.stop();
    m_retryTimer.stop();

    const auto sessions = m_sessions.keys();
    for (SyncSession* session : sessions) {
        auto state = m_sessions.value(session);
        for (const Outgoing& outgoing : state->outgoing) {
            finishSend(outgoing.targetName, SendError::Failed, outgoing.batch);
        }
        session->disconnect(this);
        delete session;
    }
    m_sessions.clear();
    if (!m_pendingPromptId.isEmpty()) {
        const QString id = m_pendingPromptId;
        m_pendingPromptId.clear();
        emit incomingRequestClosed(id);
    }
    delete m_server;
    m_server = nullptr;
    delete m_discovery;
    m_discovery = nullptr;
    m_nearby.clear();
    m_lastMulticastReceiver.invalidate();
    m_store.saveAddresses(m_addresses);

    emit runningChanged(false);
    emit devicesChanged();
    emit nearbyReceiversChanged();
    emit receiveModeChanged();
    emit pairingStateChanged();
}

QByteArray SyncService::deviceId() const
{
    return m_store.deviceId();
}

void SyncService::setDeviceName(const QString& name)
{
    const QString cleaned = sanitizeDeviceName(name);
    if (cleaned.isEmpty() || cleaned == m_deviceName) {
        return;
    }
    m_deviceName = cleaned;
    if (m_running) {
        m_group.upsert(*selfRecord());
        persistGroup();
        broadcastRoster();
        emit devicesChanged();
    }
}

quint16 SyncService::tcpPort() const
{
    return m_server ? m_server->serverPort() : 0;
}

QString SyncService::selfFingerprint() const
{
    return m_store.deviceId().isEmpty() ? QString() : Crypto::shortFingerprint(m_store.keyPair().publicKey);
}

bool SyncService::persistGroup()
{
    if (m_store.saveGroup(m_group)) {
        return true;
    }
    qCritical() << "DeviceSync: could not save the device group; changes will be lost on restart";
    emit storageFailed();
    return false;
}

bool SyncService::allowProbeReply(const QHostAddress& from, quint16 port)
{
    Q_UNUSED(port)  // the source port is the sender's choice; limit per host
    return m_probeLimiter.consume(from.toString(), m_clock.elapsed());
}

bool SyncService::allowConnection(const QHostAddress& from)
{
    return m_connectionLimiter.consume(from.toString(), m_clock.elapsed());
}

// ---------------------------------------------------------------------------
// Sessions
// ---------------------------------------------------------------------------

ResponderPolicy SyncService::responderPolicy()
{
    ResponderPolicy policy;
    policy.localStatic = m_store.keyPair();
    policy.groupId = m_group.groupId();
    policy.memberKeys = [this] {
        QList<Key32> keys;
        for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
            keys.append(record.publicKey);
        }
        // Removed devices are answered too, only to be told that they were
        // removed (see onMemberEstablished): one that was away would
        // otherwise keep calling for ever.
        for (const DeviceRecord& record : m_group.removedMembers()) {
            keys.append(record.publicKey);
        }
        return keys;
    };
    policy.acceptsSend = [this] { return isReceiving(); };
    policy.pairing = [this]() -> std::optional<PairingSecret> {
        if (!m_joining || QDateTime::currentDateTimeUtc() >= m_joining->expiresAt) {
            return std::nullopt;
        }
        return PairingSecret{m_joining->code, m_joining->sessionId};
    };
    policy.claimPairingAttempt = [this] {
        if (!m_joining || m_joining->attempts >= kMaxPairingAttempts) {
            return false;
        }
        ++m_joining->attempts;
        return true;
    };
    return policy;
}

void SyncService::onNewConnection()
{
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        if (unauthenticatedSessionCount() >= kMaxUnauthenticatedSessions || !allowConnection(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        attachSession(SyncSession::acceptIncoming(socket, responderPolicy(), this));
    }
}

SyncService::SessionState* SyncService::attachSession(SyncSession* session)
{
    auto state = std::make_shared<SessionState>();
    state->session = session;
    m_sessions.insert(session, state);
    connect(session, &SyncSession::established, this, [this, session] { onSessionEstablished(session); });
    connect(session, &SyncSession::messageReceived, this,
            [this, session](const Message& message) { onSessionMessage(session, message); });
    connect(session, &SyncSession::drained, this, [this, session] { pumpOutgoing(session); });
    connect(session, &SyncSession::finished, this,
            [this, session](SessionFailure failure) { onSessionFinished(session, failure); });
    return state.get();
}

int SyncService::unauthenticatedSessionCount() const
{
    int count = 0;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (!it.key()->isInitiator() && !it.key()->isEstablished() && !it.key()->isFinished()) {
            ++count;
        }
    }
    return count;
}

bool SyncService::hasPairingResponderInProgress() const
{
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        const SyncSession* session = it.key();
        if (session->mode() == SessionMode::Pairing && !session->isInitiator() && !session->isFinished()) {
            return true;
        }
    }
    return false;
}

SyncService::SessionState* SyncService::stateFor(SyncSession* session)
{
    const auto it = m_sessions.constFind(session);
    return it == m_sessions.constEnd() ? nullptr : it->get();
}

void SyncService::onSessionEstablished(SyncSession* session)
{
    SessionState* state = stateFor(session);
    if (!state) {
        return;
    }
    switch (*session->mode()) {
    case SessionMode::Member:
        onMemberEstablished(session, *state);
        break;
    case SessionMode::Pairing:
        if (!session->isInitiator()) {
            // We are joining: introduce ourselves to the device that typed the code.
            session->send(MessageType::PairIdentity, selfRecord()->toCbor());
        }
        break;
    case SessionMode::Send:
        if (session->isInitiator()) {
            startNextOutgoing(session);
        } else {
            onStrangerEstablished(session, *state);
        }
        break;
    }
}

int SyncService::strangerSessionCount() const
{
    int count = 0;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        const SyncSession* session = it.key();
        if (session->mode() == SessionMode::Send && !session->isInitiator() && session->isEstablished()
            && !session->isFinished()) {
            ++count;
        }
    }
    return count;
}

void SyncService::onStrangerEstablished(SyncSession* session, SessionState& state)
{
    // A finished handshake proves only that the sender owns a key, not that
    // we want it: bound how many such connections exist and how long they
    // may sit without moving a transfer forward.
    if (!isReceiving() || strangerSessionCount() > kMaxStrangerSessions) {
        session->close();
        return;
    }
    auto* timer = new QTimer(session);
    timer->setInterval(g_strangerIdleMs);
    connect(timer, &QTimer::timeout, this, [this, session] {
        SessionState* current = stateFor(session);
        if (!current) {
            return;
        }
        // Waiting for the user to answer, or for our own decoder before the
        // Ack, is progress the sender cannot make.
        if (current->ackPending) {
            return;
        }
        const bool awaitingUser = current->incoming && !current->incoming->accepted;
        const qint64 progress = current->incoming ? current->incoming->data.size() : -1;
        if (!awaitingUser && (!current->incoming || progress == current->strangerProgress)) {
            session->close();
            return;
        }
        current->strangerProgress = progress;
    });
    timer->start();
    state.strangerTimer = timer;
}

void SyncService::closeStrangerSessions(bool keepAccepted)
{
    QList<SyncSession*> toClose;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* session = it.key();
        if (session->mode() != SessionMode::Send || session->isInitiator() || session->isFinished()) {
            continue;
        }
        if (keepAccepted && ((*it)->ackPending || ((*it)->incoming && (*it)->incoming->accepted))) {
            continue;  // the user already said yes; let it finish
        }
        (*it)->closedLocally = true;
        toClose.append(session);
    }
    for (SyncSession* session : toClose) {
        session->close();
    }
}

void SyncService::closePairingResponders()
{
    // A session's handshake proved the code of the window it started in.
    // Once that window ends it must not adopt a group in a later window.
    QList<SyncSession*> toClose;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* session = it.key();
        if (session->mode() == SessionMode::Pairing && !session->isInitiator() && !session->isFinished()) {
            toClose.append(session);
        }
    }
    for (SyncSession* session : toClose) {
        session->close();
    }
}

void SyncService::onSessionMessage(SyncSession* session, const Message& message)
{
    SessionState* state = stateFor(session);
    if (!state) {
        return;
    }
    switch (message.type) {
    case MessageType::Hello:
    case MessageType::Roster:
        if (*session->mode() == SessionMode::Member) {
            handleRoster(session, message.cbor());
        }
        return;
    case MessageType::PairIdentity:
    case MessageType::PairGroup:
    case MessageType::PairDone:
    case MessageType::PairFailed:
        if (*session->mode() == SessionMode::Pairing) {
            handlePairingMessage(session, *state, message);
        }
        return;
    default:
        if (*session->mode() != SessionMode::Pairing) {
            handleTransferMessage(session, *state, message);
        }
        return;
    }
}

void SyncService::onSessionFinished(SyncSession* session, SessionFailure failure)
{
    const auto state = m_sessions.take(session);
    session->deleteLater();
    if (!state) {
        return;
    }
    const bool wasEstablished = session->isEstablished();
    if (failure != SessionFailure::None && failure != SessionFailure::Closed) {
        const QString what = describeFailure(failure);
        if (failure == SessionFailure::Handshake || failure == SessionFailure::Protocol
            || failure == SessionFailure::WrongCode) {
            qWarning() << "DeviceSync: session with" << session->peerAddress().toString() << "ended:" << what;
        } else {
            qDebug() << "DeviceSync: session with" << session->peerAddress().toString() << "ended:" << what;
        }
    }
    if (!state->outgoing.isEmpty()) {
        failOutgoing(*state, sessionFailureToSendError(failure, wasEstablished));
    }
    if (state->preparingOutcome) {
        *state->preparingOutcome = sessionFailureToSendError(failure, wasEstablished);
    }
    if (state->incoming && state->incoming->accepted && !state->closedLocally) {
        // The sender went away part way through a picture we agreed to take.
        emit receiveFailed(state->incoming->senderName);
    }
    if (m_pendingPromptSession == session && !m_pendingPromptId.isEmpty()) {
        const QString id = m_pendingPromptId;
        m_pendingPromptId.clear();
        m_pendingPromptSession.clear();
        emit incomingRequestClosed(id);
    }

    const auto mode = session->mode();
    if (mode == SessionMode::Pairing) {
        if (!session->isInitiator() && !wasEstablished && m_joining
            && m_joining->attempts >= kMaxPairingAttempts && !hasPairingResponderInProgress()) {
            // Every guess is used up and none succeeded: the code is spent.
            finishJoining(false, {}, PairingError::TooManyAttempts);
        } else if (session->isInitiator() && m_adding && m_adding->active == session) {
            m_adding->sawWrongCode = m_adding->sawWrongCode || failure == SessionFailure::WrongCode;
            m_adding->active.clear();
            tryNextPairingCandidate();
        }
    }
    if (mode == SessionMode::Member && wasEstablished && !state->deviceId.isEmpty()) {
        emit devicesChanged();
    }
}

// ---------------------------------------------------------------------------
// Members
// ---------------------------------------------------------------------------

QList<DeviceInfo> SyncService::devices() const
{
    QList<DeviceInfo> list;
    if (!m_running) {
        return list;
    }
    if (auto self = m_group.device(m_store.deviceId())) {
        list.append({self->deviceId, m_deviceName, Crypto::shortFingerprint(self->publicKey), true, true});
    }
    for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
        SyncSession* session = memberSession(record.deviceId);
        list.append({record.deviceId, record.name, Crypto::shortFingerprint(record.publicKey),
                     session && session->isEstablished(), false});
    }
    return list;
}

int SyncService::onlineDeviceCount() const
{
    int count = 0;
    for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
        SyncSession* session = memberSession(record.deviceId);
        count += session && session->isEstablished() ? 1 : 0;
    }
    return count;
}

bool SyncService::hasOtherDevices() const
{
    return m_group.isValid() && m_group.activeMemberCount() > 1;
}

SyncSession* SyncService::memberSession(const QByteArray& deviceId) const
{
    SyncSession* connecting = nullptr;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* session = it.key();
        if (session->isClosingOrFinished() || session->mode() != SessionMode::Member || (*it)->deviceId != deviceId) {
            continue;
        }
        if (session->isEstablished()) {
            return session;
        }
        connecting = session;
    }
    return connecting;
}

std::optional<DeviceRecord> SyncService::memberByKey(const Key32& key) const
{
    for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
        if (record.publicKey == key) {
            return record;
        }
    }
    return std::nullopt;
}

void SyncService::rememberAddress(const QByteArray& deviceId, const QHostAddress& address, quint16 port)
{
    if (address.isNull() || port == 0) {
        return;
    }
    const LastAddress next{address, port};
    const auto it = m_addresses.constFind(deviceId);
    if (it == m_addresses.constEnd() || it->address != address || it->port != port) {
        m_addresses.insert(deviceId, next);
        m_store.saveAddresses(m_addresses);
    }
}

bool SyncService::isMemberOnline(const QByteArray& deviceId) const
{
    const SyncSession* session = memberSession(deviceId);
    return session && session->isEstablished();
}

bool SyncService::canDialMember(const QByteArray& deviceId, const QHostAddress& address, quint16 port) const
{
    if (!m_running || isMemberOnline(deviceId)) {
        return false;
    }
    // A dial still in its handshake only blocks another dial to the same
    // place. Announcements can be replayed from any address, so a pending
    // dial elsewhere must not keep us from the device's real address; the
    // last address a session proved is always allowed.
    int pending = 0;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        const SyncSession* session = it.key();
        if (session->isClosingOrFinished() || session->mode() != SessionMode::Member || (*it)->deviceId != deviceId) {
            continue;
        }
        if (session->peerAddress().isEqual(address) && session->peerPort() == port) {
            return false;
        }
        ++pending;
    }
    const auto known = m_addresses.constFind(deviceId);
    const bool provenAddress =
        known != m_addresses.constEnd() && known->address.isEqual(address) && known->port == port;
    return pending < kMaxPendingDialsPerDevice || provenAddress;
}

void SyncService::connectMember(const QByteArray& deviceId, const QHostAddress& address, quint16 port)
{
    if (!canDialMember(deviceId, address, port)) {
        return;
    }
    const auto record = m_group.device(deviceId);
    if (!record || record->removed || deviceId == m_store.deviceId()) {
        return;
    }
    InitiatorConfig config;
    config.mode = SessionMode::Member;
    config.localStatic = m_store.keyPair();
    config.remoteStatic = record->publicKey;
    config.groupId = m_group.groupId();
    SyncSession* session = SyncSession::connectTo(address, port, config, this);
    SessionState* state = attachSession(session);
    state->deviceId = deviceId;
    state->peerName = record->name;
}

void SyncService::retryOfflineMembers()
{
    for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
        const auto it = m_addresses.constFind(record.deviceId);
        if (it != m_addresses.constEnd()) {
            connectMember(record.deviceId, it->address, it->port);
        }
    }
}

void SyncService::onMemberEstablished(SyncSession* session, SessionState& state)
{
    const auto record = session->peerStatic() ? memberByKey(*session->peerStatic()) : std::nullopt;
    if (!record) {
        // Not one of my devices. If it used to be, it has proven its old key
        // and gets to hear that it was removed, and nothing else.
        if (session->peerStatic() && !session->isInitiator()) {
            for (const DeviceRecord& removed : m_group.removedMembers()) {
                if (removed.publicKey == *session->peerStatic()) {
                    QCborMap notice;
                    notice[kHelloGroup] = m_group.tombstoneNotice(removed.deviceId).toCbor();
                    session->send(MessageType::Roster, notice);
                    break;
                }
            }
        }
        session->close();
        return;
    }
    state.deviceId = record->deviceId;
    state.peerName = record->name;
    state.establishedMs = m_clock.elapsed();

    // Both sides may have dialled at once. Keep the connection opened by the
    // device with the smaller id, so both ends drop the same duplicate.
    // A device only dials while it has no connection to us, and a dial lasts no
    // longer than the handshake timeout. An inbound connection arriving later
    // than that is a peer reconnecting, so our older connection is half-open.
    const QByteArray selfId = m_store.deviceId();
    const QByteArray preferredInitiator = std::min(selfId, record->deviceId);
    QList<SyncSession*> duplicates;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* other = it.key();
        if (other == session || other->isClosingOrFinished() || other->mode() != SessionMode::Member
            || (*it)->deviceId != record->deviceId) {
            continue;
        }
        // Several addresses can be dialled before one succeeds. Retire the
        // other outbound attempts before they can interrupt a transfer.
        if (!other->isEstablished()) {
            if (session->isInitiator() && other->isInitiator())
                duplicates.append(other);
            continue;
        }
        // In the same direction, keep the first outbound winner but let a new
        // inbound connection replace the old one.
        const bool sameDirection = other->isInitiator() == session->isInitiator();
        const QByteArray otherInitiator = other->isInitiator() ? selfId : record->deviceId;
        const bool dialledAtOnce =
            state.establishedMs - (*it)->establishedMs <= SyncSession::handshakeTimeoutMs();
        const bool peerReconnected = !session->isInitiator() && (sameDirection || !dialledAtOnce);
        const bool keepExisting = !peerReconnected && (sameDirection || otherInitiator == preferredInitiator);
        if (keepExisting) {
            session->close();
            return;
        }
        duplicates.append(other);
    }
    for (SyncSession* duplicate : duplicates) {
        duplicate->close();
    }

    if (session->isInitiator()) {
        rememberAddress(record->deviceId, session->peerAddress(), session->peerPort());
    }
    sendHello(session);
    emit devicesChanged();
}

void SyncService::sendHello(SyncSession* session)
{
    QCborMap body;
    body[kHelloName] = m_deviceName;
    body[kHelloGroup] = m_group.toCbor();
    body[kHelloPort] = tcpPort();
    session->send(MessageType::Hello, body);
}

void SyncService::handleRoster(SyncSession* session, const QCborMap& body)
{
    SessionState* state = stateFor(session);
    if (!state || state->deviceId.isEmpty()) {
        return;
    }
    const qint64 port = body.value(kHelloPort).toInteger();
    if (port > 0 && port <= 65535) {
        rememberAddress(state->deviceId, session->peerAddress(), quint16(port));
    }
    const auto incoming = DeviceGroup::fromCbor(body.value(kHelloGroup).toMap());
    if (!incoming || !m_group.merge(*incoming)) {
        return;
    }
    const QByteArray selfId = m_store.deviceId();
    if (!m_group.isActiveMember(selfId)) {
        // Another of my devices removed this one.
        leaveGroup();
        emit removedFromGroup();
        return;
    }
    persistGroup();
    // Drop connections to devices that are no longer members before passing
    // the roster on: it may carry a discovery key they must not learn.
    QList<SyncSession*> stale;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (it.key()->mode() != SessionMode::Member || (*it)->deviceId.isEmpty()) {
            continue;
        }
        const auto member = m_group.device((*it)->deviceId);
        if (!member || member->removed) {
            stale.append(it.key());
        } else {
            (*it)->peerName = member->name;
        }
    }
    for (SyncSession* staleSession : stale) {
        staleSession->close();
    }
    broadcastRoster(session);
    emit devicesChanged();
}

void SyncService::broadcastRoster(SyncSession* except)
{
    QCborMap body;
    body[kHelloGroup] = m_group.toCbor();
    body[kHelloPort] = tcpPort();
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* session = it.key();
        if (session != except && session->isEstablished() && !session->isClosingOrFinished()
            && session->mode() == SessionMode::Member
            && m_group.isActiveMember((*it)->deviceId)) {
            session->send(MessageType::Roster, body);
        }
    }
}

void SyncService::leaveGroup()
{
    const auto sessions = m_sessions.keys();
    for (SyncSession* session : sessions) {
        if (session->mode() == SessionMode::Member) {
            session->close();
        }
    }
    // Start over as a new device: the group remembers the old identity as
    // removed for good, so pairing again must not reuse it.
    // If the new identity cannot be saved the old one stays in use, in memory
    // and on disk alike, and is replaced before this device next shows a code.
    m_identityStale = !m_store.renewIdentity();
    if (m_identityStale) {
        qCritical() << "DeviceSync: could not save a new identity; keeping the old one for now";
        emit storageFailed();
    }
    m_group = DeviceGroup::create(*selfRecord());
    persistGroup();
    m_addresses.clear();
    m_store.saveAddresses(m_addresses);
    emit identityChanged();
    emit devicesChanged();
}

bool SyncService::removeDevice(const QByteArray& deviceId)
{
    if (!m_running || !m_group.isActiveMember(deviceId)) {
        return false;
    }
    if (deviceId == m_store.deviceId()) {
        // "Remove this device": tell the others, then start over alone.
        m_group.remove(deviceId);
        broadcastRoster();
        leaveGroup();
        return true;
    }
    m_group.remove(deviceId);
    persistGroup();
    // The removed device hears about it too, so it can reset itself, but
    // from a roster that still carries the discovery key it already knew.
    QList<SyncSession*> theirs;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        if (it.key()->mode() == SessionMode::Member && (*it)->deviceId == deviceId && !it.key()->isFinished()) {
            theirs.append(it.key());
        }
    }
    for (SyncSession* session : theirs) {
        if (session->isEstablished()) {
            QCborMap notice;
            notice[kHelloGroup] = m_group.removalNotice().toCbor();
            notice[kHelloPort] = tcpPort();
            session->send(MessageType::Roster, notice);
        }
        session->close();
    }
    broadcastRoster();
    m_addresses.remove(deviceId);
    m_store.saveAddresses(m_addresses);
    emit devicesChanged();
    return true;
}

// ---------------------------------------------------------------------------
// Discovery
// ---------------------------------------------------------------------------

void SyncService::refresh()
{
    if (!m_running) {
        return;
    }
    if (m_discovery) {
        // A failed UDP bind leaves the TCP service running. Retry only discovery.
        const bool wasBound = m_discovery->isRunning();
        if (wasBound || m_discovery->start()) {
            m_discovery->broadcast(Discovery::encodeProbe(kProbeGroup | kProbeReceivers));
            if (!wasBound && m_discovery->isHealthy()) {
                emit discoveryAvailableChanged(true);
            }
        }
    }
    if (hasOtherDevices()) {
        sendGroupBeacon();
    }
    retryOfflineMembers();
    scheduleSubnetScan(kProbeGroup | kProbeReceivers);
}

void SyncService::connectToAddress(const QHostAddress& address, quint16 port)
{
    if (!m_running || address.isNull()) {
        return;
    }
    // KK needs to know whom we are calling, so try each offline device of mine.
    for (const DeviceRecord& record : m_group.activeMembers(m_store.deviceId())) {
        connectMember(record.deviceId, address, port);
    }
    if (m_discovery) {
        const std::uint8_t wants = kProbeGroup | kProbeReceivers | (m_adding ? kProbePairing : 0);
        const auto ports = m_discovery->announcePorts();
        for (quint16 announcePort : ports) {
            m_discovery->sendTo(Discovery::encodeProbe(wants), address, announcePort);
        }
    }
}

void SyncService::scheduleSubnetScan(std::uint8_t wants)
{
    if (!m_config.subnetScan || !m_discovery) {
        return;
    }
    const bool forPairing = wants & kProbePairing;
    QTimer::singleShot(forPairing ? 0 : kSubnetScanDelayMs, this, [this, wants, forPairing] {
        if (!m_running || !m_discovery) {
            return;
        }
        bool needed = forPairing && m_adding && m_adding->candidates.isEmpty();
        if (!forPairing) {
            const bool missingDevices = onlineDeviceCount() < m_group.activeMemberCount() - 1;
            // Unicast replies keep known receivers alive even when multicast
            // cannot reach a second receiver that just started listening.
            const bool receivingAnnouncements = m_lastMulticastReceiver.isValid()
                && m_lastMulticastReceiver.elapsed() <= kNearbyLifetimeMs;
            needed = missingDevices || ((wants & kProbeReceivers) && !receivingAnnouncements);
        }
        if (!needed) {
            return;
        }
        if (!forPairing && m_lastSubnetScan.isValid() && m_lastSubnetScan.elapsed() < kSubnetScanCooldownMs) {
            return;
        }
        m_lastSubnetScan.start();
        const auto probe = Discovery::encodeProbe(wants);
        if (m_config.subnetScanOverride) {
            m_config.subnetScanOverride(probe);
        } else {
            m_discovery->scanSubnets(probe);
        }
    });
}

void SyncService::sendGroupBeacon(const QHostAddress& to, quint16 port)
{
    if (!m_discovery || !m_group.isValid()) {
        return;
    }
    GroupBeacon beacon;
    beacon.deviceId = m_store.deviceId();
    beacon.port = tcpPort();
    beacon.timestamp = QDateTime::currentSecsSinceEpoch();
    const QByteArray datagram = Discovery::encodeGroupBeacon(beacon, m_group.discoveryKey());
    to.isNull() ? m_discovery->broadcast(datagram) : m_discovery->sendTo(datagram, to, port);
}

void SyncService::sendReceiverBeacon(const QHostAddress& to, quint16 port)
{
    if (!m_discovery || !isReceiving()) {
        return;
    }
    const QByteArray datagram =
        Discovery::encodeReceiverBeacon({m_deviceName, m_store.keyPair().publicKey, tcpPort()});
    to.isNull() ? m_discovery->broadcast(datagram) : m_discovery->sendTo(datagram, to, port);
}

void SyncService::sendPairingBeacon(const QHostAddress& to, quint16 port)
{
    if (!m_discovery || !m_joining) {
        return;
    }
    const QByteArray datagram = Discovery::encodePairingBeacon({m_joining->sessionId, m_deviceName, tcpPort()});
    to.isNull() ? m_discovery->broadcast(datagram) : m_discovery->sendTo(datagram, to, port);
}

void SyncService::onDatagram(const Datagram& datagram, const QHostAddress& from, quint16 fromPort,
                             bool multicast)
{
    switch (datagram.type) {
    case DatagramType::GroupBeacon: {
        auto beacon = Discovery::decodeGroupBeacon(datagram, m_group.discoveryKey());
        for (const Key32& key : m_group.previousDiscoveryKeys()) {
            if (beacon) {
                break;
            }
            beacon = Discovery::decodeGroupBeacon(datagram, key);
        }
        if (!beacon || beacon->deviceId == m_store.deviceId() || !m_group.isActiveMember(beacon->deviceId)) {
            return;
        }
        // A recorded beacon can be replayed, also from another address: it
        // only sends us dialing there (connectMember keeps such a dial from
        // blocking the real one), and stale ones are ignored. The address is
        // remembered once a session proves the device.
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (qAbs(now - beacon->timestamp) > kMaxBeaconAgeSeconds) {
            return;
        }
        const QByteArray deviceId = beacon->deviceId;
        const quint16 port = beacon->port;
        if (isMemberOnline(deviceId)) {
            return;
        }
        if (m_store.deviceId() < deviceId) {
            connectMember(deviceId, from, port);
        } else if (canDialMember(deviceId, from, port)) {
            // Give the other side a moment to dial us, so both don't connect.
            QTimer::singleShot(kMemberConnectDelayMs, this,
                               [this, deviceId, from, port] { connectMember(deviceId, from, port); });
        }
        return;
    }
    case DatagramType::ReceiverBeacon: {
        const auto beacon = Discovery::decodeReceiverBeacon(datagram);
        if (!beacon || beacon->publicKey == m_store.keyPair().publicKey) {
            return;
        }
        const QString id = QString::fromLatin1(Crypto::fromKey(beacon->publicKey).toHex());
        const bool known = m_nearby.contains(id);
        if (!known) {
            // Anyone can announce any number of keys: bound the list overall
            // and per sending host.
            if (m_nearby.size() >= kMaxNearbyReceivers) {
                return;
            }
            const auto fromHost = std::count_if(m_nearby.cbegin(), m_nearby.cend(),
                                                [&](const NearbyEntry& e) { return e.receiver.address == from; });
            if (fromHost >= kMaxNearbyReceiversPerHost) {
                return;
            }
        }
        NearbyEntry& entry = m_nearby[id];
        const bool changed = !known || entry.receiver.name != beacon->name || entry.receiver.address != from
            || entry.receiver.port != beacon->port;
        entry.receiver = {id, beacon->name, Crypto::shortFingerprint(beacon->publicKey), from, beacon->port};
        entry.publicKey = beacon->publicKey;
        entry.discoveryPort = fromPort;
        entry.lastSeenMs = m_clock.elapsed();
        if (multicast) {
            m_lastMulticastReceiver.start();
        }
        if (changed) {
            noteNearbyChanged();
        }
        return;
    }
    case DatagramType::PairingBeacon: {
        const auto beacon = Discovery::decodePairingBeacon(datagram);
        if (!beacon || !m_adding || (m_joining && beacon->sessionId == m_joining->sessionId)) {
            return;
        }
        if (!m_adding->target.isNull() && m_adding->target != from) {
            return;
        }
        // Anyone can send beacons. Take one per host, so another machine
        // cannot crowd out the real device by announcing many sessions.
        if (m_adding->candidates.size() >= kMaxPairingCandidates) {
            return;
        }
        for (int i = 0; i < m_adding->candidates.size(); ++i) {
            if (m_adding->candidates[i].sessionId == beacon->sessionId
                || m_adding->candidateAddresses[i].first == from) {
                return;
            }
        }
        m_adding->candidates.append(*beacon);
        m_adding->candidateAddresses.append({from, beacon->port});
        return;
    }
    case DatagramType::Probe: {
        const std::uint8_t wants = Discovery::decodeProbe(datagram);
        if (!wants || !allowProbeReply(from, fromPort)) {
            return;
        }
        if ((wants & kProbeGroup) && hasOtherDevices()) {
            sendGroupBeacon(from, fromPort);
        }
        if ((wants & kProbeReceivers) && isReceiving()) {
            sendReceiverBeacon(from, fromPort);
        }
        if ((wants & kProbePairing) && m_joining) {
            sendPairingBeacon(from, fromPort);
        }
        return;
    }
    }
}

void SyncService::expireNearby()
{
    const qint64 now = m_clock.elapsed();
    bool changed = false;
    for (auto it = m_nearby.begin(); it != m_nearby.end();) {
        if (now - it->lastSeenMs > kNearbyLifetimeMs) {
            it = m_nearby.erase(it);
            changed = true;
        } else {
            // Refresh unicast-only receivers before expiry, independently of subnet scans.
            if (m_discovery && it->discoveryPort && now - it->lastSeenMs >= kNearbyLifetimeMs / 2) {
                m_discovery->sendTo(Discovery::encodeProbe(kProbeReceivers),
                                    it->receiver.address, it->discoveryPort);
            }
            ++it;
        }
    }
    if (changed) {
        noteNearbyChanged();
    }
}

void SyncService::noteNearbyChanged()
{
    // A burst of announcements must not rebuild open menus once per datagram.
    if (!m_nearbyChangedTimer.isActive()) {
        m_nearbyChangedTimer.start();
    }
}

QList<NearbyReceiver> SyncService::nearbyReceivers() const
{
    QList<NearbyReceiver> list;
    for (const NearbyEntry& entry : m_nearby) {
        list.append(entry.receiver);
    }
    std::sort(list.begin(), list.end(), [](const NearbyReceiver& a, const NearbyReceiver& b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return list;
}

// ---------------------------------------------------------------------------
// Pairing
// ---------------------------------------------------------------------------

std::optional<QString> SyncService::startJoining(PairingError* error)
{
    auto setError = [error](PairingError value) {
        if (error) {
            *error = value;
        }
    };
    if (!m_running || m_adding) {
        setError(PairingError::Failed);
        return std::nullopt;
    }
    if (hasOtherDevices()) {
        // A device that already has partners must add the new one instead;
        // joining would silently drop its current group.
        setError(PairingError::AlreadyGrouped);
        return std::nullopt;
    }
    if (m_identityStale) {
        // The group this device left remembers its identity as removed and
        // would refuse it: get the new identity that could not be saved then.
        if (!m_store.renewIdentity()) {
            qCritical() << "DeviceSync: could not save a new identity";
            setError(PairingError::StorageFailed);
            return std::nullopt;
        }
        m_identityStale = false;
        m_group = DeviceGroup::create(*selfRecord());
        if (!persistGroup()) {
            setError(PairingError::StorageFailed);
            return std::nullopt;
        }
        emit identityChanged();
        emit devicesChanged();
    }
    closePairingResponders();
    JoiningState joining;
    joining.code = CPacePairing::generateCode();
    joining.sessionId = Crypto::randomBytes(kPairingSessionIdSize);
    joining.expiresAt = QDateTime::currentDateTimeUtc().addSecs(kPairingCodeValiditySeconds);
    m_joining = joining;
    m_pairingBeaconTimer.start(kPairingBeaconIntervalMs);
    sendPairingBeacon();
    setError(PairingError::None);
    emit pairingStateChanged();
    return QString::fromLatin1(m_joining->code);
}

void SyncService::cancelJoining()
{
    if (!m_joining) {
        return;
    }
    m_joining.reset();
    m_pairingBeaconTimer.stop();
    closePairingResponders();
    emit pairingStateChanged();
}

bool SyncService::canCancelAdding() const
{
    if (!m_adding) {
        return false;
    }
    SyncSession* active = m_adding->active.data();
    const auto state = active ? m_sessions.value(active) : nullptr;
    return !(state && state->pairingJoiner);  // pairingJoiner is set when PairGroup goes out
}

bool SyncService::cancelAdding()
{
    if (!m_adding) {
        return true;
    }
    if (!canCancelAdding()) {
        return false;
    }
    const QPointer<SyncSession> active = m_adding->active;
    m_adding.reset();
    if (active) {
        active->close();
    }
    emit pairingStateChanged();
    return true;
}

QString SyncService::joiningCode() const
{
    return m_joining ? QString::fromLatin1(m_joining->code) : QString();
}

int SyncService::joiningSecondsRemaining() const
{
    if (!m_joining) {
        return 0;
    }
    return int(std::max<qint64>(0, QDateTime::currentDateTimeUtc().secsTo(m_joining->expiresAt)));
}

bool SyncService::addDevice(const QString& code, const QHostAddress& address)
{
    const QByteArray digits = code.trimmed().remove(QLatin1Char(' ')).toLatin1();
    if (!m_running || m_adding || m_joining || !CPacePairing::isWellFormedCode(digits)) {
        return false;
    }
    m_adding = AddingState{};
    m_adding->code = digits;
    m_adding->target = address;
    // The timers below belong to this attempt only: cancelling and adding
    // again must not let them cut the next attempt short.
    const quint64 attempt = ++m_addingAttempt;
    m_adding->attempt = attempt;
    if (m_discovery) {
        const auto probe = Discovery::encodeProbe(kProbePairing);
        if (address.isNull()) {
            m_discovery->broadcast(probe);
        } else {
            const auto ports = m_discovery->announcePorts();
            for (quint16 port : ports) {
                m_discovery->sendTo(probe, address, port);
            }
        }
    }
    emit pairingStateChanged();
    QTimer::singleShot(kPairingCollectMs / 2, this, [this, attempt] {
        if (m_adding && m_adding->attempt == attempt && m_adding->target.isNull()
            && m_adding->candidates.isEmpty()) {
            scheduleSubnetScan(kProbePairing);
        }
    });
    QTimer::singleShot(kPairingCollectMs, this, [this, attempt] {
        if (m_adding && m_adding->attempt == attempt && !m_adding->active) {
            tryNextPairingCandidate();
        }
    });
    return true;
}

void SyncService::tryNextPairingCandidate()
{
    if (!m_adding || m_adding->active) {
        return;
    }
    if (m_adding->nextCandidate >= m_adding->candidates.size()) {
        if (m_adding->candidates.isEmpty()) {
            // Nothing heard: blame our own network access when we know it failed.
            finishAdding(false, {}, isDiscoveryAvailable() ? PairingError::NotFound : PairingError::NetworkUnavailable);
        } else {
            finishAdding(false, {}, m_adding->sawWrongCode ? PairingError::WrongCode : PairingError::Failed);
        }
        return;
    }
    const int index = m_adding->nextCandidate++;
    InitiatorConfig config;
    config.mode = SessionMode::Pairing;  // CPace only: the device key is not needed, so not handed over
    config.pairing = {m_adding->code, m_adding->candidates[index].sessionId};
    const auto& [address, port] = m_adding->candidateAddresses[index];
    SyncSession* session = SyncSession::connectTo(address, port, config, this);
    SessionState* state = attachSession(session);
    state->pairingAdder = true;
    state->peerName = m_adding->candidates[index].name;
    m_adding->active = session;
}

void SyncService::handlePairingMessage(SyncSession* session, SessionState& state, const Message& message)
{
    const QCborMap body = message.cbor();
    if (session->isInitiator()) {
        // We typed the code: receive the joiner's identity, send our group.
        if (message.type == MessageType::PairIdentity && !state.pairingJoiner) {
            const auto record = DeviceRecord::fromCbor(body);
            if (!record || record->deviceId == m_store.deviceId()
                || record->publicKey == m_store.keyPair().publicKey) {
                session->send(MessageType::PairFailed);
                session->close();
                return;
            }
            // A device id we already know must keep its key: a joiner must not
            // take over an existing member's identity.
            if (const auto known = m_group.device(record->deviceId);
                known && (known->publicKey != record->publicKey || known->removed)) {
                session->send(MessageType::PairFailed);
                session->close();
                return;
            }
            // Nor may a removed device's key come back under a new id.
            if (m_group.keyBelongsToOtherDevice(record->publicKey, record->deviceId)) {
                session->send(MessageType::PairFailed);
                session->close();
                return;
            }
            // Offer the group with the joiner in it, but change our own group
            // only once the joiner confirms with PairDone.
            DeviceGroup proposed = m_group;
            if (!proposed.upsert(*record)) {
                session->send(MessageType::PairFailed);
                session->close();
                return;
            }
            state.pairingJoiner = *record;
            emit pairingStateChanged();  // past this point adding cannot be cancelled
            QCborMap reply;
            reply[kPairGroup] = proposed.toCbor();
            reply[kPairAdderId] = m_store.deviceId();
            reply[kPairPort] = tcpPort();
            session->send(MessageType::PairGroup, reply);
        } else if (message.type == MessageType::PairDone && state.pairingJoiner) {
            if (!m_adding || m_adding->active != session) {
                // Defensive: adding ended some other way. The user cannot
                // have cancelled; cancelAdding() is refused after the offer.
                session->close();
                return;
            }
            const DeviceRecord joiner = *state.pairingJoiner;
            if (!m_group.upsert(joiner)) {
                // A roster that arrived since the offer removed this device
                // or gave its key to another.
                qWarning() << "DeviceSync: the device being added is no longer allowed in the group";
                session->close();
                finishAdding(false, {}, PairingError::Failed);
                return;
            }
            // The joiner has already saved the group, so keep it as a member
            // for now; but say the pairing will not survive a restart.
            const bool saved = persistGroup();
            const QHostAddress address = session->peerAddress();
            const quint16 port = session->peerPort();
            rememberAddress(joiner.deviceId, address, port);
            session->close();
            finishAdding(saved, joiner.name, saved ? PairingError::None : PairingError::StorageFailed);
            broadcastRoster();
            emit devicesChanged();
            connectMember(joiner.deviceId, address, port);
        } else if (message.type == MessageType::PairFailed) {
            session->close();
        }
        return;
    }

    // We showed the code: adopt the group we are given.
    if (message.type == MessageType::PairGroup && m_joining) {
        auto group = DeviceGroup::fromCbor(body.value(kPairGroup).toMap());
        const QByteArray adderId = body.value(kPairAdderId).toByteArray();
        const QByteArray selfId = m_store.deviceId();
        const bool valid = group && group->isValid() && group->isActiveMember(selfId)
            && group->device(selfId)->publicKey == m_store.keyPair().publicKey && group->isActiveMember(adderId)
            && !hasOtherDevices();
        if (!valid) {
            session->send(MessageType::PairFailed);
            session->close();
            finishJoining(false, {}, PairingError::Failed);
            return;
        }
        // Save before confirming: the adder adds us only once we say PairDone,
        // so a pairing this device cannot keep must not complete.
        if (!m_store.saveGroup(*group)) {
            qCritical() << "DeviceSync: could not save the group from pairing";
            session->send(MessageType::PairFailed);
            session->close();
            finishJoining(false, {}, PairingError::StorageFailed);
            return;
        }
        m_group = *group;
        const qint64 port = body.value(kPairPort).toInteger();
        if (port > 0 && port <= 65535) {
            rememberAddress(adderId, session->peerAddress(), quint16(port));
        }
        session->send(MessageType::PairDone);
        session->close();
        finishJoining(true, m_group.device(adderId)->name, PairingError::None);
        sendGroupBeacon();
        emit devicesChanged();
    } else if (message.type == MessageType::PairFailed) {
        session->close();
    }
}

void SyncService::finishAdding(bool success, const QString& name, PairingError error)
{
    if (!m_adding) {
        return;
    }
    m_adding.reset();
    emit pairingFinished(success, name, error);
    emit pairingStateChanged();
}

void SyncService::finishJoining(bool success, const QString& name, PairingError error)
{
    if (!m_joining) {
        return;
    }
    m_joining.reset();
    m_pairingBeaconTimer.stop();
    closePairingResponders();
    emit pairingFinished(success, name, error);
    emit pairingStateChanged();
}

// ---------------------------------------------------------------------------
// Receive mode
// ---------------------------------------------------------------------------

void SyncService::setReceiveMode(int minutes)
{
    if (minutes <= 0 || !m_running) {
        const bool wasReceiving = m_receiveUntil.isValid();
        m_receiveUntil = {};
        m_receiverBeaconTimer.stop();
        m_receiveModeTimer.stop();
        // Nearby senders have no reason to stay connected. When the time ran
        // out (rather than the user turning it off) let pictures the user
        // already accepted finish.
        closeStrangerSessions(minutes < 0);
        if (wasReceiving) {
            emit receiveModeChanged();
        }
        return;
    }
    setReceiveModeSecondsForTesting(minutes * 60);
}

void SyncService::setReceiveModeSecondsForTesting(int seconds)
{
    if (!m_running) {
        return;
    }
    m_receiveUntil = QDateTime::currentDateTimeUtc().addSecs(seconds);
    m_receiverBeaconTimer.start(kReceiverBeaconIntervalMs);
    m_receiveModeTimer.start(kReceiveModeTickMs);
    sendReceiverBeacon();
    emit receiveModeChanged();
}

int SyncService::receiveModeSecondsRemaining() const
{
    if (!m_receiveUntil.isValid()) {
        return 0;
    }
    return int(std::max<qint64>(0, QDateTime::currentDateTimeUtc().secsTo(m_receiveUntil)));
}

// ---------------------------------------------------------------------------
// Transfers
// ---------------------------------------------------------------------------

SyncService::Prepared SyncService::prepareOutgoing(const QImage& image)
{
    if (image.isNull()) {
        return {std::nullopt, SendError::EncodingFailed};
    }
    if (!ImageCodec::isAcceptableDimensions(image.size(), image.depth() > 32)) {
        return {std::nullopt, SendError::TooLarge};
    }
    Outgoing outgoing;
    outgoing.png = ImageCodec::encodePng(image);
    if (outgoing.png.isEmpty()) {
        return {std::nullopt, SendError::EncodingFailed};
    }
    if (outgoing.png.size() > kMaxImageBytes) {
        return {std::nullopt, SendError::TooLarge};
    }
    outgoing.id = Crypto::randomBytes(kTransferIdSize);
    outgoing.thumbnail = ImageCodec::makeThumbnail(image);
    outgoing.size = image.size();
    return {std::move(outgoing), SendError::None};
}

void SyncService::prepareAsync(const QImage& image, std::function<void(Prepared)> done)
{
    auto* watcher = new QFutureWatcher<Prepared>(this);
    // Preparation has no entry in a session queue yet. Finish it during stop()
    // so a late worker result cannot surface in a new Device Sync session.
    const auto finish = [this, watcher, done = std::move(done)](Prepared result) {
        disconnect(this, &SyncService::runningChanged, watcher, nullptr);
        watcher->disconnect(this);
        watcher->deleteLater();
        done(std::move(result));
    };
    connect(this, &SyncService::runningChanged, watcher, [finish](bool running) {
        if (!running)
            finish({std::nullopt, SendError::Failed});
    });
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [watcher, finish] {
        finish(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([image] { return prepareOutgoing(image); }));
}

int SyncService::sendToOwnDevices(const QImage& image, const QByteArray& deviceId)
{
    QList<QPointer<SyncSession>> targets;
    QStringList names;
    for (auto it = m_sessions.cbegin(); it != m_sessions.cend(); ++it) {
        SyncSession* session = it.key();
        if (session->mode() == SessionMode::Member && session->isEstablished() && !session->isClosingOrFinished()
            && !(*it)->deviceId.isEmpty() && (deviceId.isEmpty() || (*it)->deviceId == deviceId)) {
            targets.append(session);
            names.append((*it)->peerName);
        }
    }
    if (targets.isEmpty()) {
        return 0;
    }
    // Own the batch through preparation and the individual session queues.
    // Simultaneous sends can finish in any order, even for identical device names.
    auto batch = std::make_shared<SendBatch>();
    batch->expected = int(targets.size());
    prepareAsync(image, [this, targets, names, batch](Prepared prepared) {
        for (int i = 0; i < targets.size(); ++i) {
            if (!prepared.outgoing) {
                finishSend(names[i], prepared.error, batch);
                continue;
            }
            if (!targets[i] || targets[i]->isClosingOrFinished()) {
                finishSend(names[i], SendError::ConnectionFailed, batch);
                continue;
            }
            Outgoing outgoing = *prepared.outgoing;
            outgoing.id = Crypto::randomBytes(kTransferIdSize);
            outgoing.targetName = names[i];
            outgoing.batch = batch;
            enqueueOutgoing(targets[i], outgoing);
        }
    });
    return int(targets.size());
}

bool SyncService::sendToNearby(const QString& receiverId, const QImage& image)
{
    const auto it = m_nearby.constFind(receiverId);
    if (!m_running || it == m_nearby.constEnd()) {
        return false;
    }
    const NearbyReceiver receiver = it->receiver;
    InitiatorConfig config;
    config.mode = SessionMode::Send;
    config.localStatic = m_store.keyPair();
    config.remoteStatic = it->publicKey;
    QPointer<SyncSession> session = SyncSession::connectTo(receiver.address, receiver.port, config, this);
    SessionState* state = attachSession(session);
    state->peerName = receiver.name;
    auto outcome = std::make_shared<std::optional<SendError>>();
    state->preparingOutcome = outcome;
    prepareAsync(image, [this, session, outcome, name = receiver.name](Prepared prepared) {
        if (SessionState* current = session ? stateFor(session) : nullptr) {
            current->preparingOutcome.reset();
        }
        if (!prepared.outgoing) {
            finishSend(name, prepared.error);
            if (session) {
                session->close();
            }
            return;
        }
        if (!session || session->isFinished()) {
            // Ended while we encoded, e.g. a refusal: report why.
            finishSend(name, outcome->value_or(SendError::ConnectionFailed));
            return;
        }
        prepared.outgoing->targetName = name;
        enqueueOutgoing(session, *prepared.outgoing);
    });
    return true;
}

void SyncService::finishSend(const QString& target, SendError error, const std::shared_ptr<SendBatch>& batch)
{
    emit sendFinished(target, error == SendError::None, error);
    if (!batch) {
        emit sendCompleted({{target, error}});
        return;
    }
    batch->results.append({target, error});
    if (batch->results.size() == batch->expected)
        emit sendCompleted(batch->results);
}

void SyncService::enqueueOutgoing(SyncSession* session, Outgoing outgoing)
{
    SessionState* state = stateFor(session);
    if (!state) {
        finishSend(outgoing.targetName, SendError::ConnectionFailed, outgoing.batch);
        return;
    }
    state->outgoing.append(std::move(outgoing));
    if (session->isEstablished() && state->outgoing.size() == 1) {
        startNextOutgoing(session);
    }
}

void SyncService::startNextOutgoing(SyncSession* session)
{
    SessionState* state = stateFor(session);
    if (!state) {
        return;
    }
    if (state->outgoing.isEmpty()) {
        if (*session->mode() == SessionMode::Send && session->isInitiator() && state->transferStarted) {
            session->close();
        }
        return;
    }
    state->transferStarted = true;
    const Outgoing& head = state->outgoing.first();
    QCborMap offer;
    offer[kOfferId] = head.id;
    offer[kOfferSize] = qint64(head.png.size());
    offer[kOfferSha] = ImageCodec::sha256(head.png);
    offer[kOfferWidth] = head.size.width();
    offer[kOfferHeight] = head.size.height();
    offer[kOfferThumb] = *session->mode() == SessionMode::Send ? head.thumbnail : QByteArray();
    offer[kOfferName] = m_deviceName;
    session->send(MessageType::Offer, offer);

    if (*session->mode() == SessionMode::Send) {
        auto* timer = new QTimer(session);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, session] {
            if (SessionState* current = stateFor(session)) {
                failOutgoing(*current, SendError::Timeout);
                session->close();
            }
        });
        timer->start(kSenderAcceptTimeoutMs);
        state->acceptTimer = timer;
    }
}

void SyncService::pumpOutgoing(SyncSession* session)
{
    SessionState* state = stateFor(session);
    if (!state || state->outgoing.isEmpty() || !session->isEstablished()) {
        return;
    }
    Outgoing& head = state->outgoing.first();
    if (!head.accepted || head.done) {
        return;
    }
    while (head.offset < head.png.size() && session->pendingBytes() < SyncSession::kDrainThreshold) {
        const qint64 length = std::min<qint64>(kChunkSize, head.png.size() - head.offset);
        if (!session->sendRaw(MessageType::Chunk, QByteArrayView(head.png).sliced(head.offset, length))) {
            return;
        }
        head.offset += length;
    }
    if (head.offset >= head.png.size()) {
        head.done = true;
        session->send(MessageType::Done, idBody(head.id));
    }
}

void SyncService::failOutgoing(SessionState& state, SendError error)
{
    const QList<Outgoing> outgoing = std::exchange(state.outgoing, {});
    if (state.acceptTimer) {
        state.acceptTimer->stop();
    }
    for (const Outgoing& item : outgoing) {
        finishSend(item.targetName, error, item.batch);
    }
}

void SyncService::handleTransferMessage(SyncSession* session, SessionState& state, const Message& message)
{
    const QCborMap body = message.type == MessageType::Chunk ? QCborMap() : message.cbor();
    switch (message.type) {
    case MessageType::Offer:
        handleOffer(session, state, body);
        return;
    case MessageType::Accept:
        if (!state.outgoing.isEmpty() && body.value(0).toByteArray() == state.outgoing.first().id) {
            if (state.acceptTimer) {
                state.acceptTimer->stop();
            }
            state.outgoing.first().accepted = true;
            pumpOutgoing(session);
        }
        return;
    case MessageType::Reject:
    case MessageType::Ack: {
        if (state.outgoing.isEmpty() || body.value(0).toByteArray() != state.outgoing.first().id) {
            return;
        }
        if (state.acceptTimer) {
            state.acceptTimer->stop();
        }
        const Outgoing finished = state.outgoing.takeFirst();
        if (message.type == MessageType::Ack) {
            const bool ok = body.value(1).toBool();
            finishSend(finished.targetName, ok ? SendError::None : SendError::Failed, finished.batch);
        } else {
            finishSend(finished.targetName, rejectReasonToError(body.value(1).toInteger()), finished.batch);
        }
        startNextOutgoing(session);
        return;
    }
    case MessageType::Chunk:
        if (!state.incoming || !state.incoming->accepted
            || state.incoming->data.size() + message.body.size() > state.incoming->size) {
            session->close();
            return;
        }
        state.incoming->data.append(message.body);
        return;
    case MessageType::Done:
        if (state.incoming && state.incoming->accepted && body.value(0).toByteArray() == state.incoming->id) {
            handleDone(session, state);
        }
        return;
    case MessageType::Cancel:
        if (state.incoming && body.value(0).toByteArray() == state.incoming->id) {
            if (state.incoming->requestId == m_pendingPromptId && !m_pendingPromptId.isEmpty()) {
                m_pendingPromptId.clear();
                emit incomingRequestClosed(state.incoming->requestId);
            }
            state.incoming.reset();
        }
        return;
    default:
        return;
    }
}

void SyncService::handleOffer(SyncSession* session, SessionState& state, const QCborMap& body)
{
    const QByteArray id = body.value(kOfferId).toByteArray();
    const bool fromMember = *session->mode() == SessionMode::Member;
    auto reject = [session, &id, fromMember](RejectReason reason) {
        QCborMap map = idBody(id);
        map[1] = int(reason);
        session->send(MessageType::Reject, map);
        if (!fromMember) {
            // A nearby sender has one picture to offer. Hanging up after the
            // answer keeps it from making us queue one reply per offer.
            session->close();
        }
    };
    if (id.size() != kTransferIdSize) {
        session->close();
        return;
    }
    if (state.incoming) {
        reject(RejectReason::Busy);
        return;
    }
    const qint64 size = body.value(kOfferSize).toInteger();
    const QByteArray sha = body.value(kOfferSha).toByteArray();
    const QSize dimensions(int(body.value(kOfferWidth).toInteger()), int(body.value(kOfferHeight).toInteger()));
    if (size <= 0 || size > kMaxImageBytes || !ImageCodec::isAcceptableDimensions(dimensions)) {
        reject(RejectReason::TooLarge);
        return;
    }
    if (sha.size() != kSha256Size) {
        reject(RejectReason::Invalid);
        return;
    }

    Incoming incoming;
    incoming.id = id;
    incoming.size = size;
    incoming.sha256 = sha;

    if (fromMember) {
        // Only from a device that is one of mine right now: a session being
        // closed after a removal no longer counts.
        if (state.deviceId.isEmpty() || !m_group.isActiveMember(state.deviceId)) {
            session->close();
            return;
        }
        incoming.accepted = true;
        incoming.data.reserve(size);
        incoming.senderName = state.peerName;
        state.incoming = incoming;
        session->send(MessageType::Accept, idBody(id));
        return;
    }

    // Someone nearby: ask the user, one request at a time.
    if (!isReceiving()) {
        reject(RejectReason::NotReceiving);
        return;
    }
    if (!m_pendingPromptId.isEmpty()
        || !m_sendRequestLimiter.consume(session->peerAddress().toString(), m_clock.elapsed())) {
        reject(RejectReason::Busy);
        return;
    }
    incoming.senderName = sanitizeDeviceName(body.value(kOfferName).toString());
    if (incoming.senderName.isEmpty()) {
        incoming.senderName = session->peerAddress().toString();
    }
    incoming.requestId = QString::fromLatin1(id.toHex());
    state.incoming = incoming;
    m_pendingPromptId = incoming.requestId;
    m_pendingPromptSession = session;

    auto* timer = new QTimer(session);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, requestId = incoming.requestId] {
        if (m_pendingPromptId == requestId) {
            respond(requestId, RejectReason::TimedOut);  // the sender hears "no answer", not "declined"
            emit incomingRequestClosed(requestId);
        }
    });
    timer->start(kPromptTimeoutMs);

    IncomingRequest request;
    request.id = incoming.requestId;
    request.senderName = incoming.senderName;
    request.fingerprint = session->peerStatic() ? Crypto::shortFingerprint(*session->peerStatic()) : QString();
    request.thumbnail = ImageCodec::decodeThumbnail(body.value(kOfferThumb).toByteArray()).value_or(QImage());
    request.size = size;
    request.dimensions = dimensions;
    emit incomingRequest(request);
}

void SyncService::respondToIncoming(const QString& requestId, bool accept)
{
    respond(requestId, accept ? std::nullopt : std::optional<RejectReason>(RejectReason::Declined));
}

void SyncService::respond(const QString& requestId, std::optional<RejectReason> rejection)
{
    if (requestId.isEmpty() || requestId != m_pendingPromptId) {
        return;
    }
    QPointer<SyncSession> session = m_pendingPromptSession;
    m_pendingPromptId.clear();
    m_pendingPromptSession.clear();
    SessionState* state = session ? stateFor(session) : nullptr;
    if (!state || !state->incoming || state->incoming->requestId != requestId) {
        return;
    }
    if (!rejection) {
        state->incoming->accepted = true;
        if (state->strangerTimer) {
            // Give the sender a full idle interval starting at acceptance.
            state->strangerProgress = 0;
            state->strangerTimer->start();
        }
        // Reserve only now: a stranger's offer alone must not claim memory.
        state->incoming->data.reserve(state->incoming->size);
        session->send(MessageType::Accept, idBody(state->incoming->id));
    } else {
        QCborMap map = idBody(state->incoming->id);
        map[1] = int(*rejection);
        session->send(MessageType::Reject, map);
        state->incoming.reset();
        session->close();
    }
}

void SyncService::handleDone(SyncSession* session, SessionState& state)
{
    Incoming incoming = std::move(*state.incoming);
    state.incoming.reset();
    const bool fromOwnDevice = *session->mode() == SessionMode::Member;
    const QByteArray senderDeviceId = state.deviceId;
    QPointer<SyncSession> guard = session;
    state.ackPending = true;

    auto ack = [this, guard, id = incoming.id, fromOwnDevice](bool ok) {
        if (!guard) {
            return;
        }
        if (SessionState* current = stateFor(guard)) {
            current->ackPending = false;
        }
        QCborMap map = idBody(id);
        map[1] = ok;
        guard->send(MessageType::Ack, map);
        if (!fromOwnDevice) {
            guard->close();
        }
    };

    if (incoming.data.size() != incoming.size || ImageCodec::sha256(incoming.data) != incoming.sha256) {
        qWarning() << "DeviceSync: a picture from" << incoming.senderName << "arrived damaged";
        ack(false);
        emit receiveFailed(incoming.senderName);
        return;
    }
    auto* watcher = new QFutureWatcher<std::optional<QImage>>(this);
    connect(watcher, &QFutureWatcher<std::optional<QImage>>::finished, this,
            [this, watcher, ack, generation = m_receiveGeneration, png = incoming.data,
             name = incoming.senderName, senderDeviceId, fromOwnDevice] {
                const std::optional<QImage> image = watcher->result();
                watcher->deleteLater();
                ack(image.has_value());
                if (!m_running || generation != m_receiveGeneration) {
                    // A restart must not deliver an image from the previous run.
                    return;
                }
                if (!image) {
                    qWarning() << "DeviceSync: a picture from" << name << "could not be decoded";
                    emit receiveFailed(name);
                    return;
                }
                ReceivedImage received;
                received.image = *image;
                received.png = png;
                received.senderName = name;
                received.senderDeviceId = senderDeviceId;
                received.fromOwnDevice = fromOwnDevice;
                emit imageReceived(received);
            });
    watcher->setFuture(QtConcurrent::run([data = incoming.data] { return ImageCodec::decodeReceivedPng(data); }));
}

} // namespace SnapTray::Sync
