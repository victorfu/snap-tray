#include <QtTest/QtTest>
#include <QJsonDocument>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <QQuickView>
#include <QThread>
#include <QAccessible>
#include <QQuickItem>
#include <QQuickWindow>
#include <functional>

#include "IVideoEncoder.h"
#include "encoding/IntermediateQuality.h"
#include "encoding/VideoBitrate.h"
#include "qml/RecordingPreviewBackend.h"
#include "qml/RecordingProjectThumbnail.h"
#include "qml/RecordingLibraryViewModel.h"
#include "qml/LibraryModel.h"
#include "recording/DiskSpaceGuard.h"
#include "recording/WindowTimeline.h"
#include "recording/WindowTimelineSidecar.h"
#include "recording/CursorTimeline.h"
#include "settings/RecordingSettingsManager.h"
#include "qml/RecordingCursorOverlay.h"
#include "qml/VideoPlaybackItem.h"
#include "qml/RecordingAppearanceOverlay.h"
#include "qml/RecordingKeyOverlay.h"
#include "qml/RecordingOverlayItem.h"
#include "recording/KeyTimeline.h"
#include "recording/OverlayTrack.h"
#include "recording/AudioTracks.h"
#include "recording/RecordingAppearance.h"
#include "recording/RecordingProject.h"
#include "recording/RecordingSession.h"
#include "video/Mp4VideoSamples.h"
#include "video/AudioFileDecoder.h"
#include "video/IVideoFrameReader.h"
#include <QPainter>
#include "video/IVideoTranscoder.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThreadPool>
#include <QTemporaryDir>
#include <QWindow>
#include <QGuiApplication>

#include <atomic>
#include <memory>
#include <mutex>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// An export ends either handed over for saving (the preview then keeps the
// source until completeSave()) or with the preview idle again.
#define WAIT_FOR_EXPORT(backend, savedSpy, timeoutMs) \
    QTRY_VERIFY_WITH_TIMEOUT((savedSpy).count() > 0 || !(backend).isProcessing(), timeoutMs)

namespace {

constexpr int kFrameRate = 10;
constexpr int kFrameCount = 12;
constexpr int kFrameIntervalMs = 1000 / kFrameRate;
const QSize kFrameSize(64, 48);
constexpr int kAudioSampleRate = 48000;
constexpr int kAudioFramesPerVideoFrame = kAudioSampleRate / kFrameRate;
constexpr int kAudioChannels = 2;
constexpr int kAudioBytesPerSample = 2;

// With audio, only the first `audioFrameCount` video frames get audio; the
// rest are video only, as when audio capture stops before the recording does.
QString createRecording(const QString& path, qint64 firstFrameMs, const QSize& frameSize = kFrameSize,
                        bool withAudio = false, int audioFrameCount = kFrameCount)
{
    std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
    if (!encoder) {
        return QStringLiteral("No native encoder");
    }
    if (withAudio) encoder->setAudioFormat(kAudioSampleRate, kAudioChannels, kAudioBytesPerSample * 8);
    if (!encoder->start(path, frameSize, kFrameRate)) {
        return encoder->lastError();
    }
    // AAC is available on every supported macOS and Windows host; a fixture
    // that silently lost its audio track would make the audio assertions
    // meaningless.
    if (withAudio && !encoder->isAudioEnabled()) {
        encoder->abort();
        return QStringLiteral("Native encoder did not enable audio for the fixture");
    }

    QImage frame(frameSize, QImage::Format_ARGB32);
    for (int i = 0; i < kFrameCount; ++i) {
        frame.fill(i < 4 ? Qt::red : i < 8 ? Qt::green : Qt::blue);
        const qint64 before = encoder->framesWritten();
        QElapsedTimer waitTimer;
        waitTimer.start();
        // The recording encoder accepts real-time input and may initially apply
        // backpressure. Retry the same timestamp until this fixture frame lands.
        do {
            encoder->writeFrame(frame, firstFrameMs + i * kFrameIntervalMs);
            if (encoder->framesWritten() != before) {
                break;
            }
            QTest::qWait(5);
        } while (waitTimer.elapsed() < 2000);

        if (encoder->framesWritten() != before + 1) {
            return QStringLiteral("Native encoder did not accept fixture frame %1: %2")
                .arg(i).arg(encoder->lastError());
        }
        if (withAudio && encoder->isAudioEnabled() && i < audioFrameCount) {
            encoder->writeAudioSamples(
                QByteArray(kAudioFramesPerVideoFrame * kAudioChannels * kAudioBytesPerSample, '\0'),
                qint64(i) * kAudioFramesPerVideoFrame);
        }
    }

    // AVFoundation finalizes asynchronously on the main queue. Keep the encoder
    // alive and service that queue before using the MP4 or destroying the writer.
    QSignalSpy finishedSpy(encoder.get(), &IVideoEncoder::finished);
    encoder->finish();
    if (finishedSpy.isEmpty() && !finishedSpy.wait(10000)) {
        return QStringLiteral("Native encoder did not finish the fixture");
    }
    if (!finishedSpy.first().at(0).toBool()) {
        return QStringLiteral("Native encoder failed to finish: %1").arg(encoder->lastError());
    }
    if (finishedSpy.first().at(1).toString() != path || QFileInfo(path).size() <= 0) {
        return QStringLiteral("Native encoder produced no fixture file");
    }
    return {};
}

// A recording the encoder cannot compress: random pixels at quality 100,
// large enough that its average bitrate sits far above the quality-0 target
// (1280x720 @ kFrameRate: target 1,000,000 bps after the kMinBitrate floor,
// encoder budget 2,764,800 bps). Used to force the smart-save re-encode branch.
const QSize kNoiseSize(1280, 720);
constexpr int kNoiseFrameCount = 40;
constexpr quint32 kNoiseSeed = 20261003;

QString createNoiseRecording(const QString& path)
{
    std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
    if (!encoder) return QStringLiteral("No native encoder");
    encoder->setQuality(SnapTray::VideoBitrate::kMaxQuality);
    if (!encoder->start(path, kNoiseSize, kFrameRate)) return encoder->lastError();
    QRandomGenerator random(kNoiseSeed);
    QImage frame(kNoiseSize, QImage::Format_ARGB32);
    for (int i = 0; i < kNoiseFrameCount; ++i) {
        auto* pixels = reinterpret_cast<quint32*>(frame.bits());
        const qsizetype count = qsizetype(frame.width()) * frame.height();
        for (qsizetype p = 0; p < count; ++p) pixels[p] = 0xFF000000u | (random.generate() & 0x00FFFFFFu);
        const qint64 before = encoder->framesWritten();
        QElapsedTimer waitTimer;
        waitTimer.start();
        do {
            encoder->writeFrame(frame, i * kFrameIntervalMs);
            if (encoder->framesWritten() != before) break;
            QTest::qWait(5);
        } while (waitTimer.elapsed() < 2000);
        if (encoder->framesWritten() != before + 1) return QStringLiteral("noise frame %1 rejected").arg(i);
    }
    QSignalSpy finishedSpy(encoder.get(), &IVideoEncoder::finished);
    encoder->finish();
    if (finishedSpy.isEmpty() && !finishedSpy.wait(10000)) return QStringLiteral("noise fixture did not finish");
    return finishedSpy.first().at(0).toBool() ? QString() : encoder->lastError();
}

bool isRed(const QColor& color)
{
    return color.red() > 180 && color.green() < 60 && color.blue() < 60;
}

bool isGreen(const QColor& color)
{
    return color.green() > 180 && color.red() < 60 && color.blue() < 60;
}

bool isBlue(const QColor& color)
{
    return color.blue() > 180 && color.red() < 60 && color.green() < 60;
}

// A transcoder whose transcode() misreports its result, so the backend's own
// output validation is the only thing standing between it and source deletion.
// probe() is the real native probe.
enum class FakeTranscodeOutcome {
    SilentOutputClaimsAudio,  // success, audioCopied, output has no audio track
    AudioNotCopied,           // success, real output with audio, audioCopied=false
    MissingOutput,            // success, audioCopied, nothing written
    WaitForCancel,            // reports progress until the callback cancels
    VideoOnlyRange,           // success, silent output, audioCopied=false: the range lies past the source audio
    IgnoresCrop,              // success, audioCopied, output is the uncropped source
    Real,                     // the native transcoder
};

constexpr int kFakeCancelWaitMs = 10000;
constexpr int kFakeCancelPollMs = 5;

struct FakeTranscodeLog {
    std::mutex mutex;
    int calls = 0;
    VideoTranscodeRequest lastRequest;
    std::atomic_bool started{false};
    std::atomic_bool cancelObserved{false};
    std::atomic_bool finished{false};
};

class FakeTranscoder : public IVideoTranscoder
{
public:
    FakeTranscoder(FakeTranscodeOutcome outcome, QString silentFixturePath,
                   std::shared_ptr<FakeTranscodeLog> log)
        : m_outcome(outcome)
        , m_silentFixturePath(std::move(silentFixturePath))
        , m_log(std::move(log))
        , m_real(IVideoTranscoder::create())
    {
    }

    VideoTranscodeResult transcode(const VideoTranscodeRequest& request,
                                   const ProgressCallback& progress) override
    {
        {
            std::lock_guard<std::mutex> lock(m_log->mutex);
            ++m_log->calls;
            m_log->lastRequest = request;
        }
        m_log->started.store(true);
        const auto finished = qScopeGuard([this]() { m_log->finished.store(true); });
        VideoTranscodeResult result;
        switch (m_outcome) {
        case FakeTranscodeOutcome::SilentOutputClaimsAudio:
            result.success = QFile::copy(m_silentFixturePath, request.outputPath);
            result.audioCopied = true;
            break;
        case FakeTranscodeOutcome::AudioNotCopied:
            result = m_real->transcode(request, progress);
            result.audioCopied = false;
            break;
        case FakeTranscodeOutcome::MissingOutput:
            result.success = true;
            result.audioCopied = true;
            break;
        case FakeTranscodeOutcome::WaitForCancel: {
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < kFakeCancelWaitMs) {
                if (!progress(0)) {
                    m_log->cancelObserved.store(true);
                    break;
                }
                QThread::msleep(kFakeCancelPollMs);
            }
            result.errorMessage = QStringLiteral("cancelled");
            break;
        }
        case FakeTranscodeOutcome::VideoOnlyRange:
            result.success = QFile::copy(m_silentFixturePath, request.outputPath);
            result.audioCopied = false;
            break;
        case FakeTranscodeOutcome::IgnoresCrop:
            result.success = QFile::copy(request.inputPath, request.outputPath);
            result.audioCopied = true;
            break;
        case FakeTranscodeOutcome::Real:
            result = m_real->transcode(request, progress);
            break;
        }
        return result;
    }

    VideoFileProbe probe(const QString& filePath) override { return m_real->probe(filePath); }

private:
    FakeTranscodeOutcome m_outcome;
    QString m_silentFixturePath;
    std::shared_ptr<FakeTranscodeLog> m_log;
    std::unique_ptr<IVideoTranscoder> m_real;
};

// Pointer fixture (#160): a 10x10 magenta pointer, hotspot at its corner, at
// (40,30) until 500 ms, then at (100,70).
const QColor kPointerColor(255, 0, 255);
constexpr int kPointerSide = 10;

bool writePointerSidecar(const QString& videoPath, const QSize& frameSize)
{
    SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(videoPath));
    SnapTray::CursorTimelineInfo info;
    info.frameSize = frameSize;
    info.shapesAvailable = true;
    if (!writer.open(info)) return false;
    QImage shape(kPointerSide, kPointerSide, QImage::Format_ARGB32_Premultiplied);
    shape.fill(kPointerColor);
    writer.addShape({1, QPoint(0, 0), shape});
    writer.addSample({0, QPoint(40, 30), true, 1});
    writer.addSample({500, QPoint(100, 70), true, 1});
    return writer.finish();
}

// Top-left of the magenta block, or (-1,-1).
QPoint pointerTopLeft(const QImage& image)
{
    QRect found;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.red() > 170 && c.blue() > 170 && c.green() < 100) found |= QRect(x, y, 1, 1);
        }
    }
    return found.isEmpty() ? QPoint(-1, -1) : found.topLeft();
}

// The frame of an animated image shown at `ms`.
QImage animationFrameAt(const QString& path, qint64 ms)
{
    QImageReader reader(path);
    qint64 start = 0;
    QImage frame;
    while (reader.canRead()) {
        frame = reader.read();
        const int delay = reader.nextImageDelay();
        if (ms < start + qMax(delay, 1)) return frame;
        start += qMax(delay, 1);
    }
    return frame;
}

QStringList partFiles(const QString& directoryPath)
{
    return QDir(directoryPath).entryList(QStringList(QStringLiteral("*.part-*")), QDir::Files);
}

// The destructor runs after the worker has queued its completion callback.
// Waiting on this semaphore without pumping GUI events exposes the commit race.
constexpr int kExportGateTimeoutMs = 5000;

struct ExportGate {
    QSemaphore probeEntered;
    QSemaphore resumeProbe;
    QSemaphore workerFinished;
    std::atomic_bool firstProbe{true};
    std::atomic_bool timedOut{false};
    bool blockProbe = false;
    bool failTranscode = false;
};

class GatedTranscoder : public IVideoTranscoder
{
public:
    explicit GatedTranscoder(std::shared_ptr<ExportGate> gate) : m_gate(std::move(gate)) {}
    ~GatedTranscoder() override { m_gate->workerFinished.release(); }
    VideoFileProbe probe(const QString&) override
    {
        if (m_gate->blockProbe && m_gate->firstProbe.exchange(false)) {
            m_gate->probeEntered.release();
            if (!m_gate->resumeProbe.tryAcquire(1, kExportGateTimeoutMs)) m_gate->timedOut.store(true);
        }
        VideoFileProbe result;
        result.valid = true;
        result.videoSize = QSize(160, 120);
        result.durationMs = 1000;
        result.frameRate = 10;
        result.videoCodec = QString::fromLatin1(m_gate->failTranscode ? kVideoCodecHevc : kVideoCodecH264);
        return result;
    }
    VideoTranscodeResult transcode(const VideoTranscodeRequest& request, const ProgressCallback&) override
    {
        VideoTranscodeResult result;
        if (m_gate->failTranscode) result.errorMessage = QStringLiteral("injected failure");
        else result.success = QFile::copy(request.inputPath, request.outputPath);
        return result;
    }
private:
    std::shared_ptr<ExportGate> m_gate;
};

// The same, for a system whose MP4 export can change size and frame rate.
class OptionsGatedTranscoder : public GatedTranscoder
{
public:
    using GatedTranscoder::GatedTranscoder;
    bool supportsOutputOptions() const override { return true; }
};

} // namespace

class tst_RecordingPreviewExport : public QObject
{
    Q_OBJECT

private slots:
    void shapesMapThroughZoomAndRenderInPreview();
    void pausedShapeUsesDisplayedFrame();
    void shapesAndLoopReachEveryOutput_data();
    void shapesAndLoopReachEveryOutput();
    void closeWhileAudioPending_data();
    void closeWhileAudioPending();
    void legacyMixedAudioPreparesSpeedPreview();
    void importedAudioSurvivesSourceRemovalAndProjectReopen();
    void closeOutcomes_data();
    void closeOutcomes();
    void previewWindowKeepsNativeCaption();
    void animatedOptionsReachOutputAndStayIndependent();
    void saveAnimation_data();
    void saveAnimation();
    void saveCroppedAnimation_data();
    void saveCroppedAnimation();
    void saveCroppedAnimationExceedsBounds_data();
    void saveCroppedAnimationExceedsBounds();
    void failedExportPreservesOriginal_data();
    void failedExportPreservesOriginal();
    void saveMp4Edits_data();
    void saveMp4Edits();
    void saveMp4EditsUseOutputQuality_data();
    void saveMp4EditsUseOutputQuality();
    void smartSaveMovesLowBitrateRecording();
    void smartSaveReencodesHighBitrateRecording();
    void smartSaveMovesUnprobeableRecording_data();
    void smartSaveMovesUnprobeableRecording();
    void smartSaveMovesRecordingNotRecordedAsIntermediate();
    void failedSmartSaveReencodeSavesOriginal();
    void cancelExportKeepsSource();
    void cancelBeforeGuiCommit_data();
    void cancelBeforeGuiCommit();
    void videoOnlyExportAcceptedWhenRangeHasNoSourceAudio();
    void invalidTranscodeKeepsSourceAndRetries_data();
    void invalidTranscodeKeepsSourceAndRetries();
    void destroyWhileExportingKeepsSource_data();
    void destroyWhileExportingKeepsSource();
    void cancelAnimationKeepsSource_data();
    void cancelAnimationKeepsSource();
    void saveOutcomeKeepsRecordingUntilCommitted_data();
    void saveOutcomeKeepsRecordingUntilCommitted();
    void closeDuringExportAsks();
    void smartSaveWithoutRoomSavesAsRecorded();
    void savingOverTheSourceKeepsTheSavedFile();
    void pointerMatchesAcrossPreviewAndOutputs_data();
    void pointerMatchesAcrossPreviewAndOutputs();
    void pointerEffectsOnlyReencodeWhenDrawn();
    void advancedPointerEffectsMatchAcrossPreviewAndOutputs_data();
    void mp4OptionsReachTheOutput();
    void exportSizeIsTheSavedSize();
    void projectThumbnailShowsTheMiddle();
    void projectThumbnailAppliesSavedMask();
    void projectThumbnailGeometryAndTiming_data();
    void projectThumbnailGeometryAndTiming();
    void projectThumbnailFailureAndLegacyRefresh();
    void mp4OptionsMatchingTheSourceKeepTheFastPath();
    void sourceProbeNeverBlocksTheGuiThread();
#ifdef Q_OS_WIN
    void sourceRateIncludesVariableRateBursts();
    void sourceRatePrefersCaptureSession();
#endif
    void estimateCountsTheKeptParts();
    void saveBeforeTheProbeDecidesTheRoomAfterIt();
    void mp4OptionsTurnAnUneditedSaveIntoAnExport_data();
    void mp4OptionsTurnAnUneditedSaveIntoAnExport();
    void appearanceMatchesAcrossPreviewAndOutputs_data();
    void appearanceMatchesAcrossPreviewAndOutputs();
    void blurredBackgroundNeverShowsMaskedContent();
    void cutsAndSpeedReachEveryFormat_data();
    void cutsAndSpeedReachEveryFormat();
    void cutsRefusedWhereMp4CannotJoin();
    void keyHintsMatchAcrossPreviewAndOutputs_data();
    void keyHintsMatchAcrossPreviewAndOutputs();
    void keysBeforeTheTrimStayOut();
    void overlaysMatchAcrossPreviewAndOutputs_data();
    void overlaysMatchAcrossPreviewAndOutputs();
    void separateTracksAreMixedOnlyWhenChanged();
    void projectsKeepTheRecordingAndItsEdits();
    void advancedPointerEffectsMatchAcrossPreviewAndOutputs();
    void pointerMovesOverAStillPicture();
    void zoomMatchesAcrossPreviewAndOutputs_data();
    void zoomMatchesAcrossPreviewAndOutputs();

private:
    [[nodiscard]] static auto trackTranscodes(std::shared_ptr<FakeTranscodeLog> log, int quality)
    {
        auto restore = qScopeGuard([factory = RecordingPreviewBackend::transcoderFactoryOverride(),
                                    previous = RecordingPreviewBackend::outputQualityOverride()] {
            RecordingPreviewBackend::transcoderFactoryOverride() = factory;
            RecordingPreviewBackend::outputQualityOverride() = previous;
        });
        RecordingPreviewBackend::transcoderFactoryOverride() = [log] {
            return std::make_unique<FakeTranscoder>(FakeTranscodeOutcome::Real, QString(), log);
        };
        RecordingPreviewBackend::outputQualityOverride() = [quality] { return quality; };
        return restore;
    }
};

void tst_RecordingPreviewExport::animatedOptionsReachOutputAndStayIndependent()
{
    auto& settings = RecordingSettingsManager::instance();
    const auto gif = settings.animatedExportOptions(false);
    const auto webp = settings.animatedExportOptions(true);
    auto restore = qScopeGuard([&] {
        settings.setAnimatedExportOptions(false, gif);
        settings.setAnimatedExportOptions(true, webp);
    });
    settings.setAnimatedExportOptions(false, {});
    settings.setAnimatedExportOptions(true, {});
    QTemporaryDir dir;
    const QSize source(160, 120);
    const QString input = dir.filePath("recording.mp4");
    QVERIFY(createRecording(input, 0, source).isEmpty());
    for (int format : {int(RecordingPreviewBackend::GIF), int(RecordingPreviewBackend::WebP)}) {
        RecordingPreviewBackend backend(input);
        backend.updateVideoSize(source);
        backend.updateDuration(1200);
        backend.setSelectedFormat(format);
        backend.setAppearanceEnabled(false);
        QCOMPARE(backend.animatedOptions().value("resolution").toInt(), 0);
        backend.setAnimatedOption("resolution", 5);
        backend.setAnimatedOption("width", 80);
        backend.setAnimatedOption("fps", 15); // Source is 10; must not upsample.
        backend.setAnimatedOption("quality", 1);
        backend.setAnimatedOption("loop", false);
        QCOMPARE(backend.exportSize(), QSize(80, 60));
        RecordingPreviewBackend reopened(input);
        reopened.setSelectedFormat(format);
        QCOMPARE(reopened.animatedOptions(), backend.animatedOptions());
        QSignalSpy saved(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, saved, 20000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QCOMPARE(saved.count(), 1);
        QCOMPARE(saved.first().at(1).toSize(), QSize(80, 60));
        QImageReader reader(saved.first().at(0).toString());
        QVERIFY(reader.canRead());
        QCOMPARE(reader.size(), QSize(80, 60));
        QCOMPARE(reader.loopCount(), 0);
        QVERIFY(reader.imageCount() <= 12);
        qint64 duration = 0;
        for (int i = 0; i < reader.imageCount(); ++i) {
            QVERIFY(!reader.read().isNull());
            duration += reader.nextImageDelay();
        }
        QVERIFY(qAbs(duration - 1200) <= 100);
        QVERIFY(backend.animatedSizeText().contains("Exported file:"));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        QVERIFY(QFile::exists(input));
    }
}

void tst_RecordingPreviewExport::saveAnimation_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<qint64>("firstFrameMs");
    QTest::addColumn<bool>("trimmed");

    QTest::newRow("gif-zero-start") << int(RecordingPreviewBackend::GIF) << qint64(0) << false;
    QTest::newRow("webp-zero-start") << int(RecordingPreviewBackend::WebP) << qint64(0) << false;
    QTest::newRow("gif-delayed-start") << int(RecordingPreviewBackend::GIF) << qint64(100) << false;
    QTest::newRow("webp-delayed-start") << int(RecordingPreviewBackend::WebP) << qint64(100) << false;
    QTest::newRow("gif-trimmed") << int(RecordingPreviewBackend::GIF) << qint64(100) << true;
    QTest::newRow("webp-trimmed") << int(RecordingPreviewBackend::WebP) << qint64(100) << true;
}

