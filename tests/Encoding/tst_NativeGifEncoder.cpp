#include <QtTest/QtTest>
#include <QTemporaryDir>
#include <QPainter>
#include "encoding/WebPAnimEncoder.h"
#include <QSignalSpy>
#include <QFile>
#include <QSaveFile>
#include <QImageReader>
#include <QBuffer>
#include <QScopedValueRollback>
#include "external/msf_gif.h"
#include "encoding/NativeGifEncoder.h"

#include <numeric>

namespace {

bool skipGifSubBlocks(const QByteArray &data, qsizetype &offset)
{
    while (offset < data.size()) {
        const int blockSize = static_cast<uchar>(data.at(offset++));
        if (blockSize == 0) {
            return true;
        }
        if (offset + blockSize > data.size()) {
            return false;
        }
        offset += blockSize;
    }
    return false;
}

QList<int> gifFrameDelays(const QString &path, QList<int> *disposals = nullptr)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    const QByteArray data = file.readAll();
    if (data.size() < 13 || (!data.startsWith("GIF87a") && !data.startsWith("GIF89a"))) {
        return {};
    }

    auto byteAt = [&data](qsizetype offset) {
        return static_cast<uchar>(data.at(offset));
    };

    qsizetype offset = 6;
    const int logicalScreenPacked = byteAt(offset + 4);
    offset += 7;
    if (logicalScreenPacked & 0x80) {
        const qsizetype colorTableBytes = 3 * (1 << ((logicalScreenPacked & 0x07) + 1));
        if (offset + colorTableBytes > data.size()) {
            return {};
        }
        offset += colorTableBytes;
    }

    QList<int> delays;
    while (offset < data.size()) {
        const int marker = byteAt(offset++);
        if (marker == 0x3b) {
            return delays;
        }

        if (marker == 0x21) {
            if (offset >= data.size()) {
                return {};
            }
            const int extensionLabel = byteAt(offset++);
            if (extensionLabel == 0xf9) {
                if (offset + 6 > data.size() || byteAt(offset) != 0x04) {
                    return {};
                }
                if (disposals) disposals->append((byteAt(offset + 1) >> 2) & 7);
                delays.append(byteAt(offset + 2) | (byteAt(offset + 3) << 8));
                offset += 5;
                if (byteAt(offset++) != 0x00) {
                    return {};
                }
            } else if (!skipGifSubBlocks(data, offset)) {
                return {};
            }
            continue;
        }

        if (marker == 0x2c) {
            if (offset + 9 > data.size()) {
                return {};
            }
            const int imagePacked = byteAt(offset + 8);
            offset += 9;
            if (imagePacked & 0x80) {
                const qsizetype colorTableBytes = 3 * (1 << ((imagePacked & 0x07) + 1));
                if (offset + colorTableBytes > data.size()) {
                    return {};
                }
                offset += colorTableBytes;
            }
            if (offset >= data.size()) {
                return {};
            }
            ++offset; // LZW minimum code size
            if (!skipGifSubBlocks(data, offset)) {
                return {};
            }
            continue;
        }

        return {};
    }
    return {};
}

} // namespace

/**
 * @brief Tests for NativeGifEncoder
 *
 * Covers:
 * - Encoder lifecycle (start, writeFrame, finish, abort)
 * - Frame processing and conversion
 * - Signal emission
 * - Error handling
 * - Memory management (Bug #4: memory leak on start() failure)
 */
class TestNativeGifEncoder : public QObject
{
    Q_OBJECT

private slots:
    void bufferedBytesAreCountedBeforeTheFileExists();
    void gifPendingBytesStayBounded();
    void coalescesStillFramesAndPreservesDuration();
    void playsOnceWithoutLoopExtension();
    void gifMatchesLegacy_data();
    void gifMatchesLegacy();
    void gifWriteFailure_data();
    void gifWriteFailure();
    void gifCommitFailure();
    void gifAbortPreservesExisting();
    void webpEstimateFollowsChangedRegions();
    void webpEstimateCoversHighEntropyFrames();
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // Default state tests
    void testDefaultState();
    void testDefaultBitDepth();

    // Start tests
    void testStartSuccess();
    void testStartSetsRunning();
    void testStartWithOddDimensions();
    void testStartAlreadyRunning();
    void testStart_CleansUpOnFailure();  // Bug #4

    // Frame writing tests
    void testWriteFrameIncrementsCount();
    void testWriteFrameWithTimestamp();
    void testWriteFrameConversion();
    void borrowedPixelsSurviveBufferReuse();
    void testWriteFrameScaling();
    void testWriteNullFrame();
    void testWriteFrameNotRunning();
    void testProgressSignalEmitted();
    void testTimestampDelayBelongsToPreviousFrame();
    void testRegressedTimestampDoesNotBecomeNextBaseline();
    void testDefaultFrameRatePreservesCentisecondRemainder_data();
    void testDefaultFrameRatePreservesCentisecondRemainder();
    void testTimestampQuantizationPreservesDuration_data();
    void testTimestampQuantizationPreservesDuration();

