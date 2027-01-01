#include <QtTest>

#include "encoding/VideoBitrate.h"
#include "recording/Mp4ExportOptions.h"
#include "recording/AnimatedExportOptions.h"
#include "video/Mp4VideoSamples.h"
#include "video/IVideoTranscoder.h"

using namespace SnapTray;

class TestMp4ExportOptions : public QObject
{
    Q_OBJECT

private slots:
    void animatedOptions();
    void defaultsKeepTheExportAsBefore();
    void outputSizeKeepsAspectAndNeverUpscales_data();
    void outputSizeKeepsAspectAndNeverUpscales();
    void frameRateNeverAboveTheSource();
    void qualityAndCodecSetTheBitrate();
    void changesStream();
    void jsonRoundTrip();
    void estimate();
    void estimateFollowsTheRecording();
    void samplesCountWhatARangeHolds();
    void samplesCountTheKeyframeAPartNeeds();
    void samplesReadFromFragments();
    void samplesFollowTheEditList();
};

void TestMp4ExportOptions::animatedOptions()
{
    AnimatedExportOptions options;
    QCOMPARE(options.outputSize({1920, 1080}), QSize(1920, 1080));
    QCOMPARE(options.outputFrameRate(30), 30);
    QCOMPARE(options.gifDepth(), 16);
    QCOMPARE(options.webpQuality(), 80);
    QVERIFY(options.looping);
    options.resolution = AnimatedExportOptions::Resolution::Edge640;
    QCOMPARE(options.outputSize({1920, 1080}), QSize(640, 360));
    QCOMPARE(options.outputSize({1080, 1920}), QSize(360, 640));
    QCOMPARE(options.outputSize({320, 200}), QSize(320, 200));
    options.frameRate = 15;
    QCOMPARE(options.outputFrameRate(60), 15);
    QCOMPARE(options.outputFrameRate(10), 10);
    options.quality = AnimatedExportOptions::Quality::Medium;
    QCOMPARE(options.gifDepth(), 12);
    QCOMPARE(options.webpQuality(), 60);
    options.looping = false;
    options.minimizeSize = true;
    QCOMPARE(AnimatedExportOptions::fromJson(options.toJson()), options);
    QCOMPARE(AnimatedExportOptions::fromJson({}), AnimatedExportOptions());
    QCOMPARE(AnimatedExportOptions::fromJson({{"fps", 17}}).frameRate, 0);
}

void TestMp4ExportOptions::defaultsKeepTheExportAsBefore()
{
    const Mp4ExportOptions options;
    QCOMPARE(options.outputSize(QSize(1920, 1080)), QSize(1920, 1080));
    QCOMPARE(options.outputFrameRate(59.94), 60);
    QCOMPARE(options.outputQuality(72), 72);
    QCOMPARE(options.codecId(), QString::fromLatin1(kVideoCodecH264));
    // The same bitrate the export used before #190.
    QCOMPARE(options.videoBitrate(QSize(1920, 1080), 30, 72), VideoBitrate::forQuality(QSize(1920, 1080), 30, 72));
    QVERIFY(!options.changesStream(QSize(1920, 1080), 30.0, QStringLiteral("h264")));
}

void TestMp4ExportOptions::outputSizeKeepsAspectAndNeverUpscales_data()
{
    QTest::addColumn<int>("resolution");
    QTest::addColumn<int>("customWidth");
    QTest::addColumn<QSize>("source");
    QTest::addColumn<QSize>("expected");
    const int p1080 = int(Mp4ExportOptions::Resolution::P1080);
    const int p720 = int(Mp4ExportOptions::Resolution::P720);
    const int custom = int(Mp4ExportOptions::Resolution::CustomWidth);
    QTest::newRow("4K to 1080p") << p1080 << 0 << QSize(3840, 2160) << QSize(1920, 1080);
    QTest::newRow("1440p to 720p") << p720 << 0 << QSize(2560, 1440) << QSize(1280, 720);
    QTest::newRow("portrait crop to 720p") << p720 << 0 << QSize(1080, 1920) << QSize(720, 1280);
    QTest::newRow("720p source stays at 1080p") << p1080 << 0 << QSize(1280, 720) << QSize(1280, 720);
    QTest::newRow("odd result made even") << p720 << 0 << QSize(1366, 768) << QSize(1280, 720);
    QTest::newRow("odd crop") << p720 << 0 << QSize(1002, 1000) << QSize(720, 720);
    QTest::newRow("custom width") << custom << 1000 << QSize(1920, 1080) << QSize(1000, 562);
    QTest::newRow("custom wider than source") << custom << 4000 << QSize(1920, 1080) << QSize(1920, 1080);
    QTest::newRow("custom below minimum") << custom << 10 << QSize(1920, 1080)
                                          << QSize(Mp4ExportOptions::kMinCustomWidth, 36);
}

