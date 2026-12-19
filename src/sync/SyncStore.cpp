#include "sync/SyncStore.h"

#include <QCborArray>
#include <QCborMap>
#include <QCborValue>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

#include <memory>

namespace SnapTray::Sync {

namespace {
const QString kIdentityFile = QStringLiteral("identity.bin");
const QString kGroupFile = QStringLiteral("group.bin");
const QString kAddressesFile = QStringLiteral("addresses.cbor");

// Vaulted files: magic, then nonce || ciphertext || tag (Crypto::sealPacket).
const QByteArray kVaultMagic = QByteArrayLiteral("STV1");
const QByteArray kVaultAd = QByteArrayLiteral("SnapTray device sync file v1");

std::optional<QCborMap> parseMap(const QByteArray& bytes)
{
    QCborParserError error;
    const QCborValue value = QCborValue::fromCbor(bytes, &error);
    if (error.error != QCborError::NoError || !value.isMap()) {
        return std::nullopt;
    }
    return value.toMap();
}
} // namespace

SecretCodec SecretCodec::plain()
{
    return {[](const QByteArray& data) { return data; },
            [](const QByteArray& data) { return Unprotected{data, false, false}; }};
}

SecretCodec SecretCodec::ownerOnly()
{
    auto codec = plain();
    codec.unprotect = [](const QByteArray& data) -> Unprotected {
        if (data.startsWith(kVaultMagic)) {
            // Only an explicit import can request the old key. In particular,
            // starting at login must never prompt or reset the identity.
            return {std::nullopt, true, false};
        }
        return {data, false, false};
    };
    return codec;
}

SecretCodec SecretCodec::vaulted(KeyVault vault)
{
    // The file key is read from the vault once and then kept in memory, like
    // the device key it protects: each save or load would otherwise ask the
    // keychain again on the UI thread (and may show a prompt), and a vault
    // that locks while SnapTray runs would push later saves to plain files.
    struct Shared {
        KeyVault vault;
        std::optional<Key32> key;
        bool damaged = false;  // a key is stored but unusable: never fall back to plain files
        ~Shared()
        {
            if (key) {
                Crypto::wipe(*key);
            }
        }
    };
    auto shared = std::make_shared<Shared>();
    shared->vault = std::move(vault);

    // Ok: *key holds a usable key. A stored key of the wrong size counts as
    // Unavailable, not NotFound: the files it protects must be kept.
    const auto loadKey = [](Shared& state) -> KeyVault::Status {
        if (state.key) {
            return KeyVault::Status::Ok;
        }
        QByteArray bytes;
        KeyVault::Status status = state.vault.load(&bytes);
        if (status == KeyVault::Status::Ok) {
            if (bytes.size() == kKeySize) {
                state.key = Crypto::toKey(bytes);
            } else {
                qCritical() << "DeviceSync: the key in the system keychain is damaged";
                state.damaged = true;
                status = KeyVault::Status::Unavailable;
            }
        }
        Crypto::wipe(bytes);
        return status;
    };

    SecretCodec codec;
    codec.protect = [shared, loadKey](const QByteArray& data) -> QByteArray {
        KeyVault::Status status = loadKey(*shared);
        if (status == KeyVault::Status::NotFound && shared->vault.store) {
            QByteArray fresh = Crypto::randomBytes(kKeySize);
            status = shared->vault.store(fresh);
            Crypto::wipe(fresh);
            if (status == KeyVault::Status::Ok) {
                // Read it back: if another instance stored one first, the
                // vault kept that one (store() never replaces a key).
                status = loadKey(*shared);
            }
        }
        if (status == KeyVault::Status::NotFound
            || (status == KeyVault::Status::Unavailable && !shared->key && !shared->damaged)) {
            // No keychain to use (e.g. no keyring running on Linux):
            // documented fallback to owner-only file permissions.
            qWarning() << "DeviceSync: the system keychain is unavailable; saving with file permissions only";
            return data;
        }
        if (status != KeyVault::Status::Ok) {
            return {};  // refuse to downgrade
        }
        return kVaultMagic + Crypto::sealPacket(*shared->key, kVaultAd, data);
    };
    codec.unprotect = [shared, loadKey](const QByteArray& data) -> Unprotected {
        if (!data.startsWith(kVaultMagic)) {
            return {data, false, true};  // written without a key; encrypted on the next save
        }
        const KeyVault::Status status = loadKey(*shared);
        if (status == KeyVault::Status::Unavailable) {
            return {std::nullopt, true, false};
        }
        if (status != KeyVault::Status::Ok) {
            // The vault is reachable and holds no such key (another machine,
            // or deleted). A vault must report a locked key as Unavailable.
            return {std::nullopt, false, false};
        }
        return {Crypto::openPacket(*shared->key, kVaultAd, QByteArrayView(data).sliced(kVaultMagic.size())), false,
                false};
    };
    codec.keyDamaged = [shared] { return shared->damaged; };
    return codec;
}

SyncStore::SyncStore(QString directory, SecretCodec codec)
    : m_directory(std::move(directory))
    , m_codec(std::move(codec))
{
}

QString SyncStore::defaultDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("device-sync"));
}