    // Finish tests
    void testFinishCreatesFile();
    void testFinishEmitsSignal();
    void testFinishSetsNotRunning();
    void testFinishWithNoFrames();
    void testFinishWithNoFramesPreservesExistingFile();
    void testFinishNotRunning();
    void testFinishFlushesSingleFrame();

    // Abort tests
    void testAbortCleansUp();
    void testAbortRemovesFile();
    void testAbortPreservesExistingFile();
    void testAbortNotRunning();
    void testAbortSetsAborted();

    // Bit depth tests
    void testSetMaxBitDepth();
    void testBitDepthClamping();

    // Error handling tests
    void testErrorSignalOnFailure();
    void testLastErrorMessage();

private:
    QTemporaryDir* m_tempDir = nullptr;
    NativeGifEncoder* m_encoder = nullptr;

    QString tempFilePath(const QString& name = "test.gif") const;
    QImage createTestFrame(const QSize& size, QRgb color = qRgb(255, 0, 0)) const;
};

void TestNativeGifEncoder::initTestCase()
{
    m_tempDir = new QTemporaryDir();
    QVERIFY(m_tempDir->isValid());
}

void TestNativeGifEncoder::cleanupTestCase()
{
    delete m_tempDir;
    m_tempDir = nullptr;
}

void TestNativeGifEncoder::init()
{
    m_encoder = new NativeGifEncoder();
}

void TestNativeGifEncoder::cleanup()
{
    if (m_encoder && m_encoder->isRunning()) {
        m_encoder->abort();
    }
    delete m_encoder;
    m_encoder = nullptr;
}

QString TestNativeGifEncoder::tempFilePath(const QString& name) const
{
    return m_tempDir->filePath(name);
}

QImage TestNativeGifEncoder::createTestFrame(const QSize& size, QRgb color) const
{
    QImage frame(size, QImage::Format_RGBA8888);
    frame.fill(color);
    return frame;
}

// ============================================================================
// Default State Tests
// ============================================================================

void TestNativeGifEncoder::testDefaultState()
{
    QVERIFY(!m_encoder->isRunning());
    QCOMPARE(m_encoder->framesWritten(), 0);
    QVERIFY(m_encoder->outputPath().isEmpty());
    QVERIFY(m_encoder->lastError().isEmpty());
}

void TestNativeGifEncoder::testDefaultBitDepth()
{
    QCOMPARE(m_encoder->maxBitDepth(), 16);
}

// ============================================================================
// Start Tests
// ============================================================================

void TestNativeGifEncoder::testStartSuccess()
{
    QString path = tempFilePath("start_success.gif");
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));
    QCOMPARE(m_encoder->outputPath(), path);
}

void TestNativeGifEncoder::testStartSetsRunning()
{
    QString path = tempFilePath("start_running.gif");
    QVERIFY(!m_encoder->isRunning());
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));
    QVERIFY(m_encoder->isRunning());
}

void TestNativeGifEncoder::testStartWithOddDimensions()
{
    // Encoder should adjust odd dimensions to even
    QString path = tempFilePath("odd_dimensions.gif");
    QVERIFY(m_encoder->start(path, QSize(101, 103), 30));
    QVERIFY(m_encoder->isRunning());

    // Write a frame and finish to verify it works
    m_encoder->writeFrame(createTestFrame(QSize(101, 103)));
    m_encoder->finish();
    QVERIFY(QFile::exists(path));
}

void TestNativeGifEncoder::testStartAlreadyRunning()
{
    QString path1 = tempFilePath("first.gif");
    QString path2 = tempFilePath("second.gif");

    QVERIFY(m_encoder->start(path1, QSize(100, 100), 30));
    QVERIFY(!m_encoder->start(path2, QSize(100, 100), 30));
    QCOMPARE(m_encoder->outputPath(), path1);
}

void TestNativeGifEncoder::testStart_CleansUpOnFailure()
{
    // Bug #4: Memory leak when start() fails
    // The encoder should clean up allocated state if initialization fails

    // We can't easily trigger msf_gif_begin failure in unit tests,
    // but we can verify the error path exists and state is correct

    // Test invalid dimensions (0x0)
    QString path = tempFilePath("invalid_dimensions.gif");

    // Note: msf_gif actually handles 0x0 gracefully in most cases
    // This test documents the expected behavior for edge cases

    // If we could mock msf_gif_begin to fail, we would verify:
    // 1. start() returns false
    // 2. m_gifState is nullptr
    // 3. No memory is leaked

    // For now, just verify normal cleanup works
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));
    m_encoder->abort();
    QVERIFY(!m_encoder->isRunning());
}

// ============================================================================
// Frame Writing Tests
// ============================================================================

void TestNativeGifEncoder::testWriteFrameIncrementsCount()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    QCOMPARE(m_encoder->framesWritten(), 0);
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    QCOMPARE(m_encoder->framesWritten(), 1);
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    QCOMPARE(m_encoder->framesWritten(), 2);
}

