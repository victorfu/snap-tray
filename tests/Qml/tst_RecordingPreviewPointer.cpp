#include <QtTest>

#include <QGuiApplication>
#include <QPainter>
#include <QKeySequence>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QScopeGuard>

#include <functional>

#include "PreviewKeyboard.h"
#include "qml/RecordingPreviewBackend.h"
#include "qml/RecordingCursorOverlay.h"
#include "recording/CursorTimeline.h"
#include "recording/KeyTimeline.h"
#include "recording/AudioTracks.h"
#include "settings/RecordingSettingsManager.h"

// The preview's pointer controls (#160) against the real QML.
class tst_RecordingPreviewPointer : public QObject
{
    Q_OBJECT

private slots:
    void loopBackIsAnimatedOnly();
    void clickStyleControlsPersistAndUndo();
    void controlsFollowThePointerData();
    void controlsHiddenWithoutPointerData();
    void pointerProvenance();
    void overlayFollowsEachFrameTime();
    void springOverlayInvalidatesWithEdits();
    void advancedPointerOptions();
    void keysPanelEditsTheHints();
    void overlayPanelEditsText();
    void audioPanelMixesTheTracks();

private:
    static QQuickView* openPreview(RecordingPreviewBackend& backend);
    static QQuickItem* item(QQuickView* view, const char* name);
};

QQuickView* tst_RecordingPreviewPointer::openPreview(RecordingPreviewBackend& backend)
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

QQuickItem* tst_RecordingPreviewPointer::item(QQuickView* view, const char* name)
{
    return view->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name));
}

void tst_RecordingPreviewPointer::loopBackIsAnimatedOnly()
{
    auto& settings = RecordingSettingsManager::instance();
    const auto previous = settings.pointerEffects();
    settings.setPointerEffects({});
    auto restore = qScopeGuard([&] { settings.setPointerEffects(previous); });
    QTemporaryDir dir;
    const QString video = dir.filePath("missing.mp4");
    SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
    SnapTray::CursorTimelineInfo info;
    info.frameSize = {320, 240};
    QVERIFY(writer.open(info));
    writer.addSample({0, {10, 10}, true, 0});
    writer.addSample({2000, {200, 100}, true, 0});
    QVERIFY(writer.finish());
    RecordingPreviewBackend backend(video);
    backend.updateVideoSize(info.frameSize);
    backend.updateDuration(3000);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.setLoopBack(true);
    QVERIFY(backend.loopBack());
    QVERIFY(backend.renderedCursorEffects().loopBack);
    auto* view = openPreview(backend);
    QVERIFY(view);
    auto* control = item(view, "previewPointerLoopBack");
    QVERIFY(control);
    QVERIFY(control->isEnabled());
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QVERIFY(!control->isEnabled());
    QVERIFY(!backend.renderedCursorEffects().loopBack);
    QVERIFY(backend.loopBack()); // Format changes retain the user's recipe.
    backend.setSelectedFormat(RecordingPreviewBackend::WebP);
    QVERIFY(control->isEnabled());
    QVERIFY(backend.renderedCursorEffects().loopBack);
    backend.undo();
    QVERIFY(!backend.loopBack());
    backend.redo();
    QVERIFY(backend.loopBack());
}

