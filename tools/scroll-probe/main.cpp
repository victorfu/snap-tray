// Developer probe for #265: shows the scroll area the platform accessibility
// API reports under the cursor, and measures programmatic scrolling against
// lossless captures. Writes one JSON line per measurement. Not part of the
// product; it only drives the scrollcapture modules the product will use.
//
//   snaptray-scroll-probe inspect [--level N] [--ax-boost MODE]
//   snaptray-scroll-probe measure [--level N] [--ax-boost MODE]
//                                 [--scroll METHOD --amount N --repeats N]
//                                 [--output FILE] [--app-label TEXT] [--note TEXT]
#include "capture/ScreenSnapshot.h"
#include "platform/WindowLevel.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/ScrollCaptureSession.h"
#include "scrollcapture/FrameSettleDetector.h"
#include "scrollcapture/RowHashShiftEstimator.h"
#include "scrollcapture/ScrollAreaLocator.h"
#include "scrollcapture/ScrollInjector.h"
#include "ContentExport.h"
#include "InspectState.h"
#include "ProbeEventLoop.h"
#include "hotkey/HotkeyManager.h"
#include "platform/KeyboardModifiers.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QScreen>
#include <QSysInfo>
#include <QTextStream>
#include <QThread>
#include <QSet>
#include <QTimer>
#include <QWidget>
#ifdef Q_OS_MACOS
#include <QUuid>
#include <poll.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <filesystem>
#include <optional>
#include <vector>

using namespace snaptray::scrollcapture;
using namespace snaptray::scrollcapture::probe;

namespace {

constexpr int kSchemaVersion = 21;
constexpr int kMaxAutoSteps = 128;
// `measure --content-output` ran and wrote its record, but exported no image.
constexpr int kContentExportRejectedExitCode = 3;
constexpr int kInspectIntervalMs = 150;
constexpr int kCountdownPollMs = 50;
constexpr int kCountdownLocateMs = 300;
constexpr int kDefaultDelaySeconds = 3;
constexpr int kDefaultAttempts = 3;
constexpr int kDefaultRepeats = 10;
constexpr int kDefaultAmount = 120;
constexpr int kDefaultSearchRadius = 64;
constexpr int kDefaultTimeoutMs = 1500;
constexpr int kDefaultRepeatIntervalMs = 300;
constexpr int kDefaultAxWaitMs = 1000;
const QString kAxBoostAll = QStringLiteral("all");
constexpr int kOverlayHideSettleMs = 150;
constexpr int kOverlayBorder = 3;
constexpr int kOverlayLabelPadding = 4;
// Accessibility bounds can include the window's fixed border; fractional DPI
// rounding can also include an adjacent edge pixel. Do not hash that perimeter
// as scrolling content. Keep the full frames for settle detection and evidence.
constexpr int kHashHorizontalInsetLogicalPx = 2;
constexpr double kP50 = 0.5;
constexpr double kP95 = 0.95;

struct ProbeOptions {
    QString contentOutput;
    QString framesDirectory;
    bool measure = false;
    bool automatic = false;
    bool adaptive = false;
    bool anchors = false;
    bool chromeVisible = false;
    bool chromeNative = false;
    bool safariExperiment = false;
    bool restartAtTop = false;
    int level = 0;
    int delaySeconds = kDefaultDelaySeconds;
    int attempts = kDefaultAttempts;
    // "", "manual", "enhanced", "both", or "all" (measure each in turn).
    QString axBoost;
    int axWaitMs = kDefaultAxWaitMs;
    std::optional<ScrollMethod> method;
    int amount = kDefaultAmount;
    double percent = 0.0;
    int repeats = kDefaultRepeats;
    bool postToProcess = false;
    int timeoutMs = kDefaultTimeoutMs;
    int strictPairs = 1;
    int searchRadius = kDefaultSearchRadius;
    int repeatIntervalMs = kDefaultRepeatIntervalMs;
    QString output;
    QString appLabel;
    QString note;
};

// Ctrl+C must not leave a target application with the accessibility
// attributes this probe turned on, so it only sets a flag; the event loop and
// the measurement loops check it and exit through the normal cleanup path.
std::atomic<bool> g_stopRequested{false};

extern "C" void requestStop(int)
{
    g_stopRequested.store(true);
}

bool stopRequested()
{
    return g_stopRequested.load();
}

QList<AccessibilityBoost> boostsFor(const QString& mode)
{
    if (mode == kAxBoostAll) {
        return {AccessibilityBoost::ManualAccessibility, AccessibilityBoost::EnhancedUserInterface,
                AccessibilityBoost::Both};
    }
    if (const auto boost = accessibilityBoostFromName(mode)) {
        return {*boost};
    }
    return {};
}

QTextStream& out()
{
    static QTextStream stream(stdout);
    return stream;
}

QTextStream& err()
{
    static QTextStream stream(stderr);
    return stream;
}

// Border around the detected scroll area. Input passes through it and it is
// excluded from captures; measurements also hide it before capturing.
class HighlightOverlay : public QWidget
{
public:
    HighlightOverlay()
        : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool |
                               Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
    }

    void showFor(const QRect& bounds, const QString& label)
    {
        m_label = label;
        setGeometry(bounds.adjusted(-kOverlayBorder, -kOverlayBorder, kOverlayBorder, kOverlayBorder));
        if (!isVisible()) {
            show();
            setWindowExcludedFromCapture(this, true);
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setPen(QPen(QColor(255, 140, 0), kOverlayBorder));
        painter.drawRect(rect().adjusted(1, 1, -2, -2));
        if (m_label.isEmpty()) {
            return;
        }
        const QRect textRect = painter.fontMetrics()
                                   .boundingRect(rect().adjusted(8, 8, -8, -8), Qt::TextWordWrap, m_label)
                                   .adjusted(-kOverlayLabelPadding, -kOverlayLabelPadding,
                                             kOverlayLabelPadding, kOverlayLabelPadding);
        painter.fillRect(textRect, QColor(0, 0, 0, 190));
        painter.setPen(Qt::white);
        painter.drawText(textRect.adjusted(kOverlayLabelPadding, kOverlayLabelPadding,
                                           -kOverlayLabelPadding, -kOverlayLabelPadding),
                         Qt::TextWordWrap, m_label);
    }

private:
    QString m_label;
};

QString optionalText(const std::optional<double>& value, int precision = 3)
{
    return value ? QString::number(*value, 'f', precision) : QStringLiteral("-");
}

QString optionalText(const std::optional<bool>& value)
{
    return value ? (*value ? QStringLiteral("yes") : QStringLiteral("no")) : QStringLiteral("-");
}

QString describe(const ScrollAreaSnapshot& snapshot)
{
    const ScrollPosition& position = snapshot.position;
    return QStringLiteral("%1 %2  level %3/%4  %5x%6 at (%7,%8)\n"
                          "fraction %9  viewport %10  offset %11/%12  top %13  bottom %14")
        .arg(snapshot.appName, snapshot.role)
        .arg(snapshot.level + 1)
        .arg(snapshot.availableLevels)
        .arg(snapshot.bounds.width())
        .arg(snapshot.bounds.height())
        .arg(snapshot.bounds.x())
        .arg(snapshot.bounds.y())
        .arg(optionalText(position.fraction), optionalText(position.viewportRatio),
             optionalText(position.offset, 1), optionalText(position.contentHeight, 1),
             optionalText(position.atTop), optionalText(position.atBottom));
}

struct Frame {
    QImage image;
    // Device pixels per logical pixel.
    double scale = 1.0;
};

Frame captureArea(const QRect& bounds)
{
    QScreen* screen = QGuiApplication::screenAt(bounds.center());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        return {};
    }
    const auto image = snaptray::capture::captureScreenRegionSnapshot(screen, bounds);
    return {image, image.devicePixelRatio()};
}

std::optional<QPoint> captureParkingPoint(const QRect& bounds)
{
#ifdef Q_OS_WIN
    QScreen* screen = QGuiApplication::screenAt(bounds.center());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (!screen) return std::nullopt;

    // Keep hover effects and external pointer highlights outside the viewport
    // when there is room. A full-screen area may have no safe parking point.
    constexpr int kPointerClearance = 48;
    const QRect screenBounds = screen->geometry().adjusted(2, 2, -2, -2);
    int bestClearance = kPointerClearance - 1;
    std::optional<QPoint> best;
    for (const auto& point : {screenBounds.topLeft(), screenBounds.topRight(),
                              screenBounds.bottomLeft(), screenBounds.bottomRight()}) {
        const int clearance = std::max({bounds.left() - point.x(), point.x() - bounds.right(),
                                        bounds.top() - point.y(), point.y() - bounds.bottom()});
        if (clearance > bestClearance) {
            best = point;
            bestClearance = clearance;
        }
    }
    return best;
#else
    Q_UNUSED(bounds);
    return std::nullopt;
#endif
}

bool parkCursor(const std::optional<QPoint>& point)
{
    if (!point || QCursor::pos() == *point) return false;
    QCursor::setPos(*point);
    return QCursor::pos() == *point;
}

QJsonObject locateToJson(const LocateResult& result)
{
    QJsonObject object{
        {QStringLiteral("status"), QLatin1String(locateStatusName(result.status))},
        {QStringLiteral("detail"), result.detail},
        {QStringLiteral("attempts"), result.attempts},
        {QStringLiteral("processId"), result.processId},
    };
    if (result.area) {
        object.insert(QStringLiteral("area"), toJson(result.area->snapshot()));
    }
    return object;
}

