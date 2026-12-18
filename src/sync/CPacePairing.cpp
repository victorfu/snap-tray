#include "sync/CPacePairing.h"

#include <QRandomGenerator>
#include <QtEndian>

extern "C" {
#include "monocypher.h"
}

namespace SnapTray::Sync {

namespace {
constexpr int kCodeLength = 6;

// Unambiguous concatenation: every field is prefixed with its 16-bit length.
void appendField(QByteArray& out, QByteArrayView field)
{
    std::uint8_t length[2];
    qToLittleEndian<quint16>(quint16(field.size()), length);
    out.append(reinterpret_cast<const char*>(length), 2);
    out.append(field.data(), field.size());
}

QByteArrayView keyView(const Key32& key)
{
    return QByteArrayView(reinterpret_cast<const char*>(key.data()), kKeySize);
}
} // namespace

CPacePairing::CPacePairing(PairingRole role, QByteArrayView code, QByteArrayView sessionId)
    : m_role(role)
    , m_sessionId(sessionId.toByteArray())
{
    QByteArray input;
    appendField(input, "SnapTray-CPace255-v1");
    appendField(input, code);
    appendField(input, m_sessionId);
    QByteArray representative = Crypto::blake2b(input, kKeySize);
    crypto_elligator_map(m_generator.data(),
                         reinterpret_cast<const std::uint8_t*>(representative.constData()));
    Crypto::wipe(representative);
    Crypto::wipe(input);

    m_scalar = Crypto::randomKey();
    computeShare();
}

CPacePairing::~CPacePairing()
{
    Crypto::wipe(m_scalar);
    Crypto::wipe(m_generator);
    Crypto::wipe(m_sessionKey);
}

void CPacePairing::setScalarForTesting(const Key32& scalar)
{
    m_scalar = scalar;
    computeShare();
}

void CPacePairing::computeShare()
{
    crypto_x25519(m_share.data(), m_scalar.data(), m_generator.data());
}

QByteArray CPacePairing::share() const
{
    return Crypto::fromKey(m_share);
}

bool CPacePairing::receivePeerShare(QByteArrayView peerShare)
{
    if (peerShare.size() != kKeySize || isEstablished()) {
        return false;
    }
    // A reflected share would let an attacker skip knowing the code.
    if (Crypto::constantTimeEquals(peerShare, keyView(m_share))) {
        return false;
    }
    auto shared = Crypto::dh(m_scalar, Crypto::toKey(peerShare));
    if (!shared) {
        return false;
    }
    m_peerShare = peerShare.toByteArray();

    const QByteArray& initiatorShare = m_role == PairingRole::Initiator ? share() : m_peerShare;
    const QByteArray& responderShare = m_role == PairingRole::Initiator ? m_peerShare : share();
    QByteArray transcript;
    appendField(transcript, "SnapTray-CPace255-ISK");
    appendField(transcript, m_sessionId);
    appendField(transcript, keyView(*shared));
    appendField(transcript, initiatorShare);
    appendField(transcript, responderShare);
    m_sessionKey = Crypto::blake2b(transcript);
    Crypto::wipe(transcript);
    Crypto::wipe(*shared);
    return true;
}

QByteArray CPacePairing::tagFor(PairingRole role) const
{
    const QByteArray label = role == PairingRole::Initiator ? QByteArrayLiteral("confirm-initiator")
                                                            : QByteArrayLiteral("confirm-responder");
    return Crypto::blake2bKeyed(m_sessionKey, label, kKeySize);
}

QByteArray CPacePairing::confirmationTag() const
{
    return isEstablished() ? tagFor(m_role) : QByteArray();
}

bool CPacePairing::verifyPeerConfirmation(QByteArrayView tag) const
{
    if (!isEstablished()) {
        return false;
    }
    const PairingRole peer = m_role == PairingRole::Initiator ? PairingRole::Responder
                                                              : PairingRole::Initiator;
    return Crypto::constantTimeEquals(tag, tagFor(peer));
}

NoiseHandshake::TransportCiphers CPacePairing::ciphers() const
{
    QByteArray initiatorToResponder = Crypto::blake2bKeyed(m_sessionKey, "key-initiator-to-responder", kKeySize);
    QByteArray responderToInitiator = Crypto::blake2bKeyed(m_sessionKey, "key-responder-to-initiator", kKeySize);
    NoiseCipherState i2r(Crypto::toKey(initiatorToResponder));
    NoiseCipherState r2i(Crypto::toKey(responderToInitiator));
    Crypto::wipe(initiatorToResponder);
    Crypto::wipe(responderToInitiator);
    if (m_role == PairingRole::Initiator) {
        return {i2r, r2i};
    }
    return {r2i, i2r};
}

QByteArray CPacePairing::generateCode()
{
    // bounded() is unbiased, so every code is equally likely.
    const quint32 value = QRandomGenerator::system()->bounded(1000000u);
    return QByteArray::number(value).rightJustified(kCodeLength, '0');
}

bool CPacePairing::isWellFormedCode(QByteArrayView code)
{
    if (code.size() != kCodeLength) {
        return false;
    }
    for (char c : code) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

} // namespace SnapTray::Sync
