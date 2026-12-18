#include "platform/SecretProtection.h"

#include <QtTest>

using namespace SnapTray;

// Windows only: the codec that protects saved device keys with DPAPI for the
// current user. It prompts for nothing and stores nothing outside the test.
class tst_PlatformSecretCodec : public QObject
{
    Q_OBJECT

private slots:
    void roundTrip();
    void tamperedDataIsNotReadable();
};

void tst_PlatformSecretCodec::roundTrip()
{
    const Sync::SecretCodec codec = platformSecretCodec();
    const QByteArray secret("device sync test secret");
    const QByteArray sealed = codec.protect(secret);
    QVERIFY(!sealed.isEmpty());
    QVERIFY(!sealed.contains(secret));
    const Sync::Unprotected opened = codec.unprotect(sealed);
    QVERIFY(opened.data.has_value());
    QCOMPARE(*opened.data, secret);
    QVERIFY(!opened.keyUnavailable);
}

void tst_PlatformSecretCodec::tamperedDataIsNotReadable()
{
    const Sync::SecretCodec codec = platformSecretCodec();
    QByteArray sealed = codec.protect(QByteArray("device sync test secret"));
    QVERIFY(!sealed.isEmpty());
    sealed[sealed.size() - 1] = char(sealed[sealed.size() - 1] ^ 0x01);
    QVERIFY(!codec.unprotect(sealed).data.has_value());
    QVERIFY(!codec.unprotect(QByteArray("not a DPAPI blob")).data.has_value());
}

QTEST_GUILESS_MAIN(tst_PlatformSecretCodec)
#include "tst_PlatformSecretCodec.moc"
