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

// Wraps secrets at rest (Windows: DPAPI). The default codec, used on macOS and
// Linux, stores bytes as they are and relies on owner-only permissions for the
// folder and its files, like ~/.ssh keys.
struct SecretCodec {
    std::function<QByteArray(const QByteArray&)> protect;
    std::function<std::optional<QByteArray>(const QByteArray&)> unprotect;

    static SecretCodec plain();
};

struct LastAddress {
    QHostAddress address;
    quint16 port = 0;
};

// How a stored file read went. Only Missing means "never saved": the others
// keep the file, so a temporary error or a profile moved to another machine
// never silently replaces a saved identity or pairing.
enum class StoreRead {
    Ok,
    Missing,     // no file: first use
    Unreadable,  // the file exists but cannot be opened or read (maybe temporary)
    Corrupt,     // the file was read but cannot be decrypted or parsed
};

// Persists this device's identity, its group and where members were last
// seen. Files live in one directory and are written atomically.
class SyncStore
{
public:
    enum class IdentityLoad {
        Loaded,
        Created,    // first use
        Recreated,  // the old file could not be decrypted or parsed; it was set aside
        Failed,     // nothing changed on disk; see the log
    };

    SyncStore(QString directory, SecretCodec codec = SecretCodec::plain());

    static QString defaultDirectory();
    QString directory() const { return m_directory; }

    // Loads the identity, creating and saving a new one on first use. A file
    // that exists but cannot be read is left alone (Failed); one that cannot
    // be decrypted or parsed is renamed with a ".unreadable" suffix first.
    IdentityLoad loadOrCreateIdentity();
    // Replace the identity with a new device id and key (after leaving a
    // group, so the old identity's tombstone never has to be undone).
    bool renewIdentity();
    const QByteArray& deviceId() const { return m_deviceId; }
    const KeyPair& keyPair() const { return m_keyPair; }

    std::optional<DeviceGroup> loadGroup(StoreRead* status = nullptr) const;
    // Rename an undecodable file to "<name>.unreadable" so a new one can be
    // written without losing the old bytes.
    bool setAsideGroup() const;
    bool saveGroup(const DeviceGroup& group) const;

    QHash<QByteArray, LastAddress> loadAddresses() const;
    bool saveAddresses(const QHash<QByteArray, LastAddress>& addresses) const;

    // Forget everything (used by tests and when resetting the feature).
    void clear();

private:
    bool writeFile(const QString& name, const QByteArray& data, bool secret) const;
    std::optional<QByteArray> readFile(const QString& name, bool secret, StoreRead* status) const;
    bool setAside(const QString& name) const;
    bool ensureDirectory() const;

    QString m_directory;
    SecretCodec m_codec;
    QByteArray m_deviceId;
    KeyPair m_keyPair;
};

} // namespace SnapTray::Sync
