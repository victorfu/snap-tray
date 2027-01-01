#pragma once

#include <QProcess>
#include <functional>
#include <atomic>

namespace SnapTray::FFmpeg {
QString executable(const QString& name = QStringLiteral("ffmpeg"));
QString installationHint();
QStringList passthroughTiming(const std::atomic_bool* cancelled = nullptr);
class Process final : public QProcess
{
public:
    using QProcess::QProcess;
    ~Process() override;
    bool launch(const QStringList& arguments, const QString& tool = QStringLiteral("ffmpeg"));
    bool complete(int timeoutMs = 10000);
    QString failure() const;
    std::function<void(const QByteArray&)> onStderr;
private:
    QByteArray diagnostics;
};

QByteArray query(const QString& tool, const QStringList& arguments, QString* error = nullptr);
}
