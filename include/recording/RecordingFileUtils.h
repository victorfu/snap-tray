#ifndef RECORDINGFILEUTILS_H
#define RECORDINGFILEUTILS_H

#include <QString>
#include <QMap>
#include <QStringList>
#include <QByteArray>

namespace SnapTray::RecordingFileUtils {

// A retained source may also be reachable through a symlink or hard link.
// Missing or unreadable identities are never proof that a replacement is safe.
bool separateDestination(const QString& source, const QString& destination);

using CleanupFiles = QMap<QString, QByteArray>;
CleanupFiles snapshotFiles(const QStringList& paths);
CleanupFiles removeUnchanged(const CleanupFiles& files, const QString& savedPath);

/**
 * @brief Move a completed recording into place without exposing an overwrite gap.
 *
 * If destinationPath exists, it is replaced only after the complete source has
 * been copied into a same-directory temporary file. On failure, both the source
 * recording and the existing destination remain untouched.
 */
bool replaceRecordingFile(const QString &sourcePath,
                          const QString &destinationPath,
                          QString *errorMessage = nullptr);

/**
 * @brief Whether replaceRecordingFile() will write a second copy of the source.
 *
 * Only a destination that does not exist yet on the source's volume is a
 * rename; replacing an existing file or moving to another volume copies the
 * whole recording first and needs room for it. The same file needs nothing.
 */
bool saveCopiesData(const QString &sourcePath, const QString &destinationPath);

} // namespace SnapTray::RecordingFileUtils

#endif // RECORDINGFILEUTILS_H
