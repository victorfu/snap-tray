#include "AVFoundationEncoder.h"
#include "encoding/VideoBitrate.h"
#include "encoding/IntermediateQuality.h"
#include "encoding/VideoRateControl.h"

#ifdef Q_OS_MACOS

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <AudioToolbox/AudioToolbox.h>
#include <QFile>
#include <QDebug>
#include <QPointer>
#include <QDateTime>
#include <atomic>

#if !__has_feature(objc_arc)
#error "AVFoundationEncoder.mm requires Objective-C ARC"
#endif

namespace {
// The historical AVAssetWriter default this encoder has always used.
constexpr int kDefaultKeyFrameIntervalSeconds = 2;
// AVVideoQualityKey is documented for JPEG/ProRes; its effect on H.264 via
// AVAssetWriter is unverified. Stays off until validated on hardware, so the
// intermediate uses the VBR fallback (IntermediateQuality::intermediateBitrate).
constexpr bool kUseVideoToolboxQuality = false;
} // namespace

class AVFoundationEncoderPrivate
{
public:
    AVAssetWriter *assetWriter = nil;
    AVAssetWriterInput *videoInput = nil;
    AVAssetWriterInputPixelBufferAdaptor *adaptor = nil;

    QString outputPath;
    QString lastError;
    QSize frameSize;
    int frameRate = 30;
    qint64 framesWritten = 0;
    qint64 frameNumber = 0;
    CMTime lastVideoTime = kCMTimeInvalid;
    bool running = false;
    int quality = 55;  // 0-100
    SnapTray::VideoRateControl requestedRateControl = SnapTray::VideoRateControl::Bitrate;
    SnapTray::VideoRateControl effectiveRateControl = SnapTray::VideoRateControl::Bitrate;
    int keyFrameIntervalSeconds = 0; // 0 = kDefaultKeyFrameIntervalSeconds

    // Audio members
    AVAssetWriterInput *audioInput = nil;
    bool audioEnabled = false;
    int audioSampleRate = 48000;
    int audioChannels = 2;
    int audioBitsPerSample = 16;
    qint64 audioSamplesWritten = 0;

    // Async finish state tracking
    std::atomic<bool> isFinishing{false};
    QString finishOutputPath;
    qint64 finishFramesWritten = 0;

    // Drop tracking for diagnostics
    qint64 droppedFrames = 0;
    qint64 droppedAudioChunks = 0;
    qint64 lastDropLogTime = 0;
    static constexpr qint64 DROP_LOG_INTERVAL_MS = 1000;

    // Cached pixel buffer attributes (reused across frames)
    NSDictionary *pixelBufferAttributes = nil;

    // Native capture surfaces encoded as is, and whether a mismatch was logged
    qint64 nativeFramesWritten = 0;
    bool nativeMismatchLogged = false;

    int calculateBitrate() const {
        if (requestedRateControl == SnapTray::VideoRateControl::ConstantQuality) {
            return SnapTray::IntermediateQuality::intermediateBitrate(frameSize, frameRate);
        }
        return SnapTray::VideoBitrate::forQuality(frameSize, frameRate, quality);
    }
    int keyFrameInterval() const {
        const int seconds = keyFrameIntervalSeconds > 0 ? keyFrameIntervalSeconds : kDefaultKeyFrameIntervalSeconds;
        return frameRate * seconds;
    }

