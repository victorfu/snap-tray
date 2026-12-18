#pragma once

#include "sync/SyncService.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include <functional>

class PinWindowManager;
class QMenu;

namespace SnapTray {

class QmlDialog;
class DeviceSyncCardViewModel;

// Bridges SyncService to the rest of SnapTray: settings UI (as the
// "deviceSync" QML context property), send menus, hotkeys, the clipboard,
// history, pins, saved files and the accept prompt.
class DeviceSyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(QString deviceName READ deviceName WRITE setDeviceName NOTIFY deviceNameChanged)
    Q_PROPERTY(QString fingerprint READ fingerprint NOTIFY runningChanged)
    Q_PROPERTY(bool autoCopyToClipboard READ autoCopyToClipboard WRITE setAutoCopyToClipboard NOTIFY autoCopyToClipboardChanged)
    Q_PROPERTY(QString receivedFolder READ receivedFolder WRITE setReceivedFolder NOTIFY receivedFolderChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool hasOtherDevices READ hasOtherDevices NOTIFY devicesChanged)
    Q_PROPERTY(QString joiningCode READ joiningCode NOTIFY pairingStateChanged)
    Q_PROPERTY(int joiningSecondsRemaining READ joiningSecondsRemaining NOTIFY pairingStateChanged)
    Q_PROPERTY(bool adding READ isAdding NOTIFY pairingStateChanged)
    Q_PROPERTY(QString pairingMessage READ pairingMessage NOTIFY pairingMessageChanged)
    Q_PROPERTY(bool pairingMessageIsError READ pairingMessageIsError NOTIFY pairingMessageChanged)
    Q_PROPERTY(int receiveSecondsRemaining READ receiveSecondsRemaining NOTIFY receiveModeChanged)
    // The duration receive mode was turned on for; 0 while it is off.
    Q_PROPERTY(int receiveMinutes READ receiveMinutes NOTIFY receiveModeChanged)

public:
    struct SendTarget {
        enum class Kind { OwnDevice, AllOwnDevices, Nearby };
        Kind kind = Kind::OwnDevice;
        QString id;
        QString name;
    };

    static DeviceSyncController& instance();

    void setPinWindowManager(PinWindowManager* manager);
    // Start the service if the feature is enabled.
    void initialize();
    void shutdown();

    bool isEnabled() const;
    void setEnabled(bool enabled);
    bool isRunning() const;
    QString deviceName() const;
    void setDeviceName(const QString& name);
    QString fingerprint() const;
    bool autoCopyToClipboard() const;
    void setAutoCopyToClipboard(bool enabled);
    QString receivedFolder() const;
    void setReceivedFolder(const QString& folder);
    QVariantList devices() const;
    bool hasOtherDevices() const;
    QString joiningCode() const;
    int joiningSecondsRemaining() const;
    bool isAdding() const;
    QString pairingMessage() const { return m_pairingMessage; }
    bool pairingMessageIsError() const { return m_pairingMessageIsError; }
    int receiveSecondsRemaining() const;
    int receiveMinutes() const { return receiveSecondsRemaining() > 0 ? m_receiveMinutes : 0; }

    Q_INVOKABLE void startJoining();
    Q_INVOKABLE void cancelJoining();
    Q_INVOKABLE void addDevice(const QString& code);
    Q_INVOKABLE void removeDevice(const QString& deviceIdHex);
    Q_INVOKABLE bool connectToAddress(const QString& address);
    Q_INVOKABLE void setReceiveMinutes(int minutes);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openReceivedFolder();
    Q_INVOKABLE void browseReceivedFolder();

    // Fill a menu with send targets. The menu keeps itself up to date while it
    // is open. onChosen runs when the user picks a target.
    void populateSendMenu(QMenu* menu, std::function<void(const SendTarget&)> onChosen);
    void send(const SendTarget& target, const QImage& image);

    // Hotkeys / tray
    void sendClipboardToOwnDevices();
    void pasteLatestFromOwnDevice();
    bool hasLatestFromOwnDevice() const { return !m_latestFromOwnDevice.isNull(); }

    Sync::SyncService* service() const { return m_service; }

signals:
    void enabledChanged();
    void runningChanged();
    void deviceNameChanged();
    void autoCopyToClipboardChanged();
    void receivedFolderChanged();
    void devicesChanged();
    void pairingStateChanged();
    void pairingMessageChanged();
    void receiveModeChanged();

private:
    DeviceSyncController();
    ~DeviceSyncController() override;

    void startService();
    void updateCountdownTimer();
    void stopService();
    void setPairingMessage(const QString& message, bool isError);
    void onImageReceived(const Sync::ReceivedImage& received);
    void onIncomingRequest(const Sync::IncomingRequest& request);
    void onSendFinished(const QString& target, bool success, Sync::SendError error);
    void onPairingFinished(bool success, const QString& name, Sync::PairingError error);
    void recordInHistory(const QImage& image);
    void copyToClipboard(const QImage& image);
    void pinImage(const QImage& image);
    QString saveReceivedImage(const Sync::ReceivedImage& received);
    void showReceivedCard(const QImage& image, const QString& sender, const QString& savedPath, bool fromOwnDevice);
    void showRequestCard(const Sync::IncomingRequest& request);
    void closeRequestCard(const QString& requestId);
    QPointer<QmlDialog> showCard(DeviceSyncCardViewModel* viewModel, bool centered);
    void showToast(bool success, const QString& title, const QString& message = {});

    QPointer<Sync::SyncService> m_service;
    QPointer<PinWindowManager> m_pinWindowManager;
    QImage m_latestFromOwnDevice;
    QString m_pairingMessage;
    bool m_pairingMessageIsError = false;
    QPointer<QmlDialog> m_requestCard;
    QString m_requestCardId;
    QPointer<QmlDialog> m_receivedCard;
    int m_cardSerial = 0;
    int m_receiveMinutes = 0;
    QTimer m_countdownTimer;  // refreshes the code and receive-mode countdowns
};

// View model for the small card that asks to accept a picture or shows one
// that arrived. Actions: accept, decline, copy, pin, open, reveal, dismiss.
class DeviceSyncCardViewModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString kind READ kind CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString message READ message CONSTANT)
    Q_PROPERTY(QString imageSource READ imageSource CONSTANT)
    Q_PROPERTY(bool fileActions READ fileActions CONSTANT)

public:
    DeviceSyncCardViewModel(QString kind, QString title, QString message, QString imageSource, bool fileActions,
                            QObject* parent = nullptr);

    QString kind() const { return m_kind; }
    QString title() const { return m_title; }
    QString message() const { return m_message; }
    QString imageSource() const { return m_imageSource; }
    bool fileActions() const { return m_fileActions; }

    Q_INVOKABLE void trigger(const QString& action) { emit actionRequested(action); }

signals:
    void actionRequested(const QString& action);

private:
    QString m_kind;
    QString m_title;
    QString m_message;
    QString m_imageSource;
    bool m_fileActions = false;
};

} // namespace SnapTray