QJsonObject shiftToJson(const ShiftEstimate& estimate)
{
    QJsonArray candidates;
    for (int candidate : estimate.candidates) {
        candidates.append(candidate);
    }
    return QJsonObject{
        {QStringLiteral("status"), QLatin1String(shiftEstimateStatusName(estimate.status))},
        {QStringLiteral("shiftPx"), estimate.shift},
        {QStringLiteral("distinctMatches"), estimate.distinctMatches},
        {QStringLiteral("matchedRows"), estimate.matchedRows},
        {QStringLiteral("overlapRows"), estimate.overlapRows},
        {QStringLiteral("staticRows"), estimate.staticRows},
        {QStringLiteral("candidates"), candidates},
        {QStringLiteral("searchLowPx"), estimate.searchLow},
        {QStringLiteral("searchHighPx"), estimate.searchHigh},
        {QStringLiteral("runnerUpShiftPx"),
         estimate.runnerUpShift ? QJsonValue(*estimate.runnerUpShift) : QJsonValue()},
        {QStringLiteral("runnerUpVotes"), estimate.runnerUpVotes},
    };
}

QJsonValue optionalJson(const std::optional<qint64>& value)
{
    return value ? QJsonValue(*value) : QJsonValue();
}

// Why a settle timed out, from what the detector saw. An unchanged area is
// not proof of the end of the content: the input may not have taken effect.
QJsonValue timeoutReason(const FrameSettleDetector::Result& settle)
{
    if (settle.outcome != FrameSettleDetector::Outcome::TimedOut) {
        return QJsonValue();
    }
    if (!settle.motionObserved) {
        return QStringLiteral("no_scroll_motion_minor_changes_only");
    }
    return settle.relaxedSettleMs ? QStringLiteral("minor_changes_persisted_after_motion")
                                  : QStringLiteral("content_kept_changing");
}

struct RepeatOutcome {
    ContentRepeat content;
    QString targetConflict;
    ScrollAreaSnapshot after;
    double scale = 0;
    QJsonObject json;
    std::optional<int> shiftPx;
    std::optional<qint64> strictSettleMs;
};

// Private pipe to the test controller. Never read a page title, URL or
// arbitrary file as endpoint evidence. Bound both the wait and reply size.
QJsonObject readChromeGeometry()
{
#ifdef Q_OS_MACOS
    const auto request = QUuid::createUuid().toString(QUuid::WithoutBraces);
    err() << "chrome-geometry " << request << Qt::endl;
    QElapsedTimer elapsed;
    elapsed.start();
    constexpr int timeoutMs = 500;
    QByteArray line;
    while (line.size() < 2048) {
        const auto remaining = timeoutMs - elapsed.elapsed();
        pollfd input{STDIN_FILENO, POLLIN, 0};
        if (remaining <= 0 || poll(&input, 1, int(remaining)) != 1 || !(input.revents & POLLIN)) break;
        char byte;
        if (read(STDIN_FILENO, &byte, 1) != 1) break;
        if (byte == '\n') {
            const auto reply = QJsonDocument::fromJson(line).object();
            if (reply.value("request") == request) return reply;
            break;
        }
        line.append(byte);
    }
#endif
    return {};
}

ScrollAreaSnapshot probeSnapshot(const ScrollArea& area, const ProbeOptions& options,
                                 const ScrollAreaSnapshot* previous = nullptr)
{
    if (options.chromeVisible && options.automatic) {
        const auto sample = readChromeGeometry();
        auto snapshot = area.snapshot();
        // A single AX enumeration can straddle a compositor update. Retry
        // once only for a torn row sequence on the same advancing document.
        if (previous && sample.value("document") == previous->diagnostics.value("chromeDocument")
            && sample.value("top").toDouble() > previous->position.offset.value_or(0)
            && snapshot.bounds == previous->bounds
            && snapshot.diagnostics.value("anchorItemCount") == previous->diagnostics.value("anchorItemCount")
            && !snapshot.diagnostics.value("anchorFrames").toArray().isEmpty()
            && !visibleChromeCandidate(snapshot, previous).diagnostics.value("anchorsReady").toBool()) {
            QThread::msleep(50);
            if (readChromeGeometry() != sample) return {};
            snapshot = area.snapshot();
        }
        return chromeDocumentCandidate(snapshot, previous, sample);
    }
    if (options.chromeVisible) return visibleChromeCandidate(area.snapshot(), previous);
    if (options.anchors) return structuralCandidate(area.snapshot());
    return options.safariExperiment ? safariCandidate(area.snapshot()) : area.snapshot();
}

