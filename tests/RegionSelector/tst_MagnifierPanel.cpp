#include <QtTest>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include "region/MagnifierPanel.h"

class tst_MagnifierPanel : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // Configuration tests
    void testDefaultValues();
    void testColorFormatToggle();
    void testShowHexColor();

    // Color string formatting tests
    void testColorStringRGB();
    void testColorStringHex();

    // Cache tests
    // Draw tests
    void testDrawUpdatesCurrentColor();

    // Constants tests
    void testLayoutConstants();

    // Pixel sampling tests (critical for high DPI displays)
    void testPixelSamplingAllQuadrants();
    void testPixelSamplingWithHighDPI();
    void testPixelSamplingWithRGB32Format();
    void testCoordinateStringUsesPhysicalPixels();
    void testMovingSampleAcrossEdges();
    void profileMovingSample();

private:
    MagnifierPanel* m_panel;
    QPixmap* m_testPixmap;
};

void tst_MagnifierPanel::initTestCase()
{
}

void tst_MagnifierPanel::profileMovingSample()
{
#ifdef QT_DEBUG
    QSKIP("Use a Release build for timing");
#endif
    if (!qEnvironmentVariableIntValue("SNAPTRAY_PROFILE_MAGNIFIER"))
        QSKIP("Opt-in synthetic pointer path");

    constexpr int moves = 5000;
    for (const QSize size : {QSize(1920, 1080), QSize(3840, 2160)}) {
        QPixmap background(size);
        background.fill(Qt::cyan);
        QPainter painter(&background);
        painter.fillRect(0, 0, size.width() / 2, size.height(), Qt::red);
        painter.end();
        for (const int percent : {100, 125, 150}) {
            const qreal scale = percent / 100.0;
            m_panel->invalidateCache();
            m_panel->setDevicePixelRatio(scale);
            QList<qint64> times;
            times.reserve(moves);
            QElapsedTimer timer;
            for (int i = 0; i <= moves; ++i) {
                const QPoint pos((i * 37) % int(size.width() / scale),
                                 (i * 17) % int(size.height() / scale));
                timer.start();
                m_panel->preWarmCache(pos, background);
                const auto ns = timer.nsecsElapsed();
                if (i) times.append(ns);
                else qInfo() << size << percent << "first_ns" << ns;
                QCOMPARE(m_panel->currentColor(),
                         QColor(qRound(pos.x() * scale) < size.width() / 2 ? Qt::red : Qt::cyan));
            }
            std::sort(times.begin(), times.end());
            qInfo() << size << percent << "warm_ns n p50 p95 max" << moves
                    << times[moves / 2 - 1] << times[moves * 95 / 100 - 1] << times.last();
        }
    }
}

void tst_MagnifierPanel::cleanupTestCase()
{
}

void tst_MagnifierPanel::init()
{
    m_panel = new MagnifierPanel();

    // Create a simple test image with known colors
    QImage image(200, 200, QImage::Format_ARGB32);
    image.fill(Qt::white);

    // Add some colored regions for testing
    QPainter painter(&image);
    painter.fillRect(0, 0, 100, 100, Qt::red);      // Top-left: red
    painter.fillRect(100, 0, 100, 100, Qt::green);  // Top-right: green
    painter.fillRect(0, 100, 100, 100, Qt::blue);   // Bottom-left: blue
    painter.fillRect(100, 100, 100, 100, Qt::yellow); // Bottom-right: yellow
    
    m_testPixmap = new QPixmap(QPixmap::fromImage(image));
}

void tst_MagnifierPanel::cleanup()
{
    delete m_panel;
    m_panel = nullptr;
    delete m_testPixmap;
    m_testPixmap = nullptr;
}

void tst_MagnifierPanel::testDefaultValues()
{
    QCOMPARE(m_panel->showHexColor(), false);
    QCOMPARE(m_panel->currentColor(), QColor());  // Default uninitialized
}