bool SyncStore::ensureDirectory() const
{
#ifdef Q_OS_MACOS
    if (QFileInfo(m_directory).isSymLink()) {
        return false;
    }
#endif
    if (!QDir().mkpath(m_directory)) {
        qCritical() << "DeviceSync: cannot create" << m_directory;
        return false;
    }
#ifndef Q_OS_WIN
    // Only the owner may list or open the folder. Outside Windows this is all
    // that protects files saved without a vault key (no keyring, or built
    // without libsecret) and addresses.cbor, which is never encrypted.
    // (Windows ignores these bits; DPAPI protects the secrets there.)
    const auto ownerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    if (!QFile::setPermissions(m_directory, ownerOnly)) {
        qWarning() << "DeviceSync: cannot make" << m_directory << "private to this user";
#ifdef Q_OS_MACOS
        return false;
#endif
    }
#endif
    return true;
}

bool SyncStore::writeFile(const QString& name, const QByteArray& data, bool secret) const
{
    if (!ensureDirectory()) {
        return false;
    }
    QByteArray payload = secret ? m_codec.protect(data) : data;
    if (payload.isEmpty() && !data.isEmpty()) {
        qCritical() << "DeviceSync: cannot protect" << name;
        return false;
    }
    QSaveFile file(QDir(m_directory).filePath(name));
    if (!file.open(QIODevice::WriteOnly)) {
        qCritical() << "DeviceSync: cannot write" << file.fileName() << file.errorString();
        Crypto::wipe(payload);
        return false;
    }
#ifndef Q_OS_WIN
    // Restrict the temporary file before any secret is written to it, so the
    // file is never readable by others, not even right after it is created.
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        qCritical() << "DeviceSync: cannot make" << file.fileName() << "private to this user";
        file.cancelWriting();
        Crypto::wipe(payload);
        return false;
    }
#endif
    const qint64 written = file.write(payload);
    const qint64 expected = payload.size();
    Crypto::wipe(payload);
    if (written != expected) {
        qCritical() << "DeviceSync: cannot write" << file.fileName() << file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qCritical() << "DeviceSync: cannot commit" << file.fileName() << file.errorString();
        return false;
    }
    return true;
}

