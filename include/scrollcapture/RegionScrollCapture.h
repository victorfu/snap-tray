#pragma once
#include "scrollcapture/ScrollEngines.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <functional>

class PinWindowManager;
class QQuickView;
class tst_MainApplicationTrayMenu;

namespace SnapTray {
enum class ScrollMode { Down, Up, Manual };

class RegionScrollCapture final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(int pixels READ pixels NOTIFY changed)
    Q_PROPERTY(bool upward READ upward NOTIFY changed)
    Q_PROPERTY(bool manual READ manual NOTIFY changed)
    Q_PROPERTY(bool tooFast READ tooFast NOTIFY changed)
    Q_PROPERTY(bool moving READ moving NOTIFY changed)
    Q_PROPERTY(bool permission READ permission NOTIFY changed)
public:
    explicit RegionScrollCapture(PinWindowManager* pins, QObject* parent = nullptr);
    ~RegionScrollCapture() override;
    void start(QScreen* screen, ScrollMode mode);
    bool active() const { return m_view != nullptr; }
    QString message() const { return m_message; }
    int pixels() const { return m_manual ? m_hand.height() : m_auto.height(); }
    bool moving() const { return pixels() > reference().height(); }
    bool tooFast() const { return m_tooFast; }
    bool upward() const { return m_upward; }
    bool manual() const { return m_manual; }
    bool permission() const { return m_permission; }
    Q_INVOKABLE void requestClose();
    Q_INVOKABLE void openPermissions();
    Q_INVOKABLE void select(QRectF local, bool upward, bool manual);
    Q_INVOKABLE void finish();
signals:
    void changed();
    void activeChanged();
private:
    friend class ::tst_MainApplicationTrayMenu;
    void show(QQuickView* view, const QString& name, const QRect& bounds);
    void hide();
    void sample();
    void accept(const QImage& image, std::optional<int> shift);
    const QImage& reference() const { return m_manual ? m_hand.reference() : m_auto.reference(); }
    void waitForManualFrame();
    void stop(const QString& reason = {});
    void reset();
    void hint(const QString& text);
    PinWindowManager* m_pins;
    QPointer<QScreen> m_screen;
    QPointer<QQuickView> m_view;
    QRect m_screenBounds;
    QTimer m_timer;
    QString m_message;
    bool m_manual = false;
    bool m_upward = false;
    bool m_permission = false;
    bool m_busy = false;
    bool m_finishing = false;
    bool m_finalGrabPending = false;
    std::optional<QPoint> m_originalCursor;
    QPoint m_scrollPoint;
    int m_step = 0;
    int m_unchanged = 0;
    int m_misses = 0;
    quint64 m_generation = 0;
    snaptray::scrollcapture::AutomaticCapture m_auto;
    snaptray::scrollcapture::ManualCapture m_hand;
    QElapsedTimer m_idle;
    QElapsedTimer m_sampleTime;
    QElapsedTimer m_warning;
    int m_wheelHint = 0;
    std::function<void()> m_removeWheelMonitor;
    bool m_tooFast = false;
    std::function<bool()> m_valid;
    std::function<QImage()> m_grab;
    std::function<bool(int)> m_scroll;
};
} // namespace SnapTray
