#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
#include "qml/FFmpegSetup.h"
#endif
#include "video/IVideoTranscoder.h"
#include "MainApplication.h"

#include "CaptureManager.h"
#include "region/CapturePerfRecorder.h"
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
#include "WindowScrollCapture.h"
#endif
#include "PinWindow.h"
#include "PinWindowManager.h"
#include "SnapTrayApplication.h"
#include "PlatformFeatures.h"
#include "RecordingManager.h"
#include "recording/ScreenSourceService.h"
#include "ScreenCanvasManager.h"
#include "qml/QmlDialog.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/QmlHistoryWindow.h"
#include "qml/ScreenPickerViewModel.h"
#include "qml/RecordingRecoveryViewModel.h"
#include "qml/QuickSaveAction.h"
#include "qml/QmlRecordingAreaSelector.h"
#include "qml/QmlSettingsWindow.h"
#include "qml/SettingsBackend.h"
#include "settings/DeviceSyncSettingsManager.h"
#include "sync/DeviceSyncController.h"
#include "pinwindow/PinWindowPlacement.h"
#include "platform/PreviousAppFocus.h"
#include "ImageColorSpaceHelper.h"
#include "cli/IPCProtocol.h"
#include "cli/CLIResult.h"
#include "cli/commands/GuiCommand.h"
#include "hotkey/HotkeyManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "qml/QmlToast.h"
#include "qml/RecordingPreviewBackend.h"
#include "recording/WindowTimelineSidecar.h"
#include "recording/CursorTimeline.h"
#include "recording/KeyTimeline.h"
#include "recording/AudioTracks.h"
#include "recording/RecordingProject.h"
#include "recording/RecordingSession.h"
#include "settings/RecordingSettingsManager.h"
#include "ui/TrayRecordingIndicator.h"
#include "ui/TrayTooltipFormatter.h"
#include "update/InstallSourceDetector.h"
#include "update/UpdateCoordinator.h"
#include "utils/CoordinateHelper.h"
#include "utils/TextLayoutUtils.h"
#ifdef Q_OS_MACOS
#include "platform/MacTrayActivationGuard.h"
#include "platform/MacTrayAccessibility.h"
#endif

#include <QBuffer>
#include <QFile>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QApplication>
#include <QQuickItem>
#include <QScreen>
#include <QTimer>
#include <QDebug>
#include <QClipboard>
#include <QDir>
#include <QMimeData>
#include <QFileDialog>
#include <QStandardPaths>
#include <QFileInfo>
#include <QMessageBox>
#include <QLocale>
#include <QImageReader>
#include <QFutureWatcher>
#include <QPainter>
#include <QFont>
#include <QFontMetrics>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>
#include <utility>

namespace {

SnapTray::TrayRecordingStatus trayRecordingStatusForState(RecordingManager::State state)
{
    using State = RecordingManager::State;
    using Status = SnapTray::TrayRecordingStatus;
    switch (state) {
    case State::Preparing: return Status::Preparing;
    case State::Countdown: return Status::Countdown;
    case State::Recording: return Status::Recording;
    case State::Paused: return Status::Paused;
    case State::Encoding: return Status::Finalizing;
    case State::Idle:
    case State::Previewing:
        return Status::Idle;
    }
    return Status::Idle;
}

constexpr qint64 kTrayElapsedResolutionMs = 1000;
// Recording hotkeys repeated faster than this are treated as one press.
// Text pixmap rendering constants (for paste-as-text feature)
constexpr int kMaxTextPixmapWidth = 800;
constexpr int kMaxTextPixmapHeight = 600;
constexpr int kTextPixmapPadding = 16;
const QColor kStickyNoteBackground{255, 255, 240};  // Light yellow
const QColor kTextAnnotationForeground{40, 40, 40}; // Dark gray text

// Toast timeout
constexpr int kUIToastTimeout = 2000;

bool isBlockingUpdateRecordingState(RecordingManager::State state)
{
    switch (state) {
    case RecordingManager::State::Recording:
    case RecordingManager::State::Paused:
    case RecordingManager::State::Encoding:
    case RecordingManager::State::Previewing:
        return true;
    case RecordingManager::State::Idle:
    case RecordingManager::State::Preparing:
    case RecordingManager::State::Countdown:
        return false;
    }

    return false;
}

QString hotkeyDisplayText(const SnapTray::HotkeyConfig& config, const QString& fallbackText)
{
    const QString displayHotkey = SnapTray::HotkeyManager::formatKeySequence(config.keySequence);
    switch (config.status) {
    case SnapTray::HotkeyStatus::Registered:
        return displayHotkey.isEmpty() ? fallbackText : displayHotkey;
    case SnapTray::HotkeyStatus::Failed:
        return displayHotkey.isEmpty()
            ? fallbackText
            : QCoreApplication::translate("MainApplication", "%1 unavailable").arg(displayHotkey);
    case SnapTray::HotkeyStatus::Disabled:
        return QCoreApplication::translate("MainApplication", "Disabled");
    case SnapTray::HotkeyStatus::Unset:
        return fallbackText;
    }

    return fallbackText;
}

QString hotkeyDisplayTextOrFallback(SnapTray::HotkeyAction action, const QString& fallbackText)
{
    return hotkeyDisplayText(SnapTray::HotkeyManager::instance().getConfig(action), fallbackText);
}
}

MainApplication::MainApplication(QObject* parent)
    : QObject(parent)
    , m_trayIcon(nullptr)
    , m_trayMenu(nullptr)
    , m_captureManager(nullptr)
    , m_pinWindowManager(nullptr)
    , m_screenCanvasManager(nullptr)
    , m_recordingManager(nullptr)
    , m_regionCaptureAction(nullptr)
    , m_screenCanvasAction(nullptr)
    , m_pasteAction(nullptr)
    , m_pinFromImageAction(nullptr)
    , m_historyAction(nullptr)
    , m_togglePinsVisibilityAction(nullptr)
    , m_closeAllPinsAction(nullptr)
    , m_fullScreenRecordingAction(nullptr)
    , m_checkForUpdatesAction(nullptr)
    , m_screenPickerDialog(nullptr)
    , m_screenPickerViewModel(nullptr)
{
    m_historyReplayStarter = [this](const QString& entryId) {
        return m_captureManager && m_captureManager->startHistoryReplay(entryId);
    };
}

MainApplication::~MainApplication()
{
    UpdateCoordinator::setShutdownHooks(UpdateCoordinator::ShutdownGuardFn(),
                                        UpdateCoordinator::ShutdownRequestFn());

    // Shutdown hotkey manager to unregister all hotkeys before destruction
    SnapTray::HotkeyManager::instance().shutdown();
    SnapTray::DeviceSyncController::instance().shutdown();
    SnapTray::SettingsBackend::registerDeviceSync(nullptr);

#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    delete m_scrollCapture;
#endif
    closeScreenPicker();
    delete m_trayMenu;
}

void MainApplication::activate()
{
    if (m_trayIcon) {
        m_trayIcon->showMessage(
            QStringLiteral("SnapTray"),
            tr("SnapTray is already running"),
            QSystemTrayIcon::Information,
            kUIToastTimeout);
    }
}

namespace {

// Answer a waiting CLI. If the answer cannot be sent (too large, socket
// error), drop the connection so the CLI exits with an error instead of
// waiting forever.
void sendCLIResponse(QLocalSocket* socket, const SnapTray::CLI::IPCResponse& response)
{
    if (!socket) {
        return;
    }
    if (!SnapTray::CLI::IPCProtocol::writeResponse(socket, response)) {
        qWarning() << "CLI: Failed to send the command result";
        socket->disconnectFromServer();
    }
}

} // namespace

void MainApplication::handleCLICommand(const QByteArray& commandData, QLocalSocket* replySocket)
{
    using namespace SnapTray::CLI;

    IPCMessage msg = IPCMessage::fromJson(commandData);
    qDebug() << "CLI command received:" << msg.command;
    qDebug() << "  captureManager->isActive():" << m_captureManager->isActive();
    qDebug() << "  screenCanvasManager->isActive():" << m_screenCanvasManager->isActive();
    qDebug() << "  recordingManager->isActive():" << m_recordingManager->isActive();
    qDebug() << "  screenPickerDialog active:" << static_cast<bool>(m_screenPickerDialog);

    if (msg.command == IPCProtocol::kDismissCaptureCard) {
        m_captureManager->dismissPostCaptureCard();
        IPCResponse response;
        response.success = true;
        sendCLIResponse(replySocket, response);
        return;
    }

    // CLI commands should preempt existing capture mode
    // This ensures CLI commands work reliably even if RegionSelector is stuck
    if (msg.command != "gui" && m_captureManager->isActive()) {
        qDebug() << "CLI: Cancelling active capture to process new command";
        m_captureManager->cancelCapture();
    }

    // A full screen capture that already grabbed the screen is still copying or
    // saving and cannot be cancelled. Run the command once it finishes.
    if (m_captureManager->isFullScreenCaptureInProgress()) {
        qDebug() << "CLI: Deferring command until full screen capture finishes";
        m_deferredCLICommands.append({commandData, replySocket});
        return;
    }

    if (msg.command == "gui") {
        handleGuiCLICommand(msg.options, replySocket);
    }
    else if (msg.command == "canvas") {
        onScreenCanvas();
    }
    else if (msg.command == "pin") {
        std::optional<QPoint> position;
        if (msg.options.contains("x") && msg.options.contains("y")) {
            position = QPoint(msg.options["x"].toInt(), msg.options["y"].toInt());
        }
        if (msg.options["clipboard"].toBool()) {
            pinFromClipboard(position);
        }
        else if (msg.options.contains("file")) {
            loadImageForPin(msg.options["file"].toString(), position);
        }
    }
    else if (msg.command == "config") {
        onSettings();
    }
    else {
        qWarning() << "Unknown CLI command:" << msg.command;
    }
}

void MainApplication::runDeferredCLICommands()
{
    const QList<DeferredCLICommand> commands = std::exchange(m_deferredCLICommands, {});
    for (const DeferredCLICommand& command : commands) {
        handleCLICommand(command.data, command.replySocket);
    }
}

void MainApplication::handleGuiCLICommand(const QJsonObject& options, QLocalSocket* replySocket)
{
    using SnapTray::CLI::GuiCommand;

    const int delay = options[GuiCommand::kOptionDelay].toInt();
    const bool scripted = options.contains(GuiCommand::kOptionWaitResult)
        || options.contains(GuiCommand::kOptionInitialRegion)
        || options.contains(GuiCommand::kOptionAcceptOnSelect);

    if (!scripted) {
        // Plain `snaptray gui`: unchanged fire-and-forget behavior.
        if (delay > 0) {
            QTimer::singleShot(delay, this, &MainApplication::onRegionCapture);
        }
        else {
            onRegionCapture();
        }
        return;
    }

    const bool waitResult = options[GuiCommand::kOptionWaitResult].toBool();
    const QPointer<QLocalSocket> reply(waitResult ? replySocket : nullptr);
    if (waitResult && !reply) {
        return; // The CLI already went away; nobody wants this capture.
    }

    if (delay > 0) {
        QTimer::singleShot(delay, this, [this, options, reply, waitResult]() {
            if (waitResult && !reply) {
                return; // The CLI exited during the delay.
            }
            startScriptedGuiCapture(options, reply);
        });
    }
    else {
        startScriptedGuiCapture(options, reply);
    }
}

