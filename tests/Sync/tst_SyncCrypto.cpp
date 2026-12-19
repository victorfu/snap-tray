#include "sync/NoiseHandshake.h"
#include "sync/SyncCrypto.h"

#include <QtTest>

using namespace SnapTray::Sync;

namespace {
struct NoiseVector {
    const char* name;
    NoisePattern pattern;
    const char* prologue;
    const char* initStatic;
    const char* initEphemeral;
    const char* respStatic;
    const char* respEphemeral;
    const char* handshakeHash;
    std::vector<std::pair<const char*, const char*>> messages;  // payload, ciphertext
};

// From the cacophony test vectors (github.com/haskell-cryptography/cacophony,
// vectors/cacophony.txt), which every conforming Noise implementation must match.
const std::vector<NoiseVector>& vectors()
{
    static const std::vector<NoiseVector> all = {
        {"Noise_KK_25519_ChaChaPoly_BLAKE2b",
         NoisePattern::KK,
         "4a6f686e2047616c74",
         "e61ef9919cde45dd5f82166404bd08e38bceb5dfdfded0a34c8df7ed542214d1",
         "893e28b9dc6ca8d611ab664754b8ceb7bac5117349a4439a6b0569da977c464a",
         "4a3acbfdb163dec651dfa3194dece676d437029c62a408b4c5ea9114246e4893",
         "bbdb4cdbd309f1a1f2e1456967fe288cadd6f712d65dc7b7793d5e63da6b375b",
         "76dbc866183c8ee7363dbf0ebab8d6355010245f9817aa78359818a03a052586d7e8b4bb2ae5622a1a61212df90af04bb2b2cc189ce0e819ba0c4970c9f71805",
         {
             {"4c756477696720766f6e204d69736573",
              "ca35def5ae56cec33dc2036731ab14896bc4c75dbb07a61f879f8e3afa4c7944f79a1d4b21fc3ea4a0c87213b8b4f0599d758682c26a3ae5e09195a3e742bc74"},
             {"4d757272617920526f746862617264",
              "95ebc60d2b1fa672c1f46a8aa265ef51bfe38e7ccb39ec5be34069f144808843e20b1bf85731f75d7e21b5d54baaa66341de4292c3d42571c1bd7e7f1abe38"},
             {"462e20412e20486179656b", "25bfaa58833b07cdd6af7c07f2c51daac681a8ac0a02dd373259bd"},
             {"4361726c204d656e676572", "ef586cff556dec8ef0053871ff0d4bf3f2c72e842487ec6d1da69f"},
             {"4a65616e2d426170746973746520536179",
              "3265d50513550a354425d0218ba1e5f25d4994ce8990e6964398dba5982dbcbd85"},
             {"457567656e2042f6686d20766f6e2042617765726b",
              "f11c02d5c3223d7b9281b52e1b134962b91bc3bfbd1646354dab9fc19b66bf6c1e0a6f431e"},
         }},
    };
    return all;
}

Key32 keyFromHex(const char* hex)
{
    return Crypto::toKey(QByteArray::fromHex(hex));
}
} // namespace

class tst_SyncCrypto : public QObject
{
    Q_OBJECT

private slots:
    void noiseVectors_data();
    void noiseVectors();
    void noiseXxVector();
    void noiseRejectsTamperedHandshake();
    void noiseKkRejectsWrongStaticKey();
    void noiseRejectsTruncatedMessages_data();
    void noiseRejectsTruncatedMessages();
    void noiseXxRejectsTamperedMessages();
    void splitOnlyOnceAndOnlyWhenFinished();
    void transportRejectsReplayAndReorder();
    void sealedPacketRoundTripAndTamper();
    void dhRejectsLowOrderPoint();
    void hmacMatchesKnownAnswer();
    void fingerprintIsStableAndShort();
};

void tst_SyncCrypto::noiseVectors_data()
{
    QTest::addColumn<int>("index");
    for (int i = 0; i < int(vectors().size()); ++i) {
        QTest::newRow(vectors()[i].name) << i;
    }
}

