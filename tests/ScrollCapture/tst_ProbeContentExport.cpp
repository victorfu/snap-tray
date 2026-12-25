#include "ContentExport.h"
#include "scrollcapture/ScrollCaptureSession.h"
#include "InspectState.h"
#include "ProbeEventLoop.h"
#include <QTimer>

#include <QFile>
#include <QTemporaryDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QtTest>

using namespace snaptray::scrollcapture;
using namespace snaptray::scrollcapture::probe;

namespace {
QImage frame(int offset)
{
    QImage image(80, 180, QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const quint32 value = quint32(y + offset) * 2654435761U + quint32(x) * 40503U;
            image.setPixel(x, y, qRgb(value & 255, (value >> 8) & 255, (value >> 16) & 255));
        }
    }
    return image;
}

ContentRepeat moving(int offset = 0)
{
    ShiftEstimate dominant;
    dominant.status = ShiftEstimate::Status::Found;
    dominant.shift = 30;
    return validateContentRepeat(frame(offset), frame(offset + 30), FrameSettleDetector::Outcome::Settled,
                                 QStringLiteral("within_search_window"), true, dominant);
}

ContentRepeat still(FrameSettleDetector::Outcome outcome = FrameSettleDetector::Outcome::Settled)
{
    ShiftEstimate dominant;
    dominant.status = ShiftEstimate::Status::Found;
    return validateContentRepeat(frame(30), frame(30), outcome,
                                 QStringLiteral("within_search_window"), true, dominant);
}
}

class tst_ProbeContentExport : public QObject
{
    Q_OBJECT
private slots:
    void visibleChromeBlocksRotateWithoutGuessing();
    void chromeRangesRequireThreeIndependentMotions();
    void finderRowPlanKeepsNativeEndpoints();
    void anchoredSegmentRequiresLiveEnd();
    void automaticRequiresBothEndpoints();
    void restartRequiresOriginalDocumentAndPostChangeHeight();
    void textAnchorIsDiagnosticOnly();
    void adaptiveStepsRespectViewportAndPosition();
    void webProgressCanVetoButNeverAuthorizeExport();
    void safariRequiresIndependentEvidence();
    void overlayPlanningOnlyCapsVerifiedWebInput();
    void synchronizationRequiresIndependentPositionProgress();
    void syncCauseUsesUnconstrainedEstimateAndOffsetPresence();
    void activeSettleDeliversQueuedCancellation();
    void inspectLevelChangesAndReentrantMeasurement();
    void timedOutUnchangedRepeatRejectsExport();
    void settledNoMotionEndsSegment();
    void resumedMotionRejectsExport();
    void rejectionReasons_data();
    void rejectionReasons();
    void failedRepeatPreservesFirstReasonAndStaleFile();
    void captureBudgetBoundary();
    void savesAtomicallyAndReportsStage();
    void cancelledWriterCannotReplaceNewSessionOutput();
    void validatesDestinationBeforeCapture();
    void noMotionWithoutContentRejects();
    void rejectsInvalidCommandLine();
};

void tst_ProbeContentExport::webProgressCanVetoButNeverAuthorizeExport()
{
    ScrollAreaSnapshot start;
    start.diagnostics.insert("contentsRole", "AXWebArea");
    start.diagnostics.insert("contentsFrame", QJsonObject{{"height", 1230}});
    start.position.fraction = 0.2;
    auto end = start;
    ShiftEstimate visual;
    visual.status = ShiftEstimate::Status::Found;
    visual.shift = 144;
    // Wrong layer or delayed progress must stop before another wheel event.
    QCOMPARE(webPositionConflict(start, end, visual), QStringLiteral("web_progress_conflict"));
    end.position.fraction = 0.1;
    QCOMPARE(webPositionConflict(start, end, visual), QStringLiteral("web_progress_conflict"));
    end.position.fraction = 0.3;
    QVERIFY(webPositionConflict(start, end, visual).isEmpty());
    QCOMPARE(positionSyncUnavailableReason(true, start.position.offset.has_value(),
                                            end.position.offset.has_value(), visual),
             QStringLiteral("position_missing_offset_before"));
    start.bounds = end.bounds = QRect(10, 100, 890, 510);
    start.diagnostics.insert("contentsFrame", QJsonObject{{"height", 1230}, {"y", -44}});
    end.diagnostics.insert("contentsFrame", QJsonObject{{"height", 1230}, {"y", -116}});
    const auto status = [&] { return webPositionEvidence(start, end, visual, 2)["status"].toString(); };
    QCOMPARE(status(), QStringLiteral("consistent"));
    QVERIFY(!end.position.offset);
    ++visual.shift;
    QCOMPARE(status(), QStringLiteral("image_disagrees"));
    --visual.shift;
    end.position.fraction = 0.21;
    QCOMPARE(status(), QStringLiteral("fraction_disagrees"));
    end.position.fraction = 0.3;
    start.diagnostics.insert("contentsFrame", QJsonObject{{"height", 510}, {"y", 100}});
    end.diagnostics = start.diagnostics;
    QCOMPARE(status(), QStringLiteral("viewport_only"));
    end.diagnostics.insert("contentsFrame", QJsonObject{{"height", 1430}});
    QCOMPARE(webPositionConflict(start, end, visual), QStringLiteral("web_height_changed"));
    end.diagnostics.remove("contentsRole");
    QCOMPARE(webPositionConflict(start, end, visual), QStringLiteral("web_target_changed"));
    start.diagnostics = {};
    QVERIFY(webPositionConflict(start, end, visual).isEmpty());
}

