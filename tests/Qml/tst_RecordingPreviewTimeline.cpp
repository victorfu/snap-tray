#include <QtTest>

#include <QGuiApplication>
#include <QDataStream>
#include <QFile>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>

#include <functional>

#include "IVideoEncoder.h"
#include "qml/RecordingPreviewBackend.h"
#include "recording/AudioTracks.h"
#include "recording/CursorTimeline.h"

// Cuts and speed changes in the preview (#185) against the real QML.
class tst_RecordingPreviewTimeline : public QObject
{
    Q_OBJECT

private slots:
    void buttonsAndKeysEditTheTimeline();
    void editingRangeKeepsShortcuts();
    void playbackFollowsTheEdit();
    void splitFollowsTheWholeDrag();
    void overlaysAreShownAndReachable();
    void leavingOverlayTextRestoresShortcuts();
    void deleteSelectedShapeOrAudioClip_data();
    void deleteSelectedShapeOrAudioClip();
    void addingEffectReplacesShapeOrAudioSelection_data();
    void addingEffectReplacesShapeOrAudioSelection();

private:
    static QQuickView* openPreview(RecordingPreviewBackend& backend);
    static QQuickItem* item(QQuickView* view, const char* name);
    static QQuickItem* delegate(QQuickView* view, const QString& name);
    static bool seek(QQuickView* view, qint64 ms);
};

namespace {
bool writeRecording(const QString& path)
{
    std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
    if (!encoder || !encoder->start(path, QSize(160, 90), 10)) return false;
    QImage frame(QSize(160, 90), QImage::Format_ARGB32);
    for (int i = 0; i < 20; ++i) {
        frame.fill(QColor::fromHsv(i * 18, 200, 200));
        const qint64 before = encoder->framesWritten();
        QElapsedTimer wait;
        wait.start();
        do {
            encoder->writeFrame(frame, i * 100);
            if (encoder->framesWritten() != before) break;
            QTest::qWait(5);
        } while (wait.elapsed() < 2000);
    }
    // macOS and Windows finish asynchronously.
    QSignalSpy finishedSpy(encoder.get(), &IVideoEncoder::finished);
    encoder->finish();
    if (finishedSpy.isEmpty() && !finishedSpy.wait(10000)) return false;
    return finishedSpy.first().at(0).toBool();
}

bool writeAudio(const QString& path)
{
    namespace AudioTracks = SnapTray::AudioTracks;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QByteArray pcm(AudioTracks::kSampleRate * AudioTracks::kBytesPerFrame, '\0');
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + pcm.size());
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(AudioTracks::kChannels)
           << quint32(AudioTracks::kSampleRate)
           << quint32(AudioTracks::kSampleRate * AudioTracks::kBytesPerFrame)
           << quint16(AudioTracks::kBytesPerFrame) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(pcm.size());
    return stream.writeRawData(pcm.constData(), pcm.size()) == pcm.size()
        && stream.status() == QDataStream::Ok;
}
} // namespace

QQuickView* tst_RecordingPreviewTimeline::openPreview(RecordingPreviewBackend& backend)
{
    backend.show();
    QQuickView* view = nullptr;
    const auto find = [&view] {
        for (QWindow* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview")) {
                view = qobject_cast<QQuickView*>(window);
            }
        }
        return view != nullptr;
    };
    if (!QTest::qWaitFor(find, 5000)) return nullptr;
    return QTest::qWaitForWindowExposed(view) ? view : nullptr;
}

QQuickItem* tst_RecordingPreviewTimeline::item(QQuickView* view, const char* name)
{
    return view->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name));
}

QQuickItem* tst_RecordingPreviewTimeline::delegate(QQuickView* view, const QString& name)
{
    // Repeater delegates are only reachable through the visual tree.
    std::function<QQuickItem*(QQuickItem*)> walk = [&](QQuickItem* node) -> QQuickItem* {
        if (node->objectName() == name) return node;
        for (QQuickItem* child : node->childItems()) {
            if (QQuickItem* found = walk(child)) return found;
        }
        return nullptr;
    };
    return walk(view->contentItem());
}

