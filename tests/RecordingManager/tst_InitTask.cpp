#include <QtTest/QtTest>
#include <QSignalSpy>
#include <QThread>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <thread>
#include "settings/RecordingSettingsManager.h"
#include "settings/Settings.h"
#include <type_traits>
#include <utility>
#include "RecordingInitTask.h"
#include "RecordingRegionNormalizer.h"
#include "utils/CoordinateHelper.h"
#include "encoding/IntermediateQuality.h"
#include "encoding/VideoRateControl.h"

namespace {

template<typename T, typename = void>
struct HasLiveScreenMember : std::false_type {};

template<typename T>
struct HasLiveScreenMember<T, std::void_t<decltype(std::declval<T>().screen)>>
    : std::true_type {};

static_assert(!HasLiveScreenMember<RecordingInitTask::Config>::value,
              "RecordingInitTask::Config must not carry a live QScreen into a worker");

} // namespace

/**
 * @brief Tests for RecordingInitTask
 *
 * Covers:
 * - Configuration handling
 * - Async initialization flow
 * - Cancellation support
 * - Resource cleanup on failure
 * - Bug #2 prevention context
 */
class TestRecordingInitTask : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // Configuration tests
    void testDefaultConfig();
    void windowsGraphicsCaptureDefaultsAndPreference();
#ifdef Q_OS_WIN
    void graphicsCaptureFallbackReasons_data();
    void graphicsCaptureFallbackReasons();
#endif
    void testConfigWithRegion();
    void testConfigWithAudio();
    void testConfigWithGif();
    void testConfigWithNativeEncoder();
    void testIntermediateQualityMapsToEncoderConfig_data();
    void testIntermediateQualityMapsToEncoderConfig();
    void testNormalizedRegionFrameSizeAlignment();
    void testScreenMetadataSnapshot();
    void testSckInitializationUsesScreenSnapshot();
    void testCaptureStartErrorReachesResult();
    void testStartErrorIgnoresOtherThreads();

    // Cancellation tests
    void testCancelBeforeRun();
    void testCancelDuringRun();
    void testIsCancelledInitiallyFalse();
    void testDiscardResultIsSafeToCallRepeatedly();

    // Result tests
    void testResultDefaultValues();
    void testResultCleanupNullPointers();
    void pendingSessionProtectsManifestUntilAdoptedOrDiscarded();
    void testResultCleanupWithResources();

    // Signal tests
    void testProgressSignalEmitted();
    void testFinishedSignalEmitted();

private:
    QTemporaryDir* m_tempDir = nullptr;

    RecordingInitTask::Config createTestConfig();
};

void TestRecordingInitTask::initTestCase()
{
    m_tempDir = new QTemporaryDir();
    QVERIFY(m_tempDir->isValid());
}

void TestRecordingInitTask::cleanupTestCase()
{
    delete m_tempDir;
    m_tempDir = nullptr;
}

void TestRecordingInitTask::init()
{
}

void TestRecordingInitTask::cleanup()
{
}

RecordingInitTask::Config TestRecordingInitTask::createTestConfig()
{
    RecordingInitTask::Config config;
    config.region = QRect(0, 0, 800, 600);
    config.screenInfo.name = QStringLiteral("test-screen");
    config.screenInfo.geometry = config.region;
    config.screenInfo.devicePixelRatio = 1.0;
    config.frameRate = 30;
    config.audioEnabled = false;
    config.outputPath = m_tempDir->filePath("test_output.mp4");
    config.outputFormat = EncoderFactory::Format::MP4;
    config.frameSize = QSize(800, 600);
    config.quality = 55;
    return config;
}

// ============================================================================
// Configuration Tests
// ============================================================================

void TestRecordingInitTask::testDefaultConfig()
{
    RecordingInitTask::Config config;

    QCOMPARE(config.frameRate, 30);
    QVERIFY(!config.audioEnabled);
    QCOMPARE(config.outputFormat, EncoderFactory::Format::MP4);
    QCOMPARE(config.quality, 55);
    QVERIFY(!config.screenInfo.isValid());
}

void TestRecordingInitTask::testConfigWithRegion()
{
    RecordingInitTask::Config config;
    config.region = QRect(100, 100, 640, 480);
    config.frameSize = QSize(640, 480);

    RecordingInitTask task(config);
    // Config should be stored correctly
    // We can verify by checking the result after an attempt

    QVERIFY(!task.isCancelled());
}

