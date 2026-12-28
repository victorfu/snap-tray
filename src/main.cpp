#include "PlatformFeatures.h"
#ifdef Q_OS_MACOS
#include "platform/ForegroundSegmentation.h"
#include "platform/ForegroundSegmentationWorker.h"
#endif
#include <QLocalSocket>
#include "MainApplication.h"
#include "SnapTrayApplication.h"
#include "AutoLaunchManager.h"
#include "SingleInstanceGuard.h"
#include "cli/CLIHandler.h"
#include "cli/CaptureOutputHelper.h"
#include "platform/PlatformCapabilities.h"
#include "platform/QtQuickBackendPolicy.h"
#include "settings/LanguageManager.h"
#include "settings/Settings.h"
#include "version.h"

#if defined(Q_OS_LINUX)
#include "platform/LinuxDesktopEnvironment.h"
#include "platform/LinuxClipboardOwner.h"
#include "platform/LinuxQtQuickSmokeCheck.h"
#include "platform/LinuxRecordingSmokeCheck.h"
#endif

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif

#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QFontDatabase>
#include <QOperatingSystemVersion>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QtQml/qqmlextensionplugin.h>

// Import static QML plugin so the linker includes SnapTrayQml types.
Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

bool shouldBypassRuntimeGuardForMetadataCommand(const QStringList& arguments)
{
    return arguments.size() >= 2 &&
        (arguments.at(1) == QStringLiteral("--help") ||
         arguments.at(1) == QStringLiteral("-h") ||
         arguments.at(1) == QStringLiteral("--version") ||
         arguments.at(1) == QStringLiteral("-v"));
}

int reportUnsupportedRuntime(const QString& message)
{
    QTextStream err(stderr);
    err << "Error: " << message << "\n";
    return 1;
}

} // namespace

int main(int argc, char* argv[])
{
#if defined(Q_OS_LINUX)
    SnapTray::applyLinuxDesktopEnvironment();
#endif

#ifdef Q_OS_MACOS
    if (argc == 4 && qstrcmp(argv[1], SnapTray::SegmentationWorker::kArgument) == 0) {
        QCoreApplication app(argc, argv);
        return SnapTray::SegmentationWorker::execute(app.arguments(), SnapTray::generateForegroundMask);
    }
#endif
    SnapTray::applyQtQuickGraphicsBackendPolicy(
        SnapTray::currentQtQuickGraphicsBackendPolicy());

    // Check for CLI arguments before creating QApplication
    QStringList arguments;
#ifdef Q_OS_WIN
    // The CRT's narrow argv may already have lost characters in a file path.
    int count = 0;
    auto** wideArgs = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wideArgs) {
        qCritical() << "Could not read the Windows command line";
        return 1;
    }
    for (int i = 0; i < count; ++i) {
        arguments.append(QString::fromWCharArray(wideArgs[i]));
    }
    LocalFree(wideArgs);
#else
    for (int i = 0; i < argc; ++i) {
        arguments.append(QString::fromLocal8Bit(argv[i]));
    }
#endif

#if defined(Q_OS_LINUX)
    // Exercise the deployed Qt Quick runtime without starting the tray app or
    // touching settings. Packaging uses the offscreen QPA platform on CI.
    if (arguments.size() == 2 &&
        arguments.at(1) == QStringLiteral("--internal-recording-smoke-check")) {
        QGuiApplication app(argc, argv);
        return SnapTray::runLinuxRecordingSmokeCheck();
    }
    if (arguments.size() == 2 &&
        arguments.at(1) == QStringLiteral("--internal-qt-quick-smoke-check")) {
        QGuiApplication app(argc, argv);
        return SnapTray::runLinuxQtQuickSmokeCheck();
    }

    if (SnapTray::isLinuxClipboardOwnerRequest(arguments)) {
        QGuiApplication app(argc, argv);
        if (!SnapTray::currentPlatformCapabilities().isRuntimeSupported) return 1;
        return SnapTray::runLinuxClipboardOwner(arguments);
    }
