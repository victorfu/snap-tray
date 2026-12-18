#pragma once

#include "sync/SyncCrypto.h"

#include <QByteArray>
#include <QCborMap>
#include <QHash>
#include <QList>
#include <QString>

#include <optional>

namespace SnapTray::Sync {

inline constexpr int kDeviceIdSize = 16;
inline constexpr int kGroupIdSize = 16;
inline constexpr int kMaxDeviceNameLength = 64;

struct DeviceRecord {
    QByteArray deviceId;        // kDeviceIdSize random bytes
    Key32 publicKey{};          // long-term X25519 identity
    QString name;
    qint64 version = 0;         // wall-clock ms, bumped past the highest known; orders updates to an active record
    bool removed = false;       // tombstone: once removed, a device id stays removed

    QCborMap toCbor() const;
    static std::optional<DeviceRecord> fromCbor(const QCborMap& map);
};

// "My devices": one group per installation. Every member holds the full
// roster and the shared discovery key; membership changes travel between
// members and are merged per device: a removal always wins and is final
// (unless its version is beyond the clock-skew bound), and between active
// records the higher version wins.
class DeviceGroup
{
public:
    static DeviceGroup create(const DeviceRecord& self);

    bool isValid() const { return m_groupId.size() == kGroupIdSize; }
    QByteArray groupId() const { return m_groupId; }

    const Key32& discoveryKey() const { return m_discoveryKey; }
    // Earlier discovery keys, newest first, still accepted when reading
    // beacons, so a member that missed several rotations can still be found
    // and brought up to date. At most kMaxPreviousDiscoveryKeys are kept.
    const QList<Key32>& previousDiscoveryKeys() const { return m_previousDiscoveryKeys; }
    static constexpr int kMaxPreviousDiscoveryKeys = 8;
    qint64 discoveryKeyVersion() const { return m_discoveryKeyVersion; }
    static constexpr qint64 kMaxDiscoveryKeyVersion = qint64(1) << 32;

    std::optional<DeviceRecord> device(const QByteArray& deviceId) const;
    bool isActiveMember(const QByteArray& deviceId) const;
    // Active members, optionally without the given device (usually ourselves).
    QList<DeviceRecord> activeMembers(const QByteArray& excludeDeviceId = {}) const;
    int activeMemberCount() const;

    // Add or update a member (e.g. after pairing or a rename). False, and
    // nothing changes, if that would bring back a removed device, change a
    // device's key, or put a key under a second device id.
    bool upsert(DeviceRecord record);
    // Tombstones: devices that were removed and can never return.
    QList<DeviceRecord> removedMembers() const;
    // Tombstone a member and rotate the discovery key so it stops seeing us.
    // The removed device must never receive the rotated key: send it
    // removalNotice() instead of the group itself.
    bool remove(const QByteArray& deviceId);

    // The roster with the discovery key from before the latest rotation, for
    // telling a just-removed device that it was removed.
    DeviceGroup removalNotice() const;
    // For a device that was removed while it was away and may have missed
    // any number of rotations since: only its own tombstone, and no key.
    DeviceGroup tombstoneNotice(const QByteArray& deviceId) const;

    // True if another device id (active or removed) already has this key.
    bool keyBelongsToOtherDevice(const Key32& key, const QByteArray& deviceId) const;

    // Merge a roster received from another member. Returns true when anything
    // changed. Rosters of different groups are never merged, a device id never
    // changes its key, and a key never appears under a second device id.
    bool merge(const DeviceGroup& other);

    QCborMap toCbor() const;
    static std::optional<DeviceGroup> fromCbor(const QCborMap& map);

    // Exposed for tests that need deterministic versions.
    void setClockForTesting(qint64 (*clock)());

private:
    qint64 nextVersion() const;
    void rotateDiscoveryKey();

    QByteArray m_groupId;
    Key32 m_discoveryKey{};
    void rememberPreviousKey(const Key32& key);

    QList<Key32> m_previousDiscoveryKeys;
    qint64 m_discoveryKeyVersion = 0;
    QHash<QByteArray, DeviceRecord> m_devices;
    qint64 (*m_clock)() = nullptr;
};

QString sanitizeDeviceName(const QString& name);

} // namespace SnapTray::Sync