    // A writable BGRA buffer of frameSize: from the adaptor's pool when the
    // writer has one (reused, no per-frame allocation), else a new one.
    CVPixelBufferRef createOutputPixelBuffer() {
        CVPixelBufferRef pixelBuffer = nullptr;
        CVPixelBufferPoolRef pool = adaptor.pixelBufferPool;
        CVReturn result = pool
            ? CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pixelBuffer)
            : CVPixelBufferCreate(kCFAllocatorDefault, frameSize.width(), frameSize.height(),
                                  kCVPixelFormatType_32BGRA,
                                  (__bridge CFDictionaryRef)pixelBufferAttributes, &pixelBuffer);
        if (result != kCVReturnSuccess || !pixelBuffer) {
            qWarning() << "AVFoundationEncoder: Failed to create pixel buffer:" << result;
            return nullptr;
        }
        return pixelBuffer;
    }

    CVPixelBufferRef createPixelBufferFromImage(const QImage &image) {
        // ARGB32 and RGB32 are BGRA in memory (little-endian); others convert.
        const bool bgra = image.format() == QImage::Format_ARGB32
            || image.format() == QImage::Format_RGB32;
        const QImage converted = bgra ? image : image.convertToFormat(QImage::Format_ARGB32);

        CVPixelBufferRef pixelBuffer = createOutputPixelBuffer();
        if (!pixelBuffer) {
            return nullptr;
        }

        CVPixelBufferLockBaseAddress(pixelBuffer, 0);

        auto *baseAddress = static_cast<uint8_t *>(CVPixelBufferGetBaseAddress(pixelBuffer));
        const size_t bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer);
        const uchar *srcData = converted.constBits();
        const size_t srcBytesPerRow = static_cast<size_t>(converted.bytesPerLine());
        const size_t rowBytes = qMin(bytesPerRow, srcBytesPerRow);
        const int rows = qMin(frameSize.height(), converted.height());

        // Copy row by row, handling stride differences
        for (int y = 0; y < rows; y++) {
            memcpy(baseAddress + y * bytesPerRow, srcData + y * srcBytesPerRow, rowBytes);
        }

        CVPixelBufferUnlockBaseAddress(pixelBuffer, 0);
        return pixelBuffer;
    }

    bool writerStopped() {
        const auto status = assetWriter.status;
        if (status != AVAssetWriterStatusFailed && status != AVAssetWriterStatusCancelled) {
            return false;
        }
        lastError = QString::fromNSString(assetWriter.error.localizedDescription);
        if (lastError.isEmpty()) {
            lastError = QStringLiteral("Video writer stopped accepting frames");
        }
        return true;
    }

    // Counts and (throttled) logs a video frame dropped because the writer
    // input is busy. Frames are dropped, never waited for.
    void dropVideoFrame() {
        if (writerStopped()) return;
        droppedFrames++;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastDropLogTime >= DROP_LOG_INTERVAL_MS) {
            qDebug() << "AVFoundationEncoder: Encoder backpressure - dropped"
                     << droppedFrames << "video frames so far";
            lastDropLogTime = now;
        }
    }

    CMTime presentationTime(qint64 timestampMs) const {
        return timestampMs >= 0 ? CMTimeMake(timestampMs, 1000)
                                : CMTimeMake(frameNumber, frameRate);
    }

    // Appends one frame to the writer and counts it; false if refused.
    bool appendPixelBuffer(CVPixelBufferRef pixelBuffer, qint64 timestampMs) {
        CMTime time = presentationTime(timestampMs);
        // Distinct capture timestamps can round to the same millisecond.
        if (CMTIME_IS_VALID(lastVideoTime) && CMTimeCompare(time, lastVideoTime) <= 0) {
            time = CMTimeAdd(lastVideoTime, CMTimeMake(1, 1000));
        }
        if (![adaptor appendPixelBuffer:pixelBuffer withPresentationTime:time]) {
            writerStopped();
            qWarning() << "AVFoundationEncoder: Failed to append pixel buffer" << lastError;
            return false;
        }
        lastVideoTime = time;
        framesWritten++;
        frameNumber++;
        return true;
    }

    // ScreenCaptureKit tags its buffers with the display's color space, and
    // VideoToolbox then converts them to the BT.709 output, changing every
    // pixel. Image frames carry no tag and are encoded as they are, so the
    // native path drops the tag to produce the same video. The capture is
    // done with the buffer; only this encoder reads its color tags.
    void stripColorConversion(CVPixelBufferRef buffer) const {
        for (CFStringRef key : {kCVImageBufferCGColorSpaceKey, kCVImageBufferICCProfileKey,
                                kCVImageBufferColorPrimariesKey, kCVImageBufferTransferFunctionKey}) {
            // Check first: the same surface is offered again while the screen is still.
            if (CVBufferHasAttachment(buffer, key)) {
                CVBufferRemoveAttachment(buffer, key);
            }
        }
    }

    // Why a capture surface cannot be encoded as is, or empty when it can.
    QString nativeBufferMismatch(CVPixelBufferRef buffer) const {
        const OSType format = CVPixelBufferGetPixelFormatType(buffer);
        if (format != kCVPixelFormatType_32BGRA) {
            return QStringLiteral("pixel format 0x%1").arg(format, 8, 16, QLatin1Char('0'));
        }
        const QSize size(static_cast<int>(CVPixelBufferGetWidth(buffer)),
                         static_cast<int>(CVPixelBufferGetHeight(buffer)));
        if (size != frameSize) {
            return QStringLiteral("size %1x%2, encoder %3x%4")
                .arg(size.width()).arg(size.height()).arg(frameSize.width()).arg(frameSize.height());
        }
        return {};
    }

    void cleanup() {
        // Log final drop statistics if any drops occurred
        if (nativeFramesWritten > 0) {
            qDebug() << "AVFoundationEncoder:" << nativeFramesWritten
                     << "of" << framesWritten << "frames encoded from capture surfaces";
        }
        if (droppedFrames > 0 || droppedAudioChunks > 0) {
            qWarning() << "AVFoundationEncoder: Recording finished with"
                       << droppedFrames << "dropped frames and"
                       << droppedAudioChunks << "dropped audio chunks";
        }

        videoInput = nil;
        adaptor = nil;
        audioInput = nil;
        assetWriter = nil;
        pixelBufferAttributes = nil;
        running = false;
        audioEnabled = false;
        audioSamplesWritten = 0;
        droppedFrames = 0;
        droppedAudioChunks = 0;
        lastDropLogTime = 0;
        nativeFramesWritten = 0;
        nativeMismatchLogged = false;
    }
};

