#include "video/RemixedAudioPreview.h"
#include "video/FramePresentationClock.h"
#include <chrono>
#include "video/IVideoPlayer.h"

#ifdef Q_OS_WIN

#include "MediaFoundationFrameCopy_win.h"
#include "MediaFoundationReaderCallback_win.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWaitCondition>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <Mfobjects.h>
#include <propvarutil.h>

#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "propsys.lib")

namespace {
constexpr qint64 kTimeUnitsPerMillisecond = 10000;
qint64 wallTimeUs() { return std::chrono::duration_cast<std::chrono::microseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count(); }
constexpr int kBytesPerPixel = 4;
constexpr int kStrideAlignments[] = { 16, 32, 64, 128, 256 };
constexpr int kHeightAlignments[] = { 1, 2, 4, 8, 16, 32 };

struct StrideResult {
    int stride = 0;
    int usedHeight = 0;
    bool exact = false;
};

int alignUp(int value, int alignment)
{
    return ((value + alignment - 1) / alignment) * alignment;
}

StrideResult computeStrideFromLength(int width, int height, DWORD length, int defaultStride)
{
    StrideResult result{0, height, false};
    if (width <= 0 || height <= 0) {
        return result;
    }

    int minStride = width * kBytesPerPixel;
    int baseStride = defaultStride >= minStride ? defaultStride : minStride;

    for (int alignment : kHeightAlignments) {
        int alignedHeight = alignUp(height, alignment);
        if (alignedHeight <= 0) {
            continue;
        }
        if (length % static_cast<DWORD>(alignedHeight) != 0) {
            continue;
        }
        int stride = static_cast<int>(length / static_cast<DWORD>(alignedHeight));
        if (stride < minStride || (stride % kBytesPerPixel) != 0) {
            continue;
        }
        result.stride = stride;
        result.usedHeight = alignedHeight;
        result.exact = true;
        return result;
    }

    if (length < static_cast<DWORD>(baseStride * height)) {
        return result;
    }

    int maxStride = static_cast<int>(length / static_cast<DWORD>(height));
    if (maxStride <= baseStride) {
        result.stride = baseStride;
        return result;
    }

    int extraPerRow = maxStride - baseStride;
    if (extraPerRow < kBytesPerPixel) {
        result.stride = baseStride;
        return result;
    }

    for (int alignment : kStrideAlignments) {
        int candidate = alignUp(baseStride, alignment);
        if (candidate > baseStride && candidate <= maxStride) {
            result.stride = candidate;
            return result;
        }
    }

    int alignedDown = maxStride - (maxStride % kBytesPerPixel);
    result.stride = alignedDown >= minStride ? alignedDown : baseStride;
    return result;
}

}

// Forward declarations
class MediaFoundationPlayer;
class FrameReaderThread;

// Worker thread for reading video frames without blocking the UI
class FrameReaderThread : public QThread
{
    Q_OBJECT

public:
    explicit FrameReaderThread(QObject *parent = nullptr)
        : QThread(parent)
    {}

    void setReader(IMFSourceReader* reader, MediaFoundationReaderCallback* callback)
    {
        m_reader = reader;
        m_callback = callback;
    }
    void setVideoSize(QSize size) { m_videoSize = size; }
    void setStride(int stride) { m_stride = stride; }
    void setDuration(qint64 durationMs) { m_durationMs = durationMs; }
    void setPlaybackRate(float rate) {
        QMutexLocker locker(&m_waitMutex);
        m_clock.setRate(rate, wallTimeUs());
        m_wakeCondition.wakeAll();
    }
    qint64 positionMs() {
        QMutexLocker locker(&m_waitMutex);
        return qBound<qint64>(0, m_clock.positionUs(wallTimeUs()) / 1000, m_durationMs);
    }
    bool isWaitingAtEndOfStream() const
    {
        return m_waitingAtEndOfStream.load() && !m_seekRequested.load();
    }

