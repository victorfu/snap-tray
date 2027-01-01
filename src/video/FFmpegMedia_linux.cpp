#include "FFmpegMedia.h"
#include "video/AudioFileDecoder.h"
#include "video/Mp4VideoSamples.h"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDebug>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QThread>

namespace SnapTray::FFmpeg {
QString mediaInput(const QString& path)
{
    const auto absolute = QFileInfo(path).absoluteFilePath();
    const auto end = Mp4VideoSamples::truncatedFragmentOffset(absolute);
    // Restrict both ffprobe and decoders to the same seekable prefix.
    // The original file and its recovery sidecars stay untouched.
    if (end > 0) return QStringLiteral("subfile,,start,0,end,%1,,:").arg(end) + absolute;
    return absolute;
}

namespace {
constexpr int kReadTimeoutMs = 5000;
constexpr int kSeekThresholdMs = 2000;
constexpr int kAudioRate = 48000;
constexpr int kStereoBytes = 4;
constexpr int kMaxFrameBytes = 256 * 1024 * 1024;

VideoFileProbe inspect(const QString& path, bool* transformed = nullptr, QString* error = nullptr)
{
    VideoFileProbe media;
    Process probe;
    const bool started = probe.launch({"-v", "error", "-show_streams", "-show_entries", "format=duration",
                       "-of", "json", "-i", path}, "ffprobe");
    if (!started || !probe.complete(kReadTimeoutMs)) {
        media.probeTimedOut = probe.error() == QProcess::Timedout;
        // A loader failure can exit after a successful exec. Check the tool
        // independently before treating a nonzero status as a bad recording.
        media.probeUnavailable = !media.probeTimedOut
            && (!started || query("ffprobe", {"-version"}).isEmpty());
        qWarning().noquote() << "FFmpeg metadata probe:" << probe.failure();
        if (error) {
            *error = media.probeTimedOut
                ? QCoreApplication::translate("FFmpeg", "Checking the recording timed out. Try again.")
                : QCoreApplication::translate("FFmpeg", "Cannot read the recording.");
        }
        return media;
    }
    const auto doc = QJsonDocument::fromJson(probe.readAllStandardOutput()).object();
    media.durationMs = qRound64(doc["format"].toObject()["duration"].toString().toDouble() * 1000);
    for (const auto& value : doc["streams"].toArray()) {
        const auto stream = value.toObject();
        const auto start = stream["start_time"].toString().toDouble();
        const auto duration = stream["duration"].toString().toDouble();
        const qint64 endMs = qRound64((start + duration) * 1000);
        if (stream["codec_type"] == "video" && media.videoSize.isEmpty()) {
            // A fragmented MP4 can report the span of its packets as the
            // container duration. The player uses absolute PTS from time zero.
            if (duration > 0) media.durationMs = qMax(media.durationMs, endMs);
            media.videoSize = QSize(stream["width"].toInt(), stream["height"].toInt());
            media.videoCodec = stream["codec_name"].toString();
            for (const auto& field : {"r_frame_rate", "avg_frame_rate"}) {
                const auto ratio = stream[field].toString().split('/');
                if (ratio.size() == 2 && ratio.last().toDouble() > 0) {
                    media.frameRate = ratio.first().toDouble() / ratio.last().toDouble();
                    if (media.frameRate > 0 && media.frameRate <= 240) break;
                }
            }
            if (transformed) {
                *transformed = stream["tags"].toObject().contains("rotate");
                for (const auto& side : stream["side_data_list"].toArray()) {
                    if (side.toObject()["side_data_type"] == "Display Matrix") *transformed = true;
                }
            }
        } else if (stream["codec_type"] == "audio" && !media.hasAudio) {
            media.hasAudio = true;
            media.audioStartMs = qRound64(start * 1000);
            if (duration > 0) {
                media.audioEndMs = endMs;
                media.durationMs = qMax(media.durationMs, endMs);
            }
        }
    }
    if (media.hasAudio && media.audioEndMs < 0) media.audioEndMs = media.durationMs;
    media.valid = !media.videoSize.isEmpty() && media.durationMs > 0
        && qint64(media.videoSize.width()) * media.videoSize.height() <= kMaxFrameBytes / 4;
    return media;
}

// The player serializes reads but dispatches them to different pool threads.
// Detach between calls so no event loop drains an entire movie into QProcess.
void attach(const std::unique_ptr<Process>& process)
{
    if (process) process->moveToThread(QThread::currentThread());
}

QString decoderFailure(const Process& process)
{
    qWarning().noquote() << "FFmpeg decoder:" << process.failure();
    return QCoreApplication::translate("FFmpeg", "Cannot decode the recording.");
}

qsizetype receive(Process& process, char* bytes, qsizetype count, QString& error,
                  const std::atomic_bool* cancelled = nullptr)
{
    constexpr int kCancelPollMs = 50;
    QDeadlineTimer deadline(kReadTimeoutMs);
    qsizetype total = 0;
    while (total < count) {
        if (cancelled && *cancelled) {
            process.kill();
            error = QStringLiteral("Playback cancelled.");
            break;
        }
        if (process.bytesAvailable()) {
            const auto n = process.read(bytes + total, count - total);
            if (n <= 0) { error = decoderFailure(process); break; }
            total += n;
        } else if (process.state() == QProcess::NotRunning) {
            if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) error = decoderFailure(process);
            break;
        } else if (deadline.hasExpired()) {
            error = QCoreApplication::translate("FFmpeg", "FFmpeg decoder timed out.");
            break;
        } else {
            process.waitForReadyRead(cancelled ? qMin<qint64>(kCancelPollMs, deadline.remainingTime())
                                               : deadline.remainingTime());
        }
    }
    return total;
}

QStringList audioArgs(const QString& path, qint64 start, bool sessionClock = false)
{
    QStringList args{"-nostdin", "-xerror", "-v", "error"};
    // Imported audio starts at its own origin. Recording playback uses the
    // same absolute PTS as video, including silence before the first packet.
    const auto seconds = QString::number(double(start) / kAudioRate, 'f', 6);
    if (sessionClock) args << "-copyts" << "-seek_timestamp" << "1";
    // FFmpeg's accurate input seek can discard samples past the requested
    // absolute PTS when both streams start late. Keep decoder preroll and
    // let the filter trim or pad at the requested sample instead.
    if (start > 0) args << "-noaccurate_seek" << "-ss" << seconds;
    QString filter = QStringLiteral("aresample=48000:async=1:first_pts=0");
    if (!sessionClock) filter.prepend("asetpts=PTS-STARTPTS,");
    else if (start > 0) filter.prepend("asetpts=PTS-" + seconds + "/TB,");
    args << "-i" << path << "-map" << "0:a:0"
         << "-af" << filter << "-ac" << "2" << "-f" << "s16le" << "pipe:1";
    return args;
}
}