void tst_MagnifierPanel::testColorFormatToggle()
{
    QCOMPARE(m_panel->showHexColor(), false);

    m_panel->toggleColorFormat();
    QCOMPARE(m_panel->showHexColor(), true);

    m_panel->toggleColorFormat();
    QCOMPARE(m_panel->showHexColor(), false);
}

void tst_MagnifierPanel::testShowHexColor()
{
    m_panel->setShowHexColor(true);
    QCOMPARE(m_panel->showHexColor(), true);

    m_panel->setShowHexColor(false);
    QCOMPARE(m_panel->showHexColor(), false);
}

void tst_MagnifierPanel::testColorStringRGB()
{
    // Draw to set the current color
    QPixmap pixmap(400, 400);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);

    m_panel->setShowHexColor(false);
    m_panel->draw(painter, QPoint(50, 50), QSize(400, 400), *m_testPixmap);

    // Should be in RGB format
    QString colorStr = m_panel->colorString();
    QVERIFY(colorStr.startsWith("RGB:"));
}

void tst_MagnifierPanel::testColorStringHex()
{
    QPixmap pixmap(400, 400);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);

    m_panel->setShowHexColor(true);
    m_panel->draw(painter, QPoint(50, 50), QSize(400, 400), *m_testPixmap);

    // Should be in HEX format
    QString colorStr = m_panel->colorString();
    QVERIFY(colorStr.startsWith("#"));
    QCOMPARE(colorStr.length(), 7);  // #RRGGBB
}

void tst_MagnifierPanel::testDrawUpdatesCurrentColor()
{
    QPixmap pixmap(400, 400);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);

    // Draw at red region (top-left)
    m_panel->draw(painter, QPoint(50, 50), QSize(400, 400), *m_testPixmap);
    QColor redColor = m_panel->currentColor();
    QCOMPARE(redColor, QColor(Qt::red));

    // Draw at green region (top-right)
    m_panel->draw(painter, QPoint(150, 50), QSize(400, 400), *m_testPixmap);
    QColor greenColor = m_panel->currentColor();
    QCOMPARE(greenColor, QColor(Qt::green));

    // Draw at blue region (bottom-left)
    m_panel->draw(painter, QPoint(50, 150), QSize(400, 400), *m_testPixmap);
    QColor blueColor = m_panel->currentColor();
    QCOMPARE(blueColor, QColor(Qt::blue));
}

void tst_MagnifierPanel::testLayoutConstants()
{
    // Verify constants are reasonable
    QVERIFY(MagnifierPanel::kWidth > 0);
    QVERIFY(MagnifierPanel::kHeight > 0);
    QVERIFY(MagnifierPanel::kGridCountX > 0);
    QVERIFY(MagnifierPanel::kGridCountY > 0);
    QVERIFY(MagnifierPanel::kMinUpdateMs > 0);

    // Verify grid fits in panel
    QVERIFY(MagnifierPanel::kWidth >= MagnifierPanel::kGridCountX);
    QVERIFY(MagnifierPanel::kHeight >= MagnifierPanel::kGridCountY);
}