void tst_RecordingPreviewExport::saveAnimation()
{
    QFETCH(int, format);
    QFETCH(qint64, firstFrameMs);
    QFETCH(bool, trimmed);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, firstFrameMs);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    SnapTray::WindowTimeline timeline;
    timeline.setFrameSize(kFrameSize);
    QVERIFY(SnapTray::WindowTimelineSidecar::write(inputPath, timeline));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    if (trimmed) {
        backend.updateDuration(firstFrameMs + kFrameCount * kFrameIntervalMs);
        backend.setTrimStart(firstFrameMs + 4 * kFrameIntervalMs);
        backend.setTrimEnd(firstFrameMs + 11 * kFrameIntervalMs);
        QVERIFY(backend.hasTrim());
    }
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    // Animated exports can be cancelled like MP4 (see cancelAnimationKeepsSource).
    QVERIFY(backend.canCancelExport());
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QCOMPARE(backend.selectedFormat(), format);
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    // Handed over for saving: the source stays until the save is committed.
    QVERIFY(backend.isProcessing());
    QVERIFY(!backend.canCancelExport());
    QVERIFY(QFileInfo::exists(inputPath));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QVERIFY(!backend.isProcessing());

    const QString outputPath = savedSpy.first().at(0).toString();
    // Uncropped: no output size, so the filename keeps the recording's size.
    QCOMPARE(savedSpy.first().at(1).toSize(), QSize());
    const QByteArray expectedFormat = format == RecordingPreviewBackend::GIF ? "gif" : "webp";
    QCOMPARE(QFileInfo(outputPath).absolutePath(), directory.path());
    QCOMPARE(QFileInfo(outputPath).suffix().toLatin1(), expectedFormat);
    QVERIFY(QFileInfo(outputPath).size() > 0);
    QVERIFY(!QFileInfo::exists(inputPath));

    // Decode the saved animation, so success cannot be satisfied by an empty
    // container, one repeated still frame, or a conversion that loses its tail.
    QImageReader reader(outputPath);
    QVERIFY2(reader.canRead(), qPrintable(reader.errorString()));
    QCOMPARE(reader.format(), expectedFormat);
    QVERIFY(reader.supportsAnimation());
    QVERIFY(reader.imageCount() > 1);

    QColor firstColor;
    QColor lastColor;
    bool sawGreen = false;
    qint64 animationDurationMs = 0;
    for (int i = 0; i < reader.imageCount(); ++i) {
        const QImage frame = reader.read();
        QVERIFY2(!frame.isNull(), qPrintable(reader.errorString()));
        QCOMPARE(frame.size(), kFrameSize);
        animationDurationMs += reader.nextImageDelay();
        const QColor color = frame.pixelColor(frame.rect().center());
        if (i == 0) {
            firstColor = color;
        }
        lastColor = color;
        sawGreen = sawGreen || isGreen(color);
        if (trimmed) {
            QVERIFY2(!isRed(color), "The animation includes frames before the selected trim range");
        }
    }
    QVERIFY2(trimmed ? isGreen(firstColor) : isRed(firstColor),
             qPrintable(QStringLiteral("Unexpected first frame: %1").arg(firstColor.name())));
    QVERIFY(sawGreen);
    QVERIFY2(isBlue(lastColor),
             qPrintable(QStringLiteral("Unexpected last frame: %1").arg(lastColor.name())));
    const qint64 expectedDurationMs = trimmed
        ? 7 * kFrameIntervalMs
        : firstFrameMs + kFrameCount * kFrameIntervalMs;
    // Preserve the selected source timeline, including time before a delayed
    // first frame. Allow one sampling interval and GIF centisecond rounding.
    const qint64 durationToleranceMs = kFrameIntervalMs + (format == RecordingPreviewBackend::GIF ? 10 : 0);
    QVERIFY2(qAbs(animationDurationMs - expectedDurationMs) <= durationToleranceMs,
             qPrintable(QStringLiteral("Animation duration %1 ms differs from expected %2 ms")
                            .arg(animationDurationMs).arg(expectedDurationMs)));
    QVERIFY(QDir(directory.path()).entryList(QStringList(QStringLiteral("*.part-*")), QDir::Files).isEmpty());
    // The source recording and its sidecar are replaced by the export.
    QVERIFY(!QFile::exists(SnapTray::WindowTimelineSidecar::pathFor(inputPath)));
}

void tst_RecordingPreviewExport::failedExportPreservesOriginal_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("gif") << int(RecordingPreviewBackend::GIF);
    QTest::newRow("webp") << int(RecordingPreviewBackend::WebP);
}

void tst_RecordingPreviewExport::failedExportPreservesOriginal()
{
    QFETCH(int, format);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("invalid.mp4"));
    const QByteArray originalBytes("Incomplete recording data");
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::WriteOnly));
    QCOMPARE(input.write(originalBytes), originalBytes.size());
    input.close();

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
    QVERIFY(!backend.errorMessage().isEmpty());
    QCOMPARE(savedSpy.count(), 0);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), originalBytes);
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), QStringList(QStringLiteral("invalid.mp4")));
}

void tst_RecordingPreviewExport::saveCroppedAnimation_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("gif") << int(RecordingPreviewBackend::GIF);
    QTest::newRow("webp") << int(RecordingPreviewBackend::WebP);
}

void tst_RecordingPreviewExport::saveCroppedAnimation()
{
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QRect crop(32, 24, 96, 72);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.setCropRect(crop);
    QCOMPARE(backend.cropRect(), crop);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    // The filename's {w}x{h} must describe the cropped output.
    QCOMPARE(savedSpy.first().at(1).toSize(), crop.size());

    QImageReader reader(savedSpy.first().at(0).toString());
    QVERIFY2(reader.canRead(), qPrintable(reader.errorString()));
    const QImage first = reader.read();
    QCOMPARE(first.size(), crop.size());
    QVERIFY(isRed(first.pixelColor(first.rect().center())));
    QVERIFY(QDir(directory.path()).entryList(QStringList(QStringLiteral("*.part-*")), QDir::Files).isEmpty());
}

void tst_RecordingPreviewExport::saveCroppedAnimationExceedsBounds_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("gif") << int(RecordingPreviewBackend::GIF);
    QTest::newRow("webp") << int(RecordingPreviewBackend::WebP);
}

void tst_RecordingPreviewExport::saveCroppedAnimationExceedsBounds()
{
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QSize reportedSize(200, 150);  // Larger than actual
    const QRect crop(80, 60, 96, 72);   // Valid for reported size, exceeds actual

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    // Report larger size than actual video
    backend.updateVideoSize(reportedSize);
    // Set crop that exceeds actual frame bounds
    backend.setCropRect(crop);
    QCOMPARE(backend.cropRect(), crop);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
    // Should have failed due to crop exceeding frame bounds
    QVERIFY(!backend.errorMessage().isEmpty());
    QCOMPARE(savedSpy.count(), 0);
    // Source file should still exist (not deleted)
    QVERIFY(QFileInfo::exists(inputPath));
    // No partial files should remain
    QVERIFY(QDir(directory.path()).entryList(QStringList(QStringLiteral("*.part-*")), QDir::Files).isEmpty());
}

void tst_RecordingPreviewExport::saveMp4Edits_data()
{
    QTest::addColumn<bool>("trim");
    QTest::addColumn<bool>("crop");
    QTest::addColumn<bool>("withAudio");
    QTest::addColumn<int>("audioFrameCount");
    QTest::addColumn<bool>("expectOutputAudio");
    QTest::newRow("trim-with-audio") << true << false << true << kFrameCount << true;
    QTest::newRow("crop-with-audio") << false << true << true << kFrameCount << true;
    QTest::newRow("trim-and-crop-silent") << true << true << false << kFrameCount << false;
    // Audio stops at 200 ms; the trim (400 ms on) lies entirely past it, so
    // the export is video only, like the source is there.
    QTest::newRow("trim-after-audio-end") << true << false << true << 2 << false;
}

void tst_RecordingPreviewExport::saveMp4Edits()
{
    QFETCH(bool, trim);
    QFETCH(bool, crop);
    QFETCH(bool, withAudio);
    QFETCH(int, audioFrameCount);
    QFETCH(bool, expectOutputAudio);
    const QSize sourceSize(160, 120);
    const QRect cropRect(32, 24, 96, 72);
    const qint64 trimStartMs = 4 * kFrameIntervalMs;
    const qint64 trimEndMs = 10 * kFrameIntervalMs;

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize, withAudio, audioFrameCount);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    SnapTray::WindowTimeline timeline;
    timeline.setFrameSize(sourceSize);
    QVERIFY(SnapTray::WindowTimelineSidecar::write(inputPath, timeline));

    auto transcoder = IVideoTranscoder::create();
    QVERIFY(transcoder);
    const VideoFileProbe sourceProbe = transcoder->probe(inputPath);
    QCOMPARE(sourceProbe.hasAudio, withAudio);
    if (withAudio && audioFrameCount < kFrameCount) {
        // The fixture's audio really ends before the trimmed range starts.
        QVERIFY2(sourceProbe.audioEndMs >= 0 && sourceProbe.audioEndMs < trimStartMs,
                 qPrintable(QString::number(sourceProbe.audioEndMs)));
    }

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (trim) {
        backend.setTrimStart(trimStartMs);
        backend.setTrimEnd(trimEndMs);
    }
    if (crop) {
        backend.setCropRect(cropRect);
    }

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    QVERIFY(backend.isProcessing());
    // A second save while the export runs must not start another export.
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(backend.processProgress(), 100);
    QVERIFY(QFileInfo::exists(inputPath));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);

    const QString outputPath = savedSpy.first().at(0).toString();
    QCOMPARE(savedSpy.first().at(1).toSize(), crop ? cropRect.size() : QSize());
    QCOMPARE(QFileInfo(outputPath).suffix(), QStringLiteral("mp4"));
    QCOMPARE(QFileInfo(outputPath).absolutePath(), directory.path());
    QVERIFY(!QFileInfo::exists(inputPath));
    const VideoFileProbe probe = transcoder->probe(outputPath);
    QVERIFY(probe.valid);
    QCOMPARE(probe.videoSize, crop ? cropRect.size() : sourceSize);
    QCOMPARE(probe.hasAudio, expectOutputAudio);
    if (trim) {
        QVERIFY2(qAbs(probe.durationMs - (trimEndMs - trimStartMs)) <= 2 * kFrameIntervalMs,
                 qPrintable(QString::number(probe.durationMs)));
    }
    QVERIFY(partFiles(directory.path()).isEmpty());
    // Only the promoted output remains.
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), QStringList(QFileInfo(outputPath).fileName()));
}

// A transcoder that returns success with audioCopied=false and a silent
// output is right when the selected range starts after the source audio
// ends. The backend's own validation must accept that instead of treating
// it as lost audio, or the tail of such a recording can never be exported.
void tst_RecordingPreviewExport::videoOnlyExportAcceptedWhenRangeHasNoSourceAudio()
{
    const QSize sourceSize(160, 120);
    const qint64 trimStartMs = 4 * kFrameIntervalMs;

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    // Audio for the first two frames (200 ms) of a 1.2 s recording.
    QString fixtureError = createRecording(inputPath, 0, sourceSize, true, 2);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    QTemporaryDir fixtureDirectory;
    QVERIFY(fixtureDirectory.isValid());
    const QString silentPath = fixtureDirectory.filePath(QStringLiteral("silent.mp4"));
    fixtureError = createRecording(silentPath, 0, sourceSize, false);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    auto realTranscoder = IVideoTranscoder::create();
    QVERIFY(realTranscoder);
    const VideoFileProbe sourceProbe = realTranscoder->probe(inputPath);
    QVERIFY(sourceProbe.valid);
    QVERIFY(sourceProbe.hasAudio);
    QVERIFY2(sourceProbe.audioEndMs >= 0 && sourceProbe.audioEndMs < trimStartMs,
             qPrintable(QString::number(sourceProbe.audioEndMs)));

    auto restoreFactory = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [silentPath, log]() {
        return std::unique_ptr<IVideoTranscoder>(
            new FakeTranscoder(FakeTranscodeOutcome::VideoOnlyRange, silentPath, log));
    };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setTrimStart(trimStartMs);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->calls, 1);
        QCOMPARE(log->lastRequest.startMs, trimStartMs);
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QVERIFY(!QFileInfo::exists(inputPath));
    const VideoFileProbe outputProbe = realTranscoder->probe(savedSpy.first().at(0).toString());
    QVERIFY(outputProbe.valid);
    QVERIFY(!outputProbe.hasAudio);
    QVERIFY(partFiles(directory.path()).isEmpty());
}

void tst_RecordingPreviewExport::invalidTranscodeKeepsSourceAndRetries_data()
{
    QTest::addColumn<int>("outcome");
    QTest::newRow("silent-output-claims-audio") << int(FakeTranscodeOutcome::SilentOutputClaimsAudio);
    // Right audio, wrong picture: the crop was not applied.
    QTest::newRow("ignores-crop") << int(FakeTranscodeOutcome::IgnoresCrop);
    QTest::newRow("audio-not-copied") << int(FakeTranscodeOutcome::AudioNotCopied);
    QTest::newRow("missing-output") << int(FakeTranscodeOutcome::MissingOutput);
}

void tst_RecordingPreviewExport::invalidTranscodeKeepsSourceAndRetries()
{
    QFETCH(int, outcome);
    const QSize sourceSize(160, 120);
    const QRect cropRect(32, 24, 96, 72);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    QString fixtureError = createRecording(inputPath, 0, sourceSize, true);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = input.readAll();
    input.close();

    QTemporaryDir fixtureDirectory;
    QVERIFY(fixtureDirectory.isValid());
    const QString silentPath = fixtureDirectory.filePath(QStringLiteral("silent.mp4"));
    fixtureError = createRecording(silentPath, 0, cropRect.size(), false);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    auto realTranscoder = IVideoTranscoder::create();
    QVERIFY(realTranscoder);
    QVERIFY(realTranscoder->probe(inputPath).hasAudio);
    QVERIFY(realTranscoder->probe(silentPath).valid);
    QVERIFY(!realTranscoder->probe(silentPath).hasAudio);

    auto restoreFactory = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    const auto fakeOutcome = static_cast<FakeTranscodeOutcome>(outcome);
    RecordingPreviewBackend::transcoderFactoryOverride() = [fakeOutcome, silentPath, log]() {
        return std::unique_ptr<IVideoTranscoder>(new FakeTranscoder(fakeOutcome, silentPath, log));
    };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setCropRect(cropRect);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->calls, 1);
        QCOMPARE(log->lastRequest.inputPath, inputPath);
        QCOMPARE(log->lastRequest.cropRect, cropRect);
        QCOMPARE(log->lastRequest.startMs, qint64(0));
        QCOMPARE(log->lastRequest.endMs, qint64(-1));
        QVERIFY2(log->lastRequest.outputPath.contains(QStringLiteral(".part-")),
                 qPrintable(log->lastRequest.outputPath));
    }
    // The user sees a translated summary; the English diagnostics go to the log.
    QCOMPARE(backend.errorMessage(),
             RecordingPreviewBackend::tr("Export failed; the original recording was kept."));
    QCOMPARE(savedSpy.count(), 0);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), originalBytes);
    input.close();
    QVERIFY(partFiles(directory.path()).isEmpty());
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), QStringList(QStringLiteral("recording.mp4")));

    // The failure leaves the export retryable with the real transcoder.
    RecordingPreviewBackend::transcoderFactoryOverride() = {};
    QVERIFY(backend.canRetrySave());
    backend.clearError();
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(closedSpy.count(), 0);
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QCOMPARE(closedSpy.count(), 1);
    QVERIFY(!QFileInfo::exists(inputPath));
    const VideoFileProbe probe = realTranscoder->probe(savedSpy.first().at(0).toString());
    QVERIFY(probe.valid);
    QCOMPARE(probe.videoSize, cropRect.size());
    QVERIFY(probe.hasAudio);
    QVERIFY(partFiles(directory.path()).isEmpty());
}

void tst_RecordingPreviewExport::destroyWhileExportingKeepsSource_data()
{
    QTest::addColumn<int>("outcome");
    // Destroyed mid-transcode: the cancel token must stop the worker.
    QTest::newRow("during-transcode") << int(FakeTranscodeOutcome::WaitForCancel);
    // Destroyed after the output was promoted: the queued completion must
    // drop the output instead of touching the backend or deleting the source.
    QTest::newRow("after-promotion") << int(FakeTranscodeOutcome::Real);
}

void tst_RecordingPreviewExport::destroyWhileExportingKeepsSource()
{
    QFETCH(int, outcome);
    const auto fakeOutcome = static_cast<FakeTranscodeOutcome>(outcome);
    const QSize sourceSize(160, 120);
    const QRect cropRect(32, 24, 96, 72);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize, true);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = input.readAll();
    input.close();

    auto restoreFactory = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [fakeOutcome, log]() {
        return std::unique_ptr<IVideoTranscoder>(new FakeTranscoder(fakeOutcome, QString(), log));
    };

    auto backend = std::make_unique<RecordingPreviewBackend>(inputPath);
    backend->setSelectedFormat(RecordingPreviewBackend::MP4);
    backend->updateVideoSize(sourceSize);
    backend->updateDuration(kFrameCount * kFrameIntervalMs);
    backend->setCropRect(cropRect);
    QSignalSpy savedSpy(backend.get(), &RecordingPreviewBackend::saveRequested);
    backend->save();
    QVERIFY(backend->isProcessing());

    // Wait without spinning the event loop, so the worker's queued completion
    // cannot reach the backend before it is destroyed.
    const auto waitFor = [](const std::function<bool()>& condition) {
        QElapsedTimer timer;
        timer.start();
        while (!condition() && timer.elapsed() < kFakeCancelWaitMs) {
            QThread::msleep(kFakeCancelPollMs);
        }
        return condition();
    };
    const QString directoryPath = directory.path();
    if (fakeOutcome == FakeTranscodeOutcome::Real) {
        // The promoted output exists only after validation passed, so the
        // destructor's cancel can no longer reach the worker; only the queued
        // completion's QPointer check stands between it and the source.
        QVERIFY(waitFor([log]() { return log->finished.load(); }));
        QVERIFY(waitFor([directoryPath]() {
            const QStringList edited = QDir(directoryPath).entryList(
                QStringList(QStringLiteral("recording_edited_*.mp4")), QDir::Files);
            return !edited.isEmpty() && partFiles(directoryPath).isEmpty();
        }));
    } else {
        QVERIFY(waitFor([log]() { return log->started.load(); }));
    }

    backend.reset();
    QVERIFY(waitFor([log]() { return log->finished.load(); }));
    if (fakeOutcome == FakeTranscodeOutcome::WaitForCancel) {
        QVERIFY(log->cancelObserved.load());
    }

    QTRY_COMPARE_WITH_TIMEOUT(QDir(directory.path()).entryList(QDir::Files),
                              QStringList(QStringLiteral("recording.mp4")), 20000);
    QCOMPARE(savedSpy.count(), 0);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), originalBytes);
}

void tst_RecordingPreviewExport::saveMp4EditsUseOutputQuality_data()
{
    QTest::addColumn<bool>("trim");
    QTest::addColumn<bool>("crop");
    QTest::addColumn<int>("quality");
    QTest::newRow("trim-only low") << true << false << 0;
    QTest::newRow("trim-only high") << true << false << 100;
    QTest::newRow("crop-only low") << false << true << 0;
    QTest::newRow("crop-only high") << false << true << 100;
    QTest::newRow("trim+crop mid") << true << true << 55;
}

void tst_RecordingPreviewExport::saveMp4EditsUseOutputQuality()
{
    QFETCH(bool, trim);
    QFETCH(bool, crop);
    QFETCH(int, quality);
    const QSize sourceSize(160, 120);
    const QRect cropRect(32, 24, 96, 72);
    const qint64 trimStartMs = 300;

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize, false);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    const auto log = std::make_shared<FakeTranscodeLog>();
    auto restore = trackTranscodes(log, quality);

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (trim) backend.setTrimStart(trimStartMs);
    if (crop) backend.setCropRect(cropRect);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QSize outputSize = crop ? cropRect.size() : sourceSize;
    const int expectedBitrate = SnapTray::IntermediateQuality::outputBitrateFor(outputSize, kFrameRate, quality);
    std::lock_guard<std::mutex> lock(log->mutex);
    QCOMPARE(log->calls, 1);
    QCOMPARE(log->lastRequest.videoBitrate, expectedBitrate);
    QVERIFY(log->lastRequest.videoBitrate > 0);
}

