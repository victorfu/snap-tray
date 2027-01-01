#include <QtTest>

#include <QFile>
#include <QTemporaryDir>

#include "qml/RecordingRecoveryViewModel.h"

#include <QLockFile>
#include <memory>
#include "recording/RecordingSession.h"
#include "recording/WindowTimelineSidecar.h"
#include "recording/CursorTimeline.h"
#include "recording/KeyTimeline.h"
#include "recording/AudioTracks.h"
#include "encoding/NativeGifEncoder.h"
#include "encoding/WebPAnimEncoder.h"
#include <QSignalSpy>

using SnapTray::RecordingSessionInfo;
namespace Session = SnapTray::RecordingSession;

namespace {

QString touch(const QString& path, const QByteArray& bytes = QByteArray("data"))
{
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.write(bytes);
    return path;
}

RecordingSessionInfo sessionFor(const QString& video)
{
    RecordingSessionInfo info;
    info.sessionId = QStringLiteral("id-1");
    info.videoPath = video;
    info.format = QStringLiteral("mp4");
    info.frameSize = QSize(1920, 1080);
    info.frameRate = 30;
    info.audioRequired = true;
    info.fragmented = true;
    info.startedAt = QDateTime::fromString(QStringLiteral("2026-11-01T10:00:00Z"), Qt::ISODate);
    info.updatedAt = info.startedAt.addSecs(90);
    info.recordedMs = 90000;
    return info;
}

} // namespace

class TestRecordingSession : public QObject
{
    Q_OBJECT

private slots:
    void manifestRoundTrip();
    void manifestKeepsTheChosenArea();
    void unreadableManifestsAreReported();
    void manifestCannotPointElsewhere();
    void scanTrustsTheFileNotTheManifest();
    void scanSkipsActiveAndDropsOrphans();
    void discardRemovesEverything();
    void failedDiscardKeepsRowAndSurvivesRestart();
    void discardFailures_data();
    void discardFailures();
    void discardRequiresDurableIntent();
    void scanHoldsTheSessionLock();
    void failedIntentKeepsRecoveryAvailable();
    void failedDiscardRetriesInSameModel();
    void discardRejectsSymlinkManifest();
    void scanReportsLockAccessFailure();
    void scanRechecksTheSessionLock();
    void recoveryTextsAreHonest();
    void discardRespectsTheSessionLock();
    void finishedAnimationsAreRecoverable();
};

void TestRecordingSession::manifestRoundTrip()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_1.mp4"));
    QVERIFY(Session::write(sessionFor(video)));
    QVERIFY(Session::hasSession(video));
    QString error;
    const auto read = Session::read(Session::manifestPathFor(video), &error);
    QVERIFY2(read.has_value(), qPrintable(error));
    QCOMPARE(read->sessionId, QStringLiteral("id-1"));
    QCOMPARE(read->videoPath, video);
    QCOMPARE(read->state, RecordingSessionInfo::State::Recording);
    QCOMPARE(read->frameSize, QSize(1920, 1080));
    QVERIFY(read->audioRequired);
    QVERIFY(read->fragmented);
    QVERIFY(read->intermediate);
    QCOMPARE(read->recordedMs, qint64(90000));
    QCOMPARE(read->startedAt, sessionFor(video).startedAt);

    // Rewrites replace the file whole (write-and-rename), never leaving a mix.
    auto finished = sessionFor(video);
    finished.state = RecordingSessionInfo::State::Finished;
    QVERIFY(Session::write(finished));
    QCOMPARE(Session::read(Session::manifestPathFor(video))->state, RecordingSessionInfo::State::Finished);
    // Recorded at the selected quality round-trips; a manifest from before
    // the field existed counts as intermediate (keeps the quality check).
    finished.intermediate = false;
    QVERIFY(Session::write(finished));
    QVERIFY(!Session::read(Session::manifestPathFor(video))->intermediate);
    touch(Session::manifestPathFor(video),
          R"({"version": 1, "video": "SnapTray_Recording_1.mp4", "state": "finished"})");
    QVERIFY(Session::read(Session::manifestPathFor(video))->intermediate);
    QVERIFY(!Session::read(Session::manifestPathFor(video))->cleanupPending);
    QVERIFY(QDir(dir.path()).entryList({QStringLiteral("*.tmp"), QStringLiteral("*~")}, QDir::Files).isEmpty());
}