void MainApplication::startScriptedGuiCapture(const QJsonObject& options, QLocalSocket* replySocket)
{
    using SnapTray::CLI::GuiCommand;
    using SnapTray::CLI::IPCResponse;

    auto fail = [replySocket](const QString& reason) {
        qDebug() << "CLI gui:" << reason;
        IPCResponse response;
        response.code = static_cast<int>(SnapTray::CLI::CLIResult::Code::GeneralError);
        response.error = reason;
        sendCLIResponse(replySocket, response);
    };

    if (m_scriptedGuiReply) {
        fail(QStringLiteral("Another scripted capture is already waiting"));
        return;
    }
    if (m_captureManager->isActive()) {
        fail(QStringLiteral("A capture is already in progress"));
        return;
    }
    if (!canStartRegionCapture()) {
        fail(QStringLiteral("Capture is unavailable while recording or Screen Canvas is active"));
        return;
    }

    const QJsonObject region = options[GuiCommand::kOptionInitialRegion].toObject();
    CaptureManager::ScriptedCaptureOptions captureOptions;
    captureOptions.initialGlobalRegion = QRect(region[GuiCommand::kResultX].toInt(),
                                               region[GuiCommand::kResultY].toInt(),
                                               region[GuiCommand::kResultWidth].toInt(),
                                               region[GuiCommand::kResultHeight].toInt());
    captureOptions.acceptOnSelect = options[GuiCommand::kOptionAcceptOnSelect].toBool();
    captureOptions.reportResult = replySocket != nullptr;
    captureOptions.pinResult =
        !captureOptions.reportResult || options[GuiCommand::kOptionPin].toBool();

    if (!m_captureManager->startScriptedRegionCapture(captureOptions)) {
        fail(QStringLiteral("Failed to start region capture"));
        return;
    }

    m_scriptedGuiReply = replySocket;
    m_scriptedGuiWantsImage = options[GuiCommand::kOptionWantImage].toBool();
}

void MainApplication::replyToScriptedGui(int code, const QString& error)
{
    SnapTray::CLI::IPCResponse response;
    response.code = code;
    response.error = error;
    sendCLIResponse(std::exchange(m_scriptedGuiReply, nullptr), response);
}

void MainApplication::onScriptedCaptureFinished(const QPixmap& screenshot, const QRect& globalRect)
{
    using SnapTray::CLI::GuiCommand;

    QLocalSocket* reply = std::exchange(m_scriptedGuiReply, nullptr);
    if (!reply) {
        return;
    }

    SnapTray::CLI::IPCResponse response;
    response.success = true;
    response.code = static_cast<int>(SnapTray::CLI::CLIResult::Code::Success);
    QScreen* screen = QGuiApplication::screenAt(globalRect.center());
    response.result = {
        {GuiCommand::kResultX, globalRect.x()},
        {GuiCommand::kResultY, globalRect.y()},
        {GuiCommand::kResultWidth, globalRect.width()},
        {GuiCommand::kResultHeight, globalRect.height()},
        {GuiCommand::kResultScreen, static_cast<int>(QGuiApplication::screens().indexOf(screen))},
        {GuiCommand::kResultDevicePixelRatio, screenshot.devicePixelRatio()},
    };

    if (m_scriptedGuiWantsImage) {
        QBuffer buffer(&response.data);
        if (!buffer.open(QIODevice::WriteOnly) || !screenshot.toImage().save(&buffer, "PNG")) {
            response = {};
            response.code = static_cast<int>(SnapTray::CLI::CLIResult::Code::GeneralError);
            response.error = QStringLiteral("Failed to encode the capture");
        }
    }

    sendCLIResponse(reply, response);
}

void MainApplication::initialize()
{
    SnapTray::PreviousAppFocus::trackLastUsedApp();

    // Create pin window manager first (needed by capture manager)
    m_pinWindowManager = new PinWindowManager(this);
    if (auto* app = dynamic_cast<SnapTrayApplication*>(qApp)) {
        app->setPinWindowManager(m_pinWindowManager);
    }

    // Create capture manager
    m_captureManager = new CaptureManager(m_pinWindowManager, this);

    // Device Sync stays closed (no sockets) unless turned on in Settings.
    auto& deviceSync = SnapTray::DeviceSyncController::instance();
    deviceSync.setPinWindowManager(m_pinWindowManager);
    SnapTray::SettingsBackend::registerDeviceSync(&deviceSync);
    connect(&deviceSync, &SnapTray::DeviceSyncController::settingsRequested, this, [this] {
        // Let the user pair without losing the selection behind the topmost capture surface.
        m_captureManager->setRegionPausedForSettings(true);
        showDeviceSyncSettings();
        if (!m_settingsWindow || !m_settingsWindow->isVisible()) {
            m_captureManager->setRegionPausedForSettings(false);
        }
    }, Qt::QueuedConnection);
    deviceSync.initialize();

    connect(m_captureManager, &CaptureManager::fullScreenCaptureFinished,
            this, &MainApplication::runDeferredCLICommands, Qt::QueuedConnection);
    connect(m_captureManager, &CaptureManager::scriptedCaptureFinished,
            this, &MainApplication::onScriptedCaptureFinished);
    connect(m_captureManager, &CaptureManager::scriptedCaptureCancelled, this, [this]() {
        replyToScriptedGui(static_cast<int>(SnapTray::CLI::CLIResult::Code::Cancelled),
                           QStringLiteral("Capture cancelled"));
    });

    // Create screen canvas manager
    m_screenCanvasManager = new ScreenCanvasManager(this);

    // Create recording manager
    m_recordingManager = new RecordingManager(this);
    if (auto* app = dynamic_cast<SnapTrayApplication*>(qApp)) {
        app->setRecordingManager(m_recordingManager);
    }
    // Projects (#191) not changed for the chosen number of days.
    SnapTray::RecordingProjects::removeOlderThan(RecordingSettingsManager::instance().projectCleanupDays());

    // Connect recording signals
    connect(m_recordingManager, &RecordingManager::recordingStopped,
        this, [](const QString& path) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Success,
                MainApplication::tr("Recording Saved"),
                MainApplication::tr("Saved to: %1").arg(path));
        });

    // Quick mode (#193): the chosen action once the file is saved.
    connect(m_recordingManager, &RecordingManager::quickRecordingSaved,
        this, [](const QString& path) {
            const int action = RecordingSettingsManager::instance().quickSaveAction();
            if (!SnapTray::QuickSaveAction::apply(action, path)) return;
            if (action == RecordingSettingsManager::QuickSaveCopyFile) {
                SnapTray::QmlToast::screenToast().showToast(
                    SnapTray::QmlToast::Level::Success,
                    MainApplication::tr("Recording Copied"),
                    MainApplication::tr("Saved to %1 and copied: paste it into a chat or folder.").arg(path));
            }
        });

    connect(m_recordingManager, &RecordingManager::recordingError,
        this, [](const QString& error) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Error,
                MainApplication::tr("Recording Error"),
                error, 5000);
        });
    connect(m_recordingManager, &RecordingManager::recordingWarning,
        this, &MainApplication::showRecordingWarning);

    // Connect screenshot save signals from CaptureManager
    connect(m_captureManager, &CaptureManager::saveCompleted,
        this, [](const QPixmap&, const QString& path) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Success,
                MainApplication::tr("Screenshot Saved"),
                MainApplication::tr("Saved to: %1").arg(path));
        });
    connect(m_captureManager, &CaptureManager::saveFailed,
        this, [](const QString& path, const QString& error) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Error,
                MainApplication::tr("Screenshot Save Failed"),
                MainApplication::tr("%1\n%2").arg(error).arg(path), 5000);
        });
    connect(m_captureManager, &CaptureManager::copyCompleted,
        this, [](const QPixmap&) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Success,
                MainApplication::tr("Screenshot Copied"),
                MainApplication::tr("Copied to clipboard"));
        });
    connect(m_captureManager, &CaptureManager::copyFailed,
        this, [](const QString& message) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Error,
                message,
                QString(), 5000);
        });

    // Connect screenshot save signals from PinWindowManager
    connect(m_pinWindowManager, &PinWindowManager::saveCompleted,
        this, [](const QPixmap&, const QString& path) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Success,
                MainApplication::tr("Screenshot Saved"),
                MainApplication::tr("Saved to: %1").arg(path));
        });
    connect(m_pinWindowManager, &PinWindowManager::saveFailed,
        this, [](const QString& path, const QString& error) {
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Error,
                MainApplication::tr("Screenshot Save Failed"),
                MainApplication::tr("%1\n%2").arg(error).arg(path), 5000);
        });

    // Connect preview request signal
    connect(m_recordingManager, &RecordingManager::previewRequested,
        this, &MainApplication::showRecordingPreview);

    connect(m_recordingManager, &RecordingManager::stateChanged,
        this, [this](RecordingManager::State state) {
            if (state == RecordingManager::State::Idle) {
                QTimer::singleShot(0, m_recordingManager, &RecordingManager::prewarmRecordingControls);
            }

            updateRecordingActionText();
            updateTrayRecordingIndicator();
            if (!holdsRecordingWarnings()) {
                flushHeldRecordingWarnings();
            }
        });
    connect(m_recordingManager, &RecordingManager::durationChanged,
        this, &MainApplication::onRecordingDurationChanged);
    connect(m_recordingManager, &RecordingManager::audioStatusChanged,
        this, &MainApplication::updateTrayToolTip);
    connect(m_recordingManager, &RecordingManager::captureStatusChanged, this, &MainApplication::updateTrayRecordingIndicator);
    connect(m_recordingManager, &RecordingManager::droppingFramesChanged,
        this, &MainApplication::updateTrayToolTip);
    connect(m_recordingManager, &RecordingManager::lowDiskSpaceChanged,
        this, &MainApplication::updateTrayToolTip);
    connect(m_recordingManager, &RecordingManager::diagnosticsAvailable,
        this, &MainApplication::updateRecordingActionText);
    connect(m_recordingManager, &RecordingManager::recoveryKept, this, [this](const QString& path) {
        if (!m_recoverablePaths.contains(path)) m_recoverablePaths.append(path);
        updateRecoveryAction();
    });
    connect(m_recordingManager, &RecordingManager::recoveriesFound, this,
        [this](const QList<SnapTray::RecordingSession::Recoverable>& found) {
            m_recoverablePaths.clear();
            int recoverable = 0;
            bool timedOut = false;
            bool unavailable = false;
            for (const auto& item : found) {
                m_recoverablePaths.append(item.info.videoPath);
                if (item.decodable) ++recoverable;
                timedOut |= item.probeTimedOut;
                unavailable |= item.probeUnavailable;
            }
            updateRecoveryAction();
            if (unavailable && !recoverable && !m_recoveryDialog) {
                showRecordingWarning(tr("Choose Recover Recordings in the tray menu to set up FFmpeg "
                                        "and check unsaved recordings."));
            } else if (timedOut && !recoverable && !m_recoveryDialog) {
                showRecordingWarning(tr("Checking unsaved recordings timed out. "
                                        "Choose Recover Recordings in the tray menu to try again."));
            } else if (recoverable > 0) {
                // The tray item counts every entry, including ones that can
                // only be discarded; the notice says both when they differ (#210).
                const int total = int(found.size());
                const QString message = recoverable == total
                    ? tr("SnapTray found %1 recording(s) that were not saved. Recover them from the tray menu.")
                          .arg(total)
                    : tr("SnapTray found %1 recording session(s) needing attention; %2 can be recovered from the tray menu.")
                          .arg(total)
                          .arg(recoverable);
                SnapTray::QmlToast::screenToast().showToast(
                    SnapTray::QmlToast::Level::Info,
                    recoverable == total ? tr("Unsaved Recordings Found") : tr("Recording Sessions Found"),
                    message, 8000);
            }
        });

    // Create system tray icon
    m_trayBasePixmap = PlatformFeatures::instance().createTrayPixmap();
    m_trayIcon = new QSystemTrayIcon(QIcon(m_trayBasePixmap), this);

    // Create context menu
    m_trayMenu = new QMenu();

    m_regionCaptureAction = m_trayMenu->addAction(tr("Region Capture"));
    connect(m_regionCaptureAction, &QAction::triggered, this, &MainApplication::onRegionCapture);

    m_fullScreenCaptureAction = m_trayMenu->addAction(tr("Full Screen Capture"));
    connect(m_fullScreenCaptureAction, &QAction::triggered,
            this, &MainApplication::onFullScreenCapture);