void tst_ProbeContentExport::overlayPlanningOnlyCapsVerifiedWebInput()
{
    ScrollAreaSnapshot area;
    area.bounds = QRect(160, 145, 890, 620);
    area.availableLevels = 1;
    area.position.fraction = 0.0;
    area.position.sources << "AXVerticalScrollBar.AXValue";
    area.diagnostics.insert("bundleIdentifier", "com.apple.Safari");
    area.diagnostics.insert("contentsRole", "AXWebArea");
    area.diagnostics.insert("contentsFrame", QJsonObject{{"x",160},{"y",145},{"width",890},{"height",5964}});
    area.diagnostics.insert("scrollBarFrame", QJsonObject{{"height",613},{"width",17}});
    QVERIFY(!safariOverlayStepLimit(area, 128));
    auto verified = safariCandidate(area);
    QCOMPARE(safariOverlayStepLimit(verified, 128).value_or(0), 50);
    QVERIFY(!safariOverlayStepLimit(verified, 100));
    verified.diagnostics.remove("scrollBarFrame");
    QVERIFY(!safariOverlayStepLimit(verified, 128));
    QVERIFY(!area.position.offset);
}

void tst_ProbeContentExport::safariRequiresIndependentEvidence()
{
    const auto raw = [](int offset) {
        ScrollAreaSnapshot area;
        area.availableLevels = 1;
        area.bounds = QRect(10, 100, 80, 180);
        area.position.fraction = offset / 60.0;
        area.position.atTop = offset == 0;
        area.position.atBottom = offset == 60;
        area.position.sources << "AXVerticalScrollBar.AXValue";
        area.diagnostics.insert("bundleIdentifier", "com.apple.Safari");
        area.diagnostics.insert("contentsRole", "AXWebArea");
        area.diagnostics.insert("contentsFrame", QJsonObject{
            {"x", 10}, {"y", 100 - offset}, {"width", 80}, {"height", 240}});
        area.diagnostics.insert("scrollBarFrame", QJsonObject{{"y", 190}});
        return area;
    };
    const auto top = safariCandidate(raw(0));
    const auto mid = safariCandidate(raw(30));
    const auto end = safariCandidate(raw(60));
    QVERIFY(!raw(0).position.offset);
    QCOMPARE(mid.position.offset.value(), 30.0);
    AutoScrollSession normal;
    QCOMPARE(normal.nextAmount(top), 0);
    auto wrong = raw(0);
    wrong.diagnostics.insert("bundleIdentifier", "com.google.Chrome");
    QVERIFY(!safariCandidate(wrong).position.offset);
    wrong = raw(0);
    wrong.availableLevels = 2;
    QVERIFY(!safariCandidate(wrong).position.offset);
    wrong = raw(0);
    wrong.diagnostics.insert("contentsFrame", QJsonObject{{"x",10},{"y",100},{"width",80},{"height",180}});
    QVERIFY(!safariCandidate(wrong).position.offset);
    wrong = raw(30);
    wrong.position.fraction = 0;
    QVERIFY(!safariCandidate(wrong).position.offset);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("web.png");
    const auto finish = [&](AutoScrollSession& session) {
        return session.finish(path, [] { return false; }, [&] { return end; },
                              [](const QRect&) { return frame(60); });
    };
    AutoScrollSession biased(true);
    QVERIFY(biased.nextAmount(top));
    wrong = raw(30);
    wrong.position.fraction = 0.7;
    biased.accept(moving(), safariCandidate(wrong), 1);
    QCOMPARE(finish(biased)["reason"].toString(), QStringLiteral("web_position_unverified"));
    QVERIFY(!QFile::exists(path));

    // A moving glyph next to a fixed border is invisible to the whole
    // strip hash. The web export must not cut off even that single column.
    const auto clipped = [](int offset) {
        auto image = frame(offset);
        for (int y = 0; y < image.height(); ++y) {
            image.setPixel(0, y, qRgb(y, 0, 0));
            image.setPixel(2, y, qRgb(0, y, 0));
        }
        return image;
    };
    AutoScrollSession cropped(true);
    QVERIFY(cropped.nextAmount(top));
    cropped.accept({ScrollContentPair{clipped(0), clipped(30), 30}, {}, false}, mid, 1);
    QVERIFY(cropped.stopped());
    QCOMPARE(cropped.nextAmount(mid), 0);
    const auto rejection = finish(cropped);
    QCOMPARE(rejection["reason"].toString(), QStringLiteral("web_content_outside_crop"));
    QCOMPARE(rejection["acceptedPairs"].toInt(), 1);
    QCOMPARE(rejection["totalShiftPx"].toInt(), 30);
    QVERIFY(!QFile::exists(path));

    AutoScrollSession session(true);
    QVERIFY(session.nextAmount(top));
    session.accept(moving(), mid, 1);
    QVERIFY(session.nextAmount(mid));
    session.accept(moving(30), end, 1);
    QVERIFY(finish(session)["complete"].toBool());
    QCOMPARE(QImage(path).size(), QSize(80, 240));
}

void tst_ProbeContentExport::synchronizationRequiresIndependentPositionProgress()
{
    QVERIFY(positionSupportsShift(139.0, 84, 64));
    QVERIFY(!positionSupportsShift(0.0, 48, 64));
    QVERIFY(!positionSupportsShift(-1.0, 48, 64));
    QVERIFY(!positionSupportsShift(20.0, 0, 64));
    QVERIFY(positionSupportsShift(0.1, 0, 64));
    QVERIFY(!positionSupportsShift(150.0, 84, 64));
    QVERIFY(positionSupportsShift(-50.0, -48, 64));
}

