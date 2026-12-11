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
 * a capsule and the color value fades in, as hex or as RGB. Near the right
 * and bottom screen edges the chip flips to the other side of the cursor.
 */
namespace CursorColorDotPainter {

enum class LabelFormat { Hex, Rgb };

constexpr int kChipHeight = 24;
constexpr int kSwatchDiameter = 16;
constexpr int kSwatchInset = (kChipHeight - kSwatchDiameter) / 2;
constexpr int kTextGap = 7;          // Between the swatch and the value text
constexpr int kTextWidth = 54;       // Fits "#RRGGBB"
constexpr int kRgbTextWidth = 92;    // Fits "255, 255, 255"
constexpr int kTextEndPadding = 9;
constexpr int kChipExpandedWidth =
    kSwatchInset + kSwatchDiameter + kTextGap + kTextWidth + kTextEndPadding;
constexpr int kChipExpandedRgbWidth =
    kSwatchInset + kSwatchDiameter + kTextGap + kRgbTextWidth + kTextEndPadding;
constexpr int kCursorOffset = 12;    // Gap between the cursor and the chip
constexpr int kOuterPadding = 6;     // Room for the soft shadow
constexpr int kViewportMargin = 10;

// The label appears after the cursor has rested this long, then grows in.
constexpr int kLabelDwellMs = 500;
constexpr int kLabelFadeMs = 180;

// The only area the companion paints; it covers the widest expanded chip
// (RGB) even while the chip is collapsed or shows hex, so switching formats
// never paints outside it.
QRect rect(const QPoint& cursorPos, const QSize& viewportSize);

// The chip itself (without its shadow) for a label progress in [0, 1].
QRect chipRect(const QPoint& cursorPos, const QSize& viewportSize, qreal labelProgress,
               LabelFormat format = LabelFormat::Hex);

// The swatch circle; it stays put while the chip grows.
QRect swatchRect(const QPoint& cursorPos, const QSize& viewportSize);

// "#RRGGBB"
QString hexLabel(const QColor& color);

// "#RRGGBB" or "R, G, B"
QString label(const QColor& color, LabelFormat format);

// The value copied by the C shortcut: "#RRGGBB" or "rgb(R, G, B)", the same
// clipboard formats as the magnifier.
QString clipboardText(const QColor& color, LabelFormat format);

/**
 * @param cursorPos Cursor in viewport (logical) coordinates
 * @param color Color of the pixel under the cursor
 * @param labelProgress 0 shows only the swatch, 1 the full label
 * @param format Whether the label shows hex or RGB
 */
void paint(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
           const QColor& color, qreal labelProgress, LabelFormat format = LabelFormat::Hex);

}  // namespace CursorColorDotPainter

#endif // CURSORCOLORDOTPAINTER_H
