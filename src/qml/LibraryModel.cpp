#include "qml/LibraryModel.h"

#include "qml/HistoryModel.h"
#include "qml/RecordingLibraryViewModel.h"
#include "qml/RecordingRecoveryViewModel.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QLocale>
#include <QUrl>

#include <algorithm>

namespace SnapTray {

LibraryModel::LibraryModel(HistoryModel* history, RecordingLibraryViewModel* recordings, QObject* parent)
    : QAbstractListModel(parent)
    , m_history(history)
    , m_recordings(recordings)
{
    if (m_history) {
        // HistoryModel resets on every refresh, filter and sort change.
        connect(m_history, &QAbstractItemModel::modelReset, this, &LibraryModel::rebuild);
        connect(m_history, &QAbstractItemModel::rowsInserted, this, &LibraryModel::rebuild);
        connect(m_history, &QAbstractItemModel::rowsRemoved, this, &LibraryModel::rebuild);
        connect(m_history, &QAbstractItemModel::dataChanged, this, &LibraryModel::rebuild);
        connect(m_history, &HistoryModel::totalCountChanged, this, &LibraryModel::countsChanged);
    }
    if (m_recordings) {
        connect(m_recordings, &RecordingLibraryViewModel::itemsChanged, this, [this] {
            rebuild();
            emit countsChanged();
        });
        connect(m_recordings, &RecordingLibraryViewModel::thumbnailChanged, this, [this](const QString& dir) {
            const int row = indexOfKey(dir);
            if (row >= 0 && m_rows.at(row).kind == Recording) {
                auto& item = m_rows[row];
                item.bytes = m_recordings->items().at(item.sourceRow).sizeBytes();
                int destination = row;
                if (m_history && m_history->sortOrder() == HistoryModel::LargestFirst) {
                    while (destination > 0 && m_rows.at(destination - 1).bytes < item.bytes)
                        --destination;
                    while (destination + 1 < m_rows.size() && m_rows.at(destination + 1).bytes > item.bytes)
                        ++destination;
                }
                if (destination != row) {
                    beginMoveRows({}, row, row, {}, destination > row ? destination + 1 : destination);
                    m_rows.move(row, destination);
                    endMoveRows();
                }
                emit dataChanged(index(destination), index(destination),
                                 {ThumbnailUrlRole, MetaTextRole, GridSummaryRole, DurationTextRole});
                // Quick preview reads roles by index outside a view delegate.
                ++m_revision;
                emit revisionChanged();
            }
        });
    }
    rebuild();
}

int LibraryModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int LibraryModel::screenshotCount() const
{
    return m_history ? m_history->totalCount() : 0;
}

int LibraryModel::recordingCount() const
{
    return m_recordings ? m_recordings->count() : 0;
}

void LibraryModel::setSource(int source)
{
    source = qBound(int(AllCaptures), source, int(Recordings));
    if (m_source == source) return;
    m_source = source;
    rebuild();
    emit sourceChanged();
}

void LibraryModel::rebuild()
{
    const int before = m_rows.size();
    beginResetModel();
    m_rows.clear();
    if (m_history && m_source != Recordings) {
        for (int i = 0; i < m_history->rowCount(); ++i) {
            const QModelIndex index = m_history->index(i);
            Row row;
            row.kind = Screenshot;
            row.sourceRow = i;
            row.key = m_history->data(index, HistoryModel::IdRole).toString();
            row.time = m_history->data(index, HistoryModel::CapturedAtRole).toDateTime();
            row.bytes = m_history->data(index, HistoryModel::FileSizeBytesRole).toLongLong();
            m_rows.append(row);
        }
    }
    if (m_recordings && m_source != Screenshots) {
        QVector<Row> projects;
        const auto& items = m_recordings->items();
        for (int i = 0; i < items.size(); ++i) {
            Row row;
            row.kind = Recording;
            row.sourceRow = i;
            row.key = items.at(i).dir;
            const auto& project = items.at(i);
            if (!project.unreadable && project.recoveredFromProjectId.isEmpty())
                row.time = project.created;
            row.bytes = items.at(i).sizeBytes();
            projects.append(row);
        }
        m_rows += projects;
    }
    // Screenshots arrive in HistoryModel's order; the merge applies the same
    // order to both kinds. Stable, so equal keys keep HistoryModel's order.
    const int order = m_history ? m_history->sortOrder() : int(HistoryModel::NewestFirst);
    std::stable_sort(m_rows.begin(), m_rows.end(), [order](const Row& a, const Row& b) {
        if (order != HistoryModel::LargestFirst) {
            if (a.time.isValid() != b.time.isValid()) return a.time.isValid();
            if (!a.time.isValid()) return a.key < b.key;
        }
        switch (order) {
        case HistoryModel::OldestFirst: return a.time < b.time;
        case HistoryModel::LargestFirst: return a.bytes > b.bytes;
        default: return a.time > b.time;
        }
    });
    endResetModel();
    ++m_revision;
    emit revisionChanged();
    if (before != m_rows.size()) emit countChanged();
}

QVariantList LibraryModel::layoutRows(int columns) const
{
    const bool grouped = !m_history || m_history->sortOrder() != HistoryModel::LargestFirst;
    const auto today = QDate::currentDate();
    QVariantList rows;
    QDate previous;
    for (int first = 0; first < m_rows.size();) {
        const auto date = m_rows.at(first).time.toLocalTime().date();
        int end = first + 1;
        while (end < m_rows.size() && end - first < columns
               && (!grouped || m_rows.at(end).time.toLocalTime().date() == date))
            ++end;
        QString heading;
        if (grouped && (first == 0 || date != previous)) {
            if (!date.isValid())
                heading = QCoreApplication::translate("SnapTray::RecordingRecoveryViewModel", "Unknown date");
            else if (date == today || date == today.addDays(-1))
                heading = HistoryModel::relativeDateFor(m_rows.at(first).time.toLocalTime());
            else heading = QLocale().toString(date, QLocale::LongFormat);
        }
        rows.append(QVariantMap{{"first", first}, {"length", end - first}, {"heading", heading}});
        previous = date;
        first = end;
    }
    return rows;
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size()) return {};
    const Row& row = m_rows.at(index.row());
    switch (role) {
    case KeyRole: return row.key;
    case KindRole: return int(row.kind);
    case SourceRowRole: return row.sourceRow;
    case SortTimeRole: return row.time;
    case CaptureTimeRole: return row.kind == Screenshot ? row.time : QDateTime{};
    case KindLabelRole: return row.kind == Screenshot ? tr("Screenshot") : tr("Editable project");
    default: break;
    }

