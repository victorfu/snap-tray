#include "encoding/FFmpegEncoder.h"
#include "encoding/EncoderFactory.h"
#include "recording/SessionClock.h"
#include "video/IVideoFrameReader.h"
#include "video/IVideoTranscoder.h"
#include <QFileInfo>
#include <memory>
#include <QtTest>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtEndian>
#include <cmath>

#include "encoding/FFmpegProcess.h"
using namespace SnapTray::FFmpeg;

static QJsonObject probe(const QString& path)
{
    return QJsonDocument::fromJson(query("ffprobe", {"-v", "error", "-show_streams", "-show_format",
        "-of", "json", path})).object();
}

class TestFFmpegEncoder : public QObject
{
    Q_OBJECT
private slots:
    void cliLifecycle();
    void missingAacFallsBackToVideo();
    void hardwareOnlyHevc();
    void modernFrameTiming();
    void timingProbeRetriesAfterTimeout();
    void delayedVideo_data();
    void delayedVideo();
    void trailerFailure_data();
    void trailerFailure();
    void slowMetadataProbe();
    void unresponsiveProcess();
    void roundTrip_data();
    void roundTrip();
    void invalidConfiguration();
    void abortAndFailurePreserveDestination();
    void emptyRecordingAndReuse();
    void fragmentedCrashLeavesPlayablePrefix_data();
    void fragmentedCrashLeavesPlayablePrefix();
    void unfragmentedCrashLeavesNothingAtThePath();
    void fragmentedNeverOverwritesExistingFile();
    void writtenBytesAreReportedBeforeCommit();
    void audioPacketsMatchAcrossChunkSizes();
    void audioAbortFailureAndReuse();
};

void TestFFmpegEncoder::missingAacFallsBackToVideo()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write(R"(#!/bin/sh
case " $* " in
    *" -encoders "*) echo " V..... libx264 H.264"; exit 0 ;;
    *" -c:a aac "*) exit 1 ;;
esac
PATH=${PATH#*:}
exec ffmpeg "$@"
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8() + ':' + path);
    EncoderFactory::EncoderConfig config;
    config.enableAudio = true;
    config.frameSize = QSize(128, 96);
    config.outputPath = dir.filePath("silent.mp4");
    auto result = EncoderFactory::create(config, nullptr);
    std::unique_ptr<IVideoEncoder> encoder(result.nativeEncoder);
    QVERIFY2(result.success, qPrintable(result.errorMessage));
    QVERIFY(!result.audioEnabled);
    QVERIFY(!result.audioWarning.isEmpty());
    QImage frame(config.frameSize, QImage::Format_RGB32);
    frame.fill(Qt::green);
    encoder->writeFrame(frame, 0);
    encoder->finish();
    QVERIFY2(encoder->lastError().isEmpty(), qPrintable(encoder->lastError()));
    QCOMPARE(probe(config.outputPath)["streams"].toArray().size(), 1);
}

void TestFFmpegEncoder::slowMetadataProbe()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffprobe"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write(R"(#!/bin/sh
if [ ! -f "$0.attempted" ]; then
    : > "$0.attempted"
    exec sleep 15
fi
sleep 3.2
echo '{"format":{"duration":"1.5"},"streams":[{"codec_type":"video","width":128,"height":96}]}'
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8() + ':' + path);
    auto transcoder = IVideoTranscoder::create();
    const auto recording = dir.filePath("slow.mp4");
    const auto stalled = transcoder->probe(recording);
    QVERIFY(!stalled.valid);
    QVERIFY(stalled.probeTimedOut);
    const auto result = transcoder->probe(recording);
    QVERIFY(!result.probeTimedOut);
    QVERIFY(result.valid);
    QCOMPARE(result.durationMs, 1500);
}

