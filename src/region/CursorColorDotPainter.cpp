#include "region/CursorColorDotPainter.h"

#include "GlassRenderer.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QtGlobal>

namespace {

using namespace CursorColorDotPainter;

const QColor kGlassBackground(28, 30, 36, 226);
const QColor kGlassHighlight(255, 255, 255, 26);
const QColor kGlassBorder(255, 255, 255, 38);
const QColor kSwatchRing(255, 255, 255, 80);
const QColor kHashColor(255, 255, 255, 120);
const QColor kHexColor(255, 255, 255, 240);
constexpr int kLabelPixelSize = 11;

// Soft drop shadow, from the tightest layer outwards.
constexpr int kShadowAlphas[] = {30, 18, 10, 5};
constexpr qreal kShadowOffsetY = 1.5;

// The expanded chip, placed beside the cursor.
QRect contentRect(const QPoint& cursorPos, const QSize& viewportSize)
{
    int x = cursorPos.x() + kCursorOffset;
    int y = cursorPos.y() + kCursorOffset;
    if (x + kChipExpandedWidth + kViewportMargin > viewportSize.width()) {
        x = cursorPos.x() - kCursorOffset - kChipExpandedWidth;
    }
    if (y + kChipHeight + kViewportMargin > viewportSize.height()) {
        y = cursorPos.y() - kCursorOffset - kChipHeight;
    }
    x = qMax(kViewportMargin, x);
    y = qMax(kViewportMargin, y);
    return QRect(x, y, kChipExpandedWidth, kChipHeight);
}

// The chip grows away from the cursor, so it starts at the content's far end
// when the content sits left of the cursor.
bool growsLeft(const QRect& content, const QPoint& cursorPos)
{
    return content.right() < cursorPos.x();
}

qreal easeOutCubic(qreal t)
{
    const qreal inverse = 1.0 - qBound(0.0, t, 1.0);
    return 1.0 - inverse * inverse * inverse;
}

QFont labelFont(const QPainter& painter)
{
    QFont font = painter.font();
    font.setPixelSize(kLabelPixelSize);
    font.setWeight(QFont::Medium);
    font.setStyleHint(QFont::Monospace);
    font.setFamilies({QStringLiteral("SF Mono"), QStringLiteral("Menlo"),
                      QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"),
                      QStringLiteral("DejaVu Sans Mono"), QStringLiteral("monospace")});
    return font;
}

void paintShadow(QPainter& painter, const QRectF& chip)
{
    painter.setPen(Qt::NoPen);
    int spread = 0;
    for (const int alpha : kShadowAlphas) {
        ++spread;
        const QRectF layer =
            chip.adjusted(-spread, -spread, spread, spread).translated(0, kShadowOffsetY);
        const qreal radius = layer.height() / 2.0;
        painter.setBrush(QColor(0, 0, 0, alpha));
        painter.drawRoundedRect(layer, radius, radius);
    }
}

void paintSwatch(QPainter& painter, const QRectF& swatch, const QColor& color)
{
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(color.red(), color.green(), color.blue()));
    painter.drawEllipse(swatch);

    // A faint inner ring keeps dark colors apart from the dark glass.
    painter.setPen(QPen(kSwatchRing, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(swatch.adjusted(0.5, 0.5, -0.5, -0.5));
}

void paintLabel(QPainter& painter, const QRect& chip, const QRect& swatch, bool leftward,
                const QColor& color, qreal opacity)
{
    const QRectF textRect = leftward
        ? QRectF(swatch.left() - kTextGap - kTextWidth, chip.top(), kTextWidth, chip.height())
        : QRectF(swatch.right() + 1 + kTextGap, chip.top(), kTextWidth, chip.height());

    const QString hex = hexLabel(color);
    const QString hash = hex.left(1);
    const QString digits = hex.mid(1);

    painter.save();
    QPainterPath clip;
    clip.addRoundedRect(QRectF(chip), chip.height() / 2.0, chip.height() / 2.0);
    painter.setClipPath(clip, Qt::IntersectClip);
    painter.setOpacity(painter.opacity() * opacity);
    painter.setFont(labelFont(painter));

    const QFontMetricsF metrics(painter.font());
    const qreal hashWidth = metrics.horizontalAdvance(hash);
    // Center the whole label in its slot, then split the colors.
    const qreal totalWidth = hashWidth + metrics.horizontalAdvance(digits);
    const qreal startX = textRect.left() + (textRect.width() - totalWidth) / 2.0;
    const QRectF hashRect(startX, textRect.top(), hashWidth, textRect.height());
    const QRectF digitsRect(startX + hashWidth, textRect.top(),
                            textRect.right() - startX - hashWidth, textRect.height());

    painter.setPen(kHashColor);
    painter.drawText(hashRect, Qt::AlignLeft | Qt::AlignVCenter, hash);
    painter.setPen(kHexColor);
    painter.drawText(digitsRect, Qt::AlignLeft | Qt::AlignVCenter, digits);
    painter.restore();
}

}  // namespace

namespace CursorColorDotPainter {

QRect rect(const QPoint& cursorPos, const QSize& viewportSize)
{
    return contentRect(cursorPos, viewportSize)
        .adjusted(-kOuterPadding, -kOuterPadding, kOuterPadding, kOuterPadding);
}

QRect chipRect(const QPoint& cursorPos, const QSize& viewportSize, qreal labelProgress)
{
    const QRect content = contentRect(cursorPos, viewportSize);
    const int width = qRound(kChipHeight +
                             (kChipExpandedWidth - kChipHeight) * easeOutCubic(labelProgress));
    const int x = growsLeft(content, cursorPos) ? content.right() + 1 - width : content.left();
    return QRect(x, content.top(), width, kChipHeight);
}

QRect swatchRect(const QPoint& cursorPos, const QSize& viewportSize)
{
    const QRect content = contentRect(cursorPos, viewportSize);
    const int chipX = growsLeft(content, cursorPos) ? content.right() + 1 - kChipHeight
                                                    : content.left();
    return QRect(chipX + kSwatchInset, content.top() + kSwatchInset, kSwatchDiameter,
                 kSwatchDiameter);
}

QString hexLabel(const QColor& color)
{
    return color.name(QColor::HexRgb).toUpper();
}

void paint(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
           const QColor& color, qreal labelProgress)
{
    const qreal progress = qBound(0.0, labelProgress, 1.0);
    const QRect content = contentRect(cursorPos, viewportSize);
    const bool leftward = growsLeft(content, cursorPos);
    const QRect chip = chipRect(cursorPos, viewportSize, progress);
    const QRect swatch = swatchRect(cursorPos, viewportSize);

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    paintShadow(painter, QRectF(chip));
    GlassRenderer::drawGlassPanel(painter, chip, kGlassBackground, kGlassHighlight,
                                  kGlassBorder, kChipHeight / 2);
    paintSwatch(painter, QRectF(swatch), color);

    // The text trails the growth so it never shows clipped mid-letter for long.
    const qreal textOpacity = qBound(0.0, (easeOutCubic(progress) - 0.45) / 0.55, 1.0);
    if (textOpacity > 0.0) {
        paintLabel(painter, chip, swatch, leftward, color, textOpacity);
    }

    painter.restore();
}

}  // namespace CursorColorDotPainter
