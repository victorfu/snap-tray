#include "qml/FFmpegSetup.h"
#include "qml/VideoPlaybackItem.h"
#include <QQuickView>
#include <QQuickItem>
#include <QClipboard>
#include "IVideoEncoder.h"
#include <mutex>
#include "capture/X11CaptureEngine.h"
#include "encoding/EncodingWorker.h"
#include "RecordingManager.h"
#include "recording/CursorTimeline.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/FileSettingsManager.h"
#include "qml/SettingsBackend.h"
#include <QtQml/qqmlextensionplugin.h>
#include <QtTest>
#include <QElapsedTimer>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>
#include <QWindow>
#include <QPainter>
#include <QTimer>
#include "qml/QmlRecordingControlBar.h"
#include "qml/QmlRecordingBoundary.h"
#include "recording/RecordingSession.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

#include "video/IVideoTranscoder.h"

class TestLinuxRecordingPrototype : public QObject
{
    Q_OBJECT
private slots:
    void missingFFmpeg();
    void recoveryReplacesRecordingRequest();
    void previewLoadKeepsGuiResponsive();
    void previewReplacesPendingLoad();
    void captureFullScreen();
    void captureContinuesWhileGuiBlocked();
    void fractionalCaptureRoundsOutward()
    {
        if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1")
            QSKIP("Run through the isolated Xvfb wrapper");
        auto info = CaptureScreenInfo::fromScreen(QGuiApplication::primaryScreen());
        info.devicePixelRatio = 1.5;
        info.geometry.setSize(info.physicalGeometry.size() / info.devicePixelRatio);
        X11CaptureEngine engine;
        QVERIFY(engine.setRegion(QRect(info.geometry.topLeft() + QPoint(1, 1), QSize(100, 100)), info));
        QVERIFY(engine.start());
        QImage frame;
        // captureFrame() consumes the frame. QTRY_VERIFY rechecks after success.
        QVERIFY(QTest::qWaitFor([&] {
            frame = engine.captureFrame();
            return !frame.isNull();
        }));
        engine.stop();
        QCOMPARE(frame.size(), QSize(151, 151));
    }
    void benchmark4K();
    void mainRecordingFlowSavesSilentMp4();
    void mainRecordingFlowRequestsPreview();
    void chosenAreaQuickModeRecordsTheArea();
    void chosenAreaEditModeRecordsTheScreenAndCrops();
};

