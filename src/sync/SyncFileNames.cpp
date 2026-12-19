#include "sync/SyncFileNames.h"

#include <QDir>
#include <QFileInfo>
#include <QUuid>

namespace SnapTray::Sync {

namespace {
constexpr int kRandomNameAttempts = 8;
}

QString fileSafeName(const QString& name)
{
    QString safe;
    for (const QChar c : name) {
        safe.append(c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_')
                        ? c
                        : QLatin1Char('_'));
    }
    safe = safe.simplified();
    return safe.isEmpty() ? QStringLiteral("device") : safe.left(kMaxFileSafeNameLength);
}

QString uniqueFilePath(const QString& folder, const QString& base, const QString& suffix)
{
    const QDir dir(folder);
    QString path = dir.filePath(QStringLiteral("%1.%2").arg(base, suffix));
    for (int n = 2; QFileInfo::exists(path) && n <= kMaxNumberedFileNames; ++n) {
        path = dir.filePath(QStringLiteral("%1 (%2).%3").arg(base).arg(n).arg(suffix));
    }
    for (int attempt = 0; QFileInfo::exists(path) && attempt < kRandomNameAttempts; ++attempt) {
        const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(8);
        path = dir.filePath(QStringLiteral("%1 %2.%3").arg(base, tag, suffix));
    }
    return QFileInfo::exists(path) ? QString() : path;
}

} // namespace SnapTray::Sync
