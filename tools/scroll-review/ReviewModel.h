#pragma once

#include "scrollcapture/ScrollCaptureSession.h"
#include "scrollcapture/ScrollContentAssembler.h"

#include <QObject>
#include <QTimer>

namespace SnapTray {

class ReviewModel final : public QObject
{
    Q_OBJECT
public:
    enum Phase { Selecting, Capturing, Checking, Reviewing, Rejected, Cancelled };
    Q_ENUM(Phase)
    Q_PROPERTY(Phase phase READ phase NOTIFY changed)
    Q_PROPERTY(QString label READ label NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QSize size READ size NOTIFY changed)
    Q_PROPERTY(QRect accepted READ accepted NOTIFY changed)
    Q_PROPERTY(bool canFinish READ canFinish NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool segment READ segment NOTIFY changed)
    Q_PROPERTY(int appearance READ appearance NOTIFY appearanceChanged)

    explicit ReviewModel(const QImage& source = {}, QObject* parent = nullptr);
    bool load(const QString& path);
    Phase phase() const { return m_phase; }
    QString label() const { return m_label; }
    QString error() const { return m_error; }
    const QImage& image() const { return m_result.isNull() ? m_source : m_result; }
    QSize size() const { return image().size(); }
    QRect accepted() const { return m_accepted; }
    bool canFinish() const;
    bool busy() const { return m_pending || m_settle.isActive(); }
    bool segment() const { return !m_result.isNull(); }
    int appearance() const { return m_appearance; }

    Q_INVOKABLE void pickFile();
    Q_INVOKABLE void setAppearance(int mode);
    Q_INVOKABLE void inspect();
    Q_INVOKABLE void start(const QRect& region);
    Q_INVOKABLE void moveTo(int top);
    Q_INVOKABLE void finish();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void reset();

signals:
    void changed();
    void appearanceChanged();
    void sourceChanged();

private:
    using Session = snaptray::scrollcapture::ScrollCaptureSession;
    using Stream = snaptray::scrollcapture::ScrollContentStream;
    void updateAppearance();
    void reject(const QString& reason);
    void clear(Phase phase);
    void append();
    QImage m_source;
    QImage m_result;
    QString m_label;
    QString m_error;
    Phase m_phase = Selecting;
    int m_appearance = 0;
    QRect m_accepted;
    int m_frameHeight = 0;
    int m_requestedTop = 0;
    bool m_pending = false;
    QTimer m_settle;
    Session m_session;
    Session::Attempt m_attempt;
    std::shared_ptr<Stream> m_stream;
};

} // namespace SnapTray
