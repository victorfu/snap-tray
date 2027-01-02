#pragma once

#include "AreaMosaic.h"
#include <QObject>
#include <QQuickPaintedItem>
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
    AreaMosaic::Estimate estimate;
    std::function<QPoint()> pointer;
    std::function<bool()> canScroll;
    std::function<bool(QWindow*, QPoint, bool, int)> wheel;
};

#ifdef Q_OS_MACOS
std::optional<QPoint> macAreaTranslation(const QImage& previous, const QImage& frame);
AreaSource macAreaSource(QRect screenRegion, QWindow* selector);
#endif

class AreaPreview : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QImage image MEMBER m_image NOTIFY imageChanged)
public:
    AreaPreview();
    void paint(QPainter* painter) override;
signals:
    void imageChanged();
private:
    QImage m_image;
};

class AreaGrab final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString hint READ hint NOTIFY changed)
    Q_PROPERTY(QRect toolbar READ toolbar NOTIFY changed)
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
    QRect toolbar() const { return m_toolbar; }
    QRect box() const { return m_box; }
    QImage preview() const { return m_preview; }
    int mode() const { return m_mode; }
    int direction() const { return m_mosaic.moved() ? m_mosaic.visibleAxis() : AreaMosaic::Detect; }
    int length() const { return m_mosaic.length(); }
    bool permission() const { return m_permission; }
    bool working() const { return m_done; }
    void deliveryFailed();
    Q_INVOKABLE void begin(QRectF local, bool classic = false, bool autoDown = false);
    Q_INVOKABLE void automatic(bool horizontal);
    Q_INVOKABLE void settings();
    Q_INVOKABLE void finish();
signals:
    void changed();
    void mismatch();
    void cancelled();
    void ready(QImage image, QString warning);
private:
    bool show(QQuickView* view, const QString& name, QRect bounds);
    void showPicker(bool allowed);
    void sample();
    void updateHint(const QString& message);
    void accept(AreaMosaic mosaic, AreaMosaic::Result result, QImage preview);
    bool inside() const;
    bool valid() const;
    QPointer<QScreen> m_screen;
    QRect m_bounds;
    QRect m_box;
    QRect m_toolbar;
    Factory m_factory;
    AreaSource m_source;
    QPointer<QQuickView> m_overlay;
    QPointer<QQuickView> m_panel;
    AreaMosaic m_mosaic;
    AreaMosaic::Axis m_mode = AreaMosaic::Detect;
    QImage m_preview;
    QString m_hint;
    QTimer m_timer;
    QTimer m_notice;
    bool m_startAutomatic = false;
    unsigned m_generation = 0;
    bool m_newSeed = false;
    bool m_classic = false;
    bool m_permission = false;
    bool m_busy = false;
    bool m_done = false;
    bool m_closed = false;
    bool m_partial = false;
    int m_unreadable = 0;
};
} // namespace SnapTray
