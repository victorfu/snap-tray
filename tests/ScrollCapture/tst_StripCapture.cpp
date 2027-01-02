#include "scrollcapture/StripCapture.h"
#include <QtTest>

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

QTEST_GUILESS_MAIN(tst_StripCapture)
#include "tst_StripCapture.moc"