void tst_RecordingPreviewExport::smartSaveMovesLowBitrateRecording()
{
    // Solid-colour frames compress far below any target: the file is moved as is.
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize, true);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    const auto log = std::make_shared<FakeTranscodeLog>();
    auto restore = trackTranscodes(log, 0);

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QTRY_COMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
    QCOMPARE(savedSpy.first().at(1).toSize(), QSize());
    QCOMPARE(closedSpy.count(), 0);
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QCOMPARE(closedSpy.count(), 1);
    QVERIFY(QFileInfo::exists(inputPath)); // the consumer of saveRequested moves it
    std::lock_guard<std::mutex> lock(log->mutex);
    QCOMPARE(log->calls, 0);
}

void tst_RecordingPreviewExport::smartSaveMovesUnprobeableRecording_data()
{
    QTest::addColumn<bool>("resize");
    QTest::newRow("original") << false;
    QTest::newRow("explicit resize") << true;
}

void tst_RecordingPreviewExport::smartSaveMovesUnprobeableRecording()
{
    QFETCH(bool, resize);
    const auto options = RecordingSettingsManager::instance().mp4ExportOptions();
    const auto resetOptions = qScopeGuard([options] {
        RecordingSettingsManager::instance().setMp4ExportOptions(options);
    });
    RecordingSettingsManager::instance().setMp4ExportOptions({});
    class ResizeTranscoder final : public FakeTranscoder {
    public:
        using FakeTranscoder::FakeTranscoder;
        bool supportsOutputOptions() const override { return true; }
        VideoFileProbe probe(const QString&) override { return {}; }
    };
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    {
        QByteArray garbage;
        QRandomGenerator random(kNoiseSeed);
        for (int i = 0; i < 4096; ++i) garbage.append(char(random.generate() & 0xFF));
        QFile file(inputPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(garbage), garbage.size());
    }

    auto restore = qScopeGuard([]() { RecordingPreviewBackend::transcoderFactoryOverride() = {}; });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() {
        return std::unique_ptr<IVideoTranscoder>(new ResizeTranscoder(FakeTranscodeOutcome::Real, QString(), log));
    };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(QSize(160, 120));
    backend.updateDuration(2000);
    if (resize) {
        if (!backend.mp4OutputOptionsAvailable()) QSKIP("Resize unavailable");
        backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::CustomWidth));
        backend.setMp4CustomWidth(80);
    }
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY(QFileInfo::exists(inputPath));
    if (resize) {
        QCOMPARE(savedSpy.count(), 0);
        QVERIFY(!backend.errorMessage().isEmpty());
    } else {
        QTRY_COMPARE(savedSpy.count(), 1);
        QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
        QCOMPARE(savedSpy.first().at(1).toSize(), QSize());
        QVERIFY(backend.errorMessage().isEmpty());
    }
    std::lock_guard<std::mutex> lock(log->mutex);
    QCOMPARE(log->calls, 0);
}

void tst_RecordingPreviewExport::smartSaveReencodesHighBitrateRecording()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createNoiseRecording(inputPath);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    auto realTranscoder = IVideoTranscoder::create();
    QVERIFY(realTranscoder);
    const VideoFileProbe sourceProbe = realTranscoder->probe(inputPath);
    QVERIFY(sourceProbe.valid);
    const int target = SnapTray::IntermediateQuality::outputBitrateFor(kNoiseSize, sourceProbe.frameRate, 0);
    const qint64 actual = SnapTray::IntermediateQuality::averageBitrate(QFileInfo(inputPath).size(), sourceProbe.durationMs);
    QVERIFY2(actual > target, qPrintable(QStringLiteral("fixture %1 bps is not above target %2").arg(actual).arg(target)));

    const auto log = std::make_shared<FakeTranscodeLog>();
    auto restore = trackTranscodes(log, 0);

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kNoiseSize);
    backend.updateDuration(kNoiseFrameCount * kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    QVERIFY(backend.isProcessing());
    QCOMPARE(backend.processStatus(), RecordingPreviewBackend::tr("Exporting video..."));
    WAIT_FOR_EXPORT(backend, savedSpy, 60000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString outputPath = savedSpy.first().at(0).toString();
    QVERIFY(outputPath != inputPath);
    QVERIFY(QFileInfo::exists(inputPath));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QVERIFY(!QFileInfo::exists(inputPath));
    const VideoFileProbe outputProbe = realTranscoder->probe(outputPath);
    QVERIFY(outputProbe.valid);
    QCOMPARE(outputProbe.videoSize, kNoiseSize);
    QVERIFY(partFiles(directory.path()).isEmpty());
    std::lock_guard<std::mutex> lock(log->mutex);
    QCOMPARE(log->calls, 1);
    QCOMPARE(log->lastRequest.startMs, qint64(0));
    QCOMPARE(log->lastRequest.endMs, qint64(-1));
    QVERIFY(log->lastRequest.cropRect.isEmpty());
    QCOMPARE(log->lastRequest.videoBitrate, target);
}

void tst_RecordingPreviewExport::smartSaveMovesRecordingNotRecordedAsIntermediate()
{
    // Recorded at the selected quality (low disk): even a file above the
    // target is saved as recorded, never re-encoded a second time.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString noiseInputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createNoiseRecording(noiseInputPath);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    const auto log = std::make_shared<FakeTranscodeLog>();
    auto restore = trackTranscodes(log, 0);

    RecordingPreviewBackend backend(noiseInputPath, /*recordedAsIntermediate*/ false);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kNoiseSize);
    backend.updateDuration(kNoiseFrameCount * kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QTRY_COMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(0).toString(), noiseInputPath);
    QCOMPARE(savedSpy.first().at(1).toSize(), QSize());
    QVERIFY(QFileInfo::exists(noiseInputPath));
    QVERIFY(backend.errorMessage().isEmpty());
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->calls, 0);
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);

    // PR #197 review: an explicit quality is honoured. The noise fixture is
    // above Low's target, so choosing Low re-encodes it.
    const QJsonObject rememberedOptions = RecordingSettingsManager::instance().mp4ExportOptions();
    auto restoreOptions = qScopeGuard([rememberedOptions]() {
        RecordingSettingsManager::instance().setMp4ExportOptions(rememberedOptions);
    });
    backend.setMp4Quality(int(SnapTray::Mp4ExportOptions::Quality::Low));
    // The estimate agrees with the export: less than the file (PR #197 review).
    QTRY_VERIFY(backend.sourceProbeReady());
    QVERIFY(backend.mp4EstimatedBytes() < QFileInfo(noiseInputPath).size());
    savedSpy.clear();
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QTRY_COMPARE(savedSpy.count(), 1);
    QVERIFY(savedSpy.first().at(0).toString() != noiseInputPath);
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->calls, 1);
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
}

void tst_RecordingPreviewExport::failedSmartSaveReencodeSavesOriginal()
{
    // The noise fixture is above the quality-0 target, so an unedited save
    // re-encodes; when that fails the recording is still saved as recorded.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createNoiseRecording(inputPath);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    auto restore = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() {
        return std::unique_ptr<IVideoTranscoder>(
            new FakeTranscoder(FakeTranscodeOutcome::MissingOutput, QString(), log));
    };
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kNoiseSize);
    backend.updateDuration(kNoiseFrameCount * kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QTRY_COMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
    QCOMPARE(savedSpy.first().at(1).toSize(), QSize());
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QVERIFY(QFileInfo::exists(inputPath));
    QVERIFY(partFiles(directory.path()).isEmpty());
    std::lock_guard<std::mutex> lock(log->mutex);
    QCOMPARE(log->calls, 1);
}

void tst_RecordingPreviewExport::cancelExportKeepsSource()
{
    const QSize sourceSize(160, 120);
    const QRect cropRect(32, 24, 96, 72);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize, true);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = input.readAll();
    input.close();

    auto restoreFactory = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() {
        return std::unique_ptr<IVideoTranscoder>(
            new FakeTranscoder(FakeTranscodeOutcome::WaitForCancel, QString(), log));
    };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setCropRect(cropRect);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    QVERIFY(backend.isProcessing());
    QTRY_VERIFY_WITH_TIMEOUT(log->started.load(), kFakeCancelWaitMs);

    backend.cancelExport();
    QCOMPARE(backend.processStatus(), RecordingPreviewBackend::tr("Cancelling..."));
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), kFakeCancelWaitMs);
    QVERIFY(log->cancelObserved.load());
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 0);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(partFiles(directory.path()).isEmpty());
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), QStringList(QStringLiteral("recording.mp4")));
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), originalBytes);
}

void tst_RecordingPreviewExport::cancelBeforeGuiCommit_data()
{
    QTest::addColumn<bool>("duringProbe");
    QTest::addColumn<bool>("edited");
    QTest::addColumn<bool>("failTranscode");
    QTest::newRow("direct-save-during-probe") << true << false << false;
    QTest::newRow("direct-save-queued") << false << false << false;
    QTest::newRow("transcode-queued") << false << true << false;
    QTest::newRow("fallback-during-probe") << true << false << true;
    QTest::newRow("fallback-queued") << false << false << true;
}

void tst_RecordingPreviewExport::cancelBeforeGuiCommit()
{
    QFETCH(bool, duringProbe);
    QFETCH(bool, edited);
    QFETCH(bool, failTranscode);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::WriteOnly));
    const QByteArray original("original recording");
    QCOMPARE(input.write(original), qint64(original.size()));
    input.close();
    SnapTray::WindowTimeline timeline;
    timeline.setFrameSize(QSize(160, 120));
    SnapTray::WindowSample window;
    window.rect = QRect(0, 0, 100, 100);
    timeline.append(0, {window});
    QVERIFY(SnapTray::WindowTimelineSidecar::write(inputPath, timeline));
    const QStringList originalFiles = QDir(directory.path()).entryList(QDir::Files);

    const auto gate = std::make_shared<ExportGate>();
    gate->blockProbe = duringProbe;
    gate->failTranscode = failTranscode;
    auto restore = qScopeGuard([gate]() {
        gate->resumeProbe.release();
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    RecordingPreviewBackend::transcoderFactoryOverride() = [gate]() {
        return std::make_unique<GatedTranscoder>(gate);
    };
    RecordingPreviewBackend backend(inputPath);
    backend.updateDuration(1000);
    backend.updateVideoSize(QSize(160, 120));
    if (edited) backend.setTrimStart(100);
    QSignalSpy saved(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QVERIFY(!backend.canCancelExport());
    backend.save();
    QVERIFY(backend.isProcessing());
    QVERIFY(backend.canCancelExport());
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QCOMPARE(backend.selectedFormat(), int(RecordingPreviewBackend::MP4));
    if (duringProbe) QVERIFY(gate->probeEntered.tryAcquire(1, kExportGateTimeoutMs));
    else QVERIFY(gate->workerFinished.tryAcquire(1, kExportGateTimeoutMs));
    backend.cancelExport();
    QCOMPARE(backend.processStatus(), RecordingPreviewBackend::tr("Cancelling..."));
    QVERIFY(!backend.canCancelExport());
    QSignalSpy statusChanged(&backend, &RecordingPreviewBackend::processStatusChanged);
    backend.cancelExport();
    QCOMPARE(statusChanged.count(), 0);
    if (duringProbe) {
        gate->resumeProbe.release();
        QVERIFY(gate->workerFinished.tryAcquire(1, kExportGateTimeoutMs));
    }
    QVERIFY(!gate->timedOut.load());
    QTRY_VERIFY(!backend.isProcessing());
    QVERIFY(!backend.canCancelExport());
    QCOMPARE(saved.count(), 0);
    QCOMPARE(closed.count(), 0);
    QCOMPARE(discarded.count(), 0);
    QVERIFY(backend.errorMessage().isEmpty());
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), originalFiles);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), original);
    input.close();
    const auto keptTimeline = SnapTray::WindowTimelineSidecar::read(inputPath);
    QVERIFY(keptTimeline.has_value());
    QCOMPARE(keptTimeline->toJson(), timeline.toJson());

    // A fresh export must not inherit cancellation from the previous one.
    backend.save();
    QVERIFY(backend.canCancelExport());
    QVERIFY(gate->workerFinished.tryAcquire(1, kExportGateTimeoutMs));
    QTRY_COMPARE(saved.count(), 1);
    QVERIFY(!backend.canCancelExport());
    // The preview closes once the save is committed, not before.
    QCOMPARE(closed.count(), 0);
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QCOMPARE(closed.count(), 1);
    QCOMPARE(discarded.count(), 0);
}

void tst_RecordingPreviewExport::previewWindowKeepsNativeCaption()
{
#ifdef Q_OS_WIN
    // Qt 6.11's Windows backend builds a plain Qt::Window that also carries
    // WindowStaysOnTopHint as a caption-less WS_POPUP frame unless the caption
    // hints are spelled out. The preview must keep its title bar and buttons.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.show();
    QWindow* view = nullptr;
    auto findView = [&view]() {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview")) {
                view = window;
                return true;
            }
        }
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(findView(), 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));

    const HWND hwnd = reinterpret_cast<HWND>(view->winId());
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const QString styles = QStringLiteral("style 0x%1 exstyle 0x%2").arg(qulonglong(style), 0, 16).arg(qulonglong(exStyle), 0, 16);
    QVERIFY2((style & WS_CAPTION) == WS_CAPTION, qPrintable(styles));
    QVERIFY2(style & WS_SYSMENU, qPrintable(styles));
    QVERIFY2(style & WS_MINIMIZEBOX, qPrintable(styles));
    QVERIFY2(style & WS_MAXIMIZEBOX, qPrintable(styles));
    QVERIFY2(style & WS_THICKFRAME, qPrintable(styles));
    QVERIFY2(exStyle & WS_EX_TOPMOST, qPrintable(styles));
    QVERIFY(view->frameMargins().top() > 0);
#else
    QSKIP("Native caption styles are checked on Windows only");
#endif
}

void tst_RecordingPreviewExport::cancelAnimationKeepsSource_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("afterWorker");
    QTest::newRow("gif-at-start") << int(RecordingPreviewBackend::GIF) << false;
    QTest::newRow("webp-at-start") << int(RecordingPreviewBackend::WebP) << false;
    QTest::newRow("gif-before-gui-commit") << int(RecordingPreviewBackend::GIF) << true;
    QTest::newRow("webp-before-gui-commit") << int(RecordingPreviewBackend::WebP) << true;
}

void tst_RecordingPreviewExport::cancelAnimationKeepsSource()
{
    QFETCH(int, format);
    QFETCH(bool, afterWorker);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    SnapTray::WindowTimeline timeline;
    timeline.setFrameSize(kFrameSize);
    QVERIFY(SnapTray::WindowTimelineSidecar::write(inputPath, timeline));
    QFile input(inputPath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = input.readAll();
    input.close();

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setTrimStart(kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    QVERIFY(backend.isProcessing());
    QVERIFY(backend.canCancelExport());
    QVERIFY(!backend.processIndeterminate());

    if (afterWorker) {
        // Let the worker write and promote its output without running the
        // event loop: its completion is still queued when the cancel lands.
        const QString extension = format == RecordingPreviewBackend::GIF ? QStringLiteral("*.gif")
                                                                         : QStringLiteral("*.webp");
        QElapsedTimer timer;
        timer.start();
        while (QDir(directory.path()).entryList(QStringList(extension), QDir::Files).isEmpty()
               && timer.elapsed() < 20000) {
            QThread::msleep(kFakeCancelPollMs);
        }
        QVERIFY(!QDir(directory.path()).entryList(QStringList(extension), QDir::Files).isEmpty());
    }
    backend.cancelExport();
    QCOMPARE(backend.processStatus(), RecordingPreviewBackend::tr("Cancelling..."));
    QVERIFY(!backend.canCancelExport());
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);

    // Quiet cancel: no error, nothing handed over, the window stays.
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 0);
    QCOMPARE(closedSpy.count(), 0);
    QTRY_COMPARE(QDir(directory.path()).entryList(QDir::Files),
                 QStringList({QStringLiteral("recording.mp4"),
                              QFileInfo(SnapTray::WindowTimelineSidecar::pathFor(inputPath)).fileName()}));
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(input.readAll(), originalBytes);
    input.close();
    // Edits survive, so the user can change them and try again right away.
    QCOMPARE(backend.trimStart(), qint64(kFrameIntervalMs));
    backend.save();
    QVERIFY(backend.canCancelExport());
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QCOMPARE(savedSpy.count(), 1);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
}

void tst_RecordingPreviewExport::saveOutcomeKeepsRecordingUntilCommitted_data()
{
    QTest::addColumn<int>("outcome");
    QTest::newRow("cancelled") << int(RecordingPreviewBackend::SaveOutcome::Cancelled);
    QTest::newRow("failed") << int(RecordingPreviewBackend::SaveOutcome::Failed);
    QTest::newRow("saved") << int(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::saveOutcomeKeepsRecordingUntilCommitted()
{
    QFETCH(int, outcome);
    const auto result = static_cast<RecordingPreviewBackend::SaveOutcome>(outcome);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    SnapTray::WindowTimeline timeline;
    timeline.setFrameSize(kFrameSize);
    QVERIFY(SnapTray::WindowTimelineSidecar::write(inputPath, timeline));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setTrimStart(kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    // Waiting for the save dialog: indeterminate "Saving...", not cancellable,
    // source and sidecar still there.
    QVERIFY(backend.isProcessing());
    QVERIFY(backend.processIndeterminate());
    QCOMPARE(backend.processStatus(), RecordingPreviewBackend::tr("Saving..."));
    QVERIFY(!backend.canCancelExport());
    QVERIFY(QFileInfo::exists(inputPath));
    QVERIFY(QFileInfo::exists(SnapTray::WindowTimelineSidecar::pathFor(inputPath)));
    backend.save();  // ignored while waiting
    QCOMPARE(savedSpy.count(), 1);

    backend.completeSave(result);
    QVERIFY(!backend.isProcessing());
    if (result == RecordingPreviewBackend::SaveOutcome::Saved) {
        QCOMPARE(closedSpy.count(), 1);
        QVERIFY(!QFileInfo::exists(inputPath));
        QVERIFY(QFileInfo::exists(output));  // the consumer moves it to its destination
        return;
    }
    // Not saved: back to editing with the recording, its timeline and the trim.
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(QFileInfo::exists(inputPath));
    QVERIFY(QFileInfo::exists(SnapTray::WindowTimelineSidecar::pathFor(inputPath)));
    QVERIFY(!QFileInfo::exists(output));
    QCOMPARE(backend.trimStart(), qint64(kFrameIntervalMs));
    const bool failed = result == RecordingPreviewBackend::SaveOutcome::Failed;
    QCOMPARE(backend.errorMessage().isEmpty(), !failed);
    QCOMPARE(backend.canRetrySave(), failed);
    // A late or repeated outcome does nothing.
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    QVERIFY(QFileInfo::exists(inputPath));
    QCOMPARE(closedSpy.count(), 0);
}

void tst_RecordingPreviewExport::closeDuringExportAsks()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.show();
    QWindow* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = window;
        }
        return view != nullptr;
    }(), 5000);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
    backend.save();
    QVERIFY(backend.canCancelExport());

    // Tray Exit must surface the same question, even with a minimized preview.
    view->showMinimized();
    QEvent quit(QEvent::Quit);
    QVERIFY(backend.eventFilter(qApp, &quit));
    QVERIFY(!quit.isAccepted());
    QTRY_VERIFY(view->visibility() != QWindow::Minimized);
    QVERIFY(backend.exportCloseQuestionPending());
    QVERIFY(backend.isProcessing());
    // #253: the question and both answers reach screen readers.
    auto* quickView = qobject_cast<QQuickWindow*>(view);
    QVERIFY(quickView);
    const auto findItem = [quickView](const QString& name) {
        std::function<QQuickItem*(QQuickItem*)> walk = [&](QQuickItem* node) -> QQuickItem* {
            if (node->objectName() == name) return node;
            for (QQuickItem* child : node->childItems()) {
                if (QQuickItem* found = walk(child)) return found;
            }
            return nullptr;
        };
        return walk(quickView->contentItem());
    };
    QQuickItem* question = findItem(QStringLiteral("previewExportCloseQuestion"));
    QTRY_VERIFY(question && question->isVisible());
    QAccessibleInterface* questionAccessible = QAccessible::queryAccessibleInterface(question);
    QVERIFY(questionAccessible);
    QCOMPARE(questionAccessible->role(), QAccessible::AlertMessage);
    QVERIFY(!questionAccessible->text(QAccessible::Name).isEmpty());
    for (const QString& name : {QStringLiteral("previewKeepExportingButton"),
                                QStringLiteral("previewCancelExportFromCloseButton")}) {
        QQuickItem* button = findItem(name);
        QVERIFY2(button && button->isVisible(), qPrintable(name));
        QAccessibleInterface* buttonAccessible = QAccessible::queryAccessibleInterface(button);
        QVERIFY2(buttonAccessible, qPrintable(name));
        QCOMPARE(buttonAccessible->role(), QAccessible::Button);
        QVERIFY2(!buttonAccessible->text(QAccessible::Name).isEmpty(), qPrintable(name));
    }
    backend.keepExporting();
    QVERIFY(!backend.exportCloseQuestionPending());
    QVERIFY(backend.isProcessing());

    QVERIFY(!view->close());
    QVERIFY(backend.exportCloseQuestionPending());
    backend.cancelExportFromClose();
    QVERIFY(!backend.exportCloseQuestionPending());
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(QFileInfo::exists(inputPath));
}

void tst_RecordingPreviewExport::pointerMatchesAcrossPreviewAndOutputs_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("mp4") << int(RecordingPreviewBackend::MP4);
    QTest::newRow("gif") << int(RecordingPreviewBackend::GIF);
    QTest::newRow("webp") << int(RecordingPreviewBackend::WebP);
}

