#include "annotations/MarkerStroke.h"
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

// ============================================================================
// Helper: Build smooth path using quadratic Bezier with midpoints.
// This keeps the marker stroke smooth without the Catmull-Rom overshoot
// that can create visible gaps inside semi-transparent wide strokes.
// ============================================================================

static QPainterPath buildSmoothPath(const QVector<QPointF> &points)
{
    QPainterPath path;

    if (points.size() < 2) {
        return path;
    }

    if (points.size() == 2) {
        path.moveTo(points[0]);
        path.lineTo(points[1]);
        return path;
    }

    // Start at first point.
    path.moveTo(points[0]);

    // First segment: line to the first midpoint for a smooth start.
    QPointF mid0 = (points[0] + points[1]) / 2.0;
    path.lineTo(mid0);

    // Middle segments: midpoint-to-midpoint quadratic curves.
    for (int i = 1; i < points.size() - 1; ++i) {
        QPointF mid = (points[i] + points[i + 1]) / 2.0;
        path.quadTo(points[i], mid);
    }

    // Final segment ends at the last input point.
    path.quadTo(points[points.size() - 1], points.last());

    return path;
}

// ============================================================================
// MarkerStroke Implementation
// ============================================================================

MarkerStroke::MarkerStroke(const QVector<QPointF> &points, const QColor &color, int width)
    : m_points(points)
    , m_color(color)
    , m_width(width)
{
}

void MarkerStroke::draw(QPainter &painter) const
{
    if (m_points.size() < 2) return;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(m_color, m_width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.setOpacity(0.4);
    painter.drawPath(buildSmoothPath(m_points));

    painter.restore();
}

void MarkerStroke::drawPreview(QPainter &painter) const
{
    if (m_points.isEmpty() || (m_points.size() < 2 && !m_hasLivePoint)) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(m_color, m_width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.setOpacity(0.4);
    painter.drawPath(buildPreviewPath());
    painter.restore();
}

const QPainterPath& MarkerStroke::buildPreviewPath() const
{
    // Keep a single path so translucent joins are painted only once. The
    // cursor acts as one more point, exactly as in the committed stroke.
    auto& path = m_cachedPreviewPath;
    const int count = int(m_points.size()) + int(m_hasLivePoint);
    const auto point = [this](int index) {
        return index < m_points.size() ? m_points.at(index) : m_livePoint;
    };
    if (count == 2) {
        path.clear();
        path.moveTo(point(0));
        path.lineTo(point(1));
        m_cachedPreviewPointCount = 0;
        return path;
    }

    // quadTo stores three cubic elements. Only the last two curves can
    // change when the cursor moves or becomes a committed point.
    constexpr int kStartElements = 2; // move and initial line
    constexpr int kCurveElements = 3;
    int first = 1;
    if (m_cachedPreviewPointCount >= 3 && count >= m_cachedPreviewPointCount) {
        first = m_cachedPreviewPointCount - 2;
    } else {
        path.clear();
        path.moveTo(point(0));
        path.lineTo((point(0) + point(1)) / 2.0);
    }
    for (int i = first; i < count; ++i) {
        const QPointF control = point(i);
        const QPointF end = i + 1 == count ? control : (control + point(i + 1)) / 2.0;
        const int offset = kStartElements + (i - 1) * kCurveElements;
        if (offset >= path.elementCount()) {
            path.quadTo(control, end);
        } else {
            const QPointF start = (point(i - 1) + control) / 2.0;
            const QPointF c1 = (start + 2.0 * control) / 3.0;
            const QPointF c2 = (end + 2.0 * control) / 3.0;
            path.setElementPositionAt(offset, c1.x(), c1.y());
            path.setElementPositionAt(offset + 1, c2.x(), c2.y());
            path.setElementPositionAt(offset + 2, end.x(), end.y());
        }
    }
    // Qt can omit zero-length lines or curves. Rebuild on the next update
    // if their omission invalidates the element offsets.
    const int expected = kStartElements + (count - 1) * kCurveElements;
    m_cachedPreviewPointCount = path.elementCount() == expected ? count : 0;
    return path;
}

QRect MarkerStroke::boundingRect() const
{
    if (m_points.isEmpty()) return QRect();

    if (m_boundingRectDirty) {
        qreal minX = m_points[0].x();
        qreal maxX = m_points[0].x();
        qreal minY = m_points[0].y();
        qreal maxY = m_points[0].y();

        for (const QPointF &p : m_points) {
            minX = qMin(minX, p.x());
            maxX = qMax(maxX, p.x());
            minY = qMin(minY, p.y());
            maxY = qMax(maxY, p.y());
        }

        const int margin = m_width / 2 + 1;
        const QRect pointBounds = QRectF(
            QPointF(minX, minY),
            QPointF(maxX, maxY)).normalized().toAlignedRect();
        m_boundingRectCache = pointBounds.adjusted(-margin, -margin, margin, margin);
        m_boundingRectDirty = false;
    }
    return m_boundingRectCache;
}

std::unique_ptr<AnnotationItem> MarkerStroke::clone() const
{
    return std::unique_ptr<AnnotationItem>(new MarkerStroke(m_points, m_color, m_width));
}

void MarkerStroke::translate(const QPointF& delta)
{
    if (delta.isNull()) {
        return;
    }

    for (QPointF& point : m_points) {
        point += delta;
    }
    m_livePoint += delta;

    // Translation changes both geometry and rendered placement.
    m_boundingRectDirty = true;
    m_cachedPreviewPath = QPainterPath();
    m_cachedPreviewPointCount = 0;
}

void MarkerStroke::addPoint(const QPointF &point)
{
    m_points.append(point);

    // If the cache is already dirty, keep it dirty so the next boundingRect()
    // recomputes from all points, including points provided at construction.
    if (!m_boundingRectDirty) {
        const int margin = m_width / 2 + 1;
        const QRect pointRect = QRectF(point, point)
            .normalized()
            .toAlignedRect()
            .adjusted(-margin, -margin, margin, margin);
        m_boundingRectCache = m_boundingRectCache.united(pointRect);
    }
}

void MarkerStroke::moveLastPoint(const QPointF &point)
{
    if (m_points.isEmpty()) {
        return;
    }
    m_points.last() = point;
    m_cachedPreviewPath = QPainterPath();
    m_cachedPreviewPointCount = 0;
    m_boundingRectDirty = true;
}

void MarkerStroke::setLivePoint(const QPointF &point)
{
    m_livePoint = point;
    m_hasLivePoint = true;
}

QPainterPath MarkerStroke::strokePath() const
{
    if (m_points.size() < 2) {
        return QPainterPath();
    }

    // Use the same smoothed centerline as draw() so eraser hit-testing
    // matches the visible marker at sharp turns.
    const QPainterPath linePath = buildSmoothPath(m_points);

    QPainterPathStroker stroker;
    stroker.setWidth(m_width);
    stroker.setCapStyle(Qt::RoundCap);
    stroker.setJoinStyle(Qt::RoundJoin);

    return stroker.createStroke(linePath);
}

bool MarkerStroke::intersectsCircle(const QPoint &center, int radius) const
{
    // Quick bounding box check first
    QRect bbox = boundingRect();
    QRect eraserRect(center.x() - radius, center.y() - radius, radius * 2, radius * 2);
    if (!bbox.intersects(eraserRect)) {
        return false;
    }

    // Path-based intersection
    QPainterPath eraserPath;
    eraserPath.addEllipse(center, radius, radius);
    return strokePath().intersects(eraserPath);
}