void TestFFmpegEncoder::timingProbeRetriesAfterTimeout()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write(R"(#!/bin/sh
if [ ! -f "$0.attempted" ]; then
    : > "$0.attempted"
    exec /bin/sleep 10
fi
echo "ffmpeg version"
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    passthroughTiming();
    QCOMPARE(passthroughTiming(), QStringList({"-fps_mode", "passthrough"}));
}

void TestFFmpegEncoder::delayedVideo_data()
{
    QTest::addColumn<bool>("missing");
    QTest::addColumn<bool>("audio");
    QTest::newRow("late PCM") << false << true;
    QTest::newRow("silent fallback") << true << true;
    QTest::newRow("video only") << true << false;
}

void TestFFmpegEncoder::delayedVideo()
{
    QFETCH(bool, missing);
    QFETCH(bool, audio);
    QTemporaryDir dir;
    const auto path = dir.filePath("late.mp4");
    FFmpegEncoder encoder;
    if (audio) encoder.setAudioFormat(48000, 2, 16);
    QVERIFY(encoder.setFragmentedOutput(true));
    QImage frame(128, 96, QImage::Format_RGB32);
    frame.fill(Qt::red);
    QVERIFY(encoder.start(path, frame.size(), 30));
    constexpr int firstMs = 500;
    constexpr qint64 nsPerMs = 1000000;
    constexpr int pauseMs = 3000;
    constexpr int resumedFrame = 30;
    SnapTray::SessionClock clock;
    clock.start(0);
    for (int i = 0; i < 60; ++i) {
        const auto captureMs = firstMs + i * 1000 / 30 + (i >= resumedFrame ? pauseMs : 0);
        if (i == resumedFrame) {
            clock.pause((captureMs - pauseMs) * nsPerMs);
            clock.resume(captureMs * nsPerMs);
        }
        qint64 timeNs = -1;
        QCOMPARE(clock.admit(captureMs * nsPerMs, &timeNs), SnapTray::SessionClock::Admission::Accepted);
        encoder.writeFrame(frame, clock.toEncoderMs(timeNs));
        if (!missing) encoder.writeAudioSamples(QByteArray(1600 * 4, '\0'), i * 1600);
    }
    encoder.finish();
    QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));
    const auto streams = probe(path)["streams"].toArray();
    QCOMPARE(streams.size(), audio ? 2 : 1);
    const auto start = [&](int index) {
        return qRound(streams[index].toObject()["start_time"].toString().toDouble() * 1000);
    };
    // AAC priming can shift the origin by one packet.
    constexpr int primingMs = 22;
    if (audio) QCOMPARE_LE(qAbs(start(1)), primingMs);
    QCOMPARE_LE(qAbs(start(0) - firstMs), primingMs);
    const auto packets = query("ffprobe", {"-v", "error", "-select_streams", "v", "-show_entries",
                                           "packet=pts_time", "-of", "csv=p=0", path}).trimmed().split('\n');
    QList<int> times;
    for (const auto& packet : packets) times.append(qRound(packet.toDouble() * 1000));
    std::sort(times.begin(), times.end());
    QCOMPARE(times.size(), 60);
    const auto end = IVideoTranscoder::create()->probe(path).durationMs;
    QCOMPARE(std::count_if(times.begin(), times.end(), [end](int pts) { return pts >= end; }), 0);
    QCOMPARE_LE(qAbs(end - (firstMs + 2000)), primingMs);
    const auto eventMs = clock.toEncoderMs(clock.recordingTimeAt((firstMs + 1000 + pauseMs) * nsPerMs));
    QCOMPARE_LE(qAbs(times.at(resumedFrame) - eventMs), primingMs);
}

void TestFFmpegEncoder::trailerFailure_data()
{
    QTest::addColumn<bool>("existing");
    QTest::addColumn<bool>("silent");
    QTest::addColumn<bool>("fragmented");
    QTest::newRow("short regular MP4") << true << true << false;
    QTest::newRow("keep fragmented prefix") << false << false << true;
    QTest::newRow("preserve destination") << true << false << true;
    QTest::newRow("silent short trailer") << false << true << true;
    QTest::newRow("silent short replacement") << true << true << true;
}

