#ifndef RECORDINGSESSION_H
#define RECORDINGSESSION_H

#include <QDateTime>
#include <QList>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace SnapTray {

/**
 * The manifest kept next to a recording's temp file
 * ("<video>.session.json") until the recording is saved or discarded.
 *
 * It lets SnapTray find recordings an earlier run left behind (crash, power
 * loss, killed process) and tells the startup cleanup which temp files are
 * still somebody's recording. Written atomically (write-and-rename).
 */
struct RecordingSessionInfo {
    static constexpr int kVersion = 1;

    enum class State {
        Recording,  // capture was running; the file may lack a normal finish
        Finished,   // encoder finished; waiting for preview/save
    };

    int version = kVersion;
    QString sessionId;
    State state = State::Recording;
    QString videoPath;
    QString format;          // "mp4", "gif", "webp"
    QSize frameSize;
    int frameRate = 0;
    bool audioRequired = false;
    bool cleanupPending = false; // durable discard intent; never offer recovery
    bool fragmented = false;  // a crash leaves a playable prefix
    // Recorded at the high-quality intermediate, so saving it unedited must
    // still meet the output quality. Unknown (older manifests) counts as true.
    bool intermediate = true;
    QDateTime startedAt;
    QDateTime updatedAt;
    qint64 recordedMs = 0;    // last known recorded duration
    // An area chosen before recording (#194): the preview's initial crop, in
    // video pixels. Empty = none (the whole recording).
    QRect initialCrop;
    bool audioCaptureInterrupted = false; // Some PCM was captured before startup failed.
    bool audioCaptureFailed = false; // An encoder may still write silent AAC packets.
};

namespace RecordingSession {

// Set once by the test bootstrap, before any manager scans for stale files.
inline QString& tempDirectoryOverrideForTests()
{
    static QString path;
    return path;
}

QString tempDirectory();

QString manifestPathFor(const QString& videoPath);
// QLockFile path held while this process owns the session.
QString lockPathFor(const QString& videoPath);

bool write(const RecordingSessionInfo& info, QString* error = nullptr);
// nullopt with `error` set for a missing, unreadable, corrupt or
// newer-schema manifest.
std::optional<RecordingSessionInfo> read(const QString& manifestPath, QString* error = nullptr);
void remove(const QString& videoPath);

// What a probe of the video found.
struct ProbeResult {
    bool decodable = false;
    qint64 durationMs = 0;
    bool hasAudio = false;
    // The file holds no reliable duration (a finished animation): use the
    // manifest's recorded duration.
    bool durationFromManifest = false;
    bool probeTimedOut = false;
    bool probeUnavailable = false;
};
using Probe = std::function<ProbeResult(const QString& videoPath)>;

// GIF and WebP recordings are finished animated images, written whole when
// the recording ends; MP4 is video.
bool isAnimatedFormat(const QString& videoPath);
// A finished animation: complete to its end (GIF trailer, WebP RIFF size)
// and its first frame decodes. Decoding every frame would be slow for a long
// recording; the duration comes from the manifest.
ProbeResult probeFinishedAnimation(const QString& path);
// The recovery check for any recording: animations as images (the video
// probe cannot open them on every platform), video through `videoProbe`.
ProbeResult probeForRecovery(const QString& path, const Probe& videoProbe);
// True while another live owner (this or another SnapTray) holds the session.
using IsActive = std::function<bool(const QString& videoPath)>;

struct Recoverable {
    RecordingSessionInfo info;
    QString manifestPath;
    bool decodable = false;      // a playable prefix exists
    qint64 durationMs = 0;       // what can actually be played
    bool audioMissing = false;   // audio was required but is not in the file
    bool complete = false;       // finished normally (Finished state)
    bool accessBlocked = false;  // could not acquire lock for reasons other than contention
    QString problem;             // why it cannot be recovered, if not
    bool probeTimedOut = false;
    bool probeUnavailable = false;
};

// Finds left-behind sessions in `directory`, holding each session lock while
// reading/probing/cleaning it. Held locks are skipped; other lock errors are
// reported as blocked entries. Cleanup-pending entries are returned unprobed.
// Cleanup-pending manifests remain discoverable even after the video is gone.
// Other manifests whose video is gone are removed (nothing left to recover);
// unreadable manifests are reported with a problem rather than deleted.
QList<Recoverable> scan(const QString& directory, const Probe& probe, const IsActive& isActive);

// True when `videoPath` still belongs to a session (pending recovery or
// active): temp cleanup must leave it alone.
bool hasSession(const QString& videoPath);

struct DiscardResult {
    bool complete = false;       // every owned path, including manifest, is gone
    bool intentPersisted = false; // deletion was authorized durably; recovery is no longer safe
    QStringList remainingPaths;  // paths still present after this attempt
    QStringList errors;          // per-path failure details, also logged
};
// Optional file operation for deterministic failure tests. Return false with
// an error when removal fails; already absent paths are handled by discard.
using RemoveFile = std::function<bool(const QString& path, QString* error)>;
// Caller holds the session lock. Persist discard intent before deleting the
// exact video and sidecar paths, then remove the manifest only on full success.
DiscardResult discard(const QString& videoPath, const RemoveFile& removeFile = {});

} // namespace RecordingSession
} // namespace SnapTray

#endif // RECORDINGSESSION_H
