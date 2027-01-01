#include "encoding/EncoderFactory.h"
#include "encoding/NativeGifEncoder.h"
#include "encoding/WebPAnimEncoder.h"
#include "IVideoEncoder.h"
#include <QDebug>
#include <QCoreApplication>

EncoderFactory::EncoderResult EncoderFactory::create(
    const EncoderConfig& config, QObject* parent)
{
    return createWithNativeFactory(config, parent, &IVideoEncoder::createNativeEncoder);
}

EncoderFactory::EncoderResult EncoderFactory::createWithNativeFactory(
    const EncoderConfig& config, QObject* parent, const NativeEncoderFactory& factory)
{
    EncoderResult result;

    auto formatToString = [](Format f) {
        switch (f) {
        case Format::GIF: return "GIF";
        case Format::WebP: return "WebP";
        default: return "MP4";
        }
    };

    qDebug() << "EncoderFactory: Creating encoder -"
             << "format:" << formatToString(config.format)
             << "size:" << config.frameSize
             << "fps:" << config.frameRate;

    // GIF format uses NativeGifEncoder
    if (config.format == Format::GIF) {
        result.gifEncoder = tryCreateGifEncoder(config, parent);
        if (result.gifEncoder) {
            result.success = true;
            result.isNative = false;
            qDebug() << "EncoderFactory: Created native GIF encoder";
        } else {
            result.errorMessage = "Failed to create GIF encoder.";
            qWarning() << "EncoderFactory:" << result.errorMessage;
        }
        return result;
    }

    // WebP format uses WebPAnimationEncoder
    if (config.format == Format::WebP) {
        result.webpEncoder = tryCreateWebPEncoder(config, parent);
        if (result.webpEncoder) {
            result.success = true;
            result.isNative = false;
            qDebug() << "EncoderFactory: Created WebP animation encoder";
        } else {
            result.errorMessage = "Failed to create WebP encoder.";
            qWarning() << "EncoderFactory:" << result.errorMessage;
        }
        return result;
    }

    // MP4 format: select encoder based on priority
    switch (config.priority) {
    case Priority::NativeFirst:
    case Priority::NativeOnly:
        result.nativeEncoder = tryCreateNativeEncoder(config, parent, factory, result.errorMessage);
        if (result.nativeEncoder) {
            result.success = true;
            result.isNative = true;
            result.fragmentedOutput = result.nativeEncoder->isFragmentedOutput();
            result.audioEnabled = result.nativeEncoder->isAudioEnabled();
            if (config.enableAudio && !result.audioEnabled) {
                result.audioWarning = QCoreApplication::translate("EncoderFactory",
                    "Audio encoding is unavailable. This recording will be silent.");
            }
            qDebug() << "EncoderFactory: Using native encoder for MP4";
        } else {
            if (result.errorMessage.isEmpty())
                result.errorMessage = "Native encoder is not available on this platform.";
            qWarning() << "EncoderFactory:" << result.errorMessage;
        }
        break;
    }

    return result;
}

bool EncoderFactory::isNativeEncoderAvailable()
{
    IVideoEncoder* encoder = IVideoEncoder::createNativeEncoder(nullptr);
    if (encoder) {
        bool available = encoder->isAvailable();
        delete encoder;
        return available;
    }
    return false;
}

IVideoEncoder* EncoderFactory::tryCreateNativeEncoder(
    const EncoderConfig& config, QObject* parent, const NativeEncoderFactory& factory, QString& error)
{
    IVideoEncoder* encoder = factory ? factory(parent) : nullptr;
    if (!encoder) {
        qDebug() << "EncoderFactory: Native encoder not available on this platform";
        return nullptr;
    }

    if (!encoder->isAvailable()) {
        qDebug() << "EncoderFactory: Native encoder reports not available";
        delete encoder;
        return nullptr;
    }

    // Set quality
    encoder->setQuality(config.quality);
    qDebug() << "EncoderFactory: Native encoder quality set to" << config.quality;
    encoder->setRateControl(config.rateControl, config.quality);
    encoder->setKeyFrameIntervalSeconds(config.keyFrameIntervalSeconds);
    if (config.fragmentedOutput && !encoder->setFragmentedOutput(true)) {
        qDebug() << "EncoderFactory: Native encoder cannot write fragmented MP4";
    }
    qDebug() << "EncoderFactory: Native encoder rate control"
             << (config.rateControl == SnapTray::VideoRateControl::ConstantQuality ? "constant quality" : "bitrate")
             << "keyframe interval (s):" << config.keyFrameIntervalSeconds;

    // Configure audio format before start() - this is critical
    if (config.enableAudio && encoder->isAudioSupported()) {
        encoder->setAudioFormat(
            config.audioSampleRate,
            config.audioChannels,
            config.audioBitsPerSample);
        qDebug() << "EncoderFactory: Configured native encoder audio -"
                 << config.audioSampleRate << "Hz,"
                 << config.audioChannels << "ch,"
                 << config.audioBitsPerSample << "bits";
    }

    if (config.nativeFrameDevice) {
        encoder->setNativeFrameDevice(config.nativeFrameDevice);
    }

    // Start the encoder
    if (!encoder->start(config.outputPath, config.frameSize, config.frameRate)) {
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
        error = encoder->lastError();
#else
        Q_UNUSED(error);
#endif
        qWarning() << "EncoderFactory: Native encoder failed to start:"
                   << encoder->lastError();
        delete encoder;
        return nullptr;
    }

    qDebug() << "EncoderFactory: Native encoder started successfully:"
             << encoder->encoderName()
             << (encoder->acceptsNativeFrames() ? "(GPU frames)" : "(CPU frames)");
    return encoder;
}

NativeGifEncoder* EncoderFactory::tryCreateGifEncoder(
    const EncoderConfig& config, QObject* parent)
{
    NativeGifEncoder* encoder = new NativeGifEncoder(parent);

    // Set quality (bit depth)
    encoder->setMaxBitDepth(config.gifBitDepth);
    qDebug() << "EncoderFactory: GIF encoder bit depth set to" << config.gifBitDepth;

    // Start the encoder
    if (!encoder->start(config.outputPath, config.frameSize, config.frameRate)) {
        qWarning() << "EncoderFactory: GIF encoder failed to start:"
                   << encoder->lastError();
        delete encoder;
        return nullptr;
    }

    qDebug() << "EncoderFactory: GIF encoder started successfully";
    return encoder;
}

WebPAnimationEncoder* EncoderFactory::tryCreateWebPEncoder(
    const EncoderConfig& config, QObject* parent)
{
    WebPAnimationEncoder* encoder = new WebPAnimationEncoder(parent);

    // Set quality and looping
    encoder->setQuality(config.webpQuality);
    encoder->setLooping(config.webpLooping);
    qDebug() << "EncoderFactory: WebP encoder quality set to" << config.webpQuality
             << "looping:" << config.webpLooping;

    // Start the encoder
    if (!encoder->start(config.outputPath, config.frameSize, config.frameRate)) {
        qWarning() << "EncoderFactory: WebP encoder failed to start:"
                   << encoder->lastError();
        delete encoder;
        return nullptr;
    }

    qDebug() << "EncoderFactory: WebP encoder started successfully";
    return encoder;
}
