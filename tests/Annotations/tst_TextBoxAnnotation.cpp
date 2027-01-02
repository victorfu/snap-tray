#include <QtTest/QtTest>
#include <QPainter>
#include <QImage>
#include <QFont>
#include <QFontDatabase>
#include <QRawFont>
#include "annotations/TextBoxAnnotation.h"

/**
 * @brief Tests for TextBoxAnnotation class
 *
 * Covers:
 * - Construction with various parameters
 * - Text manipulation
 * - Position and box manipulation
 * - Font and color settings
 * - Rotation and scale transformations
 * - Bounding rectangle calculations
 * - Clone functionality
 * - Hit testing
 * - Drawing tests
 */
class TestTextBoxAnnotation : public QObject
{
    Q_OBJECT

private slots:
    // Construction tests
    void testConstruction_Basic();
    void testConstruction_WithFont();
    void testConstruction_WithColor();

    // Text manipulation tests
    void testSetText();
    void testText_Empty();
    void testText_Multiline();

    // Position tests
    void testSetPosition();
    void testMoveBy_QPointF();
    void testMoveBy_QPoint();
    void testCenter();

    // Box tests
    void testBox();

    // Font tests
    void testSetFont();

    // Color tests
    void testSetColor();

    // Rotation tests
    void testSetRotation();
    void testRotation_Default();
    void testRotation_Negative();

    // Scale tests
    void testSetScale();
    void testScale_Default();

    // Mirror tests
    void testSetMirror();
    void testMirror_Default();

    // Bounding rect tests
    void testBoundingRect_Basic();
    void testBoundingRect_WithRotation();
    void testBoundingRect_WithScale();

    // Geometry tests
    void testTransformedBoundingPolygon();
    void testTransformedBoundingPolygon_WithRotationScale_MatchesMappedCorners();
    void testContainsPoint_Inside();
    void testContainsPoint_Outside();
    void testMapLocalPointToTransformed_NoTransform();
    void testMapLocalPointToTransformed_WithTransform();
    void testTopLeftFromTransformedLocalPoint_RoundTrip();

    void testClone_PreservesText();
    void testClone_PreservesPosition();
    void testClone_PreservesFont();
    void testClone_PreservesColor();
    void testClone_PreservesTransform();
    void testClone_PreservesMirror();

    void testDraw_CjkTextIsAntialiased_data();
    void testDraw_CjkTextIsAntialiased();
    void testBoundingRect_WithRotationScale_ContainsDrawnPixels();
    void testDraw_MultilineText();
    void testDraw_EnlargedTextMatchesNativeRaster_data();
    void testDraw_EnlargedTextMatchesNativeRaster();
    void testDraw_ReducedTextKeepsStrokes_data();
    void testDraw_ReducedTextKeepsStrokes();
    void testDraw_HugeScaleKeepsCacheBounded();

};

namespace {
QRect alphaBounds(const QImage& image)
{
    int minX = image.width();
    int minY = image.height();
    int maxX = -1;
    int maxY = -1;

    for (int y = 0; y < image.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(row[x]) > 0) {
                minX = qMin(minX, x);
                minY = qMin(minY, y);
                maxX = qMax(maxX, x);
                maxY = qMax(maxY, y);
            }
        }
    }

    if (maxX < 0 || maxY < 0) {
        return QRect();
    }

    return QRect(QPoint(minX, minY), QPoint(maxX, maxY));
}
} // namespace

// ============================================================================
// Construction Tests
// ============================================================================

void TestTextBoxAnnotation::testConstruction_Basic()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QCOMPARE(textBox.text(), QString("Test"));
    QCOMPARE(textBox.position(), QPointF(100, 100));
    QVERIFY(!textBox.boundingRect().isEmpty());
}

void TestTextBoxAnnotation::testConstruction_WithFont()
{
    QFont font("Times", 20, QFont::Bold);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::black);

    QCOMPARE(textBox.font().family(), QString("Times"));
    QCOMPARE(textBox.font().pointSize(), 20);
}

