#include "qml/VideoPlaybackItem.h"
#include "video/IVideoPlayer.h"
#include "utils/VideoCropGeometry.h"

#include <QPainter>
#include <QDebug>

VideoPlaybackItem::VideoPlaybackItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setRenderTarget(QQuickPaintedItem::FramebufferObject);
    setAntialiasing(true);
    createPlayer();

    connect(this, &QQuickItem::widthChanged, this, [this]() {
        refreshScaledFrameForCurrentSize();
    });
    connect(this, &QQuickItem::heightChanged, this, [this]() {
        refreshScaledFrameForCurrentSize();
    });
}

VideoPlaybackItem::~VideoPlaybackItem()
{
    // m_player is parented to this via QObject, deleted automatically
}

void VideoPlaybackItem::createPlayer()
{
    m_player = IVideoPlayer::create(this);
    if (!m_player) {
        qWarning() << "VideoPlaybackItem: Failed to create video player";
        return;
    }

    connect(m_player, &IVideoPlayer::frameReady,
            this, &VideoPlaybackItem::onFrameReady, Qt::QueuedConnection);
    connect(m_player, &IVideoPlayer::stateChanged,
            this, &VideoPlaybackItem::stateChanged);
    connect(m_player, &IVideoPlayer::positionChanged, this, [this](qint64) {
        emit positionChanged(position());
    });
    // Paused or seeking without a new frame: the reported position is the
    // frame on screen. While playing, frames carry their own time.
    connect(m_player, &IVideoPlayer::positionChanged, this, [this](qint64 positionMs) {
        if (!isPlaying()) setFramePosition(m_pausedSeekPosition >= 0 ? m_pausedSeekPosition : positionMs);
    });
    connect(m_player, &IVideoPlayer::durationChanged,
            this, &VideoPlaybackItem::durationChanged);
    // Observe frames in the same order as errors, before queued rendering.
    connect(m_player, &IVideoPlayer::frameReady, this, [this](const QImage& frame) {
        if (!m_playerReportedError || frame.isNull()) return;
        m_playerReportedError = false;
        emit playbackRecovered();
    });
    connect(m_player, &IVideoPlayer::error, this, [this](const QString& message) {
        if (message.isEmpty()) return;
        m_playerReportedError = true;
        emit errorOccurred(message);
    });
    connect(m_player, &IVideoPlayer::audioPlaybackSupportedChanged,
            this, &VideoPlaybackItem::audioPlaybackSupportedChanged);
    connect(m_player, &IVideoPlayer::mediaLoaded,
            this, &VideoPlaybackItem::onMediaLoaded);
    connect(m_player, &IVideoPlayer::playbackFinished,
            this, &VideoPlaybackItem::playbackFinished);
    connect(m_player, &IVideoPlayer::playbackRateChanged,
            this, [this]() { emit playbackRateChanged(); });
}

void VideoPlaybackItem::setBackgroundColor(const QColor& color)
{
    if (m_backgroundColor == color) return;
    m_backgroundColor = color;
    emit backgroundColorChanged();
    update();
}

void VideoPlaybackItem::paint(QPainter *painter)
{
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->fillRect(contentsBoundingRect(), m_backgroundColor);

    if (m_scaledFrame.isNull()) {
        painter->setPen(Qt::gray);
        painter->drawText(contentsBoundingRect(), Qt::AlignCenter, "No video loaded");
        return;
    }

    painter->drawImage(m_contentRect.topLeft().toPoint(), m_scaledFrame);
}

void VideoPlaybackItem::setSource(const QString &source)
{
    if (m_source == source)
        return;

    m_source = source;
    emit sourceChanged();

    if (!m_player) return;
    if (source.isEmpty()) {
        stop();
        return;
    }

    clearFrame();
    m_playerReportedError = false;
    if (!m_player->loadForPlayback(source) && !m_playerReportedError)
        emit errorOccurred(tr("Cannot open this recording."));
}

bool VideoPlaybackItem::isPlaying() const
{
    return m_player && m_player->state() == IVideoPlayer::State::Playing;
}

qint64 VideoPlaybackItem::position() const
{
    if (!isPlaying() && m_pausedSeekPosition >= 0)
        return m_pausedSeekPosition;
    return m_player ? m_player->position() : 0;
}

qint64 VideoPlaybackItem::duration() const
{
    return m_player ? m_player->duration() : 0;
}

bool VideoPlaybackItem::hasSourceAudio() const
{
    return m_player && m_player->hasAudio();
}

bool VideoPlaybackItem::audioPlaybackSupported() const
{
    return m_player && m_player->supportsAudioPlayback();
}

bool VideoPlaybackItem::audioPlaybackPending() const
{
    return m_player && m_player->audioPlaybackPending();
}

bool VideoPlaybackItem::isMuted() const
{
    return m_player ? m_player->isMuted() : false;
}

void VideoPlaybackItem::setMuted(bool muted)
{
    if (!audioPlaybackSupported() || m_player->isMuted() == muted)
        return;
    m_player->setMuted(muted);
    emit mutedChanged();
}

qreal VideoPlaybackItem::volume() const
{
    return m_player ? m_player->volume() : 1.0;
}

void VideoPlaybackItem::setVolume(qreal vol)
{
    if (!audioPlaybackSupported()
        || qFuzzyCompare(m_player->volume(), static_cast<float>(vol)))
        return;
    m_player->setVolume(static_cast<float>(vol));
    emit volumeChanged();
}

qreal VideoPlaybackItem::playbackRate() const
{
    return m_player ? m_player->playbackRate() : 1.0;
}

