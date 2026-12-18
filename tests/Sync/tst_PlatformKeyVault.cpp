#include "platform/SecretProtection.h"
#include "sync/SyncCrypto.h"

#include <QtTest>

using namespace SnapTray;
using Status = Sync::KeyVault::Status;

// Uses the real login Keychain / Secret Service, so it runs only when
// SNAPTRAY_TEST_SYSTEM_KEYCHAIN=1. It stores, reads and deletes one item
// under a throwaway account name.
class tst_PlatformKeyVault : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void storeLoadRemove();
};

void tst_PlatformKeyVault::initTestCase()
{
    if (qgetenv("SNAPTRAY_TEST_SYSTEM_KEYCHAIN") != "1") {
        QSKIP("Set SNAPTRAY_TEST_SYSTEM_KEYCHAIN=1 to test the system keychain");
    }
}

void tst_PlatformKeyVault::storeLoadRemove()
{
    const QString account = QStringLiteral("SnapTray-Test-%1")
                                .arg(QString::fromLatin1(Sync::Crypto::randomBytes(6).toHex()));
    QByteArray key;
    QCOMPARE(loadPlatformKey(account, &key), Status::NotFound);

    const QByteArray stored = Sync::Crypto::randomBytes(32);
    QCOMPARE(storePlatformKey(account, stored), Status::Ok);
    QCOMPARE(loadPlatformKey(account, &key), Status::Ok);
    QCOMPARE(key, stored);
    // A second store (another instance racing) keeps the first key.
    QCOMPARE(storePlatformKey(account, Sync::Crypto::randomBytes(32)), Status::Ok);
    QCOMPARE(loadPlatformKey(account, &key), Status::Ok);
    QCOMPARE(key, stored);

    QVERIFY(removePlatformKey(account));
    QCOMPARE(loadPlatformKey(account, &key), Status::NotFound);
}

QTEST_GUILESS_MAIN(tst_PlatformKeyVault)
#include "tst_PlatformKeyVault.moc"
