#include "RecordingInitTask.h"
#include "capture/ICaptureEngine.h"
#include "IVideoEncoder.h"
#include "encoding/NativeGifEncoder.h"
#include "encoding/WebPAnimEncoder.h"
#include "encoding/EncoderFactory.h"
#include "encoding/IntermediateQuality.h"
#include "encoding/VideoRateControl.h"
#include "utils/CoordinateHelper.h"

#ifdef Q_OS_WIN
#include "capture/WGCCaptureEngine.h"
#endif

#include <QDebug>
#include <QScreen>
#include <QDateTime>
#include <QStandardPaths>
#include <QDir>
#include <QUuid>
#include <QCoreApplication>

RecordingInitTask::Result::Result() = default;

RecordingInitTask::Result::~Result() = default;

bool RecordingInitTask::Result::beginSession()
{
    if (session.videoPath.isEmpty()) return true;
    auto lock = std::make_unique<QLockFile>(SnapTray::RecordingSession::lockPathFor(session.videoPath));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        error = RecordingInitTask::tr("Could not lock the recording session.");
        return false;
    }
    session.updatedAt = QDateTime::currentDateTime();
    QString writeError;
    if (!SnapTray::RecordingSession::write(session, &writeError)) {
        qWarning() << "RecordingManager: could not write recording session:" << writeError;
    }
    sessionLock = std::move(lock);
    return true;
}

void RecordingInitTask::Result::cleanup()
{
    audioEnabled = false;
    audioWarning.clear();
    if (captureEngine) {
        if (captureEngineStarted) {
            captureEngine->stop();
        }
        captureEngine.reset();
        captureEngineStarted = false;
    }
    if (nativeEncoder) {
        nativeEncoder->abort();
        nativeEncoder.reset();
    }
    if (gifEncoder) {
        gifEncoder->abort();
        gifEncoder.reset();
    }
    if (webpEncoder) {
        webpEncoder->abort();
        webpEncoder.reset();
    }
    if (sessionLock) {
        SnapTray::RecordingSession::remove(session.videoPath);
        sessionLock.reset();
    }
}

