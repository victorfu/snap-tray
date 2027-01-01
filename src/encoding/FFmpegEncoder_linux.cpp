#include "encoding/FFmpegEncoder.h"
#include "encoding/FFmpegProcess.h"
#include "encoding/VideoBitrate.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QThread>
#include <QPointer>
#include <QtEndian>

using namespace SnapTray::FFmpeg;
namespace {
constexpr int kMaximumFrameRate = 240;
constexpr int kHdWidth = 1280;
constexpr int kHdHeight = 720;
constexpr int kProbeTimeoutMs = 2000;
constexpr int kWriteTimeoutMs = 5000;
constexpr int kAudioRate = 48000;
constexpr int kAudioGraceMs = 1000;
constexpr int kSilenceFrames = kAudioRate / 10;
constexpr int kMaxPacket = 256 * 1024 * 1024;

// A streaming Matroska input lets a single pipe carry both tracks, including
// variable frame times and pauses. Rawvideo alone would discard capture PTS.
// Each cluster holds one SimpleBlock, at offset zero from its microsecond PTS.
namespace Matroska {
enum ElementId : quint32 {
    TrackEntry = 0xae,
    TrackNumber = 0xd7,
    TrackUid = 0x73c5,
    TrackType = 0x83,
    CodecId = 0x86,
    CodecPrivate = 0x63a2,
    DefaultDuration = 0x23e383,
    Video = 0xe0,
    PixelWidth = 0xb0,
    PixelHeight = 0xba,
    Audio = 0xe1,
    SamplingFrequency = 0xb5,
    Channels = 0x9f,
    BitDepth = 0x6264,
    Ebml = 0x1a45dfa3,
    DocType = 0x4282,
    DocTypeVersion = 0x4287,
    Info = 0x1549a966,
    TimestampScale = 0x2ad7b1,
    MuxingApp = 0x4d80,
    WritingApp = 0x5741,
    Tracks = 0x1654ae6b,
    Timestamp = 0xe7,
    SimpleBlock = 0xa3,
    Cluster = 0x1f43b675,
};

QByteArray number(quint64 value)
{
    const auto be = qToBigEndian(value);
    QByteArray bytes(reinterpret_cast<const char*>(&be), sizeof(be));
    while (bytes.size() > 1 && bytes.front() == 0) bytes.removeFirst();
    return bytes;
}

QByteArray header(ElementId id, quint64 length)
{
    // Eight-byte EBML variable-length size, including its marker bit.
    return number(id) + number(length | (1ULL << 56));
}

QByteArray element(ElementId id, const QByteArray& data)
{
    return header(id, data.size()) + data;
}

QByteArray tracks(QSize size, int fps, int channels)
{
    // BITMAPINFOHEADER: negative height denotes top-down BGRA.
    QByteArray bitmap;
    QDataStream dib(&bitmap, QIODevice::WriteOnly);
    dib.setByteOrder(QDataStream::LittleEndian);
    dib << quint32(40) << size.width() << -size.height() << quint16(1) << quint16(32)
        << quint32(0) << quint32(0) << quint32(0) << quint32(0) << quint32(0) << quint32(0);
    auto track = [](int id, int type, const QByteArray& codec, const QByteArray& settings) {
        return element(TrackEntry, element(TrackNumber, number(id)) + element(TrackUid, number(id))
            + element(TrackType, number(type)) + element(CodecId, codec) + settings);
    };
    auto entries = track(1, 1, "V_MS/VFW/FOURCC", element(CodecPrivate, bitmap)
        + element(DefaultDuration, number(1000000000 / fps))
        + element(Video, element(PixelWidth, number(size.width())) + element(PixelHeight, number(size.height()))));
    if (channels) {
        QByteArray rate;
        QDataStream(&rate, QIODevice::WriteOnly) << double(kAudioRate);
        entries += track(2, 2, "A_PCM/INT/LIT", element(Audio, element(SamplingFrequency, rate)
            + element(Channels, number(channels)) + element(BitDepth, number(16))));
    }
    return element(Ebml, element(DocType, "matroska") + element(DocTypeVersion, number(4)))
        + QByteArray::fromHex("1853806701ffffffffffffff") // unknown segment length
        + element(Info, element(TimestampScale, number(1000))
            + element(MuxingApp, "SnapTray") + element(WritingApp, "SnapTray"))
        + element(Tracks, entries);
}

QByteArray block(bool audio, qint64 pts, int bytes)
{
    const auto prefix = element(Timestamp, number(pts)) + header(SimpleBlock, bytes + 4)
        + QByteArray::fromHex(audio ? "82000080" : "81000080");
    return header(Cluster, prefix.size() + bytes) + prefix;
}
}

// With our fragmented MP4 flags FFmpeg ends the random-access index with
// a fixed-size mfro box. Older builds can silently lose a buffered final
// write, so check the actual reserved inode before publishing the recording.
bool hasTrailer(const QFileDevice& output, bool fragmented)
{
    constexpr int kOffsetBoxBytes = 16;
    QFile file(QStringLiteral("/proc/self/fd/%1").arg(output.handle()));
    if (!file.open(QIODevice::ReadOnly)) return false;
    if (!fragmented) {
        // Regular MP4 ends with moov. Skip mdat by its declared size
        // (possibly 64-bit), without reading the encoded frames.
        constexpr int kHeaderBytes = 8;
        const qint64 end = file.size();
        while (file.pos() < end) {
            const auto offset = file.pos();
            const auto header = file.read(kHeaderBytes);
            if (header.size() != kHeaderBytes) return false;
            quint64 size = qFromBigEndian<quint32>(header.constData());
            if (size == 1) {
                const auto extended = file.read(sizeof(quint64));
                if (extended.size() != sizeof(quint64)) return false;
                size = qFromBigEndian<quint64>(extended.constData());
            }
            if (size < quint64(file.pos() - offset) || size > quint64(end - offset)) return false;
            if (header.endsWith("moov")) return size == quint64(end - offset);
            if (!file.seek(offset + qint64(size))) return false;
        }
        return false;
    }
    if (file.size() < kOffsetBoxBytes || !file.seek(file.size() - kOffsetBoxBytes)) return false;
    const auto box = file.read(kOffsetBoxBytes);
    return box.size() == kOffsetBoxBytes && box.startsWith(QByteArray::fromHex("000000106d66726f"));
}

QStringList codecOptions(QSize size, bool hevc, const QString& codec)
{
    const bool hd = size.width() >= kHdWidth || size.height() >= kHdHeight;
    const bool vaapi = codec.endsWith("_vaapi");
    QString filter = hd ? "scale=out_color_matrix=bt709" : "scale=out_color_matrix=bt601";
    filter += vaapi ? ",format=nv12,hwupload" : ",format=yuv420p";
    QStringList args{"-vf", filter, "-colorspace", hd ? "bt709" : "smpte170m",
        "-color_range", "tv", "-color_primaries", "bt709", "-color_trc", "bt709",
        "-c:v", codec, "-bf", "0", "-threads", QString::number(qBound(1, QThread::idealThreadCount(), 8))};
    args << passthroughTiming() << "-enc_time_base:v" << "1:1000";
    if (codec == "libx264" || codec == "libx265") args << "-preset" << "ultrafast" << "-tune" << "zerolatency";
    if (codec == "libx265") args << "-x265-params" << "log-level=error:pools=4";
    if (hevc) args << "-tag:v" << "hvc1";
    return args;
}

QStringList encoderArgs()
{
    return {"-hide_banner", "-loglevel", "error", "-xerror", "-nostdin", "-y", "-filter_threads", "4"};
}

struct HardwareEncoder {
    QString codec;
    QStringList options;
    bool unknown = false;
};

HardwareEncoder probeHardware(QSize size, bool hevc)
{
    const auto preference = qEnvironmentVariable("SNAPTRAY_FFMPEG_ENCODER");
    const QString family = hevc ? "hevc" : "h264";
    // Only select a hardware encoder after opening it on a real frame.
    QStringList candidates;
    if (preference.isEmpty() || preference.endsWith("_vaapi")) {
        for (const auto& node : QDir("/dev/dri").entryList({"renderD*"}, QDir::System | QDir::Readable))
            candidates << "/dev/dri/" + node;
    }
    if (preference.endsWith("_nvenc") || (preference.isEmpty() && QFile::exists("/dev/nvidiactl")))
        candidates << "nvenc";
    bool unknown = false;
    for (const auto& device : candidates) {
        const bool vaapi = device != "nvenc";
        const QString candidate = family + (vaapi ? "_vaapi" : "_nvenc");
        QStringList options;
        if (vaapi) options << "-vaapi_device" << device;
        auto check = encoderArgs() + options;
        check << "-f" << "lavfi" << "-i" << QString("color=s=%1x%2").arg(size.width()).arg(size.height())
              << codecOptions(size, hevc, candidate) << "-frames:v" << "1" << "-f" << "null" << "-";
        Process probe;
        if (!probe.launch(check)) unknown = true;
        else if (probe.complete(kProbeTimeoutMs)) return {candidate, options};
        else if (probe.error() == QProcess::Timedout) unknown = true;
    }
    return {{}, {}, unknown};
}
}

