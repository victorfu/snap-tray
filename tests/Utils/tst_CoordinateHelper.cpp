#include <QtTest>
#include <QApplication>
#include <QScreen>
#include "utils/CoordinateHelper.h"

/**
 * @brief Unit tests for CoordinateHelper utility class.
 *
 * Tests coordinate conversion functions including:
 * - Device pixel ratio handling
 * - Logical to Physical coordinate conversions
 * - Physical to Logical coordinate conversions
 * - Even physical size calculation for video encoders
 */
class tst_CoordinateHelper : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    // getDevicePixelRatio tests
    void testGetDevicePixelRatio_NullScreen();
    void testGetDevicePixelRatio_ValidScreen();

    // toPhysical(QPoint) tests
    void testToPhysicalPoint_data();
    void testToPhysicalPoint();
    void testToPhysicalPointF_DPR1_25();

    // toPhysical(QRect) tests
    void testToPhysicalRect_data();
    void testToPhysicalRect();
    void testToPhysicalCoveringRect_DPR1_5();
    void testToPhysicalCoveringRect_FractionalLeftEdgePreventsPartialRepaintGap();
    void testToPhysicalCoveringRect_RightEdgeFractionalDpr();
    void testToPhysicalScreenRect_MixedDpiSecondaryRight();
    void testToPhysicalScreenRect_MixedDpiSecondaryLeft();
    void testToPhysicalScreenRect_FullScreenRoundingClampsToPhysicalBounds();

    // toPhysical(QSize) tests
    void testToPhysicalSize_data();
    void testToPhysicalSize();

    // toLogical(QPoint) tests
    void testToLogicalPoint_data();
    void testToLogicalPoint();

    // toLogical(QRect) tests
    void testToLogicalRect_data();
    void testToLogicalRect();

    // toLogical(QSize) tests
    void testToLogicalSize_data();
    void testToLogicalSize();

    // Roundtrip tests
    void testPhysicalLogicalRoundtrip_Point_DPR1();
    void testPhysicalLogicalRoundtrip_Point_DPR2();

    // toEvenPhysicalSize tests
    void testToEvenPhysicalSize_EvenInput();
    void testToEvenPhysicalSize_OddWidth();
    void testToEvenPhysicalSize_OddHeight();
    void testToEvenPhysicalSize_BothOdd();
    void testToEvenPhysicalSize_DPR2_EvenResult();
    void testToEvenPhysicalSize_DPR1_5();
    void testToEvenPhysicalSize_SmallSize();
    void testToEvenPhysicalSize_ZeroSize();
};

void tst_CoordinateHelper::initTestCase()
{
}

void tst_CoordinateHelper::cleanupTestCase()
{
}

// ============================================================================
// getDevicePixelRatio tests
// ============================================================================

void tst_CoordinateHelper::testGetDevicePixelRatio_NullScreen()
{
    qreal dpr = CoordinateHelper::getDevicePixelRatio(nullptr);
    QCOMPARE(dpr, 1.0);
}

void tst_CoordinateHelper::testGetDevicePixelRatio_ValidScreen()
{
    QScreen* screen = QApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for testing");
    }

    qreal dpr = CoordinateHelper::getDevicePixelRatio(screen);
    QVERIFY(dpr >= 1.0);  // DPR is always >= 1.0
    QCOMPARE(dpr, screen->devicePixelRatio());
}

// ============================================================================
// toPhysical(QPoint) tests
// ============================================================================

void tst_CoordinateHelper::testToPhysicalPoint_data()
{
    QTest::addColumn<QPoint>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QPoint>("expected");
    QTest::newRow("DPR1") << QPoint(100, 200) << 1.0 << QPoint(100, 200);
    QTest::newRow("DPR2") << QPoint(100, 200) << 2.0 << QPoint(200, 400);
    QTest::newRow("DPR1_5") << QPoint(100, 200) << 1.5 << QPoint(150, 300);
    QTest::newRow("DPR1_5-rounding") << QPoint(101, 201) << 1.5 << QPoint(152, 302);
    QTest::newRow("NegativeCoordinates") << QPoint(-100, -200) << 2.0 << QPoint(-200, -400);
    QTest::newRow("ZeroCoordinates") << QPoint(0, 0) << 2.0 << QPoint(0, 0);
    QTest::newRow("LargeCoordinates") << QPoint(10000, 20000) << 2.0 << QPoint(20000, 40000);
}