void tst_SyncCrypto::noiseVectors()
{
    QFETCH(int, index);
    const NoiseVector& v = vectors()[index];
    const KeyPair initStatic = KeyPair::fromSecret(keyFromHex(v.initStatic));
    const KeyPair respStatic = KeyPair::fromSecret(keyFromHex(v.respStatic));
    const QByteArray prologue = QByteArray::fromHex(v.prologue);

    NoiseHandshake initiator(v.pattern, NoiseRole::Initiator, initStatic,
                             v.pattern == NoisePattern::KK ? std::optional(respStatic.publicKey) : std::nullopt,
                             prologue);
    NoiseHandshake responder(v.pattern, NoiseRole::Responder, respStatic,
                             v.pattern == NoisePattern::KK ? std::optional(initStatic.publicKey) : std::nullopt,
                             prologue);
    initiator.setEphemeralForTesting(KeyPair::fromSecret(keyFromHex(v.initEphemeral)));
    responder.setEphemeralForTesting(KeyPair::fromSecret(keyFromHex(v.respEphemeral)));

    std::optional<NoiseHandshake::TransportCiphers> initCiphers;
    std::optional<NoiseHandshake::TransportCiphers> respCiphers;
    for (std::size_t i = 0; i < v.messages.size(); ++i) {
        const QByteArray payload = QByteArray::fromHex(v.messages[i].first);
        const QByteArray expected = QByteArray::fromHex(v.messages[i].second);
        const bool initiatorSends = i % 2 == 0;
        NoiseHandshake& sender = initiatorSends ? initiator : responder;
        NoiseHandshake& receiver = initiatorSends ? responder : initiator;

        if (!initCiphers) {
            const auto written = sender.writeMessage(payload);
            QVERIFY(written.has_value());
            QCOMPARE(written->toHex(), expected.toHex());
            const auto read = receiver.readMessage(*written);
            QVERIFY(read.has_value());
            QCOMPARE(*read, payload);
            if (initiator.isFinished() && responder.isFinished()) {
                QCOMPARE(initiator.handshakeHash().toHex(), QByteArray(v.handshakeHash));
                QCOMPARE(responder.handshakeHash(), initiator.handshakeHash());
                initCiphers = initiator.split();
                respCiphers = responder.split();
            }
            continue;
        }

        auto& sendCipher = initiatorSends ? initCiphers->send : respCiphers->send;
        auto& receiveCipher = initiatorSends ? respCiphers->receive : initCiphers->receive;
        const auto encrypted = sendCipher.encryptWithAd({}, payload);
        QVERIFY(encrypted.has_value());
        QCOMPARE(encrypted->toHex(), expected.toHex());
        const auto decrypted = receiveCipher.decryptWithAd({}, *encrypted);
        QVERIFY(decrypted.has_value());
        QCOMPARE(*decrypted, payload);
    }
    QVERIFY(initCiphers.has_value());
}

void tst_SyncCrypto::noiseXxVector()
{
    // Noise_XX_25519_ChaChaPoly_BLAKE2b from the same vector file.
    const KeyPair initStatic = KeyPair::fromSecret(
        keyFromHex("e61ef9919cde45dd5f82166404bd08e38bceb5dfdfded0a34c8df7ed542214d1"));
    const KeyPair respStatic = KeyPair::fromSecret(
        keyFromHex("4a3acbfdb163dec651dfa3194dece676d437029c62a408b4c5ea9114246e4893"));
    const QByteArray prologue = QByteArray::fromHex("4a6f686e2047616c74");
    NoiseHandshake initiator(NoisePattern::XX, NoiseRole::Initiator, initStatic, std::nullopt, prologue);
    NoiseHandshake responder(NoisePattern::XX, NoiseRole::Responder, respStatic, std::nullopt, prologue);
    initiator.setEphemeralForTesting(KeyPair::fromSecret(
        keyFromHex("893e28b9dc6ca8d611ab664754b8ceb7bac5117349a4439a6b0569da977c464a")));
    responder.setEphemeralForTesting(KeyPair::fromSecret(
        keyFromHex("bbdb4cdbd309f1a1f2e1456967fe288cadd6f712d65dc7b7793d5e63da6b375b")));

    const auto m1 = initiator.writeMessage(QByteArray::fromHex("4c756477696720766f6e204d69736573"));
    QVERIFY(m1 && responder.readMessage(*m1));
    const auto m2 = responder.writeMessage(QByteArray::fromHex("4d757272617920526f746862617264"));
    QVERIFY(m2 && initiator.readMessage(*m2));
    const auto m3 = initiator.writeMessage(QByteArray::fromHex("462e20412e20486179656b"));
    QVERIFY(m3 && responder.readMessage(*m3));
    QVERIFY(initiator.isFinished() && responder.isFinished());
    QCOMPARE(initiator.handshakeHash().toHex(),
             QByteArray("8cf47d7b3cb5804c0109d48e8bcdbee2cbb65687d8ea2c92994ca361fb86151ad93627b98936cbb32de56e8abb21def3925011ac3e35db9cbeea73ab9a4392c2"));
    QCOMPARE(*responder.remoteStatic(), initStatic.publicKey);
    QCOMPARE(*initiator.remoteStatic(), respStatic.publicKey);
}

