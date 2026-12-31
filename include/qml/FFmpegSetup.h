#pragma once
#include <QObject>
#include <functional>

namespace SnapTray {
class FFmpegSetup final : public QObject
{
    Q_OBJECT
public:
    // Returns true when the caller can proceed immediately. Otherwise resume
    // the original action only after a successful, explicit retry.
    static bool installed();
    static bool ensure(QObject* owner, std::function<void()> retry);
    Q_INVOKABLE void copyCommand();
    Q_INVOKABLE void cancel() { emit dismissed(); }
    Q_INVOKABLE bool retry();
    Q_PROPERTY(QString command READ command CONSTANT)
    QString command() const { return QStringLiteral("sudo apt install ffmpeg"); }
signals:
    void dismissed();
    void ready();
};
}
