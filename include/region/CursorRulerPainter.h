#ifndef CURSORRULERPAINTER_H
#define CURSORRULERPAINTER_H

#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QSize>

class QPainter;

/**
 * @brief Paints the Rulers cursor companion of the Region Selector.
 *
 * Two rulers run along the top and left edges of the capture screen. Their
 * ticks and labels count physical pixels, like the magnifier coordinates.
 * A marker with a value badge follows the cursor on each ruler, and the
 * selection's extent is shaded on both.
 */
namespace CursorRulerPainter {

// Ruler thickness in logical pixels.
constexpr int kThickness = 22;

// The two ruler strips; the only area the rulers paint.
QRegion region(const QSize& viewportSize);

/**
 * @param cursorPos Cursor in viewport (logical) coordinates
 * @param selectionRect Selection in viewport coordinates; invalid when there is none
 * @param devicePixelRatio Converts logical positions to the labelled physical pixels
 */
void paint(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
           const QRect& selectionRect, qreal devicePixelRatio);

// Physical pixels between two minor ticks at this scale.
int minorTickStep(qreal devicePixelRatio);

}  // namespace CursorRulerPainter

#endif // CURSORRULERPAINTER_H
