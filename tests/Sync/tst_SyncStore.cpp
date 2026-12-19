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
    codec.unprotect = [](const QByteArray&) { return Unprotected{std::nullopt, false}; };
    return codec;
}

// An in-memory stand-in for the Keychain / Secret Service.
struct FakeVault {
    QByteArray key;
    bool available = true;
    int stores = 0;
    int loads = 0;

    KeyVault vault()
    {
        KeyVault v;
        v.load = [this](QByteArray* out) {
            ++loads;
            if (!available) {
                return KeyVault::Status::Unavailable;
            }
            if (key.isEmpty()) {
                return KeyVault::Status::NotFound;
            }
            *out = key;
            return KeyVault::Status::Ok;
        };
        v.store = [this](const QByteArray& value) {
            if (!available) {
                return KeyVault::Status::Unavailable;
            }
            key = value;
            ++stores;
            return KeyVault::Status::Ok;
        };
        return v;
    }
};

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
    void earlierSetAsideCopyIsKept();
    void groupReadStatus();
    void filesArePrivate();
    void ownerOnlyMigration();
    void ownerOnlyRestoresPermissions();
    void serviceRefusesToStartOverUnreadableGroup();
    void serviceReportsResetForUndecryptableStore();
    void vaultedFilesAreEncrypted();
    void vaultedReadsAndUpgradesPlainFiles();
    void lockedVaultLeavesFilesAlone();
    void lostVaultKeyStartsOver();
    void unavailableVaultFallsBackToPermissions();
    void vaultKeyIsReadOnce();
    void vaultLockedLaterStillEncrypts();
    void damagedVaultKeyKeepsFiles();
    void plainIdentityIsEncryptedOnceTheVaultReturns();
    void failedRenewalKeepsTheIdentityInUse();
    void groupWithoutItsIdentityIsSetAside();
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

