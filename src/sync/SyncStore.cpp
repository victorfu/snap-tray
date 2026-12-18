#include "sync/SyncStore.h"

#include <QCborArray>
#include <QCborMap>
#include <QCborValue>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

namespace SnapTray::Sync {

namespace {
const QString kIdentityFile = QStringLiteral("identity.bin");
const QString kGroupFile = QStringLiteral("group.bin");
const QString kAddressesFile = QStringLiteral("addresses.cbor");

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
            [](const QByteArray& data) { return std::optional<QByteArray>(data); }};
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

bool SyncStore::writeFile(const QString& name, const QByteArray& data, bool secret) const
{
    if (!QDir().mkpath(m_directory)) {
        qWarning() << "DeviceSync: cannot create" << m_directory;
        return false;
    }
    QByteArray payload = secret ? m_codec.protect(data) : data;
    if (payload.isEmpty() && !data.isEmpty()) {
        qWarning() << "DeviceSync: cannot protect" << name;
        return false;
    }
    QSaveFile file(QDir(m_directory).filePath(name));
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "DeviceSync: cannot write" << file.fileName() << file.errorString();
        return false;
    }
    file.write(payload);
    Crypto::wipe(payload);
    if (!file.commit()) {
        qWarning() << "DeviceSync: cannot commit" << file.fileName() << file.errorString();
        return false;
    }
    QFile::setPermissions(file.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

std::optional<QByteArray> SyncStore::readFile(const QString& name, bool secret) const
{
    QFile file(QDir(m_directory).filePath(name));
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QByteArray data = file.readAll();
    if (!secret) {
        return data;
    }
    auto plain = m_codec.unprotect(data);
    Crypto::wipe(data);
    return plain;
}

bool SyncStore::loadOrCreateIdentity()
{
    if (auto bytes = readFile(kIdentityFile, true)) {
        auto map = parseMap(*bytes);
        Crypto::wipe(*bytes);
        if (map) {
            const QByteArray deviceId = map->value(0).toByteArray();
            QByteArray secret = map->value(1).toByteArray();
            if (deviceId.size() == kDeviceIdSize && secret.size() == kKeySize) {
                m_deviceId = deviceId;
                m_keyPair = KeyPair::fromSecret(Crypto::toKey(secret));
                Crypto::wipe(secret);
                return true;
            }
            Crypto::wipe(secret);
        }
        qWarning() << "DeviceSync: identity file is unreadable; creating a new identity";
    }
    return renewIdentity();
}

bool SyncStore::renewIdentity()
{
    m_keyPair.wipe();
    m_deviceId = Crypto::randomBytes(kDeviceIdSize);
    m_keyPair = KeyPair::generate();
    QCborMap map;
    map[0] = m_deviceId;
    map[1] = Crypto::fromKey(m_keyPair.secretKey);
    QByteArray encoded = map.toCborValue().toCbor();
    const bool saved = writeFile(kIdentityFile, encoded, true);
    Crypto::wipe(encoded);
    return saved;
}

std::optional<DeviceGroup> SyncStore::loadGroup() const
{
    auto bytes = readFile(kGroupFile, true);
    if (!bytes) {
        return std::nullopt;
    }
    auto map = parseMap(*bytes);
    Crypto::wipe(*bytes);
    if (!map) {
        return std::nullopt;
    }
    return DeviceGroup::fromCbor(*map);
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
    const auto bytes = readFile(kAddressesFile, false);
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
