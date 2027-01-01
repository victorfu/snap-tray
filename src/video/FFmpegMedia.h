#pragma once
#include "encoding/FFmpegProcess.h"
#include "video/IVideoFrameReader.h"
#include "video/IVideoTranscoder.h"
#include <QQueue>
#include <atomic>

namespace SnapTray::FFmpeg {
QString mediaInput(const QString& path);
VideoFileProbe probeFile(const QString& path);
QString waitForMux(Process& mux, const QString& output,
                   const IVideoTranscoder::ProgressCallback& progress, int idleMs);

class FrameReader final : public IVideoFrameReader {
public:
    explicit FrameReader(bool allowSeeking = false) : allowSeeking(allowSeeking) {}
    ~FrameReader() override;
    void cancel() { cancelled = true; }
    void resetAfterError();
    bool load(const QString& path) override;
    QImage frameAt(qint64 ms) override;
    QImage sampleAt(qint64 ms) override;
    QSize videoSize() const override { return media.videoSize; }
    qint64 duration() const override { return media.durationMs; }
    double frameRate() const override { return media.frameRate; }
    VideoFileProbe metadata() const { return media; }
    QString inputUrl() const { return input; }
    QString lastError() const override { return error; }
    qint64 nextTimestampMs() const { return nextMs; }
    qint64 nextFrameTimeMicroseconds() const override { return nextMs < 0 ? -1 : nextMs * 1000; }
private:
    bool advance();
    VideoFileProbe media;
    QString input, error;
    std::atomic_bool cancelled{false};
    std::unique_ptr<Process> decoder;
    QQueue<qint64> timestamps;
    QByteArray partial;
    QImage current, pending;
    qint64 nextMs = -1;
    qint64 lastRequest = -1;
    bool transformed = false;
    bool allowSeeking;
};

class AudioReader {
public:
    ~AudioReader();
    void cancel() { cancelled = true; }
    void resetAfterError();
    bool load(const QString& path);
    bool load(const FrameReader& video);
    QByteArray read(qint64 startFrame, int frames);
    QString error() const { return message; }
private:
    bool loadInput(const QString& url, const VideoFileProbe* knownMedia);
    std::atomic_bool cancelled{false};
    std::unique_ptr<Process> decoder;
    QString input, message;
    qint64 nextFrame = -1;
};
}
