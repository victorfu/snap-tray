#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <array>
#include <cstdint>
#include <optional>

namespace SnapTray::Sync {

inline constexpr int kKeySize = 32;
inline constexpr int kHashSize = 64;   // BLAKE2b-512, as Noise's BLAKE2b uses
inline constexpr int kMacSize = 16;    // Poly1305 tag

using Key32 = std::array<std::uint8_t, kKeySize>;

struct KeyPair {
    Key32 secretKey{};
    Key32 publicKey{};

    KeyPair() = default;
    KeyPair(const KeyPair&) = default;
    KeyPair& operator=(const KeyPair&) = default;
    // Every copy clears its secret when it goes away, temporaries included.
    ~KeyPair() { wipe(); }

    static KeyPair generate();
    static KeyPair fromSecret(const Key32& secretKey);
    void wipe();  // clears both halves
};

// Thin wrappers over Monocypher so the rest of the sync code never handles raw
// primitives. Every function is deterministic except randomBytes(),
// randomKey() and sealPacket() (which picks a random nonce).
namespace Crypto {

QByteArray randomBytes(int size);
Key32 randomKey();

Key32 toKey(QByteArrayView bytes);  // bytes must be exactly kKeySize long; aborts otherwise
QByteArray fromKey(const Key32& key);

// X25519. Returns nullopt for an all-zero result (a low-order peer point),
// which every caller must treat as a failed exchange.
std::optional<Key32> dh(const Key32& secretKey, const Key32& publicKey);

QByteArray blake2b(QByteArrayView data, int size = kHashSize);
QByteArray blake2bKeyed(QByteArrayView key, QByteArrayView data, int size = kHashSize);
QByteArray hmacBlake2b(QByteArrayView key, QByteArrayView data);

// RFC 8439 ChaCha20-Poly1305 with a 64-bit counter nonce, encoded as Noise
// specifies: 32 zero bits followed by the little-endian counter.
QByteArray aeadEncrypt(const Key32& key, std::uint64_t nonce, QByteArrayView ad,
                       QByteArrayView plaintext);
std::optional<QByteArray> aeadDecrypt(const Key32& key, std::uint64_t nonce, QByteArrayView ad,
                                      QByteArrayView ciphertext);

// XChaCha20-Poly1305 with a random 24-byte nonce, for self-contained packets
// such as discovery beacons. Output is nonce || ciphertext || tag.
QByteArray sealPacket(const Key32& key, QByteArrayView ad, QByteArrayView plaintext);
std::optional<QByteArray> openPacket(const Key32& key, QByteArrayView ad, QByteArrayView sealed);

bool constantTimeEquals(QByteArrayView a, QByteArrayView b);
void wipe(QByteArray& bytes);
void wipe(Key32& key);

// Short, human-comparable label for a public key (e.g. "3F2A").
QString shortFingerprint(const Key32& publicKey);

} // namespace Crypto
} // namespace SnapTray::Sync
