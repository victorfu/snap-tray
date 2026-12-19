#include "platform/SecretProtection.h"

#include <QtTest>

using namespace SnapTray;

// Does not request interactive access to any system key store.
class tst_PlatformSecretCodec : public QObject
{
    Q_OBJECT

private slots:
    void roundTrip();
#ifdef Q_OS_MACOS
    void legacyPairingNeedsExplicitImport();
#else
    void tamperedDataIsNotReadable();
#endif
};

void tst_PlatformSecretCodec::roundTrip()
{
    const Sync::SecretCodec codec = platformSecretCodec();
    const QByteArray secret("device sync test secret");
    const QByteArray sealed = codec.protect(secret);
    QVERIFY(!sealed.isEmpty());
#ifdef Q_OS_MACOS
    QCOMPARE(sealed, secret);
#else
    QVERIFY(!sealed.contains(secret));
#endif
    const Sync::Unprotected opened = codec.unprotect(sealed);
    QVERIFY(opened.data.has_value());
    QCOMPARE(*opened.data, secret);
    QVERIFY(!opened.keyUnavailable);
}

#ifdef Q_OS_MACOS
void tst_PlatformSecretCodec::legacyPairingNeedsExplicitImport()
{
    const auto codec = platformSecretCodec();
    const auto result = codec.unprotect(QByteArrayLiteral("STV1legacy"));
    QVERIFY(!result.data);
    QVERIFY(result.keyUnavailable);
    const auto legacy = legacyDeviceSyncVault();
    QVERIFY(legacy.load);
    QVERIFY(!legacy.store);
}
#else
void tst_PlatformSecretCodec::tamperedDataIsNotReadable()
{
    const Sync::SecretCodec codec = platformSecretCodec();
    QByteArray sealed = codec.protect(QByteArray("device sync test secret"));
    QVERIFY(!sealed.isEmpty());
    sealed[sealed.size() - 1] = char(sealed[sealed.size() - 1] ^ 0x01);
    QVERIFY(!codec.unprotect(sealed).data.has_value());
    QVERIFY(!codec.unprotect(QByteArray("not a DPAPI blob")).data.has_value());
}

#endif

QTEST_GUILESS_MAIN(tst_PlatformSecretCodec)
#include "tst_PlatformSecretCodec.moc"
