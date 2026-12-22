#include <QtTest>

#include <QGuiApplication>
#include <QQuickItem>
#include <QPainter>
#include <QQuickView>
#include <QTemporaryDir>

#include "qml/RecordingPreviewBackend.h"
#include "qml/VideoPlaybackItem.h"
#include "recording/CursorTimeline.h"
#include "settings/RecordingSettingsManager.h"
#include "video/IVideoTranscoder.h"

// Zoom editing in the preview (#161): backend rules and the real QML.
namespace {

const QSize kFrame(1920, 1080);

// Clicks in two separate places, five seconds apart.
QString writeClicks(const QTemporaryDir& dir)
{
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
    SnapTray::CursorTimelineInfo info;
    info.frameSize = kFrame;
    info.clicksAvailable = true;
    writer.open(info);
    writer.addSample({0, QPoint(300, 300), true, 0});
    writer.addButton({2000, Qt::LeftButton, true, QPoint(300, 300), false});
    writer.addButton({2080, Qt::LeftButton, false, QPoint(300, 300), false});
    writer.addSample({4000, QPoint(1500, 800), true, 0});
    writer.addSample({6000, QPoint(1500, 800), true, 0});
    writer.addButton({7000, Qt::LeftButton, true, QPoint(1500, 800), false});
    writer.addButton({7080, Qt::LeftButton, false, QPoint(1500, 800), false});
    writer.finish();
    return video;
}

class NoFilterTranscoder : public IVideoTranscoder
{
public:
    VideoTranscodeResult transcode(const VideoTranscodeRequest&, const ProgressCallback&) override { return {}; }
    VideoFileProbe probe(const QString&) override { return {}; }
};

} // namespace

class tst_RecordingPreviewZoom : public QObject
{
    Q_OBJECT

private slots:
    void cameraBlurControlsPreviewAndExport();
    void manualFocusOverridesAutoFollowStart();
    void automaticallyZoomsOnlyFreshRecordingOnce();
    void followPreviewAndExportAgree();
    void exportReusesPreparedFollowPath();
    void mp4FollowIgnoresAnimatedLoopReturn();
    void followComposesWithEdits();
    void autoZoomKeepsTheUsersZooms();
    void autoZoomNeverLeavesAStaleSelection();
    void withoutPointerDataOnlyManualZoom();
    void rangeEditsStayLegal();
    void formatsThatCannotDrawDisableZoom();
    void previewControls();
    void addZoomNeverChangesExistingZooms();
    void pendingZoomTimesApplyOnSave();
    void zoomedPictureStaysInItsFrame();
    void typedTimesStayWithTheirZoom();
};

void tst_RecordingPreviewZoom::cameraBlurControlsPreviewAndExport()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.updateVideoSize(kFrame);
    backend.updateDuration(12000);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(backend.addZoomAt(2000) >= 0);
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY(([&] {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = qobject_cast<QQuickView*>(window);
        }
        return view != nullptr;
    })());
    auto* player = view->rootObject()->findChild<VideoPlaybackItem*>("previewVideoPlayer");
    auto* control = view->rootObject()->findChild<QQuickItem*>("previewCameraMotionBlur");
    QVERIFY(player && control);
    backend.setCameraMotionBlur(2);
    QTRY_VERIFY(player->cameraEffectsEnabled());
    backend.setZoomReduceMotion(true);
    QTRY_VERIFY(!player->cameraEffectsEnabled());
    QVERIFY(!control->isEnabled());
    backend.undo();
    QTRY_VERIFY(player->cameraEffectsEnabled());
    backend.undo();
    QCOMPARE(backend.cameraMotionBlur(), 0);
    QTRY_VERIFY(!player->cameraEffectsEnabled());
    backend.redo();
    QCOMPARE(backend.cameraMotionBlur(), 2);
    QTRY_VERIFY(player->cameraEffectsEnabled());
}