void tst_ProbeContentExport::syncCauseUsesUnconstrainedEstimateAndOffsetPresence()
{
    ShiftEstimate visual;
    visual.status = ShiftEstimate::Status::Ambiguous;
    ShiftEstimate constrained;
    constrained.status = ShiftEstimate::Status::Found;
    constrained.shift = 30;
    const auto reason = positionSyncUnavailableReason(true, true, true, visual);
    const auto result = validateContentRepeat(frame(0), frame(30), FrameSettleDetector::Outcome::Settled,
        QStringLiteral("not_available"), true, constrained, reason);
    QCOMPARE(result.error, QStringLiteral("visual_shift_ambiguous"));
    QVERIFY(!result.pair);
    for (bool beforePresent : {false, true}) {
        const auto missing = positionSyncUnavailableReason(true, beforePresent, false, visual);
        const auto rejected = validateContentRepeat(frame(0), frame(30), FrameSettleDetector::Outcome::Settled,
            QStringLiteral("not_available"), true, visual, missing);
        QCOMPARE(rejected.error, beforePresent ? QStringLiteral("position_missing_offset_after")
                                              : QStringLiteral("position_missing_offset_before"));
        QVERIFY(!rejected.pair);
    }
}

void tst_ProbeContentExport::activeSettleDeliversQueuedCancellation()
{
    FrameSettleDetector::Config config;
    config.timeoutMs = 5000;
    FrameSettleDetector detector(config);
    detector.start(frame(0));
    bool stopped = false;
    int captures = 0;
    QObject context;
    const auto result = settleFrames(detector, [&] {
        ++captures;
        // A stop shortcut delivered while a frame is being captured.
        QTimer::singleShot(0, &context, [&] { stopped = true; });
        return frame(captures * 30);
    }, [&] { return captures * 100; }, [&] { return stopped; });
    QCOMPARE(result, SettleLoopResult::Cancelled);
    QVERIFY(stopped);
    QCOMPARE(captures, 1);
    QCOMPARE(detector.result().outcome, FrameSettleDetector::Outcome::Pending);

    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("cancelled.png"));
    ContentExportSession session;
    session.add(0, moving());
    QCOMPARE(session.finish(path, stopped).value("status").toString(), QStringLiteral("rejected"));
    QVERIFY(!QFile::exists(path));
}

void tst_ProbeContentExport::inspectLevelChangesAndReentrantMeasurement()
{
    InspectState state(1);
    QVERIFY(!state.beginMeasurement());
    state.updateLevels(0);
    QCOMPARE(state.level(), 1); // Hovering a non-scrollable gap must preserve --level.
    QCOMPARE(QByteArray(state.ignoredReason()), QByteArray("no scroll area"));
    state.updateLevels(3);
    QCOMPARE(state.level(), 1);
    state.cycle(1);
    QCOMPARE(state.level(), 2);
    state.cycle(1);
    QCOMPARE(state.level(), 0);
    state.cycle(-1);
    QCOMPARE(state.level(), 2);
    QVERIFY(state.beginMeasurement());
    QCOMPARE(QByteArray(state.ignoredReason()), QByteArray("measurement pending or running"));
    QVERIFY(!state.beginMeasurement()); // processEvents must not start a second capture.
    state.cycle(-1);
    QCOMPARE(state.level(), 2);
    state.endMeasurement();
    QVERIFY(state.ignoredReason() == nullptr);
    state.updateLevels(0);
    QCOMPARE(state.level(), 2);
    state.updateLevels(1); // Moving from a nested div to a plain document resets level.
    QCOMPARE(state.level(), 0);
    state.updateLevels(0);
    QVERIFY(!state.beginMeasurement());
}

void tst_ProbeContentExport::timedOutUnchangedRepeatRejectsExport()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("content.png"));
    FrameSettleDetector::Config config;
    config.timeoutMs = 200; // Less than the 300 ms no-motion grace period.
    FrameSettleDetector detector(config);
    const QImage unchanged = frame(30);
    detector.start(unchanged);
    for (int t = 25; t <= 200; t += 25) detector.addFrame(unchanged, t);
    QCOMPARE(detector.result().outcome, FrameSettleDetector::Outcome::TimedOut);
    QCOMPARE(detector.lastFrame(), unchanged);
    const auto repeat = still(detector.result().outcome);
    QVERIFY(!repeat.noMotion);
    ContentExportSession session;
    session.add(0, moving());
    session.add(1, repeat);
    const auto result = session.finish(path);
    QCOMPARE(result.value("status").toString(), QStringLiteral("rejected"));
    QCOMPARE(result.value("reason").toString(), QStringLiteral("settle_timed_out"));
    QCOMPARE(result.value("repeatIndex").toInt(), 1);
    QVERIFY(!result.contains("endedAtNoMotionRepeat"));
    QVERIFY(!QFile::exists(path));
}

void tst_ProbeContentExport::settledNoMotionEndsSegment()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ContentExportSession session;
    session.add(0, moving());
    session.add(1, still());
    session.add(2, still());
    const QString path = directory.filePath(QStringLiteral("content.png"));
    const auto result = session.finish(path);
    QCOMPARE(result.value("status").toString(), QStringLiteral("exported"));
    QCOMPARE(result.value("endedAtNoMotionRepeat").toInt(), 1);
    QCOMPARE(QImage(path).size(), QSize(80, 210));
    QCOMPARE(QImage(path).copy(0, 30, 80, 180), frame(30));
}

void tst_ProbeContentExport::resumedMotionRejectsExport()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ContentExportSession session;
    session.add(0, moving());
    session.add(1, still());
    session.add(2, moving(30));
    const auto result = session.finish(directory.filePath(QStringLiteral("content.png")));
    QCOMPARE(result.value("reason").toString(), QStringLiteral("motion_after_no_motion_repeat"));
    QCOMPARE(result.value("repeatIndex").toInt(), 2);
}