RepeatOutcome runRepeat(int index, const ScrollArea& area, ScrollInjector& injector,
                        const ProbeOptions& options, const ScrollAreaSnapshot& before,
                        const std::optional<QPoint>& parkingPoint, const QImage* verifiedStart,
                        const std::function<bool()>& cancelled)
{
    RepeatOutcome outcome;
    QJsonObject& json = outcome.json;
    json.insert(QStringLiteral("index"), index);
    json.insert(QStringLiteral("before"), toJson(before.position));

    constexpr int kPointerSettleMs = 50;
    if (parkCursor(parkingPoint)) waitWithCancellation(kPointerSettleMs, cancelled);
    if (cancelled()) {
        outcome.content.error = QStringLiteral("cancelled");
        return outcome;
    }
    const Frame start = captureArea(before.bounds);
    if (processCancellation(cancelled)) {
        outcome.content.error = QStringLiteral("cancelled");
        return outcome;
    }
    if (start.image.isNull()) {
        outcome.content.error = QStringLiteral("capture_failed");
        json.insert(QStringLiteral("error"), QStringLiteral("screen capture failed"));
        return outcome;
    }
    if (verifiedStart && *verifiedStart != start.image) {
        outcome.content.error = QStringLiteral("restart_image_changed");
        json.insert("error", outcome.content.error);
        return outcome;
    }
    json.insert(QStringLiteral("frameSize"), QStringLiteral("%1x%2").arg(start.image.width()).arg(start.image.height()));
    json.insert(QStringLiteral("scale"), start.scale);

    FrameSettleDetector::Config config;
    config.timeoutMs = options.timeoutMs;
    config.strictPairs = options.strictPairs;
    FrameSettleDetector detector(config);
    detector.start(start.image);

    ScrollRequest request;
    request.method = *options.method;
    request.amount = options.amount;
    request.percent = options.percent;
    request.postToProcess = options.postToProcess;

    using Clock = std::chrono::steady_clock;
    const Clock::time_point called = Clock::now();
    if (cancelled()) return outcome;
    const InjectResult inject = injector.scroll(area, request);
    // Settle timing starts when the input was dispatched: finding a target
    // point beforehand must not use up the grace period or the timeout.
    const Clock::time_point dispatched = inject.dispatchedAt.value_or(Clock::now());
    const auto sinceDispatchMs = [dispatched]() {
        return static_cast<qint64>(
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - dispatched).count());
    };
    json.insert(QStringLiteral("inject"), QJsonObject{
        {QStringLiteral("ok"), inject.ok},
        {QStringLiteral("detail"), inject.detail},
        {QStringLiteral("preparationMs"), static_cast<qint64>(
            std::chrono::duration_cast<std::chrono::milliseconds>(dispatched - called).count())},
    });
    if (!inject.ok) {
        outcome.content.error = QStringLiteral("injection_failed");
        return outcome;
    }

    if (parkingPoint && QCursor::pos() != *parkingPoint) {
        // Let the native wheel dispatch reach the selected point before
        // moving the pointer out of the captured region again.
        waitWithCancellation(kPointerSettleMs, cancelled);
        if (!cancelled()) parkCursor(parkingPoint);
    }

    qint64 captureMs = 0;
    const auto loopResult = settleFrames(detector, [&] {
        QElapsedTimer captureClock;
        captureClock.start();
        const Frame frame = captureArea(before.bounds);
        captureMs += captureClock.elapsed();
        return frame.image;
    }, sinceDispatchMs, cancelled);
    if (loopResult == SettleLoopResult::Cancelled) {
        outcome.content.error = QStringLiteral("cancelled");
        return outcome;
    }
    if (loopResult == SettleLoopResult::CaptureFailed) {
        outcome.content.error = QStringLiteral("capture_failed_while_settling");
        json.insert(QStringLiteral("error"), QStringLiteral("screen capture failed while settling"));
        return outcome;
    }
    const FrameSettleDetector::Result& settle = detector.result();
    outcome.strictSettleMs = settle.strictSettleMs;
    json.insert(QStringLiteral("settle"), QJsonObject{
        {QStringLiteral("outcome"), QLatin1String(settleOutcomeName(settle.outcome))},
        {QStringLiteral("strictSettleMs"), optionalJson(settle.strictSettleMs)},
        {QStringLiteral("strictConfirmedMs"), optionalJson(settle.strictConfirmedMs)},
        {QStringLiteral("relaxedSettleMs"), optionalJson(settle.relaxedSettleMs)},
        {QStringLiteral("motionObserved"), settle.motionObserved},
        {QStringLiteral("frames"), settle.frames},
        {QStringLiteral("averageCaptureMs"), settle.frames > 0 ? static_cast<double>(captureMs) / settle.frames : 0.0},
        {QStringLiteral("lastChangedTiles"), settle.lastChangedTiles},
        {QStringLiteral("timeoutReason"), timeoutReason(settle)},
    });

    const int hashInset = static_cast<int>(std::ceil(kHashHorizontalInsetLogicalPx * start.scale));
    QImage settledFrame = detector.lastFrame();
    auto visual = estimateVerticalShiftByBands(start.image, settledFrame, {}, hashInset);
    auto contentShift = estimateContentShift(visual);
    ScrollAreaSnapshot after = probeSnapshot(area, options, &before);
    json.insert(QStringLiteral("afterAtVisualSettle"), toJson(after.position));
    // A provider can report a stale offset while the page is visually stable.
    // If a late repaint arrives, confirm a fresh strict settle without sending
    // another input, then recompute all evidence against the original frame.
    constexpr int kPositionPollMs = 50;
    const qint64 syncStartedMs = sinceDispatchMs();
    QJsonArray positionSamples;
    QString syncOutcome = QStringLiteral("not_available");
    const QString syncUnavailableReason = positionSyncUnavailableReason(
        settle.outcome == FrameSettleDetector::Outcome::Settled,
        before.position.offset.has_value(), after.position.offset.has_value(), contentShift);
    int frameRestarts = 0;
    if (syncUnavailableReason.isEmpty()) {
        const int initialShift = contentShift.shift;
        std::optional<qint64> changedAt;
        int identicalPairs = 0;
        while (true) {
            if (cancelled()) {
                outcome.content.error = QStringLiteral("cancelled");
                return outcome;
            }
            if (after.bounds != before.bounds) {
                syncOutcome = QStringLiteral("frame_changed");
                break;
            }
            if (!after.position.offset) {
                syncOutcome = QStringLiteral("position_missing");
                break;
            }
            const double apiShift = (*after.position.offset - *before.position.offset) * start.scale;
            if (!changedAt && contentShift.status == ShiftEstimate::Status::Found
                && contentShift.shift == initialShift
                && positionSupportsShift(apiShift, contentShift.shift, options.searchRadius)
                && (!options.anchors || anchorConflict(before, after, contentShift, start.scale).isEmpty())) {
                syncOutcome = QStringLiteral("within_search_window");
                break;
            }
            if (sinceDispatchMs() - syncStartedMs >= options.timeoutMs) {
                syncOutcome = frameRestarts > 0 ? QStringLiteral("frame_changed") : QStringLiteral("timed_out");
                break;
            }
            QThread::msleep(kPositionPollMs);
            if (processCancellation(cancelled)) {
                outcome.content.error = QStringLiteral("cancelled");
                return outcome;
            }
            after = probeSnapshot(area, options, &before);
            positionSamples.append(QJsonObject{
                {QStringLiteral("elapsedMs"), sinceDispatchMs() - syncStartedMs},
                {QStringLiteral("position"), toJson(after.position)}});
            const Frame check = captureArea(before.bounds);
            if (check.image.size() != settledFrame.size() || check.scale != start.scale) {
                syncOutcome = QStringLiteral("frame_changed");
                break;
            }
            if (check.image != settledFrame) {
                settledFrame = check.image;
                changedAt = sinceDispatchMs();
                identicalPairs = 0;
                ++frameRestarts;
            } else if (changedAt && ++identicalPairs >= config.strictPairs
                       && sinceDispatchMs() - *changedAt >= config.minStableMs) {
                visual = estimateVerticalShiftByBands(start.image, settledFrame, {}, hashInset);
                contentShift = estimateContentShift(visual);
                changedAt.reset();
            }
        }
    }
    outcome.after = after;
    outcome.scale = start.scale;
    if (before.diagnostics.value(QStringLiteral("contentsRole")) == QStringLiteral("AXWebArea")) {
        const auto frame = QStringLiteral("contentsFrame");
        json.insert(QStringLiteral("webFrameBefore"), before.diagnostics.value(frame));
        json.insert(QStringLiteral("webFrameAfter"), after.diagnostics.value(frame));
        const auto evidence = webPositionEvidence(before, after, contentShift, start.scale);
        json.insert(QStringLiteral("webPositionEvidence"), evidence);
        outcome.targetConflict = webPositionConflict(before, after, contentShift);
        const auto status = evidence.value("status").toString();
        if (status == "fraction_disagrees" || status == "image_disagrees")
            outcome.targetConflict = QStringLiteral("web_") + status;
        if (!outcome.targetConflict.isEmpty())
            json.insert(QStringLiteral("targetConflict"), outcome.targetConflict);
    }
    if (options.anchors) {
        json.insert("anchorFramesBefore", before.diagnostics.value("anchorFrames"));
        json.insert("anchorFramesAfter", after.diagnostics.value("anchorFrames"));
        const auto conflict = after.diagnostics.value("chromeGeometryRejected").toBool()
            ? QStringLiteral("chrome_geometry_unverified")
            : anchorConflict(before, after, contentShift, start.scale);
        if (outcome.targetConflict.isEmpty()) outcome.targetConflict = conflict;
        if (outcome.targetConflict.isEmpty() && syncOutcome != "within_search_window")
            outcome.targetConflict = QStringLiteral("anchor_sync_failed");
        if (!outcome.targetConflict.isEmpty()) json.insert("targetConflict", outcome.targetConflict);
    }
    json.insert(QStringLiteral("contentShift"), shiftToJson(contentShift));
    json.insert(QStringLiteral("positionSync"), QJsonObject{
        {QStringLiteral("outcome"), syncOutcome},
        {QStringLiteral("unavailableReason"), syncUnavailableReason.isEmpty()
            ? QJsonValue() : QJsonValue(syncUnavailableReason)},
        {QStringLiteral("confirmedMs"), syncOutcome == QStringLiteral("within_search_window")
            ? QJsonValue(sinceDispatchMs()) : QJsonValue()},
        {QStringLiteral("samples"), positionSamples},
        {QStringLiteral("frameRestarts"), frameRestarts},
        {QStringLiteral("waitMs"), sinceDispatchMs() - syncStartedMs},
        {QStringLiteral("tolerancePx"), options.searchRadius}});
    json.insert(QStringLiteral("after"), toJson(after.position));

    if (!options.framesDirectory.isEmpty()) {
        QDir directory(options.framesDirectory);
        const QString prefix = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"))
            + QStringLiteral("-%1").arg(index);
        const QString beforePath = directory.absoluteFilePath(prefix + QStringLiteral("-before.png"));
        const QString afterPath = directory.absoluteFilePath(prefix + QStringLiteral("-after.png"));
        if (directory.mkpath(QStringLiteral(".")) && start.image.save(beforePath)
            && settledFrame.save(afterPath)) {
            json.insert(QStringLiteral("frames"), QJsonObject{
                {QStringLiteral("before"), beforePath}, {QStringLiteral("after"), afterPath}});
        } else {
            json.insert(QStringLiteral("frameSaveError"), QStringLiteral("could not save frame pair"));
        }
    }

    json.insert(QStringLiteral("hashHorizontalInsetPx"), hashInset);
    const QVector<quint64> beforeRows = computeRowHashes(start.image, hashInset);
    const QVector<quint64> afterRows = computeRowHashes(settledFrame, hashInset);
    ShiftEstimatorOptions shiftOptions;
    shiftOptions.searchRadius = options.searchRadius;
    // The prior comes only from the platform-reported position; when that is
    // missing the search covers every shift rather than guessing from earlier
    // repeats.
    if (before.position.offset && after.position.offset) {
        const double apiShift = (*after.position.offset - *before.position.offset) * start.scale;
        json.insert(QStringLiteral("apiShiftPx"), apiShift);
        if (contentShift.status == ShiftEstimate::Status::Found) {
            json.insert(QStringLiteral("apiShiftErrorPx"), apiShift - contentShift.shift);
        }
        json.insert(QStringLiteral("expectedShiftSource"), options.chromeVisible
            ? QStringLiteral("experimental_visible_blocks") : options.safariExperiment
            ? QStringLiteral("experimental_web_origin")
            : before.position.sources.contains("experimental.AXBoundsForRange")
                ? QStringLiteral("experimental_character_origin") : QStringLiteral("platform_offset"));
        shiftOptions.expectedShift = qRound(apiShift);
    } else {
        json.insert(QStringLiteral("expectedShiftSource"), QStringLiteral("none"));
        json.insert(QStringLiteral("expectedShiftMissing"),
                    !before.position.offset ? QStringLiteral("offset_before") : QStringLiteral("offset_after"));
    }
    const auto bandEstimate = estimateVerticalShiftByBands(start.image, settledFrame, shiftOptions, hashInset);
    ShiftEstimate estimate = bandEstimate.alignmentEstimate;
    QJsonArray bands;
    QJsonArray observedBands;
    for (const auto& band : bandEstimate.bands) {
        bands.append(shiftToJson(band));
    }
    for (const auto& band : bandEstimate.observedBands) {
        observedBands.append(shiftToJson(band));
    }
    QJsonArray conflictingBands;
    QJsonArray unresolvedBands;
    for (int band : bandEstimate.conflictingBands) conflictingBands.append(band);
    for (int band : bandEstimate.unresolvedBands) unresolvedBands.append(band);
    json.insert(QStringLiteral("dominantShift"), shiftToJson(bandEstimate.estimate));
    json.insert(QStringLiteral("bandMatching"), QJsonObject{
        {QStringLiteral("bands"), bands},
        {QStringLiteral("observedBands"), observedBands},
        {QStringLiteral("supportingBands"), bandEstimate.supportingBands},
        {QStringLiteral("conflictingBands"), conflictingBands},
        {QStringLiteral("unresolvedBands"), unresolvedBands},
        {QStringLiteral("nonUniformMotion"), bandEstimate.nonUniformMotion}});
    json.insert(QStringLiteral("shiftMethod"), QStringLiteral("consistent_vertical_bands"));
    json.insert(QStringLiteral("fullRowShift"), shiftToJson(estimateVerticalShift(beforeRows, afterRows, shiftOptions)));
    // Failed settling or an attempted synchronization rejects alignment.
    // An unavailable synchronization remains allowed for viewport diagnostics;
    // content export requires a successful check. Keep the measured status too.
    QString rejectedBy = outcome.targetConflict;
    if (settle.outcome != FrameSettleDetector::Outcome::Settled) {
        rejectedBy = QStringLiteral("settle_") + QLatin1String(settleOutcomeName(settle.outcome));
    } else if (syncOutcome == QStringLiteral("timed_out") || syncOutcome == QStringLiteral("frame_changed")
               || syncOutcome == QStringLiteral("position_missing")) {
        rejectedBy = QStringLiteral("position_sync_") + syncOutcome;
    }
    if (rejectedBy.isEmpty() && estimate.status == ShiftEstimate::Status::Found
        && contentShift.status == ShiftEstimate::Status::Found && estimate.shift != contentShift.shift) {
        rejectedBy = QStringLiteral("independent_content_shift_disagrees");
    }
    const ShiftEstimate::Status measuredStatus = estimate.status;
    if (!rejectedBy.isEmpty()) {
        estimate.status = ShiftEstimate::Status::NotFound;
    }
    QJsonObject shiftJson = shiftToJson(estimate);
    if (!rejectedBy.isEmpty()) {
        shiftJson.insert(QStringLiteral("rejectedBy"), rejectedBy);
        shiftJson.insert(QStringLiteral("measuredStatus"), QLatin1String(shiftEstimateStatusName(measuredStatus)));
    }
    json.insert(QStringLiteral("shift"), shiftJson);
    if (shiftOptions.expectedShift) {
        // The same frames without the platform prior, to show how far the
        // reported position is from the measured one.
        json.insert(QStringLiteral("shiftWithoutPrior"),
                    shiftToJson(visual.estimate));
    }
    if (estimate.status == ShiftEstimate::Status::Found) {
        outcome.shiftPx = estimate.shift;
    }
    // A Chromium accessibility update can lag the settled pixels. Keep
    // the first observation and late samples separate from all acceptance
    // decisions, position timings and priors. Never send another input here.
    auto anchor = textAnchorEvidence(before, after, contentShift, start.scale);
    if (!anchor.isEmpty()) {
        if (anchor.value("status") == "disagrees" && !before.position.offset
            && settle.outcome == FrameSettleDetector::Outcome::Settled) {
            constexpr int kMaxAnchorPolls = 6;
            QJsonArray samples;
            for (int poll = 0; poll < kMaxAnchorPolls; ++poll) {
                if (sinceDispatchMs() + kPositionPollMs >= options.timeoutMs) break;
                waitWithCancellation(kPositionPollMs, cancelled);
                if (cancelled()) break;
                auto sample = textAnchorEvidence(before, area.snapshot(), contentShift, start.scale);
                sample.insert("elapsedMs", sinceDispatchMs());
                samples.append(sample);
                if (sample.value("status") != "disagrees") break;
            }
            anchor.insert("lateSamples", samples);
        }
        json.insert("textAnchorEvidence", anchor);
    }
    if (!options.contentOutput.isEmpty()) {
        if (!outcome.targetConflict.isEmpty()) {
            outcome.content.error = outcome.targetConflict;
            return outcome;
        }
        outcome.content = validateContentRepeat(start.image, settledFrame, settle.outcome,
            syncOutcome, before.bounds == after.bounds, contentShift, syncUnavailableReason);
    }
    return outcome;
}

