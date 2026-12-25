#include "region/SmartFocus.h"

#include "utils/CoordinateHelper.h"
#include <QtMath>
#include <algorithm>

namespace SmartFocus {
namespace {
using Axis = BoundarySnapIndex::Axis;
constexpr int kMinSpan = 14;
constexpr int kMaxRay = 1600;
constexpr int kMaxEdges = 8;
constexpr BoundarySnapIndex::Options kContrast{32, 28, 0.82};

// Scan only four narrow strips, never the entire desktop. Reject texture
// by requiring quieter neighbors on both sides of a sustained transition.
QVector<int> edges(const BoundarySnapIndex& index, Axis axis, QPoint point, int sign, qreal dpr)
{
    const bool vertical = axis == Axis::Vertical;
    const int origin = vertical ? point.x() : point.y();
    const int center = vertical ? point.y() : point.x();
    const int limit = vertical ? index.size().width() : index.size().height();
    const int span = vertical ? index.size().height() : index.size().width();
    const int half = qCeil(kMinSpan * dpr / 2);
    const int offset = qCeil(3 * dpr);
    const auto strong = [&](int position) {
        return index.evaluate(axis, position, qMax(0, center - half),
                              qMin(span, center + half), kContrast).has_value();
    };
    QVector<int> result;
    for (int i = 0; i < kMaxRay && result.size() < kMaxEdges; ++i) {
        const int edge = origin + (sign > 0 ? i + 1 : -i);
        if (edge <= 0 || edge >= limit) break;
        if (strong(edge) && !strong(edge - offset) && !strong(edge + offset)) {
            result.append(edge);
            i += offset - 1;
        }
    }
    return result;
}

// Match opposing edges by their actual lengths, not just their order along
// the ray. This lets a button with text sit inside an asymmetric card.
QVector<QRect> rectangles(const BoundarySnapIndex& index, qreal dpr, QPoint cursor)
{
    const QPoint p = CoordinateHelper::toPhysical(cursor, dpr);
    if (!QRect(QPoint(), index.size()).contains(p)) return {};
    const auto left = edges(index, Axis::Vertical, p, -1, dpr);
    const auto right = edges(index, Axis::Vertical, p, 1, dpr);
    if (left.isEmpty() || right.isEmpty()) return {};
    const auto top = edges(index, Axis::Horizontal, p, -1, dpr);
    const auto bottom = edges(index, Axis::Horizontal, p, 1, dpr);
    const int minimum = qCeil(kMinSpan * dpr);
    QVector<QRect> result;
    // Verify each candidate at both ends and the middle, bounding the cost
    // independently of the area of large windows.
    auto supported = [&](Axis axis, int pos, int low, int high) {
        const int sample = qMin(minimum, (high - low) / 3);
        const int inset = qMin(qRound(4 * dpr), sample / 2);
        for (int start : {low + inset, (low + high - sample) / 2, high - inset - sample}) {
            if (!index.evaluate(axis, pos, start, start + sample, kContrast)) return false;
        }
        return true;
    };
    for (int x1 : left) {
        for (int x2 : right) {
            if (x2 - x1 < minimum) continue;
            for (int y1 : top) {
                if (!supported(Axis::Horizontal, y1, x1, x2)) continue;
                for (int y2 : bottom) {
                    if (y2 - y1 < minimum || !supported(Axis::Horizontal, y2, x1, x2)
                        || !supported(Axis::Vertical, x1, y1, y2)
                        || !supported(Axis::Vertical, x2, y1, y2)) continue;
                    const int x = qRound(x1 / dpr);
                    const int y = qRound(y1 / dpr);
                    result.append(QRect(x, y, qRound(x2 / dpr) - x, qRound(y2 / dpr) - y));
                    break;
                }
            }
        }
    }
    return result;
}
} // namespace

QVector<QRect> levels(const BoundarySnapIndex& index, qreal dpr, QPoint cursor,
                      QRect screen, QRect control, QRect window)
{
    if (!screen.contains(cursor)) return {};
    window = window.intersected(screen);
    if (!window.contains(cursor)) window = screen;
    control = control.intersected(window);
    auto candidates = dpr > 0 ? rectangles(index, dpr, cursor) : QVector<QRect>{};
    if (control.contains(cursor)) candidates.append(control);
    candidates.append(window);
    std::sort(candidates.begin(), candidates.end(), [](const QRect& a, const QRect& b) {
        return qint64(a.width()) * a.height() < qint64(b.width()) * b.height();
    });
    QVector<QRect> result;
    for (const QRect& rect : candidates) {
        if (!window.contains(rect) || !rect.contains(cursor) || rect == screen) continue;
        if (!result.isEmpty()) {
            const QRect& last = result.last();
            if (!rect.contains(last)) continue;
            // Collapse the inside/outside edges of a thin border.
            if (rect.width() - last.width() <= 4 && rect.height() - last.height() <= 4) continue;
        }
        result.append(rect);
    }
    result.append(screen);
    return result;
}
} // namespace SmartFocus
