#pragma once

#include "sync/SyncService.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include <functional>

class tst_PlacementHelpers;
class PinWindowManager;
class QMenu;

namespace SnapTray {

class QmlDialog;
class DeviceSyncCardViewModel;

// Bridges SyncService to the rest of SnapTray: the settings page (through
// SettingsBackend's deviceSync property), send menus, hotkeys, the clipboard,
// history, pins, saved files and the accept prompt.
class DeviceSyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(QString deviceName READ deviceName WRITE setDeviceName NOTIFY deviceNameChanged)
    Q_PROPERTY(QString fingerprint READ fingerprint NOTIFY fingerprintChanged)
    Q_PROPERTY(bool autoCopyToClipboard READ autoCopyToClipboard WRITE setAutoCopyToClipboard NOTIFY autoCopyToClipboardChanged)
    Q_PROPERTY(QString receivedFolder READ receivedFolder WRITE setReceivedFolder NOTIFY receivedFolderChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool hasOtherDevices READ hasOtherDevices NOTIFY devicesChanged)
    Q_PROPERTY(QString joiningCode READ joiningCode NOTIFY pairingStateChanged)
    Q_PROPERTY(int joiningSecondsRemaining READ joiningSecondsRemaining NOTIFY pairingStateChanged)
    Q_PROPERTY(bool adding READ isAdding NOTIFY pairingStateChanged)
    Q_PROPERTY(bool canCancelAdding READ canCancelAdding NOTIFY pairingStateChanged)
    Q_PROPERTY(QString pairingMessage READ pairingMessage NOTIFY pairingMessageChanged)
    Q_PROPERTY(bool pairingMessageIsError READ pairingMessageIsError NOTIFY pairingMessageChanged)
    Q_PROPERTY(int receiveSecondsRemaining READ receiveSecondsRemaining NOTIFY receiveModeChanged)
    // The duration receive mode was turned on for; 0 while it is off.
    Q_PROPERTY(int receiveMinutes READ receiveMinutes NOTIFY receiveModeChanged)
    Q_PROPERTY(QVariantList receiveMinuteChoices READ receiveMinuteChoices CONSTANT)
    // How long Settings waits for a device after "Connect to address" before
    // saying none answered: two handshake timeouts.
    Q_PROPERTY(int connectAnswerTimeoutMs READ connectAnswerTimeoutMs CONSTANT)
    // Why the service is not running although it is turned on; empty otherwise.
    Q_PROPERTY(bool networkStartFailed READ networkStartFailed NOTIFY startErrorChanged)
    Q_PROPERTY(QString lastSendError READ lastSendError NOTIFY lastSendErrorChanged)
    Q_PROPERTY(QString startErrorMessage READ startErrorMessage NOTIFY startErrorChanged)
    Q_PROPERTY(bool discoveryAvailable READ isDiscoveryAvailable NOTIFY discoveryAvailableChanged)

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
    static QVariantList receiveMinuteChoices();
    static int connectAnswerTimeoutMs();
    bool networkStartFailed() const;
    QString lastSendError() const { return m_lastSendError; }
    QString startErrorMessage() const { return isEnabled() && !isRunning() ? m_startErrorMessage : QString(); }
    bool isDiscoveryAvailable() const;

    Q_INVOKABLE void retryStart();
    Q_INVOKABLE void startJoining();
    Q_INVOKABLE void cancelJoining();
    Q_INVOKABLE bool isPairingAddressValid(const QString& address) const;
    Q_INVOKABLE void addDevice(const QString& code, const QString& address = {});
    Q_INVOKABLE bool openNetworkSettings();
    Q_INVOKABLE bool cancelAdding();
    bool canCancelAdding() const;
    Q_INVOKABLE void removeDevice(const QString& deviceIdHex);
    Q_INVOKABLE bool connectToAddress(const QString& address);
    Q_INVOKABLE void setReceiveMinutes(int minutes);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void browseReceivedFolder();