void TestFFmpegEncoder::trailerFailure()
{
    QFETCH(bool, existing);
    QFETCH(bool, silent);
    QFETCH(bool, fragmented);
    QTemporaryDir dir;
    if (silent) {
        QFile marker(dir.filePath("ffmpeg.short"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
    }
    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    // Model the FFmpeg 4.4 trailer error that only changes the exit status with -xerror.
    script.write(R"(#!/bin/sh
PATH=${PATH#*:}
case " $* " in
    *" -f matroska "*) ;;
    *) exec ffmpeg "$@" ;;
esac
ffmpeg "$@" || exit 1
if [ -f "$0.short" ]; then
    for output do :; done
    exec truncate -s -16 "$output"
fi
echo 'Error writing trailer: No space left on device' >&2
case " $* " in *" -xerror "*) exit 1 ;; esac
exit 0
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8() + ':' + path);
    QFile destination(dir.filePath("video.mp4"));
    if (existing) {
        QVERIFY(destination.open(QIODevice::WriteOnly));
        destination.write("original");
        destination.close();
    }
    FFmpegEncoder encoder;
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    QVERIFY(encoder.setFragmentedOutput(fragmented));
    QImage frame(128, 96, QImage::Format_RGB32);
    frame.fill(Qt::red);
    QVERIFY(encoder.start(destination.fileName(), frame.size(), 30));
    for (int i = 0; i < 90; ++i) encoder.writeFrame(frame, i * 1000 / 30);
    encoder.finish();
    QCOMPARE(finished.count(), 1);
    QVERIFY(!finished.first().first().toBool());
    QVERIFY2(encoder.lastError().contains(silent ? "incomplete" : "No space left"), qPrintable(encoder.lastError()));
    if (existing) {
        QVERIFY(destination.open(QIODevice::ReadOnly));
        QCOMPARE(destination.readAll(), QByteArray("original"));
    } else {
        QVERIFY(IVideoTranscoder::create()->probe(destination.fileName()).valid);
    }
}

void TestFFmpegEncoder::hardwareOnlyHevc()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write(R"(#!/bin/sh
case " $* " in
  *" -encoders "*) echo ' V..... hevc_nvenc NVIDIA HEVC' ;;
  *" -version "*) exit 0 ;;
  *" -c:v hevc_nvenc "*" -frames:v 1 "*) test -f "$0.ready" ;;
  *) exit 1 ;;
esac
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto preference = qgetenv("SNAPTRAY_FFMPEG_ENCODER");
    const auto restore = qScopeGuard([&] {
        qputenv("PATH", path);
        if (preference.isNull()) qunsetenv("SNAPTRAY_FFMPEG_ENCODER");
        else qputenv("SNAPTRAY_FFMPEG_ENCODER", preference);
    });
    qputenv("PATH", dir.path().toUtf8());
    qputenv("SNAPTRAY_FFMPEG_ENCODER", "hevc_nvenc");
    QVERIFY(!FFmpegEncoder::isHevcAvailable());
    QFile ready(script.fileName() + ".ready");
    QVERIFY(ready.open(QIODevice::WriteOnly));
    QVERIFY(FFmpegEncoder::isHevcAvailable());
    qputenv("SNAPTRAY_FFMPEG_ENCODER", "software");
    QVERIFY(!FFmpegEncoder::isHevcAvailable());
}

void TestFFmpegEncoder::modernFrameTiming()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    // Emulate a tool that requires fps_mode even on a legacy test host.
    script.write(R"(#!/bin/bash
PATH=${PATH#*:}
case " $* " in
    *" -vsync "*) exit 8 ;;
    *" -fps_mode passthrough "*) ;;
    *" -f matroska "*|*" -f rawvideo "*) exit 9 ;;