struct FFmpegEncoder::State
{
    explicit State(QObject* parent) : process(parent) {}
    std::unique_ptr<QFileDevice> output;
    Process process;
    QSize size;
    int fps = 0;
    bool direct = false;
    qint64 origin = -1;
    qint64 last = -1;
    qint64 audioEnd = -1;
    SnapTray::VideoRateControl mode = SnapTray::VideoRateControl::Bitrate;

    bool send(const QByteArray& prefix, QByteArrayView bytes)
    {
        if (process.state() != QProcess::Running || process.write(prefix) != prefix.size()
            || process.write(bytes.data(), bytes.size()) != bytes.size()) return false;
        QDeadlineTimer deadline(kWriteTimeoutMs);
        while (process.bytesToWrite() > 0) {
            if (deadline.hasExpired() || !process.waitForBytesWritten(deadline.remainingTime())) return false;
        }
        return true;
    }
};

FFmpegEncoder::FFmpegEncoder(QObject* parent) : IVideoEncoder(parent) {}
FFmpegEncoder::~FFmpegEncoder() { release(); }
bool FFmpegEncoder::isAvailable() const { return !executable().isEmpty(); }
std::optional<bool> FFmpegEncoder::probeHevc()
{
    const auto encoders = query("ffmpeg", {"-hide_banner", "-encoders"});
    if (encoders.isEmpty()) return std::nullopt;
    if (encoders.contains(" libx265 ")) return true;
    if (!encoders.contains(" hevc_nvenc ") && !encoders.contains(" hevc_vaapi ")) return false;
    // Opening a small test frame checks driver access as well as codec
    // registration. start() repeats the check at the requested export size.
    constexpr QSize kProbeSize(640, 360);
    const auto hardware = probeHardware(kProbeSize, true);
    if (hardware.unknown) return std::nullopt;
    return !hardware.codec.isEmpty();
}
QString FFmpegEncoder::encoderName() const { return m_encoderName.isEmpty() ? "System FFmpeg" : m_encoderName; }
bool FFmpegEncoder::isRunning() const { return m_state != nullptr; }
QString FFmpegEncoder::lastError() const { return m_error; }
qint64 FFmpegEncoder::framesWritten() const { return m_framesWritten; }
QString FFmpegEncoder::outputPath() const { return m_outputPath; }
void FFmpegEncoder::setQuality(int quality) { m_quality = qBound(0, quality, 100); }
void FFmpegEncoder::setKeyFrameIntervalSeconds(int seconds)
{
    m_keyframeSeconds = qBound(0, seconds, 60);
}

