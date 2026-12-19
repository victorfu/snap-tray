#pragma once

#include <QString>

namespace SnapTray {

/**
 * @brief Settings for device sync (sending screenshots over the local network).
 *
 * The feature is off by default; while it is off SnapTray opens no network
 * sockets for it at all.
 */
class DeviceSyncSettingsManager
{
public:
    static DeviceSyncSettingsManager& instance();

    bool isEnabled() const;
    void setEnabled(bool enabled);

    // Put pictures from my own devices on the clipboard as they arrive.
    bool autoCopyToClipboard() const;
    void setAutoCopyToClipboard(bool enabled);

    // Name shown to my other devices and to nearby people.
    QString deviceName() const;
    void setDeviceName(const QString& name);
    static QString defaultDeviceName();

    // Where pictures from nearby people (not my devices) are saved.
    QString receivedFolder() const;
    void setReceivedFolder(const QString& folder);
    static QString defaultReceivedFolder();

    static bool isValidReceiveMinutes(int minutes);

    static constexpr bool kDefaultEnabled = false;
    static constexpr bool kDefaultAutoCopyToClipboard = false;
    static constexpr int kReceiveMinuteChoices[] = {10, 20, 30};

private:
    DeviceSyncSettingsManager() = default;
    DeviceSyncSettingsManager(const DeviceSyncSettingsManager&) = delete;
    DeviceSyncSettingsManager& operator=(const DeviceSyncSettingsManager&) = delete;

    static constexpr const char* kSettingsKeyEnabled = "deviceSync/enabled";
    static constexpr const char* kSettingsKeyAutoCopy = "deviceSync/autoCopyToClipboard";
    static constexpr const char* kSettingsKeyDeviceName = "deviceSync/deviceName";
    static constexpr const char* kSettingsKeyReceivedFolder = "deviceSync/receivedFolder";
};

} // namespace SnapTray