std::optional<QByteArray> SyncStore::readFile(const QString& name, bool secret, StoreRead* status) const
{
    auto setStatus = [status](StoreRead value) {
        if (status) {
            *status = value;
        }
    };
    m_keyUnavailable = false;
    m_lastReadUnprotected = false;
    QFile file(QDir(m_directory).filePath(name));
#ifdef Q_OS_MACOS
    const QFileInfo info(file);
    if (QFileInfo(m_directory).isSymLink() || info.isSymLink() || (info.exists() && !info.isFile())) {
        setStatus(StoreRead::Unreadable);
        return std::nullopt;
    }
#endif
    if (!file.exists()) {
        setStatus(StoreRead::Missing);
        return std::nullopt;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        qCritical() << "DeviceSync: cannot open" << file.fileName() << file.errorString();
        setStatus(StoreRead::Unreadable);
        return std::nullopt;
    }
#ifdef Q_OS_MACOS
    // Reapply permissions after a backup restore or a manual file copy.
    const auto privateFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    const auto mode = privateFile | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::WriteGroup
        | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    if (!ensureDirectory() || ((file.permissions() & mode) != privateFile && !file.setPermissions(privateFile))) {
        setStatus(StoreRead::Unreadable);
        return std::nullopt;
    }
#endif
    QByteArray data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        qCritical() << "DeviceSync: cannot read" << file.fileName() << file.errorString();
        Crypto::wipe(data);
        setStatus(StoreRead::Unreadable);
        return std::nullopt;
    }
    if (!secret) {
        setStatus(StoreRead::Ok);
        return data;
    }
    Unprotected plain = m_codec.unprotect(data);
    Crypto::wipe(data);
    if (plain.keyUnavailable) {
        // Maybe temporary (a locked keychain): keep the file and try later.
        qCritical() << "DeviceSync: the key for" << file.fileName() << "is unavailable";
        m_keyUnavailable = true;
        setStatus(StoreRead::Unreadable);
        return std::nullopt;
    }
    if (!plain.data) {
        qCritical() << "DeviceSync: cannot decrypt" << file.fileName();
        setStatus(StoreRead::Corrupt);
        return std::nullopt;
    }
    m_lastReadUnprotected = plain.storedUnprotected;
    setStatus(StoreRead::Ok);
    return std::move(plain.data);
}

bool SyncStore::migrateToOwnerOnly(const QString& directory, KeyVault legacyVault)
{
    if (!legacyVault.load) {
        return false;
    }
    SyncStore source(directory, SecretCodec::vaulted(std::move(legacyVault)));
    SyncStore destination(directory, SecretCodec::ownerOnly());
    // Read and authenticate both files before replacing either. A cancelled
    // prompt or missing key must leave the original pairing intact. Each
    // replacement is atomic and a mixed pair after interruption can be retried.
    auto identity = source.readFile(kIdentityFile, true, nullptr);
    if (!identity) {
        return false;
    }
    StoreRead groupStatus;
    auto group = source.readFile(kGroupFile, true, &groupStatus);
    const bool ready = group || groupStatus == StoreRead::Missing;
    const bool saved = ready && destination.writeFile(kIdentityFile, *identity, true)
        && (!group || destination.writeFile(kGroupFile, *group, true));
    Crypto::wipe(*identity);
    if (group) {
        Crypto::wipe(*group);
    }
    return saved;
}

bool SyncStore::setAside(const QString& name) const
{
    // Never replace an earlier copy: it may be the one that can still be
    // read somewhere else (a profile moved between machines and back).
    const QDir dir(m_directory);
    QString target = dir.filePath(name + QStringLiteral(".unreadable"));
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    for (int n = 1; QFile::exists(target); ++n) {
        target = dir.filePath(QStringLiteral("%1.unreadable-%2%3")
                                  .arg(name, stamp, n == 1 ? QString() : QStringLiteral("-%1").arg(n)));
    }
    if (!QFile::rename(dir.filePath(name), target)) {
        qCritical() << "DeviceSync: cannot set aside" << dir.filePath(name);
        return false;
    }
    qCritical() << "DeviceSync: kept the unreadable file as" << target;
    return true;
}

bool SyncStore::setAsideGroup() const
{
    return setAside(kGroupFile);
}

