#include <QtTest>
#include <QImage>
#include <QPainter>

#include "region/CursorColorDotPainter.h"
#include "region/SelectionDirtyRegionPlanner.h"

namespace {

using LabelFormat = CursorColorDotPainter::LabelFormat;

QImage paintColorDot(const QSize& size, const QPoint& cursor, const QColor& color,
                     qreal labelOpacity, LabelFormat format = LabelFormat::Hex)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    CursorColorDotPainter::paint(painter, size, cursor, color, labelOpacity, format);
    return image;
}

QRect paintedBounds(const QImage& image)
{
    QRect bounds;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y).alpha() > 0) {
                bounds |= QRect(x, y, 1, 1);
            }
        }
    }
    return bounds;
}

}  // namespace

class tst_CursorColorDotPainter : public QObject
{
    Q_OBJECT

private slots:
    void testRectSitsBelowRightOfCursor();
    void testRectFlipsAtViewportEdges();
    void testPlannerUsesColorDotRect();
    void testChipGrowsAwayFromCursor_data();
    void testChipGrowsAwayFromCursor();
    void testSwatchShowsSampledColor();
    void testLabelFollowsProgress();
    void testPaintStaysInsideRect_data();
    void testPaintStaysInsideRect();
    void testHexLabel();
    void testRgbLabelAndClipboardText();
    void testRgbChipIsWiderAndStaysInsideRect();
};

void tst_CursorColorDotPainter::testRectSitsBelowRightOfCursor()
{
    const QPoint cursor(200, 150);
    const QRect rect = CursorColorDotPainter::rect(cursor, QSize(800, 600));

    QVERIFY(rect.left() > cursor.x());
    QVERIFY(rect.top() > cursor.y());
    QVERIFY(!rect.contains(cursor));
}

void tst_CursorColorDotPainter::testRectFlipsAtViewportEdges()
{
    const QSize size(800, 600);
    const QPoint corner(size.width() - 5, size.height() - 5);
    const QRect rect = CursorColorDotPainter::rect(corner, size);

    QVERIFY(rect.right() < corner.x());
    QVERIFY(rect.bottom() < corner.y());
    QVERIFY(QRect(QPoint(0, 0), size).contains(rect));
}

void tst_CursorColorDotPainter::testPlannerUsesColorDotRect()
{
    using Style = RegionCaptureSettingsManager::CursorCompanionStyle;
    const SelectionDirtyRegionPlanner planner;
    const QSize size(800, 600);
    const QPoint cursor(300, 200);

    QCOMPARE(planner.cursorCompanionRectForCursor(Style::ColorDot, cursor, size),
             CursorColorDotPainter::rect(cursor, size));
    QCOMPARE(planner.cursorCompanionRegionForCursor(Style::ColorDot, cursor, size),
             QRegion(CursorColorDotPainter::rect(cursor, size)));
}

void tst_CursorColorDotPainter::testChipGrowsAwayFromCursor_data()
{
    QTest::addColumn<QPoint>("cursor");
    QTest::newRow("right-of-cursor") << QPoint(100, 100);
    QTest::newRow("left-of-cursor") << QPoint(395, 295);
}

void tst_CursorColorDotPainter::testChipGrowsAwayFromCursor()
{
    QFETCH(QPoint, cursor);
    const QSize size(400, 300);
    const QRect collapsed = CursorColorDotPainter::chipRect(cursor, size, 0.0);
    const QRect expanded = CursorColorDotPainter::chipRect(cursor, size, 1.0);
    const QRect swatch = CursorColorDotPainter::swatchRect(cursor, size);

    QCOMPARE(collapsed.size(), QSize(CursorColorDotPainter::kChipHeight,
                                     CursorColorDotPainter::kChipHeight));
    QCOMPARE(expanded.width(), CursorColorDotPainter::kChipExpandedWidth);
    QVERIFY(collapsed.contains(swatch));
    QVERIFY(expanded.contains(collapsed));
    // The end nearest the cursor stays put while the chip grows.
    const bool chipLeftOfCursor = expanded.right() < cursor.x();
    if (chipLeftOfCursor) {
        QCOMPARE(expanded.right(), collapsed.right());
    } else {
        QCOMPARE(expanded.left(), collapsed.left());
    }
    QVERIFY(CursorColorDotPainter::rect(cursor, size).contains(expanded));
}