void TestTextBoxAnnotation::testConstruction_WithColor()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::blue);

    QCOMPARE(textBox.color(), QColor(Qt::blue));
}

// ============================================================================
// Text Manipulation Tests
// ============================================================================

void TestTextBoxAnnotation::testSetText()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Original", font, Qt::red);

    textBox.setText("Modified");
    QCOMPARE(textBox.text(), QString("Modified"));
}

void TestTextBoxAnnotation::testText_Empty()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "", font, Qt::red);

    QCOMPARE(textBox.text(), QString(""));
}

void TestTextBoxAnnotation::testText_Multiline()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Line1\nLine2\nLine3", font, Qt::red);

    QCOMPARE(textBox.text(), QString("Line1\nLine2\nLine3"));
}

// ============================================================================
// Position Tests
// ============================================================================

void TestTextBoxAnnotation::testSetPosition()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setPosition(QPointF(200, 200));
    QCOMPARE(textBox.position(), QPointF(200, 200));
}

void TestTextBoxAnnotation::testMoveBy_QPointF()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.moveBy(QPointF(50, 50));
    QCOMPARE(textBox.position(), QPointF(150, 150));
}

void TestTextBoxAnnotation::testMoveBy_QPoint()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.moveBy(QPoint(50, 50));
    QCOMPARE(textBox.position(), QPointF(150, 150));
}

void TestTextBoxAnnotation::testCenter()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QPointF center = textBox.center();
    QRectF box = textBox.box();

    // Center should be at box center offset by position
    QPointF expectedCenter = textBox.position() + QPointF(box.width() / 2, box.height() / 2);
    QCOMPARE(center, expectedCenter);
}

// ============================================================================
// Box Tests
// ============================================================================

void TestTextBoxAnnotation::testBox()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test text", font, Qt::red);

    QRectF box = textBox.box();
    QVERIFY(box.width() >= TextBoxAnnotation::kMinWidth);
    QVERIFY(box.height() >= TextBoxAnnotation::kMinHeight);
}

// ============================================================================
// Font Tests
// ============================================================================

void TestTextBoxAnnotation::testSetFont()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QFont newFont("Helvetica", 20, QFont::Bold, true);
    textBox.setFont(newFont);

    QCOMPARE(textBox.font().family(), QString("Helvetica"));
    QCOMPARE(textBox.font().pointSize(), 20);
}

// ============================================================================
// Color Tests
// ============================================================================

void TestTextBoxAnnotation::testSetColor()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setColor(Qt::green);
    QCOMPARE(textBox.color(), QColor(Qt::green));
}

// ============================================================================
// Rotation Tests
// ============================================================================

void TestTextBoxAnnotation::testSetRotation()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setRotation(45.0);
    QCOMPARE(textBox.rotation(), 45.0);
}

void TestTextBoxAnnotation::testRotation_Default()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QCOMPARE(textBox.rotation(), 0.0);
}

void TestTextBoxAnnotation::testRotation_Negative()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setRotation(-45.0);
    QCOMPARE(textBox.rotation(), -45.0);
}

// ============================================================================
// Scale Tests
// ============================================================================

void TestTextBoxAnnotation::testSetScale()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setScale(2.0);
    QCOMPARE(textBox.scale(), 2.0);
}

void TestTextBoxAnnotation::testScale_Default()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QCOMPARE(textBox.scale(), 1.0);
}

// ============================================================================
// Mirror Tests
// ============================================================================

void TestTextBoxAnnotation::testSetMirror()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    textBox.setMirror(true, false);
    QCOMPARE(textBox.mirrorX(), true);
    QCOMPARE(textBox.mirrorY(), false);

    textBox.setMirror(false, true);
    QCOMPARE(textBox.mirrorX(), false);
    QCOMPARE(textBox.mirrorY(), true);
}

void TestTextBoxAnnotation::testMirror_Default()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QCOMPARE(textBox.mirrorX(), false);
    QCOMPARE(textBox.mirrorY(), false);
}

