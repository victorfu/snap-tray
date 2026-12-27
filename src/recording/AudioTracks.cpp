#include "recording/AudioTracks.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QtEndian>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#include <qt_windows.h>
#endif

namespace SnapTray {

namespace {

constexpr char kMagic[8] = {'S', 'N', 'A', 'P', 'P', 'C', 'M', '1'};
constexpr qint64 kHeaderBytes = 16;
constexpr qint64 kZeroFillChunk = 64 * 1024;
constexpr double kAttackMs = 5.0;
constexpr double kReleaseMs = 100.0;
constexpr double kGateOpenMs = 10.0;
constexpr double kGateCloseMs = 150.0;
constexpr double kPcmFullScale = 32768.0;
constexpr double kPi = 3.14159265358979323846;
// A crash loses at most about a second: the file is flushed this often.
constexpr int kFlushEveryChunks = 100;

double coefficient(double ms)
{
    return std::exp(-1000.0 / (ms * AudioTracks::kSampleRate));
}

double gainOf(double db, bool muted)
{
    return muted ? 0.0 : std::pow(10.0, db / 20.0);
}

qint16 clampSample(double value)
{
    return qint16(std::clamp(std::lround(value), long(-32768), long(32767)));
}

} // namespace

namespace AudioTracks {

QString pathFor(const QString& videoPath, Track track)
{
    return videoPath + QLatin1String(track == Track::Microphone ? kMicrophoneSuffix : kSystemAudioSuffix);
}

bool exist(const QString& videoPath)
{
    return QFileInfo::exists(pathFor(videoPath, Track::Microphone))
        && QFileInfo::exists(pathFor(videoPath, Track::SystemAudio));
}

void remove(const QString& videoPath)
{
    for (const auto* suffix : {AudioClipTrack::kSuffix, AudioClipTrack::kMixedSuffix, ".imports.json"})
        QFile::remove(videoPath + QLatin1String(suffix));
    for (const Track track : {Track::Microphone, Track::SystemAudio}) {
        const QString path = pathFor(videoPath, track);
        if (QFileInfo::exists(path)) QFile::remove(path);
    }
}

} // namespace AudioTracks

AudioTrackWriter::AudioTrackWriter(QString path)
    : m_file(std::move(path))
{
}

AudioTrackWriter::~AudioTrackWriter()
{
    close();
}

bool AudioTrackWriter::open()
{
    QMutexLocker locker(&m_mutex);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning() << "AudioTrackWriter: cannot open" << m_file.fileName() << m_file.errorString();
        m_failed = true;
        return false;
    }
    QByteArray header(kMagic, sizeof(kMagic));
    header.resize(kHeaderBytes);
    qToLittleEndian<qint32>(AudioTracks::kSampleRate, header.data() + 8);
    qToLittleEndian<qint32>(AudioTracks::kChannels, header.data() + 12);
    if (m_file.write(header) != header.size()) {
        m_failed = true;
        return false;
    }
    return true;
}

void AudioTrackWriter::write(const QByteArray& pcm, qint64 startFrame)
{
    QMutexLocker locker(&m_mutex);
    if (m_failed || !m_file.isOpen() || pcm.isEmpty() || startFrame < 0) return;
    const qint64 at = kHeaderBytes + startFrame * AudioTracks::kBytesPerFrame;
    // Chunks arrive in order; a gap (a long silence the mixer skipped) is
    // filled with zeros explicitly, never left to the file system.
    if (at > m_file.size()) {
        m_file.seek(m_file.size());
        const QByteArray zeros(kZeroFillChunk, '\0');
        for (qint64 missing = at - m_file.size(); missing > 0;) {
            const qint64 n = qMin(missing, kZeroFillChunk);
            if (m_file.write(zeros.constData(), n) != n) {
                m_failed = true;
                return;
            }
            missing -= n;
        }
    }
    if (!m_file.seek(at) || m_file.write(pcm) != pcm.size()) {
        qWarning() << "AudioTrackWriter: cannot write" << m_file.fileName() << m_file.errorString();
        m_failed = true;
        return;
    }
    if (++m_chunksSinceFlush >= kFlushEveryChunks) {
        m_chunksSinceFlush = 0;
        flushLocked();
    }
}

void AudioTrackWriter::flush()
{
    QMutexLocker locker(&m_mutex);
    flushLocked();
}

