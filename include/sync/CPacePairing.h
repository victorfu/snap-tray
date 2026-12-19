#pragma once

#include "sync/NoiseHandshake.h"
#include "sync/SyncCrypto.h"

#include <QByteArray>
#include <QByteArrayView>

#include <optional>

namespace SnapTray::Sync {

enum class PairingRole {
    Initiator,  // the device where the user types the code
    Responder,  // the device that shows the code
};

// Balanced PAKE in the style of CPace (draft-irtf-cfrg-cpace) over X25519,
// using Monocypher's Elligator 2 map for the password-derived generator.
//
// The six-digit code is the password. An eavesdropper learns nothing that
// allows an offline guess, and an active attacker gets exactly one guess per
// run. SyncService caps the runs: each shown code answers at most 5 attempts
// (kMaxPairingAttempts) before it is spent.
//
// Wire-level this is not interoperable with the draft's test vectors (the
// generator hashing differs), which is fine: both ends are SnapTray.
class CPacePairing
{
public:
    CPacePairing(PairingRole role, QByteArrayView code, QByteArrayView sessionId);
    ~CPacePairing();
    CPacePairing(const CPacePairing&) = delete;
    CPacePairing& operator=(const CPacePairing&) = delete;

    void setScalarForTesting(const Key32& scalar);

    // Our 32-byte share, sent to the peer in the clear.
    QByteArray share() const;

    // Feed the peer's share. Fails on a low-order or reflected share.
    bool receivePeerShare(QByteArrayView peerShare);

    // Explicit key confirmation: send ours, verify theirs. A mismatch means the
    // codes differed (or someone guessed and lost). Only the first tag is
    // ever compared; after that the answer stays false.
    QByteArray confirmationTag() const;
    bool verifyPeerConfirmation(QByteArrayView tag);

    // Ciphers for the identity exchange that follows a confirmed run; none
    // until the peer's tag has been verified.
    std::optional<NoiseHandshake::TransportCiphers> ciphers() const;

    // A share was received and a session key derived (not yet confirmed).
    bool hasSessionKey() const { return !m_sessionKey.isEmpty(); }
    // The peer proved it knows the code.
    bool isConfirmed() const { return m_confirmation == Confirmation::Confirmed; }
    QByteArray sessionKeyForTesting() const { return m_sessionKey; }

    static QByteArray generateCode();      // six random decimal digits
    static bool isWellFormedCode(QByteArrayView code);

private:
    QByteArray tagFor(PairingRole role) const;
    void computeShare();

    PairingRole m_role;
    QByteArray m_sessionId;
    Key32 m_generator{};
    Key32 m_scalar{};
    Key32 m_share{};
    QByteArray m_peerShare;
    QByteArray m_sessionKey;
    enum class Confirmation { Pending, Confirmed, Failed };
    Confirmation m_confirmation = Confirmation::Pending;
};

} // namespace SnapTray::Sync