// ============================================================================
// Bounding Rect Tests
// ============================================================================

void TestTextBoxAnnotation::testBoundingRect_Basic()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QRect rect = textBox.boundingRect();
    QVERIFY(!rect.isEmpty());
    QVERIFY(rect.contains(QPoint(100, 100)));
}

void TestTextBoxAnnotation::testBoundingRect_WithRotation()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QRect rectNoRotation = textBox.boundingRect();

    textBox.setRotation(45.0);
    QRect rectWithRotation = textBox.boundingRect();

    // Rotated bounding rect should generally be larger
    QVERIFY(!rectWithRotation.isEmpty());
}

void TestTextBoxAnnotation::testBoundingRect_WithScale()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QRect rectNoScale = textBox.boundingRect();

    textBox.setScale(2.0);
    QRect rectWithScale = textBox.boundingRect();

    // Scaled bounding rect should be larger
    QVERIFY(rectWithScale.width() >= rectNoScale.width());
    QVERIFY(rectWithScale.height() >= rectNoScale.height());
}

// ============================================================================
// Geometry Tests
// ============================================================================

void TestTextBoxAnnotation::testTransformedBoundingPolygon()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QPolygonF polygon = textBox.transformedBoundingPolygon();
    QCOMPARE(polygon.size(), 4);  // Rectangle has 4 corners
}

void TestTextBoxAnnotation::testTransformedBoundingPolygon_WithRotationScale_MatchesMappedCorners()
{
    QFont font("Arial", 16);
    font.setBold(true);
    TextBoxAnnotation textBox(QPointF(300, 300), "213123", font, Qt::red);
    textBox.setRotation(12.0);
    textBox.setScale(1.4);

    const QRectF box = textBox.box();
    const QPolygonF polygon = textBox.transformedBoundingPolygon();
    QCOMPARE(polygon.size(), 4);

    const QPointF expectedTopLeft =
        textBox.mapLocalPointToTransformed(QPointF(-TextBoxAnnotation::kHitMargin, -TextBoxAnnotation::kHitMargin));
    const QPointF expectedTopRight =
        textBox.mapLocalPointToTransformed(QPointF(box.width() + TextBoxAnnotation::kHitMargin, -TextBoxAnnotation::kHitMargin));
    const QPointF expectedBottomRight =
        textBox.mapLocalPointToTransformed(QPointF(box.width() + TextBoxAnnotation::kHitMargin,
                                                   box.height() + TextBoxAnnotation::kHitMargin));
    const QPointF expectedBottomLeft =
        textBox.mapLocalPointToTransformed(QPointF(-TextBoxAnnotation::kHitMargin,
                                                   box.height() + TextBoxAnnotation::kHitMargin));

    QVERIFY(QLineF(polygon.at(0), expectedTopLeft).length() < 0.01);
    QVERIFY(QLineF(polygon.at(1), expectedTopRight).length() < 0.01);
    QVERIFY(QLineF(polygon.at(2), expectedBottomRight).length() < 0.01);
    QVERIFY(QLineF(polygon.at(3), expectedBottomLeft).length() < 0.01);
}

void TestTextBoxAnnotation::testContainsPoint_Inside()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    // Point inside the text box (with some offset for the text area)
    QVERIFY(textBox.containsPoint(QPoint(110, 110)));
}

void TestTextBoxAnnotation::testContainsPoint_Outside()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    // Point far outside the text box
    QVERIFY(!textBox.containsPoint(QPoint(500, 500)));
}

void TestTextBoxAnnotation::testMapLocalPointToTransformed_NoTransform()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    QPointF localPoint(12.0, 20.0);
    QPointF mapped = textBox.mapLocalPointToTransformed(localPoint);
    QCOMPARE(mapped, QPointF(112.0, 120.0));
}