void TestLinuxRecordingPrototype::previewLoadKeepsGuiResponsive()
{
    QTemporaryDir dir;
    QFile script(dir.filePath("ffprobe"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    // Stall only the first load. Subsequent calls model a loader failure
    // that also prevents ffprobe -version from working.
    script.write("#!/bin/sh\nif [ ! -f \"$0.attempted\" ]; then\n"
                 "    : > \"$0.attempted\"\n    exec /bin/sleep 15\nfi\nexit 127\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8() + ':' + path);
    VideoPlaybackItem item;
    QSignalSpy errors(&item, &VideoPlaybackItem::errorOccurred);
    const auto file = QFINDTESTDATA("../Video/fixtures/edit-vfr.mp4");
    QVERIFY(!file.isEmpty());
    bool responsive = false;
    QTimer::singleShot(50, &item, [&] { responsive = errors.isEmpty(); });
    item.setSource(file);
    QTRY_VERIFY_WITH_TIMEOUT(!errors.isEmpty(), 8000);
    QVERIFY(errors.first().first().toString().contains("timed out"));
    QCOMPARE(errors.size(), 1);
    QVERIFY(!errors.first().first().toString().contains(file));
    QVERIFY(responsive);
    const auto unavailable = IVideoTranscoder::create()->probe(file);
    QVERIFY(unavailable.probeUnavailable);
    QVERIFY(!unavailable.probeTimedOut);
    qputenv("PATH", path);
    QSignalSpy loaded(&item, &VideoPlaybackItem::videoLoaded);
    item.setLooping(true);
    item.togglePlayPause();
    QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 1, 3000);
    QTRY_VERIFY(item.isPlaying());
    QCOMPARE(errors.size(), 1);
}

void TestLinuxRecordingPrototype::previewReplacesPendingLoad()
{
    const auto file = QFINDTESTDATA("../Video/fixtures/edit-vfr.mp4");
    QVERIFY(!file.isEmpty());
    VideoPlaybackItem item;
    QSignalSpy loaded(&item, &VideoPlaybackItem::videoLoaded);
    QSignalSpy errors(&item, &VideoPlaybackItem::errorOccurred);
    item.setSource(file + ".missing");
    item.setSource(file);
    item.setLooping(true);
    item.play(); // RecordingPreview requests playback during component completion.
    QTRY_COMPARE(loaded.size(), 1);
    QTRY_VERIFY(item.isPlaying());
    QVERIFY(item.duration() > 0);
    QVERIFY(!item.videoSize().isEmpty());
    QCOMPARE(errors.size(), 0);
    item.stop();
}

void TestLinuxRecordingPrototype::recoveryReplacesRecordingRequest()
{
    QTemporaryDir dir;
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    QObject recording, recovery;
    int starts = 0, scans = 0;
    using Setup = SnapTray::FFmpegSetup;
    QVERIFY(!Setup::ensure(&recording, SnapTray::FFmpegSetup::Action::Record, [&] { ++starts; }));
    QVERIFY(!Setup::ensure(&recovery, SnapTray::FFmpegSetup::Action::Recover, [&] { ++scans; }));
    auto* model = recovery.findChild<Setup*>();
    QVERIFY(model);
    QVERIFY(model->title().contains("check recordings"));
    qputenv("PATH", path);
    QVERIFY(model->retry());
    QTRY_COMPARE(scans, 1);
    QCOMPARE(starts, 0);
}

void TestLinuxRecordingPrototype::missingFFmpeg()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    qputenv("PATH", dir.path().toUtf8());
    QObject owner;
    int retries = 0;
    const auto action = [&] { ++retries; };
    QVERIFY(!SnapTray::FFmpegSetup::ensure(&owner, SnapTray::FFmpegSetup::Action::Record, action));
    QVERIFY(!SnapTray::FFmpegSetup::ensure(&owner, SnapTray::FFmpegSetup::Action::Record, action));
    QCOMPARE(owner.findChildren<SnapTray::FFmpegSetup*>().size(), 1);
    QQuickView* view = nullptr;
    for (auto* window : QGuiApplication::topLevelWindows()) {
        auto* candidate = qobject_cast<QQuickView*>(window);
        if (candidate && candidate->isVisible() && candidate->source().toString().endsWith("FFmpegSetupDialog.qml"))
            view = candidate;
    }
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    auto* root = view->rootObject();
    QVERIFY(root && root->height() > 0);
    auto* copy = root->findChild<QQuickItem*>("copyCommand");
    auto* retry = root->findChild<QQuickItem*>("retry");
    QVERIFY(copy && retry);
    auto inside = [root](QQuickItem* item) {
        return item->isVisible() && root->boundingRect().contains(item->mapRectToItem(root, item->boundingRect()));
    };
    QTRY_VERIFY(inside(copy) && inside(retry));
    QTRY_COMPARE(view->height(), qRound(root->height()));
    copy->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("sudo apt install ffmpeg"));
    retry->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(root->property("stillMissing").toBool());
    QTRY_VERIFY(inside(copy) && inside(retry));
    QTRY_COMPARE(view->height(), qRound(root->height()));
    QCOMPARE(retries, 0);
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!owner.findChild<SnapTray::FFmpegSetup*>());
    QCOMPARE(retries, 0);
    QVERIFY(!SnapTray::FFmpegSetup::ensure(&owner, SnapTray::FFmpegSetup::Action::Record, action));
    auto* model = owner.findChild<SnapTray::FFmpegSetup*>();
    QVERIFY(model);
    qputenv("PATH", path);
    QVERIFY(model->retry());
    QTRY_COMPARE(retries, 1);
    QVERIFY(SnapTray::FFmpegSetup::ensure(&owner, SnapTray::FFmpegSetup::Action::Record, action));
}