#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    m_scrollCapture = new SnapTray::WindowScrollCapture(m_pinWindowManager, this);
    m_scrollCaptureAction = m_trayMenu->addAction(QString());
    connect(m_scrollCaptureAction, &QAction::triggered, this, &MainApplication::onScrollCapture);
    connect(m_scrollCapture, &SnapTray::WindowScrollCapture::activeChanged,
            this, &MainApplication::updateTrayMenuHotkeyText);
#endif

    // Delayed Capture: pick a countdown, interact with the screen, then capture.
    m_delayedCaptureMenu = m_trayMenu->addMenu(tr("Delayed Capture"));
    auto* delayedCaptureGroup = new QActionGroup(m_delayedCaptureMenu);
    delayedCaptureGroup->setExclusive(true);
    for (int seconds : RegionCaptureSettingsManager::kDelayedCapturePresetSeconds) {
        QAction* presetAction = m_delayedCaptureMenu->addAction(
            tr("%n seconds", nullptr, seconds));
        presetAction->setCheckable(true);
        presetAction->setData(seconds);
        delayedCaptureGroup->addAction(presetAction);
        connect(presetAction, &QAction::triggered, this, [this, seconds]() {
            startDelayedCapture(seconds);
        });
        m_delayedCapturePresetActions.append(presetAction);
    }
    m_cancelDelayedCaptureAction = m_trayMenu->addAction(tr("Cancel Delayed Capture"));
    m_cancelDelayedCaptureAction->setVisible(false);
    connect(m_cancelDelayedCaptureAction, &QAction::triggered,
            this, &MainApplication::onCancelDelayedCapture);
    connect(m_captureManager, &CaptureManager::delayedCaptureStateChanged,
            this, &MainApplication::onDelayedCaptureStateChanged);
    updateDelayedCaptureMenu();

    if (PlatformFeatures::instance().capabilities().supportsRecording) {
        m_fullScreenRecordingAction = m_trayMenu->addAction(tr("Record Screen"));
        connect(m_fullScreenRecordingAction,
                &QAction::triggered,
                this,
                &MainApplication::onFullScreenRecording);
        m_pauseRecordingAction = m_trayMenu->addAction(QCoreApplication::translate("RecordingControlBar", "Pause Recording"));
        m_pauseRecordingAction->setVisible(false);
        connect(m_pauseRecordingAction, &QAction::triggered, this, [this] {
            if (m_recordingManager) m_recordingManager->togglePause();
        });
        // Recordings an earlier run left behind (crash, power loss, quit with
        // an unsaved preview). Shown only when there is something to offer.
        m_recoverRecordingsAction = m_trayMenu->addAction(tr("Recover Recordings..."));
        m_recoverRecordingsAction->setVisible(false);
        connect(m_recoverRecordingsAction, &QAction::triggered, this, &MainApplication::showRecoveryDialog);
        // Local diagnostics for the last recording; only copied when the user asks.
        m_copyRecordingDiagnosticsAction = m_trayMenu->addAction(tr("Copy Recording Diagnostics"));
        m_copyRecordingDiagnosticsAction->setVisible(false);
        connect(m_copyRecordingDiagnosticsAction, &QAction::triggered, this, [this] {
            if (!m_recordingManager || m_recordingManager->lastDiagnostics().isEmpty()) return;
            QGuiApplication::clipboard()->setText(m_recordingManager->lastDiagnostics());
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Info,
                tr("Diagnostics Copied"),
                tr("The recording diagnostics are on the clipboard. They contain no images, audio or file names."));
        });
        // Platforms that keep active controls in the tray never show the bar while recording.
        if (!PlatformFeatures::instance().capabilities().recordingControlsInTray) {
            m_showRecordingControlsAction = m_trayMenu->addAction(tr("Show Recording Controls"));
            m_showRecordingControlsAction->setVisible(false);
            connect(m_showRecordingControlsAction, &QAction::triggered, this, [this] {
                if (m_recordingManager) m_recordingManager->showRecordingControls();
            });
        }
    }

    m_trayMenu->addSeparator();

    m_screenCanvasAction = m_trayMenu->addAction(tr("Screen Canvas"));
    connect(m_screenCanvasAction, &QAction::triggered, this, &MainApplication::onScreenCanvas);

    auto* pinsMenu = m_trayMenu->addMenu(QCoreApplication::translate("SettingsSidebar", "Pin Windows"));
    m_pasteAction = pinsMenu->addAction(tr("Paste"));
    connect(m_pasteAction, &QAction::triggered, this, &MainApplication::onPasteFromClipboard);

    m_pinFromImageAction = pinsMenu->addAction(tr("Pin from Image..."));
    connect(m_pinFromImageAction, &QAction::triggered, this, &MainApplication::onPinFromImage);

    pinsMenu->addSeparator();
    m_togglePinsVisibilityAction = pinsMenu->addAction(tr("Hide All Pins"));
    connect(m_togglePinsVisibilityAction, &QAction::triggered, this, &MainApplication::onToggleAllPinsVisibility);

    m_closeAllPinsAction = pinsMenu->addAction(tr("Close All Pins"));
    connect(m_closeAllPinsAction, &QAction::triggered, this, &MainApplication::onCloseAllPins);

    // A way out of click-through that never needs the pin itself (#225).
    m_disableClickThroughAction = pinsMenu->addAction(tr("Turn Off Click-through for All Pins"));
    m_disableClickThroughAction->setVisible(false);
    connect(m_disableClickThroughAction, &QAction::triggered, this, [this] {
        m_pinWindowManager->disableClickThroughForAll();
    });
    connect(m_trayMenu, &QMenu::aboutToShow, this, [this] {
        m_disableClickThroughAction->setVisible(m_pinWindowManager->anyClickThrough());
        if (m_recordingManager) m_recordingManager->setTrayMenuOpen(true);
    });

    connect(m_trayMenu, &QMenu::aboutToHide, this, [this] {
        if (m_recordingManager) m_recordingManager->setTrayMenuOpen(false);
    });

    connect(m_pinWindowManager, &PinWindowManager::windowCreated,
            this, [this](PinWindow*) { updatePinsVisibilityActionText(); });
    connect(m_pinWindowManager, &PinWindowManager::windowClosed,
            this, [this](PinWindow*) { updatePinsVisibilityActionText(); });
    connect(m_pinWindowManager, &PinWindowManager::allWindowsClosed,
            this, &MainApplication::updatePinsVisibilityActionText);
    connect(m_pinWindowManager, &PinWindowManager::allPinsVisibilityChanged,
            this, [this](bool) { updatePinsVisibilityActionText(); });

    m_historyAction = m_trayMenu->addAction(tr("Library"));
    connect(m_historyAction, &QAction::triggered, this, &MainApplication::onHistoryWindow);

    m_deviceSyncMenu = m_trayMenu->addMenu(SnapTray::DeviceSyncController::tr("Device Sync"));
    populateDeviceSyncMenu();

    m_trayMenu->addSeparator();

    m_checkForUpdatesAction = m_trayMenu->addAction(tr("Check for Updates"));
    m_checkForUpdatesAction->setEnabled(!UpdateCoordinator::instance().isExternallyManaged());
    connect(m_checkForUpdatesAction, &QAction::triggered, this, &MainApplication::onCheckForUpdates);

    QAction* settingsAction = m_trayMenu->addAction(tr("Settings"));
    connect(settingsAction, &QAction::triggered, this, &MainApplication::onSettings);

    m_trayMenu->addSeparator();

    QAction* exitAction = m_trayMenu->addAction(tr("Exit"));
    connect(exitAction, &QAction::triggered, qApp, &QCoreApplication::quit);

    // Set menu and show tray icon
#ifdef Q_OS_MACOS
    SnapTray::installMacTrayActivationGuard();
#endif
    m_trayIcon->setContextMenu(m_trayMenu);
    if (m_recordingManager) {
        const QPointer<QSystemTrayIcon> trayIcon(m_trayIcon);
        m_recordingManager->setTrayIconGeometryProvider([trayIcon] {
            return trayIcon ? trayIcon->geometry() : QRect();
        });
    }
    m_trayIcon->setToolTip(tr("SnapTray - Screenshot Utility"));
    m_trayIcon->show();

    // Connect OCR completion signal (must be after m_trayIcon is created)
    connect(m_pinWindowManager, &PinWindowManager::ocrCompleted,
        this, [](bool success, const QString& message) {
            SnapTray::QmlToast::screenToast().showToast(
                success ? SnapTray::QmlToast::Level::Success
                        : SnapTray::QmlToast::Level::Error,
                success ? MainApplication::tr("OCR Success")
                        : MainApplication::tr("OCR Failed"),
                message);
        });

    // Connect hotkey signals before initialization so startup events are not missed.
    auto& hotkeyManager = SnapTray::HotkeyManager::instance();
    connect(&hotkeyManager, &SnapTray::HotkeyManager::actionTriggered,
            this, &MainApplication::onHotkeyAction);
    connect(&hotkeyManager, &SnapTray::HotkeyManager::actionReleased, this,
            [this](SnapTray::HotkeyAction action) { m_hotkeyHolds.release(static_cast<int>(action)); });
    connect(&hotkeyManager, &SnapTray::HotkeyManager::hotkeyChanged,
            this, &MainApplication::onHotkeyChanged);
    connect(&hotkeyManager, &SnapTray::HotkeyManager::initializationCompleted,
            this, &MainApplication::onHotkeyInitializationCompleted);
    hotkeyManager.initialize();

    // Update tray menu with current hotkey text
    updateTrayMenuHotkeyText();
    updateTrayToolTip();
    updatePinsVisibilityActionText();

    // Look for recordings an earlier run could not save (off the GUI thread).
    if (PlatformFeatures::instance().capabilities().supportsRecording) {
        m_recordingManager->scanForRecoveries();
        QTimer::singleShot(0, m_recordingManager, &RecordingManager::prewarmRecordingControls);
    }

    QTimer::singleShot(0, this, [captureManager = QPointer<CaptureManager>(m_captureManager)]() {
        if (!captureManager) {
            return;
        }
        QMetaObject::invokeMethod(captureManager, "prewarmWindowDetector", Qt::DirectConnection);
    });
    QTimer::singleShot(0, this, &SnapTray::QmlFloatingToolbar::prewarmSharedView);

    UpdateCoordinator::setShutdownHooks(
        [this]() { return canShutdownForUpdate(); },
        [this]() { prepareForUpdateShutdown(); });
    UpdateCoordinator::instance().startAutomaticChecks();

}

bool MainApplication::canShutdownForUpdate() const
{
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCapture && m_scrollCapture->active()) return false;
#endif
    return !recordingSetupActive() &&
           (!m_recordingManager || !isBlockingUpdateRecordingState(m_recordingManager->state()));
}

void MainApplication::prepareForUpdateShutdown()
{
    if (m_recordingManager && isBlockingUpdateRecordingState(m_recordingManager->state())) {
        qWarning() << "MainApplication: Refusing updater shutdown while recording work is active";
        return;
    }

    if (m_captureManager && m_captureManager->isActive()) {
        m_captureManager->cancelCapture();
    }

    closeScreenPicker();

    if (m_screenCanvasManager && m_screenCanvasManager->isActive()) {
        m_screenCanvasManager->toggle();
    }

    if (m_recordingManager) {
        switch (m_recordingManager->state()) {
        case RecordingManager::State::Preparing:
        case RecordingManager::State::Countdown:
            m_recordingManager->cancelRecording();
            break;
        case RecordingManager::State::Idle:
        case RecordingManager::State::Recording:
        case RecordingManager::State::Paused:
        case RecordingManager::State::Encoding:
        case RecordingManager::State::Previewing:
            break;
        }
    }

    QCoreApplication::quit();
}

bool MainApplication::canStartRegionCapture() const
{
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCapture && m_scrollCapture->active()) return false;
#endif
    return m_captureManager && !recordingSetupActive()
        && (!m_screenCanvasManager || !m_screenCanvasManager->isActive())
        && (!m_recordingManager || !m_recordingManager->blocksCapture());
}

