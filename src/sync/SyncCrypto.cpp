#include "sync/SyncCrypto.h"

#include <QRandomGenerator>
#include <QString>
#include <QtEndian>

#include <algorithm>
#include <cstring>

extern "C" {
#include "monocypher.h"
}

namespace SnapTray::Sync {

namespace {
constexpr int kBlake2bBlockSize = 128;
constexpr int kNonceSize = 12;
constexpr int kXNonceSize = 24;

const std::uint8_t* bytes(QByteArrayView view)
{
    return reinterpret_cast<const std::uint8_t*>(view.data());
}

std::uint8_t* bytes(QByteArray& array)
{
    return reinterpret_cast<std::uint8_t*>(array.data());
}

void ietfNonce(std::uint8_t out[kNonceSize], std::uint64_t counter)
{
    std::memset(out, 0, kNonceSize);
    qToLittleEndian(counter, out + 4);
}
} // namespace

KeyPair KeyPair::generate()
{
    return fromSecret(Crypto::randomKey());
}

KeyPair KeyPair::fromSecret(const Key32& secretKey)
{
    KeyPair pair;
    pair.secretKey = secretKey;
    crypto_x25519_public_key(pair.publicKey.data(), pair.secretKey.data());
    return pair;
}

void KeyPair::wipe()
{
    Crypto::wipe(secretKey);
    publicKey.fill(0);
}

namespace Crypto {

QByteArray randomBytes(int size)
{
    QByteArray out(size, Qt::Uninitialized);
    auto* generator = QRandomGenerator::system();
    for (int i = 0; i < size; i += 4) {
        const quint32 value = generator->generate();
        std::memcpy(out.data() + i, &value, std::min(4, size - i));
    }
    return out;
}

Key32 randomKey()
{
    QByteArray random = randomBytes(kKeySize);
    Key32 key = toKey(random);
    wipe(random);
    return key;
}

Key32 toKey(QByteArrayView view)
{
    // Callers check the size of anything that came from outside. Getting
    // here with another size is a bug, and carrying on with a zeroed key
    // would be worse than stopping.
    if (view.size() != kKeySize) {
        qFatal("DeviceSync: toKey() needs exactly %d bytes, got %d", kKeySize, int(view.size()));
    }
    Key32 key{};
    std::memcpy(key.data(), view.data(), kKeySize);
    return key;
}

QByteArray fromKey(const Key32& key)
{
    return QByteArray(reinterpret_cast<const char*>(key.data()), kKeySize);
}

std::optional<Key32> dh(const Key32& secretKey, const Key32& publicKey)
{
    Key32 shared{};
    crypto_x25519(shared.data(), secretKey.data(), publicKey.data());
    static const Key32 zero{};
    if (crypto_verify32(shared.data(), zero.data()) == 0) {
        return std::nullopt;
    }
    return shared;
}

QByteArray blake2b(QByteArrayView data, int size)
{
    QByteArray out(size, Qt::Uninitialized);
    crypto_blake2b(bytes(out), size_t(size), bytes(data), size_t(data.size()));
    return out;
}

QByteArray blake2bKeyed(QByteArrayView key, QByteArrayView data, int size)
{
    QByteArray out(size, Qt::Uninitialized);
    crypto_blake2b_keyed(bytes(out), size_t(size), bytes(key), size_t(key.size()), bytes(data),
                         size_t(data.size()));
    return out;
}

QByteArray hmacBlake2b(QByteArrayView key, QByteArrayView data)
{
    // RFC 2104 HMAC over BLAKE2b-512, as the Noise specification requires.
    QByteArray block(kBlake2bBlockSize, '\0');
    if (key.size() > kBlake2bBlockSize) {
        const QByteArray hashed = blake2b(key);
        std::memcpy(block.data(), hashed.constData(), hashed.size());
    } else {
        std::memcpy(block.data(), key.data(), key.size());
    }

    QByteArray inner(kBlake2bBlockSize, Qt::Uninitialized);
    QByteArray outer(kBlake2bBlockSize, Qt::Uninitialized);
    for (int i = 0; i < kBlake2bBlockSize; ++i) {
        inner[i] = char(block[i] ^ 0x36);
        outer[i] = char(block[i] ^ 0x5c);
    }

    crypto_blake2b_ctx ctx;
    QByteArray innerHash(kHashSize, Qt::Uninitialized);
    crypto_blake2b_init(&ctx, kHashSize);
    crypto_blake2b_update(&ctx, bytes(inner), size_t(inner.size()));
    crypto_blake2b_update(&ctx, bytes(data), size_t(data.size()));
    crypto_blake2b_final(&ctx, bytes(innerHash));

    QByteArray out(kHashSize, Qt::Uninitialized);
    crypto_blake2b_init(&ctx, kHashSize);
    crypto_blake2b_update(&ctx, bytes(outer), size_t(outer.size()));
    crypto_blake2b_update(&ctx, bytes(innerHash), size_t(innerHash.size()));
    crypto_blake2b_final(&ctx, bytes(out));

    wipe(block);
    wipe(inner);
    wipe(outer);
    wipe(innerHash);
    return out;
}

QByteArray aeadEncrypt(const Key32& key, std::uint64_t nonce, QByteArrayView ad,
                       QByteArrayView plaintext)
{
    std::uint8_t n[kNonceSize];
    ietfNonce(n, nonce);
    QByteArray out(plaintext.size() + kMacSize, Qt::Uninitialized);
    // A fresh context per message is exactly RFC 8439: the first write derives
    // the Poly1305 key from block 0 and encrypts from block 1.
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key.data(), n);
    crypto_aead_write(&ctx, bytes(out), bytes(out) + plaintext.size(), bytes(ad),
                      size_t(ad.size()), bytes(plaintext), size_t(plaintext.size()));
    crypto_wipe(&ctx, sizeof ctx);
    return out;
}

std::optional<QByteArray> aeadDecrypt(const Key32& key, std::uint64_t nonce, QByteArrayView ad,
                                      QByteArrayView ciphertext)
{
    if (ciphertext.size() < kMacSize) {
        return std::nullopt;
    }
    std::uint8_t n[kNonceSize];
    ietfNonce(n, nonce);
    const qsizetype textSize = ciphertext.size() - kMacSize;
    QByteArray out(textSize, Qt::Uninitialized);
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key.data(), n);
    const int mismatch = crypto_aead_read(&ctx, bytes(out), bytes(ciphertext) + textSize, bytes(ad),
                                          size_t(ad.size()), bytes(ciphertext), size_t(textSize));
    crypto_wipe(&ctx, sizeof ctx);
    if (mismatch != 0) {
        wipe(out);
        return std::nullopt;
    }
    return out;
}