    if (row.kind == Screenshot) {
        if (!m_history) return {};
        const QModelIndex source = m_history->index(row.sourceRow);
        switch (role) {
        case TitleRole: return m_history->data(source, HistoryModel::DisplayTitleRole);
        case ThumbnailUrlRole: return m_history->data(source, HistoryModel::ThumbnailUrlRole);
        case ResolutionRole: return m_history->data(source, HistoryModel::ResolutionTextRole);
        case DurationTextRole: return QStringLiteral("");
        case GridSummaryRole:
            return QStringLiteral("%1 · %2")
                .arg(m_history->data(source, HistoryModel::RelativeDateTextRole).toString(),
                     m_history->data(source, HistoryModel::FileSizeTextRole).toString());
        case MetaTextRole:
            return QStringLiteral("%1 · %2 · %3")
                .arg(m_history->data(source, HistoryModel::RelativeDateTextRole).toString(),
                     m_history->data(source, HistoryModel::FileSizeTextRole).toString(),
                     m_history->data(source, HistoryModel::ResolutionTextRole).toString());
        case DetailTextRole: return m_history->data(source, HistoryModel::TooltipTextRole);
        case ResultOnlyRole: return !m_history->data(source, HistoryModel::CanEditRole).toBool();
        case BusyRole: return false;
        case SavedFileExistsRole: return false;
        default: return {};
        }
    }