void TestNativeGifEncoder::testWriteFrameWithTimestamp()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    // Write frames with timestamps
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)), 0);
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)), 100);
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)), 200);

    QCOMPARE(m_encoder->framesWritten(), 3);
}

void TestNativeGifEncoder::borrowedPixelsSurviveBufferReuse()
{
    const QSize size(64, 48);
    const QString path = tempFilePath("borrowed.gif");
    QVERIFY(m_encoder->start(path, size, 30));
    QImage buffer(size, QImage::Format_RGBA8888);
    buffer.fill(Qt::red);
    QImage borrowed(buffer.bits(), size.width(), size.height(), buffer.bytesPerLine(), buffer.format());
    m_encoder->writeFrame(borrowed, 0);
    buffer.fill(Qt::blue);
    m_encoder->writeFrame(borrowed, 100);
    m_encoder->finish(200);
    QCOMPARE(gifFrameDelays(path), QList<int>({10, 10}));
    QImageReader reader(path);
    const auto first = reader.read();
    const auto second = reader.read();
    QVERIFY(!first.isNull() && !second.isNull());
    QVERIFY(first.pixelColor(0, 0).red() > 200);
    QVERIFY(second.pixelColor(0, 0).blue() > 200);
}

void TestNativeGifEncoder::testWriteFrameConversion()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    // Test various input formats
    QImage rgb32(100, 100, QImage::Format_RGB32);
    rgb32.fill(Qt::red);
    m_encoder->writeFrame(rgb32);
    QCOMPARE(m_encoder->framesWritten(), 1);

    QImage argb32(100, 100, QImage::Format_ARGB32);
    argb32.fill(Qt::green);
    m_encoder->writeFrame(argb32);
    QCOMPARE(m_encoder->framesWritten(), 2);

    QImage rgb888(100, 100, QImage::Format_RGB888);
    rgb888.fill(Qt::blue);
    m_encoder->writeFrame(rgb888);
    QCOMPARE(m_encoder->framesWritten(), 3);
}

void TestNativeGifEncoder::testWriteFrameScaling()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    // Write a frame with different size - should be scaled
    QImage largeFrame = createTestFrame(QSize(200, 200));
    m_encoder->writeFrame(largeFrame);
    QCOMPARE(m_encoder->framesWritten(), 1);

    QImage smallFrame = createTestFrame(QSize(50, 50));
    m_encoder->writeFrame(smallFrame);
    QCOMPARE(m_encoder->framesWritten(), 2);
}

void TestNativeGifEncoder::testWriteNullFrame()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    qint64 before = m_encoder->framesWritten();
    m_encoder->writeFrame(QImage());
    QCOMPARE(m_encoder->framesWritten(), before);
}

void TestNativeGifEncoder::testWriteFrameNotRunning()
{
    // Should silently ignore writes when not running
    QVERIFY(!m_encoder->isRunning());
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    QCOMPARE(m_encoder->framesWritten(), 0);
}

void TestNativeGifEncoder::testProgressSignalEmitted()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));

    QSignalSpy progressSpy(m_encoder, &NativeGifEncoder::progress);

    // Progress is emitted every 30 frames
    for (int i = 0; i < 60; i++) {
        m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    }

    QCOMPARE(progressSpy.count(), 2);
    QCOMPARE(progressSpy.at(0).at(0).toLongLong(), 30);
    QCOMPARE(progressSpy.at(1).at(0).toLongLong(), 60);
}

void TestNativeGifEncoder::testTimestampDelayBelongsToPreviousFrame()
{
    const QString path = tempFilePath("timestamp_previous_frame.gif");
    QVERIFY(m_encoder->start(path, QSize(2, 2), 20));

    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(255, 0, 0)), 0);
    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(0, 255, 0)), 15);
    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(0, 0, 255)), 35);
    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(255, 255, 0)), 60);
    m_encoder->finish();

    QCOMPARE(gifFrameDelays(path), QList<int>({1, 2, 3, 5}));
}

void TestNativeGifEncoder::testRegressedTimestampDoesNotBecomeNextBaseline()
{
    const QString path = tempFilePath("regressed_timestamp.gif");
    QVERIFY(m_encoder->start(path, QSize(2, 2), 30));

    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(255, 0, 0)), 1000);
    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(0, 255, 0)), 0);
    m_encoder->writeFrame(createTestFrame(QSize(2, 2), qRgb(0, 0, 255)), 1033);
    m_encoder->finish();

    QCOMPARE(gifFrameDelays(path), QList<int>({3, 3, 4}));
}

void TestNativeGifEncoder::testDefaultFrameRatePreservesCentisecondRemainder_data()
{
    QTest::addColumn<int>("frameRate");

    QTest::newRow("15 fps") << 15;
    QTest::newRow("24 fps") << 24;
    QTest::newRow("30 fps") << 30;
}

