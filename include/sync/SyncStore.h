#pragma once

#include "sync/DeviceGroup.h"
#include "sync/SyncCrypto.h"

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QString>

#include <functional>
#include <optional>

namespace SnapTray::Sync {

// Wraps secrets at rest (Windows: DPAPI). The default codec stores bytes as
// they are and relies on owner-only file permissions, like ~/.ssh keys.
struct SecretCodec {
    std::function<QByteArray(const QByteArray&)> protect;
    std::function<std::optional<QByteArray>(const QByteArray&)> unprotect;

    static SecretCodec plain();
};

struct LastAddress {
    QHostAddress address;
    quint16 port = 0;
};

// Persists this device's identity, its group and where members were last
// seen. Files live in one directory and are written atomically.
class SyncStore
{
public:
    SyncStore(QString directory, SecretCodec codec = SecretCodec::plain());

    static QString defaultDirectory();
    QString directory() const { return m_directory; }

    // Loads the identity, creating and saving a new one on first use.
    bool loadOrCreateIdentity();
    // Replace the identity with a new device id and key (after leaving a
    // group, so the old identity's tombstone never has to be undone).
    bool renewIdentity();
    const QByteArray& deviceId() const { return m_deviceId; }
    const KeyPair& keyPair() const { return m_keyPair; }

    std::optional<DeviceGroup> loadGroup() const;
    bool saveGroup(const DeviceGroup& group) const;

    QHash<QByteArray, LastAddress> loadAddresses() const;
    bool saveAddresses(const QHash<QByteArray, LastAddress>& addresses) const;

    // Forget everything (used by tests and when resetting the feature).
    void clear();

private:
    bool writeFile(const QString& name, const QByteArray& data, bool secret) const;
    std::optional<QByteArray> readFile(const QString& name, bool secret) const;

    QString m_directory;
    SecretCodec m_codec;
    QByteArray m_deviceId;
    KeyPair m_keyPair;
};

} // namespace SnapTray::Sync