void tst_RecordingPreviewPointer::controlsFollowThePointerData()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = QSize(320, 240);
        info.clicksAvailable = false; // positions only: no click highlights
        QVERIFY(writer.open(info));
        writer.addSample({0, QPoint(10, 10), true, 0});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(video);
    QVERIFY(backend.hasPointerData());
    QQuickView* view = openPreview(backend);
    QVERIFY(view);

    QQuickItem* toggle = item(view, "previewPointerToggle");
    QQuickItem* size = item(view, "previewPointerSize");
    QQuickItem* smoothing = item(view, "previewPointerSmoothing");
    QQuickItem* clicks = item(view, "previewClickStyle");
    QVERIFY(toggle && size && smoothing && clicks);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerOptions"), "clicked"));
    QTRY_VERIFY(toggle->isVisible());
    QVERIFY(item(view, "previewCursorOverlay"));
    QVERIFY(!item(view, "previewClickColor")->isEnabled());
    QVERIFY(!item(view, "previewSeparateRightClickColor")->isEnabled());
    QVERIFY(!item(view, "previewPressBounce")->isEnabled());
    QCOMPARE(clicks->isEnabled(), false); // nothing to highlight without recorded clicks

    if (!backend.cursorEffectsAvailable()) {
        QVERIFY(!toggle->isEnabled());
        QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
    }
    const bool shown = backend.showCursor();
    QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
    QCOMPARE(backend.showCursor(), !shown);
    if (!backend.showCursor()) QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
    QVERIFY(backend.showCursor());
    QVERIFY(size->isEnabled());

    const qreal before = backend.cursorScale();
    QVERIFY(QMetaObject::invokeMethod(size, "activated", Q_ARG(int, 1)));
    QVERIFY(backend.cursorScale() != before);
    QVERIFY(QMetaObject::invokeMethod(smoothing, "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.cursorSmoothing(), 1);
    // Undo walks back through the look, one change at a time.
    backend.undo();
    QCOMPARE(backend.cursorSmoothing(), 0);
    backend.undo();
    QCOMPARE(backend.cursorScale(), before);
    backend.requestDiscard();
}

void tst_RecordingPreviewPointer::clickStyleControlsPersistAndUndo()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto remembered = RecordingSettingsManager::instance().pointerEffects();
    auto restore = qScopeGuard([&] { RecordingSettingsManager::instance().setPointerEffects(remembered); });
    // An older remembered look must enter the new picker as Ring.
    RecordingSettingsManager::instance().setPointerEffects({{QStringLiteral("clickRipple"), true}});
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
    SnapTray::CursorTimelineInfo info;
    info.frameSize = QSize(320, 240);
    info.clicksAvailable = true;
    QVERIFY(writer.open(info));
    writer.addSample({0, QPoint(100, 100), true, 0});
    writer.addButton({100, Qt::LeftButton, true, QPoint(100, 100), false});
    writer.addButton({300, Qt::LeftButton, false, QPoint(100, 100), false});
    QVERIFY(writer.finish());
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QVERIFY(backend.clickEffectsAvailable());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerOptions"), "clicked"));
    QCOMPARE(backend.clickStyle(), 1);
    auto* style = item(view, "previewClickStyle");
    QVERIFY(style && style->isEnabled());
    for (int index = 0; index <= 4; ++index) {
        QVERIFY(QMetaObject::invokeMethod(style, "activated", Q_ARG(int, index)));
        QCOMPARE(backend.clickStyle(), index);
    }
    auto* color = item(view, "previewClickColor");
    QVERIFY(color && color->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(color, "committed", Q_ARG(QColor, QColor("#123456"))));
    QCOMPARE(backend.clickColor(), QColor("#123456"));
    auto* custom = color->findChild<QQuickItem*>(QStringLiteral("customClickColor"));
    QVERIFY(custom);
    QTRY_VERIFY(custom->isVisible());
    custom->setProperty("text", QStringLiteral("#abcdef"));
    QVERIFY(QMetaObject::invokeMethod(custom, "editingFinished"));
    QCOMPARE(backend.clickColor(), QColor("#abcdef"));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewSeparateRightClickColor"), "clicked"));
    QVERIFY(backend.separateRightClickColor());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewRightClickColor"), "committed", Q_ARG(QColor, QColor("#ff5252"))));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPressBounce"), "activated", Q_ARG(int, 2)));
    QCOMPARE(backend.pressBounce(), 2);
    const auto saved = SnapTray::CursorEffectSettings::fromJson(RecordingSettingsManager::instance().pointerEffects());
    QCOMPARE(saved.clickStyle, SnapTray::CursorEffectSettings::ClickStyle::Burst);
    QCOMPARE(saved.clickColor, QColor("#abcdef"));
    QCOMPARE(saved.rightClickColor, QColor("#ff5252"));
    QVERIFY(saved.separateRightClickColor);
    QCOMPARE(saved.pressBounce, SnapTray::CursorEffectSettings::PressBounce::High);
    backend.undo();
    QCOMPARE(backend.pressBounce(), 0);
    backend.redo();
    QCOMPARE(backend.pressBounce(), 2);
    backend.requestDiscard();
}