    void requestStop() {
        QMutexLocker locker(&m_waitMutex);
        m_stopRequested = true;
        m_callback->cancel();
        m_wakeCondition.wakeAll();
    }
    void requestPause() {
        QMutexLocker locker(&m_waitMutex);
        m_clock.setPlaying(false, wallTimeUs());
        m_paused = true;
        m_wakeCondition.wakeAll();
    }
    void requestResume() {
        QMutexLocker locker(&m_waitMutex);
        m_paused = false;
        if (!m_seekRequested) m_clock.setPlaying(true, wallTimeUs());
        m_wakeCondition.wakeAll();
    }
    void requestSeek(qint64 positionMs, bool playing = false) {
        requestFrame(positionMs * kTimeUnitsPerMillisecond, false, playing);
    }
    void requestNextFrame(qint64 timestamp) {
        requestFrame(timestamp, true);
    }
    quint64 seekSerial() const { return m_seekSerial.load(); }

private:
    void requestFrame(qint64 timestamp, bool nextFrame, bool playing = false) {
        QMutexLocker locker(&m_waitMutex);
        m_clock.setPlaying(false, wallTimeUs());
        m_clock.seek(timestamp / 10, wallTimeUs());
        // EOF can park the reader before the UI receives the completion signal.
        m_paused = !playing;
        m_seekTimestamp = timestamp;
        m_seekNextFrame = nextFrame;
        ++m_seekSerial;
        m_seekRequested = true;
        m_waitingAtEndOfStream = false;
        m_wakeCondition.wakeAll();
    }

signals:
    void frameReady(const QImage &frame, qint64 timestamp, quint64 seekSerial);
    void endOfStream(quint64 seekSerial);
    void errorOccurred(const QString &message);

protected:
    void run() override
    {
        // Initialize COM for this thread
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr)) {
            emit errorOccurred("Failed to initialize COM in reader thread");
            return;
        }

        // A paused seek remains active until a usable video frame is emitted.
        // Source Reader may first return stream ticks, media-type flags, or a
        // null/non-decodable sample; none of those should consume the request.
        bool framePendingAfterSeek = false;
        bool seekNextFrame = false;
        bool waitingForSeekAfterEndOfStream = false;
        quint64 activeSeekSerial = 0;
        qint64 targetTime = 0;
        QImage candidateFrame;
        qint64 candidateTime = 0;
        QImage lookAheadFrame;
        qint64 lookAheadTime = 0;
        const auto waitForPresentation = [&](qint64 timestamp, bool seekFrame) {
            QMutexLocker locker(&m_waitMutex);
            if (seekFrame && activeSeekSerial == m_seekSerial.load()) {
                m_clock.seek((seekNextFrame ? timestamp : targetTime) / 10, wallTimeUs());
                m_clock.setPlaying(!m_paused, wallTimeUs());
            }
            while (!m_stopRequested && activeSeekSerial == m_seekSerial.load()) {
                if (m_paused) {
                    if (seekFrame) return true;
                    m_wakeCondition.wait(&m_waitMutex);
                    continue;
                }
                const qint64 waitUs = m_clock.delayUs(timestamp / 10, wallTimeUs());
                if (waitUs <= 0) return true;
                m_wakeCondition.wait(&m_waitMutex, static_cast<unsigned long>(qMin<qint64>((waitUs + 999) / 1000, 60000)));
            }
            return false;
        };

        while (!m_stopRequested) {
            if (!m_reader) {
                QThread::msleep(10);
                continue;
            }

            // A seek while paused is also a request for one frame. Process it
            // before the pause gate, then keep reading until one is delivered.
            bool seekRequested = false;
            {
                // Snapshot the position and serial together. A newer request
                // must never inherit the serial of the position being decoded.
                QMutexLocker locker(&m_waitMutex);
                seekRequested = m_seekRequested.exchange(false);
                if (seekRequested) {
                    targetTime = m_seekTimestamp;
                    seekNextFrame = m_seekNextFrame;
                    activeSeekSerial = m_seekSerial.load();
                }
            }
            if (seekRequested) {
                candidateFrame = {};
                lookAheadFrame = {};
                m_waitingAtEndOfStream = false;
                PROPVARIANT var;
                PropVariantInit(&var);
                var.vt = VT_I8;
                // Seeking exactly to the media end may return EOF without any
                // samples. Start just inside the stream to recover its last frame.
                var.hVal.QuadPart = m_durationMs > 0
                    ? qMin(targetTime, m_durationMs * kTimeUnitsPerMillisecond - 1) : targetTime;
                HRESULT seekHr = m_reader->SetCurrentPosition(GUID_NULL, var);
                if (seekHr == MF_E_INVALIDREQUEST && !m_stopRequested) {
                    // OnReadSample can wake us before the source reader retires
                    // the request. Synchronize with OnFlush before one retry.
                    seekHr = m_reader->Flush(MF_SOURCE_READER_ALL_STREAMS);
                    if (SUCCEEDED(seekHr)) {
                        if (!m_callback->waitForFlush() || m_stopRequested) break;
                        if (activeSeekSerial != m_seekSerial.load()) continue;
                        seekHr = m_reader->SetCurrentPosition(GUID_NULL, var);
                    }
                }
                PropVariantClear(&var);

                if (m_stopRequested) break;
                if (FAILED(seekHr)) {
                    emit errorOccurred(QString("Seek failed: 0x%1")
                                           .arg(static_cast<quint32>(seekHr), 8, 16, QChar('0')));
                    break;
                }
                framePendingAfterSeek = true;
                waitingForSeekAfterEndOfStream = false;
            } else if (waitingForSeekAfterEndOfStream
                       || (m_paused && !framePendingAfterSeek)) {
                // Park instead of polling. At end-of-stream, resuming without
                // a seek would only read EOF repeatedly, so wait specifically
                // for a seek (or shutdown) before touching the reader again.
                QMutexLocker locker(&m_waitMutex);
                if (!m_stopRequested && !m_seekRequested
                    && (waitingForSeekAfterEndOfStream
                        || (m_paused && !framePendingAfterSeek))) {
                    m_wakeCondition.wait(&m_waitMutex);
                }
                continue;
            }

            if (!lookAheadFrame.isNull()) {
                if (waitForPresentation(lookAheadTime, false))
                    emit frameReady(lookAheadFrame, lookAheadTime, activeSeekSerial);
                lookAheadFrame = {};
                continue;
            }

            // Async ReadSample never waits for decoding. The mailbox wait is
            // cancellable even when the decoder has not delivered its callback.
            hr = m_reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                      0, nullptr, nullptr, nullptr, nullptr);
            if (FAILED(hr)) {
                if (!m_stopRequested) {
                    emit errorOccurred(QString("ReadSample request failed: 0x%1")
                                           .arg(hr, 8, 16, QChar('0')));
                }
                break;
            }
            auto result = m_callback->wait();
            if (!result) break;
            // A seek/close may have arrived while this sample was decoding.
            // Drop its owned sample and process the newest request first.
            if (m_stopRequested || activeSeekSerial != m_seekSerial.load()) continue;
            hr = result->status;
            const DWORD flags = result->flags;
            const LONGLONG timestamp = result->timestamp;
            IMFSample* sample = result->sample.Detach();

            if (FAILED(hr)) {
                if (sample) {
                    sample->Release();
                }
                emit errorOccurred(QString("ReadSample failed: 0x%1").arg(hr, 8, 16, QChar('0')));
                break;
            }

            if (flags & MF_SOURCE_READERF_ERROR) {
                if (sample) {
                    sample->Release();
                }
                emit errorOccurred("Source reader reported an error while reading a video sample");
                break;
            }

            // Check for end of stream
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                if (sample) {
                    sample->Release();
                }

                // The final frame covers the remainder of the timeline,
                // including a seek to duration(). Do not time out at EOF.
                if (framePendingAfterSeek && !candidateFrame.isNull()) {
                    if (waitForPresentation(candidateTime, true))
                        emit frameReady(candidateFrame, candidateTime, activeSeekSerial);
                    candidateFrame = {};
                }

                // Keep the final picture/audio alive through the media end,
                // not just through the nominal duration of one decoded frame.
                if (!m_paused && !waitForPresentation(m_durationMs * kTimeUnitsPerMillisecond, false)) continue;

                // Keep the reader thread alive but dormant. Looping and replay
                // both seek this same Source Reader back to zero, avoiding a
                // dead thread and avoiding a tight loop that repeatedly reads
                // the end-of-stream marker.
                {
                    QMutexLocker locker(&m_waitMutex);
                    if (activeSeekSerial != m_seekSerial.load()) {
                        continue;
                    }
                    m_clock.setPlaying(false, wallTimeUs());
                    m_paused = true;
                }
                framePendingAfterSeek = false;
                waitingForSeekAfterEndOfStream = true;
                m_waitingAtEndOfStream = true;
                emit endOfStream(activeSeekSerial);
                continue;
            }

            bool frameDelivered = false;
            if (sample) {
                QImage frame = extractFrame(sample);
                if (!frame.isNull()) {
                    if (framePendingAfterSeek
                        && (timestamp < targetTime || (seekNextFrame && timestamp == targetTime))) {
                        // SetCurrentPosition lands on an earlier keyframe.
                        // Time seeks bracket t; stepping needs the first PTS
                        // strictly after the displayed frame's native timestamp.
                        candidateFrame = frame;
                        candidateTime = timestamp;
                    } else {
                        if (framePendingAfterSeek && !seekNextFrame && timestamp > targetTime
                            && !candidateFrame.isNull()) {
                            // candidate PTS <= t < next PTS. Save the next
                            // frame so resumed playback does not skip it.
                            lookAheadFrame = frame;
                            lookAheadTime = timestamp;
                            frame = candidateFrame;
                        } else {
                            candidateTime = timestamp;
                        }
                        if (waitForPresentation(candidateTime, framePendingAfterSeek)) {
                            emit frameReady(frame, candidateTime, activeSeekSerial);
                            frameDelivered = true;
                        }
                        candidateFrame = {};
                    }
                }
                sample->Release();
            }

            if (frameDelivered) {
                framePendingAfterSeek = false;
            }
        }

        // Async Flush cancels outstanding native delivery; the callback owns
        // its mailbox independently and safely discards any late sample.
        m_reader->Flush(MF_SOURCE_READER_ALL_STREAMS);
        CoUninitialize();
    }