void TestMp4ExportOptions::outputSizeKeepsAspectAndNeverUpscales()
{
    QFETCH(int, resolution);
    QFETCH(int, customWidth);
    QFETCH(QSize, source);
    QFETCH(QSize, expected);
    Mp4ExportOptions options;
    options.resolution = Mp4ExportOptions::Resolution(resolution);
    if (customWidth > 0) options.customWidth = customWidth;
    const QSize out = options.outputSize(source);
    QCOMPARE(out, expected);
    QCOMPARE(out.width() % 2, 0);
    QCOMPARE(out.height() % 2, 0);
    QVERIFY(out.width() <= source.width() && out.height() <= source.height());
}

void TestMp4ExportOptions::frameRateNeverAboveTheSource()
{
    Mp4ExportOptions options;
    options.frameRate = 30;
    QCOMPARE(options.outputFrameRate(60.0), 30);
    QCOMPARE(options.outputFrameRate(24.0), 24);
    options.frameRate = 15;
    QCOMPARE(options.outputFrameRate(29.97), 15);
    options.frameRate = 0;
    QCOMPARE(options.outputFrameRate(0.0), 30); // unknown source: the fallback rate
}

void TestMp4ExportOptions::qualityAndCodecSetTheBitrate()
{
    Mp4ExportOptions options;
    const QSize size(1920, 1080);
    options.quality = Mp4ExportOptions::Quality::Low;
    const int low = options.videoBitrate(size, 30, 80);
    options.quality = Mp4ExportOptions::Quality::High;
    const int high = options.videoBitrate(size, 30, 80);
    QVERIFY(low < high);
    QCOMPARE(options.outputQuality(80), Mp4ExportOptions::kQualityHigh);
    options.codec = Mp4ExportOptions::Codec::Hevc;
    QCOMPARE(options.codecId(), QString::fromLatin1(kVideoCodecHevc));
    const int hevc = options.videoBitrate(size, 30, 80);
    QVERIFY(hevc < high);
    QVERIFY(hevc >= VideoBitrate::kMinBitrate);
}

void TestMp4ExportOptions::changesStream()
{
    const QSize source(1920, 1080);
    Mp4ExportOptions options;
    options.quality = Mp4ExportOptions::Quality::High; // quality alone is the smart-save rule's business
    QVERIFY(!options.changesStream(source, 30.0, QStringLiteral("h264")));
    options.resolution = Mp4ExportOptions::Resolution::P1080; // already 1080p: nothing changes
    QVERIFY(!options.changesStream(source, 30.0, QStringLiteral("h264")));
    options.resolution = Mp4ExportOptions::Resolution::P720;
    QVERIFY(options.changesStream(source, 30.0, QStringLiteral("h264")));
    options.resolution = Mp4ExportOptions::Resolution::Original;
    options.frameRate = 60; // not above the source's 30
    QVERIFY(!options.changesStream(source, 30.0, QStringLiteral("h264")));
    options.frameRate = 15;
    QVERIFY(options.changesStream(source, 30.0, QStringLiteral("h264")));
    options.frameRate = 0;
    options.codec = Mp4ExportOptions::Codec::Hevc;
    QVERIFY(options.changesStream(source, 30.0, QStringLiteral("h264")));
    QVERIFY(!options.changesStream(source, 30.0, QStringLiteral("hevc")));
}

void TestMp4ExportOptions::jsonRoundTrip()
{
    Mp4ExportOptions options;
    options.resolution = Mp4ExportOptions::Resolution::CustomWidth;
    options.customWidth = 1000;
    options.frameRate = 15;
    options.quality = Mp4ExportOptions::Quality::Medium;
    options.codec = Mp4ExportOptions::Codec::Hevc;
    QCOMPARE(Mp4ExportOptions::fromJson(options.toJson()), options);
    // Unknown or missing values keep the defaults.
    const auto odd = Mp4ExportOptions::fromJson({{QStringLiteral("resolution"), QStringLiteral("8k")},
                                                 {QStringLiteral("frameRate"), 47},
                                                 {QStringLiteral("codec"), QStringLiteral("av1")},
                                                 {QStringLiteral("customWidth"), 1}});
    QCOMPARE(odd.resolution, Mp4ExportOptions::Resolution::Original);
    QCOMPARE(odd.frameRate, 0);
    QCOMPARE(odd.codec, Mp4ExportOptions::Codec::H264);
    QCOMPARE(odd.customWidth, Mp4ExportOptions::kMinCustomWidth);
    QCOMPARE(Mp4ExportOptions::fromJson({}), Mp4ExportOptions());
}