void TestNativeGifEncoder::testDefaultFrameRatePreservesCentisecondRemainder()
{
    QFETCH(int, frameRate);

    const QString path = tempFilePath(QString("default_%1_fps.gif").arg(frameRate));
    QVERIFY(m_encoder->start(path, QSize(2, 2), frameRate));
    for (int i = 0; i < frameRate; ++i) {
        m_encoder->writeFrame(createTestFrame(
            QSize(2, 2), qRgb((i * 37) % 256, (i * 71) % 256, (i * 113) % 256)));
    }
    m_encoder->finish();

    const QList<int> delays = gifFrameDelays(path);
    QCOMPARE(delays.size(), frameRate);
    QList<int> expectedDelays;
    int remainder = 0;
    for (int i = 0; i < frameRate; ++i) {
        remainder += 100;
        expectedDelays.append(remainder / frameRate);
        remainder %= frameRate;
    }
    QCOMPARE(delays, expectedDelays);
    QCOMPARE(std::accumulate(delays.cbegin(), delays.cend(), 0), 100);
}

void TestNativeGifEncoder::testTimestampQuantizationPreservesDuration_data()
{
    QTest::addColumn<int>("frameRate");
    QTest::addColumn<int>("expectedCentiseconds");

    QTest::newRow("15 fps") << 15 << 106;
    QTest::newRow("24 fps") << 24 << 104;
    QTest::newRow("30 fps") << 30 << 103;
}

void TestNativeGifEncoder::testTimestampQuantizationPreservesDuration()
{
    QFETCH(int, frameRate);
    QFETCH(int, expectedCentiseconds);

    const QString path = tempFilePath(QString("timestamp_%1_fps.gif").arg(frameRate));
    QVERIFY(m_encoder->start(path, QSize(2, 2), frameRate));
    for (int i = 0; i <= frameRate; ++i) {
        const qint64 timestampMs = static_cast<qint64>(i) * 1000 / frameRate;
        m_encoder->writeFrame(createTestFrame(
            QSize(2, 2), qRgb((i * 41) % 256, (i * 67) % 256, (i * 97) % 256)),
            timestampMs);
    }
    m_encoder->finish();

    const QList<int> delays = gifFrameDelays(path);
    QCOMPARE(delays.size(), frameRate + 1);
    QList<int> expectedDelays;
    int remainder = 0;
    for (int i = 0; i < frameRate; ++i) {
        remainder += 100;
        expectedDelays.append(remainder / frameRate);
        remainder %= frameRate;
    }
    expectedDelays.append(100 / frameRate);
    QCOMPARE(delays, expectedDelays);
    QCOMPARE(std::accumulate(delays.cbegin(), delays.cend(), 0), expectedCentiseconds);
}

// ============================================================================
// Finish Tests
// ============================================================================

void TestNativeGifEncoder::testFinishCreatesFile()
{
    QString path = tempFilePath("finish_creates.gif");
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->finish();

    QVERIFY(QFile::exists(path));
    QFileInfo info(path);
    QVERIFY(info.size() > 0);
}

void TestNativeGifEncoder::testFinishEmitsSignal()
{
    QString path = tempFilePath("finish_signal.gif");
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));

    QSignalSpy finishedSpy(m_encoder, &NativeGifEncoder::finished);

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->finish();

    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.first().at(0).toBool(), true);
    QCOMPARE(finishedSpy.first().at(1).toString(), path);
}

void TestNativeGifEncoder::testFinishSetsNotRunning()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));
    QVERIFY(m_encoder->isRunning());

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->finish();

    QVERIFY(!m_encoder->isRunning());
}

void TestNativeGifEncoder::testFinishWithNoFrames()
{
    QString path = tempFilePath("no_frames.gif");
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));

    QSignalSpy errorSpy(m_encoder, &NativeGifEncoder::error);
    QSignalSpy finishedSpy(m_encoder, &NativeGifEncoder::finished);

    m_encoder->finish();

    QVERIFY(!m_encoder->isRunning());
    QCOMPARE(errorSpy.count(), 1);
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.first().at(0).toBool(), false);
    QCOMPARE(finishedSpy.first().at(1).toString(), path);
    QVERIFY(!QFile::exists(path));
    QVERIFY(m_encoder->lastError().contains("no frames"));
}

void TestNativeGifEncoder::testFinishWithNoFramesPreservesExistingFile()
{
    const QString path = tempFilePath("existing_no_frames.gif");
    const QByteArray originalData("existing-user-data");
    QFile existingFile(path);
    QVERIFY(existingFile.open(QIODevice::WriteOnly));
    QCOMPARE(existingFile.write(originalData), static_cast<qint64>(originalData.size()));
    existingFile.close();

    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));
    QSignalSpy finishedSpy(m_encoder, &NativeGifEncoder::finished);
    m_encoder->finish();

    QCOMPARE(finishedSpy.count(), 1);
    QVERIFY(!finishedSpy.first().at(0).toBool());
    QVERIFY(existingFile.open(QIODevice::ReadOnly));
    QCOMPARE(existingFile.readAll(), originalData);
}