double percentile(std::vector<qint64> values, double fraction)
{
    std::sort(values.begin(), values.end());
    const auto rank = static_cast<size_t>(std::ceil(fraction * static_cast<double>(values.size())));
    return static_cast<double>(values[std::clamp<size_t>(rank, 1, values.size()) - 1]);
}

QJsonObject statistics(const std::vector<int>& shifts, const std::vector<qint64>& settleTimes, int repeats)
{
    QJsonObject stats{
        {QStringLiteral("repeats"), repeats},
        {QStringLiteral("shiftsFound"), static_cast<int>(shifts.size())},
        {QStringLiteral("strictSettles"), static_cast<int>(settleTimes.size())},
    };
    if (!shifts.empty()) {
        double sum = 0.0;
        for (int shift : shifts) {
            sum += shift;
        }
        const double mean = sum / static_cast<double>(shifts.size());
        double squares = 0.0;
        for (int shift : shifts) {
            squares += (shift - mean) * (shift - mean);
        }
        const double deviation = shifts.size() > 1 ? std::sqrt(squares / static_cast<double>(shifts.size() - 1)) : 0.0;
        stats.insert(QStringLiteral("shiftMeanPx"), mean);
        stats.insert(QStringLiteral("shiftStddevPx"), deviation);
        stats.insert(QStringLiteral("shiftMinPx"), *std::min_element(shifts.cbegin(), shifts.cend()));
        stats.insert(QStringLiteral("shiftMaxPx"), *std::max_element(shifts.cbegin(), shifts.cend()));
    }
    if (!settleTimes.empty()) {
        stats.insert(QStringLiteral("strictSettleP50Ms"), percentile(settleTimes, kP50));
        stats.insert(QStringLiteral("strictSettleP95Ms"), percentile(settleTimes, kP95));
    }
    return stats;
}