private:
    QImage extractFrame(IMFSample *sample)
    {
        IMFMediaBuffer *buffer = nullptr;
        HRESULT hr = sample->GetBufferByIndex(0, &buffer);
        if (FAILED(hr)) {
            return QImage();
        }

        QImage frame;

        // Try IMF2DBuffer first to get actual stride (pitch) from the buffer
        IMF2DBuffer *buffer2D = nullptr;
        hr = buffer->QueryInterface(IID_PPV_ARGS(&buffer2D));
        if (SUCCEEDED(hr)) {
            BYTE *data = nullptr;
            LONG pitch = 0;
            hr = buffer2D->Lock2D(&data, &pitch);
            if (SUCCEEDED(hr)) {
                // Debug log on first frame
                static bool firstFrameLogged = false;
                if (!firstFrameLogged) {
                    qDebug() << "MediaFoundationPlayer extractFrame (2D): videoSize:" << m_videoSize
                             << "pitch:" << pitch << "width*4:" << (m_videoSize.width() * 4);
                    firstFrameLogged = true;
                }

                if (m_stride != static_cast<int>(pitch)) {
                    m_stride = static_cast<int>(pitch);
                }

                frame = copyMediaFoundationRgb32Frame(data, pitch, m_videoSize);
                buffer2D->Unlock2D();
            }
            buffer2D->Release();
        } else {
            // Fallback: use regular buffer with m_stride
            static bool fallbackLogged = false;
            if (!fallbackLogged) {
                qDebug() << "MediaFoundationPlayer: IMF2DBuffer not available, using fallback. hr:" << Qt::hex << hr;
                fallbackLogged = true;
            }

            BYTE *data = nullptr;
            DWORD maxLength = 0;
            DWORD currentLength = 0;

            hr = buffer->Lock(&data, &maxLength, &currentLength);
            if (SUCCEEDED(hr)) {
                int height = m_videoSize.height();
                int width = m_videoSize.width();
                int minStride = width * kBytesPerPixel;
                int defaultStride = qAbs(m_stride);
                StrideResult fromMax = computeStrideFromLength(width, height, maxLength, defaultStride);
                StrideResult fromCurrent = computeStrideFromLength(width, height, currentLength, defaultStride);
                StrideResult chosen = fromCurrent;
                if (chosen.stride <= 0 || (!chosen.exact && fromMax.exact)) {
                    chosen = fromMax;
                }
                int strideToUse = chosen.stride;
                int strideSign = (m_stride < 0) ? -1 : 1;
                int signedStride = strideSign * strideToUse;
                int expectedSize = height * strideToUse;

                static bool fallbackFrameLogged = false;
                if (!fallbackFrameLogged) {
                    qDebug() << "MediaFoundationPlayer extractFrame (fallback): videoSize:" << m_videoSize
                             << "m_stride:" << m_stride << "minStride:" << minStride
                             << "strideFromMax:" << fromMax.stride << "maxHeight:" << fromMax.usedHeight
                             << "strideFromCurrent:" << fromCurrent.stride << "currentHeight:" << fromCurrent.usedHeight
                             << "strideToUse:" << strideToUse << "exactStride:" << chosen.exact
                             << "currentLength:" << currentLength << "maxLength:" << maxLength
                             << "expectedSize:" << expectedSize;
                fallbackFrameLogged = true;
            }

                if (strideToUse <= 0) {
                    buffer->Unlock();
                    buffer->Release();
                    return QImage();
                }

                if (m_stride != signedStride) {
                    m_stride = signedStride;
                }

                if (height > 0 && maxLength >= static_cast<DWORD>(height * strideToUse)) {
                    const BYTE* scanline0 = data + (m_stride < 0 ? (height - 1) * strideToUse : 0);
                    frame = copyMediaFoundationRgb32Frame(scanline0, m_stride, m_videoSize);
                }
                buffer->Unlock();
            }
        }

        buffer->Release();
        return frame;
    }

    IMFSourceReader *m_reader = nullptr;
    MediaFoundationReaderCallback* m_callback = nullptr;
    QSize m_videoSize;
    int m_stride = 0;
    qint64 m_durationMs = 0;
    SnapTray::FramePresentationClock m_clock;

    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_paused{true};
    std::atomic<bool> m_seekRequested{false};
    // Accessed together under m_waitMutex.
    qint64 m_seekTimestamp = 0;
    bool m_seekNextFrame = false;
    std::atomic<quint64> m_seekSerial{0};
    std::atomic<bool> m_waitingAtEndOfStream{false};
    QMutex m_waitMutex;
    QWaitCondition m_wakeCondition;
};