    // Fill a menu with send targets. The menu keeps itself up to date while it
    // is open. onChosen runs when the user picks a target.
    void populateSendMenu(QMenu* menu, std::function<void(const SendTarget&)> onChosen);
    // True once the local service accepts the request. Delivery is asynchronous.
    bool send(const SendTarget& target, const QImage& image);

    // Hotkeys / tray
    void sendClipboardToOwnDevices();
    void pasteLatestFromOwnDevice();
    bool hasLatestFromOwnDevice() const { return !m_latestFromOwnDevice.isNull(); }

    Sync::SyncService* service() const { return m_service; }

signals:
    void settingsRequested();
    void enabledChanged();
    void runningChanged();
    void startErrorChanged();
    void lastSendErrorChanged();
    void discoveryAvailableChanged();
    void fingerprintChanged();
    void deviceNameChanged();
    void autoCopyToClipboardChanged();
    void receivedFolderChanged();
    void devicesChanged();
    void latestFromOwnDeviceChanged();
    void pairingStateChanged();
    void pairingMessageChanged();
    void receiveModeChanged();

private:
    friend class ::tst_PlacementHelpers;
    DeviceSyncController();
    ~DeviceSyncController() override;

    void startService();
    void updateCountdownTimer();
    void stopService();
    void setPairingMessage(const QString& message, bool isError);
    void onImageReceived(const Sync::ReceivedImage& received);
    void onIncomingRequest(const Sync::IncomingRequest& request);
    Q_SLOT void onSendCompleted(const QList<SnapTray::Sync::SendResult>& results);
    void setLastSendError(const QString& message);
    static QString sendErrorMessage(const QString& target, Sync::SendError error);
    void onPairingFinished(bool success, const QString& name, Sync::PairingError error);
    void recordInHistory(const QImage& image);
    // onCopied runs once the picture is on the clipboard (not if it fails).
    void copyToClipboard(const QImage& image, std::function<void()> onCopied = {});
    // A toast saying why nothing can be sent: turned off, or could not start.
    void explainNotRunning();
    bool pinImage(const QImage& image);
    QString saveReceivedImage(const Sync::ReceivedImage& received);
    void showReceivedCard(const QImage& image, const QString& sender, const QString& savedPath, bool fromOwnDevice);
    void showRequestCard(const Sync::IncomingRequest& request);
    void closeRequestCard(const QString& requestId);
    QPointer<QmlDialog> showCard(DeviceSyncCardViewModel* viewModel, bool centered, bool activate);
    void showToast(bool success, const QString& title, const QString& message = {});
    static QString networkHelp();

    QPointer<Sync::SyncService> m_service;
    QPointer<PinWindowManager> m_pinWindowManager;
    QImage m_latestFromOwnDevice;
    QString m_pairingMessage;
    QString m_startErrorMessage;
    QString m_lastSendError;
    bool m_pairingMessageIsError = false;
    QPointer<QmlDialog> m_requestCard;
    QString m_requestCardId;
    struct ReceivedCard {
        QImage image;
        QString sender;
        QString savedPath;
        bool fromOwnDevice;
    };
    QList<ReceivedCard> m_waitingCards;
    QPointer<QmlDialog> m_receivedCard;
    bool m_receivedCardUnsaved = false;
    std::function<void(const QImage&, std::function<void()>)> m_copyReceived =
        [this](const QImage& image, std::function<void()> done) {
            copyToClipboard(image, std::move(done));
        };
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
    Q_PROPERTY(int cardWidth READ cardWidth CONSTANT)

public:
    static constexpr int kCardWidth = 420;

    DeviceSyncCardViewModel(QString kind, QString title, QString message, QString imageSource, bool fileActions,
                            QObject* parent = nullptr);

    QString kind() const { return m_kind; }
    QString title() const { return m_title; }
    QString message() const { return m_message; }
    QString imageSource() const { return m_imageSource; }
    bool fileActions() const { return m_fileActions; }
    int cardWidth() const { return kCardWidth; }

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