QJsonObject runScrollAttempt(const ScrollArea& area, ScrollInjector& injector, const ProbeOptions& options,
                             bool overlayScrollbars, ScrollCaptureSession& session,
                             const ScrollCaptureSession::Attempt& attempt, ScrollAreaSnapshot& changed,
                             const ScrollAreaSnapshot* restartFrom = nullptr)
{
    const auto cancelled = [&] {
        if (stopRequested()) attempt.cancel();
        return attempt.cancelled();
    };
    const auto commit = [&] { return !cancelled() && attempt.beginCommit(); };
    QJsonObject phase{
        {QStringLiteral("method"), QLatin1String(scrollMethodName(*options.method))},
        {QStringLiteral("amount"), options.amount},
        {QStringLiteral("percent"), options.percent},
        {QStringLiteral("postToProcess"), options.postToProcess},
        {QStringLiteral("timeoutMs"), options.timeoutMs},
        {QStringLiteral("strictPairs"), options.strictPairs},
        {QStringLiteral("minStableMs"), FrameSettleDetector::Config{}.minStableMs},
        {QStringLiteral("searchRadius"), options.searchRadius},
    };
    QJsonArray repeats;
    ContentExportSession contentSession(kDefaultMaxScrollContentPixels, options.anchors);
    std::optional<ScrollAreaSnapshot> firstAnchor;
    std::optional<ScrollAreaSnapshot> lastAnchor;
    double anchorScale = 0;
    int anchorTravel = 0;
    if (options.anchors) phase.insert("structuralAnchors", true);
    if (options.chromeVisible) phase.insert("chromeVisible", true);
    const bool chromeDocument = options.chromeVisible && options.automatic;
    if (chromeDocument) phase.insert("chromeGeometry", options.chromeNative ? "native_messaging" : "test_controller");
    AutoScrollSession automatic(options.safariExperiment, chromeDocument);
    std::optional<int> overlayLimit;
    if (options.safariExperiment) phase.insert("safariExperiment", true);
    std::vector<int> contentShifts;
    if (options.automatic) {
        phase.remove("amount");
        phase.insert("automatic", true);
        phase.insert("adaptiveStep", options.adaptive);
        phase.insert("stepLimit", options.repeats);
    }
    std::vector<int> shifts;
    std::vector<qint64> settleTimes;
    const auto parkingPoint = options.contentOutput.isEmpty() ? std::nullopt
        : captureParkingPoint(area.snapshot().bounds);
    phase.insert(QStringLiteral("cursorParkingPoint"), parkingPoint
        ? QJsonValue(QJsonObject{{QStringLiteral("x"), parkingPoint->x()}, {QStringLiteral("y"), parkingPoint->y()}})
        : QJsonValue());
    const bool towardBottom = options.method == ScrollMethod::PatternSetPercent || options.amount >= 0;
    for (int index = 0; index < options.repeats && !cancelled(); ++index) {
        const ScrollAreaSnapshot before = probeSnapshot(area, options, lastAnchor ? &*lastAnchor : nullptr);
        if (restartFrom && index == 0 && !sameRestartDocument(*restartFrom, before)) {
            session.finish(attempt, false);
            phase.insert("contentExport", QJsonObject{{"status", "rejected"}, {"complete", false},
                {"reason", "restart_target_changed"}, {"path", options.contentOutput},
                {"staleFileAtPath", QFile::exists(options.contentOutput)}});
            return phase;
        }
        if (options.anchors && (!before.diagnostics.value("anchorsReady").toBool()
            || (lastAnchor && (lastAnchor->bounds != before.bounds
                || lastAnchor->diagnostics.value("anchorFrames") != before.diagnostics.value("anchorFrames")
                || lastAnchor->position.offset != before.position.offset)))) {
            QString reason = lastAnchor ? QStringLiteral("anchor_discontinuity") : QStringLiteral("anchors_unavailable");
            if (before.diagnostics.contains("chromeBlockFailure")) {
                phase.insert("chromeBlockFailure", before.diagnostics.value("chromeBlockFailure"));
                if (before.diagnostics.contains("chromeBlockRole"))
                    phase.insert("chromeBlockRole", before.diagnostics.value("chromeBlockRole"));
            }
            if (before.diagnostics.value("chromeGeometryRejected").toBool())
                reason = QStringLiteral("chrome_geometry_unverified");
            if (!lastAnchor && options.chromeVisible
                && (before.diagnostics.value("bundleIdentifier") == "com.google.Chrome"
                    || before.diagnostics.value("bundleIdentifier") == "com.google.chrome.for.testing")
                && before.diagnostics.value("anchorItemCount").toInteger() == 0)
                reason = QStringLiteral("chrome_tree_unavailable");
            phase.insert("stoppedOnTargetConflict", index);
            phase.insert("reason", reason);
            if (!options.contentOutput.isEmpty()) {
                phase.insert("contentExport", QJsonObject{{"status", "rejected"}, {"complete", false},
                    {"reason", reason}, {"path", options.contentOutput},
                    {"staleFileAtPath", QFile::exists(options.contentOutput)}});
            }
            phase.insert("repeats", repeats);
            phase.insert("stats", statistics(shifts, settleTimes, int(repeats.size())));
            session.finish(attempt, false);
            return phase;
        }
        ProbeOptions step = options;
        if (options.automatic) {
            step.amount = automatic.nextAmount(before, options.adaptive);
            if (!step.amount) break;
            if (index == 0 && options.safariExperiment && options.adaptive && overlayScrollbars) {
                overlayLimit = safariOverlayStepLimit(before, options.repeats);
                if (overlayLimit) phase.insert("overlayStepLimitPt", *overlayLimit);
            }
            if (index == 0 && chromeDocument && options.adaptive && overlayScrollbars) {
                // Plan against the opposite travel of the overlay thumb.
                // This estimate never participates in endpoint validation.
                constexpr double kRoundedEndAllowancePt = 10;
                const double view = before.bounds.height();
                const double ratio = view / *before.position.contentHeight;
                const int cap = qFloor((view * ratio - kRoundedEndAllowancePt) / (1 + ratio));
                if (cap > 0 && cap * options.repeats >= *before.position.contentHeight - view) {
                    overlayLimit = cap;
                    phase.insert("overlayStepLimitPt", cap);
                }
            }
            if (overlayLimit) {
                step.amount = std::min(step.amount, *overlayLimit);
                if (chromeDocument) {
                    // Split a clipped terminal input instead of leaving a
                    // tiny final shift shorter than the rounded window edge.
                    const double remaining = *before.position.contentHeight
                        - *before.position.offset - before.bounds.height();
                    if (remaining > step.amount && remaining < step.amount * 1.25)
                        step.amount = qCeil(remaining / 2);
                }
            }
        }
        const std::optional<bool> atEnd = towardBottom ? before.position.atBottom : before.position.atTop;
        if (atEnd.value_or(false) && options.method != ScrollMethod::PatternSetPercent) {
            phase.insert(QStringLiteral("stoppedAtEnd"), index);
            break;
        }
        const auto ticket = session.beginStep(attempt);
        if (!ticket) break;
        const auto seed = session.verifiedTop(attempt);
        const auto* verifiedStart = restartFrom && index == 0 ? &seed : nullptr;
        RepeatOutcome outcome = runRepeat(index, area, injector, step, before, parkingPoint, verifiedStart, cancelled);
        if (options.automatic) outcome.json.insert("amount", step.amount);
        if (processCancellation(cancelled) || !session.completeStep(*ticket)) break;
        if (options.anchors && outcome.targetConflict.isEmpty() && outcome.content.pair) {
            if (!firstAnchor) {
                firstAnchor = before;
                anchorScale = outcome.scale;
            }
            anchorTravel += outcome.content.pair->shift;
            ShiftEstimate total;
            total.status = ShiftEstimate::Status::Found;
            total.shift = anchorTravel;
            // Visible sets rotate. Each link already proved the same AX
            // displacement for every shared block. Check accumulated travel
            // independently, even after the initial blocks left the viewport.
            const bool drift = options.chromeVisible
                ? !firstAnchor->position.offset || !outcome.after.position.offset
                    || std::abs((*outcome.after.position.offset - *firstAnchor->position.offset)
                                * anchorScale - anchorTravel) > 0.5
                : !anchorConflict(*firstAnchor, outcome.after, total, anchorScale).isEmpty();
            if (anchorScale != outcome.scale || drift) {
                outcome.targetConflict = QStringLiteral("anchor_accumulated_drift");
                outcome.json.insert("targetConflict", outcome.targetConflict);
                outcome.content = {std::nullopt, outcome.targetConflict, false};
            }
        }
        repeats.append(outcome.json);
        if (options.anchors) lastAnchor = outcome.after;
        if (options.automatic) {
            automatic.accept(outcome.content, outcome.after, outcome.scale);
        } else if (!options.contentOutput.isEmpty()) {
            contentSession.add(index, outcome.content);
        }
        if (outcome.content.pair) contentShifts.push_back(outcome.content.pair->shift);
        if (outcome.shiftPx) {
            shifts.push_back(*outcome.shiftPx);
        }
        if (outcome.strictSettleMs) {
            settleTimes.push_back(*outcome.strictSettleMs);
        }
        if (!outcome.targetConflict.isEmpty()) {
            if (options.restartAtTop && !restartFrom && outcome.targetConflict == "web_height_changed"
                && outcome.strictSettleMs && outcome.after.bounds == before.bounds
                && outcome.after.diagnostics.value("webDocumentVerified").toBool()
                && outcome.after.position.offset && before.position.offset
                && *outcome.after.position.offset > *before.position.offset
                && outcome.after.position.fraction && before.position.fraction
                && *outcome.after.position.fraction > *before.position.fraction) {
                changed = outcome.after;
            }
            phase.insert(QStringLiteral("stoppedOnTargetConflict"), index);
            break;
        }
        if ((options.automatic && automatic.stopped()) || (options.anchors && contentSession.failed())) break;
        waitWithCancellation(options.repeatIntervalMs, cancelled);
    }
    phase.insert(QStringLiteral("repeats"), repeats);
    phase.insert(QStringLiteral("stats"), statistics(shifts, settleTimes, static_cast<int>(repeats.size())));
    session.beginFinalization(attempt);
    if (!options.contentOutput.isEmpty()) {
        const auto verifySegmentEnd = [&](const ScrollContentResult& assembled) {
            if (!lastAnchor || cancelled()) return false;
            const auto last = captureArea(lastAnchor->bounds);
            const auto end = probeSnapshot(area, options, &*lastAnchor);
            if (last.image.isNull() || last.scale != anchorScale || end.bounds != lastAnchor->bounds
                || !end.diagnostics.value("anchorsReady").toBool()
                || end.diagnostics.value("anchorFrames") != lastAnchor->diagnostics.value("anchorFrames"))
                return false;
            QRect body = assembled.contentRect;
            body.setBottom(assembled.image.height() - anchorTravel - 1);
            if (!last.image.rect().contains(body)) return false;
            const auto actual = last.image.copy(body).convertToFormat(QImage::Format_ARGB32);
            return !actual.isNull() && actual == assembled.image.copy(body.translated(0, anchorTravel));
        };
        QJsonObject content = options.automatic
            ? automatic.finish(options.contentOutput, cancelled, [&] { return probeSnapshot(area, options, lastAnchor ? &*lastAnchor : nullptr); },
                               [](const QRect& bounds) { return captureArea(bounds).image; }, commit)
            : contentSession.finish(options.contentOutput, cancelled(), commit, verifySegmentEnd, cancelled);
        if (content.value(QStringLiteral("status")).toString() == QLatin1String("exported")) {
            content.insert(QStringLiteral("stats"), statistics(contentShifts, settleTimes, int(repeats.size())));
        }
        if (options.anchors && !options.automatic) {
            content.insert("complete", false);
            content.insert("scope", "segment");
        }
        phase.insert(QStringLiteral("contentExport"), content);
        if (changed.position.contentHeight && content.value("reason") == "web_height_changed"
            && !cancelled()) {
            if (session.waitForTop(attempt)) return phase;
            phase.insert("restartStatus", "step_limit");
        }
        session.finish(attempt, content.value("status") == "exported");
    } else {
        session.finish(attempt, commit());
    }
    return phase;
}

// A fresh invocation owns all frame buffers. Only the remaining input
// budget and the externally verified top can cross the restart boundary.
QJsonObject runScrollPhase(const ScrollArea& area, ScrollInjector& injector, const ProbeOptions& options,
                           bool overlayScrollbars)
{
    ScrollCaptureSession session;
    const auto attempt = session.start(options.repeats, options.strictPairs, options.restartAtTop);
    ScrollAreaSnapshot changed;
    auto first = runScrollAttempt(area, injector, options, overlayScrollbars, session, attempt, changed);
    if (attempt.state() != ScrollCaptureSession::State::WaitingForTop) return first;

    constexpr int kPollMs = 100;
    err() << "Document height changed. Return the same document to the top within 10 seconds to retry once.\n";
    err().flush();
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ScrollCaptureSession::returnTimeoutMs) {
        waitWithCancellation(kPollMs, stopRequested);
        if (stopRequested()) {
            attempt.cancel();
            break;
        }
        const auto sample = probeSnapshot(area, options);
        const bool matches = sameRestartDocument(changed, sample);
        const bool atTop = sample.position.atTop.value_or(false)
            && sample.position.fraction == 0.0 && sample.position.offset == 0.0;
        const auto image = matches && atTop ? captureArea(sample.bounds).image : QImage{};
        const auto next = session.observeTop(attempt, matches, atTop, image, timer.elapsed());
        if (!matches) {
            first.insert("restartStatus", "document_or_height_changed");
            first.insert("restartObservation", QJsonObject{
                {"documentVerified", sample.diagnostics.value("webDocumentVerified").toBool()},
                {"expectedHeight", *changed.position.contentHeight},
                {"position", toJson(sample.position)}});
            return first;
        }
        if (atTop && image.isNull()) {
            first.insert("restartStatus", "capture_failed");
            return first;
        }
        if (!next) continue;
        ProbeOptions retry = options;
        retry.repeats = session.remaining();
        const auto waitMs = timer.elapsed();
        ScrollAreaSnapshot unused;
        auto second = runScrollAttempt(area, injector, retry, overlayScrollbars, session, *next, unused, &changed);
        second.insert("restartStatus", "restarted");
        second.insert("restartWaitMs", waitMs);
        second.insert("discardedAttempt", first);
        return second;
    }
    session.finish(attempt, false);
    first.insert("restartStatus", attempt.cancelled() ? "cancelled" : "top_not_confirmed");
    return first;
}

