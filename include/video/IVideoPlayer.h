#ifndef IVIDEOPLAYER_H
#define IVIDEOPLAYER_H

#include <QImage>
#include <QObject>
#include <functional>
#include <QSize>
#include <QString>

class IVideoPlayer : public QObject
{
    Q_OBJECT

public:
    enum class State { Stopped, Playing, Paused };
    Q_ENUM(State)

    explicit IVideoPlayer(QObject *parent = nullptr) : QObject(parent) {}
    ~IVideoPlayer() override = default;

    // Lifecycle
    virtual bool load(const QString &filePath) = 0;
    // Interactive loads may complete asynchronously via mediaLoaded or error.
    // Keep load() available to synchronous conversion and frame consumers.
    virtual bool loadForPlayback(const QString& filePath) { return load(filePath); }
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void stop() = 0;
    virtual void seek(qint64 positionMs) = 0;
    // Pause and advance to the next video sample in presentation order.
    virtual void stepForward() = 0;

    // State queries
    virtual State state() const = 0;
    virtual qint64 duration() const = 0;      // Total duration in ms
    virtual qint64 position() const = 0;      // Current position in ms
    virtual QSize videoSize() const = 0;      // Native video dimensions
    virtual bool hasVideo() const = 0;
    virtual bool hasAudio() const = 0;
    // Playback capability is distinct from hasAudio(), which only reports
    // whether the media contains an audio track.
    virtual bool supportsAudioPlayback() const = 0;
    virtual bool audioPlaybackPending() const { return false; }
    virtual double frameRate() const = 0;     // FPS (e.g., 29.97, 60.0)
    virtual int frameIntervalMs() const = 0;  // Milliseconds per frame

    // Volume control
    virtual void setVolume(float volume) = 0; // 0.0 - 1.0
    virtual float volume() const = 0;
    virtual void setMuted(bool muted) = 0;
    virtual bool isMuted() const = 0;

    // Looping control
    virtual void setLooping(bool loop) = 0;
    virtual bool isLooping() const = 0;

    // Plays this audio instead of the file's track (#189: separate tracks
    // mixed at the chosen volumes). Called off the GUI thread with 48 kHz
    // stereo frames of the source timeline; returns PCM16 for them. Empty =
    // the file's track. False where playback cannot use it.
    using AudioSource = std::function<QByteArray(qint64 startFrame, int frames)>;
    virtual bool setAudioSource(AudioSource source) { Q_UNUSED(source); return false; }

    // Playback rate control
    virtual void setPlaybackRate(float rate) = 0;  // 0.25 - 2.0
    virtual float playbackRate() const = 0;

    // Factory method
    static IVideoPlayer* create(QObject *parent = nullptr);

signals:
    void stateChanged(IVideoPlayer::State state);
    void positionChanged(qint64 positionMs);
    void durationChanged(qint64 durationMs);
    // positionMs: the frame's presentation time, -1 when unknown. Unlike
    // positionChanged (throttled on some platforms), it is exact per frame.
    void frameReady(const QImage &frame, qint64 positionMs = -1);
    void error(const QString &message);
    void mediaLoaded();
    void audioPlaybackSupportedChanged();
    void playbackFinished();
    void playbackRateChanged(float rate);
};

#endif // IVIDEOPLAYER_H