void TestLinuxRecordingPrototype::captureFullScreen()
{
    // CTest starts this test on its own Xvfb display. Do not capture a user's
    // desktop if the test is launched directly without that explicit marker.
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") {
        QSKIP("Run through CTest's isolated Xvfb wrapper.");
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QWidget scene;
    scene.setStyleSheet("background: #2060d0;");
    scene.showFullScreen();
    QVERIFY(QTest::qWaitForWindowExposed(&scene));
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QImage first = screen->grabWindow(0).toImage();
    QCOMPARE(first.size(), QSize(1920, 1080));
    const QString path = dir.filePath("screen.mp4");
    auto* encoder = IVideoEncoder::createNativeEncoder();
    QVERIFY(encoder);
    auto* worker = new EncodingWorker;
    worker->setVideoEncoder(encoder);
    QThread thread;
    auto cleanup = qScopeGuard([&] {
        if (thread.isRunning()) {
            worker->stop();
            thread.quit();
            thread.wait();
        } else {
            delete worker;
        }
    });
    QVERIFY2(encoder->start(path, first.size(), 30), qPrintable(encoder->lastError()));
    QSignalSpy errors(encoder, &IVideoEncoder::error);
    QSignalSpy finished(worker, &EncodingWorker::finished);
    worker->moveOwnedEncodersToThread(&thread);
    worker->moveToThread(&thread);
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    thread.start();
    QVERIFY(worker->start());
    QElapsedTimer elapsed;
    elapsed.start();
    QVERIFY(worker->enqueueFrame({first, 0}));
    int accepted = 1;
    for (int i = 1; i < 30; ++i) {
        QTest::qWait(33);
        scene.setStyleSheet(i % 2 ? "background: #2060d0;" : "background: #d06020;");
        QCoreApplication::processEvents();
        const qint64 timestamp = elapsed.elapsed();
        const QImage frame = screen->grabWindow(0).toImage();
        QVERIFY(!frame.isNull());
        if (worker->enqueueFrame({frame, timestamp})) {
            ++accepted;
        }
    }
    worker->requestFinish();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 20000);
    QCOMPARE(errors.count(), 0);
    QVERIFY(finished.at(0).at(0).toBool());
    QCOMPARE(worker->framesWritten(), accepted);
    const auto media = IVideoTranscoder::create()->probe(path);
    QVERIFY(media.valid);
    QVERIFY(!media.hasAudio);
    QCOMPARE(media.videoSize.width(), 1920);
    QCOMPARE(media.videoSize.height(), 1080);
    QVERIFY(media.durationMs >= 900);
}

void TestLinuxRecordingPrototype::mainRecordingFlowSavesSilentMp4()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") {
        QSKIP("Run through CTest's isolated Xvfb wrapper.");
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(false);
    settings.setAudioEnabled(false);
    settings.setOutputFormat(0);
    settings.setCountdownEnabled(false);
    settings.setFrameRate(30);
    auto& files = FileSettingsManager::instance();
    files.saveRecordingPath(dir.path());
    files.saveAutoSaveRecordings(true);
    SnapTray::SettingsBackend backend;
    QVERIFY(backend.recordingSupported());
    QVERIFY(!backend.recordingDirectMp4Only());
    QCOMPARE(backend.recordingOutputFormat(), 0);
    QVERIFY(!backend.recordingAudioEnabled());
    QVERIFY(!backend.recordingShowPreview());

    RecordingManager manager;
    QSignalSpy errors(&manager, &RecordingManager::recordingError);
    QSignalSpy started(&manager, &RecordingManager::recordingStarted);
    QSignalSpy stopped(&manager, &RecordingManager::recordingStopped);
    QSignalSpy preview(&manager, &RecordingManager::previewRequested);
    manager.startScreenRecording(QGuiApplication::primaryScreen());
    QTRY_VERIFY_WITH_TIMEOUT(started.count() == 1 || !errors.isEmpty(), 10000);
    QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
    QCOMPARE(started.count(), 1);
    QTRY_VERIFY(manager.m_frameCount.load() > 0);
    QVERIFY(manager.m_controlBar);
    bool visibleControls = false;
    for (auto* window : QGuiApplication::allWindows())
        if (window->winId() == manager.m_controlBar->winId()) visibleControls = window->isVisible();
    QVERIFY(!visibleControls);
    const auto beforeBusyUi = manager.m_frameCount.load();
    QThread::msleep(200); // Deliberately block GUI event delivery.
    QVERIFY(manager.m_frameCount.load() > beforeBusyUi);
    manager.pauseRecording();
    QCOMPARE(manager.state(), RecordingManager::State::Paused);
    const auto pausedFrames = manager.m_frameCount.load();
    QTest::qWait(100);
    QCOMPARE(manager.m_frameCount.load(), pausedFrames);
    manager.resumeRecording();
    QCOMPARE(manager.state(), RecordingManager::State::Recording);
    QTRY_VERIFY(manager.m_frameCount.load() > pausedFrames);
    manager.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(stopped.count() == 1 || !errors.isEmpty(), 20000);
    QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
    QCOMPARE(stopped.count(), 1);
    QCOMPARE(preview.count(), 0);
    QCOMPARE(manager.state(), RecordingManager::State::Idle);
    const QString path = stopped.first().first().toString();
    QVERIFY(path.startsWith(dir.path()));
    QVERIFY(path.endsWith(".mp4"));
    const auto media = IVideoTranscoder::create()->probe(path);
    QVERIFY(media.valid);
    QVERIFY(!media.hasAudio);
    QCOMPARE(media.videoCodec, QStringLiteral("h264"));
    QCOMPARE(media.videoSize.width(), 1920);
    QCOMPARE(media.videoSize.height(), 1080);
}