void TestRecordingSession::unreadableManifestsAreReported()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_2.mp4"));
    QString error;
    QVERIFY(!Session::read(Session::manifestPathFor(video), &error));
    QVERIFY(!error.isEmpty());

    touch(Session::manifestPathFor(video), "{ not json");
    QVERIFY(!Session::read(Session::manifestPathFor(video), &error));
    QVERIFY(error.contains(QStringLiteral("corrupt")));

    // A manifest from a newer SnapTray is not guessed at.
    touch(Session::manifestPathFor(video),
          R"({"version": 99, "video": "SnapTray_Recording_2.mp4", "state": "recording"})");
    QVERIFY(!Session::read(Session::manifestPathFor(video), &error));
    QVERIFY(error.contains(QStringLiteral("version")));
}

void TestRecordingSession::manifestCannotPointElsewhere()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_3.mp4"));
    QString error;
    touch(Session::manifestPathFor(video),
          R"({"version": 1, "video": "../../etc/passwd", "state": "recording"})");
    QVERIFY(!Session::read(Session::manifestPathFor(video), &error));
    touch(Session::manifestPathFor(video),
          R"({"version": 1, "video": "SnapTray_Recording_other.mp4", "state": "recording"})");
    QVERIFY(!Session::read(Session::manifestPathFor(video), &error));
    QVERIFY(error.contains(QStringLiteral("does not match")));
}

void TestRecordingSession::scanTrustsTheFileNotTheManifest()
{
    QTemporaryDir dir;
    const QString playable = touch(dir.filePath(QStringLiteral("SnapTray_Recording_a.mp4")));
    const QString truncated = touch(dir.filePath(QStringLiteral("SnapTray_Recording_b.mp4")));
    const QString silent = touch(dir.filePath(QStringLiteral("SnapTray_Recording_c.mp4")));
    const QString slow = touch(dir.filePath(QStringLiteral("SnapTray_Recording_slow.mp4")));
    QVERIFY(Session::write(sessionFor(slow)));
    const QString unavailable = touch(dir.filePath(QStringLiteral("SnapTray_Recording_unchecked.mp4")));
    QVERIFY(Session::write(sessionFor(unavailable)));
    auto a = sessionFor(playable);
    a.state = RecordingSessionInfo::State::Finished;
    QVERIFY(Session::write(a));
    auto b = sessionFor(truncated);
    b.fragmented = false;  // a crash without fragments leaves nothing playable
    QVERIFY(Session::write(b));
    QVERIFY(Session::write(sessionFor(silent)));

    const auto probe = [&](const QString& path) {
        Session::ProbeResult result;
        if (path == playable) result = {true, 120000, true};
        if (path == silent) result = {true, 45000, false};
        if (path == slow) result.probeTimedOut = true;
        if (path == unavailable) result.probeUnavailable = true;
        return result;  // truncated: not decodable
    };
    const auto found = Session::scan(dir.path(), probe, {});
    QCOMPARE(found.size(), 5);
    // The encoder can supply an AAC stream even after capture failed.
    a.audioCaptureFailed = true;
    QVERIFY(Session::write(a));
    const auto rescanned = Session::scan(dir.path(), probe, {});
    QVERIFY(std::any_of(rescanned.begin(), rescanned.end(), [&](const auto& item) {
        return item.info.videoPath == playable && item.audioMissing;
    }));
    for (const auto& item : found) {
        if (item.info.videoPath == playable) {
            QVERIFY(item.decodable);
            QVERIFY(item.complete);
            QCOMPARE(item.durationMs, qint64(120000));
            QVERIFY(!item.audioMissing);
        } else if (item.info.videoPath == unavailable) {
            QVERIFY(item.probeUnavailable);
            QVERIFY(!item.decodable);
            QVERIFY(QFileInfo::exists(unavailable));
            QVERIFY(QFileInfo::exists(Session::manifestPathFor(unavailable)));
        } else if (item.info.videoPath == slow) {
            QVERIFY(!item.decodable);
            QVERIFY(item.probeTimedOut);
            QVERIFY(QFileInfo::exists(slow));
            QVERIFY(QFileInfo::exists(Session::manifestPathFor(slow)));
        } else if (item.info.videoPath == truncated) {
            QVERIFY(!item.probeTimedOut);
            QVERIFY(!item.decodable);
            QCOMPARE(item.durationMs, qint64(0));
            QVERIFY(item.problem.contains(QStringLiteral("not crash-safe")));
        } else {
            QVERIFY(item.decodable);
            QVERIFY(!item.complete);
            // Audio was required but is not there: it must say so.
            QVERIFY(item.audioMissing);
        }
    }
}