void AudioTrackWriter::flushLocked()
{
    if (m_file.isOpen() && !m_file.flush()) {
        qWarning() << "AudioTrackWriter: cannot flush" << m_file.fileName() << m_file.errorString();
        m_failed = true;
    }
}

void AudioTrackWriter::close()
{
    QMutexLocker locker(&m_mutex);
    if (!m_file.isOpen()) return;
    // QFile::write can succeed with PCM still buffered. Check the final
    // flush explicitly: close alone cannot report that write failure.
    flushLocked();
    m_file.close();
}

bool AudioTrackWriter::failed() const
{
    QMutexLocker locker(&m_mutex);
    return m_failed;
}

void AudioTrackWriter::failForTests()
{
    QMutexLocker locker(&m_mutex);
    m_failed = true;
}

bool AudioTrackReader::open(const QString& path)
{
    m_file.setFileName(path);
#ifdef Q_OS_WIN
    // QFile does not share delete: while the preview plays the track, a save
    // could neither move it into a project nor remove it, and a copy stayed
    // in %TEMP% for every kept project (#210).
    const HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()),
                                      GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (fd == -1) {
        CloseHandle(handle);
        return false;
    }
    if (!m_file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        _close(fd);
        return false;
    }
#else
    if (!m_file.open(QIODevice::ReadOnly)) return false;
#endif
    const QByteArray header = m_file.read(kHeaderBytes);
    if (header.size() != kHeaderBytes || !header.startsWith(QByteArray(kMagic, sizeof(kMagic)))
        || qFromLittleEndian<qint32>(header.constData() + 8) != AudioTracks::kSampleRate
        || qFromLittleEndian<qint32>(header.constData() + 12) != AudioTracks::kChannels) {
        m_file.close();
        return false;
    }
    m_initialBytes = m_file.size();
    if (m_initialBytes < kHeaderBytes) {
        m_file.close();
        return false;
    }
    return true;
}

qint64 AudioTrackReader::frames() const
{
    return m_file.isOpen() ? qMax<qint64>(0, (m_file.size() - kHeaderBytes) / AudioTracks::kBytesPerFrame) : 0;
}

QByteArray AudioTrackReader::read(qint64 startFrame, int frames)
{
    QByteArray out(qMax(0, frames) * AudioTracks::kBytesPerFrame, '\0');
    if (!m_file.isOpen() || frames <= 0) return out;
    const qint64 available = frames - qMax<qint64>(0, -startFrame);
    const qint64 from = qMax<qint64>(0, startFrame);
    const qint64 bytes = m_file.size();
    if (bytes < m_initialBytes) return {};
    const qint64 length = (bytes - kHeaderBytes) / AudioTracks::kBytesPerFrame;
    if (available <= 0 || from >= length) return out;
    const qint64 count = qMin<qint64>(available, length - from);
    if (!m_file.seek(kHeaderBytes + from * AudioTracks::kBytesPerFrame)) return {};
    const QByteArray data = m_file.read(count * AudioTracks::kBytesPerFrame);
    if (data.size() != count * AudioTracks::kBytesPerFrame) return {};
    const qint64 offset = (from - startFrame) * AudioTracks::kBytesPerFrame;
    std::copy(data.constBegin(), data.constEnd(), out.begin() + offset);
    return out;
}

bool AudioMixSettings::isNeutral() const
{
    return qFuzzyIsNull(microphoneGainDb) && qFuzzyIsNull(systemAudioGainDb) && !microphoneMuted && !systemAudioMuted
        && !microphoneNoiseReduction;
}

bool AudioMixSettings::operator==(const AudioMixSettings& o) const
{
    return qFuzzyCompare(microphoneGainDb + 100.0, o.microphoneGainDb + 100.0)
        && qFuzzyCompare(systemAudioGainDb + 100.0, o.systemAudioGainDb + 100.0)
        && microphoneMuted == o.microphoneMuted && systemAudioMuted == o.systemAudioMuted
        && microphoneNoiseReduction == o.microphoneNoiseReduction;
}