void tst_CursorColorDotPainter::testSwatchShowsSampledColor()
{
    const QSize size(400, 300);
    const QColor color(58, 123, 213);
    for (const QPoint& cursor : {QPoint(100, 100), QPoint(395, 295)}) {
        const QImage image = paintColorDot(size, cursor, color, 0.0);
        const QPoint center = CursorColorDotPainter::swatchRect(cursor, size).center();
        QCOMPARE(image.pixelColor(center), color);
    }
}

void tst_CursorColorDotPainter::testLabelFollowsProgress()
{
    const QSize size(400, 300);
    const QPoint cursor(100, 100);
    const QColor color(Qt::red);
    const QRect expanded = CursorColorDotPainter::chipRect(cursor, size, 1.0);
    // Inside the label slot, past the collapsed chip.
    const QPoint labelPoint(expanded.right() - CursorColorDotPainter::kTextEndPadding -
                                CursorColorDotPainter::kTextWidth / 2,
                            expanded.center().y());

    QCOMPARE(paintColorDot(size, cursor, color, 0.0).pixelColor(labelPoint).alpha(), 0);
    QVERIFY(paintColorDot(size, cursor, color, 1.0).pixelColor(labelPoint).alpha() > 0);
}

void tst_CursorColorDotPainter::testPaintStaysInsideRect_data()
{
    QTest::addColumn<QPoint>("cursor");
    QTest::newRow("middle") << QPoint(200, 150);
    QTest::newRow("bottom-right") << QPoint(398, 298);
    QTest::newRow("top-left") << QPoint(0, 0);
}

void tst_CursorColorDotPainter::testPaintStaysInsideRect()
{
    QFETCH(QPoint, cursor);
    const QSize size(400, 300);
    for (const LabelFormat format : {LabelFormat::Hex, LabelFormat::Rgb}) {
        const QImage image = paintColorDot(size, cursor, QColor(Qt::white), 1.0, format);
        const QRect bounds = paintedBounds(image);

        QVERIFY(bounds.isValid());
        QVERIFY2(CursorColorDotPainter::rect(cursor, size).contains(bounds),
                 "Painting outside the rect would leave trails behind the cursor");
    }
}

void tst_CursorColorDotPainter::testHexLabel()
{
    QCOMPARE(CursorColorDotPainter::hexLabel(QColor(58, 123, 213)), QStringLiteral("#3A7BD5"));
    QCOMPARE(CursorColorDotPainter::hexLabel(QColor(0, 0, 0, 10)), QStringLiteral("#000000"));
}

void tst_CursorColorDotPainter::testRgbLabelAndClipboardText()
{
    const QColor color(58, 123, 213);
    QCOMPARE(CursorColorDotPainter::label(color, LabelFormat::Hex), QStringLiteral("#3A7BD5"));
    QCOMPARE(CursorColorDotPainter::label(color, LabelFormat::Rgb), QStringLiteral("58, 123, 213"));
    QCOMPARE(CursorColorDotPainter::clipboardText(color, LabelFormat::Hex),
             QStringLiteral("#3A7BD5"));
    QCOMPARE(CursorColorDotPainter::clipboardText(color, LabelFormat::Rgb),
             QStringLiteral("rgb(58, 123, 213)"));
}

void tst_CursorColorDotPainter::testRgbChipIsWiderAndStaysInsideRect()
{
    const QSize size(400, 300);
    for (const QPoint& cursor : {QPoint(100, 100), QPoint(395, 295)}) {
        const QRect hex = CursorColorDotPainter::chipRect(cursor, size, 1.0, LabelFormat::Hex);
        const QRect rgb = CursorColorDotPainter::chipRect(cursor, size, 1.0, LabelFormat::Rgb);

        QCOMPARE(rgb.width(), CursorColorDotPainter::kChipExpandedRgbWidth);
        QVERIFY(rgb.width() > hex.width());
        // Both grow from the same swatch, so switching formats does not move it.
        QVERIFY(hex.contains(CursorColorDotPainter::swatchRect(cursor, size)));
        QVERIFY(rgb.contains(CursorColorDotPainter::swatchRect(cursor, size)));
        QVERIFY(CursorColorDotPainter::rect(cursor, size).contains(rgb));
    }
}

QTEST_MAIN(tst_CursorColorDotPainter)
#include "tst_CursorColorDotPainter.moc"