void tst_RecordingPreviewZoom::automaticallyZoomsOnlyFreshRecordingOnce()
{
    QTemporaryDir dir;
    auto& settings = RecordingSettingsManager::instance();
    const bool previous = settings.autoZoomOnOpen();
    const auto restore = qScopeGuard([&] { settings.setAutoZoomOnOpen(previous); });
    settings.setAutoZoomOnOpen(true);
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.autoZoomNewRecording();
    backend.updateVideoSize(kFrame);
    backend.updateDuration(12000);
    QTRY_VERIFY(backend.automaticZoomCount() > 0);
    QVERIFY(backend.canUndo());
    backend.undo();
    QCOMPARE(backend.zoomSegments().size(), 0);
    backend.autoZoomNewRecording();
    QCoreApplication::processEvents();
    QCOMPARE(backend.zoomSegments().size(), 0);
    backend.redo();
    QVERIFY(!backend.zoomSegments().isEmpty());
    backend.dismissAutomaticZoom(true);
    QVERIFY(!settings.autoZoomOnOpen());

    settings.setAutoZoomOnOpen(true);
    RecordingPreviewBackend reopened(writeClicks(dir));
    reopened.updateVideoSize(kFrame);
    reopened.updateDuration(12000);
    QCoreApplication::processEvents();
    QVERIFY(reopened.zoomSegments().isEmpty()); // never armed for old recordings

    settings.setAutoZoomOnOpen(false);
    RecordingPreviewBackend disabled(writeClicks(dir));
    disabled.autoZoomNewRecording();
    disabled.updateVideoSize(kFrame);
    disabled.updateDuration(12000);
    QCoreApplication::processEvents();
    QVERIFY(disabled.zoomSegments().isEmpty());
}

void tst_RecordingPreviewZoom::manualFocusOverridesAutoFollowStart()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(backend.generateAutoZoom() > 0);
    QVERIFY(backend.zoomTrack().segments().front().followStart.has_value());
    backend.setZoomFocusFromView(0, QPointF(960, 540), QRectF(QPointF(), QSizeF(kFrame)));
    const auto segment = backend.zoomTrack().segments().front();
    QVERIFY(!segment.followStart.has_value());
    QCOMPARE(segment.focus, QPointF(960, 540));
    QVERIFY(segment.manual);
    QCOMPARE(backend.preparedZoom()->viewportAt(segment.startMs, QRectF(QPointF(), QSizeF(kFrame))).center(), segment.focus);
    backend.undo();
    QVERIFY(backend.zoomTrack().segments().front().followStart.has_value());
}

void tst_RecordingPreviewZoom::followPreviewAndExportAgree()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    SnapTray::ZoomSegment segment{0, 10000, 2.0, QPointF(300, 300), true};
    segment.follow = true;
    backend.editZoom([&](SnapTray::ZoomTrack& track) { track.setSegments({segment}); });
    backend.setShowCursor(false);
    const auto filter = backend.effectsFrameFilter();
    QImage source(kFrame, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x) source.setPixel(x, y, qRgb(x % 256, y % 256, (x+y) % 256));
    const QList<qint64> times{0, 1000, 2000, 6000, 7000, 9000, 10000, 7000, 2000};
    for (qint64 ms : times) {
        const QRectF view = backend.zoomViewportInView(ms, QRectF(QPointF(), QSizeF(kFrame)));
        QImage expected(kFrame, source.format());
        QPainter painter(&expected);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(expected.rect()), source, view);
        painter.end();
        QImage exported = source;
        filter(exported, ms, ms + 33);
        QCOMPARE(exported, expected);
    }
    backend.setZoomFollow(0, false);
    QVERIFY(!backend.zoomSegments().first().toMap().value("follow").toBool());
    QVERIFY(backend.zoomSegments().first().toMap().value("manual").toBool());
    const auto fixed = backend.zoomViewportInView(7000, QRectF(QPointF(), QSizeF(kFrame)));
    QCOMPARE(fixed, backend.zoomViewportInView(2000, QRectF(QPointF(), QSizeF(kFrame))));
    backend.undo();
    QVERIFY(backend.zoomSegments().first().toMap().value("follow").toBool());
}

void tst_RecordingPreviewZoom::exportReusesPreparedFollowPath()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    SnapTray::ZoomSegment segment{0, 10000, 2.0, QPointF(300, 300), true};
    segment.follow = true;
    backend.editZoom([&](SnapTray::ZoomTrack& track) { track.setSegments({segment}); });
    const auto prepared = backend.preparedZoom();
    const auto owners = prepared.use_count();
    {
        const auto filter = backend.effectsFrameFilter();
        // The export filter must retain the existing prepared path rather
        // than recomputing the 125 Hz follow simulation on the GUI thread.
        QCOMPARE(prepared.use_count(), owners + 1);
    }
    QCOMPARE(prepared.use_count(), owners);
}