bool MainApplication::startHistoryReplay(const QString& entryId)
{
    return canStartRegionCapture() && m_historyReplayStarter(entryId);
}

void MainApplication::startRegionCapture(bool showShortcutHintsOnEntry)
{
    if (!canStartRegionCapture()) return;

    // Note: Don't close popup menus - allow capturing them (like Snipaste)
    // Modal dialogs (QMessageBox) are handled by CaptureManager
    m_captureManager->startRegionCapture(showShortcutHintsOnEntry);
}

void MainApplication::onRegionCapture()
{
    startRegionCapture(true);
}

#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
void MainApplication::onScrollCapture()
{
    if (!m_scrollCapture) return;
    if (m_scrollCapture->active()) {
        m_scrollCapture->requestClose();
        return;
    }
    if (!canStartRegionCapture() || m_captureManager->isActive() || QApplication::activeModalWidget()) return;
    m_captureManager->dismissPostCaptureCard();
    m_scrollCapture->start(QGuiApplication::screenAt(QCursor::pos()));
}
#endif

void MainApplication::onFullScreenCapture()
{
    if (!canStartRegionCapture() || m_captureManager->isActive()) return;

    m_captureManager->startFullScreenCapture();
}

void MainApplication::startDelayedCapture(int delaySeconds)
{
    if (!canStartRegionCapture() || m_captureManager->isActive()) {
        // Re-check the menu: a preset click while a countdown runs must not move
        // the check mark away from the delay that is actually in use.
        updateDelayedCaptureMenu();
        return;
    }

    // Remember the choice so the hotkey reuses it.
    RegionCaptureSettingsManager::instance().setDelayedCaptureSeconds(delaySeconds);
    updateDelayedCaptureMenu();
    m_captureManager->startDelayedRegionCapture(delaySeconds, true);
}

void MainApplication::onDelayedCaptureHotkey()
{
    if (m_captureManager && m_captureManager->isDelayedCapturePending()) {
        // Pressing the hotkey again during the countdown cancels it.
        m_captureManager->cancelDelayedCapture();
        return;
    }

    startDelayedCapture(RegionCaptureSettingsManager::instance().delayedCaptureSeconds());
}

void MainApplication::onCancelDelayedCapture()
{
    if (m_captureManager) {
        m_captureManager->cancelDelayedCapture();
    }
}

void MainApplication::onDelayedCaptureStateChanged(bool pending)
{
    if (m_delayedCaptureMenu) {
        m_delayedCaptureMenu->setEnabled(!pending);
    }
    if (m_cancelDelayedCaptureAction) {
        m_cancelDelayedCaptureAction->setVisible(pending);
    }
}

void MainApplication::updateDelayedCaptureMenu()
{
    const int currentSeconds = RegionCaptureSettingsManager::instance().delayedCaptureSeconds();
    for (QAction* presetAction : std::as_const(m_delayedCapturePresetActions)) {
        presetAction->setChecked(presetAction->data().toInt() == currentSeconds);
    }
}

void MainApplication::startQuickCapture(SnapTray::HotkeyAction action)
{
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCapture && m_scrollCapture->active()) return;
#endif
    // Don't trigger if screen canvas is active
    if (m_screenCanvasManager->isActive()) {
        return;
    }

    // Don't trigger while a recording is in flight (an open preview is fine)
    if (m_recordingManager->blocksCapture()) {
        return;
    }
    if (recordingSetupActive()) {
        return;
    }

    // Note: Don't close popup menus - allow capturing them (like Snipaste)
    // Modal dialogs (QMessageBox) are handled by CaptureManager
    if (action == SnapTray::HotkeyAction::QuickOCR) {
        m_captureManager->startQuickOCRCapture();
    } else {
        m_captureManager->startQuickPinCapture();
    }
}

void MainApplication::onScreenCanvas()
{
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCapture && m_scrollCapture->active()) return;
#endif
    // Don't trigger if capture is active
    if (m_captureManager->isActive()) {
        qDebug() << "onScreenCanvas: blocked by captureManager";
        return;
    }

    // Don't trigger while a recording is in flight (an open preview is fine)
    if (m_recordingManager->blocksCapture()) {
        qDebug() << "onScreenCanvas: blocked by recordingManager";
        return;
    }
    if (recordingSetupActive()) {
        qDebug() << "onScreenCanvas: blocked by the recording setup";
        return;
    }

    // Close any open popup menus to prevent focus conflicts
    if (QWidget* popup = QApplication::activePopupWidget()) {
        popup->close();
    }

    m_captureManager->dismissPostCaptureCard();
    m_screenCanvasManager->toggle();
}

void MainApplication::onFullScreenRecording()
{
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCapture && m_scrollCapture->active()) return;
#endif
    if (!PlatformFeatures::instance().capabilities().supportsRecording) {
        return;
    }

    if (m_screenPickerDialog) {
        closeScreenPicker();
        return;
    }
    if (m_areaSelector) {
        closeAreaSelector();
        return;
    }

    // Don't trigger if screen canvas is active
    if (m_screenCanvasManager->isActive()) {
        return;
    }

    // Don't trigger if capture is active
    switch (m_recordingManager->state()) {
    case RecordingManager::State::Recording:
    case RecordingManager::State::Paused:
        m_recordingManager->stopRecording();
        return;
    case RecordingManager::State::Preparing:
    case RecordingManager::State::Countdown:
        m_recordingManager->cancelRecording();
        return;
    case RecordingManager::State::Encoding:
    case RecordingManager::State::Previewing:
        return;
    case RecordingManager::State::Idle:
        break;
    }

    if (m_captureManager->isActive()) {
        return;
    }

    // Close any open popup menus to prevent focus conflicts
    if (QWidget* popup = QApplication::activePopupWidget()) {
        popup->close();
    }

#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    if (!SnapTray::FFmpegSetup::ensure(this, SnapTray::FFmpegSetup::Action::Record, [this] { onFullScreenRecording(); })) return;
#endif
    startScreenRecordingFlow(nullptr);
}

void MainApplication::onToggleAllPinsVisibility()
{
    m_pinWindowManager->toggleAllPinsVisibility();
}

void MainApplication::onCloseAllPins()
{
    m_pinWindowManager->closeAllWindows();
}

void MainApplication::onPinFromImage()
{
    if (m_captureManager && m_captureManager->isActive()) {
        return;
    }

    QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);

    QString filePath = QFileDialog::getOpenFileName(
        nullptr,
        tr("Select Image to Pin"),
        defaultDir,
        tr("Images (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.tiff *.tif);;All Files (*)")
    );

    if (filePath.isEmpty()) {
        return;
    }

    loadImageForPin(filePath);
}

void MainApplication::loadImageForPin(const QString& filePath, std::optional<QPoint> position)
{
    loadImageForPin(QStringList{filePath}, position);
}

void MainApplication::loadImageForPin(const QStringList& filePaths, std::optional<QPoint> position,
                                      QPointer<QScreen> preferredScreen)
{
    const QString singlePath = filePaths.size() == 1 ? filePaths.first() : QString();
    SnapTray::QmlToast::screenToast().showToast(
        SnapTray::QmlToast::Level::Info,
        tr("Loading Image"),
        QFileInfo(singlePath).fileName()
    );

    // Keep completion ownership on the GUI thread. Destroying the application
    // also destroys the watcher; the decoding task never holds a QObject pointer.
    using LoadedImage = std::pair<QString, QImage>;
    auto* watcher = new QFutureWatcher<LoadedImage>(this);
    connect(watcher, &QFutureWatcher<LoadedImage>::finished, this, [this, watcher, position, preferredScreen] {
        const auto [filePath, image] = watcher->result();
        watcher->deleteLater();
        onImageLoaded(filePath, image, position, preferredScreen.data());
    });
    watcher->setFuture(QtConcurrent::run([filePaths, singlePath]() -> LoadedImage {
        for (const QString& filePath : filePaths) {
            if (!QFileInfo(filePath).isFile()) {
                continue;
            }
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly)) {
                continue;
            }
            QImageReader reader(&file);
            reader.setAutoTransform(true);
            QImage image = reader.read();
            if (!image.isNull()) {
                return {filePath, std::move(image)};
            }
        }
        return {singlePath, QImage()};
    }));
}

void MainApplication::onHistoryWindow()
{
    if (m_captureManager) {
        m_captureManager->keepFocusOnChosenWindow();
    }
    if (m_historyWindow) {
        if (m_historyWindow->isMinimized()) {
            m_historyWindow->showNormal();
        }
        else if (!m_historyWindow->isVisible()) {
            m_historyWindow->show();
        }
        m_historyWindow->raise();
        m_historyWindow->activateWindow();
        return;
    }

    m_historyWindow = new SnapTray::QmlHistoryWindow(
        m_pinWindowManager,
        [this](const QString& entryId) {
            return startHistoryReplay(entryId);
        },
        this);
    m_historyWindow->setOpenProjectDir(m_previewBackend ? m_previewBackend->projectDir() : QString());
    connect(m_historyWindow, &SnapTray::QmlHistoryWindow::closed,
            this, &MainApplication::returnFocusAfterLibrary);
    connect(m_historyWindow, &SnapTray::QmlHistoryWindow::captureRequested, this, [this] {
        // Keep feedback inside the Library, including while recording.
        const auto blocked = [this] {
            return !canStartRegionCapture() || m_captureManager->isActive();
        };
        auto* view = m_historyWindow->view();
        if (blocked()) {
            view->rootObject()->setProperty("captureBlocked", true);
            return;
        }
        view->hide();
        QTimer::singleShot(0, view, [this, view, blocked] {
            if (!blocked()) {
                onRegionCapture();
                if (m_captureManager->isActive()) {
                    // Scope the return to this capture only. A later capture
                    // from a hotkey must not bring a hidden Library back.
                    auto* pending = new QObject(view);
                    connect(m_captureManager, &CaptureManager::captureStarted, pending, &QObject::deleteLater);
                    connect(m_captureManager, &CaptureManager::captureCompleted, pending, &QObject::deleteLater);
                    connect(m_captureManager, &CaptureManager::captureCancelled, pending, [this, pending] {
                        pending->deleteLater();
                        if (m_historyWindow && !m_historyWindow->isVisible()) m_historyWindow->show();
                    }, Qt::QueuedConnection);
                    return;
                }
            }
            view->rootObject()->setProperty("captureBlocked", true);
            m_historyWindow->show();
        });
    });
    connect(m_historyWindow, &SnapTray::QmlHistoryWindow::recordingSettingsRequested, this, [this] {
        if (!PlatformFeatures::instance().capabilities().supportsRecording) return;
        if (auto* settings = ensureSettingsWindow())
            settings->showPage(QStringLiteral("recording"));
    });
    connect(m_historyWindow, &SnapTray::QmlHistoryWindow::openProjectRequested, this,
            &MainApplication::openRecordingProject);
    m_historyWindow->show();
    m_historyWindow->raise();
    m_historyWindow->activateWindow();
}

void MainApplication::onImageLoaded(const QString& filePath, const QImage& image,
                                    std::optional<QPoint> position, QScreen* preferredScreen)
{
    if (image.isNull()) {
        const QString fileName = QFileInfo(filePath).fileName();
        const QString nextStep = tr("Select Image to Pin");
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Error,
            tr("Failed to Load Image"),
            fileName.isEmpty() ? nextStep : fileName + QLatin1Char('\n') + nextStep
        );
        return;
    }

    // Get screen geometry
    QScreen* screen = position ? QGuiApplication::screenAt(*position) : preferredScreen;
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (!screen) {
        qCritical() << "MainApplication: No valid screen available for pin window";
        return;
    }

    const QImage displayImage = convertImageForDisplay(image);
    QPixmap pixmap = QPixmap::fromImage(displayImage);
    if (pixmap.isNull()) {
        QFileInfo fileInfo(filePath);
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Error,
            tr("Failed to Load Image"),
            fileInfo.fileName()
        );
        return;
    }

    const PinWindowPlacement placement = computeInitialPinWindowPlacement(
        pixmap,
        screen->availableGeometry());

    // Preserve the initial display size of @2x files through zoom. Keeping
    // file pixels as pin units avoids rounding odd dimensions during export.
    const qreal initialZoom = placement.zoomLevel / pixmap.devicePixelRatio();
    pixmap.setDevicePixelRatio(1.0);

    // Zoom before the first show: a pin shown at its full size can reach a
    // neighbouring monitor, and Qt would then create it at that monitor's DPI.
    PinWindow* pin = m_pinWindowManager->createPinWindow(
        pixmap, position.value_or(placement.position), true, initialZoom);
    // A large photo opens below 100%; saving it must not shrink the picture.
    pin->setKeepsSourceResolution(true);
}