bool tst_RecordingPreviewTimeline::seek(QQuickView* view, qint64 ms)
{
    QQuickItem* player = item(view, "previewVideoPlayer");
    if (!player) return false;
    QMetaObject::invokeMethod(player, "pause");
    QMetaObject::invokeMethod(player, "seek", Q_ARG(qint64, ms));
    return QTest::qWaitFor([player, ms] { return qAbs(player->property("position").toLongLong() - ms) <= 100; }, 5000);
}

void tst_RecordingPreviewTimeline::leavingOverlayTextRestoresShortcuts()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QVERIFY(seek(view, 500));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewAddText"), "clicked"));
    auto* field = item(view, "previewOverlayText");
    auto* back = item(view, "editorReturnToProject");
    QVERIFY(field && back);
    QTRY_VERIFY(field->isVisible() && back->isVisible());
    view->requestActivate();
    field->forceActiveFocus();
    QTRY_VERIFY(field->hasActiveFocus());
    const QString original = field->property("text").toString();
    QTest::keyClick(view, Qt::Key_S);
    QVERIFY(field->property("text").toString() != original);
    QVERIFY(backend.timelineSplits().isEmpty());
    QVERIFY(view->rootObject()->property("textEntryActive").toBool());
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                      back->mapToScene(back->boundingRect().center()).toPoint());
    QTRY_COMPARE(backend.selectedOverlay(), -1);
    QVERIFY(!view->rootObject()->property("textEntryActive").toBool());
    QTest::keyClick(view, Qt::Key_S);
    QCOMPARE(backend.timelineSplits().size(), 1);
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(backend.timelineSplits().isEmpty());
    QVERIFY(seek(view, 500));
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_VERIFY(item(view, "previewVideoPlayer")->property("playing").toBool());
}

void tst_RecordingPreviewTimeline::editingRangeKeepsShortcuts()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("range.mp4");
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle,
                 {20, 20}, {100, 60}, {0, 0, 160, 90}), 0);
    auto* segment = delegate(view, "previewShapeSegment0");
    QVERIFY(segment);
    const auto before = backend.shapes();
    segment->forceActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(segment, "rangeEdited", Q_ARG(double, 300), Q_ARG(double, 1500)));
    QVERIFY(backend.shapes() != before);
    QCoreApplication::processEvents();
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    QTRY_COMPARE(backend.shapes(), before);
    backend.requestDiscard();
}

void tst_RecordingPreviewTimeline::buttonsAndKeysEditTheTimeline()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);

    QQuickItem* split = item(view, "previewSplit");
    QQuickItem* cut = item(view, "previewPartCut");
    QQuickItem* speed = item(view, "previewPartSpeed");
    QVERIFY(split && cut && speed);
    QVERIFY(split->isEnabled());
    QVERIFY(!cut->isEnabled()); // nothing to cut out of a single part

    QVERIFY(seek(view, 500));
    QVERIFY(QMetaObject::invokeMethod(split, "clicked"));
    QCOMPARE(backend.timelineSplits().size(), 1);
    QTRY_VERIFY(delegate(view, QStringLiteral("previewTimelineSplit0")));
    QTRY_VERIFY(cut->isEnabled());
    // The playhead is at the start of part 1: cut it.
    QVERIFY(QMetaObject::invokeMethod(cut, "clicked"));
    QVERIFY(backend.timelineEdit().parts[1].deleted);
    QVERIFY(backend.hasTimelineEdits());
    QCOMPARE(backend.outputDuration(), 500);
    // The clip inspector edits the selected clip: a cut one has no speed.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectPart", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(!speed->isEnabled());

    // Part 0 at 2x.
    QVERIFY(seek(view, 200));
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectPart", Q_ARG(QVariant, 0)));
    QTRY_VERIFY(speed->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(speed, "activated", Q_ARG(int, 3)));
    QCOMPARE(backend.timelineEdit().parts[0].speed, 2.0);
    QCOMPARE(backend.outputDuration(), 250);

    // Keys: S splits at the playhead, Delete cuts the part there.
    QVERIFY(seek(view, 1200));
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_S);
    QCOMPARE(backend.timelineSplits().size(), 2);
    // The part the playhead is in (the seek lands on a frame near 1200 ms).
    const qint64 at = item(view, "previewVideoPlayer")->property("position").toLongLong();
    const int part = backend.timelinePartAt(at);
    const bool wasDeleted = backend.timelineEdit().parts[size_t(part)].deleted;
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(backend.timelineEdit().parts[size_t(part)].deleted, !wasDeleted);
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(backend.timelineEdit().parts[size_t(part)].deleted, wasDeleted);

    // Undo walks back one edit at a time; reset clears them all.
    backend.undo();
    QCOMPARE(backend.timelineEdit().parts[size_t(part)].deleted, !wasDeleted);
    backend.undo();
    backend.undo();
    QCOMPARE(backend.timelineSplits().size(), 1);
    backend.redo();
    QCOMPARE(backend.timelineSplits().size(), 2);
    QVERIFY(backend.hasEdits());
    backend.resetEdits();
    QVERIFY(backend.timelineEdit().isEmpty());
    QVERIFY(!backend.hasTimelineEdits());
    QCOMPARE(backend.outputDuration(), backend.duration());
    backend.requestDiscard();
}