void TestRecordingSession::scanSkipsActiveAndDropsOrphans()
{
    QTemporaryDir dir;
    const QString active = touch(dir.filePath(QStringLiteral("SnapTray_Recording_live.mp4")));
    QVERIFY(Session::write(sessionFor(active)));
    const QString gone = dir.filePath(QStringLiteral("SnapTray_Recording_gone.mp4"));
    QVERIFY(Session::write(sessionFor(gone)));  // its video was saved or deleted
    const QString corrupt = touch(dir.filePath(QStringLiteral("SnapTray_Recording_bad.mp4")));
    touch(Session::manifestPathFor(corrupt), "garbage");

    const auto found = Session::scan(dir.path(), [](const QString&) { return Session::ProbeResult{true, 1000, true}; },
                                     [&](const QString& path) { return path == active; });
    QCOMPARE(found.size(), 1);
    // An unreadable manifest is shown (with its problem), not silently deleted.
    QCOMPARE(found.first().info.videoPath, corrupt);
    QVERIFY(!found.first().problem.isEmpty());
    QVERIFY(QFileInfo::exists(Session::manifestPathFor(corrupt)));
    // The active session is untouched; the orphan manifest is cleaned up.
    QVERIFY(Session::hasSession(active));
    QVERIFY(!Session::hasSession(gone));
}

void TestRecordingSession::discardRemovesEverything()
{
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_d.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    touch(SnapTray::WindowTimelineSidecar::pathFor(video));
    Session::discard(video);
    QVERIFY(!QFileInfo::exists(video));
    QVERIFY(!QFileInfo::exists(SnapTray::WindowTimelineSidecar::pathFor(video)));
    QVERIFY(!Session::hasSession(video));
}

void TestRecordingSession::failedDiscardKeepsRowAndSurvivesRestart()
{
    using VM = SnapTray::RecordingRecoveryViewModel;
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_failed.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    // A directory at a sidecar path deterministically makes QFile::remove fail.
    const QString blocked = SnapTray::WindowTimelineSidecar::pathFor(video);
    QVERIFY(QDir().mkpath(blocked));
    touch(blocked + QStringLiteral("/keep"));
    Session::Recoverable item;
    item.info = sessionFor(video);
    item.decodable = true;
    VM model;
    model.setRecoveries({item});
    QSignalSpy discarded(&model, &VM::discarded);
    QSignalSpy closed(&model, &VM::closeRequested);
    model.discard(0);
    QCOMPARE(model.count(), 1);
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);
    QVERIFY(!model.recordings().first().toMap().value(QStringLiteral("canRecover")).toBool());
    QVERIFY(model.recordings().first().toMap().value(QStringLiteral("status")).toString().contains(QStringLiteral("Discard failed")));
    QVERIFY(!QFileInfo::exists(video));
    QVERIFY(Session::hasSession(video));
    const auto restarted = Session::scan(dir.path(), {}, {});
    QCOMPARE(restarted.size(), 1);
    QVERIFY(!restarted.first().decodable);
    VM retry;
    retry.setRecoveries(restarted);
    QVERIFY(QDir(blocked).removeRecursively());
    QSignalSpy done(&retry, &VM::discarded);
    retry.discard(0);
    QCOMPARE(retry.count(), 0);
    QCOMPARE(done.count(), 1);
    QVERIFY(!Session::hasSession(video));
}

void TestRecordingSession::discardFailures_data()
{
    QTest::addColumn<int>("failedIndex");
    for (int i = 0; i < 7; ++i) {
        QTest::newRow(qPrintable(QString::number(i))) << i;
    }
}