void tst_ProbeContentExport::rejectionReasons_data()
{
    QTest::addColumn<QString>("sync");
    QTest::addColumn<bool>("sameBounds");
    QTest::addColumn<int>("status");
    QTest::addColumn<int>("shift");
    QTest::addColumn<QString>("reason");
    const int found = int(ShiftEstimate::Status::Found);
    for (const QString& sync : {QStringLiteral("timed_out"), QStringLiteral("frame_changed"),
                               QStringLiteral("position_missing"), QStringLiteral("not_available")}) {
        QTest::newRow(qPrintable(sync)) << sync << true << found << 30 << QStringLiteral("position_sync_") + sync;
    }
    QTest::newRow("bounds") << QStringLiteral("within_search_window") << false << found << 30 << QStringLiteral("geometry_changed");
    QTest::newRow("timeout-before-ambiguous") << QStringLiteral("timed_out") << true
        << int(ShiftEstimate::Status::Ambiguous) << 30 << QStringLiteral("position_sync_timed_out");
    for (auto status : {ShiftEstimate::Status::NotFound, ShiftEstimate::Status::Ambiguous,
                        ShiftEstimate::Status::InsufficientDetail}) {
        QTest::newRow(qPrintable(QStringLiteral("unsynchronized-no-cause-") + QLatin1String(shiftEstimateStatusName(status))))
            << QStringLiteral("not_available") << true << int(status) << 30
            << QStringLiteral("position_sync_not_available");
        QTest::newRow(shiftEstimateStatusName(status)) << QStringLiteral("within_search_window") << true
            << int(status) << 30 << QStringLiteral("dominant_shift_") + QLatin1String(shiftEstimateStatusName(status));
    }
    QTest::newRow("reverse") << QStringLiteral("within_search_window") << true << found << -30 << QStringLiteral("non_positive_shift");
    QTest::newRow("zero-but-changed") << QStringLiteral("within_search_window") << true << found << 0 << QStringLiteral("non_positive_shift");
    QTest::newRow("half-viewport") << QStringLiteral("within_search_window") << true << found << 90 << QStringLiteral("shift_too_large");
}

void tst_ProbeContentExport::rejectionReasons()
{
    QFETCH(QString, sync);
    QFETCH(bool, sameBounds);
    QFETCH(int, status);
    QFETCH(int, shift);
    QFETCH(QString, reason);
    ShiftEstimate dominant;
    dominant.status = ShiftEstimate::Status(status);
    dominant.shift = shift;
    const auto repeat = validateContentRepeat(frame(0), frame(30), FrameSettleDetector::Outcome::Settled,
                                               sync, sameBounds, dominant);
    QCOMPARE(repeat.error, reason);
    QVERIFY(!repeat.pair);
    QVERIFY(!repeat.noMotion);
    // A stale/unsynchronized or moved viewport cannot bypass checks by being unchanged.
    if (!sameBounds || sync != QLatin1String("within_search_window")) {
        const auto unchanged = validateContentRepeat(frame(0), frame(0), FrameSettleDetector::Outcome::Settled,
                                                      sync, sameBounds, dominant);
        QCOMPARE(unchanged.error, reason);
        QVERIFY(!unchanged.noMotion);
    }
}

void tst_ProbeContentExport::failedRepeatPreservesFirstReasonAndStaleFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("content.png"));
    QFile old(path);
    QVERIFY(old.open(QIODevice::WriteOnly));
    old.write("previous image");
    old.close();
    ContentExportSession session;
    session.add(0, moving());
    session.add(1, {std::nullopt, QStringLiteral("injection_failed"), false});
    session.add(2, {std::nullopt, QStringLiteral("capture_failed"), false});
    const auto result = session.finish(path);
    QCOMPARE(result.value("reason").toString(), QStringLiteral("injection_failed"));
    QCOMPARE(result.value("repeatIndex").toInt(), 1);
    QVERIFY(result.value("staleFileAtPath").toBool());
    QVERIFY(old.open(QIODevice::ReadOnly));
    QCOMPARE(old.readAll(), QByteArray("previous image"));
    QCOMPARE(session.finish(path, true).value("reason").toString(), QStringLiteral("interrupted"));
}

void tst_ProbeContentExport::captureBudgetBoundary()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    constexpr qint64 pixels = 80 * 180 * 2;
    ContentExportSession exact(pixels);
    exact.add(0, moving());
    QCOMPARE(exact.finish(directory.filePath("exact.png")).value("status").toString(), QStringLiteral("exported"));
    ContentExportSession tooSmall(pixels - 1);
    tooSmall.add(0, moving());
    const auto result = tooSmall.finish(directory.filePath("small.png"));
    QCOMPARE(result.value("reason").toString(), QStringLiteral("capture_budget_exceeded"));
    QCOMPARE(result.value("repeatIndex").toInt(), 0);
}

void tst_ProbeContentExport::cancelledWriterCannotReplaceNewSessionOutput()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("result.png");
    ScrollCaptureSession session;
    const auto old = session.start(1, 1, false);
    QVERIFY(session.beginFinalization(old));
    QVERIFY(old.cancel());
    const auto current = session.start(1, 1, false);
    QVERIFY(session.beginFinalization(current));
    QVERIFY(saveContentImage(frame(30), path, {}, [&] { return current.beginCommit(); }).ok());
    QVERIFY(session.finish(current, true));
    const auto late = saveContentImage(frame(0), path, {}, [&] { return old.beginCommit(); });
    QCOMPARE(late.stage, QStringLiteral("interrupted"));
    QCOMPARE(QImage(path), frame(30));
}

