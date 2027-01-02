#include "AreaMosaic.h"

#include <QRandomGenerator>
#include <QtTest>

using SnapTray::AreaMosaic;

namespace {
QImage document(int side)
{
    QImage page(side, side, QImage::Format_ARGB32);
    QRandomGenerator random(123);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            page.setPixel(x, y, random.generate() | 0xff000000u);
    return page;
}

auto observation(int dx, int dy)
{
    return [=](const QImage&, const QImage&) { return QPoint(dx, dy); };
}
} // namespace

class tst_AreaMosaic : public QObject
{
    Q_OBJECT
private slots:
    void capture_data();
    void capture();
    void distinctReference();
    void recovery();
    void votes();
    void automatic();
    void zeroRefresh();
};

void tst_AreaMosaic::capture_data()
{
    QTest::addColumn<bool>("horizontal");
    QTest::addColumn<int>("scale");
    for (int scale : {1, 2}) {
        QTest::newRow(scale == 1 ? "down" : "down-retina") << false << scale;
        QTest::newRow(scale == 1 ? "right" : "right-retina") << true << scale;
    }
}

void tst_AreaMosaic::capture()
{
    QFETCH(bool, horizontal);
    QFETCH(int, scale);
    const auto axis = horizontal ? AreaMosaic::Right : AreaMosaic::Down;
    const auto page = document(500 * scale);
    const int size = 241 * scale;
    const int working = (horizontal ? 170 : 182) * scale;
    auto part = [&](int offset, int length) {
        auto frame = horizontal ? page.copy(offset, 0, length, size) : page.copy(0, offset, size, length);
        frame.setDevicePixelRatio(scale);
        return frame;
    };
    AreaMosaic capture, classic;
    QVERIFY(classic.choose(axis));
    QCOMPARE(capture.push(part(0, size)), AreaMosaic::Seed);
    QCOMPARE(classic.push(part(0, size)), AreaMosaic::Seed);
    int offset = 0;
    for (int delta : {26, 30, 12, 1}) {
        offset += delta;
        const auto frame = part(offset, size);
        QSize registered;
        auto estimate = [&](const QImage& a, const QImage&) {
            if (horizontal == (a.width() < a.height())) registered = a.size();
            return horizontal ? QPoint(delta, 0) : QPoint(0, delta);
        };
        QCOMPARE(capture.push(frame, estimate), AreaMosaic::Advanced);
        QCOMPARE(horizontal ? registered.width() : registered.height(), int(working * 0.85));
        QCOMPARE(capture.previewSource(), part(0, size + offset));
        QCOMPARE(capture.finish().devicePixelRatio(), qreal(scale));
        QCOMPARE(classic.push(frame), AreaMosaic::Advanced);
        QCOMPARE(classic.finish(), capture.previewSource());
        if (horizontal && capture.axis() == AreaMosaic::Detect)
            QCOMPARE(capture.finish().width(), size);
        else
            QCOMPARE(capture.finish(), capture.previewSource());
        QCOMPARE(capture.push(frame, estimate), AreaMosaic::Still);
    }
    QCOMPARE(capture.axis(), axis);
    QVERIFY(!capture.thumbnail().isNull());
}

void tst_AreaMosaic::distinctReference()
{
    AreaMosaic capture;
    QVERIFY(capture.choose(AreaMosaic::Down));
    auto page = document(360);
    const auto reference = page.copy(0, 0, 240, 240);
    auto full = reference;
    full.fill(Qt::white);
    QCOMPARE(capture.seed(full, reference), AreaMosaic::Seed);
    QCOMPARE(capture.finish(), full);
    QCOMPARE(capture.push(reference), AreaMosaic::Still);
    QCOMPARE(capture.push(page.copy(0, 30, 240, 240)), AreaMosaic::Advanced);
    QCOMPARE(capture.finish().copy(0, 0, 240, 90), full.copy(0, 0, 240, 90));
    QCOMPARE(capture.finish().copy(0, 90, 240, 180), page.copy(0, 90, 240, 180));
}