void tst_RecordingPreviewExport::pointerMatchesAcrossPreviewAndOutputs()
{
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QRect crop(20, 10, 120, 100);
    constexpr qint64 kTrimStart = 300;
    constexpr qint64 kTrimEnd = 900;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(backend.hasPointerData());
    if (!backend.cursorEffectsAvailable()) {
        QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
    }
    backend.setShowCursor(true);
    backend.setCursorScale(1.0);
    backend.setCursorSmoothing(0);
    QVERIFY(backend.cursorEffectsActive());
    backend.setCropRect(crop);
    backend.setTrimStart(kTrimStart);
    backend.setTrimEnd(kTrimEnd);

    // The preview overlay at a fixed source time (full frame, 1:1).
    const struct { qint64 sourceMs; QPoint sourcePoint; } checks[] = {
        {400, QPoint(40, 30)},
        {700, QPoint(100, 70)},
    };
    RecordingCursorOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    for (const auto& check : checks) {
        QImage preview(sourceSize, QImage::Format_RGB32);
        preview.fill(Qt::black);
        overlay.setPosition(check.sourceMs);
        QPainter painter(&preview);
        overlay.paint(&painter);
        painter.end();
        QCOMPARE(pointerTopLeft(preview), check.sourcePoint);
    }

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    // Changing the look while exporting must not reach the running job.
    backend.setCursorScale(3.0);
    QVERIFY(qFuzzyCompare(backend.cursorScale(), 1.0));
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();

    // The same source times in the output: geometry through the crop, time through the trim.
    for (const auto& check : checks) {
        const qint64 editedMs = check.sourceMs - kTrimStart;
        QImage frame;
        if (format == RecordingPreviewBackend::MP4) {
            auto reader = IVideoFrameReader::create();
            if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
            QVERIFY2(reader->load(output), qPrintable(reader->lastError()));
            frame = reader->frameAt(editedMs);
        } else {
            frame = animationFrameAt(output, editedMs);
        }
        QVERIFY(!frame.isNull());
        QCOMPARE(frame.size(), crop.size());
        const QPoint expected = check.sourcePoint - crop.topLeft();
        const QPoint actual = pointerTopLeft(frame);
        // Codec and palette error may blur an edge by a pixel, never more.
        QVERIFY2((actual - expected).manhattanLength() <= 2,
                 qPrintable(QStringLiteral("at %1 ms: expected %2,%3 got %4,%5")
                                .arg(check.sourceMs).arg(expected.x()).arg(expected.y())
                                .arg(actual.x()).arg(actual.y())));
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::advancedPointerEffectsMatchAcrossPreviewAndOutputs_data()
{
    pointerMatchesAcrossPreviewAndOutputs_data();
}

void tst_RecordingPreviewExport::advancedPointerEffectsMatchAcrossPreviewAndOutputs()
{
    // #186: a hidden range and "still end" through crop and trim, the same in
    // the preview and in each output.
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QRect crop(20, 10, 120, 100);
    constexpr qint64 kTrimStart = 300;
    constexpr qint64 kTrimEnd = 900;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.cursorEffectsAvailable()) {
        QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
    }
    backend.setShowCursor(true);
    backend.setCursorScale(1.0);
    backend.setCursorSmoothing(0);
    backend.setCursorIdleHide(0);
    backend.setCursorMotionBlur(0);
    backend.setCropRect(crop);
    backend.setTrimStart(kTrimStart);
    backend.setTrimEnd(kTrimEnd);
    // The look is remembered: leave it as the other tests expect it (directly:
    // the backend refuses edits while a save waits for its outcome).
    const QJsonObject rememberedLook = RecordingSettingsManager::instance().pointerEffects();
    auto restore = qScopeGuard([rememberedLook]() {
        RecordingSettingsManager::instance().setPointerEffects(rememberedLook);
    });
    // Held still from 400 ms (trim end 900 minus 500 ms): the move at 500 ms is not shown.
    backend.setCursorStillEnd(500);
    // Covers the source frames at 300 and 400 ms (frames are 100 ms apart).
    QCOMPARE(backend.addPointerHideAt(300), 0);
    QVERIFY(!backend.setPointerHideRange(0, 300, 380)); // 80 ms: shorter than the minimum
    QVERIFY(backend.setPointerHideRange(0, 290, 450));

    const QPoint none(-1, -1);
    const struct { qint64 sourceMs; QPoint sourcePoint; } checks[] = {
        {350, none},               // hidden range
        {600, QPoint(40, 30)},     // still end: where it was at 400 ms
        {850, QPoint(40, 30)},
    };
    RecordingCursorOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    for (const auto& check : checks) {
        QImage preview(sourceSize, QImage::Format_RGB32);
        preview.fill(Qt::black);
        overlay.setPosition(check.sourceMs);
        QPainter painter(&preview);
        overlay.paint(&painter);
        painter.end();
        QCOMPARE(pointerTopLeft(preview), check.sourcePoint);
    }

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    for (const auto& check : checks) {
        const qint64 editedMs = check.sourceMs - kTrimStart;
        QImage frame;
        if (format == RecordingPreviewBackend::MP4) {
            auto reader = IVideoFrameReader::create();
            if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
            QVERIFY2(reader->load(output), qPrintable(reader->lastError()));
            frame = reader->frameAt(editedMs);
        } else {
            frame = animationFrameAt(output, editedMs);
        }
        QVERIFY(!frame.isNull());
        const QPoint actual = pointerTopLeft(frame);
        if (check.sourcePoint == none) {
            QVERIFY2(actual == none, qPrintable(QStringLiteral("pointer drawn at %1 ms").arg(check.sourceMs)));
            continue;
        }
        const QPoint expected = check.sourcePoint - crop.topLeft();
        QVERIFY2((actual - expected).manhattanLength() <= 2,
                 qPrintable(QStringLiteral("at %1 ms: expected %2,%3 got %4,%5")
                                .arg(check.sourceMs).arg(expected.x()).arg(expected.y())
                                .arg(actual.x()).arg(actual.y())));
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::pointerEffectsOnlyReencodeWhenDrawn()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));
    auto restore = qScopeGuard([]() { RecordingPreviewBackend::outputQualityOverride() = {}; });
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };

    // Pointer hidden: an unedited, small recording is still moved as is.
    {
        RecordingPreviewBackend backend(inputPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(sourceSize);
        backend.updateDuration(kFrameCount * kFrameIntervalMs);
        backend.setShowCursor(false);
        backend.setClickStyle(0);
        QVERIFY(!backend.cursorEffectsActive());
        QVERIFY(!backend.hasEdits());
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        QCOMPARE(savedSpy.count(), 1);
        QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
    }
    // Pointer shown: drawing it is an edit, so the file is re-encoded.
    {
        RecordingPreviewBackend backend(inputPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(sourceSize);
        backend.updateDuration(kFrameCount * kFrameIntervalMs);
        if (!backend.cursorEffectsAvailable()) {
            QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
        }
        backend.setShowCursor(true);
        // A look, not a footage edit: undoable, but "Reset Crop and Trim" keeps it.
        QVERIFY(!backend.hasEdits());
        QVERIFY(backend.canUndo());
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QCOMPARE(savedSpy.count(), 1);
        QVERIFY(savedSpy.first().at(0).toString() != inputPath);
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    }
}

// #210: the preview's "Original -> Output" line showed the crop, not what is
// saved: an MP4 Size option or a frame's padding changed the file but not
// the line. exportSize is the saved picture for the chosen format.
void tst_RecordingPreviewExport::exportSizeIsTheSavedSize()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    auto& settings = RecordingSettingsManager::instance();
    const QJsonObject rememberedOptions = settings.mp4ExportOptions();
    const QJsonObject rememberedAppearance = settings.appearance();
    auto restore = qScopeGuard([&settings, rememberedOptions, rememberedAppearance]() {
        settings.setMp4ExportOptions(rememberedOptions);
        settings.setAppearance(rememberedAppearance);
    });

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QTRY_VERIFY(backend.sourceProbeReady());
    backend.setAppearanceEnabled(false);
    backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::Original));
    QCOMPARE(backend.exportSize(), sourceSize);
    QSignalSpy changed(&backend, &RecordingPreviewBackend::exportSizeChanged);
    if (backend.mp4OutputOptionsAvailable()) {
        backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::CustomWidth));
        backend.setMp4CustomWidth(80);
        QCOMPARE(backend.exportSize(), QSize(80, 60));
        QVERIFY(changed.count() > 0);
    }
    // GIF and WebP are not scaled by the MP4 options.
    changed.clear();
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QCOMPARE(backend.exportSize(), sourceSize);
    QVERIFY(changed.count() > 0);
    // A frame adds its padding around the picture, with a signal while GIF is chosen.
    changed.clear();
    backend.setAppearancePadding(int(SnapTray::RecordingAppearance::Amount::Large));
    backend.setAppearanceEnabled(true);
    QVERIFY(backend.appearanceEnabled());
    SnapTray::RecordingAppearance look;
    look.enabled = true;
    look.padding = SnapTray::RecordingAppearance::Amount::Large;
    const QSize framed = look.outputSize(sourceSize);
    QVERIFY(framed.width() > sourceSize.width() && framed.height() > sourceSize.height());
    QCOMPARE(backend.exportSize(), framed);
    QVERIFY(changed.count() > 0);
}

// #210: the library's thumbnail was the first kept frame, usually the
// desktop before the recording got going. It is now the middle of what is
// kept: the fixture is red, then green, then blue.
void tst_RecordingPreviewExport::projectThumbnailShowsTheMiddle()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SnapTray::RecordingProjects::setRootForTests(directory.filePath(QStringLiteral("projects")));
    auto& settings = RecordingSettingsManager::instance();
    const bool keptBefore = settings.keepProjects();
    auto restore = qScopeGuard([&settings, keptBefore]() {
        settings.setKeepProjects(keptBefore);
        SnapTray::RecordingProjects::setRootForTests(QString());
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };
    settings.setKeepProjects(true);
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    {
        RecordingPreviewBackend backend(inputPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(kFrameCount * kFrameIntervalMs);
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        const QString saved = directory.filePath(QStringLiteral("saved.mp4"));
        QVERIFY(QFile::rename(savedSpy.first().at(0).toString(), saved));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, saved);
    }
    const QList<SnapTray::RecordingProject> projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);
    // Rendered off the GUI thread, then published shortly after the save.
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(projects.first().thumbnailPath()), 10000);
    const QImage thumbnail(projects.first().thumbnailPath());
    QVERIFY(!thumbnail.isNull());
    const QColor centre = thumbnail.pixelColor(thumbnail.width() / 2, thumbnail.height() / 2);
    QVERIFY2(centre.green() > 128 && centre.red() < 100 && centre.blue() < 100,
             qPrintable(centre.name()));
}

void tst_RecordingPreviewExport::projectThumbnailAppliesSavedMask()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SnapTray::RecordingProjects::setRootForTests(directory.filePath(QStringLiteral("projects")));
    auto& settings = RecordingSettingsManager::instance();
    const bool keptBefore = settings.keepProjects();
    const QJsonObject appearanceBefore = settings.appearance();
    auto restore = qScopeGuard([&settings, keptBefore, appearanceBefore]() {
        settings.setKeepProjects(keptBefore);
        settings.setAppearance(appearanceBefore);
        SnapTray::RecordingProjects::setRootForTests(QString());
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };
    settings.setKeepProjects(true);
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    {
        RecordingPreviewBackend backend(inputPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(sourceSize);
        backend.updateDuration(kFrameCount * kFrameIntervalMs);
        backend.setAppearanceEnabled(false);
        QTRY_VERIFY(backend.sourceProbeReady());
        QCOMPARE(backend.addMask(), 0);
        backend.setMaskRectFromView(0, QRectF(QPointF(), QSizeF(sourceSize)),
                                    QRectF(QPointF(), QSizeF(sourceSize)));
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        const QString saved = directory.filePath(QStringLiteral("saved.mp4"));
        QVERIFY(QFile::rename(savedSpy.first().at(0).toString(), saved));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, saved);
    }
    const QList<SnapTray::RecordingProject> projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);
    // Rendered off the GUI thread, then published shortly after the save.
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(projects.first().thumbnailPath()), 10000);
    const QImage thumbnail(projects.first().thumbnailPath());
    QVERIFY(!thumbnail.isNull());
    const QColor centre = thumbnail.pixelColor(thumbnail.width() / 2, thumbnail.height() / 2);
    QVERIFY2(centre.green() < 20 && centre.red() < 20 && centre.blue() < 20,
             qPrintable(centre.name()));
    auto project = projects.first();
    const QString oldUrl = project.thumbnailUrl();
    {
        RecordingPreviewBackend backend(project.videoPath(), true);
        backend.setProject(project);
        backend.updateVideoSize(sourceSize);
        backend.updateDuration(kFrameCount * kFrameIntervalMs);
        QTRY_VERIFY(backend.sourceProbeReady());
        QVERIFY(!backend.projectLoading());
        // Move the original mask, add another, and change crop and trim.
        const QRectF picture{QPointF(), QSizeF(sourceSize)};
        backend.setMaskRectFromView(0, QRectF(0, 0, 80, 120), picture);
        QCOMPARE(backend.addMask(), 1);
        backend.setMaskRectFromView(1, QRectF(120, 0, 40, 40), picture);
        backend.setInitialCrop(QRect(40, 0, 120, 120));
        backend.setTrimStart(400);
        backend.setTrimEnd(800);
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        QCOMPARE(savedSpy.count(), 1);
        const QString saved = directory.filePath(QStringLiteral("resaved.mp4"));
        QVERIFY(QFile::rename(savedSpy.first().at(0).toString(), saved));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, saved);
        const auto updated = SnapTray::RecordingProjects::load(project.dir);
        QVERIFY(updated);
        project = *updated;
        QVERIFY(project.thumbnailUrl().isEmpty());
    }
    QTRY_VERIFY_WITH_TIMEOUT(!project.thumbnailUrl().isEmpty(), 10000);
    QVERIFY(project.thumbnailUrl() != oldUrl);
    const QImage refreshed(project.thumbnailPath());
    QCOMPARE(refreshed.size(), QSize(180, 180));
    QCOMPARE(refreshed.pixelColor(20, 90), QColor(Qt::black));
    QVERIFY(isGreen(refreshed.pixelColor(130, 90)));
    QCOMPARE(refreshed.pixelColor(160, 20), QColor(Qt::black));
}

// Deterministic source with a recognizable colored rectangle. The reader
// records the requested source time, independently of the mask assertions.
class PosterFrameReader : public IVideoFrameReader {
public:
    QImage frame{QSize(800, 600), QImage::Format_RGB32};
    qint64 sampled = -1;
    qint64 nextUs = -1;
    bool loadOk = true;
    PosterFrameReader() {
        frame.fill(Qt::white);
        QPainter painter(&frame);
        painter.fillRect(QRect(240, 160, 160, 120), Qt::green);
    }
    bool load(const QString&) override { return loadOk; }
    QImage frameAt(qint64 time) override { sampled = time; return frame; }
    QSize videoSize() const override { return QSize(800, 600); }
    qint64 duration() const override { return 4000; }
    double frameRate() const override { return 10; }
    QString lastError() const override { return {}; }
    qint64 nextFrameTimeMicroseconds() const override { return nextUs; }
};

void tst_RecordingPreviewExport::projectThumbnailGeometryAndTiming_data()
{
    QTest::addColumn<qint64>("maskStart");
    QTest::addColumn<qint64>("maskEnd");
    QTest::addColumn<bool>("cut");
    QTest::addColumn<bool>("masked");
    // Trim 1000..3000 samples at 2000. With the second half deleted,
    // output midpoint is 1500; lookahead stops at the cut at 2000.
    QTest::newRow("mask-start") << qint64(2000) << qint64(2500) << false << true;
    QTest::newRow("mask-end-inclusive") << qint64(1800) << qint64(2000) << false << true;
    QTest::newRow("mask-ended") << qint64(1800) << qint64(1999) << false << false;
    QTest::newRow("vfr-hold") << qint64(2500) << qint64(2800) << false << true;
    QTest::newRow("deleted-gap") << qint64(2000) << qint64(2500) << true << false;
    QTest::newRow("before-cut") << qint64(1999) << qint64(2500) << true << true;
}

void tst_RecordingPreviewExport::projectThumbnailGeometryAndTiming()
{
    QFETCH(qint64, maskStart);
    QFETCH(qint64, maskEnd);
    QFETCH(bool, cut);
    QFETCH(bool, masked);
    PosterFrameReader reader;
    reader.nextUs = 3000000; // a long held frame
    SnapTray::PreviewEditState state;
    state.crop = QRect(160, 120, 480, 360);
    state.trimStart = 1000;
    state.trimEnd = 3000;
    state.appearance.enabled = false;
    if (cut) {
        QVERIFY(state.timeline.splitAt(2000, 4000));
        state.timeline.setDeleted(1, true);
    }
    state.redaction.masks.push_back({QRect(240, 160, 160, 120), maskStart, maskEnd,
                                     SnapTray::RedactionMask::Style::Solid});
    SnapTray::RecordingProject project;
    project.recipe = SnapTray::RecordingRecipe::toJson(state, {});
    const QImage thumbnail = SnapTray::renderProjectThumbnail(project, reader);
    QCOMPARE(reader.sampled, cut ? qint64(1500) : qint64(2000));
    QCOMPARE(thumbnail.size(), QSize(240, 180));
    // crop origin is non-zero and final scale is 1/2. Sample inside the
    // original green rectangle, plus the white area outside it.
    QCOMPARE(thumbnail.pixelColor(80, 50), QColor(masked ? Qt::black : Qt::green));
    QCOMPARE(thumbnail.pixelColor(200, 150), QColor(Qt::white));
}

void tst_RecordingPreviewExport::projectThumbnailFailureAndLegacyRefresh()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SnapTray::RecordingProjects::setRootForTests(directory.filePath(QStringLiteral("projects")));
    auto restore = qScopeGuard([] { SnapTray::RecordingProjects::setRootForTests({}); });
    const QString video = directory.filePath(QStringLiteral("legacy.mp4"));
    QVERIFY(createRecording(video, 0).isEmpty());
    SnapTray::PreviewEditState state;
    state.appearance.enabled = false;
    state.redaction.masks.push_back({QRect(QPoint(), kFrameSize), 0, -1,
                                    SnapTray::RedactionMask::Style::Solid});
    auto project = SnapTray::RecordingProjects::create(video, false,
        SnapTray::RecordingRecipe::toJson(state, {}), {}, 1200, {});
    QVERIFY(project);
    QFile manifest(QDir(project->dir).filePath(QStringLiteral("project.json")));
    QVERIFY(manifest.open(QIODevice::ReadOnly));
    auto json = QJsonDocument::fromJson(manifest.readAll()).object();
    manifest.close();
    json.remove(QStringLiteral("thumbnailGeneration"));
    QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
    manifest.write(QJsonDocument(json).toJson());
    manifest.close();
    project = SnapTray::RecordingProjects::load(project->dir);
    QVERIFY(project);
    QImage raw(kFrameSize, QImage::Format_RGB32);
    raw.fill(Qt::green);
    QVERIFY(raw.save(QDir(project->dir).filePath(QStringLiteral("thumbnail.png"))));

    SnapTray::RecordingLibraryViewModel recordings;
    SnapTray::LibraryModel library(nullptr, &recordings);
    QVERIFY(library.data(library.index(0), SnapTray::LibraryModel::ThumbnailUrlRole).toString().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!project->thumbnailUrl().isEmpty(), 10000);
    const QString before = project->thumbnailUrl();
    QCOMPARE(library.data(library.index(0), SnapTray::LibraryModel::ThumbnailUrlRole).toString(), before);
    QCOMPARE(recordings.projects().first().toMap().value(QStringLiteral("thumbnail")).toString(), before);
    QCOMPARE(QImage(project->thumbnailPath()).pixelColor(80, 60), QColor(Qt::black));
    state.crop = QRect(8, 8, 48, 32);
    state.trimStart = 100;
    state.trimEnd = 1100;
    QVERIFY(SnapTray::RecordingProjects::update(*project, SnapTray::RecordingRecipe::toJson(state, {}), {}));
    QVERIFY(library.data(library.index(0), SnapTray::LibraryModel::ThumbnailUrlRole).toString().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!project->thumbnailUrl().isEmpty(), 10000);
    QVERIFY(project->thumbnailUrl() != before);
    QCOMPARE(library.data(library.index(0), SnapTray::LibraryModel::ThumbnailUrlRole).toString(), project->thumbnailUrl());

    PosterFrameReader reader;
    reader.loadOk = false;
    QVERIFY(SnapTray::renderProjectThumbnail(*project, reader).isNull());
    reader.loadOk = true;
    reader.frame = {};
    QVERIFY(SnapTray::renderProjectThumbnail(*project, reader).isNull());
    project->recipe.insert(QStringLiteral("version"), SnapTray::RecordingRecipe::kVersion + 1);
    QVERIFY(SnapTray::renderProjectThumbnail(*project, reader).isNull());
}

// #190: a smaller size, a lower frame rate and HEVC reach the MP4, with the
// pointer and a mask drawn where they belong in the smaller picture.
void tst_RecordingPreviewExport::mp4OptionsReachTheOutput()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));
    const QJsonObject rememberedLook = RecordingSettingsManager::instance().pointerEffects();
    const QJsonObject rememberedOptions = RecordingSettingsManager::instance().mp4ExportOptions();
    auto restore = qScopeGuard([rememberedLook, rememberedOptions]() {
        RecordingSettingsManager::instance().setPointerEffects(rememberedLook);
        RecordingSettingsManager::instance().setMp4ExportOptions(rememberedOptions);
    });

#ifdef Q_OS_WIN
    // A preference saved by an older version (or another platform) must still
    // produce H.264 now that Windows no longer offers HEVC export (#210).
    RecordingSettingsManager::instance().setMp4ExportOptions({{QStringLiteral("codec"), QStringLiteral("hevc")}});