void tst_ProbeContentExport::savesAtomicallyAndReportsStage()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("content.png");
    QVERIFY(saveContentImage(frame(0), path).ok());
    const auto encodeFailure = saveContentImage({}, path);
    QCOMPARE(encodeFailure.stage, QStringLiteral("encode"));
    QVERIFY(!encodeFailure.detail.isEmpty());
    QCOMPARE(QImage(path), frame(0));
    ContentExportSession session;
    session.add(0, moving());
    const auto failure = session.finish(directory.filePath("missing/content.png"));
    QCOMPARE(failure.value("reason").toString(), QStringLiteral("save_failed"));
    QCOMPARE(failure.value("stage").toString(), QStringLiteral("open"));
    QVERIFY(!failure.value("detail").toString().isEmpty());
}

void tst_ProbeContentExport::validatesDestinationBeforeCapture()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath("content.png");
    QVERIFY(contentOutputPathError(path).isEmpty());
    QVERIFY(!QFile::exists(path));
    QVERIFY(!contentOutputPathError(directory.path()).isEmpty());
    QVERIFY(!contentOutputPathError(directory.filePath("missing/content.png")).isEmpty());
}

void tst_ProbeContentExport::noMotionWithoutContentRejects()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ContentExportSession session;
    session.add(0, still());
    const auto result = session.finish(directory.filePath("content.png"));
    QCOMPARE(result.value("reason").toString(), QStringLiteral("no_scroll_motion"));
    QCOMPARE(result.value("repeatIndex").toInt(), 0);
}

void tst_ProbeContentExport::rejectsInvalidCommandLine()
{
#if defined(Q_OS_WIN)
    const QString method = QStringLiteral("wheel-delta");
#elif defined(Q_OS_MACOS)
    const QString method = QStringLiteral("wheel-pixels");
#else
    QSKIP("The probe has no scroll injection method on this platform");
    const QString method;
#endif
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
#ifdef Q_OS_MACOS
    const QString png = directory.filePath("capture.png");
    for (const auto& extra : {QStringList{"--amount", "38"}, QStringList{"--repeats", "129"},
                              QStringList{"--restart-at-top"}, QStringList{"--chrome-visible"},
                              QStringList{"--frames-dir", QStringLiteral(SCROLL_PROBE_EXECUTABLE)},
                              QStringList{"--output", png}, QStringList{"--scroll", method}}) {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM", "offscreen");
        process.setProcessEnvironment(environment);
        process.start(QStringLiteral(SCROLL_PROBE_EXECUTABLE),
                      QStringList{"measure", "--auto-capture", "--content-output", png} + extra);
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 2);
        QVERIFY(!QFile::exists(png));
    }
#endif
    QProcess badFrames;
    auto badEnvironment = QProcessEnvironment::systemEnvironment();
    badEnvironment.insert("QT_QPA_PLATFORM", "offscreen");
    badFrames.setProcessEnvironment(badEnvironment);
    badFrames.start(QStringLiteral(SCROLL_PROBE_EXECUTABLE),
                    {"measure", "--scroll", method, "--frames-dir", QStringLiteral(SCROLL_PROBE_EXECUTABLE)});
    QVERIFY(badFrames.waitForFinished(10000));
    QCOMPARE(badFrames.exitCode(), 2);
    QVERIFY(badFrames.readAllStandardError().contains("--frames-dir must name a directory"));
    for (const QString& amount : {QStringLiteral("-30"), QStringLiteral("0")}) {
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
        process.setProcessEnvironment(environment);
        process.start(QStringLiteral(SCROLL_PROBE_EXECUTABLE), {QStringLiteral("measure"),
            QStringLiteral("--scroll"), method, QStringLiteral("--amount"), amount,
            QStringLiteral("--content-output"), directory.filePath("content.png")});
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), 2);
        QVERIFY2(process.readAllStandardError().contains("positive --amount"), qPrintable(process.errorString()));
        QVERIFY(!QFile::exists(directory.filePath("content.png")));
    }
}

void tst_ProbeContentExport::adaptiveStepsRespectViewportAndPosition()
{
    const auto start = [](int height, double distance, const QString& role = QStringLiteral("AXGroup")) {
        ScrollAreaSnapshot area;
        area.bounds = QRect(0, 0, 80, height);
        area.diagnostics.insert("contentsRole", role);
        area.position.sources << "AXContents" << "AXVerticalScrollBar.AXValue";
        area.position.offset = 0;
        area.position.contentHeight = height + distance;
        area.position.fraction = 0;
        area.position.atTop = true;
        area.position.atBottom = false;
        return area;
    };
    QCOMPARE(AutoScrollSession().nextAmount(start(600, 900)), 64);
    QCOMPARE(AutoScrollSession().nextAmount(start(600, 900), true), 128);
    QCOMPARE(AutoScrollSession().nextAmount(start(600, 900, "AXOutline"), true), 38);
    QCOMPARE(AutoScrollSession().nextAmount(start(180, 900), true), 60);
    QCOMPARE(AutoScrollSession().nextAmount(start(600, 143), true), 143);
    QCOMPARE(AutoScrollSession().nextAmount(start(384, 143), true), 128);
    QCOMPARE(AutoScrollSession().nextAmount(start(600, 70.5), true), 71);
    AutoScrollSession session;
    auto area = start(600, 198);
    QCOMPARE(session.nextAmount(area, true), 128);
    area.position.atTop = false;
    area.position.offset = 128;
    area.position.fraction = 128.0 / 198;
    const auto doc = frame(0).scaled(80, 728);
    const auto first = doc.copy(0, 0, 80, 600);
    const auto second = doc.copy(0, 128, 80, 600);
    session.accept({ScrollContentPair{first, second, 128}, {}, false}, area, 1);
    QCOMPARE(session.nextAmount(area, true), 70);
}