void tst_SyncCrypto::noiseRejectsTamperedHandshake()
{
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    NoiseHandshake initiator(NoisePattern::KK, NoiseRole::Initiator, a, b.publicKey, "p");
    NoiseHandshake responder(NoisePattern::KK, NoiseRole::Responder, b, a.publicKey, "p");
    auto m1 = initiator.writeMessage("hello");
    QVERIFY(m1.has_value());
    (*m1)[m1->size() - 1] = char((*m1)[m1->size() - 1] ^ 1);
    QVERIFY(!responder.readMessage(*m1).has_value());
    QVERIFY(responder.hasFailed());
    QVERIFY(!responder.writeMessage().has_value());
}

void tst_SyncCrypto::noiseKkRejectsWrongStaticKey()
{
    // An attacker who knows B's public key but is not a paired device cannot
    // pass as A: the responder expects A's static key.
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    const KeyPair mallory = KeyPair::generate();
    NoiseHandshake attacker(NoisePattern::KK, NoiseRole::Initiator, mallory, b.publicKey, "p");
    NoiseHandshake responder(NoisePattern::KK, NoiseRole::Responder, b, a.publicKey, "p");
    const auto m1 = attacker.writeMessage();
    QVERIFY(m1.has_value());
    QVERIFY(!responder.readMessage(*m1).has_value());
}

void tst_SyncCrypto::noiseRejectsTruncatedMessages_data()
{
    QTest::addColumn<int>("pattern");
    QTest::addColumn<int>("length");
    for (const int length : {0, 1, 31, 32, 47}) {
        QTest::addRow("KK first message cut to %d", length) << int(NoisePattern::KK) << length;
        QTest::addRow("XX second message cut to %d", length) << int(NoisePattern::XX) << length;
    }
    QTest::addRow("XX second message cut to 79") << int(NoisePattern::XX) << 79;
}

void tst_SyncCrypto::noiseRejectsTruncatedMessages()
{
    // The first bytes a stranger sends: every short read must fail cleanly.
    QFETCH(int, pattern);
    QFETCH(int, length);
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    if (NoisePattern(pattern) == NoisePattern::KK) {
        NoiseHandshake initiator(NoisePattern::KK, NoiseRole::Initiator, a, b.publicKey, "p");
        NoiseHandshake responder(NoisePattern::KK, NoiseRole::Responder, b, a.publicKey, "p");
        const auto m1 = initiator.writeMessage();
        QVERIFY(m1.has_value() && m1->size() > length);
        QVERIFY(!responder.readMessage(m1->first(length)).has_value());
        QVERIFY(responder.hasFailed());
        return;
    }
    NoiseHandshake initiator(NoisePattern::XX, NoiseRole::Initiator, a, std::nullopt, "p");
    NoiseHandshake responder(NoisePattern::XX, NoiseRole::Responder, b, std::nullopt, "p");
    QVERIFY(responder.readMessage(*initiator.writeMessage()));
    const auto m2 = responder.writeMessage();
    QVERIFY(m2.has_value() && m2->size() > length);
    QVERIFY(!initiator.readMessage(m2->first(length)).has_value());
    QVERIFY(initiator.hasFailed());
}

void tst_SyncCrypto::noiseXxRejectsTamperedMessages()
{
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    {
        NoiseHandshake initiator(NoisePattern::XX, NoiseRole::Initiator, a, std::nullopt, "p");
        NoiseHandshake responder(NoisePattern::XX, NoiseRole::Responder, b, std::nullopt, "p");
        QVERIFY(responder.readMessage(*initiator.writeMessage()));
        auto m2 = responder.writeMessage();
        QVERIFY(m2.has_value());
        (*m2)[40] = char((*m2)[40] ^ 1);  // inside the encrypted static key
        QVERIFY(!initiator.readMessage(*m2).has_value());
        QVERIFY(initiator.hasFailed());
    }
    {
        NoiseHandshake initiator(NoisePattern::XX, NoiseRole::Initiator, a, std::nullopt, "p");
        NoiseHandshake responder(NoisePattern::XX, NoiseRole::Responder, b, std::nullopt, "p");
        QVERIFY(responder.readMessage(*initiator.writeMessage()));
        QVERIFY(initiator.readMessage(*responder.writeMessage()));
        auto m3 = initiator.writeMessage();
        QVERIFY(m3.has_value());
        (*m3)[m3->size() - 1] = char((*m3)[m3->size() - 1] ^ 1);
        QVERIFY(!responder.readMessage(*m3).has_value());
        QVERIFY(!responder.isFinished());
    }
}

