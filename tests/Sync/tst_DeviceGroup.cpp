#include "sync/DeviceGroup.h"

#include <QtTest>

using namespace SnapTray::Sync;

namespace {
qint64 g_now = 1000;
qint64 fakeClock()
{
    return g_now;
}

DeviceRecord makeDevice(const QString& name)
{
    DeviceRecord record;
    record.deviceId = Crypto::randomBytes(kDeviceIdSize);
    record.publicKey = KeyPair::generate().publicKey;
    record.name = name;
    return record;
}
} // namespace

class tst_DeviceGroup : public QObject
{
    Q_OBJECT

private slots:
    void init() { g_now = 1000; }
    void createContainsSelf();
    void upsertAndRemove();
    void removalRotatesDiscoveryKey();
    void mergeTakesNewerRecords();
    void mergeKeepsTombstones();
    void removedDeviceCannotReviveItself();
    void mergeRejectsFarFutureVersions();
    void mergeIgnoresForeignGroupsAndForgedKeys();
    void mergeConvergesDiscoveryKey();
    void removedKeyCannotReturnUnderNewId();
    void removalNoticeKeepsOldDiscoveryKey();
    void cborRoundTrip();
    void memberAwayForSeveralRotationsCanBeFound();
    void previousKeysAreBounded();
    void rejectsMalformedCbor();
    void sanitizesNames();
    void upsertKeepsTheRulesOfMerge();
    void removalBeatsAConcurrentNewerEdit();
    void equalVersionsConverge();
    void rejectsImpossibleVersions();
    void tombstoneNoticeCarriesOnlyTheRemoval();
};

void tst_DeviceGroup::createContainsSelf()
{
    const DeviceRecord self = makeDevice("Desk");
    const DeviceGroup group = DeviceGroup::create(self);
    QVERIFY(group.isValid());
    QCOMPARE(group.activeMemberCount(), 1);
    QVERIFY(group.isActiveMember(self.deviceId));
    QVERIFY(group.activeMembers(self.deviceId).isEmpty());
}

void tst_DeviceGroup::upsertAndRemove()
{
    const DeviceRecord self = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(self);
    const DeviceRecord laptop = makeDevice("Laptop");
    group.upsert(laptop);
    QCOMPARE(group.activeMemberCount(), 2);
    QVERIFY(group.remove(laptop.deviceId));
    QVERIFY(!group.isActiveMember(laptop.deviceId));
    QVERIFY(group.device(laptop.deviceId)->removed);
    QVERIFY(!group.remove(laptop.deviceId));
}

void tst_DeviceGroup::removalRotatesDiscoveryKey()
{
    DeviceGroup group = DeviceGroup::create(makeDevice("Desk"));
    const DeviceRecord laptop = makeDevice("Laptop");
    group.upsert(laptop);
    const Key32 before = group.discoveryKey();
    const qint64 version = group.discoveryKeyVersion();
    group.remove(laptop.deviceId);
    QVERIFY(group.discoveryKey() != before);
    QCOMPARE(group.discoveryKeyVersion(), version + 1);
    QCOMPARE(group.previousDiscoveryKeys().value(0), before);
}

void tst_DeviceGroup::mergeTakesNewerRecords()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    a.setClockForTesting(fakeClock);
    DeviceGroup b = *DeviceGroup::fromCbor(a.toCbor());
    b.setClockForTesting(fakeClock);

    DeviceRecord laptop = makeDevice("Laptop");
    g_now = 2000;
    b.upsert(laptop);
    QVERIFY(a.merge(b));
    QVERIFY(a.isActiveMember(laptop.deviceId));
    QVERIFY(!a.merge(b));  // idempotent

    laptop.name = "Renamed";
    g_now = 3000;
    a.upsert(laptop);
    QVERIFY(b.merge(a));
    QCOMPARE(b.device(laptop.deviceId)->name, QString("Renamed"));
}

void tst_DeviceGroup::mergeKeepsTombstones()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    a.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    DeviceGroup stale = *DeviceGroup::fromCbor(a.toCbor());

    g_now = 5000;
    a.remove(laptop.deviceId);
    // A stale roster that still lists the laptop must not resurrect it.
    a.merge(stale);
    QVERIFY(!a.isActiveMember(laptop.deviceId));
    stale.merge(a);
    QVERIFY(!stale.isActiveMember(laptop.deviceId));
}

void tst_DeviceGroup::removedDeviceCannotReviveItself()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    a.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    // The laptop keeps its copy of the group.
    DeviceGroup laptopCopy = *DeviceGroup::fromCbor(a.toCbor());
    laptopCopy.setClockForTesting(fakeClock);

    g_now += 1000;
    a.remove(laptop.deviceId);
    // Later, the removed laptop renames itself (a newer version) and gossips.
    g_now += 1000;
    DeviceRecord renamed = laptop;
    renamed.name = QStringLiteral("Still here");
    laptopCopy.upsert(renamed);
    a.merge(laptopCopy);
    QVERIFY(!a.isActiveMember(laptop.deviceId));
}

