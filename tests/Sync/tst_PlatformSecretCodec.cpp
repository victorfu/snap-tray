#include "platform/SecretProtection.h"
#include "sync/SyncService.h"

#include <QtTest>
#include <QTemporaryDir>

using namespace SnapTray;

// Does not request interactive access to any system key store.
class tst_PlatformSecretCodec : public QObject
{
    Q_OBJECT

private slots:
    void roundTrip();
#ifdef Q_OS_MACOS
    void encryptedFilesRequireNewPairing();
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
void tst_PlatformSecretCodec::encryptedFilesRequireNewPairing()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    Sync::SyncServiceConfig config;
    config.storeDirectory = directory.path();
    config.tcpPort = 0;
    config.discoveryPort = 0;
    config.announcePorts = {};
    config.subnetScan = false;

    // Write the previous format with a throwaway key, never a system key.
    const QByteArray key = Sync::Crypto::randomBytes(Sync::kKeySize);
    Sync::KeyVault vault;
    vault.load = [key](QByteArray* out) {
        *out = key;
        return Sync::KeyVault::Status::Ok;
    };
    config.codec = Sync::SecretCodec::vaulted(vault);
    QByteArray previous;
    {
        Sync::SyncService old(config);
        QVERIFY(old.start(QStringLiteral("Desk")));
        previous = old.deviceId();
    }
    config.codec = platformSecretCodec();
    QByteArray current;
    {
        Sync::SyncService service(config);
        QSignalSpy reset(&service, &Sync::SyncService::storageReset);
        QVERIFY(service.start(QStringLiteral("Desk")));
        QCOMPARE(reset.size(), 1);
        QVERIFY(!service.hasOtherDevices());
        current = service.deviceId();
        QVERIFY(!current.isEmpty());
        QVERIFY(current != previous);
    }
    Sync::SyncService reopened(config);
    QSignalSpy reset(&reopened, &Sync::SyncService::storageReset);
    QVERIFY(reopened.start(QStringLiteral("Desk")));
    QCOMPARE(reset.size(), 0);
    QCOMPARE(reopened.deviceId(), current);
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