QJsonObject screenToJson(const QPoint& point)
{
    QScreen* screen = QGuiApplication::screenAt(point);
    if (!screen) {
        return {};
    }
    return QJsonObject{
        {QStringLiteral("name"), screen->name()},
        {QStringLiteral("devicePixelRatio"), screen->devicePixelRatio()},
        {QStringLiteral("logicalDpi"), screen->logicalDotsPerInch()},
        {QStringLiteral("width"), screen->geometry().width()},
        {QStringLiteral("height"), screen->geometry().height()},
    };
}

bool writeRecord(const QJsonObject& record, const QString& path)
{
    const QByteArray line = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
    out() << line;
    out().flush();
    const bool stdoutOk = out().status() == QTextStream::Ok;
    if (!stdoutOk)
        err() << "cannot write measurement to standard output\n";
    if (path.isEmpty())
        return stdoutOk;

    QFile file(path);
    if (!file.open(QIODevice::Append | QIODevice::Text)
        || file.write(line) != line.size() || !file.flush()) {
        err() << "cannot write " << path << ": " << file.errorString() << '\n';
        return false;
    }
    return stdoutOk;
}

// Shows the area under the cursor while counting down, so the operator can
// check what is about to be measured.
void countdown(ScrollAreaLocator& locator, HighlightOverlay& overlay, const ProbeOptions& options)
{
    QElapsedTimer clock;
    clock.start();
    qint64 lastLocate = -kCountdownLocateMs;
    int lastAnnounced = -1;
    const qint64 totalMs = static_cast<qint64>(options.delaySeconds) * 1000;
    while (clock.elapsed() < totalMs && !stopRequested()) {
        const int remaining = static_cast<int>((totalMs - clock.elapsed() + 999) / 1000);
        if (remaining != lastAnnounced) {
            err() << "measuring in " << remaining << "s...\n";
            err().flush();
            lastAnnounced = remaining;
        }
        if (clock.elapsed() - lastLocate >= kCountdownLocateMs) {
            lastLocate = clock.elapsed();
            LocateOptions locateOptions;
            locateOptions.level = options.level;
            const LocateResult result = locator.locateAt(QCursor::pos(), locateOptions);
            if (result.area) {
                const ScrollAreaSnapshot snapshot = result.area->snapshot();
                overlay.showFor(snapshot.bounds, QStringLiteral("%1s\n%2").arg(remaining).arg(describe(snapshot)));
            } else {
                overlay.hide();
            }
        }
        QCoreApplication::processEvents();
        QThread::msleep(kCountdownPollMs);
    }
    overlay.hide();
    QCoreApplication::processEvents();
    QThread::msleep(kOverlayHideSettleMs);
    QCoreApplication::processEvents();
}

