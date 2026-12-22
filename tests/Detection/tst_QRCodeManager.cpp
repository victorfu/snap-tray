#include <QtTest/QtTest>

#include <QPixmap>

#include "QRCodeManager.h"

class tst_QRCodeManager : public QObject
{
    Q_OBJECT

private slots:
    void decodesRgb888UsingRgbChannelOrder();
    void unicodeRoundTrip()
    {
        const QString text = QStringLiteral("你好 日本語 \U0001F603");
        QVERIFY(QRCodeManager::canEncode(text));
        QRCodeManager manager;
        const auto image = manager.encode(text, QREncodeOptions{});
        QVERIFY(!image.isNull());
        QCOMPARE(manager.decodeSync(QPixmap::fromImage(image)).text, text);
    }
    void preservesMicroQrFormat();
};

void tst_QRCodeManager::decodesRgb888UsingRgbChannelOrder()
{
    const QString payload = QStringLiteral("snaptray-rgb888-channel-order");

    QREncodeOptions options;
    options.width = 320;
    options.height = 320;
    options.margin = 4;
    // ZXing converts RGB to luminance with 0.299R + 0.587G + 0.114B.
    // These colors have strong contrast in RGB order, but equal luminance if
    // the red and blue channels are accidentally interpreted as BGR.
    options.foreground = QColor(0, 0, 255);
    options.background = QColor(255, 80, 0);

    QRCodeManager manager;
    const QImage qrCode = manager.encode(payload, options);
    QVERIFY(!qrCode.isNull());

    const QRDecodeResult result = manager.decodeSync(QPixmap::fromImage(qrCode));

    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(result.text, payload);
    QCOMPARE(result.format, QStringLiteral("QR_CODE"));
}

void tst_QRCodeManager::preservesMicroQrFormat()
{
    const QPixmap sample(QStringLiteral(ZXING_MICRO_QR_SAMPLE));
    QVERIFY(!sample.isNull());
    QRCodeManager manager;
    const auto result = manager.decodeSync(sample);
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(result.text, QStringLiteral("1234567890"));
    QCOMPARE(result.format, QStringLiteral("MICRO_QR_CODE"));
}

QTEST_MAIN(tst_QRCodeManager)
#include "tst_QRCodeManager.moc"