void TestMp4ExportOptions::estimate()
{
    // 4 Mbit/s for 10 s is 5 MB, plus audio and container overhead.
    const qint64 videoOnly = Mp4SizeEstimate::bytes(4000000, false, 10000);
    QCOMPARE(videoOnly, qint64(5000000 * Mp4SizeEstimate::kContainerOverhead));
    const qint64 withAudio = Mp4SizeEstimate::bytes(4000000, true, 10000);
    QCOMPARE(withAudio - videoOnly,
             qint64(Mp4SizeEstimate::kAudioBitrate / 8 * 10 * Mp4SizeEstimate::kContainerOverhead));
    QCOMPARE(Mp4SizeEstimate::bytes(4000000, true, 0), 0);
}

// The estimate follows what the recording spent on the kept video, never
// above the target.
void TestMp4ExportOptions::estimateFollowsTheRecording()
{
    using namespace Mp4SizeEstimate;
    const QSize size(1920, 1080);
    constexpr int kTarget = 8000000;
    constexpr qint64 kTenSeconds = 10000;
    // What bytes() gives for so many video bits per second, with audio.
    const auto atBitrate = [](int videoBitsPerSecond) { return bytes(videoBitsPerSecond, true, kTenSeconds); };
    // The same for a bitrate that is not a whole number of bits.
    const auto atExactBitrate = [](double videoBitsPerSecond) {
        return qint64((videoBitsPerSecond + kAudioBitrate) * 10 / 8 * kContainerOverhead);
    };
    // A still part kept for 10 s: 1 Mbit/s of video in the recording.
    Source still;
    still.videoSize = size;
    still.keptVideoBytes = 1000000 / 8 * 10;
    QCOMPARE(expectedBytes(kTarget, false, still, size, true, kTenSeconds), atBitrate(1000000));
    // Half the area (a crop or 0.707x scale) needs about half.
    QCOMPARE(expectedBytes(kTarget, false, still, QSize(960, 1080), true, kTenSeconds), atBitrate(500000));
    // HEVC needs less for the same look, H.264 from an HEVC recording more.
    QCOMPARE(expectedBytes(kTarget, true, still, size, true, kTenSeconds),
             atExactBitrate(1000000 * Mp4ExportOptions::kHevcBitrateFactor));
    Source hevc = still;
    hevc.hevc = true;
    QCOMPARE(expectedBytes(kTarget, false, hevc, size, true, kTenSeconds),
             atExactBitrate(1000000 / Mp4ExportOptions::kHevcBitrateFactor));

    // Never above the target: the encoder will not write more.
    Source noise = still;
    noise.keptVideoBytes *= 40;
    QCOMPARE(expectedBytes(kTarget, false, noise, size, true, kTenSeconds), bytes(kTarget, true, kTenSeconds));

    // Nothing to go on: the target alone.
    QCOMPARE(expectedBytes(kTarget, false, Source(), size, true, kTenSeconds), bytes(kTarget, true, kTenSeconds));
    QCOMPARE(expectedBytes(kTarget, false, still, size, true, 0), 0);
}