int runMeasure(const ProbeOptions& options)
{
    auto locator = ScrollAreaLocator::create();
    auto injector = ScrollInjector::create();
    HighlightOverlay overlay;
    countdown(*locator, overlay, options);

    const QPoint cursor = QCursor::pos();
    QJsonObject record{
        {QStringLiteral("tool"), QStringLiteral("snaptray-scroll-probe")},
        {QStringLiteral("schema"), kSchemaVersion},
        {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {QStringLiteral("os"), QSysInfo::prettyProductName()},
        {QStringLiteral("kernel"), QSysInfo::kernelVersion()},
        {QStringLiteral("appLabel"), options.appLabel},
        {QStringLiteral("note"), options.note},
        {QStringLiteral("cursor"), QJsonObject{{QStringLiteral("x"), cursor.x()}, {QStringLiteral("y"), cursor.y()}}},
        {QStringLiteral("level"), options.level},
        {QStringLiteral("screen"), screenToJson(cursor)},
        {QStringLiteral("environment"), locator->environment()},
    };

    LocateOptions locateOptions;
    locateOptions.level = options.level;
    locateOptions.maxAttempts = options.attempts;
    locateOptions.verifyWebDocument = options.restartAtTop;
    locateOptions.trackStructureAnchors = options.anchors;
    locateOptions.trackVisibleChromeRows = options.chromeVisible;
    LocateResult located = locator->locateAt(cursor, locateOptions);
    record.insert(QStringLiteral("locate"), locateToJson(located));

    const QList<AccessibilityBoost> boosts = boostsFor(options.axBoost);
    const qint64 targetProcessId = located.processId;
    if (!boosts.isEmpty() && targetProcessId != 0) {
        // Each mode starts from the application's own state, so the results
        // show which request actually builds the tree.
        QJsonArray attempts;
        for (const AccessibilityBoost boost : boosts) {
            if (stopRequested()) {
                break;
            }
            QJsonObject attempt = locator->requestFullAccessibilityTree(targetProcessId, boost);
            QThread::msleep(static_cast<unsigned long>(options.axWaitMs));
            attempt.insert(QStringLiteral("locate"), locateToJson(locator->locateAt(cursor, locateOptions)));
            locator->restoreAccessibility();
            attempts.append(attempt);
            QThread::msleep(static_cast<unsigned long>(options.axWaitMs));
        }
        record.insert(QStringLiteral("accessibilityBoost"), QJsonObject{
            {QStringLiteral("waitMs"), options.axWaitMs},
            {QStringLiteral("attempts"), attempts},
        });
        if (options.method) {
            // Scroll with the tree built; `all` uses both attributes.
            const AccessibilityBoost scrollBoost =
                boosts.size() == 1 ? boosts.first() : AccessibilityBoost::Both;
            record.insert(QStringLiteral("scrollAccessibilityBoost"),
                          locator->requestFullAccessibilityTree(targetProcessId, scrollBoost));
            QThread::msleep(static_cast<unsigned long>(options.axWaitMs));
            located = locator->locateAt(cursor, locateOptions);
        }
    }

    if (options.method && !stopRequested()) {
        if (located.area) {
            const auto style = record.value("environment").toObject().value("preferredScrollerStyle");
            record.insert(QStringLiteral("scroll"), runScrollPhase(*located.area, *injector, options,
                                                                    style == QStringLiteral("overlay")));
        } else {
            QJsonObject skipped{{QStringLiteral("skipped"), QStringLiteral("no scroll area")}};
            if (!options.contentOutput.isEmpty()) {
                skipped.insert(QStringLiteral("contentExport"), QJsonObject{
                    {QStringLiteral("status"), QStringLiteral("rejected")},
                    {QStringLiteral("reason"), QStringLiteral("no_scroll_area")},
                    {QStringLiteral("path"), options.contentOutput},
                    {QStringLiteral("staleFileAtPath"), QFile::exists(options.contentOutput)}});
            }
            record.insert(QStringLiteral("scroll"), skipped);
        }
        QCursor::setPos(cursor);
    }
    locator->restoreAccessibility();

    // A late stop cannot undo a committed PNG. Keep its success record.
    const bool committed = record.value("scroll").toObject().value("contentExport")
        .toObject().value("status") == "exported";
    if (processCancellation(stopRequested) && !committed) {
        err() << "stopped; accessibility attributes restored, no content exported\n";
        return 1;
    }
    if (!writeRecord(record, options.output))
        return 1;
    if (!options.contentOutput.isEmpty()) {
        // The record is written either way, but a requested export that was
        // not produced must not look like success to a calling script.
        const QJsonObject content = record.value(QStringLiteral("scroll")).toObject()
            .value(QStringLiteral("contentExport")).toObject();
        if (content.value(QStringLiteral("status")).toString() != QStringLiteral("exported")) {
            err() << "content export rejected: " << content.value(QStringLiteral("reason")).toString()
                  << "; " << options.contentOutput << " was not written\n";
            return kContentExportRejectedExitCode;
        }
    }
    return 0;
}

int runInspect(const ProbeOptions& options)
{
    auto locator = ScrollAreaLocator::create();
    if (!locator->isAvailable()) {
        err() << "scroll area detection is not available on this platform\n";
        return 1;
    }

    // `all` is a measurement mode; inspect applies both attributes.
    const QList<AccessibilityBoost> boosts = boostsFor(options.axBoost);
    const std::optional<AccessibilityBoost> boost = boosts.isEmpty()
        ? std::nullopt
        : std::optional<AccessibilityBoost>(boosts.size() == 1 ? boosts.first() : AccessibilityBoost::Both);

    auto* overlay = new HighlightOverlay;
    auto* timer = new QTimer(overlay);
    InspectState state(options.level);
    auto refresh = [&locator, &state, overlay, options, boost, boostedProcesses = QSet<qint64>(),
                      lastKey = QString()]() mutable {
        if (stopRequested()) {
            QApplication::quit();
            return;
        }
        if (state.busy()) return;
        LocateOptions locateOptions;
        // Query the innermost area first so moving to a less deeply nested
        // target cannot strand inspect at an invalid outer level.
        LocateResult result = locator->locateAt(QCursor::pos(), locateOptions);
        if (boost && result.processId != 0 && !boostedProcesses.contains(result.processId)) {
            boostedProcesses.insert(result.processId);
            const QJsonObject request = locator->requestFullAccessibilityTree(result.processId, *boost);
            out() << "accessibility boost for pid " << result.processId << ": "
                  << QJsonDocument(request).toJson(QJsonDocument::Compact) << '\n';
            out().flush();
            QThread::msleep(static_cast<unsigned long>(options.axWaitMs));
            result = locator->locateAt(QCursor::pos(), locateOptions);
        }
        state.updateLevels(result.area ? result.area->snapshot().availableLevels : 0);
        if (result.area && state.level() != 0) {
            locateOptions.level = state.level();
            result = locator->locateAt(QCursor::pos(), locateOptions);
        }
        // Print only when the area itself changes. Position changes go to
        // the overlay label: printing them into the terminal under the
        // cursor would scroll it and loop forever.
        QString key;
        QString line;
        if (result.area) {
            const ScrollAreaSnapshot snapshot = result.area->snapshot();
            line = describe(snapshot);
            overlay->showFor(snapshot.bounds, line);
            const QRect& b = snapshot.bounds;
            key = QStringLiteral("%1|%2|%3|%4,%5,%6,%7")
                      .arg(snapshot.processId).arg(snapshot.role).arg(snapshot.level)
                      .arg(b.x()).arg(b.y()).arg(b.width()).arg(b.height());
        } else {
            overlay->hide();
            line = QStringLiteral("%1: %2").arg(QLatin1String(locateStatusName(result.status)), result.detail);
            key = line;
        }
        if (key != lastKey) {
            out() << line << '\n';
            out().flush();
            lastKey = key;
        }
    };
    QObject::connect(timer, &QTimer::timeout, overlay, [&] { refresh(); });

    // Do not initialize the product's hotkeys/settings in this developer tool.
    // Owner destruction unregisters every shortcut, including partial failure.
    auto* measureTimer = new QTimer(overlay);
    QElapsedTimer pending;
    QObject::connect(measureTimer, &QTimer::timeout, overlay, [&] {
        constexpr int kModifierReleaseTimeoutMs = 3000;
        if (stopRequested()) {
            measureTimer->stop();
            state.endMeasurement();
            err() << "measurement cancelled: stop requested\n";
            err().flush();
            return;
        }
        const auto modifiers = SnapTray::currentPhysicalKeyboardModifiers();
        if (pending.elapsed() >= kModifierReleaseTimeoutMs) {
            measureTimer->stop();
            state.endMeasurement();
            QStringList held;
            if (modifiers.testFlag(Qt::ControlModifier)) held << QStringLiteral("Control");
            if (modifiers.testFlag(Qt::AltModifier)) held << QStringLiteral("Alt");
            if (modifiers.testFlag(Qt::ShiftModifier)) held << QStringLiteral("Shift");
            if (modifiers.testFlag(Qt::MetaModifier)) held << QStringLiteral("Meta");
            err() << "measurement cancelled: modifier release timed out after " << kModifierReleaseTimeoutMs
                  << " ms; reported modifiers: " << (held.isEmpty() ? QStringLiteral("none") : held.join('+')) << '\n';
            err().flush();
            return;
        }
        if (modifiers != Qt::NoModifier) return;
        measureTimer->stop();
        timer->stop();
        overlay->hide();
        auto measurement = options;
        measurement.measure = true;
        measurement.level = state.level();
        measurement.delaySeconds = 0;
        measurement.repeats = 1;
        // Inspect owns any accessibility boost until it exits.
        measurement.axBoost.clear();
        const int result = runMeasure(measurement);
        err() << "inspect measurement exit code: " << result << '\n';
        err().flush();
        state.endMeasurement();
        timer->start(kInspectIntervalMs);
    });
    const auto registerShortcut = [&](const QString& sequence, std::function<void()> callback) {
        if (SnapTray::HotkeyManager::registerSessionShortcut(sequence, overlay, std::move(callback))) return true;
        err() << "inspect shortcut unavailable: " << sequence
              << "; invalid/unsupported shortcut or OS registration failure (possibly a conflict)\n";
        err().flush();
        return false;
    };
    const auto ignored = [&](const char* action) {
        if (const char* reason = state.ignoredReason()) {
            err() << action << " ignored: " << reason << '\n';
            err().flush();
            return true;
        }
        return false;
    };
    const auto cycle = [&](int direction) {
        refresh();
        if (ignored("level change")) return;
        state.cycle(direction);
        refresh();
    };
    // A conflicting optional binding must not disable passive inspection.
    // Keep a working global stop shortcut mandatory for interactive measurement.
    if (!registerShortcut(QStringLiteral("Ctrl+Alt+Shift+Q"), [] { requestStop(0); })) {
        delete overlay;
        locator->restoreAccessibility();
        return 1;
    }
    const bool upRegistered = registerShortcut(QStringLiteral("Ctrl+Alt+Shift+Up"), [&] { cycle(1); });
    const bool downRegistered = registerShortcut(QStringLiteral("Ctrl+Alt+Shift+Down"), [&] { cycle(-1); });
    const bool measureRegistered = registerShortcut(QStringLiteral("Ctrl+Alt+Shift+M"), [&] {
        refresh();
        if (ignored("measure") || !state.beginMeasurement()) return;
        pending.start();
        measureTimer->start(kCountdownPollMs);
    });
    err() << "Hover over a scroll area. ";
    if (upRegistered) err() << "Ctrl+Alt+Shift+Up: outer; ";
    if (downRegistered) err() << "Ctrl+Alt+Shift+Down: inner; ";
    if (measureRegistered) err() << "Ctrl+Alt+Shift+M: measure once after releasing modifiers; ";
    err() << "Ctrl+Alt+Shift+Q or Ctrl+C: quit.\n";
    err().flush();
    timer->start(kInspectIntervalMs);
    const int code = QApplication::exec();
    delete overlay;
    locator->restoreAccessibility();
    return code;
}

bool sameOutputFile(const QString& first, const QString& second)
{
    const QFileInfo a(first), b(second);
    std::error_code error;
    if (std::filesystem::equivalent(a.filesystemAbsoluteFilePath(), b.filesystemAbsoluteFilePath(), error))
        return true; // Includes existing hard links.
    // The files may not exist yet. Resolve symlinks in the existing parents.
    const auto resolved = [](const QFileInfo& file) {
        std::error_code ec;
        const auto path = std::filesystem::weakly_canonical(file.filesystemAbsoluteFilePath(), ec);
        return ec ? file : QFileInfo(path);
    };
    return resolved(a) == resolved(b);
}

std::optional<ProbeOptions> parseOptions(const QApplication& app, QCommandLineParser& parser)
{
    QStringList methodNames;
    for (ScrollMethod method : ScrollInjector::create()->supportedMethods()) {
        methodNames << QLatin1String(scrollMethodName(method));
    }
    const QCommandLineOption level(QStringLiteral("level"), QStringLiteral("Nested scroll area to use; 0 is innermost."),
                                   QStringLiteral("n"), QStringLiteral("0"));
    const QCommandLineOption delay(QStringLiteral("delay"), QStringLiteral("Seconds before measuring."),
                                   QStringLiteral("seconds"), QString::number(kDefaultDelaySeconds));
    const QCommandLineOption attempts(QStringLiteral("attempts"), QStringLiteral("Accessibility queries before giving up."),
                                      QStringLiteral("n"), QString::number(kDefaultAttempts));
    const QCommandLineOption axBoost(QStringLiteral("ax-boost"),
                                     QStringLiteral("macOS: ask the target to build its full accessibility tree "
                                                    "(manual, enhanced, both; measure also takes all) and locate "
                                                    "again. Restored on exit."),
                                     QStringLiteral("mode"));
    const QCommandLineOption enableAx(QStringLiteral("enable-ax"), QStringLiteral("Same as --ax-boost all."));
    const QCommandLineOption axWait(QStringLiteral("ax-wait"),
                                    QStringLiteral("Milliseconds to wait after an accessibility boost."),
                                    QStringLiteral("ms"), QString::number(kDefaultAxWaitMs));
    const QCommandLineOption scroll(QStringLiteral("scroll"),
                                    QStringLiteral("Also measure scrolling with this method: %1.").arg(methodNames.join(QStringLiteral(", "))),
                                    QStringLiteral("method"));
    const QCommandLineOption chromeNative(QStringLiteral("chrome-native"),
        QStringLiteral("Label --chrome-geometry samples from the development Native Messaging host."));
    const QCommandLineOption chromeGeometry(QStringLiteral("chrome-geometry"),
        QStringLiteral("Controlled Chrome test only. Require live root geometry on stdin with --auto-capture."));
    const QCommandLineOption chromeVisible(QStringLiteral("chrome-visible"),
        QStringLiteral("Chrome experiment: track overlapping visible blocks for fixed-repeat segments."));
    const QCommandLineOption anchors(QStringLiteral("ax-anchors"),
        QStringLiteral("Require three stable Finder rows or Chrome character ranges."));
    const QCommandLineOption adaptive(QStringLiteral("adaptive-step"),
        QStringLiteral("Choose bounded step sizes from viewport and remaining travel in automatic mode."));
    const QCommandLineOption restartAtTop(QStringLiteral("restart-at-top"),
        QStringLiteral("Safari experiment: wait for an external return to the top after one height change."));
    const QCommandLineOption safariExperiment(QStringLiteral("safari-experiment"),
        QStringLiteral("Require Safari web origin, scrollbar and visual corroboration with --auto-capture."));
    const QCommandLineOption automatic(QStringLiteral("auto-capture"),
        QStringLiteral("macOS experiment: require a verified top-to-bottom content export."));
    const QCommandLineOption amount(QStringLiteral("amount"),
                                    QStringLiteral("Pixels (macOS), wheel units (wheel-delta) or increments; positive scrolls down."),
                                    QStringLiteral("n"), QString::number(kDefaultAmount));
    const QCommandLineOption percent(QStringLiteral("percent"), QStringLiteral("Target for pattern-set-percent."),
                                     QStringLiteral("p"), QStringLiteral("0"));
    const QCommandLineOption repeats(QStringLiteral("repeats"), QStringLiteral("Scrolls to measure."),
                                     QStringLiteral("n"), QString::number(kDefaultRepeats));
    const QCommandLineOption postToProcess(QStringLiteral("post-to-process"),
                                           QStringLiteral("macOS: deliver with CGEventPostToPid instead of moving the cursor."));
    const QCommandLineOption timeout(QStringLiteral("timeout"), QStringLiteral("Settle timeout in ms."),
                                     QStringLiteral("ms"), QString::number(kDefaultTimeoutMs));
    const QCommandLineOption strictPairs(QStringLiteral("strict-pairs"), QStringLiteral("Identical frame pairs for a strict settle."),
                                         QStringLiteral("n"), QStringLiteral("1"));
    const QCommandLineOption searchRadius(QStringLiteral("search-radius"), QStringLiteral("Pixels around the reported shift to search."),
                                          QStringLiteral("px"), QString::number(kDefaultSearchRadius));
    const QCommandLineOption interval(QStringLiteral("interval"), QStringLiteral("Pause between scrolls in ms."),
                                      QStringLiteral("ms"), QString::number(kDefaultRepeatIntervalMs));
    const QCommandLineOption output(QStringLiteral("output"), QStringLiteral("Append JSON lines to this file."),
                                    QStringLiteral("file"));
    const QCommandLineOption framesDirectory(QStringLiteral("frames-dir"),
        QStringLiteral("Save lossless before/after frame pairs for diagnosis (after settle timing)."), QStringLiteral("directory"));
    const QCommandLineOption contentOutput(QStringLiteral("content-output"),
        QStringLiteral("Opt-in: export a common, exactly aligned scrolling content rectangle as PNG (downward only)."),
        QStringLiteral("png"));
    const QCommandLineOption appLabel(QStringLiteral("app-label"), QStringLiteral("Name of the case, e.g. \"Chrome sticky header\"."),
                                      QStringLiteral("text"));
    const QCommandLineOption note(QStringLiteral("note"), QStringLiteral("Free-form note for the record."), QStringLiteral("text"));

    parser.setApplicationDescription(QStringLiteral("Probe system-reported scroll areas and programmatic scrolling (#265)."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("command"), QStringLiteral("inspect (default) or measure"));
    parser.addOptions({chromeNative, chromeGeometry, chromeVisible, anchors, restartAtTop, adaptive, safariExperiment, automatic, level, delay, attempts, axBoost, enableAx, axWait, scroll, amount, percent, repeats, postToProcess, timeout,
                       strictPairs, searchRadius, interval, output, framesDirectory, contentOutput, appLabel, note});
    parser.process(app);

    ProbeOptions options;
    const QStringList positional = parser.positionalArguments();
    const QString command = positional.value(0, QStringLiteral("inspect"));
    if (positional.size() > 1 || (command != QLatin1String("inspect") && command != QLatin1String("measure"))) {
        return std::nullopt;
    }
    options.measure = command == QLatin1String("measure");
    options.level = std::max(0, parser.value(level).toInt());
    options.delaySeconds = std::max(0, parser.value(delay).toInt());
    options.attempts = std::max(1, parser.value(attempts).toInt());
    options.axBoost = parser.isSet(axBoost) ? parser.value(axBoost)
                    : parser.isSet(enableAx) ? kAxBoostAll : QString();
    if (!options.axBoost.isEmpty() && boostsFor(options.axBoost).isEmpty()) {
        err() << "unsupported --ax-boost mode; use manual, enhanced, both or all\n";
        return std::nullopt;
    }
    options.axWaitMs = std::max(0, parser.value(axWait).toInt());
    options.amount = parser.value(amount).toInt();
    options.percent = parser.value(percent).toDouble();
    options.repeats = std::max(1, parser.value(repeats).toInt());
    options.postToProcess = parser.isSet(postToProcess);
    options.timeoutMs = std::max(1, parser.value(timeout).toInt());
    options.strictPairs = std::max(1, parser.value(strictPairs).toInt());
    options.searchRadius = std::max(0, parser.value(searchRadius).toInt());
    options.repeatIntervalMs = std::max(0, parser.value(interval).toInt());
    options.output = parser.value(output);
    options.framesDirectory = parser.value(framesDirectory);
    options.contentOutput = parser.value(contentOutput);
    options.appLabel = parser.value(appLabel);
    options.note = parser.value(note);
    if (parser.isSet(scroll)) {
        options.method = scrollMethodFromName(parser.value(scroll));
        if (!options.method || !methodNames.contains(parser.value(scroll))) {
            err() << "unsupported --scroll method; available: " << methodNames.join(QStringLiteral(", ")) << '\n';
            return std::nullopt;
        }
    }
    options.chromeVisible = parser.isSet(chromeVisible);
    if (options.chromeVisible && (parser.isSet(automatic) || parser.isSet(anchors)
        || parser.isSet(safariExperiment) || !options.measure || options.level != 0
        || !methodNames.contains(QStringLiteral("wheel-pixels-continuous")))) {
        err() << "--chrome-visible requires macOS measure at level 0 without other capture strategies\n";
        return std::nullopt;
    }
    options.chromeNative = parser.isSet(chromeNative);
    if (options.chromeNative && !parser.isSet(chromeGeometry)) {
        err() << "--chrome-native requires --chrome-geometry\n";
        return std::nullopt;
    }
    if (parser.isSet(chromeGeometry)) {
        if (!parser.isSet(automatic) || parser.isSet(anchors) || parser.isSet(safariExperiment)
            || options.level != 0) {
            err() << "--chrome-geometry requires standalone level 0 --auto-capture\n";
            return std::nullopt;
        }
        options.chromeVisible = true;
    }
    options.anchors = parser.isSet(anchors) || options.chromeVisible;
    if (options.anchors && (!options.measure || parser.isSet(safariExperiment)
        || !methodNames.contains(QStringLiteral("wheel-pixels-continuous")))) {
        err() << "--ax-anchors requires macOS measure without --safari-experiment\n";
        return std::nullopt;
    }
    options.adaptive = parser.isSet(adaptive);
    if (options.adaptive && !parser.isSet(automatic)) {
        err() << "--adaptive-step requires --auto-capture\n";
        return std::nullopt;
    }
    options.safariExperiment = parser.isSet(safariExperiment);
    options.restartAtTop = parser.isSet(restartAtTop);
    if (options.restartAtTop && !options.safariExperiment) {
        err() << "--restart-at-top requires --safari-experiment\n";
        return std::nullopt;
    }
    if (options.safariExperiment && !parser.isSet(automatic)) {
        err() << "--safari-experiment requires --auto-capture\n";
        return std::nullopt;
    }
    if (!options.output.isEmpty() && !options.contentOutput.isEmpty()
        && sameOutputFile(options.output, options.contentOutput)) {
        err() << "PNG and JSON destinations must be separate\n";
        return std::nullopt;
    }
    if (!options.framesDirectory.isEmpty() && QFileInfo::exists(options.framesDirectory)
        && !QFileInfo(options.framesDirectory).isDir()) {
        err() << "--frames-dir must name a directory\n";
        return std::nullopt;
    }
    if (parser.isSet(automatic)) {
        if (!options.measure || options.contentOutput.isEmpty() || options.method || parser.isSet(amount)
            || parser.isSet(percent) || options.postToProcess || !options.axBoost.isEmpty()
            || !methodNames.contains(QStringLiteral("wheel-pixels-continuous"))) {
            err() << "--auto-capture requires macOS measure --content-output and selects its own input method and amount\n";
            return std::nullopt;
        }
        options.automatic = true;
        options.method = ScrollMethod::WheelPixelsContinuous;
        options.repeats = parser.isSet(repeats) ? parser.value(repeats).toInt() : kMaxAutoSteps;
        if (options.repeats < 1 || options.repeats > kMaxAutoSteps) {
            err() << "--auto-capture requires --repeats between 1 and " << kMaxAutoSteps << '\n';
            return std::nullopt;
        }
    }
    if (!options.contentOutput.isEmpty() && (!options.measure || !options.method)) {
        err() << "--content-output requires measure and --scroll\n";
        return std::nullopt;
    }
    if (!options.contentOutput.isEmpty()) {
        if (options.method != ScrollMethod::PatternSetPercent && options.amount <= 0) {
            err() << "--content-output requires a positive --amount (downward scrolling)\n";
            return std::nullopt;
        }
        const QString pathError = contentOutputPathError(options.contentOutput);
        if (!pathError.isEmpty()) {
            err() << "invalid --content-output: " << pathError << '\n';
            return std::nullopt;
        }
    }
    return options;
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    QCommandLineParser parser;
    const std::optional<ProbeOptions> options = parseOptions(app, parser);
    if (!options) {
        parser.showHelp(2);
    }
    return options->measure ? runMeasure(*options) : runInspect(*options);
}
