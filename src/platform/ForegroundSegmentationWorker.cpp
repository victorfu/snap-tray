#include "platform/ForegroundSegmentationWorker.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QProcess>
#include <cstdio>
#include <cstring>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#elif defined(Q_OS_MACOS)
#include <unistd.h>
#endif

namespace SnapTray::SegmentationWorker {
using namespace ForegroundCutout;

namespace {
constexpr int kPollMs = 100;
constexpr int kInvalidRequest = 1;
}

int execute(const QStringList& arguments, const MaskProvider& provider)
{
    if (arguments.size() != 4 || !provider) return kInvalidRequest;
    const QSize size(arguments.at(2).toInt(), arguments.at(3).toInt());
    if (validateSize(size) != Status::Success) return kInvalidRequest;
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#elif defined(Q_OS_MACOS)
    // Also bound an orphaned Vision call if the tray exits during a request.
    constexpr unsigned kOrphanDeadlineSeconds = kDeadlineMs / 1000 + 5;
    ::alarm(kOrphanDeadlineSeconds);
#endif
    QImage image(size, QImage::Format_RGBA8888);
    if (image.isNull() || std::fread(image.bits(), size_t(image.sizeInBytes()), 1, stdin) != 1)
        return kInvalidRequest;

    const auto result = provider(image);
    if (std::fputc(int(result.status), stdout) == EOF) return kInvalidRequest;
    if (result.status == Status::Success) {
        if (result.mask.size() != size || result.mask.format() != QImage::Format_Grayscale8)
            return kInvalidRequest;
        // Do not include scanline padding in the wire format.
        for (int y = 0; y < size.height(); ++y) {
            if (std::fwrite(result.mask.constScanLine(y), size_t(size.width()), 1, stdout) != 1)
                return kInvalidRequest;
        }
    }
    return std::fflush(stdout) == 0 ? 0 : kInvalidRequest;
}

MaskResult request(const QImage& source, const std::atomic_bool& cancelled, int timeoutMs)
{
    const auto status = validateSize(source.size());
    if (status != Status::Success) return {{}, status};
    if (cancelled.load()) return {{}, Status::Cancelled};
    const auto rgba = source.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return {};

    QDeadlineTimer deadline(timeoutMs);
    QProcess worker;
    worker.start(QCoreApplication::applicationFilePath(),
                 {QString::fromLatin1(kArgument), QString::number(source.width()), QString::number(source.height())});
    if (!worker.waitForStarted(int(deadline.remainingTime()))) return {};
    const auto stop = [&]() -> MaskResult {
        worker.kill();
        worker.waitForFinished();
        return {{}, cancelled.load() ? Status::Cancelled : Status::TimedOut};
    };
    // Bound the pipe backlog instead of buffering a second full 8K image.
    constexpr qint64 kWriteBufferBytes = 1024 * 1024;
    const auto rowBytes = qsizetype(rgba.width()) * 4;
    for (int y = 0; y < rgba.height(); ++y) {
        while (worker.bytesToWrite() >= kWriteBufferBytes) {
            if (cancelled.load() || deadline.hasExpired()) return stop();
            if (worker.state() == QProcess::NotRunning) return {};
            worker.waitForBytesWritten(qMin(kPollMs, int(deadline.remainingTime())));
        }
        if (worker.write(reinterpret_cast<const char*>(rgba.constScanLine(y)), rowBytes) != rowBytes)
            return {};
    }
    worker.closeWriteChannel();
    while (worker.state() != QProcess::NotRunning) {
        if (cancelled.load() || deadline.hasExpired()) return stop();
        worker.waitForFinished(qMin(kPollMs, int(deadline.remainingTime())));
    }
    if (worker.exitStatus() != QProcess::NormalExit || worker.exitCode() != 0) return {};
    const auto payload = worker.readAllStandardOutput();
    if (payload.isEmpty()) return {};
    const auto outcome = Status(uchar(payload.at(0)));
    if (outcome == Status::NoSubject || outcome == Status::Unsupported) return {{}, outcome};
    if (outcome != Status::Success || payload.size() != 1 + qsizetype(source.width()) * source.height())
        return {};
    QImage mask(source.size(), QImage::Format_Grayscale8);
    if (mask.isNull()) return {};
    for (int y = 0; y < mask.height(); ++y)
        std::memcpy(mask.scanLine(y), payload.constData() + 1 + y * mask.width(), size_t(mask.width()));
    return {mask, Status::Success};
}

} // namespace SnapTray::SegmentationWorker