void FFmpegEncoder::fail(const QString& message)
{
    m_error = message;
    release();
    qWarning() << "FFmpegEncoder:" << message;
    emit error(message);
}

bool FFmpegEncoder::start(const QString& path, const QSize& size, int frameRate)
{
    if (isRunning()) {
        return false;
    }
    m_error.clear();
    m_framesWritten = 0;
    m_outputPath = path;
    if (path.isEmpty() || size.width() < 2 || size.height() < 2
        || size.width() % 2 || size.height() % 2
        || qint64(size.width()) * size.height() > kMaxPacket / 4
        || frameRate < 1 || frameRate > kMaximumFrameRate) {
        fail(QCoreApplication::translate("FFmpeg", "MP4 requires a valid path, even frame dimensions, and 1–240 fps."));
        return false;
    }
    m_writtenBytes->store(0);
    auto state = std::make_unique<State>(this);
    auto& s = *state;
    s.size = size;
    s.fps = frameRate;
    s.direct = m_fragmented && !QFileInfo::exists(path);
    if (s.direct) s.output = std::make_unique<QFile>(path, this);
    else s.output = std::make_unique<QSaveFile>(path, this);
    if (!s.output->open(QIODevice::WriteOnly | (s.direct ? QIODevice::NewOnly : QIODevice::NotOpen))) {
        fail(s.output->errorString());
        return false;
    }
    m_state = std::move(state);

    const auto hardware = probeHardware(size, m_hevc);
    QStringList args = encoderArgs() + hardware.options;
    QString codec = hardware.codec;
    if (codec.isEmpty()) codec = m_hevc ? "libx265" : "libx264";
    if (codec == "libx264") {
        const auto encoders = query("ffmpeg", {"-hide_banner", "-encoders"});
        if (!encoders.isEmpty() && !encoders.contains(" libx264 ")) {
            if (!encoders.contains(" libopenh264 ")) {
                release(false);
                fail(QCoreApplication::translate("FFmpeg", "FFmpeg needs an H.264 encoder. Install the Ubuntu ffmpeg package with libx264 support."));
                return false;
            }
            codec = "libopenh264";
        }
    }
    m_encoderName = QStringLiteral("System FFmpeg (%1)").arg(codec);
    // The first video packet can precede PCM at time zero. Keep both on
    // the session clock used by cursor and window events.
    args << "-copyts" << "-f" << "matroska" << "-analyzeduration" << "1" << "-probesize" << "32"
         << "-i" << "pipe:0" << codecOptions(size, m_hevc, codec);
    if (m_keyframeSeconds > 0) args << "-g" << QString::number(frameRate * m_keyframeSeconds);
    const int bitrate = m_bitrate > 0 ? m_bitrate : SnapTray::VideoBitrate::forQuality(size, frameRate, m_quality);
    if (codec == "libx264") s.mode = m_rateControl;
    if (s.mode == SnapTray::VideoRateControl::ConstantQuality) {
        args << "-crf" << QString::number(35 - m_quality * 29 / 100)
             << "-maxrate" << QString::number(bitrate) << "-bufsize" << QString::number(2LL * bitrate);
    } else args << "-b:v" << QString::number(bitrate);
    if (m_audioRate) args << "-c:a" << "aac" << "-b:a" << "192k";
    if (m_fragmented) args << "-movflags" << "+frag_keyframe+delay_moov+default_base_moof" << "-flush_packets" << "1";
    // Reopen the reserved file, including QSaveFile's unnamed temporary inode.
    // This preserves exclusive creation and atomic replacement without a shell.
    args << "-f" << "mp4" << QString("/proc/%1/fd/%2").arg(QCoreApplication::applicationPid()).arg(s.output->handle());
    if (!s.process.launch(args) || !s.send(Matroska::tracks(size, frameRate, m_audioChannels), {})) {
        const auto reason = s.process.failure();
        release(false);
        fail(reason);
        return false;
    }
    // Only unexpected exits survive to this queued callback. finish() and
    // abort() release the process before returning to the worker event loop.
    connect(&s.process, &QProcess::finished, this, [this, child = QPointer<Process>(&s.process)] {
        if (child && m_state && child == &m_state->process) fail(child->failure());
    }, Qt::QueuedConnection);
    return true;
}

