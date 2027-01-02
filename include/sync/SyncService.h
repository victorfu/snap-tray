#pragma once

#include "sync/DeviceGroup.h"
#include "sync/RateLimiter.h"
#include "sync/SyncDiscovery.h"
#include "sync/SyncSession.h"
#include "sync/SyncStore.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class QTcpServer;

namespace SnapTray::Sync {

struct SyncServiceConfig {
    QString storeDirectory = SyncStore::defaultDirectory();
    SecretCodec codec = SecretCodec::plain();
    quint16 tcpPort = kDefaultPort;          // falls back to a random port if busy
    quint16 discoveryPort = kDefaultPort;
    QList<quint16> announcePorts = {kDefaultPort};
    QHostAddress multicastGroup = QHostAddress(QString::fromLatin1(kMulticastGroup));
    bool subnetScan = true;
    std::function<void(const QByteArray&)> subnetScanOverride;
};

struct DeviceInfo {
    QByteArray deviceId;
    QString name;
    QString fingerprint;
    bool online = false;
    bool isSelf = false;
};

struct NearbyReceiver {
    QString id;  // hex of the public key
    QString name;
    QString fingerprint;
    QHostAddress address;
    quint16 port = 0;
};

struct IncomingRequest {
    QString id;
    QString senderName;
    QString fingerprint;
    QImage thumbnail;
    qint64 size = 0;
    QSize dimensions;
};

struct ReceivedImage {
    QImage image;
    QByteArray png;
    QString senderName;
    QByteArray senderDeviceId;  // empty for nearby people
    bool fromOwnDevice = false;
};

// What becomes of a received picture. Only pictures from the user's own
// devices may ever reach the clipboard by themselves, and only when the user
// turned that on; a picture from someone nearby is saved and shown, and is
// copied only when the user asks.
enum class ReceivedHandling { CopyToClipboard, ShowCard, SaveAndShowCard };
inline ReceivedHandling handlingFor(const ReceivedImage& received, bool autoCopyOwnDevices)
{
    if (!received.fromOwnDevice) {
        return ReceivedHandling::SaveAndShowCard;
    }
    return autoCopyOwnDevices ? ReceivedHandling::CopyToClipboard : ReceivedHandling::ShowCard;
}

enum class PairingError {
    None,
    WrongCode,
    NotFound,
    Expired,
    TooManyAttempts,
    AlreadyGrouped,
    NetworkUnavailable,  // this device could not use UDP discovery (permission, firewall)
    StorageFailed,       // the pairing could not be saved on this device
    Failed,
};
enum class SendError {
    None,
    Rejected,
    Busy,
    NotReceiving,
    TooLarge,
    EncodingFailed,      // the picture could not be turned into a PNG
    Timeout,             // the other side did not answer in time
    ConnectionFailed,    // the device could not be reached
    VerificationFailed,  // the connection opened but the device could not be verified
    Failed,
};
struct SendResult {
    QString target;
    SendError error = SendError::None;
};

// Why start() returned false. KeyUnavailable: the system keychain holding
// the key for the saved files could not be reached (e.g. it is locked).
// KeyDamaged: it holds that key, but the key is unusable.
enum class StartError { None, Storage, KeyUnavailable, KeyDamaged, Network };

// Device sync engine: discovery, sessions, pairing, roster and transfers.
// It is UI-free; DeviceSyncController turns its signals into clipboard,
// history, files and prompts.
class SyncService : public QObject
{
    Q_OBJECT

public:
    explicit SyncService(SyncServiceConfig config = {}, QObject* parent = nullptr);
    ~SyncService() override;

    bool start(const QString& deviceName);
    void stop();
    bool isRunning() const { return m_running; }
    StartError lastStartError() const { return m_startError; }
    // False when UDP discovery could not start or the OS refused its
    // multicast group or its datagrams (e.g. macOS Local Network permission).
    bool isDiscoveryAvailable() const;

    QByteArray deviceId() const;
    QString deviceName() const { return m_deviceName; }
    void setDeviceName(const QString& name);
    quint16 tcpPort() const;
    QString selfFingerprint() const;

    // My devices
    QList<DeviceInfo> devices() const;
    int onlineDeviceCount() const;
    bool hasOtherDevices() const;
    bool removeDevice(const QByteArray& deviceId);

    // Pairing: the new device shows a code (join), an existing one types it (add).
    std::optional<QString> startJoining(PairingError* error = nullptr);
    void cancelJoining();
    bool isJoining() const { return m_joining.has_value(); }
    QString joiningCode() const;
    int joiningSecondsRemaining() const;
    bool addDevice(const QString& code, const QHostAddress& address = {});
    // Stop adding and close the pairing connection, so a joiner that already
    // proved the code cannot still complete the pairing. Refused (false) once
    // the group was offered: the joiner may already have saved it, so the
    // pairing must finish on both sides. Like any two-party commit, a gap
    // remains: if this device stops (Device Sync off, quit, crash) after the
    // offer and before the joiner's PairDone, the joiner keeps a group this
    // device never saved; it then sees us offline and can remove itself.
    bool cancelAdding();
    bool canCancelAdding() const;
    bool isAdding() const { return m_adding.has_value(); }