void tst_RecordingPreviewZoom::followComposesWithEdits()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    backend.setShowCursor(false);
    backend.m_cropRect = QRect(100, 100, 1600, 900);
    backend.m_trimStart = 500;
    backend.m_trimEnd = 9500;
    backend.m_timeline.splits = {3000, 6000};
    backend.m_timeline.parts = {{false, 1.0}, {true, 1.0}, {false, 2.0}};
    SnapTray::ZoomSegment segment{0, 10000, 2.0, QPointF(300, 300), true};
    segment.follow = true;
    backend.editZoom([&](SnapTray::ZoomTrack& track) { track.setSegments({segment}); });
    backend.m_redaction.masks.push_back({QRect(200, 200, 300, 300), 0, 10000});
    SnapTray::OverlaySegment title;
    title.text = QStringLiteral("Form entry");
    title.fadeMs = 0;
    backend.m_overlays.segments.push_back(title);
    const auto filter = backend.effectsFrameFilter();
    QImage source(kFrame, QImage::Format_RGB32);
    source.fill(Qt::white);
    const QRectF bounds(backend.m_cropRect);
    for (qint64 ms : {500, 2000, 6000, 7000, 9000, 6000, 2000}) {
        QImage masked = source;
        backend.m_redaction.apply(masked, ms, QRectF(QPointF(), QSizeF(kFrame)));
        masked = masked.copy(backend.m_cropRect);
        const QRectF view = backend.zoomViewportInView(ms, QRectF(QPointF(), QSizeF(kFrame)));
        QImage expected(masked.size(), masked.format());
        QPainter painter(&expected);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(QRectF(expected.rect()), masked, view.translated(-bounds.topLeft()));
        painter.end();
        backend.m_overlays.paint(expected, ms);
        QImage exported = source.copy(backend.m_cropRect);
        filter(exported, ms, ms + 33);
        QCOMPARE(exported, expected);
    }
}

void tst_RecordingPreviewZoom::autoZoomKeepsTheUsersZooms()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    // GIF draws zooms on every platform (MP4 only where the transcoder can).
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(backend.autoZoomAvailable());
    QCOMPARE(backend.generateAutoZoom(), 2);
    QCOMPARE(backend.zoomSegments().size(), 2);
    QVERIFY(!backend.zoomSegments().first().toMap().value(QStringLiteral("manual")).toBool());
    // A zoom is a look, not a footage edit, but it is drawn: the export re-encodes.
    QVERIFY(!backend.hasEdits());
    QVERIFY(backend.effectsActive() || !backend.zoomAvailable());

    // The user changes the second one; regenerating replaces only the first.
    backend.setZoomScale(1, 3.0);
    QVERIFY(backend.zoomSegments().at(1).toMap().value(QStringLiteral("manual")).toBool());
    QCOMPARE(backend.generateAutoZoom(), 1);
    QCOMPARE(backend.zoomSegments().size(), 2);
    QCOMPARE(backend.zoomSegments().at(1).toMap().value(QStringLiteral("scale")).toDouble(), 3.0);

    // Regenerating gave the same automatic zoom: no new undo step. Undo and
    // redo walk through zoom changes like crop and trim.
    backend.undo();
    QCOMPARE(backend.zoomSegments().at(1).toMap().value(QStringLiteral("scale")).toDouble(), 2.0);
    backend.redo();
    QCOMPARE(backend.zoomSegments().at(1).toMap().value(QStringLiteral("scale")).toDouble(), 3.0);
    // "Reset Crop and Trim" keeps zooms.
    backend.setTrimStart(500);
    backend.commitTrimEdit();
    backend.resetEdits();
    QCOMPARE(backend.zoomSegments().size(), 2);
}

