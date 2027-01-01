#include "recording/AudioSegmentReader.h"
#include "FFmpegMedia.h"
#include "VideoTranscoderFaultInjection.h"
#include <QDebug>
#include <QDeadlineTimer>
#include "encoding/FFmpegEncoder.h"
#include "encoding/VideoBitrate.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <cmath>
#include <sys/stat.h>

namespace {
using namespace SnapTray::FFmpeg;
constexpr int kMuxIdleTimeoutMs = 60000;
constexpr int kMuxPollMs = 100;
constexpr int kMuxProgress = 90;
bool sameFile(const QString& a, const QString& b) {
    if (QFileInfo(a).absoluteFilePath() == QFileInfo(b).absoluteFilePath()) return true;
    struct stat first{}, second{};
    return ::stat(QFile::encodeName(a).constData(), &first) == 0
        && ::stat(QFile::encodeName(b).constData(), &second) == 0
        && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}
class FFmpegTranscoder final : public IVideoTranscoder, public VideoTranscoderFaultInjection {
    VideoTranscodeFault fault = VideoTranscodeFault::None;
public:
    void setFaultForTesting(VideoTranscodeFault value) override { fault = value; }
    VideoFileProbe probe(const QString& path) override { return probeFile(path); }
    bool supportsFrameFilter() const override { return true; }
    bool supportsOutputOptions() const override { return true; }
    bool supportsSegments() const override { return true; }
    bool supportsAudioMix() const override { return true; }
    bool supportsVideoCodec(const QString& codec) const override {
        return IVideoTranscoder::supportsVideoCodec(codec)
            || (codec == QLatin1String(kVideoCodecHevc) && FFmpegEncoder::isHevcAvailable());
    }
    VideoTranscodeResult transcode(const VideoTranscodeRequest& request, const ProgressCallback& progress) override {
        // Joined parts (#185) and remixed tracks (#189) both rebuild the audio.
        if (!request.segments.empty() || !request.audioTracksVideoPath.isEmpty() || !request.audioClips.isEmpty()) return transcodeSegments(request, progress);
        VideoTranscodeResult result;
        auto fail = [&](const QString& message) { result.audioCopied = false; result.errorMessage = message; qWarning() << "FFmpeg export:" << message; return result; };
        if (sameFile(request.inputPath, request.outputPath)) return fail(QStringLiteral("Input and output paths must identify different files."));
        const auto source = probe(request.inputPath);
        const qint64 start = request.startMs, end = request.endMs < 0 ? source.durationMs : qMin(request.endMs, source.durationMs);
        if (!source.valid || start < 0 || start >= end) return fail(QStringLiteral("Invalid input or trim range."));
        const SnapTray::TimelineMap timeline({{start, end, 1.0}});
        const QRect bounds(QPoint(), source.videoSize);
        QRect crop = request.cropRect.isEmpty() ? bounds : request.cropRect.intersected(bounds);
        crop.setWidth(crop.width() & ~1); crop.setHeight(crop.height() & ~1);
        if (crop.width() < 2 || crop.height() < 2)
            return fail(QStringLiteral("Crop rectangle is outside the video."));
        const int sourceFps = qBound(1, qRound(source.frameRate), 240);
        const int fps = request.frameRate > 0 ? qMin(request.frameRate, sourceFps) : sourceFps;
        const bool hevc = request.videoCodec == QLatin1String(kVideoCodecHevc);
        if (!supportsVideoCodec(request.videoCodec))
            return fail(QStringLiteral("Unsupported video codec: %1").arg(request.videoCodec));
        // What the frame filter returns (it may frame the picture, #184).
        const QSize filteredSize = request.frameFilter && !request.filterOutputSize.isEmpty()
            ? request.filterOutputSize : crop.size();
        // Never larger than that, even sides.
        QSize outputSize = request.outputSize.isEmpty() ? filteredSize : request.outputSize.boundedTo(filteredSize);
        outputSize = QSize(qMax(2, outputSize.width() & ~1), qMax(2, outputSize.height() & ~1));
        // Frames closer together than this are dropped at a lower output rate.
        const qint64 outputInterval = qMax<qint64>(1, qRound(1000.0 / fps));
        const bool dropFrames = fps < sourceFps;
        const auto toOutputSize = [&outputSize](QImage& image) {
            if (image.size() != outputSize)
                image = image.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        };
        QTemporaryDir temporary(QFileInfo(request.outputPath).absolutePath() + QStringLiteral("/.snaptray-export-XXXXXX"));
        if (!temporary.isValid()) return fail(QStringLiteral("Cannot create export staging directory."));
        const QString video = temporary.filePath("video.mp4");
        FFmpegEncoder encoder;
        encoder.setBitrate(request.videoBitrate > 0 ? request.videoBitrate
            : SnapTray::VideoBitrate::forQuality(outputSize, fps, kDefaultTranscodeQuality));
        encoder.setHevc(hevc);
        if (!encoder.start(video, outputSize, fps)) return fail(encoder.lastError());
        FrameReader reader;
        if (!reader.load(request.inputPath)) return fail(reader.lastError());
        // Preserve actual source presentation times. Sampling a new fixed grid
        // after an unaligned trim would shift video relative to copied audio.
        qint64 sourceTime = start;
        qint64 writtenTime = -1;
        // The output clock: the next frame is due one exact interval after
        // the previous one was due (not after the frame kept), so a ratio
        // like 24 -> 15 keeps 5 of every 8 frames instead of every other one.
        const double exactInterval = 1000.0 / fps;
        double nextDue = 0.0;
        QImage lastSource;
        QImage pendingSource;
        qint64 pendingTime = -1, pendingSourceTime = 0;
        auto flush = [&](qint64 until) {
            if (pendingTime < 0) return true;
            QImage frame = request.frameFilter ? pendingSource.copy() : pendingSource;
            if (request.frameFilter) {
                const auto coverage = timeline.sourceIntervalForHoldMicroseconds(
                    pendingSourceTime * 1000, (until - pendingTime) * 1000);
                if (!coverage) return false;
                request.frameFilter(frame, pendingSourceTime, coverage->endMs());
            }
            toOutputSize(frame);
            encoder.writeFrame(frame, pendingTime);
            return encoder.isRunning();
        };
        auto queue = [&](const QImage& frame, qint64 outMs, qint64 sourceMs) {
            if (pendingTime >= 0 && !flush(outMs)) return false;
            pendingSource = frame;
            pendingTime = outMs;
            pendingSourceTime = sourceMs;
            writtenTime = outMs;
            return true;
        };
        while (sourceTime < end) {
            const qint64 time = sourceTime-start;
            if (progress && !progress(int(time*85/(end-start)))) return fail(QStringLiteral("Export cancelled."));
            const QImage image = reader.frameAt(sourceTime);
            if (image.isNull()) return fail(reader.lastError());
            const qint64 next = reader.nextTimestampMs();
            if (next >= 0 && next <= sourceTime) return fail(QStringLiteral("Invalid source frame timing."));
            // A lower output rate keeps a frame once a whole output interval
            // has passed since the last one written, and always the last
            // frame before a pause in the source, so the newest picture is
            // what a still stretch (and its effects) shows.
            const bool beforePause = (next < 0 ? end : next) - sourceTime >= outputInterval;
            // A millisecond of slack absorbs rounded source timestamps.
            const bool keep = !dropFrames || writtenTime < 0 || beforePause || time + 1 >= nextDue;
            if (keep && dropFrames) {
                // On schedule: the next one is due an exact interval later. Kept
                // off schedule (the last before a pause) or fallen behind: the
                // clock restarts from this frame.
                const bool onSchedule = time + 1 >= nextDue && time - nextDue <= exactInterval;
                nextDue = onSchedule ? nextDue + exactInterval : time + exactInterval;
            }
            if (keep) {
                lastSource = crop == bounds ? image : image.copy(crop);
                if (!queue(lastSource, time, sourceTime)) return fail(encoder.lastError());
            }
            if (request.frameFilter && keep) {
                // Effects move on over a still picture (a pointer over a
                // static screen, a ripple): fill source gaps at the frame rate.
                const qint64 gapEnd = next < 0 ? end : qMin(next, end);
                for (qint64 t = sourceTime + outputInterval; gapEnd - t >= outputInterval / 2; t += outputInterval) {
                    // A long gap is many frames: keep reporting, and stop on Cancel.
                    if (progress && !progress(int((t - start) * 85 / (end - start))))
                        return fail(QStringLiteral("Export cancelled."));
                    if (!queue(lastSource, t - start, t)) return fail(encoder.lastError());
                }
            }
            if (next < 0 || next >= end) break;
            sourceTime = next;
        }
        // Hold the final image through a source gap at the end of the trim.
        const qint64 finalTime = qMax<qint64>(0, end-start-qRound(1000.0/fps));
        if (writtenTime < finalTime) {
            if (!queue(lastSource, finalTime, start + finalTime)) return fail(encoder.lastError());
        }
        if (!flush(end - start)) return fail(encoder.lastError());
        encoder.finish();
        if (!encoder.lastError().isEmpty()) return fail(encoder.lastError());
        const QString muxed = temporary.filePath("output.mp4");
        const bool copyAudio = source.hasAudio && source.audioEndMs > start && source.audioStartMs < end;
        QStringList args{"-nostdin", "-xerror", "-v", "error", "-i", video};
        if (copyAudio) {
            if (fault == VideoTranscodeFault::AudioInputUnsupported)
                return fail(QStringLiteral("Cannot configure audio passthrough."));
            // Rebase the absolute audio timestamps by the trim point only.
            // FFmpeg otherwise also subtracts the first stream's start time.
            args << "-copyts" << "-seek_timestamp" << "1"
                 << "-ss" << QString::number(start / 1000.0, 'f', 3)
                 << "-itsoffset" << QString::number(-start / 1000.0, 'f', 3)
                 << "-i" << QFileInfo(request.inputPath).absoluteFilePath();
        }
        args << "-map" << "0:v:0";
        if (copyAudio) {
            args << "-map" << "1:a:0";
            // Input seeking can return packets from the preceding video keyframe.
            // Drop negative, rebased AAC timestamps instead of hiding them in an edit list.
            if (start > 0) args << "-ss" << "0" << "-copypriorss:a" << "0";
            args << "-t" << QString::number((end - start) / 1000.0, 'f', 3);
        }
        args << "-c" << "copy" << muxed;
        Process mux;
        if (!mux.launch(args)) return fail(mux.failure());
        if (copyAudio && fault == VideoTranscodeFault::AudioRetimeFailure)
            return fail(QStringLiteral("Cannot retime audio packet."));
        const auto muxError = waitForMux(mux, muxed, progress, kMuxIdleTimeoutMs);
        if (!muxError.isEmpty()) return fail(muxError);
        if (copyAudio && fault == VideoTranscodeFault::AudioAppendFailure)
            return fail(QStringLiteral("Cannot append audio packet."));
        const auto verified = probe(muxed);
        if (!verified.valid || verified.videoSize != outputSize
            || qAbs(verified.durationMs - (end-start)) > qMax(100, 2000/fps)
            || (source.hasAudio && qMin(end,source.audioEndMs)-qMax(start,source.audioStartMs) > kAudioCoverageToleranceMs && !verified.hasAudio))
            return fail(QStringLiteral("Export validation failed."));
        result.audioCopied = verified.hasAudio;
        QSaveFile destination(request.outputPath);
        QFile staged(muxed);
        if (!staged.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) return fail(QStringLiteral("Cannot open export destination."));
        while (!staged.atEnd()) {
            const auto data = staged.read(1024*1024);
            if (data.isEmpty() || destination.write(data) != data.size()) return fail(QStringLiteral("Cannot write export destination."));
            if (progress && !progress(99)) return fail(QStringLiteral("Export cancelled."));
        }
        if (progress && !progress(100)) return fail(QStringLiteral("Export cancelled."));
        if (!destination.commit()) return fail(destination.errorString());
        result.success = true; result.startMs = start; return result;
    }

private:
    // #185: the kept parts joined, each at its speed. Video frames are placed
    // at output times; audio is decoded and written again, from the source
    // through the shared pitch-preserving reader for sped-up parts, so every
    // seam stays in sync (passthrough could not cut between AAC packets).
    VideoTranscodeResult transcodeSegments(const VideoTranscodeRequest& request, const ProgressCallback& progress) {
        VideoTranscodeResult result;
        auto fail = [&](const QString& message) { result.audioCopied = false; result.errorMessage = message; qWarning() << "FFmpeg export:" << message; return result; };
        if (sameFile(request.inputPath, request.outputPath)) return fail(QStringLiteral("Input and output paths must identify different files."));
        const auto source = probe(request.inputPath);
        if (!source.valid) return fail(QStringLiteral("Invalid input or trim range."));
        std::vector<SnapTray::TimelineSegment> segments;
        std::vector<SnapTray::TimelineSegment> requested = request.segments;
        if (requested.empty()) {
            requested.push_back({request.startMs, request.endMs < 0 ? source.durationMs : request.endMs, 1.0});
        }
        for (auto segment : requested) {
            segment.endMs = qMin(segment.endMs, source.durationMs);
            if (segment.endMs > segment.startMs && segment.startMs >= 0 && segment.speed > 0.0) segments.push_back(segment);
        }
        if (segments.empty()) return fail(QStringLiteral("Invalid input or trim range."));
        std::vector<qint64> outStarts{0};
        for (const auto& segment : segments) outStarts.push_back(outStarts.back() + segment.outputLengthMs());
        const SnapTray::TimelineMap timeline(segments);
        const qint64 outDuration = outStarts.back();
        if (outDuration <= 0) return fail(QStringLiteral("Invalid input or trim range."));

        const QRect bounds(QPoint(), source.videoSize);
        QRect crop = request.cropRect.isEmpty() ? bounds : request.cropRect.intersected(bounds);
        crop.setWidth(crop.width() & ~1); crop.setHeight(crop.height() & ~1);
        if (crop.width() < 2 || crop.height() < 2) return fail(QStringLiteral("Crop rectangle is outside the video."));
        const int sourceFps = qBound(1, qRound(source.frameRate), 240);
        const int fps = request.frameRate > 0 ? qMin(request.frameRate, sourceFps) : sourceFps;
        if (!supportsVideoCodec(request.videoCodec))
            return fail(QStringLiteral("Unsupported video codec: %1").arg(request.videoCodec));
        const QSize filteredSize = request.frameFilter && !request.filterOutputSize.isEmpty()
            ? request.filterOutputSize : crop.size();
        QSize outputSize = request.outputSize.isEmpty() ? filteredSize : request.outputSize.boundedTo(filteredSize);
        outputSize = QSize(qMax(2, outputSize.width() & ~1), qMax(2, outputSize.height() & ~1));
        const qint64 interval = qMax<qint64>(1, qRound(1000.0 / fps));
        const double exactOutInterval = 1000.0 / fps;

        // Audio is present when any audible part reaches the source (or separate tracks).
        std::unique_ptr<SnapTray::AudioTrackMixer> tracks;
        if (!request.audioTracksVideoPath.isEmpty() || !request.audioClips.isEmpty()) {
            tracks = std::make_unique<SnapTray::AudioTrackMixer>(request.audioTracksVideoPath.isEmpty() ? request.inputPath : request.audioTracksVideoPath, request.audioMix);
            if (!request.audioTracksVideoPath.isEmpty() && !tracks->hasSeparateTracks())
                return fail(QStringLiteral("Cannot read the separate audio tracks."));
            if (!tracks->setClips(request.audioClips)) return fail(QStringLiteral("Cannot read the imported audio clips."));
        }
        const bool withAudio = source.exportsAudio(segments, bool(tracks));
        QTemporaryDir temporary(QFileInfo(request.outputPath).absolutePath() + QStringLiteral("/.snaptray-export-XXXXXX"));
        if (!temporary.isValid()) return fail(QStringLiteral("Cannot create export staging directory."));
        const QString staged = temporary.filePath("output.mp4");
        FFmpegEncoder encoder;
        encoder.setBitrate(request.videoBitrate > 0 ? request.videoBitrate
            : SnapTray::VideoBitrate::forQuality(outputSize, fps, kDefaultTranscodeQuality));
        encoder.setHevc(request.videoCodec == QLatin1String(kVideoCodecHevc));
        constexpr int kAudioRate = 48000, kAudioChannels = 2, kAudioBits = 16;
        constexpr int kAudioChunk = 4800; // 100 ms
        AudioReader audio;
        if (withAudio) {
            if ((!tracks || !tracks->hasSeparateTracks()) && source.hasAudio && !audio.load(request.inputPath))
                return fail(QStringLiteral("Cannot read source audio: %1").arg(audio.error()));
            encoder.setAudioFormat(kAudioRate, kAudioChannels, kAudioBits);
        }
        if (tracks && !tracks->hasSeparateTracks() && source.hasAudio)
            tracks->setFallback([&audio](qint64 start, int count) { return audio.read(start, count); });
        if (!encoder.start(staged, outputSize, fps)) return fail(encoder.lastError());
        if (withAudio && !encoder.isAudioEnabled()) return fail(QStringLiteral("Cannot encode audio."));

        // Audio follows the video as it is written, a part at a time.
        qint64 audioOutFrame = 0;
        int readerPart = -1;
        SnapTray::AudioSegmentReader audioReader([&](qint64 start, int count) {
            return tracks ? tracks->read(start, count) : audio.read(start, count);
        });
        const qint64 audioEndFrame = outDuration * kAudioRate / 1000;
        auto writeAudioUntil = [&](qint64 outMs) -> bool {
            if (!withAudio) return true;
            const qint64 until = qMin(audioEndFrame, outMs * kAudioRate / 1000);
            while (audioOutFrame < until) {
                // The part this output sample belongs to.
                size_t index = 0;
                while (index + 1 < segments.size() && outStarts[index + 1] * kAudioRate / 1000 <= audioOutFrame) ++index;
                const qint64 partEnd = qMin(until, outStarts[index + 1] * kAudioRate / 1000);
                const int count = int(qMin<qint64>(kAudioChunk, partEnd - audioOutFrame));
                if (count <= 0) break;
                if (readerPart != int(index)) { audioReader.begin(segments[index]); readerPart = int(index); }
                const QByteArray pcm = audioReader.read(count);
                if (pcm.size() != count * SnapTray::AudioTracks::kBytesPerFrame) return false;
                encoder.writeAudioSamples(pcm, audioOutFrame);
                if (!encoder.isRunning()) return false;
                audioOutFrame += count;
            }
            return true;
        };

        const auto toOutputSize = [&outputSize](QImage& image) {
            if (image.size() != outputSize)
                image = image.scaled(outputSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        };
        FrameReader reader;
        if (!reader.load(request.inputPath)) return fail(reader.lastError());
        qint64 writtenOut = -1;
        // The output clock, as on the plain path: the next frame is due one
        // exact interval after the previous one was due, so a 1.5x part of a
        // 30 fps recording keeps 30 fps, not every other frame (PR #199 review).
        double nextDueOut = 0.0;
        QImage lastSource;
        QImage pendingSource;
        qint64 pendingOut = -1, pendingSourceMs = 0;
        SnapTray::TimelineSegment pendingSegment;
        auto flush = [&](qint64 outEndMs) {
            if (pendingOut < 0) return true;
            QImage frame = request.frameFilter ? pendingSource.copy() : pendingSource;
            if (request.frameFilter) {
                const auto coverage = timeline.sourceIntervalForHoldMicroseconds(
                    pendingSourceMs * 1000, (outEndMs - pendingOut) * 1000);
                if (!coverage) return false;
                request.frameFilter(frame, pendingSourceMs, coverage->endMs());
            }
            toOutputSize(frame);
            encoder.writeFrame(frame, pendingOut);
            return encoder.isRunning() && writeAudioUntil(outEndMs);
        };
        auto queue = [&](const QImage& frame, qint64 outMs, qint64 sourceMs,
                         const SnapTray::TimelineSegment& segment) {
            if (pendingOut >= 0 && !flush(outMs)) return false;
            pendingSource = frame;
            pendingOut = writtenOut = outMs;
            pendingSourceMs = sourceMs;
            pendingSegment = segment;
            return true;
        };
        for (size_t index = 0; index < segments.size(); ++index) {
            const auto& segment = segments[index];
            const qint64 outStart = outStarts[index], outEnd = outStarts[index + 1];
            auto toOut = [&](qint64 sourceMs) {
                return outStart + qint64(std::llround(double(sourceMs - segment.startMs) / segment.speed));
            };
            bool first = true;
            qint64 sourceTime = segment.startMs;
            while (sourceTime < segment.endMs) {
                const qint64 outTime = toOut(sourceTime);
                if (outTime >= outEnd) break;
                if (progress && !progress(int(outTime * 85 / outDuration))) return fail(QStringLiteral("Export cancelled."));
                const QImage image = reader.frameAt(sourceTime);
                if (image.isNull()) return fail(reader.lastError());
                const qint64 next = reader.nextTimestampMs();
                if (next >= 0 && next <= sourceTime) return fail(QStringLiteral("Invalid source frame timing."));
                const qint64 nextOut = next < 0 || next >= segment.endMs ? outEnd : toOut(next);
                // Faster parts and lower rates drop frames closer than an
                // interval; the first frame of a part and the last before a
                // pause are always kept.
                const bool keep = first || writtenOut < 0 || nextOut - outTime >= interval
                    || outTime + 1 >= nextDueOut;
                if (keep && outTime > writtenOut) {
                    // On schedule: the next one is due an exact interval later.
                    // Kept off schedule (a part's first frame, the last before a
                    // pause) or fallen behind: the clock restarts from this frame.
                    const bool onSchedule = outTime + 1 >= nextDueOut && outTime - nextDueOut <= exactOutInterval;
                    nextDueOut = onSchedule ? nextDueOut + exactOutInterval : outTime + exactOutInterval;
                    lastSource = crop == bounds ? image : image.copy(crop);
                    if (!queue(lastSource, outTime, sourceTime, segment))
                        return fail(encoder.lastError().isEmpty() ? audio.error() : encoder.lastError());
                    // Effects move on over a still or slowed picture.
                    if (request.frameFilter) {
                        for (qint64 o = outTime + interval; nextOut - o >= interval / 2; o += interval) {
                            if (progress && !progress(int(o * 85 / outDuration))) return fail(QStringLiteral("Export cancelled."));
                            const qint64 sourceMs = segment.startMs + qint64(std::llround(double(o - outStart) * segment.speed));
                            if (!queue(lastSource, o, sourceMs, segment))
                                return fail(encoder.lastError().isEmpty() ? audio.error() : encoder.lastError());
                        }
                    }
                }
                first = false;
                if (next < 0 || next >= segment.endMs) break;
                sourceTime = next;
            }
        }
        const qint64 finalTime = qMax<qint64>(0, outDuration - interval);
        if (writtenOut < finalTime && pendingOut >= 0) {
            const qint64 sourceMs = qMin(pendingSegment.endMs - 1, pendingSourceMs
                + qint64(std::llround((finalTime - pendingOut) * pendingSegment.speed)));
            if (!queue(pendingSource, finalTime, sourceMs, pendingSegment)) return fail(encoder.lastError());
        }
        // The pending frame covers the final hold, including its mask interval.
        if (!flush(outDuration)) return fail(encoder.lastError().isEmpty() ? audio.error() : encoder.lastError());
        if (!writeAudioUntil(outDuration)) return fail(QStringLiteral("Cannot write audio: %1").arg(audio.error()));
        encoder.finish();
        if (!encoder.lastError().isEmpty()) return fail(encoder.lastError());
        const auto verified = probe(staged);
        if (!verified.valid || verified.videoSize != outputSize
            || qAbs(verified.durationMs - outDuration) > qMax(100, 2000 / fps) || (withAudio && !verified.hasAudio))
            return fail(QStringLiteral("Export validation failed."));
        QSaveFile destination(request.outputPath);
        QFile stagedFile(staged);
        if (!stagedFile.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) return fail(QStringLiteral("Cannot open export destination."));
        while (!stagedFile.atEnd()) {
            const auto data = stagedFile.read(1024*1024);
            if (data.isEmpty() || destination.write(data) != data.size()) return fail(QStringLiteral("Cannot write export destination."));
            if (progress && !progress(99)) return fail(QStringLiteral("Export cancelled."));
        }
        if (progress && !progress(100)) return fail(QStringLiteral("Export cancelled."));
        if (!destination.commit()) return fail(destination.errorString());
        result.success = true;
        result.audioCopied = withAudio;
        result.startMs = segments.front().startMs;
        return result;
    }
};
}
std::unique_ptr<IVideoTranscoder> createFFmpegTranscoder() { return std::make_unique<FFmpegTranscoder>(); }

QString SnapTray::FFmpeg::waitForMux(Process& mux, const QString& output,
                                    const IVideoTranscoder::ProgressCallback& progress, int idleMs)
{
    QDeadlineTimer deadline(idleMs);
    qint64 written = 0;
    while (!mux.complete(int(qMin<qint64>(kMuxPollMs, deadline.remainingTime())))) {
        if (mux.state() == QProcess::NotRunning || mux.error() != QProcess::Timedout)
            return mux.failure();
        const auto size = QFileInfo(output).size();
        if (size > written) {
            written = size;
            deadline.setRemainingTime(idleMs);
        } else if (deadline.hasExpired()) {
            return mux.failure();
        }
        if (progress && !progress(kMuxProgress)) return QStringLiteral("Export cancelled.");
    }
    return {};
}