void TestRecordingSession::discardFailures()
{
    QFETCH(int, failedIndex);
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_fault.mp4"));
    const QStringList paths{
        video, SnapTray::WindowTimelineSidecar::pathFor(video),
        SnapTray::CursorTimelineSidecar::pathFor(video), SnapTray::KeyTimelineSidecar::pathFor(video),
        SnapTray::AudioTracks::pathFor(video, SnapTray::AudioTracks::Track::Microphone),
        SnapTray::AudioTracks::pathFor(video, SnapTray::AudioTracks::Track::SystemAudio),
        Session::manifestPathFor(video)};
    for (const auto& path : paths) touch(path);
    QVERIFY(Session::write(sessionFor(video)));
    const QString output = touch(dir.filePath(QStringLiteral("saved.mp4")), "user output");
    const QString project = touch(dir.filePath(QStringLiteral("project.json")), "project");
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^RecordingSession: discard failed:.*"));
    const auto result = Session::discard(video, [&](const QString& path, QString* error) {
        if (path == paths[failedIndex]) {
            *error = QStringLiteral("injected removal failure");
            return false;
        }
        return QFile::remove(path);
    });
    QVERIFY(!result.complete);
    QVERIFY(result.remainingPaths.contains(paths[failedIndex]));
    QVERIFY(result.remainingPaths.contains(paths.last()));
    QVERIFY(!result.errors.isEmpty());
    QVERIFY(result.intentPersisted);
    for (int i = 0; i < paths.size() - 1; ++i) {
        QCOMPARE(QFileInfo::exists(paths[i]), i == failedIndex);
    }
    QVERIFY(Session::read(paths.last())->cleanupPending);
    const auto found = Session::scan(dir.path(), [](const QString&) {
        return Session::ProbeResult{true, 1000, true};
    }, {});
    QCOMPARE(found.size(), 1);
    QVERIFY(found.first().info.cleanupPending);
    QVERIFY(!found.first().decodable);
    QVERIFY(Session::scan(dir.path(), {}, [](const QString&) { return true; }).isEmpty());
    const auto retry = Session::discard(video);
    QVERIFY(retry.complete);
    QVERIFY(retry.remainingPaths.isEmpty());
    for (const auto& path : paths) QVERIFY(!QFileInfo::exists(path));
    QVERIFY(Session::discard(video).complete); // absent files are success
    QVERIFY(Session::scan(dir.path(), {}, {}).isEmpty());
    QFile saved(output);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), QByteArray("user output"));
    QFile savedProject(project);
    QVERIFY(savedProject.open(QIODevice::ReadOnly));
    QCOMPARE(savedProject.readAll(), QByteArray("project"));
}

void TestRecordingSession::discardRequiresDurableIntent()
{
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_intent.mp4")));
    const QString sidecar = touch(SnapTray::CursorTimelineSidecar::pathFor(video));
    // The intent cannot be committed over a directory: nothing may be deleted.
    QVERIFY(QDir().mkpath(Session::manifestPathFor(video)));
    const auto result = Session::discard(video);
    QVERIFY(!result.complete);
    QVERIFY(!result.errors.isEmpty());
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(QFileInfo::exists(sidecar));
}

void TestRecordingSession::failedIntentKeepsRecoveryAvailable()
{
    using VM = SnapTray::RecordingRecoveryViewModel;
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_intent_ui.mp4")));
    QVERIFY(QDir().mkpath(Session::manifestPathFor(video)));
    Session::Recoverable item;
    item.info = sessionFor(video);
    item.decodable = true;
    VM model;
    model.setRecoveries({item});
    QSignalSpy discarded(&model, &VM::discarded);
    QSignalSpy closed(&model, &VM::closeRequested);
    QSignalSpy recover(&model, &VM::recoverRequested);
    model.discard(0);
    QCOMPARE(model.count(), 1);
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(model.recordings().first().toMap().value(QStringLiteral("canRecover")).toBool());
    model.recover(0);
    QCOMPARE(recover.count(), 1);
    QVERIFY(QDir().rmdir(Session::manifestPathFor(video)));
    model.discard(0);
    QCOMPARE(model.count(), 0);
    QCOMPARE(discarded.count(), 1);
    QCOMPARE(closed.count(), 1);
}

