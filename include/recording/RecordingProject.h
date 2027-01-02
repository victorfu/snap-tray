#pragma once

#include "recording/PreviewEditHistory.h"

#include <QDateTime>
#include <QTemporaryDir>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QLockFile>
#include <memory>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// Editable recording projects (#191). Off by default: after a save the
// temporary recording and its sidecars are deleted, as before. With "Keep
// editable projects" on, they move into a project folder instead, with the
// edit recipe, so the recording can be opened, changed and exported again:
//
//   <projects root>/<id>/recording.<ext>   the full-screen source (unmasked!)
//                         recording.<ext>.cursor.jsonl ...   its sidecars
//                         project.json   version, dates, recipe, saved file
//                         thumbnail-v1-<revision>.png (derived preview)
//
// The projects root is separate from the temporary recordings that crash
// recovery (#157) looks after, so neither lifecycle ever deletes the
// other's files.
namespace SnapTray {

namespace RecordingRecipe {
constexpr int kVersion = 1;
// The edits and export choices, versioned. Unknown keys are ignored.
QJsonObject toJson(const PreviewEditState& state, const QJsonObject& exportChoices);
// Reads any known version (older ones are migrated); nullopt only when the
// object is not a recipe at all.
std::optional<PreviewEditState> editState(const QJsonObject& recipe);
QJsonObject exportChoices(const QJsonObject& recipe);
// Brings an older recipe to kVersion.
QJsonObject migrate(const QJsonObject& recipe);
} // namespace RecordingRecipe

struct RecordingProject {
    QString dir;
    QString videoName;   // "recording.mp4"
    QDateTime created;
    QDateTime modified;
    // Legacy manifests can lack modified. The fallback preserves draft identity,
    // but must never be presented as an edit time or used for automatic deletion.
    bool modifiedFromCreation = false;
    enum class ReadFailure { None, MissingMedia, UnsupportedVersion, IoError, InvalidManifest };
    ReadFailure readFailure = ReadFailure::None;
    qint64 durationMs = 0;
    int frameRate = 0; // Unknown in older projects.
    QString savedPath;   // the last file exported from it
    QJsonObject recipe;
    bool recoveredFromBackup = false;
    bool unreadable = false;
    bool sourceRecoverable = false; // corrupt metadata, readable owned media; never an I/O failure
    QString recoveredFromProjectId; // original damaged folder; copied media stays independent
    QString thumbnailGeneration; // rotated only after a successful manifest commit

    QString videoPath() const;
    QString thumbnailPath() const;
    QString thumbnailUrl() const; // empty for stale, pending or failed previews
    QString title() const; // the saved file's name, or the date
    qint64 sizeBytes() const;

private:
    mutable QJsonObject m_thumbnailRecipe;
    mutable QString m_thumbnailGeneration;
    mutable QString m_thumbnailPath;
};

// Lifecycle operations and publication run on the application thread. Workers
// only render immutable snapshots; their results return here before publication.
class RecordingProjectEvents : public QObject
{
    Q_OBJECT
signals:
    void changed();
    void thumbnailChanged(const QString& projectDir);
};

namespace RecordingProjects {

// Read capture metadata without touching project or thumbnail state.
int recordedFrameRate(const QString& videoPath);
RecordingProjectEvents* events();
// Publishes only if the snapshot still identifies the committed generation.
bool publishThumbnail(const RecordingProject& snapshot, const QImage& image);

// Under the app's local data; tests point it elsewhere.
QString root();
void setRootForTests(const QString& path);
// Tests: make the next create() or update() fail at its manifest write.
void failNextManifestWriteForTests();
void failNextManifestReadForTests();
void beforeNextManifestWriteForTests(std::function<void()> callback);
void failNextProjectCleanupForTests();

// Every sidecar a recording can have, by suffix of its video path.
QStringList sidecarSuffixes();

// thumbnail, when supplied, must already be rendered from recipe. It is
// discarded if prepareRecipe changes the visual recipe before commit.
// Moves the recording and its sidecars into a new project, or copies them
// (copy: the source stays where it is). Moves stage hard links when supported,
// falling back to copies across volumes; explicit copies stay independent. Originals
// are removed only after the final manifest commits. nullopt leaves the
// sources intact. prepareRecipe, when supplied, prepares owned assets in
// the new folder before that commit; nullopt aborts and removes the folder.
using RecipePreparer = std::function<std::optional<QJsonObject>(const QString& projectDir, const QJsonObject& recipe)>;
std::optional<RecordingProject> create(const QString& videoPath, bool copy, const QJsonObject& recipe,
                                       const QImage& thumbnail, qint64 durationMs, const QString& savedPath,
                                       const RecipePreparer& prepareRecipe = {},
                                       const QString& recoveredFromProjectId = {});
// Immutable facts for a recovery confirmation. Inspection runs off the UI
// thread. A damaged manifest cannot vouch for the origin of adjacent sidecars.
struct RecoveryCheck {
    QString source;
    QString reusableDir;
    QStringList excluded;
    QByteArray revision;
    bool hasPreviousCopy = false;
    QByteArray sourceStamp;
    QByteArray copyStamp;
    std::shared_ptr<QTemporaryDir> staging;
};
RecoveryCheck inspectRecovery(const RecordingProject& damaged, const QList<RecordingProject>& candidates,
                              bool prepareCopy = false);
// Commit only the checked private staging copy, never move the user's source.
std::optional<RecordingProject> recoverSource(const RecordingProject& damaged, const RecoveryCheck& check,
                                              qint64 durationMs);
std::optional<RecordingProject> load(const QString& dir);
bool update(RecordingProject& project, const QJsonObject& recipe, const QString& savedPath);
// Protect the project currently open in the editor from automatic cleanup.
void setOpenProjectDir(const QString& dir);
std::unique_ptr<QLockFile> lockEditor(const QString& dir);
void setPendingDraft(const QString& dir, bool pending);
bool hasDraft(const RecordingProject& project);
enum class CleanupState { Disabled, Protected, UnknownDate, Retained, Due };
CleanupState cleanupState(const RecordingProject& project, int days, const QDateTime& now);
QList<RecordingProject> list(); // newest first
bool remove(const RecordingProject& project);
qint64 totalBytes();
// Removes readable, closed projects not changed for `days` (0 = never).
// Unreadable projects always require manual deletion; returns how many.
int removeOlderThan(int days, const QDateTime& now = QDateTime::currentDateTime());
// True when the path is inside the projects root (its files are a project's).
bool contains(const QString& path);

} // namespace RecordingProjects

} // namespace SnapTray
