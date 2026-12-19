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
// not exist. load() must return NotFound only when sure: files protected by a
// key that is NotFound are set aside as unreadable. store() must not replace
// a key that already exists.
struct KeyVault {
    enum class Status { Ok, NotFound, Unavailable };
    std::function<Status(QByteArray* key)> load;
    std::function<Status(const QByteArray& key)> store;
};

struct Unprotected {
    std::optional<QByteArray> data;
    // The bytes may be fine, but the key to read them could not be reached.
    bool keyUnavailable = false;
    // The file held the bytes as they are, though this codec would rather
    // encrypt them: it was saved while no key could be had.
    bool storedUnprotected = false;
};

// Wraps secrets at rest. Outside Windows the folder they are kept in is made
// owner-only as well.
struct SecretCodec {
    std::function<QByteArray(const QByteArray&)> protect;  // empty on failure
    std::function<Unprotected(const QByteArray&)> unprotect;
    // True when the vault holds a key that cannot be used (wrong size, not
    // valid encoding). Unlocking does not help; the item must be removed.
    std::function<bool()> keyDamaged;

    // Bytes as they are, protected only by file permissions.
    static SecretCodec plain();
    // Owner-only files, with a guard against treating legacy encrypted data as corrupt.
    static SecretCodec ownerOnly();
    // Encrypted with a random file key held in the vault (created on first
    // save). Files written without a key (older or fallback files) are still
    // read, and are encrypted on their next save. While no key can be had
    // (vault unreachable or absent) saves use the plain form rather than
    // fail. Once a key has been loaded it is kept for the life of the process,
    // so saves stay encrypted if the vault locks later; and a damaged stored
    // key makes saves fail rather than fall back.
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
        Failed,     // no usable identity: the old file is untouched or was set aside; see the log and keyUnavailable()
    };

    SyncStore(QString directory, SecretCodec codec = SecretCodec::plain());

    static QString defaultDirectory();
    // Explicit, one-time conversion. Never creates or replaces a vault key.
    static bool migrateToOwnerOnly(const QString& directory, KeyVault legacyVault);
    QString directory() const { return m_directory; }

    // Loads the identity, creating and saving a new one on first use. A file
    // that exists but cannot be read is left alone (Failed); one that cannot
    // be decrypted or parsed is renamed with a ".unreadable" suffix first.
    IdentityLoad loadOrCreateIdentity();
    // Replace the identity with a new device id and key (after leaving a
    // group, so the old identity's tombstone never has to be undone). On
    // failure the current identity stays in use.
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

    // Forget everything (tests only).
    void clear();

    // True if the last read failed because the key vault could not be reached.
    bool keyUnavailable() const { return m_keyUnavailable; }
    // The vault holds a key, but it is damaged (see SecretCodec::keyDamaged).
    bool keyDamaged() const { return m_codec.keyDamaged && m_codec.keyDamaged(); }

private:
    bool writeFile(const QString& name, const QByteArray& data, bool secret) const;
    std::optional<QByteArray> readFile(const QString& name, bool secret, StoreRead* status) const;
    bool setAside(const QString& name) const;
    bool saveIdentity(const QByteArray& deviceId, const KeyPair& keyPair) const;
    bool ensureDirectory() const;

    QString m_directory;
    SecretCodec m_codec;
    QByteArray m_deviceId;
    KeyPair m_keyPair;
    mutable bool m_keyUnavailable = false;
    mutable bool m_lastReadUnprotected = false;
};

} // namespace SnapTray::Sync