void TestRecordingSession::failedDiscardRetriesInSameModel()
{
    using VM = SnapTray::RecordingRecoveryViewModel;
    QTemporaryDir dir;
    const QString first = touch(dir.filePath(QStringLiteral("SnapTray_Recording_first.mp4")));
    const QString second = touch(dir.filePath(QStringLiteral("SnapTray_Recording_second.mp4")));
    const QString blocked = SnapTray::WindowTimelineSidecar::pathFor(first);
    QVERIFY(QDir().mkpath(blocked));
    Session::Recoverable a;
    a.info = sessionFor(first);
    a.decodable = true;
    Session::Recoverable b;
    b.info = sessionFor(second);
    b.decodable = true;
    QVERIFY(Session::write(a.info));
    QVERIFY(Session::write(b.info));
    VM model;
    model.setRecoveries({a, b});
    QSignalSpy discarded(&model, &VM::discarded);
    QSignalSpy closed(&model, &VM::closeRequested);
    model.discard(0);
    QCOMPARE(model.count(), 2);
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);
    QVERIFY(model.recordings()[0].toMap().value(QStringLiteral("status")).toString().contains(QStringLiteral("Discard failed")));
    QVERIFY(model.recordings()[1].toMap().value(QStringLiteral("canRecover")).toBool());
    QVERIFY(QDir().rmdir(blocked));
    model.discard(0);
    QCOMPARE(model.count(), 1);
    QCOMPARE(discarded.count(), 1);
    QCOMPARE(closed.count(), 0);
    QVERIFY(!model.recordings()[0].toMap().value(QStringLiteral("status")).toString().contains(QStringLiteral("Discard failed")));
    model.discard(0);
    QCOMPARE(model.count(), 0);
    QCOMPARE(discarded.count(), 2);
    QCOMPARE(closed.count(), 1);
}

void TestRecordingSession::discardRejectsSymlinkManifest()
{
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_link.mp4")));
    const QString target = touch(dir.filePath(QStringLiteral("user-file.json")), "do not overwrite");
    if (!QFile::link(target, Session::manifestPathFor(video))
        || !QFileInfo(Session::manifestPathFor(video)).isSymLink()) {
        QSKIP("Symbolic links are unavailable in this environment");
    }
    const auto result = Session::discard(video);
    QVERIFY(!result.complete);
    QVERIFY(!result.intentPersisted);
    QFile file(target);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("do not overwrite"));
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(QFileInfo(Session::manifestPathFor(video)).isSymLink());
}

void TestRecordingSession::scanReportsLockAccessFailure()
{
#ifdef Q_OS_WIN
    QSKIP("POSIX directory permissions are required for this lock-error injection");
#else
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_access.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    const auto permissions = QFileInfo(dir.path()).permissions();
    const auto restore = qScopeGuard([&] { QFile::setPermissions(dir.path(), permissions); });
    QVERIFY(QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    QLockFile probe(Session::lockPathFor(video));
    QVERIFY(!probe.tryLock(0));
    QCOMPARE(probe.error(), QLockFile::PermissionError);
    bool probed = false;
    const auto found = Session::scan(dir.path(), [&](const QString&) {
        probed = true;
        return Session::ProbeResult{};
    }, {});
    QCOMPARE(found.size(), 1);
    QVERIFY(!probed);
    QVERIFY(!found.first().decodable);
    QVERIFY(!found.first().problem.isEmpty());
    QVERIFY(found.first().accessBlocked);
    QVERIFY(SnapTray::RecordingRecoveryViewModel::statusText(found.first()).contains(QStringLiteral("Cannot access")));
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(Session::hasSession(video));
#endif
}

void TestRecordingSession::scanHoldsTheSessionLock()
{
    using VM = SnapTray::RecordingRecoveryViewModel;
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_scan.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    Session::Recoverable item;
    item.info = sessionFor(video);
    VM model;
    model.setRecoveries({item});
    bool probed = false;
    const auto found = Session::scan(dir.path(), [&](const QString&) {
        probed = true;
        model.discard(0); // the scan owns this session until its snapshot is built
        return Session::ProbeResult{true, 1000, true};
    }, {});
    QVERIFY(probed);
    QCOMPARE(found.size(), 1);
    QCOMPARE(model.count(), 1);
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(Session::hasSession(video));
    model.discard(0); // scan released the lock
    QCOMPARE(model.count(), 0);
}

void TestRecordingSession::scanRechecksTheSessionLock()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_scan_race.mp4"));
    QVERIFY(Session::write(sessionFor(video)));
    QLockFile concurrent(Session::lockPathFor(video));
    concurrent.setStaleLockTime(0);
    bool locked = false;
    const auto found = Session::scan(dir.path(), {}, [&](const QString&) {
        // An owner acquires the lock just after the initial active check.
        locked = concurrent.tryLock(0);
        return false;
    });
    QVERIFY(locked);
    QVERIFY(found.isEmpty());
    QVERIFY(Session::hasSession(video)); // no orphan cleanup while owned
}

