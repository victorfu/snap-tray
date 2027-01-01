#include <QMutex>
#include <QMutexLocker>
#include "FFmpegMedia.h"
#include "video/IVideoPlayer.h"
#include "recording/AudioSegmentReader.h"
#include <pulse/pulseaudio.h>
#include <QtConcurrent>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QTimer>
#include <utility>
#include <QtEndian>

namespace {
// Nonblocking writes to a bounded PulseAudio buffer. The threaded mainloop can
// always be stopped, including when the server or output device disappears.
class AudioOutput : public QObject {
public:
    explicit AudioOutput(std::function<void()> onDisconnect) : disconnected(std::move(onDisconnect)) {
        connect(&deadline, &QTimer::timeout, this, [this] { finish(false); });
    }
    ~AudioOutput() { close(); }
    // Only the player thread drives setup. PulseAudio callbacks post state
    // changes there and close() joins their thread before releasing the loop.
    void open(std::function<void(bool)> done) {
        close();
        completion = std::move(done);
        loop = pa_threaded_mainloop_new();
        if (!loop) { finish(false); return; }
        context = pa_context_new(pa_threaded_mainloop_get_api(loop), "SnapTray preview");
        if (!context) { finish(false); return; }
        pa_context_set_state_callback(context, [](pa_context*, void* data) {
            static_cast<AudioOutput*>(data)->stateChanged();
        }, this);
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0
            || pa_threaded_mainloop_start(loop) < 0) { finish(false); return; }
        started = true;
        armDeadline();
    }
    void close() {
        if (started) pa_threaded_mainloop_stop(loop);
        deadline.stop();
        completion = {};
        if (stream) { pa_stream_disconnect(stream); pa_stream_unref(stream); }
        if (context) { pa_context_disconnect(context); pa_context_unref(context); }
        if (loop) pa_threaded_mainloop_free(loop);
        ++generation;
        loop = nullptr; context = nullptr; stream = nullptr; started = false;
    }
    void reset(bool playing, float rate) {
        Q_UNUSED(rate);
        if (!stream || completion) return;
        pa_threaded_mainloop_lock(loop);
        if (auto* op = pa_stream_cork(stream, !playing, nullptr, nullptr)) pa_operation_unref(op);
        if (auto* op = pa_stream_flush(stream, nullptr, nullptr)) pa_operation_unref(op);
        if (auto* op = pa_stream_update_sample_rate(stream, 48000, nullptr, nullptr)) pa_operation_unref(op);
        pa_threaded_mainloop_unlock(loop);
    }
    int writableFrames() const {
        if (!stream) return 0;
        pa_threaded_mainloop_lock(loop);
        const size_t bytes = pa_stream_writable_size(stream);
        pa_threaded_mainloop_unlock(loop);
        return bytes == size_t(-1) ? 0 : int(qMin<size_t>(bytes/4, 9600));
    }
    qint64 latencyUs() const {
        if (!stream) return -1;
        pa_usec_t value = 0; int negative = 0;
        pa_threaded_mainloop_lock(loop);
        const int result = pa_stream_get_latency(stream, &value, &negative);
        pa_threaded_mainloop_unlock(loop);
        return result < 0 ? -1 : (negative ? -qint64(value) : qint64(value));
    }
    bool healthy() const {
        if (!stream) return false;
        pa_threaded_mainloop_lock(loop);
        const bool result = PA_CONTEXT_IS_GOOD(pa_context_get_state(context))
            && PA_STREAM_IS_GOOD(pa_stream_get_state(stream));
        pa_threaded_mainloop_unlock(loop); return result;
    }
    bool write(QByteArray data, float volume) {
        if (!stream) return false;
        if (volume <= 0.0f) {
            data.fill(0);
        } else if (volume < 1.0f) {
            auto* samples = data.data();
            for (qsizetype i = 0; i < data.size(); i += sizeof(qint16)) {
                const qint16 sample = qRound(qFromLittleEndian<qint16>(samples + i) * volume);
                qToLittleEndian(sample, samples + i);
            }
        }
        pa_threaded_mainloop_lock(loop);
        const size_t available = pa_stream_writable_size(stream);
        const bool success = available != size_t(-1) && size_t(data.size()) <= available
            && pa_stream_write(stream, data.constData(), data.size(), nullptr, 0, PA_SEEK_RELATIVE) == 0;
        pa_threaded_mainloop_unlock(loop); return success;
    }
private:
    void armDeadline() {
        constexpr int kStageTimeoutMs = 2000;
        deadline.setSingleShot(true);
        deadline.start(kStageTimeoutMs);
    }
    void finish(bool ready) {
        auto done = std::exchange(completion, {});
        deadline.stop();
        if (!ready) close();
        if (done) done(ready);
    }
    void stateChanged() {
        QMetaObject::invokeMethod(this, [this, token = generation] {
            if (token != generation) return;
            if (!completion) {
                // State changes continue while the playback timer is paused.
                if (!healthy()) disconnected();
                return;
            }
            pa_threaded_mainloop_lock(loop);
            const auto state = pa_context_get_state(context);
            bool failed = !PA_CONTEXT_IS_GOOD(state);
            if (!failed && state == PA_CONTEXT_READY && !stream) {
                const pa_sample_spec spec{PA_SAMPLE_S16LE, 48000, 2};
                stream = pa_stream_new(context, "Recording playback", &spec, nullptr);
                if (stream) {
                    pa_stream_set_state_callback(stream, [](pa_stream*, void* data) {
                        static_cast<AudioOutput*>(data)->stateChanged();
                    }, this);
                    // 150 ms maximum buffering, 20 ms minimum requests, start corked.
                    const pa_buffer_attr buffer{28800, 19200, 0, 3840, uint32_t(-1)};
                    failed = pa_stream_connect_playback(stream, nullptr, &buffer,
                        pa_stream_flags_t(PA_STREAM_START_CORKED | PA_STREAM_VARIABLE_RATE | PA_STREAM_ADJUST_LATENCY
                            | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_INTERPOLATE_TIMING), nullptr, nullptr) < 0;
                    armDeadline();
                } else failed = true;
            }
            const auto streamState = stream ? pa_stream_get_state(stream) : PA_STREAM_UNCONNECTED;
            if (stream && !PA_STREAM_IS_GOOD(streamState)) failed = true;
            pa_threaded_mainloop_unlock(loop);
            if (failed || streamState == PA_STREAM_READY) finish(!failed);
        }, Qt::QueuedConnection);
    }
    std::function<void()> disconnected;
    QTimer deadline;
    std::function<void(bool)> completion;
    quint64 generation = 0;
    pa_threaded_mainloop* loop = nullptr;
    pa_context* context = nullptr;
    pa_stream* stream = nullptr;
    bool started = false;
};

