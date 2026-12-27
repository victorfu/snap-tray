#include "sync/DeviceSyncController.h"

#include "PinWindowManager.h"
#include "PlatformFeatures.h"
#include "annotations/AnnotationLayer.h"
#include "history/AnnotationSerializer.h"
#include "history/HistoryRecorder.h"
#include "history/HistoryStore.h"
#include "platform/SecretProtection.h"
#include "sync/SyncSession.h"
#include "qml/DialogImageProvider.h"
#include "qml/QmlDialog.h"
#include "qml/QmlToast.h"
#include "settings/DeviceSyncSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "sync/SyncFileNames.h"

#include <QAction>
#include <QClipboard>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QSaveFile>
#include <QScreen>
#include <QTimer>
#include <QUrl>

namespace SnapTray {

namespace {
constexpr int kCardEstimatedHeight = 330;
constexpr int kCardMargin = 24;
constexpr int kReceivedCardLifetimeMs = 15000;
constexpr int kCountdownIntervalMs = 1000;

QImage clipboardImage()
{
    const QClipboard* clipboard = QGuiApplication::clipboard();
    QImage image = clipboard->image();
    if (image.isNull()) {
        if (const QMimeData* mime = clipboard->mimeData(); mime && mime->hasImage()) {
            image = qvariant_cast<QImage>(mime->imageData());
        }
    }
    return image;
}

QScreen* targetScreen()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    return screen ? screen : QGuiApplication::primaryScreen();
}
} // namespace

// ---------------------------------------------------------------------------

DeviceSyncCardViewModel::DeviceSyncCardViewModel(QString kind, QString title, QString message, QString imageSource,
                                                 bool fileActions, QObject* parent)
    : QObject(parent)
    , m_kind(std::move(kind))
    , m_title(std::move(title))
    , m_message(std::move(message))
    , m_imageSource(std::move(imageSource))
    , m_fileActions(fileActions)
{
}

// ---------------------------------------------------------------------------

DeviceSyncController& DeviceSyncController::instance()
{
    static auto* controller = new DeviceSyncController();
    return *controller;
}

DeviceSyncController::DeviceSyncController()
    : QObject(qApp)
{
    m_countdownTimer.setInterval(kCountdownIntervalMs);
    connect(&m_countdownTimer, &QTimer::timeout, this, [this] {
        emit pairingStateChanged();
        emit receiveModeChanged();
        updateCountdownTimer();
    });
}

void DeviceSyncController::updateCountdownTimer()
{
    const bool counting = isRunning() && (m_service->isJoining() || m_service->isReceiving());
    if (counting && !m_countdownTimer.isActive()) {
        m_countdownTimer.start();
    } else if (!counting) {
        m_countdownTimer.stop();
    }
}

DeviceSyncController::~DeviceSyncController() = default;

void DeviceSyncController::setPinWindowManager(PinWindowManager* manager)
{
    m_pinWindowManager = manager;
}

void DeviceSyncController::initialize()
{
    if (isEnabled()) {
        startService();
    }
}

void DeviceSyncController::shutdown()
{
    stopService();
}