// Auto Zoom rebuilds the segments, so a kept index could name another zoom
// (#218): an automatic zoom's selection is dropped, a manual one follows its
// segment.
void tst_RecordingPreviewZoom::autoZoomNeverLeavesAStaleSelection()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QCOMPARE(backend.generateAutoZoom(), 2);
    backend.setSelectedZoom(1);
    QCOMPARE(backend.selectedZoom(), 1);
    QCOMPARE(backend.generateAutoZoom(), 2);
    QCOMPARE(backend.selectedZoom(), -1);

    // A manual zoom stays selected on the same segment.
    backend.setZoomScale(1, 3.0);
    backend.setSelectedZoom(1);
    QCOMPARE(backend.generateAutoZoom(), 1);
    QVERIFY(backend.selectedZoom() >= 0);
    const QVariantMap selected = backend.zoomSegments().at(backend.selectedZoom()).toMap();
    QVERIFY(selected.value(QStringLiteral("manual")).toBool());
    QCOMPARE(selected.value(QStringLiteral("scale")).toDouble(), 3.0);
    backend.setZoomScale(0, 3.0);
    QCOMPARE(backend.generateAutoZoom(), 0);
    QVERIFY(backend.autoZoomResult().contains(QStringLiteral("overlap")));
}

void tst_RecordingPreviewZoom::withoutPointerDataOnlyManualZoom()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(!backend.autoZoomAvailable());
    QCOMPARE(backend.generateAutoZoom(), 0); // nothing invented
    QVERIFY(backend.zoomSegments().isEmpty());
    QVERIFY(backend.zoomAvailable());
    QCOMPARE(backend.addZoomAt(4000), 0);
    QCOMPARE(backend.selectedZoom(), 0);
    // Centred on the picture without a pointer to follow.
    QCOMPARE(backend.zoomTrack().segments().front().focus, QPointF(960, 540));
    QVERIFY(backend.zoomTrack().segments().front().manual);
    backend.removeZoom(0);
    QVERIFY(backend.zoomSegments().isEmpty());
    QCOMPARE(backend.selectedZoom(), -1);
}

void tst_RecordingPreviewZoom::rangeEditsStayLegal()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(backend.zoomAvailable());
    // A zoom added at the playhead follows the pointer there.
    QCOMPARE(backend.addZoomAt(1000), 0);
    QCOMPARE(backend.zoomTrack().segments().front().focus, QPointF(300, 300));
    QCOMPARE(backend.addZoomAt(6000), 1);
    QVERIFY(!backend.setZoomRange(0, 1000, 6500)); // into the next one
    QVERIFY(!backend.setZoomRange(0, 1000, 1200)); // too short to see
    QVERIFY(!backend.setZoomRange(5, 0, 1000));    // no such zoom
    QVERIFY(backend.setZoomRange(0, 500, 5000));
    QCOMPARE(backend.zoomTrack().segments().front().endMs, qint64(5000));
}

void tst_RecordingPreviewZoom::formatsThatCannotDrawDisableZoom()
{
    auto restore = qScopeGuard([] { RecordingPreviewBackend::transcoderFactoryOverride() = {}; });
    RecordingPreviewBackend::transcoderFactoryOverride() = [] {
        return std::unique_ptr<IVideoTranscoder>(new NoFilterTranscoder);
    };
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.updateVideoSize(kFrame);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QVERIFY(!backend.zoomAvailable());
    QVERIFY(!backend.cursorEffectsAvailable());
    QCOMPARE(backend.addZoomAt(1000), -1);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(backend.zoomAvailable()); // drawn in the shared GIF/WebP loop
}