#endif

    RecordingPreviewBackend backend(inputPath);
#ifdef Q_OS_WIN
    QCOMPARE(backend.mp4Codec(), int(SnapTray::Mp4ExportOptions::Codec::Hevc));
    QCOMPARE(backend.effectiveMp4Options().codec, SnapTray::Mp4ExportOptions::Codec::H264);
#endif
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QTRY_VERIFY(backend.sourceProbeReady()); // probed off the GUI thread
    if (!backend.mp4OutputOptionsAvailable() || !backend.cursorEffectsAvailable()) {
        QSKIP("This platform's MP4 transcoder cannot change size and frame rate yet");
    }
    backend.setShowCursor(true);
    backend.setCursorScale(1.0);
    backend.setCursorSmoothing(0);
    // A solid mask over the top-left 40x40 of the picture.
    QCOMPARE(backend.addMask(), 0);
    backend.setMaskRectFromView(0, QRectF(0, 0, 40, 40), QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::CustomWidth));
    backend.setMp4CustomWidth(80);
    backend.setMp4FrameRate(15); // above the source's 10: no change
    QVERIFY(backend.mp4OptionsActive()); // the size still changes
    QCOMPARE(backend.mp4OutputFrameRate(), kFrameRate);
    backend.setMp4FrameRate(0);
    const bool hevc = backend.mp4HevcAvailable();
    if (hevc) backend.setMp4Codec(int(SnapTray::Mp4ExportOptions::Codec::Hevc));
    QCOMPARE(backend.mp4OutputSize(), QSize(80, 60));
    QVERIFY(backend.mp4EstimatedBytes() > 0);
    QVERIFY(!backend.mp4EstimateText().isEmpty());

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    // Options changed during the export do not reach it.
    backend.setMp4CustomWidth(40);
    QCOMPARE(backend.mp4CustomWidth(), 80);
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    QCOMPARE(savedSpy.first().at(1).toSize(), QSize(80, 60)); // the file name's size

    auto transcoder = IVideoTranscoder::create();
    QVERIFY(transcoder);
    const VideoFileProbe probe = transcoder->probe(output);
    QCOMPARE(probe.videoSize, QSize(80, 60));
    QCOMPARE(probe.videoCodec, QString::fromLatin1(hevc ? kVideoCodecHevc : kVideoCodecH264));
    auto reader = IVideoFrameReader::create();
    if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
    QVERIFY2(reader->load(output), qPrintable(reader->lastError()));
    const QImage frame = reader->frameAt(700);
    QVERIFY(!frame.isNull());
    // The pointer, at (100,70) from 500 ms, is at half its position and size.
    const QPoint pointer = pointerTopLeft(frame);
    QVERIFY2((pointer - QPoint(50, 35)).manhattanLength() <= 2,
             qPrintable(QStringLiteral("pointer at %1,%2").arg(pointer.x()).arg(pointer.y())));
    // The mask covers the top-left 20x20 of the smaller picture.
    const QColor masked = frame.pixelColor(10, 10);
    QVERIFY2(masked.lightness() < 40, qPrintable(masked.name()));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

// Options that change nothing for this recording (no smaller size, no lower
// frame rate, H.264) keep an unedited recording on the move-as-is path.
// PR #213: the estimate counts the bytes the recording holds in the kept
// parts, read from the file (with the keyframe a part starting mid-GOP
// needs), their frames at 1/speed. Walks the timeline's segments
// (review: they must outlive the loop) after a trim, a split and a speed change.
void tst_RecordingPreviewExport::estimateCountsTheKeptParts()
{
    // A fixed quality, so the target-only estimate can be worked out here.
    constexpr int kQuality = 50;
    RecordingPreviewBackend::outputQualityOverride() = []() { return kQuality; };
    auto restoreQuality = qScopeGuard([]() { RecordingPreviewBackend::outputQualityOverride() = {}; });
    // The frame turned on below is remembered as the next recording's look.
    auto& settings = RecordingSettingsManager::instance();
    const QJsonObject rememberedAppearance = settings.appearance();
    auto restoreAppearance = qScopeGuard([&settings, rememberedAppearance]() { settings.setAppearance(rememberedAppearance); });
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, QSize(160, 120));
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const SnapTray::Mp4VideoSamples samples = SnapTray::Mp4VideoSamples::read(inputPath);
    QCOMPARE(samples.sampleCount(), kFrameCount);

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(QSize(160, 120));
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    // Read off the GUI thread: nothing until it lands, then the whole file.
    QTRY_COMPARE(backend.keptSourceVideoBytes(), samples.totalBytes());
    QTRY_VERIFY(backend.sourceProbeReady());

    const qint64 start = 4 * kFrameIntervalMs;
    const qint64 split = 7 * kFrameIntervalMs;
    const qint64 end = 10 * kFrameIntervalMs;
    backend.setTrimStart(start);
    backend.setTrimEnd(end);
    QCOMPARE(backend.keptSourceVideoBytes(), samples.bytesToEncode(start, end));
    // PR #213 review: at 4x the second part's frames count a quarter. It
    // carries on from the first part (only the speed changes), so the export
    // needs no new whole frame there.
    QVERIFY(backend.splitAt(split));
    backend.setPartSpeed(1, 4.0);
    QCOMPARE(backend.keptSourceVideoBytes(),
             qint64(std::ceil(double(samples.bytesToEncode(start, split))
                              + double(samples.bytesBetween(split, end)) / 4.0)));
    // Slower repeats frames, which costs almost nothing: not counted twice.
    backend.setPartSpeed(1, 0.5);
    QCOMPARE(backend.keptSourceVideoBytes(), samples.bytesToEncode(start, split) + samples.bytesBetween(split, end));
    QVERIFY(backend.mp4EstimatedBytes() > 0);

    // PR #213 review: a sped-up part from the very start begins on a
    // keyframe. That whole first frame is not sped up either.
    {
        RecordingPreviewBackend fromStart(inputPath);
        fromStart.setSelectedFormat(RecordingPreviewBackend::MP4);
        fromStart.updateVideoSize(QSize(160, 120));
        fromStart.updateDuration(kFrameCount * kFrameIntervalMs);
        fromStart.setPartSpeed(0, 4.0);
        const SnapTray::Mp4VideoSamples::RangeBytes all = samples.rangeBytes(0, kFrameCount * kFrameIntervalMs);
        QVERIFY(all.firstKeyframe > 0);
        QTRY_VERIFY(fromStart.keptSourceVideoBytes() >= 0);
        QCOMPARE(fromStart.keptSourceVideoBytes(),
                 qint64(std::ceil(double(all.frames - all.firstKeyframe) / 4.0 + double(all.firstKeyframe))));
    }

    // A recording made at the user's quality of the day, not an
    // intermediate, may be below what the export asks: the target alone.
    const VideoFileProbe probe = IVideoTranscoder::create()->probe(inputPath);
    const SnapTray::Mp4ExportOptions options = SnapTray::Mp4ExportOptions::fromJson(
        RecordingSettingsManager::instance().mp4ExportOptions());
    const auto targetOnly = [&](const RecordingPreviewBackend& b) {
        const int target = options.videoBitrate(b.mp4OutputSize(), b.mp4OutputFrameRate(), kQuality);
        return SnapTray::Mp4SizeEstimate::bytes(target, probe.hasAudio, b.outputDuration());
    };
    {
        RecordingPreviewBackend recordedAtQuality(inputPath, /*recordedAsIntermediate*/ false);
        recordedAtQuality.setSelectedFormat(RecordingPreviewBackend::MP4);
        recordedAtQuality.updateVideoSize(QSize(160, 120));
        recordedAtQuality.updateDuration(kFrameCount * kFrameIntervalMs);
        recordedAtQuality.setTrimStart(start);
        recordedAtQuality.setTrimEnd(end);
        QTRY_VERIFY(recordedAtQuality.sourceProbeReady());
        QTRY_VERIFY(recordedAtQuality.keptSourceVideoBytes() >= 0); // the table is read
        QCOMPARE(recordedAtQuality.mp4EstimatedBytes(), targetOnly(recordedAtQuality));
        QVERIFY(!probe.hasAudio);
        recordedAtQuality.m_audioClips.clips.emplace_back();
        const int target = options.videoBitrate(recordedAtQuality.mp4OutputSize(),
                                                recordedAtQuality.mp4OutputFrameRate(), kQuality);
        QCOMPARE(recordedAtQuality.mp4EstimatedBytes(),
                 SnapTray::Mp4SizeEstimate::bytes(target, true, recordedAtQuality.outputDuration()));
        recordedAtQuality.setPartSpeed(0, 2.0);
        recordedAtQuality.setPartKeepSound(0, false);
        QCOMPARE(recordedAtQuality.mp4EstimatedBytes(), targetOnly(recordedAtQuality));
    }

    // PR #213 review: an effect that adds picture the recording never had
    // (here a frame and its background) leaves the target as the estimate.
    backend.setAppearanceEnabled(true);
    QVERIFY(backend.pictureEffectsActive());
    QCOMPARE(backend.mp4EstimatedBytes(), targetOnly(backend));
}

#ifdef Q_OS_WIN
void tst_RecordingPreviewExport::sourceRateIncludesVariableRateBursts()
{
    const QString input = QFINDTESTDATA("../Video/fixtures/edit-vfr.mp4");
    QVERIFY(!input.isEmpty());
    RecordingPreviewBackend backend(input);
    QTRY_COMPARE(backend.mp4SourceFrameRate(), 10);
    QCOMPARE(backend.mp4OutputFrameRate(), 10);
}

void tst_RecordingPreviewExport::sourceRatePrefersCaptureSession()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SnapTray::RecordingSessionInfo session;
    session.videoPath = directory.filePath(QStringLiteral("recording.mp4"));
    session.frameRate = 60;
    QVERIFY(QFile::copy(QFINDTESTDATA("../Video/fixtures/edit-vfr.mp4"), session.videoPath));
    QVERIFY(SnapTray::RecordingSession::write(session));
    RecordingPreviewBackend backend(session.videoPath);
    QTRY_VERIFY(backend.sourceProbeReady());
    QCOMPARE(backend.mp4SourceFrameRate(), session.frameRate);
}
#endif

// PR #197 review: the MP4 options and estimate read the source's probe, which
// can scan a whole file (Windows reads every audio packet). It runs off the
// GUI thread: the getters answer at once and update when the probe is ready.
void tst_RecordingPreviewExport::sourceProbeNeverBlocksTheGuiThread()
{
    auto gate = std::make_shared<ExportGate>();
    gate->blockProbe = true;
    auto restore = qScopeGuard([gate]() {
        gate->resumeProbe.release();
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
    });
    RecordingPreviewBackend::transcoderFactoryOverride() = [gate]() -> std::unique_ptr<IVideoTranscoder> {
        return std::make_unique<GatedTranscoder>(gate);
    };
    RecordingPreviewBackend backend(QStringLiteral("unused.mp4"));
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QSignalSpy estimate(&backend, &RecordingPreviewBackend::mp4EstimateChanged);
    QElapsedTimer timer;
    timer.start();
    QVERIFY(!backend.sourceProbeReady());
    (void)backend.mp4OptionsActive();
    (void)backend.mp4EstimatedBytes();
    (void)backend.mp4SourceFrameRate();
    QVERIFY(timer.elapsed() < 1000); // the probe is still held at the gate
    QVERIFY(gate->probeEntered.tryAcquire(1, kExportGateTimeoutMs));
    QVERIFY(!backend.sourceProbeReady());
    gate->resumeProbe.release();
    QTRY_VERIFY(backend.sourceProbeReady());
    QVERIFY(estimate.count() >= 1);
    QCOMPARE(backend.mp4SourceFrameRate(), 10);
    QVERIFY(!gate->timedOut.load());
}

// PR #197 review: Save pressed while the source is still being probed, with
// almost no room. Options that change nothing are still a move; options that
// do change the stream are refused for space, once the job has probed.
void tst_RecordingPreviewExport::saveBeforeTheProbeDecidesTheRoomAfterIt()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    {
        QFile file(inputPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(4096, 'v'));
    }
    const QJsonObject rememberedOptions = RecordingSettingsManager::instance().mp4ExportOptions();
    auto gate = std::make_shared<ExportGate>();
    auto restore = qScopeGuard([gate, rememberedOptions]() {
        gate->resumeProbe.release();
        RecordingSettingsManager::instance().setMp4ExportOptions(rememberedOptions);
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
        RecordingPreviewBackend::outputQualityOverride() = {};
        RecordingPreviewBackend::freeBytesForPathOverride() = {};
    });
    RecordingPreviewBackend::transcoderFactoryOverride() = [gate]() -> std::unique_ptr<IVideoTranscoder> {
        return std::make_unique<OptionsGatedTranscoder>(gate);
    };
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };
    RecordingPreviewBackend::freeBytesForPathOverride() = [](const QString&) { return qint64(1); };

    for (const bool optionsChangeTheStream : {false, true}) {
        // The preview's own probe (the first) is held: Save cannot know yet.
        gate->firstProbe.store(true);
        gate->blockProbe = true;
        RecordingPreviewBackend backend(inputPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(QSize(160, 120));
        backend.updateDuration(1000);
        if (optionsChangeTheStream) {
            backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::CustomWidth));
            backend.setMp4CustomWidth(80); // smaller than the 160 px source
        } else {
            backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::P720)); // larger: no change
            backend.setMp4FrameRate(60);                                                  // above its 10 fps
        }
        QVERIFY(backend.mp4OutputOptionsAvailable());
        QVERIFY(!backend.sourceProbeReady());
        QVERIFY(gate->probeEntered.tryAcquire(1, kExportGateTimeoutMs));
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage())); // not refused up front
        if (optionsChangeTheStream) {
            QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 10000);
            QCOMPARE(savedSpy.count(), 0);
            QVERIFY(backend.errorMessage().contains(QStringLiteral("Not enough free disk space")));
            QVERIFY(backend.canRetrySave());
        } else {
            QTRY_COMPARE_WITH_TIMEOUT(savedSpy.count(), 1, 10000); // handed to the save dialog
            QCOMPARE(savedSpy.first().at(0).toString(), inputPath); // moved as recorded
            QVERIFY(backend.errorMessage().isEmpty());
            backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        }
        QVERIFY(QFileInfo::exists(inputPath));
        gate->resumeProbe.release();
        QTRY_VERIFY(backend.sourceProbeReady());
    }
}

void tst_RecordingPreviewExport::mp4OptionsMatchingTheSourceKeepTheFastPath()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const QJsonObject rememberedOptions = RecordingSettingsManager::instance().mp4ExportOptions();
    auto restore = qScopeGuard([rememberedOptions]() {
        RecordingSettingsManager::instance().setMp4ExportOptions(rememberedOptions);
        RecordingPreviewBackend::outputQualityOverride() = {};
        RecordingPreviewBackend::freeBytesForPathOverride() = {};
    });
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };
    // Almost no room: a move needs none, so options that change nothing must
    // not be refused for space (PR #197 review).
    RecordingPreviewBackend::freeBytesForPathOverride() = [](const QString&) { return qint64(1); };

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::P720)); // larger than the source
    backend.setMp4FrameRate(60);                                                  // above the source's rate
    QTRY_VERIFY(backend.sourceProbeReady());
    QVERIFY(!backend.mp4OptionsActive());
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
    QCOMPARE(backend.mp4EstimatedBytes(), QFileInfo(inputPath).size());
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
}

void tst_RecordingPreviewExport::mp4OptionsTurnAnUneditedSaveIntoAnExport_data()
{
    QTest::addColumn<bool>("recordedAsIntermediate");
    QTest::newRow("intermediate") << true;
    QTest::newRow("recorded at the selected quality") << false;
}

// Unedited, but a smaller size is asked for: an export, never a move, on both
// smart-save routes (the probe decides, off the GUI thread).
void tst_RecordingPreviewExport::mp4OptionsTurnAnUneditedSaveIntoAnExport()
{
    QFETCH(bool, recordedAsIntermediate);
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const QJsonObject rememberedOptions = RecordingSettingsManager::instance().mp4ExportOptions();
    auto restore = qScopeGuard([rememberedOptions]() {
        RecordingSettingsManager::instance().setMp4ExportOptions(rememberedOptions);
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    // Any recording meets quality 0: without the options it would be moved.
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };

    RecordingPreviewBackend backend(inputPath, recordedAsIntermediate);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.mp4OutputOptionsAvailable()) QSKIP("This platform's MP4 transcoder cannot change the size yet");
    backend.setMp4Resolution(int(SnapTray::Mp4ExportOptions::Resolution::CustomWidth));
    backend.setMp4CustomWidth(80);
    QVERIFY(!backend.hasEdits());
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    QVERIFY(output != inputPath);
    QCOMPARE(IVideoTranscoder::create()->probe(output).videoSize, QSize(80, 60));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::appearanceMatchesAcrossPreviewAndOutputs_data()
{
    pointerMatchesAcrossPreviewAndOutputs_data();
}

// #184: a white frame around a cropped picture with the pointer, the same in
// the preview and in each output.
void tst_RecordingPreviewExport::appearanceMatchesAcrossPreviewAndOutputs()
{
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QRect crop(20, 10, 120, 100);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));
    const QJsonObject rememberedLook = RecordingSettingsManager::instance().pointerEffects();
    const QJsonObject rememberedFrame = RecordingSettingsManager::instance().appearance();
    auto restore = qScopeGuard([rememberedLook, rememberedFrame]() {
        RecordingSettingsManager::instance().setPointerEffects(rememberedLook);
        RecordingSettingsManager::instance().setAppearance(rememberedFrame);
    });

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.appearanceAvailable() || !backend.cursorEffectsAvailable()) {
        QSKIP("This platform's MP4 transcoder cannot draw onto frames yet");
    }
    backend.setShowCursor(true);
    backend.setCursorScale(1.0);
    backend.setCursorSmoothing(0);
    backend.setCropRect(crop);
    backend.setAppearanceSolidColor(Qt::white); // also switches the frame on
    backend.setAppearancePadding(int(SnapTray::RecordingAppearance::Amount::Medium)); // 8 % of 100 px
    backend.setAppearanceCorners(int(SnapTray::RecordingAppearance::Amount::None));
    backend.setAppearanceShadow(false);
    backend.setAppearanceBorder(false);
    QVERIFY(backend.appearanceActive());
    QVERIFY(backend.effectsActive());
    const QSize framed(136, 116);
    const QPoint inset(8, 8);

    // The preview: the canvas around the crop as shown 1:1, framed in white,
    // with the picture left clear.
    const QRectF cropInView(crop);
    const QRectF canvas = backend.appearanceCanvasInView(cropInView);
    QCOMPARE(canvas, QRectF(QPointF(crop.topLeft() - inset), QSizeF(framed)));
    RecordingAppearanceOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(QPointF(inset), QSizeF(crop.size())));
    QImage preview(framed, QImage::Format_ARGB32_Premultiplied);
    preview.fill(Qt::transparent);
    {
        QPainter painter(&preview);
        overlay.paint(&painter);
    }
    QCOMPARE(preview.pixelColor(2, 2), QColor(Qt::white));
    QCOMPARE(qAlpha(preview.pixel(inset + QPoint(60, 50))), 0);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    // Changing the frame while exporting must not reach the running job.
    backend.setAppearancePadding(int(SnapTray::RecordingAppearance::Amount::Large));
    QCOMPARE(backend.appearancePadding(), int(SnapTray::RecordingAppearance::Amount::Medium));
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(1).toSize(), framed);
    const QString output = savedSpy.first().at(0).toString();
    QImage frame;
    constexpr qint64 kAtMs = 200; // a red source frame; the pointer at (40,30)
    if (format == RecordingPreviewBackend::MP4) {
        auto reader = IVideoFrameReader::create();
        if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
        QVERIFY2(reader->load(output), qPrintable(reader->lastError()));
        frame = reader->frameAt(kAtMs);
    } else {
        frame = animationFrameAt(output, kAtMs);
    }
    QVERIFY(!frame.isNull());
    QCOMPARE(frame.size(), framed);
    const QColor background = frame.pixelColor(2, 2);
    QVERIFY2(background.lightness() > 230, qPrintable(background.name()));
    const QColor picture = frame.pixelColor(inset + QPoint(100, 80));
    QVERIFY2(picture.red() > 170 && picture.green() < 90, qPrintable(picture.name()));
    // The pointer lands where it does in the preview: through the crop, then the inset.
    const QPoint pointer = pointerTopLeft(frame);
    const QPoint expected = QPoint(40, 30) - crop.topLeft() + inset;
    QVERIFY2((pointer - expected).manhattanLength() <= 2,
             qPrintable(QStringLiteral("pointer at %1,%2").arg(pointer.x()).arg(pointer.y())));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