void MainApplication::onSettings()
{
    SnapTray::QmlSettingsWindow* settingsWindow = ensureSettingsWindow();
    if (!settingsWindow) {
        return;
    }

    if (settingsWindow->isVisible()) {
        settingsWindow->raise();
        settingsWindow->activateWindow();
        return;
    }

    settingsWindow->show();
}

void MainApplication::showDeviceSyncSettings()
{
    if (SnapTray::QmlSettingsWindow* settingsWindow = ensureSettingsWindow()) {
        settingsWindow->showPage(QStringLiteral("devicesync"));
    }
}

void MainApplication::populateDeviceSyncMenu()
{
    using SnapTray::DeviceSyncController;
    auto& sync = DeviceSyncController::instance();
    // Desktop tray hosts can cache menu IDs and may never send aboutToShow.
    // Create the actions once and keep the exported state current.
    auto* failed = m_deviceSyncMenu->addAction(DeviceSyncController::tr("Device Sync could not start"));
    failed->setEnabled(false);

    // Receive from others: Off or one of the preset durations.
    QMenu* receiveMenu = m_deviceSyncMenu->addMenu(DeviceSyncController::tr("Receive Images from Nearby Devices"));
    auto* receiveGroup = new QActionGroup(receiveMenu);
    receiveGroup->setExclusive(true);
    auto addReceiveChoice = [&](const QString& text, int minutes) {
        QAction* choice = receiveMenu->addAction(text);
        choice->setCheckable(true);
        choice->setData(minutes);
        receiveGroup->addAction(choice);
        connect(choice, &QAction::triggered, this, [minutes] {
            SnapTray::DeviceSyncController::instance().setReceiveMinutes(minutes);
        });
    };
    addReceiveChoice(DeviceSyncController::tr("Off"), 0);
    for (int minutes : SnapTray::DeviceSyncSettingsManager::kReceiveMinuteChoices) {
        addReceiveChoice(DeviceSyncController::tr("%n minute(s)", nullptr, minutes), minutes);
    }
    auto* status = receiveMenu->addAction(QString());
    status->setEnabled(false);

    auto* beforeClipboard = m_deviceSyncMenu->addSeparator();
    QAction* sendClipboard = m_deviceSyncMenu->addAction(
        DeviceSyncController::tr("Send Clipboard Image to My Online Devices"));
    connect(sendClipboard, &QAction::triggered, this, [] {
        SnapTray::DeviceSyncController::instance().sendClipboardToOwnDevices();
    });
    QAction* copyLatest = m_deviceSyncMenu->addAction(
        DeviceSyncController::tr("Copy Last Image Received from My Devices"));
    connect(copyLatest, &QAction::triggered, this, [] {
        SnapTray::DeviceSyncController::instance().pasteLatestFromOwnDevice();
    });
    auto* afterClipboard = m_deviceSyncMenu->addSeparator();
    QAction* settings = m_deviceSyncMenu->addAction(DeviceSyncController::tr("Device Sync Settings…"));
    connect(settings, &QAction::triggered, this, &MainApplication::showDeviceSyncSettings);

    auto refresh = [=, &sync] {
        const bool running = sync.isRunning();
        failed->setVisible(!running && sync.isEnabled());
        for (auto* action : {receiveMenu->menuAction(), beforeClipboard, sendClipboard, copyLatest, afterClipboard}) {
            action->setVisible(running);
        }
        sendClipboard->setEnabled(sync.hasOtherDevices());
        copyLatest->setEnabled(sync.hasLatestFromOwnDevice());

        const int minutes = sync.receiveMinutes();
        for (auto* choice : receiveGroup->actions()) {
            choice->setChecked(choice->data().toInt() == minutes);
        }
        const int remaining = sync.receiveSecondsRemaining();
        if (remaining > 0) {
            status->setText(DeviceSyncController::tr("Receiving, %n minute(s) left", nullptr, (remaining + 59) / 60));
        }
        status->setVisible(remaining > 0);
    };
    connect(&sync, &DeviceSyncController::enabledChanged, m_deviceSyncMenu, refresh);
    connect(&sync, &DeviceSyncController::runningChanged, m_deviceSyncMenu, refresh);
    connect(&sync, &DeviceSyncController::devicesChanged, m_deviceSyncMenu, refresh);
    connect(&sync, &DeviceSyncController::latestFromOwnDeviceChanged, m_deviceSyncMenu, refresh);
    connect(&sync, &DeviceSyncController::receiveModeChanged, m_deviceSyncMenu, refresh);
    refresh();
}

void MainApplication::onCheckForUpdates()
{
    if (UpdateCoordinator::instance().isExternallyManaged()) {
        return;
    }

    SnapTray::QmlSettingsWindow* settingsWindow = ensureSettingsWindow();
    if (settingsWindow) {
        settingsWindow->checkForUpdates();
    }
}

SnapTray::QmlSettingsWindow* MainApplication::ensureSettingsWindow()
{
    if (m_captureManager) {
        m_captureManager->keepFocusOnChosenWindow();
    }
    if (m_settingsWindow) {
        return m_settingsWindow;
    }

    m_settingsWindow = new SnapTray::QmlSettingsWindow(this);

    connect(m_settingsWindow, &SnapTray::QmlSettingsWindow::dismissed, this, [this] {
        if (m_settingsWindow && !m_settingsWindow->isVisible()) {
            m_captureManager->setRegionPausedForSettings(false);
        }
    }, Qt::QueuedConnection);
    connect(m_settingsWindow, &SnapTray::QmlSettingsWindow::postCaptureCardDisabled,
            m_captureManager, &CaptureManager::dismissPostCaptureCard);
    connect(m_settingsWindow, &SnapTray::QmlSettingsWindow::ocrLanguagesChanged,
            m_pinWindowManager, &PinWindowManager::updateOcrLanguages);
    connect(m_settingsWindow, &SnapTray::QmlSettingsWindow::libraryPolicyChanged, this, [this] {
        if (m_historyWindow && m_historyWindow->isVisible()) m_historyWindow->refreshProjects();
    });

    return m_settingsWindow;
}

void MainApplication::onHotkeyAction(SnapTray::HotkeyAction action)
{
    if (action == SnapTray::HotkeyAction::RegionCapture)
        snaptray::region::CapturePerfRecorder::recordEvent("RegionHotkey.received");
    if (m_screenPickerViewModel && m_screenPickerViewModel->editingScript()) return;
    using namespace SnapTray;

    switch (action) {
    case HotkeyAction::RegionCapture:
        if (m_captureManager && m_captureManager->isActive()) {
            m_captureManager->cycleOrSwitchCaptureScreenByCursor();
        } else {
            startRegionCapture(true);
        }
        break;
    case HotkeyAction::CaptureFullScreen:
        onFullScreenCapture();
        break;
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    case HotkeyAction::ScrollCapture:
        if (acceptSinglePress(action)) onScrollCapture();
        break;
#endif
    case HotkeyAction::DelayedRegionCapture:
        onDelayedCaptureHotkey();
        break;
    case HotkeyAction::ScreenCanvas:
        onScreenCanvas();
        break;
    case HotkeyAction::PasteFromClipboard:
        onPasteFromClipboard();
        break;
    case HotkeyAction::QuickPin:
    case HotkeyAction::QuickOCR:
        startQuickCapture(action);
        break;
    case HotkeyAction::PinFromImage:
        onPinFromImage();
        break;
    case HotkeyAction::SendToDevice:
        if (acceptSinglePress(action)) DeviceSyncController::instance().sendClipboardToOwnDevices();
        break;
    case HotkeyAction::PasteFromDevice:
        if (acceptSinglePress(action)) DeviceSyncController::instance().pasteLatestFromOwnDevice();
        break;
    case HotkeyAction::HistoryWindow:
        onHistoryWindow();
        break;
    case HotkeyAction::TogglePinsVisibility:
        onToggleAllPinsVisibility();
        break;
    case HotkeyAction::RecordFullScreen:
        if (PlatformFeatures::instance().capabilities().supportsRecording
            && acceptSinglePress(action)) {
            onFullScreenRecording();
        }
        break;
    case HotkeyAction::PauseResumeRecording:
        if (m_recordingManager && acceptSinglePress(action)) {
            m_recordingManager->togglePause();
        }
        break;
    case HotkeyAction::ShowRecordingControls:
        if (m_recordingManager) {
            m_recordingManager->showRecordingControls();
        }
        break;
    default:
        break;
    }
}

bool MainApplication::acceptSinglePress(SnapTray::HotkeyAction action)
{
    // Key auto-repeat or a double press must not start and cancel a recording,
    // or pause and immediately resume it: a hold is one press until release.
    if (!m_hotkeyClock.isValid()) {
        m_hotkeyClock.start();
    }
    return m_hotkeyHolds.accept(static_cast<int>(action), m_hotkeyClock.elapsed());
}

void MainApplication::onHotkeyChanged(SnapTray::HotkeyAction, const SnapTray::HotkeyConfig&)
{
    updateTrayMenuHotkeyText();
    updateTrayToolTip();
    updatePinsVisibilityActionText();
}

void MainApplication::onHotkeyInitializationCompleted(const QStringList& failedHotkeys)
{
    if (failedHotkeys.isEmpty()) {
        return;
    }

    SnapTray::QmlToast::screenToast().showToast(
        SnapTray::QmlToast::Level::Error,
        tr("Hotkey Registration Failed"),
        failedHotkeys.join(QStringLiteral(", ")) + tr(" failed to register."),
        5000);
}

QPixmap MainApplication::renderTextToPixmap(const QString &text)
{
    // Set up font
    QFont font("SF Pro", 14);
    font.setStyleHint(QFont::SansSerif);
    QFontMetrics fm(font);

    // Calculate text dimensions (support multi-line). Every line, not just the
    // visible ones, can widen the card; measuring stops once the cap is reached.
    QStringList lines = text.split('\n');
    const int maxWidth = TextLayoutUtils::boundedMaxLineWidth(
        lines, kMaxTextPixmapWidth,
        [&fm](const QString &line) { return fm.horizontalAdvance(line); });
    int totalHeight = lines.count() * fm.lineSpacing();

    // Limit maximum height
    totalHeight = qMin(totalHeight, kMaxTextPixmapHeight);

    // Create pixmap with padding
    const int padding = kTextPixmapPadding;
    qreal dpr = qApp->devicePixelRatio();
    QSize pixmapSize(maxWidth + 2 * padding, totalHeight + 2 * padding);

    QPixmap pixmap(CoordinateHelper::toPhysical(pixmapSize, dpr));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(kStickyNoteBackground);

    // Draw text
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setFont(font);
    painter.setPen(kTextAnnotationForeground);

    int y = padding + fm.ascent();
    for (const QString &line : lines) {
        painter.drawText(padding, y, line);
        y += fm.lineSpacing();
        if (y > totalHeight + padding) {
            break;  // Stop if exceeding max height
        }
    }

    return pixmap;
}

void MainApplication::onPasteFromClipboard()
{
    pinFromClipboard();
}