AVFoundationEncoder::AVFoundationEncoder(QObject *parent)
    : IVideoEncoder(parent)
    , d(new AVFoundationEncoderPrivate)
{
}

AVFoundationEncoder::~AVFoundationEncoder()
{
    abort();
    delete d;
}

bool AVFoundationEncoder::isAvailable() const
{
    // AVFoundation is available on macOS 10.7+
    // We require 10.15+ for SnapTray anyway
    return true;
}

bool AVFoundationEncoder::start(const QString &outputPath, const QSize &frameSize, int frameRate)
{
    if (d->running) {
        d->lastError = "Encoder already running";
        return false;
    }

    // Ensure dimensions are even (required for H.264)
    QSize adjustedSize = frameSize;
    if (adjustedSize.width() % 2 != 0) {
        adjustedSize.setWidth(adjustedSize.width() + 1);
    }
    if (adjustedSize.height() % 2 != 0) {
        adjustedSize.setHeight(adjustedSize.height() + 1);
    }

    d->outputPath = outputPath;
    d->frameSize = adjustedSize;
    d->frameRate = frameRate;
    d->framesWritten = 0;
    d->lastError.clear();
    d->frameNumber = 0;
    d->lastVideoTime = kCMTimeInvalid;

    // Remove existing file
    QFile::remove(outputPath);

    NSError *error = nil;
    NSURL *outputURL = [NSURL fileURLWithPath:outputPath.toNSString()];

    d->assetWriter = [[AVAssetWriter alloc] initWithURL:outputURL
                                               fileType:AVFileTypeMPEG4
                                                  error:&error];

    if (error || !d->assetWriter) {
        d->lastError = QString("Failed to create AVAssetWriter: %1")
            .arg(QString::fromNSString(error.localizedDescription));
        return false;
    }

    // Configure H.264 video settings
    int bitrate = d->calculateBitrate();

    NSMutableDictionary *compression = [@{
        AVVideoAverageBitRateKey: @(bitrate),
        AVVideoExpectedSourceFrameRateKey: @(frameRate),
        AVVideoMaxKeyFrameIntervalKey: @(d->keyFrameInterval()),
        AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
        AVVideoAllowFrameReorderingKey: @NO
    } mutableCopy];
    d->effectiveRateControl = SnapTray::VideoRateControl::Bitrate;
    if (kUseVideoToolboxQuality && d->requestedRateControl == SnapTray::VideoRateControl::ConstantQuality) {
        compression[AVVideoQualityKey] = @(d->quality / 100.0);
        d->effectiveRateControl = SnapTray::VideoRateControl::ConstantQuality;
    }
    NSDictionary *videoSettings = @{
        AVVideoCodecKey: AVVideoCodecTypeH264,
        AVVideoWidthKey: @(adjustedSize.width()),
        AVVideoHeightKey: @(adjustedSize.height()),
        AVVideoCompressionPropertiesKey: compression,
        // SDR output, tagged explicitly so players do not guess. HDR capture
        // is not supported: the stream is BT.709 whatever the display is.
        AVVideoColorPropertiesKey: @{
            AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
            AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
            AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
        }
    };

    d->videoInput = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo
                                                   outputSettings:videoSettings];
    d->videoInput.expectsMediaDataInRealTime = YES;
    d->videoInput.mediaTimeScale = 60000; // Preserve millisecond steps in the track.

    NSDictionary *sourcePixelBufferAttributes = @{
        (NSString *)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
        (NSString *)kCVPixelBufferWidthKey: @(adjustedSize.width()),
        (NSString *)kCVPixelBufferHeightKey: @(adjustedSize.height()),
        // IOSurface-backed pool buffers reach VideoToolbox without another copy.
        (NSString *)kCVPixelBufferIOSurfacePropertiesKey: @{}
    };

    d->adaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc]
                  initWithAssetWriterInput:d->videoInput
                  sourcePixelBufferAttributes:sourcePixelBufferAttributes];

    if (![d->assetWriter canAddInput:d->videoInput]) {
        d->lastError = "Cannot add video input to asset writer";
        d->cleanup();
        return false;
    }

    [d->assetWriter addInput:d->videoInput];

    // Configure audio input if enabled
    if (d->audioEnabled) {
        // Audio output settings (AAC encoding)
        AudioChannelLayout channelLayout = {0};
        channelLayout.mChannelLayoutTag = (d->audioChannels == 1)
            ? kAudioChannelLayoutTag_Mono
            : kAudioChannelLayoutTag_Stereo;

        NSDictionary *audioSettings = @{
            AVFormatIDKey: @(kAudioFormatMPEG4AAC),
            AVSampleRateKey: @(d->audioSampleRate),
            AVNumberOfChannelsKey: @(d->audioChannels),
            AVEncoderBitRateKey: @(128000),  // 128 kbps
            AVChannelLayoutKey: [NSData dataWithBytes:&channelLayout
                                               length:sizeof(AudioChannelLayout)]
        };

        d->audioInput = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeAudio
                                                       outputSettings:audioSettings];
        d->audioInput.expectsMediaDataInRealTime = YES;

        if ([d->assetWriter canAddInput:d->audioInput]) {
            [d->assetWriter addInput:d->audioInput];
            qDebug() << "AVFoundationEncoder: Audio input added -"
                     << d->audioSampleRate << "Hz," << d->audioChannels << "ch";
        } else {
            qWarning() << "AVFoundationEncoder: Cannot add audio input, continuing without audio";
            d->audioInput = nil;
            d->audioEnabled = false;
        }
    }

    if (![d->assetWriter startWriting]) {
        d->lastError = QString("Failed to start writing: %1")
            .arg(QString::fromNSString(d->assetWriter.error.localizedDescription));
        d->cleanup();
        return false;
    }

    [d->assetWriter startSessionAtSourceTime:kCMTimeZero];

    // Cache pixel buffer attributes for frame creation (reused every frame)
    // Keep an immutable owned copy for reuse across frames.
    d->pixelBufferAttributes = [@{
        (NSString *)kCVPixelBufferCGImageCompatibilityKey: @YES,
        (NSString *)kCVPixelBufferCGBitmapContextCompatibilityKey: @YES,
        (NSString *)kCVPixelBufferIOSurfacePropertiesKey: @{}
    } copy];

    d->running = true;
    qDebug() << "AVFoundationEncoder: Started encoding to" << outputPath
             << "size:" << d->frameSize << "fps:" << frameRate
             << "quality:" << d->quality << "bitrate:" << bitrate;
    return true;
}