void tst_RecordingPreviewTimeline::playbackFollowsTheEdit()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    // The exported length follows cuts and speeds, not only the trim
    // (PR #199 review): its notification fires for each.
    QSignalSpy outputLength(&backend, &RecordingPreviewBackend::outputDurationChanged);
    QVERIFY(backend.splitAt(500));
    QVERIFY(backend.splitAt(1500));
    backend.setPartDeleted(1, true);
    QVERIFY(outputLength.count() >= 1);
    QCOMPARE(backend.trimmedDuration(), backend.duration() - 1000);
    outputLength.clear();
    backend.undo();
    QVERIFY(outputLength.count() >= 1);
    backend.redo();
    backend.setPartSpeed(2, 2.0);
    QCOMPARE(backend.playbackTarget(800), 1500);
    QCOMPARE(backend.playbackTarget(300), 300);
    QCOMPARE(backend.playbackSpeedAt(1700), 2.0);
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(player);
    // Playing into the cut part jumps over it, at the next part's speed.
    QVERIFY(seek(view, 400));
    QMetaObject::invokeMethod(player, "play");
    QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() >= 1500, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(player->property("playbackRate").toReal(), 2.0, 2000);
    QMetaObject::invokeMethod(player, "pause");

    // PR #199 review: a 4x part asks for more than any player plays. The
    // preview plays it at the player's limit, never re-requesting it in a loop.
    backend.setPartSpeed(2, 4.0);
    QCOMPARE(backend.playbackSpeedAt(1700), 4.0);
    QVERIFY(seek(view, 1600));
    QMetaObject::invokeMethod(player, "play");
    QTRY_COMPARE_WITH_TIMEOUT(player->property("playbackRate").toReal(), 2.0, 2000);
    QTest::qWait(300);
    QVERIFY(player->property("playbackRate").toReal() <= 2.0);
    QMetaObject::invokeMethod(player, "pause");

    // Every part cut (cut one, then join it with the kept one: the join
    // keeps the earlier part's cut): playing stops instead of seeking back
    // forever.
    backend.setPartDeleted(0, true);
    backend.removeSplit(1);
    QCOMPARE(backend.playbackTarget(backend.trimStart()), qint64(-1));
    QMetaObject::invokeMethod(player, "play");
    QTRY_VERIFY_WITH_TIMEOUT(!player->property("playing").toBool(), 3000);
    backend.requestDiscard();
}

