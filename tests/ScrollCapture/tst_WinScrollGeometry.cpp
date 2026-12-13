#include "scrollcapture/WinScrollGeometry.h"

#include <QtTest>

using namespace snaptray::scrollcapture;

class tst_WinScrollGeometry : public QObject
{
    Q_OBJECT

private slots:
    void logicalBounds_data();
    void logicalBounds();
    void percentSteps();
    void documentPixels()
    {
        const QRect work(0,0,1920,1128);
        const QRect render(0,130,1920,998);
        QCOMPARE(verifiedDocumentPixels(render, render, work), render);
        QCOMPARE(verifiedDocumentPixels(render.translated(0,1), render, work), QRect(0,131,1920,997));
        QVERIFY(verifiedDocumentPixels(render.translated(0,2), render, work).isEmpty());
        QVERIFY(verifiedDocumentPixels(render.translated(1,0), render, work).isEmpty());
        QVERIFY(verifiedDocumentPixels(render, render, work.adjusted(0,0,0,-1)).isEmpty());
        QVERIFY(verifiedDocumentPixels(render, render.adjusted(4,0,-4,0), work).isEmpty());
    }
    void articleBounds()
    {
        const QRect doc(59,139,1383,758);
        const QRect main(419,375,1004,21583);
        const QRect left(59,375,320,636);
        const QRect right(1103,375,320,636);
        const QPoint hit(755,549);
        const auto column = articleColumn(doc, main, left, right, hit);
        QCOMPARE(column, QRect(419,375,684,522));
        QVERIFY(articleColumn(doc, main.translated(0,-663), left.translated(0,-114),
                              right.translated(0,-114), hit).contains(column));
        QVERIFY(articleColumn(doc, main, left, right, left.center()).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right, right.center()).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right.translated(0,1), hit).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right.adjusted(0,0,0,-200), hit).isEmpty());
        QVERIFY(articleColumn(doc, main, {}, right, hit).isEmpty());
        QVERIFY(articleColumn(doc, main, left, {}, hit).isEmpty());
    }
    void contentPixels()
    {
        QCOMPARE(chromiumContentPixels({188,163,760,420}, {}, 1), QRect(188,163,745,420));
        QCOMPARE(chromiumContentPixels({281,245,1140,630}, {}, 1.5), QRect(281,245,1117,630));
        QCOMPARE(chromiumContentPixels({-1801,85,960,525}, {-1920,0}, 1.25), QRect(119,85,941,525));
        QVERIFY(chromiumContentPixels({0,0,15,420}, {}, 1).isEmpty());
    }
};

void tst_WinScrollGeometry::percentSteps()
{
    // 125% display, 873 physical rows, 699 outward-rounded logical rows.
    constexpr double ratio = 873.0 / 2400;
    QCOMPARE(*nextScrollPercent(0, ratio, 873, false), 16000.0 / 1527);
    QCOMPARE(*nextScrollPercent(1, ratio, 873, true), 100 - 16000.0 / 1527);
    QCOMPARE(*nextScrollPercent(0.99, ratio, 873, false), 100.0);
    QCOMPARE(*nextScrollPercent(0.01, ratio, 873, true), 0.0);
    QCOMPARE(*nextScrollPercent(0, 0.5, 320, false), 25.0);
    QVERIFY(!nextScrollPercent(1, ratio, 873, false));
    QVERIFY(!nextScrollPercent(0, ratio, 873, true));
    QVERIFY(!nextScrollPercent(-1, ratio, 873, true));
    QVERIFY(!nextScrollPercent(0, 1, 873, false));
    QVERIFY(!nextScrollPercent(0, 0, 873, false));
    QVERIFY(!nextScrollPercent(0, ratio, 0, false));
    QVERIFY(!nextScrollPercent(qQNaN(), ratio, 873, false));
}

void tst_WinScrollGeometry::logicalBounds_data()
{
    QTest::addColumn<QRectF>("physicalBounds");
    QTest::addColumn<QPoint>("screenOrigin");
    QTest::addColumn<qreal>("devicePixelRatio");
    QTest::addColumn<QRect>("expected");

    // #427: the right edge is 14 physical pixels beyond a 1920 px screen.
    QTest::newRow("chrome-right-overhang") << QRectF(356, 167, 1578, 975) << QPoint()
                                          << qreal(1.5) << QRect(237, 111, 1053, 651);
    QTest::newRow("maximized-150-percent") << QRectF(0, 131, 1920, 998) << QPoint()
                                           << qreal(1.5) << QRect(0, 87, 1280, 666);
    QTest::newRow("negative-origin-and-overhang") << QRectF(-1662, -210, 1200, 900)
        << QPoint(-1600, -192) << qreal(1.25) << QRect(-1650, -207, 961, 721);
    QTest::newRow("unscaled") << QRectF(4, 80, 1912, 1068) << QPoint() << qreal(1)
                              << QRect(4, 80, 1912, 1068);
}

void tst_WinScrollGeometry::logicalBounds()
{
    QFETCH(QRectF, physicalBounds);
    QFETCH(QPoint, screenOrigin);
    QFETCH(qreal, devicePixelRatio);
    QFETCH(QRect, expected);

    QCOMPARE(logicalScrollBounds(physicalBounds, screenOrigin, devicePixelRatio), expected);
}

QTEST_APPLESS_MAIN(tst_WinScrollGeometry)
#include "tst_WinScrollGeometry.moc"
