#include "qml/RecordingRecoveryViewModel.h"

#include <QLocale>
#include <QDebug>
#include <QLockFile>
#include <QVariantMap>

namespace SnapTray {

namespace {
constexpr qint64 kMsPerSecond = 1000;
constexpr qint64 kSecondsPerMinute = 60;
}

RecordingRecoveryViewModel::RecordingRecoveryViewModel(QObject* parent)
    : QObject(parent)
{
}

void RecordingRecoveryViewModel::setRecoveries(const QList<RecordingSession::Recoverable>& recoveries, bool missingTools)
{
    m_missingTools = missingTools;
    m_retrying = false;
    m_items = recoveries;
    m_busy.clear();
    m_discardErrors.clear();
    rebuildRows();
}

QString RecordingRecoveryViewModel::durationText(qint64 ms)
{
    const qint64 seconds = qMax<qint64>(0, ms) / kMsPerSecond;
    return QStringLiteral("%1:%2").arg(seconds / kSecondsPerMinute)
        .arg(seconds % kSecondsPerMinute, 2, 10, QLatin1Char('0'));
}

QString RecordingRecoveryViewModel::statusText(const RecordingSession::Recoverable& item)
{
    if (item.accessBlocked) {
        return tr("Cannot access this recording. Check file permissions and try again.");
    }
    if (item.info.cleanupPending) {
        return tr("Discard is incomplete. Choose Discard to retry cleanup.");
    }
    if (item.probeUnavailable) {
        return tr("FFmpeg could not check this recording. Try again.");
    }
    if (item.probeTimedOut) {
        return tr("Checking this recording timed out. The file is still saved.");
    }
    if (!item.decodable) {
        return tr("Cannot be recovered: the recording was interrupted before any playable part was saved.");
    }
    QString text = item.complete
        ? tr("Complete, %1 long").arg(durationText(item.durationMs))
        : tr("Interrupted: %1 can be recovered").arg(durationText(item.durationMs));
    // Never present a recording without its required audio as complete.
    if (item.audioMissing) {
        text += QStringLiteral(" \u00B7 ") + tr("audio is missing");
    } else if (item.info.audioCaptureInterrupted) {
        text += QStringLiteral(" \u00B7 ") + tr("audio recording stopped early");
    }
    // An area chosen before recording (#194): the file is still the whole screen.
    if (!item.info.initialCrop.isEmpty()) {
        text += QStringLiteral(" \u00B7 ") + tr("the whole screen was recorded; it opens cropped to the chosen area");
    }
    return text;
}

bool RecordingRecoveryViewModel::needsSetup(const RecordingSession::Recoverable& item) const
{
    return m_missingTools && !item.accessBlocked && !item.info.cleanupPending
        && !RecordingSession::isAnimatedFormat(item.info.videoPath);
}

void RecordingRecoveryViewModel::rebuildRows()
{
    m_rows.clear();
    for (const auto& item : m_items) {
        QVariantMap row;
        const QDateTime when = item.info.startedAt.isValid() ? item.info.startedAt.toLocalTime()
                                                             : item.info.updatedAt.toLocalTime();
        row[QStringLiteral("title")] = when.isValid()
            ? QLocale().toString(when, QLocale::ShortFormat)
            : tr("Unknown date");
        const bool busy = m_busy.contains(item.info.videoPath);
        const bool setup = needsSetup(item);
        row[QStringLiteral("needsSetup")] = setup;
        const auto status = setup ? tr("Install FFmpeg to check this recording.") : statusText(item);
        row[QStringLiteral("status")] = busy
            ? tr("Open in another SnapTray window. Close it there, then try again.")
            : m_discardErrors.value(item.info.videoPath, status);
        const bool canRetry = !setup && (item.probeTimedOut || item.probeUnavailable) && !item.info.cleanupPending;
        row[QStringLiteral("canRetry")] = canRetry;
        row[QStringLiteral("retrying")] = m_retrying;
        if (canRetry && m_retrying) row[QStringLiteral("status")] = tr("Checking recording…");
        row[QStringLiteral("canRecover")] = !setup && item.decodable && !item.info.cleanupPending;
        row[QStringLiteral("busy")] = busy;
        m_rows.append(row);
    }
    emit recordingsChanged();
}

void RecordingRecoveryViewModel::requestRescan()
{
    if (m_retrying) return;
    m_retrying = true;
    rebuildRows();
    emit retryRequested();
}

void RecordingRecoveryViewModel::recover(int index)
{
    if (m_retrying || index < 0 || index >= m_items.size()) return;
    const auto& item = m_items.at(index);
    if (item.info.cleanupPending) return;
    if (needsSetup(item)) {
        emit setupRequested();
    } else if (item.probeTimedOut || item.probeUnavailable) {
        requestRescan();
    } else if (item.decodable) {
        emit recoverRequested(item.info.videoPath);
    }
}

void RecordingRecoveryViewModel::discard(int index)
{
    if (m_retrying || index < 0 || index >= m_items.size()) {
        return;
    }
    const QString path = m_items.at(index).info.videoPath;
    // Another instance may have recovered this recording since the list was
    // built; its session lock keeps the files it has open.
    QLockFile lock(RecordingSession::lockPathFor(path));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        if (lock.error() == QLockFile::LockFailedError) {
            m_busy.insert(path);
        } else {
            m_busy.remove(path);
            m_discardErrors.insert(path, tr("Cannot access this recording. Check file permissions and try again."));
            qWarning().noquote() << "RecordingRecovery: cannot lock session" << path << int(lock.error());
        }
        rebuildRows();
        return;
    }
    const auto result = RecordingSession::discard(path);
    lock.unlock();
    m_busy.remove(path);
    if (!result.complete) {
        auto& item = m_items[index];
        if (result.intentPersisted) {
            item.info.cleanupPending = true;
            item.decodable = false;
        }
        m_discardErrors.insert(path, tr("Discard failed. Check file permissions and choose Discard to retry."));
        rebuildRows();
        return;
    }
    m_discardErrors.remove(path);
    m_items.removeAt(index);
    rebuildRows();
    emit discarded(path);
    if (m_items.isEmpty()) {
        emit closeRequested();
    }
}

void RecordingRecoveryViewModel::later()
{
    emit closeRequested();
}

} // namespace SnapTray