// MediaFoundationPlayer implementation using IMFSourceReader with background thread
class MediaFoundationPlayer : public IVideoPlayer
{
    Q_OBJECT

public:
    explicit MediaFoundationPlayer(QObject *parent = nullptr);
    ~MediaFoundationPlayer() override;

    // IVideoPlayer interface
    bool load(const QString &filePath) override;
    void play() override;
    void pause() override;
    void stop() override;
    void seek(qint64 positionMs) override;
    void stepForward() override;

    State state() const override { return m_state; }
    qint64 duration() const override { return m_duration; }
    qint64 position() const override { return m_position; }
    QSize videoSize() const override { return m_videoSize; }
    bool hasVideo() const override { return m_hasVideo; }
    bool hasAudio() const override { return m_hasAudio; }
    bool supportsAudioPlayback() const override { return m_remixed.hasSource(); }
    bool setAudioSource(AudioSource source) override { return m_remixed.setSource(std::move(source)); }

    void setVolume(float volume) override { m_volume = qBound(0.0f, volume, 1.0f); m_remixed.setVolume(m_volume, m_muted); }
    float volume() const override { return m_volume; }
    void setMuted(bool muted) override { m_muted = muted; m_remixed.setVolume(m_volume, m_muted); }
    bool isMuted() const override { return m_muted; }

