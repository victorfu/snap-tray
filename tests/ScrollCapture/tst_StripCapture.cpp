#include "scrollcapture/StripCapture.h"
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
    void movingBody();
    void largeShift();
    void stickyEdges();
    void stripsInReadingOrder();
    void stripsOnRealDocuments_data();
    void stripsOnRealDocuments();
    void stripStationaryAndBadJoin();
};

void tst_StripCapture::stripsInReadingOrder()
{
    const auto doc = document();
    for (bool up : {false, true}) {
        StripCapture capture;
        QImage previous;
        int position = 0;
        for (const int step : {0, 50, 48, 37, 5}) {
            position += step;
            auto frame = doc.copy(0, up ? 140 - position : position, kWidth, kHeight);
            frame.setDevicePixelRatio(2);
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

void tst_StripCapture::stickyEdges()
{
    const auto page = document();
    constexpr int bar = 31;
    constexpr int step = 60;
    constexpr int tail = 3;
    const int total = kHeight + 2 * step + tail;
    for (bool up : {false, true}) {
        StripCapture capture;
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
            previous = frame;
        }
        const auto result = capture.finish(up);
        QCOMPARE(result.height(), total);
        QCOMPARE(result.copy(0, bar, kWidth, total - 2 * bar), page.copy(0, bar, kWidth, total - 2 * bar));
    }
}

QTEST_GUILESS_MAIN(tst_StripCapture)
#include "tst_StripCapture.moc"
