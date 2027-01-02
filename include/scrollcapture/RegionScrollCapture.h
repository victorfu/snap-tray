#pragma once
#include "scrollcapture/StripCapture.h"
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
    Q_PROPERTY(bool permission READ permission NOTIFY changed)
public:
    explicit RegionScrollCapture(PinWindowManager* pins, QObject* parent = nullptr);
    ~RegionScrollCapture() override;
    void start(QScreen* screen, ScrollMode mode);
    bool active() const { return m_view != nullptr; }
    QString message() const { return m_message; }
    int pixels() const { return m_capture.height(); }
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
    void accept(const QImage& image, int shift);
    void stop(const QString& reason = {});
    void reset();
    void hint(const QString& text);
    PinWindowManager* m_pins;
    QPointer<QScreen> m_screen;
    QPointer<QQuickView> m_view;
    QRect m_screenBounds;
    qreal m_scale = 1;
    QTimer m_timer;
    QString m_message;
    bool m_manual = false;
    bool m_upward = false;
    bool m_permission = false;
    bool m_busy = false;
    bool m_finishing = false;
    int m_step = 0;
    int m_unchanged = 0;
    int m_misses = 0;
    quint64 m_generation = 0;
    QImage m_previous;
    snaptray::scrollcapture::StripCapture m_capture;
    std::function<bool()> m_valid;
    std::function<QImage()> m_grab;
    std::function<bool(int)> m_scroll;
};
} // namespace SnapTray