void tst_RecordingPreviewPointer::advancedPointerOptions()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = QSize(320, 240);
        QVERIFY(writer.open(info));
        writer.addSample({0, QPoint(10, 10), true, 0});
        QVERIFY(writer.finish());
    }
    // The look is remembered: leave it as the other tests expect it.
    const QJsonObject rememberedLook = RecordingSettingsManager::instance().pointerEffects();
    auto restore = qScopeGuard([rememberedLook]() {
        RecordingSettingsManager::instance().setPointerEffects(rememberedLook);
    });
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    if (!backend.cursorEffectsAvailable()) {
        backend.requestDiscard();
        QSKIP("This platform's MP4 transcoder cannot draw pointer effects yet");
    }
    QQuickItem* open = item(view, "previewPointerOptions");
    QQuickItem* panel = item(view, "previewPointerPanel");
    QQuickItem* formatRow = item(view, "previewFormatRow");
    QVERIFY(open && panel && formatRow);
    QVERIFY(!panel->isVisible());
    QVERIFY(QMetaObject::invokeMethod(open, "clicked"));
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(!formatRow->isEnabled());

    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerIdle"), "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.cursorIdleHide(), 1000);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerBlur"), "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.cursorMotionBlur(), 1);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerStillEnd"), "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.cursorStillEnd(), 500);

    // A hidden range at the playhead opens its own editor.
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerHideHere"), "clicked"));
    QCOMPARE(backend.pointerHiddenRanges().size(), 1);
    QCOMPARE(backend.selectedPointerHide(), 0);
    QQuickItem* hidePanel = item(view, "previewPointerHidePanel");
    QVERIFY(hidePanel);
    QTRY_VERIFY(hidePanel->isVisible());
    QVERIFY(!panel->isVisible());
    // Repeater delegates are only reachable through the visual tree.
    std::function<QQuickItem*(QQuickItem*)> walk = [&walk](QQuickItem* node) -> QQuickItem* {
        if (node->objectName() == QLatin1String("previewPointerHideSegment0")) return node;
        for (QQuickItem* child : node->childItems()) {
            if (QQuickItem* found = walk(child)) return found;
        }
        return nullptr;
    };
    QTRY_VERIFY(walk(view->contentItem()));
    QVERIFY(backend.setPointerHideRange(0, 500, 1500));
    QVERIFY(!backend.setPointerHideRange(0, 500, 520)); // shorter than the minimum
    QCOMPARE(backend.pointerHiddenRanges().first().toMap().value(QStringLiteral("start")).toLongLong(), 500);

    // The look is remembered for the next recording; the ranges are not.
    const auto remembered = SnapTray::CursorEffectSettings::fromJson(RecordingSettingsManager::instance().pointerEffects());
    QCOMPARE(remembered.idleHideMs, 1000);
    QVERIFY(remembered.hiddenRanges.empty());

    // Undo walks back the range edit, then the new range.
    backend.undo();
    QCOMPARE(backend.pointerHiddenRanges().first().toMap().value(QStringLiteral("start")).toLongLong(), 0);
    backend.undo();
    QVERIFY(backend.pointerHiddenRanges().isEmpty());
    QCOMPARE(backend.selectedPointerHide(), -1);
    QTRY_VERIFY(!hidePanel->isVisible());

    backend.requestDiscard();
}