esac
if ffmpeg -fps_mode passthrough -version >/dev/null 2>&1; then
    exec ffmpeg "$@"
fi
args=()
for arg in "$@"; do
    case "$arg" in
        -fps_mode) args+=(-vsync) ;;
        passthrough) args+=(0) ;;
        *) args+=("$arg") ;;
    esac
done
exec ffmpeg "${args[@]}"
)");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8() + ':' + path);
    FFmpegEncoder encoder;
    const auto file = dir.filePath("modern.mp4");
    QImage frame(128, 96, QImage::Format_RGB32);
    frame.fill(Qt::blue);
    QVERIFY(encoder.start(file, frame.size(), 30));
    encoder.writeFrame(frame, 0);
    encoder.finish();
    QVERIFY2(encoder.lastError().isEmpty(), qPrintable(encoder.lastError()));
    auto reader = IVideoFrameReader::create();
    QVERIFY(reader->load(file));
    QVERIFY2(!reader->frameAt(0).isNull(), qPrintable(reader->lastError()));
}

void TestFFmpegEncoder::cliLifecycle()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    FFmpegEncoder encoder;
    QVERIFY(!encoder.isAvailable());
    const QString output = dir.filePath("my clip.mp4");
    const QSize size(128, 96);
    QVERIFY(!encoder.start(output, size, 30));
    QVERIFY(encoder.lastError().contains("sudo apt install ffmpeg"));

    QFile script(dir.filePath("ffmpeg"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/nonexistent/interpreter\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QCOMPARE(executable(), script.fileName());
    QVERIFY(encoder.isAvailable());
    QVERIFY(!encoder.start(output, size, 30));
    QVERIFY(!encoder.lastError().isEmpty());

    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$0.args\"\n/bin/cat >/dev/null\necho 'device unavailable' >&2\nexit 17\n");
    script.close();
    encoder.setAudioFormat(48000, 2, 16);
    encoder.setFragmentedOutput(true);
    QVERIFY(encoder.start(output, size, 24));
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::blue);
    encoder.writeFrame(image);
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    encoder.finish();
    QCOMPARE(finished.size(), 1);
    QVERIFY(!finished.first().first().toBool());
    QVERIFY(!encoder.isRunning());
    QVERIFY(encoder.lastError().contains("device unavailable"));
    QFile args(script.fileName() + ".args");
    QVERIFY(args.open(QIODevice::ReadOnly));
    const auto actual = args.readAll();
    QVERIFY(actual.contains("-i\npipe:0\n"));
    QVERIFY(actual.contains("-g\n48\n"));
    QVERIFY(actual.contains("-c:a\naac\n"));
    QVERIFY(actual.contains("frag_keyframe"));
    QVERIFY(actual.contains("-f\nmp4\n"));

    // No more frames arrive while paused. A crash must still surface.
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\n/bin/sleep 0.1\necho 'unexpected exit' >&2\nexit 2\n");
    script.close();
    QSignalSpy errors(&encoder, &IVideoEncoder::error);
    QVERIFY(encoder.start(output, size, 24));
    QTRY_COMPARE(errors.size(), 1);
    QVERIFY(encoder.lastError().contains("unexpected exit"));
    QVERIFY(!encoder.isRunning());
}

void TestFFmpegEncoder::unresponsiveProcess()
{
    QElapsedTimer elapsed;
    elapsed.start();
    {
        Process process;
        QVERIFY(process.launch({"-c", "trap '' TERM; echo ready; exec /bin/sleep 20"}, "sh"));
        QVERIFY(process.waitForReadyRead(2000));
        QVERIFY(!process.complete(100));
        QVERIFY(process.failure().contains("stopped responding"));
    }
    QVERIFY(elapsed.elapsed() < 5000);
}

void TestFFmpegEncoder::roundTrip_data()
{
    QTest::addColumn<QSize>("size");
    QTest::addColumn<bool>("hd");
    QTest::newRow("sd") << QSize(128, 96) << false;
    QTest::newRow("hd") << QSize(1920, 1080) << true;
}