void tst_RecordingPreviewTimeline::deleteSelectedShapeOrAudioClip_data()
{
    QTest::addColumn<bool>("audio");
    QTest::addColumn<int>("key");
    QTest::addColumn<bool>("split");
    for (bool audio : {false, true}) {
        for (int key : {Qt::Key_Delete, Qt::Key_Backspace}) {
            for (bool split : {false, true}) {
                const QByteArray name = QByteArray(audio ? "audio" : "shape")
                    + (key == Qt::Key_Delete ? "-delete" : "-backspace")
                    + (split ? "-split" : "-whole");
                QTest::newRow(name.constData()) << audio << key << split;
            }
        }
    }
}

void tst_RecordingPreviewTimeline::deleteSelectedShapeOrAudioClip()
{
    QFETCH(bool, audio);
    QFETCH(int, key);
    QFETCH(bool, split);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QVERIFY(seek(view, 200));
    if (split) QVERIFY(backend.splitAt(1000));

    if (audio) {
        // Import a real one-second PCM asset so the shortcut exercises the
        // same selected clip and delegate as an audio import in the editor.
        const QString wav = dir.filePath(QStringLiteral("audio.wav"));
        QVERIFY(writeAudio(wav));
        backend.addAudioClip(QUrl::fromLocalFile(wav));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.importingAudio(), 20000);
        // A headless host can report unavailable preview audio output after
        // a successful import. These keyboard cases require the imported
        // asset, not an output device; playback has its own integration test.
        QCOMPARE(backend.audioClips().size(), 1);
        QVERIFY(backend.audioClips().first().toMap()["durationMs"].toLongLong() > 0);
    } else {
        QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle,
                     {20, 20}, {100, 60}, {0, 0, 160, 90}), 0);
    }
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectEffect",
                Q_ARG(QVariant, audio ? "audioClip" : "shape"), Q_ARG(QVariant, 0)));
    QCOMPARE(audio ? backend.selectedAudioClip() : backend.selectedShape(), 0);
    const auto timeline = backend.timelineEdit();
    const qint64 duration = backend.outputDuration();
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key(key));
    QVERIFY(backend.timelineEdit() == timeline);
    QCOMPARE(backend.outputDuration(), duration);
    QCOMPARE(audio ? backend.audioClips().size() : backend.shapes().size(), 0);
    QCOMPARE(audio ? backend.selectedAudioClip() : backend.selectedShape(), -1);
    backend.undo();
    QCOMPARE(audio ? backend.audioClips().size() : backend.shapes().size(), 1);
    QVERIFY(backend.timelineEdit() == timeline);
    backend.requestDiscard();
}

void tst_RecordingPreviewTimeline::addingEffectReplacesShapeOrAudioSelection_data()
{
    QTest::addColumn<bool>("audio");
    QTest::addColumn<QString>("effect");
    for (bool audio : {false, true}) {
        for (const char* effect : {"zoom", "mask", "text", "image", "pointerHide"}) {
            const QByteArray name = QByteArray(audio ? "audio-to-" : "shape-to-") + effect;
            QTest::newRow(name.constData()) << audio << QString::fromLatin1(effect);
        }
    }
}

