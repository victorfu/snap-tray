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
    enum class Action { Record, Recover, OpenProject, Save };
    static bool ensure(QObject* owner, Action action, std::function<void()> retry);
    Q_PROPERTY(QString title READ title CONSTANT)
    QString title() const;
    Q_INVOKABLE void copyCommand();
    Q_INVOKABLE void cancel() { emit dismissed(); }
    Q_INVOKABLE bool retry();
    Q_PROPERTY(QString command READ command CONSTANT)
    QString command() const { return QStringLiteral("sudo apt install ffmpeg"); }
signals:
    void dismissed();
    void ready();
private:
    explicit FFmpegSetup(Action action) : m_action(action) {}
    Action m_action;
    QMetaObject::Connection m_continuation;
};
}
