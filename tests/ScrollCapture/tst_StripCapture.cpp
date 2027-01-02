#include "scrollcapture/StripCapture.h"
#ifdef Q_OS_MACOS
#include "scrollcapture/ScrollEngines.h"
#endif
#include <QtTest>
#include <algorithm>

using namespace snaptray::scrollcapture;

namespace {
constexpr int kWidth = 120;
constexpr int kHeight = 180;

QImage document()
{
    QImage image(kWidth, 800, QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const quint32 value = quint32(y * 2654435761U + x * 40503U);
            image.setPixel(x, y, qRgb(value & 255, (value >> 8) & 255, (value >> 16) & 255));
        }
    }
    return image;
}
}

class tst_StripCapture : public QObject
{
    Q_OBJECT
private slots:
#ifdef Q_OS_MACOS
    void engineReplay_data() { stripsOnRealDocuments_data(); }
    void engineReplay();
    void manualDirection();
    void periodicRows();
    void manualInitialReversal();
    void manualStickyJump();
    void narrowContent();
#endif
    void movingBody();
    void largeShift();
    void stickyEdges_data();
    void stickyEdges();
    void stripsInReadingOrder();
    void stripsOnRealDocuments_data();
    void stripsOnRealDocuments();
    void stripStationaryAndBadJoin();
};

void tst_StripCapture::stripsInReadingOrder()
{
    auto doc = document();
    doc.setDevicePixelRatio(2);
    for (bool up : {false, true}) {
        StripCapture capture;
        QImage previous;
        int position = 0;
        for (const int step : {0, 50, 48, 37, 5}) {
            position += step;
            auto frame = doc.copy(0, up ? 140 - position : position, kWidth, kHeight);
            if (up) frame = frame.flipped(Qt::Vertical);
            if (step) QCOMPARE(StripCapture::displacement(previous, frame, 50), step);
            QVERIFY(capture.append(frame, step));
            previous = frame;
        }
        QCOMPARE(capture.height(), kHeight + 140);
        QCOMPARE(capture.finish(up), doc.copy(0, 0, kWidth, kHeight + 140));
    }
}

void tst_StripCapture::stripsOnRealDocuments_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<int>("scale");
    QTest::addColumn<bool>("automatic");
    for (int scale : {1, 2}) {
        for (const auto& pattern : {QStringLiteral("document-%1x.png"),
                                    QStringLiteral("conversation-normal-%1x-expected.png")}) {
            const auto file = pattern.arg(scale);
            for (bool automatic : {true, false})
                QTest::newRow(qPrintable(file + (automatic ? "-auto" : "-manual"))) << file << scale << automatic;
        }
    }
}

void tst_StripCapture::stripsOnRealDocuments()
{
    QFETCH(QString, file);
    QFETCH(int, scale);
    QFETCH(bool, automatic);
    const QDir fixtures(QFINDTESTDATA("fixtures/scrollsnap"));
    auto page = QImage(fixtures.filePath(file)).convertToFormat(QImage::Format_ARGB32);
    QVERIFY(!page.isNull());
    const int height = 620 * scale;
    const int stride = 161 * scale;
    auto previous = page.copy(0, 0, page.width(), height);
    StripCapture capture;
    QVERIFY(capture.append(previous, 0));
    for (int y = 0; y + height < page.height();) {
        const int delta = qMin(stride, page.height() - y - height);
        y += delta;
        const auto next = page.copy(0, y, page.width(), height);
        QCOMPARE(StripCapture::displacement(previous, next, automatic ? stride : 0), delta);
        QVERIFY(capture.append(next, delta));
        previous = next;
    }
    QCOMPARE(capture.finish(false), page);
}

void tst_StripCapture::stripStationaryAndBadJoin()
{
    const auto doc = document();
    const auto first = doc.copy(0, 0, kWidth, kHeight);
    QImage blank = first.copy();
    blank.fill(Qt::white);
    QCOMPARE(StripCapture::displacement(blank, blank, 42), 0);
    QCOMPARE(StripCapture::displacement(first, blank, 42), -1);
    QCOMPARE(StripCapture::displacement(first, doc.copy(0, 26, kWidth, kHeight), 0), 26);
    StripCapture capture;
    QVERIFY(capture.append(first, 0));
    QVERIFY(!capture.append(blank, -1));
    QVERIFY(!capture.append(blank, kHeight));
    QCOMPARE(capture.finish(false), first);
}

void tst_StripCapture::movingBody()
{
    const auto page = document();
    const auto first = page.copy(0, 0, kWidth, kHeight);
    auto animated = [&](int delta) {
        QImage next = page.copy(0, delta, kWidth, kHeight);
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < 43; ++x) next.setPixel(x, y, qRgb(255,255,255));
        }
        return next;
    };
    QCOMPARE(StripCapture::displacement(first, animated(45), 45), 45);
    QCOMPARE(StripCapture::displacement(first, animated(7), 45), 7);
    QCOMPARE(StripCapture::displacement(first, animated(0), 45), 0);
}

