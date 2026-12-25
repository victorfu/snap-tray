#include <QtTest>
#include <QImage>
#include <QPainter>

#include "region/CursorRulerPainter.h"
#include "region/SelectionDirtyRegionPlanner.h"

namespace {
const QColor kMarkerColor(255, 196, 0);

QImage paintRulers(const QSize& size, const QPoint& cursor, const QRect& selection, qreal dpr = 1.0)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    CursorRulerPainter::paint(painter, size, cursor, selection, dpr);
    return image;
}
}  // namespace

class tst_CursorRulerPainter : public QObject
{
    Q_OBJECT

private slots:
    void testRegionCoversOnlyTheTwoEdges();
    void testPlannerUsesRulerRegion();
    void testPaintStaysInsideRegion();
    void testCursorMarkerFollowsCursor();
    void testSelectionIsShaded();
    void testMinorTickStep_data();
    void testMinorTickStep();
};

void tst_CursorRulerPainter::testRegionCoversOnlyTheTwoEdges()
{
    const QSize size(800, 600);
    const int t = CursorRulerPainter::kThickness;
    const QRegion region = CursorRulerPainter::region(size);

    QVERIFY(region.contains(QPoint(400, 0)));
    QVERIFY(region.contains(QPoint(799, t - 1)));
    QVERIFY(region.contains(QPoint(0, 300)));
    QVERIFY(region.contains(QPoint(t - 1, 599)));
    QVERIFY(!region.contains(QPoint(400, t)));
    QVERIFY(!region.contains(QPoint(t, 300)));
    QVERIFY(!region.contains(QPoint(400, 300)));
    QVERIFY(CursorRulerPainter::region(QSize()).isEmpty());
}

void tst_CursorRulerPainter::testPlannerUsesRulerRegion()
{
    using Style = RegionCaptureSettingsManager::CursorCompanionStyle;
    const SelectionDirtyRegionPlanner planner;
    const QSize size(800, 600);

    QCOMPARE(planner.cursorCompanionRegionForCursor(Style::Rulers, QPoint(300, 200), size),
             CursorRulerPainter::region(size));
    // Other styles keep their single rect.
    QCOMPARE(planner.cursorCompanionRegionForCursor(Style::Magnifier, QPoint(300, 200), size),
             QRegion(planner.magnifierRectForCursor(QPoint(300, 200), size)));
    QVERIFY(planner.cursorCompanionRegionForCursor(Style::None, QPoint(300, 200), size).isEmpty());
}

void tst_CursorRulerPainter::testPaintStaysInsideRegion()
{
    const QSize size(400, 300);
    const QImage image = paintRulers(size, QPoint(150, 120), QRect(80, 60, 120, 90));
    const QRegion region = CursorRulerPainter::region(size);

    for (int y = 0; y < size.height(); y += 3) {
        for (int x = 0; x < size.width(); x += 3) {
            if (!region.contains(QPoint(x, y))) {
                QCOMPARE(qAlpha(image.pixel(x, y)), 0);
            }
        }
    }
    QVERIFY(qAlpha(image.pixel(300, 2)) > 0);
    QVERIFY(qAlpha(image.pixel(2, 250)) > 0);
}

void tst_CursorRulerPainter::testCursorMarkerFollowsCursor()
{
    const QSize size(400, 300);
    const int t = CursorRulerPainter::kThickness;
    const QImage image = paintRulers(size, QPoint(150, 120), QRect());

    // The marker line crosses each ruler at the cursor.
    QCOMPARE(image.pixelColor(150, t - 1).rgb(), kMarkerColor.rgb());
    QCOMPARE(image.pixelColor(t - 1, 120).rgb(), kMarkerColor.rgb());
    // Away from the cursor there is no marker.
    QVERIFY(image.pixelColor(60, t - 1).rgb() != kMarkerColor.rgb());
}

void tst_CursorRulerPainter::testSelectionIsShaded()
{
    const QSize size(400, 300);
    const QPoint farCursor(390, 290);
    const QRect selection(100, 80, 150, 100);
    const QImage plain = paintRulers(size, farCursor, QRect());
    const QImage shaded = paintRulers(size, farCursor, selection);

    // Sample between ticks, in the ruler's outer half.
    QVERIFY(plain.pixel(173, 1) != shaded.pixel(173, 1));
    QVERIFY(plain.pixel(1, 133) != shaded.pixel(1, 133));
    QCOMPARE(plain.pixel(330, 1), shaded.pixel(330, 1));
    QCOMPARE(plain.pixel(1, 230), shaded.pixel(1, 230));
}

void tst_CursorRulerPainter::testMinorTickStep_data()
{
    QTest::addColumn<qreal>("dpr");
    QTest::addColumn<int>("step");
    QTest::newRow("100%") << qreal(1.0) << 10;
    QTest::newRow("125%") << qreal(1.25) << 10;
    QTest::newRow("150%") << qreal(1.5) << 10;
    QTest::newRow("200%") << qreal(2.0) << 20;
    QTest::newRow("300%") << qreal(3.0) << 20;
    QTest::newRow("invalid") << qreal(0.0) << 10;
}

void tst_CursorRulerPainter::testMinorTickStep()
{
    QFETCH(qreal, dpr);
    QFETCH(int, step);
    QCOMPARE(CursorRulerPainter::minorTickStep(dpr), step);
}

QTEST_MAIN(tst_CursorRulerPainter)
#include "tst_CursorRulerPainter.moc"