void TestTextBoxAnnotation::testMapLocalPointToTransformed_WithTransform()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);
    textBox.setRotation(90.0);

    QPointF localPoint(12.0, 20.0);
    QPointF mapped = textBox.mapLocalPointToTransformed(localPoint);

    // A pure 90-degree rotation around center must move the point.
    QVERIFY(!qFuzzyCompare(mapped.x(), 112.0) || !qFuzzyCompare(mapped.y(), 120.0));
}

void TestTextBoxAnnotation::testTopLeftFromTransformedLocalPoint_RoundTrip()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(130, 160), "Round trip", font, Qt::red);
    textBox.setRotation(270.0);
    textBox.setScale(1.5);
    textBox.setMirror(true, false);

    QPointF localPoint(18.0, 24.0);
    QPointF transformed = textBox.mapLocalPointToTransformed(localPoint);

    QPointF recoveredTopLeft = textBox.topLeftFromTransformedLocalPoint(transformed, localPoint);
    QVERIFY(qAbs(recoveredTopLeft.x() - textBox.position().x()) < 0.01);
    QVERIFY(qAbs(recoveredTopLeft.y() - textBox.position().y()) < 0.01);
}

// ============================================================================
// Clone Tests
// ============================================================================

void TestTextBoxAnnotation::testClone_PreservesText()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Hello World", font, Qt::red);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->text(), QString("Hello World"));
}

void TestTextBoxAnnotation::testClone_PreservesPosition()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(150, 200), "Test", font, Qt::red);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->position(), QPointF(150, 200));
}

void TestTextBoxAnnotation::testClone_PreservesFont()
{
    QFont font("Courier", 18, QFont::Bold);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->font().family(), QString("Courier"));
    QCOMPARE(clonedTextBox->font().pointSize(), 18);
}

void TestTextBoxAnnotation::testClone_PreservesColor()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::magenta);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->color(), QColor(Qt::magenta));
}

void TestTextBoxAnnotation::testClone_PreservesTransform()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);
    textBox.setRotation(30.0);
    textBox.setScale(1.5);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->rotation(), 30.0);
    QCOMPARE(clonedTextBox->scale(), 1.5);
}

void TestTextBoxAnnotation::testClone_PreservesMirror()
{
    QFont font("Arial", 14);
    TextBoxAnnotation textBox(QPointF(100, 100), "Test", font, Qt::red);
    textBox.setMirror(true, true);

    auto cloned = textBox.clone();
    auto* clonedTextBox = dynamic_cast<TextBoxAnnotation*>(cloned.get());

    QVERIFY(clonedTextBox != nullptr);
    QCOMPARE(clonedTextBox->mirrorX(), true);
    QCOMPARE(clonedTextBox->mirrorY(), true);
}

// ============================================================================
// Drawing Tests
// ============================================================================

void TestTextBoxAnnotation::testDraw_CjkTextIsAntialiased_data()
{
    QTest::addColumn<qreal>("devicePixelRatio");

    QTest::newRow("dpr-1") << 1.0;
    QTest::newRow("dpr-1.5") << 1.5;
    QTest::newRow("dpr-2") << 2.0;
}

