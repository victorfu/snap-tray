#include <QtTest>

#include "utils/ImageBlur.h"

#include <QImage>

#include <cmath>
#include <vector>

namespace {

int reflect101(int p, int length)
{
    if (length == 1)
        return 0;
    while (p < 0 || p >= length)
        p = p < 0 ? -p : 2 * length - 2 - p;
    return p;
}

QImage pattern(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            image.setPixel(x, y, qRgb((x * 37 + y * 11) % 256, (x * x + 3 * y) % 256,
                                      ((x / 4 + y / 4) % 2) ? 230 : 20));
        }
    }
    return image;
}

// Separable Gaussian in double precision with the same kernel and borders.
std::vector<double> exactBlur(const QImage& image, double sigma, int channel)
{
    const QVector<double> kernel = SnapTray::gaussianKernel(sigma);
    const int radius = kernel.size() / 2;
    const int width = image.width();
    const int height = image.height();
    const auto value = [&](int x, int y) {
        const QRgb pixel = image.pixel(x, y);
        return double((pixel >> (channel * 8)) & 0xff);
    };
    std::vector<double> horizontal(size_t(width) * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            double sum = 0;
            for (int k = -radius; k <= radius; ++k)
                sum += kernel[k + radius] * value(reflect101(x + k, width), y);
            horizontal[size_t(y) * width + x] = sum;
        }
    }
    std::vector<double> result(size_t(width) * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            double sum = 0;
            for (int k = -radius; k <= radius; ++k)
                sum += kernel[k + radius] * horizontal[size_t(reflect101(y + k, height)) * width + x];
            result[size_t(y) * width + x] = sum;
        }
    }
    return result;
}

}  // namespace

class tst_ImageBlur : public QObject
{
    Q_OBJECT

private slots:
    void kernelMatchesOpenCvSizeAndSumsToOne_data();
    void kernelMatchesOpenCvSizeAndSumsToOne();
    void matchesExactGaussian_data();
    void matchesExactGaussian();
    void flatImageIsUnchanged();
    void opaqueImageStaysOpaque();
    void premultipliedStaysValid();
    void nonPositiveSigmaIsNoOp();
    void unsupportedFormatIsUnchanged();
};

void tst_ImageBlur::kernelMatchesOpenCvSizeAndSumsToOne_data()
{
    QTest::addColumn<double>("sigma");
    QTest::addColumn<int>("size");
    // cvRound(sigma * 6 + 1) | 1, as cv::GaussianBlur picks for 8-bit images.
    QTest::newRow("0.5") << 0.5 << 5;
    QTest::newRow("1") << 1.0 << 7;
    QTest::newRow("1.5") << 1.5 << 11;
    QTest::newRow("6") << 6.0 << 37;
    QTest::newRow("12") << 12.0 << 73;
}

void tst_ImageBlur::kernelMatchesOpenCvSizeAndSumsToOne()
{
    QFETCH(double, sigma);
    QFETCH(int, size);
    const QVector<double> kernel = SnapTray::gaussianKernel(sigma);
    QCOMPARE(kernel.size(), size);
    double sum = 0;
    for (int i = 0; i < size; ++i) {
        sum += kernel[i];
        QVERIFY(qFuzzyCompare(kernel[i], kernel[size - 1 - i]));
    }
    QVERIFY(std::abs(sum - 1.0) < 1e-12);
}

void tst_ImageBlur::matchesExactGaussian_data()
{
    QTest::addColumn<QSize>("size");
    QTest::addColumn<double>("sigma");
    QTest::newRow("small sigma") << QSize(48, 40) << 1.0;
    QTest::newRow("mosaic default") << QSize(64, 48) << 6.0;
    QTest::newRow("hidpi mosaic") << QSize(80, 60) << 12.0;
    // The kernel is wider than the image, so borders reflect more than once.
    QTest::newRow("kernel wider than image") << QSize(9, 7) << 6.0;
    QTest::newRow("single pixel row") << QSize(30, 1) << 3.0;
}

void tst_ImageBlur::matchesExactGaussian()
{
    QFETCH(QSize, size);
    QFETCH(double, sigma);
    const QImage source = pattern(size.width(), size.height());
    QImage blurred = source;
    SnapTray::gaussianBlur(blurred, sigma);
    QCOMPARE(blurred.size(), source.size());
    QCOMPARE(blurred.format(), source.format());

    double maxError = 0;
    for (int channel = 0; channel < 3; ++channel) {
        const std::vector<double> exact = exactBlur(source, sigma, channel);
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const int actual = (blurred.pixel(x, y) >> (channel * 8)) & 0xff;
                maxError = qMax(maxError, std::abs(actual - exact[size_t(y) * size.width() + x]));
            }
        }
    }
    QVERIFY2(maxError < 1.0, qPrintable(QStringLiteral("max error %1").arg(maxError)));
}

void tst_ImageBlur::flatImageIsUnchanged()
{
    QImage image(33, 21, QImage::Format_ARGB32);
    image.fill(qRgba(17, 128, 254, 200));
    const QImage before = image;
    SnapTray::gaussianBlur(image, 6.0);
    QCOMPARE(image, before);
}

void tst_ImageBlur::opaqueImageStaysOpaque()
{
    QImage image = pattern(40, 30);
    SnapTray::gaussianBlur(image, 4.0);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            QCOMPARE(qAlpha(image.pixel(x, y)), 255);
    }
}

void tst_ImageBlur::premultipliedStaysValid()
{
    QImage image(40, 30, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int alpha = (x * 7 + y * 13) % 256;
            row[x] = qPremultiply(qRgba(255, (x * 31) % 256, 0, alpha));
        }
    }
    SnapTray::gaussianBlur(image, 3.0);
    for (int y = 0; y < image.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = row[x];
            QVERIFY(qRed(pixel) <= qAlpha(pixel));
            QVERIFY(qGreen(pixel) <= qAlpha(pixel));
            QVERIFY(qBlue(pixel) <= qAlpha(pixel));
        }
    }
}

void tst_ImageBlur::nonPositiveSigmaIsNoOp()
{
    const QImage source = pattern(16, 16);
    for (const double sigma : {0.0, -1.0, std::nan("")}) {
        QImage image = source;
        SnapTray::gaussianBlur(image, sigma);
        QCOMPARE(image, source);
    }
}

void tst_ImageBlur::unsupportedFormatIsUnchanged()
{
    QImage image = pattern(16, 16).convertToFormat(QImage::Format_RGB888);
    const QImage before = image;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("unsupported image format"));
    SnapTray::gaussianBlur(image, 2.0);
    QCOMPARE(image, before);
}

QTEST_GUILESS_MAIN(tst_ImageBlur)
#include "tst_ImageBlur.moc"