void AVFoundationEncoder::writeFrame(const QImage &frame, qint64 timestampMs)
{
    if (!d->running || !d->videoInput || !d->adaptor) {
        return;
    }

    // Check if input is ready for more data
    if (!d->videoInput.readyForMoreMediaData) {
        d->dropVideoFrame();
        return;
    }

    // Scale frame if needed
    QImage scaledFrame = frame;
    if (frame.size() != d->frameSize) {
        scaledFrame = frame.scaled(d->frameSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    CVPixelBufferRef pixelBuffer = d->createPixelBufferFromImage(scaledFrame);
    if (!pixelBuffer) {
        return;
    }

    const bool success = d->appendPixelBuffer(pixelBuffer, timestampMs);
    CVPixelBufferRelease(pixelBuffer);

    if (success) {
        emit progress(d->framesWritten);
    }
}

bool AVFoundationEncoder::writeNativeFrame(const std::shared_ptr<void> &nativeBuffer, qint64 timestampMs)
{
    if (!nativeBuffer) {
        return false;
    }
    if (!d->running || !d->videoInput || !d->adaptor) {
        return true;  // Dropped, as writeFrame() would drop it.
    }

    // On macOS native buffers are Core Foundation objects; only a CVPixelBuffer
    // (what ScreenCaptureKit delivers) qualifies, not, say, a CMSampleBuffer.
    if (CFGetTypeID(nativeBuffer.get()) != CVPixelBufferGetTypeID()) {
        return false;
    }
    // The capture surface goes to VideoToolbox as is: no QImage, no new
    // buffer, no copy. The writer retains it until encoded, which keeps the
    // capture pool from reusing it meanwhile.
    auto pixelBuffer = static_cast<CVPixelBufferRef>(nativeBuffer.get());
    const QString mismatch = d->nativeBufferMismatch(pixelBuffer);
    if (!mismatch.isEmpty()) {
        if (!d->nativeMismatchLogged) {
            d->nativeMismatchLogged = true;
            qDebug() << "AVFoundationEncoder: Copying frames; capture surface does not match:" << mismatch;
        }
        return false;
    }

    if (!d->videoInput.readyForMoreMediaData) {
        d->dropVideoFrame();
        return true;
    }

    d->stripColorConversion(pixelBuffer);
    if (d->appendPixelBuffer(pixelBuffer, timestampMs)) {
        d->nativeFramesWritten++;
        emit progress(d->framesWritten);
    }
    return true;
}

void AVFoundationEncoder::finish()
{
    if (!d->running) {
        emit finished(false, QString());
        return;
    }

    // Prevent re-entrant finish calls
    if (d->isFinishing.exchange(true)) {
        qDebug() << "AVFoundationEncoder: finish() already in progress";
        return;
    }

    d->running = false;
    [d->videoInput markAsFinished];
    if (d->audioInput) {
        [d->audioInput markAsFinished];
    }

    // Cache values needed by completion handler before async operation
    d->finishOutputPath = d->outputPath;
    d->finishFramesWritten = d->framesWritten;

    // Prevent premature cleanup by capturing a QPointer to detect if encoder is destroyed
    QPointer<AVFoundationEncoder> weakSelf = this;
    AVAssetWriter *writer = d->assetWriter;  // Strong reference for block

    [writer finishWritingWithCompletionHandler:^{
        // Always dispatch completion back to main thread for thread safety
        dispatch_async(dispatch_get_main_queue(), ^{
            // Check if encoder was destroyed (e.g., by abort() or deletion)
            if (!weakSelf) {
                qDebug() << "AVFoundationEncoder: Encoder destroyed during async finish";
                return;
            }

            AVFoundationEncoder *self = weakSelf.data();

            bool success = (writer.status == AVAssetWriterStatusCompleted);
            QString errorMsg;
            if (!success && writer.error) {
                errorMsg = QString::fromNSString(writer.error.localizedDescription);
            }

            // Store cached values before cleanup
            QString outputPath = self->d->finishOutputPath;
            qint64 framesWritten = self->d->finishFramesWritten;

            // Now safe to cleanup - we're on main thread and completion handler is done
            self->d->cleanup();
            self->d->isFinishing = false;

            if (success) {
                qDebug() << "AVFoundationEncoder: Finished successfully, frames:" << framesWritten;
                emit self->finished(true, outputPath);
            } else {
                self->d->lastError = errorMsg.isEmpty() ? "Encoding failed" : errorMsg;
                emit self->error(self->d->lastError);
                emit self->finished(false, QString());
            }
        });
    }];
}

void AVFoundationEncoder::abort()
{
    if (!d->running && !d->isFinishing) {
        return;
    }

    QString outputPath = d->outputPath;

    // Cancel any in-progress writing
    [d->assetWriter cancelWriting];
    d->cleanup();
    d->running = false;
    d->isFinishing = false;

    // Remove partial output file
    QFile::remove(outputPath);
    qDebug() << "AVFoundationEncoder: Aborted, removed" << outputPath;
}

bool AVFoundationEncoder::isRunning() const
{
    return d->running;
}

QString AVFoundationEncoder::lastError() const
{
    return d->lastError;
}

qint64 AVFoundationEncoder::framesWritten() const
{
    return d->framesWritten;
}

QString AVFoundationEncoder::outputPath() const
{
    return d->outputPath;
}

void AVFoundationEncoder::setQuality(int quality)
{
    d->quality = qBound(0, quality, 100);
}

void AVFoundationEncoder::setRateControl(SnapTray::VideoRateControl mode, int qualityValue)
{
    d->requestedRateControl = mode;
    d->quality = qBound(0, qualityValue, 100);
}

void AVFoundationEncoder::setKeyFrameIntervalSeconds(int seconds)
{
    d->keyFrameIntervalSeconds = qMax(0, seconds);
}

SnapTray::VideoRateControl AVFoundationEncoder::effectiveRateControl() const
{
    return d->effectiveRateControl;
}

void AVFoundationEncoder::setAudioFormat(int sampleRate, int channels, int bitsPerSample)
{
    if (d->running) {
        qDebug() << "AVFoundationEncoder: Cannot set audio format while running";
        return;
    }
    d->audioEnabled = true;
    d->audioSampleRate = sampleRate;
    d->audioChannels = channels;
    d->audioBitsPerSample = bitsPerSample;
    qDebug() << "AVFoundationEncoder: Audio format set -" << sampleRate << "Hz,"
             << channels << "ch," << bitsPerSample << "bit";
}

bool AVFoundationEncoder::isAudioSupported() const
{
    return true;  // AVFoundation supports audio encoding
}

bool AVFoundationEncoder::isAudioEnabled() const
{
    return d->audioEnabled;
}

void AVFoundationEncoder::writeAudioSamples(const QByteArray &pcmData, qint64 startFrame)
{
    if (!d->running || !d->audioInput || !d->audioEnabled) {
        return;
    }

    // Check if input is ready for more data
    if (!d->audioInput.readyForMoreMediaData) {
        d->droppedAudioChunks++;

        // Throttle logging to avoid spam
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - d->lastDropLogTime >= d->DROP_LOG_INTERVAL_MS) {
            qDebug() << "AVFoundationEncoder: Encoder backpressure - dropped"
                     << d->droppedAudioChunks << "audio chunks so far";
            d->lastDropLogTime = now;
        }
        return;
    }

    // Create audio sample buffer
    CMBlockBufferRef blockBuffer = nullptr;
    size_t dataLength = static_cast<size_t>(pcmData.size());

    OSStatus status = CMBlockBufferCreateWithMemoryBlock(
        kCFAllocatorDefault,
        nullptr,  // Will allocate memory
        dataLength,
        kCFAllocatorDefault,
        nullptr,
        0,
        dataLength,
        kCMBlockBufferAssureMemoryNowFlag,
        &blockBuffer
    );

    if (status != kCMBlockBufferNoErr || !blockBuffer) {
        qWarning() << "AVFoundationEncoder: Failed to create block buffer:" << status;
        return;
    }

    // Copy PCM data into block buffer
    status = CMBlockBufferReplaceDataBytes(
        pcmData.constData(),
        blockBuffer,
        0,
        dataLength
    );

    if (status != kCMBlockBufferNoErr) {
        CFRelease(blockBuffer);
        qWarning() << "AVFoundationEncoder: Failed to copy audio data:" << status;
        return;
    }

    // Create audio format description
    AudioStreamBasicDescription asbd = {0};
    asbd.mSampleRate = d->audioSampleRate;
    asbd.mFormatID = kAudioFormatLinearPCM;
    asbd.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    asbd.mBytesPerPacket = d->audioChannels * (d->audioBitsPerSample / 8);
    asbd.mFramesPerPacket = 1;
    asbd.mBytesPerFrame = asbd.mBytesPerPacket;
    asbd.mChannelsPerFrame = d->audioChannels;
    asbd.mBitsPerChannel = d->audioBitsPerSample;

    CMAudioFormatDescriptionRef formatDesc = nullptr;
    status = CMAudioFormatDescriptionCreate(
        kCFAllocatorDefault,
        &asbd,
        0,
        nullptr,
        0,
        nullptr,
        nullptr,
        &formatDesc
    );

    if (status != noErr || !formatDesc) {
        CFRelease(blockBuffer);
        qWarning() << "AVFoundationEncoder: Failed to create audio format description:" << status;
        return;
    }

    // Calculate number of samples
    int bytesPerFrame = d->audioChannels * (d->audioBitsPerSample / 8);
    CMItemCount numSamples = static_cast<CMItemCount>(dataLength / bytesPerFrame);

    // Create timing info
    CMTime presentationTime = CMTimeMake(startFrame, d->audioSampleRate);
    CMTime duration = CMTimeMake(1, d->audioSampleRate);

    CMSampleTimingInfo timingInfo = {0};
    timingInfo.duration = duration;
    timingInfo.presentationTimeStamp = presentationTime;
    timingInfo.decodeTimeStamp = kCMTimeInvalid;

    // Create sample buffer
    CMSampleBufferRef sampleBuffer = nullptr;
    status = CMSampleBufferCreate(
        kCFAllocatorDefault,
        blockBuffer,
        true,  // dataReady
        nullptr,
        nullptr,
        formatDesc,
        numSamples,
        1,  // numSampleTimingEntries
        &timingInfo,
        0,  // numSampleSizeEntries
        nullptr,
        &sampleBuffer
    );

    CFRelease(blockBuffer);
    CFRelease(formatDesc);

    if (status != noErr || !sampleBuffer) {
        qWarning() << "AVFoundationEncoder: Failed to create sample buffer:" << status;
        return;
    }

    // Append sample buffer to audio input
    BOOL success = [d->audioInput appendSampleBuffer:sampleBuffer];
    CFRelease(sampleBuffer);

    if (success) {
        d->audioSamplesWritten++;
    } else {
        qWarning() << "AVFoundationEncoder: Failed to append audio sample buffer";
    }
}

#endif // Q_OS_MACOS
