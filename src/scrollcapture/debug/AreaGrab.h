#pragma once

#include "AreaMosaic.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>

class QQuickView;
class QScreen;
class QWindow;

namespace SnapTray {

// Only grab and estimate run on the worker. They capture value types, never
// an overlay or a session object that could disappear while a request runs.
struct AreaSource {
    std::function<bool(QWindow*)> valid;
    std::function<QImage()> grab;
    std::function<QPoint(const QImage&, const QImage&)> estimate;
    std::function<QPoint()> pointer;
    std::function<bool()> canScroll;
    std::function<bool(QWindow*, QPoint, bool, int)> wheel;
};

#ifdef Q_OS_MACOS
AreaSource macAreaSource(QRect screenRegion, QWindow* selector);
#endif

class AreaGrab final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString hint READ hint NOTIFY changed)
    Q_PROPERTY(QRect box READ box NOTIFY changed)
    Q_PROPERTY(QImage preview READ preview NOTIFY changed)
    Q_PROPERTY(int mode READ mode NOTIFY changed)
    Q_PROPERTY(int direction READ direction NOTIFY changed)
    Q_PROPERTY(int length READ length NOTIFY changed)
    Q_PROPERTY(bool permission READ permission NOTIFY changed)
    Q_PROPERTY(bool working READ working NOTIFY changed)
public:
    using Factory = std::function<AreaSource(QRect, QWindow*)>;
    AreaGrab(QScreen* screen, Factory factory, QObject* parent);
    ~AreaGrab() override;
    void open();
    void close();
    QString hint() const { return m_hint; }
    QRect box() const { return m_box; }
    QImage preview() const { return m_preview; }
    int mode() const { return m_mode; }
    int direction() const { return m_direction; }
    int length() const { return m_mosaic.length(); }
    bool permission() const { return m_permission; }
    bool working() const { return m_done; }
    Q_INVOKABLE void begin(QRectF local);
    Q_INVOKABLE void automatic(bool horizontal);
    Q_INVOKABLE void settings();
    Q_INVOKABLE void finish();
signals:
    void changed();
    void cancelled();
    void ready(QImage image, QString warning);
private:
    bool show(QQuickView* view, const QString& name, QRect bounds);
    void showPicker(bool allowed);
    void sample();
    void updateHint(const QString& message);
    void deliver();
    bool valid() const;
    QPointer<QScreen> m_screen;
    QRect m_bounds;
    QRect m_box;
    Factory m_factory;
    AreaSource m_source;
    QPointer<QQuickView> m_overlay;
    QPointer<QQuickView> m_panel;
    AreaMosaic m_mosaic;
    AreaMosaic::Axis m_mode = AreaMosaic::Detect;
    AreaMosaic::Axis m_direction = AreaMosaic::Detect;
    QImage m_preview;
    QImage m_unmatched;
    QString m_hint;
    QTimer m_timer;
    qreal m_scale = 1;
    bool m_permission = false;
    bool m_busy = false;
    bool m_done = false;
    bool m_closed = false;
    bool m_partial = false;
    bool m_pendingWheel = false;
    int m_still = 0;
    int m_misses = 0;
};
} // namespace SnapTray