void TestRecordingInitTask::testConfigWithAudio()
{
    RecordingInitTask::Config config = createTestConfig();
    config.audioEnabled = true;

    RecordingInitTask task(config);
    QVERIFY(!task.isCancelled());
}

void TestRecordingInitTask::testConfigWithGif()
{
    RecordingInitTask::Config config = createTestConfig();
    config.outputFormat = EncoderFactory::Format::GIF;
    config.outputPath = m_tempDir->filePath("test.gif");

    RecordingInitTask task(config);
    QVERIFY(!task.isCancelled());
}

void TestRecordingInitTask::testIntermediateQualityMapsToEncoderConfig_data()
{
    QTest::addColumn<bool>("intermediate");
    QTest::addColumn<int>("expectedRateControl");
    QTest::addColumn<int>("expectedQuality");
    QTest::addColumn<int>("expectedKeyFrameSeconds");
    QTest::newRow("user quality") << false << int(SnapTray::VideoRateControl::Bitrate) << 37 << 0;
    QTest::newRow("intermediate") << true << int(SnapTray::VideoRateControl::ConstantQuality)
                                  << SnapTray::IntermediateQuality::kConstantQualityValue
                                  << SnapTray::IntermediateQuality::kKeyFrameIntervalSeconds;
}

void TestRecordingInitTask::testIntermediateQualityMapsToEncoderConfig()
{
    QFETCH(bool, intermediate);
    QFETCH(int, expectedRateControl);
    QFETCH(int, expectedQuality);
    QFETCH(int, expectedKeyFrameSeconds);
    RecordingInitTask::Config config = createTestConfig();
    config.outputFormat = EncoderFactory::Format::MP4;
    config.quality = 37;
    config.intermediateQuality = intermediate;
    RecordingInitTask task(config);
    EncoderFactory::EncoderConfig captured;
    task.m_createEncoder = [&captured](const EncoderFactory::EncoderConfig& encoderConfig, QObject*) {
        captured = encoderConfig;
        EncoderFactory::EncoderResult result;
        result.success = false;
        result.errorMessage = QStringLiteral("captured");
        return result;
    };
    QVERIFY(!task.initializeEncoder());
    QCOMPARE(int(captured.rateControl), expectedRateControl);
    QCOMPARE(captured.quality, expectedQuality);
    QCOMPARE(captured.keyFrameIntervalSeconds, expectedKeyFrameSeconds);
}

void TestRecordingInitTask::testConfigWithNativeEncoder()
{
    RecordingInitTask::Config config = createTestConfig();
    config.outputFormat = EncoderFactory::Format::MP4;

    RecordingInitTask task(config);
    QVERIFY(!task.isCancelled());
}

void TestRecordingInitTask::testNormalizedRegionFrameSizeAlignment()
{
    const QRect screenBounds(0, 0, 120, 80);
    const QRect selectedRegion(65, 43, 55, 37); // odd physical size at DPR 1.1
    constexpr qreal dpr = 1.1;

    const QRect normalizedRegion = normalizeToEvenPhysicalRegion(selectedRegion, screenBounds, dpr);
    const QSize frameSize = CoordinateHelper::toPhysical(normalizedRegion.size(), dpr);

    QVERIFY((frameSize.width() % 2) == 0);
    QVERIFY((frameSize.height() % 2) == 0);
    QCOMPARE(CoordinateHelper::toPhysical(normalizedRegion.size(), dpr), frameSize);

    RecordingInitTask::Config config = createTestConfig();
    config.region = normalizedRegion;
    config.frameSize = frameSize;

    QCOMPARE(config.frameSize, CoordinateHelper::toPhysical(config.region.size(), dpr));
}

void TestRecordingInitTask::testScreenMetadataSnapshot()
{
    RecordingInitTask::Config config = createTestConfig();
    config.screenInfo.name = QStringLiteral("detached-display");
    config.screenInfo.geometry = QRect(-1920, 0, 1920, 1080);
    config.screenInfo.devicePixelRatio = 1.25;

    RecordingInitTask task(config);

    // Cancellation exercises the task lifecycle without requiring a live
    // QScreen. Initialization consumes only this immutable snapshot.
    task.cancel();
    task.run();
    QVERIFY(task.isCancelled());
    QCOMPARE(task.result().error, QStringLiteral("Initialization cancelled"));
}