// #184: a blurred-video background is made from the masked picture, so a
// mask over everything leaves no trace of the content around it either.
void tst_RecordingPreviewExport::blurredBackgroundNeverShowsMaskedContent()
{
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const QJsonObject rememberedFrame = RecordingSettingsManager::instance().appearance();
    auto restore = qScopeGuard([rememberedFrame]() {
        RecordingSettingsManager::instance().setAppearance(rememberedFrame);
    });

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QCOMPARE(backend.addMask(), 0);
    backend.setMaskRectFromView(0, QRectF(QPointF(0, 0), QSizeF(sourceSize)), QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    backend.setAppearanceBackground(int(SnapTray::RecordingAppearance::Background::BlurredVideo));
    backend.setAppearancePadding(int(SnapTray::RecordingAppearance::Amount::Large));
    QVERIFY(backend.appearanceActive());

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QImage frame = animationFrameAt(savedSpy.first().at(0).toString(), 200); // red underneath
    QVERIFY(!frame.isNull());
    for (const QPoint at : {QPoint(2, 2), QPoint(frame.width() - 3, frame.height() / 2), QPoint(frame.width() / 2, 2)}) {
        const QColor c = frame.pixelColor(at);
        QVERIFY2(c.red() < 80, qPrintable(QStringLiteral("%1 at %2,%3").arg(c.name()).arg(at.x()).arg(at.y())));
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::cutsAndSpeedReachEveryFormat_data()
{
    pointerMatchesAcrossPreviewAndOutputs_data();
}

// #185: the fixture is red 0-300, green 400-700, blue 800-1100 ms. Cutting
// 300-800 out and playing 800-1200 at 2x leaves red, then blue, 500 ms long.
void tst_RecordingPreviewExport::cutsAndSpeedReachEveryFormat()
{
    QFETCH(int, format);
    const QSize sourceSize(64, 48);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.timelineEditsAvailable()) QSKIP("This platform's MP4 transcoder cannot join parts yet");
    QVERIFY(backend.splitAt(300));
    QVERIFY(backend.splitAt(800));
    backend.setPartDeleted(1, true);
    backend.setPartSpeed(2, 2.0);
    QVERIFY(backend.hasTimelineEdits());
    QCOMPARE(backend.outputDuration(), 300 + 200);
    QCOMPARE(backend.outputTimeAt(900), 350);
    QCOMPARE(backend.outputTimeAt(500), -1);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    // Edits during the export do not reach it.
    backend.setPartDeleted(1, false);
    QVERIFY(backend.timelineEdit().parts[1].deleted);
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    const auto frameAt = [&](qint64 ms) -> QImage {
        if (format == RecordingPreviewBackend::MP4) {
            auto reader = IVideoFrameReader::create();
            if (!reader || !reader->load(output)) return QImage();
            return reader->frameAt(ms);
        }
        return animationFrameAt(output, ms);
    };
    if (format == RecordingPreviewBackend::MP4 && !IVideoFrameReader::create()) QSKIP("No MP4 frame reader here");
    const QColor early = frameAt(100).pixelColor(32, 24);
    const QColor late = frameAt(400).pixelColor(32, 24);
    QVERIFY2(early.red() > 170 && early.green() < 90, qPrintable(early.name()));   // red, before the cut
    QVERIFY2(late.blue() > 170 && late.green() < 90, qPrintable(late.name()));     // blue: green was cut out
    qint64 durationMs = 0;
    if (format == RecordingPreviewBackend::MP4) {
        durationMs = IVideoTranscoder::create()->probe(output).durationMs;
    } else {
        QImageReader reader(output);
        while (reader.canRead()) {
            reader.read();
            durationMs += qMax(reader.nextImageDelay(), 1);
        }
    }
    QVERIFY2(qAbs(durationMs - 500) <= 120, qPrintable(QString::number(durationMs)));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

// A system whose MP4 export cannot join parts refuses instead of exporting
// the cut-out content.
void tst_RecordingPreviewExport::cutsRefusedWhereMp4CannotJoin()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    auto restore = qScopeGuard([]() { RecordingPreviewBackend::transcoderFactoryOverride() = {}; });
    auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() -> std::unique_ptr<IVideoTranscoder> {
        return std::make_unique<FakeTranscoder>(FakeTranscodeOutcome::Real, QString(), log);
    };
    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kFrameSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(!backend.timelineEditsAvailable());
    // The edit itself is allowed (GIF/WebP could export it).
    QVERIFY(backend.splitAt(300));
    QVERIFY(backend.splitAt(800));
    backend.setPartDeleted(1, true);
    QVERIFY(backend.needsSegments());
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    QVERIFY(!backend.errorMessage().isEmpty());
    QVERIFY(!backend.isProcessing());
    QCOMPARE(savedSpy.count(), 0);
    QCOMPARE(log->calls, 0);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(backend.timelineEditsAvailable());
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);

    // Cutting only the first part is a trim: exported as one, even here,
    // and never saved as the whole recording.
    backend.clearError();
    backend.setPartDeleted(1, false);
    backend.setPartDeleted(0, true);
    QVERIFY(backend.hasTimelineEdits());
    QVERIFY(!backend.needsSegments());
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QVERIFY(savedSpy.first().at(0).toString() != inputPath);
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->lastRequest.startMs, 300);
        QVERIFY(log->lastRequest.segments.empty());
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);

    // Nothing left: refused, and the last kept part cannot be cut.
    RecordingPreviewBackend other(inputPath);
    other.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(other.splitAt(500));
    other.setPartDeleted(0, true);
    other.setPartDeleted(1, true);
    QVERIFY(!other.timelineEdit().parts[1].deleted);
}

void tst_RecordingPreviewExport::keyHintsMatchAcrossPreviewAndOutputs_data()
{
    pointerMatchesAcrossPreviewAndOutputs_data();
}

// #187: a shortcut pressed at 100 ms shows at the same place in the preview
// and in each output (the fixture is red until 300 ms).
void tst_RecordingPreviewExport::keyHintsMatchAcrossPreviewAndOutputs()
{
    QFETCH(int, format);
    const QSize sourceSize(320, 240);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    {
        SnapTray::KeyTimelineWriter writer(SnapTray::KeyTimelineSidecar::pathFor(inputPath));
        QVERIFY(writer.open({SnapTray::KeyRecordingMode::Shortcuts, false}));
        writer.add({100, Qt::Key_C, Qt::ControlModifier, {}});
        QVERIFY(writer.finish());
    }
    const QJsonObject remembered = RecordingSettingsManager::instance().keyOverlay();
    auto restore = qScopeGuard([remembered]() { RecordingSettingsManager::instance().setKeyOverlay(remembered); });
    RecordingSettingsManager::instance().setKeyOverlay({});

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(backend.hasKeyData());
    QCOMPARE(backend.recordedKeyCount(), 1);
    if (!backend.keyOverlayAvailable()) QSKIP("This platform's MP4 transcoder cannot draw onto frames yet");
    QVERIFY(backend.keyOverlayActive()); // on by default once keys were recorded
    QVERIFY(backend.effectsActive());

    // Where the hint is: the bounding box of pixels that are not the red picture.
    const auto hintBox = [](const QImage& image) {
        QRect box;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QColor c = image.pixelColor(x, y);
                if (!(c.red() > 150 && c.green() < 100 && c.blue() < 100)) box |= QRect(x, y, 1, 1);
            }
        }
        return box;
    };
    RecordingKeyOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    overlay.setPosition(200);
    QImage preview(sourceSize, QImage::Format_RGB32);
    preview.fill(Qt::red);
    {
        QPainter painter(&preview);
        overlay.paint(&painter);
    }
    const QRect expected = hintBox(preview);
    QVERIFY(!expected.isEmpty());
    QVERIFY(expected.top() > sourceSize.height() / 2); // bottom centre by default

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    const auto frameAt = [&](qint64 ms) -> QImage {
        if (format == RecordingPreviewBackend::MP4) {
            auto reader = IVideoFrameReader::create();
            if (!reader || !reader->load(output)) return QImage();
            return reader->frameAt(ms);
        }
        return animationFrameAt(output, ms);
    };
    if (format == RecordingPreviewBackend::MP4 && !IVideoFrameReader::create()) QSKIP("No MP4 frame reader here");
    const QImage before = frameAt(0);
    const QImage during = frameAt(200);
    QVERIFY(!before.isNull() && !during.isNull());
    QVERIFY2(hintBox(before).isEmpty(), "a hint before the key was pressed");
    const QRect actual = hintBox(during);
    // Codec and palette error may blur an edge by a few pixels, never more.
    QVERIFY2(qAbs(actual.left() - expected.left()) <= 4 && qAbs(actual.top() - expected.top()) <= 4
                 && qAbs(actual.right() - expected.right()) <= 4 && qAbs(actual.bottom() - expected.bottom()) <= 4,
             qPrintable(QStringLiteral("preview %1,%2 %3x%4 output %5,%6 %7x%8")
                            .arg(expected.x()).arg(expected.y()).arg(expected.width()).arg(expected.height())
                            .arg(actual.x()).arg(actual.y()).arg(actual.width()).arg(actual.height())));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    // The key sidecar goes with the recording once the export is saved.
    QVERIFY(!QFile::exists(SnapTray::KeyTimelineSidecar::pathFor(inputPath)));
}

void tst_RecordingPreviewExport::overlaysMatchAcrossPreviewAndOutputs_data()
{
    pointerMatchesAcrossPreviewAndOutputs_data();
}

// #188: a title and a logo through crop, zoom and a mask, the same in the
// preview and each output. The logo's file is deleted before the export.
void tst_RecordingPreviewExport::overlaysMatchAcrossPreviewAndOutputs()
{
    QFETCH(int, format);
    const QSize sourceSize(320, 240);
    const QRect crop(40, 20, 240, 200);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const QString logoPath = directory.filePath(QStringLiteral("logo.png"));
    QImage logo(40, 20, QImage::Format_ARGB32);
    logo.fill(Qt::white);
    QVERIFY(logo.save(logoPath));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.overlaysAvailable()) QSKIP("This platform's MP4 transcoder cannot draw onto frames yet");
    backend.setCropRect(crop);
    // A mask over the whole picture: overlays stay on top of it.
    QCOMPARE(backend.addMask(), 0);
    backend.setMaskRectFromView(0, QRectF(QPointF(0, 0), QSizeF(sourceSize)), QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    // A 2x zoom while the overlays show: they do not zoom.
    QCOMPARE(backend.addZoomAt(0), 0);
    QCOMPARE(backend.addTextOverlay(0), 0);
    backend.setOverlayText(0, QStringLiteral("Hi"));
    backend.setOverlayColor(0, Qt::white);
    backend.setOverlayBackground(0, 0); // no box: only the white letters
    QVERIFY(backend.setOverlayRange(0, 0, 1000));
    QCOMPARE(backend.addImageOverlay(QUrl::fromLocalFile(logoPath)), 1);
    QVERIFY(QFile::remove(logoPath));
    QVERIFY(backend.effectsActive());

    // White pixels on the (black-masked) picture.
    const auto whiteBox = [](const QImage& image, const QRect& within) {
        QRect box;
        for (int y = within.top(); y <= within.bottom(); ++y)
            for (int x = within.left(); x <= within.right(); ++x)
                if (image.pixelColor(x, y).lightness() > 200) box |= QRect(x, y, 1, 1);
        return box;
    };
    const QSize picture = crop.size();
    const QRect textArea = SnapTray::OverlayTrack::boundsOf(backend.overlayTrack().segments[0], picture)
                               .toAlignedRect().adjusted(-2, -2, 2, 2).intersected(QRect(QPoint(0, 0), picture));
    const QRect logoArea = SnapTray::OverlayTrack::boundsOf(backend.overlayTrack().segments[1], picture)
                               .toAlignedRect().adjusted(-2, -2, 2, 2).intersected(QRect(QPoint(0, 0), picture));
    RecordingOverlayItem item;
    item.setBackend(&backend);
    item.setContentRect(QRectF(QPointF(0, 0), QSizeF(picture)));
    item.setPosition(500);
    QImage preview(picture, QImage::Format_RGB32);
    preview.fill(Qt::black);
    {
        QPainter painter(&preview);
        item.paint(&painter);
    }
    const QRect expectedText = whiteBox(preview, textArea);
    const QRect expectedLogo = whiteBox(preview, logoArea);
    QVERIFY(!expectedText.isEmpty() && !expectedLogo.isEmpty());

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    QImage frame;
    if (format == RecordingPreviewBackend::MP4) {
        auto reader = IVideoFrameReader::create();
        if (!reader) QSKIP("No MP4 frame reader here");
        QVERIFY2(reader->load(output), qPrintable(reader->lastError()));
        frame = reader->frameAt(500);
    } else {
        frame = animationFrameAt(output, 500);
    }
    QVERIFY(!frame.isNull());
    QCOMPARE(frame.size(), picture);
    const auto closeTo = [](const QRect& a, const QRect& b) {
        return qAbs(a.left() - b.left()) <= 3 && qAbs(a.top() - b.top()) <= 3 && qAbs(a.right() - b.right()) <= 3
            && qAbs(a.bottom() - b.bottom()) <= 3;
    };
    const QRect actualText = whiteBox(frame, textArea);
    const QRect actualLogo = whiteBox(frame, logoArea);
    QVERIFY2(closeTo(actualText, expectedText),
             qPrintable(QStringLiteral("text: preview %1,%2 %3x%4 output %5,%6 %7x%8")
                            .arg(expectedText.x()).arg(expectedText.y()).arg(expectedText.width()).arg(expectedText.height())
                            .arg(actualText.x()).arg(actualText.y()).arg(actualText.width()).arg(actualText.height())));
    QVERIFY2(closeTo(actualLogo, expectedLogo), "the logo moved or went missing");
    // After the title's range only the logo is left.
    const QImage later = format == RecordingPreviewBackend::MP4 ? QImage() : animationFrameAt(output, 1100);
    if (!later.isNull()) QVERIFY(whiteBox(later, textArea).isEmpty());
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

namespace {
// The native transcoder with its own abilities, remembering the last request.
class LoggingTranscoder : public IVideoTranscoder
{
public:
    explicit LoggingTranscoder(std::shared_ptr<FakeTranscodeLog> log) : m_log(std::move(log)), m_real(IVideoTranscoder::create()) {}
    VideoTranscodeResult transcode(const VideoTranscodeRequest& request, const ProgressCallback& progress) override
    {
        {
            std::lock_guard<std::mutex> lock(m_log->mutex);
            ++m_log->calls;
            m_log->lastRequest = request;
        }
        return m_real->transcode(request, progress);
    }
    VideoFileProbe probe(const QString& filePath) override { return m_real->probe(filePath); }
    bool supportsFrameFilter() const override { return m_real->supportsFrameFilter(); }
    bool supportsAudioMix() const override { return m_real->supportsAudioMix(); }

private:
    std::shared_ptr<FakeTranscodeLog> m_log;
    std::unique_ptr<IVideoTranscoder> m_real;
};
} // namespace

// #189: with the tracks untouched an unedited recording is still moved as is
// (its mixed track is the recorded mix); a changed mix is an export that
// hands the tracks to the transcoder.
void tst_RecordingPreviewExport::separateTracksAreMixedOnlyWhenChanged()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    {
        RecordingPreviewBackend withoutTracks(inputPath);
        QVERIFY(!withoutTracks.hasSeparateTracks());
        QVERIFY(!withoutTracks.audioMixAvailable());
    }
    const QByteArray silence(kFrameCount * kFrameIntervalMs * 48 * 4, '\0');
    for (const auto track : {SnapTray::AudioTracks::Track::Microphone, SnapTray::AudioTracks::Track::SystemAudio}) {
        SnapTray::AudioTrackWriter writer(SnapTray::AudioTracks::pathFor(inputPath, track));
        QVERIFY(writer.open());
        writer.write(silence, 0);
    }
    auto log = std::make_shared<FakeTranscodeLog>();
    auto restore = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() -> std::unique_ptr<IVideoTranscoder> {
        return std::make_unique<LoggingTranscoder>(log);
    };
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; }; // any recording meets it

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kFrameSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(backend.hasSeparateTracks());
    // Where MP4 cannot mix the tracks, nothing changes: the file is moved.
    if (!backend.audioMixAvailable()) {
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        QSKIP("This MP4 transcoder cannot mix separate tracks");
    }
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QCOMPARE(savedSpy.count(), 1);
    QCOMPARE(savedSpy.first().at(0).toString(), inputPath); // neutral: moved as is
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);

    backend.setSystemAudioMuted(true);
    QVERIFY(backend.audioMixActive());
    savedSpy.clear();
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    QVERIFY(savedSpy.first().at(0).toString() != inputPath);
    {
        std::lock_guard<std::mutex> lock(log->mutex);
        QCOMPARE(log->lastRequest.audioTracksVideoPath, inputPath);
        QVERIFY(log->lastRequest.audioMix.systemAudioMuted);
    }
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
    // The tracks go with the recording once the export is saved.
    QVERIFY(!SnapTray::AudioTracks::exist(inputPath));
}

