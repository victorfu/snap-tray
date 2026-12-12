#include "region/CaptureShortcutHintsOverlay.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPen>

namespace {
constexpr int kPanelMargin = 12;
constexpr int kPanelCornerRadius = 12;
constexpr int kPanelRepaintPadding = 2;
constexpr int kPanelPaddingX = 12;
constexpr int kPanelPaddingY = 10;
constexpr int kColumnGap = 12;
constexpr int kRowGap = 6;
constexpr int kKeyCapPaddingX = 8;
constexpr int kKeyCapHeight = 26;
constexpr int kKeyCapRadius = 6;
constexpr int kKeyCapMinWidth = 28;
constexpr int kPlusSpacing = 5;

constexpr QRgb kPanelBg = qRgba(10, 10, 12, 244);
constexpr QRgb kPanelBorder = qRgba(255, 255, 255, 70);
constexpr QRgb kKeyCapBg = qRgba(18, 18, 20, 248);
constexpr QRgb kKeyCapBorder = qRgba(240, 240, 240, 196);
constexpr QRgb kKeyText = qRgba(255, 255, 255, 255);
constexpr QRgb kDescriptionText = qRgba(250, 250, 250, 255);
constexpr QRgb kPlusText = qRgba(232, 232, 232, 235);

constexpr char kTranslationContext[] = "CaptureShortcutHintsOverlay";
constexpr char kCancelCapture[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Cancel capture");
constexpr char kConfirmSelection[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Confirm selection (after selection)");
constexpr char kReplayCaptureHistory[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Replay capture history");
constexpr char kScrollFocus[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Scroll to change focus size");
constexpr char kSwitchRgbHex[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Switch RGB/HEX (when magnifier visible)");
constexpr char kCopyColorValue[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Copy color value (before selection)");
constexpr char kMoveSelection[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Move selection by 1 pixel (after selection)");
constexpr char kResizeSelection[] =
    QT_TRANSLATE_NOOP("CaptureShortcutHintsOverlay", "Resize selection by 1 pixel (after selection)");

QString trOverlay(const char* text)
{
    return QCoreApplication::translate(kTranslationContext, text);
}
} // namespace

QVector<QPair<QStringList, QString>> CaptureShortcutHintsOverlay::hintRows() const
{
    QVector<QPair<QStringList, QString>> rows = {
        {QStringList{QStringLiteral("Esc")}, trOverlay(kCancelCapture)},
        {QStringList{QStringLiteral("Enter")}, trOverlay(kConfirmSelection)},
        {QStringList{QStringLiteral(", / .")}, trOverlay(kReplayCaptureHistory)},
        {QStringList{QStringLiteral("Arrow")}, trOverlay(kMoveSelection)},
        {QStringList{QStringLiteral("Shift"), QStringLiteral("Arrow")},
            trOverlay(kResizeSelection)}
    };

    if (m_smartFocusEnabled) {
        rows.insert(3, {QStringList{QStringLiteral("↕")}, trOverlay(kScrollFocus)});
    } else if (m_magnifierEnabled) {
        rows.insert(3, {QStringList{QStringLiteral("Shift")},
                        trOverlay(kSwitchRgbHex)});
        rows.insert(4, {QStringList{QStringLiteral("C")},
                        trOverlay(kCopyColorValue)});
    }

    return rows;
}

int CaptureShortcutHintsOverlay::rowCount() const
{
    return hintRows().size();
}

int CaptureShortcutHintsOverlay::keyCapWidth(const QString& keyText, const QFontMetrics& fm) const
{
    return qMax(kKeyCapMinWidth, fm.horizontalAdvance(keyText) + kKeyCapPaddingX * 2);
}

int CaptureShortcutHintsOverlay::keyGroupWidth(const QStringList& keys, const QFontMetrics& fm) const
{
    if (keys.isEmpty()) {
        return 0;
    }

    int width = 0;
    for (int i = 0; i < keys.size(); ++i) {
        width += keyCapWidth(keys.at(i), fm);
        if (i + 1 < keys.size()) {
            width += fm.horizontalAdvance(QStringLiteral("+")) + (kPlusSpacing * 2);
        }
    }
    return width;
}

CaptureShortcutHintsOverlay::LayoutMetrics CaptureShortcutHintsOverlay::layoutMetrics() const
{
    QFont keyFont;
    keyFont.setPointSize(11);
    keyFont.setBold(true);
    QFont textFont;
    textFont.setPointSize(11);

    const QFontMetrics keyFm(keyFont);
    const QFontMetrics textFm(textFont);

    LayoutMetrics metrics;
    const auto rows = hintRows();
    for (const auto& row : rows) {
        metrics.keyColumnWidth = qMax(metrics.keyColumnWidth, keyGroupWidth(row.first, keyFm));
        metrics.textColumnWidth = qMax(metrics.textColumnWidth, textFm.horizontalAdvance(row.second));
    }

    metrics.rowHeight = qMax(kKeyCapHeight, textFm.height());
    metrics.panelWidth = kPanelPaddingX * 2 + metrics.keyColumnWidth + kColumnGap + metrics.textColumnWidth;
    metrics.panelHeight = kPanelPaddingY * 2
        + (metrics.rowHeight * rows.size())
        + (kRowGap * qMax(0, rows.size() - 1));
    return metrics;
}

QRect CaptureShortcutHintsOverlay::panelRectForViewport(const QSize& viewportSize) const
{
    const LayoutMetrics metrics = layoutMetrics();
    if (viewportSize.isEmpty() || metrics.panelWidth <= 0 || metrics.panelHeight <= 0) {
        return QRect();
    }

    const int width = qMin(metrics.panelWidth, qMax(1, viewportSize.width() - kPanelMargin * 2));
    const int height = qMin(metrics.panelHeight, qMax(1, viewportSize.height() - kPanelMargin * 2));

    const int x = qMax(0, qMin(kPanelMargin, viewportSize.width() - width));
    const int y = qMax(0, viewportSize.height() - height - kPanelMargin);

    return QRect(x, y, width, height);
}

QRect CaptureShortcutHintsOverlay::repaintRectForViewport(const QSize& viewportSize) const
{
    const QRect panelRect = panelRectForViewport(viewportSize);
    if (!panelRect.isValid() || panelRect.isEmpty()) {
        return QRect();
    }

    const QRect viewportRect(QPoint(), viewportSize);
    return panelRect
        .adjusted(-kPanelRepaintPadding,
                  -kPanelRepaintPadding,
                  kPanelRepaintPadding,
                  kPanelRepaintPadding)
        .intersected(viewportRect);
}

void CaptureShortcutHintsOverlay::drawKeyGroup(QPainter& painter,
                                               int x,
                                               int centerY,
                                               const QStringList& keys,
                                               const QFontMetrics& keyFm,
                                               int keyCapHeight) const
{
    int cursorX = x;
    for (int i = 0; i < keys.size(); ++i) {
        const QString keyText = keys.at(i);
        const int width = keyCapWidth(keyText, keyFm);
        const QRect keyRect(cursorX, centerY - keyCapHeight / 2, width, keyCapHeight);

        painter.setPen(QPen(QColor::fromRgba(kKeyCapBorder), 1));
        painter.setBrush(QColor::fromRgba(kKeyCapBg));
        painter.drawRoundedRect(keyRect, kKeyCapRadius, kKeyCapRadius);

        painter.setPen(QColor::fromRgba(kKeyText));
        painter.drawText(keyRect, Qt::AlignCenter, keyText);

        cursorX += width;
        if (i + 1 < keys.size()) {
            cursorX += kPlusSpacing;
            const int plusWidth = keyFm.horizontalAdvance(QStringLiteral("+"));
            const QRect plusRect(cursorX, centerY - keyFm.height() / 2, plusWidth, keyFm.height());
            painter.setPen(QColor::fromRgba(kPlusText));
            painter.drawText(plusRect, Qt::AlignCenter, QStringLiteral("+"));
            cursorX += plusWidth + kPlusSpacing;
        }
    }
}

void CaptureShortcutHintsOverlay::draw(QPainter& painter, const QSize& viewportSize) const
{
    if (viewportSize.isEmpty()) {
        return;
    }

    const QRect panelRect = panelRectForViewport(viewportSize);
    if (!panelRect.isValid()) {
        return;
    }

    QFont keyFont = painter.font();
    keyFont.setPointSize(11);
    keyFont.setBold(true);
    QFont textFont = painter.font();
    textFont.setPointSize(11);
    textFont.setBold(false);

    const QFontMetrics keyFm(keyFont);
    const QFontMetrics textFm(textFont);
    const LayoutMetrics metrics = layoutMetrics();
    const auto rows = hintRows();

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.setPen(QPen(QColor::fromRgba(kPanelBorder), 1));
    painter.setBrush(QColor::fromRgba(kPanelBg));
    painter.drawRoundedRect(panelRect, kPanelCornerRadius, kPanelCornerRadius);

    int rowY = panelRect.top() + kPanelPaddingY;
    for (const auto& row : rows) {
        const int rowCenterY = rowY + metrics.rowHeight / 2;
        const int keyStartX = panelRect.left() + kPanelPaddingX;
        painter.setFont(keyFont);
        drawKeyGroup(painter, keyStartX, rowCenterY, row.first, keyFm, kKeyCapHeight);

        const int descX = keyStartX + metrics.keyColumnWidth + kColumnGap;
        const QRect descRect(descX,
            rowY + (metrics.rowHeight - textFm.height()) / 2,
            panelRect.right() - descX - kPanelPaddingX + 1,
            textFm.height());
        painter.setFont(textFont);
        painter.setPen(QColor::fromRgba(kDescriptionText));
        painter.drawText(descRect, Qt::AlignVCenter | Qt::AlignLeft, row.second);

        rowY += metrics.rowHeight + kRowGap;
    }

    painter.restore();
}