void MainApplication::pinFromClipboard(std::optional<QPoint> requestedPosition)
{
    if (recordingSetupActive()) {
        return;
    }

    // If region selection is active with complete selection, trigger pin (same as Enter)
    if (m_captureManager && m_captureManager->hasCompleteSelection()) {
        m_captureManager->triggerFinishSelection();
        return;
    }

    const QPointer<QScreen> pasteScreen(QGuiApplication::screenAt(QCursor::pos()));
    QClipboard *clipboard = QGuiApplication::clipboard();
    const QMimeData *mimeData = clipboard->mimeData();

    QStringList filePaths;
    if (mimeData) {
        for (QUrl url : mimeData->urls()) {
            if (url.scheme() != QStringLiteral("file")) {
                continue;
            }
            if (url.host() == QStringLiteral("localhost")) {
                url.setAuthority(QString());
            }
            if (!url.host().isEmpty()) {
                continue;
            }
            const QString path = QDir::fromNativeSeparators(url.toLocalFile());
            if (QDir::isAbsolutePath(path) && !path.startsWith(QLatin1Char(':'))
                && !path.startsWith(QStringLiteral("//"))) {
                filePaths.append(path);
            }
        }
    }

    // Pixels win over file URLs, except a file type icon Finder adds to
    // copied files: that is not the picture the user copied (#414).
    const bool imageIsFileIcon = !filePaths.isEmpty() && PlatformFeatures::clipboardImageIsFileIcon();
    QPixmap pixmap = imageIsFileIcon ? QPixmap() : clipboard->pixmap();

    if (pixmap.isNull()) {
        if (!imageIsFileIcon && mimeData && mimeData->hasImage()) {
            pixmap = qvariant_cast<QPixmap>(mimeData->imageData());
        }
        if (pixmap.isNull() && mimeData) {
            if (!filePaths.isEmpty()) {
                loadImageForPin(filePaths, requestedPosition, pasteScreen);
                return;
            }
            if (mimeData->hasText()) {
                const QString text = mimeData->text();
                if (!text.isEmpty()) {
                    pixmap = renderTextToPixmap(text);
                }
            }
        }
    }

    if (!pixmap.isNull()) {
        // Create pin window at screen center
        QScreen *screen = pasteScreen.data();
        if (!screen) {
            screen = QGuiApplication::primaryScreen();
        }
        if (!screen) {
            qCritical() << "MainApplication: No valid screen available for paste";
            return;
        }
        QRect screenGeometry = screen->geometry();

        // Use logical size for centering (HiDPI support)
        const qreal dpr = pixmap.devicePixelRatio() > 0.0 ? pixmap.devicePixelRatio() : 1.0;
        QSize logicalSize = CoordinateHelper::toLogical(pixmap.size(), dpr);
        QPoint position = screenGeometry.center() - QPoint(logicalSize.width() / 2, logicalSize.height() / 2);

        m_pinWindowManager->createPinWindow(pixmap, requestedPosition.value_or(position));
    }
}

void MainApplication::showRecordingPreview(const QString& videoPath, int defaultOutputFormat,
                                           bool recordedAsIntermediate)
{
    openRecordingPreview(videoPath, defaultOutputFormat, recordedAsIntermediate, nullptr);
}

void MainApplication::openRecordingPreview(const QString& videoPath, int defaultOutputFormat,
                                            bool recordedAsIntermediate, const SnapTray::RecordingProject* project)
{
    // Prevent multiple preview windows
    if (m_previewBackend)
        return;

    m_previewBackend = new RecordingPreviewBackend(videoPath, recordedAsIntermediate, this);
    m_previewBackend->setDefaultOutputFormat(defaultOutputFormat);
    // The area chosen before recording (#194), also for a recovered recording.
    m_previewBackend->setInitialCrop(m_recordingManager->previewInitialCrop());
    if (project) m_previewBackend->setProject(*project);
    if (m_recordingManager->previewIsNewRecording()) m_previewBackend->autoZoomNewRecording();

    // The save handler opens a native dialog. Keep it out of the QML click/key
    // handler stack so preview deleteLater() cannot run during a nested dialog
    // event loop while QML is still handling the action.
    const QPointer<RecordingPreviewBackend> owner(m_previewBackend);
    connect(owner, &RecordingPreviewBackend::saveRequested, this,
        [this, owner](const QString& path, const QSize& size) {
            const auto id = owner->pendingSaveId();
            QMetaObject::invokeMethod(this, [this, owner, path, size, id] {
                if (owner && m_previewBackend == owner && !id.isNull() && owner->pendingSaveId() == id)
                    onPreviewSaveRequested(path, size, id);
            }, Qt::QueuedConnection);
        });
    connect(owner, &RecordingPreviewBackend::exportCommitted, this,
        [this, owner, last = QUuid()](const QUuid& id, const QString& path, qint64 bytes,
            RecordingPreviewBackend::ProjectResult project,
            const SnapTray::RecordingFileUtils::CleanupFiles& pending) mutable {
            using Result = RecordingPreviewBackend::ProjectResult;
            if (!owner || owner != m_previewBackend || id.isNull() || id == last) return;
            last = id;
            // Project failures and a draft that still needs attention are
            // actionable in the editor. They are not successful close events.
            if (project == Result::CreateFailed || project == Result::UpdateFailed) return;
            if (!pending.isEmpty()) {
                if (project != Result::Updated) offerExportCleanup(path, pending);
                return;
            }
            QString detail = tr("Saved to: %1").arg(QDir::toNativeSeparators(path));
            if (bytes >= 0) detail += QStringLiteral(" · ") + QLocale().formattedDataSize(bytes);
            SnapTray::QmlToast::screenToast().showToast(
                SnapTray::QmlToast::Level::Success, tr("Recording Saved"), detail);
        });
    connect(m_previewBackend, &RecordingPreviewBackend::discardRequested,
        this, &MainApplication::onPreviewDiscardRequested, Qt::QueuedConnection);
    connect(m_previewBackend, &RecordingPreviewBackend::closed,
        this, [this](bool saved) {
            m_recordingManager->onPreviewClosed(saved);
            m_previewBackend->deleteLater();
            m_previewBackend = nullptr;
            // A save may have kept a new project; none is open any more.
            if (m_historyWindow) m_historyWindow->setOpenProjectDir(QString());
        });

    m_previewBackend->show();
}

void MainApplication::offerExportCleanup(const QString& output,
                                         const SnapTray::RecordingFileUtils::CleanupFiles& pending)
{
    if (pending.isEmpty()) return;
    auto* warning = new QMessageBox(QMessageBox::Warning, tr("Recording Saved"),
        tr("Saved to: %1").arg(QDir::toNativeSeparators(output)), QMessageBox::Retry | QMessageBox::Close);
    warning->setTextFormat(Qt::PlainText);
    warning->setInformativeText(tr("Some temporary files could not be removed.") + QLatin1Char('\n')
                                + QDir::toNativeSeparators(pending.keys().join(QLatin1Char('\n'))));
    warning->setAttribute(Qt::WA_DeleteOnClose);
    warning->setDefaultButton(QMessageBox::Close);
    connect(warning, &QMessageBox::finished, this, [this, pending, output](int result) {
        if (result == QMessageBox::Retry)
            offerExportCleanup(output, SnapTray::RecordingFileUtils::removeUnchanged(pending, output));
    });
    warning->open();
}

void MainApplication::onPreviewSaveRequested(const QString& videoPath, const QSize& outputSize, const QUuid& id)
{
    const QPointer<RecordingPreviewBackend> backend(m_previewBackend);
    if (!backend || id.isNull() || backend->pendingSaveId() != id) return;
    QString savedPath;
    const QSize nameSize = outputSize.isEmpty() && !m_recordingManager->previewIsNewRecording()
        ? backend->videoSize() : outputSize;
    const auto outcome = m_recordingManager->triggerSaveDialog(videoPath, nameSize, &savedPath,
                                                               backend->videoPath(), backend->retainSourceForSave());
    if (!backend || backend != m_previewBackend) return;
    using Outcome = RecordingPreviewBackend::SaveOutcome;
    switch (outcome) {
    case RecordingManager::SaveOutcome::Saved: backend->completeTransaction(id, Outcome::Saved, savedPath); break;
    case RecordingManager::SaveOutcome::Cancelled: backend->completeTransaction(id, Outcome::Cancelled, {}); break;
    case RecordingManager::SaveOutcome::Failed: backend->completeTransaction(id, Outcome::Failed, {}); break;
    case RecordingManager::SaveOutcome::Protected: backend->completeTransaction(id, Outcome::Protected, {}); break;
    }
}

void MainApplication::onPreviewDiscardRequested(const QString& videoPath)
{
    // A kept project's recording is only ever deleted from the library.
    if (SnapTray::RecordingProjects::contains(videoPath)) {
        return;
    }
    if (!videoPath.isEmpty() && QFile::exists(videoPath)) {
        if (!QFile::remove(videoPath)) {
            qWarning() << "MainApplication: Failed to delete temp file:" << videoPath;
        }
    }
    SnapTray::WindowTimelineSidecar::remove(videoPath);
    SnapTray::CursorTimelineSidecar::remove(videoPath);
    SnapTray::KeyTimelineSidecar::remove(videoPath);
    SnapTray::AudioTracks::remove(videoPath);
    SnapTray::RecordingSession::remove(videoPath);
}

void MainApplication::updateActionHotkeyText(QAction* action,
                                             SnapTray::HotkeyAction hotkeyAction,
                                             const QString& baseName)
{
    if (!action) {
        return;
    }

    auto& mgr = SnapTray::HotkeyManager::instance();
    auto config = mgr.getConfig(hotkeyAction);
    QString displayHotkey = hotkeyDisplayText(config, QString());
    if (!displayHotkey.isEmpty()) {
        action->setText(tr("%1 (%2)").arg(baseName, displayHotkey));
    } else {
        action->setText(baseName);
    }
}

void MainApplication::updatePinsVisibilityActionText()
{
    if (!m_togglePinsVisibilityAction || !m_closeAllPinsAction || !m_pinWindowManager) {
        return;
    }

    const bool hasPins = m_pinWindowManager->windowCount() > 0;
    m_togglePinsVisibilityAction->setEnabled(hasPins);
    m_closeAllPinsAction->setEnabled(hasPins);

    const QString baseText = m_pinWindowManager->arePinsHidden()
        ? tr("Show All Pins")
        : tr("Hide All Pins");

    const auto config = SnapTray::HotkeyManager::instance().getConfig(
        SnapTray::HotkeyAction::TogglePinsVisibility);
    const QString displayHotkey = hotkeyDisplayText(config, QString());
    if (!displayHotkey.isEmpty()) {
        m_togglePinsVisibilityAction->setText(tr("%1 (%2)").arg(baseText, displayHotkey));
    } else {
        m_togglePinsVisibilityAction->setText(baseText);
    }
}

void MainApplication::updateTrayMenuHotkeyText()
{
    updateActionHotkeyText(m_regionCaptureAction,
                           SnapTray::HotkeyAction::RegionCapture,
                           tr("Region Capture"));
    updateActionHotkeyText(m_fullScreenCaptureAction,
                           SnapTray::HotkeyAction::CaptureFullScreen,
                           tr("Full Screen Capture"));
#ifdef SNAPTRAY_DEBUG_SCROLL_CAPTURE
    if (m_scrollCaptureAction) {
        updateActionHotkeyText(m_scrollCaptureAction, SnapTray::HotkeyAction::ScrollCapture,
                               m_scrollCapture->active() ? tr("Cancel Scrolling Capture") : tr("Scrolling Capture (Debug)"));
    }
#endif
    updateActionHotkeyText(m_delayedCaptureMenu ? m_delayedCaptureMenu->menuAction() : nullptr,
                           SnapTray::HotkeyAction::DelayedRegionCapture,
                           tr("Delayed Capture"));
    updateActionHotkeyText(m_screenCanvasAction,
                           SnapTray::HotkeyAction::ScreenCanvas,
                           tr("Screen Canvas"));
    updateActionHotkeyText(m_pasteAction,
                           SnapTray::HotkeyAction::PasteFromClipboard,
                           tr("Paste"));
    updateActionHotkeyText(m_pinFromImageAction,
                           SnapTray::HotkeyAction::PinFromImage,
                           tr("Pin from Image..."));
    updateActionHotkeyText(m_historyAction,
                           SnapTray::HotkeyAction::HistoryWindow,
                           tr("Library"));
    updateRecordingActionText();
}