void tst_CoordinateHelper::testToPhysicalPoint()
{
    QFETCH(QPoint, input);
    QFETCH(double, dpr);
    QFETCH(QPoint, expected);
    QCOMPARE(CoordinateHelper::toPhysical(input, dpr), expected);
}

void tst_CoordinateHelper::testToPhysicalPointF_DPR1_25()
{
    QPointF logical(10.2, 20.6);
    QPoint physical = CoordinateHelper::toPhysical(logical, 1.25);
    QCOMPARE(physical, QPoint(13, 26));
}

// ============================================================================
// toPhysical(QRect) tests
// ============================================================================

void tst_CoordinateHelper::testToPhysicalRect_data()
{
    QTest::addColumn<QRect>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QRect>("expected");
    QTest::newRow("DPR1") << QRect(10, 20, 100, 200) << 1.0 << QRect(10, 20, 100, 200);
    QTest::newRow("DPR2") << QRect(10, 20, 100, 200) << 2.0 << QRect(20, 40, 200, 400);
    QTest::newRow("DPR1_5") << QRect(10, 20, 100, 200) << 1.5 << QRect(15, 30, 150, 300);
    QTest::newRow("DPR1_25") << QRect(3, 5, 7, 9) << 1.25 << QRect(4, 6, 9, 11);
    QTest::newRow("NegativePosition") << QRect(-50, -100, 100, 200) << 2.0 << QRect(-100, -200, 200, 400);
}

void tst_CoordinateHelper::testToPhysicalRect()
{
    QFETCH(QRect, input);
    QFETCH(double, dpr);
    QFETCH(QRect, expected);
    QCOMPARE(CoordinateHelper::toPhysical(input, dpr), expected);
}

void tst_CoordinateHelper::testToPhysicalCoveringRect_DPR1_5()
{
    QRect logical(1, 1, 3, 3);
    QRect covering = CoordinateHelper::toPhysicalCoveringRect(logical, 1.5);
    QCOMPARE(covering, QRect(1, 1, 5, 5));
}

void tst_CoordinateHelper::testToPhysicalCoveringRect_FractionalLeftEdgePreventsPartialRepaintGap()
{
    const qreal dpr = 1.5;
    const QRect logicalDirty(101, 20, 200, 80);
    const QRect rounded = CoordinateHelper::toPhysical(logicalDirty, dpr);
    const QRect covering = CoordinateHelper::toPhysicalCoveringRect(logicalDirty, dpr);

    QCOMPARE(rounded.left(), 152);
    QCOMPARE(covering.left(), 151);
    QVERIFY(!rounded.contains(QPoint(151, 40)));
    QVERIFY(covering.contains(QPoint(151, 40)));
    QVERIFY(covering.right() >= rounded.right());
}

void tst_CoordinateHelper::testToPhysicalCoveringRect_RightEdgeFractionalDpr()
{
    const qreal dpr = 1.5;
    const QSize logicalScreenSize(1920, 1080);
    const QSize physicalScreenSize = CoordinateHelper::toPhysical(logicalScreenSize, dpr);
    const QRect physicalScreenRect(QPoint(0, 0), physicalScreenSize);

    // Right-most 1 logical pixel should remain inside the physical screen bounds.
    const QRect logicalRegion(1919, 100, 1, 1);
    const QRect covering = CoordinateHelper::toPhysicalCoveringRect(logicalRegion, dpr);

    QCOMPARE(covering, QRect(2878, 150, 2, 2));
    QVERIFY(physicalScreenRect.contains(covering));
}