void tst_DeviceGroup::mergeRejectsFarFutureVersions()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    DeviceGroup forged = *DeviceGroup::fromCbor(a.toCbor());
    const DeviceRecord laptop = makeDevice("Laptop");
    forged.upsert(laptop);
    QCborMap map = forged.toCbor();
    // Push every record's version to the end of time.
    QCborArray devices = map.value(QCborValue(4)).toArray();
    QVERIFY(!devices.isEmpty());
    for (qsizetype i = 0; i < devices.size(); ++i) {
        QCborMap device = devices.at(i).toMap();
        device[3] = std::numeric_limits<qint64>::max();
        devices[i] = device;
    }
    map[4] = devices;
    const auto parsed = DeviceGroup::fromCbor(map);
    QVERIFY(parsed.has_value());
    a.merge(*parsed);
    QVERIFY(!a.isActiveMember(laptop.deviceId));
    // A later removal still works and versions keep counting.
    a.upsert(laptop);
    QVERIFY(a.remove(laptop.deviceId));
    QVERIFY(!a.isActiveMember(laptop.deviceId));
}

void tst_DeviceGroup::mergeIgnoresForeignGroupsAndForgedKeys()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    const DeviceGroup foreign = DeviceGroup::create(makeDevice("Other"));
    QVERIFY(!a.merge(foreign));
    QCOMPARE(a.activeMemberCount(), 1);

    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    DeviceGroup forged = *DeviceGroup::fromCbor(a.toCbor());
    DeviceRecord impostor = laptop;
    impostor.publicKey = KeyPair::generate().publicKey;
    forged.upsert(impostor);
    a.merge(forged);
    QCOMPARE(a.device(laptop.deviceId)->publicKey, laptop.publicKey);
}

void tst_DeviceGroup::mergeConvergesDiscoveryKey()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    const DeviceRecord phone = makeDevice("Phone");
    a.upsert(phone);
    DeviceGroup b = *DeviceGroup::fromCbor(a.toCbor());
    a.remove(laptop.deviceId);
    b.remove(phone.deviceId);
    // Concurrent rotations at the same version must settle on one key.
    a.merge(b);
    b.merge(a);
    QCOMPARE(a.discoveryKey(), b.discoveryKey());
    QVERIFY(!a.isActiveMember(laptop.deviceId) && !a.isActiveMember(phone.deviceId));
    QVERIFY(!b.isActiveMember(laptop.deviceId) && !b.isActiveMember(phone.deviceId));
}

void tst_DeviceGroup::cborRoundTrip()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    a.remove(laptop.deviceId);
    const auto b = DeviceGroup::fromCbor(a.toCbor());
    QVERIFY(b.has_value());
    QCOMPARE(b->groupId(), a.groupId());
    QCOMPARE(b->discoveryKey(), a.discoveryKey());
    QCOMPARE(b->previousDiscoveryKeys(), a.previousDiscoveryKeys());
    QCOMPARE(b->discoveryKeyVersion(), a.discoveryKeyVersion());
    QVERIFY(b->device(laptop.deviceId)->removed);
}

void tst_DeviceGroup::rejectsMalformedCbor()
{
    QVERIFY(!DeviceGroup::fromCbor(QCborMap()).has_value());
    QCborMap map = DeviceGroup::create(makeDevice("Desk")).toCbor();
    map[1] = QByteArray(5, 'x');
    QVERIFY(!DeviceGroup::fromCbor(map).has_value());
}

void tst_DeviceGroup::sanitizesNames()
{
    QCOMPARE(sanitizeDeviceName(QStringLiteral("  My\nLaptop\t ")), QStringLiteral("MyLaptop"));
    QCOMPARE(sanitizeDeviceName(QString(100, 'x')).size(), kMaxDeviceNameLength);
}

void tst_DeviceGroup::removedKeyCannotReturnUnderNewId()
{
    const DeviceRecord self = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(self);
    group.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    group.upsert(laptop);
    QVERIFY(group.remove(laptop.deviceId));

    // A member (malicious or buggy) re-adds the removed key under a new id.
    DeviceGroup other = group;
    DeviceRecord disguised = laptop;
    disguised.deviceId = Crypto::randomBytes(kDeviceIdSize);
    g_now += 10;
    other.upsert(disguised);
    QVERIFY(group.keyBelongsToOtherDevice(disguised.publicKey, disguised.deviceId));
    group.merge(other);
    QVERIFY(!group.device(disguised.deviceId).has_value());
    QVERIFY(!group.isActiveMember(laptop.deviceId));
}