void MainApplication::updateRecoveryAction()
{
    if (!m_recoverRecordingsAction) return;
    m_recoverRecordingsAction->setVisible(!m_recoverablePaths.isEmpty());
    m_recoverRecordingsAction->setText(tr("Recover Recordings (%1)...").arg(m_recoverablePaths.size()));
}

void MainApplication::showRecoveryDialog()
{
    if (m_recoveryDialog) {
        m_recoveryDialog->showCenteredOnScreen(QGuiApplication::primaryScreen());
        return;
    }
    // Re-scan so the dialog reflects the files as they are now.
    auto* viewModel = new SnapTray::RecordingRecoveryViewModel(this);
    auto* dialog = new SnapTray::QmlDialog(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/RecordingRecoveryDialog.qml")),
        viewModel, QStringLiteral("viewModel"), this);
    viewModel->setParent(dialog);
    m_recoveryDialog = dialog;
    connect(dialog, &SnapTray::QmlDialog::closed, dialog, &QObject::deleteLater);
    connect(m_recordingManager, &RecordingManager::recoveriesFound,
            viewModel, [viewModel](const QList<SnapTray::RecordingSession::Recoverable>& found) {
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
        viewModel->setRecoveries(found, !SnapTray::FFmpegSetup::installed());
#else
        viewModel->setRecoveries(found);
#endif
    });
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    connect(viewModel, &SnapTray::RecordingRecoveryViewModel::setupRequested, viewModel, [viewModel] {
        const auto rescan = [viewModel] { viewModel->requestRescan(); };
        if (SnapTray::FFmpegSetup::ensure(viewModel, SnapTray::FFmpegSetup::Action::Recover, rescan)) rescan();
    });
#endif
    connect(viewModel, &SnapTray::RecordingRecoveryViewModel::retryRequested,
            m_recordingManager, &RecordingManager::scanForRecoveries);
    connect(viewModel, &SnapTray::RecordingRecoveryViewModel::recoverRequested, this,
        [this, viewModel](const QString& path) {
            if (!canOpenRecordingEditor()) return;
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
            if (!SnapTray::RecordingSession::isAnimatedFormat(path)
                && !SnapTray::FFmpegSetup::ensure(viewModel, SnapTray::FFmpegSetup::Action::Recover,
                    [viewModel] { viewModel->requestRescan(); }))
                return;
#endif
            if (!m_recordingManager->openRecoveredRecording(path)) {
                SnapTray::QmlToast::screenToast().showToast(
                    SnapTray::QmlToast::Level::Warning, tr("Recording Unavailable"),
                    tr("The recording may be in use or no longer recoverable. Reopen Recover Recordings to refresh the list."));
                return;
            }
            m_recoverablePaths.removeAll(path);
            updateRecoveryAction();
            if (m_recoveryDialog) m_recoveryDialog->close();
        });
    connect(viewModel, &SnapTray::RecordingRecoveryViewModel::discarded, this,
        [this](const QString& path) {
            m_recoverablePaths.removeAll(path);
            updateRecoveryAction();
        });
    connect(viewModel, &SnapTray::RecordingRecoveryViewModel::closeRequested, dialog, [this] {
        if (m_recoveryDialog) m_recoveryDialog->close();
    });
    m_recordingManager->scanForRecoveries();
    dialog->showCenteredOnScreen(QGuiApplication::primaryScreen());
}

bool MainApplication::canOpenRecordingEditor() const
{
    if (recordingSetupActive() || m_previewBackend || m_recordingManager->isActive()) {
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Warning, tr("Recording Busy"),
            tr("Finish or close the current recording first."));
        return false;
    }
    return true;
}

void MainApplication::openRecordingProject(const QString& projectDir)
{
    if (!canOpenRecordingEditor()) return;
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    if (!SnapTray::FFmpegSetup::ensure(this, SnapTray::FFmpegSetup::Action::OpenProject, [this, projectDir] { openRecordingProject(projectDir); })) return;
#endif
    auto project = SnapTray::RecordingProjects::load(projectDir);
    // A normal open must not silently become a recovery if the manifest
    // changed during setup. Recovery is explicitly confirmed in the Library.
    if (!project && m_historyWindow) m_historyWindow->refreshProjects();
    if (!project) {
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Warning, tr("Project Unavailable"),
            tr("This project's recording is missing or damaged."));
        return;
    }
    if (m_previewBackend || !m_recordingManager->openProjectRecording(project->videoPath())) {
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Warning, tr("Recording Busy"),
            tr("Finish or close the current recording first."));
        return;
    }
    // A project is always the full-quality recording: Save re-encodes as needed.
    openRecordingPreview(project->videoPath(), RecordingSettingsManager::instance().outputFormat(), true, &*project);
    if (m_historyWindow) m_historyWindow->setOpenProjectDir(m_previewBackend ? m_previewBackend->projectDir() : QString());
}

void MainApplication::updateRecordingActionText()
{
    const auto recordingState = m_recordingManager ? m_recordingManager->state() : RecordingManager::State::Idle;
    const bool capturing = recordingState == RecordingManager::State::Recording
        || recordingState == RecordingManager::State::Paused;
    if (m_pauseRecordingAction) {
        m_pauseRecordingAction->setVisible(capturing);
        updateActionHotkeyText(m_pauseRecordingAction,
                               SnapTray::HotkeyAction::PauseResumeRecording,
                               recordingState == RecordingManager::State::Paused
                                   ? QCoreApplication::translate("RecordingControlBar", "Resume Recording")
                                   : QCoreApplication::translate("RecordingControlBar", "Pause Recording"));
    }
    if (m_copyRecordingDiagnosticsAction) {
        m_copyRecordingDiagnosticsAction->setVisible(
            m_recordingManager && !m_recordingManager->lastDiagnostics().isEmpty()
            && (recordingState == RecordingManager::State::Idle
                || recordingState == RecordingManager::State::Previewing));
    }
    if (m_showRecordingControlsAction) {
        m_showRecordingControlsAction->setVisible(
            capturing
            || recordingState == RecordingManager::State::Preparing
            || recordingState == RecordingManager::State::Countdown);
        updateActionHotkeyText(m_showRecordingControlsAction,
                               SnapTray::HotkeyAction::ShowRecordingControls,
                               tr("Show Recording Controls"));
    }
    if (!m_fullScreenRecordingAction) {
        return;
    }

    const QString recordScreenText = tr("Record Screen");
    QString baseName = recordScreenText;
    bool includeHotkey = true;

    if (!m_recordingManager && !recordingSetupActive()) {
        updateActionHotkeyText(m_fullScreenRecordingAction,
                               SnapTray::HotkeyAction::RecordFullScreen,
                               recordScreenText);
        return;
    }

    if (recordingSetupActive()) {
        baseName = tr("Cancel Recording");
        includeHotkey = false;
    } else if (m_recordingManager) {
        switch (m_recordingManager->state()) {
        case RecordingManager::State::Recording:
        case RecordingManager::State::Paused:
            baseName = tr("Stop Recording");
            includeHotkey = false;
            break;
        case RecordingManager::State::Preparing:
        case RecordingManager::State::Countdown:
            baseName = tr("Cancel Recording");
            includeHotkey = false;
            break;
        case RecordingManager::State::Idle:
        case RecordingManager::State::Encoding:
        case RecordingManager::State::Previewing:
            break;
        }
    }

    if (includeHotkey) {
        updateActionHotkeyText(m_fullScreenRecordingAction,
                               SnapTray::HotkeyAction::RecordFullScreen,
                               baseName);
    } else {
        m_fullScreenRecordingAction->setText(baseName);
    }
}

void MainApplication::updateTrayToolTip()
{
    if (!m_trayIcon) {
        return;
    }

    const QString statusLine = trayRecordingStatusLine();

#ifdef Q_OS_WIN
    const QString notSetText = tr("Not set");
    const QList<SnapTray::TrayTooltipHotkeyLine> hotkeyLines{
        {tr("Region Capture hotkey"),
         hotkeyDisplayTextOrFallback(SnapTray::HotkeyAction::RegionCapture, notSetText)},
        {tr("Paste hotkey"),
         hotkeyDisplayTextOrFallback(SnapTray::HotkeyAction::PasteFromClipboard, notSetText)},
        {tr("Screen Canvas hotkey"),
         hotkeyDisplayTextOrFallback(SnapTray::HotkeyAction::ScreenCanvas, notSetText)},
    };

    const QString applicationName = QCoreApplication::applicationName().isEmpty()
        ? QStringLiteral("SnapTray")
        : QCoreApplication::applicationName();
    const QString version = QCoreApplication::applicationVersion();
    const QString installSource = InstallSourceDetector::getSourceDisplayName(
        InstallSourceDetector::detect());

    m_trayIcon->setToolTip(SnapTray::formatWindowsTrayTooltip(
        applicationName,
        version,
        installSource,
        hotkeyLines,
        notSetText,
        statusLine));
#else
    if (!statusLine.isEmpty()) {
        m_trayIcon->setToolTip(tr("SnapTray - Screenshot Utility") + QStringLiteral("\n") + statusLine);
    } else {
        m_trayIcon->setToolTip(tr("SnapTray - Screenshot Utility"));
    }
#endif
#ifdef Q_OS_MACOS
    // The status item has only a tooltip; give VoiceOver the same text (#248).
    // Warn once: the recording status updates this every second.
    static bool warnedNoStatusItem = false;
    if (!SnapTray::setMacTrayAccessibilityLabel(
            m_trayIcon->toolTip().replace(QLatin1Char('\n'), QStringLiteral(", ")))
        && !warnedNoStatusItem) {
        warnedNoStatusItem = true;
        qWarning() << "MainApplication: no macOS status item to set the tray accessibility label on";
    }
#endif
}

bool MainApplication::holdsRecordingWarnings() const
{
    if (!m_recordingManager) {
        return false;
    }
    // Recording captures the whole screen, and the toast cannot be kept out
    // of it everywhere: X11 has no capture exclusion, Windows only from 10
    // 2004, and ScreenCaptureKit fixes its excluded windows when capture
    // starts. Warnings wait in the tray tooltip until capture ends (#170
    // review). From preparation on: a five-second toast shown during the
    // countdown would still be on screen when capture starts.
    switch (m_recordingManager->state()) {
    case RecordingManager::State::Preparing:
    case RecordingManager::State::Countdown:
    case RecordingManager::State::Recording:
    case RecordingManager::State::Paused:
        return true;
    default:
        return false;
    }
}

void MainApplication::showRecordingWarning(const QString& warning)
{
    if (holdsRecordingWarnings()) {
        if (!m_heldRecordingWarnings.contains(warning)) {
            m_heldRecordingWarnings.append(warning);
        }
        updateTrayToolTip();
        return;
    }
    if (m_recordingWarningToast) {
        m_recordingWarningToast(tr("Recording Warning"), warning);
        return;
    }
    SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Warning, tr("Recording Warning"),
                                                warning, 5000);
}

void MainApplication::flushHeldRecordingWarnings()
{
    if (m_heldRecordingWarnings.isEmpty()) {
        return;
    }
    const QString text = m_heldRecordingWarnings.join(QLatin1Char('\n'));
    m_heldRecordingWarnings.clear();
    updateTrayToolTip();
    showRecordingWarning(text);
}

