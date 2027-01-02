#include <QtTest/QtTest>
#include <array>
#include <QImage>
#include <QPainter>

#include "annotations/EmojiStickerAnnotation.h"

namespace {
QRect nonTransparentBounds(const QImage& image)
{
    int minX = image.width();
    int minY = image.height();
    int maxX = -1;
    int maxY = -1;

    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) <= 0) {
                continue;
            }
            minX = qMin(minX, x);
            minY = qMin(minY, y);
            maxX = qMax(maxX, x);
            maxY = qMax(maxY, y);
        }
    }

    if (maxX < minX || maxY < minY) {
        return QRect();
    }

    return QRect(QPoint(minX, minY), QPoint(maxX, maxY));
}

QString rectToString(const QRect& rect)
{
    return QStringLiteral("[%1,%2 %3x%4]")
        .arg(rect.x())
        .arg(rect.y())
        .arg(rect.width())
        .arg(rect.height());
}
} // namespace

class TestEmojiStickerAnnotation : public QObject
{
    Q_OBJECT

private slots:
    void testDefaultTransformState();
    void testRotationChangesBoundsButKeepsCenter();
    void testMirrorPreservesHitAtCenter();
    void testClonePreservesTransformState();
    void testDrawWithTransformProducesPixels();
    void testScaleKeepsCenterAtAnchor();
    void testGeometryMatchesRenderedPixels();
    void testEnlargedStickerMatchesNativeRaster();
    void testColorEmojiIsNotClipped();
};

void TestEmojiStickerAnnotation::testDefaultTransformState()
{
    EmojiStickerAnnotation sticker(QPoint(80, 80), QStringLiteral("WW"), 1.0);
    QCOMPARE(sticker.rotation(), 0.0);
    QCOMPARE(sticker.mirrorX(), false);
    QCOMPARE(sticker.mirrorY(), false);
}

void TestEmojiStickerAnnotation::testRotationChangesBoundsButKeepsCenter()
{
    EmojiStickerAnnotation sticker(QPoint(120, 120), QStringLiteral("WWWW"), 1.0);

    const QRectF baseBounds = sticker.transformedBoundingPolygon().boundingRect();
    const QPointF baseCenter = baseBounds.center();
    QVERIFY(baseBounds.width() > baseBounds.height());

    sticker.setRotation(90.0);
    const QRectF rotatedBounds = sticker.transformedBoundingPolygon().boundingRect();
    const QPointF rotatedCenter = rotatedBounds.center();

    QVERIFY(qAbs(rotatedCenter.x() - baseCenter.x()) < 0.01);
    QVERIFY(qAbs(rotatedCenter.y() - baseCenter.y()) < 0.01);
    QVERIFY(rotatedBounds.height() > rotatedBounds.width());
}

void TestEmojiStickerAnnotation::testMirrorPreservesHitAtCenter()
{
    EmojiStickerAnnotation sticker(QPoint(100, 100), QStringLiteral("WW"), 1.0);
    const QPoint center = sticker.center().toPoint();

    QVERIFY(sticker.containsPoint(center));
    sticker.setMirror(true, false);
    QVERIFY(sticker.containsPoint(center));
    sticker.setMirror(false, true);
    QVERIFY(sticker.containsPoint(center));
    sticker.setMirror(true, true);
    QVERIFY(sticker.containsPoint(center));
}

void TestEmojiStickerAnnotation::testClonePreservesTransformState()
{
    EmojiStickerAnnotation original(QPoint(140, 90), QStringLiteral("WW"), 1.25);
    original.setRotation(270.0);
    original.setMirror(true, true);

    auto clonedBase = original.clone();
    auto* cloned = dynamic_cast<EmojiStickerAnnotation*>(clonedBase.get());
    QVERIFY(cloned != nullptr);

    QCOMPARE(cloned->position(), original.position());
    QCOMPARE(cloned->emoji(), original.emoji());
    QCOMPARE(cloned->scale(), original.scale());
    QCOMPARE(cloned->rotation(), original.rotation());
    QCOMPARE(cloned->mirrorX(), original.mirrorX());
    QCOMPARE(cloned->mirrorY(), original.mirrorY());
}

