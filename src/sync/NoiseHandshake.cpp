#include "sync/NoiseHandshake.h"

#include <QtGlobal>

namespace SnapTray::Sync {

namespace {
constexpr std::uint64_t kMaxNonce = ~std::uint64_t(0);

struct HkdfOutput {
    QByteArray first;
    QByteArray second;
};

HkdfOutput hkdf2(QByteArrayView chainingKey, QByteArrayView inputKeyMaterial)
{
    QByteArray tempKey = Crypto::hmacBlake2b(chainingKey, inputKeyMaterial);
    HkdfOutput out;
    out.first = Crypto::hmacBlake2b(tempKey, QByteArrayView("\x01", 1));
    out.second = Crypto::hmacBlake2b(tempKey, out.first + QByteArray(1, '\x02'));
    Crypto::wipe(tempKey);
    return out;
}

Key32 truncateToKey(const QByteArray& bytes)
{
    return Crypto::toKey(QByteArrayView(bytes).first(kKeySize));
}
} // namespace

NoiseCipherState::NoiseCipherState(const Key32& key)
    : m_key(key)
    , m_hasKey(true)
{
}

NoiseCipherState::~NoiseCipherState()
{
    Crypto::wipe(m_key);
}

std::optional<QByteArray> NoiseCipherState::encryptWithAd(QByteArrayView ad, QByteArrayView plaintext)
{
    if (!m_hasKey) {
        return QByteArray(plaintext.data(), plaintext.size());
    }
    if (m_nonce == kMaxNonce) {
        return std::nullopt;
    }
    return Crypto::aeadEncrypt(m_key, m_nonce++, ad, plaintext);
}

std::optional<QByteArray> NoiseCipherState::decryptWithAd(QByteArrayView ad, QByteArrayView ciphertext)
{
    if (!m_hasKey) {
        return QByteArray(ciphertext.data(), ciphertext.size());
    }
    if (m_nonce == kMaxNonce) {
        return std::nullopt;
    }
    auto plaintext = Crypto::aeadDecrypt(m_key, m_nonce, ad, ciphertext);
    if (plaintext) {
        // The nonce only advances on success, so a forged message cannot
        // desynchronise the session.
        ++m_nonce;
    }
    return plaintext;
}

QByteArray NoiseHandshake::protocolName(NoisePattern pattern)
{
    return pattern == NoisePattern::KK ? QByteArrayLiteral("Noise_KK_25519_ChaChaPoly_BLAKE2b")
                                       : QByteArrayLiteral("Noise_XX_25519_ChaChaPoly_BLAKE2b");
}

NoiseHandshake::NoiseHandshake(NoisePattern pattern, NoiseRole role, const KeyPair& localStatic,
                               std::optional<Key32> remoteStatic, QByteArrayView prologue)
    : m_pattern(pattern)
    , m_role(role)
    , m_static(localStatic)
    , m_remoteStatic(remoteStatic)
{
    const QByteArray name = protocolName(pattern);
    if (name.size() <= kHashSize) {
        m_h = name;
        m_h.append(QByteArray(kHashSize - name.size(), '\0'));
    } else {
        m_h = Crypto::blake2b(name);
    }
    m_ck = m_h;
    mixHash(prologue);

    if (pattern == NoisePattern::KK) {
        // Pre-messages: "-> s" then "<- s", hashed in initiator-then-responder order.
        if (!m_remoteStatic) {
            m_failed = true;
            return;
        }
        const Key32& initiatorStatic = role == NoiseRole::Initiator ? m_static.publicKey : *m_remoteStatic;
        const Key32& responderStatic = role == NoiseRole::Initiator ? *m_remoteStatic : m_static.publicKey;
        mixHash(Crypto::fromKey(initiatorStatic));
        mixHash(Crypto::fromKey(responderStatic));
    }
}

NoiseHandshake::~NoiseHandshake()
{
    m_static.wipe();
    if (m_ephemeral) {
        m_ephemeral->wipe();
    }
    Crypto::wipe(m_ck);
}

void NoiseHandshake::setEphemeralForTesting(const KeyPair& ephemeral)
{
    m_ephemeral = ephemeral;
}

const std::vector<std::vector<NoiseHandshake::Token>>& NoiseHandshake::messagePatterns() const
{
    static const std::vector<std::vector<Token>> kk = {
        {Token::E, Token::ES, Token::SS},
        {Token::E, Token::EE, Token::SE},
    };
    static const std::vector<std::vector<Token>> xx = {
        {Token::E},
        {Token::E, Token::EE, Token::S, Token::ES},
        {Token::S, Token::SE},
    };
    return m_pattern == NoisePattern::KK ? kk : xx;
}

bool NoiseHandshake::isFinished() const
{
    return !m_failed && m_messageIndex >= messagePatterns().size();
}

bool NoiseHandshake::isMyTurn() const
{
    if (m_failed || isFinished()) {
        return false;
    }
    const bool initiatorTurn = initiatorWritesMessage(m_messageIndex);
    return initiatorTurn == (m_role == NoiseRole::Initiator);
}

void NoiseHandshake::mixHash(QByteArrayView data)
{
    QByteArray input = m_h;
    input.append(data.data(), data.size());
    m_h = Crypto::blake2b(input);
}

bool NoiseHandshake::mixKey(QByteArrayView inputKeyMaterial)
{
    HkdfOutput out = hkdf2(m_ck, inputKeyMaterial);
    Crypto::wipe(m_ck);
    m_ck = out.first;
    m_cipher = NoiseCipherState(truncateToKey(out.second));
    Crypto::wipe(out.second);
    return true;
}

std::optional<QByteArray> NoiseHandshake::encryptAndHash(QByteArrayView plaintext)
{
    auto ciphertext = m_cipher.encryptWithAd(m_h, plaintext);
    if (ciphertext) {
        mixHash(*ciphertext);
    }
    return ciphertext;
}

std::optional<QByteArray> NoiseHandshake::decryptAndHash(QByteArrayView ciphertext)
{
    auto plaintext = m_cipher.decryptWithAd(m_h, ciphertext);
    if (plaintext) {
        mixHash(ciphertext);
    }
    return plaintext;
}

bool NoiseHandshake::mixDh(const Key32& secretKey, const std::optional<Key32>& publicKey)
{
    if (!publicKey) {
        return false;
    }
    auto shared = Crypto::dh(secretKey, *publicKey);
    if (!shared) {
        return false;
    }
    mixKey(QByteArrayView(reinterpret_cast<const char*>(shared->data()), kKeySize));
    Crypto::wipe(*shared);
    return true;
}

bool NoiseHandshake::applyDhToken(Token token)
{
    const bool initiator = m_role == NoiseRole::Initiator;
    // A token that needs our own ephemeral key before we have sent one is a
    // protocol violation, never a reason to dereference an empty optional.
    const bool usesLocalEphemeral = token == Token::EE || (token == Token::ES && initiator)
        || (token == Token::SE && !initiator);
    if (usesLocalEphemeral && !m_ephemeral) {
        return false;
    }
    switch (token) {
    case Token::EE:
        return mixDh(m_ephemeral->secretKey, m_remoteEphemeral);
    case Token::ES:
        return initiator ? mixDh(m_ephemeral->secretKey, m_remoteStatic)
                         : mixDh(m_static.secretKey, m_remoteEphemeral);
    case Token::SE:
        return initiator ? mixDh(m_static.secretKey, m_remoteEphemeral)
                         : mixDh(m_ephemeral->secretKey, m_remoteStatic);
    case Token::SS:
        return mixDh(m_static.secretKey, m_remoteStatic);
    case Token::E:
    case Token::S:
        break;
    }
    return false;
}

std::optional<QByteArray> NoiseHandshake::writeMessage(QByteArrayView payload)
{
    if (!isMyTurn()) {
        return std::nullopt;
    }
    QByteArray message;
    for (Token token : messagePatterns()[m_messageIndex]) {
        if (token == Token::E) {
            if (!m_ephemeral) {
                m_ephemeral = KeyPair::generate();
            }
            const QByteArray publicKey = Crypto::fromKey(m_ephemeral->publicKey);
            message.append(publicKey);
            mixHash(publicKey);
        } else if (token == Token::S) {
            auto encrypted = encryptAndHash(Crypto::fromKey(m_static.publicKey));
            if (!encrypted) {
                m_failed = true;
                return std::nullopt;
            }
            message.append(*encrypted);
        } else if (!applyDhToken(token)) {
            m_failed = true;
            return std::nullopt;
        }
    }
    auto encryptedPayload = encryptAndHash(payload);
    if (!encryptedPayload) {
        m_failed = true;
        return std::nullopt;
    }
    message.append(*encryptedPayload);
    if (message.size() > kNoiseMaxMessageSize) {
        m_failed = true;
        return std::nullopt;
    }
    ++m_messageIndex;
    return message;
}

std::optional<QByteArray> NoiseHandshake::readMessage(QByteArrayView message)
{
    if (m_failed || isFinished() || isMyTurn() || message.size() > kNoiseMaxMessageSize) {
        m_failed = true;
        return std::nullopt;
    }
    qsizetype offset = 0;
    for (Token token : messagePatterns()[m_messageIndex]) {
        if (token == Token::E) {
            if (message.size() - offset < kKeySize) {
                m_failed = true;
                return std::nullopt;
            }
            const QByteArrayView publicKey = message.sliced(offset, kKeySize);
            m_remoteEphemeral = Crypto::toKey(publicKey);
            mixHash(publicKey);
            offset += kKeySize;
        } else if (token == Token::S) {
            const qsizetype length = m_cipher.hasKey() ? kKeySize + kMacSize : kKeySize;
            if (message.size() - offset < length) {
                m_failed = true;
                return std::nullopt;
            }
            auto decrypted = decryptAndHash(message.sliced(offset, length));
            if (!decrypted) {
                m_failed = true;
                return std::nullopt;
            }
            m_remoteStatic = Crypto::toKey(*decrypted);
            offset += length;
        } else if (!applyDhToken(token)) {
            m_failed = true;
            return std::nullopt;
        }
    }
    auto payload = decryptAndHash(message.sliced(offset));
    if (!payload) {
        m_failed = true;
        return std::nullopt;
    }
    ++m_messageIndex;
    return payload;
}

std::optional<NoiseHandshake::TransportCiphers> NoiseHandshake::split()
{
    // Before the last message the chaining key is not secret yet, and a
    // second pair would reuse the first one's keys and nonces.
    if (!isFinished() || m_failed || m_split) {
        return std::nullopt;
    }
    m_split = true;
    HkdfOutput out = hkdf2(m_ck, {});
    NoiseCipherState first(truncateToKey(out.first));
    NoiseCipherState second(truncateToKey(out.second));
    Crypto::wipe(out.first);
    Crypto::wipe(out.second);
    if (m_role == NoiseRole::Initiator) {
        return TransportCiphers{first, second};
    }
    return TransportCiphers{second, first};
}

} // namespace SnapTray::Sync