void TestNativeGifEncoder::testFinishNotRunning()
{
    QSignalSpy finishedSpy(m_encoder, &NativeGifEncoder::finished);

    m_encoder->finish();

    // Should emit finished(false) when not running to notify callers
    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.first().at(0).toBool(), false);
    QVERIFY(finishedSpy.first().at(1).toString().isEmpty());
}

void TestNativeGifEncoder::testFinishFlushesSingleFrame()
{
    const QString path = tempFilePath("single_frame_flush.gif");
    QVERIFY(m_encoder->start(path, QSize(2, 2), 24));
    m_encoder->writeFrame(createTestFrame(QSize(2, 2)));
    QCOMPARE(m_encoder->framesWritten(), 1);

    m_encoder->finish();

    QCOMPARE(gifFrameDelays(path), QList<int>({4}));
}

// ============================================================================
// Abort Tests
// ============================================================================

void TestNativeGifEncoder::testAbortCleansUp()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));
    QVERIFY(m_encoder->isRunning());

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->abort();

    QVERIFY(!m_encoder->isRunning());
}

void TestNativeGifEncoder::testAbortRemovesFile()
{
    QString path = tempFilePath("abort_removes.gif");
    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));

    // Write some frames
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));

    // Abort should remove incomplete file
    m_encoder->abort();

    QVERIFY(!QFile::exists(path));
}

void TestNativeGifEncoder::testAbortPreservesExistingFile()
{
    const QString path = tempFilePath("abort_existing.gif");
    const QByteArray originalData("existing-user-data");
    QFile existingFile(path);
    QVERIFY(existingFile.open(QIODevice::WriteOnly));
    QCOMPARE(existingFile.write(originalData), static_cast<qint64>(originalData.size()));
    existingFile.close();

    QVERIFY(m_encoder->start(path, QSize(100, 100), 30));
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->abort();

    QVERIFY(existingFile.open(QIODevice::ReadOnly));
    QCOMPARE(existingFile.readAll(), originalData);
}

void TestNativeGifEncoder::testAbortNotRunning()
{
    // Should do nothing when not running
    QVERIFY(!m_encoder->isRunning());
    m_encoder->abort();
    QVERIFY(!m_encoder->isRunning());
}

void TestNativeGifEncoder::testAbortSetsAborted()
{
    QVERIFY(m_encoder->start(tempFilePath(), QSize(100, 100), 30));
    m_encoder->abort();

    // Can't directly test m_aborted flag, but we can verify
    // subsequent writes are ignored
    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    QCOMPARE(m_encoder->framesWritten(), 0);
}

// ============================================================================
// Bit Depth Tests
// ============================================================================

void TestNativeGifEncoder::testSetMaxBitDepth()
{
    m_encoder->setMaxBitDepth(8);
    QCOMPARE(m_encoder->maxBitDepth(), 8);

    m_encoder->setMaxBitDepth(12);
    QCOMPARE(m_encoder->maxBitDepth(), 12);
}

void TestNativeGifEncoder::testBitDepthClamping()
{
    m_encoder->setMaxBitDepth(0);
    QCOMPARE(m_encoder->maxBitDepth(), 1);

    m_encoder->setMaxBitDepth(20);
    QCOMPARE(m_encoder->maxBitDepth(), 16);

    m_encoder->setMaxBitDepth(-5);
    QCOMPARE(m_encoder->maxBitDepth(), 1);
}

// ============================================================================
// Error Handling Tests
// ============================================================================

void TestNativeGifEncoder::testErrorSignalOnFailure()
{
    // Output errors are now reported before capture begins.
    QString invalidPath = "/nonexistent/directory/test.gif";
    QSignalSpy errorSpy(m_encoder, &NativeGifEncoder::error);
    QVERIFY(!m_encoder->start(invalidPath, QSize(100, 100), 30));

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->finish();

    QCOMPARE(errorSpy.count(), 1);
    QVERIFY(!errorSpy.first().first().toString().isEmpty());
}

void TestNativeGifEncoder::testLastErrorMessage()
{
    QString invalidPath = "/nonexistent/directory/test.gif";
    QVERIFY(!m_encoder->start(invalidPath, QSize(100, 100), 30));

    m_encoder->writeFrame(createTestFrame(QSize(100, 100)));
    m_encoder->finish();

    QVERIFY(!m_encoder->lastError().isEmpty());
}

