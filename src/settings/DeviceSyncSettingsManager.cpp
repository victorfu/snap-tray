#include "settings/DeviceSyncSettingsManager.h"

#include "settings/Settings.h"
#include "sync/DeviceGroup.h"

#include <QDir>
#include <QStandardPaths>
#include <QSysInfo>

#include <algorithm>

namespace SnapTray {

DeviceSyncSettingsManager& DeviceSyncSettingsManager::instance()
{
    static DeviceSyncSettingsManager manager;
    return manager;
}

bool DeviceSyncSettingsManager::isEnabled() const
{
    return getSettings().value(kSettingsKeyEnabled, kDefaultEnabled).toBool();
}

void DeviceSyncSettingsManager::setEnabled(bool enabled)
{
    auto settings = getSettings();
    settings.setValue(kSettingsKeyEnabled, enabled);
}

bool DeviceSyncSettingsManager::autoCopyToClipboard() const
{
    return getSettings().value(kSettingsKeyAutoCopy, kDefaultAutoCopyToClipboard).toBool();
}

void DeviceSyncSettingsManager::setAutoCopyToClipboard(bool enabled)
{
    auto settings = getSettings();
    settings.setValue(kSettingsKeyAutoCopy, enabled);
}

QString DeviceSyncSettingsManager::defaultDeviceName()
{
    const QString host = Sync::sanitizeDeviceName(QSysInfo::machineHostName());
    return host.isEmpty() ? QStringLiteral("SnapTray") : host;
}

QString DeviceSyncSettingsManager::deviceName() const
{
    const QString stored = Sync::sanitizeDeviceName(getSettings().value(kSettingsKeyDeviceName).toString());
    return stored.isEmpty() ? defaultDeviceName() : stored;
}

void DeviceSyncSettingsManager::setDeviceName(const QString& name)
{
    auto settings = getSettings();
    const QString cleaned = Sync::sanitizeDeviceName(name);
    if (cleaned.isEmpty()) {
        settings.remove(kSettingsKeyDeviceName);
    } else {
        settings.setValue(kSettingsKeyDeviceName, cleaned);
    }
}

QString DeviceSyncSettingsManager::defaultReceivedFolder()
{
    QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty()) {
        pictures = QDir::homePath();
    }
    return QDir(pictures).filePath(QStringLiteral("SnapTray/Received"));
}

QString DeviceSyncSettingsManager::receivedFolder() const
{
    const QString stored = getSettings().value(kSettingsKeyReceivedFolder).toString();
    return stored.isEmpty() ? defaultReceivedFolder() : stored;
}

void DeviceSyncSettingsManager::setReceivedFolder(const QString& folder)
{
    auto settings = getSettings();
    // Pictures from other people are written here: only a full path, never
    // one that depends on where SnapTray happened to be started.
    if (folder.isEmpty() || folder == defaultReceivedFolder() || QDir::isRelativePath(folder)) {
        settings.remove(kSettingsKeyReceivedFolder);
    } else {
        settings.setValue(kSettingsKeyReceivedFolder, folder);
    }
}

bool DeviceSyncSettingsManager::isValidReceiveMinutes(int minutes)
{
    return std::find(std::begin(kReceiveMinuteChoices), std::end(kReceiveMinuteChoices), minutes)
        != std::end(kReceiveMinuteChoices);
}

} // namespace SnapTray