void DeviceSyncController::startService()
{
    if (m_service && m_service->isRunning()) {
        return;
    }
    if (!m_service) {
        Sync::SyncServiceConfig config;
        config.codec = platformSecretCodec();
        m_service = new Sync::SyncService(config, this);
        connect(m_service, &Sync::SyncService::runningChanged, this, [this] {
            emit runningChanged();
            emit devicesChanged();
            emit discoveryAvailableChanged();
            emit fingerprintChanged();
        });
        connect(m_service, &Sync::SyncService::identityChanged, this, &DeviceSyncController::fingerprintChanged);
        connect(m_service, &Sync::SyncService::discoveryAvailableChanged, this,
                &DeviceSyncController::discoveryAvailableChanged);
        connect(m_service, &Sync::SyncService::devicesChanged, this, &DeviceSyncController::devicesChanged);
        connect(m_service, &Sync::SyncService::pairingStateChanged, this, [this] {
            updateCountdownTimer();
            emit pairingStateChanged();
        });
        connect(m_service, &Sync::SyncService::receiveModeChanged, this, [this] {
            updateCountdownTimer();
            emit receiveModeChanged();
        });
        connect(m_service, &Sync::SyncService::imageReceived, this, &DeviceSyncController::onImageReceived);
        connect(m_service, &Sync::SyncService::incomingRequest, this, &DeviceSyncController::onIncomingRequest);
        connect(m_service, &Sync::SyncService::incomingRequestClosed, this, &DeviceSyncController::closeRequestCard);
        connect(m_service, &Sync::SyncService::sendCompleted, this, [this](const auto& results) {
            if (isRunning())
                onSendCompleted(results);
        });
        connect(m_service, &Sync::SyncService::pairingFinished, this, &DeviceSyncController::onPairingFinished);
        connect(m_service, &Sync::SyncService::removedFromGroup, this, [this] {
            showToast(false, tr("Removed from My Devices"),
                      tr("Another of your devices removed this one. Pair again to sync."));
        });
        connect(m_service, &Sync::SyncService::receiveFailed, this, [this](const QString& sender) {
            showToast(false, tr("Picture not received"),
                      tr("The picture from %1 did not arrive intact. Ask them to send it again.").arg(sender));
        });
        connect(m_service, &Sync::SyncService::storageReset, this, [this] {
            showToast(false, tr("Device Sync started over"),
                      tr("SnapTray could not read its saved pairing, so this device is no longer paired. Pair "
                         "your devices again."));
        });
        connect(m_service, &Sync::SyncService::storageFailed, this, [this] {
            showToast(false, tr("Device Sync could not save"),
                      tr("Changes to your devices will be lost when SnapTray restarts. Check that SnapTray "
                         "can write to its settings folder."));
        });
    }
    if (m_service->start(DeviceSyncSettingsManager::instance().deviceName())) {
        m_startErrorMessage.clear();
        emit startErrorChanged();
        return;
    }
    switch (m_service->lastStartError()) {
    case Sync::StartError::KeyUnavailable:
        m_startErrorMessage = tr("SnapTray could not reach the system keychain that protects its device keys. "
                                 "Unlock your keychain (on Linux, make sure a keyring such as GNOME Keyring or "
                                 "KWallet is running), then try again.");
        break;
    case Sync::StartError::KeyDamaged:
        m_startErrorMessage = tr("The key that protects SnapTray's device keys in the system keychain is damaged. "
                                 "Delete the \"SnapTray Device Sync\" item from your keychain, then try again. "
                                 "You will need to pair this device again.");
        break;
    case Sync::StartError::Storage:
        m_startErrorMessage = tr("SnapTray could not read or save its device keys. Check that SnapTray can write "
                                 "to its settings folder, then try again.");
        break;
    case Sync::StartError::Network:
    case Sync::StartError::None:
        m_startErrorMessage = tr("SnapTray could not open a network port. Check your firewall settings.");
        break;
    }
    showToast(false, tr("Device Sync could not start"), m_startErrorMessage);
    emit startErrorChanged();
}

bool DeviceSyncController::networkStartFailed() const
{
    return isEnabled() && !isRunning() && m_service && m_service->lastStartError() == Sync::StartError::Network;
}

void DeviceSyncController::retryStart()
{
    if (isEnabled()) {
        startService();
    }
}

bool DeviceSyncController::isDiscoveryAvailable() const
{
    return !isRunning() || m_service->isDiscoveryAvailable();
}

QVariantList DeviceSyncController::receiveMinuteChoices()
{
    QVariantList choices;
    for (int minutes : DeviceSyncSettingsManager::kReceiveMinuteChoices) {
        choices.append(minutes);
    }
    return choices;
}

void DeviceSyncController::stopService()
{
    if (m_service) {
        m_service->stop();
    }
    if (m_requestCard) {
        m_requestCard->close();
    }
    m_countdownTimer.stop();
    setLastSendError({});
    setPairingMessage({}, false);
    emit devicesChanged();
    emit pairingStateChanged();
    emit receiveModeChanged();
}

bool DeviceSyncController::isEnabled() const
{
    return DeviceSyncSettingsManager::instance().isEnabled();
}

void DeviceSyncController::setEnabled(bool enabled)
{
    if (enabled == isEnabled()) {
        return;
    }
    DeviceSyncSettingsManager::instance().setEnabled(enabled);
    enabled ? startService() : stopService();
    emit enabledChanged();
    emit startErrorChanged();  // shown only while turned on
}

bool DeviceSyncController::isRunning() const
{
    return m_service && m_service->isRunning();
}

QString DeviceSyncController::deviceName() const
{
    return DeviceSyncSettingsManager::instance().deviceName();
}