    // Receive mode for nearby people
    // Receive for this many minutes. 0 turns it off and drops every nearby
    // sender, including pictures already accepted. (When the time runs out by
    // itself, pictures the user already accepted are allowed to finish.)
    void setReceiveMode(int minutes);
    int receiveModeSecondsRemaining() const;
    bool isReceiving() const { return receiveModeSecondsRemaining() > 0; }

    QList<NearbyReceiver> nearbyReceivers() const;

    // Sending. Returns the number of transfers started.
    int sendToOwnDevices(const QImage& image, const QByteArray& deviceId = {});
    bool sendToNearby(const QString& receiverId, const QImage& image);
    void respondToIncoming(const QString& requestId, bool accept);

    // Look for devices now (multicast, last-known addresses, then a subnet scan).
    void refresh();
    // Manual fallback: try every offline device of mine at this address.
    void connectToAddress(const QHostAddress& address, quint16 port = kDefaultPort);

    // Tests
    void setReceiveModeSecondsForTesting(int seconds);
    // Make the code being shown expire at the next tick.
    void expireJoiningForTesting();
    // How long a nearby sender's session may sit without progress (default 15 s).
    static void setStrangerIdleMsForTesting(int ms);

signals:
    void runningChanged(bool running);
    void devicesChanged();
    void nearbyReceiversChanged();
    void receiveModeChanged();
    void pairingStateChanged();
    void pairingFinished(bool success, const QString& deviceName, SnapTray::Sync::PairingError error);
    void incomingRequest(const SnapTray::Sync::IncomingRequest& request);
    void incomingRequestClosed(const QString& requestId);
    void imageReceived(const SnapTray::Sync::ReceivedImage& image);
    void sendFinished(const QString& targetName, bool success, SnapTray::Sync::SendError error);
    // Once per user action, after every destination has a result. Individual
    // transfers keep their sendFinished signal for per-device observers.
    void sendCompleted(const QList<SnapTray::Sync::SendResult>& results);
    // A picture that was offered (and, from nearby people, accepted) did not
    // arrive intact.
    void receiveFailed(const QString& senderName);
    void removedFromGroup();
    // The saved identity or group could not be decrypted or parsed; the old
    // file was kept with a ".unreadable" suffix and this device starts unpaired.
    void storageReset();
    // A change to the group could not be saved and will be lost on restart.
    void storageFailed();
    // This device has a new identity (and so a new fingerprint): after
    // leaving the group, or being removed from it.
    void identityChanged();
    // isDiscoveryAvailable() changed while running.
    void discoveryAvailableChanged(bool available);

private:
    struct SendBatch {
        int expected = 0;
        QList<SendResult> results;
    };
    struct Outgoing {
        QByteArray id;
        QByteArray png;
        QByteArray thumbnail;
        QSize size;
        qint64 offset = 0;
        bool accepted = false;
        bool done = false;
        QString targetName;
        std::shared_ptr<SendBatch> batch;
    };
    struct Incoming {
        QByteArray id;
        qint64 size = 0;
        QByteArray sha256;
        QByteArray data;
        bool accepted = false;
        QString requestId;
        QString senderName;
    };
    struct SessionState {
        QPointer<SyncSession> session;
        QByteArray deviceId;      // member sessions
        qint64 establishedMs = 0; // member sessions, on m_clock
        QString peerName;
        QList<Outgoing> outgoing; // head is in flight
        std::optional<Incoming> incoming;
        bool transferStarted = false;  // a Send session closes once its queue drains
        bool pairingAdder = false;
        std::optional<DeviceRecord> pairingJoiner;
        QPointer<QTimer> acceptTimer;
        QPointer<QTimer> strangerTimer;  // nearby responder sessions: closes idle ones
        qint64 strangerProgress = -1;    // incoming bytes when strangerTimer last fired
        bool ackPending = false;         // the picture arrived and is decoding; the Ack follows
        // Set while a picture for this session is still being prepared: why
        // the session ended, if it ends before the picture is queued.
        std::shared_ptr<std::optional<SendError>> preparingOutcome;
        bool closedLocally = false;      // we cut the session off on purpose (no failure toast)
    };
    struct JoiningState {
        QByteArray code;
        QByteArray sessionId;
        QDateTime expiresAt;
        int attempts = 0;  // code guesses answered, successful or not
    };
    struct AddingState {
        QHostAddress target;  // null for automatic discovery
        QByteArray code;
        QList<PairingBeacon> candidates;
        QList<QPair<QHostAddress, quint16>> candidateAddresses;
        int nextCandidate = 0;
        bool sawWrongCode = false;
        QPointer<SyncSession> active;
        quint64 attempt = 0;  // which addDevice() call this is
    };
    struct NearbyEntry {
        NearbyReceiver receiver;
        Key32 publicKey{};  // the key the receiver announced; a send must reach exactly this one
        quint16 discoveryPort = 0;
        qint64 lastSeenMs = 0;
    };