void tst_DeviceGroup::removalNoticeKeepsOldDiscoveryKey()
{
    const DeviceRecord self = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(self);
    group.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    group.upsert(laptop);
    DeviceGroup removedCopy = group;  // what the laptop holds
    const Key32 oldKey = group.discoveryKey();
    QVERIFY(group.remove(laptop.deviceId));
    QVERIFY(group.discoveryKey() != oldKey);

    const DeviceGroup notice = group.removalNotice();
    QCOMPARE(notice.discoveryKey(), oldKey);
    QVERIFY(notice.previousDiscoveryKeys().isEmpty());
    QVERIFY(!notice.isActiveMember(laptop.deviceId));

    // The removed device learns it was removed, but not the new key.
    QVERIFY(removedCopy.merge(notice));
    QVERIFY(!removedCopy.isActiveMember(laptop.deviceId));
    QCOMPARE(removedCopy.discoveryKey(), oldKey);
    QVERIFY(!removedCopy.previousDiscoveryKeys().contains(group.discoveryKey()));
}

void tst_DeviceGroup::memberAwayForSeveralRotationsCanBeFound()
{
    // Desk and Laptop are paired; Tablet is away while Desk removes two
    // devices, so Tablet still holds the key from before both rotations.
    const DeviceRecord desk = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(desk);
    group.setClockForTesting(fakeClock);
    const DeviceRecord tablet = makeDevice("Tablet");
    const DeviceRecord phone = makeDevice("Phone");
    const DeviceRecord old = makeDevice("Old");
    group.upsert(tablet);
    group.upsert(phone);
    group.upsert(old);
    DeviceGroup tabletCopy = group;
    const Key32 tabletKey = tabletCopy.discoveryKey();
    QVERIFY(group.remove(phone.deviceId));
    QVERIFY(group.remove(old.deviceId));
    QVERIFY(group.discoveryKey() != tabletKey);
    QVERIFY(group.previousDiscoveryKeys().contains(tabletKey));  // Desk can still read Tablet's beacons

    // A third member that learns the roster from Desk keeps that history too.
    DeviceGroup laptopCopy = tabletCopy;
    QVERIFY(laptopCopy.merge(group));
    QCOMPARE(laptopCopy.discoveryKey(), group.discoveryKey());
    QVERIFY(laptopCopy.previousDiscoveryKeys().contains(tabletKey));

    const auto restored = DeviceGroup::fromCbor(group.toCbor());
    QVERIFY(restored.has_value());
    QVERIFY(restored->previousDiscoveryKeys().contains(tabletKey));

    // Once found, Tablet catches up through the roster.
    QVERIFY(tabletCopy.merge(group));
    QCOMPARE(tabletCopy.discoveryKey(), group.discoveryKey());
}

void tst_DeviceGroup::previousKeysAreBounded()
{
    const DeviceRecord desk = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(desk);
    group.setClockForTesting(fakeClock);
    for (int i = 0; i < DeviceGroup::kMaxPreviousDiscoveryKeys + 4; ++i) {
        const DeviceRecord other = makeDevice("Other");
        group.upsert(other);
        group.remove(other.deviceId);
    }
    QCOMPARE(group.previousDiscoveryKeys().size(), DeviceGroup::kMaxPreviousDiscoveryKeys);
    const auto restored = DeviceGroup::fromCbor(group.toCbor());
    QVERIFY(restored.has_value());
    QCOMPARE(restored->previousDiscoveryKeys(), group.previousDiscoveryKeys());
}

void tst_DeviceGroup::upsertKeepsTheRulesOfMerge()
{
    const DeviceRecord self = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(self);
    const DeviceRecord laptop = makeDevice("Laptop");
    QVERIFY(group.upsert(laptop));

    // A device id keeps its key.
    DeviceRecord otherKey = laptop;
    otherKey.publicKey = KeyPair::generate().publicKey;
    QVERIFY(!group.upsert(otherKey));
    QCOMPARE(group.device(laptop.deviceId)->publicKey, laptop.publicKey);

    // A key belongs to one device id.
    DeviceRecord otherId = makeDevice("Copy");
    otherId.publicKey = laptop.publicKey;
    QVERIFY(!group.upsert(otherId));
    QVERIFY(!group.device(otherId.deviceId).has_value());

    // Removal is final, under the old id and under a new one.
    QVERIFY(group.remove(laptop.deviceId));
    QVERIFY(!group.upsert(laptop));
    QVERIFY(!group.upsert(otherId));
    QVERIFY(!group.isActiveMember(laptop.deviceId));
    QCOMPARE(group.removedMembers().size(), 1);

    // A rename of an active member still goes through.
    DeviceRecord renamed = self;
    renamed.name = QStringLiteral("Desk 2");
    QVERIFY(group.upsert(renamed));
    QCOMPARE(group.device(self.deviceId)->name, QStringLiteral("Desk 2"));
}