void tst_SyncCrypto::splitOnlyOnceAndOnlyWhenFinished()
{
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    NoiseHandshake initiator(NoisePattern::XX, NoiseRole::Initiator, a, std::nullopt, "p");
    NoiseHandshake responder(NoisePattern::XX, NoiseRole::Responder, b, std::nullopt, "p");
    // After the first XX message nothing secret has been mixed in yet.
    QVERIFY(responder.readMessage(*initiator.writeMessage()));
    QVERIFY(!initiator.split().has_value());
    QVERIFY(!responder.split().has_value());
    QVERIFY(initiator.readMessage(*responder.writeMessage()));
    QVERIFY(responder.readMessage(*initiator.writeMessage()));
    QVERIFY(initiator.split().has_value());
    // A second pair would repeat the first one's keys and nonces.
    QVERIFY(!initiator.split().has_value());

    NoiseHandshake failed(NoisePattern::KK, NoiseRole::Responder, b, a.publicKey, "p");
    QVERIFY(!failed.readMessage(QByteArray(48, 'x')).has_value());
    QVERIFY(!failed.split().has_value());
}

void tst_SyncCrypto::transportRejectsReplayAndReorder()
{
    const KeyPair a = KeyPair::generate();
    const KeyPair b = KeyPair::generate();
    NoiseHandshake initiator(NoisePattern::KK, NoiseRole::Initiator, a, b.publicKey, "p");
    NoiseHandshake responder(NoisePattern::KK, NoiseRole::Responder, b, a.publicKey, "p");
    QVERIFY(responder.readMessage(*initiator.writeMessage()));
    QVERIFY(initiator.readMessage(*responder.writeMessage()));
    auto send = initiator.split()->send;
    auto receive = responder.split()->receive;

    const auto first = send.encryptWithAd({}, "one");
    const auto second = send.encryptWithAd({}, "two");
    QVERIFY(!receive.decryptWithAd({}, *second).has_value());  // out of order
    QCOMPARE(*receive.decryptWithAd({}, *first), QByteArray("one"));
    QVERIFY(!receive.decryptWithAd({}, *first).has_value());   // replay
    QCOMPARE(*receive.decryptWithAd({}, *second), QByteArray("two"));
}

void tst_SyncCrypto::sealedPacketRoundTripAndTamper()
{
    const Key32 key = Crypto::randomKey();
    QByteArray sealed = Crypto::sealPacket(key, "ad", "payload");
    QCOMPARE(*Crypto::openPacket(key, "ad", sealed), QByteArray("payload"));
    QVERIFY(!Crypto::openPacket(key, "other", sealed).has_value());
    QVERIFY(!Crypto::openPacket(Crypto::randomKey(), "ad", sealed).has_value());
    sealed[30] = char(sealed[30] ^ 0x80);
    QVERIFY(!Crypto::openPacket(key, "ad", sealed).has_value());
    QVERIFY(!Crypto::openPacket(key, "ad", "short").has_value());
}

void tst_SyncCrypto::dhRejectsLowOrderPoint()
{
    const Key32 zeroPoint{};
    QVERIFY(!Crypto::dh(Crypto::randomKey(), zeroPoint).has_value());
    Key32 orderOnePoint{};
    orderOnePoint[0] = 1;  // u = 1 also has small order: the shared secret is all zero
    QVERIFY(!Crypto::dh(Crypto::randomKey(), orderOnePoint).has_value());
}

void tst_SyncCrypto::hmacMatchesKnownAnswer()
{
    // Reference value from Python: hmac.new(key, data, hashlib.blake2b).
    QCOMPARE(Crypto::hmacBlake2b("key", "The quick brown fox jumps over the lazy dog").toHex(),
             QByteArray("92294f92c0dfb9b00ec9ae8bd94d7e7d8a036b885a499f149dfe2fd2199394aa"
                        "af6b8894a1730cccb2cd050f9bcf5062a38b51b0dab33207f8ef35ae2c9df51b"));
    // The long-key path: a key longer than the block is hashed first.
    const QByteArray longKey(200, 'k');
    const QByteArray viaLongKey = Crypto::hmacBlake2b(longKey, "data");
    const QByteArray viaHashedKey = Crypto::hmacBlake2b(Crypto::blake2b(longKey), "data");
    QCOMPARE(viaLongKey, viaHashedKey);
    QCOMPARE(viaLongKey.size(), kHashSize);
}

void tst_SyncCrypto::fingerprintIsStableAndShort()
{
    const KeyPair pair = KeyPair::generate();
    const QString fingerprint = Crypto::shortFingerprint(pair.publicKey);
    QCOMPARE(fingerprint.size(), 4);
    QCOMPARE(Crypto::shortFingerprint(pair.publicKey), fingerprint);
    // It must depend on the key: of many keys, hardly any share one.
    QSet<QString> seen;
    for (int i = 0; i < 64; ++i) {
        seen.insert(Crypto::shortFingerprint(KeyPair::generate().publicKey));
    }
    QVERIFY(seen.size() > 48);
}

QTEST_GUILESS_MAIN(tst_SyncCrypto)
#include "tst_SyncCrypto.moc"