void TestRecordingSession::recoveryTextsAreHonest()
{
    using VM = SnapTray::RecordingRecoveryViewModel;
    Session::Recoverable item;
    item.decodable = false;
    QVERIFY(VM::statusText(item).contains(QStringLiteral("Cannot be recovered")));
    item.decodable = true;
    item.durationMs = 151000;
    QVERIFY(VM::statusText(item).contains(QStringLiteral("2:31")));
    QVERIFY(VM::statusText(item).contains(QStringLiteral("Interrupted")));
    item.complete = true;
    QVERIFY(VM::statusText(item).contains(QStringLiteral("Complete")));
    item.audioMissing = true;
    QVERIFY(VM::statusText(item).contains(QStringLiteral("audio is missing")));
    item.audioMissing = false;
    item.info.audioCaptureInterrupted = true;
    QVERIFY(VM::statusText(item).contains(QStringLiteral("audio recording stopped early")));
    QVERIFY(!VM::statusText(item).contains(QStringLiteral("audio is missing")));

    // The view model offers Recover only for playable recordings and
    // discards for real.
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_e.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    Session::Recoverable broken;
    broken.info = sessionFor(video);
    VM model;
    model.setRecoveries({broken});
    QCOMPARE(model.recordings().size(), 1);
    QVERIFY(!model.recordings().first().toMap().value(QStringLiteral("canRecover")).toBool());
    QSignalSpy recover(&model, &VM::recoverRequested);
    model.recover(0);
    QCOMPARE(recover.count(), 0);
    QSignalSpy closed(&model, &VM::closeRequested);
    model.discard(0);
    QVERIFY(!QFileInfo::exists(video));
    QCOMPARE(model.count(), 0);
    QCOMPARE(closed.count(), 1);
}

void TestRecordingSession::discardRespectsTheSessionLock()
{
    // PR #172 review: another SnapTray instance may hold the recording open
    // in its preview; a stale recovery row must not delete it from under it.
    using VM = SnapTray::RecordingRecoveryViewModel;
    QTemporaryDir dir;
    const QString video = touch(dir.filePath(QStringLiteral("SnapTray_Recording_l.mp4")));
    QVERIFY(Session::write(sessionFor(video)));
    Session::Recoverable item;
    item.info = sessionFor(video);
    item.decodable = true;
    VM model;
    model.setRecoveries({item});

    auto held = std::make_unique<QLockFile>(Session::lockPathFor(video));
    held->setStaleLockTime(0);
    QVERIFY(held->tryLock(0));
    QSignalSpy discarded(&model, &VM::discarded);
    model.discard(0);
    QVERIFY(QFileInfo::exists(video));
    QVERIFY(Session::hasSession(video));
    QCOMPARE(model.count(), 1);
    QCOMPARE(discarded.count(), 0);
    QVERIFY(model.recordings().first().toMap().value(QStringLiteral("busy")).toBool());

    held.reset();
    model.discard(0);
    QVERIFY(!QFileInfo::exists(video));
    QVERIFY(!QFileInfo::exists(Session::lockPathFor(video)));
    QCOMPARE(model.count(), 0);
    QCOMPARE(discarded.count(), 1);
}