// PR #213 review: what a time range holds is counted, not averaged. 590 still
// seconds then 10 busy ones: the busy part holds 60 Mbit, about 40x its share
// of the average, and the still part holds almost nothing.
void TestMp4ExportOptions::samplesCountWhatARangeHolds()
{
    Mp4VideoSamples samples;
    QVERIFY(!samples.isValid());
    QCOMPARE(samples.bytesBetween(0, 1000), 0);
    constexpr int kFps = 30;
    constexpr qint64 kStillFrame = 200;
    constexpr qint64 kBusyFrame = 6000000 / 8 / kFps;
    for (int i = 0; i < 600 * kFps; ++i) {
        samples.append(qint64(i) * 1000000 / kFps, i < 590 * kFps ? kStillFrame : kBusyFrame);
    }
    QVERIFY(samples.isValid());
    QCOMPARE(samples.sampleCount(), 600 * kFps);
    QCOMPARE(samples.bytesBetween(590000, 600000), 10 * kFps * kBusyFrame);
    QCOMPARE(samples.bytesBetween(0, 10000), 10 * kFps * kStillFrame);
    QCOMPARE(samples.bytesBetween(0, 600000), samples.totalBytes());
    // Half-open: a sample starting at the end is not counted.
    QCOMPARE(samples.bytesBetween(0, 1000), kFps * kStillFrame);
    QCOMPARE(samples.bytesBetween(5000, 5000), 0);
    QCOMPARE(samples.bytesBetween(700000, 800000), 0);
}

// PR #213 review: a kept part that starts between keyframes is re-encoded
// from a whole first frame, which costs about the keyframe it was predicted
// from, not the small predicted frames alone.
void TestMp4ExportOptions::samplesCountTheKeyframeAPartNeeds()
{
    Mp4VideoSamples samples;
    constexpr int kFps = 30;
    constexpr qint64 kKey = 50000;
    constexpr qint64 kPredicted = 100;
    for (int i = 0; i < 3 * kFps; ++i) {
        const bool key = i % kFps == 0; // one per second
        samples.append(qint64(i) * 1000000 / kFps, key ? kKey : kPredicted, key);
    }
    // 300 ms from 1.5 s: nine predicted frames and the keyframe at 1 s.
    QCOMPARE(samples.bytesBetween(1500, 1800), 9 * kPredicted);
    QCOMPARE(samples.bytesToEncode(1500, 1800), 9 * kPredicted + kKey);
    QCOMPARE(samples.leadingKeyframeBytes(1500, 1800), kKey);
    QCOMPARE(samples.leadingKeyframeBytes(1000, 1300), 0);
    // Which frame is the whole one: the first itself when it is a keyframe.
    QCOMPARE(samples.rangeBytes(1000, 1300).firstKeyframe, kKey);
    QCOMPARE(samples.rangeBytes(1500, 1800).firstKeyframe, 0);
    QCOMPARE(samples.leadingKeyframeBytes(4000, 5000), 0);
    // Starting on a keyframe needs nothing more.
    QCOMPARE(samples.bytesToEncode(1000, 1300), kKey + 8 * kPredicted);
    // Across a keyframe: the leading one, and the one inside, once each.
    QCOMPARE(samples.bytesToEncode(1500, 2100), kKey + 15 * kPredicted + kKey + 2 * kPredicted);
    QCOMPARE(samples.bytesToEncode(0, 3000), samples.totalBytes());
    QCOMPARE(samples.bytesToEncode(4000, 5000), 0);
}

namespace {
QByteArray be32(quint32 v)
{
    QByteArray out(4, '\0');
    qToBigEndian(v, out.data());
    return out;
}
QByteArray be64(quint64 v)
{
    QByteArray out(8, '\0');
    qToBigEndian(v, out.data());
    return out;
}
QByteArray box(const char* type, const QByteArray& payload)
{
    return be32(quint32(8 + payload.size())) + QByteArray(type, 4) + payload;
}
QByteArray fullBox(const char* type, quint8 version, quint32 flags, const QByteArray& payload)
{
    return box(type, be32((quint32(version) << 24) | flags) + payload);
}
} // namespace