void TestNativeGifEncoder::bufferedBytesAreCountedBeforeTheFileExists()
{
    // Final paths remain untouched until finish; GIF streams to staging.
    QTemporaryDir dir;
    QImage a(64, 48, QImage::Format_ARGB32);
    QImage b(64, 48, QImage::Format_ARGB32);
    a.fill(Qt::red);
    b.fill(Qt::blue);

    NativeGifEncoder gif;
    const QString gifPath = dir.filePath(QStringLiteral("held.gif"));
    QVERIFY(gif.start(gifPath, a.size(), 10));
    const auto gifBytes = gif.bufferedBytesCounter();
    for (int i = 0; i < 6; ++i) gif.writeFrame(i % 2 ? a : b, i * 100);
    QVERIFY(!QFileInfo::exists(gifPath) || QFileInfo(gifPath).size() == 0);
    QVERIFY(gifBytes->load() > 0);
    QVERIFY(gif.writtenBytesCounter()->load() > 0);
    gif.abort();
    QCOMPARE(gifBytes->load(), 0);

    WebPAnimationEncoder webp;
    const QString webpPath = dir.filePath(QStringLiteral("held.webp"));
    QVERIFY(webp.start(webpPath, a.size(), 10));
    const auto webpBytes = webp.bufferedBytesCounter();
    webp.writeFrame(a, 0);
    const qint64 afterFirst = webpBytes->load();
    QVERIFY(afterFirst > 0);
    // An unchanged screen adds nothing to the estimate; a change does.
    webp.writeFrame(a, 100);
    QCOMPARE(webpBytes->load(), afterFirst);
    webp.writeFrame(b, 200);
    QVERIFY(webpBytes->load() > afterFirst);
    QVERIFY(!QFileInfo::exists(webpPath) || QFileInfo(webpPath).size() == 0);
    webp.abort();
}

void TestNativeGifEncoder::gifPendingBytesStayBounded()
{
    QTemporaryDir dir;
    NativeGifEncoder gif;
    QVERIFY(gif.start(dir.filePath("bounded.gif"), QSize(64, 48), 10));
    QImage frame(64, 48, QImage::Format_RGBA8888);
    quint32 rng = 12345;
    for (int i = 0; i < 200; ++i) {
        for (qsizetype j = 0; j < frame.sizeInBytes(); ++j) {
            rng = rng * 1664525u + 1013904223u;
            frame.bits()[j] = static_cast<uchar>(rng >> 24);
        }
        gif.writeFrame(frame, i * 100);
        // One pending packet, not all compressed frames since start.
        QVERIFY(gif.bufferedBytesCounter()->load() < 64 * 48 * 8);
    }
    gif.abort();
}

void TestNativeGifEncoder::coalescesStillFramesAndPreservesDuration()
{
    const QString path = tempFilePath("still.gif");
    QVERIFY(m_encoder->start(path, QSize(64, 48), 30));
    const QImage frame = createTestFrame(QSize(64, 48));
    for (int i = 0; i < 330; ++i) m_encoder->writeFrame(frame, i * 1000 / 30);
    QCOMPARE(m_encoder->framesWritten(), 330);
    m_encoder->finish(11000);
    const auto delays = gifFrameDelays(path);
    QCOMPARE(delays, QList<int>({500, 500, 100}));
    QImageReader reader(path);
    QCOMPARE(reader.imageCount(), 3);
    QVERIFY(!reader.read().isNull());
}

void TestNativeGifEncoder::playsOnceWithoutLoopExtension()
{
    const QString path = tempFilePath("once.gif");
    m_encoder->setLooping(false);
    QVERIFY(m_encoder->start(path, QSize(64, 48), 15));
    m_encoder->writeFrame(createTestFrame(QSize(64, 48)), 0);
    m_encoder->writeFrame(createTestFrame(QSize(64, 48), qRgb(0, 255, 0)), 66);
    m_encoder->finish(101);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(!file.readAll().contains("NETSCAPE2.0"));
    QCOMPARE(gifFrameDelays(path), QList<int>({6, 4}));
    QImageReader reader(path);
    QCOMPARE(reader.loopCount(), 0); // No repeat after the first play.
    QCOMPARE(reader.imageCount(), 2);
    QVERIFY(!reader.read().isNull());
    QVERIFY(!reader.read().isNull());
}

void TestNativeGifEncoder::gifMatchesLegacy_data()
{
    QTest::addColumn<int>("fixture");
    QTest::newRow("static") << 0;
    QTest::newRow("moving") << 1;
    QTest::newRow("transparent-background-restore") << 2;
    QTest::newRow("noise-then-repeated-solid") << 3;
    QTest::newRow("random") << 4;
}

