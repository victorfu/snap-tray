#include "scrollcapture/AnimatedSpots.h"
#include <QtTest>

using namespace snaptray::scrollcapture;

namespace {
constexpr qreal kScale = 2;

QImage page(int width, int height)
{
    QImage image(width, height, QImage::Format_ARGB32);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            image.setPixel(x, y, qRgb(y % 256, y / 256, x % 256));
    return image;
}

QImage dotted(QImage image, const QRect& rect, QRgb colour = qRgb(200, 30, 30))
{
    for (int y = rect.top(); y <= rect.bottom(); ++y)
        for (int x = rect.left(); x <= rect.right(); ++x)
            image.setPixel(x, y, colour);
    return image;
}
} // namespace

class tst_AnimatedSpots : public QObject
{
    Q_OBJECT

private slots:
    void identicalFramesHaveNoSpots();
    void oneDotIsOneSpot();
    void sizeLimit_data();
    void sizeLimit();
    void nearbyDifferencesMerge();
    void tooManySpots();
    void knownSpotsAreIgnoredAndCounted();
    void spreadDifferenceIsNotASpot();
    void sizeMismatch();
};

void tst_AnimatedSpots::identicalFramesHaveNoSpots()
{
    const auto frame = page(400, 300);
    const auto spots = spotDifference(frame, frame, {}, {}, kScale);
    QVERIFY(spots);
    QVERIFY(spots->isEmpty());
}

void tst_AnimatedSpots::oneDotIsOneSpot()
{
    const auto frame = page(400, 300);
    const auto spots = spotDifference(frame, dotted(frame, QRect(100, 60, 20, 20)), {}, {}, kScale);
    QVERIFY(spots);
    QCOMPARE(*spots, QVector<QRect>{QRect(98, 58, 24, 24)});
}

void tst_AnimatedSpots::sizeLimit_data()
{
    QTest::addColumn<int>("side");
    QTest::addColumn<bool>("accepted");
    // 48 pt at scale 2 is 96 px, including 2 px of padding on each side.
    QTest::newRow("at the limit") << 92 << true;
    QTest::newRow("one over") << 93 << false;
}

void tst_AnimatedSpots::sizeLimit()
{
    QFETCH(int, side);
    QFETCH(bool, accepted);
    const auto frame = page(400, 300);
    for (const QSize& size : {QSize(side, 10), QSize(10, side)}) {
        const auto spots = spotDifference(frame, dotted(frame, QRect(QPoint(50, 50), size)), {}, {}, kScale);
        QCOMPARE(spots.has_value(), accepted);
    }
}

void tst_AnimatedSpots::nearbyDifferencesMerge()
{
    const auto frame = page(400, 300);
    // The merge gap is 8 pt, 16 px here.
    const auto near = spotDifference(frame, dotted(dotted(frame, QRect(100, 60, 10, 10)), QRect(120, 60, 10, 10)),
                                     {}, {}, kScale);
    QVERIFY(near);
    QCOMPARE(*near, QVector<QRect>{QRect(98, 58, 34, 14)});
    const auto apart = spotDifference(frame, dotted(dotted(frame, QRect(100, 60, 10, 10)), QRect(150, 60, 10, 10)),
                                      {}, {}, kScale);
    QVERIFY(apart);
    QCOMPARE(apart->size(), 2);
}

void tst_AnimatedSpots::tooManySpots()
{
    const auto frame = page(400, 300);
    auto changed = frame;
    for (int i = 0; i < 4; ++i) changed = dotted(changed, QRect(20 + i * 80, 100, 10, 10));
    const auto four = spotDifference(frame, changed, {}, {}, kScale);
    QVERIFY(four);
    QCOMPARE(four->size(), 4);
    QVERIFY(!spotDifference(frame, dotted(changed, QRect(20, 200, 10, 10)), {}, {}, kScale));
}

void tst_AnimatedSpots::knownSpotsAreIgnoredAndCounted()
{
    const auto frame = page(400, 300);
    const QRect known(98, 58, 24, 24);
    const auto inside = spotDifference(frame, dotted(frame, QRect(100, 60, 20, 20)), {known}, {}, kScale);
    QVERIFY(inside);
    QVERIFY(inside->isEmpty());
    const QVector<QRect> full{known, QRect(0, 0, 4, 4), QRect(300, 0, 4, 4), QRect(0, 200, 4, 4)};
    QVERIFY(!spotDifference(frame, dotted(frame, QRect(200, 200, 10, 10)), full, {}, kScale));
}

void tst_AnimatedSpots::spreadDifferenceIsNotASpot()
{
    const auto frame = page(400, 300);
    auto changed = frame;
    for (int y = 40; y < 240; ++y) changed.setPixel(200, y, qRgb(1, 2, 3));
    QVERIFY(!spotDifference(frame, changed, {}, {}, kScale));
}

void tst_AnimatedSpots::sizeMismatch()
{
    QVERIFY(!spotDifference(page(400, 300), page(400, 301), {}, {}, kScale));
}

QTEST_GUILESS_MAIN(tst_AnimatedSpots)
#include "tst_AnimatedSpots.moc"