QString MainApplication::trayRecordingStatusLine() const
{
    using Status = SnapTray::TrayRecordingStatus;
    QString statusText;
    switch (m_trayRecordingStatus) {
    case Status::Idle: return {};
    case Status::Preparing: statusText = tr("Preparing to record"); break;
    case Status::Countdown: statusText = tr("Recording starts soon"); break;
    case Status::Recording: statusText = tr("Recording"); break;
    case Status::Paused: statusText = tr("Recording paused"); break;
    case Status::Finalizing: statusText = tr("Finishing recording"); break;
    }

    QStringList parts{statusText};
    if ((m_trayRecordingStatus == Status::Recording || m_trayRecordingStatus == Status::Paused)
        && m_trayRecordingElapsedMs >= 0) {
        parts.append(SnapTray::formatTrayRecordingElapsed(m_trayRecordingElapsedMs));
    }
    const QString screenSummary = m_recordingManager
        ? m_recordingManager->activeScreenSummary()
        : QString();
    if (!screenSummary.isEmpty()) {
        parts.append(screenSummary);
    }
    // The mode this recording was started in (#193).
    if (m_recordingManager && m_trayRecordingStatus != Status::Preparing) {
        parts.append(m_recordingManager->recordingOpensPreview() ? tr("edit mode") : tr("quick mode"));
    }
    if (m_recordingManager && m_recordingManager->isDroppingFrames()) {
        parts.append(tr("dropping frames"));
    }
    if (m_recordingManager && m_recordingManager->isLowOnDiskSpace()) {
        parts.append(tr("low disk space"));
    }
    // Said for as long as keys are kept (#187): never silently.
    if (m_recordingManager && m_recordingManager->isRecordingKeys()
        && (m_trayRecordingStatus == Status::Recording || m_trayRecordingStatus == Status::Paused)) {
        parts.append(tr("recording keys"));
    }
    if (m_recordingManager && !m_recordingManager->captureStatus().isEmpty()) parts.append(m_recordingManager->captureStatus());
    QString line = parts.join(QStringLiteral(" \u00B7 "));
    // Audio stays visible for the whole recording, including fallbacks that
    // were announced once in a notification.
    const QString audioLine = m_recordingManager && m_trayRecordingStatus != Status::Finalizing
        ? SnapTray::describeRecordingAudioStatus(m_recordingManager->audioStatus())
        : QString();
    if (!audioLine.isEmpty()) {
        line += QLatin1Char('\n') + audioLine;
    }
    // Warnings held back from the screen while capturing (shown after).
    if (!m_heldRecordingWarnings.isEmpty()) {
        line += QLatin1Char('\n') + tr("Warning: %1").arg(m_heldRecordingWarnings.last());
    }
    return line;
}

void MainApplication::updateTrayRecordingIndicator()
{
    const auto state = m_recordingManager ? m_recordingManager->state() : RecordingManager::State::Idle;
    const auto status = trayRecordingStatusForState(state);
    if (status != SnapTray::TrayRecordingStatus::Recording
        && status != SnapTray::TrayRecordingStatus::Paused) {
        m_trayRecordingElapsedMs = -1;
    }
    if (status != m_trayRecordingStatus) {
        m_trayRecordingStatus = status;
        if (m_trayIcon && !m_trayBasePixmap.isNull()) {
            m_trayIcon->setIcon(QIcon(SnapTray::composeTrayRecordingPixmap(m_trayBasePixmap, status)));
        }
    }
    updateTrayToolTip();
}

void MainApplication::onRecordingDurationChanged(qint64 elapsedMs)
{
    // durationChanged fires every 100 ms; the tooltip only shows whole seconds.
    const qint64 previousSecond = m_trayRecordingElapsedMs < 0
        ? -1 : m_trayRecordingElapsedMs / kTrayElapsedResolutionMs;
    m_trayRecordingElapsedMs = qMax<qint64>(0, elapsedMs);
    if (m_trayRecordingElapsedMs / kTrayElapsedResolutionMs != previousSecond) {
        updateTrayToolTip();
    }
}

void MainApplication::startScreenRecordingFlow(QScreen* preferredScreen, QPointer<QScreen> prompter,
                                               const QString& script, int fontSize)
{
    if (m_screenPickerDialog) {
        m_screenPickerDialog->showCenteredOnScreen(
            preferredScreen ? preferredScreen : QGuiApplication::primaryScreen());
        return;
    }

    m_captureManager->dismissPostCaptureCard();
    QVector<SnapTray::ScreenSource> sources = SnapTray::ScreenSourceService::availableSources(true);
    if (sources.isEmpty()) {
        m_areaDraft.reset();
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Error,
            tr("Recording Error"),
            tr("No screen available for recording."),
            5000);
        return;
    }

    auto* viewModel = new SnapTray::ScreenPickerViewModel(sources, this);
    if (preferredScreen) viewModel->selectPreferred(preferredScreen);
    if (!script.isEmpty()) viewModel->restorePrompter(prompter, script, fontSize);
    if (!m_areaDraft && sources.size() == 1 && !viewModel->showSetupBeforeRecording()) {
        const bool discloseKeys = viewModel->editMode() && viewModel->recordShortcutKeys();
        const bool verifyInput = viewModel->outputHasAudio() && viewModel->microphoneEnabled()
            && !viewModel->selectedDevice().isEmpty();
        if (!discloseKeys && !verifyInput) {
            delete viewModel;
            startRecordingOn(sources.first().screen.data());
            return;
        }
        if (discloseKeys && !verifyInput) viewModel->showSummaryOnly();
    }
    viewModel->watchDisplays();

    auto* dialog = new SnapTray::QmlDialog(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/dialogs/ScreenPickerDialog.qml")),
        viewModel,
        QStringLiteral("viewModel"),
        this);
    dialog->setModal(true);
    attachScreenPicker(dialog, viewModel);
    dialog->showCenteredOnScreen(preferredScreen ? preferredScreen : QGuiApplication::primaryScreen());
    updateRecordingActionText();
}

void MainApplication::attachScreenPicker(SnapTray::QmlDialog* dialog,
                                         SnapTray::ScreenPickerViewModel* viewModel)
{
    m_screenPickerDialog = dialog;
    m_screenPickerViewModel = viewModel;

    if (!dialog || !viewModel) {
        return;
    }
    if (m_recordingManager) m_recordingManager->rememberPreviousApp();

    connect(dialog, &SnapTray::QmlDialog::closed, viewModel, &SnapTray::ScreenPickerViewModel::finish);
    connect(viewModel, &SnapTray::ScreenPickerViewModel::editingScriptChanged, this, [](bool editing) {
        if (editing) SnapTray::HotkeyManager::instance().suspendRegistration();
        else SnapTray::HotkeyManager::instance().resumeRegistration();
    });
    connect(viewModel, &SnapTray::ScreenPickerViewModel::screenChosen,
            this, &MainApplication::onScreenPickerChosen);
    connect(viewModel, &SnapTray::ScreenPickerViewModel::cancelled,
            this, &MainApplication::onScreenPickerCancelled);
    connect(dialog, &SnapTray::QmlDialog::closed,
            this, [this, dialogPointer = QPointer<SnapTray::QmlDialog>(dialog)]() {
                onScreenPickerClosed(dialogPointer);
            });
}

void MainApplication::onScreenPickerChosen(QScreen* screen)
{
    QPointer<QScreen> target(screen);
    const QString script = m_screenPickerViewModel ? m_screenPickerViewModel->prompterScript() : QString();
    const int fontSize = m_screenPickerViewModel ? m_screenPickerViewModel->prompterFontSize() : 28;
    QPointer<QScreen> display = m_screenPickerViewModel ? m_screenPickerViewModel->prompterScreen() : nullptr;
    const auto draft = m_areaDraft;
    closeScreenPicker();

    if (!target || !QGuiApplication::screens().contains(target)) {
        SnapTray::QmlToast::screenToast().showToast(
            SnapTray::QmlToast::Level::Error,
            tr("Recording Error"),
            tr("No screen available for recording."),
            5000);
        return;
    }

    startRecordingOn(target, display, script, fontSize);
    if (draft && target && draft->screen == target && draft->geometry == target->geometry()
        && qFuzzyCompare(draft->dpr, target->devicePixelRatio()) && m_areaSelector) {
        if (auto* root = m_areaSelector->rootItem()) {
            root->setProperty("returnedFromSetup", true);
            root->setProperty("ratioIndex", draft->ratioIndex);
            root->setProperty("selX", draft->selection.x());
            root->setProperty("selY", draft->selection.y());
            root->setProperty("selW", draft->selection.width());
            root->setProperty("selH", draft->selection.height());
        }
    }
}

void MainApplication::startRecordingOn(QScreen* screen, QPointer<QScreen> promptDisplay, const QString& script, int fontSize)
{
    if (!screen || !QGuiApplication::screens().contains(screen)) return;
    if (!RecordingSettingsManager::instance().preselectArea()) {
        m_recordingManager->startScreenRecording(screen, {}, promptDisplay, script, fontSize);
        return;
    }
    // Choose an area of this screen first (#194); the capture stays full
    // screen in edit mode, where the area is the preview's initial crop.
    closeAreaSelector();
    auto* selector = new SnapTray::QmlRecordingAreaSelector(this);
    m_areaSelector = selector;
    const QPointer<QScreen> target(screen);
    connect(selector, &SnapTray::QmlRecordingAreaSelector::areaChosen, this,
        [this, selector, target, promptDisplay, script, fontSize](const QRectF& area) {
            if (m_areaSelector != selector) return;
            closeAreaSelector();
            if (!target || area.isEmpty() || !QGuiApplication::screens().contains(target)) return;
            m_recordingManager->startScreenRecording(target.data(), area, promptDisplay, script, fontSize);
        });
    connect(selector, &SnapTray::QmlRecordingAreaSelector::setupRequested, this,
        [this, selector, target, promptDisplay, script, fontSize,
         geometry = screen->geometry(), dpr = screen->devicePixelRatio()](const QRectF& area, int ratio) {
            if (m_areaSelector != selector) return;
            closeAreaSelector();
            m_areaDraft = AreaDraft{target, geometry, dpr, area, ratio};
            startScreenRecordingFlow(target, promptDisplay, script, fontSize);
        });
    connect(selector, &SnapTray::QmlRecordingAreaSelector::cancelled, this, [this, selector]() {
        if (m_areaSelector == selector) closeAreaSelector();
    });
    m_recordingManager->rememberPreviousApp();
    selector->start(screen, promptDisplay.data());
    updateRecordingActionText();
}

bool MainApplication::recordingSetupActive() const
{
    return m_screenPickerDialog || m_areaSelector;
}

void MainApplication::returnFocusAfterLibrary(bool openedPin)
{
    // The new pin keeps the keyboard, even over a capture still on screen.
    if (openedPin) return;
    // Wait until the window is gone and a replay it opened has focus.
    QTimer::singleShot(0, this, [this] {
        if (recordingSetupActive() || m_captureManager->focusVisibleCapture()) return;
        SnapTray::PreviousAppFocus::returnToLastUsedApp();
    });
}

void MainApplication::returnFocusAfterRecordingSetup()
{
    // The area selector or a recording may follow. A recording that is starting
    // keeps focus until it is ready.
    QTimer::singleShot(0, this, [this] {
        if (m_recordingManager && !recordingSetupActive()) m_recordingManager->returnToPreviousApp();
    });
}

void MainApplication::closeAreaSelector()
{
    if (!m_areaSelector) return;
    SnapTray::QmlRecordingAreaSelector* selector = m_areaSelector;
    m_areaSelector = nullptr;
    selector->close();
    selector->deleteLater();
    updateRecordingActionText();
    returnFocusAfterRecordingSetup();
}

void MainApplication::onScreenPickerCancelled()
{
    closeScreenPicker();
}

void MainApplication::onScreenPickerClosed(SnapTray::QmlDialog* dialog)
{
    if (m_screenPickerDialog == dialog) {
        m_areaDraft.reset();
        m_screenPickerDialog = nullptr;
        m_screenPickerViewModel = nullptr;
    }

    if (dialog) {
        dialog->deleteLater();
    }

    updateRecordingActionText();
    returnFocusAfterRecordingSetup();
}

void MainApplication::closeScreenPicker()
{
    m_areaDraft.reset();
    QPointer<SnapTray::QmlDialog> dialog = m_screenPickerDialog;
    m_screenPickerDialog = nullptr;
    m_screenPickerViewModel = nullptr;

    if (dialog) {
        dialog->close();
    }

    updateRecordingActionText();
}
