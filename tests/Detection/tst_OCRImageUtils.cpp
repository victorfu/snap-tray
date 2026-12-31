#include <QtTest>
#include "utils/OCRImageUtils.h"

class TestOCRImageUtils : public QObject
{
    Q_OBJECT
private slots:
    void testPhysicalLimit_data();
    void testPhysicalLimit();
    void testCoordinatesAfterResize();
    void testInvalidInput();
    void transparentText()
    {
        QImage image(3, 1, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        image.setDevicePixelRatio(1.5);
        image.setPixelColor(1, 0, QColor(0, 0, 0, 128));
        image.setPixelColor(2, 0, Qt::black);
        const auto pixels = OCRImageUtils::withContrast(image);
        QCOMPARE(pixels.pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(pixels.pixelColor(1, 0), QColor(127, 127, 127));
        QCOMPARE(pixels.pixelColor(2, 0), QColor(Qt::black));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::transparent));
        const auto preserved = OCRImageUtils::withContrast(image, OCRImageUtils::AlphaMode::Preserve);
        QCOMPARE(preserved.pixelColor(0, 0), QColor(Qt::transparent));
        QCOMPARE(preserved.pixelColor(1, 0), QColor(255, 255, 255, 128));
        QCOMPARE(preserved.pixelColor(2, 0), QColor(Qt::white));
        QCOMPARE(preserved.devicePixelRatio(), image.devicePixelRatio());
        image.setPixelColor(2, 0, Qt::white);
        QCOMPARE(OCRImageUtils::withContrast(image, OCRImageUtils::AlphaMode::Preserve), image);
        const auto light = OCRImageUtils::withContrast(image);
        QCOMPARE(light.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(light.pixelColor(2, 0), QColor(Qt::white));
    }
#ifdef Q_OS_WIN
    void winRtPixelLayout();
#endif
};

void TestOCRImageUtils::testPhysicalLimit_data()
{
    QTest::addColumn<QSize>("size");
    QTest::addColumn<qreal>("dpr");
    for (QSize size : {QSize(128, 128), QSize(129, 64), QSize(64, 129),
                       QSize(1024, 768), QSize(8192, 1), QSize(1, 8192)}) {
        for (qreal dpr : {1.0, 1.5, 2.0}) {
            QTest::addRow("%dx%d-dpr-%g", size.width(), size.height(), dpr) << size << dpr;
        }
    }
}

void TestOCRImageUtils::testPhysicalLimit()
{
    QFETCH(QSize, size);
    QFETCH(qreal, dpr);
    QImage original(size, QImage::Format_RGB32);
    original.fill(Qt::white);
    original.setPixel(0, 0, qRgb(255, 0, 0));
    original.setDevicePixelRatio(dpr);
    const QImage fitted = OCRImageUtils::fitForRecognition(original, 128);
    QVERIFY(!fitted.isNull());
    QVERIFY(fitted.width() <= 128 && fitted.height() <= 128);
    QCOMPARE(fitted.devicePixelRatio(), 1.0);
    QCOMPARE(original.size(), size);
    QCOMPARE(original.devicePixelRatio(), dpr);
    if (size.width() <= 128 && size.height() <= 128) {
        original.setDevicePixelRatio(1.0);
        QCOMPARE(fitted, original);
    }
    // A rectangle covering the prepared image must cover the whole source
    // again, including fractional DPR and rounded resized dimensions.
    QCOMPARE(OCRImageUtils::normalizedBoundingRect(QRectF(QPointF(), fitted.size()), fitted.size()),
             QRectF(0, 0, 1, 1));
}

void TestOCRImageUtils::testCoordinatesAfterResize()
{
    QImage original(7001, 5003, QImage::Format_RGB32);
    original.fill(Qt::white);
    original.setDevicePixelRatio(2.0);
    const QImage fitted = OCRImageUtils::fitForRecognition(original, 2048);
    const QRectF expected(0.25, 0.5, 0.25, 0.125);
    const QRectF recognized(expected.x() * fitted.width(), expected.y() * fitted.height(),
                            expected.width() * fitted.width(), expected.height() * fitted.height());
    // A rect found in the downscaled image maps back to the same share of the
    // original, so callers can place results on the full-size image.
    const QRectF normalized = OCRImageUtils::normalizedBoundingRect(recognized, fitted.size());
    QCOMPARE(normalized, expected);
    const QRect onOriginal(qFloor(normalized.x() * original.width()),
                           qFloor(normalized.y() * original.height()),
                           qCeil(normalized.width() * original.width()),
                           qCeil(normalized.height() * original.height()));
    QVERIFY(onOriginal.contains(QPoint(qRound(0.375 * original.width()),
                                       qRound(0.5625 * original.height()))));
}

void TestOCRImageUtils::testInvalidInput()
{
    QVERIFY(OCRImageUtils::fitForRecognition({}, 128).isNull());
    QVERIFY(OCRImageUtils::fitForRecognition(QImage(10, 10, QImage::Format_RGB32), 0).isNull());
    QCOMPARE(OCRImageUtils::normalizedBoundingRect(QRectF(1, 2, 3, 4), {}), QRectF());
}

#ifdef Q_OS_WIN
void TestOCRImageUtils::winRtPixelLayout()
{
    QImage image(3, 1, QImage::Format_RGBA8888);
    image.setPixelColor(0, 0, QColor(255, 0, 0, 128));
    image.setPixelColor(1, 0, QColor(255, 255, 255, 0));
    image.setPixelColor(2, 0, QColor(10, 20, 30, 255));
    const auto pixels = OCRImageUtils::winRtPixels(image);
    QCOMPARE(pixels.format(), QImage::Format_RGBA8888_Premultiplied);
    QCOMPARE(QByteArray(reinterpret_cast<const char*>(pixels.constBits()), 12),
             QByteArray::fromHex("80000080 00000000 0a141eff"));
}
#endif

QTEST_MAIN(TestOCRImageUtils)
#include "tst_OCRImageUtils.moc"