void TestTextBoxAnnotation::testDraw_CjkTextIsAntialiased()
{
    QFETCH(qreal, devicePixelRatio);

    const QString text = QStringLiteral("\u6d4b\u8bd5\u4e2d\u6587");
    QString cjkFontFamily;
    const QStringList cjkFamilies =
        QFontDatabase::families(QFontDatabase::SimplifiedChinese);

    for (const QString& family : cjkFamilies) {
        const QFont candidate(family);
        const QRawFont rawFont = QRawFont::fromFont(candidate);
        if (!rawFont.isValid()) {
            continue;
        }

        bool supportsAllCharacters = true;
        for (const QChar character : text) {
            if (!rawFont.supportsCharacter(character)) {
                supportsAllCharacters = false;
                break;
            }
        }

        if (supportsAllCharacters) {
            cjkFontFamily = family;
            break;
        }
    }

    QVERIFY2(!cjkFontFamily.isEmpty(),
             "No Simplified Chinese font is available for the CJK rendering test");

    QFont font(cjkFontFamily);
    font.setPixelSize(32);
    font.setStyleStrategy(QFont::PreferAntialias);

    const QColor textColor(Qt::red);
    TextBoxAnnotation textBox(QPointF(20, 20), text, font, textColor);

    const QSize logicalSize(360, 140);
    QImage image(QSize(qCeil(logicalSize.width() * devicePixelRatio),
                       qCeil(logicalSize.height() * devicePixelRatio)),
                 QImage::Format_ARGB32);
    image.setDevicePixelRatio(devicePixelRatio);
    image.fill(Qt::white);

    QPainter painter(&image);
    textBox.draw(painter);
    painter.end();

    int textPixelCount = 0;
    int blendedEdgePixelCount = 0;
    const QRgb background = qRgb(255, 255, 255);
    const QRgb solidText = textColor.rgb();

    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (pixel == background) {
                continue;
            }

            ++textPixelCount;
            if (pixel != solidText) {
                ++blendedEdgePixelCount;
            }
        }
    }

    QVERIFY2(textPixelCount > 0, "CJK text was not rendered");
    QVERIFY2(blendedEdgePixelCount > 0,
             "Text edges were rendered without antialiasing");
}