SyncStore::IdentityLoad SyncStore::loadOrCreateIdentity()
{
    StoreRead status = StoreRead::Missing;
    if (auto bytes = readFile(kIdentityFile, true, &status)) {
        auto map = parseMap(*bytes);
        Crypto::wipe(*bytes);
        if (map) {
            const QByteArray deviceId = map->value(0).toByteArray();
            QByteArray secret = map->value(1).toByteArray();
            if (deviceId.size() == kDeviceIdSize && secret.size() == kKeySize) {
                m_deviceId = deviceId;
                m_keyPair = KeyPair::fromSecret(Crypto::toKey(secret));
                Crypto::wipe(secret);
                if (m_lastReadUnprotected) {
                    // Saved while no vault key could be had. Nothing else
                    // rewrites this file, so try again now; if the vault is
                    // still out of reach this writes the same plain file.
                    saveIdentity(m_deviceId, m_keyPair);
                }
                return IdentityLoad::Loaded;
            }
            Crypto::wipe(secret);
        }
        qCritical() << "DeviceSync: the identity file cannot be parsed";
        status = StoreRead::Corrupt;
    }
    switch (status) {
    case StoreRead::Missing:
        return renewIdentity() ? IdentityLoad::Created : IdentityLoad::Failed;
    case StoreRead::Corrupt:
        // Never overwrite it: keep the bytes in case the profile comes back
        // to the machine that can decrypt them.
        if (!setAside(kIdentityFile)) {
            return IdentityLoad::Failed;
        }
        return renewIdentity() ? IdentityLoad::Recreated : IdentityLoad::Failed;
    case StoreRead::Unreadable:
    case StoreRead::Ok:
        break;
    }
    return IdentityLoad::Failed;
}

bool SyncStore::renewIdentity()
{
    // Save first: the identity in use must always be the one on disk.
    const QByteArray deviceId = Crypto::randomBytes(kDeviceIdSize);
    const KeyPair keyPair = KeyPair::generate();
    if (!saveIdentity(deviceId, keyPair)) {
        return false;
    }
    m_deviceId = deviceId;
    m_keyPair = keyPair;
    return true;
}

bool SyncStore::saveIdentity(const QByteArray& deviceId, const KeyPair& keyPair) const
{
    QCborMap map;
    map[0] = deviceId;
    map[1] = Crypto::fromKey(keyPair.secretKey);
    QByteArray encoded = map.toCborValue().toCbor();
    const bool saved = writeFile(kIdentityFile, encoded, true);
    Crypto::wipe(encoded);
    return saved;
}

std::optional<DeviceGroup> SyncStore::loadGroup(StoreRead* status) const
{
    StoreRead read = StoreRead::Missing;
    auto bytes = readFile(kGroupFile, true, &read);
    std::optional<DeviceGroup> group;
    if (bytes) {
        const auto map = parseMap(*bytes);
        Crypto::wipe(*bytes);
        group = map ? DeviceGroup::fromCbor(*map) : std::nullopt;
        if (!group) {
            qCritical() << "DeviceSync: the group file cannot be parsed";
            read = StoreRead::Corrupt;
        }
    }
    if (status) {
        *status = read;
    }
    return group;
}

bool SyncStore::saveGroup(const DeviceGroup& group) const
{
    QByteArray encoded = group.toCbor().toCborValue().toCbor();
    const bool saved = writeFile(kGroupFile, encoded, true);
    Crypto::wipe(encoded);
    return saved;
}

QHash<QByteArray, LastAddress> SyncStore::loadAddresses() const
{
    QHash<QByteArray, LastAddress> addresses;
    const auto bytes = readFile(kAddressesFile, false, nullptr);
    if (!bytes) {
        return addresses;
    }
    QCborParserError error;
    const QCborArray array = QCborValue::fromCbor(*bytes, &error).toArray();
    for (const QCborValue& value : array) {
        const QCborMap map = value.toMap();
        const QByteArray deviceId = map.value(0).toByteArray();
        const QHostAddress address(map.value(1).toString());
        const qint64 port = map.value(2).toInteger();
        if (deviceId.size() == kDeviceIdSize && !address.isNull() && port > 0 && port <= 65535) {
            addresses.insert(deviceId, {address, quint16(port)});
        }
    }
    return addresses;
}

bool SyncStore::saveAddresses(const QHash<QByteArray, LastAddress>& addresses) const
{
    QCborArray array;
    for (auto it = addresses.cbegin(); it != addresses.cend(); ++it) {
        QCborMap map;
        map[0] = it.key();
        map[1] = it->address.toString();
        map[2] = it->port;
        array.append(map);
    }
    return writeFile(kAddressesFile, QCborValue(array).toCbor(), false);
}

void SyncStore::clear()
{
    QDir dir(m_directory);
    for (const QString& name : {kIdentityFile, kGroupFile, kAddressesFile}) {
        dir.remove(name);
    }
    m_deviceId.clear();
    m_keyPair.wipe();
}

} // namespace SnapTray::Sync