// #187: the Keys button shows only for a recording with keys; its panel sets
// the hint look, undoably, and remembers it.
void tst_RecordingPreviewPointer::keysPanelEditsTheHints()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    const QJsonObject remembered = RecordingSettingsManager::instance().keyOverlay();
    auto restore = qScopeGuard([remembered]() { RecordingSettingsManager::instance().setKeyOverlay(remembered); });
    RecordingSettingsManager::instance().setKeyOverlay({});
    {
        RecordingPreviewBackend withoutKeys(video);
        QVERIFY(!withoutKeys.hasKeyData());
        QQuickView* view = openPreview(withoutKeys);
        QVERIFY(view);
        QQuickItem* keys = item(view, "previewKeyOptions");
        QVERIFY(keys);
        QVERIFY(keys->isVisible());
        QVERIFY(!keys->isEnabled());
        withoutKeys.requestDiscard();
    }
    {
        SnapTray::KeyTimelineWriter writer(SnapTray::KeyTimelineSidecar::pathFor(video));
        QVERIFY(writer.open({SnapTray::KeyRecordingMode::Shortcuts, false}));
        writer.add({100, Qt::Key_C, Qt::ControlModifier, {}});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQuickItem* keys = item(view, "previewKeyOptions");
    QQuickItem* panel = item(view, "previewKeysPanel");
    QVERIFY(keys && panel);
    QTRY_VERIFY(keys->isVisible());
    QVERIFY(keys->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(keys, "clicked"));
    QTRY_VERIFY(panel->isVisible());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewKeysPosition"), "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.keyOverlayPosition(), 1);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewKeysSize"), "activated", Q_ARG(int, 2)));
    QCOMPARE(backend.keyOverlaySize(), 2);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewKeysStyle"), "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.keyOverlayStyle(), 1);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewKeysDuration"), "activated", Q_ARG(int, 2)));
    QCOMPARE(backend.keyOverlayDisplayMs(), 2500);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewKeysToggle"), "clicked"));
    QVERIFY(!backend.keyOverlayEnabled());
    QVERIFY(!backend.keyOverlayActive());
    const auto saved = SnapTray::KeyOverlaySettings::fromJson(RecordingSettingsManager::instance().keyOverlay());
    QCOMPARE(saved, backend.keyOverlay());
    backend.undo();
    QVERIFY(backend.keyOverlayEnabled());
    QVERIFY(QMetaObject::invokeMethod(item(view, "editorReturnToProject"), "clicked"));
    QTRY_VERIFY(!panel->isVisible());
    backend.requestDiscard();
}