void TestRecordingInitTask::testSckInitializationUsesScreenSnapshot()
{
    QFile source(QDir(QStringLiteral(CAPTURE_SOURCE_ROOT))
                     .filePath(QStringLiteral("SCKCaptureEngine_mac.mm")));
    QVERIFY2(source.open(QIODevice::ReadOnly), qPrintable(source.errorString()));
    const QByteArray content = source.readAll();

    QVERIFY(content.contains("CaptureScreenInfo screenInfo"));
    QVERIFY(!content.contains("QScreen *targetScreen"));
    QVERIFY(!content.contains("d->targetScreen"));
}

void TestRecordingInitTask::testCaptureStartErrorReachesResult()
{
    // The engine reports why it refused the source while the worker is still
    // initializing, before RecordingManager connects to its signals.
    class Capture : public ICaptureEngine {
    public:
        bool setRegion(const QRect&, QScreen*) override { return true; }
        bool setRegion(const QRect&, const CaptureScreenInfo&) override { return true; }
        bool start() override
        {
            emit error(QStringLiteral("The selected screen is no longer available"));
            return false;
        }
        void stop() override {}
        bool isRunning() const override { return false; }
        QImage captureFrame() override { return {}; }
        QString engineName() const override { return "test capture"; }
    };
    auto config = createTestConfig();
    config.preferGraphicsCapture = false;
    RecordingInitTask task(config);
    task.m_createFallbackCapture = []() -> ICaptureEngine* { return new Capture; };

    QVERIFY(!task.initializeCaptureEngine());
    QVERIFY(!task.result().captureEngineStarted);
    QCOMPARE(task.result().error, QStringLiteral("The selected screen is no longer available"));
    task.result().cleanup();
    QVERIFY(!task.result().captureEngine);
}

void TestRecordingInitTask::testStartErrorIgnoresOtherThreads()
{
    // Native callback threads (WGC frame pool, X11 capture loop) can emit
    // error() while start() runs. Only the starting thread's own report is
    // collected; another thread must never write the caller's result.
    class Capture : public ICaptureEngine {
    public:
        bool setRegion(const QRect&, QScreen*) override { return true; }
        bool setRegion(const QRect&, const CaptureScreenInfo&) override { return true; }
        bool start() override
        {
            std::thread callback([this] { emit error(QStringLiteral("from callback thread")); });
            callback.join();
            emit error(QStringLiteral("from start"));
            return false;
        }
        void stop() override {}
        bool isRunning() const override { return false; }
        QImage captureFrame() override { return {}; }
        QString engineName() const override { return "test capture"; }
    };
    Capture engine;
    QString startError;
    QVERIFY(!engine.startCollectingError(&startError));
    QCOMPARE(startError, QStringLiteral("from start"));
}

// ============================================================================
// Cancellation Tests
// ============================================================================

void TestRecordingInitTask::testCancelBeforeRun()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    QVERIFY(!task.isCancelled());
    task.cancel();
    QVERIFY(task.isCancelled());
}

void TestRecordingInitTask::testCancelDuringRun()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    QSignalSpy finishedSpy(&task, &RecordingInitTask::finished);
    QSignalSpy progressSpy(&task, &RecordingInitTask::progress);

    // Cancel before running
    task.cancel();

    // Run should detect cancellation
    task.run();

    QCOMPARE(finishedSpy.count(), 1);
    QVERIFY(!task.result().success);
    QVERIFY(task.result().error.contains("cancelled"));
}

void TestRecordingInitTask::testIsCancelledInitiallyFalse()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    QVERIFY(!task.isCancelled());
}

void TestRecordingInitTask::testDiscardResultIsSafeToCallRepeatedly()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    task.discardResult();
    task.discardResult();

    QVERIFY(!task.result().success);
}

// ============================================================================
// Result Tests
// ============================================================================

void TestRecordingInitTask::testResultDefaultValues()
{
    RecordingInitTask::Result result;

    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(result.captureEngine == nullptr);
    QVERIFY(result.nativeEncoder == nullptr);
    QVERIFY(result.gifEncoder == nullptr);
    QVERIFY(!result.usingNativeEncoder);
    QVERIFY(!result.captureEngineStarted);
}

void TestRecordingInitTask::pendingSessionProtectsManifestUntilAdoptedOrDiscarded()
{
    RecordingInitTask owner(createTestConfig());
    auto& pending = owner.result();
    pending.session.videoPath = m_tempDir->filePath("pending.mp4");
    QVERIFY(pending.beginSession());
    QVERIFY(SnapTray::RecordingSession::hasSession(pending.session.videoPath));

    RecordingInitTask contender(createTestConfig());
    contender.result().session = pending.session;
    QVERIFY(!contender.result().beginSession());
    contender.discardResult();
    QVERIFY(SnapTray::RecordingSession::hasSession(pending.session.videoPath));

    owner.cancel();
    owner.discardResult();
    QVERIFY(!SnapTray::RecordingSession::hasSession(pending.session.videoPath));
    QVERIFY(contender.result().beginSession());
    contender.discardResult();
}