void tst_AreaMosaic::recovery()
{
    AreaMosaic capture;
    QVERIFY(capture.choose(AreaMosaic::Down));
    const auto page = document(720);
    auto part = [&](int y) { return page.copy(0, y, 260, 400); };
    QCOMPARE(capture.push(part(0)), AreaMosaic::Seed);
    QCOMPARE(capture.push(part(40), observation(0, 40)), AreaMosaic::Advanced);
    QCOMPARE(capture.push(part(240), observation(0, 200)), AreaMosaic::Lost);
    for (int i = 0; i < 14; ++i)
        QCOMPARE(capture.push(part(240), observation(0, 200)), AreaMosaic::Lost);
    QCOMPARE(capture.misses(), 15);
    QCOMPARE(capture.push(part(10), observation(0, -30)), AreaMosaic::Lost);
    QCOMPARE(capture.finish(), page.copy(0, 0, 260, 440));
    QCOMPARE(capture.push(part(90), observation(0, 50)), AreaMosaic::Advanced);
    QCOMPARE(capture.misses(), 0);
    QCOMPARE(capture.push(part(290), observation(0, 200)), AreaMosaic::Advanced);
    QVERIFY(capture.largeStep());
    QCOMPARE(capture.finish(), page.copy(0, 0, 260, 690));
}

void tst_AreaMosaic::votes()
{
    AreaMosaic capture;
    const auto page = document(340);
    capture.push(page.copy(0, 0, 240, 240));
    int i = 0;
    for (int x : {1, 0, 1, 0, 1}) {
        ++i;
        capture.push(page.copy(i, i, 240, 240), observation(x, 1 - x));
        QCOMPARE(capture.visibleAxis(), x ? AreaMosaic::Right : AreaMosaic::Down);
        if (i < 5) QCOMPARE(capture.axis(), AreaMosaic::Detect);
    }
    QCOMPARE(capture.axis(), AreaMosaic::Right);
    QVERIFY(!capture.choose(AreaMosaic::Down));
}

void tst_AreaMosaic::automatic()
{
    AreaMosaic::Automatic state;
    int calls = 0;
    auto lookup = [&]() -> std::optional<int> { ++calls; return 110; };
    for (int i = 0; i < 5; ++i) {
        QCOMPARE(state.decide(100, 0, 250, lookup).value_or(-9), 100);
        QVERIFY(!state.fixed);
    }
    QCOMPARE(state.decide(50, 100, 250, lookup).value_or(-9), 50);
    QCOMPARE(state.fixed.value_or(-9), 100);
    QCOMPARE(state.decide(201, 100, 250, lookup).value_or(-9), 201);
    QVERIFY(!state.decide(-1, 0, 250, lookup));
    QCOMPARE(state.decide(-10, 0, 250, lookup).value_or(-9), 100);
    QCOMPARE(state.decide(0, 0, 250, lookup).value_or(-9), -1);
    QCOMPARE(calls, 0);
    QCOMPARE(state.decide(130, 0, 250, lookup).value_or(-9), 130);
    QCOMPARE(state.decide(400, 0, 250, lookup).value_or(-9), 100);
    QCOMPARE(calls, 2);
    QCOMPARE(state.decide(130, 0, 250, [] { return 132; }).value_or(-9), 100);
    QCOMPARE(state.decide(130, 0, 250, [] { return std::nullopt; }).value_or(-9), 100);
    AreaMosaic::Automatic cold;
    QVERIFY(!cold.decide(101, 0, 250, lookup));
    QCOMPARE(cold.frequency.value(101), 1);
}

void tst_AreaMosaic::zeroRefresh()
{
    AreaMosaic capture;
    QVERIFY(capture.choose(AreaMosaic::Down));
    auto page = document(400);
    capture.push(page);
    page.setPixel(10, 5, qRgb(0, 0, 0));
    page.setPixel(10, 395, qRgb(0, 0, 0));
    const auto first = capture.finish();
    QCOMPARE(capture.push(page, observation(0, 0)), AreaMosaic::Still);
    QCOMPARE(capture.length(), 400);
    QCOMPARE(capture.finish().pixel(10, 5), first.pixel(10, 5));
    QCOMPARE(capture.finish().pixel(10, 395), page.pixel(10, 395));
}

QTEST_GUILESS_MAIN(tst_AreaMosaic)
#include "tst_AreaMosaic.moc"