void tst_DeviceGroup::removalBeatsAConcurrentNewerEdit()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    a.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    DeviceGroup b = *DeviceGroup::fromCbor(a.toCbor());
    b.setClockForTesting(fakeClock);

    // A removes the laptop; later, without having heard, B renames it.
    g_now += 1000;
    QVERIFY(a.remove(laptop.deviceId));
    g_now += 1000;
    DeviceRecord renamed = laptop;
    renamed.name = QStringLiteral("Renamed");
    QVERIFY(b.upsert(renamed));
    QVERIFY(b.upsert(renamed));  // twice, so its version is past the removal's whatever the clock says
    QVERIFY(b.device(laptop.deviceId)->version > a.device(laptop.deviceId)->version);

    // The removal wins in both directions, although its version is older.
    QVERIFY(b.merge(a));
    QVERIFY(!b.isActiveMember(laptop.deviceId));
    a.merge(b);
    QVERIFY(!a.isActiveMember(laptop.deviceId));
}

void tst_DeviceGroup::equalVersionsConverge()
{
    DeviceGroup a = DeviceGroup::create(makeDevice("Desk"));
    a.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    a.upsert(laptop);
    DeviceGroup b = *DeviceGroup::fromCbor(a.toCbor());
    b.setClockForTesting(fakeClock);

    // Both rename the laptop in the same millisecond.
    g_now += 1000;
    DeviceRecord first = laptop;
    first.name = QStringLiteral("Alpha");
    DeviceRecord second = laptop;
    second.name = QStringLiteral("Beta");
    QVERIFY(a.upsert(first));
    QVERIFY(b.upsert(second));
    QCOMPARE(a.device(laptop.deviceId)->version, b.device(laptop.deviceId)->version);

    a.merge(b);
    b.merge(a);
    QCOMPARE(a.device(laptop.deviceId)->name, b.device(laptop.deviceId)->name);
}

void tst_DeviceGroup::rejectsImpossibleVersions()
{
    const DeviceGroup group = DeviceGroup::create(makeDevice("Desk"));
    // A discovery key version only counts rotations: a huge one would stop
    // every later rotation from being adopted.
    for (const qint64 version : {qint64(-1), std::numeric_limits<qint64>::max()}) {
        QCborMap map = group.toCbor();
        map[2] = version;
        QVERIFY(!DeviceGroup::fromCbor(map).has_value());
    }
    QCborMap intact = group.toCbor();
    QCOMPARE(intact.value(2).toInteger(), qint64(1));
    QVERIFY(DeviceGroup::fromCbor(intact).has_value());

    DeviceRecord record = makeDevice("Laptop");
    record.version = -5;
    QVERIFY(!DeviceRecord::fromCbor(record.toCbor()).has_value());
}

void tst_DeviceGroup::tombstoneNoticeCarriesOnlyTheRemoval()
{
    const DeviceRecord self = makeDevice("Desk");
    DeviceGroup group = DeviceGroup::create(self);
    group.setClockForTesting(fakeClock);
    const DeviceRecord laptop = makeDevice("Laptop");
    const DeviceRecord tablet = makeDevice("Tablet");
    group.upsert(laptop);
    group.upsert(tablet);
    // What the laptop still holds from before it was removed.
    DeviceGroup laptopCopy = *DeviceGroup::fromCbor(group.toCbor());
    const Key32 keyLaptopKnows = laptopCopy.discoveryKey();

    g_now += 1000;
    QVERIFY(group.remove(laptop.deviceId));
    g_now += 1000;
    QVERIFY(group.remove(tablet.deviceId));  // a second rotation the laptop never saw

    const auto notice = DeviceGroup::fromCbor(group.tombstoneNotice(laptop.deviceId).toCbor());
    QVERIFY(notice.has_value());
    // Nothing about the other devices, and none of the group's keys.
    QVERIFY(!notice->device(self.deviceId).has_value());
    QVERIFY(!notice->device(tablet.deviceId).has_value());
    QVERIFY(notice->discoveryKey() != group.discoveryKey());
    QVERIFY(!group.previousDiscoveryKeys().contains(notice->discoveryKey()));
    QVERIFY(notice->previousDiscoveryKeys().isEmpty());

    // The laptop learns that it was removed, and keeps the key it had.
    QVERIFY(laptopCopy.merge(*notice));
    QVERIFY(!laptopCopy.isActiveMember(laptop.deviceId));
    QCOMPARE(laptopCopy.discoveryKey(), keyLaptopKnows);

    // There is no notice for a device that is still a member.
    QVERIFY(!group.tombstoneNotice(self.deviceId).device(self.deviceId).has_value());
}

QTEST_GUILESS_MAIN(tst_DeviceGroup)
#include "tst_DeviceGroup.moc"
