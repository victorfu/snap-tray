#include <QtTest/QtTest>

#include "cursor/CursorStyleCatalog.h"

namespace {
void verifyMoveCursor(const QCursor& cursor)
{
#ifdef Q_OS_MACOS
    const QCursor expected =
        CursorStyleCatalog::instance().cursorForStyle(CursorStyleSpec::fromShape(Qt::SizeAllCursor));
    QCOMPARE(cursor.shape(), Qt::BitmapCursor);
    QVERIFY(!cursor.pixmap().isNull());
    QCOMPARE(cursor.hotSpot(), expected.hotSpot());
    QCOMPARE(cursor.pixmap().deviceIndependentSize(),
             expected.pixmap().deviceIndependentSize());
#else
    QCOMPARE(cursor.shape(), Qt::SizeAllCursor);
#endif
}
}  // namespace

class TestCursorStyleCatalog : public QObject
{
    Q_OBJECT

private slots:
    void testSystemShapeMapping();
    void testMoveCursorUsesPlatformSafeMapping();
    void testSelectionDragCursorSize_data();
    void testSelectionDragCursorSize();
    void testLegacyCursorPassthrough();
    void testMosaicBrushUsesCenteredHotspot();
    void testEraserBrushUsesCenteredHotspot();
    void testMosaicBrushUsesStableCachedPixmap();
    void testEraserBrushUsesStableCachedPixmap();
};

void TestCursorStyleCatalog::testSystemShapeMapping()
{
    const auto spec = CursorStyleSpec::fromShape(Qt::PointingHandCursor);
    QCOMPARE(spec.styleId, CursorStyleId::PointingHand);
    QCOMPARE(CursorStyleCatalog::instance().cursorForStyle(spec).shape(), Qt::PointingHandCursor);
}

void TestCursorStyleCatalog::testMoveCursorUsesPlatformSafeMapping()
{
    const auto spec = CursorStyleSpec::fromShape(Qt::SizeAllCursor);
    QCOMPARE(spec.styleId, CursorStyleId::Move);
    verifyMoveCursor(CursorStyleCatalog::instance().cursorForStyle(spec));
}

void TestCursorStyleCatalog::testSelectionDragCursorSize_data()
{
    QTest::addColumn<qreal>("dpr");
    QTest::newRow("100%") << qreal(1.0);
    QTest::newRow("125%") << qreal(1.25);
    QTest::newRow("200%") << qreal(2.0);
    QTest::newRow("300%") << qreal(3.0);
}

void TestCursorStyleCatalog::testSelectionDragCursorSize()
{
    QFETCH(qreal, dpr);
    const auto& catalog = CursorStyleCatalog::instance();
    const QCursor cursor = catalog.selectionDragCursor(dpr);
#ifdef Q_OS_WIN
    if (dpr > 1.0 && QGuiApplication::platformName() == QStringLiteral("windows")) {
        QCOMPARE(cursor.shape(), Qt::BitmapCursor);
        const QImage image = cursor.pixmap().toImage();
        QCOMPARE(image.devicePixelRatio(), dpr);
        QRect visible;
        int opaquePixels = 0;
        int whitePixels = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor color = image.pixelColor(x, y);
                if (color.alpha() > 0) {
                    visible |= QRect(x, y, 1, 1);
                }
                if (color.alpha() == 255) {
                    ++opaquePixels;
                    whitePixels += color.lightness() >= 240;
                }
            }
        }
        // The Windows move cursor is about 23 logical pixels across.
        QVERIFY(visible.width() >= 21 * dpr && visible.width() <= 26 * dpr);
        QVERIFY(visible.height() >= 21 * dpr && visible.height() <= 26 * dpr);
        const QPoint hotspot = cursor.hotSpot() * dpr;
        QVERIFY(visible.contains(hotspot));
        QVERIFY(qAlpha(image.pixel(hotspot)) > 0);
        // The Qt Windows fist has a white palm and a dark outline.
        QVERIFY(whitePixels > opaquePixels / 2);
        QCOMPARE(catalog.selectionDragCursor(dpr).pixmap().cacheKey(), cursor.pixmap().cacheKey());
        return;
    }
#endif
    QCOMPARE(cursor.shape(), Qt::ClosedHandCursor);
}

void TestCursorStyleCatalog::testLegacyCursorPassthrough()
{
    const QCursor waitCursor(Qt::WaitCursor);
    const auto spec = CursorStyleSpec::fromCursor(waitCursor);
    QCOMPARE(spec.styleId, CursorStyleId::LegacyCursor);
    QCOMPARE(CursorStyleCatalog::instance().cursorForStyle(spec).shape(), Qt::WaitCursor);
}

void TestCursorStyleCatalog::testMosaicBrushUsesCenteredHotspot()
{
    CursorStyleSpec spec;
    spec.styleId = CursorStyleId::MosaicBrush;
    spec.primaryValue = 18;

    const QCursor cursor = CursorStyleCatalog::instance().cursorForStyle(spec);
    const QPixmap pixmap = cursor.pixmap();
    const QSizeF logicalSize = pixmap.deviceIndependentSize();

    QVERIFY(!pixmap.isNull());
    QVERIFY(pixmap.devicePixelRatio() >= 2.0);
    QCOMPARE(cursor.hotSpot(),
             QPoint(qRound(logicalSize.width() / 2.0), qRound(logicalSize.height() / 2.0)));
}

void TestCursorStyleCatalog::testEraserBrushUsesCenteredHotspot()
{
    CursorStyleSpec spec;
    spec.styleId = CursorStyleId::EraserBrush;
    spec.primaryValue = 24;

    const QCursor cursor = CursorStyleCatalog::instance().cursorForStyle(spec);
    const QPixmap pixmap = cursor.pixmap();
    const QSizeF logicalSize = pixmap.deviceIndependentSize();

    QVERIFY(!pixmap.isNull());
    QVERIFY(pixmap.devicePixelRatio() >= 2.0);
    QCOMPARE(cursor.hotSpot(),
             QPoint(qRound(logicalSize.width() / 2.0), qRound(logicalSize.height() / 2.0)));
}

void TestCursorStyleCatalog::testMosaicBrushUsesStableCachedPixmap()
{
    CursorStyleSpec spec;
    spec.styleId = CursorStyleId::MosaicBrush;
    spec.primaryValue = 18;

    const QCursor first = CursorStyleCatalog::instance().cursorForStyle(spec);
    const QCursor second = CursorStyleCatalog::instance().cursorForStyle(spec);

    QCOMPARE(first.pixmap().cacheKey(), second.pixmap().cacheKey());
    QCOMPARE(first.hotSpot(), second.hotSpot());
}

void TestCursorStyleCatalog::testEraserBrushUsesStableCachedPixmap()
{
    CursorStyleSpec spec;
    spec.styleId = CursorStyleId::EraserBrush;
    spec.primaryValue = 24;

    const QCursor first = CursorStyleCatalog::instance().cursorForStyle(spec);
    const QCursor second = CursorStyleCatalog::instance().cursorForStyle(spec);

    QCOMPARE(first.pixmap().cacheKey(), second.pixmap().cacheKey());
    QCOMPARE(first.hotSpot(), second.hotSpot());
}

QTEST_MAIN(TestCursorStyleCatalog)
#include "tst_CursorStyleCatalog.moc"