void tst_ProbeContentExport::automaticRequiresBothEndpoints()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("complete.png");
    const auto area = [](int y) {
        ScrollAreaSnapshot snapshot;
        snapshot.bounds = QRect(0, 0, 80, 180);
        snapshot.position.sources << "AXContents" << "AXVerticalScrollBar.AXValue";
        snapshot.position.contentHeight = 240;
        snapshot.position.offset = y;
        snapshot.position.fraction = y / 60.0;
        snapshot.position.atTop = y == 0;
        snapshot.position.atBottom = y == 60;
        return snapshot;
    };
    const auto end = [&] { return area(60); };
    const auto capture = [](const QRect&) { return frame(60); };
    const auto running = [] { return false; };
    AutoScrollSession session;
    QCOMPARE(session.nextAmount(area(0)), 60);
    session.accept(moving(0), area(30), 1);
    QCOMPARE(session.finish(path, running, end, capture)["reason"].toString(), QStringLiteral("repeat_limit_before_bottom"));
    QVERIFY(!QFile::exists(path));
    QCOMPARE(session.nextAmount(area(30)), 60);
    session.accept(moving(30), area(60), 1);
    QVERIFY(session.stopped());
    QCOMPARE(session.finish(path, running, [&] { return area(30); }, capture)["reason"].toString(),
             QStringLiteral("endpoint_changed"));
    QVERIFY(!QFile::exists(path));
    QCOMPARE(session.finish(path, running, end, [](const QRect&) { return frame(59); })["reason"].toString(),
             QStringLiteral("endpoint_image_changed"));
    QVERIFY(!QFile::exists(path));
    QVERIFY(session.finish(path, running, end, capture)["complete"].toBool());
    QCOMPARE(QImage(path).size(), QSize(80, 240));

    AutoScrollSession missing;
    auto web = area(0);
    web.position.offset.reset();
    QCOMPARE(missing.nextAmount(web), 0);
    AutoScrollSession mid;
    QCOMPARE(mid.nextAmount(area(30)), 0);
    AutoScrollSession stale;
    QVERIFY(stale.nextAmount(area(0)));
    stale.accept(moving(), area(30), 1);
    QCOMPARE(stale.nextAmount(area(31)), 0);
    AutoScrollSession stalled;
    QVERIFY(stalled.nextAmount(area(0)));
    stalled.accept(still(), area(0), 1);
    QVERIFY(stalled.stopped());
    AutoScrollSession early;
    QVERIFY(early.nextAmount(area(0)));
    auto falseEnd = area(30);
    falseEnd.position.fraction = 1;
    falseEnd.position.atBottom = true;
    early.accept(moving(), falseEnd, 1);
    QCOMPARE(early.finish(path, running, end, capture)["reason"].toString(), QStringLiteral("ambiguous_endpoint"));
    AutoScrollSession changed;
    QVERIFY(changed.nextAmount(area(0)));
    auto taller = area(30);
    taller.position.contentHeight = 245;
    changed.accept(moving(), taller, 1);
    QCOMPARE(changed.finish(path, running, end, capture)["reason"].toString(), QStringLiteral("height_changed"));

    // Cancellation between PNG encoding and commit preserves the old file.
    const auto original = QImage(path);
    QCOMPARE(saveContentImage(frame(10), path, [] { return true; }).stage, QStringLiteral("interrupted"));
    QCOMPARE(QImage(path), original);
}

void tst_ProbeContentExport::restartRequiresOriginalDocumentAndPostChangeHeight()
{
    ScrollAreaSnapshot raw;
    raw.bounds = QRect(0, 50, 800, 500);
    raw.processId = 42;
    raw.availableLevels = 1;
    raw.role = "AXScrollArea";
    raw.position.sources << "AXVerticalScrollBar.AXValue";
    raw.position.fraction = 0;
    raw.position.atTop = true;
    raw.position.atBottom = false;
    raw.diagnostics = QJsonObject{{"bundleIdentifier", "com.apple.Safari"},
                                  {"contentsRole", "AXWebArea"}, {"webDocumentVerified", true},
                                  {"contentsFrame", QJsonObject{{"x", 0}, {"y", 50},
                                                               {"width", 800}, {"height", 1500}}}};
    auto top = safariCandidate(raw);
    raw.position.fraction = 0.25;
    raw.position.atTop = false;
    raw.diagnostics.insert("contentsFrame", QJsonObject{{"x", 0}, {"y", -200}, {"width", 800}, {"height", 1500}});
    const auto changed = safariCandidate(raw);
    QVERIFY(sameRestartDocument(changed, top));
    auto wrong = top;
    wrong.position.contentHeight = 1250;
    QVERIFY(!sameRestartDocument(changed, wrong));
    wrong = top;
    ++wrong.processId;
    QVERIFY(!sameRestartDocument(changed, wrong));
    wrong = top;
    wrong.bounds.translate(1, 0);
    QVERIFY(!sameRestartDocument(changed, wrong));
    wrong = top;
    wrong.diagnostics.insert("webDocumentVerified", false);
    QVERIFY(!sameRestartDocument(changed, wrong));
    QCOMPARE(AutoScrollSession(true).nextAmount(wrong), 0);
    wrong.diagnostics.remove("webDocumentVerified");
    QVERIFY(!sameRestartDocument(changed, wrong));
}

