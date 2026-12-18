#include "sync/SyncFileNames.h"
#include "sync/SyncService.h"
#include "sync/SyncStore.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace SnapTray::Sync;

namespace {
const QString kIdentity = QStringLiteral("identity.bin");
const QString kGroup = QStringLiteral("group.bin");

// A codec like DPAPI on another machine: it can write, but cannot read back.
SecretCodec failingUnprotect()
{
    SecretCodec codec = SecretCodec::plain();
    codec.unprotect = [](const QByteArray&) { return std::optional<QByteArray>(); };
    return codec;
}

QByteArray readAll(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void writeAll(const QString& path, const QByteArray& data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

SyncServiceConfig serviceConfig(const QString& directory)
{
    SyncServiceConfig config;
    config.storeDirectory = directory;
    config.tcpPort = 0;
    config.discoveryPort = 0;
    config.announcePorts = {};
    config.subnetScan = false;
    return config;
}
} // namespace

class tst_SyncStore : public QObject
{
    Q_OBJECT

private slots:
    void missingIdentityIsCreated();
    void savedIdentityIsLoaded();
    void undecryptableIdentityIsSetAsideNotOverwritten();
    void unparsableIdentityIsSetAside();
    void unreadableIdentityIsLeftAlone();
    void groupReadStatus();
    void filesArePrivate();
    void serviceRefusesToStartOverUnreadableGroup();
    void serviceReportsResetForUndecryptableStore();
    void fileSafeNames();
    void uniqueFilePathNeverReusesAName();
};

void tst_SyncStore::missingIdentityIsCreated()
{
    QTemporaryDir dir;
    SyncStore store(dir.path());
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    QCOMPARE(store.deviceId().size(), kDeviceIdSize);
    QVERIFY(QFile::exists(QDir(dir.path()).filePath(kIdentity)));
}

void tst_SyncStore::savedIdentityIsLoaded()
{
    QTemporaryDir dir;
    QByteArray id;
    {
        SyncStore store(dir.path());
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
        id = store.deviceId();
    }
    SyncStore again(dir.path());
    QCOMPARE(again.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(again.deviceId(), id);
}

void tst_SyncStore::undecryptableIdentityIsSetAsideNotOverwritten()
{
    QTemporaryDir dir;
    {
        SyncStore store(dir.path());
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    }
    const QString path = QDir(dir.path()).filePath(kIdentity);
    const QByteArray original = readAll(path);

    SyncStore roamed(dir.path(), failingUnprotect());
    QCOMPARE(roamed.loadOrCreateIdentity(), SyncStore::IdentityLoad::Recreated);
    // The old bytes survive, for the machine that can still decrypt them.
    QCOMPARE(readAll(path + QStringLiteral(".unreadable")), original);
    QVERIFY(readAll(path) != original);
}

void tst_SyncStore::unparsableIdentityIsSetAside()
{
    QTemporaryDir dir;
    const QString path = QDir(dir.path()).filePath(kIdentity);
    writeAll(path, QByteArrayLiteral("not cbor at all"));
    SyncStore store(dir.path());
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Recreated);
    QCOMPARE(readAll(path + QStringLiteral(".unreadable")), QByteArrayLiteral("not cbor at all"));
}

void tst_SyncStore::unreadableIdentityIsLeftAlone()
{
#ifdef Q_OS_WIN
    QSKIP("File permission bits do not block reading on Windows");
#else
    QTemporaryDir dir;
    {
        SyncStore store(dir.path());
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    }
    const QString path = QDir(dir.path()).filePath(kIdentity);
    QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner));
    QFile probe(path);
    if (probe.open(QIODevice::ReadOnly)) {
        QSKIP("Running with privileges that ignore file permissions");
    }
    SyncStore store(dir.path());
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Failed);
    QVERIFY(!QFile::exists(path + QStringLiteral(".unreadable")));
    QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    SyncStore later(dir.path());
    QCOMPARE(later.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
#endif
}

void tst_SyncStore::groupReadStatus()
{
    QTemporaryDir dir;
    SyncStore store(dir.path());
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    StoreRead status = StoreRead::Ok;
    QVERIFY(!store.loadGroup(&status));
    QCOMPARE(status, StoreRead::Missing);

    DeviceRecord self;
    self.deviceId = store.deviceId();
    self.publicKey = store.keyPair().publicKey;
    self.name = QStringLiteral("Desk");
    QVERIFY(store.saveGroup(DeviceGroup::create(self)));
    QVERIFY(store.loadGroup(&status));
    QCOMPARE(status, StoreRead::Ok);

    writeAll(QDir(dir.path()).filePath(kGroup), QByteArrayLiteral("\xff\xff"));
    QVERIFY(!store.loadGroup(&status));
    QCOMPARE(status, StoreRead::Corrupt);
    QVERIFY(store.setAsideGroup());
    QVERIFY(QFile::exists(QDir(dir.path()).filePath(kGroup + QStringLiteral(".unreadable"))));
}