VideoFileProbe probeFile(const QString& path) { return inspect(mediaInput(path)); }

FrameReader::~FrameReader() { attach(decoder); decoder.reset(); }

void FrameReader::resetAfterError()
{
    if (error.isEmpty()) return;
    attach(decoder);
    decoder.reset();
    error.clear();
}

bool FrameReader::load(const QString& path)
{
    attach(decoder);
    decoder.reset();
    current = pending = {};
    nextMs = lastRequest = -1;
    input = mediaInput(path);
    error.clear();
    media = inspect(input, &transformed, &error);
    if (!media.valid && error.isEmpty()) error = QStringLiteral("Invalid video stream.");
    return media.valid;
}

QImage FrameReader::sampleAt(qint64 ms)
{
    return transformed ? QImage{} : frameAt(ms);
}

bool FrameReader::advance()
{
    nextMs = -1;
    QImage image(media.videoSize, QImage::Format_RGB32);
    if (image.isNull()) { error = QStringLiteral("Cannot allocate decoded frame."); return false; }
    const auto n = receive(*decoder, reinterpret_cast<char*>(image.bits()), image.sizeInBytes(), error, allowSeeking ? &cancelled : nullptr);
    if (!error.isEmpty()) return false;
    if (!n) {
        if (current.isNull()) error = QStringLiteral("No video frames were decoded.");
        return false;
    }
    if (n != image.sizeInBytes() || timestamps.isEmpty()) {
        error = QStringLiteral("Incomplete FFmpeg video frame or timestamp.");
        return false;
    }
    pending = std::move(image);
    nextMs = timestamps.dequeue();
    return true;
}