void tst_StripCapture::largeShift()
{
    const auto page = document();
    auto first = page.copy(0, 0, kWidth, kHeight);
    const int delta = 100;
    auto next = page.copy(0, delta, kWidth, kHeight);
    QCOMPARE(StripCapture::displacement(first, next, 0), delta);
    StripCapture capture;
    QVERIFY(capture.append(first, 0));
    QVERIFY(capture.append(next, delta));
    QCOMPARE(capture.finish(false), page.copy(0, 0, kWidth, kHeight + delta));
}

void tst_StripCapture::stickyEdges_data()
{
    QTest::addColumn<int>("tail");
    QTest::newRow("tiny-tail") << 3;
    QTest::newRow("tail-at-footer") << 30;
    QTest::newRow("near-full-step") << 59;
}

void tst_StripCapture::stickyEdges()
{
    const auto page = document();
    constexpr int bar = 31;
    constexpr int step = 60;
    QFETCH(int, tail);
    const int total = kHeight + 2 * step + tail;
    for (bool up : {false, true}) {
        StripCapture capture;
#ifdef Q_OS_MACOS
        AutomaticCapture wheel;
#endif
        QImage previous;
        int offset = 0;
        for (const int d : {0, step, step, tail}) {
            offset += d;
            auto frame = page.copy(0, up ? total - kHeight - offset : offset, kWidth, kHeight);
            for (int y = 0; y < bar; ++y) {
                std::fill_n(reinterpret_cast<QRgb*>(frame.scanLine(y)), kWidth, qRgb(20, 20, 20));
                std::fill_n(reinterpret_cast<QRgb*>(frame.scanLine(kHeight - y - 1)), kWidth, qRgb(240, 240, 240));
            }
            if (up) frame = frame.flipped(Qt::Vertical);
            if (d) QCOMPARE(StripCapture::displacement(previous, frame, step), d);
            QVERIFY(capture.append(frame, d));
#ifdef Q_OS_MACOS
            if (d) QCOMPARE(AutomaticCapture::measure(previous, frame, step, true).value_or(-1), d);
            QVERIFY(wheel.push(frame, d));
#endif
            previous = frame;
        }
        const auto result = capture.finish(up);
#ifdef Q_OS_MACOS
        QCOMPARE(wheel.finish(up), result);
#endif
        QCOMPARE(result.height(), total);
        QCOMPARE(result.copy(0, bar, kWidth, total - 2 * bar), page.copy(0, bar, kWidth, total - 2 * bar));
    }
}

#ifdef Q_OS_MACOS
void tst_StripCapture::engineReplay()
{
    QFETCH(QString, file);
    QFETCH(int, scale);
    QFETCH(bool, automatic);
    const QDir fixtures(QFINDTESTDATA("fixtures/scrollsnap"));
    auto page = QImage(fixtures.filePath(file)).convertToFormat(QImage::Format_ARGB32);
    page.setDevicePixelRatio(scale);
    const int height = 620 * scale;
    const int distance = page.height() - height;
    QVERIFY(distance > 0);
    const int step = AutomaticCapture::stepPoints(height / scale);
    QCOMPARE(step, 100);
    QCOMPARE(AutomaticCapture::stepPoints(180), 60);
    for (bool up : {false, true}) {
        AutomaticCapture wheel;
        ManualCapture hand;
        int offset = 0;
        int delta = 0;
        for (;;) {
            auto frame = page.copy(0, up ? distance - offset : offset, page.width(), height);
            if (automatic) {
                if (up) frame = frame.flipped(Qt::Vertical);
                if (offset) {
                    auto d = AutomaticCapture::measure(wheel.reference(), frame, step, false);
                    if (!d) d = AutomaticCapture::measure(wheel.reference(), frame, step, true);
                    QCOMPARE(d.value_or(-1), delta);
                }
                QVERIFY(wheel.push(frame, delta));
            } else {
                const int signedDelta = up ? -delta : delta;
                if (offset) QCOMPARE(ManualCapture::measure(hand.reference(), frame).value_or(0), signedDelta);
                QCOMPARE(hand.push(frame, signedDelta), offset ? ManualCapture::Result::Moved
                                                              : ManualCapture::Result::Seed);
            }
            if (distance == offset) break;
            delta = qMin((automatic ? step : 161) * scale, distance - offset);
            offset += delta;
        }
        QCOMPARE(automatic ? wheel.finish(up) : hand.finish(), page);
    }
}

