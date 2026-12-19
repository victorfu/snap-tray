#include "sync/DeviceGroup.h"

#include <QCborArray>
#include <QDateTime>

#include <algorithm>
#include <limits>

namespace SnapTray::Sync {

namespace {

// How far ahead of our clock a record's version may be (clocks drift).
constexpr qint64 kMaxVersionSkewMs = 24LL * 60 * 60 * 1000;
enum RecordField : int { kFieldId = 0, kFieldKey = 1, kFieldName = 2, kFieldVersion = 3, kFieldRemoved = 4 };
enum GroupField : int {
    kFieldGroupId = 0,
    kFieldDiscoveryKey = 1,
    kFieldDiscoveryKeyVersion = 2,
    kFieldPreviousDiscoveryKeys = 3,
    kFieldDevices = 4,
};

qint64 systemClock()
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool keyLess(const Key32& a, const Key32& b)
{
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
}
} // namespace

QString sanitizeDeviceName(const QString& name)
{
    QString cleaned;
    cleaned.reserve(name.size());
    for (const QChar c : name) {
        if (c.isPrint()) {
            cleaned.append(c);
        }
    }
    cleaned = cleaned.simplified();
    if (cleaned.size() > kMaxDeviceNameLength) {
        cleaned.truncate(kMaxDeviceNameLength);
    }
    return cleaned;
}

QCborMap DeviceRecord::toCbor() const
{
    QCborMap map;
    map[kFieldId] = deviceId;
    map[kFieldKey] = Crypto::fromKey(publicKey);
    map[kFieldName] = name;
    map[kFieldVersion] = version;
    map[kFieldRemoved] = removed;
    return map;
}

std::optional<DeviceRecord> DeviceRecord::fromCbor(const QCborMap& map)
{
    DeviceRecord record;
    record.deviceId = map.value(kFieldId).toByteArray();
    const QByteArray key = map.value(kFieldKey).toByteArray();
    if (record.deviceId.size() != kDeviceIdSize || key.size() != kKeySize) {
        return std::nullopt;
    }
    record.publicKey = Crypto::toKey(key);
    record.name = sanitizeDeviceName(map.value(kFieldName).toString());
    record.version = map.value(kFieldVersion).toInteger();
    record.removed = map.value(kFieldRemoved).toBool();
    if (record.version < 0) {
        return std::nullopt;
    }
    return record;
}

DeviceGroup DeviceGroup::create(const DeviceRecord& self)
{
    DeviceGroup group;
    group.m_groupId = Crypto::randomBytes(kGroupIdSize);
    group.m_discoveryKey = Crypto::randomKey();
    group.m_discoveryKeyVersion = 1;
    DeviceRecord record = self;
    record.removed = false;
    record.version = group.nextVersion();
    group.m_devices.insert(record.deviceId, record);
    return group;
}

void DeviceGroup::setClockForTesting(qint64 (*clock)())
{
    m_clock = clock;
}

qint64 DeviceGroup::nextVersion() const
{
    qint64 highest = 0;
    for (const DeviceRecord& record : m_devices) {
        highest = std::max(highest, record.version);
    }
    const qint64 now = m_clock ? m_clock() : systemClock();
    // merge() keeps versions near the clock, so this cannot overflow; stay
    // safe even if a stored file was edited by hand.
    return std::max(now, highest < std::numeric_limits<qint64>::max() ? highest + 1 : highest);
}

std::optional<DeviceRecord> DeviceGroup::device(const QByteArray& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    if (it == m_devices.constEnd()) {
        return std::nullopt;
    }
    return *it;
}

bool DeviceGroup::isActiveMember(const QByteArray& deviceId) const
{
    const auto it = m_devices.constFind(deviceId);
    return it != m_devices.constEnd() && !it->removed;
}

QList<DeviceRecord> DeviceGroup::activeMembers(const QByteArray& excludeDeviceId) const
{
    QList<DeviceRecord> members;
    for (const DeviceRecord& record : m_devices) {
        if (!record.removed && record.deviceId != excludeDeviceId) {
            members.append(record);
        }
    }
    std::sort(members.begin(), members.end(), [](const DeviceRecord& a, const DeviceRecord& b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return members;
}

int DeviceGroup::activeMemberCount() const
{
    return int(std::count_if(m_devices.cbegin(), m_devices.cend(),
                             [](const DeviceRecord& record) { return !record.removed; }));
}

bool DeviceGroup::upsert(DeviceRecord record)
{
    // The same rules as merge(): removal is final, a device id keeps its key,
    // and a key belongs to one device id.
    if (const auto it = m_devices.constFind(record.deviceId);
        it != m_devices.constEnd() && (it->removed || it->publicKey != record.publicKey)) {
        return false;
    }
    if (record.deviceId.size() != kDeviceIdSize || keyBelongsToOtherDevice(record.publicKey, record.deviceId)) {
        return false;
    }
    record.removed = false;
    record.name = sanitizeDeviceName(record.name);
    record.version = nextVersion();
    m_devices.insert(record.deviceId, record);
    return true;
}

QList<DeviceRecord> DeviceGroup::removedMembers() const
{
    QList<DeviceRecord> removed;
    for (const DeviceRecord& record : m_devices) {
        if (record.removed) {
            removed.append(record);
        }
    }
    return removed;
}

bool DeviceGroup::remove(const QByteArray& deviceId)
{
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end() || it->removed) {
        return false;
    }
    const qint64 version = nextVersion();
    it->removed = true;
    it->version = version;
    rotateDiscoveryKey();
    return true;
}

DeviceGroup DeviceGroup::removalNotice() const
{
    DeviceGroup notice = *this;
    if (!m_previousDiscoveryKeys.isEmpty()) {
        notice.m_discoveryKey = m_previousDiscoveryKeys.first();
        notice.m_discoveryKeyVersion = m_discoveryKeyVersion - 1;
    }
    notice.m_previousDiscoveryKeys.clear();
    return notice;
}

DeviceGroup DeviceGroup::tombstoneNotice(const QByteArray& deviceId) const
{
    DeviceGroup notice;
    notice.m_groupId = m_groupId;
    // Version 0 never replaces a key the receiver holds, and the key itself
    // is random: this roster teaches nothing but the removal.
    notice.m_discoveryKey = Crypto::randomKey();
    notice.m_discoveryKeyVersion = 0;
    const auto it = m_devices.constFind(deviceId);
    if (it != m_devices.constEnd() && it->removed) {
        notice.m_devices.insert(deviceId, *it);
    }
    return notice;
}

bool DeviceGroup::keyBelongsToOtherDevice(const Key32& key, const QByteArray& deviceId) const
{
    return std::any_of(m_devices.cbegin(), m_devices.cend(), [&](const DeviceRecord& record) {
        return record.publicKey == key && record.deviceId != deviceId;
    });
}

void DeviceGroup::rememberPreviousKey(const Key32& key)
{
    if (key == m_discoveryKey || m_previousDiscoveryKeys.contains(key)) {
        return;
    }
    m_previousDiscoveryKeys.prepend(key);
    while (m_previousDiscoveryKeys.size() > kMaxPreviousDiscoveryKeys) {
        m_previousDiscoveryKeys.removeLast();
    }
}

void DeviceGroup::rotateDiscoveryKey()
{
    // Keep old keys for reading beacons: a member that was away during one or
    // more rotations still announces itself with the key it last saw, and
    // once found it catches up through the roster. Beacons from removed
    // devices are ignored whatever key they use, and we only ever send with
    // the current key.
    const Key32 previous = m_discoveryKey;
    m_discoveryKey = Crypto::randomKey();
    ++m_discoveryKeyVersion;
    rememberPreviousKey(previous);
}

bool DeviceGroup::merge(const DeviceGroup& other)
{
    if (!isValid() || other.m_groupId != m_groupId) {
        return false;
    }
    bool changed = false;
    // nextVersion() - 1 is the later of our clock and our newest record.
    const qint64 latestAccepted = nextVersion() - 1 + kMaxVersionSkewMs;
    for (const DeviceRecord& incoming : other.m_devices) {
        // A version far in the future would pin nextVersion() there and beat
        // every later update to that record (removals aside); no honest clock
        // produces one.
        if (incoming.version > latestAccepted) {
            continue;
        }
        auto it = m_devices.find(incoming.deviceId);
        if (it == m_devices.end()) {
            // A removed (or current) device must not return under a new id.
            if (keyBelongsToOtherDevice(incoming.publicKey, incoming.deviceId)) {
                continue;
            }
            m_devices.insert(incoming.deviceId, incoming);
            changed = true;
            continue;
        }
        // A key never changes for a device id; a mismatch is a forged record.
        if (it->publicKey != incoming.publicKey) {
            continue;
        }
        // Removal is final: a removed device that still holds the group must
        // not bring itself back. Leaving gives a device a new identity, so
        // pairing it again never needs to undo a removal.
        if (it->removed) {
            continue;
        }
        // Two edits in the same millisecond: any fixed rule makes every member
        // settle on the same one.
        const bool winsTie = incoming.version == it->version && incoming.name > it->name;
        const bool newer = incoming.version > it->version || incoming.removed || winsTie;
        if (newer) {
            *it = incoming;
            changed = true;
        }
    }

    const bool takeKey = other.m_discoveryKeyVersion > m_discoveryKeyVersion
        || (other.m_discoveryKeyVersion == m_discoveryKeyVersion
            && keyLess(m_discoveryKey, other.m_discoveryKey));
    if (takeKey) {
        const Key32 previous = m_discoveryKey;
        m_discoveryKey = other.m_discoveryKey;
        m_discoveryKeyVersion = other.m_discoveryKeyVersion;
        // The sender's older keys first: they come from rotations we missed.
        const QList<Key32> ours = m_previousDiscoveryKeys;
        m_previousDiscoveryKeys.clear();
        for (auto it = other.m_previousDiscoveryKeys.crbegin(); it != other.m_previousDiscoveryKeys.crend(); ++it) {
            rememberPreviousKey(*it);
        }
        for (auto it = ours.crbegin(); it != ours.crend(); ++it) {
            rememberPreviousKey(*it);
        }
        rememberPreviousKey(previous);
        changed = true;
    }
    return changed;
}

QCborMap DeviceGroup::toCbor() const
{
    QCborMap map;
    map[kFieldGroupId] = m_groupId;
    map[kFieldDiscoveryKey] = Crypto::fromKey(m_discoveryKey);
    map[kFieldDiscoveryKeyVersion] = m_discoveryKeyVersion;
    if (!m_previousDiscoveryKeys.isEmpty()) {
        QCborArray previous;
        for (const Key32& key : m_previousDiscoveryKeys) {
            previous.append(Crypto::fromKey(key));
        }
        map[kFieldPreviousDiscoveryKeys] = previous;
    }
    QCborArray devices;
    for (const DeviceRecord& record : m_devices) {
        devices.append(record.toCbor());
    }
    map[kFieldDevices] = devices;
    return map;
}

std::optional<DeviceGroup> DeviceGroup::fromCbor(const QCborMap& map)
{
    DeviceGroup group;
    group.m_groupId = map.value(kFieldGroupId).toByteArray();
    const QByteArray key = map.value(kFieldDiscoveryKey).toByteArray();
    if (group.m_groupId.size() != kGroupIdSize || key.size() != kKeySize) {
        return std::nullopt;
    }
    group.m_discoveryKey = Crypto::toKey(key);
    group.m_discoveryKeyVersion = map.value(kFieldDiscoveryKeyVersion).toInteger();
    // It only ever counts rotations up from 1: anything else is not a roster
    // of ours, and a huge value would end the ordering of later rotations.
    if (group.m_discoveryKeyVersion < 0 || group.m_discoveryKeyVersion > kMaxDiscoveryKeyVersion) {
        return std::nullopt;
    }
    // Newest first. An early build stored a single key here instead of a list.
    const QCborValue previous = map.value(kFieldPreviousDiscoveryKeys);
    QList<QByteArray> previousKeys;
    if (previous.isByteArray()) {
        previousKeys.append(previous.toByteArray());
    } else {
        for (const QCborValue& value : previous.toArray()) {
            previousKeys.append(value.toByteArray());
        }
    }
    for (auto it = previousKeys.crbegin(); it != previousKeys.crend(); ++it) {
        if (it->size() == kKeySize) {
            group.rememberPreviousKey(Crypto::toKey(*it));
        }
    }
    const QCborArray devices = map.value(kFieldDevices).toArray();
    for (const QCborValue& value : devices) {
        if (auto record = DeviceRecord::fromCbor(value.toMap())) {
            group.m_devices.insert(record->deviceId, *record);
        }
    }
    return group;
}

} // namespace SnapTray::Sync