void TestFFmpegEncoder::roundTrip()
{
    QFETCH(QSize, size);
    QFETCH(bool, hd);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FFmpegEncoder encoder;
    QVERIFY2(encoder.isAvailable(), "Install a system FFmpeg build with libx264 or libopenh264");
    const QString path = dir.filePath(QStringLiteral("錄影.mp4"));
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    QVERIFY2(encoder.start(path, size, 30), qPrintable(encoder.lastError()));
    QImage image(size, QImage::Format_ARGB32);
    image.fill(QColor(0, 200, 0));
    // Include a gap (dropped frames), then a duplicate and regressing timestamp.
    const QList<qint64> timestamps{1000, 1033, 1067, 1200, 1200, 1190, 1300};
    for (qint64 timestamp : timestamps) {
        encoder.writeFrame(image, timestamp);
        QVERIFY2(encoder.isRunning(), qPrintable(encoder.lastError()));
    }
    QCOMPARE(encoder.framesWritten(), timestamps.size());
    encoder.finish();
    QCOMPARE(finished.count(), 1);
    QVERIFY2(finished.at(0).at(0).toBool(), qPrintable(encoder.lastError()));
    QVERIFY(!encoder.isRunning());

    const auto info = probe(path);
    const auto streams = info["streams"].toArray();
    QCOMPARE(streams.size(), 1);
    const auto stream = streams.first().toObject();
    QCOMPARE(stream["codec_name"].toString(), "h264");
    QCOMPARE(QSize(stream["width"].toInt(), stream["height"].toInt()), size);
    QCOMPARE(stream["color_space"].toString(), hd ? "bt709" : "smpte170m");
    QCOMPARE(stream["color_range"].toString(), "tv");
    const double duration = info["format"].toObject()["duration"].toString().toDouble();
    QVERIFY(duration >= 0.3 && duration <= 0.4);
    const auto frames = query("ffmpeg", QStringList{"-v", "error", "-i", path}
        + passthroughTiming() + QStringList{"-f", "rawvideo", "-pix_fmt", "yuv420p", "pipe:1"});
    const int plane = size.width() * size.height();
    QCOMPARE(frames.size(), timestamps.size() * plane * 3 / 2);
    const auto pts = query("ffprobe", {"-v", "error", "-show_entries", "packet=pts", "-of", "csv=p=0", path}).trimmed().split('\n');
    QCOMPARE(pts.size(), timestamps.size());
    for (int i = 0; i < timestamps.size(); ++i) {
        if (i) QVERIFY(pts[i].toLongLong() > pts[i-1].toLongLong());
        const auto* data = reinterpret_cast<const uchar*>(frames.constData() + i * plane * 3 / 2);
        QVERIFY(qAbs(data[0] - (hd ? 139 : 117)) < 6);
        QVERIFY(qAbs(data[plane] - (hd ? 60 : 70)) < 6);
        QVERIFY(qAbs(data[plane + plane / 4] - (hd ? 48 : 54)) < 6);
    }
    auto reader = IVideoFrameReader::create();
    QVERIFY(reader && reader->load(path));
    const auto preview = reader->frameAt(0);
    QVERIFY(!preview.isNull());
    QVERIFY(qAbs(preview.pixelColor(0, 0).green() - 200) < 6);
}

void TestFFmpegEncoder::invalidConfiguration()
{
    QTemporaryDir dir;
    FFmpegEncoder encoder;
    const QString path = dir.filePath("invalid.mp4");
    QVERIFY(!encoder.start(path, QSize(127, 96), 30));
    QVERIFY(!encoder.start(path, QSize(128, 95), 30));
    QVERIFY(!encoder.start(path, QSize(128, 96), 0));
    QVERIFY(!encoder.start(path, QSize(128, 96), 241));
    QVERIFY(!encoder.start(dir.path(), QSize(128, 96), 30));
    QVERIFY(!encoder.lastError().isEmpty());
    QVERIFY(!QFile::exists(path));
}