void tst_RecordingPreviewZoom::previewControls()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.show();
    QQuickView* view = nullptr;
    QVERIFY(QTest::qWaitFor([&view] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = qobject_cast<QQuickView*>(window);
        }
        return view != nullptr;
    }, 5000));
    QVERIFY(QTest::qWaitForWindowExposed(view));
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(backend.zoomAvailable()); // GIF: on every platform
    // Repeater delegates are only reachable through the visual tree.
    std::function<QQuickItem*(QQuickItem*, const QString&)> walk = [&walk](QQuickItem* item, const QString& name) -> QQuickItem* {
        if (item->objectName() == name) return item;
        for (QQuickItem* child : item->childItems()) {
            if (QQuickItem* found = walk(child, name)) return found;
        }
        return nullptr;
    };
    const auto find = [view, &walk](const QString& name) { return walk(view->contentItem(), name); };
    QQuickItem* autoZoom = nullptr;
    QVERIFY(QMetaObject::invokeMethod(find(QStringLiteral("previewAddEffect")), "clicked"));
    QTRY_VERIFY((autoZoom = find(QStringLiteral("previewAutoZoom"))) && autoZoom->isVisible() && autoZoom->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(autoZoom, "clicked"));
    QCOMPARE(backend.zoomSegments().size(), 2);

    // Bars on the timeline; selecting one swaps the format row for its editor.
    QTRY_VERIFY(find(QStringLiteral("previewZoomSegment1")));
    QQuickItem* panel = find(QStringLiteral("previewZoomPanel"));
    QVERIFY(panel && !panel->isVisible());
    // Every control stays reachable at the 640 px minimum width (#176 review).
    view->resize(640, 480);
    const auto allInside = [view](QQuickItem* row) {
        for (QQuickItem* child : row->childItems()) {
            if (!child->isVisible() || child->width() <= 0) continue;
            const QRectF r = child->mapRectToScene(QRectF(0, 0, child->width(), child->height()));
            if (r.left() < 0 || r.right() > view->width()) return false;
        }
        return true;
    };
    QTRY_VERIFY(allInside(find(QStringLiteral("previewFormatRow"))));
    QQuickItem* video = find(QStringLiteral("previewVideoPlayer"));
    QVERIFY(video);
    const qreal videoHeight = video->height();
    backend.setSelectedZoom(1);
    QTRY_VERIFY(panel->isVisible());
    QTRY_VERIFY(allInside(panel));
    // Swapping the (wrapped) format row for the editor keeps the video still.
    QCOMPARE(video->height(), videoHeight);
    QQuickItem* follow = find(QStringLiteral("previewZoomFollow"));
    QVERIFY(follow);
    QVERIFY(follow->isVisible());
    QVERIFY(follow->property("on").toBool());
    QVERIFY(QMetaObject::invokeMethod(follow, "clicked"));
    QVERIFY(!backend.zoomTrack().segments().at(1).follow);
    backend.setZoomReduceMotion(true);
    QVERIFY(!follow->isEnabled());
    backend.setZoomReduceMotion(false);
    QQuickItem* scale = find(QStringLiteral("previewZoomScale2")); // 2.5x
    QVERIFY(scale);
    QVERIFY(QMetaObject::invokeMethod(scale, "clicked"));
    QCOMPARE(backend.zoomTrack().segments().at(1).scale, 2.5);
    QVERIFY(QMetaObject::invokeMethod(find(QStringLiteral("editorReturnToProject")), "clicked"));
    QCOMPARE(backend.selectedZoom(), -1);
    QTRY_VERIFY(!panel->isVisible());
    backend.requestDiscard();
}

void tst_RecordingPreviewZoom::addZoomNeverChangesExistingZooms()
{
    // PR #176 review: adding just before an existing zoom trimmed or deleted it.
    QTemporaryDir dir;
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(kFrame);
    backend.updateDuration(20000);
    QCOMPARE(backend.addZoomAt(5000), 0);
    QVERIFY(backend.setZoomRange(0, 5000, 6000));
    const auto existing = backend.zoomTrack().segments().front();
    // Just before it: fits the free time, the existing zoom stays as it was.
    QCOMPARE(backend.addZoomAt(4300), 0);
    QCOMPARE(backend.selectedZoom(), 0); // the one inserted
    QCOMPARE(backend.zoomTrack().segments().size(), size_t(2));
    QCOMPARE(backend.zoomTrack().segments()[0].startMs, qint64(4300));
    QCOMPARE(backend.zoomTrack().segments()[0].endMs, qint64(5000));
    QCOMPARE(backend.zoomTrack().segments()[1], existing);
    // Too little room, or inside an existing zoom: nothing changes.
    QCOMPARE(backend.addZoomAt(4900), -1);
    QCOMPARE(backend.addZoomAt(5500), -1);
    QCOMPARE(backend.zoomTrack().segments().size(), size_t(2));
    QCOMPARE(backend.zoomTrack().segments()[1], existing);
}