void DeviceSyncController::setDeviceName(const QString& name)
{
    DeviceSyncSettingsManager::instance().setDeviceName(name);
    if (m_service) {
        m_service->setDeviceName(deviceName());
    }
    emit deviceNameChanged();
}

QString DeviceSyncController::fingerprint() const
{
    return isRunning() ? m_service->selfFingerprint() : QString();
}

bool DeviceSyncController::autoCopyToClipboard() const
{
    return DeviceSyncSettingsManager::instance().autoCopyToClipboard();
}

void DeviceSyncController::setAutoCopyToClipboard(bool enabled)
{
    DeviceSyncSettingsManager::instance().setAutoCopyToClipboard(enabled);
    emit autoCopyToClipboardChanged();
}

QString DeviceSyncController::receivedFolder() const
{
    return DeviceSyncSettingsManager::instance().receivedFolder();
}

void DeviceSyncController::setReceivedFolder(const QString& folder)
{
    DeviceSyncSettingsManager::instance().setReceivedFolder(folder);
    emit receivedFolderChanged();
}

QVariantList DeviceSyncController::devices() const
{
    QVariantList list;
    if (!isRunning()) {
        return list;
    }
    for (const Sync::DeviceInfo& device : m_service->devices()) {
        QVariantMap entry;
        entry[QStringLiteral("id")] = QString::fromLatin1(device.deviceId.toHex());
        entry[QStringLiteral("name")] = device.name;
        entry[QStringLiteral("fingerprint")] = device.fingerprint;
        entry[QStringLiteral("online")] = device.online;
        entry[QStringLiteral("isSelf")] = device.isSelf;
        list.append(entry);
    }
    return list;
}

bool DeviceSyncController::hasOtherDevices() const
{
    return isRunning() && m_service->hasOtherDevices();
}

QString DeviceSyncController::joiningCode() const
{
    if (!isRunning() || !m_service->isJoining()) {
        return {};
    }
    const QString code = m_service->joiningCode();
    return code.left(3) + QLatin1Char(' ') + code.mid(3);
}

int DeviceSyncController::joiningSecondsRemaining() const
{
    return isRunning() ? m_service->joiningSecondsRemaining() : 0;
}

bool DeviceSyncController::isAdding() const
{
    return isRunning() && m_service->isAdding();
}

int DeviceSyncController::receiveSecondsRemaining() const
{
    return isRunning() ? m_service->receiveModeSecondsRemaining() : 0;
}

void DeviceSyncController::setPairingMessage(const QString& message, bool isError)
{
    if (m_pairingMessage == message && m_pairingMessageIsError == isError) {
        return;
    }
    m_pairingMessage = message;
    m_pairingMessageIsError = isError;
    emit pairingMessageChanged();
}

void DeviceSyncController::startJoining()
{
    if (!isRunning()) {
        return;
    }
    Sync::PairingError error = Sync::PairingError::None;
    if (!m_service->startJoining(&error)) {
        setPairingMessage(error == Sync::PairingError::AlreadyGrouped
                              ? tr("This device is already paired with others. Add the new device from here "
                                   "instead: choose Add Device and type the code it shows.")
                              : tr("Pairing could not start."),
                          true);
        return;
    }
    setPairingMessage({}, false);
}

void DeviceSyncController::cancelJoining()
{
    if (isRunning()) {
        m_service->cancelJoining();
    }
    setPairingMessage({}, false);
}

bool DeviceSyncController::openNetworkSettings()
{
    return PlatformFeatures::openNetworkSettings();
}

void DeviceSyncController::addDevice(const QString& code, const QString& address)
{
    if (!isRunning()) {
        return;
    }
    const QString host = address.trimmed();
    const QHostAddress target(host);
    if (!host.isEmpty() && (target.protocol() != QAbstractSocket::IPv4Protocol
                            || target.isMulticast() || target == QHostAddress::Broadcast
                            || target == QHostAddress::AnyIPv4)) {
        setPairingMessage(QCoreApplication::translate("DeviceSyncSettings", "Enter an IPv4 address, like 192.168.1.20."), true);
        return;
    }
    if (isAdding()) {
        return;
    }
    if (!m_service->addDevice(code, target)) {
        setPairingMessage(tr("Enter the six-digit code shown on the other device."), true);
        return;
    }
    setPairingMessage(tr("Looking for the device…"), false);
}

