#include "AreaMosaic.h"

#include <QRandomGenerator>
#include <QtTest>
#include <cstring>

class tst_AreaMosaic : public QObject
{
    Q_OBJECT
private slots:
    void areaMosaic_data();
    void areaMosaic();
    void stickyAndRepaint();
};

void tst_AreaMosaic::areaMosaic_data()
{
    QTest::addColumn<bool>("horizontal");
    QTest::newRow("down") << false;
    QTest::newRow("right") << true;
}

void tst_AreaMosaic::areaMosaic()
{
    QFETCH(bool, horizontal);
    using SnapTray::AreaMosaic;
    QImage page(512, 512, QImage::Format_ARGB32);
    QRandomGenerator random(123);
    for (int y = 0; y < page.height(); ++y)
        for (int x = 0; x < page.width(); ++x)
            page.setPixel(x, y, random.generate() | 0xff000000u);
    auto part = [&](int offset, int size = 240) {
        return horizontal ? page.copy(offset, 0, size, 240) : page.copy(0, offset, 240, size);
    };
    AreaMosaic capture;
    QCOMPARE(capture.push(part(0)), AreaMosaic::Seed);
    QCOMPARE(capture.push(part(0)), AreaMosaic::Still);
    QCOMPARE(capture.push(part(30)), AreaMosaic::Advanced);
    QCOMPARE(capture.axis(), AreaMosaic::Detect);
    QCOMPARE(capture.finish(), part(0, 270));
    QCOMPARE(capture.push(part(260)), AreaMosaic::Lost);
    QCOMPARE(capture.push(part(12)), AreaMosaic::Lost);
    QCOMPARE(capture.finish(), part(0, 270));
    QCOMPARE(capture.push(part(44), QPoint(45, 90)), AreaMosaic::Advanced);
    QCOMPARE(capture.push(part(60)), AreaMosaic::Advanced);
    QCOMPARE(capture.axis(), horizontal ? AreaMosaic::Right : AreaMosaic::Down);
    QVERIFY(!capture.choose(horizontal ? AreaMosaic::Down : AreaMosaic::Right));
    QCOMPARE(capture.push(part(61)), AreaMosaic::Advanced);
    QCOMPARE(capture.finish(), part(0, 301));
    QVERIFY(!capture.thumbnail().isNull());
    QVERIFY(!capture.largeStep());
    QCOMPARE(capture.push(part(186)), AreaMosaic::Advanced);
    QVERIFY(capture.largeStep());
    QCOMPARE(capture.finish(), part(0, 426));

    AreaMosaic periodic;
    auto repeated = part(0);
    for (int y = 32; y < repeated.height(); ++y)
        std::memcpy(repeated.scanLine(y), repeated.constScanLine(y % 32), repeated.width() * 4);
    QVERIFY(periodic.choose(AreaMosaic::Down));
    QCOMPARE(periodic.push(repeated), AreaMosaic::Seed);
    const auto next = repeated.copy(0, 4, 240, 236);
    auto shifted = repeated;
    for (int y = 0; y < next.height(); ++y)
        std::memcpy(shifted.scanLine(y), next.constScanLine(y), next.width() * 4);
    QCOMPARE(periodic.push(shifted, QPoint(0, 36)), AreaMosaic::Lost);
    QCOMPARE(periodic.finish(), repeated);
}

void tst_AreaMosaic::stickyAndRepaint()
{
    using SnapTray::AreaMosaic;
    QImage page(320, 600, QImage::Format_ARGB32);
    QRandomGenerator random(72);
    for (int y = 0; y < page.height(); ++y)
        for (int x = 0; x < page.width(); ++x)
            page.setPixel(x, y, random.generate() | 0xff000000u);
    AreaMosaic mosaic;
    QVERIFY(mosaic.choose(AreaMosaic::Down));
    for (const int y : {0, 44, 87, 103}) {
        auto frame = page.copy(0, y, 320, 360);
        for (int row = 0; row < frame.height(); ++row) {
            auto* pixels = reinterpret_cast<QRgb*>(frame.scanLine(row));
            const int count = row < 32 || row >= 328 ? frame.width() : 50;
            std::fill_n(pixels, count, qRgb(y, 0, 0));
        }
        QCOMPARE(mosaic.push(frame), y ? AreaMosaic::Advanced : AreaMosaic::Seed);
    }
    QCOMPARE(mosaic.length(), 463);
    QCOMPARE(mosaic.finish().copy(50, 32, 270, 399), page.copy(50, 32, 270, 399));
}

QTEST_GUILESS_MAIN(tst_AreaMosaic)
#include "tst_AreaMosaic.moc"
