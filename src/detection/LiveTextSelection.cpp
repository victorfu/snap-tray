#include "detection/LiveTextSelection.h"
#include "utils/OCRTextUtils.h"

#include <QTextBoundaryFinder>
#include <QTransform>
#include <algorithm>
#include <limits>

namespace {
const QRectF kImage(0, 0, 1, 1);

bool hasCompleteRanges(const OCRTextBlock& block)
{
    if (block.textRanges.isEmpty()) return false;
    QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, block.text);
    int previous = 0;
    for (const auto& range : block.textRanges) {
        if (range.start < previous || range.length <= 0 ||
            range.start > block.text.size() - range.length ||
            !range.boundingRect.intersects(kImage) ||
            !QStringView(block.text).mid(previous, range.start - previous).trimmed().isEmpty())
            return false;
        boundaries.setPosition(range.start);
        if (!boundaries.isAtBoundary()) return false;
        previous = range.start + range.length;
        boundaries.setPosition(previous);
        if (!boundaries.isAtBoundary()) return false;
    }
    return QStringView(block.text).mid(previous).trimmed().isEmpty();
}

// +1 when the first strong character reads left to right, -1 when it reads
// right to left, 0 when there is none (digits, punctuation).
int strongDirection(const QString& text)
{
    for (const char32_t c : text.toUcs4()) {
        const auto direction = QChar::direction(c);
        if (direction == QChar::DirL) return 1;
        if (direction == QChar::DirR || direction == QChar::DirAL) return -1;
    }
    return 0;
}
}

LiveTextSelection::LiveTextSelection(const QVector<OCRTextBlock>& blocks)
    : m_blocks(blocks)
{
    // Keep native indices through row grouping. Even a small baseline
    // difference can change the order of words during the vertical sort.
    QVector<int> order;
    order.reserve(blocks.size());
    for (int i = 0; i < blocks.size(); ++i) {
        const auto& block = blocks[i];
        if (block.boundingRect.intersects(kImage) && !block.text.trimmed().isEmpty())
            order.append(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return blocks[a].boundingRect.center().y() < blocks[b].boundingRect.center().y();
    });
    for (int first = 0; first < order.size();) {
        const QRectF reference = blocks[order[first]].boundingRect;
        int end = first + 1;
        while (end < order.size()) {
            const auto& next = blocks[order[end]].boundingRect;
            // A block joins the row of its first block when they overlap
            // vertically by at least half the shorter block's height.
            const auto overlap = qMin(reference.bottom(), next.bottom()) - qMax(reference.top(), next.top());
            if (overlap < qMin(reference.height(), next.height()) / 2) break;
            ++end;
        }
        bool hasRTL = false;
        bool hasLTR = false;
        for (int j = first; j < end; ++j) {
            const int direction = strongDirection(blocks[order[j]].text);
            hasRTL |= direction < 0;
            hasLTR |= direction > 0;
        }
        const auto rowBegin = order.begin() + first;
        const auto rowEnd = order.begin() + end;
        if (hasRTL && hasLTR) {
            // A single visual sort would reverse embedded runs. Keep the
            // logical order supplied by OCR (e.g. Windows line.Words()).
            std::sort(rowBegin, rowEnd);
        } else if (hasRTL) {
            std::stable_sort(rowBegin, rowEnd, [&](int a, int b) {
                return blocks[a].boundingRect.right() > blocks[b].boundingRect.right();
            });
        } else {
            std::stable_sort(rowBegin, rowEnd, [&](int a, int b) {
                return blocks[a].boundingRect.left() < blocks[b].boundingRect.left();
            });
        }
        const int offset = m_words.size();
        QRectF bounds;
        for (int j = first; j < end; ++j) {
            const int i = order[j];
            const auto& block = blocks[i];
            if (hasCompleteRanges(block)) {
                for (const auto& r : block.textRanges) {
                    m_words.append({r.boundingRect.intersected(kImage), i, r.start, r.length});
                    bounds |= m_words.last().bounds;
                }
            } else {
                m_words.append({block.boundingRect.intersected(kImage), i, 0, int(block.text.size())});
                bounds |= m_words.last().bounds;
            }
        }
        m_lines.append({bounds, offset, int(m_words.size()) - 1});
        first = end;
    }
}

int LiveTextSelection::hit(QPointF point, bool nearest) const
{
    int best = -1;
    qreal bestRow = std::numeric_limits<qreal>::max();
    qreal bestColumn = std::numeric_limits<qreal>::max();
    // Resolve the row first. Dragging past the end of a short line must
    // not jump to a longer line above it.
    if (nearest) {
        for (const auto& line : m_lines) {
            const auto& box = line.bounds;
            bestRow = qMin(bestRow, std::max({box.top() - point.y(), point.y() - box.bottom(), 0.0}));
        }
    }
    for (const auto& line : m_lines) {
        const qreal dy = std::max({line.bounds.top() - point.y(), point.y() - line.bounds.bottom(), 0.0});
        if (dy > (nearest ? bestRow : 0)) continue;
        for (int i = line.first; i <= line.last; ++i) {
            const auto& box = m_words[i].bounds;
            if (box.contains(point)) return i;
            if (!nearest) continue;
            const auto dx = std::max({box.left() - point.x(), point.x() - box.right(), 0.0});
            if (dx < bestColumn) {
                best = i;
                bestColumn = dx;
            }
        }
    }
    return best;
}

QString LiveTextSelection::text(int anchor, int cursor) const
{
    if (anchor > cursor) std::swap(anchor, cursor);
    if (anchor < 0 || cursor >= count()) return {};
    QStringList lines;
    for (const auto& line : m_lines) {
        if (line.last < anchor || line.first > cursor) continue;
        QStringList parts;
        const int last = qMin(cursor, line.last);
        for (int i = qMax(anchor, line.first); i <= last;) {
            const auto& start = m_words[i];
            while (i < last && m_words[i + 1].block == start.block) ++i;
            const auto& end = m_words[i++];
            parts.append(m_blocks[start.block].text.mid(start.start, end.start + end.length - start.start));
        }
        lines.append(OCRTextUtils::joinWords(parts));
    }
    return lines.join(QLatin1Char('\n'));
}

QRegion LiveTextSelection::region(int anchor, int cursor, QSize viewport) const
{
    if (anchor > cursor) std::swap(anchor, cursor);
    if (anchor < 0 || cursor >= count()) return {};
    const auto map = QTransform::fromScale(viewport.width(), viewport.height());
    QRegion result;
    for (int i = anchor; i <= cursor; ++i)
        result += map.mapRect(m_words[i].bounds).toAlignedRect();
    return result;
}
