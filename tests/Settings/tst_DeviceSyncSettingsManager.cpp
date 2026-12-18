#include <QtTest/QtTest>

#include "settings/DeviceSyncSettingsManager.h"
#include "settings/Settings.h"

using SnapTray::DeviceSyncSettingsManager;

class tst_DeviceSyncSettingsManager : public QObject
{
    Q_OBJECT

private slots:
    void init() { clearSettings(); }
    void cleanup() { clearSettings(); }

    void offByDefault();
    void enabledRoundtrip();
    void autoCopyOffByDefault();
    void deviceNameIsSanitizedAndFallsBack();
    void receivedFolderDefaultsAndResets();
    void receiveMinuteChoices();

private:
    static void clearSettings()
    {
        auto settings = SnapTray::getSettings();
        settings.remove(QStringLiteral("deviceSync"));
    }
};

void tst_DeviceSyncSettingsManager::offByDefault()
{
    QVERIFY(!DeviceSyncSettingsManager::instance().isEnabled());
}

void tst_DeviceSyncSettingsManager::enabledRoundtrip()
{
    auto& manager = DeviceSyncSettingsManager::instance();
    manager.setEnabled(true);
    QVERIFY(manager.isEnabled());
    manager.setEnabled(false);
    QVERIFY(!manager.isEnabled());
}

void tst_DeviceSyncSettingsManager::autoCopyOffByDefault()
{
    auto& manager = DeviceSyncSettingsManager::instance();
    QVERIFY(!manager.autoCopyToClipboard());
    manager.setAutoCopyToClipboard(true);
    QVERIFY(manager.autoCopyToClipboard());
}

void tst_DeviceSyncSettingsManager::deviceNameIsSanitizedAndFallsBack()
{
    auto& manager = DeviceSyncSettingsManager::instance();
    QVERIFY(!manager.deviceName().isEmpty());
    QCOMPARE(manager.deviceName(), DeviceSyncSettingsManager::defaultDeviceName());

    manager.setDeviceName(QStringLiteral("  Work   Laptop\u0007 "));
    QCOMPARE(manager.deviceName(), QStringLiteral("Work Laptop"));

    manager.setDeviceName(QString(100, QLatin1Char('x')));
    QCOMPARE(manager.deviceName().size(), 64);

    // Only unprintable characters: back to the default.
    manager.setDeviceName(QStringLiteral("\x01\x02"));
    QCOMPARE(manager.deviceName(), DeviceSyncSettingsManager::defaultDeviceName());
}

void tst_DeviceSyncSettingsManager::receivedFolderDefaultsAndResets()
{
    auto& manager = DeviceSyncSettingsManager::instance();
    const QString defaultFolder = DeviceSyncSettingsManager::defaultReceivedFolder();
    QVERIFY(defaultFolder.endsWith(QStringLiteral("SnapTray/Received")));
    QCOMPARE(manager.receivedFolder(), defaultFolder);

    const QString custom = QDir(QDir::tempPath()).filePath(QStringLiteral("snaptray-received"));
    manager.setReceivedFolder(custom);
    QCOMPARE(manager.receivedFolder(), custom);

    manager.setReceivedFolder(QString());
    QCOMPARE(manager.receivedFolder(), defaultFolder);
}

void tst_DeviceSyncSettingsManager::receiveMinuteChoices()
{
    for (int minutes : DeviceSyncSettingsManager::kReceiveMinuteChoices) {
        QVERIFY(DeviceSyncSettingsManager::isValidReceiveMinutes(minutes));
    }
    QVERIFY(DeviceSyncSettingsManager::isValidReceiveMinutes(10));
    QVERIFY(DeviceSyncSettingsManager::isValidReceiveMinutes(20));
    QVERIFY(DeviceSyncSettingsManager::isValidReceiveMinutes(30));
    QVERIFY(!DeviceSyncSettingsManager::isValidReceiveMinutes(0));
    QVERIFY(!DeviceSyncSettingsManager::isValidReceiveMinutes(15));
    QVERIFY(!DeviceSyncSettingsManager::isValidReceiveMinutes(60));
}

QTEST_MAIN(tst_DeviceSyncSettingsManager)
#include "tst_DeviceSyncSettingsManager.moc"