void tst_SyncStore::filesArePrivate()
{
#ifdef Q_OS_WIN
    QSKIP("Windows protects the files with DPAPI, not permission bits");
#else
    QTemporaryDir parent;
    const QString directory = QDir(parent.path()).filePath(QStringLiteral("device-sync"));
    SyncStore store(directory);
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    const auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    QCOMPARE(QFile::permissions(directory) & others, QFileDevice::Permissions());
    QCOMPARE(QFile::permissions(QDir(directory).filePath(kIdentity)) & others, QFileDevice::Permissions());
#endif
}

void tst_SyncStore::serviceRefusesToStartOverUnreadableGroup()
{
#ifdef Q_OS_WIN
    QSKIP("File permission bits do not block reading on Windows");
#else
    QTemporaryDir dir;
    {
        SyncService service(serviceConfig(dir.path()));
        QVERIFY(service.start(QStringLiteral("Desk")));
    }
    const QString path = QDir(dir.path()).filePath(kGroup);
    const QByteArray original = readAll(path);
    QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner));
    QFile probe(path);
    if (probe.open(QIODevice::ReadOnly)) {
        QSKIP("Running with privileges that ignore file permissions");
    }
    SyncService service(serviceConfig(dir.path()));
    QVERIFY(!service.start(QStringLiteral("Desk")));
    QCOMPARE(service.lastStartError(), StartError::Storage);
    QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    QCOMPARE(readAll(path), original);  // the saved pairing was not replaced
#endif
}

void tst_SyncStore::serviceReportsResetForUndecryptableStore()
{
    QTemporaryDir dir;
    {
        SyncService service(serviceConfig(dir.path()));
        QVERIFY(service.start(QStringLiteral("Desk")));
    }
    SyncServiceConfig config = serviceConfig(dir.path());
    config.codec = failingUnprotect();
    SyncService service(config);
    QSignalSpy reset(&service, &SyncService::storageReset);
    QVERIFY(service.start(QStringLiteral("Desk")));
    QCOMPARE(reset.size(), 1);
    QVERIFY(QFile::exists(QDir(dir.path()).filePath(kIdentity + QStringLiteral(".unreadable"))));
    QVERIFY(QFile::exists(QDir(dir.path()).filePath(kGroup + QStringLiteral(".unreadable"))));
}

void tst_SyncStore::fileSafeNames()
{
    QCOMPARE(fileSafeName(QStringLiteral("Work Laptop")), QStringLiteral("Work Laptop"));
    QCOMPARE(fileSafeName(QStringLiteral("../../etc/passwd")), QStringLiteral("______etc_passwd"));
    QCOMPARE(fileSafeName(QStringLiteral("a:b*c?\"<>|\\")), QStringLiteral("a_b_c______"));
    QCOMPARE(fileSafeName(QString()), QStringLiteral("device"));
    QCOMPARE(fileSafeName(QStringLiteral("   ")), QStringLiteral("device"));
    QCOMPARE(fileSafeName(QString(100, QLatin1Char('x'))).size(), kMaxFileSafeNameLength);
}

void tst_SyncStore::uniqueFilePathNeverReusesAName()
{
    QTemporaryDir dir;
    const QString base = QStringLiteral("SnapTray Desk");
    QCOMPARE(uniqueFilePath(dir.path(), base, QStringLiteral("png")),
             QDir(dir.path()).filePath(base + QStringLiteral(".png")));
    writeAll(QDir(dir.path()).filePath(base + QStringLiteral(".png")), "x");
    for (int n = 2; n <= kMaxNumberedFileNames; ++n) {
        writeAll(QDir(dir.path()).filePath(QStringLiteral("%1 (%2).png").arg(base).arg(n)), "x");
    }
    const QString path = uniqueFilePath(dir.path(), base, QStringLiteral("png"));
    QVERIFY(!path.isEmpty());
    QVERIFY(!QFile::exists(path));
    QVERIFY(path.startsWith(QDir(dir.path()).filePath(base)));
}

QTEST_GUILESS_MAIN(tst_SyncStore)
#include "tst_SyncStore.moc"