void tst_StripCapture::manualStickyJump()
{
    constexpr int bar = 26;
    constexpr int jump = 108;
    const auto page = document();
    auto frame = [&](int y) {
        auto part = page.copy(0, y, kWidth, kHeight);
        for (int row = 0; row < bar; ++row) {
            std::fill_n(reinterpret_cast<QRgb*>(part.scanLine(row)), kWidth, qRgb(10, 10, 10));
            std::fill_n(reinterpret_cast<QRgb*>(part.scanLine(kHeight - row - 1)), kWidth, qRgb(240, 240, 240));
        }
        return part;
    };
    for (bool up : {false, true}) {
        ManualCapture hand;
        QCOMPARE(hand.push(frame(up ? jump : 0), 0), ManualCapture::Result::Seed);
        const auto next = frame(up ? 0 : jump);
        const auto measured = ManualCapture::measure(hand.reference(), next);
        QCOMPARE(measured.value_or(0), up ? -jump : jump);
        QCOMPARE(hand.push(next, *measured), ManualCapture::Result::Moved);
        const QRect body(0, bar, kWidth, kHeight + jump - 2 * bar);
        QCOMPARE(hand.finish().copy(body), page.copy(body));
    }
}

void tst_StripCapture::narrowContent()
{
    // A wide sheet with only the first column populated.
    auto page = document();
    for (int y = 0; y < page.height(); ++y)
        std::fill_n(reinterpret_cast<QRgb*>(page.scanLine(y)) + 12, kWidth - 12, qRgb(255, 255, 255));
    const auto a = page.copy(0, 0, kWidth, kHeight);
    for (int delta : {60, 7, 1}) {
        const auto b = page.copy(0, delta, kWidth, kHeight);
        QCOMPARE(AutomaticCapture::measure(a, b, 60, true).value_or(-1), delta);
    }
    auto blink = a;
    blink.setPixel(2, 40, qRgb(0, 0, 0));
    QCOMPARE(AutomaticCapture::measure(a, blink, 60, true).value_or(-1), 0);
}

void tst_StripCapture::manualInitialReversal()
{
    const auto page = document();
    const auto frame = [&](int y) { return page.copy(0, y, kWidth, kHeight); };
    for (int sign : {-1, 1}) {
        ManualCapture hand;
        QCOMPARE(hand.push(frame(100), 0), ManualCapture::Result::Seed);
        QCOMPARE(hand.push(frame(100 + sign * 4), sign * 4), ManualCapture::Result::Moved);
        // Trackpad jitter before a deliberate scroll across the origin.
        QCOMPARE(hand.push(frame(100 - sign * 75), -sign * 79), ManualCapture::Result::Moved);
        QCOMPARE(hand.upward(), sign > 0);
        QCOMPARE(hand.finish(), page.copy(0, sign > 0 ? 25 : 96, kWidth, kHeight + 79));
    }
}

void tst_StripCapture::periodicRows()
{
    // A 126-point repeat looks identical after +80 or -46 points.
    auto page = document();
    for (int y = 252; y < page.height(); ++y)
        std::copy_n(page.constScanLine(y % 252), page.bytesPerLine(), page.scanLine(y));
    page.setDevicePixelRatio(2);
    const auto a = page.copy(0, 0, kWidth, 560);
    const auto b = page.copy(0, 160, kWidth, 560);
    QCOMPARE(ManualCapture::measure(a, a, 80).value_or(-1), 0);
    QCOMPARE(ManualCapture::measure(a, b, 80).value_or(0), 160);
    QCOMPARE(ManualCapture::measure(b, a, -80).value_or(0), -160);
    const auto tail = page.copy(0, 194, kWidth, 560);
    QCOMPARE(ManualCapture::measure(tail, b, -80).value_or(0), -34);
}

void tst_StripCapture::manualDirection()
{
    const QDir fixtures(QFINDTESTDATA("fixtures/scrollsnap"));
    const auto page = QImage(fixtures.filePath("document-1x.png")).convertToFormat(QImage::Format_ARGB32);
    const auto frame = [&](int y) { return page.copy(0, y, page.width(), 620); };
    const auto a = frame(100), b = frame(175);
    QCOMPARE(ManualCapture::visionShift(a, b).value_or(0), 75);
    QCOMPARE(ManualCapture::visionShift(b, a).value_or(0), -75);
    ManualCapture hand;
    QCOMPARE(hand.push(b, 0), ManualCapture::Result::Seed);
    QCOMPARE(hand.idleMs(), 10000);
    QCOMPARE(hand.push(a, -75), ManualCapture::Result::Moved);
    QVERIFY(hand.upward());
    QCOMPARE(hand.push(b, 75), ManualCapture::Result::Reverse);
    QCOMPARE(hand.reference(), a);
    QCOMPARE(hand.push(frame(0), -100), ManualCapture::Result::Moved);
    QCOMPARE(hand.idleMs(), 3000);
    QCOMPARE(hand.push(b, 175), ManualCapture::Result::Reverse);
    auto repaint = frame(0);
    repaint.setPixel(0, 0, qRgb(17, 42, 99));
    QCOMPARE(hand.push(repaint, 0), ManualCapture::Result::Stationary);
    QCOMPARE(hand.reference(), repaint);
    QCOMPARE(hand.idleMs(), 3000);
    QCOMPARE(hand.finish(), page.copy(0, 0, page.width(), 795));
}
#endif

QTEST_GUILESS_MAIN(tst_StripCapture)
#include "tst_StripCapture.moc"
