#include "recording/RecordingFileUtils.h"

#include <QByteArray>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStorageInfo>
#include <QDataStream>
#include <QDateTime>
#include <filesystem>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

namespace SnapTray::RecordingFileUtils {
namespace {

constexpr qsizetype kCopyBufferSize = 1024 * 1024;

void setError(QString *errorMessage, const QString &message)
{
    if (errorMessage) {
        *errorMessage = message;
    }
}

bool pathsReferToSameFile(const QString &left, const QString &right)
{
    const QFileInfo leftInfo(left);
    const QFileInfo rightInfo(right);

    // Let the filesystem decide identity whenever both entries already exist.
    // This handles case- and normalization-insensitive volumes without making
    // platform-wide assumptions about their naming rules.
    if (leftInfo.exists() && rightInfo.exists() && leftInfo == rightInfo) {
        return true;
    }

    const QString leftPath = QDir::cleanPath(leftInfo.absoluteFilePath());
    const QString rightPath = QDir::cleanPath(rightInfo.absoluteFilePath());
#ifdef Q_OS_WIN
    return leftPath.compare(rightPath, Qt::CaseInsensitive) == 0;
#else
    return leftPath == rightPath;
#endif
}

// File identity plus revision. A replacement at the same path or an
// in-place edit must not be deleted by a later cleanup retry.
QByteArray stamp(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.canonicalFilePath().isEmpty()) return {};
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream << info.canonicalFilePath() << info.size() << info.lastModified() << info.metadataChangeTime();
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(info.absoluteFilePath());
    HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION data{};
    const bool ok = GetFileInformationByHandle(handle, &data);
    CloseHandle(handle);
    if (!ok) return {};
    stream << quint32(data.dwVolumeSerialNumber) << quint32(data.nFileIndexHigh) << quint32(data.nFileIndexLow);
#else
    struct stat data{};
    if (::lstat(QFile::encodeName(path).constData(), &data) != 0 || !S_ISREG(data.st_mode)) return {};
    stream << quint64(data.st_dev) << quint64(data.st_ino);
#ifdef Q_OS_MACOS
    stream << qint64(data.st_ctimespec.tv_nsec);
#else
    stream << qint64(data.st_ctim.tv_nsec);
#endif
#endif
    return bytes;
}

} // namespace

bool separateDestination(const QString& source, const QString& destination)
{
    const QFileInfo from(source), to(destination);
    if (source.isEmpty() || destination.isEmpty() || !from.isFile() || to.isSymLink()) return false;
    if (!to.exists()) return !to.absoluteDir().canonicalPath().isEmpty()
        && !pathsReferToSameFile(source, destination);
    std::error_code error;
    return !std::filesystem::equivalent(from.filesystemAbsoluteFilePath(),
                                        to.filesystemAbsoluteFilePath(), error) && !error;
}

CleanupFiles snapshotFiles(const QStringList& paths)
{
    CleanupFiles files;
    for (const auto& path : paths) {
        const QFileInfo info(path);
        if (info.exists() || info.isSymLink()) files.insert(path, stamp(path));
    }
    return files;
}

CleanupFiles removeUnchanged(const CleanupFiles& files, const QString& savedPath)
{
    CleanupFiles pending;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const auto& path = it.key();
        const QFileInfo info(path);
        if (!info.exists() && !info.isSymLink() && info.absoluteDir().isReadable()) continue;
        if (it.value().isEmpty() || stamp(path) != it.value()
            || (!savedPath.isEmpty() && !separateDestination(path, savedPath))
            || !QFile::remove(path))
            pending.insert(path, it.value());
    }
    return pending;
}

bool saveCopiesData(const QString &sourcePath, const QString &destinationPath)
{
    if (pathsReferToSameFile(sourcePath, destinationPath)) {
        return false;
    }
    if (QFileInfo::exists(destinationPath)) {
        return true; // replaced through a complete copy (see replaceRecordingFile())
    }
    const QString sourceRoot = QStorageInfo(QFileInfo(sourcePath).absolutePath()).rootPath();
    const QString destinationRoot = QStorageInfo(QFileInfo(destinationPath).absolutePath()).rootPath();
    return sourceRoot.isEmpty() || sourceRoot != destinationRoot;
}

bool replaceRecordingFile(const QString &sourcePath,
                          const QString &destinationPath,
                          QString *errorMessage)
{
    if (errorMessage) {
        errorMessage->clear();
    }

    if (sourcePath.isEmpty() || destinationPath.isEmpty()) {
        setError(errorMessage, QStringLiteral("Source and destination paths are required"));
        return false;
    }

    if (pathsReferToSameFile(sourcePath, destinationPath)) {
        if (QFileInfo::exists(sourcePath) && QFileInfo(sourcePath).isFile()) {
            return true;
        }
        setError(errorMessage, QStringLiteral("Source recording does not exist"));
        return false;
    }

    // Open the source before touching the destination. This ordering is the
    // critical guarantee for failed overwrite attempts.
    QFile source(sourcePath);
    if (!source.open(QIODevice::ReadOnly)) {
        setError(errorMessage,
                 QStringLiteral("Failed to open source recording: %1").arg(source.errorString()));
        return false;
    }

    // Preserve the fast same-filesystem move for a destination that does not
    // exist. Existing destinations always take the transactional path below.
    if (!QFileInfo::exists(destinationPath)) {
        source.close();
        if (QFile::rename(sourcePath, destinationPath)) {
            return true;
        }
        if (!source.open(QIODevice::ReadOnly)) {
            setError(errorMessage,
                     QStringLiteral("Failed to reopen source recording: %1").arg(source.errorString()));
            return false;
        }
    }

    QSaveFile destination(destinationPath);
    // Direct-write fallback would truncate an existing recording before all
    // bytes are safely available, defeating the transactional guarantee.
    destination.setDirectWriteFallback(false);
    if (!destination.open(QIODevice::WriteOnly)) {
        setError(errorMessage,
                 QStringLiteral("Failed to prepare destination recording: %1")
                     .arg(destination.errorString()));
        return false;
    }

    QByteArray buffer(kCopyBufferSize, '\0');
    while (!source.atEnd()) {
        const qint64 bytesRead = source.read(buffer.data(), buffer.size());
        if (bytesRead < 0) {
            destination.cancelWriting();
            setError(errorMessage,
                     QStringLiteral("Failed to read source recording: %1").arg(source.errorString()));
            return false;
        }

        qint64 bytesWritten = 0;
        while (bytesWritten < bytesRead) {
            const qint64 result = destination.write(buffer.constData() + bytesWritten,
                                                    bytesRead - bytesWritten);
            if (result <= 0) {
                destination.cancelWriting();
                setError(errorMessage,
                         QStringLiteral("Failed to write destination recording: %1")
                             .arg(destination.errorString()));
                return false;
            }
            bytesWritten += result;
        }
    }

    if (!destination.commit()) {
        setError(errorMessage,
                 QStringLiteral("Failed to commit destination recording: %1")
                     .arg(destination.errorString()));
        return false;
    }

    // The destination is complete and atomically visible. A failed source
    // cleanup leaves a harmless duplicate rather than losing either recording.
    source.close();
    if (!QFile::remove(sourcePath)) {
        qWarning() << "RecordingFileUtils: Destination was committed but source cleanup failed:"
                   << sourcePath;
    }
    return true;
}

} // namespace SnapTray::RecordingFileUtils