    void setLooping(bool loop) override { m_looping = loop; }
    bool isLooping() const override { return m_looping; }

    void setPlaybackRate(float rate) override;
    float playbackRate() const override { return m_playbackRate; }

    double frameRate() const override { return m_frameIntervalMs > 0 ? 1000.0 / m_frameIntervalMs : 30.0; }
    int frameIntervalMs() const override { return m_frameIntervalMs; }

private slots:
    void onFrameReady(const QImage &frame, qint64 timestamp);
    void onEndOfStream();
    void onReaderError(const QString &message);

private:
    void cleanup();
    bool openReader(const QString& filePath);
    bool createSourceReader(const QString &filePath);
    bool configureVideoOutput();
    bool detectAudioStream();
    bool getMediaDuration();
    void setState(State newState);
    void stopReaderThread();

    // Media Foundation objects
    IMFSourceReader *m_reader = nullptr;
    MediaFoundationReaderCallback* m_callback = nullptr;

    // Worker thread
    FrameReaderThread *m_readerThread = nullptr;

    // Position timer
    QTimer *m_positionTimer = nullptr;

    // State
    State m_state = State::Stopped;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    qint64 m_frameTimestamp = 0; // Native 100 ns units, preserved for frame stepping.
    int m_pendingFrameSteps = 0; // Includes the frame awaiting delivery to this player.
    QSize m_videoSize;
    bool m_hasVideo = false;
    bool m_hasAudio = false;
    bool m_looping = false;
    bool m_atEndOfStream = false;
    float m_playbackRate = 1.0f;
    SnapTray::RemixedAudioPreview m_remixed;
    bool m_audioSeeking = false;
    float m_volume = 1.0f;
    bool m_muted = false;
    bool m_mfInitialized = false;
    quint64 m_readerGeneration = 0;
    QString m_loadedPath;

    // Frame timing
    int m_frameIntervalMs = 33;

    // Stride for RGB32 frame data
    int m_stride = 0;
};

MediaFoundationPlayer::MediaFoundationPlayer(QObject *parent)
    : IVideoPlayer(parent)
    , m_positionTimer(new QTimer(this))
{
    HRESULT hr = MFStartup(MF_VERSION);
    m_mfInitialized = SUCCEEDED(hr);
    if (!m_mfInitialized) {
        qWarning() << "MediaFoundationPlayer: Failed to initialize Media Foundation:" << Qt::hex << hr;
    }

    connect(m_positionTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::Playing && m_duration > 0 && m_readerThread) {
            m_position = m_readerThread->positionMs();
            m_remixed.synchronize(m_position, !m_audioSeeking, m_playbackRate);
            emit positionChanged(m_position);
        }
    });
    m_positionTimer->setInterval(100);
}

MediaFoundationPlayer::~MediaFoundationPlayer()
{
    stopReaderThread();
    m_positionTimer->stop();
    cleanup();
    if (m_mfInitialized) {
        MFShutdown();
    }
}

void MediaFoundationPlayer::stopReaderThread()
{
    if (m_readerThread) {
        m_readerThread->requestStop();
        // requestStop wakes both the pacing gate and async sample wait. Join
        // cooperatively before releasing either the thread or its COM objects.
        m_readerThread->wait();
        delete m_readerThread;
        m_readerThread = nullptr;
    }
}

void MediaFoundationPlayer::cleanup()
{
    m_remixed.synchronize(0, false, m_playbackRate, true);
    m_audioSeeking = false;
    // Invalidate callbacks that may already be queued from this reader.
    ++m_readerGeneration;
    m_pendingFrameSteps = 0;
    stopReaderThread();

    if (m_reader) {
        m_reader->Release();
        m_reader = nullptr;
    }

    if (m_callback) {
        m_callback->cancel();
        m_callback->Release();
        m_callback = nullptr;
    }

    m_hasVideo = false;
    m_hasAudio = false;
    m_atEndOfStream = false;
    m_videoSize = QSize();
    m_frameTimestamp = 0;
    m_stride = 0;
}

bool MediaFoundationPlayer::load(const QString &filePath)
{
    cleanup();
    m_loadedPath.clear();
    m_duration = 0;
    m_position = 0;
    m_positionTimer->stop();
    setState(State::Stopped);
    if (!openReader(filePath)) return false;
    m_loadedPath = filePath;
    emit durationChanged(m_duration);
    emit positionChanged(m_position);
    emit mediaLoaded();
    return true;
}