QImage FrameReader::frameAt(qint64 ms)
{
    if (!media.valid || !error.isEmpty()) return {};
    if (ms < lastRequest && !allowSeeking) {
        error = QStringLiteral("Video reader requires ascending timestamps.");
        return {};
    }
    attach(decoder);
    const auto detach = qScopeGuard([&] { if (decoder) decoder->moveToThread(nullptr); });
    if (!decoder || ms < lastRequest || ms > lastRequest + kSeekThresholdMs) {
        decoder = std::make_unique<Process>();
        timestamps.clear();
        partial.clear();
        current = pending = {};
        // showinfo reports the PTS before each raw frame, even for sparse VFR.
        decoder->onStderr = [this](const QByteArray& chunk) {
            partial += chunk;
            int end;
            while ((end = partial.indexOf('\n')) >= 0) {
                const auto line = partial.left(end);
                partial.remove(0, end + 1);
                const int at = line.indexOf(" pts:");
                if (at < 0 || !line.contains("showinfo")) continue;
                bool ok;
                const auto pts = line.mid(at + 5).simplified().split(' ').first().toLongLong(&ok);
                if (ok) timestamps.enqueue(pts);
            }
        };
        QStringList args{"-nostdin", "-xerror", "-hide_banner", "-nostats", "-copyts", "-noautorotate", "-threads", "4"};
        if (ms > kSeekThresholdMs) {
            // A still frame can span the entire seek window. Keep the keyframe
            // preroll so the loop below can select the last frame at or before ms.
            args << "-noaccurate_seek" << "-seek_timestamp" << "1"
                 << "-ss" << QString::number((ms - kSeekThresholdMs) / 1000.0, 'f', 3);
        }
        args << "-i" << input << "-map" << "0:v:0" << "-vf" << "settb=1/1000,showinfo=checksum=0"
             << passthroughTiming(allowSeeking ? &cancelled : nullptr) << "-threads" << "1" << "-pix_fmt" << "bgra" << "-f" << "rawvideo" << "pipe:1";
        if (cancelled) return {};
        if (!decoder->launch(args)) { error = decoderFailure(*decoder); return {}; }
        if (!advance()) return {};
    }
    lastRequest = ms;
    while (nextMs >= 0 && (current.isNull() || nextMs <= ms)) {
        current = std::move(pending);
        if (!advance()) break;
    }
    return error.isEmpty() ? current : QImage{};
}

AudioReader::~AudioReader() { attach(decoder); }

void AudioReader::resetAfterError()
{
    if (message.isEmpty()) return;
    attach(decoder);
    decoder.reset();
    message.clear();
}

bool AudioReader::load(const QString& path)
{
    return loadInput(mediaInput(path), nullptr);
}

bool AudioReader::load(const FrameReader& video)
{
    // Player installation runs on the GUI thread. Reuse the worker's
    // exact byte range and metadata without scanning the file again.
    const auto media = video.metadata();
    return loadInput(video.inputUrl(), &media);
}

bool AudioReader::loadInput(const QString& url, const VideoFileProbe* knownMedia)
{
    attach(decoder);
    decoder.reset();
    input.clear();
    message.clear();
    if (!(knownMedia ? knownMedia->hasAudio : inspect(url, nullptr, &message).hasAudio)) return false;
    input = url;
    nextFrame = -1;
    return true;
}

QByteArray AudioReader::read(qint64 start, int count)
{
    if (input.isEmpty() || count <= 0 || count > kAudioRate || !message.isEmpty()) return {};
    attach(decoder);
    const auto detach = qScopeGuard([&] { if (decoder) decoder->moveToThread(nullptr); });
    if (!decoder || start != nextFrame) {
        decoder = std::make_unique<Process>();
        if (!decoder->launch(audioArgs(input, start, true))) { message = decoderFailure(*decoder); return {}; }
    }
    nextFrame = start + count;
    QByteArray pcm(count * kStereoBytes, '\0');
    receive(*decoder, pcm.data(), pcm.size(), message, &cancelled);
    return message.isEmpty() ? pcm : QByteArray{};
}
}

namespace SnapTray {
bool decodeAudioFile(const QString& path, const AudioPcmSink& sink, QString& error)
{
    using namespace FFmpeg;
    Process decoder;
    error.clear();
    if (!decoder.launch(audioArgs(mediaInput(path), 0))) { error = decoderFailure(decoder); return false; }
    qint64 position = 0;
    constexpr int kFramesPerChunk = 4096;
    QByteArray data(kFramesPerChunk * kStereoBytes, Qt::Uninitialized);
    while (error.isEmpty()) {
        const auto n = receive(decoder, data.data(), data.size(), error);
        if (!n) break;
        // This stream is relative to its first decoded sample. The recording
        // cache supplies the probed start, while imported clips start at zero.
        if (!sink(data.left(n), std::nullopt)) return false;
        position += n / kStereoBytes;
    }
    return error.isEmpty() && position > 0;
}
}

std::unique_ptr<IVideoFrameReader> createFFmpegFrameReader()
{
    return std::make_unique<SnapTray::FFmpeg::FrameReader>();
}