QJsonObject AudioMixSettings::toJson() const
{
    return {{QStringLiteral("microphoneGainDb"), microphoneGainDb},
            {QStringLiteral("systemAudioGainDb"), systemAudioGainDb},
            {QStringLiteral("microphoneMuted"), microphoneMuted},
            {QStringLiteral("systemAudioMuted"), systemAudioMuted},
            {QStringLiteral("microphoneNoiseReduction"), microphoneNoiseReduction}};
}

AudioMixSettings AudioMixSettings::fromJson(const QJsonObject& json)
{
    AudioMixSettings s;
    s.microphoneGainDb = std::clamp(json.value(QStringLiteral("microphoneGainDb")).toDouble(0.0), kMinGainDb, kMaxGainDb);
    s.systemAudioGainDb = std::clamp(json.value(QStringLiteral("systemAudioGainDb")).toDouble(0.0), kMinGainDb, kMaxGainDb);
    s.microphoneMuted = json.value(QStringLiteral("microphoneMuted")).toBool(false);
    s.systemAudioMuted = json.value(QStringLiteral("systemAudioMuted")).toBool(false);
    s.microphoneNoiseReduction = json.value(QStringLiteral("microphoneNoiseReduction")).toBool(false);
    return s;
}

void MicrophoneNoiseReducer::reset()
{
    *this = MicrophoneNoiseReducer();
}

void MicrophoneNoiseReducer::process(QByteArray& pcm)
{
    const double dt = 1.0 / AudioTracks::kSampleRate;
    const double rc = 1.0 / (2.0 * kPi * kHighPassHz);
    const double alpha = rc / (rc + dt);
    const double attack = coefficient(kAttackMs), release = coefficient(kReleaseMs);
    const double open = coefficient(kGateOpenMs), close = coefficient(kGateCloseMs);
    const double threshold = kPcmFullScale * std::pow(10.0, kGateThresholdDb / 20.0);
    const double reduced = std::pow(10.0, kGateReductionDb / 20.0);
    auto* samples = reinterpret_cast<qint16*>(pcm.data());
    const qsizetype frames = pcm.size() / AudioTracks::kBytesPerFrame;
    for (qsizetype f = 0; f < frames; ++f) {
        double filtered[2];
        for (int c = 0; c < 2; ++c) {
            const double x = qFromLittleEndian<qint16>(samples + f * 2 + c);
            m_y1[c] = alpha * (m_y1[c] + x - m_x1[c]);
            m_x1[c] = x;
            filtered[c] = m_y1[c];
        }
        const double level = std::max(std::abs(filtered[0]), std::abs(filtered[1]));
        const double k = level > m_envelope ? attack : release;
        m_envelope = k * m_envelope + (1.0 - k) * level;
        const double target = m_envelope >= threshold ? 1.0 : reduced;
        const double g = target > m_gain ? open : close;
        m_gain = g * m_gain + (1.0 - g) * target;
        for (int c = 0; c < 2; ++c) {
            qToLittleEndian<qint16>(clampSample(filtered[c] * m_gain), samples + f * 2 + c);
        }
    }
}

AudioTrackMixer::AudioTrackMixer(const QString& videoPath, const AudioMixSettings& settings)
    : m_videoPath(videoPath), m_settings(settings)
{
    m_microphone.open(AudioTracks::pathFor(videoPath, AudioTracks::Track::Microphone));
    m_systemAudio.open(AudioTracks::pathFor(videoPath, AudioTracks::Track::SystemAudio));
}

void AudioTrackMixer::setSettings(const AudioMixSettings& settings)
{
    if (settings.microphoneNoiseReduction != m_settings.microphoneNoiseReduction) m_reducer.reset();
    m_settings = settings;
}

bool AudioTrackMixer::setClips(const AudioClipTrack& clips)
{
    if (!clips.isEmpty() && !m_imports.isOpen()
        && !m_imports.open(m_videoPath + QLatin1String(AudioClipTrack::kSuffix))) return false;
    for (const auto& clip : clips.clips)
        if (clip.assetFrame < 0 || clip.assetFrames <= 0 || clip.assetFrame + clip.assetFrames > m_imports.frames()) return false;
    m_clips = clips;
    return true;
}

