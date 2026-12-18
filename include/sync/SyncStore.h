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

// A per-user secret kept by the operating system (the macOS Keychain, or the
// Secret Service on Linux). Unavailable means it could not be reached right
// now (locked, no keyring running, access refused); NotFound means it does
// not exist.
struct KeyVault {
    enum class Status { Ok, NotFound, Unavailable };
    std::function<Status(QByteArray* key)> load;
    std::function<Status(const QByteArray& key)> store;
};

struct Unprotected {
    std::optional<QByteArray> data;
    // The bytes may be fine, but the key to read them could not be reached.
    bool keyUnavailable = false;
};

// Wraps secrets at rest. Files are always kept in an owner-only folder.
struct SecretCodec {
    std::function<QByteArray(const QByteArray&)> protect;  // empty on failure
    std::function<Unprotected(const QByteArray&)> unprotect;
    // True when the vault holds a key that cannot be used (wrong size, not
    // valid encoding). Unlocking does not help; the item must be removed.
    std::function<bool()> keyDamaged;

    // Bytes as they are, protected only by file permissions.
    static SecretCodec plain();
    // Encrypted with a random file key held in the vault (created on first
    // save). Files written without a key (older or fallback files) are still
    // read, and are encrypted on their next save. While the vault cannot be
    // reached, saves fall back to the plain form rather than fail.
    static SecretCodec vaulted(KeyVault vault);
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
        Failed,     // nothing changed on disk; see the log and keyUnavailable()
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

    // True if the last read failed because the key vault could not be reached.
    bool keyUnavailable() const { return m_keyUnavailable; }
    // The vault holds a key, but it is damaged (see SecretCodec::keyDamaged).
    bool keyDamaged() const { return m_codec.keyDamaged && m_codec.keyDamaged(); }

private:
    bool writeFile(const QString& name, const QByteArray& data, bool secret) const;
    std::optional<QByteArray> readFile(const QString& name, bool secret, StoreRead* status) const;
    bool setAside(const QString& name) const;
    bool ensureDirectory() const;

    QString m_directory;
    SecretCodec m_codec;
    QByteArray m_deviceId;
    KeyPair m_keyPair;
    mutable bool m_keyUnavailable = false;
};

} // namespace SnapTray::Sync