void TestLinuxRecordingPrototype::mainRecordingFlowRequestsPreview()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") QSKIP("Requires isolated display");
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(true); settings.setAudioEnabled(false); settings.setOutputFormat(0);
    settings.setCountdownEnabled(false); settings.setFrameRate(30);
    SnapTray::SettingsBackend backend;
    QVERIFY(backend.recordingShowPreview());
    RecordingManager manager;
    QSignalSpy errors(&manager, &RecordingManager::recordingError), started(&manager, &RecordingManager::recordingStarted), preview(&manager, &RecordingManager::previewRequested);
    manager.startScreenRecording(QGuiApplication::primaryScreen());
    QTRY_VERIFY_WITH_TIMEOUT(!started.isEmpty() || !errors.isEmpty(), 10000);
    QVERIFY(errors.isEmpty());
    QTRY_VERIFY(manager.m_frameCount.load() >= 2);
    manager.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isEmpty() || !errors.isEmpty(), 20000);
    QVERIFY(errors.isEmpty()); QCOMPARE(preview.count(), 1);
    QCOMPARE(manager.state(), RecordingManager::State::Previewing);
    const QString path = preview.first().first().toString();
    QVERIFY(QFileInfo::exists(path));
    // The real X11 pointer sidecar: complete, with shapes and clicks, in video pixels.
    const auto cursor = SnapTray::CursorTimelineSidecar::read(path);
    QVERIFY(cursor);
    QVERIFY(cursor->finished);
    QVERIFY(cursor->info.shapesAvailable);
    QVERIFY(cursor->info.clicksAvailable);
    QVERIFY(!cursor->info.cursorInVideo);
    QCOMPARE(cursor->info.frameSize, QGuiApplication::primaryScreen()->size());
    QVERIFY(!cursor->samples.empty());
    QVERIFY(cursor->samples.front().shapeId != 0);
    QVERIFY(cursor->shape(cursor->samples.front().shapeId));
    manager.cancelRecording();
    QFile::remove(path);
    SnapTray::CursorTimelineSidecar::remove(path);
}

// #194, quick mode: the chosen area is the recorded region, so the saved
// file is exactly that area.
void TestLinuxRecordingPrototype::chosenAreaQuickModeRecordsTheArea()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") QSKIP("Requires isolated display");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(false); settings.setAudioEnabled(false); settings.setOutputFormat(0);
    settings.setCountdownEnabled(false); settings.setFrameRate(30);
    auto& files = FileSettingsManager::instance();
    files.saveRecordingPath(dir.path());
    files.saveAutoSaveRecordings(true);
    RecordingManager manager;
    QSignalSpy errors(&manager, &RecordingManager::recordingError), started(&manager, &RecordingManager::recordingStarted),
        stopped(&manager, &RecordingManager::recordingStopped);
    // Odd sizes: the recorded region grows to even pixels, and the frame
    // goes around that region, never into it (PR #205 review).
    const QRect area(100, 60, 641, 361);
    manager.startScreenRecording(QGuiApplication::primaryScreen(), area);
    QTRY_VERIFY_WITH_TIMEOUT(!started.isEmpty() || !errors.isEmpty(), 10000);
    QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
    const QRect region = manager.m_recordingRegion;
    QVERIFY(region.contains(area));
    QCOMPARE(region.width() % 2, 0);
    QCOMPARE(region.height() % 2, 0);
    QVERIFY(manager.m_areaBoundary); // its frame, just outside the region
    QCOMPARE(manager.m_areaBoundary->region(), region);
    manager.pauseRecording();
    QCOMPARE(manager.m_areaBoundary->borderMode(), SnapTray::QmlRecordingBoundary::BorderMode::Paused);
    const auto pausedFrames = manager.m_frameCount.load();
    manager.resumeRecording();
    QTRY_VERIFY(manager.m_frameCount.load() > pausedFrames);
    manager.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(!stopped.isEmpty() || !errors.isEmpty(), 20000);
    QVERIFY(errors.isEmpty());
    QVERIFY(!manager.m_areaBoundary);
    QVERIFY(manager.previewInitialCrop().isEmpty());
    const QString path = stopped.first().first().toString();
    const auto media = IVideoTranscoder::create()->probe(path);
    QVERIFY(media.valid);
    QCOMPARE(media.videoSize.width(), region.width());
    QCOMPARE(media.videoSize.height(), region.height());
}