QByteArray AudioTrackMixer::read(qint64 startFrame, int frames)
{
    if (frames <= 0 || frames > AudioTracks::kSampleRate) return {};
    if (startFrame != m_nextFrame) m_reducer.reset(); // a seek: no state from elsewhere
    m_nextFrame = startFrame + frames;
    QByteArray microphone = m_microphone.read(startFrame, frames);
    const QByteArray system = m_systemAudio.read(startFrame, frames);
    if (microphone.size() != frames * AudioTracks::kBytesPerFrame
        || system.size() != frames * AudioTracks::kBytesPerFrame) return {};
    if (m_settings.microphoneNoiseReduction && !m_settings.microphoneMuted) m_reducer.process(microphone);
    const double gm = gainOf(m_settings.microphoneGainDb, m_settings.microphoneMuted);
    const double gs = gainOf(m_settings.systemAudioGainDb, m_settings.systemAudioMuted);
    QByteArray out(frames * AudioTracks::kBytesPerFrame, '\0');
    if (!hasSeparateTracks() && m_fallback) {
        out = m_fallback(startFrame, frames);
        if (out.size() != frames * AudioTracks::kBytesPerFrame) return {};
    }
    const auto* mic = reinterpret_cast<const qint16*>(microphone.constData());
    const auto* sys = reinterpret_cast<const qint16*>(system.constData());
    auto* mixed = reinterpret_cast<qint16*>(out.data());
    if (hasSeparateTracks()) for (qsizetype i = 0; i < out.size() / 2; ++i) {
        const double value = qFromLittleEndian<qint16>(mic + i) * gm + qFromLittleEndian<qint16>(sys + i) * gs;
        qToLittleEndian<qint16>(clampSample(value), mixed + i);
    }
    if (m_clips.clips.empty()) return out; // The recorded mix is already clamped.
    // Accumulate in floating point; clamp only once so overlap order never
    // changes the mix. Fades depend on source samples, never playback history.
    std::vector<double> sum(size_t(frames) * AudioTracks::kChannels);
    for (size_t i = 0; i < sum.size(); ++i) sum[i] = qFromLittleEndian<qint16>(mixed + i);
    for (const auto& clip : m_clips.clips) {
        const qint64 begin = qMax(startFrame, clip.startMs * AudioTracks::kFramesPerMs);
        const qint64 end = qMin(startFrame + frames, clip.endMs * AudioTracks::kFramesPerMs);
        const qint64 offset = clip.offsetMs * AudioTracks::kFramesPerMs;
        const qint64 length = clip.assetFrames - offset;
        if (length <= 0) continue;
        const double gain = std::pow(10.0, clip.gainDb / 20.0);
        for (qint64 at = begin; at < end;) {
            qint64 local = at - clip.startMs * AudioTracks::kFramesPerMs;
            if (!clip.loop && local >= length) break;
            const qint64 within = clip.loop ? local % length : local;
            const int count = int(qMin(end - at, length - within));
            const QByteArray pcm = m_imports.read(clip.assetFrame + offset + within, count);
            if (pcm.size() != count * AudioTracks::kBytesPerFrame) return {};
            for (int f = 0; f < count; ++f) {
                const qint64 pos = at + f;
                double fade = 1.0;
                if (clip.fadeInMs > 0) fade = qMin(fade, double(pos - clip.startMs * AudioTracks::kFramesPerMs) / (clip.fadeInMs * AudioTracks::kFramesPerMs));
                if (clip.fadeOutMs > 0) fade = qMin(fade, double(clip.endMs * AudioTracks::kFramesPerMs - 1 - pos) / (clip.fadeOutMs * AudioTracks::kFramesPerMs));
                // A tiny equal-time edge fade removes discontinuities at loop
                // seams without shifting the region or changing its duration.
                constexpr qint64 seamFrames = AudioTracks::msToFrames(5);
                if (clip.loop) fade *= qMin(1.0, double(qMin(within + f, length - 1 - within - f)) / qMin(seamFrames, qMax<qint64>(1, length / 2)));
                for (int c = 0; c < AudioTracks::kChannels; ++c)
                    sum[size_t(pos - startFrame) * AudioTracks::kChannels + c] += qFromLittleEndian<qint16>(pcm.constData() + f * AudioTracks::kBytesPerFrame + c * sizeof(qint16)) * gain * fade;
            }
            at += count;
        }
    }
    for (size_t i = 0; i < sum.size(); ++i) qToLittleEndian<qint16>(clampSample(sum[i]), mixed + i);
    return out;
}

} // namespace SnapTray