bool DeviceSyncController::cancelAdding()
{
    if (isRunning() && !m_service->cancelAdding()) {
        return false;  // the pairing is finishing; its result follows
    }
    setPairingMessage({}, false);
    return true;
}

bool DeviceSyncController::canCancelAdding() const
{
    return isRunning() && m_service->canCancelAdding();
}

void DeviceSyncController::removeDevice(const QString& deviceIdHex)
{
    if (isRunning() && m_service->removeDevice(QByteArray::fromHex(deviceIdHex.toLatin1()))) {
        setPairingMessage({}, false);
    }
}

int DeviceSyncController::connectAnswerTimeoutMs()
{
    return 2 * Sync::SyncSession::kHandshakeTimeoutMs;
}

bool DeviceSyncController::connectToAddress(const QString& address)
{
    if (!isRunning()) {
        return false;
    }
    QString host = address.trimmed();
    quint16 port = Sync::kDefaultPort;
    const int colon = host.lastIndexOf(QLatin1Char(':'));
    if (colon > 0 && host.count(QLatin1Char(':')) == 1) {
        bool ok = false;
        const int parsed = host.mid(colon + 1).toInt(&ok);
        if (!ok || parsed <= 0 || parsed > 65535) {
            return false;
        }
        port = quint16(parsed);
        host.truncate(colon);
    }
    const QHostAddress parsedAddress(host);
    if (parsedAddress.isNull() || parsedAddress.protocol() != QAbstractSocket::IPv4Protocol) {
        return false;
    }
    m_service->connectToAddress(parsedAddress, port);
    return true;
}

void DeviceSyncController::setReceiveMinutes(int minutes)
{
    if (!isRunning()) {
        return;
    }
    if (minutes != 0 && !DeviceSyncSettingsManager::isValidReceiveMinutes(minutes)) {
        return;
    }
    m_receiveMinutes = minutes;
    m_service->setReceiveMode(minutes);
}

void DeviceSyncController::refresh()
{
    if (isRunning()) {
        m_service->refresh();
    }
}

void DeviceSyncController::browseReceivedFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(nullptr, tr("Select Folder for Received Pictures"),
                                                          receivedFolder());
    if (!dir.isEmpty()) {
        setReceivedFolder(dir);
    }
}