void tst_ProbeContentExport::textAnchorIsDiagnosticOnly()
{
    ScrollAreaSnapshot before;
    before.bounds = QRect(0, 0, 800, 500);
    auto box = [](int y, int h) { return QJsonObject{{"x", 20}, {"y", y}, {"width", 500}, {"height", h}}; };
    before.diagnostics.insert("textAnchorFrame", box(150, 20));
    auto after = before;
    after.diagnostics.insert("textAnchorFrame", box(86, 20));
    ShiftEstimate visual;
    visual.status = ShiftEstimate::Status::Found;
    visual.shift = 128;
    const auto evidence = [&] { return textAnchorEvidence(before, after, visual, 2); };
    QCOMPARE(evidence()["status"].toString(), QStringLiteral("consistent"));
    QCOMPARE(evidence()["shiftPx"].toDouble(), 128.);
    QCOMPARE(AutoScrollSession().nextAmount(before), 0);
    visual.shift = 127;
    QCOMPARE(evidence()["status"].toString(), QStringLiteral("disagrees"));
    after.diagnostics.insert("textAnchorFrame", box(0, 20));
    QCOMPARE(evidence()["status"].toString(), QStringLiteral("clipped_or_changed"));
    after.diagnostics.insert("textAnchorFrame", box(86, 18));
    QVERIFY(!evidence().contains("shiftPx"));
    after.diagnostics.remove("textAnchorFrame");
    QCOMPARE(evidence()["status"].toString(), QStringLiteral("unavailable"));
}

void tst_ProbeContentExport::chromeRangesRequireThreeIndependentMotions()
{
    const auto snapshot = [](int delta, int middleError = 0) {
        ScrollAreaSnapshot area;
        area.bounds = QRect(150, 147, 960, 633);
        area.availableLevels = 1;
        QJsonArray frames;
        for (int y : {1838, 2006 + middleError, 2174}) {
            frames.append(QJsonObject{{"x", 190}, {"y", y - delta}, {"width", 10}, {"height", 19}});
        }
        area.diagnostics = QJsonObject{{"bundleIdentifier", "com.google.Chrome"},
            {"contentsRole", "AXWebArea"}, {"anchorKind", "chrome_range"},
            {"anchorItemCount", 85}, {"anchorFrames", frames}};
        return area;
    };
    ShiftEstimate visual;
    visual.status = ShiftEstimate::Status::Found;
    visual.shift = 256;
    const auto start = structuralCandidate(snapshot(0));
    const auto after = structuralCandidate(snapshot(128));
    QVERIFY(anchorConflict(start, after, visual, 2).isEmpty());
    QVERIFY(!start.position.atTop && !after.position.atBottom && !after.position.fraction);
    QCOMPARE(AutoScrollSession().nextAmount(start), 0);
    QCOMPARE(anchorConflict(start, structuralCandidate(snapshot(128, 1)), visual, 2),
             QStringLiteral("anchor_motion_disagrees"));
    QCOMPARE(anchorConflict(start, start, visual, 2), QStringLiteral("anchor_position_disagrees"));
    auto changed = snapshot(128);
    changed.diagnostics.insert("anchorItemCount", 86);
    QCOMPARE(anchorConflict(start, structuralCandidate(changed), visual, 2),
             QStringLiteral("anchor_target_changed"));
    changed.diagnostics.remove("anchorFrames");
    QVERIFY(!structuralCandidate(changed).position.offset);
    QVERIFY(!structuralCandidate(snapshot(1700)).position.offset);
    changed = snapshot(128);
    changed.level = 1;
    QVERIFY(!structuralCandidate(changed).position.offset);
    changed = snapshot(128);
    changed.diagnostics.insert("bundleIdentifier", "other.app");
    QVERIFY(!structuralCandidate(changed).position.offset);
}

void tst_ProbeContentExport::finderRowPlanKeepsNativeEndpoints()
{
    ScrollAreaSnapshot area;
    area.bounds = QRect(385, 135, 665, 435);
    area.position.sources << "AXContents" << "AXVerticalScrollBar.AXValue";
    area.position.offset = 1;
    area.position.fraction = 0;
    area.position.contentHeight = 817;
    area.position.atTop = true;
    area.position.atBottom = false;
    area.diagnostics = QJsonObject{{"bundleIdentifier","com.apple.finder"}, {"contentsRole","AXOutline"},
        {"anchorKind","finder_row"}, {"anchorItemCount",40}};
    const auto sample = [&](int height, int y) {
        QJsonArray rows;
        for (int top : {y, y + 20 * height, y + 39 * height})
            rows.append(QJsonObject{{"x",385},{"y",top},{"width",665},{"height",height}});
        area.diagnostics.insert("anchorFrames", rows);
        return structuralCandidate(area);
    };
    QCOMPARE(AutoScrollSession().nextAmount(sample(20, 140), true), 64);
    QCOMPARE(AutoScrollSession().nextAmount(sample(20, 140)), 38);
    QCOMPARE(AutoScrollSession().nextAmount(sample(16, 140), true), 38);
    area.diagnostics.insert("anchorItemCount", 41);
    QCOMPARE(AutoScrollSession().nextAmount(sample(20, 140), true), 38);
    area.diagnostics.insert("anchorItemCount", 40);
    QCOMPARE(AutoScrollSession().nextAmount(sample(20, 120), true), 0);
    area.position.offset.reset();
    QCOMPARE(AutoScrollSession().nextAmount(sample(20, 140), true), 0);
}

void tst_ProbeContentExport::anchoredSegmentRequiresLiveEnd()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("segment.png");
    ContentExportSession session(kDefaultMaxScrollContentPixels, true);
    session.add(0, moving());
    session.add(1, moving(30));
    QVERIFY(!session.failed());
    QCOMPARE(session.finish(path)["reason"].toString(), QStringLiteral("anchor_endpoint_changed"));
    QVERIFY(!QFile::exists(path));
    const auto result = session.finish(path, false, {}, [](const ScrollContentResult& assembled) {
        return assembled.image.copy(0, 60, 80, 180) == frame(60);
    });
    QCOMPARE(result["status"].toString(), QStringLiteral("exported"));
    QCOMPARE(QImage(path).size(), QSize(80, 240));
    ContentExportSession tooSmall(80 * 180 * 2 - 1, true);
    tooSmall.add(0, moving());
    QCOMPARE(tooSmall.finish(path)["reason"].toString(), QStringLiteral("capture_budget_exceeded"));
}

