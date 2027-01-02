#pragma once

#include <QObject>
#include <QList>
#include <QPointer>
#include <QRect>

class QQuickView;
class QQuickItem;
class QScreen;

namespace SnapTray {

// Chooses an area of one screen before recording (#194). A recording-only
// overlay (the screenshot Region Selector has no recording semantics): it
// covers `screen`, and the area never crosses to another screen.
class QmlRecordingAreaSelector : public QObject
{
    Q_OBJECT

public:
    explicit QmlRecordingAreaSelector(QObject* parent = nullptr);
    ~QmlRecordingAreaSelector() override;

    void start(QScreen* screen, QScreen* prompter = nullptr);
    void close();
    QScreen* screen() const { return m_screen; }
    // For tests: the QML root.
    QQuickItem* rootItem() const { return m_rootItem; }

signals:
    // Logical, global coordinates on screen(), unrounded: at 150% a pixel
    // edge can be 233.33 logical (#210).
    void areaChosen(const QRectF& area);
    void cancelled();
    void setupRequested(const QRectF& localArea, int ratioIndex);

private slots:
    void onAccepted(qreal x, qreal y, qreal width, qreal height);
    void onFullScreenChosen();
    void settleSelection();
    void cancelOnce();
    void returnToSetup();

private:
    void submit(const QRectF& area, bool fullScreen);
    bool showEffectiveArea(const QRectF& area);

    QQuickView* m_view = nullptr;
    QQuickItem* m_rootItem = nullptr;
    QPointer<QScreen> m_screen;
    bool m_terminal = true;
    quint64 m_generation = 0;
    QRect m_geometry;
    qreal m_dpr = 1;
    QList<QScreen*> m_displays;
    bool m_editMode = false;
    int m_keyMode = 0;
    bool m_keepProject = false;
    QMetaObject::Connection m_removed;
    QMetaObject::Connection m_resized;
};

} // namespace SnapTray