// #188: Add Text opens its editor; typing, size, colour and deleting reach
// the backend, undoably; Done closes it.
void tst_RecordingPreviewPointer::overlayPanelEditsText()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQuickItem* addText = item(view, "previewAddText");
    QQuickItem* panel = item(view, "previewOverlayPanel");
    QVERIFY(addText && panel);
    QVERIFY(addText->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(addText, "clicked"));
    QCOMPARE(backend.selectedOverlay(), 0);
    QTRY_VERIFY(panel->isVisible());
    QQuickItem* field = item(view, "previewOverlayText");
    QVERIFY(field && field->isVisible());
    QCOMPARE(field->property("text").toString(), backend.overlayTrack().segments[0].text);
    // Typing: the field is a text entry, so preview shortcuts stay off.
    QVERIFY(SnapTray::Test::activatePreviewForKeys(view));
    field->forceActiveFocus();
    QTRY_VERIFY(field->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier); // select all
    for (const QChar c : QStringLiteral("Step 1")) QTest::keyClick(view, c.toLatin1());
    QTRY_COMPARE(backend.overlayTrack().segments[0].text, QStringLiteral("Step 1"));
    QTRY_VERIFY(view->rootObject()->property("textEntryActive").toBool());
    QTest::keyClick(view, Qt::Key_Return);
    for (const QChar c : QStringLiteral("<b>Step 2</b>")) QTest::keyClick(view, c.toLatin1());
    const QString caption = QStringLiteral("Step 1\n<b>Step 2</b>");
    QTRY_COMPARE(backend.overlayTrack().segments[0].text, caption);
    QCOMPARE(field->property("text").toString(), caption);
    // Editing keys must not delete the selected overlay or discard the preview.
    QTest::keySequence(view, QKeySequence(QKeySequence::MoveToStartOfDocument));
    QTRY_COMPARE(field->property("cursorPosition").toInt(), 0);
    QTest::keyClick(view, Qt::Key_Backspace);
    QCOMPARE(backend.selectedOverlay(), 0);
    QCOMPARE(backend.overlayTrack().segments[0].text, caption);
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!view->rootObject()->property("textEntryActive").toBool());
    QVERIFY(!backend.discardConfirmationPending());
    QQuickItem* font = item(view, "previewOverlayFont");
    QVERIFY(font && font->isVisible());
    const auto families = font->property("families").toStringList();
    QVERIFY(families.size() > 1);
    QVERIFY(QMetaObject::invokeMethod(font, "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.overlayTrack().segments[0].fontFamily, families[1]);
    backend.undo();
    QVERIFY(backend.overlayTrack().segments[0].fontFamily.isEmpty());
    backend.redo();
    QCOMPARE(backend.overlayTrack().segments[0].fontFamily, families[1]);
    const double size = backend.overlayTrack().segments[0].size;
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewOverlayLarger"), "clicked"));
    QVERIFY(backend.overlayTrack().segments[0].size > size);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewOverlayBackground"), "activated", Q_ARG(int, 2)));
    QCOMPARE(int(backend.overlayTrack().segments[0].background), 2);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewOverlayWhole"), "clicked"));
    QCOMPARE(backend.overlayTrack().segments[0].endMs, -1);
    backend.undo();
    QVERIFY(backend.overlayTrack().segments[0].endMs >= 0);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewOverlayDelete"), "clicked"));
    QVERIFY(backend.overlayTrack().isEmpty());
    QTRY_VERIFY(!panel->isVisible());
    backend.undo();
    QCOMPARE(int(backend.overlayTrack().segments.size()), 1);
    backend.requestDiscard();
}

// #189: the Audio button shows only for MP4 of a recording with separate
// tracks; its panel sets each track, undoably.
void tst_RecordingPreviewPointer::audioPanelMixesTheTracks()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    for (const auto track : {SnapTray::AudioTracks::Track::Microphone, SnapTray::AudioTracks::Track::SystemAudio}) {
        SnapTray::AudioTrackWriter writer(SnapTray::AudioTracks::pathFor(video, track));
        QVERIFY(writer.open());
    }
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QVERIFY(backend.hasSeparateTracks());
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQuickItem* audio = item(view, "previewAudioOptions");
    QQuickItem* panel = item(view, "previewAudioPanel");
    QVERIFY(audio && panel);
    QTRY_VERIFY(audio->isVisible());
    if (!backend.audioMixAvailable()) {
        QVERIFY(!audio->isEnabled());
        backend.requestDiscard();
        QSKIP("This MP4 transcoder cannot mix separate tracks");
    }
    QVERIFY(QMetaObject::invokeMethod(audio, "clicked"));
    QTRY_VERIFY(panel->isVisible());
    // Every step the mixer accepts is offered, ends included.
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewMicrophoneGain"), "activated", Q_ARG(int, 0)));
    QCOMPARE(backend.microphoneGainDb(), -24.0);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewMicrophoneGain"), "activated", Q_ARG(int, 6)));
    QCOMPARE(backend.microphoneGainDb(), 12.0);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewMicrophoneGain"), "activated", Q_ARG(int, 5)));
    QCOMPARE(backend.microphoneGainDb(), 6.0);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewSystemAudioMute"), "clicked"));
    QVERIFY(backend.systemAudioMuted());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewNoiseReduction"), "clicked"));
    QVERIFY(backend.microphoneNoiseReduction());
    QVERIFY(backend.audioMixActive());
    backend.undo();
    QVERIFY(!backend.microphoneNoiseReduction());
    // GIF and WebP are silent: category remains discoverable but disabled.
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QTRY_VERIFY(!audio->isEnabled());
    QVERIFY(!backend.audioMixAvailable());
    backend.requestDiscard();
}

void tst_RecordingPreviewPointer::pointerProvenance()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto video = dir.filePath("sample.mp4");
    QCOMPARE(RecordingPreviewBackend(video).pointerState(), "unknown");
    for (bool embedded : {false, true}) {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = {320, 240};
        info.cursorInVideo = embedded;
        QVERIFY(writer.open(info));
        if (embedded) writer.addSample({0, {10, 10}, true, 0});
        QVERIFY(writer.finish());
        RecordingPreviewBackend backend(video);
        QVERIFY(!backend.hasPointerData());
        QCOMPARE(backend.pointerState(), embedded ? "embedded" : "unknown");
    }
}