    // Lifecycle
    void onNewConnection();
    ResponderPolicy responderPolicy();
    StartError storeStartError() const;
    SessionState* attachSession(SyncSession* session);
    void onSessionEstablished(SyncSession* session);
    void onSessionMessage(SyncSession* session, const Message& message);
    void onSessionFinished(SyncSession* session, SessionFailure failure);
    SessionState* stateFor(SyncSession* session);
    bool hasPairingResponderInProgress() const;
    int unauthenticatedSessionCount() const;
    int strangerSessionCount() const;
    void onStrangerEstablished(SyncSession* session, SessionState& state);
    void closeStrangerSessions(bool keepAccepted);
    void closePairingResponders();

    // Members
    void connectMember(const QByteArray& deviceId, const QHostAddress& address, quint16 port);
    void onMemberEstablished(SyncSession* session, SessionState& state);
    void sendHello(SyncSession* session);
    void handleRoster(SyncSession* session, const QCborMap& body);
    void broadcastRoster(SyncSession* except = nullptr);
    bool persistGroup();
    void leaveGroup();
    SyncSession* memberSession(const QByteArray& deviceId) const;
    bool isMemberOnline(const QByteArray& deviceId) const;
    bool canDialMember(const QByteArray& deviceId, const QHostAddress& address, quint16 port) const;
    std::optional<DeviceRecord> memberByKey(const Key32& key) const;
    void rememberAddress(const QByteArray& deviceId, const QHostAddress& address, quint16 port);
    void retryOfflineMembers();

    // Discovery
    void onDatagram(const Datagram& datagram, const QHostAddress& from, quint16 fromPort, bool multicast);
    void sendGroupBeacon(const QHostAddress& to = {}, quint16 port = 0);
    void sendReceiverBeacon(const QHostAddress& to = {}, quint16 port = 0);
    void sendPairingBeacon(const QHostAddress& to = {}, quint16 port = 0);
    void expireNearby();
    void noteNearbyChanged();
    void scheduleSubnetScan(std::uint8_t wants);
    bool allowProbeReply(const QHostAddress& from, quint16 port);
    bool allowConnection(const QHostAddress& from);

    // Pairing
    void handlePairingMessage(SyncSession* session, SessionState& state, const Message& message);
    void tryNextPairingCandidate();
    void finishAdding(bool success, const QString& name, PairingError error);
    void finishJoining(bool success, const QString& name, PairingError error);

    // Transfers
    void finishSend(const QString& target, SendError error, const std::shared_ptr<SendBatch>& batch = {});
    void enqueueOutgoing(SyncSession* session, Outgoing outgoing);
    void startNextOutgoing(SyncSession* session);
    void pumpOutgoing(SyncSession* session);
    void handleTransferMessage(SyncSession* session, SessionState& state, const Message& message);
    void handleOffer(SyncSession* session, SessionState& state, const QCborMap& body);
    void handleDone(SyncSession* session, SessionState& state);
    // Accept (no rejection) or reject the pending request from someone nearby.
    void respond(const QString& requestId, std::optional<RejectReason> rejection);
    void failOutgoing(SessionState& state, SendError error);
    struct Prepared {
        std::optional<Outgoing> outgoing;
        SendError error = SendError::None;
    };
    static Prepared prepareOutgoing(const QImage& image);
    void prepareAsync(const QImage& image, std::function<void(Prepared)> done);
    std::optional<DeviceRecord> selfRecord() const;

    SyncServiceConfig m_config;
    SyncStore m_store;
    DeviceGroup m_group;
    QHash<QByteArray, LastAddress> m_addresses;
    QString m_deviceName;
    bool m_running = false;
    quint64 m_receiveGeneration = 0;
    // leaveGroup() could not save a new identity: renew it before pairing again.
    bool m_identityStale = false;
    quint64 m_addingAttempt = 0;
    StartError m_startError = StartError::None;

    SyncDiscovery* m_discovery = nullptr;
    QTcpServer* m_server = nullptr;
    QHash<SyncSession*, std::shared_ptr<SessionState>> m_sessions;
    QHash<QString, NearbyEntry> m_nearby;
    std::optional<JoiningState> m_joining;
    std::optional<AddingState> m_adding;
    QDateTime m_receiveUntil;
    QString m_pendingPromptId;
    QPointer<SyncSession> m_pendingPromptSession;

    QTimer m_groupBeaconTimer;
    QTimer m_receiverBeaconTimer;
    QTimer m_pairingBeaconTimer;
    QTimer m_nearbyExpiryTimer;
    QTimer m_retryTimer;
    QTimer m_receiveModeTimer;
    QTimer m_nearbyChangedTimer;  // coalesces nearbyReceiversChanged
    QElapsedTimer m_lastSubnetScan;
    QElapsedTimer m_lastMulticastReceiver;
    RateLimiter m_probeLimiter;
    RateLimiter m_connectionLimiter;
    RateLimiter m_sendRequestLimiter;
    QElapsedTimer m_clock;
};

} // namespace SnapTray::Sync