class FFmpegPlayer final : public IVideoPlayer {
public:
    explicit FFmpegPlayer(QObject* parent) : IVideoPlayer(parent) {
        timer.setInterval(10);
        timer.setTimerType(Qt::PreciseTimer);
        connect(&timer, &QTimer::timeout, this, [this] { tick(); });
        connect(&watcher, &QFutureWatcher<Decoded>::finished, this, [this] {
            auto decoded = watcher.future().takeResult();
            if (decoded.generation != generation) { dispatch(); return; }
            if (!decoded.error.isEmpty()) { pendingSteps = 0; pause(); emit error(decoded.error); return; }
            decodedPosition = decoded.position;
            nextFramePosition = decoded.nextFramePosition;
            if (!decoded.image.isNull()) emit frameReady(decoded.image, decoded.position);
            if (decoded.generation != generation) return;
            if (!decoded.pcm.isEmpty() && m_state == State::Playing) {
                if (output.write(std::move(decoded.pcm), muted ? 0.0f : gain)) audioCursor = decoded.audioEnd;
                else {
                    // Retry at the current clock after an underrun or full buffer;
                    // never let delayed output grow without bound.
                    audioCursor = qMax(audioCursor, position()*48);
                }
            }
            if (requestedPosition != decoded.position) dispatch();
            else if (pendingSteps) advanceStep();
        });
    }
    ~FFmpegPlayer() override {
        timer.stop();
        if (video) video->cancel();
        if (audio) audio->cancel();
        watcher.waitForFinished();
    }
    bool load(const QString& path) override {
        beginLoad();
        watcher.waitForFinished();
        return install(path, prepare(path));
    }
    bool loadForPlayback(const QString& path) override {
        beginLoad();
        loading = true;
        const auto id = loadId;
        auto* job = new QFutureWatcher<Prepared>(this);
        connect(job, &QFutureWatcher<Prepared>::finished, this, [this, job, path, id] {
            // A previous playback read may still own the readers being replaced.
            auto apply = [this, job, path, id] {
                job->deleteLater();
                if (id != loadId) return;
                loading = false;
                const bool autoplay = std::exchange(playWhenReady, false);
                if (install(path, job->future().takeResult()) && autoplay && id == loadId) play();
            };
            if (watcher.isRunning())
                connect(&watcher, &QFutureWatcher<Decoded>::finished, this, apply, Qt::SingleShotConnection);
            else apply();
        });
        // No player or GUI objects are captured by the blocking operations.
        job->setFuture(QtConcurrent::run([path] { return prepare(path); }));
        return true;
    }
private:
    struct Prepared {
        std::unique_ptr<SnapTray::FFmpeg::FrameReader> reader;
        QImage first;
    };
    static Prepared prepare(const QString& path) {
        Prepared result{std::make_unique<SnapTray::FFmpeg::FrameReader>(true), {}};
        if (result.reader->load(path)) result.first = result.reader->frameAt(0);
        return result;
    }
    void beginLoad() {
        stop();
        media = {};
        retryAudio = false;
        output.close();
        if (audioOpening || audioReady) {
            audioOpening = audioReady = false;
            emit audioPlaybackSupportedChanged();
        }
        decodedPosition = nextFramePosition = -1;
    }
    bool install(const QString& path, Prepared prepared) {
        video = std::move(prepared.reader);
        audio = std::make_unique<SnapTray::FFmpeg::AudioReader>();
        if (prepared.first.isNull()) {
            failedPath = path;
            emit error(video->lastError());
            return false;
        }
        media = video->metadata();
        requestedPosition = positionBase = audioCursor = 0;
        // Audio failure leaves video usable. The preview has a dedicated
        // silent-playback notice, whereas error() reports a failed video load.
        // A mixed source can already have opened the stream during prepare().
        const bool embedded = media.hasAudio && audio->load(*video);
        if ((embedded || audioSource) && !audioOpening && !audioReady) openAudio();
        decodedPosition = 0;
        nextFramePosition = video->nextTimestampMs();
        emit frameReady(prepared.first); emit durationChanged(duration()); emit mediaLoaded(); return true;
    }
public:
    void play() override {
        if (loading) { playWhenReady = true; return; }
        if (!failedPath.isEmpty()) {
            const auto retry = failedPath;
            loadForPlayback(retry);
            playWhenReady = true;
            return;
        }
        if (!hasVideo() || m_state == State::Playing) return;
        // Play may arrive before the queued disconnect notification.
        if (audioReady && !output.healthy()) audioDisconnected();
        if (retryAudio && !audioReady && !audioOpening && (media.hasAudio || audioSource))
            openAudio();
        pendingSteps = 0;
        seekPending = true; // Retry a failed reader even when Play follows a stalled seek.
        if (positionBase >= duration()) seek(0);
        m_state = State::Playing; clock.restart();
        audioCursor = positionBase*48; output.reset(true, rate); ++generation;
        timer.start(); emit stateChanged(m_state); tick();
    }
    void pause() override {
        playWhenReady = false;
        if (m_state != State::Playing) return;
        positionBase = position(); m_state = State::Paused; timer.stop();
        output.reset(false, rate); ++generation; emit stateChanged(m_state);
    }
    void stop() override {
        ++loadId;
        failedPath.clear();
        loading = playWhenReady = false;
        pendingSteps = 0;
        timer.stop(); ++generation; m_state = State::Stopped; positionBase = 0;
        requestedPosition = 0; audioCursor = 0; output.reset(false, rate);
        emit stateChanged(m_state); emit positionChanged(0);
    }
    void seek(qint64 ms) override {
        pendingSteps = 0;
        seekTo(ms);
    }
    void stepForward() override {
        if (!hasVideo()) return;
        if (m_state == State::Playing) pause();
        if (m_state == State::Stopped) {
            m_state = State::Paused;
            emit stateChanged(m_state);
        }
        ++pendingSteps;
        advanceStep();
    }
    State state() const override { return m_state; }
    qint64 duration() const override { return media.durationMs; }
    qint64 position() const override {
        if (m_state != State::Playing) return positionBase;
        if (audioReady) {
            const qint64 latency = output.latencyUs();
            if (latency >= 0) return qBound(positionBase,
                audioCursor/48-qint64(latency*rate/1000), duration());
        }
        return qMin(duration(), positionBase + qint64(clock.elapsed()*rate));
    }
    QSize videoSize() const override { return media.videoSize; }
    bool hasVideo() const override { return media.valid; }
    bool hasAudio() const override { return media.hasAudio; }
    bool supportsAudioPlayback() const override { return audioReady; }
    bool audioPlaybackPending() const override { return audioOpening; }
    double frameRate() const override { return media.frameRate; }
    int frameIntervalMs() const override { return qMax(1, qRound(1000/qMax(1.0, frameRate()))); }
    void setVolume(float value) override { gain = qBound(0.0f, value, 1.0f); }
    float volume() const override { return gain; }
    void setMuted(bool value) override { muted = value; }
    bool setAudioSource(AudioSource source) override {
        const qint64 current = position();
        const bool wantsAudio = bool(source) || media.hasAudio;
        {
            QMutexLocker lock(&audioSourceMutex);
            audioSource = std::move(source);
        }
        if (wantsAudio && !audioReady && !audioOpening) {
            openAudio();
        } else if (!wantsAudio && (audioOpening || audioReady)) {
            audioReady = audioOpening = false;
            output.close();
            emit audioPlaybackSupportedChanged();
        }
        seek(current); // Drop samples buffered with the previous source.
        return !wantsAudio || audioOpening || audioReady;
    }
    bool isMuted() const override { return muted; }
    void setLooping(bool value) override { loop = value; }
    bool isLooping() const override { return loop; }
    void setPlaybackRate(float value) override {
        const qint64 current = position(); rate = qBound(0.25f, value, 2.0f);
        seek(current); emit playbackRateChanged(rate);
    }
    float playbackRate() const override { return rate; }
private:
    struct Decoded { QImage image; QByteArray pcm; QString error; quint64 generation; qint64 position; qint64 audioEnd; qint64 nextFramePosition; };
    void openAudio() {
        audioOpening = true;
        emit audioPlaybackSupportedChanged();
        output.open([this](bool ready) {
            const auto current = position();
            audioOpening = false;
            audioReady = ready;
            retryAudio = !ready;
            if (ready) seekTo(current);
            emit audioPlaybackSupportedChanged();
        });
    }
    QString failedPath;
    quint64 loadId = 0;
    bool loading = false, playWhenReady = false;
    bool audioOpening = false;
    bool retryAudio = false;
    bool seekPending = false;
    void seekTo(qint64 ms) {
        seekPending = true;
        positionBase = qBound<qint64>(0, ms, duration()); requestedPosition = positionBase;
        clock.restart(); audioCursor = positionBase*48; ++generation;
        output.reset(m_state == State::Playing, rate); emit positionChanged(positionBase); dispatch();
    }
    void advanceStep() {
        if (decodedPosition != positionBase) {
            // A seek or pause is still being decoded. Its lookahead belongs
            // to the decoder worker, so wait for that result before stepping.
            requestedPosition = positionBase;
            dispatch();
        } else if (nextFramePosition > positionBase && nextFramePosition <= duration()) {
            --pendingSteps;
            seekTo(nextFramePosition);
        } else {
            pendingSteps = 0;
        }
    }
    void audioDisconnected() {
        pause();
        output.close();
        audioReady = false;
        retryAudio = true;
        emit audioPlaybackSupportedChanged();
    }
    void tick() {
        requestedPosition = position(); emit positionChanged(requestedPosition);
        if (requestedPosition >= duration()) {
            if (loop) seek(0);
            else { pause(); positionBase = duration(); emit playbackFinished(); return; }
        }
        dispatch();
    }
    void dispatch() {
        if (!hasVideo() || watcher.isRunning()) return;
        const auto target = requestedPosition;
        const auto token = generation;
        const bool withAudio = audioReady && m_state == State::Playing;
        const qint64 audioStart = qMax(audioCursor, target*48);
        const float playbackRate = rate;
        const int audioCount = withAudio ? int(qBound<qint64>(qint64(0),
            qRound64(((target + qRound(100 * rate)) * 48 - audioStart) / double(rate)), qint64(output.writableFrames()))) : 0;
        const bool seeking = std::exchange(seekPending, false);
        watcher.setFuture(QtConcurrent::run([this, token, target, audioStart, audioCount, playbackRate, seeking] {
            // Reset failed processes on the serialized reader worker only.
            if (seeking) {
                video->resetAfterError();
                audio->resetAfterError();
            }
            Decoded result; result.generation = token; result.position = target;
            result.audioEnd = audioStart;
            result.image = video->frameAt(target); result.error = video->lastError();
            result.nextFramePosition = video->nextTimestampMs();
            if (audioCount) {
                AudioSource source;
                { QMutexLocker lock(&audioSourceMutex); source = audioSource; }
                if (!stretchedAudio || stretchGeneration != token || stretchNextSource != audioStart) {
                    stretchedAudio = std::make_unique<SnapTray::AudioSegmentReader>([this, source, audioStart](qint64 frame, int count) {
                        return source ? source(audioStart + frame, count) : audio->read(audioStart + frame, count);
                    });
                    constexpr qint64 kPreviewHorizonMs = 24 * 60 * 60 * 1000;
                    stretchedAudio->begin({0, kPreviewHorizonMs, playbackRate});
                    stretchGeneration = token;
                    stretchStartSource = audioStart;
                }
                result.pcm = stretchedAudio->read(audioCount);
                result.audioEnd = stretchStartSource + stretchedAudio->sourceFrame();
                stretchNextSource = result.audioEnd;
                if (result.pcm.isEmpty()) result.error = source ? QStringLiteral("Mixed audio unavailable.") : audio->error();
            }
            return result;
        }));
    }
    std::unique_ptr<SnapTray::FFmpeg::FrameReader> video;
    std::unique_ptr<SnapTray::FFmpeg::AudioReader> audio;
    std::unique_ptr<SnapTray::AudioSegmentReader> stretchedAudio; // decoder worker only
    quint64 stretchGeneration = 0;
    qint64 stretchNextSource = -1, stretchStartSource = 0;
    QMutex audioSourceMutex;
    AudioSource audioSource;
    VideoFileProbe media;
    AudioOutput output{[this] { audioDisconnected(); }};
    QFutureWatcher<Decoded> watcher;
    QTimer timer;
    QElapsedTimer clock;
    State m_state = State::Stopped;
    qint64 positionBase = 0, requestedPosition = 0, audioCursor = 0;
    qint64 decodedPosition = -1, nextFramePosition = -1;
    int pendingSteps = 0;
    quint64 generation = 0;
    bool audioReady = false, muted = false, loop = false;
    float gain = 1.0f, rate = 1.0f;
};
}
IVideoPlayer* createFFmpegPlayer(QObject* parent) { return new FFmpegPlayer(parent); }