bool MediaFoundationPlayer::openReader(const QString& filePath)
{
    if (!m_mfInitialized) {
        emit error("Media Foundation not initialized");
        return false;
    }

    qDebug() << "MediaFoundationPlayer: Loading" << filePath;

    if (!createSourceReader(filePath)) {
        emit error("Failed to create source reader");
        return false;
    }

    m_hasAudio = detectAudioStream();

    if (!configureVideoOutput()) {
        cleanup();
        emit error("Failed to configure video output");
        return false;
    }

    if (!getMediaDuration()) {
        qWarning() << "MediaFoundationPlayer: Could not get media duration";
    }

    qDebug() << "MediaFoundationPlayer: Media loaded, duration:" << m_duration
             << "size:" << m_videoSize;

    m_position = qBound<qint64>(0, m_position, m_duration);

    // Create reader thread
    m_readerThread = new FrameReaderThread(this);
    m_readerThread->setReader(m_reader, m_callback);
    m_readerThread->setVideoSize(m_videoSize);
    m_readerThread->setStride(m_stride);
    m_readerThread->setDuration(m_duration);

    const quint64 readerGeneration = m_readerGeneration;
    connect(m_readerThread, &FrameReaderThread::frameReady, this,
            [this, readerGeneration](const QImage& frame, qint64 timestamp, quint64 seekSerial) {
                if (readerGeneration == m_readerGeneration && m_readerThread
                    && seekSerial == m_readerThread->seekSerial()) {
                    onFrameReady(frame, timestamp);
                }
            }, Qt::QueuedConnection);
    connect(m_readerThread, &FrameReaderThread::endOfStream, this,
            [this, readerGeneration](quint64 seekSerial) {
                if (readerGeneration == m_readerGeneration && m_readerThread
                    && seekSerial == m_readerThread->seekSerial()) {
                    onEndOfStream();
                }
            }, Qt::QueuedConnection);
    connect(m_readerThread, &FrameReaderThread::errorOccurred, this,
            [this, readerGeneration](const QString& message) {
                if (readerGeneration == m_readerGeneration) {
                    onReaderError(message);
                }
            }, Qt::QueuedConnection);

    // Obtain the initial paused preview frame through the same cancellable
    // path. load() does not synchronously wait for a decoder sample.
    m_readerThread->requestSeek(m_position);
    m_audioSeeking = true;
    m_readerThread->start();
    return true;
}

bool MediaFoundationPlayer::createSourceReader(const QString &filePath)
{
    QString resolvedPath = filePath;
    if (filePath.startsWith("file://", Qt::CaseInsensitive)) {
        QUrl url(filePath);
        if (url.isLocalFile()) {
            resolvedPath = url.toLocalFile();
        }
    }
    resolvedPath = QDir::toNativeSeparators(resolvedPath);

    IMFAttributes *attributes = nullptr;
    HRESULT hr = MFCreateAttributes(&attributes, 4);
    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to create attributes:" << Qt::hex << hr;
        return false;
    }

    m_callback = new MediaFoundationReaderCallback;
    hr = attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, m_callback);
    if (FAILED(hr)) {
        attributes->Release();
        m_callback->Release();
        m_callback = nullptr;
        return false;
    }

    // Enable video processing for format conversion
    hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to enable video processing:" << Qt::hex << hr;
    }

    // Prefer software decode for stable system-memory buffers and valid 2D pitch.
    hr = attributes->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, TRUE);
    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to disable DXVA:" << Qt::hex << hr;
    }

    hr = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE);
    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to disable hardware transforms:" << Qt::hex << hr;
    }

    hr = MFCreateSourceReaderFromURL(
        reinterpret_cast<LPCWSTR>(resolvedPath.utf16()),
        attributes,
        &m_reader);

    attributes->Release();

    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to create source reader:" << Qt::hex << hr;
        cleanup();
        return false;
    }

    return true;
}