void TestNativeGifEncoder::gifMatchesLegacy()
{
    QFETCH(int, fixture);
    QScopedValueRollback<int> alphaThreshold(msf_gif_alpha_threshold, fixture == 2 ? 128 : 0);
    QTemporaryDir dir;
    const QString path = dir.filePath("stream.gif");
    NativeGifEncoder gif;
    QVERIFY(gif.start(path, QSize(64, 48), 10));
    gif.setCoalesceFrames(false); // Keep testing streaming bytes against the pre-coalescing implementation.
    MsfGifState legacy = {};
    QVERIFY(msf_gif_begin(&legacy, 64, 48));
    quint32 rng = 12345;
    for (int i = 0; i < 20; ++i) {
        QImage frame(64, 48, QImage::Format_RGBA8888);
        frame.fill(QColor(90, 105, 115));
        if (fixture == 4 || (fixture == 3 && i == 0)) {
            for (int y = 0; y < frame.height(); ++y) {
                for (int x = 0; x < frame.width(); ++x) {
                    rng = rng * 1664525u + 1013904223u;
                    frame.setPixelColor(x, y, QColor((rng >> 24) & 255, (rng >> 16) & 255, (rng >> 8) & 255));
                }
            }
        } else if (fixture == 1 || fixture == 2) {
            if (fixture == 2) frame.fill(Qt::transparent);
            QPainter painter(&frame);
            painter.fillRect(QRect((i * 3) % 50, 10, 12, 12), Qt::red);
        }
        gif.writeFrame(frame, i * 100);
        QVERIFY(msf_gif_frame(&legacy, frame.bits(), 10, 16, frame.bytesPerLine()));
    }
    auto result = msf_gif_end(&legacy);
    QVERIFY(result.data);
    const QByteArray expected(reinterpret_cast<const char *>(result.data), result.dataSize);
    msf_gif_free(result);
    gif.finish();
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), expected); // includes loop, disposal, palettes and pixels
    QCOMPARE(gif.writtenBytesCounter()->load(), expected.size());
    QCOMPARE(gif.bufferedBytesCounter()->load(), 0);
    QList<int> disposals;
    QCOMPARE(gifFrameDelays(path, &disposals), QList<int>(20, 10));
    if (fixture == 2) QVERIFY(disposals.contains(2));
    QVERIFY(expected.contains("NETSCAPE2.0"));
    QImageReader reader(path);
    QCOMPARE(reader.loopCount(), -1);
    QBuffer reference;
    reference.setData(expected);
    QVERIFY(reference.open(QIODevice::ReadOnly));
    QImageReader referenceReader(&reference, "gif");
    int decoded = 0;
    while (reader.canRead()) {
        const QImage actual = reader.read();
        QVERIFY(!actual.isNull());
        QCOMPARE(actual, referenceReader.read());
        ++decoded;
    }
    QCOMPARE(decoded, 20);
}

namespace {
class FailingSaveFile : public QSaveFile
{
public:
    FailingSaveFile(const QString &path, bool shortWrite, int successfulWrites)
        : QSaveFile(path), m_short(shortWrite), m_successfulWrites(successfulWrites) {}
protected:
    qint64 writeData(const char *data, qint64 length) override
    {
        if (m_successfulWrites-- > 0) return QSaveFile::writeData(data, length);
        setErrorString("Injected disk full");
        return m_short ? length - 1 : -1;
    }
private:
    bool m_short;
    int m_successfulWrites;
};

class CommitFailingSaveFile : public QSaveFile
{
public:
    using QSaveFile::QSaveFile;
protected:
    qint64 writeData(const char *data, qint64 length) override
    {
        const qint64 written = QSaveFile::writeData(data, length);
        // A one-frame GIF writes its header, then its final packet/trailer.
        if (++m_writes == 2) cancelWriting();
        return written;
    }
private:
    int m_writes = 0;
};
}

void TestNativeGifEncoder::gifWriteFailure_data()
{
    QTest::addColumn<bool>("shortWrite");
    QTest::addColumn<bool>("atFinish");
    QTest::newRow("short-write-frame") << true << false;
    QTest::newRow("disk-full-frame") << false << false;
    QTest::newRow("short-write-finish") << true << true;
    QTest::newRow("disk-full-finish") << false << true;
}

void TestNativeGifEncoder::gifWriteFailure()
{
    QFETCH(bool, shortWrite);
    QFETCH(bool, atFinish);
    QTemporaryDir dir;
    const QString path = dir.filePath("existing.gif");
    QFile original(path);
    QVERIFY(original.open(QIODevice::WriteOnly));
    QCOMPARE(original.write("original"), 8);
    original.close();
    NativeGifEncoder gif;
    QVERIFY(gif.start(path, QSize(64, 48), 10));
    gif.m_file = std::make_unique<FailingSaveFile>(path, shortWrite, atFinish ? 1 : 0);
    gif.m_file->setDirectWriteFallback(false);
    QVERIFY(gif.m_file->open(QIODevice::WriteOnly | QIODevice::Unbuffered));
    QSignalSpy errors(&gif, &NativeGifEncoder::error);
    QSignalSpy finished(&gif, &NativeGifEncoder::finished);
    const auto frame = createTestFrame(QSize(64, 48));
    gif.writeFrame(frame, 0);
    if (!atFinish) {
        gif.writeFrame(createTestFrame(frame.size(), qRgb(0, 0, 255)), 100);
        QCOMPARE(errors.count(), 1);
    } else {
        QCOMPARE(errors.count(), 0);
    }
    gif.finish();
    gif.finish();
    QCOMPARE(errors.count(), 1);
    QCOMPARE(finished.count(), 1);
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(!gif.isRunning());
    QVERIFY(!gif.m_file);
    QVERIFY(!gif.m_gifState);
    QCOMPARE(gif.bufferedBytesCounter()->load(), 0);
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("original"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList("existing.gif"));
    original.close(); // Release the reader before atomic replacement on Windows.
    QVERIFY(gif.start(path, QSize(64, 48), 10));
    gif.writeFrame(frame, 0);
    gif.finish();
    QCOMPARE(finished.count(), 2);
    QVERIFY(finished.last().at(0).toBool());
}