QByteArray sealPacket(const Key32& key, QByteArrayView ad, QByteArrayView plaintext)
{
    QByteArray out = randomBytes(kXNonceSize);
    out.resize(kXNonceSize + plaintext.size() + kMacSize);
    std::uint8_t* base = bytes(out);
    crypto_aead_lock(base + kXNonceSize, base + kXNonceSize + plaintext.size(), key.data(), base,
                     bytes(ad), size_t(ad.size()), bytes(plaintext), size_t(plaintext.size()));
    return out;
}

std::optional<QByteArray> openPacket(const Key32& key, QByteArrayView ad, QByteArrayView sealed)
{
    if (sealed.size() < kXNonceSize + kMacSize) {
        return std::nullopt;
    }
    const qsizetype textSize = sealed.size() - kXNonceSize - kMacSize;
    QByteArray out(textSize, Qt::Uninitialized);
    const std::uint8_t* base = bytes(sealed);
    if (crypto_aead_unlock(bytes(out), base + kXNonceSize + textSize, key.data(), base, bytes(ad),
                           size_t(ad.size()), base + kXNonceSize, size_t(textSize))
        != 0) {
        wipe(out);
        return std::nullopt;
    }
    return out;
}

bool constantTimeEquals(QByteArrayView a, QByteArrayView b)
{
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

void wipe(QByteArray& data)
{
    if (!data.isEmpty()) {
        crypto_wipe(data.data(), size_t(data.size()));
    }
}

void wipe(Key32& key)
{
    crypto_wipe(key.data(), key.size());
}

QString shortFingerprint(const Key32& publicKey)
{
    const QByteArray digest = blake2b(QByteArrayView(reinterpret_cast<const char*>(publicKey.data()),
                                                     kKeySize),
                                      2);
    return QString::fromLatin1(digest.toHex().toUpper());
}

} // namespace Crypto
} // namespace SnapTray::Sync
