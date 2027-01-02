#include "sync/SyncImageCodec.h"
#include "sync/SyncProtocol.h"

#include <QBuffer>
#include <QImageWriter>
#include <QRandomGenerator>
#include <QtTest>

using namespace SnapTray::Sync;

namespace {
QImage patterned(const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32);
    for (int y = 0; y < size.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            line[x] = qRgba((x * 7 + y) & 0xff, (x ^ y) & 0xff, (y * 3) & 0xff, 255);
        }
    }
    return image;
}

QByteArray encode(const QImage& image, const char* format, int quality = -1)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    return writer.write(image) ? bytes : QByteArray();
}
} // namespace

// The decoders take bytes from other machines: pictures after the user said
// yes, and thumbnails before anyone was asked.
class tst_SyncImageCodec : public QObject
{
    Q_OBJECT

private slots:
    void pngRoundTrip();
    void rejectsWhatIsNotPng();
    void rejectsTruncatedPng();
    void rejectsHugeDimensionsFromTheHeader();
    void acceptableDimensions();
    void oversizedPictureIsReducedToFit();
    void thumbnailIsSmallAndDecodes();
    void rejectsOversizedThumbnails();
    void rejectsThumbnailsThatAreNotJpeg();
};

void tst_SyncImageCodec::pngRoundTrip()
{
    const QImage image = patterned(QSize(64, 48));
    const QByteArray png = ImageCodec::encodePng(image);
    QVERIFY(!png.isEmpty());
    const auto decoded = ImageCodec::decodeReceivedPng(png);
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->convertToFormat(QImage::Format_ARGB32), image);
    QCOMPARE(ImageCodec::sha256(png).size(), 32);
}

void tst_SyncImageCodec::rejectsWhatIsNotPng()
{
    // A valid picture in another format must not reach its decoder: only the
    // PNG reader is ever handed bytes from the network.
    const QImage image = patterned(QSize(64, 48));
    for (const char* format : {"jpeg", "bmp"}) {
        const QByteArray other = encode(image, format);
        QVERIFY2(!other.isEmpty(), format);
        QVERIFY2(!ImageCodec::decodeReceivedPng(other).has_value(), format);
    }
    QVERIFY(!ImageCodec::decodeReceivedPng(QByteArray()).has_value());
    QVERIFY(!ImageCodec::decodeReceivedPng(QByteArray(1024, 'x')).has_value());
}

void tst_SyncImageCodec::rejectsTruncatedPng()
{
    const QByteArray png = ImageCodec::encodePng(patterned(QSize(64, 48)));
    QVERIFY(!ImageCodec::decodeReceivedPng(png.first(png.size() / 2)).has_value());
    QVERIFY(!ImageCodec::decodeReceivedPng(png.first(8)).has_value());  // the signature alone
}

void tst_SyncImageCodec::rejectsHugeDimensionsFromTheHeader()
{
    // A few dozen bytes that claim to be 30000 x 30000 (3.6 GB of pixels once decoded).
    const QByteArray bomb = QByteArray::fromHex(
        "89504e470d0a1a0a0000000d49484452000075300000753008060000006627f8ba"
        "0000000b49444154789c63604005000010000139bd8f650000000049454e44ae426082");
    QVERIFY(bomb.startsWith("\x89PNG"));
    QVERIFY(!ImageCodec::decodeReceivedPng(bomb).has_value());
}

void tst_SyncImageCodec::acceptableDimensions()
{
    QVERIFY(ImageCodec::isAcceptableDimensions(QSize(1, 1)));
    QVERIFY(ImageCodec::isAcceptableDimensions(QSize(kMaxImageDimension, 1)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(kMaxImageDimension + 1, 1)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(1, kMaxImageDimension + 1)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(0, 10)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(10, -1)));
    QVERIFY(ImageCodec::isAcceptableDimensions(QSize(8192, 8192)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(8192, 8193)));
    QVERIFY(!ImageCodec::isAcceptableDimensions(QSize(8192, 8192), true));
}