bool MediaFoundationPlayer::configureVideoOutput()
{
    if (!m_reader) return false;

    IMFMediaType *nativeType = nullptr;
    HRESULT hr = m_reader->GetNativeMediaType(
        MF_SOURCE_READER_FIRST_VIDEO_STREAM,
        0,
        &nativeType);

    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: No video stream found:" << Qt::hex << hr;
        return false;
    }

    UINT32 width = 0, height = 0;
    hr = MFGetAttributeSize(nativeType, MF_MT_FRAME_SIZE, &width, &height);
    if (SUCCEEDED(hr) && width > 0 && height > 0) {
        m_videoSize = QSize(width, height);
        m_hasVideo = true;
    }

    UINT32 numerator = 0, denominator = 0;
    hr = MFGetAttributeRatio(nativeType, MF_MT_FRAME_RATE, &numerator, &denominator);
    if (SUCCEEDED(hr) && numerator > 0 && denominator > 0) {
        double fps = static_cast<double>(numerator) / denominator;
        m_frameIntervalMs = static_cast<int>(1000.0 / fps);
        qDebug() << "MediaFoundationPlayer: Frame rate:" << fps << "fps";
    }

    nativeType->Release();

    if (!m_hasVideo) {
        qWarning() << "MediaFoundationPlayer: Could not get video dimensions";
        return false;
    }

    // Configure RGB32 output
    IMFMediaType *outputType = nullptr;
    hr = MFCreateMediaType(&outputType);
    if (FAILED(hr)) return false;

    hr = outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (FAILED(hr)) { outputType->Release(); return false; }

    hr = outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(hr)) { outputType->Release(); return false; }

    hr = m_reader->SetCurrentMediaType(
        MF_SOURCE_READER_FIRST_VIDEO_STREAM,
        nullptr,
        outputType);

    outputType->Release();

    if (FAILED(hr)) {
        qWarning() << "MediaFoundationPlayer: Failed to set output type:" << Qt::hex << hr;
        return false;
    }

    // Get stride - MF_MT_DEFAULT_STRIDE is signed (negative = bottom-up buffer)
    IMFMediaType *actualType = nullptr;
    hr = m_reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actualType);
    if (SUCCEEDED(hr)) {
        UINT32 outWidth = 0, outHeight = 0;
        if (SUCCEEDED(MFGetAttributeSize(actualType, MF_MT_FRAME_SIZE, &outWidth, &outHeight))
            && outWidth > 0 && outHeight > 0) {
            QSize outputSize(outWidth, outHeight);
            if (m_videoSize != outputSize) {
                qDebug() << "MediaFoundationPlayer: Output frame size:" << outputSize;
            }
            m_videoSize = outputSize;
            m_hasVideo = true;
        }

        UINT32 strideRaw = 0;
        hr = actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideRaw);
        qDebug() << "MediaFoundationPlayer: GetUINT32(MF_MT_DEFAULT_STRIDE) hr:" << Qt::hex << hr
                 << "strideRaw:" << strideRaw << "as INT32:" << static_cast<INT32>(strideRaw);
        if (SUCCEEDED(hr)) {
            m_stride = static_cast<INT32>(strideRaw);
        } else {
            // Fallback: calculate stride using MFGetStrideForBitmapInfoHeader
            LONG calcStride = 0;
            hr = MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, m_videoSize.width(), &calcStride);
            qDebug() << "MediaFoundationPlayer: MFGetStrideForBitmapInfoHeader hr:" << Qt::hex << hr
                     << "calcStride:" << calcStride;
            m_stride = SUCCEEDED(hr) ? calcStride : m_videoSize.width() * 4;
        }
        actualType->Release();
    } else {
        qDebug() << "MediaFoundationPlayer: GetCurrentMediaType failed hr:" << Qt::hex << hr;
        m_stride = m_videoSize.width() * 4;
    }

    qDebug() << "MediaFoundationPlayer: Configured RGB32, size:" << m_videoSize
             << "stride:" << m_stride << "width*4:" << (m_videoSize.width() * 4);
    return true;
}

bool MediaFoundationPlayer::detectAudioStream()
{
    if (!m_reader) {
        return false;
    }

    IMFMediaType *audioType = nullptr;
    const HRESULT hr = m_reader->GetNativeMediaType(
        MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &audioType);
    if (audioType) {
        audioType->Release();
    }
    return SUCCEEDED(hr);
}

bool MediaFoundationPlayer::getMediaDuration()
{
    if (!m_reader) return false;

    PROPVARIANT var;
    PropVariantInit(&var);

    HRESULT hr = m_reader->GetPresentationAttribute(
        MF_SOURCE_READER_MEDIASOURCE,
        MF_PD_DURATION,
        &var);

    if (SUCCEEDED(hr)) {
        m_duration = var.hVal.QuadPart / 10000;
        PropVariantClear(&var);
        return true;
    }

    PropVariantClear(&var);
    return false;
}

void MediaFoundationPlayer::play()
{
    qDebug() << "MediaFoundationPlayer::play()";

    if (!m_readerThread && !m_loadedPath.isEmpty()) {
        // A fatal reader error retires its worker. An explicit play retries
        // with a new reader at the current playhead.
        if (!openReader(m_loadedPath)) return;
    }
    if (!m_readerThread || !m_hasVideo) return;

    m_pendingFrameSteps = 0;
    // The reader stays at EOF after completion or a paused terminal seek.
    // Rewind before resuming either case.
    if (m_atEndOfStream) {
        seek(0);
    }

    m_readerThread->setPlaybackRate(m_playbackRate);
    m_readerThread->requestResume();
    m_position = m_readerThread->positionMs();
    m_positionTimer->start();
    setState(State::Playing);
}

void MediaFoundationPlayer::pause()
{
    qDebug() << "MediaFoundationPlayer::pause()";

    if (m_readerThread) {
        m_readerThread->requestPause();
        m_position = m_readerThread->positionMs();
    }
    m_positionTimer->stop();
    setState(State::Paused);
}