void tst_RecordingPreviewTimeline::addingEffectReplacesShapeOrAudioSelection()
{
    QFETCH(bool, audio);
    QFETCH(QString, effect);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
    SnapTray::CursorTimelineInfo info;
    info.frameSize = {160, 90};
    QVERIFY(writer.open(info));
    writer.addSample({0, {30, 30}, true, 0});
    writer.addSample({1900, {80, 50}, true, 0});
    QVERIFY(writer.finish());
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    auto* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QVERIFY(seek(view, 200));
    QVERIFY(backend.splitAt(1000));
    if (audio) {
        const QString wav = dir.filePath(QStringLiteral("audio.wav"));
        QVERIFY(writeAudio(wav));
        backend.addAudioClip(QUrl::fromLocalFile(wav));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.importingAudio(), 20000);
        QCOMPARE(backend.audioClips().size(), 1);
        backend.setSelectedAudioClip(0);
    } else {
        QCOMPARE(backend.addShapeFromView(ShapeParameters::Rectangle,
                     {20, 20}, {100, 60}, {0, 0, 160, 90}), 0);
        backend.setSelectedShape(0);
    }
    QCOMPARE(view->rootObject()->property("inspectorKind").toString(),
             audio ? QStringLiteral("audioClip") : QStringLiteral("shape"));
    const auto timeline = backend.timelineEdit();
    if (effect == "image") {
        QImage logo(16, 16, QImage::Format_ARGB32);
        logo.fill(Qt::white);
        const QString path = dir.filePath(QStringLiteral("logo.png"));
        QVERIFY(logo.save(path));
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "prepareNewEffect"));
        QCOMPARE(backend.addImageOverlay(QUrl::fromLocalFile(path)), 0);
    } else if (effect == "pointerHide") {
        QCOMPARE(backend.addPointerHideAt(200), 0);
    } else {
        const char* button = effect == "zoom" ? "previewAddZoom"
            : effect == "mask" ? "previewAddMask" : "previewAddText";
        QVERIFY(item(view, button));
        QVERIFY(QMetaObject::invokeMethod(item(view, button), "clicked"));
    }
    QCOMPARE(backend.selectedShape(), -1);
    QCOMPARE(backend.selectedAudioClip(), -1);
    QCOMPARE(view->rootObject()->property("inspectorKind").toString(), effect);
    const auto addedCount = [&]() {
        if (effect == "zoom") return backend.zoomSegments().size();
        if (effect == "mask") return backend.masks().size();
        if (effect == "pointerHide") return backend.pointerHiddenRanges().size();
        return backend.overlays().size();
    };
    QCOMPARE(addedCount(), 1);
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(addedCount(), 0);
    QCOMPARE(audio ? backend.audioClips().size() : backend.shapes().size(), 1);
    QVERIFY(backend.timelineEdit() == timeline);
    backend.undo();
    QCOMPARE(addedCount(), 1);
    // Selecting the original effect also clears the other type's selection.
    if (effect == "zoom") backend.setSelectedZoom(0);
    else if (effect == "mask") backend.setSelectedMask(0);
    else if (effect == "pointerHide") backend.setSelectedPointerHide(0);
    else backend.setSelectedOverlay(0);
    QCOMPARE(view->rootObject()->property("inspectorKind").toString(), effect);
    if (audio) backend.setSelectedAudioClip(0);
    else backend.setSelectedShape(0);
    QCOMPARE(backend.selectedZoom(), -1);
    QCOMPARE(backend.selectedMask(), -1);
    QCOMPARE(backend.selectedOverlay(), -1);
    QCOMPARE(backend.selectedPointerHide(), -1);
    if (effect == "zoom") {
        // An unsuccessful Add keeps the previous selection and inspector.
        QVERIFY(QMetaObject::invokeMethod(item(view, "previewAddZoom"), "clicked"));
        QCOMPARE(audio ? backend.selectedAudioClip() : backend.selectedShape(), 0);
        QCOMPARE(addedCount(), 1);
    }
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(audio ? backend.audioClips().size() : backend.shapes().size(), 0);
    QCOMPARE(addedCount(), 1);
    QVERIFY(backend.timelineEdit() == timeline);
    backend.requestDiscard();
}