RecordingInitTask::RecordingInitTask(const Config& config, QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_cancelled(0)
{
    m_createGraphicsCapture = []() -> ICaptureEngine* {
#ifdef Q_OS_WIN
        return WGCCaptureEngine::isAvailable() ? new WGCCaptureEngine(nullptr) : nullptr;
#else
        return nullptr;
#endif
    };
}

RecordingInitTask::~RecordingInitTask()
{
    // Clean up any resources if initialization was cancelled or failed
    if (!m_result.success) {
        m_result.cleanup();
    }
}

void RecordingInitTask::cancel()
{
    m_cancelled.storeRelease(1);
}

void RecordingInitTask::discardResult()
{
    m_result.cleanup();
    m_result.success = false;
}

void RecordingInitTask::run()
{
    qDebug() << "RecordingInitTask::run() - BEGIN";

    // Check for early cancellation before any work
    if (isCancelled()) {
        m_result.error = "Initialization cancelled";
        emit finished();
        return;
    }

    m_result.session = m_config.session;
    if (!m_result.beginSession()) {
        emit finished();
        return;
    }

    // Step 1: Initialize capture engine
    emit progress(tr("Initializing..."));
    if (!initializeCaptureEngine()) {
        // Ensure capture resources are torn down on the worker thread that created them.
        m_result.cleanup();
        emit finished();
        return;
    }

    if (isCancelled()) {
        m_result.error = "Initialization cancelled";
        m_result.cleanup();
        emit finished();
        return;
    }

    // Step 2: Initialize audio engine (if enabled, only for MP4)
    if (m_config.audioEnabled && m_config.outputFormat == EncoderFactory::Format::MP4) {
        emit progress(tr("Setting up audio capture..."));
        initializeAudioEngine();  // Actual creation happens on main thread
    }

    if (isCancelled()) {
        m_result.error = "Initialization cancelled";
        m_result.cleanup();
        emit finished();
        return;
    }

    // Step 3: Initialize encoder
    emit progress(tr("Creating video encoder..."));
    if (!initializeEncoder()) {
        m_result.cleanup();
        emit finished();
        return;
    }

    if (isCancelled()) {
        m_result.error = "Initialization cancelled";
        m_result.cleanup();
        emit finished();
        return;
    }

    if (m_result.sessionLock && (m_result.fragmentedOutput != m_result.session.fragmented
        || !SnapTray::RecordingSession::hasSession(m_result.session.videoPath))) {
        m_result.session.fragmented = m_result.fragmentedOutput;
        m_result.session.updatedAt = QDateTime::currentDateTime();
        QString error;
        if (!SnapTray::RecordingSession::write(m_result.session, &error))
            qWarning() << "RecordingManager: could not update recording session:" << error;
    }

    // Move created QObjects to main thread before signaling completion
    // This must be done from the worker thread (which currently owns the objects)
    QThread* mainThread = QCoreApplication::instance()->thread();
    if (m_result.captureEngine) {
        m_result.captureEngine.get()->moveToThread(mainThread);
    }
    if (m_result.nativeEncoder) {
        m_result.nativeEncoder.get()->moveToThread(mainThread);
    }
    if (m_result.gifEncoder) {
        m_result.gifEncoder.get()->moveToThread(mainThread);
    }
    if (m_result.webpEncoder) {
        m_result.webpEncoder.get()->moveToThread(mainThread);
    }

    emit progress(tr("Ready"));
    m_result.success = true;
    qDebug() << "RecordingInitTask::run() - END (success)";
    emit finished();
}

bool RecordingInitTask::configureAndStartCaptureEngine()
{
    qDebug() << "RecordingInitTask: Setting region:" << m_config.region
             << "screen:" << m_config.screenInfo.name;

    if (!m_result.captureEngine->setRegion(m_config.region, m_config.screenInfo)) {
        m_result.error = "Failed to configure capture region";
        return false;
    }

    m_result.captureEngine->setFrameRate(m_config.frameRate);

    // Set windows to exclude from capture (e.g., recording UI overlays)
    m_result.captureEngine->setSeparateDisplayWindow(m_config.separateDisplayWindow);
    if (!m_config.excludedCaptureWindowIds.isEmpty()) {
        qDebug() << "RecordingInitTask: Setting" << m_config.excludedCaptureWindowIds.size() << "excluded windows";
        m_result.captureEngine->setExcludedCaptureWindowIds(m_config.excludedCaptureWindowIds);
    }

#ifdef Q_OS_WIN
    // During warm-up/countdown retain GPU surfaces; readback starts only when
    // the recording needs CPU frames (unsupported encoder or a watermark).
    m_result.captureEngine->setNativeFrameOutput(m_config.gpuEncoding && m_config.outputFormat == EncoderFactory::Format::MP4);
#endif
    qDebug() << "RecordingInitTask: Starting capture engine...";
    QString startError;
    if (!m_result.captureEngine->startCollectingError(&startError)) {
        m_result.error = startError.isEmpty()
            ? QStringLiteral("Failed to start capture engine") : startError;
        return false;
    }
    m_result.captureEngineStarted = true;
    return true;
}

bool RecordingInitTask::initializeCaptureEngine()
{
    qDebug() << "RecordingInitTask: Creating capture engine...";

#ifdef Q_OS_WIN
    if (m_config.preferGraphicsCapture) {
        m_result.captureEngine.reset(m_createGraphicsCapture());
        if (!m_result.captureEngine) {
            m_result.captureFallbackReason = QStringLiteral("WGC unavailable on this system; using DXGI/BitBlt.");
            qWarning() << "RecordingInitTask: Windows Graphics Capture unavailable, using the default engine";
        } else {
            if (configureAndStartCaptureEngine()) {
                qDebug() << "RecordingInitTask: Capture engine started:" << m_result.captureEngine->engineName();
                return true;
            }
            const auto *wgc = qobject_cast<WGCCaptureEngine *>(m_result.captureEngine.get());
            const QString reason = wgc ? wgc->lastStartError() : m_result.error;
            m_result.captureFallbackReason = QStringLiteral("WGC start failed: %1; using DXGI/BitBlt.").arg(reason);
            qWarning() << "RecordingInitTask: Windows Graphics Capture failed to start ("
                       << reason << "), using the default engine";
            m_result.captureEngine.reset();
            m_result.error.clear();
        }
    }
#endif

    // Create capture engine with nullptr parent (will be reparented on main thread)
    m_result.captureEngine.reset(m_createFallbackCapture());
    if (!m_result.captureEngine) {
        m_result.error = "Failed to create capture engine";
        return false;
    }
    if (!configureAndStartCaptureEngine()) {
        return false;
    }

    qDebug() << "RecordingInitTask: Capture engine started:"
        << m_result.captureEngine->engineName();
    return true;
}

bool RecordingInitTask::initializeAudioEngine()
{
    // Audio engine must be created on main thread due to macOS API requirements
    // (AVFoundation/ScreenCaptureKit have thread affinity requirements)
    // Just mark that audio was requested - actual creation happens in onInitializationComplete()
    qDebug() << "RecordingInitTask: Audio requested, will initialize on main thread";
    return true;
}

bool RecordingInitTask::initializeEncoder()
{
    qDebug() << "RecordingInitTask: Creating encoder...";

    const qreal dpr = m_config.screenInfo.devicePixelRatio > 0.0
        ? m_config.screenInfo.devicePixelRatio
        : 1.0;
    const QSize expectedFrameSize = CoordinateHelper::toPhysical(m_config.region.size(), dpr);
    if (expectedFrameSize != m_config.frameSize) {
        qWarning() << "RecordingInitTask: Frame size does not match capture region physical size."
                   << "region:" << m_config.region
                   << "dpr:" << dpr
                   << "expected:" << expectedFrameSize
                   << "configured:" << m_config.frameSize;
    }

    // Configure encoder
    EncoderFactory::EncoderConfig encoderConfig;
    encoderConfig.format = m_config.outputFormat;
    encoderConfig.priority = EncoderFactory::Priority::NativeFirst;
    encoderConfig.frameSize = m_config.frameSize;
    encoderConfig.frameRate = m_config.frameRate;
    encoderConfig.outputPath = m_config.outputPath;
    // A crash during recording should leave a recoverable file (#157).
    encoderConfig.fragmentedOutput = true;
    if (m_config.intermediateQuality) {
        encoderConfig.rateControl = SnapTray::VideoRateControl::ConstantQuality;
        encoderConfig.quality = SnapTray::IntermediateQuality::kConstantQualityValue;
        encoderConfig.keyFrameIntervalSeconds = SnapTray::IntermediateQuality::kKeyFrameIntervalSeconds;
    } else {
        encoderConfig.quality = m_config.quality;
    }

    // Configure audio settings for native encoder.
    // Format must match captured PCM data to avoid speed/channel distortion.
    if (m_config.audioEnabled && m_config.outputFormat == EncoderFactory::Format::MP4) {
        encoderConfig.enableAudio = true;
        encoderConfig.audioSampleRate = m_config.audioSampleRate;
        encoderConfig.audioChannels = m_config.audioChannels;
        encoderConfig.audioBitsPerSample = m_config.audioBitsPerSample;
    }

    // The MP4 encoder may take frames straight from the capture device.
    if (m_config.gpuEncoding && m_config.outputFormat == EncoderFactory::Format::MP4 && m_result.captureEngine) {
        encoderConfig.nativeFrameDevice = m_result.captureEngine->nativeFrameDevice();
    }

    // Create encoder (pass nullptr parent - will be reparented on main thread)
    auto encoderResult = m_createEncoder(encoderConfig, nullptr);

    if (!encoderResult.success) {
        m_result.error = encoderResult.errorMessage;
        return false;
    }

    m_result.usingNativeEncoder = encoderResult.isNative;
    m_result.fragmentedOutput = encoderResult.fragmentedOutput;
    m_result.audioEnabled = encoderResult.audioEnabled;
    m_result.audioWarning = encoderResult.audioWarning;
    m_result.nativeEncoder.reset(encoderResult.nativeEncoder);
    m_result.gifEncoder.reset(encoderResult.gifEncoder);
    m_result.webpEncoder.reset(encoderResult.webpEncoder);

    // Note: Audio writer will be created on main thread if needed
    // (after audio engine is created there)

    qDebug() << "RecordingInitTask: Encoder created successfully";
    return true;
}