// A crash-safe recording as Media Foundation and FFmpeg write it: an empty
// sample table in moov, then fragments. The decode clock starts far from 0
// (tfdt), which must neither shift the times nor overflow them.
void TestMp4ExportOptions::samplesReadFromFragments()
{
    constexpr quint32 kTrack = 1;
    constexpr quint32 kTimescale = 90000;
    constexpr quint32 kFrame = kTimescale / 30;
    constexpr quint64 kClockStart = 1ull << 40; // about 140 days at 90 kHz
    const QByteArray tkhd = fullBox("tkhd", 0, 3, be32(0) + be32(0) + be32(kTrack) + QByteArray(68, '\0'));
    const QByteArray mdhd = fullBox("mdhd", 0, 0, be32(0) + be32(0) + be32(kTimescale) + be32(0) + be32(0));
    const QByteArray hdlr = fullBox("hdlr", 0, 0, be32(0) + QByteArray("vide") + QByteArray(13, '\0'));
    const QByteArray stbl = box("stbl", fullBox("stts", 0, 0, be32(0)) + fullBox("stsz", 0, 0, be32(0) + be32(0)));
    const QByteArray trak = box("trak", tkhd + box("mdia", mdhd + hdlr + box("minf", stbl)));
    // An audio track first: the video track must be found by its handler.
    const QByteArray audioTrak = box("trak", fullBox("tkhd", 0, 3, be32(0) + be32(0) + be32(2) + QByteArray(68, '\0'))
                                                 + box("mdia", mdhd + fullBox("hdlr", 0, 0, be32(0) + QByteArray("soun") + QByteArray(13, '\0'))));
    // Samples are predicted frames unless a fragment says otherwise.
    constexpr quint32 kNonSync = 0x00010000;
    const QByteArray trex = fullBox("trex", 0, 0, be32(kTrack) + be32(1) + be32(kFrame) + be32(0) + be32(kNonSync));
    const QByteArray moov = box("moov", audioTrak + trak + box("mvex", trex));
    // Fragment 1: a 64-bit tfdt, sizes per sample, durations from trex, the
    // first sample a keyframe (first_sample_flags).
    // Fragment 2: no tfdt (continues), version-0 header, a default size, all
    // predicted frames (the trex default).
    QByteArray trun1 = be32(3) + be32(0); // count, first_sample_flags: sync
    for (quint32 size : {5000u, 100u, 100u}) trun1 += be32(size);
    const QByteArray moof1 = box("moof", box("traf", fullBox("tfhd", 0, 0, be32(kTrack))
                                                      + fullBox("tfdt", 1, 0, be64(kClockStart))
                                                      + fullBox("trun", 0, 0x204, trun1)));
    const QByteArray moof2 = box("moof", box("traf", fullBox("tfhd", 0, 0x10, be32(kTrack) + be32(700))
                                                      + fullBox("trun", 0, 0x001, be32(2) + be32(0))));
    // Another track's fragment is skipped.
    const QByteArray otherMoof = box("moof", box("traf", fullBox("tfhd", 0, 0x10, be32(2) + be32(99999))
                                                          + fullBox("trun", 0, 0, be32(4))));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(QStringLiteral("fragmented.mp4")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(box("ftyp", QByteArray("isom") + be32(0)) + moov + moof1 + box("mdat", QByteArray(5200, 'x'))
               + otherMoof + moof2 + box("mdat", QByteArray(1400, 'x')));
    file.close();

    const Mp4VideoSamples samples = Mp4VideoSamples::read(file.fileName());
    QVERIFY(samples.isValid());
    QCOMPARE(samples.sampleCount(), 5);
    QCOMPARE(samples.totalBytes(), qint64(5000 + 100 + 100 + 700 + 700));
    // Frames at 0, 33, 67, 100 and 133 ms, counted from the first.
    QCOMPARE(samples.bytesBetween(0, 1), qint64(5000));
    QCOMPARE(samples.bytesBetween(30, 70), qint64(200));
    QCOMPARE(samples.bytesBetween(90, 200), qint64(1400));
    // Keyframes from the sample flags: only the first. A part from 30 ms
    // needs it; one from 0 ms has it.
    QCOMPARE(samples.bytesToEncode(30, 70), qint64(200 + 5000));
    QCOMPARE(samples.bytesToEncode(90, 200), qint64(1400 + 5000));
    QCOMPARE(samples.bytesToEncode(0, 200), samples.totalBytes());

    // A partial mdat invalidates the preceding fragment headers as well.
    QCOMPARE(Mp4VideoSamples::truncatedFragmentOffset(file.fileName()), -1);
    QVERIFY(file.open(QIODevice::ReadWrite));
    const auto size = file.size();
    const auto prefix = size - (8 + 1400) - moof2.size() - otherMoof.size();
    QVERIFY(file.resize(size - 1));
    file.close();
    QCOMPARE(Mp4VideoSamples::truncatedFragmentOffset(file.fileName()), prefix);
    QVERIFY(file.open(QIODevice::ReadWrite));
    file.resize(size - (8 + 1400) - 10); // into the second fragment
    file.close();
    QCOMPARE(Mp4VideoSamples::truncatedFragmentOffset(file.fileName()), prefix);
    QCOMPARE(Mp4VideoSamples::read(file.fileName()).sampleCount(), 3);
    // Not an MP4.
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("not a video");
    file.close();
    QVERIFY(!Mp4VideoSamples::read(file.fileName()).isValid());
}

// A plain MP4 as AVFoundation or FFmpeg may write it: the video starts after
// the audio (an empty edit), B-frames show after they are decoded (ctts), and
// the edit list says where the shown media starts. Times must come out as the
// preview's source time counts them, in order.
void TestMp4ExportOptions::samplesFollowTheEditList()
{
    constexpr quint32 kMovieScale = 1000;
    constexpr quint32 kScale = 3000; // 100 ticks a frame at 30 fps
    const QByteArray mvhd = fullBox("mvhd", 0, 0, be32(0) + be32(0) + be32(kMovieScale) + QByteArray(88, '\0'));
    const QByteArray tkhd = fullBox("tkhd", 0, 3, be32(0) + be32(0) + be32(1) + QByteArray(68, '\0'));
    // 200 ms empty, then the media from tick 200 (the B-frame delay).
    const QByteArray elst = fullBox("elst", 0, 0, be32(2) + be32(200) + be32(0xFFFFFFFF) + be32(0x00010000)
                                                    + be32(1000) + be32(200) + be32(0x00010000));
    const QByteArray mdhd = fullBox("mdhd", 0, 0, be32(0) + be32(0) + be32(kScale) + be32(0) + be32(0));
    const QByteArray hdlr = fullBox("hdlr", 0, 0, be32(0) + QByteArray("vide") + QByteArray(13, '\0'));
    // Decode order I P B B: shown at frames 0, 3, 1, 2 (after a 2-frame
    // delay the edit list removes).
    const QByteArray stts = fullBox("stts", 0, 0, be32(1) + be32(4) + be32(100));
    const QByteArray stsz = fullBox("stsz", 0, 0, be32(0) + be32(4) + be32(9000) + be32(400) + be32(100) + be32(200));
    const QByteArray ctts = fullBox("ctts", 0, 0, be32(3) + be32(1) + be32(200) + be32(1) + be32(400)
                                                    + be32(2) + be32(100));
    const QByteArray stss = fullBox("stss", 0, 0, be32(1) + be32(1));
    const QByteArray stbl = box("stbl", stts + stsz + ctts + stss);
    const QByteArray moov = box("moov", mvhd + box("trak", tkhd + box("edts", elst)
                                                       + box("mdia", mdhd + hdlr + box("minf", stbl))));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile file(dir.filePath(QStringLiteral("edited.mp4")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(box("ftyp", QByteArray("isom") + be32(0)) + moov + box("mdat", QByteArray(9700, 'x')));
    file.close();

    const Mp4VideoSamples samples = Mp4VideoSamples::read(file.fileName());
    QCOMPARE(samples.sampleCount(), 4);
    // Shown at 200, 233, 267 and 300 ms: I, B (100), B (200), P (400).
    QCOMPARE(samples.bytesBetween(0, 200), qint64(0));
    QCOMPARE(samples.bytesBetween(200, 201), qint64(9000));
    QCOMPARE(samples.bytesBetween(230, 240), qint64(100));
    QCOMPARE(samples.bytesBetween(260, 270), qint64(200));
    QCOMPARE(samples.bytesBetween(300, 301), qint64(400));
    // The last frame ends a frame later.
    QCOMPARE(samples.endMs(), qint64(333));
    // Only the I frame is a keyframe: a part from the first B needs it.
    QCOMPARE(samples.leadingKeyframeBytes(230, 400), qint64(9000));
    // A part in which no frame starts still shows one, encoded whole.
    QCOMPARE(samples.rangeBytes(205, 230).frames, qint64(0));
    QCOMPARE(samples.rangeBytes(205, 230).leadingKeyframe, qint64(9000));
    QCOMPARE(samples.rangeBytes(0, 150).leadingKeyframe, qint64(0)); // nothing shown yet

    // A damaged count is refused, not allocated.
    const QByteArray badStsz = fullBox("stsz", 0, 0, be32(1000) + be32(0xFFFFFFF0));
    const QByteArray badMoov = box("moov", mvhd + box("trak", tkhd + box("mdia", mdhd + hdlr
                                                       + box("minf", box("stbl", stts + badStsz)))));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(box("ftyp", QByteArray("isom") + be32(0)) + badMoov);
    file.close();
    QVERIFY(!Mp4VideoSamples::read(file.fileName()).isValid());
}

QTEST_MAIN(TestMp4ExportOptions)
#include "tst_Mp4ExportOptions.moc"