void TestEmojiStickerAnnotation::testDrawWithTransformProducesPixels()
{
    EmojiStickerAnnotation sticker(QPoint(90, 90), QStringLiteral("WW"), 1.0);
    sticker.setRotation(90.0);
    sticker.setMirror(true, false);

    QImage image(220, 220, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    sticker.draw(painter);
    painter.end();

    bool hasVisiblePixel = false;
    for (int y = 0; y < image.height() && !hasVisiblePixel; ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 0) {
                hasVisiblePixel = true;
                break;
            }
        }
    }

    QVERIFY(hasVisiblePixel);
}

void TestEmojiStickerAnnotation::testScaleKeepsCenterAtAnchor()
{
    const QPoint anchor(150, 110);
    EmojiStickerAnnotation sticker(anchor, QString::fromUtf8("\xF0\x9F\x98\x80"), 1.0);

    const std::array<qreal, 5> scales = {0.25, 0.75, 1.0, 2.0, 4.0};
    for (qreal scale : scales) {
        sticker.setScale(scale);
        const QPointF boundsCenter = sticker.transformedBoundingPolygon().boundingRect().center();
        QVERIFY(qAbs(boundsCenter.x() - anchor.x()) < 0.01);
        QVERIFY(qAbs(boundsCenter.y() - anchor.y()) < 0.01);
    }
}