    if (!m_recordings || row.sourceRow >= m_recordings->items().size()) return {};
    const RecordingProject& project = m_recordings->items().at(row.sourceRow);
    const bool busy = !m_recordings->openProjectDir().isEmpty() && project.dir == m_recordings->openProjectDir();
    const auto savedExists = [&] { return !project.savedPath.isEmpty() && QFileInfo::exists(project.savedPath); };
    switch (role) {
    case ProjectCreatedRole: return project.created;
    case ProjectModifiedRole: return project.modifiedFromCreation ? QDateTime{} : project.modified;
    case RecoveredCopyRole: return !project.recoveredFromProjectId.isEmpty();
    case CanOpenRole: return !busy && (!project.unreadable || project.sourceRecoverable);
    case RecoverableRole: return project.sourceRecoverable;
    case SourceNameRole: return QFileInfo(project.dir).fileName() + " / " + project.videoName;
    case ExportStatusRole:
        if (project.unreadable) return QString{};
        if (project.savedPath.isEmpty()) return tr("Not saved yet");
        return savedExists() ? tr("Saved as %1").arg(QFileInfo(project.savedPath).fileName())
                           : tr("Saved file was moved or deleted");
    case CleanupStatusRole: {
        using namespace RecordingProjects;
        switch (cleanupState(project, m_recordings->cleanupDays(), QDateTime::currentDateTime())) {
        case CleanupState::Disabled: return tr("Automatic cleanup is off");
        case CleanupState::UnknownDate:
        case CleanupState::Protected: return tr("Automatic cleanup paused");
        case CleanupState::Retained: return tr("Within retention period");
        case CleanupState::Due: return tr("Eligible for cleanup");
        }
        return {};
    }
    case TitleRole: return project.unreadable ? tr("Unreadable project") : project.title();
    case ThumbnailUrlRole:
        return project.thumbnailUrl();
    case DurationTextRole: return project.durationMs > 0
        ? RecordingRecoveryViewModel::durationText(project.durationMs) : QString{};
    case GridSummaryRole:
        return QStringLiteral("%1 · %2").arg(HistoryModel::relativeDateFor(row.time),
                                             QLocale().formattedDataSize(row.bytes));
    case MetaTextRole: {
        const auto duration = data(index, DurationTextRole).toString();
        return QStringLiteral("%1 · %2 · %3")
            .arg(HistoryModel::relativeDateFor(row.time),
                 duration.isEmpty() ? QStringLiteral("—") : duration,
                 QLocale().formattedDataSize(row.bytes));
    }
    case DetailTextRole:
        if (busy) return tr("Open in the recording preview");
        if (project.readFailure == RecordingProject::ReadFailure::UnsupportedVersion)
            return tr("This project needs a newer version of SnapTray.");
        if (project.readFailure == RecordingProject::ReadFailure::IoError)
            return tr("Cannot read the project. Check permissions and try again.");
        if (project.readFailure == RecordingProject::ReadFailure::MissingMedia)
            return tr("Recording file unavailable");
        if (project.unreadable) return project.sourceRecoverable
            ? tr("Open the recording without edits, show its folder, or delete it.")
            : tr("Show the project folder or delete it.");
        if (project.recoveredFromBackup) return tr("Recovered from the previous save");
        return data(index, ExportStatusRole);
    case BusyRole: return busy;
    case SavedFileExistsRole: return savedExists();
    default: return {};
    }
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {
        {KeyRole, "key"},
        {KindRole, "kind"},
        {KindLabelRole, "kindLabel"},
        {TitleRole, "title"},
        {ThumbnailUrlRole, "thumbnailUrl"},
        {MetaTextRole, "metaText"},
        {DetailTextRole, "detailText"},
        {BusyRole, "busy"},
        {SavedFileExistsRole, "savedFileExists"},
        {SourceRowRole, "sourceRow"},
        {ResultOnlyRole, "resultOnly"},
        {GridSummaryRole, "gridSummary"},
        {DurationTextRole, "durationText"},
        {CaptureTimeRole, "captureTime"},
        {SortTimeRole, "sortTime"},
        {ProjectCreatedRole, "projectCreated"},
        {ProjectModifiedRole, "projectModified"},
        {RecoveredCopyRole, "recoveredCopy"},
        {ExportStatusRole, "exportStatus"},
        {CleanupStatusRole, "cleanupStatus"},
        {CanOpenRole, "canOpen"},
        {RecoverableRole, "recoverable"},
        {SourceNameRole, "sourceName"},
        {ResolutionRole, "resolution"},
    };
}

QString LibraryModel::keyAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row).key : QString();
}

int LibraryModel::kindAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? int(m_rows.at(row).kind) : -1;
}

int LibraryModel::sourceRowAt(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row).sourceRow : -1;
}

QVariant LibraryModel::roleAt(int row, const QString& roleName) const
{
    const QByteArray name = roleName.toUtf8();
    static const auto ids = [this] {
        QHash<QByteArray, int> result;
        const auto roles = roleNames();
        for (auto it = roles.cbegin(); it != roles.cend(); ++it)
            result.insert(it.value(), it.key());
        return result;
    }();
    const auto it = ids.constFind(name);
    return it == ids.cend() ? QVariant{} : data(index(row), it.value());
}

int LibraryModel::indexOfKey(const QString& key) const
{
    if (key.isEmpty()) return -1;
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).key == key) return i;
    return -1;
}

} // namespace SnapTray