void TestFFmpegEncoder::abortAndFailurePreserveDestination()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("existing.mp4");
    QFile existing(path);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("original"), 8);
    existing.close();
    QImage image(128, 96, QImage::Format_RGB32);
    image.fill(Qt::red);
    FFmpegEncoder encoder;
    QVERIFY(encoder.start(path, image.size(), 30));
    encoder.writeFrame(image);
    encoder.abort();
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("original"));
    existing.close();
    QVERIFY(encoder.start(path, image.size(), 30));
    encoder.writeFrame(QImage(64, 64, QImage::Format_RGB32));
    QVERIFY(!encoder.isRunning());
    QVERIFY(!encoder.lastError().isEmpty());
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("original"));
}

void TestFFmpegEncoder::emptyRecordingAndReuse()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("out.mp4");
    FFmpegEncoder encoder;
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    QVERIFY(encoder.start(path, QSize(128, 96), 30));
    encoder.finish();
    QVERIFY(!finished.takeFirst().at(0).toBool());
    QVERIFY(!QFile::exists(path));
    QVERIFY(encoder.start(path, QSize(128, 96), 30));
    QVERIFY(encoder.lastError().isEmpty());
    QImage frame(128, 96, QImage::Format_RGBA8888);
    frame.fill(Qt::blue);
    for (int i = 0; i < 300; ++i) {
        encoder.writeFrame(frame);
    }
    encoder.finish();
    QVERIFY(finished.takeFirst().at(0).toBool());
    QVERIFY(QFileInfo(path).size() > 0);
    const auto duration = probe(path)["format"].toObject()["duration"].toString().toDouble();
    QVERIFY(qAbs(duration - 10.0) <= 0.001);
}

namespace {
void writeSeconds(FFmpegEncoder& encoder, int fromMs, int toMs, const QSize& size = QSize(128, 96))
{
    QImage image(size, QImage::Format_ARGB32);
    for (int t = fromMs; t < toMs; t += 33) {
        image.fill(QColor::fromHsv((t / 10) % 360, 200, 200));
        encoder.writeFrame(image, t);
    }
}

// The strict check players and the save flow rely on: stream parameters
// (including the decoder configuration) can be read from the file.
bool hasStreamInfo(const QString& path)
{
    const auto streams = probe(path)["streams"].toArray();
    return !streams.isEmpty() && streams.first().toObject()["width"].toInt() > 0;
}
}

void TestFFmpegEncoder::fragmentedCrashLeavesPlayablePrefix_data()
{
    QTest::addColumn<QSize>("size");
    QTest::addColumn<bool>("missingPcm");
    QTest::newRow("small (software)") << QSize(128, 96) << false;
    QTest::newRow("audio startup failed") << QSize(128, 96) << true;
    // Large enough for the hardware (VAAPI) path where available: its SPS/PPS
    // arrive with the first packet, after an empty moov would be written.
    QTest::newRow("1080p") << QSize(1920, 1080) << false;
}