void VideoPlaybackItem::setPlaybackRate(qreal rate)
{
    if (!m_player)
        return;
    m_player->setPlaybackRate(static_cast<float>(rate));
}

qreal VideoPlaybackItem::frameRate() const
{
    return m_player ? m_player->frameRate() : 30.0;
}

int VideoPlaybackItem::frameIntervalMs() const
{
    return m_player ? m_player->frameIntervalMs() : 33;
}

QSize VideoPlaybackItem::videoSize() const
{
    return m_player ? m_player->videoSize() : QSize();
}

void VideoPlaybackItem::play()
{
    m_pausedSeekPosition = -1;
    if (m_player)
        m_player->play();
}

void VideoPlaybackItem::pause()
{
    if (m_player)
        m_player->pause();
}

void VideoPlaybackItem::togglePlayPause()
{
    if (!m_player)
        return;
    if (m_player->state() == IVideoPlayer::State::Playing)
        pause();
    else
        play();
}

void VideoPlaybackItem::stop()
{
    m_pausedSeekPosition = -1;
    if (m_player) {
        m_player->stop();
    }
    clearFrame();
}

void VideoPlaybackItem::clearFrame()
{
    m_pausedSeekPosition = -1;
    m_currentFrame = QImage();
    m_rawFrame = QImage();
    m_scaledFrame = QImage();
    m_lastFrameSize = QSize();
    if (m_framePosition != 0) {
        m_framePosition = 0;
        emit framePositionChanged();
    }
    // No frame, no content: overlays placed by contentRect must know.
    if (!m_contentRect.isEmpty()) {
        m_contentRect = QRectF();
        emit contentRectChanged();
    }
    update();
}

void VideoPlaybackItem::seek(qint64 positionMs)
{
    if (m_player) {
        positionMs = qBound(qint64(0), positionMs, duration());
        // A VFR desktop frame may cover seconds. Its source PTS is not the
        // time requested for editing: retain that time when decoding completes
        // so fades, masks and the playhead do not jump back to the frame start.
        m_pausedSeekPosition = isPlaying() ? -1 : positionMs;
        m_player->seek(positionMs);
    }
}

void VideoPlaybackItem::setLooping(bool loop)
{
    if (m_player)
        m_player->setLooping(loop);
}

void VideoPlaybackItem::stepForward()
{
    m_pausedSeekPosition = -1;
    if (m_player)
        m_player->stepForward();
}

void VideoPlaybackItem::setFramePosition(qint64 positionMs)
{
    if (positionMs < 0 || positionMs == m_framePosition)
        return;
    m_framePosition = positionMs;
    emit framePositionChanged();
}

void VideoPlaybackItem::onFrameReady(const QImage &frame, qint64 positionMs)
{
    if (frame.isNull())
        return;

    m_rawFrame = frame;
    setFramePosition(!isPlaying() && m_pausedSeekPosition >= 0
                        ? m_pausedSeekPosition : (positionMs >= 0 ? positionMs : position()));
    m_currentFrame = frame;
    if (m_frameProcessor) {
        m_frameProcessor(m_currentFrame, m_framePosition);
    }
    refreshScaledFrameForCurrentSize();

    // Re-emit for external consumers (format conversion)
    emit frameReady(frame);
}

bool VideoPlaybackItem::setAudioSource(std::function<QByteArray(qint64 startFrame, int frames)> source)
{
    const bool before = audioPlaybackSupported();
    const bool accepted = m_player && m_player->setAudioSource(std::move(source));
    if (before != audioPlaybackSupported()) emit audioPlaybackSupportedChanged();
    return accepted;
}

void VideoPlaybackItem::setCameraEffectsEnabled(bool enabled)
{
    if (m_cameraEffectsEnabled == enabled) return;
    m_cameraEffectsEnabled = enabled;
    emit cameraEffectsEnabledChanged();
    reprocessFrame();
}

void VideoPlaybackItem::setFrameProcessor(FrameProcessor processor)
{
    m_frameProcessor = std::move(processor);
    reprocessFrame();
}

void VideoPlaybackItem::reprocessFrame()
{
    if (m_rawFrame.isNull()) return;
    m_currentFrame = m_rawFrame;
    if (m_frameProcessor) {
        m_frameProcessor(m_currentFrame, m_framePosition);
    }
    refreshScaledFrameForCurrentSize();
}

void VideoPlaybackItem::onMediaLoaded()
{
    qDebug() << "VideoPlaybackItem: Media loaded, duration:" << duration();
    emit videoLoaded();
}

void VideoPlaybackItem::refreshScaledFrameForCurrentSize()
{
    if (m_currentFrame.isNull())
        return;

    QSize itemSize(static_cast<int>(width()), static_cast<int>(height()));
    if (itemSize.isEmpty())
        return;

    // Only recalculate target size when dimensions change
    if (itemSize != m_lastItemSize || m_currentFrame.size() != m_lastFrameSize) {
        m_lastItemSize = itemSize;
        m_lastFrameSize = m_currentFrame.size();
        m_targetScaledSize = m_currentFrame.size().scaled(itemSize, Qt::KeepAspectRatio);

        const QRectF contentRect = SnapTray::VideoCropGeometry::aspectFitRect(
            m_currentFrame.size(), QSizeF(width(), height()));
        if (contentRect != m_contentRect) {
            m_contentRect = contentRect;
            emit contentRectChanged();
        }
    }

    // Scale only if needed
    if (m_currentFrame.size() == m_targetScaledSize) {
        m_scaledFrame = m_currentFrame;
    } else {
        m_scaledFrame = m_currentFrame.scaled(m_targetScaledSize, Qt::IgnoreAspectRatio,
                                              Qt::SmoothTransformation);
    }

    update();
}
