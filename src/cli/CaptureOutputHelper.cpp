#include "cli/CaptureOutputHelper.h"

#include "ImageColorSpaceHelper.h"
#include "PlatformFeatures.h"
#include "cli/IPCProtocol.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/FileSettingsManager.h"
#include "utils/CoordinateHelper.h"
#include "utils/FilenameTemplateEngine.h"
#include "utils/ImageSaveUtils.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QScreen>
#include <QThread>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace SnapTray {
namespace CLI {
bool writeRawOutputToStdout(const QByteArray& data)
{
#ifdef Q_OS_WIN
    // QIODevice's binary mode does not disable the CRT's LF translation.
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) {
        return false;
    }
#endif
    QFile output;
    return output.open(stdout, QIODevice::WriteOnly)
        && output.write(data) == data.size()
        && output.flush();
}

namespace {

QString resolveCaptureType(const CaptureMetadata& metadata)
{
    return metadata.captureType.isEmpty() ? QStringLiteral("Screenshot") : metadata.captureType;
}

QImage prepareImageForRawOrSave(const QPixmap& screenshot,
                                QScreen* sourceScreen,
                                bool preserveAlpha)
{
    const QImage::Format format = preserveAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32;
    return tagImageWithScreenColorSpace(
        screenshot.toImage().convertToFormat(format), sourceScreen);
}

QImage prepareImageForClipboard(const QPixmap& screenshot, QScreen* sourceScreen)
{
    return tagImageWithScreenColorSpace(
        screenshot.toImage().convertToFormat(QImage::Format_ARGB32), sourceScreen);
}

QString resolveOutputFilePath(
    const QPixmap& screenshot, const CaptureOutputOptions& options, const CaptureMetadata& metadata,
    ImageSaveUtils::UniqueSaveSpec* uniqueSpec)
{
    if (!options.outputFile.isEmpty()) {
        return options.outputFile;
    }

    QString savePath = options.savePath;
    if (savePath.isEmpty()) {
        savePath = FileSettingsManager::instance().loadScreenshotPath();
    }

    const qreal dpr = screenshot.devicePixelRatio() > 0.0 ? screenshot.devicePixelRatio() : 1.0;
    const QSize logicalSize = CoordinateHelper::toLogical(screenshot.size(), dpr);
    const int monitorIndex = metadata.sourceScreen
        ? QGuiApplication::screens().indexOf(metadata.sourceScreen)
        : -1;

    auto& fileSettings = FileSettingsManager::instance();
    FilenameTemplateEngine::Context context;
    context.type = resolveCaptureType(metadata);
    context.prefix = fileSettings.loadFilenamePrefix();
    context.width = logicalSize.width();
    context.height = logicalSize.height();
    context.monitor = monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown");
    context.windowTitle = QString();
    context.appName = QString();
    context.regionIndex = -1;
    context.ext = QStringLiteral("png");
    context.dateFormat = fileSettings.loadDateFormat();
    context.outputDir = savePath;
    *uniqueSpec = {savePath, fileSettings.loadFilenameTemplate(), context};

    return FilenameTemplateEngine::buildUniqueFilePath(
        savePath, uniqueSpec->filenameTemplate, context);
}

} // namespace

QPixmap grabDesktopForCommand(QScreen* screen)
{
    // These commands grab in a separate process. X11 has no per-window
    // capture exclusion, so wait for the tray to unmap its card first.
    if (RegionCaptureSettingsManager::instance().postCaptureCard()) {
        IPCProtocol ipc;
        if (ipc.isMainInstanceRunning()) {
            const IPCMessage dismiss{IPCProtocol::kDismissCaptureCard, {}};
            if (!ipc.sendCommand(dismiss, true, IPCProtocol::kConnectionTimeout).success)
                return {};
        }
    }
    return screen->grabWindow(0);
}

void applyOptionalDelay(int delayMs)
{
    if (delayMs > 0) {
        QThread::msleep(delayMs);
    }
}

CLIResult emitCaptureOutput(
    const QPixmap& screenshot, const CaptureOutputOptions& options, const CaptureMetadata& metadata)
{
    // Process pending events to ensure Qt subsystems are ready
    QCoreApplication::processEvents();

    if (options.toRaw) {
        QImage rawImage =
            prepareImageForRawOrSave(screenshot, metadata.sourceScreen, options.preserveAlpha);

        QByteArray data;
        QBuffer buffer(&data);
        if (!buffer.open(QIODevice::WriteOnly) || !rawImage.save(&buffer, "PNG") || data.isEmpty()) {
            return CLIResult::error(CLIResult::Code::FileError, QStringLiteral("Failed to encode PNG"));
        }
        return CLIResult::withData(data);
    }

    if (options.toClipboard) {
        QImage clipboardImage = prepareImageForClipboard(screenshot, metadata.sourceScreen);

        // Use native clipboard API for reliable persistence in CLI mode
        QString error;
        if (PlatformFeatures::instance().copyImageToClipboardPersistently(clipboardImage, &error)) {
            return CLIResult::success("Screenshot copied to clipboard");
        }
        return CLIResult::error(CLIResult::Code::GeneralError,
            error.isEmpty() ? QStringLiteral("Failed to copy to clipboard") : error);
    }

    ImageSaveUtils::UniqueSaveSpec uniqueSpec;
    QString filePath = resolveOutputFilePath(screenshot, options, metadata, &uniqueSpec);

    // Ensure directory exists
    QDir().mkpath(QFileInfo(filePath).absolutePath());

    QImage image =
        prepareImageForRawOrSave(screenshot, metadata.sourceScreen, options.preserveAlpha);
    ImageSaveUtils::Error saveError;
    bool success;
    if (options.outputFile.isEmpty()) {
        const auto saved = ImageSaveUtils::saveImageUnique(image, uniqueSpec, QByteArrayLiteral("PNG"));
        filePath = saved.filePath;
        saveError = saved.error;
        success = saved.success;
    } else {
        success = ImageSaveUtils::saveImageAtomically(image, filePath, QByteArrayLiteral("PNG"), &saveError);
    }
    if (!success) {
        const QString detail = saveError.stage.isEmpty()
            ? (saveError.message.isEmpty() ? QStringLiteral("Unknown error") : saveError.message)
            : QStringLiteral("%1: %2").arg(saveError.stage, saveError.message);
        return CLIResult::error(
            CLIResult::Code::FileError,
            QStringLiteral("Failed to save screenshot to: %1 (%2)").arg(filePath, detail));
    }

    return CLIResult::success(QString("Screenshot saved to: %1").arg(filePath));
}

} // namespace CLI
} // namespace SnapTray