void tst_RecordingPreviewZoom::pendingZoomTimesApplyOnSave()
{
    // PR #176 review: Save does not take focus, so a zoom time typed but not
    // confirmed was ignored and the export used the old range.
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    // Save stops at the free-space check: reaching it offers a retry.
    RecordingPreviewBackend::freeBytesForPathOverride() = [](const QString&) { return qint64(0); };
    auto restore = qScopeGuard([] { RecordingPreviewBackend::freeBytesForPathOverride() = {}; });
    backend.show();
    QQuickView* view = nullptr;
    QVERIFY(QTest::qWaitFor([&view] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = qobject_cast<QQuickView*>(window);
        }
        return view != nullptr;
    }, 5000));
    QVERIFY(QTest::qWaitForWindowExposed(view));
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QCOMPARE(backend.generateAutoZoom(), 2);
    backend.setSelectedZoom(0);
    const auto first = backend.zoomTrack().segments().at(0);
    QQuickItem* start = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewZoomStartField"));
    QQuickItem* end = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewZoomEndField"));
    QVERIFY(start && end);
    QTRY_VERIFY(start->isVisible());

    // Invalid: the save stops, nothing changes, the field says why.
    start->setProperty("text", QStringLiteral("nonsense"));
    start->setProperty("edited", true);
    QVERIFY(!backend.canRetrySave());
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "saveWithCrop"));
    QVERIFY(!backend.canRetrySave());
    QVERIFY(start->property("invalid").toBool());
    QCOMPARE(backend.zoomTrack().segments().at(0), first);

    // Both ends typed (a range that only works with both): applied, then saved.
    const qint64 newStart = first.startMs + 200;
    const qint64 newEnd = first.endMs + 400;
    start->setProperty("text", backend.formatPreciseTime(newStart));
    end->setProperty("text", backend.formatPreciseTime(newEnd));
    end->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "saveWithCrop"));
    QCOMPARE(backend.zoomTrack().segments().at(0).startMs, newStart);
    QCOMPARE(backend.zoomTrack().segments().at(0).endMs, newEnd);
    QVERIFY(!start->property("edited").toBool());
    QVERIFY(!end->property("edited").toBool());
    QVERIFY(backend.canRetrySave());
    backend.requestDiscard();
}

void tst_RecordingPreviewZoom::zoomedPictureStaysInItsFrame()
{
    // PR #176 review: letterboxed and zoomed, the enlarged video painted into
    // the margins, showing what the export leaves out.
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.show();
    QQuickView* view = nullptr;
    QVERIFY(QTest::qWaitFor([&view] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = qobject_cast<QQuickView*>(window);
        }
        return view != nullptr;
    }, 5000));
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QQuickItem* video = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewVideoPlayer"));
    QVERIFY(video);
    // A very wide picture is letterboxed at any window size the screen allows
    // (a tall window does not fit every CI display).
    const QSize wide(1920, 400);
    QImage frame(wide, QImage::Format_ARGB32_Premultiplied);
    frame.fill(QColor(255, 0, 0));
    QVERIFY(QMetaObject::invokeMethod(video, "onFrameReady", Qt::DirectConnection, Q_ARG(QImage, frame)));
    backend.updateVideoSize(wide);
    backend.updateDuration(10000);
    QTRY_VERIFY(!video->property("contentRect").toRectF().isEmpty());
    const auto isRed = [](QRgb c) { return qRed(c) > 200 && qGreen(c) < 60 && qBlue(c) < 60; };
    // Stage coordinates, through an item the zoom does not transform.
    QQuickItem* stage = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewVideoClickArea"));
    QVERIFY(stage);
    const auto pixelAt = [view, stage](const QPointF& stagePoint) {
        const QImage shot = view->grabWindow();
        const qreal dpr = view->width() > 0 ? qreal(shot.width()) / view->width() : shot.devicePixelRatio();
        const QPointF p = stage->mapToScene(stagePoint) * dpr;
        return shot.pixel(int(p.x()), int(p.y()));
    };
    QTRY_VERIFY(video->property("contentRect").toRectF().top() > 40);
    const QRectF content = video->property("contentRect").toRectF();
    QVERIFY(content.bottom() < video->height() - 40);
    const QPointF inside = content.topLeft() + QPointF(20, 20); // clear of the play button
    // Both margins: the zoom frames the pointer, clamped at an edge of the
    // picture, so the enlarged rest of the frame reaches past the other edge.
    const QPointF above(content.center().x(), content.top() - 20);
    const QPointF below(content.center().x(), content.bottom() + 20);
    QTRY_VERIFY(isRed(pixelAt(inside)));
    QVERIFY(!isRed(pixelAt(above)) && !isRed(pixelAt(below)));

    QVERIFY(backend.addZoomAt(0) >= 0);
    QTRY_VERIFY(view->rootObject()->property("zoomFactor").toReal() > 1.5);
    QTRY_VERIFY(isRed(pixelAt(inside)));
    QVERIFY2(!isRed(pixelAt(above)) && !isRed(pixelAt(below)), "the zoomed video spills into the letterbox margin");
    backend.requestDiscard();
}

