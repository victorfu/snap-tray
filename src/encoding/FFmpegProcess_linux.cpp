#include "encoding/FFmpegProcess.h"
#include <QCoreApplication>
#include <QStandardPaths>

namespace SnapTray::FFmpeg {
namespace {
constexpr int kStartupMs = 3000;
constexpr int kTerminateMs = 500;
constexpr int kDiagnosticBytes = 4096;
}

QString executable(const QString& name)
{
    return QStandardPaths::findExecutable(name);
}

QString installationHint()
{
    return QCoreApplication::translate("FFmpeg", "Install FFmpeg on Ubuntu with sudo apt install ffmpeg.");
}

Process::~Process()
{
    disconnect(this, nullptr, this, nullptr);
    if (state() == NotRunning) return;
    terminate();
    if (!waitForFinished(kTerminateMs)) {
        kill();
        waitForFinished(kTerminateMs);
    }
}

bool Process::launch(const QStringList& arguments, const QString& tool)
{
    const auto path = executable(tool);
    if (path.isEmpty()) {
        diagnostics = installationHint().toUtf8();
        return false;
    }
    auto environment = QProcessEnvironment::systemEnvironment();
    if (environment.contains("APPDIR") || environment.contains("APPIMAGE")) {
        environment.remove("LD_LIBRARY_PATH");
        environment.remove("LD_PRELOAD");
    }
    environment.insert("LC_ALL", "C");
    setProcessEnvironment(environment);
    connect(this, &QProcess::readyReadStandardError, this, [this] {
        const auto chunk = readAllStandardError();
        diagnostics = (diagnostics + chunk).right(kDiagnosticBytes);
        if (onStderr) onStderr(chunk);
    });
    start(path, arguments);
    return waitForStarted(kStartupMs);
}

bool Process::complete(int timeoutMs)
{
    closeWriteChannel();
    return (state() == NotRunning || waitForFinished(timeoutMs))
        && exitStatus() == NormalExit && exitCode() == 0;
}

QString Process::failure() const
{
    if (state() != NotRunning && error() == QProcess::Timedout)
        return QCoreApplication::translate("FFmpeg", "FFmpeg stopped responding.");
    const auto detail = QString::fromUtf8(diagnostics).trimmed();
    if (!detail.isEmpty()) return detail;
    return QCoreApplication::translate("FFmpeg", "FFmpeg failed (%1). %2").arg(exitCode()).arg(errorString());
}

QByteArray query(const QString& tool, const QStringList& arguments, QString* error)
{
    Process process;
    if (!process.launch(arguments, tool) || !process.complete(kStartupMs)) {
        if (error) *error = process.failure();
        return {};
    }
    return process.readAllStandardOutput();
}
}