void tst_RecordingPreviewPointer::controlsHiddenWithoutPointerData()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    QVERIFY(!backend.hasPointerData());
    QVERIFY(!backend.cursorEffectsActive());
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQuickItem* toggle = item(view, "previewPointerToggle");
    QVERIFY(toggle);
    QVERIFY(!toggle->isVisible());
    backend.requestDiscard();
}

void tst_RecordingPreviewPointer::overlayFollowsEachFrameTime()
{
    // PR #175 review: the overlay followed the player's position, which the
    // macOS and Windows players report only every 100 ms, so the preview
    // pointer moved at about 10 fps against full-rate video. It follows the
    // time of each displayed frame.
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("missing.mp4"));
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = QSize(320, 240);
        QVERIFY(writer.open(info));
        writer.addSample({0, QPoint(10, 10), true, 0});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQuickItem* player = item(view, "previewVideoPlayer");
    QQuickItem* overlay = item(view, "previewCursorOverlay");
    QVERIFY(player && overlay);
    QImage frame(320, 240, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::gray);
    for (const qint64 t : {33, 67, 100, 133}) {
        // A frame with its presentation time and no position report.
        QVERIFY(QMetaObject::invokeMethod(player, "onFrameReady", Qt::DirectConnection,
                                          Q_ARG(QImage, frame), Q_ARG(qint64, t)));
        QCOMPARE(player->property("framePosition").toLongLong(), t);
        QCOMPARE(overlay->property("position").toLongLong(), t);
    }
}

void tst_RecordingPreviewPointer::springOverlayInvalidatesWithEdits()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("spring.mp4"));
    const auto saved = RecordingSettingsManager::instance().pointerEffects();
    auto restore = qScopeGuard([saved] { RecordingSettingsManager::instance().setPointerEffects(saved); });
    RecordingSettingsManager::instance().setPointerEffects({});
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = QSize(320, 240);
        info.clicksAvailable = true;
        QVERIFY(writer.open(info));
        for (int ms = 0; ms <= 2000; ms += 20)
            writer.addSample({ms, QPoint(20 + (ms / 10) % 200, 80), true, 0});
        writer.addButton({500, Qt::LeftButton, true, QPoint(70, 80), false});
        writer.addButton({900, Qt::LeftButton, false, QPoint(110, 80), false});
        QVERIFY(writer.finish());
    }
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(QSize(320, 240));
    backend.updateDuration(2000);
    backend.setCursorSmoothing(3);
    RecordingCursorOverlay overlay;
    overlay.setBackend(&backend);
    overlay.setContentRect(QRectF(0, 0, 320, 240));
    const auto check = [&](qint64 ms) {
        QImage actual(320, 240, QImage::Format_ARGB32_Premultiplied);
        actual.fill(Qt::transparent);
        QImage expected = actual;
        overlay.setPosition(ms);
        { QPainter painter(&actual); overlay.paint(&painter); }
        SnapTray::CursorEffectRenderer fresh(*backend.cursorTimeline(), backend.cursorEffects(), backend.effectsClipEnd());
        fresh.setTimeline(backend.timelineMap());
        fresh.paint(expected, ms, {QRect(), QSize(320, 240), QSize(320, 240)});
        QCOMPARE(actual, expected);
    };
    check(1900);
    check(400); // backwards seek reuses the same immutable path
    backend.setCursorSmoothing(1);
    check(400);
    backend.setCursorStillEnd(500);
    backend.setTrimEnd(1600);
    check(1550);
    backend.undo();
    check(1550);
    for (int format : {RecordingPreviewBackend::MP4, RecordingPreviewBackend::GIF, RecordingPreviewBackend::WebP}) {
        backend.setSelectedFormat(format);
        backend.setClickColor(QColor("#ffd43b"));
        backend.setPressBounce(2);
        for (int style = 1; style <= 4; ++style) {
            backend.setClickStyle(style);
            check(610);
            check(560); // seeking backward uses the identical renderer for each output format
        }
    }
    overlay.setBackend(nullptr);
}

QTEST_MAIN(tst_RecordingPreviewPointer)
#include "tst_RecordingPreviewPointer.moc"