void tst_SyncImageCodec::oversizedPictureIsReducedToFit()
{
    // Noise, like a photo, keeps its cost per pixel when reduced.
    QImage picture(400, 200, QImage::Format_RGB32);
    QRandomGenerator random(1);
    for (int y = 0; y < picture.height(); ++y)
        for (int x = 0; x < picture.width(); ++x)
            picture.setPixel(x, y, random.generate() | 0xff000000);
    const auto unchanged = ImageCodec::encodePngToFit(picture);
    QCOMPARE(unchanged.size, picture.size());
    QCOMPARE(unchanged.png, ImageCodec::encodePng(picture));

    const qint64 limit = unchanged.png.size() / 2;
    const auto reduced = ImageCodec::encodePngToFit(picture, limit);
    QVERIFY(!reduced.png.isEmpty() && reduced.png.size() <= limit);
    const auto decoded = ImageCodec::decodeReceivedPng(reduced.png);
    QVERIFY(decoded);
    QCOMPARE(decoded->size(), reduced.size);
    QVERIFY(reduced.size.width() < 400);
    QVERIFY(qAbs(reduced.size.width() - 2 * reduced.size.height()) <= 2);

    const auto narrowed = ImageCodec::encodePngToFit(patterned({kMaxImageDimension + 100, 2}));
    QCOMPARE(narrowed.size.width(), kMaxImageDimension);
    QVERIFY(ImageCodec::decodeReceivedPng(narrowed.png));

    const auto hopeless = ImageCodec::encodePngToFit(picture, 1);
    QVERIFY(hopeless.png.isEmpty() && hopeless.tooLarge);
}

void tst_SyncImageCodec::thumbnailIsSmallAndDecodes()
{
    // Noise compresses badly: the thumbnail must still fit its limit.
    QImage noisy(2000, 1500, QImage::Format_RGB32);
    for (int y = 0; y < noisy.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(noisy.scanLine(y));
        for (int x = 0; x < noisy.width(); ++x) {
            line[x] = qRgb((x * 2654435761u) >> 24, (y * 40503u + x * 97u) & 0xff, (x * y) & 0xff);
        }
    }
    for (const QImage& image : {patterned(QSize(640, 400)), noisy}) {
        const QByteArray thumbnail = ImageCodec::makeThumbnail(image);
        QVERIFY(thumbnail.size() <= kMaxThumbnailBytes);
        if (!thumbnail.isEmpty()) {
            QVERIFY(ImageCodec::decodeThumbnail(thumbnail).has_value());
        }
    }
    QVERIFY(!ImageCodec::makeThumbnail(patterned(QSize(640, 400))).isEmpty());
}

void tst_SyncImageCodec::rejectsOversizedThumbnails()
{
    // Too many bytes, whatever they are.
    QVERIFY(!ImageCodec::decodeThumbnail(QByteArray(kMaxThumbnailBytes + 1, 'x')).has_value());
    // Few bytes, but more pixels than a thumbnail has any use for.
    QImage flat(1100, 1100, QImage::Format_RGB32);
    flat.fill(Qt::white);
    const QByteArray large = encode(flat, "jpeg", 10);
    QVERIFY(!large.isEmpty());
    QVERIFY2(large.size() <= kMaxThumbnailBytes, "the test image must pass the byte limit to reach the size check");
    QVERIFY(!ImageCodec::decodeThumbnail(large).has_value());
}

void tst_SyncImageCodec::rejectsThumbnailsThatAreNotJpeg()
{
    QVERIFY(!ImageCodec::decodeThumbnail(QByteArray()).has_value());
    QVERIFY(!ImageCodec::decodeThumbnail(QByteArray(512, 'x')).has_value());
    QVERIFY(!ImageCodec::decodeThumbnail(ImageCodec::encodePng(patterned(QSize(32, 32)))).has_value());
}

QTEST_GUILESS_MAIN(tst_SyncImageCodec)
#include "tst_SyncImageCodec.moc"