void TestEmojiStickerAnnotation::testGeometryMatchesRenderedPixels()
{
    EmojiStickerAnnotation sticker(QPoint(140, 120), QString::fromUtf8("\xF0\x9F\x98\x80"), 1.8);

    QImage image(320, 260, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    sticker.draw(painter);
    painter.end();

    const QRect renderedBounds = nonTransparentBounds(image);
    QVERIFY(!renderedBounds.isEmpty());

    const QRect geometryBounds = sticker.transformedBoundingPolygon().boundingRect().toAlignedRect();
    QVERIFY(!geometryBounds.isEmpty());

    const QPointF renderedCenter = renderedBounds.center();
    const QPointF geometryCenter = geometryBounds.center();
    const qreal centerDx = qAbs(renderedCenter.x() - geometryCenter.x());
    const qreal centerDy = qAbs(renderedCenter.y() - geometryCenter.y());
    const qreal maxCenterDx = qMax<qreal>(3.0, geometryBounds.width() * 0.2);
    const qreal maxCenterDy = qMax<qreal>(3.0, geometryBounds.height() * 0.2);

    QVERIFY2(centerDx <= maxCenterDx,
             qPrintable(QStringLiteral("Center X mismatch: rendered=%1 geometry=%2 dx=%3 limit=%4 renderedBounds=%5 geometryBounds=%6")
                        .arg(renderedCenter.x(), 0, 'f', 2)
                        .arg(geometryCenter.x(), 0, 'f', 2)
                        .arg(centerDx, 0, 'f', 2)
                        .arg(maxCenterDx, 0, 'f', 2)
                        .arg(rectToString(renderedBounds))
                        .arg(rectToString(geometryBounds))));
    QVERIFY2(centerDy <= maxCenterDy,
             qPrintable(QStringLiteral("Center Y mismatch: rendered=%1 geometry=%2 dy=%3 limit=%4 renderedBounds=%5 geometryBounds=%6")
                        .arg(renderedCenter.y(), 0, 'f', 2)
                        .arg(geometryCenter.y(), 0, 'f', 2)
                        .arg(centerDy, 0, 'f', 2)
                        .arg(maxCenterDy, 0, 'f', 2)
                        .arg(rectToString(renderedBounds))
                        .arg(rectToString(geometryBounds))));

    const qreal widthDelta = qAbs(renderedBounds.width() - geometryBounds.width());
    const qreal heightDelta = qAbs(renderedBounds.height() - geometryBounds.height());
    const qreal maxWidthDelta = qMax<qreal>(10.0, geometryBounds.width() * 0.35);
    const qreal maxHeightDelta = qMax<qreal>(10.0, geometryBounds.height() * 0.35);

    QVERIFY2(widthDelta <= maxWidthDelta,
             qPrintable(QStringLiteral("Width mismatch: rendered=%1 geometry=%2 delta=%3 limit=%4 renderedBounds=%5 geometryBounds=%6")
                        .arg(renderedBounds.width())
                        .arg(geometryBounds.width())
                        .arg(widthDelta, 0, 'f', 2)
                        .arg(maxWidthDelta, 0, 'f', 2)
                        .arg(rectToString(renderedBounds))
                        .arg(rectToString(geometryBounds))));
    QVERIFY2(heightDelta <= maxHeightDelta,
             qPrintable(QStringLiteral("Height mismatch: rendered=%1 geometry=%2 delta=%3 limit=%4 renderedBounds=%5 geometryBounds=%6")
                        .arg(renderedBounds.height())
                        .arg(geometryBounds.height())
                        .arg(heightDelta, 0, 'f', 2)
                        .arg(maxHeightDelta, 0, 'f', 2)
                        .arg(rectToString(renderedBounds))
                        .arg(rectToString(geometryBounds))));
}

void TestEmojiStickerAnnotation::testEnlargedStickerMatchesNativeRaster()
{
    constexpr qreal kFactor = 4.0;
    const QSize pixels(400, 400);
    // A plain glyph keeps the test independent of color emoji font strikes.
    EmojiStickerAnnotation sticker(QPoint(50, 50), QStringLiteral("A"));

    QImage expected(pixels, QImage::Format_ARGB32_Premultiplied);
    expected.setDevicePixelRatio(kFactor);
    expected.fill(Qt::transparent);
    {
        QPainter painter(&expected);
        sticker.draw(painter);
    }

    QImage actual(pixels, QImage::Format_ARGB32_Premultiplied);
    actual.fill(Qt::transparent);
    {
        QPainter painter(&actual);
        painter.scale(kFactor, kFactor);
        sticker.draw(painter);
    }

    QVERIFY(!nonTransparentBounds(expected).isEmpty());
    int largestDifference = 0;
    for (int y = 0; y < pixels.height(); ++y) {
        for (int x = 0; x < pixels.width(); ++x) {
            largestDifference = qMax(largestDifference,
                qAbs(qAlpha(expected.pixel(x, y)) - qAlpha(actual.pixel(x, y))));
        }
    }
    QVERIFY2(largestDifference <= 8, qPrintable(QString::number(largestDifference)));
}

// Qt Test forces 96 DPI, while macOS fonts default to 72. The glyph must be
// measured at the DPI of the bitmap it is drawn into, or its edges are cut off.
void TestEmojiStickerAnnotation::testColorEmojiIsNotClipped()
{
    constexpr int kTolerance = 2;
    const QString emoji = QString::fromUtf8("\xF0\x9F\x98\x80");
    QFont font;
#ifdef Q_OS_MACOS
    font.setFamily("Apple Color Emoji");
#elif defined(Q_OS_WIN)
    font.setFamily("Segoe UI Emoji");
#else
    font.setFamily("Noto Color Emoji");
#endif
    font.setPointSize(EmojiStickerAnnotation::kBaseSize);

    QImage glyph(300, 300, QImage::Format_ARGB32_Premultiplied);
    glyph.fill(Qt::transparent);
    {
        QPainter painter(&glyph);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        painter.setFont(font);
        painter.drawText(QPoint(100, 200), emoji);
    }

    QImage drawn(glyph.size(), QImage::Format_ARGB32_Premultiplied);
    drawn.fill(Qt::transparent);
    {
        QPainter painter(&drawn);
        EmojiStickerAnnotation(QPoint(150, 150), emoji).draw(painter);
    }

    const QRect expected = nonTransparentBounds(glyph);
    const QRect actual = nonTransparentBounds(drawn);
    QVERIFY(!expected.isEmpty());
    QVERIFY2(qAbs(actual.width() - expected.width()) <= kTolerance
                 && qAbs(actual.height() - expected.height()) <= kTolerance,
             qPrintable(QStringLiteral("glyph=%1 sticker=%2").arg(rectToString(expected), rectToString(actual))));
}

QTEST_MAIN(TestEmojiStickerAnnotation)
#include "tst_EmojiStickerAnnotation.moc"
