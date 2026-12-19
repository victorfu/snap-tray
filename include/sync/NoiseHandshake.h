#pragma once

#include "sync/SyncCrypto.h"

#include <QByteArray>
#include <QByteArrayView>

#include <cstdint>
#include <optional>
#include <vector>

namespace SnapTray::Sync {

// Noise Protocol Framework (revision 34) with 25519, ChaChaPoly and BLAKE2b.
// Only the two patterns device sync uses are implemented:
//   KK - both sides already know each other's static key (paired devices)
//   XX - static keys are exchanged during the handshake (sending to others)
enum class NoisePattern { KK, XX };
enum class NoiseRole { Initiator, Responder };

inline constexpr int kNoiseMaxMessageSize = 65535;

class NoiseCipherState
{
public:
    NoiseCipherState() = default;
    explicit NoiseCipherState(const Key32& key);
    ~NoiseCipherState();
    NoiseCipherState(const NoiseCipherState&) = default;
    NoiseCipherState& operator=(const NoiseCipherState&) = default;

    bool hasKey() const { return m_hasKey; }
    std::uint64_t nonce() const { return m_nonce; }

    // Encrypt/decrypt with the next nonce. Without a key they pass data through,
    // as the Noise specification requires during the first handshake tokens.
    std::optional<QByteArray> encryptWithAd(QByteArrayView ad, QByteArrayView plaintext);
    std::optional<QByteArray> decryptWithAd(QByteArrayView ad, QByteArrayView ciphertext);

private:
    Key32 m_key{};
    bool m_hasKey = false;
    std::uint64_t m_nonce = 0;
};

class NoiseHandshake
{
public:
    NoiseHandshake(NoisePattern pattern, NoiseRole role, const KeyPair& localStatic,
                   std::optional<Key32> remoteStatic, QByteArrayView prologue);
    ~NoiseHandshake();
    NoiseHandshake(const NoiseHandshake&) = delete;
    NoiseHandshake& operator=(const NoiseHandshake&) = delete;

    // Deterministic ephemeral key for test vectors. Must be set before the
    // message that carries the "e" token.
    void setEphemeralForTesting(const KeyPair& ephemeral);

    bool isMyTurn() const;
    bool isFinished() const;
    bool hasFailed() const { return m_failed; }

    std::optional<QByteArray> writeMessage(QByteArrayView payload = {});
    std::optional<QByteArray> readMessage(QByteArrayView message);

    std::optional<Key32> remoteStatic() const { return m_remoteStatic; }
    QByteArray handshakeHash() const { return m_h; }

    struct TransportCiphers {
        NoiseCipherState send;
        NoiseCipherState receive;
    };
    // The transport ciphers, once: nothing before isFinished(), after a
    // failure, or on a second call.
    std::optional<TransportCiphers> split();

    static QByteArray protocolName(NoisePattern pattern);

private:
    enum class Token { E, S, EE, ES, SE, SS };

    const std::vector<std::vector<Token>>& messagePatterns() const;
    bool initiatorWritesMessage(std::size_t index) const { return index % 2 == 0; }
    bool mixKey(QByteArrayView inputKeyMaterial);
    void mixHash(QByteArrayView data);
    std::optional<QByteArray> encryptAndHash(QByteArrayView plaintext);
    std::optional<QByteArray> decryptAndHash(QByteArrayView ciphertext);
    bool mixDh(const Key32& secretKey, const std::optional<Key32>& publicKey);
    bool applyDhToken(Token token);

    NoisePattern m_pattern;
    NoiseRole m_role;
    KeyPair m_static;
    std::optional<KeyPair> m_ephemeral;
    std::optional<Key32> m_remoteStatic;
    std::optional<Key32> m_remoteEphemeral;
    QByteArray m_h;
    QByteArray m_ck;
    NoiseCipherState m_cipher;
    std::size_t m_messageIndex = 0;
    bool m_failed = false;
    bool m_split = false;
};

} // namespace SnapTray::Sync