void tst_MagnifierPanel::testPixelSamplingAllQuadrants()
{
    // Create a larger test image with distinct colors in each quadrant
    // This test verifies that pixel sampling works correctly in ALL quadrants,
    // not just the top-left (which was a bug with incorrect coordinate handling)
    QImage image(400, 400, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.fillRect(0, 0, 200, 200, QColor(255, 0, 0));      // Top-left: pure red
    painter.fillRect(200, 0, 200, 200, QColor(0, 255, 0));    // Top-right: pure green
    painter.fillRect(0, 200, 200, 200, QColor(0, 0, 255));    // Bottom-left: pure blue
    painter.fillRect(200, 200, 200, 200, QColor(255, 255, 0)); // Bottom-right: yellow
    painter.end();

    QPixmap testPixmap = QPixmap::fromImage(image);

    QPixmap outputPixmap(600, 600);
    outputPixmap.fill(Qt::transparent);
    QPainter outputPainter(&outputPixmap);

    m_panel->setDevicePixelRatio(1.0);

    // Test top-left quadrant (red)
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(100, 100), QSize(600, 600), testPixmap);
    QColor topLeftColor = m_panel->currentColor();
    QCOMPARE(topLeftColor.red(), 255);
    QCOMPARE(topLeftColor.green(), 0);
    QCOMPARE(topLeftColor.blue(), 0);

    // Test top-right quadrant (green)
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(300, 100), QSize(600, 600), testPixmap);
    QColor topRightColor = m_panel->currentColor();
    QCOMPARE(topRightColor.red(), 0);
    QCOMPARE(topRightColor.green(), 255);
    QCOMPARE(topRightColor.blue(), 0);

    // Test bottom-left quadrant (blue)
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(100, 300), QSize(600, 600), testPixmap);
    QColor bottomLeftColor = m_panel->currentColor();
    QCOMPARE(bottomLeftColor.red(), 0);
    QCOMPARE(bottomLeftColor.green(), 0);
    QCOMPARE(bottomLeftColor.blue(), 255);

    // Test bottom-right quadrant (yellow)
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(300, 300), QSize(600, 600), testPixmap);
    QColor bottomRightColor = m_panel->currentColor();
    QCOMPARE(bottomRightColor.red(), 255);
    QCOMPARE(bottomRightColor.green(), 255);
    QCOMPARE(bottomRightColor.blue(), 0);
}

void tst_MagnifierPanel::testPixelSamplingWithHighDPI()
{
    // Create a high DPI test image (simulating 2x Retina display)
    // Physical pixels: 800x800, Logical pixels: 400x400
    QImage image(800, 800, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.fillRect(0, 0, 400, 400, QColor(255, 0, 0));      // Top-left: red
    painter.fillRect(400, 0, 400, 400, QColor(0, 255, 0));    // Top-right: green
    painter.fillRect(0, 400, 400, 400, QColor(0, 0, 255));    // Bottom-left: blue
    painter.fillRect(400, 400, 400, 400, QColor(255, 255, 0)); // Bottom-right: yellow
    painter.end();

    QPixmap testPixmap = QPixmap::fromImage(image);
    testPixmap.setDevicePixelRatio(2.0);  // Set as 2x DPI

    QPixmap outputPixmap(600, 600);
    outputPixmap.fill(Qt::transparent);
    QPainter outputPainter(&outputPixmap);

    m_panel->setDevicePixelRatio(2.0);

    // Test top-left quadrant (red) - using logical coordinates
    // Logical (100, 100) -> Physical (200, 200) which is in top-left red area
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(100, 100), QSize(600, 600), testPixmap);
    QColor topLeftColor = m_panel->currentColor();
    QCOMPARE(topLeftColor.red(), 255);
    QCOMPARE(topLeftColor.green(), 0);
    QCOMPARE(topLeftColor.blue(), 0);

    // Test top-right quadrant (green)
    // Logical (300, 100) -> Physical (600, 200) which is in top-right green area
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(300, 100), QSize(600, 600), testPixmap);
    QColor topRightColor = m_panel->currentColor();
    QCOMPARE(topRightColor.red(), 0);
    QCOMPARE(topRightColor.green(), 255);
    QCOMPARE(topRightColor.blue(), 0);

    // Test bottom-left quadrant (blue)
    // Logical (100, 300) -> Physical (200, 600) which is in bottom-left blue area
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(100, 300), QSize(600, 600), testPixmap);
    QColor bottomLeftColor = m_panel->currentColor();
    QCOMPARE(bottomLeftColor.red(), 0);
    QCOMPARE(bottomLeftColor.green(), 0);
    QCOMPARE(bottomLeftColor.blue(), 255);

    // Test bottom-right quadrant (yellow)
    // Logical (300, 300) -> Physical (600, 600) which is in bottom-right yellow area
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(300, 300), QSize(600, 600), testPixmap);
    QColor bottomRightColor = m_panel->currentColor();
    QCOMPARE(bottomRightColor.red(), 255);
    QCOMPARE(bottomRightColor.green(), 255);
    QCOMPARE(bottomRightColor.blue(), 0);
}