void TestFFmpegEncoder::fragmentedCrashLeavesPlayablePrefix()
{
    QFETCH(QSize, size);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FFmpegEncoder encoder;
    QVERIFY(encoder.isAvailable());
    QVERIFY(encoder.setFragmentedOutput(true));
    QVERIFY(encoder.isFragmentedOutput());
    QFETCH(bool, missingPcm);
    if (missingPcm) encoder.setAudioFormat(48000, 2, 16);
    const QString path = dir.filePath(QStringLiteral("SnapTray_Recording_crash.mp4"));
    QVERIFY2(encoder.start(path, size, 30), qPrintable(encoder.lastError()));
    // The file is written where it belongs from the start.
    QVERIFY(QFileInfo::exists(path));
    writeSeconds(encoder, 0, 4500, size);  // keyframes (fragments) at 0, 2 and 4 s

    // A crash: the process is gone, the file stays exactly as it is now.
    const QString crashed = dir.filePath(QStringLiteral("crashed.mp4"));
    QVERIFY(QFile::copy(path, crashed));
    std::unique_ptr<IVideoTranscoder> transcoder = IVideoTranscoder::create();
    QVERIFY(transcoder);
    const VideoFileProbe probe = transcoder->probe(crashed);
    QVERIFY2(probe.valid, "an interrupted fragmented recording must still open");
    QVERIFY2(probe.durationMs >= 1900, qPrintable(QString::number(probe.durationMs)));
    QCOMPARE(probe.videoSize, size);
    QVERIFY(hasStreamInfo(crashed));

    // Aborting (the user cancelled) removes it; finishing would have kept it.
    encoder.abort();
    QVERIFY(!QFileInfo::exists(path));
}

void TestFFmpegEncoder::unfragmentedCrashLeavesNothingAtThePath()
{
    QTemporaryDir dir;
    FFmpegEncoder encoder;
    const QString path = dir.filePath(QStringLiteral("SnapTray_Recording_plain.mp4"));
    QVERIFY(encoder.start(path, QSize(128, 96), 30));
    writeSeconds(encoder, 0, 1000);
    // Normal mode writes to a hidden temporary file until finish(): this is
    // why recordings use fragmented output.
    QVERIFY(!QFileInfo::exists(path));
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    encoder.finish();
    QCOMPARE(finished.count(), 1);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(QFileInfo::exists(path));
}

void TestFFmpegEncoder::fragmentedNeverOverwritesExistingFile()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("existing.mp4"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep me");
    }
    FFmpegEncoder encoder;
    QVERIFY(encoder.setFragmentedOutput(true));
    QVERIFY(encoder.start(path, QSize(128, 96), 30));
    writeSeconds(encoder, 0, 500);
    encoder.abort();
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("keep me"));

    // A finished fragmented recording is a normal, complete file.
    FFmpegEncoder second;
    QVERIFY(second.setFragmentedOutput(true));
    const QString fresh = dir.filePath(QStringLiteral("fresh.mp4"));
    QVERIFY(second.start(fresh, QSize(128, 96), 30));
    writeSeconds(second, 0, 3000);
    QSignalSpy finished(&second, &IVideoEncoder::finished);
    second.finish();
    QVERIFY(finished.first().first().toBool());
    const VideoFileProbe probe = IVideoTranscoder::create()->probe(fresh);
    QVERIFY(probe.valid);
    QVERIFY(hasStreamInfo(fresh));
    QVERIFY2(qAbs(probe.durationMs - 3000) <= 100, qPrintable(QString::number(probe.durationMs)));
}

void TestFFmpegEncoder::writtenBytesAreReportedBeforeCommit()
{
    // PR #171 review: output goes to a temporary file until finish() commits
    // it, so the destination has no size while recording; the encoder
    // reports what it has written for the disk guard.
    QTemporaryDir dir;
    FFmpegEncoder encoder;
    QVERIFY2(encoder.isAvailable(), "Install a system FFmpeg build with libx264 or libopenh264");
    const QString path = dir.filePath(QStringLiteral("growing.mp4"));
    QVERIFY2(encoder.start(path, QSize(320, 240), 30), qPrintable(encoder.lastError()));
    const auto written = encoder.writtenBytesCounter();
    QVERIFY(written);
    QImage image(320, 240, QImage::Format_ARGB32);
    quint32 seed = 1;
    for (int i = 0; i < 90; ++i) {
        // Noise does not compress: the muxer flushes to disk during recording.
        for (int y = 0; y < image.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                seed = seed * 1664525u + 1013904223u;
                line[x] = 0xff000000u | (seed >> 8);
            }
        }
        encoder.writeFrame(image, i * 33);
    }
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY2(written->load() > 0, "nothing reported while recording");
    encoder.finish();
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(written->load(), QFileInfo(path).size());
}