// #194, edit mode: the whole screen is recorded; the area is the preview's
// initial crop, in the manifest as well (recovery opens with it).
void TestLinuxRecordingPrototype::chosenAreaEditModeRecordsTheScreenAndCrops()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") QSKIP("Requires isolated display");
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(true); settings.setAudioEnabled(false); settings.setOutputFormat(0);
    settings.setCountdownEnabled(false); settings.setFrameRate(30);
    RecordingManager manager;
    QSignalSpy errors(&manager, &RecordingManager::recordingError), started(&manager, &RecordingManager::recordingStarted),
        preview(&manager, &RecordingManager::previewRequested);
    const QRect area(100, 60, 640, 360);
    manager.startScreenRecording(QGuiApplication::primaryScreen(), area);
    QTRY_VERIFY_WITH_TIMEOUT(!started.isEmpty() || !errors.isEmpty(), 10000);
    QVERIFY(errors.isEmpty());
    QCOMPARE(manager.m_recordingRegion, QGuiApplication::primaryScreen()->geometry());
    // X11 cannot leave a frame out of the full-screen capture: none is shown,
    // so a later crop change never reveals one (PR #205 review).
    QVERIFY(!manager.m_areaBoundary);
    QCOMPARE(manager.m_session.initialCrop, area); // 1x: video pixels = logical
    const auto manifest = SnapTray::RecordingSession::read(SnapTray::RecordingSession::manifestPathFor(manager.m_session.videoPath));
    QVERIFY(manifest);
    QCOMPARE(manifest->initialCrop, area);
    QTRY_VERIFY(manager.m_frameCount.load() >= 2);
    manager.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(!preview.isEmpty() || !errors.isEmpty(), 20000);
    QVERIFY(errors.isEmpty());
    QVERIFY(!manager.m_areaBoundary);
    QCOMPARE(manager.previewInitialCrop(), area);
    const QString path = preview.first().first().toString();
    const auto media = IVideoTranscoder::create()->probe(path);
    QVERIFY(media.valid);
    QCOMPARE(media.videoSize.width(), QGuiApplication::primaryScreen()->size().width());
    manager.cancelRecording();
    manager.onPreviewClosed(false);
    SnapTray::RecordingSession::discard(path);
}

void TestLinuxRecordingPrototype::captureContinuesWhileGuiBlocked()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") {
        QSKIP("Run through CTest's isolated Xvfb wrapper.");
    }
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    X11CaptureEngine engine;
    QVERIFY(engine.setRegion(screen->geometry(), screen));
    engine.setFrameRate(30);
    std::mutex mutex;
    QList<qint64> times;
    QList<quint64> sequences;
    // Frames arrive on the capture thread; nothing here needs the GUI thread.
    QObject::connect(&engine, &ICaptureEngine::frameCaptured, &engine,
                     [&](const SnapTray::CapturedFrame& frame) {
        std::lock_guard<std::mutex> lock(mutex);
        times.append(frame.sourceTimeNs);
        sequences.append(frame.sequence);
    }, Qt::DirectConnection);
    QVERIFY(engine.start());
    const qint64 blockStart = SnapTray::captureClockNowNs();
    QThread::msleep(600);  // the GUI thread is busy; no events are processed
    const qint64 blockEnd = SnapTray::captureClockNowNs();
    engine.stop();

    std::lock_guard<std::mutex> lock(mutex);
    QList<qint64> duringBlock;
    for (const qint64 t : times) {
        if (t >= blockStart && t <= blockEnd) duringBlock.append(t);
    }
    // Capture kept its cadence without the GUI: about 18 frames in 600 ms.
    QVERIFY2(duringBlock.size() >= 10, qPrintable(QString::number(duringBlock.size())));
    for (int i = 1; i < times.size(); ++i) {
        QVERIFY(times[i] > times[i - 1]);
        QCOMPARE(sequences[i], sequences[i - 1] + 1);
    }
    qint64 longestGap = 0;
    for (int i = 1; i < duringBlock.size(); ++i) {
        longestGap = qMax(longestGap, duringBlock[i] - duringBlock[i - 1]);
    }
    // No stall (four intervals or more) while the GUI was blocked.
    QVERIFY2(longestGap < 4 * 1000000000LL / 30, qPrintable(QString::number(longestGap / 1000000)));
}