void DeviceSyncController::openReceivedFolder()
{
    const QString folder = receivedFolder();
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

void DeviceSyncController::populateSendMenu(QMenu* menu, std::function<void(const SendTarget&)> onChosen)
{
    auto fill = [this, menu, onChosen]() {
        menu->clear();
        auto addSettings = [this, menu] {
            menu->addSeparator();
            connect(menu->addAction(tr("Device Sync Settings…")), &QAction::triggered,
                    this, &DeviceSyncController::settingsRequested);
        };
        if (!isRunning()) {
            menu->addAction(isEnabled() ? tr("Device Sync could not start") : tr("Device Sync is off"))
                ->setEnabled(false);
            addSettings();
            return;
        }
        // A name may contain a menu mnemonic or be shared by multiple computers.
        const auto deviceLabel = [](QString name, const QString& fingerprint) {
            return QStringLiteral("%1 · %2").arg(name.replace(QLatin1Char('&'), QStringLiteral("&&")), fingerprint);
        };
        QList<Sync::DeviceInfo> own;
        for (const Sync::DeviceInfo& device : m_service->devices()) {
            if (!device.isSelf && device.online) {
                own.append(device);
            }
        }
        const QList<Sync::NearbyReceiver> nearby = m_service->nearbyReceivers();

        menu->addSection(tr("Paired Devices"));
        if (own.isEmpty()) {
            menu->addAction(m_service->hasOtherDevices() ? tr("No devices online") : tr("No paired devices"))
                ->setEnabled(false);
        }
        if (own.size() > 1) {
            QAction* all = menu->addAction(tr("Send to All My Online Devices"));
            all->setObjectName(QStringLiteral("deviceSyncSendAll"));
            connect(all, &QAction::triggered, menu, [onChosen] {
                onChosen({SendTarget::Kind::AllOwnDevices, {}, {}});
            });
        }
        for (const auto& device : own) {
            const SendTarget target{SendTarget::Kind::OwnDevice, QString::fromLatin1(device.deviceId.toHex()), device.name};
            QAction* action = menu->addAction(deviceLabel(device.name, device.fingerprint));
            connect(action, &QAction::triggered, menu, [onChosen, target] { onChosen(target); });
        }

        menu->addSection(tr("Nearby Devices"));
        if (nearby.isEmpty()) {
            menu->addAction(tr("No nearby devices are accepting images"))->setEnabled(false);
        }
        for (const Sync::NearbyReceiver& receiver : nearby) {
            const SendTarget target{SendTarget::Kind::Nearby, receiver.id, receiver.name};
            QAction* action = menu->addAction(deviceLabel(receiver.name, receiver.fingerprint));
            connect(action, &QAction::triggered, menu, [onChosen, target] { onChosen(target); });
        }
        addSettings();
    };
    fill();
    if (m_service) {
        // Discovery answers arrive while the menu is open; keep it current.
        connect(m_service, &Sync::SyncService::nearbyReceiversChanged, menu, fill);
        connect(m_service, &Sync::SyncService::devicesChanged, menu, fill);
    }
    refresh();
}

void DeviceSyncController::explainNotRunning()
{
    if (isEnabled()) {
        showToast(false, tr("Device Sync could not start"), m_startErrorMessage);
    } else {
        showToast(false, tr("Device Sync is off"), tr("Turn it on in Settings > Device Sync."));
    }
}

void DeviceSyncController::send(const SendTarget& target, const QImage& image)
{
    if (!isRunning()) {
        // Stopped after the menu was built: the caller is about to close as
        // if the picture went out, so say that it did not.
        explainNotRunning();
        return;
    }
    if (image.isNull()) {
        showToast(false, tr("The picture could not be prepared for sending."));
        return;
    }
    switch (target.kind) {
    case SendTarget::Kind::AllOwnDevices:
        if (m_service->sendToOwnDevices(image) == 0) {
            showToast(false, tr("No devices online"));
        }
        break;
    case SendTarget::Kind::OwnDevice:
        if (m_service->sendToOwnDevices(image, QByteArray::fromHex(target.id.toLatin1())) == 0) {
            showToast(false, tr("%1 is offline").arg(target.name));
        }
        break;
    case SendTarget::Kind::Nearby:
        if (!m_service->sendToNearby(target.id, image)) {
            showToast(false, tr("%1 is no longer receiving").arg(target.name));
        } else {
            showToast(true, tr("Waiting for %1 to accept…").arg(target.name));
        }
        break;
    }
}

void DeviceSyncController::sendClipboardToOwnDevices()
{
    if (!isRunning()) {
        explainNotRunning();
        return;
    }
    const QImage image = clipboardImage();
    if (image.isNull()) {
        showToast(false, tr("No picture on the clipboard"));
        return;
    }
    if (m_service->sendToOwnDevices(image) == 0) {
        showToast(false, tr("No devices online"),
                  tr("Make sure your other devices are on the same network with SnapTray running."));
    }
}

void DeviceSyncController::pasteLatestFromOwnDevice()
{
    if (m_latestFromOwnDevice.isNull()) {
        showToast(false, tr("Nothing received yet"));
        return;
    }
    copyToClipboard(m_latestFromOwnDevice, [this] { showToast(true, tr("Copied to clipboard")); });
}

void DeviceSyncController::setLastSendError(const QString& message)
{
    if (m_lastSendError == message)
        return;
    m_lastSendError = message;
    emit lastSendErrorChanged();
}

void DeviceSyncController::onSendCompleted(const QList<Sync::SendResult>& results)
{
    if (results.isEmpty())
        return;

    QStringList errors;
    for (const auto& result : results) {
        if (result.error != Sync::SendError::None)
            errors.append(sendErrorMessage(result.target, result.error));
    }
    const auto sent = results.size() - errors.size();
    const QString title = results.size() > 1
        ? tr("Sent to %1 of %2 devices").arg(sent).arg(results.size())
        : sent ? tr("Sent to %1").arg(results.first().target) : tr("Not sent");

    // Keep all failures readable in Settings without covering a user's next capture.
    errors.removeDuplicates();
    setLastSendError(errors.isEmpty() ? QString() : title + '\n' + errors.join('\n'));
    const auto level = errors.isEmpty() ? QmlToast::Level::Success
                     : sent ? QmlToast::Level::Warning : QmlToast::Level::Error;
    QmlToast::screenToast().showToast(level, title, errors.value(0));
}

QString DeviceSyncController::sendErrorMessage(const QString& target, Sync::SendError error)
{
    QString message;
    switch (error) {
    case Sync::SendError::Rejected: message = tr("%1 declined the picture.").arg(target); break;
    case Sync::SendError::Busy: message = tr("%1 is busy. Try again in a moment.").arg(target); break;
    case Sync::SendError::NotReceiving: message = tr("%1 is no longer receiving.").arg(target); break;
    case Sync::SendError::TooLarge: message = tr("The picture is too large to send."); break;
    case Sync::SendError::EncodingFailed: message = tr("The picture could not be prepared for sending."); break;
    case Sync::SendError::Timeout: message = tr("%1 did not answer in time.").arg(target); break;
    case Sync::SendError::ConnectionFailed:
        message = tr("Could not reach %1. Check that both devices are on the same network.").arg(target);
        break;
    case Sync::SendError::VerificationFailed:
        message = tr("Could not verify %1. If it was reset or reinstalled, pair it again.").arg(target);
        break;
    case Sync::SendError::None:
    case Sync::SendError::Failed: message = tr("The transfer to %1 failed.").arg(target); break;
    }
    return message;
}

// ---------------------------------------------------------------------------
// Pairing
// ---------------------------------------------------------------------------

void DeviceSyncController::onPairingFinished(bool success, const QString& name, Sync::PairingError error)
{
    if (success) {
        setPairingMessage(tr("Paired with %1.").arg(name), false);
        showToast(true, tr("Paired with %1").arg(name));
        return;
    }
    QString message;
    switch (error) {
    case Sync::PairingError::WrongCode: message = tr("The code did not match. Check it and try again."); break;
    case Sync::PairingError::NotFound:
        message = tr("No device is waiting to pair. On the other device choose Join My Devices, then try "
                     "again. Both devices must be on the same network.");
        break;
    case Sync::PairingError::Expired: message = tr("The code expired. Show a new one to try again."); break;
    case Sync::PairingError::TooManyAttempts:
        message = tr("Too many wrong codes. Show a new code to try again.");
        break;
    case Sync::PairingError::NetworkUnavailable: message = networkHelp(); break;
    case Sync::PairingError::StorageFailed:
        message = tr("SnapTray could not save the pairing. Check that SnapTray can write to its settings "
                     "folder, then try again.");
        break;
    case Sync::PairingError::AlreadyGrouped:
    case Sync::PairingError::Failed:
    case Sync::PairingError::None: message = tr("Pairing failed. Try again."); break;
    }
    setPairingMessage(message, true);
}

// ---------------------------------------------------------------------------
// Receiving
// ---------------------------------------------------------------------------

void DeviceSyncController::onImageReceived(const Sync::ReceivedImage& received)
{
    const Sync::ReceivedHandling handling = Sync::handlingFor(received, autoCopyToClipboard());
    if (received.fromOwnDevice) {
        m_latestFromOwnDevice = received.image;
        emit latestFromOwnDeviceChanged();
        recordInHistory(received.image);
        if (handling == Sync::ReceivedHandling::CopyToClipboard) {
            copyToClipboard(received.image, [this, sender = received.senderName] {
                showToast(true, tr("From %1").arg(sender), tr("The picture is on your clipboard."));
            });
        } else {
            showReceivedCard(received.image, received.senderName, {}, true);
        }
        return;
    }
    const QString path = saveReceivedImage(received);
    if (path.isEmpty()) {
        showToast(false, tr("Could not save the picture"),
                  tr("Check the folder in Settings > Device Sync."));
    }
    showReceivedCard(received.image, received.senderName, path, false);
}

QString DeviceSyncController::saveReceivedImage(const Sync::ReceivedImage& received)
{
    const QString folder = receivedFolder();
    if (!QDir().mkpath(folder)) {
        qWarning() << "DeviceSync: cannot create the folder for received pictures" << folder;
        return {};
    }
    const QString base = QStringLiteral("SnapTray %1 %2")
                             .arg(Sync::fileSafeName(received.senderName),
                                  QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm.ss")));
    const QString path = Sync::uniqueFilePath(folder, base, QStringLiteral("png"));
    if (path.isEmpty()) {
        qWarning() << "DeviceSync: no free file name for a received picture in" << folder;
        return {};
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(received.png) != received.png.size() || !file.commit()) {
        qWarning() << "DeviceSync: cannot save a received picture as" << path << file.errorString();
        return {};
    }
    return path;
}

void DeviceSyncController::recordInHistory(const QImage& image)
{
    const AnnotationLayer emptyAnnotations;
    CaptureSessionWriteRequest request;
    request.id = HistoryStore::newEntryId(request.createdAt);
    request.canvasImage = image;
    request.resultImage = image;
    request.selectionRect = QRect(QPoint(), image.size());
    request.annotationsJson = serializeAnnotationLayer(emptyAnnotations);
    request.devicePixelRatio = 1.0;
    request.canvasLogicalSize = image.size();
    request.maxEntries = PinWindowSettingsManager::instance().loadMaxCacheFiles();
    HistoryRecorder::instance().submitCaptureSession(std::move(request));
}

void DeviceSyncController::copyToClipboard(const QImage& image, std::function<void()> onCopied)
{
    // Success is announced only once the copy has happened, so a failure is
    // never preceded by a message saying it worked.
    PlatformFeatures::instance().copyImageToClipboardForGuiAsync(
        image, this, [this, onCopied = std::move(onCopied)](PlatformFeatures::ClipboardCopyResult result) {
            if (result == PlatformFeatures::ClipboardCopyResult::Success) {
                if (onCopied) {
                    onCopied();
                }
            } else if (result != PlatformFeatures::ClipboardCopyResult::Superseded) {
                showToast(false, PlatformFeatures::clipboardErrorMessage(result));
            }
        });
}

bool DeviceSyncController::pinImage(const QImage& image)
{
    if (!m_pinWindowManager || image.isNull()) {
        return false;
    }
    QScreen* screen = targetScreen();
    if (!screen) {
        return false;
    }
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(screen->devicePixelRatio());
    const QSize logical = pixmap.deviceIndependentSize().toSize();
    const QPoint position = screen->availableGeometry().center() - QPoint(logical.width() / 2, logical.height() / 2);
    return !pixmap.isNull() && m_pinWindowManager->createPinWindow(pixmap, position);
}

QPointer<QmlDialog> DeviceSyncController::showCard(DeviceSyncCardViewModel* viewModel, bool centered, bool activate)
{
    auto* dialog = new QmlDialog(QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/DeviceSyncCard.qml")), viewModel,
                                 QStringLiteral("viewModel"), this);
    dialog->setActivatesOnShow(activate);
    viewModel->setParent(dialog);
    const QString imageId = viewModel->imageSource().section(QLatin1Char('/'), -1);
    connect(dialog, &QmlDialog::closed, dialog, [dialog, imageId] {
        DialogImageProvider::removeImage(imageId);
        dialog->deleteLater();
    });
    QScreen* screen = targetScreen();
    if (centered || !screen) {
        dialog->showCenteredOnScreen(screen);
    } else {
        const QRect area = screen->availableGeometry();
        dialog->showAt(area.bottomRight() - QPoint(DeviceSyncCardViewModel::kCardWidth + kCardMargin, kCardEstimatedHeight + kCardMargin));
    }
    return dialog;
}

void DeviceSyncController::showReceivedCard(const QImage& image, const QString& sender, const QString& savedPath,
                                            bool fromOwnDevice)
{
    const bool unsaved = !fromOwnDevice && savedPath.isEmpty();
    if (m_receivedCard && m_receivedCardUnsaved) {
        // Keep every unsaved picture, but coalesce replaceable notices.
        if (!m_waitingCards.isEmpty()) {
            const auto& last = m_waitingCards.constLast();
            if (last.fromOwnDevice || !last.savedPath.isEmpty()) m_waitingCards.removeLast();
        }
        m_waitingCards.append(ReceivedCard{image, sender, savedPath, fromOwnDevice});
        return;
    }
    if (m_receivedCard) {
        m_receivedCard->close();
    }
    const QString imageId = QStringLiteral("device-sync-%1").arg(++m_cardSerial);
    DialogImageProvider::setImage(imageId, image);
    const QString message = fromOwnDevice
        ? tr("%1 × %2 from your device").arg(image.width()).arg(image.height())
        : (savedPath.isEmpty() ? tr("%1 × %2").arg(image.width()).arg(image.height())
                               : tr("Saved to %1").arg(QDir::toNativeSeparators(QFileInfo(savedPath).fileName())));
    auto* viewModel = new DeviceSyncCardViewModel(QStringLiteral("received"), tr("From %1").arg(sender), message,
                                                  QStringLiteral("image://dialog/") + imageId,
                                                  !savedPath.isEmpty());
    // A received picture is a notice that must not interrupt typing.
    QPointer<QmlDialog> dialog = showCard(viewModel, false, false);
    m_receivedCard = dialog;
    m_receivedCardUnsaved = unsaved;
    connect(dialog, &QmlDialog::closed, this, [this, dialog] {
        if (m_receivedCard != dialog) return;
        m_receivedCard.clear();
        m_receivedCardUnsaved = false;
        if (!m_waitingCards.isEmpty()) {
            const auto next = m_waitingCards.takeFirst();
            showReceivedCard(next.image, next.sender, next.savedPath, next.fromOwnDevice);
        }
    });
    connect(viewModel, &DeviceSyncCardViewModel::actionRequested, this,
            [this, dialog, image, savedPath](const QString& action) {
                if (action == QLatin1String("copy")) {
                    m_copyReceived(image, [this, dialog] {
                        showToast(true, tr("Copied to clipboard"));
                        if (dialog && dialog == m_receivedCard) dialog->close();
                    });
                    return;
                } else if (action == QLatin1String("pin")) {
                    if (!pinImage(image)) return;
                } else if (action == QLatin1String("open") && !savedPath.isEmpty()) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(savedPath));
                } else if (action == QLatin1String("reveal") && !savedPath.isEmpty()) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(savedPath).absolutePath()));
                }
                if (dialog) {
                    dialog->close();
                }
            });
    if (unsaved) {
        // It could not be saved, so this card is the only copy: it stays
        // until the user copies, pins or closes it.
        return;
    }
    QTimer::singleShot(kReceivedCardLifetimeMs, dialog, [dialog] {
        if (dialog) {
            dialog->close();
        }
    });
}