void MediaFoundationPlayer::stop()
{
    qDebug() << "MediaFoundationPlayer::stop()";

    m_pendingFrameSteps = 0;
    if (m_readerThread) {
        m_readerThread->requestPause();
        m_readerThread->requestSeek(0);
    }
    m_atEndOfStream = false;
    m_positionTimer->stop();
    m_position = 0;
    m_frameTimestamp = 0;
    emit positionChanged(0);
    setState(State::Stopped);
}

void MediaFoundationPlayer::seek(qint64 positionMs)
{
    qDebug() << "MediaFoundationPlayer::seek() to" << positionMs << "ms";

    m_pendingFrameSteps = 0;
    positionMs = qBound(0LL, positionMs, m_duration);
    m_position = positionMs;
    m_frameTimestamp = positionMs * kTimeUnitsPerMillisecond;
    m_atEndOfStream = false;

    if (m_readerThread) {
        m_readerThread->requestSeek(positionMs, m_state == State::Playing);
    }

    m_audioSeeking = true;
    m_remixed.synchronize(positionMs, false, m_playbackRate, true);
    emit positionChanged(positionMs);
}

void MediaFoundationPlayer::setPlaybackRate(float rate)
{
    float newRate = qBound(0.25f, rate, 2.0f);
    if (m_playbackRate == newRate) return;

    m_playbackRate = newRate;
    if (m_readerThread) {
        m_readerThread->setPlaybackRate(newRate);
        m_position = m_readerThread->positionMs();
    }
    m_remixed.synchronize(m_position, m_state == State::Playing && !m_audioSeeking, m_playbackRate);
    emit playbackRateChanged(newRate);
}

void MediaFoundationPlayer::stepForward()
{
    if (!m_readerThread || !m_hasVideo) return;

    pause();
    m_atEndOfStream = false;
    if (++m_pendingFrameSteps == 1) {
        m_readerThread->requestNextFrame(m_frameTimestamp);
    }
}

void MediaFoundationPlayer::onFrameReady(const QImage &frame, qint64 timestamp)
{
    if (m_pendingFrameSteps > 0) {
        // A terminal step returns the current frame. Drop excess presses at EOF.
        m_pendingFrameSteps = timestamp > m_frameTimestamp ? m_pendingFrameSteps - 1 : 0;
    }
    m_atEndOfStream = false;
    m_frameTimestamp = timestamp;
    m_audioSeeking = false;
    m_position = timestamp / kTimeUnitsPerMillisecond;
    if (m_pendingFrameSteps > 0) {
        // Dispatch before notifying observers so a seek/stop from a signal
        // handler supersedes this request along with the remaining steps.
        m_readerThread->requestNextFrame(m_frameTimestamp);
    }
    if (m_state == State::Paused) {
        emit positionChanged(m_position);
    }
    m_remixed.synchronize(m_readerThread ? m_readerThread->positionMs() : m_position,
                         m_state == State::Playing && !m_audioSeeking, m_playbackRate);
    emit frameReady(frame, timestamp / kTimeUnitsPerMillisecond);
}

void MediaFoundationPlayer::onEndOfStream()
{
    qDebug() << "MediaFoundationPlayer: End of stream";

    // A queued EOS may arrive after stop(), seek(), or reader replacement.
    // Remember valid EOF even while paused: a terminal seek parks the reader
    // until another seek, so the next play() must rewind before resuming.
    if (!m_readerThread || !m_readerThread->isWaitingAtEndOfStream()) {
        return;
    }

    m_atEndOfStream = true;
    m_pendingFrameSteps = 0;

    // Only active playback may finish or loop. Seeking while paused must
    // leave the requested final frame visible without changing player state.
    if (m_state != State::Playing) {
        return;
    }

    if (m_looping) {
        seek(0);
        play();
    } else {
        m_positionTimer->stop();
        setState(State::Stopped);
        m_position = m_duration;
        emit positionChanged(m_duration);
        emit playbackFinished();
    }
}

void MediaFoundationPlayer::onReaderError(const QString &message)
{
    qWarning() << "MediaFoundationPlayer: Reader error:" << message;
    m_positionTimer->stop();
    cleanup();
    setState(State::Stopped);
    emit error(message);
}

void MediaFoundationPlayer::setState(State newState)
{
    m_remixed.synchronize(m_position, newState == State::Playing && !m_audioSeeking, m_playbackRate);
    if (m_state != newState) {
        m_state = newState;
        emit stateChanged(newState);
    }
}

// Factory function implementations
IVideoPlayer* createMediaFoundationPlayer(QObject *parent)
{
    return new MediaFoundationPlayer(parent);
}

bool isMediaFoundationAvailable()
{
    HRESULT hr = MFStartup(MF_VERSION);
    if (SUCCEEDED(hr)) {
        MFShutdown();
        return true;
    }
    return false;
}

#include "MediaFoundationPlayer_win.moc"

#endif // Q_OS_WIN