#endif

    if (shouldBypassRuntimeGuardForMetadataCommand(arguments)) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(SnapTray::kApplicationName);
        app.setOrganizationName(SnapTray::kOrganizationName);
        app.setApplicationVersion(SNAPTRAY_VERSION);

        SnapTray::CLI::CLIHandler cliHandler;
        auto result = cliHandler.process(arguments);

        QTextStream out(stdout);
        QTextStream err(stderr);
        if (result.isSuccess()) {
            out << result.message << "\n";
        }
        else {
            err << "Error: " << result.message << "\n";
        }

        return static_cast<int>(result.code);
    }

    // CLI mode: process command and exit
    if (SnapTray::CLI::CLIHandler::hasArguments(arguments)) {
        // Use QApplication for full GUI compatibility (clipboard, screen capture)
        QApplication app(argc, argv);
        app.setApplicationName(SnapTray::kApplicationName);
        app.setOrganizationName(SnapTray::kOrganizationName);
        app.setApplicationVersion(SNAPTRAY_VERSION);

        const auto capabilities = SnapTray::currentPlatformCapabilities();
        if (!capabilities.isRuntimeSupported &&
            !shouldBypassRuntimeGuardForMetadataCommand(arguments)) {
            return reportUnsupportedRuntime(capabilities.unsupportedRuntimeMessage);
        }

        // Ensure settings migration/cleanup runs in CLI mode as well.
        (void)SnapTray::getSettings();

        SnapTray::CLI::CLIHandler cliHandler;
        auto result = cliHandler.process(arguments);

        // Output result
        QTextStream out(stdout);
        QTextStream err(stderr);

        for (const QString& warning : std::as_const(result.warnings)) {
            err << "Warning: " << warning << "\n";
        }
        err.flush();

        if (!result.data.isEmpty()) {
            // Binary data (--raw)
            if (!SnapTray::CLI::writeRawOutputToStdout(result.data)) {
                err << "Error: Failed to write raw image to stdout\n";
                result.code = SnapTray::CLI::CLIResult::Code::FileError;
            }
        }
        else if (!result.message.isEmpty()) {
            if (result.isSuccess()) {
                out << result.message << "\n";
            }
            else {
                err << "Error: " << result.message << "\n";
            }
        }

        // Run brief event loop to allow clipboard operations to complete
        // This is necessary on macOS where clipboard uses pasteboard promises
        // 250ms gives sufficient time for the pasteboard to persist the data
        QTimer::singleShot(250, &app, &QApplication::quit);
        app.exec();

        return static_cast<int>(result.code);
    }

    // GUI mode: standard application startup
    SnapTrayApplication app(argc, argv);

    // Critical: Don't quit when last window closes (we're a tray app)
    app.setQuitOnLastWindowClosed(false);

    // Set application metadata
    app.setApplicationName(SnapTray::kApplicationName);
    app.setOrganizationName(SnapTray::kOrganizationName);
    app.setApplicationVersion(SNAPTRAY_VERSION);

    const auto capabilities = SnapTray::currentPlatformCapabilities();
    if (!capabilities.isRuntimeSupported) {
        return reportUnsupportedRuntime(capabilities.unsupportedRuntimeMessage);
    }

    // Run settings migration/cleanup during startup.
    (void)SnapTray::getSettings();

    // Load translations before any UI creation
    auto& langManager = LanguageManager::instance();
    const QString savedLanguage = langManager.loadLanguage();
    if (!langManager.loadTranslation(savedLanguage)) {
        qWarning() << "Failed to load translation for language:" << savedLanguage
                   << "- falling back to English";
    }

#ifdef Q_OS_WIN
    // Use the selected UI language even when Windows uses a different CJK locale.
    QString family;
    if (savedLanguage == QStringLiteral("zh_TW") || savedLanguage == QStringLiteral("zh_HK")) {
        family = QStringLiteral("Microsoft JhengHei UI");
    } else if (savedLanguage == QStringLiteral("zh_CN")) {
        family = QStringLiteral("Microsoft YaHei UI");
    }
    if (!family.isEmpty() && QFontDatabase::hasFamily(family)) {
        auto font = app.font();
        font.setFamily(family);
        app.setFont(font);
    }
#endif

    // Single instance check
    SingleInstanceGuard guard(SNAPTRAY_APP_BUNDLE_ID);
    if (!guard.tryLock()) {
        // Another instance is already running, notify it and exit
        qDebug() << "Another instance of SnapTray is already running. Exiting.";
        guard.sendActivateMessage();
        return 0;
    }

    AutoLaunchManager::syncWithPreference();

    MainApplication mainApp;

    QObject::connect(
        &guard, &SingleInstanceGuard::activateRequested, &mainApp, &MainApplication::activate);

    // Connect CLI command handler
    QObject::connect(
        &guard,
        &SingleInstanceGuard::commandReceived,
        &mainApp,
        &MainApplication::handleCLICommand);

    mainApp.initialize();
    PlatformFeatures::cleanClipboardImageFiles();
#ifdef Q_OS_LINUX
    // Confirm only after single-instance ownership and tray initialization.
    const auto updateAck = qEnvironmentVariable("SNAPTRAY_UPDATE_ACK");
    const auto updateToken = qgetenv("SNAPTRAY_UPDATE_TOKEN");
    qunsetenv("SNAPTRAY_UPDATE_ACK");
    qunsetenv("SNAPTRAY_UPDATE_TOKEN");
    if (updateAck.startsWith("snaptray-update-") && !updateToken.isEmpty()) {
        QLocalSocket socket;
        socket.connectToServer(updateAck);
        if (socket.waitForConnected(1000)) {
            socket.write(updateToken);
            socket.waitForBytesWritten(1000);
        }
    }
#endif

    return app.exec();
}