void TestNativeGifEncoder::gifCommitFailure()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("existing.gif");
    QFile original(path);
    QVERIFY(original.open(QIODevice::WriteOnly));
    original.write("original");
    original.close();
    NativeGifEncoder gif;
    QVERIFY(gif.start(path, QSize(64, 48), 10));
    QSignalSpy errors(&gif, &NativeGifEncoder::error);
    QSignalSpy finished(&gif, &NativeGifEncoder::finished);
    gif.writeFrame(createTestFrame(QSize(64, 48)), 0);
    gif.m_file = std::make_unique<CommitFailingSaveFile>(path);
    gif.m_file->setDirectWriteFallback(false);
    QVERIFY(gif.m_file->open(QIODevice::WriteOnly | QIODevice::Unbuffered));
    gif.finish();
    QCOMPARE(errors.count(), 1);
    QCOMPARE(finished.count(), 1);
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(gif.lastError().contains("commit"));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("original"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList("existing.gif"));
}

void TestNativeGifEncoder::gifAbortPreservesExisting()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("existing.gif");
    QFile original(path);
    QVERIFY(original.open(QIODevice::WriteOnly));
    original.write("original");
    original.close();
    {
        NativeGifEncoder gif;
        QVERIFY(gif.start(path, QSize(64, 48), 10));
        for (int i = 0; i < 10; ++i)
            gif.writeFrame(createTestFrame(QSize(64, 48), i % 2 ? qRgb(0, 255, 0) : qRgb(255, 0, 0)), i * 100);
        QVERIFY(gif.writtenBytesCounter()->load() > 0);
        gif.abort();
        gif.abort();
    }
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("original"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList("existing.gif"));
}

void TestNativeGifEncoder::webpEstimateFollowsChangedRegions()
{
    // PR #171 review: a small moving square charged the whole screen per
    // frame, so the disk guard reserved ~250x the real output.
    QTemporaryDir dir;
    const QSize size(640, 360);
    WebPAnimationEncoder webp;
    const QString path = dir.filePath(QStringLiteral("square.webp"));
    QVERIFY(webp.start(path, size, 30));
    const auto counter = webp.bufferedBytesCounter();
    for (int i = 0; i < 100; ++i) {
        QImage frame(size, QImage::Format_ARGB32);
        frame.fill(Qt::white);
        QPainter painter(&frame);
        painter.fillRect(QRect(10 + i * 5, 100, 10, 10), Qt::black);
        painter.end();
        webp.writeFrame(frame, i * 33);
    }
    const qint64 estimate = counter->load();
    QSignalSpy finished(&webp, &WebPAnimationEncoder::finished);
    webp.finish();
    QCOMPARE(finished.count(), 1);
    const qint64 actual = QFileInfo(path).size();
    QVERIFY(actual > 0);
    QVERIFY2(estimate < actual * 10,
             qPrintable(QStringLiteral("estimate %1 vs actual %2").arg(estimate).arg(actual)));
    QVERIFY2(estimate >= actual / 2,
             qPrintable(QStringLiteral("estimate %1 vs actual %2").arg(estimate).arg(actual)));
}

void TestNativeGifEncoder::webpEstimateCoversHighEntropyFrames()
{
    // PR #171 review: a fixed bytes-per-pixel rate reserved 2.3 MB for
    // 100 noise frames that encode to 15.6 MB, so the animation could
    // outgrow the disk before the guard stopped it. The estimate must not
    // fall short of the real output for content that does not compress.
    QTemporaryDir dir;
    const QSize size(640, 360);
    WebPAnimationEncoder webp;
    const QString path = dir.filePath(QStringLiteral("noise.webp"));
    QVERIFY(webp.start(path, size, 30));
    const auto counter = webp.bufferedBytesCounter();
    QImage frame(size, QImage::Format_ARGB32);
    quint32 seed = 7;
    for (int i = 0; i < 40; ++i) {
        for (int y = 0; y < size.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(frame.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                seed = seed * 1664525u + 1013904223u;
                line[x] = 0xff000000u | (seed >> 8);
            }
        }
        webp.writeFrame(frame, i * 33);
    }
    const qint64 estimate = counter->load();
    QSignalSpy finished(&webp, &WebPAnimationEncoder::finished);
    webp.finish();
    QCOMPARE(finished.count(), 1);
    const qint64 actual = QFileInfo(path).size();
    QVERIFY(actual > 0);
    QVERIFY2(estimate >= actual,
             qPrintable(QStringLiteral("estimate %1 vs actual %2").arg(estimate).arg(actual)));
    QVERIFY2(estimate < actual * 4,
             qPrintable(QStringLiteral("estimate %1 vs actual %2").arg(estimate).arg(actual)));
}

QTEST_MAIN(TestNativeGifEncoder)
#include "tst_NativeGifEncoder.moc"