void DeviceSyncController::onIncomingRequest(const Sync::IncomingRequest& request)
{
    showRequestCard(request);
}

void DeviceSyncController::showRequestCard(const Sync::IncomingRequest& request)
{
    if (m_requestCard) {
        m_requestCard->close();
    }
    const QString imageId = QStringLiteral("device-sync-%1").arg(++m_cardSerial);
    if (!request.thumbnail.isNull()) DialogImageProvider::setImage(imageId, request.thumbnail);
    const QString title = tr("%1 · %2 wants to send you a picture").arg(request.senderName, request.fingerprint);
    const QString message = tr("%1 × %2 · %3")
                                .arg(request.dimensions.width())
                                .arg(request.dimensions.height())
                                .arg(QLocale().formattedDataSize(request.size));
    auto* viewModel = new DeviceSyncCardViewModel(QStringLiteral("request"), title, message,
                                                  request.thumbnail.isNull() ? QString()
                                                                             : QStringLiteral("image://dialog/") + imageId,
                                                  false);
    // A request is centred so it is seen, but never takes keyboard focus: it
    // can come from a stranger while you are typing, and a key press must not
    // answer it. It is answered with the mouse, or times out.
    QPointer<QmlDialog> dialog = showCard(viewModel, true, false);
    m_requestCard = dialog;
    m_requestCardId = request.id;
    const QString requestId = request.id;
    connect(viewModel, &DeviceSyncCardViewModel::actionRequested, this,
            [this, dialog, requestId](const QString& action) {
                if (m_service) {
                    m_service->respondToIncoming(requestId, action == QLatin1String("accept"));
                }
                m_requestCardId.clear();
                if (dialog) {
                    dialog->close();
                }
            });
    // Closing the card any other way (Esc, window close) declines.
    connect(dialog, &QmlDialog::closed, this, [this, requestId] {
        if (m_requestCardId == requestId && m_service) {
            m_service->respondToIncoming(requestId, false);
            m_requestCardId.clear();
        }
    });
}

void DeviceSyncController::closeRequestCard(const QString& requestId)
{
    if (m_requestCardId == requestId && m_requestCard) {
        m_requestCardId.clear();
        m_requestCard->close();
    }
}

QString DeviceSyncController::networkHelp()
{
    return tr("Automatic discovery is limited. Check local network access or pair using an IP address.");
}

void DeviceSyncController::showToast(bool success, const QString& title, const QString& message)
{
    QmlToast::screenToast().showToast(success ? QmlToast::Level::Success : QmlToast::Level::Error, title, message);
}

} // namespace SnapTray