void tst_CoordinateHelper::testToPhysicalScreenRect_MixedDpiSecondaryRight()
{
    // Qt exposes the secondary origin in logical coordinates, while DXGI uses
    // the native desktop origin. Multiplying the Qt origin by 1.5 would produce
    // x=3030 here and select/crop the wrong output.
    const QRect logicalScreen(1920, 0, 1707, 960);
    const QRect physicalScreen(1920, 0, 2560, 1440);
    const QRect logicalRegion(2020, 100, 400, 200);

    QCOMPARE(CoordinateHelper::toPhysicalScreenRect(
                 logicalRegion, logicalScreen, physicalScreen, 1.5),
             QRect(2070, 150, 600, 300));
}

void tst_CoordinateHelper::testToPhysicalScreenRect_MixedDpiSecondaryLeft()
{
    // Windows keeps native screen positions while Qt scales the screen size,
    // producing the documented "islands of screens" logical geometry.
    const QRect logicalScreen(-2560, 0, 1707, 960);
    const QRect physicalScreen(-2560, 0, 2560, 1440);
    const QRect logicalRegion(-2460, 50, 200, 100);

    QCOMPARE(CoordinateHelper::toPhysicalScreenRect(
                 logicalRegion, logicalScreen, physicalScreen, 1.5),
             QRect(-2410, 75, 300, 150));
}

void tst_CoordinateHelper::testToPhysicalScreenRect_FullScreenRoundingClampsToPhysicalBounds()
{
    // 1707 * 1.5 is 2560.5. A covering conversion is deliberately 2561px,
    // but a full-screen request must be clamped to the actual 2560px output.
    const QRect logicalScreen(1920, 0, 1707, 960);
    const QRect physicalScreen(1920, 0, 2560, 1440);

    QCOMPARE(CoordinateHelper::toPhysicalScreenRect(
                 logicalScreen, logicalScreen, physicalScreen, 1.5),
             physicalScreen);
}

// ============================================================================
// toPhysical(QSize) tests
// ============================================================================

void tst_CoordinateHelper::testToPhysicalSize_data()
{
    QTest::addColumn<QSize>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QSize>("expected");
    QTest::newRow("DPR1") << QSize(100, 200) << 1.0 << QSize(100, 200);
    QTest::newRow("DPR2") << QSize(100, 200) << 2.0 << QSize(200, 400);
    QTest::newRow("DPR1_5") << QSize(100, 200) << 1.5 << QSize(150, 300);
    QTest::newRow("ZeroSize") << QSize(0, 0) << 2.0 << QSize(0, 0);
}

void tst_CoordinateHelper::testToPhysicalSize()
{
    QFETCH(QSize, input);
    QFETCH(double, dpr);
    QFETCH(QSize, expected);
    QCOMPARE(CoordinateHelper::toPhysical(input, dpr), expected);
}

// ============================================================================
// toLogical(QPoint) tests
// ============================================================================

void tst_CoordinateHelper::testToLogicalPoint_data()
{
    QTest::addColumn<QPoint>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QPoint>("expected");
    QTest::newRow("DPR1") << QPoint(100, 200) << 1.0 << QPoint(100, 200);
    QTest::newRow("DPR2") << QPoint(200, 400) << 2.0 << QPoint(100, 200);
    QTest::newRow("DPR1_5") << QPoint(150, 300) << 1.5 << QPoint(100, 200);
    QTest::newRow("DPR1_5-rounding") << QPoint(151, 301) << 1.5 << QPoint(101, 201);
    QTest::newRow("DPR0_ReturnsOriginal") << QPoint(100, 200) << 0.0 << QPoint(100, 200);
    QTest::newRow("NegativeCoordinates") << QPoint(-200, -400) << 2.0 << QPoint(-100, -200);
}

void tst_CoordinateHelper::testToLogicalPoint()
{
    QFETCH(QPoint, input);
    QFETCH(double, dpr);
    QFETCH(QPoint, expected);
    QCOMPARE(CoordinateHelper::toLogical(input, dpr), expected);
}

// ============================================================================
// toLogical(QRect) tests
// ============================================================================

