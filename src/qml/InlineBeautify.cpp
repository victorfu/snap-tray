#include "qml/InlineBeautify.h"
#include "beautify/BeautifyRenderer.h"
#include "utils/CoordinateHelper.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPainterPath>
#include <QWidget>

namespace SnapTray {
InlineBeautify::InlineBeautify(QObject* parent) : BeautifyPanelBackend(parent) {}

QPixmap InlineBeautify::selection(const QPixmap& background, const QRect& rect, qreal dpr)
{
    const auto pixels = CoordinateHelper::selectionPixels(rect, dpr, background.size());
    if (pixels != m_pixels || m_backgroundKey != background.cacheKey()) {
        m_pixels = pixels;
        m_backgroundKey = background.cacheKey();
        m_crop = pixels.isEmpty() ? QPixmap() : background.copy(pixels);
        m_crop.setDevicePixelRatio(dpr);
    }
    return m_crop;
}

QRect InlineBeautify::fitFrame(const QRect& selection, const QRect& viewport) const
{
    // Keep the natural size when possible. Reserve room for the dimension
    // label and both floating bars without feeding the scale back into export.
    constexpr int edge = 12;
    constexpr int labelRoom = 42;
    constexpr int toolbarRoom = 100;
    const auto room = viewport.adjusted(edge, labelRoom, -edge, -toolbarRoom);
    if (room.isEmpty() || selection.isEmpty()) return selection;
    auto size = BeautifyRenderer::calculateOutputSize(selection.size(), settings());
    if (size.width() > room.width() || size.height() > room.height())
        size.scale(room.size(), Qt::KeepAspectRatio);
    QRect frame(QPoint(), size);
    frame.moveCenter(selection.center());
    frame.moveLeft(qBound(room.left(), frame.left(), room.right() - size.width() + 1));
    frame.moveTop(qBound(room.top(), frame.top(), room.bottom() - size.height() + 1));
    return frame;
}

void InlineBeautify::paint(QPainter& painter, const QRect& bounds, const QPixmap& source,
                           QSize logicalSource, const QRect& target)
{
    m_bounds = bounds;
    m_frame = target.isEmpty() ? bounds : target;
    m_content = bounds;
    if (bounds.isEmpty() || source.isNull() || logicalSource.isEmpty() || !imageReady()) return;
    const auto look = settings();
    const auto output = BeautifyRenderer::calculateOutputSize(logicalSource, look);
    const auto inset = BeautifyRenderer::calculateInsetRect(output, logicalSource, look);
    const qreal factor = qMin(qreal(m_frame.width()) / output.width(), qreal(m_frame.height()) / output.height());
    const QPoint offset((m_frame.width() - int(output.width() * factor)) / 2,
                        (m_frame.height() - int(output.height() * factor)) / 2);
    m_content = QRectF(m_frame.topLeft() + offset + QPointF(inset.topLeft()) * factor, QSizeF(inset.size()) * factor);
    QPixmap preview = source;
    preview.setDevicePixelRatio(qreal(source.width()) / logicalSource.width());
    BeautifyRenderer::render(painter, m_frame, preview, look, backgroundPreview(), originalBackgroundSize());

    // Draw live annotations in their original coordinate system.
    painter.translate(m_content.topLeft());
    painter.scale(m_content.width() / bounds.width(), m_content.height() / bounds.height());
    painter.translate(-bounds.topLeft());
    QPainterPath path;
    const qreal radius = look.cornerRadius * qreal(bounds.width()) / logicalSource.width();
    path.addRoundedRect(bounds, radius, radius);
    painter.setClipPath(path, Qt::IntersectClip);
}

QPointF InlineBeautify::toDocument(QPointF pos) const
{
    if (m_content.isEmpty()) return pos;
    const auto delta = pos - m_content.topLeft();
    return m_bounds.topLeft() + QPointF(delta.x() * m_bounds.width() / m_content.width(),
                                       delta.y() * m_bounds.height() / m_content.height());
}

bool InlineBeautify::dispatchMouse(QEvent* event, QWidget* host, bool drawing)
{
    if (m_dispatching || m_content.isEmpty() || (!drawing && !m_dragging)) return false;
    if (event->type() != QEvent::MouseMove && event->type() != QEvent::MouseButtonPress &&
        event->type() != QEvent::MouseButtonRelease && event->type() != QEvent::MouseButtonDblClick) return false;
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() != Qt::LeftButton && event->type() != QEvent::MouseMove) return false;
    if (!m_dragging && !contains(mouse->position())) return QRectF(m_frame).contains(mouse->position()) || QRectF(m_bounds).contains(mouse->position());
    const QPointF pos = toDocument(mouse->position());
    QMouseEvent mapped(event->type(), pos, pos, mouse->globalPosition(), mouse->button(),
                       mouse->buttons(), mouse->modifiers(), mouse->pointingDevice());
    mapped.setTimestamp(mouse->timestamp());
    if (event->type() == QEvent::MouseButtonPress) m_dragging = true;
    if (event->type() == QEvent::MouseButtonRelease) m_dragging = false;
    QPointer<InlineBeautify> guard(this);
    m_dispatching = true;
    QApplication::sendEvent(host, &mapped);
    if (guard) {
        m_dispatching = false;
        host->update(m_bounds);
    }
    return true;
}
}
