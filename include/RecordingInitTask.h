#ifndef RECORDINGINITTASK_H
#define RECORDINGINITTASK_H

#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QAtomicInt>
#include <QList>
#include <qwindowdefs.h>
#include <memory>
#include <QLockFile>
#include "recording/RecordingSession.h"

#include "encoding/EncoderFactory.h"
#include "capture/ICaptureEngine.h"

class QScreen;
class ICaptureEngine;
class IVideoEncoder;
class NativeGifEncoder;
class WebPAnimationEncoder;

/**
 * @brief Handles async initialization of recording components
 *
 * This class manages the heavy initialization work that would otherwise
 * block the UI thread when starting a recording. It creates and configures:
 * - Capture engine (DXGI/ScreenCaptureKit/Qt)
 * - Video encoder (native or FFmpeg)
 * - Audio capture engine (if enabled)
 */
class RecordingInitTask : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief Configuration for initialization
     */
    struct Config {
        QRect region;
        CaptureScreenInfo screenInfo;
        int frameRate = 30;
        bool audioEnabled = false;
        // Audio format for encoder configuration (must match captured PCM format).
        int audioSampleRate = 48000;
        int audioChannels = 2;
        int audioBitsPerSample = 16;
        QString outputPath;
        SnapTray::RecordingSessionInfo session;
        EncoderFactory::Format outputFormat = EncoderFactory::Format::MP4;
        QSize frameSize;
        int quality = 55;
        // Preview recordings capture a high-quality intermediate (constant
        // quality where supported, 1 s keyframes); the user's quality is then
        // applied when the preview saves. See IntermediateQuality.h.
        bool intermediateQuality = false;
        quintptr separateDisplayWindow = 0;
        QList<quintptr> excludedCaptureWindowIds; // Native capture IDs resolved on the GUI thread
        // Windows: use the captured WGC preference (enabled by default);
        // fall back to DXGI/BitBlt when WGC is unavailable or fails to start.
        bool preferGraphicsCapture = false;
        // Hand GPU frames to the MP4 encoder when it can take them (#155).
        bool gpuEncoding = true;
    };

    /**
     * @brief Result of initialization
     */
    struct Result {
        bool success = false;
        QString error;

        // Created components (ownership transfers to caller on success)
        std::unique_ptr<ICaptureEngine> captureEngine;
        std::unique_ptr<IVideoEncoder> nativeEncoder;
        std::unique_ptr<NativeGifEncoder> gifEncoder;
        std::unique_ptr<WebPAnimationEncoder> webpEncoder;

        // The init worker owns the recovery files until the manager adopts
        // a successful result. An abandoned result removes its own manifest.
        SnapTray::RecordingSessionInfo session;
        std::unique_ptr<QLockFile> sessionLock;
        bool beginSession();

        bool usingNativeEncoder = false;
        bool fragmentedOutput = false;  // crash leaves a playable prefix
        bool audioEnabled = false;
        QString audioWarning;
        QString captureFallbackReason;

        // Track started state for safe cleanup
        bool captureEngineStarted = false;

        Result();
        ~Result();

        Result(Result&&) = default;
        Result& operator=(Result&&) = default;
        Result(const Result&) = delete;
        Result& operator=(const Result&) = delete;

        // Cleanup on failure
        void cleanup();

        // Transfer ownership of initialized resources
        ICaptureEngine* releaseCaptureEngine() { return captureEngine.release(); }
        IVideoEncoder* releaseNativeEncoder() { return nativeEncoder.release(); }
        NativeGifEncoder* releaseGifEncoder() { return gifEncoder.release(); }
        WebPAnimationEncoder* releaseWebpEncoder() { return webpEncoder.release(); }
    };

    explicit RecordingInitTask(const Config &config, QObject *parent = nullptr);
    ~RecordingInitTask();

    /**
     * @brief Run the initialization synchronously (call from worker thread)
     */
    void run();

    /**
     * @brief Get the result after run() completes
     */
    Result &result() { return m_result; }
    const Result &result() const { return m_result; }

    /**
     * @brief Cancel the initialization if in progress
     */
    void cancel();

    /**
     * @brief Discard any initialized resources when result is no longer needed
     */
    void discardResult();

    /**
     * @brief Check if initialization was cancelled
     */
    bool isCancelled() const { return m_cancelled.loadAcquire() != 0; }

signals:
    /**
     * @brief Emitted during initialization with progress updates
     */
    void progress(const QString &step);

    /**
     * @brief Emitted when initialization is complete
     */
    void finished();

private:
    friend class TestRecordingStartup;
    friend class TestRecordingInitTask;
    bool initializeCaptureEngine();
    // Region, frame rate, exclusions and start() for m_result.captureEngine.
    bool configureAndStartCaptureEngine();
    bool initializeAudioEngine();
    bool initializeEncoder();

    // Factories allow deterministic fallback checks without live capture hardware.
    std::function<ICaptureEngine*()> m_createGraphicsCapture;
    std::function<ICaptureEngine*()> m_createFallbackCapture = [] { return ICaptureEngine::createBestEngine(nullptr); };
    Config m_config;
    Result m_result;
    QAtomicInt m_cancelled;
    std::function<EncoderFactory::EncoderResult(const EncoderFactory::EncoderConfig&, QObject*)>
        m_createEncoder = &EncoderFactory::create;
};

#endif // RECORDINGINITTASK_H