void TestLinuxRecordingPrototype::benchmark4K()
{
    if (qEnvironmentVariable("SNAPTRAY_TEST_BENCHMARK_4K") != "1"
        || qEnvironmentVariable("SNAPTRAY_TEST_ISOLATED_X11") != "1") QSKIP("Opt-in isolated 4K benchmark");
    class Scene : public QWidget {
    public:
        QImage page;
        int offset = 0;
        Scene() : page(3840, 2160, QImage::Format_RGB32) {
            page.fill(QColor("#20232a"));
            QPainter painter(&page); painter.setPen(QColor("#cdd6f4"));
            painter.setFont(QFont("Sans", 16));
            for (int y = 25; y < 2160; y += 32)
                for (int x = 10; x < 3840; x += 480)
                    painter.drawText(x, y, QString("Recording benchmark %1: 0123456789").arg(y));
        }
        void paintEvent(QPaintEvent*) override {
            QPainter painter(this); painter.drawImage(rect(), page);
            painter.fillRect((offset++*17)%width(), 100, 160, 240, QColor("#4080e0"));
        }
    } scene;
    scene.showFullScreen(); QVERIFY(QTest::qWaitForWindowExposed(&scene));
    auto* screen = QGuiApplication::primaryScreen();
    QCOMPARE(screen->grabWindow(0).size(), QSize(3840,2160));
    QElapsedTimer baseline; baseline.start();
    for (int i=0;i<30;++i) QVERIFY(!screen->grabWindow(0).toImage().isNull());
    qInfo() << "4K synchronous Qt capture mean ms:" << baseline.elapsed()/30.0;
    QTimer animation; connect(&animation, &QTimer::timeout, &scene, QOverload<>::of(&QWidget::update)); animation.start(50);
    QTemporaryDir dir;
    auto& settings = RecordingSettingsManager::instance();
    settings.setShowPreview(false); settings.setAudioEnabled(false); settings.setOutputFormat(0);
    settings.setCountdownEnabled(false); settings.setFrameRate(30);
    auto& files = FileSettingsManager::instance(); files.saveRecordingPath(dir.path()); files.saveAutoSaveRecordings(true);
    RecordingManager manager;
    QSignalSpy errors(&manager, &RecordingManager::recordingError), started(&manager, &RecordingManager::recordingStarted), stopped(&manager, &RecordingManager::recordingStopped);
    manager.startScreenRecording(screen);
    QTRY_VERIFY_WITH_TIMEOUT(!started.isEmpty() || !errors.isEmpty(), 10000);
    QVERIFY(errors.isEmpty());
    // Exclude countdown/control hiding and codec startup from steady-state throughput.
    QTest::qWait(500);
    const auto initialFrames = manager.m_frameCount.load();
    QElapsedTimer elapsed; elapsed.start(); QTest::qWait(4000);
    const auto captureMs = elapsed.elapsed();
    const auto frames = manager.m_frameCount.load()-initialFrames;
    manager.stopRecording();
    QTRY_VERIFY_WITH_TIMEOUT(!stopped.isEmpty() || !errors.isEmpty(), 30000);
    QVERIFY(errors.isEmpty()); QVERIFY(!stopped.isEmpty()); QVERIFY(frames > 0);
    qInfo() << "4K moving-text scene (steady state):" << frames << "accepted frames in" << captureMs
            << "ms; observed fps" << frames*1000.0/captureMs;
}

QTEST_MAIN(TestLinuxRecordingPrototype)
#include "tst_LinuxRecordingPrototype.moc"