void tst_SyncStore::earlierSetAsideCopyIsKept()
{
    // A profile restored on machine B and then back on A: each side sets the
    // other's identity aside. A's original must survive both moves.
    QTemporaryDir dir;
    {
        SyncStore store(dir.path());
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    }
    const QString path = QDir(dir.path()).filePath(kIdentity);
    const QByteArray original = readAll(path);
    {
        SyncStore machineB(dir.path(), failingUnprotect());
        QCOMPARE(machineB.loadOrCreateIdentity(), SyncStore::IdentityLoad::Recreated);
    }
    const QByteArray fromB = readAll(path);
    {
        SyncStore backOnA(dir.path(), failingUnprotect());
        QCOMPARE(backOnA.loadOrCreateIdentity(), SyncStore::IdentityLoad::Recreated);
    }
    QCOMPARE(readAll(path + QStringLiteral(".unreadable")), original);
    const QStringList copies = QDir(dir.path()).entryList({kIdentity + QStringLiteral(".unreadable-*")}, QDir::Files);
    QCOMPARE(copies.size(), 1);
    QCOMPARE(readAll(QDir(dir.path()).filePath(copies.first())), fromB);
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

void tst_SyncStore::ownerOnlyMigration()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString identityPath = QDir(dir.path()).filePath(kIdentity);
    const QString groupPath = QDir(dir.path()).filePath(kGroup);
    FakeVault vault;
    SyncStore old(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(old.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    DeviceRecord self;
    self.deviceId = old.deviceId();
    self.publicKey = old.keyPair().publicKey;
    self.name = QStringLiteral("Laptop");
    auto group = DeviceGroup::create(self);
    DeviceRecord peer;
    peer.deviceId = Crypto::randomBytes(kDeviceIdSize);
    peer.publicKey = KeyPair::generate().publicKey;
    peer.name = QStringLiteral("Desk");
    QVERIFY(group.upsert(peer));
    QVERIFY(old.saveGroup(group));
    const auto identityBytes = readAll(identityPath);
    const auto groupBytes = readAll(groupPath);
    const auto key = vault.key;
    vault.loads = 0;
    SyncStore current(dir.path(), SecretCodec::ownerOnly());
    QCOMPARE(current.loadOrCreateIdentity(), SyncStore::IdentityLoad::Failed);
    QVERIFY(current.keyUnavailable());
    QCOMPARE(vault.loads, 0);

    vault.available = false;
    QVERIFY(!SyncStore::migrateToOwnerOnly(dir.path(), vault.vault()));
    vault.available = true;
    vault.key.clear();
    QVERIFY(!SyncStore::migrateToOwnerOnly(dir.path(), vault.vault()));
    vault.key = key;
    writeAll(groupPath, groupBytes.left(10));
    QVERIFY(!SyncStore::migrateToOwnerOnly(dir.path(), vault.vault()));
    QCOMPARE(readAll(identityPath), identityBytes);
    QCOMPARE(readAll(groupPath), groupBytes.left(10));
    writeAll(groupPath, groupBytes);
    vault.loads = 0;
    QVERIFY(SyncStore::migrateToOwnerOnly(dir.path(), vault.vault()));
    QCOMPARE(vault.loads, 1);
    QCOMPARE(vault.stores, 1);  // the original key, no replacement
    QVERIFY(!readAll(identityPath).startsWith("STV1"));

    // Resume after only the identity was committed.
    writeAll(groupPath, groupBytes);
    StoreRead status;
    QVERIFY(!current.loadGroup(&status));
    QCOMPARE(status, StoreRead::Unreadable);
    QVERIFY(SyncStore::migrateToOwnerOnly(dir.path(), vault.vault()));
    vault.available = false;
    SyncStore reopened(dir.path(), SecretCodec::ownerOnly());
    QCOMPARE(reopened.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(reopened.deviceId(), self.deviceId);
    QCOMPARE(reopened.keyPair().publicKey, self.publicKey);
    const auto loaded = reopened.loadGroup();
    QVERIFY(loaded && loaded->isActiveMember(peer.deviceId));
    QCOMPARE(vault.loads, 2);
}

void tst_SyncStore::ownerOnlyRestoresPermissions()
{
#ifdef Q_OS_MACOS
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SyncStore store(dir.path(), SecretCodec::ownerOnly());
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    const auto path = QDir(dir.path()).filePath(kIdentity);
    QVERIFY(QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ReadOther));
    QVERIFY(QFile::setPermissions(dir.path(), QFile::permissions(dir.path()) | QFileDevice::ExeGroup));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QVERIFY(!(QFile::permissions(path) & QFileDevice::ReadOther));
    QVERIFY(!(QFile::permissions(dir.path()) & QFileDevice::ExeGroup));
    const auto link = QDir(dir.path()).filePath(QStringLiteral("linked"));
    QVERIFY(QFile::link(dir.path(), link));
    SyncStore linked(link, SecretCodec::ownerOnly());
    QCOMPARE(linked.loadOrCreateIdentity(), SyncStore::IdentityLoad::Failed);
#endif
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

void tst_SyncStore::vaultedFilesAreEncrypted()
{
    QTemporaryDir dir;
    FakeVault vault;
    QByteArray id;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
        id = store.deviceId();
    }
    QCOMPARE(vault.stores, 1);
    QCOMPARE(vault.key.size(), kKeySize);
    const QByteArray onDisk = readAll(QDir(dir.path()).filePath(kIdentity));
    QVERIFY(onDisk.startsWith("STV1"));
    QVERIFY(!onDisk.contains(id));  // the device id is inside the encrypted part

    SyncStore again(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(again.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(again.deviceId(), id);
    QCOMPARE(vault.stores, 1);  // the key is created once
}

void tst_SyncStore::vaultedReadsAndUpgradesPlainFiles()
{
    QTemporaryDir dir;
    QByteArray id;
    {
        SyncStore plain(dir.path());
        QCOMPARE(plain.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
        id = plain.deviceId();
    }
    FakeVault vault;
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(store.deviceId(), id);

    // The next save encrypts it.
    DeviceRecord self;
    self.deviceId = store.deviceId();
    self.publicKey = store.keyPair().publicKey;
    QVERIFY(store.saveGroup(DeviceGroup::create(self)));
    QVERIFY(readAll(QDir(dir.path()).filePath(kGroup)).startsWith("STV1"));
}

void tst_SyncStore::lockedVaultLeavesFilesAlone()
{
    QTemporaryDir dir;
    FakeVault vault;
    {
        SyncServiceConfig config = serviceConfig(dir.path());
        config.codec = SecretCodec::vaulted(vault.vault());
        SyncService service(config);
        QVERIFY(service.start(QStringLiteral("Desk")));
    }
    const QString identity = QDir(dir.path()).filePath(kIdentity);
    const QByteArray original = readAll(identity);

    vault.available = false;  // locked keychain, or no keyring running
    SyncServiceConfig config = serviceConfig(dir.path());
    config.codec = SecretCodec::vaulted(vault.vault());
    SyncService locked(config);
    QVERIFY(!locked.start(QStringLiteral("Desk")));
    QCOMPARE(locked.lastStartError(), StartError::KeyUnavailable);
    QCOMPARE(readAll(identity), original);
    QVERIFY(!QFile::exists(identity + QStringLiteral(".unreadable")));

    vault.available = true;  // unlocked: everything is still there
    SyncService unlocked(config);
    QVERIFY(unlocked.start(QStringLiteral("Desk")));
}

void tst_SyncStore::lostVaultKeyStartsOver()
{
    QTemporaryDir dir;
    FakeVault vault;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    }
    vault.key.clear();  // the files were copied to another machine, or the item was deleted
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Recreated);
    QVERIFY(QFile::exists(QDir(dir.path()).filePath(kIdentity + QStringLiteral(".unreadable"))));
}

void tst_SyncStore::unavailableVaultFallsBackToPermissions()
{
    QTemporaryDir dir;
    FakeVault vault;
    vault.available = false;
    QByteArray id;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
        id = store.deviceId();
    }
    QVERIFY(!readAll(QDir(dir.path()).filePath(kIdentity)).startsWith("STV1"));
    vault.available = true;
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(store.deviceId(), id);
}

void tst_SyncStore::vaultKeyIsReadOnce()
{
    QTemporaryDir dir;
    FakeVault vault;
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    const int afterCreate = vault.loads;
    DeviceRecord self;
    self.deviceId = store.deviceId();
    self.publicKey = store.keyPair().publicKey;
    for (int i = 0; i < 5; ++i) {
        QVERIFY(store.saveGroup(DeviceGroup::create(self)));
        QVERIFY(store.loadGroup().has_value());
    }
    QCOMPARE(vault.loads, afterCreate);  // no keychain round trip per save or load
}

void tst_SyncStore::vaultLockedLaterStillEncrypts()
{
    QTemporaryDir dir;
    FakeVault vault;
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    vault.available = false;  // the keychain locks while SnapTray runs
    DeviceRecord self;
    self.deviceId = store.deviceId();
    self.publicKey = store.keyPair().publicKey;
    QVERIFY(store.saveGroup(DeviceGroup::create(self)));
    QVERIFY(readAll(QDir(dir.path()).filePath(kGroup)).startsWith("STV1"));
}

void tst_SyncStore::damagedVaultKeyKeepsFiles()
{
    QTemporaryDir dir;
    FakeVault vault;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    }
    const QString identity = QDir(dir.path()).filePath(kIdentity);
    const QByteArray original = readAll(identity);
    vault.key = QByteArrayLiteral("not a key");
    SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Failed);
    QVERIFY(store.keyUnavailable());
    QVERIFY(store.keyDamaged());  // unlocking would not help: a different message
    QCOMPARE(readAll(identity), original);
    QVERIFY(!QFile::exists(identity + QStringLiteral(".unreadable")));

    // Nor does a save fall back to a plain file.
    QTemporaryDir other;
    SyncStore fresh(other.path(), SecretCodec::vaulted(vault.vault()));
    DeviceRecord self;
    self.deviceId = Crypto::randomBytes(kDeviceIdSize);
    self.publicKey = KeyPair::generate().publicKey;
    QVERIFY(!fresh.saveGroup(DeviceGroup::create(self)));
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

void tst_SyncStore::plainIdentityIsEncryptedOnceTheVaultReturns()
{
    // Nothing but a load ever touches the identity file again, so the load
    // itself has to move it out of the plain fallback form.
    QTemporaryDir dir;
    FakeVault vault;
    vault.available = false;
    QByteArray id;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
        id = store.deviceId();
    }
    const QString path = QDir(dir.path()).filePath(kIdentity);
    QVERIFY(!readAll(path).startsWith("STV1"));
    {
        // Still no vault: the file stays readable and plain.
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
        QVERIFY(!readAll(path).startsWith("STV1"));
    }
    vault.available = true;
    {
        SyncStore store(dir.path(), SecretCodec::vaulted(vault.vault()));
        QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
        QCOMPARE(store.deviceId(), id);
    }
    QVERIFY(readAll(path).startsWith("STV1"));
    SyncStore again(dir.path(), SecretCodec::vaulted(vault.vault()));
    QCOMPARE(again.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(again.deviceId(), id);
}

void tst_SyncStore::failedRenewalKeepsTheIdentityInUse()
{
    // The identity in memory must always be the one on disk: a new one that
    // cannot be saved is not used.
    QTemporaryDir dir;
    auto failing = std::make_shared<bool>(false);
    SecretCodec codec = SecretCodec::plain();
    codec.protect = [failing](const QByteArray& data) { return *failing ? QByteArray() : data; };
    SyncStore store(dir.path(), codec);
    QCOMPARE(store.loadOrCreateIdentity(), SyncStore::IdentityLoad::Created);
    const QByteArray id = store.deviceId();
    const Key32 publicKey = store.keyPair().publicKey;
    const QByteArray onDisk = readAll(QDir(dir.path()).filePath(kIdentity));

    *failing = true;
    QVERIFY(!store.renewIdentity());
    QCOMPARE(store.deviceId(), id);
    QCOMPARE(store.keyPair().publicKey, publicKey);
    QCOMPARE(readAll(QDir(dir.path()).filePath(kIdentity)), onDisk);

    *failing = false;
    QVERIFY(store.renewIdentity());
    QVERIFY(store.deviceId() != id);
    SyncStore again(dir.path());
    QCOMPARE(again.loadOrCreateIdentity(), SyncStore::IdentityLoad::Loaded);
    QCOMPARE(again.deviceId(), store.deviceId());
}

void tst_SyncStore::groupWithoutItsIdentityIsSetAside()
{
    // The identity file is gone (deleted, or left out of a restored backup)
    // but the group is intact: it must be kept, and the user told.
    QTemporaryDir dir;
    {
        SyncService service(serviceConfig(dir.path()));
        QVERIFY(service.start(QStringLiteral("Desk")));
    }
    const QDir folder(dir.path());
    const QByteArray group = readAll(folder.filePath(kGroup));
    QVERIFY(!group.isEmpty());
    QVERIFY(QFile::remove(folder.filePath(kIdentity)));

    SyncService service(serviceConfig(dir.path()));
    QSignalSpy reset(&service, &SyncService::storageReset);
    QVERIFY(service.start(QStringLiteral("Desk")));
    QCOMPARE(reset.size(), 1);
    QCOMPARE(readAll(folder.filePath(kGroup + QStringLiteral(".unreadable"))), group);
    QCOMPARE(service.devices().size(), 1);
}

QTEST_GUILESS_MAIN(tst_SyncStore)
#include "tst_SyncStore.moc"