void tst_CoordinateHelper::testToLogicalRect_data()
{
    QTest::addColumn<QRect>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QRect>("expected");
    QTest::newRow("DPR1") << QRect(10, 20, 100, 200) << 1.0 << QRect(10, 20, 100, 200);
    QTest::newRow("DPR2") << QRect(20, 40, 200, 400) << 2.0 << QRect(10, 20, 100, 200);
    QTest::newRow("DPR1_25") << QRect(4, 6, 9, 11) << 1.25 << QRect(3, 5, 7, 9);
    QTest::newRow("DPR0_ReturnsOriginal") << QRect(10, 20, 100, 200) << 0.0 << QRect(10, 20, 100, 200);
}

void tst_CoordinateHelper::testToLogicalRect()
{
    QFETCH(QRect, input);
    QFETCH(double, dpr);
    QFETCH(QRect, expected);
    QCOMPARE(CoordinateHelper::toLogical(input, dpr), expected);
}

// ============================================================================
// toLogical(QSize) tests
// ============================================================================

void tst_CoordinateHelper::testToLogicalSize_data()
{
    QTest::addColumn<QSize>("input");
    QTest::addColumn<double>("dpr");
    QTest::addColumn<QSize>("expected");
    QTest::newRow("DPR1") << QSize(100, 200) << 1.0 << QSize(100, 200);
    QTest::newRow("DPR2") << QSize(200, 400) << 2.0 << QSize(100, 200);
    QTest::newRow("DPR0_ReturnsOriginal") << QSize(100, 200) << 0.0 << QSize(100, 200);
}

void tst_CoordinateHelper::testToLogicalSize()
{
    QFETCH(QSize, input);
    QFETCH(double, dpr);
    QFETCH(QSize, expected);
    QCOMPARE(CoordinateHelper::toLogical(input, dpr), expected);
}

// ============================================================================
// Roundtrip tests
// ============================================================================

void tst_CoordinateHelper::testPhysicalLogicalRoundtrip_Point_DPR1()
{
    QPoint original(100, 200);
    QPoint physical = CoordinateHelper::toPhysical(original, 1.0);
    QPoint logical = CoordinateHelper::toLogical(physical, 1.0);
    QCOMPARE(logical, original);
}

void tst_CoordinateHelper::testPhysicalLogicalRoundtrip_Point_DPR2()
{
    QPoint original(100, 200);
    QPoint physical = CoordinateHelper::toPhysical(original, 2.0);
    QPoint logical = CoordinateHelper::toLogical(physical, 2.0);
    QCOMPARE(logical, original);
}

// ============================================================================
// toEvenPhysicalSize tests
// ============================================================================

void tst_CoordinateHelper::testToEvenPhysicalSize_EvenInput()
{
    QSize logical(100, 200);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.0);
    QCOMPARE(result, QSize(100, 200));
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_OddWidth()
{
    QSize logical(101, 200);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.0);
    QCOMPARE(result, QSize(102, 200));  // 101 -> 102
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_OddHeight()
{
    QSize logical(100, 201);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.0);
    QCOMPARE(result, QSize(100, 202));  // 201 -> 202
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_BothOdd()
{
    QSize logical(101, 201);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.0);
    QCOMPARE(result, QSize(102, 202));
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_DPR2_EvenResult()
{
    // 50 * 2 = 100 (even), 75 * 2 = 150 (even)
    QSize logical(50, 75);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 2.0);
    QCOMPARE(result, QSize(100, 150));
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_DPR1_5()
{
    // 101 * 1.5 = 151.5 -> rounds to 152 (even)
    // 101 * 1.5 = 151.5 -> rounds to 152 (even)
    QSize logical(101, 101);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.5);
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_SmallSize()
{
    QSize logical(1, 1);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 1.0);
    QCOMPARE(result, QSize(2, 2));  // 1 -> 2
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

void tst_CoordinateHelper::testToEvenPhysicalSize_ZeroSize()
{
    QSize logical(0, 0);
    QSize result = CoordinateHelper::toEvenPhysicalSize(logical, 2.0);
    QCOMPARE(result, QSize(0, 0));
    QCOMPARE(result.width() % 2, 0);
    QCOMPARE(result.height() % 2, 0);
}

QTEST_MAIN(tst_CoordinateHelper)
#include "tst_CoordinateHelper.moc"