void tst_MagnifierPanel::testPixelSamplingWithRGB32Format()
{
    // Test with RGB32 format specifically (the format returned by QScreen::grabWindow on macOS)
    // This ensures the direct memcpy approach works correctly with this format
    QImage image(400, 400, QImage::Format_RGB32);

    // Fill with a gradient pattern to test accurate sampling
    for (int y = 0; y < 400; ++y) {
        for (int x = 0; x < 400; ++x) {
            image.setPixelColor(x, y, QColor(x % 256, y % 256, (x + y) % 256));
        }
    }

    QPixmap testPixmap = QPixmap::fromImage(image);

    QPixmap outputPixmap(600, 600);
    outputPixmap.fill(Qt::transparent);
    QPainter outputPainter(&outputPixmap);

    m_panel->setDevicePixelRatio(1.0);

    // Test sampling at specific coordinate
    int testX = 150;
    int testY = 200;
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(testX, testY), QSize(600, 600), testPixmap);

    QColor sampledColor = m_panel->currentColor();
    QColor expectedColor(testX % 256, testY % 256, (testX + testY) % 256);

    QCOMPARE(sampledColor.red(), expectedColor.red());
    QCOMPARE(sampledColor.green(), expectedColor.green());
    QCOMPARE(sampledColor.blue(), expectedColor.blue());

    // Test another coordinate
    testX = 50;
    testY = 100;
    m_panel->invalidateCache();
    m_panel->draw(outputPainter, QPoint(testX, testY), QSize(600, 600), testPixmap);

    sampledColor = m_panel->currentColor();
    expectedColor = QColor(testX % 256, testY % 256, (testX + testY) % 256);

    QCOMPARE(sampledColor.red(), expectedColor.red());
    QCOMPARE(sampledColor.green(), expectedColor.green());
    QCOMPARE(sampledColor.blue(), expectedColor.blue());
}

void tst_MagnifierPanel::testCoordinateStringUsesPhysicalPixels()
{
    QImage image(800, 800, QImage::Format_RGB32);
    image.fill(Qt::black);

    QPixmap testPixmap = QPixmap::fromImage(image);
    testPixmap.setDevicePixelRatio(2.0);

    QPixmap outputPixmap(600, 600);
    outputPixmap.fill(Qt::transparent);
    QPainter outputPainter(&outputPixmap);

    m_panel->setDevicePixelRatio(2.0);
    m_panel->draw(outputPainter, QPoint(100, 150), QSize(600, 600), testPixmap);

    QCOMPARE(m_panel->coordinateString(), QStringLiteral("(200 , 300)"));
}

void tst_MagnifierPanel::testMovingSampleAcrossEdges()
{
    QPixmap output(600, 600);
    output.fill(Qt::transparent);
    QPainter painter(&output);
    const auto sample = [&](QPoint pixel) {
        m_panel->drawAt(painter, QPoint(20, 20), pixel, output.size(), *m_testPixmap);
        return m_panel->currentColor();
    };

    for (qreal ratio : {1.0, 1.25, 1.5, 2.0}) {
        m_panel->setDevicePixelRatio(ratio);
        QCOMPARE(sample(QPoint(150, 150)), QColor(Qt::yellow));
        // Anchor (20,20) plus the panel offset and an interior point clear
        // of the grid. Verify the actual zoomed pixels after buffer reuse.
        const QPoint corner(45, 45);
        QCOMPARE(output.toImage().pixelColor(corner), QColor(Qt::yellow));
        QCOMPARE(sample(QPoint(199, 199)), QColor(Qt::yellow));
        QCOMPARE(sample(QPoint(200, 199)), QColor(Qt::black));
        QCOMPARE(sample(QPoint(0, 0)), QColor(Qt::red));
        QCOMPARE(output.toImage().pixelColor(corner), QColor(Qt::black));
        QCOMPARE(sample(QPoint(-1, 0)), QColor(Qt::black));
        QCOMPARE(sample(QPoint(100, 99)), QColor(Qt::green));
    }
}

QTEST_MAIN(tst_MagnifierPanel)
#include "tst_MagnifierPanel.moc"