void FFmpegEncoder::writeFrame(const QImage& image, qint64 timestampMs)
{
    if (!m_state) return;
    auto& s = *m_state;
    if (image.isNull() || image.size() != s.size) {
        fail(QCoreApplication::translate("FFmpeg", "Captured frame dimensions changed during recording."));
        return;
    }
    QImage pixels = image.format() == QImage::Format_RGB32 ? image : image.convertToFormat(QImage::Format_ARGB32);
    if (pixels.bytesPerLine() != pixels.width() * 4) pixels = pixels.copy();
    if (pixels.isNull()) {
        fail(QCoreApplication::translate("FFmpeg", "Cannot prepare video frame buffers."));
        return;
    }
    if (s.origin < 0 && timestampMs >= 0) s.origin = (m_fragmented || m_audioRate) ? 0 : timestampMs;
    const qint64 pts = qMax(s.last + 1, timestampMs >= 0 ? timestampMs - s.origin
        : qRound64(m_framesWritten * 1000.0 / s.fps));
    if (!s.send(Matroska::block(false, pts * 1000, pixels.sizeInBytes()),
                QByteArrayView(pixels.constBits(), pixels.sizeInBytes()))) {
        fail(s.process.failure());
        return;
    }
    s.last = pts;
    // A declared but empty audio stream can hold every fragment until EOF.
    // Leave room for delayed capture, then advance silence on the video clock.
    if (m_fragmented && m_audioRate && pts > kAudioGraceMs) {
        const qint64 until = (pts - kAudioGraceMs) * kAudioRate / 1000;
        while (until - qMax<qint64>(0, s.audioEnd) >= kSilenceFrames) {
            const qint64 first = qMax<qint64>(0, s.audioEnd);
            writeAudioSamples(QByteArray(kSilenceFrames * m_audioChannels * 2, '\0'), first);
            if (!m_state) return;
        }
    }
    m_writtenBytes->store(s.output->size());
    emit progress(++m_framesWritten);
}