// #191: with "Keep editable projects" on, a save keeps the recording, its
// sidecars and the edits; opening the project restores them, saving it again
// updates it, and nothing a project holds is ever handed to the save dialog.
void tst_RecordingPreviewExport::projectsKeepTheRecordingAndItsEdits()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    SnapTray::RecordingProjects::setRootForTests(directory.filePath(QStringLiteral("projects")));
    auto& settings = RecordingSettingsManager::instance();
    const QString backgroundPath = directory.filePath(QStringLiteral("background.png"));
    const QJsonObject rememberedAppearance = settings.appearance();
    auto restoreAppearance = qScopeGuard([&settings, rememberedAppearance]() { settings.setAppearance(rememberedAppearance); });
    const bool keptBefore = settings.keepProjects();
    auto restore = qScopeGuard([&settings, keptBefore]() {
        settings.setKeepProjects(keptBefore);
        SnapTray::RecordingProjects::setRootForTests(QString());
        RecordingPreviewBackend::outputQualityOverride() = {};
    });
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; }; // any recording meets it
    const qint64 duration = kFrameCount * kFrameIntervalMs;
    // The save dialog moves what it is handed.
    const auto saveAs = [&directory](RecordingPreviewBackend& backend, const QString& handed, const QString& name) {
        const QString saved = directory.filePath(name);
        QVERIFY2(QFile::rename(handed, saved), qPrintable(handed));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, saved);
    };

    // Off (the default): nothing is kept.
    settings.setKeepProjects(false);
    {
        const QString inputPath = directory.filePath(QStringLiteral("off.mp4"));
        const QString fixtureError = createRecording(inputPath, 0);
        QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
        RecordingPreviewBackend backend(inputPath);
        QVERIFY(!backend.keepsProject());
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(duration);
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 20000);
        QCOMPARE(savedSpy.first().at(0).toString(), inputPath); // moved as before
        saveAs(backend, inputPath, QStringLiteral("off-saved.mp4"));
        QVERIFY(SnapTray::RecordingProjects::list().isEmpty());
    }

    settings.setKeepProjects(true);
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    const QString sidecar = inputPath + QLatin1String(SnapTray::KeyTimelineSidecar::kSuffix);
    {
        QFile file(sidecar);
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const qint64 trimStart = 2 * kFrameIntervalMs;
    {
        RecordingPreviewBackend backend(inputPath);
        QVERIFY(backend.keepsProject());
        QVERIFY(!backend.isProject());
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(duration);
        backend.setTrimStart(trimStart);
        // A background image of its own, copied into the project (PR #203 review).
        QImage background(16, 16, QImage::Format_RGB32);
        background.fill(Qt::blue);
        QVERIFY(background.save(backgroundPath));
        backend.setAppearanceEnabled(true);
        QVERIFY(backend.setAppearanceImage(QUrl::fromLocalFile(backgroundPath)));
        QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        // Keeping fails (a full disk at the manifest): the file is saved, but
        // nothing is deleted and the recording stays open (PR #203 review).
        SnapTray::RecordingProjects::failNextManifestWriteForTests();
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 30000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        saveAs(backend, savedSpy.first().at(0).toString(), QStringLiteral("failed-keep.mp4"));
        QCOMPARE(closedSpy.count(), 0);
        QVERIFY(backend.errorMessage().contains(QStringLiteral("editable project")));
        QVERIFY(QFileInfo::exists(inputPath));
        QVERIFY(QFileInfo::exists(sidecar));
        QVERIFY(SnapTray::RecordingProjects::list().isEmpty());
        // Saving again keeps it.
        savedSpy.clear();
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 30000);
        const QString exported = savedSpy.first().at(0).toString();
        QVERIFY(exported != inputPath);
        saveAs(backend, exported, QStringLiteral("first.mp4"));
        QCOMPARE(closedSpy.count(), 1);
    }
    QList<SnapTray::RecordingProject> projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);
    SnapTray::RecordingProject project = projects.first();
    QVERIFY(!QFileInfo::exists(inputPath));
    QVERIFY(!QFileInfo::exists(sidecar));
    QVERIFY(QFileInfo::exists(project.videoPath()));
    QVERIFY(QFileInfo::exists(project.videoPath() + QLatin1String(SnapTray::KeyTimelineSidecar::kSuffix)));
    // A thumbnail where a frame reader exists (not on Windows yet: the
    // library shows a placeholder there).
    if (IVideoFrameReader::create()) QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(project.thumbnailPath()), 10000);
    QCOMPARE(project.savedPath, directory.filePath(QStringLiteral("first.mp4")));
    QCOMPARE(SnapTray::RecordingRecipe::editState(project.recipe)->trimStart, trimStart);
    // The background is the project's own copy, so the original can go.
    const QString ownedBackground = SnapTray::RecordingRecipe::editState(project.recipe)->appearance.imagePath;
    QVERIFY2(SnapTray::RecordingProjects::contains(ownedBackground), qPrintable(ownedBackground));
    QVERIFY(QFileInfo::exists(ownedBackground));
    QVERIFY(QFile::remove(backgroundPath));

    // Reopened and closed as it was saved: there is nothing to lose, so
    // closing does not ask "Close without saving your changes?". A change
    // still asks, and undoing it back to the saved edits does not.
    {
        RecordingPreviewBackend backend(project.videoPath(), true);
        backend.setProject(project);
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(duration);
        QVERIFY(!backend.projectLoading());
        QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
        backend.setTrimEnd(duration - 2 * kFrameIntervalMs);
        backend.commitTrimEdit(); // as the timeline does when a drag ends
        backend.requestDiscard();
        QVERIFY(backend.discardConfirmationPending());
        backend.cancelDiscard();
        backend.undo();
        QCOMPARE(backend.trimStart(), trimStart);
        backend.requestDiscard();
        QVERIFY(!backend.discardConfirmationPending());
        QCOMPARE(closedSpy.count(), 1);
        QCOMPARE(closedSpy.first().at(0).toBool(), false);
        QVERIFY(QFileInfo::exists(project.videoPath()));
    }

    // Reopened: the edits come back once the player has reported the size
    // and length (with their notifications, PR #203 review), undo starts
    // there, and saving updates it.
    {
        // What the next recording would use, before the project is opened.
        const QJsonObject rememberedLook = settings.appearance();
        QVERIFY(!SnapTray::RecordingProjects::contains(
            SnapTray::RecordingAppearance::fromJson(rememberedLook).imagePath));
        RecordingPreviewBackend backend(project.videoPath(), true);
        QSignalSpy projectSpy(&backend, &RecordingPreviewBackend::projectChanged);
        QSignalSpy sizeSpy(&backend, &RecordingPreviewBackend::videoSizeChanged);
        backend.setProject(project);
        QCOMPARE(projectSpy.count(), 1);
        QVERIFY(backend.isProject());
        QCOMPARE(backend.trimStart(), qint64(0)); // waits for the player
        // Saving now would export without the project's edits (PR #203 review).
        QVERIFY(backend.projectLoading());
        {
            QSignalSpy early(&backend, &RecordingPreviewBackend::saveRequested);
            backend.save();
            QVERIFY(!backend.isProcessing());
            QTest::qWait(50);
            QCOMPARE(early.count(), 0);
        }
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(duration);
        QVERIFY(!backend.projectLoading());
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(backend.trimStart(), trimStart);
        QVERIFY(!backend.canUndo());
        QCOMPARE(backend.appearanceImagePath(), ownedBackground);
        // Opening a project is not a choice for the next recording, and its
        // own background image never becomes the remembered one (PR #203 review).
        QCOMPARE(settings.appearance(), rememberedLook);
        backend.setAppearancePadding(int(SnapTray::RecordingAppearance::Amount::Small));
        QVERIFY(!SnapTray::RecordingProjects::contains(
            SnapTray::RecordingAppearance::fromJson(settings.appearance()).imagePath));
        QCOMPARE(SnapTray::RecordingAppearance::fromJson(settings.appearance()).imagePath,
                 SnapTray::RecordingAppearance::fromJson(rememberedLook).imagePath);

        // Updating the project fails: the preview stays open with the edits,
        // and a new background image never replaces the saved one before the
        // manifest is written (PR #203 review).
        const QString newBackgroundPath = directory.filePath(QStringLiteral("background2.png"));
        QImage newBackground(16, 16, QImage::Format_RGB32);
        newBackground.fill(Qt::green);
        QVERIFY(newBackground.save(newBackgroundPath));
        QVERIFY(backend.setAppearanceImage(QUrl::fromLocalFile(newBackgroundPath)));
        backend.setTrimEnd(duration - 2 * kFrameIntervalMs);
        QSignalSpy closedSpy(&backend, &RecordingPreviewBackend::closed);
        QSignalSpy failSpy(&backend, &RecordingPreviewBackend::saveRequested);
        SnapTray::RecordingProjects::failNextManifestWriteForTests();
        backend.save();
        WAIT_FOR_EXPORT(backend, failSpy, 30000);
        saveAs(backend, failSpy.first().at(0).toString(), QStringLiteral("failed-update.mp4"));
        QCOMPARE(closedSpy.count(), 0);
        QVERIFY(backend.errorMessage().contains(QStringLiteral("could not be updated")));
        QCOMPARE(SnapTray::RecordingProjects::load(project.dir)->savedPath, project.savedPath);
        QVERIFY(QFileInfo::exists(ownedBackground));
        QCOMPARE(QImage(ownedBackground).pixelColor(0, 0), QColor(Qt::blue)); // still the saved image
        QCOMPARE(SnapTray::RecordingRecipe::editState(SnapTray::RecordingProjects::load(project.dir)->recipe)
                     ->appearance.imagePath,
                 ownedBackground);
        QCOMPARE(QDir(project.dir).entryList({QStringLiteral("background*")}, QDir::Files).size(), 1);

        // An unedited save is handed a copy: the project keeps its recording.
        backend.setAppearanceEnabled(false); // a look Reset keeps
        backend.resetEdits();
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 30000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        const QString handed = savedSpy.first().at(0).toString();
        QVERIFY(handed != project.videoPath());
        QVERIFY(!SnapTray::RecordingProjects::contains(handed));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        QVERIFY(!QFileInfo::exists(handed));
        QVERIFY(QFileInfo::exists(project.videoPath()));

        backend.setTrimEnd(duration - kFrameIntervalMs);
        savedSpy.clear();
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 30000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        saveAs(backend, savedSpy.first().at(0).toString(), QStringLiteral("second.mp4"));
    }
    projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);
    project = projects.first();
    QVERIFY(QFileInfo::exists(project.videoPath()));
    QVERIFY(QFileInfo::exists(project.videoPath() + QLatin1String(SnapTray::KeyTimelineSidecar::kSuffix)));
    // The current and previous manifests must both keep their owned images.
    const QString newOwned = SnapTray::RecordingRecipe::editState(project.recipe)->appearance.imagePath;
    QVERIFY(SnapTray::RecordingProjects::contains(newOwned));
    QVERIFY(newOwned != ownedBackground);
    QVERIFY(QFileInfo::exists(ownedBackground));
    QStringList expectedImages{QFileInfo(newOwned).fileName(), QFileInfo(ownedBackground).fileName()};
    expectedImages.sort();
    QCOMPARE(QDir(project.dir).entryList({QStringLiteral("background*")}, QDir::Files), expectedImages);
    QFile previousManifest(QDir(project.dir).filePath(QStringLiteral("manifest.prev.json")));
    QVERIFY(previousManifest.open(QIODevice::ReadOnly));
    const auto previousRecipe = QJsonDocument::fromJson(previousManifest.readAll()).object()
        .value(QStringLiteral("recipe")).toObject();
    const auto previousState = SnapTray::RecordingRecipe::editState(previousRecipe);
    QVERIFY(previousState);
    QCOMPARE(previousState->appearance.imagePath, ownedBackground);
    QVERIFY(!QImage(previousState->appearance.imagePath).isNull());
    QCOMPARE(project.savedPath, directory.filePath(QStringLiteral("second.mp4")));
    const auto state = SnapTray::RecordingRecipe::editState(project.recipe);
    QCOMPARE(state->trimStart, qint64(0));
    QCOMPARE(state->trimEnd, duration - kFrameIntervalMs);

    // Closing a project without saving names its recording, which the app
    // never deletes (MainApplication checks RecordingProjects::contains).
    {
        RecordingPreviewBackend backend(project.videoPath(), true);
        backend.setProject(project);
        QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
        backend.discard();
        QCOMPARE(discarded.count(), 1);
        QVERIFY(SnapTray::RecordingProjects::contains(discarded.first().first().toString()));
    }

    // A new unedited save with keeping on is handed a copy too, so the
    // recording and its sidecars still move into a new project.
    const QString plainPath = directory.filePath(QStringLiteral("plain.mp4"));
    const QString plainError = createRecording(plainPath, 0);
    QVERIFY2(plainError.isEmpty(), qPrintable(plainError));
    {
        QFile file(plainPath + QLatin1String(SnapTray::KeyTimelineSidecar::kSuffix));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    {
        RecordingPreviewBackend backend(plainPath);
        backend.setSelectedFormat(RecordingPreviewBackend::MP4);
        backend.updateVideoSize(kFrameSize);
        backend.updateDuration(duration);
        QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
        backend.save();
        WAIT_FOR_EXPORT(backend, savedSpy, 30000);
        const QString handed = savedSpy.first().at(0).toString();
        QVERIFY(handed != plainPath);
        saveAs(backend, handed, QStringLiteral("plain-saved.mp4"));
    }
    QVERIFY(!QFileInfo::exists(plainPath));
    QVERIFY(QFileInfo::exists(directory.filePath(QStringLiteral("plain-saved.mp4"))));
    projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 2);
    QVERIFY(QFileInfo::exists(projects.first().videoPath() + QLatin1String(SnapTray::KeyTimelineSidecar::kSuffix)));
}

// PR #200 review: a plain trim (no cuts) still bounds the hints. A shortcut
// pressed at 100 ms is not in a recording trimmed to start at 200 ms, in the
// preview or the output; and the preview's cached renderer follows changes.
void tst_RecordingPreviewExport::keysBeforeTheTrimStayOut()
{
    const QSize sourceSize(320, 240);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    {
        SnapTray::KeyTimelineWriter writer(SnapTray::KeyTimelineSidecar::pathFor(inputPath));
        QVERIFY(writer.open({SnapTray::KeyRecordingMode::Shortcuts, false}));
        writer.add({100, Qt::Key_C, Qt::ControlModifier, {}});
        QVERIFY(writer.finish());
    }
    const QJsonObject remembered = RecordingSettingsManager::instance().keyOverlay();
    auto restore = qScopeGuard([remembered]() { RecordingSettingsManager::instance().setKeyOverlay(remembered); });
    RecordingSettingsManager::instance().setKeyOverlay({});
    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(backend.keyOverlayActive());
    const auto hintIn = [](const QImage& image) {
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x) {
                const QColor c = image.pixelColor(x, y);
                if (!(c.red() > 150 && c.green() < 100 && c.blue() < 100)) return true;
            }
        return false;
    };
    RecordingKeyOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(QPointF(0, 0), QSizeF(sourceSize)));
    const auto paintAt = [&](qint64 ms) {
        overlay.setPosition(ms);
        QImage image(sourceSize, QImage::Format_RGB32);
        image.fill(Qt::red);
        QPainter painter(&image);
        overlay.paint(&painter);
        painter.end();
        return image;
    };
    QVERIFY(hintIn(paintAt(250))); // untrimmed: the hint lasts past 250 ms
    backend.setTrimStart(200);
    QVERIFY(!hintIn(paintAt(250)));
    backend.setTrimStart(0);
    QVERIFY(hintIn(paintAt(250))); // the cached renderer follows the trim back
    backend.setTrimStart(200);

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    const QImage first = animationFrameAt(savedSpy.first().at(0).toString(), 50); // source 250 ms
    QVERIFY(!first.isNull());
    QVERIFY2(!hintIn(first), "a hint for a key pressed before the trim start");
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
}

void tst_RecordingPreviewExport::pointerMovesOverAStillPicture()
{
    // Source frames at 0-300 ms, then nothing until 1000 ms (a static screen
    // with a variable-frame-rate source); the pointer moves at 600 ms.
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    {
        std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
        QVERIFY(encoder);
        QVERIFY(encoder->start(inputPath, sourceSize, kFrameRate));
        QImage frame(sourceSize, QImage::Format_ARGB32);
        frame.fill(Qt::green);
        for (const qint64 ms : {0, 100, 200, 300, 1000, 1100}) {
            const qint64 before = encoder->framesWritten();
            QElapsedTimer wait;
            wait.start();
            do {
                encoder->writeFrame(frame, ms);
                if (encoder->framesWritten() != before) break;
                QTest::qWait(5);
            } while (wait.elapsed() < 2000);
        }
        QSignalSpy finished(encoder.get(), &IVideoEncoder::finished);
        encoder->finish();
        QVERIFY(!finished.isEmpty() || finished.wait(10000));
    }
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(inputPath));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = sourceSize;
        info.shapesAvailable = true;
        QVERIFY(writer.open(info));
        QImage shape(kPointerSide, kPointerSide, QImage::Format_ARGB32_Premultiplied);
        shape.fill(kPointerColor);
        writer.addShape({1, QPoint(0, 0), shape});
        writer.addSample({0, QPoint(20, 20), true, 1});
        writer.addSample({600, QPoint(110, 80), true, 1});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(1200);
    if (!backend.cursorEffectsAvailable()) {
        QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
    }
    backend.setShowCursor(true);
    backend.setCursorSmoothing(0);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    auto reader = IVideoFrameReader::create();
    if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
    QVERIFY(reader->load(savedSpy.first().at(0).toString()));
    const QPoint early = pointerTopLeft(reader->frameAt(250));
    const QPoint moved = pointerTopLeft(reader->frameAt(800));
    QVERIFY2((early - QPoint(20, 20)).manhattanLength() <= 2, qPrintable(QString::number(early.x())));
    // Without filling the gap, 800 ms would still show the 300 ms frame.
    QVERIFY2((moved - QPoint(110, 80)).manhattanLength() <= 2,
             qPrintable(QStringLiteral("%1,%2").arg(moved.x()).arg(moved.y())));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::zoomMatchesAcrossPreviewAndOutputs_data()
{
    QTest::addColumn<int>("format");
    QTest::newRow("mp4") << int(RecordingPreviewBackend::MP4);
    QTest::newRow("gif") << int(RecordingPreviewBackend::GIF);
    QTest::newRow("webp") << int(RecordingPreviewBackend::WebP);
}

void tst_RecordingPreviewExport::zoomMatchesAcrossPreviewAndOutputs()
{
    // The pointer is the marker: zoomed 2x through a crop and trim, it must
    // land at the same place in the preview's viewport and in every output.
    QFETCH(int, format);
    const QSize sourceSize(160, 120);
    const QRect crop(20, 10, 120, 100);
    constexpr qint64 kTrimStart = 300;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    QVERIFY(writePointerSidecar(inputPath, sourceSize));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(format);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    if (!backend.zoomAvailable()) QSKIP("This platform's MP4 transcoder cannot draw zooms yet");
    backend.setShowCursor(true);
    backend.setCursorScale(1.0);
    backend.setCursorSmoothing(0);
    backend.setClickStyle(0);
    backend.setCropRect(crop);
    backend.setTrimStart(kTrimStart);
    backend.setTrimEnd(900);
    const int index = backend.addZoomAt(350);
    QCOMPARE(index, 0);
    QVERIFY(backend.setZoomRange(0, 350, 850));
    backend.setZoomScale(0, 2.0);
    backend.setZoomFocusFromView(0, QPointF(80, 60), QRectF(QPointF(0, 0), QSizeF(sourceSize)));

    // Preview: a 60x50 view centred on (80,60), inside the crop.
    const QRectF contentRect(QPointF(0, 0), QSizeF(sourceSize));
    QCOMPARE(backend.zoomViewportInView(700, contentRect), QRectF(50, 35, 60, 50));
    // After it has eased out (850 + 600 ms): the whole crop again.
    QCOMPARE(backend.zoomViewportInView(1500, contentRect), QRectF(crop));

    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    const QString output = savedSpy.first().at(0).toString();
    QImage frame;
    const qint64 editedMs = 700 - kTrimStart;
    if (format == RecordingPreviewBackend::MP4) {
        auto reader = IVideoFrameReader::create();
        if (!reader) QSKIP("No frame reader to inspect the MP4 on this platform");
        QVERIFY(reader->load(output));
        frame = reader->frameAt(editedMs);
    } else {
        frame = animationFrameAt(output, editedMs);
    }
    QCOMPARE(frame.size(), crop.size());
    // Source (100,70) in view (50,35,60,50) at 2x: output (100,70); the 10 px pointer is 20 px.
    const QPoint actual = pointerTopLeft(frame);
    QVERIFY2((actual - QPoint(100, 70)).manhattanLength() <= 3,
             qPrintable(QStringLiteral("%1,%2").arg(actual.x()).arg(actual.y())));
    int magenta = 0;
    for (int y = 0; y < frame.height(); ++y)
        for (int x = 0; x < frame.width(); ++x) {
            const QColor c = frame.pixelColor(x, y);
            magenta += c.red() > 170 && c.blue() > 170 && c.green() < 100 ? 1 : 0;
        }
    QVERIFY2(magenta > 250, qPrintable(QString::number(magenta))); // ~20x20, not 10x10: zoomed
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

void tst_RecordingPreviewExport::savingOverTheSourceKeepsTheSavedFile()
{
    // PR #168 review: choosing the recording's own path in the save dialog
    // replaced it with the export, and then the source clean-up deleted it.
    const QSize sourceSize(160, 120);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createRecording(inputPath, 0, sourceSize);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));

    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(sourceSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setTrimStart(200);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 20000);
    QCOMPARE(savedSpy.count(), 1);
    const QString exported = savedSpy.first().at(0).toString();
    QVERIFY(exported != inputPath);
    // What the save dialog does when the user picks the recording's path.
    QVERIFY(QFile::remove(inputPath));
    QVERIFY(QFile::rename(exported, inputPath));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, inputPath);
    QVERIFY2(QFileInfo::exists(inputPath), "the saved recording was deleted");
    QVERIFY(QFileInfo(inputPath).size() > 0);
}