void tst_RecordingPreviewZoom::typedTimesStayWithTheirZoom()
{
    // PR #176 review: a rejected time typed for one zoom stayed in the
    // shared fields when another zoom was selected, and Save then applied
    // it to that zoom. Switching zooms drops the stale text; Done applies
    // what was typed for the zoom being edited.
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    RecordingPreviewBackend::freeBytesForPathOverride() = [](const QString&) { return qint64(0); };
    auto restore = qScopeGuard([] { RecordingPreviewBackend::freeBytesForPathOverride() = {}; });
    backend.show();
    QQuickView* view = nullptr;
    QVERIFY(QTest::qWaitFor([&view] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview"))
                view = qobject_cast<QQuickView*>(window);
        }
        return view != nullptr;
    }, 5000));
    QVERIFY(QTest::qWaitForWindowExposed(view));
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    QVERIFY(backend.addZoomAt(1000) >= 0);
    QVERIFY(backend.addZoomAt(6000) >= 0);
    QCOMPARE(backend.zoomTrack().segments().size(), size_t(2));
    QVERIFY(backend.setZoomRange(0, 1000, 3000));
    QVERIFY(backend.setZoomRange(1, 6000, 8000));
    QQuickItem* end = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewZoomEndField"));
    QVERIFY(end);
    backend.setSelectedZoom(0);
    QTRY_VERIFY(end->isVisible());
    // 7000 for the first zoom overlaps the second: rejected.
    end->setProperty("text", backend.formatPreciseTime(7000));
    end->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(end, "editingFinished"));
    QVERIFY(end->property("invalid").toBool());
    QCOMPARE(backend.zoomTrack().segments().at(0).endMs, qint64(3000));

    backend.setSelectedZoom(1);
    QTRY_COMPARE(end->property("text").toString(), backend.formatPreciseTime(8000));
    QVERIFY(!end->property("edited").toBool());
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "saveWithCrop"));
    QCOMPARE(backend.zoomTrack().segments().at(1).endMs, qint64(8000));
    QCOMPARE(backend.zoomTrack().segments().at(0).endMs, qint64(3000));

    // Done applies a valid typed end to the zoom being edited.
    end->setProperty("text", backend.formatPreciseTime(8500));
    end->setProperty("edited", true);
    QQuickItem* done = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("editorReturnToProject"));
    QVERIFY(done);
    QVERIFY(QMetaObject::invokeMethod(done, "clicked"));
    QCOMPARE(backend.zoomTrack().segments().at(1).endMs, qint64(8500));
    QCOMPARE(backend.selectedZoom(), -1);
    backend.requestDiscard();
}

QTEST_MAIN(tst_RecordingPreviewZoom)
#include "tst_RecordingPreviewZoom.moc"

void tst_RecordingPreviewZoom::mp4FollowIgnoresAnimatedLoopReturn()
{
    QTemporaryDir dir;
    RecordingPreviewBackend backend(writeClicks(dir));
    backend.updateVideoSize(kFrame);
    backend.updateDuration(10000);
    SnapTray::ZoomSegment segment{0, 10000, 2.0, QPointF(300, 300), true};
    segment.follow = true;
    backend.editZoom([&](SnapTray::ZoomTrack& track) { track.setSegments({segment}); });
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    const auto ordinary = backend.preparedZoom();
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.setLoopBack(true);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    const auto withPersistedLoop = backend.preparedZoom();
    for (qint64 at : {9300, 9500, 9750, 9999})
        QCOMPARE(withPersistedLoop->viewportAt(at, backend.zoomBounds()), ordinary->viewportAt(at, backend.zoomBounds()));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    const auto animated = backend.preparedZoom();
    QVERIFY(animated->viewportAt(9750, backend.zoomBounds()) != ordinary->viewportAt(9750, backend.zoomBounds()));
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QCOMPARE(backend.preparedZoom()->viewportAt(9750, backend.zoomBounds()), ordinary->viewportAt(9750, backend.zoomBounds()));
}
