#pragma once

#include "qml/BeautifyPanelBackend.h"
#include <QTransform>

class QMouseEvent;
class QPainter;

namespace SnapTray {

// The appearance lives with a capture or pin, independently of tool selection.
// Preview transforms never enter the annotation document or export pipeline.
class InlineBeautify final : public BeautifyPanelBackend
{
    Q_OBJECT
public:
    explicit InlineBeautify(QObject* parent);
    QRect fitFrame(const QRect& selection, const QRect& viewport) const;
    void paint(QPainter& painter, const QRect& bounds, const QPixmap& source, QSize logicalSource,
               const QRect& target = {});
    QPointF toDocument(QPointF position) const;
    bool contains(QPointF position) const { return m_content.contains(position); }
    bool dispatchMouse(QEvent* event, QWidget* host, bool drawing);
    QPixmap selection(const QPixmap& background, const QRect& rect, qreal dpr);
    Q_INVOKABLE void customize() { emit customizeRequested(); }
    Q_INVOKABLE void disable() { emit disableRequested(); }

signals:
    void customizeRequested();
    void disableRequested();

private:
    QRectF m_content;
    QRect m_bounds;
    QRect m_frame;
    QPixmap m_crop;
    QRect m_pixels;
    qint64 m_backgroundKey = 0;
    bool m_dispatching = false;
    bool m_dragging = false;
};
}
