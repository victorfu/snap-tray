#include "qml/RecordingLibraryViewModel.h"
#include "qml/RecordingProjectThumbnail.h"

#include "qml/RecordingRecoveryViewModel.h"
#include "settings/RecordingSettingsManager.h"

#include "video/IVideoTranscoder.h"
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
#include "qml/FFmpegSetup.h"
#endif
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QDebug>
#include <QDir>
#include <QDesktopServices>
#include <QFileInfo>
#include <QLocale>
#include <QUrl>
#include <QVariantMap>

namespace SnapTray {

RecordingLibraryViewModel::RecordingLibraryViewModel(QObject* parent)
    : QObject(parent)
{
    connect(RecordingProjects::events(), &RecordingProjectEvents::changed, this, &RecordingLibraryViewModel::refresh);
    connect(RecordingProjects::events(), &RecordingProjectEvents::thumbnailChanged, this, [this](const QString& dir) {
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items.at(i).dir != dir) continue;
            auto row = m_rows.at(i).toMap();
            const auto& project = m_items.at(i);
            const qint64 bytes = project.sizeBytes();
            m_totalBytes += bytes - row.value(QStringLiteral("bytes")).toLongLong();
            row[QStringLiteral("bytes")] = bytes;
            row[QStringLiteral("thumbnail")] = project.thumbnailUrl();
            if (!row.value(QStringLiteral("open")).toBool())
                row[QStringLiteral("details")] = tr("%1, %2, created %3")
                    .arg(RecordingRecoveryViewModel::durationText(project.durationMs),
                         QLocale().formattedDataSize(bytes),
                         QLocale().toString(project.created, QLocale::ShortFormat));
            m_rows[i] = row;
            emit projectsChanged(); // compatibility list property
            emit thumbnailChanged(dir);
            break;
        }
    });
    refresh();
}

void RecordingLibraryViewModel::refresh()
{
    cancelRecovery();
    m_items = RecordingProjects::list();
    rebuildRows();
    for (const auto& project : m_items) if (!project.unreadable) requestProjectThumbnail(project);
}

QString RecordingLibraryViewModel::totalSizeText() const
{
    return QLocale().formattedDataSize(m_totalBytes);
}

bool RecordingLibraryViewModel::keepProjects() const
{
    return RecordingSettingsManager::instance().keepProjects();
}

int RecordingLibraryViewModel::cleanupDays() const
{
    return RecordingSettingsManager::instance().projectCleanupDays();
}

void RecordingLibraryViewModel::setOpenProjectDir(const QString& dir)
{
    if (m_openProjectDir == dir) return;
    cancelRecovery();
    m_openProjectDir = dir;
    RecordingProjects::setOpenProjectDir(dir);
    rebuildRows();
}

void RecordingLibraryViewModel::rebuildRows()
{
    m_rows.clear();
    m_totalBytes = 0;
    for (const auto& project : m_items) {
        const qint64 bytes = project.sizeBytes();
        m_totalBytes += bytes;
        QVariantMap row;
        row[QStringLiteral("bytes")] = bytes;
        row[QStringLiteral("title")] = project.unreadable ? tr("Unreadable project") : project.title();
        const QString details = tr("%1, %2, created %3")
                                    .arg(RecordingRecoveryViewModel::durationText(project.durationMs),
                                         QLocale().formattedDataSize(bytes),
                                         QLocale().toString(project.created, QLocale::ShortFormat));
        const bool open = !m_openProjectDir.isEmpty() && project.dir == m_openProjectDir;
        row[QStringLiteral("details")] = open ? tr("Open in the preview") : details
            + (project.recoveredFromBackup ? QStringLiteral(" — ") + tr("Recovered from the previous save") : QString());
        row[QStringLiteral("open")] = open;
        row[QStringLiteral("thumbnail")] = project.thumbnailUrl();
        m_rows.append(row);
    }
    emit projectsChanged();
    emit itemsChanged();
}

void RecordingLibraryViewModel::open(int index)
{
    if (index < 0 || index >= m_items.size() || m_items.at(index).dir == m_openProjectDir) return;
    if (m_checking || !m_check.revision.isEmpty()) return;
    const auto item = m_items.at(index);
    if (!item.unreadable) {
        emit openRequested(item.dir);
        return;
    }
    if (!item.sourceRecoverable || !m_openProjectDir.isEmpty()) return;
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    const auto generation = ++m_generation;
    if (!FFmpegSetup::ensure(this, FFmpegSetup::Action::OpenProject, [this, generation, item] {
            if (generation == m_generation) checkSource(item, false);
        })) return;
#endif
    checkSource(item, false);
}

