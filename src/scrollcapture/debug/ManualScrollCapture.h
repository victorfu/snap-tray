#pragma once

#include "scrollcapture/ScrollCaptureSession.h"
#include "scrollcapture/ScrollContentAssembler.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QTimer>

class PinWindowManager;
class tst_MainApplicationTrayMenu;
class QQuickView;
class QScreen;

namespace SnapTray {

struct ScrollTarget {
    qint64 pid = 0;
    quint32 window = 0;
    QRectF bounds;
    bool matches(const ScrollTarget& other) const {
        return window && pid && pid == other.pid && window == other.window && bounds == other.bounds;
    }
};
ScrollTarget scrollTarget(const QRect& area, QQuickView* selector = nullptr);

// Only the visible pixels of a zoomed preview are painted. Very tall
// screenshots can exceed the GPU's maximum texture dimension.
class ScrollRaster : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QImage image MEMBER m_image NOTIFY imageChanged)
    Q_PROPERTY(QRectF region MEMBER m_region NOTIFY regionChanged)
public:
    ScrollRaster();
    void paint(QPainter* painter) override;
signals:
    void imageChanged();
    void regionChanged();
private:
    QImage m_image;
    QRectF m_region;
};

class ManualScrollCapture final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool canFinish READ canFinish NOTIFY changed)
    Q_PROPERTY(bool delivering READ delivering NOTIFY changed)
    Q_PROPERTY(QSize dimensions READ dimensions NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(int pixels READ pixels NOTIFY changed)
    Q_PROPERTY(QImage image READ image NOTIFY changed)
    Q_PROPERTY(QImage thumbnail READ thumbnail NOTIFY changed)
public:
    explicit ManualScrollCapture(PinWindowManager* pins, QObject* parent = nullptr);
    ~ManualScrollCapture() override;
    void start(QScreen* screen);
    bool active() const { return m_phase != Idle; }
    QString status() const;
    QString message() const { return m_message; }
    bool canFinish() const;
    bool delivering() const { return m_delivering; }
    QSize dimensions() const { return m_result.size(); }
    bool busy() const { return m_busy || m_unsettled.isValid(); }
    int pixels() const { return m_rows; }
    QImage image() const { return m_result; }
    QImage thumbnail() const { return m_thumb; }

    Q_INVOKABLE void select(const QRect& local);
    Q_INVOKABLE void begin();
    Q_INVOKABLE void finish();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void save();
    Q_INVOKABLE void pin();

    static QRect placeControls(const QRect& available, const QRect& region);
    static QString append(snaptray::scrollcapture::ScrollContentStream& stream,
                          const QImage& previous, const QImage& frame, int& shift);
signals:
    void activeChanged();
    void changed();
private:
    enum Phase { Idle, Selecting, Ready, Arming, Capturing, Checking, Preview, Failed };
    friend class ::tst_MainApplicationTrayMenu;
    using Session = snaptray::scrollcapture::ScrollCaptureSession;
    using Stream = snaptray::scrollcapture::ScrollContentStream;
    void setPhase(Phase phase, const QString& message = {});
    void closeView();
    bool showView(QQuickView* view, const QString& file, const QRect& bounds);
    void fail(const QString& reason);
    void resetFrames();
    QImage grab() const;
    void poll();
    void acceptFrame(QImage frame);
    void deliverResult(const QString& text);

    PinWindowManager* m_pins;
    QPointer<QQuickView> m_view;
    QPointer<QScreen> m_screen;
    QRect m_screenRect;
    qreal m_scale = 1;
    QRect m_region;
    ScrollTarget m_target;
    QTimer m_timer;
    QElapsedTimer m_unsettled;
    QElapsedTimer m_stable;
    QImage m_candidate, m_previous, m_thumb, m_result;
    int m_rows = 0;
    bool m_busy = false;
    bool m_delivering = false;
    QString m_message;
    Phase m_phase = Idle;
    Session m_session;
    Session::Attempt m_attempt;
    std::shared_ptr<Stream> m_stream;
};
} // namespace SnapTray