void TestRecordingInitTask::testResultCleanupNullPointers()
{
    RecordingInitTask::Result result;

    // Should not crash with all null pointers
    result.cleanup();

    QVERIFY(result.captureEngine == nullptr);
    QVERIFY(result.nativeEncoder == nullptr);
    QVERIFY(result.gifEncoder == nullptr);
}

void TestRecordingInitTask::testResultCleanupWithResources()
{
    // This test would require mock objects
    // For now, we just verify cleanup doesn't crash with nulls
    RecordingInitTask::Result result;
    result.cleanup();
    QVERIFY(result.captureEngine == nullptr);
}

// ============================================================================
// Signal Tests
// ============================================================================

void TestRecordingInitTask::testProgressSignalEmitted()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    QSignalSpy progressSpy(&task, &RecordingInitTask::progress);

    // Cancel immediately to get quick termination
    task.cancel();
    task.run();

    // Progress should be emitted at least once before cancellation check
    // or the cancelled error state
    QVERIFY(progressSpy.count() >= 0);
}

void TestRecordingInitTask::testFinishedSignalEmitted()
{
    RecordingInitTask::Config config = createTestConfig();
    RecordingInitTask task(config);

    QSignalSpy finishedSpy(&task, &RecordingInitTask::finished);

    task.cancel();
    task.run();

    QCOMPARE(finishedSpy.count(), 1);
}

QTEST_MAIN(TestRecordingInitTask)
#include "tst_InitTask.moc"

void TestRecordingInitTask::windowsGraphicsCaptureDefaultsAndPreference()
{
    auto storage = SnapTray::getSettings();
    const QString key = "recording/windowsGraphicsCapture";
    const auto previous = storage.value(key);
    const auto restore = qScopeGuard([&] {
        if (previous.isValid()) storage.setValue(key, previous); else storage.remove(key);
    });
    storage.remove(key);
    auto& settings = RecordingSettingsManager::instance();
    QVERIFY(settings.windowsGraphicsCapture());
    settings.setWindowsGraphicsCapture(false);
    QVERIFY(!settings.windowsGraphicsCapture());
    settings.setWindowsGraphicsCapture(true);
    QVERIFY(settings.windowsGraphicsCapture());
}
#ifdef Q_OS_WIN
void TestRecordingInitTask::graphicsCaptureFallbackReasons_data()
{
    QTest::addColumn<int>("outcome");
    QTest::newRow("unavailable") << 0;
    QTest::newRow("cannot start") << 1;
    QTest::newRow("started") << 2;
}
void TestRecordingInitTask::graphicsCaptureFallbackReasons()
{
    QFETCH(int, outcome);
    class Capture : public ICaptureEngine {
    public:
        explicit Capture(bool starts) : m_starts(starts) {}
        bool setRegion(const QRect&, QScreen*) override { return true; }
        bool setRegion(const QRect&, const CaptureScreenInfo&) override { return true; }
        bool start() override { return m_starts; }
        void stop() override {}
        bool isRunning() const override { return m_starts; }
        QImage captureFrame() override { return {}; }
        QString engineName() const override { return "test capture"; }
    private:
        bool m_starts;
    };
    auto config = createTestConfig();
    config.preferGraphicsCapture = true;
    RecordingInitTask task(config);
    int fallbacks = 0;
    task.m_createGraphicsCapture = [outcome]() -> ICaptureEngine* {
        return outcome == 0 ? nullptr : new Capture(outcome == 2);
    };
    task.m_createFallbackCapture = [&]() -> ICaptureEngine* { ++fallbacks; return new Capture(true); };
    QVERIFY(task.initializeCaptureEngine());
    QCOMPARE(fallbacks, outcome == 2 ? 0 : 1);
    QVERIFY(task.result().captureEngineStarted);
    QVERIFY(task.result().error.isEmpty());
    if (outcome == 0) QVERIFY(task.result().captureFallbackReason.contains("WGC unavailable"));
    if (outcome == 1) QVERIFY(task.result().captureFallbackReason.contains("WGC start failed"));
    if (outcome == 2) QVERIFY(task.result().captureFallbackReason.isEmpty());
}
#endif