void TestFFmpegEncoder::audioPacketsMatchAcrossChunkSizes()
{
    QTemporaryDir dir;
    QList<QByteArray> reference;
    for (bool splitChunks : {false, true}) {
        FFmpegEncoder encoder;
        encoder.setAudioFormat(48000, 2, 16);
        const QString path = dir.filePath(splitChunks ? "split.mp4" : "whole.mp4");
        QSignalSpy finished(&encoder, &IVideoEncoder::finished);
        QVERIFY(encoder.start(path, QSize(128, 96), 20));
        QImage frame(128, 96, QImage::Format_RGB32);
        frame.fill(Qt::blue);
        // Includes a gap, overlap, a large input chunk and a
        // partial final AAC frame. Chunk boundaries must not alter the stream.
        const QList<QPair<qint64, int>> chunks{{0, 6000}, {6500, 12345}, {18500, 2000}, {20500, 27507}};
        for (int i = 0; i < 20; ++i) {
            encoder.writeFrame(frame, i * 50);
            if (i % 4 == 0 && i / 4 < chunks.size()) {
                const auto chunk = chunks[i / 4];
                QByteArray pcm(chunk.second * 4, Qt::Uninitialized);
                for (int f = 0; f < chunk.second; ++f) {
                    const qint16 value = qint16(12000 * std::sin(2 * 3.141592653589793 * 440 * (chunk.first + f) / 48000));
                    qToLittleEndian(value, pcm.data() + f * 4);
                    qToLittleEndian(qint16(-value), pcm.data() + f * 4 + 2);
                }
                if (splitChunks) {
                    encoder.writeAudioSamples(pcm.left(4000), chunk.first);
                    encoder.writeAudioSamples(pcm.mid(4000), chunk.first + 1000);
                } else encoder.writeAudioSamples(pcm, chunk.first);
            }
            QVERIFY2(encoder.isRunning(), qPrintable(encoder.lastError()));
        }
        encoder.finish();
        QCOMPARE(finished.count(), 1);
        QVERIFY2(finished.first().first().toBool(), qPrintable(encoder.lastError()));
        const auto packets = query("ffprobe", {"-v", "error", "-select_streams", "a",
            "-show_packets", "-show_data_hash", "sha256", "-of", "compact", path}).trimmed().split('\n');
        QVERIFY(packets.size() > 40);
        if (splitChunks) QCOMPARE(packets, reference);
        else reference = packets;
    }
}

void TestFFmpegEncoder::audioAbortFailureAndReuse()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("audio.mp4");
    FFmpegEncoder encoder;
    encoder.setAudioFormat(48000, 2, 16);
    QImage frame(128, 96, QImage::Format_RGB32);
    frame.fill(Qt::black);
    const QByteArray pcm(4800 * 4, '\0');
    for (bool invalid : {false, true}) {
        QVERIFY(encoder.start(path, frame.size(), 30));
        encoder.writeFrame(frame, 0);
        encoder.writeAudioSamples(pcm, 0);
        if (invalid) encoder.writeAudioSamples(pcm, -1);
        else encoder.abort();
        QVERIFY(!encoder.isRunning());
        QVERIFY(!QFile::exists(path));
        QCOMPARE(encoder.lastError().isEmpty(), !invalid);
    }
    QVERIFY(encoder.start(path, frame.size(), 30));
    encoder.writeFrame(frame, 0);
    encoder.writeAudioSamples(pcm, 0);
    QSignalSpy finished(&encoder, &IVideoEncoder::finished);
    encoder.finish();
    QCOMPARE(finished.count(), 1);
    QVERIFY2(finished.first().first().toBool(), qPrintable(encoder.lastError()));
    QVERIFY(QFileInfo::exists(path));
}

QTEST_GUILESS_MAIN(TestFFmpegEncoder)
#include "tst_FFmpegEncoder.moc"