void tst_ProbeContentExport::visibleChromeBlocksRotateWithoutGuessing()
{
    // Six full blocks in a 600 pt viewport. Rotate by two each time,
    // until no initial block is visible. All shared blocks must agree.
    const auto snapshot = [](int first, int drift = 0) {
        ScrollAreaSnapshot area;
        area.bounds = QRect(0, 0, 800, 600);
        area.availableLevels = 1;
        QJsonArray frames;
        for (int n = 0; n < 6; ++n) {
            frames.append(QJsonObject{{"index", first + n}, {"x", 10},
                {"y", 10 + n * 100 + (n == 2 ? drift : 0)}, {"width", 780}, {"height", 80}});
        }
        area.diagnostics = QJsonObject{{"bundleIdentifier", "com.google.Chrome"}, {"contentsRole", "AXWebArea"},
            {"anchorKind", "chrome_visible"}, {"anchorItemCount", 30}, {"anchorFrames", frames}};
        return area;
    };
    const auto chrome = [&](int first) {
        auto area = snapshot(first);
        area.processId = 42;
        area.diagnostics.insert("windowBounds", QJsonObject{{"width", 800}, {"height", 700}});
        return area;
    };
    QJsonObject sample{{"active", true}, {"pid", 42}, {"document", "fixture"}, {"scale", 2},
                       {"window", chrome(0).diagnostics.value("windowBounds")},
                       {"width", 800}, {"view", 600}, {"height", 3000}, {"top", 0}};
    auto page = chromeDocumentCandidate(chrome(0), nullptr, sample);
    QVERIFY(page.position.atTop.value_or(false));
    auto testing = chrome(0);
    testing.diagnostics.insert("bundleIdentifier", "com.google.chrome.for.testing");
    QVERIFY(chromeDocumentCandidate(testing, nullptr, sample).position.atTop.value_or(false));
    QVERIFY(!chromeDocumentCandidate(testing, &page, sample).position.atTop);
    testing.diagnostics.insert("bundleIdentifier", "com.google.Chrome.other");
    QVERIFY(!chromeDocumentCandidate(testing, nullptr, sample).position.atTop);
    QCOMPARE(AutoScrollSession().nextAmount(page), 0);
    QVERIFY(AutoScrollSession(false, true).nextAmount(page) > 0);
    for (const auto& key : sample.keys()) {
        auto missing = sample;
        missing.remove(key);
        QVERIFY(!chromeDocumentCandidate(chrome(0), nullptr, missing).position.atTop);
    }
    sample["top"] = 200;
    QVERIFY(!chromeDocumentCandidate(chrome(0), &page, sample).diagnostics.value("anchorsReady").toBool());
    auto changed = sample;
    changed["document"] = "replacement";
    QVERIFY(!chromeDocumentCandidate(chrome(2), &page, changed).position.offset);
    changed = sample;
    changed["height"] = 3200;
    QVERIFY(!chromeDocumentCandidate(chrome(2), &page, changed).position.offset);
    for (int i = 2; i <= 24; i += 2) {
        sample["top"] = i * 100;
        page = chromeDocumentCandidate(chrome(i), &page, sample);
        QCOMPARE(page.position.atBottom.value(), i == 24);
    }
    QVERIFY(!chromeDocumentCandidate(chrome(24), &page, {}).position.atBottom);
    sample["top"] = 2300;
    QVERIFY(!chromeDocumentCandidate(chrome(23), &page, sample).position.atBottom.value_or(true));
    const auto start = visibleChromeCandidate(snapshot(0), nullptr);
    QCOMPARE(start.position.offset.value(), -10.);
    QVERIFY(!start.position.atTop && !start.position.atBottom);
    QCOMPARE(AutoScrollSession().nextAmount(start), 0);
    ShiftEstimate visual;
    visual.status = ShiftEstimate::Status::Found;
    visual.shift = 400;
    auto previous = start;
    for (int i = 2; i <= 8; i += 2) {
        const auto next = visibleChromeCandidate(snapshot(i), &previous);
        QVERIFY(anchorConflict(previous, next, visual, 2).isEmpty());
        QCOMPARE(next.position.offset.value(), i * 100. - 10.);
        previous = next;
    }
    const auto good = visibleChromeCandidate(snapshot(2), &start);
    ++visual.shift;
    QCOMPARE(anchorConflict(start, good, visual, 2), QStringLiteral("anchor_motion_disagrees"));
    QVERIFY(!visibleChromeCandidate(snapshot(2, 1), &start).position.offset);
    QVERIFY(!visibleChromeCandidate(snapshot(3), &start).position.offset); // shared span too short
    QVERIFY(!visibleChromeCandidate(snapshot(6), &start).position.offset);
    auto invalid = snapshot(2);
    invalid.diagnostics.insert("anchorItemCount", 31);
    QVERIFY(!visibleChromeCandidate(invalid, &start).position.offset);
    invalid = snapshot(2);
    invalid.bounds.translate(1, 0);
    QVERIFY(!visibleChromeCandidate(invalid, &start).position.offset);
    invalid = snapshot(0);
    invalid.availableLevels = 2;
    QVERIFY(!visibleChromeCandidate(invalid, nullptr).position.offset);
    invalid = snapshot(0);
    invalid.diagnostics.insert("bundleIdentifier", "other.app");
    QVERIFY(!visibleChromeCandidate(invalid, nullptr).position.offset);
}

QTEST_GUILESS_MAIN(tst_ProbeContentExport)
#include "tst_ProbeContentExport.moc"
