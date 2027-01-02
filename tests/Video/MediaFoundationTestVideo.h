#pragma once

#include "IVideoEncoder.h"
#include <QFileInfo>
#include <QPainter>
#include <QSignalSpy>
#include <memory>

namespace {
inline bool createTestVideo(const QString &path, bool withAudio, QString *errorMessage,
                            int frameRate = 10, const QSize &frameSize = QSize(64, 64))
{
    std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
    if (!encoder || !encoder->isAvailable()) {
        *errorMessage = QStringLiteral("Media Foundation encoder is unavailable");
        return false;
    }

    if (withAudio) {
        encoder->setAudioFormat(48000, 2, 16);
    }

    if (!encoder->start(path, frameSize, frameRate)) {
        *errorMessage = encoder->lastError();
        return false;
    }

    if (withAudio && !encoder->isAudioEnabled()) {
        encoder->abort();
        *errorMessage = QStringLiteral("Media Foundation AAC encoding is unavailable");
        return false;
    }

    QSignalSpy finishedSpy(encoder.get(), &IVideoEncoder::finished);
    const QByteArray audioChunk(4800 * 2 * 2, '\0'); // 100 ms, 48 kHz stereo PCM16
    for (int i = 0; i < 10; ++i) {
        QImage frame(frameSize, QImage::Format_RGB32);
        frame.fill(QColor(40, 40, 40));
        QPainter painter(&frame);
        painter.fillRect(QRect(i * 4, 20, 8, 8), Qt::white);
        painter.end();
        encoder->writeFrame(frame, qRound64(i * 1000.0 / frameRate));
        if (withAudio) {
            encoder->writeAudioSamples(audioChunk, i * 4800LL);
        }
    }
    encoder->finish();

    if (finishedSpy.count() != 1 || !finishedSpy.first().at(0).toBool()) {
        *errorMessage = encoder->lastError();
        return false;
    }
    return QFileInfo(path).size() > 0;
}
} // namespace