void RecordingLibraryViewModel::cancelRecovery()
{
    ++m_generation;
    m_check = {};
    m_checking = false;
    m_error.clear();
    emit recoveryChanged();
}

QString RecordingLibraryViewModel::recoveryDescription() const
{
    if (m_check.revision.isEmpty()) return {};
    const QFileInfo source(m_check.source);
    QStringList lines{source.dir().dirName() + " / " + source.fileName()};
    if (!m_check.reusableDir.isEmpty())
        lines << tr("Open the matching recovery copy with its saved edits?");
    else {
        if (m_check.hasPreviousCopy) lines << tr("The previous copy will not be replaced.");
        lines << tr("Copy only the original video and its embedded audio. The original project stays.");
        if (!m_check.excluded.isEmpty())
            lines << tr("Unverified files excluded (including any keys, pointer data and separate audio): %1")
                         .arg(m_check.excluded.join(", "));
    }
    return lines.join(QLatin1Char('\n'));
}

void RecordingLibraryViewModel::recoveryFailed()
{
    m_check = {};
    m_checking = false;
    m_error = tr("Could not verify the recording. Check the original files and try again.");
    emit recoveryChanged();
}

void RecordingLibraryViewModel::confirmRecovery()
{
    if (m_checking || m_check.revision.isEmpty()) return;
    for (const auto& item : m_items) {
        if (item.sourceRecoverable && item.videoPath() == m_check.source) {
            checkSource(item, true);
            return;
        }
    }
    recoveryFailed();
}

void RecordingLibraryViewModel::checkSource(const RecordingProject& damaged, bool committing)
{
    if (!m_openProjectDir.isEmpty()) {
        recoveryFailed();
        return;
    }
    // Take the source by value before notifying QML. Observers can refresh
    // the live list, invalidating references to its rows.
    const auto snapshot = damaged;
    const auto generation = ++m_generation;
    m_checking = true;
    m_error.clear();
    emit recoveryChanged();
    struct Inspection {
        RecordingProjects::RecoveryCheck check;
        qint64 duration = 0;
    };
    auto* watcher = new QFutureWatcher<Inspection>(this);
    connect(watcher, &QFutureWatcher<Inspection>::finished, this, [this, watcher, generation, snapshot, committing] {
        watcher->deleteLater();
        if (generation != m_generation) return;
        const auto result = watcher->result();
        if (result.check.revision.isEmpty() || !m_openProjectDir.isEmpty()
            || (committing && result.check.revision != m_check.revision)) {
            recoveryFailed();
            return;
        }
        if (!committing) {
            m_check = result.check;
            m_checking = false;
            emit recoveryChanged();
            emit confirmationRequested();
            return;
        }
        // A project publication synchronously refreshes the model. Do not
        // retain an index or reference into m_items across this call.
        const auto copy = RecordingProjects::recoverSource(snapshot, result.check, result.duration);
        if (!copy) {
            recoveryFailed();
            return;
        }
        cancelRecovery();
        emit openRequested(copy->dir);
    });
    watcher->setFuture(QtConcurrent::run([snapshot, candidates = m_items, committing] {
        auto check = RecordingProjects::inspectRecovery(snapshot, candidates, committing);
        if (check.revision.isEmpty()) return Inspection{};
        const auto transcoder = IVideoTranscoder::create();
        const auto probe = transcoder ? transcoder->probe(check.source) : VideoFileProbe{};
        return probe.valid ? Inspection{check, probe.durationMs} : Inspection{};
    }));
}

void RecordingLibraryViewModel::remove(int index)
{
    if (index < 0 || index >= m_items.size() || m_items.at(index).dir == m_openProjectDir) return;
    const RecordingProject project = m_items.at(index); // notification may replace m_items
    if (!RecordingProjects::remove(project)) {
        qWarning() << "RecordingLibraryViewModel: could not remove" << project.dir;
        refresh();
    }
}

void RecordingLibraryViewModel::showInFolder(int index)
{
    if (index < 0 || index >= m_items.size()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_items.at(index).dir));
}

void RecordingLibraryViewModel::showSavedFile(int index)
{
    if (index < 0 || index >= m_items.size()) return;
    const QFileInfo saved(m_items.at(index).savedPath);
    if (m_items.at(index).savedPath.isEmpty() || !saved.exists()) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(saved.absolutePath()));
}

void RecordingLibraryViewModel::close()
{
    emit closeRequested();
}

} // namespace SnapTray
