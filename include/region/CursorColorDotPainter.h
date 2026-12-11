#ifndef CURSORCOLORDOTPAINTER_H
#define CURSORCOLORDOTPAINTER_H

#include <QColor>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

class QPainter;

/**
 * @brief Paints the Color Dot cursor companion of the Region Selector.
 *
 * A small glass chip beside the cursor holds a swatch of the pixel color
 * under it. When the cursor rests, the chip grows away from the cursor into
 * a capsule and the hex value fades in. Near the right and bottom screen
 * edges the chip flips to the other side of the cursor.
 */
namespace CursorColorDotPainter {

constexpr int kChipHeight = 24;
constexpr int kSwatchDiameter = 16;
constexpr int kSwatchInset = (kChipHeight - kSwatchDiameter) / 2;
constexpr int kTextGap = 7;          // Between the swatch and the hex text
constexpr int kTextWidth = 54;
constexpr int kTextEndPadding = 9;
constexpr int kChipExpandedWidth =
    kSwatchInset + kSwatchDiameter + kTextGap + kTextWidth + kTextEndPadding;
constexpr int kCursorOffset = 12;    // Gap between the cursor and the chip
constexpr int kOuterPadding = 6;     // Room for the soft shadow
constexpr int kViewportMargin = 10;

// The label appears after the cursor has rested this long, then grows in.
constexpr int kLabelDwellMs = 500;
constexpr int kLabelFadeMs = 180;

// The only area the companion paints; it covers the expanded chip even
// while the chip is collapsed.
QRect rect(const QPoint& cursorPos, const QSize& viewportSize);

// The chip itself (without its shadow) for a label progress in [0, 1].
QRect chipRect(const QPoint& cursorPos, const QSize& viewportSize, qreal labelProgress);

// The swatch circle; it stays put while the chip grows.
QRect swatchRect(const QPoint& cursorPos, const QSize& viewportSize);

// "#RRGGBB"
QString hexLabel(const QColor& color);

/**
 * @param cursorPos Cursor in viewport (logical) coordinates
 * @param color Color of the pixel under the cursor
 * @param labelProgress 0 shows only the swatch, 1 the full hex label
 */
void paint(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
           const QColor& color, qreal labelProgress);

}  // namespace CursorColorDotPainter

#endif // CURSORCOLORDOTPAINTER_H