void TestRecordingSession::finishedAnimationsAreRecoverable()
{
    // PR #172 review: with preview off, a GIF/WebP recording is finished
    // before its save dialog; a crash there leaves a complete animation that
    // the video probe (AVFoundation, Media Foundation) cannot open, so it was
    // offered only for Discard. Animations are checked as images.
    QTemporaryDir dir;
    QImage a(64, 48, QImage::Format_ARGB32);
    QImage b(64, 48, QImage::Format_ARGB32);
    a.fill(Qt::red);
    b.fill(Qt::blue);
    const QString gif = dir.filePath(QStringLiteral("SnapTray_Recording_g.gif"));
    {
        NativeGifEncoder encoder;
        QVERIFY(encoder.start(gif, a.size(), 10));
        for (int i = 0; i < 6; ++i) encoder.writeFrame(i % 2 ? a : b, i * 100);
        QSignalSpy finished(&encoder, &NativeGifEncoder::finished);
        encoder.finish();
        QTRY_COMPARE(finished.count(), 1);
    }
    const QString webp = dir.filePath(QStringLiteral("SnapTray_Recording_w.webp"));
    {
        WebPAnimationEncoder encoder;
        QVERIFY(encoder.start(webp, a.size(), 10));
        for (int i = 0; i < 6; ++i) encoder.writeFrame(i % 2 ? a : b, i * 100);
        QSignalSpy finished(&encoder, &WebPAnimationEncoder::finished);
        encoder.finish();
        QTRY_COMPARE(finished.count(), 1);
    }
    // The video probe cannot open either, as on macOS and Windows.
    const Session::Probe videoProbe = [](const QString&) { return Session::ProbeResult{}; };
    const auto probe = [&videoProbe](const QString& path) { return Session::probeForRecovery(path, videoProbe); };
    for (const QString& path : {gif, webp}) {
        QVERIFY2(QFileInfo(path).size() > 0, qPrintable(path));
        auto info = sessionFor(path);
        info.format = QFileInfo(path).suffix();
        info.state = RecordingSessionInfo::State::Finished;
        info.recordedMs = 600;
        QVERIFY(Session::write(info));
    }
    // A cut-off copy (a crash while it was written) is not offered.
    const QString cut = dir.filePath(QStringLiteral("SnapTray_Recording_c.gif"));
    {
        QFile source(gif);
        QVERIFY(source.open(QIODevice::ReadOnly));
        const QByteArray bytes = source.readAll();
        touch(cut, bytes.left(bytes.size() - 20));
        auto info = sessionFor(cut);
        info.format = QStringLiteral("gif");
        info.state = RecordingSessionInfo::State::Finished;
        info.recordedMs = 600;
        QVERIFY(Session::write(info));
    }
    const auto found = Session::scan(dir.path(), probe, {});
    QCOMPARE(found.size(), 3);
    for (const auto& item : found) {
        const bool truncated = item.info.videoPath == cut;
        QCOMPARE(item.decodable, !truncated);
        if (!truncated) {
            QVERIFY(item.complete);
            QCOMPARE(item.durationMs, qint64(600));
        }
    }
}

// #194: the area chosen before recording survives a crash, and a damaged
// value never becomes a crop outside the recording.
void TestRecordingSession::manifestKeepsTheChosenArea()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("SnapTray_Recording_area.mp4"));
    auto info = sessionFor(video);
    QVERIFY(Session::write(info));
    QVERIFY(Session::read(Session::manifestPathFor(video))->initialCrop.isEmpty()); // none by default
    info.initialCrop = QRect(200, 100, 1280, 720);
    QVERIFY(Session::write(info));
    QCOMPARE(Session::read(Session::manifestPathFor(video))->initialCrop, QRect(200, 100, 1280, 720));
    info.initialCrop = QRect(1000, 600, 1280, 720); // past the 1920x1080 frame
    QVERIFY(Session::write(info));
    QVERIFY(Session::read(Session::manifestPathFor(video))->initialCrop.isEmpty());
}

QTEST_MAIN(TestRecordingSession)
#include "tst_RecordingSession.moc"
