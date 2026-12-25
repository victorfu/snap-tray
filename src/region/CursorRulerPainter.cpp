#include "region/CursorRulerPainter.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QtMath>

namespace {

const QColor kRulerBackground(30, 35, 45, 215);
const QColor kCornerBackground(22, 26, 34, 235);
const QColor kTickColor(255, 255, 255, 140);
const QColor kLabelColor(255, 255, 255, 190);
const QColor kSelectionColor(108, 92, 231, 130);
const QColor kMarkerColor(255, 196, 0);
const QColor kBadgeTextColor(30, 30, 30);

constexpr int kMinorTickLength = 4;
constexpr int kMediumTickLength = 7;
constexpr int kMajorTickLength = 12;
constexpr int kMinorTicksPerMedium = 5;
constexpr int kMinorTicksPerMajor = 10;
constexpr int kBaseMinorTickStep = 10;      // physical pixels
constexpr qreal kMinMinorTickSpacing = 6.0; // logical pixels
constexpr int kLabelPixelSize = 9;
constexpr int kLabelOffset = 2;
constexpr int kBadgePixelSize = 10;
constexpr int kBadgePadding = 3;
constexpr int kBadgeInset = 3;
constexpr int kBadgeGap = 3;

int tickLength(int tickIndex)
{
    if (tickIndex % kMinorTicksPerMajor == 0) {
        return kMajorTickLength;
    }
    if (tickIndex % kMinorTicksPerMedium == 0) {
        return kMediumTickLength;
    }
    return kMinorTickLength;
}

QFont rulerFont(const QPainter& painter, int pixelSize)
{
    QFont font = painter.font();
    font.setPixelSize(pixelSize);
    return font;
}

int toPhysical(int logical, qreal devicePixelRatio)
{
    return qRound(logical * devicePixelRatio);
}

// Ticks and labels for one ruler. `along` is the ruler's length; positions
// before the corner square are skipped. drawTick/drawLabel receive the
// logical offset along the ruler.
template <typename DrawTick, typename DrawLabel>
void paintScale(int along, qreal devicePixelRatio, DrawTick drawTick, DrawLabel drawLabel)
{
    const int step = CursorRulerPainter::minorTickStep(devicePixelRatio);
    for (int physical = 0, index = 0;; physical += step, ++index) {
        const qreal logical = physical / devicePixelRatio;
        if (logical >= along) {
            break;
        }
        if (logical < CursorRulerPainter::kThickness) {
            continue;
        }
        drawTick(logical, tickLength(index));
        if (index % kMinorTicksPerMajor == 0) {
            drawLabel(logical, QString::number(physical));
        }
    }
}

void paintTopRuler(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
                   const QRect& selectionRect, qreal devicePixelRatio)
{
    const int thickness = CursorRulerPainter::kThickness;
    const QRect ruler(thickness, 0, viewportSize.width() - thickness, thickness);
    painter.fillRect(ruler, kRulerBackground);

    if (selectionRect.isValid()) {
        painter.fillRect(
            QRect(selectionRect.left(), 0, selectionRect.width(), thickness).intersected(ruler),
            kSelectionColor);
    }

    painter.setFont(rulerFont(painter, kLabelPixelSize));
    paintScale(
        viewportSize.width(), devicePixelRatio,
        [&](qreal x, int length) {
            painter.setPen(kTickColor);
            painter.drawLine(QLineF(x, thickness - length, x, thickness));
        },
        [&](qreal x, const QString& text) {
            painter.setPen(kLabelColor);
            painter.drawText(QPointF(x + kLabelOffset, kLabelOffset + painter.fontMetrics().ascent()),
                             text);
        });

    if (cursorPos.x() < thickness || cursorPos.x() >= viewportSize.width()) {
        return;
    }

    painter.setPen(kMarkerColor);
    painter.drawLine(QLineF(cursorPos.x(), 0, cursorPos.x(), thickness));

    const QFont badgeFont = rulerFont(painter, kBadgePixelSize);
    painter.setFont(badgeFont);
    const QString value = QString::number(toPhysical(cursorPos.x(), devicePixelRatio));
    const QFontMetrics metrics(badgeFont);
    QRect badge(0, kBadgeInset, metrics.horizontalAdvance(value) + kBadgePadding * 2,
                thickness - kBadgeInset * 2);
    badge.moveLeft(cursorPos.x() + kBadgeGap);
    if (badge.right() >= viewportSize.width()) {
        badge.moveRight(cursorPos.x() - kBadgeGap);
    }
    painter.fillRect(badge, kMarkerColor);
    painter.setPen(kBadgeTextColor);
    painter.drawText(badge, Qt::AlignCenter, value);
}

void paintLeftRuler(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
                    const QRect& selectionRect, qreal devicePixelRatio)
{
    const int thickness = CursorRulerPainter::kThickness;
    const QRect ruler(0, thickness, thickness, viewportSize.height() - thickness);
    painter.fillRect(ruler, kRulerBackground);

    if (selectionRect.isValid()) {
        painter.fillRect(
            QRect(0, selectionRect.top(), thickness, selectionRect.height()).intersected(ruler),
            kSelectionColor);
    }

    // Left-ruler text reads bottom to top, ending just past its tick.
    const auto drawRotatedText = [&painter](const QPointF& tickPoint, int x,
                                            const QString& text) {
        const QFontMetrics metrics = painter.fontMetrics();
        painter.save();
        painter.translate(x, tickPoint.y() + kLabelOffset + metrics.horizontalAdvance(text));
        painter.rotate(-90);
        painter.drawText(QPointF(0, metrics.ascent()), text);
        painter.restore();
    };

    painter.setFont(rulerFont(painter, kLabelPixelSize));
    paintScale(
        viewportSize.height(), devicePixelRatio,
        [&](qreal y, int length) {
            painter.setPen(kTickColor);
            painter.drawLine(QLineF(thickness - length, y, thickness, y));
        },
        [&](qreal y, const QString& text) {
            painter.setPen(kLabelColor);
            drawRotatedText(QPointF(0, y), kLabelOffset, text);
        });

    if (cursorPos.y() < thickness || cursorPos.y() >= viewportSize.height()) {
        return;
    }

    painter.setPen(kMarkerColor);
    painter.drawLine(QLineF(0, cursorPos.y(), thickness, cursorPos.y()));

    const QFont badgeFont = rulerFont(painter, kBadgePixelSize);
    painter.setFont(badgeFont);
    const QString value = QString::number(toPhysical(cursorPos.y(), devicePixelRatio));
    const QFontMetrics metrics(badgeFont);
    QRect badge(kBadgeInset, 0, thickness - kBadgeInset * 2,
                metrics.horizontalAdvance(value) + kBadgePadding * 2);
    badge.moveTop(cursorPos.y() + kBadgeGap);
    if (badge.bottom() >= viewportSize.height()) {
        badge.moveBottom(cursorPos.y() - kBadgeGap);
    }
    painter.fillRect(badge, kMarkerColor);

    painter.save();
    painter.translate(badge.left(), badge.bottom() + 1);
    painter.rotate(-90);
    painter.setPen(kBadgeTextColor);
    painter.drawText(QRect(0, 0, badge.height(), badge.width()), Qt::AlignCenter, value);
    painter.restore();
}

}  // namespace

namespace CursorRulerPainter {

int minorTickStep(qreal devicePixelRatio)
{
    const qreal ratio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    int step = kBaseMinorTickStep;
    while (step / ratio < kMinMinorTickSpacing) {
        step *= 2;
    }
    return step;
}

QRegion region(const QSize& viewportSize)
{
    if (viewportSize.isEmpty()) {
        return QRegion();
    }
    return QRegion(0, 0, viewportSize.width(), kThickness)
        .united(QRegion(0, 0, kThickness, viewportSize.height()));
}

void paint(QPainter& painter, const QSize& viewportSize, const QPoint& cursorPos,
           const QRect& selectionRect, qreal devicePixelRatio)
{
    if (viewportSize.isEmpty()) {
        return;
    }

    const qreal ratio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    const QRect selection = selectionRect.normalized();

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setBrush(Qt::NoBrush);

    paintTopRuler(painter, viewportSize, cursorPos, selection, ratio);
    paintLeftRuler(painter, viewportSize, cursorPos, selection, ratio);
    painter.fillRect(QRect(0, 0, kThickness, kThickness), kCornerBackground);

    painter.restore();
}

}  // namespace CursorRulerPainter