void tst_RecordingPreviewExport::smartSaveWithoutRoomSavesAsRecorded()
{
    // PR #171 review: an unedited recording above the quality target is
    // re-encoded into a second file, which skipped the free-space check.
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString inputPath = directory.filePath(QStringLiteral("recording.mp4"));
    const QString fixtureError = createNoiseRecording(inputPath);
    QVERIFY2(fixtureError.isEmpty(), qPrintable(fixtureError));
    auto restore = qScopeGuard([]() {
        RecordingPreviewBackend::transcoderFactoryOverride() = {};
        RecordingPreviewBackend::outputQualityOverride() = {};
        RecordingPreviewBackend::freeBytesForPathOverride() = {};
    });
    const auto log = std::make_shared<FakeTranscodeLog>();
    RecordingPreviewBackend::transcoderFactoryOverride() = [log]() {
        return std::unique_ptr<IVideoTranscoder>(new FakeTranscoder(FakeTranscodeOutcome::Real, QString(), log));
    };
    RecordingPreviewBackend::outputQualityOverride() = []() { return 0; };
    // Just past the floor: not enough for a second copy of the recording.
    RecordingPreviewBackend::freeBytesForPathOverride() = [](const QString&) {
        return SnapTray::DiskSpaceGuard::kFloorBytes + 1024;
    };
    RecordingPreviewBackend backend(inputPath);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kNoiseSize);
    backend.updateDuration(kNoiseFrameCount * kFrameIntervalMs);
    QSignalSpy savedSpy(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save();
    WAIT_FOR_EXPORT(backend, savedSpy, 60000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(savedSpy.count(), 1);
    // Saved as recorded, without starting an export.
    QCOMPARE(savedSpy.first().at(0).toString(), inputPath);
    QVERIFY(!log->started.load());
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}

QTEST_MAIN(tst_RecordingPreviewExport)
#include "tst_RecordingPreviewExport.moc"

void tst_RecordingPreviewExport::closeOutcomes_data()
{
    QTest::addColumn<int>("action");
    QTest::newRow("close") << 0;
    QTest::newRow("discard") << 1;
    QTest::newRow("save") << 2;
    QTest::newRow("processing-close") << 3;
}

void tst_RecordingPreviewExport::closeOutcomes()
{
    QFETCH(int, action);
    RecordingPreviewBackend backend("temporary.mp4");
    QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QSignalSpy saved(&backend, &RecordingPreviewBackend::saveRequested);
    if (action == 3) backend.m_isProcessing = true;
    if (action == 1) backend.discard();
    else if (action == 2) {
        // An unedited MP4 save is decided on a worker; with no transcoder
        // available it saves the original as is.
        auto restore = qScopeGuard([]() { RecordingPreviewBackend::transcoderFactoryOverride() = {}; });
        RecordingPreviewBackend::transcoderFactoryOverride() = []() { return std::unique_ptr<IVideoTranscoder>(); };
        backend.save();
        QTRY_COMPARE(saved.count(), 1);
        QCOMPARE(closed.count(), 0);  // waits for the save outcome
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
        QTRY_COMPARE(closed.count(), 1);
    } else backend.close();
    QCOMPARE(closed.count(), action == 3 ? 0 : 1);
    QCOMPARE(discarded.count(), action < 2 ? 1 : 0);
    QCOMPARE(saved.count(), action == 2 ? 1 : 0);
    if (action == 2) {
        QCOMPARE(saved.first().at(1).toSize(), QSize());
    }
    if (action == 3) {
        backend.m_isProcessing = false;
        backend.close();
    }
    QCOMPARE(closed.first().first().toBool(), action == 2);
    backend.close();
    backend.discard();
    backend.save();
    QCOMPARE(closed.count(), 1);
    QCOMPARE(discarded.count(), action == 2 ? 0 : 1);
    QCOMPARE(saved.count(), action == 2 ? 1 : 0);
}

void tst_RecordingPreviewExport::importedAudioSurvivesSourceRemovalAndProjectReopen()
{
    QTemporaryDir dir;
    const QString source = dir.filePath("recording.mp4");
    QVERIFY(createRecording(source, 0, kFrameSize, true).isEmpty());
    const QString wav = dir.filePath("music.wav");
    // 44.1 kHz mono is intentionally different from the owned PCM format.
    QByteArray pcm(44100 * 2, '\0');
    for (int i = 0; i < 44100; ++i)
        qToLittleEndian<qint16>(qint16(4000 * std::sin(i * 2 * 3.141592653589793 * 440 / 44100)), pcm.data() + i * 2);
    QByteArray header(44, '\0');
    std::memcpy(header.data(), "RIFF", 4); qToLittleEndian<quint32>(36 + pcm.size(), header.data() + 4);
    std::memcpy(header.data() + 8, "WAVEfmt ", 8); qToLittleEndian<quint32>(16, header.data() + 16);
    qToLittleEndian<quint16>(1, header.data() + 20); qToLittleEndian<quint16>(1, header.data() + 22);
    qToLittleEndian<quint32>(44100, header.data() + 24); qToLittleEndian<quint32>(88200, header.data() + 28);
    qToLittleEndian<quint16>(2, header.data() + 32); qToLittleEndian<quint16>(16, header.data() + 34);
    std::memcpy(header.data() + 36, "data", 4); qToLittleEndian<quint32>(pcm.size(), header.data() + 40);
    { QFile file(wav); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(header); file.write(pcm); }
    RecordingPreviewBackend backend(source);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.updateVideoSize(kFrameSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    QVERIFY(backend.audioClipsAvailable());
    // Block the mixed-audio cache staging path. A retry must not append a
    // second copy of the same audio to the project's imported clip archive.
    const QString blocked = source + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix) + ".part";
    QVERIFY(QDir().mkdir(blocked));
    backend.addAudioClip(QUrl::fromLocalFile(wav));
    QTRY_VERIFY_WITH_TIMEOUT(!backend.importingAudio(), 20000);
    QVERIFY(!backend.errorMessage().isEmpty());
    QVERIFY(backend.audioClips().isEmpty());
    QVERIFY(!QFileInfo::exists(source + QLatin1String(SnapTray::AudioClipTrack::kSuffix)));
    QVERIFY(QDir().rmdir(blocked));
    backend.clearError();
    backend.addAudioClip(QUrl::fromLocalFile(wav));
    QTRY_VERIFY_WITH_TIMEOUT(!backend.importingAudio(), 20000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(backend.audioClips().size(), 1);
    const auto& imported = backend.m_audioClips.clips[0];
    // Media Foundation returns 47,999 samples and AVFoundation 47,983 for
    // this source. Permit less than one millisecond of native conversion
    // tail difference; the editor must still include every returned sample.
    constexpr qint64 kResamplerTailTolerance = SnapTray::AudioTracks::kSampleRate / 1000;
    QVERIFY2(qAbs(imported.assetFrames - 48000) < kResamplerTailTolerance,
             qPrintable(QString::number(imported.assetFrames)));
    QVERIFY(imported.durationMs() >= 1000 && imported.durationMs() <= 1001);
    QCOMPARE(imported.endMs, qMin(backend.duration(), imported.durationMs()));
    // A decoder/sink cancellation after writing some PCM must roll back the
    // append, preserving every asset that existing edits reference.
    QFile archive(source + QLatin1String(SnapTray::AudioClipTrack::kSuffix));
    QVERIFY(archive.open(QIODevice::ReadOnly));
    const auto beforeImport = archive.readAll(); archive.close();
    int cancellationChecks = 0;
    QString importError;
    QVERIFY(!SnapTray::importAudioClip(wav, source, importError, [&] { return ++cancellationChecks >= 3; }));
    QVERIFY(cancellationChecks >= 3);
    QVERIFY(archive.open(QIODevice::ReadOnly));
    QCOMPARE(archive.readAll(), beforeImport); archive.close();
    QVERIFY(QFile::remove(wav));
    QVERIFY(QFileInfo::exists(source + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix)));
    backend.undo(); QVERIFY(backend.audioClips().isEmpty());
    backend.redo(); QCOMPARE(backend.audioClips().size(), 1);
    QVERIFY(backend.setAudioClipRange(0, 100, 800));
    backend.setAudioClipOption(0, "gainDb", -6);
    backend.setAudioClipOption(0, "loop", true);
    backend.show();
    QVERIFY(backend.m_view);
    QVERIFY(backend.m_view->rootObject());
    QVERIFY(backend.m_view->rootObject()->findChild<QObject*>("previewAudioClipPanel"));
    QVERIFY(backend.m_view->rootObject()->findChild<QObject*>("previewAddAudioClip"));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(!backend.audioClipsAvailable());
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    backend.splitAt(500); backend.setPartSpeed(1, 2.0);
    QSignalSpy saved(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save(); WAIT_FOR_EXPORT(backend, saved, 60000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(saved.count(), 1);
    const QString exported = saved[0][0].toString();
    auto transcoder = IVideoTranscoder::create();
    QVERIFY(transcoder->probe(exported).hasAudio);
    int peak = 0;
    QString decodeError;
    QVERIFY(SnapTray::decodeAudioFile(exported, [&](const QByteArray& samples, std::optional<qint64>) {
        for (int i = 0; i < samples.size() / 2; ++i) peak = qMax(peak, qAbs(int(qFromLittleEndian<qint16>(samples.constData() + i * 2))));
        return true;
    }, decodeError));
    QVERIFY2(peak > 500, qPrintable(QString::number(peak)));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
    const QString projectRoot = dir.filePath("projects");
    SnapTray::RecordingProjects::setRootForTests(projectRoot);
    const auto resetRoot = qScopeGuard([] { SnapTray::RecordingProjects::setRootForTests({}); });
    const auto project = SnapTray::RecordingProjects::create(source, true, backend.currentRecipe(), {}, backend.duration(), {});
    QVERIFY(project);
    QVERIFY(QFileInfo::exists(project->videoPath() + QLatin1String(SnapTray::AudioClipTrack::kSuffix)));
    const auto loaded = SnapTray::RecordingProjects::load(project->dir);
    QVERIFY(loaded);
    const auto edit = SnapTray::RecordingRecipe::editState(loaded->recipe);
    QVERIFY(edit); QVERIFY(edit->audioClips == backend.m_audioClips);
    SnapTray::AudioTrackMixer mixer(project->videoPath(), {});
    QVERIFY(mixer.setClips(edit->audioClips));
    QVERIFY(!mixer.read(500 * 48, 4800).isEmpty());
    backend.removeAudioClip(0); QVERIFY(backend.audioClips().isEmpty());
    backend.undo(); QCOMPARE(backend.audioClips().size(), 1);
    RecordingPreviewBackend recovered(source);
    QCOMPARE(recovered.audioClips().size(), 1);
    // Reopening a missing or truncated import archive keeps the recipe and
    // reports the unavailable asset instead of silently dropping the clip.
    const QString archivePath = project->videoPath() + QLatin1String(SnapTray::AudioClipTrack::kSuffix);
    for (const bool missing : {false, true}) {
        if (missing) QVERIFY(QFile::remove(archivePath));
        else { QFile damaged(archivePath); QVERIFY(damaged.open(QIODevice::ReadWrite)); QVERIFY(damaged.resize(20)); }
        RecordingPreviewBackend broken(project->videoPath());
        broken.updateVideoSize(kFrameSize);
        broken.updateDuration(backend.duration());
        broken.setProject(*project);
        broken.show();
        QTRY_VERIFY(!broken.projectLoading());
        // Each editor must keep its own commands, even with the same QML engine.
        QVERIFY(broken.m_view && broken.m_view->rootObject());
        QCOMPARE(broken.m_view->rootObject()->property("previewBackend").value<QObject*>(), &broken);
        QCOMPARE(backend.m_view->rootObject()->property("previewBackend").value<QObject*>(), &backend);
        QCOMPARE(broken.audioClips().size(), 1);
        QTRY_VERIFY(broken.errorMessage().contains("missing or damaged"));
        SnapTray::AudioTrackMixer unavailable(project->videoPath(), {});
        QVERIFY(!unavailable.setClips(edit->audioClips));
        const auto stillSaved = SnapTray::RecordingProjects::load(project->dir);
        QVERIFY(stillSaved);
        QCOMPARE(stillSaved->recipe, project->recipe);
    }
    QVERIFY(SnapTray::RecordingProjects::remove(*project));
}

void tst_RecordingPreviewExport::pausedShapeUsesDisplayedFrame()
{
    QTemporaryDir dir;
    const QString source = dir.filePath("paused.mp4");
    QVERIFY(createRecording(source, 0, kFrameSize, false).isEmpty());
    RecordingPreviewBackend backend(source);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.show();
    auto* root = backend.m_view->rootObject();
    QVERIFY(root);
    auto* player = root->findChild<VideoPlaybackItem*>("previewVideoPlayer");
    QVERIFY(player);
    QTRY_VERIFY(!player->contentRect().isEmpty());
    player->pause();
    backend.editZoom([](SnapTray::ZoomTrack& zoom) {
        zoom.setSegments({{600, 1200, 2.0, QPointF(32, 24), true}});
    });
    player->seek(300);
    // Deliver the held source frame directly. A paused native decoder may
    // have no new pixel buffer when the seek completes.
    QImage held(kFrameSize, QImage::Format_ARGB32);
    held.fill(Qt::red);
    QVERIFY(QMetaObject::invokeMethod(player, "onFrameReady", Q_ARG(QImage, held), Q_ARG(qint64, 0)));
    QCOMPARE(player->framePosition(), 300);
    backend.updatePosition(200); // Simulate a delayed playhead notification.
    const QRectF sourceRect{QPointF(), QSizeF(kFrameSize)};
    const auto shown = backend.zoomViewportInView(player->framePosition(), sourceRect);
    QVERIFY(shown != backend.zoomViewportInView(backend.position(), sourceRect));
    const QRectF picture(0, 0, 400, 300);
    QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle, {0, 0}, {400, 300}, picture), 0);
    const auto segment = backend.shapeTrack().segments.front();
    QCOMPARE(segment.shape.from, shown.topLeft());
    QCOMPARE(segment.shape.to, shown.bottomRight());
    QCOMPARE(segment.startMs, player->framePosition());
    backend.updatePosition(300);
    QCOMPARE(backend.shapePointsInView(0, picture)["from"].toPointF(), picture.topLeft());

    // During normal playback the picture timestamp and playhead can differ.
    player->play();
    player->pause();
    const qint64 pausedAt = player->position();
    const qint64 pictureAt = pausedAt > 0 ? 0 : 300;
    QVERIFY(QMetaObject::invokeMethod(player, "onFrameReady", Q_ARG(QImage, held), Q_ARG(qint64, pictureAt)));
    QCOMPARE(player->framePosition(), pictureAt);
    backend.updatePosition(pictureAt);
    QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle, {0, 0}, {400, 300}, picture), 1);
    QCOMPARE(backend.shapeTrack().segments.back().startMs, pausedAt);
}

void tst_RecordingPreviewExport::shapesMapThroughZoomAndRenderInPreview()
{
    QTemporaryDir dir;
    const QString source = dir.filePath("shapes.mp4");
    QVERIFY(createRecording(source, 0, kFrameSize, false).isEmpty());
    RecordingPreviewBackend backend(source);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrameSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.m_zoom.setSegments({{0, 1000, 2.0, QPointF(kFrameSize.width()/2, kFrameSize.height()/2), true}});
    backend.updatePosition(500);
    const QRectF picture(0, 0, 400, 300);
    const QPointF from(100, 100), to(250, 200);
    QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle, from, to, picture), 0);
    auto points = backend.shapePointsInView(0, picture);
    QVERIFY(QLineF(points["from"].toPointF(), from).length() < 0.001);
    QVERIFY(QLineF(points["to"].toPointF(), to).length() < 0.001);
    backend.setShapeOption(0, "space", 1);
    points = backend.shapePointsInView(0, picture);
    QVERIFY(QLineF(points["from"].toPointF(), from).length() < 0.001);
    backend.updatePosition(1100); // screen coordinates stay fixed after zoom out
    points = backend.shapePointsInView(0, picture);
    QVERIFY(QLineF(points["to"].toPointF(), to).length() < 0.001);
    backend.undo();
    QCOMPARE(backend.shapeTrack().segments[0].space, SnapTray::ShapeSegment::Content);
    backend.redo();
    QCOMPARE(backend.shapeTrack().segments[0].space, SnapTray::ShapeSegment::Screen);
    backend.setShapeOption(0, "fadeInMs", 0);
    backend.setShapeOption(0, "fadeOutMs", 0);
    QVERIFY(backend.setShapeRange(0, 0, 1000));
    backend.show(); QVERIFY(backend.m_view->rootObject());
    auto* root = backend.m_view->rootObject();
    QVERIFY(root->findChild<QObject*>("previewShapePanel"));
    QVERIFY(root->findChild<QObject*>("previewShapeSpace"));
    QVERIFY(root->findChild<QObject*>("previewShapeEditor"));
    auto* player = root->findChild<VideoPlaybackItem*>("previewVideoPlayer");
    QVERIFY(player);
    QTRY_VERIFY_WITH_TIMEOUT(!player->contentRect().isEmpty(), 5000);
    backend.setSelectedShape(-1);
    root->setProperty("drawingShape", int(ShapeParameters::Arrow));
    auto* draw = root->findChild<QQuickItem*>("previewShapeDrawArea");
    QVERIFY(draw); QVERIFY(draw->isVisible());
    const QPoint press = draw->mapToScene(QPointF(draw->width()*0.25, draw->height()*0.25)).toPoint();
    const QPoint release = draw->mapToScene(QPointF(draw->width()*0.65, draw->height()*0.65)).toPoint();
    QTest::mousePress(backend.m_view, Qt::LeftButton, Qt::NoModifier, press);
    QTest::mouseMove(backend.m_view, release);
    QTest::keyClick(backend.m_view, Qt::Key_Escape);
    QTest::mouseRelease(backend.m_view, Qt::LeftButton, Qt::NoModifier, release);
    QCOMPARE(backend.shapes().size(), 1); // cancelled drawing is never an undo step
    root->setProperty("drawingShape", int(ShapeParameters::Arrow));
    QTest::mousePress(backend.m_view, Qt::LeftButton, Qt::NoModifier, press);
    QTest::mouseMove(backend.m_view, release);
    QTest::mouseRelease(backend.m_view, Qt::LeftButton, Qt::NoModifier, release);
    QTRY_COMPARE(backend.shapes().size(), 2);
    backend.undo(); QCOMPARE(backend.shapes().size(), 1);
    backend.redo(); QCOMPARE(backend.shapes().size(), 2);
    backend.removeShape(1); QCOMPARE(backend.shapes().size(), 1);
    backend.setSelectedShape(0);
    backend.updatePosition(500);
    std::function<QQuickItem*(QQuickItem*)> findFade = [&](QQuickItem* item) -> QQuickItem* {
        if (item->objectName() == "previewShapefadeInMs") return item;
        for (auto* child : item->childItems()) if (auto* found = findFade(child)) return found;
        return nullptr;
    };
    auto* fade = findFade(root);
    QVERIFY(fade);
    fade->setProperty("text", "250"); fade->setProperty("edited", true);
    QVariant accepted;
    QVERIFY(QMetaObject::invokeMethod(root, "commitInspector", Q_RETURN_ARG(QVariant, accepted)));
    QVERIFY(accepted.toBool());
    QCOMPARE(backend.shapeTrack().segments[0].fadeInMs, 250);
    fade->setProperty("text", "-1"); fade->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(root, "commitInspector", Q_RETURN_ARG(QVariant, accepted)));
    QVERIFY(!accepted.toBool());
    QCOMPARE(backend.shapeTrack().segments[0].fadeInMs, 250);
    fade->setProperty("text", "0"); fade->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(root, "commitInspector", Q_RETURN_ARG(QVariant, accepted)));
    QVERIFY(accepted.toBool());
    if (!qEnvironmentVariable("SNAPTRAY_ROADMAP_UI_IMAGE").isEmpty()) {
        QTest::qWait(150);
        QVERIFY(backend.m_view->grabWindow().save(qEnvironmentVariable("SNAPTRAY_ROADMAP_UI_IMAGE")));
    }
    const auto saved = SnapTray::RecordingRecipe::editState(backend.currentRecipe());
    QVERIFY(saved); QVERIFY(saved->shapes == backend.shapeTrack());
}

void tst_RecordingPreviewExport::closeWhileAudioPending_data()
{
    QTest::addColumn<bool>("importing");
    QTest::newRow("cache") << false;
    QTest::newRow("import") << true;
}

void tst_RecordingPreviewExport::closeWhileAudioPending()
{
    QFETCH(bool, importing);
    QTemporaryDir dir;
    const QString source = dir.filePath("audio.mp4");
    QVERIFY(createRecording(source, 0, kFrameSize, true).isEmpty());
    auto backend = std::make_unique<RecordingPreviewBackend>(source);
    backend->setSelectedFormat(RecordingPreviewBackend::MP4);
    backend->updateVideoSize(kFrameSize);
    backend->updateDuration(kFrameCount * kFrameIntervalMs);
    backend->show();
    QTRY_VERIFY(backend->sourceProbeReady());
    QVERIFY(backend->sourceProbe().hasAudio);

    // Hold the pool until the preview and its result watcher have gone away.
    auto* pool = QThreadPool::globalInstance();
    const int previous = pool->maxThreadCount();
    pool->setMaxThreadCount(1);
    auto entered = std::make_shared<QSemaphore>();
    auto resume = std::make_shared<QSemaphore>();
    const auto restore = qScopeGuard([&] {
        resume->release();
        pool->setMaxThreadCount(previous);
        pool->waitForDone(kExportGateTimeoutMs);
    });
    const auto timedOut = std::make_shared<std::atomic_bool>(false);
    pool->start([entered, resume, timedOut] {
        entered->release();
        if (!resume->tryAcquire(1, kExportGateTimeoutMs)) timedOut->store(true);
    });
    QVERIFY(entered->tryAcquire(1, kExportGateTimeoutMs));
    if (importing) {
        backend->addAudioClip(QUrl::fromLocalFile(source));
    } else {
        backend->m_timeline.setSpeed(0, 2.0);
        backend->refreshPreviewAudio();
    }
    QVERIFY(backend->importingAudio());
    const auto cancelled = backend->m_audioImportCancelToken;
    QSignalSpy changed(backend.get(), &RecordingPreviewBackend::audioClipsChanged);
    backend.reset();
    QVERIFY(cancelled->load());
    resume->release();
    QVERIFY(pool->waitForDone(kExportGateTimeoutMs));
    QVERIFY(!timedOut->load());
    QCoreApplication::processEvents();
    QCOMPARE(changed.count(), 0);
    QVERIFY(!QFileInfo::exists(source + QLatin1String(SnapTray::AudioClipTrack::kSuffix)));
    QVERIFY(!QFileInfo::exists(source + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix)));
}

void tst_RecordingPreviewExport::legacyMixedAudioPreparesSpeedPreview()
{
    QTemporaryDir dir;
    const QString source = dir.filePath("legacy.mp4");
    QVERIFY(createRecording(source, 0, kFrameSize, true).isEmpty());
    RecordingPreviewBackend backend(source);
    backend.updateVideoSize(kFrameSize);
    backend.updateDuration(kFrameCount * kFrameIntervalMs);
    backend.setPartSpeed(0, 2.0);
    backend.show();
    const QString cache = source + QLatin1String(SnapTray::AudioClipTrack::kMixedSuffix);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(cache).size() > 1000, 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!backend.importingAudio(), 15000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QVERIFY(backend.m_previewAudio);
}

void tst_RecordingPreviewExport::shapesAndLoopReachEveryOutput_data()
{
    zoomMatchesAcrossPreviewAndOutputs_data();
}

void tst_RecordingPreviewExport::shapesAndLoopReachEveryOutput()
{
    const auto remembered = RecordingSettingsManager::instance().pointerEffects();
    const auto restore = qScopeGuard([remembered] { RecordingSettingsManager::instance().setPointerEffects(remembered); });
    QFETCH(int, format);
    QTemporaryDir dir;
    const QSize size(320, 240);
    const QString source = dir.filePath("shapes-loop.mp4");
    QVERIFY(createRecording(source, 0, size, false).isEmpty());
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(source));
        SnapTray::CursorTimelineInfo info; info.frameSize = size; info.shapesAvailable = true;
        QVERIFY(writer.open(info));
        QImage pointer(10, 10, QImage::Format_ARGB32_Premultiplied); pointer.fill(Qt::magenta);
        writer.addShape({1, QPoint(), pointer});
        writer.addSample({0, {20, 20}, true, 1});
        writer.addSample({400, {240, 180}, true, 1});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(source);
    backend.setSelectedFormat(format); backend.updateVideoSize(size); backend.updateDuration(1200);
    backend.setShowCursor(true); backend.setCursorSmoothing(0); backend.setClickStyle(0); backend.setLoopBack(true);
    const QRectF picture{QPointF(), QSizeF(size)};
    QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle, {80, 60}, {200, 140}, picture), 0);
    backend.setShapeOption(0, "color", QColor(Qt::cyan)); backend.setShapeOption(0, "width", 16);
    backend.setShapeOption(0, "fadeInMs", 0); backend.setShapeOption(0, "fadeOutMs", 0);
    QVERIFY(backend.setShapeRange(0, 0, 1000));
    QSignalSpy saved(&backend, &RecordingPreviewBackend::saveRequested);
    backend.save(); WAIT_FOR_EXPORT(backend, saved, 30000);
    QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
    QCOMPARE(saved.size(), 1);
    const QString output = saved[0][0].toString();
    auto reader = IVideoFrameReader::create();
    if (format == RecordingPreviewBackend::MP4) { QVERIFY(reader); QVERIFY(reader->load(output)); }
    const auto frameAt = [&](qint64 ms) { return format == RecordingPreviewBackend::MP4 ? reader->frameAt(ms) : animationFrameAt(output, ms); };
    const auto cyanBox = [](const QImage& frame) {
        QRect box;
        for (int y = 0; y < frame.height(); ++y) for (int x = 0; x < frame.width(); ++x) {
            const auto c = frame.pixelColor(x, y);
            if (c.red() < 100 && c.green() > 160 && c.blue() > 160) box |= QRect(x, y, 1, 1);
        }
        return box;
    };
    const QRect box = cyanBox(frameAt(300));
    QVERIFY2(!box.isEmpty(), qPrintable(output));
    QVERIFY(qAbs(box.left() - 80) < 5 && qAbs(box.top() - 60) < 5);
    QVERIFY(qAbs(box.right() - 200) < 5 && qAbs(box.bottom() - 140) < 5);
    const QImage tail = frameAt(1100);
    QVERIFY(cyanBox(tail).isEmpty());
    const QPoint wanted = format == RecordingPreviewBackend::MP4 ? QPoint(240, 180) : QPoint(20, 20);
    QVERIFY2((pointerTopLeft(tail) - wanted).manhattanLength() < 4,
             qPrintable(QString("tail pointer %1,%2").arg(pointerTopLeft(tail).x()).arg(pointerTopLeft(tail).y())));
    backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved);
}