void TestTextBoxAnnotation::testBoundingRect_WithRotationScale_ContainsDrawnPixels()
{
    QFont font("Arial", 16);
    font.setBold(true);
    TextBoxAnnotation textBox(QPointF(300, 300), "213123", font, Qt::red);
    textBox.setRotation(12.0);
    textBox.setScale(1.4);

    QImage image(800, 600, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter painter(&image);
    textBox.draw(painter);
    painter.end();

    const QRect drawnBounds = alphaBounds(image);
    QVERIFY(!drawnBounds.isNull());

    // A small tolerance keeps this stable under minor rasterization differences.
    const QRect tolerantBounds = textBox.boundingRect().adjusted(-1, -1, 1, 1);
    QVERIFY(tolerantBounds.contains(drawnBounds));
}

void TestTextBoxAnnotation::testDraw_MultilineText()
{
    QFont font("Arial", 12);
    TextBoxAnnotation textBox(QPointF(50, 50), "Line 1\nLine 2\nLine 3", font, Qt::black);

    QImage image(300, 200, QImage::Format_ARGB32);
    image.fill(Qt::white);
    QPainter painter(&image);

    textBox.draw(painter);
    painter.end();

    // Verify something was drawn
    bool hasColor = false;
    for (int y = 0; y < image.height() && !hasColor; ++y) {
        for (int x = 0; x < image.width() && !hasColor; ++x) {
            if (image.pixel(x, y) != qRgb(255, 255, 255)) {
                hasColor = true;
            }
        }
    }
    QVERIFY(hasColor);
}

void TestTextBoxAnnotation::testDraw_EnlargedTextMatchesNativeRaster_data()
{
    QTest::addColumn<bool>("scaleItem");
    QTest::newRow("painter-scale") << false;
    QTest::newRow("item-scale") << true;
}

void TestTextBoxAnnotation::testDraw_EnlargedTextMatchesNativeRaster()
{
    QFETCH(bool, scaleItem);
    constexpr qreal kFactor = 4.0;
    const QSize pixels(900, 400);
    TextBoxAnnotation text(QPointF(10, 10), QStringLiteral("Sharp"), QFont(QStringLiteral("Arial"), 16), Qt::black);
    const QPointF center = text.center();

    // Reference: the same device pixels, rasterized at the final density.
    QImage expected(pixels, QImage::Format_ARGB32_Premultiplied);
    expected.setDevicePixelRatio(kFactor);
    expected.fill(Qt::transparent);
    {
        QPainter painter(&expected);
        if (scaleItem) painter.translate(center / kFactor - center + QPointF(50, 20));
        text.draw(painter);
    }

    QImage actual(pixels, QImage::Format_ARGB32_Premultiplied);
    actual.fill(Qt::transparent);
    {
        QPainter painter(&actual);
        if (scaleItem) {
            painter.translate(QPointF(50, 20) * kFactor);
            text.setScale(kFactor);
        } else {
            painter.scale(kFactor, kFactor);
        }
        text.draw(painter);
    }

    int inked = 0;
    int largestDifference = 0;
    for (int y = 0; y < pixels.height(); ++y) {
        for (int x = 0; x < pixels.width(); ++x) {
            const int want = qAlpha(expected.pixel(x, y));
            inked += want > 0;
            largestDifference = qMax(largestDifference, qAbs(want - qAlpha(actual.pixel(x, y))));
        }
    }
    QVERIFY(inked > 100);
    QVERIFY2(largestDifference <= 8, qPrintable(QString::number(largestDifference)));
}

void TestTextBoxAnnotation::testDraw_ReducedTextKeepsStrokes_data()
{
    QTest::addColumn<int>("divisor");
    QTest::addColumn<qreal>("sourceOffset");
    QTest::newRow("half") << 2 << 0.0;
    QTest::newRow("third") << 3 << 0.0;
    // At 1/3, pixel centers can align even without filtering.
    QTest::newRow("third-between-pixels") << 3 << 0.5;
}

// A pin annotated while zoomed in is exported smaller, with no smoothing hint.
void TestTextBoxAnnotation::testDraw_ReducedTextKeepsStrokes()
{
    QFETCH(int, divisor);
    QFETCH(qreal, sourceOffset);
    const QSize pixels(160, 60);
    TextBoxAnnotation text(QPointF(0, 0), QStringLiteral("Hill"), QFont(QStringLiteral("Arial"), 60), Qt::black);

    // Render the glyphs once at the platform's native font resolution.
    QPixmap full(text.box().size().toSize());
    full.fill(Qt::transparent);
    {
        QPainter painter(&full);
        text.draw(painter);
    }
    // QImage::scaled averages a wider area than QPainter at 1/3 scale.
    // Use the painter's smooth transform on the full-size image as the reference.
    QTransform reduction;
    reduction.scale(1.0 / divisor, 1.0 / divisor);
    reduction.translate(sourceOffset, sourceOffset);
    QImage expected(pixels, QImage::Format_ARGB32_Premultiplied);
    expected.fill(Qt::transparent);
    {
        QPainter painter(&expected);
        painter.setTransform(reduction);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(QPointF(), full);
    }

    QImage actual(pixels, QImage::Format_ARGB32_Premultiplied);
    actual.fill(Qt::transparent);
    {
        QPainter painter(&actual);
        painter.setTransform(reduction);
        text.draw(painter);
    }

    qint64 ink = 0;
    int largestDifference = 0;
    for (int y = 0; y < pixels.height(); ++y) {
        for (int x = 0; x < pixels.width(); ++x) {
            const int want = qAlpha(expected.pixel(x, y));
            ink += want;
            largestDifference = qMax(largestDifference, qAbs(want - qAlpha(actual.pixel(x, y))));
        }
    }
    QVERIFY(ink > 0);
    // Allow rounding in the transform; a dropped row differs by far more.
    QVERIFY2(largestDifference <= 8, qPrintable(QString::number(largestDifference)));
}

void TestTextBoxAnnotation::testDraw_HugeScaleKeepsCacheBounded()
{
    TextBoxAnnotation text(QPointF(0, 0), QStringLiteral("Bounded"), QFont(QStringLiteral("Arial"), 24), Qt::black);
    QImage canvas(64, 64, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    painter.scale(500, 500);
    text.draw(painter);
    // 4M pixels at 4 bytes, plus the object and its strings.
    QVERIFY(text.estimatedRetainedBytes() <= std::size_t(17) * 1024 * 1024);
    // The limit was reached, so a bitmap exists and was not left at 1x.
    QVERIFY(text.estimatedRetainedBytes() >= std::size_t(15) * 1024 * 1024);
}

QTEST_MAIN(TestTextBoxAnnotation)
#include "tst_TextBoxAnnotation.moc"