void FFmpegEncoder::finish()
{
    if (m_state) {
        auto& s = *m_state;
        if (!m_framesWritten) fail(QCoreApplication::translate("FFmpeg", "No video frames were recorded."));
        else if (!s.process.complete() || !s.output->size()) fail(s.process.failure());
        else if (!hasTrailer(*s.output, m_fragmented))
            fail(QCoreApplication::translate("FFmpeg", "The MP4 recording is incomplete."));
        else {
            m_writtenBytes->store(s.output->size());
            if (!s.direct && !static_cast<QSaveFile*>(s.output.get())->commit())
                fail(s.output->errorString());
        }
    }
    const bool ok = isRunning();
    release();
    emit finished(ok, m_outputPath);
}

void FFmpegEncoder::release(bool keepDirectOutput)
{
    if (!m_state) return;
    const bool direct = m_state->direct;
    m_state.reset();
    if (direct && !keepDirectOutput) QFile::remove(m_outputPath);
}

void FFmpegEncoder::abort() { release(false); }
void FFmpegEncoder::setRateControl(SnapTray::VideoRateControl mode, int quality)
{
    m_rateControl = mode;
    setQuality(quality);
}
SnapTray::VideoRateControl FFmpegEncoder::effectiveRateControl() const
{
    return m_state ? m_state->mode : SnapTray::VideoRateControl::Bitrate;
}
void FFmpegEncoder::setAudioFormat(int rate, int channels, int bits)
{
    if (isRunning()) return;
    m_audioRate = (rate == kAudioRate && (channels == 1 || channels == 2) && bits == 16) ? rate : 0;
    m_audioChannels = m_audioRate ? channels : 0;
}
bool FFmpegEncoder::isAudioSupported() const
{
    return query("ffmpeg", {"-hide_banner", "-encoders"}).contains(" aac ");
}
bool FFmpegEncoder::isAudioEnabled() const { return m_state && m_audioRate; }

void FFmpegEncoder::writeAudioSamples(const QByteArray& pcm, qint64 startFrame)
{
    if (!isAudioEnabled() || pcm.isEmpty()) return;
    const int stride = m_audioChannels * 2;
    if (startFrame < 0 || pcm.size() % stride || pcm.size() > kMaxPacket) {
        fail(QCoreApplication::translate("FFmpeg", "Invalid PCM sample range."));
        return;
    }
    auto& s = *m_state;
    const auto send = [&](qint64 frame, QByteArrayView data) {
        return s.send(Matroska::block(true, qRound64(frame * 1000000.0 / kAudioRate), data.size()), data);
    };
    if (s.audioEnd >= 0 && startFrame > s.audioEnd && startFrame - s.audioEnd <= kAudioRate
        && !send(s.audioEnd, QByteArray((startFrame - s.audioEnd) * stride, '\0'))) {
        fail(s.process.failure());
        return;
    }
    const qint64 skip = qMax<qint64>(0, s.audioEnd - startFrame);
    if (skip >= pcm.size() / stride) return;
    if (!send(startFrame + skip, QByteArrayView(pcm).sliced(skip * stride))) {
        fail(s.process.failure());
        return;
    }
    s.audioEnd = startFrame + pcm.size() / stride;
}