// PR #199 review: moving a split changed the model on the first move, which
// rebuilt the boundary's delegate and ended the drag there. It now follows
// the pointer to the release and is one undo step.
void tst_RecordingPreviewTimeline::splitFollowsTheWholeDrag()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QMetaObject::invokeMethod(item(view, "previewVideoPlayer"), "pause");
    const qint64 start = backend.duration() / 4;
    QVERIFY(backend.splitAt(start));
    QQuickItem* split = nullptr;
    QTRY_VERIFY((split = delegate(view, QStringLiteral("previewTimelineSplit0"))) != nullptr && split->width() > 0);
    QTRY_VERIFY(split->isVisible());
    const QPointF center = split->mapToScene(QPointF(split->width() / 2, split->height() / 2));
    QPoint at = center.toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, at);
    constexpr int kSteps = 8;
    constexpr int kStepPx = 12;
    for (int i = 0; i < kSteps; ++i) {
        at.rx() += kStepPx;
        QTest::mouseMove(view, at);
        QTest::qWait(10);
    }
    // Not changed until the release: the delegate under the pointer stays.
    QCOMPARE(backend.timelineEdit().splits.front(), start);
    QVERIFY(delegate(view, QStringLiteral("previewTimelineSplit0")) == split);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, at);
    const qint64 moved = backend.timelineEdit().splits.front();
    // Most of the way the pointer went, far more than one step.
    QVERIFY2(moved > start, qPrintable(QStringLiteral("%1 -> %2").arg(start).arg(moved)));
    QQuickItem* track = delegate(view, QStringLiteral("previewTimelineSplit0"));
    QVERIFY(track);
    const qreal pxPerMs = qreal(kStepPx * kSteps) / qMax<qint64>(1, moved - start);
    QVERIFY2(moved - start > (kStepPx * 3) / pxPerMs - 1,
             qPrintable(QStringLiteral("moved %1 ms").arg(moved - start)));
    const QPointF after = track->mapToScene(QPointF(track->width() / 2, 0));
    QVERIFY2(qAbs(after.x() - at.x()) <= 3, qPrintable(QStringLiteral("%1 vs %2").arg(after.x()).arg(at.x())));
    // Undo takes the move back (with the split made by this test just before).
    QVERIFY(backend.canUndo());
    backend.undo();
    const auto& splits = backend.timelineEdit().splits;
    QVERIFY(splits.empty() || splits.front() == start);
    backend.requestDiscard();
}

// PR #201 review: a new title is shown past its fade-in (not invisible at its
// start), and a whole-recording image bar over a title's bar does not hide
// it: each click moves to the next overlay under the pointer.
void tst_RecordingPreviewTimeline::overlaysAreShownAndReachable()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("recording.mp4"));
    if (!writeRecording(video)) QSKIP("No native encoder for the fixture recording");
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY_WITH_TIMEOUT(backend.duration() > 0, 10000);
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(seek(view, 500));
    const qint64 start = player->property("position").toLongLong();
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewAddText"), "clicked"));
    QCOMPARE(backend.selectedOverlay(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(player->property("position").toLongLong() >= start + 300, 5000);
    const qint64 shown = player->property("position").toLongLong();
    QVERIFY2(backend.overlayTrack().segments[0].opacityAt(shown) > 0.5, qPrintable(QString::number(shown)));

    QImage logo(16, 16, QImage::Format_ARGB32);
    logo.fill(Qt::white);
    const QString logoPath = dir.filePath(QStringLiteral("logo.png"));
    QVERIFY(logo.save(logoPath));
    QCOMPARE(backend.addImageOverlay(QUrl::fromLocalFile(logoPath)), 1); // the whole recording
    QQuickItem* titleBar = nullptr;
    QTRY_VERIFY((titleBar = delegate(view, QStringLiteral("previewOverlaySegment0"))) != nullptr && titleBar->width() > 0);
    QQuickItem* imageBar = delegate(view, QStringLiteral("previewOverlaySegment1"));
    QVERIFY(imageBar);
    QVERIFY(titleBar->mapToScene(QPointF()).y() != imageBar->mapToScene(QPointF()).y());
    backend.setSelectedOverlay(-1);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                     titleBar->mapToScene(QPointF(titleBar->width() / 2, titleBar->height() / 2)).toPoint());
    QCOMPARE(backend.selectedOverlay(), 0);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                     imageBar->mapToScene(QPointF(imageBar->width() / 2, imageBar->height() / 2)).toPoint());
    QCOMPARE(backend.selectedOverlay(), 1);
    backend.requestDiscard();
}

QTEST_MAIN(tst_RecordingPreviewTimeline)
#include "tst_RecordingPreviewTimeline.moc"
