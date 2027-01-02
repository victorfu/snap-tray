#include "VisualContrast.h"
#include <QtTest>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QDir>
#include <functional>
#include <QScopeGuard>
#include <QJSValue>
#include <QQmlComponent>
#include <QAccessible>
#include <QPainter>
#include <QPainterPath>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFileInfo>
#include <QTranslator>
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"
#include "IVideoEncoder.h"
#include "video/IVideoTranscoder.h"
#include "PreviewKeyboard.h"
#include "qml/RecordingPreviewBackend.h"
#include "recording/AudioTracks.h"
#include "recording/CursorTimeline.h"
#include "recording/KeyTimeline.h"
#include "qml/RecordingFilmstrip.h"
#include "recording/PreviewEditHistory.h"
#include "recording/RecordingProject.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/FileSettingsManager.h"

class tst_RecordingEditor : public QObject
{
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError).*")); }
    void stableLayoutAndExport_data();
    void breakpointsAndRetention();
    void stableLayoutAndExport();
    void clipAndEffectKeyboardSelection();
    void pendingRangeBlocksSelection();
    void effectRangeCannotExceedDuration();
    void dragIsOneUndoStep();
    void backendSelectionIsExclusive();
    void seekPreservesEditing();
    void openEndedAndTinySegments();
    void customChoicesAndFrameRate();
    void dialogButtonPreservesMouseFocus();
    void switchFollowsUndo();
    void deleteCutsSelectedClip();
    void cutButtonFollowsSelectedClip();
    void adjacentShortEffectsStaySeparate();
    void narrowHeaderKeepsActionsVisible();
    void closeWhileExportingShowsConfirmation();
    void dialogButtonIgnoresKeyRepeat();
    void addEffectAppliesCropFirst();
    void exportSummaryShowsSavedSize();
    void startOnlyEditKeepsOpenEnd();
    void switchKeepsToggleAccessibility();
    void splitDragCommitsOneUndoStep();
    void escapeCancelsTimelineDrags();
    void escapeLeavesCategory();
    void categoryFollowsFormat();
    void timeFieldsKeepTypedKeys();
    void redoAndReopenKeepSelectionHonest();
    void inspectorControlsAreNamed();
    void choicesReadTheirStateToScreenReaders();
    void exportPanelKeepsTheEditorOutOfReach();
    void outputTimeFollowsCutsAndSpeed();
    void canvasClickSelectsObjects();
    void timelineSelectionRevealsFadedOverlay_data();
    void timelineSelectionRevealsFadedOverlay();
    void backgroundImageShowsThumbnail();
    void splitMarkerKeepsKeyboard();
    void exportProgressSitsOnPanel_data() { stableLayoutAndExport_data(); }
    void exportProgressSitsOnPanel();
    void exportPanelIsNamed();
    void resetDropsUnsubmittedTrim();
    void effectMenuFitsTheWindow();
    void designEvidence_data();
    void designEvidence();
    void designEvidenceError_data();
    void designEvidenceError();
    void operationVideo_data();
    void operationVideo();
    void operationVideoReopen();
    void designEvidenceStates_data();
    void designEvidenceStates();
    void mixedDpiWindowMove();
private:
    struct EditorSession;
    static QQuickView* openPreview(RecordingPreviewBackend& backend);
    static QQuickItem* item(QQuickView* view, const char* name);
    static QQuickItem* delegate(QQuickView* view, const QString& name);
    static QQuickItem* waitForVisibleDelegate(QQuickView* view, const QString& name);
    static bool seek(QQuickView* view, qint64 ms);
    static void evidence(QQuickView* view, const QString& name) {
        const QString path = qEnvironmentVariable("SNAPTRAY_EDITOR_EVIDENCE_DIR");
        if (path.isEmpty()) return;
        QDir().mkpath(path);
        QTest::qWait(150);
        QVERIFY(view->grabWindow().save(path + "/" + name + "-" + QString::fromLatin1(QTest::currentDataTag()) + ".png"));
    }
};
namespace {
constexpr QSize kWideEditor(1200, 800);

QPoint sceneCenter(const QQuickItem* item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}

// Asks for a new frame and waits until the window has laid it out.
bool renderFrame(QQuickView* view, int timeoutMs)
{
    QSignalSpy rendered(view, &QQuickWindow::afterAnimating);
    view->requestUpdate();
    return rendered.wait(timeoutMs);
}

[[nodiscard]] auto useEditorTheme(ToolbarStyleType style)
{
    const auto original = ToolbarStyleConfig::loadStyle();
    ToolbarStyleConfig::saveStyle(style);
    DesignSystem::instance().refreshTheme();
    return qScopeGuard([original] {
        ToolbarStyleConfig::saveStyle(original);
        DesignSystem::instance().refreshTheme();
    });
}

bool writeRecording(const QString& path, int fps = 10, int frames = 20,
                    QSize size = QSize(160, 90), int frameSpacingMs = 0)
{
    const QString recording = qEnvironmentVariable("SNAPTRAY_EDITOR_RECORDING");
    if (!recording.isEmpty() && qEnvironmentVariableIsSet("SNAPTRAY_EDITOR_VIDEO_DIR")) {
        qInfo() << "Editor evidence uses recording" << recording;
        return QFile::copy(recording, path);
    }
    std::unique_ptr<IVideoEncoder> encoder(IVideoEncoder::createNativeEncoder());
    if (!encoder || !encoder->start(path, size, fps)) return false;
    QImage frame(size, QImage::Format_ARGB32);
    QImage sample;
    if (size.width() >= 960 && qEnvironmentVariableIsSet("SNAPTRAY_EDITOR_DESIGN_DIR")) {
        sample = QImage(QFINDTESTDATA("../../src/qml/settings/PreviewLake.jpg"))
            .scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    }
    for (int i = 0; i < frames; ++i) {
        if (sample.isNull()) frame.fill(QColor::fromHsv((i * 18) % 360, 200, 200));
        else frame = sample.copy(QRect(QPoint(), size)).convertToFormat(QImage::Format_ARGB32);
        if (!sample.isNull()) QTest::qWait(6);
        const qint64 before = encoder->framesWritten();
        QElapsedTimer wait;
        wait.start();
        do {
            encoder->writeFrame(frame, frameSpacingMs > 0 ? i * frameSpacingMs : i * 1000 / fps);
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

// Frames of a scripted session for the operation videos (#218-#220): real
// mouse and key events, with the pointer and a caption drawn in (a window
// grab has neither).
class FrameRecorder
{
public:
    FrameRecorder(QQuickView* view, const QString& dir) : m_view(view), m_dir(dir) { QDir().mkpath(dir); }
    // A scenario that closes the editor and opens it again continues in the new window.
    void setView(QQuickView* view) { m_view = view; }
    void caption(const QString& text) { m_caption = text; }
    void frame(int hold = 1)
    {
        for (int i = 0; i < 2; ++i) {
            renderFrame(m_view, 200);
        }
        QImage image = m_view->grabWindow();
        // Software grabs can carry DPR 1 despite containing high-DPI pixels.
        // Keep the video, synthetic pointer and caption in window coordinates.
        image = image.scaled(m_view->size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        image.setDevicePixelRatio(1.0);
        QImage out(image.width(), image.height() + kCaption, QImage::Format_RGB32);
        out.fill(QColor("#101114"));
        QPainter painter(&out);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.drawImage(0, 0, image);
        if (m_cursor.x() >= 0) {
            QPainterPath arrow;
            const QPointF p = m_cursor;
            arrow.moveTo(p);
            arrow.lineTo(p + QPointF(0, 17));
            arrow.lineTo(p + QPointF(4.5, 13));
            arrow.lineTo(p + QPointF(8, 20));
            arrow.lineTo(p + QPointF(10.5, 19));
            arrow.lineTo(p + QPointF(7, 12));
            arrow.lineTo(p + QPointF(12.5, 12));
            arrow.closeSubpath();
            if (m_pressed) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(255, 196, 0, 110));
                painter.drawEllipse(p, 14, 14);
            }
            painter.setPen(QPen(Qt::white, 1.5));
            painter.setBrush(Qt::black);
            painter.drawPath(arrow);
        }
        QFont font = painter.font();
        font.setPixelSize(18);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(QColor("#f2f2f2"));
        painter.drawText(QRect(16, image.height(), image.width() - 32, kCaption), Qt::AlignVCenter, m_caption);
        painter.end();
        for (int i = 0; i < hold; ++i) {
            out.save(QStringLiteral("%1/frame-%2.png").arg(m_dir).arg(m_count++, 5, 10, QLatin1Char('0')));
        }
    }
    void moveTo(const QPoint& to, int steps = 8)
    {
        const QPoint from = m_cursor.x() < 0 ? QPoint(m_view->width() / 2, m_view->height() / 2) : m_cursor;
        for (int i = 1; i <= steps; ++i) {
            m_cursor = from + (to - from) * i / steps;
            QTest::mouseMove(m_view, m_cursor);
            frame();
        }
    }
    void click(const QPoint& at, int hold = 6)
    {
        moveTo(at);
        m_pressed = true;
        QTest::mousePress(m_view, Qt::LeftButton, Qt::NoModifier, at);
        frame(2);
        QTest::mouseRelease(m_view, Qt::LeftButton, Qt::NoModifier, at);
        m_pressed = false;
        frame(hold);
    }
    void doubleClick(const QPoint& at, int hold = 6)
    {
        moveTo(at);
        m_pressed = true;
        QTest::mouseDClick(m_view, Qt::LeftButton, Qt::NoModifier, at);
        frame(2);
        m_pressed = false;
        frame(hold);
    }
    // A drag; `escape` presses Escape before letting go.
    void drag(const QPoint& from, const QPoint& to, bool escape = false, int steps = 12)
    {
        moveTo(from);
        m_pressed = true;
        QTest::mousePress(m_view, Qt::LeftButton, Qt::NoModifier, from);
        frame(2);
        for (int i = 1; i <= steps; ++i) {
            m_cursor = from + (to - from) * i / steps;
            QTest::mouseMove(m_view, m_cursor);
            frame();
        }
        if (escape) {
            QTest::keyClick(m_view, Qt::Key_Escape);
            frame(6);
        }
        QTest::mouseRelease(m_view, Qt::LeftButton, Qt::NoModifier, to);
        m_pressed = false;
        frame(8);
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier, int hold = 6)
    {
        QTest::keyClick(m_view, key, modifiers);
        frame(hold);
    }
    void type(const QString& text)
    {
        for (const QChar c : text) {
            QTest::keyClick(m_view, c.toLatin1());
            frame(2);
        }
    }
    // Clicks an item once it is on screen.
    bool clickWhenVisible(const QString& name, int hold)
    {
        auto* item = m_view->rootObject()->findChild<QQuickItem*>(name);
        if (!item || !QTest::qWaitFor([item] { return item->isVisible(); }, 5000)) return false;
        click(centerOf(item), hold);
        return true;
    }
    // Replaces the text of a field.
    bool retype(const QString& name, const QString& text)
    {
        if (!clickWhenVisible(name, 4)) return false;
        QMetaObject::invokeMethod(m_view->rootObject()->findChild<QQuickItem*>(name), "selectAll");
        type(text);
        return true;
    }
    QPoint centerOf(QQuickItem* item) const { return sceneCenter(item); }

private:
    static constexpr int kCaption = 44;
    QQuickView* m_view;
    QString m_dir;
    QString m_caption;
    QPoint m_cursor{-1, -1};
    bool m_pressed = false;
    int m_count = 0;
};
} // namespace

QQuickView* tst_RecordingEditor::openPreview(RecordingPreviewBackend& backend)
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
    if (qEnvironmentVariableIsSet("SNAPTRAY_EDITOR_DESIGN_DIR")) {
        // Evidence is driven through the public backend and QML actions.
        // Ignore unrelated live keystrokes and clicks while capturing a state.
        class EvidenceInputFilter final : public QObject {
        public:
            using QObject::QObject;
            bool eventFilter(QObject*, QEvent* event) override
            {
                return event->spontaneous() && event->isInputEvent();
            }
        };
        view->installEventFilter(new EvidenceInputFilter(view));
    }
    const QString evidenceScreen = qEnvironmentVariable("SNAPTRAY_EDITOR_SCREEN");
    if (!evidenceScreen.isEmpty()) {
        QScreen* screen = QGuiApplication::primaryScreen();
        if (evidenceScreen == QStringLiteral("secondary")) {
            screen = nullptr;
            for (auto* candidate : QGuiApplication::screens()) {
                if (candidate != QGuiApplication::primaryScreen()) { screen = candidate; break; }
            }
        }
        if (!screen) return nullptr;
        view->setPosition(screen->availableGeometry().topLeft() + QPoint(20, 20));
    }
    if (!QTest::qWaitForWindowExposed(view)) return nullptr;
#ifdef Q_OS_WIN
    view->requestActivate();
    if (!QTest::qWaitForWindowActive(view)) return nullptr;
#endif
    if (!evidenceScreen.isEmpty())
        qInfo() << "Editor evidence window" << view->screen()->name()
                << "DPR" << view->devicePixelRatio() << "size" << view->size();
    return view;
}

QQuickItem* tst_RecordingEditor::item(QQuickView* view, const char* name)
{
    return view->rootObject()->findChild<QQuickItem*>(QString::fromLatin1(name));
}

QQuickItem* tst_RecordingEditor::delegate(QQuickView* view, const QString& name)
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

QQuickItem* tst_RecordingEditor::waitForVisibleDelegate(QQuickView* view, const QString& name)
{
    QQuickItem* found = nullptr;
    const bool visible = QTest::qWaitFor([&] {
        found = delegate(view, name);
        return found && found->isVisible();
    }, 3000);
    return visible ? found : nullptr;
}

bool tst_RecordingEditor::seek(QQuickView* view, qint64 ms)
{
    QQuickItem* player = item(view, "previewVideoPlayer");
    if (!player) return false;
    QMetaObject::invokeMethod(player, "pause");
    QMetaObject::invokeMethod(player, "seek", Q_ARG(qint64, ms));
    return QTest::qWaitFor([player, ms] { return qAbs(player->property("position").toLongLong() - ms) <= 100; }, 5000);
}

// A short recording in its own folder, opened in the editor. The backend is
// destroyed before the folder is removed.
struct tst_RecordingEditor::EditorSession
{
    QTemporaryDir dir;
    std::unique_ptr<RecordingPreviewBackend> backend;
    QQuickView* view = nullptr;

    // Waits until the recording is loaded; without a size the window keeps its own.
    bool open(RecordingPreviewBackend::OutputFormat format, QSize size = QSize())
    {
        const QString video = dir.filePath("recording.mp4");
        if (!writeRecording(video)) {
            qWarning("Could not write the test recording");
            return false;
        }
        backend = std::make_unique<RecordingPreviewBackend>(video);
        backend->setSelectedFormat(format);
        view = openPreview(*backend);
        if (!view) {
            qWarning("The editor window did not open");
            return false;
        }
        if (size.isValid()) view->resize(size);
        const bool loaded = QTest::qWaitFor([this] { return backend->duration() > 0; }, 5000);
        if (!loaded) qWarning("The recording did not load");
        return loaded;
    }
};

void tst_RecordingEditor::breakpointsAndRetention()
{
    auto& settings = RecordingSettingsManager::instance();
    const bool initial = settings.keepProjects();
    const auto restore = qScopeGuard([&] { settings.setKeepProjects(initial); });
    settings.setKeepProjects(false);
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    auto* view = session.view;
    auto* root = view->rootObject();
    auto* player = item(view, "previewVideoPlayer");
    QVERIFY(player);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    QVERIFY(session.backend->splitAt(600));
    session.backend->setPartSpeed(1, 2);
    for (int width : {979, 980, 640, 1028, 1280}) {
        view->resize(width, width == 640 ? 480 : 800);
        QTRY_COMPARE(root->size().toSize(), view->size());
        // Window managers can clamp the native client to the work area.
        // Verify that layout first, then exercise the exact requested QML
        // width even on the 1028px Windows runner.
        auto* nativeDock = item(view, "editorTimelineDock");
        QVERIFY(nativeDock);
        QTRY_COMPARE(nativeDock->width(), qreal(view->width()));
        QTRY_COMPARE(root->property("wideEditor").toBool(), view->width() >= 980);
        if (view->width() != width) {
            QVERIFY(view->screen()->availableGeometry().width() < width + view->frameMargins().left()
                    + view->frameMargins().right());
            root->setWidth(width);
        }
        QTRY_COMPARE(root->width(), qreal(width));
        QTRY_COMPARE(root->property("wideEditor").toBool(), width >= 980);
        QCOMPARE(item(view, "previewVideoPlayer"), player);
        auto* panel = item(view, "editorInspector");
        auto* timeline = item(view, "editorTimelineDock");
        QVERIFY(panel && timeline);
        QTRY_COMPARE(timeline->width(), qreal(width));
        auto* speed = item(view, "previewPlaybackSpeed");
        auto* bar = item(view, "previewPlaybackBar");
        QVERIFY(speed && bar);
        QTRY_VERIFY(speed->mapToItem(bar, QPointF(speed->width(), 0)).x() <= bar->width());
        QVERIFY(speed->width() >= 88);
        QTRY_VERIFY(panel->mapToScene(QPointF(0, panel->height())).y() <= timeline->mapToScene({}).y() + 1);
        for (const auto* name : {"previewAppearancePadding", "previewAppearanceCorners"}) {
            auto* choice = item(view, name);
            QVERIFY(choice && choice->property("segmented").toBool());
        }
    }
    root->setWidth(view->width());
    QTRY_COMPARE(root->size().toSize(), view->size());
    QVERIFY(QMetaObject::invokeMethod(root, "openExport"));
    auto* popup = root->findChild<QObject*>("previewExportPanel");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    settings.setKeepProjects(true);
    QTRY_VERIFY(popup->property("policyChanged").toBool());
    QVERIFY(QMetaObject::invokeMethod(popup, "exportRequested"));
    QVERIFY(!session.backend->isProcessing());
    QVERIFY(popup->property("opened").toBool());
    QVERIFY(!popup->property("policyChanged").toBool());
    QVERIFY(QMetaObject::invokeMethod(popup, "returnRequested"));
    session.backend->discard();
}

void tst_RecordingEditor::stableLayoutAndExport_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("dark") << true;
    QTest::newRow("light") << false;
}

void tst_RecordingEditor::stableLayoutAndExport()
{
    QFETCH(bool, dark);
    auto restoreTheme = useEditorTheme(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QQuickItem* player = item(view, "previewVideoPlayer");
    QQuickItem* inspector = item(view, "editorInspector");
    QVERIFY(player && inspector);
    QTRY_VERIFY(inspector->isVisible());
    const QSizeF size = player->size();
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewAppearanceOptions"), "clicked"));
    QTRY_VERIFY(item(view, "previewAppearancePanel")->isVisible());
    QCOMPARE(player->size(), size);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "")));
    evidence(view, "editor-wide");
    const int mask = backend.addMask();
    QVERIFY(mask >= 0);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    QCOMPARE(player->size(), size);
    // More lanes never resize the preview.
    QVERIFY(backend.splitAt(1200));
    QVERIFY(backend.addTextOverlay(600) >= 0);
    QVERIFY(backend.setOverlayRange(0, 600, 1400));
    QVERIFY(backend.setMaskRange(mask, 200, 1000));
    backend.setSelectedMask(mask);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    QCOMPARE(player->size(), size);
    evidence(view, "editor-selected");
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewExportOptions"), "clicked"));
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    QCOMPARE(backend.selectedMask(), mask); // opening export does not lose the selection
    QCOMPARE(player->size(), size);
    evidence(view, "editor-export");
    QVERIFY(SnapTray::Test::activatePreviewForKeys(view));
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!popup->property("opened").toBool());
    view->resize(640, 480);
    QTRY_VERIFY(view->rootObject()->property("wideEditor").toBool() == false);
    QTRY_VERIFY(inspector->isVisible());
    QVERIFY(player->height() > 100);
    const QRectF inspectorBounds = inspector->mapRectToScene(QRectF(QPointF(), inspector->size()));
    QVERIFY(QRectF(0, 0, 640, 480).contains(inspectorBounds));
    evidence(view, "editor-narrow");
    backend.requestDiscard();
}

void tst_RecordingEditor::effectRangeCannotExceedDuration()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY(backend.duration() > 1000);
    QCOMPARE(backend.addMask(), 0);
    QCOMPARE(backend.addTextOverlay(0), 0);
    for (const auto& kind : {QStringLiteral("Mask"), QStringLiteral("Overlay")}) {
        const bool mask = kind == QStringLiteral("Mask");
        QVERIFY(mask ? backend.setMaskRange(0, 200, 1000) : backend.setOverlayRange(0, 200, 1000));
        if (mask) backend.setSelectedMask(0); else backend.setSelectedOverlay(0);
        auto* end = item(view, qPrintable("preview" + kind + "EndField"));
        QVERIFY(end);
        QTRY_VERIFY(end->isVisible());
        const auto commitEnd = [&](qint64 ms) {
            end->setProperty("text", backend.formatPreciseTime(ms));
            end->setProperty("edited", true);
            return QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, ""));
        };
        const auto range = [&] { return (mask ? backend.masks() : backend.overlays()).at(0).toMap(); };
        QVERIFY(commitEnd(backend.duration() + 1));
        QVERIFY(end->property("invalid").toBool());
        QCOMPARE(range().value("start").toLongLong(), 200);
        QCOMPARE(range().value("end").toLongLong(), 1000);
        QVERIFY(commitEnd(backend.duration()));
        QCOMPARE(range().value("end").toLongLong(), backend.duration());

        // Simulate a saved range from a longer recording. Dragging uses
        // the visible span even before the user repairs the stored end.
        const qint64 duration = backend.duration();
        backend.updateDuration(duration * 2);
        QVERIFY(mask ? backend.setMaskRange(0, 200, duration * 2)
                     : backend.setOverlayRange(0, 200, duration * 2));
        backend.updateDuration(duration);
        QQuickItem* bar = nullptr;
        QTRY_VERIFY((bar = delegate(view, "preview" + kind + "Segment0")) != nullptr);
        QCOMPARE(bar->property("endMs").toLongLong(), duration);
        QCOMPARE(range().value("end").toLongLong(), duration * 2);
        // Editing just the start submits the saved end alongside it.
        QVERIFY(mask ? backend.setMaskRange(0, 300, duration * 2)
                     : backend.setOverlayRange(0, 300, duration * 2));
        QCOMPARE(range().value("start").toLongLong(), 300);
        QCOMPARE(range().value("end").toLongLong(), duration);
    }
    backend.requestDiscard();
}

void tst_RecordingEditor::pendingRangeBlocksSelection()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    const int first = backend.addMask();
    const int second = backend.addMask();
    QVERIFY(first >= 0 && second >= 0);
    QVERIFY(backend.setMaskRange(first, 0, 1000));
    backend.setSelectedMask(first);
    QQuickItem* field = item(view, "previewMaskStartField");
    QVERIFY(field);
    field->setProperty("text", "invalid");
    field->setProperty("edited", true);
    QVariant result;
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectEffect", Q_RETURN_ARG(QVariant, result),
                                    Q_ARG(QVariant, "mask"), Q_ARG(QVariant, second)));
    QVERIFY(!result.toBool());
    QCOMPARE(backend.selectedMask(), first);
    QVERIFY(field->property("invalid").toBool());
    field->setProperty("text", "0:00.200");
    QQuickItem* other = nullptr;
    QTRY_VERIFY((other = delegate(view, "previewMaskSegment1")) != nullptr);
    QVERIFY(renderFrame(view, 2000));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(other));
    QTRY_COMPARE(backend.selectedMask(), second);
    QCOMPARE(backend.masks().at(first).toMap().value("start").toLongLong(), 200);
    backend.requestDiscard();
}

void tst_RecordingEditor::dragIsOneUndoStep()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(seek(view, 350));
    const int mask = backend.addMask();
    QVERIFY(backend.setMaskRange(mask, 200, 700));
    QQuickItem* segment = nullptr;
    QTRY_VERIFY((segment = delegate(view, "previewMaskSegment0")) != nullptr);
    QTRY_VERIFY(segment->width() > 30);
    QVERIFY(renderFrame(view, 2000));
    const QPoint origin = segment->mapToScene(QPointF(segment->width() / 2, 12)).toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, origin);
    QTest::mouseMove(view, origin + QPoint(40, 0), 30);
    // Backend is unchanged until release.
    QCOMPARE(backend.masks().size(), 1);
    QCOMPARE(backend.masks().at(0).toMap().value("start").toLongLong(), 200);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, origin + QPoint(40, 0));
    QTRY_VERIFY(backend.masks().size() == 1 && backend.masks().first().toMap().value("start").toLongLong() > 200);
    backend.undo();
    QCOMPARE(backend.masks().size(), 1);
    QCOMPARE(backend.masks().at(0).toMap().value("start").toLongLong(), 200);
    QCOMPARE(backend.masks().at(0).toMap().value("end").toLongLong(), 700);
    QTRY_VERIFY((segment = delegate(view, "previewMaskSegment0")) != nullptr);
    QVERIFY(renderFrame(view, 2000));
    const QPoint again = segment->mapToScene(QPointF(segment->width() / 2, 12)).toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, again);
    QTest::mouseMove(view, again + QPoint(40, 0), 30);
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, again + QPoint(40, 0));
    QCOMPARE(backend.masks().size(), 1);
    QCOMPARE(backend.masks().at(0).toMap().value("start").toLongLong(), 200);
    backend.requestDiscard();
}

void tst_RecordingEditor::clipAndEffectKeyboardSelection()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.splitAt(1000));
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectPart", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(item(view, "previewClipPanel")->isVisible());
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), 1);
    const int overlay = backend.addTextOverlay(0);
    QVERIFY(overlay >= 0);
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), -1);
    QTRY_VERIFY(item(view, "previewOverlayPanel")->isVisible());
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(backend.overlays().size(), 0);
    QVERIFY(!backend.timelineEdit().parts[0].deleted);
    QVERIFY(!backend.timelineEdit().parts[1].deleted);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "undoEdit"));
    QCOMPARE(backend.overlays().size(), 1);
    QCOMPARE(backend.selectedOverlay(), -1);
    backend.setSelectedOverlay(0);
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(backend.selectedOverlay(), -1);
    QVERIFY(!backend.discardConfirmationPending());
    backend.requestDiscard();
}

void tst_RecordingEditor::backendSelectionIsExclusive()
{
    RecordingPreviewBackend backend("missing.mp4");
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.updateVideoSize(QSize(640, 480));
    backend.updateDuration(10000);
    QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.addTextOverlay(0) >= 0);
    QCOMPARE(backend.selectedMask(), -1);
    QCOMPARE(backend.selectedOverlay(), 0);
    backend.setSelectedMask(0);
    QCOMPARE(backend.selectedOverlay(), -1);
    QCOMPARE(backend.selectedMask(), 0);
}

void tst_RecordingEditor::seekPreservesEditing()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(seek(view, 0));
    QVERIFY(backend.splitAt(1000));
    const int mask = backend.addMask();
    QVERIFY(mask >= 0);
    QQuickItem* scrubber = item(view, "previewScrubber");
    QVERIFY(scrubber);
    auto trackPoint = [&](qreal fraction) {
        const qreal left = scrubber->property("trackLeft").toReal();
        const qreal width = scrubber->property("trackWidth").toReal();
        return scrubber->mapToScene(QPointF(left + fraction * width, scrubber->property("laneCenterY").toReal())).toPoint();
    };
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.7));
    QCOMPARE(backend.selectedMask(), mask);
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), -1);
    QTRY_VERIFY(item(view, "previewVideoPlayer")->property("position").toLongLong() >= 1200);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.3));
    QTest::mouseMove(view, trackPoint(0.8), 30);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.8));
    QCOMPARE(backend.selectedMask(), mask);
    // A narrow inspector that was hidden must remain hidden after seeking.
    view->resize(640, 480);
    view->rootObject()->setProperty("inspectorOpen", false);
    QTRY_VERIFY(!item(view, "editorInspector")->isVisible());
    QVERIFY(renderFrame(view, 2000));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.2));
    QCOMPARE(backend.selectedMask(), mask);
    QVERIFY(!view->rootObject()->property("inspectorOpen").toBool());
    QTRY_VERIFY(item(view, "previewVideoPlayer")->property("position").toLongLong() <= 600);
    // Escape closes the narrow inspector instead of showing Project settings.
    view->rootObject()->setProperty("inspectorOpen", true);
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(backend.selectedMask(), -1);
    QVERIFY(!view->rootObject()->property("inspectorOpen").toBool());
    QVERIFY(!backend.discardConfirmationPending());
    // Crop a real loaded frame, then seek without committing or dropping its draft.
    view->resize(1200, 800);
    QTRY_VERIFY(item(view, "previewCropButton")->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCropButton"), "clicked"));
    QQuickItem* crop = item(view, "previewCropOverlay");
    QVERIFY(crop);
    QTRY_VERIFY(crop->property("editing").toBool());
    QVERIFY(renderFrame(view, 2000));
    // The window was just resized: the draft is in picture coordinates, so set it
    // only once the picture's geometry has stopped changing.
    QQuickItem* player = item(view, "previewVideoPlayer");
    QRectF settled;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        const QRectF now = player->property("contentRect").toRectF();
        renderFrame(view, 500);
        const bool stable = !now.isEmpty() && now == player->property("contentRect").toRectF() && now == settled;
        settled = now;
        return stable;
    }(), 5000);
    const QRectF draft(100, 50, 180, 100);
    crop->setProperty("draftRect", draft);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.2));
    QTest::mouseMove(view, trackPoint(0.7), 30);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.7));
    QVERIFY(crop->property("editing").toBool());
    QCOMPARE(crop->property("draftRect").toRectF(), draft);
    QVERIFY(!backend.hasCrop());
    QVERIFY(QMetaObject::invokeMethod(crop, "cancel"));
    // Explicit clip selection uses the clicked source time, even before async seek settles.
    QVERIFY(seek(view, 0));
    QTest::mouseDClick(view, Qt::LeftButton, Qt::NoModifier, trackPoint(0.75));
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), 1);
    backend.requestDiscard();
}

void tst_RecordingEditor::openEndedAndTinySegments()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.addTextOverlay(0) >= 0);
    QVERIFY(backend.setOverlayRange(0, 0, -1));
    for (const QString& kind : {QStringLiteral("Mask"), QStringLiteral("Overlay")}) {
        const auto range = [&]() { return (kind == "Mask" ? backend.masks() : backend.overlays()).at(0).toMap(); };
        auto drag = [&](bool rightEdge, int dx) {
            QVERIFY(renderFrame(view, 2000));
            QQuickItem* segment = delegate(view, "preview" + kind + "Segment0");
            QVERIFY(segment);
            const QPoint from = segment->mapToScene(QPointF(rightEdge ? segment->width() - 2 : 2, 12)).toPoint();
            QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, from);
            QTest::mouseMove(view, from + QPoint(dx, 0), 30);
            QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, from + QPoint(dx, 0));
        };
        QCOMPARE(range().value("end").toLongLong(), -1);
        drag(false, 40);
        QVERIFY(range().value("start").toLongLong() > 0);
        QCOMPARE(range().value("end").toLongLong(), -1);
        drag(false, -40);
        QCOMPARE(range().value("start").toLongLong(), 0);
        QCOMPARE(range().value("end").toLongLong(), -1);
        drag(true, -40);
        QVERIFY2(range().value("end").toLongLong() >= 0, qPrintable(kind));
        QVERIFY(range().value("end").toLongLong() < backend.duration());
    }
    // Enough effects for scrolling: a diagonal segment drag must keep its grab.
    for (int i = 0; i < 6; ++i) QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.setMaskRange(0, 500, 510));
    backend.setSelectedMask(0);
    QQuickItem* segment = nullptr;
    QTRY_VERIFY((segment = delegate(view, "previewMaskSegment0")) != nullptr);
    QCOMPARE(segment->width(), 8.0);
    QQuickItem* tracks = item(view, "previewEffectTracks");
    QQuickItem* scrubber = item(view, "previewScrubber");
    QVERIFY(tracks && scrubber);
    // Selecting the mask scrolled its lane into view.
    QTRY_VERIFY(QRectF(tracks->mapToScene(QPointF()), tracks->size())
                    .contains(segment->mapToScene(QPointF(4, 12))));
    const qreal scrolledTo = tracks->property("contentY").toReal();
    const QPointF trackOrigin = scrubber->mapToScene(QPointF());
    const QPointF segmentOrigin = segment->mapToScene(QPointF());
    const QPoint from = segment->mapToScene(QPointF(4, 12)).toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(view, from + QPoint(40, 30), 30);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, from + QPoint(40, 30));
    const QVariantMap moved = backend.masks().at(0).toMap();
    QVERIFY(moved.value("start").toLongLong() > 500);
    QCOMPARE(moved.value("end").toLongLong() - moved.value("start").toLongLong(), 10);
    QCOMPARE(tracks->property("contentY").toReal(), scrolledTo);
    tracks->setProperty("contentY", scrolledTo - 60);
    QCOMPARE(scrubber->mapToScene(QPointF()), trackOrigin);
    QCOMPARE(delegate(view, "previewMaskSegment0")->mapToScene(QPointF()).y(), segmentOrigin.y() + 60);
    backend.requestDiscard();
}

void tst_RecordingEditor::customChoicesAndFrameRate()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video, 30));
    RecordingPreviewBackend backend(video);
    backend.setCursorScale(1.25);
    backend.setCursorIdleHide(1250);
    backend.setCursorStillEnd(750);
    backend.setMicrophoneGainDb(2.5);
    backend.setSystemAudioGainDb(-3.5);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY(backend.duration() > 0);
    for (const char* name : {"previewPointerSize", "previewPointerIdle", "previewPointerStillEnd",
                             "previewMicrophoneGain", "previewSystemAudioGain"}) {
        QQuickItem* choice = item(view, name);
        QVERIFY2(choice, name);
        QVERIFY2(choice->property("hasCustomValue").toBool(), name);
        QObject* control = choice->findChild<QObject*>("editorChoiceControl");
        QVERIFY(control);
        QCOMPARE(control->property("currentText").toString(), choice->property("currentValueText").toString());
        QVERIFY(!control->property("currentText").toString().isEmpty());
        // The appended custom option is informational; choosing it never writes an invalid preset.
        QVERIFY(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, control->property("currentIndex").toInt())));
    }
    QCOMPARE(item(view, "previewPointerSize")->property("currentValueText").toString(),
             QLocale().toString(1.25, 'g', 6) + QString::fromUtf8("×"));
    QCOMPARE(backend.cursorScale(), 1.25);
    QCOMPARE(backend.cursorIdleHide(), 1250);
    QCOMPARE(backend.microphoneGainDb(), 2.5);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewPointerSize")->findChild<QObject*>("editorChoiceControl"),
                                    "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.cursorScale(), 1.5);
    QCOMPARE(backend.mp4SourceFrameRate(), 30);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    QObject* fps = delegate(view, "previewMp4FrameRate");
    QVERIFY(fps);
    QCOMPARE(fps->property("choices").value<QJSValue>().toVariant().toStringList(), QStringList({"Original", "15 fps"}));
    backend.setMp4FrameRate(30);
    QCOMPARE(fps->property("currentIndex").toInt(), 0);
    QCOMPARE(backend.mp4OutputFrameRate(), 30);
    QVERIFY(QMetaObject::invokeMethod(fps, "activated", Q_ARG(int, 1)));
    QCOMPARE(backend.mp4FrameRate(), 15);
    QCOMPARE(backend.mp4OutputFrameRate(), 15);
    QVERIFY(SnapTray::Test::activatePreviewForKeys(view));
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!popup->property("opened").toBool());
    backend.requestDiscard();
}

void tst_RecordingEditor::switchFollowsUndo()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "appearance")));
    QQuickItem* toggle = item(view, "previewAppearanceToggle");
    QVERIFY(toggle);
    QTRY_VERIFY(toggle->isVisible());
    const bool before = backend.appearanceEnabled();
    QCOMPARE(toggle->property("checked").toBool(), before);
    // A real click: the switch must keep following the backend afterwards.
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                      toggle->mapToScene(QPointF(toggle->width() - 10, toggle->height() / 2)).toPoint());
    QTRY_COMPARE(backend.appearanceEnabled(), !before);
    QCOMPARE(toggle->property("checked").toBool(), !before);
    backend.undo();
    QCOMPARE(backend.appearanceEnabled(), before);
    QTRY_COMPARE(toggle->property("checked").toBool(), before);
    backend.requestDiscard();
}

void tst_RecordingEditor::deleteCutsSelectedClip()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(seek(view, 200));
    QVERIFY(backend.splitAt(1000));
    // The playhead is in part 0; part 1 is selected without seeking.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectPart", Q_ARG(QVariant, 1)));
    view->rootObject()->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Delete);
    QVERIFY(!backend.timelineEdit().parts[0].deleted);
    QVERIFY(backend.timelineEdit().parts[1].deleted);
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), 1);
    backend.requestDiscard();
}

void tst_RecordingEditor::cutButtonFollowsSelectedClip()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.splitAt(1000));
    // Select clip B, then seek into clip A: the toolbar still acts on B, like Delete.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "selectPart", Q_ARG(QVariant, 1)));
    QVERIFY(seek(view, 200));
    QCOMPARE(view->rootObject()->property("playheadPart").toInt(), 0);
    QQuickItem* cut = item(view, "previewPartCut");
    QVERIFY(cut);
    QVERIFY(cut->property("tooltipText").toString().contains("selected"));
    QVERIFY(QMetaObject::invokeMethod(cut, "clicked"));
    QVERIFY(!backend.timelineEdit().parts[0].deleted);
    QVERIFY(backend.timelineEdit().parts[1].deleted);
    QCOMPARE(view->rootObject()->property("selectedPart").toInt(), 1);
    QCOMPARE(cut->property("text").toString(), QStringLiteral("Keep Part"));
    QVERIFY(cut->property("selected").toBool());
    // Clicking again puts the selected clip back.
    QVERIFY(QMetaObject::invokeMethod(cut, "clicked"));
    QVERIFY(!backend.timelineEdit().parts[1].deleted);
    // Without a selection it falls back to the clip at the playhead.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "")));
    QVERIFY(QMetaObject::invokeMethod(cut, "clicked"));
    QVERIFY(backend.timelineEdit().parts[0].deleted);
    QVERIFY(!backend.timelineEdit().parts[1].deleted);
    backend.requestDiscard();
}

void tst_RecordingEditor::adjacentShortEffectsStaySeparate()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    // Two short masks that touch in time but would cover each other at their minimum width.
    QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.setMaskRange(0, 500, 501));
    QVERIFY(backend.setMaskRange(1, 501, 502));
    backend.setSelectedMask(-1);
    QQuickItem* first = nullptr;
    QQuickItem* second = nullptr;
    QTRY_VERIFY((first = delegate(view, "previewMaskSegment0")) && (second = delegate(view, "previewMaskSegment1")));
    QTRY_VERIFY(first->y() != second->y());
    // The window was just resized (asynchronously on X11): take positions only
    // once both segments have stopped moving between frames.
    QRectF a;
    QRectF b;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        const QRectF nowA = first->mapRectToScene(QRectF(QPointF(), first->size()));
        const QRectF nowB = second->mapRectToScene(QRectF(QPointF(), second->size()));
        renderFrame(view, 500);
        const bool stable = nowA == a && nowB == b
            && nowA == first->mapRectToScene(QRectF(QPointF(), first->size()))
            && nowB == second->mapRectToScene(QRectF(QPointF(), second->size()));
        a = nowA;
        b = nowB;
        return stable;
    }(), 5000);
    QVERIFY(!a.intersects(b));
    // Dragging the first one's centre moves the first one, not the second.
    const QPoint from = a.center().toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(view, from + QPoint(60, 0), 30);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, from + QPoint(60, 0));
    QTRY_VERIFY(backend.masks().at(0).toMap().value("start").toLongLong() > 500);
    QCOMPARE(backend.masks().at(1).toMap().value("start").toLongLong(), 501);
    backend.requestDiscard();
}

void tst_RecordingEditor::narrowHeaderKeepsActionsVisible()
{
    QTemporaryDir dir;
    const QString video = dir.filePath(QStringLiteral("a-very-long-recording-file-name-for-layout-stress-2026-11-04.mp4"));
    QVERIFY(writeRecording(video));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(640, 480);
    QTRY_VERIFY(!view->rootObject()->property("wideEditor").toBool());
    // A long translation of the status must give way to the actions.
    view->rootObject()->setProperty("projectStatusText",
        QStringLiteral("Nicht gespeicherte Bildschirmaufnahme ohne bearbeitbares Projekt"));
    QVERIFY(renderFrame(view, 2000));
    for (const char* name : {"previewUndoButton", "previewRedoButton", "previewInspectorToggle",
                             "previewExportOptions", "previewDiscardButton"}) {
        QQuickItem* button = item(view, name);
        QVERIFY2(button, name);
        const QRectF r = button->mapRectToScene(QRectF(QPointF(), button->size()));
        QVERIFY2(r.left() >= 0 && r.right() <= view->width() && r.width() >= 24,
                 qPrintable(QStringLiteral("%1 at %2..%3").arg(name).arg(r.left()).arg(r.right())));
    }
    QQuickItem* chip = item(view, "previewStatusChip");
    QVERIFY(chip);
    QVERIFY(chip->width() <= 120);
    backend.requestDiscard();
}

void tst_RecordingEditor::closeWhileExportingShowsConfirmation()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    // The native close asks for confirmation; the export popup must not hide it.
    view->close();
    if (!backend.discardConfirmationPending()) backend.requestDiscard();
    QTRY_VERIFY(backend.discardConfirmationPending());
    QTRY_VERIFY(!popup->property("opened").toBool());
    QQuickItem* confirmation = item(view, "discardConfirmation");
    QVERIFY(confirmation && confirmation->isVisible());
    // The keys go to the visible confirmation: Enter keeps the recording (the default).
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);
    // And the mouse reaches its buttons.
    backend.requestDiscard();
    QTRY_VERIFY(confirmation->isVisible());
    QQuickItem* keep = item(view, "discardKeepButton");
    QVERIFY(keep);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(keep));
    QTRY_VERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);
    backend.requestDiscard();
}

void tst_RecordingEditor::dialogButtonIgnoresKeyRepeat()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QQuickItem* back = item(view, "previewExportBack");
    QVERIFY(back);
    QTRY_VERIFY(back->isVisible());
    QSignalSpy clicked(back, SIGNAL(clicked()));
    const auto send = [&](QEvent::Type type, int key, bool repeat) {
        QKeyEvent event(type, key, Qt::NoModifier, QString(), repeat);
        QCoreApplication::sendEvent(view, &event);
    };
    // Space: one press held down (with auto-repeat) activates once, on release.
    back->forceActiveFocus();
    QVERIFY(back->hasActiveFocus());
    send(QEvent::KeyPress, Qt::Key_Space, false);
    send(QEvent::KeyPress, Qt::Key_Space, true);
    send(QEvent::KeyPress, Qt::Key_Space, true);
    QCOMPARE(clicked.count(), 0);
    send(QEvent::KeyRelease, Qt::Key_Space, false);
    QCOMPARE(clicked.count(), 1);
    // Return: once per press, never on auto-repeat.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QTRY_VERIFY(back->isVisible());
    back->forceActiveFocus();
    send(QEvent::KeyPress, Qt::Key_Return, false);
    send(QEvent::KeyPress, Qt::Key_Return, true);
    send(QEvent::KeyRelease, Qt::Key_Return, false);
    QCOMPARE(clicked.count(), 2);
    backend.requestDiscard();
}

void tst_RecordingEditor::addEffectAppliesCropFirst()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QTRY_VERIFY(item(view, "previewCropButton")->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCropButton"), "clicked"));
    QQuickItem* crop = item(view, "previewCropOverlay");
    QTRY_VERIFY(crop && crop->property("editing").toBool());
    // An unreadable size typed into the crop panel blocks every Add effect entry.
    QQuickItem* field = nullptr;
    QTRY_VERIFY((field = delegate(view, "previewCrop_width")) != nullptr);
    const QString width = field->property("text").toString();
    field->setProperty("text", QString());
    field->setProperty("edited", true);
    const int masks = backend.masks().size();
    for (const char* name : {"previewAddMask", "previewAddText", "previewAddZoom"}) {
        QQuickItem* entry = item(view, name);
        QVERIFY2(entry, name);
        QVERIFY(QMetaObject::invokeMethod(entry, "clicked"));
    }
    QCOMPARE(backend.masks().size(), masks);
    QCOMPARE(backend.overlays().size(), 0);
    QVERIFY(crop->property("editing").toBool());
    // With valid input the draft is applied, then the effect is added and shown.
    field->setProperty("text", width);
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewAddMask"), "clicked"));
    QTRY_VERIFY(!crop->property("editing").toBool());
    QCOMPARE(backend.masks().size(), masks + 1);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    backend.requestDiscard();
}

void tst_RecordingEditor::exportSummaryShowsSavedSize()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::MP4));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QQuickItem* summary = item(view, "previewOutputSummary");
    QVERIFY(summary);
    const auto expected = [&]() {
        const QSize size = backend.exportSize();
        return QStringLiteral("Output %1 × %2").arg(size.width()).arg(size.height());
    };
    QTRY_VERIFY(summary->property("text").toString().contains(expected()));
    if (backend.mp4OutputOptionsAvailable()) {
        backend.setMp4Resolution(3);
        backend.setMp4CustomWidth(80);
        QTRY_COMPARE(backend.exportSize().width(), 80);
        QTRY_VERIFY2(summary->property("text").toString().contains(expected()),
                     qPrintable(summary->property("text").toString()));
        backend.setMp4Resolution(2); // 720p: never larger than the recording
        QTRY_VERIFY(summary->property("text").toString().contains(expected()));
    }
    // A frame adds padding around the picture: the summary follows the saved size.
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.setAppearanceEnabled(true);
    backend.setAppearancePadding(3);
    QTRY_VERIFY2(summary->property("text").toString().contains(expected()),
                 qPrintable(summary->property("text").toString() + " vs " + expected()));
    // The estimate is shown once, as the backend words it.
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QVERIFY(popup);
    QTRY_VERIFY(!backend.mp4EstimateText().isEmpty());
    QCOMPARE(popup->property("footerText").toString(), backend.mp4EstimateText());
    QVERIFY(!popup->property("footerText").toString().contains("About About"));
    backend.requestDiscard();
}

void tst_RecordingEditor::startOnlyEditKeepsOpenEnd()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.addMask() >= 0);
    QVERIFY(backend.addTextOverlay(0) >= 0);
    for (const QString kind : {QStringLiteral("Mask"), QStringLiteral("Overlay")}) {
        const bool mask = kind == QStringLiteral("Mask");
        QVERIFY(mask ? backend.setMaskRange(0, 200, -1) : backend.setOverlayRange(0, 200, -1));
        if (mask) backend.setSelectedMask(0); else backend.setSelectedOverlay(0);
        QQuickItem* start = item(view, qPrintable("preview" + kind + "StartField"));
        QVERIFY(start);
        QTRY_VERIFY(start->isVisible());
        // Only the start is typed (not applied with Enter), then the selection changes.
        start->setProperty("text", backend.formatPreciseTime(300));
        start->setProperty("edited", true);
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "")));
        const QVariantMap range = (mask ? backend.masks() : backend.overlays()).at(0).toMap();
        QCOMPARE(range.value("start").toLongLong(), 300);
        QCOMPARE(range.value("end").toLongLong(), -1);
    }
    backend.requestDiscard();
}

void tst_RecordingEditor::switchKeepsToggleAccessibility()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "appearance")));
    QQuickItem* toggle = item(view, "previewAppearanceToggle");
    QVERIFY(toggle);
    QTRY_VERIFY(toggle->isVisible());
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(toggle);
    QVERIFY(accessible);
    QVERIFY(accessible->state().checkable);
    QCOMPARE(bool(accessible->state().checked), backend.appearanceEnabled());
    QVERIFY(accessible->actionInterface());
    QVERIFY(accessible->actionInterface()->actionNames().contains(QAccessibleActionInterface::toggleAction()));
    const bool before = backend.appearanceEnabled();
    accessible->actionInterface()->doAction(QAccessibleActionInterface::toggleAction());
    QTRY_COMPARE(backend.appearanceEnabled(), !before);
    QCOMPARE(toggle->property("checked").toBool(), !before);
    QCOMPARE(bool(accessible->state().checked), !before);
    // Undo still drives it.
    backend.undo();
    QTRY_COMPARE(toggle->property("checked").toBool(), before);
    backend.requestDiscard();
}

void tst_RecordingEditor::splitDragCommitsOneUndoStep()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    const auto cleanup = qScopeGuard([&] { backend.requestDiscard(); });
    view->resize(1200, 800);
    // X11 applies the resize later. Measure the marker in the final layout,
    // or the pointer lands left of a marker that moved with the wider timeline.
    QTRY_COMPARE(view->rootObject()->size().toSize(), view->size());
    QTRY_VERIFY(backend.duration() > 0);
    QVERIFY(backend.splitAt(1000));
    const auto before = backend.timelineSplits();
    QQuickItem* marker = nullptr;
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) && marker->isVisible()
                && marker->height() > 0);
    const QPoint start = marker->mapToScene(marker->boundingRect().center()).toPoint();
    const QPoint end = start + QPoint(60, 0);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(view, end, 30);
    QTRY_VERIFY(view->rootObject()->property("timelineDragActive").toBool());
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, end);
    const auto after = backend.timelineSplits();
    QCOMPARE(after.size(), 1);
    QVERIFY(after.first().toLongLong() > before.first().toLongLong());
    backend.undo();
    QCOMPARE(backend.timelineSplits(), before);
    backend.redo();
    QCOMPARE(backend.timelineSplits(), after);
}

// #219: Escape during a split or trim drag drops the drag: nothing changes,
// no undo step, and the editor does not ask to close.
void tst_RecordingEditor::escapeCancelsTimelineDrags()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.splitAt(1000));
    const QVariantList splits = backend.timelineSplits();
    QQuickItem* marker = nullptr;
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    QTRY_VERIFY(marker->isVisible() && marker->height() > 0);
    const QPoint center = sceneCenter(marker);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, center);
    QTest::mouseMove(view, center + QPoint(60, 0), 30);
    QTRY_VERIFY(view->rootObject()->property("timelineDragActive").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, center + QPoint(60, 0));
    QCOMPARE(backend.timelineSplits(), splits);
    QVERIFY(!backend.discardConfirmationPending());

    // A trim handle: the live change is undone.
    backend.setTrimStart(300);
    backend.commitTrimEdit();
    QQuickItem* timeline = item(view, "previewTimeline");
    QQuickItem* scrubber = item(view, "previewScrubber");
    QVERIFY(timeline && scrubber);
    QVariant handleX;
    QVERIFY(QMetaObject::invokeMethod(timeline, "posToX", Q_RETURN_ARG(QVariant, handleX), Q_ARG(QVariant, 300)));
    const QPoint handle = scrubber->mapToScene(
        QPointF(handleX.toReal(), scrubber->property("laneCenterY").toReal())).toPoint();
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, handle);
    QTest::mouseMove(view, handle + QPoint(80, 0), 30);
    QTRY_VERIFY(backend.trimStart() > 300);
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(backend.trimStart(), qint64(300));
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, handle + QPoint(80, 0));
    QCOMPARE(backend.trimStart(), qint64(300));
    QVERIFY(!backend.discardConfirmationPending());
    // The drag left no step of its own: one undo goes back past the trim.
    backend.undo();
    QCOMPARE(backend.trimStart(), qint64(0));

    // A focused time field takes Escape for itself, but not from a drag.
    backend.setTrimStart(300);
    backend.commitTrimEdit();
    QQuickItem* field = item(view, "previewTrimStartField");
    QVERIFY(field);
    QTRY_VERIFY(field->isVisible());
    field->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(field->hasActiveFocus());
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, handle);
    QTest::mouseMove(view, handle + QPoint(80, 0), 30);
    QTRY_VERIFY(backend.trimStart() > 300);
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(backend.trimStart(), qint64(300));
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, handle + QPoint(80, 0));
    QCOMPARE(backend.trimStart(), qint64(300));
    // A split drag too.
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    QVERIFY(field->hasActiveFocus());
    const QPoint split = sceneCenter(marker);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, split);
    QTest::mouseMove(view, split + QPoint(60, 0), 30);
    QTRY_VERIFY(view->rootObject()->property("timelineDragActive").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, split + QPoint(60, 0));
    QCOMPARE(backend.timelineSplits(), splits);
    QVERIFY(!backend.discardConfirmationPending());

    // While a crop is edited, Escape cancels the drag and keeps the draft.
    view->rootObject()->forceActiveFocus();
    QTRY_VERIFY(view->rootObject()->hasActiveFocus());
    // Cropping needs a frame on screen.
    QVERIFY(seek(view, 500));
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(player);
    QTRY_VERIFY(player->property("contentRect").toRectF().width() > 0);
    QTRY_VERIFY(item(view, "previewCropButton")->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCropButton"), "clicked"));
    QQuickItem* crop = item(view, "previewCropOverlay");
    QTRY_VERIFY(crop && crop->property("editing").toBool());
    view->rootObject()->forceActiveFocus();
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    const QPoint cropSplit = sceneCenter(marker);
    QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, cropSplit);
    QTest::mouseMove(view, cropSplit + QPoint(60, 0), 30);
    QTRY_VERIFY(view->rootObject()->property("timelineDragActive").toBool());
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, cropSplit + QPoint(60, 0));
    QCOMPARE(backend.timelineSplits(), splits);
    QVERIFY(crop->property("editing").toBool());
    QVERIFY(!backend.discardConfirmationPending());
    backend.requestDiscard();
}

// #218: Escape in a whole-recording category returns to Project settings
// instead of asking to close the editor.
void tst_RecordingEditor::escapeLeavesCategory()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QObject* root = view->rootObject();
    QTRY_VERIFY(root->property("wideEditor").toBool());
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    QTRY_COMPARE(root->property("inspectorKind").toString(), QStringLiteral("appearance"));
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_COMPARE(root->property("inspectorKind").toString(), QStringLiteral("project"));
    QVERIFY(!backend.discardConfirmationPending());
    QVERIFY(view->isVisible());
    backend.requestDiscard();
}

// #217: a category the new format cannot use is not left in the title, and
// the reason names the real cause.
void tst_RecordingEditor::categoryFollowsFormat()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    for (const auto track : {SnapTray::AudioTracks::Track::Microphone, SnapTray::AudioTracks::Track::SystemAudio}) {
        SnapTray::AudioTrackWriter writer(SnapTray::AudioTracks::pathFor(video, track));
        QVERIFY(writer.open());
    }
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(backend.hasSeparateTracks());
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY(backend.duration() > 0);
    QObject* root = view->rootObject();
    QQuickItem* audio = item(view, "previewAudioOptions");
    QVERIFY(audio);
    QTRY_VERIFY(audio->isVisible());
    QVERIFY(!audio->isEnabled());
    QVERIFY2(audio->property("unavailableReason").toString().contains(QStringLiteral("no sound")),
             qPrintable(audio->property("unavailableReason").toString()));

    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    QTRY_COMPARE(root->property("inspectorKind").toString(), QStringLiteral("appearance"));
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    const QString expected = backend.appearanceAvailable() ? QStringLiteral("appearance") : QStringLiteral("project");
    QTRY_COMPARE(root->property("inspectorKind").toString(), expected);
    QCOMPARE(item(view, "previewAppearancePanel")->isVisible(), backend.appearanceAvailable());
    if (!backend.audioMixAvailable()) {
        QVERIFY2(audio->property("unavailableReason").toString().contains(QStringLiteral("MP4")),
                 qPrintable(audio->property("unavailableReason").toString()));
    }
    // A whole editor disabled (as during an export) keeps the summaries: no
    // category claims a missing capability it has.
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    QQuickItem* canvas = item(view, "previewAppearanceOptions");
    QQuickItem* inspector = item(view, "editorInspector");
    QTRY_VERIFY(canvas->isEnabled());
    inspector->setEnabled(false);
    QVERIFY(!canvas->isEnabled());
    QVERIFY(canvas->property("available").toBool());
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(canvas);
    QVERIFY(accessible);
    QCOMPARE(accessible->text(QAccessible::Description), canvas->property("summary").toString());
    inspector->setEnabled(true);
    backend.requestDiscard();
}

// #218: typing in a time field never plays, splits, cuts or seeks.
void tst_RecordingEditor::timeFieldsKeepTypedKeys()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(seek(view, 800));
    const int mask = backend.addMask();
    QVERIFY(mask >= 0);
    QVERIFY(backend.setMaskRange(mask, 200, 1500)); // a range shows the time fields
    backend.setSelectedMask(mask);
    QQuickItem* field = item(view, "previewMaskStartField");
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(field && player);
    QTRY_VERIFY(field->isVisible());
    field->forceActiveFocus();
    QTRY_VERIFY(field->hasActiveFocus());
    QMetaObject::invokeMethod(field, "selectAll");
    QTest::keyClick(view, Qt::Key_Home);
    for (const Qt::Key key : {Qt::Key_Space, Qt::Key_S, Qt::Key_Left, Qt::Key_Right, Qt::Key_Delete,
                              Qt::Key_Backspace, Qt::Key_Period, Qt::Key_M}) {
        QTest::keyClick(view, key);
    }
    QVERIFY(!player->property("playing").toBool());
    QVERIFY(qAbs(player->property("position").toLongLong() - 800) <= 100);
    QVERIFY(backend.timelineSplits().isEmpty());
    QCOMPARE(backend.masks().size(), 1);
    QCOMPARE(backend.selectedMask(), mask);
    QVERIFY(!player->property("muted").toBool());
    QVERIFY(field->hasActiveFocus());
    backend.requestDiscard();
}

// #218: undo/redo and reopening a project never leave the inspector on an
// object that changed under it.
void tst_RecordingEditor::redoAndReopenKeepSelectionHonest()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    {
        RecordingPreviewBackend backend(video);
        backend.setSelectedFormat(RecordingPreviewBackend::GIF);
        QQuickView* view = openPreview(backend);
        QVERIFY(view);
        view->resize(1200, 800);
        QTRY_VERIFY(backend.duration() > 0);
        QObject* root = view->rootObject();
        QVERIFY(backend.addMask() >= 0);
        QVERIFY(backend.setMaskRange(0, 0, 900));
        QVERIFY(backend.addMask() >= 0);
        QVERIFY(backend.setMaskRange(1, 1000, 1800));
        // A real timeline click focuses the delegate that Delete destroys.
        // Selecting only through the backend misses the lost-keyboard bug.
        QQuickItem* segment = nullptr;
        QTRY_VERIFY((segment = delegate(view, "previewMaskSegment1")) && segment->width() > 0);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(segment));
        QTRY_COMPARE(backend.selectedMask(), 1);
        QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
        QTest::keyClick(view, Qt::Key_Delete);
        QTRY_COMPARE(backend.masks().size(), 1);
        QCOMPARE(backend.selectedMask(), -1);
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(backend.masks().size(), 2);
        QCOMPARE(backend.selectedMask(), -1);
        QTRY_VERIFY((segment = delegate(view, "previewMaskSegment0")) && segment->width() > 0);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(segment));
        QTRY_COMPARE(backend.selectedMask(), 0);
        QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend.masks().size(), 1);
        QCOMPARE(backend.selectedMask(), -1);
        QTRY_COMPARE(root->property("inspectorKind").toString(), QStringLiteral("project"));
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(backend.masks().size(), 2);
        backend.requestDiscard();
    }

    // A reopened project starts on Project settings; its masks select normally.
    SnapTray::PreviewEditState state;
    SnapTray::RedactionMask first;
    first.rect = QRect(10, 10, 40, 30);
    first.startMs = 0;
    first.endMs = 900;
    SnapTray::RedactionMask second = first;
    second.startMs = 1000;
    second.endMs = 1800;
    second.style = SnapTray::RedactionMask::Style::Blur;
    state.redaction.masks = {first, second};
    SnapTray::RecordingProject project;
    project.dir = dir.path();
    project.videoName = QStringLiteral("recording.mp4");
    project.recipe = SnapTray::RecordingRecipe::toJson(state, {});
    RecordingPreviewBackend reopened(project.videoPath(), true);
    reopened.setSelectedFormat(RecordingPreviewBackend::GIF);
    reopened.setProject(project);
    QQuickView* view = openPreview(reopened);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY_WITH_TIMEOUT(!reopened.projectLoading(), 10000);
    QTRY_COMPARE(reopened.masks().size(), 2);
    QCOMPARE(reopened.selectedMask(), -1);
    QObject* root = view->rootObject();
    QCOMPARE(root->property("inspectorKind").toString(), QStringLiteral("project"));
    reopened.setSelectedMask(1);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    QTRY_COMPARE(item(view, "previewMaskStartField")->property("text").toString(),
                 reopened.formatPreciseTime(1000));
    reopened.requestDiscard();
}

// #217/#218: every keyboard-reachable control in each inspector has a
// spoken name.
void tst_RecordingEditor::inspectorControlsAreNamed()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QObject* root = view->rootObject();
    QQuickItem* inspector = item(view, "editorInspector");
    QVERIFY(inspector);
    QStringList unnamed;
    const auto sweep = [&](const QString& state) {
        QTest::qWait(100);
        std::function<void(QQuickItem*)> walk = [&](QQuickItem* node) {
            if (!node->isVisible()) return;
            if (node->activeFocusOnTab() && node->isEnabled()) {
                QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(node);
                const QString name = accessible ? accessible->text(QAccessible::Name).trimmed() : QString();
                if (name.isEmpty()) {
                    unnamed << QStringLiteral("%1: %2 (%3)").arg(state, node->objectName(),
                                                                QString::fromLatin1(node->metaObject()->className()));
                }
            }
            for (QQuickItem* child : node->childItems()) walk(child);
        };
        walk(inspector);
    };
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    sweep(QStringLiteral("project"));
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    QTRY_VERIFY(item(view, "previewAppearancePanel")->isVisible());
    sweep(QStringLiteral("appearance"));
    QVERIFY(backend.splitAt(1000));
    QVERIFY(QMetaObject::invokeMethod(root, "selectPart", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(item(view, "previewClipPanel")->isVisible());
    sweep(QStringLiteral("clip"));
    const int mask = backend.addMask();
    backend.setSelectedMask(mask);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    sweep(QStringLiteral("mask"));
    const int overlay = backend.addTextOverlay(0);
    QVERIFY(overlay >= 0);
    backend.setSelectedOverlay(overlay);
    QTRY_VERIFY(item(view, "previewOverlayPanel")->isVisible());
    sweep(QStringLiteral("text"));
    if (backend.addZoomAt(1500) >= 0) {
        backend.setSelectedZoom(0);
        QTRY_VERIFY(item(view, "previewZoomPanel")->isVisible());
        sweep(QStringLiteral("zoom"));
    }
    QVERIFY2(unnamed.isEmpty(), qPrintable(unnamed.join(QLatin1String("\n"))));
    backend.requestDiscard();
}

// #238: VoiceOver could not tell which codec was chosen (two plain buttons with
// the choice shown only as a tint), and dropdowns read only their label.
void tst_RecordingEditor::choicesReadTheirStateToScreenReaders()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::MP4, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;

    QQuickItem* speed = item(view, "previewPlaybackSpeed");
    QVERIFY(speed);
    QQuickItem* speedControl = speed->findChild<QQuickItem*>("editorChoiceControl");
    QVERIFY(speedControl);
    QAccessibleInterface* speedAccessible = QAccessible::queryAccessibleInterface(speedControl);
    QVERIFY(speedAccessible);
    const QString speedName = speedAccessible->text(QAccessible::Name);
    QVERIFY2(speedName.startsWith(QStringLiteral("Preview speed, "))
                 && speedName.length() > QStringLiteral("Preview speed, ").length(),
             qPrintable(speedName));

    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    QQuickItem* h264 = nullptr;
    QQuickItem* hevc = nullptr;
    QTRY_VERIFY((h264 = view->rootObject()->findChild<QQuickItem*>("previewMp4H264")) != nullptr);
    QVERIFY((hevc = view->rootObject()->findChild<QQuickItem*>("previewMp4Hevc")) != nullptr);
    QAccessibleInterface* h264Accessible = QAccessible::queryAccessibleInterface(h264);
    QAccessibleInterface* hevcAccessible = QAccessible::queryAccessibleInterface(hevc);
    QVERIFY(h264Accessible && hevcAccessible);
    QCOMPARE(h264Accessible->role(), QAccessible::RadioButton);
    QCOMPARE(hevcAccessible->role(), QAccessible::RadioButton);
    QVERIFY(h264Accessible->state().checkable);
    backend.setMp4Codec(0);
    QTRY_VERIFY(h264Accessible->state().checked);
    QVERIFY(!hevcAccessible->state().checked);
    if (backend.mp4HevcAvailable()) {
        backend.setMp4Codec(1);
        QTRY_VERIFY(hevcAccessible->state().checked);
        QVERIFY(!h264Accessible->state().checked);
    }
    backend.requestDiscard();
}

// #248: behind the modal export panel, the editor stayed reachable for screen
// readers. It is disabled while the panel is open and usable again after.
void tst_RecordingEditor::exportPanelKeepsTheEditorOutOfReach()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::MP4, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QQuickItem* split = item(view, "previewSplit");
    QVERIFY(split);
    QVERIFY(split->isEnabled());
    QQuickItem* exportButton = item(view, "previewExportOptions");
    QVERIFY(exportButton);
    exportButton->forceActiveFocus();
    QTRY_COMPARE(view->activeFocusItem(), exportButton);

    // Open export from the Export button itself (Return activates it).
    QTest::keyClick(view, Qt::Key_Return);
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    QVERIFY(!split->isEnabled());
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(split);
    QVERIFY(accessible);
    QVERIFY(accessible->state().disabled);

    QMetaObject::invokeMethod(popup, "close");
    QTRY_VERIFY(!popup->property("visible").toBool());
    QTRY_VERIFY(split->isEnabled());
    // onClosed returns focus only to an enabled item, so this relies on the
    // editor being enabled again (opened turns false) before onClosed runs.
    QTRY_COMPARE(view->activeFocusItem(), exportButton);
    backend.requestDiscard();
}

// #253: at the default editor size on Ubuntu the Add effect menu ran past
// the window's bottom edge, cutting "Add Image" in half.
void tst_RecordingEditor::resetDropsUnsubmittedTrim()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::MP4));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    const auto cleanup = qScopeGuard([&] { backend.requestDiscard(); });
    backend.setTrimStart(300);
    backend.commitTrimEdit();
    auto* field = item(view, "previewTrimStartField");
    QVERIFY(field);
    field->setProperty("edited", true);
    field->setProperty("text", QStringLiteral("0:00.500"));
    backend.resetEdits();
    QVERIFY(!field->property("edited").toBool());
    QVERIFY(QMetaObject::invokeMethod(field, "editingFinished"));
    QCOMPARE(backend.trimStart(), 0);
}

void tst_RecordingEditor::effectMenuFitsTheWindow()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    const auto cleanup = qScopeGuard([&] { backend.requestDiscard(); });

    for (const QSize requested : {QSize(1028, 806), QSize(1200, 640), QSize(1200, 900)}) {
        view->resize(requested);
        // A small screen (CI runners) clamps the window: check against the
        // size it got, which is what the user would see.
        QTRY_COMPARE(view->rootObject()->size().toSize(), view->size());
        const QSize size = view->size();
        QVERIFY(QMetaObject::invokeMethod(item(view, "previewAddEffect"), "clicked"));
        QQuickItem* addImage = nullptr;
        QTRY_VERIFY((addImage = delegate(view, QStringLiteral("previewAddImage"))) && addImage->isVisible());
        // Add Image -> menu grid -> the menu's popup item.
        QQuickItem* menuItem = addImage->parentItem()->parentItem();
        QTRY_COMPARE(menuItem->opacity(), 1.0);
        const auto sceneRect = [](QQuickItem* target) {
            return target->mapRectToScene(QRectF(0, 0, target->width(), target->height()));
        };
        const QRectF window(QPointF(0, 0), QSizeF(size));
        // Repeater delegates are positioned during the next polish.
        auto* grid = addImage->parentItem();
        grid->ensurePolished();
        const QRectF imageRect = sceneRect(addImage);
        QList<QRectF> rows{imageRect};
        for (int i = 0; i <= 6; ++i) {
            const QString name = i == 6 ? QStringLiteral("previewAddAudioClip")
                                        : QStringLiteral("previewAddShape%1").arg(i);
            auto* entry = delegate(view, name);
            QVERIFY(entry);
            const QRectF row = sceneRect(entry);
            QVERIFY(!row.isEmpty());
            QVERIFY(window.contains(row));
            for (const auto& previous : rows) QVERIFY(!row.intersects(previous));
            rows.append(row);
        }
        QVERIFY2(window.contains(imageRect),
                 qPrintable(QStringLiteral("%1x%2: Add Image at %3,%4 %5x%6")
                                .arg(size.width()).arg(size.height())
                                .arg(imageRect.x()).arg(imageRect.y())
                                .arg(imageRect.width()).arg(imageRect.height())));
        // The menu never covers the button that opened it.
        QVERIFY2(!sceneRect(menuItem).intersects(sceneRect(item(view, "previewAddEffect"))),
                 qPrintable(QStringLiteral("%1x%2").arg(size.width()).arg(size.height())));
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!addImage->isVisible() || !menuItem->isVisible());
    }
}

// #253: Orca read the export panel as an unnamed "dialog".
void tst_RecordingEditor::exportPanelIsNamed()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    const auto cleanup = qScopeGuard([&] { backend.requestDiscard(); });

    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openExport"));
    QObject* popup = view->rootObject()->findChild<QObject*>("previewExportPanel");
    QTRY_VERIFY(popup && popup->property("opened").toBool());
    QQuickItem* popupItem = qvariant_cast<QQuickItem*>(popup->property("contentItem"))->parentItem();
    QVERIFY(popupItem);
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(popupItem);
    QVERIFY(accessible);
    QCOMPARE(accessible->role(), QAccessible::Dialog);
    QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Export recording"));
}

// #219: after cutting the middle and speeding up the end, the editor shows
// where the playhead lands in the export, and an effect that lies only in
// the cut part is marked as not exported.
void tst_RecordingEditor::outputTimeFollowsCutsAndSpeed()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    const qint64 duration = backend.duration();
    QQuickItem* output = item(view, "previewOutputTime");
    QVERIFY(output);
    QVERIFY(!output->isVisible()); // nothing edited: source and export agree
    QVERIFY(backend.splitAt(600));
    QVERIFY(backend.splitAt(1400));
    backend.setPartDeleted(1, true);
    backend.setPartSpeed(2, 2.0);
    QTRY_VERIFY(output->isVisible());
    const qint64 expectedLength = 600 + (duration - 1400) / 2;
    QVERIFY(qAbs(backend.outputDuration() - expectedLength) <= 1);

    QVERIFY(seek(view, 1000)); // inside the cut part
    QTRY_VERIFY2(output->property("text").toString().startsWith(QStringLiteral("Not exported")),
                 qPrintable(output->property("text").toString()));
    QVERIFY(seek(view, 1600));
    const qint64 at = backend.outputTimeAt(1600);
    QVERIFY(qAbs(at - 700) <= 1); // 600 kept + 200 ms at 2×
    QTRY_VERIFY2(output->property("text").toString().contains(backend.formatPreciseTime(at)),
                 qPrintable(output->property("text").toString()));

    const int cutOnly = backend.addMask();
    QVERIFY(backend.setMaskRange(cutOnly, 700, 1300));
    const int kept = backend.addMask();
    QVERIFY(backend.setMaskRange(kept, 100, 500));
    QQuickItem* hidden = nullptr;
    QQuickItem* shown = nullptr;
    QTRY_VERIFY((hidden = delegate(view, QStringLiteral("previewMaskSegment%1").arg(cutOnly))) != nullptr);
    QTRY_VERIFY((shown = delegate(view, QStringLiteral("previewMaskSegment%1").arg(kept))) != nullptr);
    QTRY_VERIFY(!hidden->property("exported").toBool());
    QVERIFY(shown->property("exported").toBool());
    // Putting the part back brings the effect back.
    backend.setPartDeleted(1, false);
    QTRY_VERIFY(hidden->property("exported").toBool());
    backend.requestDiscard();
}

// Selecting a low-frame-rate overlay must show its content, not just the
// selection rectangle at the fully transparent start of its fade-in.
void tst_RecordingEditor::timelineSelectionRevealsFadedOverlay_data()
{
    QTest::addColumn<int>("fps");
    QTest::addColumn<int>("frameSpacingMs");
    QTest::addColumn<qint64>("start");
    QTest::newRow("five-fps") << 5 << 0 << qint64(600);
    QTest::newRow("two-fps") << 2 << 0 << qint64(0);
    QTest::newRow("sparse-desktop-frames") << 30 << 1000 << qint64(200);
}

void tst_RecordingEditor::timelineSelectionRevealsFadedOverlay()
{
    QFETCH(int, fps);
    QFETCH(int, frameSpacingMs);
    QFETCH(qint64, start);
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video, fps, 20, QSize(160, 90), frameSpacingMs));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY(backend.duration() >= 3600);
    const int overlay = backend.addTextOverlay(0);
    QVERIFY(overlay >= 0);
    backend.setOverlayText(overlay, QStringLiteral("Visible title"));
    QVERIFY(backend.setOverlayRange(overlay, start, 3600));
    backend.setSelectedOverlay(-1);
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(player);
    QSignalSpy decoded(player, SIGNAL(frameReady(QImage)));
    QVERIFY(seek(view, 0));
    QTRY_VERIFY_WITH_TIMEOUT(!decoded.isEmpty(), 5000);
    decoded.clear();
    QQuickItem* segment = nullptr;
    QTRY_VERIFY((segment = delegate(view, QStringLiteral("previewOverlaySegment%1").arg(overlay)))
                && segment->isVisible() && segment->width() > 0);
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, sceneCenter(segment));
    QTRY_COMPARE(backend.selectedOverlay(), overlay);
    // The optimistic seek position can show text briefly before the decoded
    // frame arrives. Assert after delivery, including a sparse source frame.
    QTRY_VERIFY_WITH_TIMEOUT(!decoded.isEmpty(), 5000);
    SnapTray::OverlaySegment expected;
    expected.startMs = start;
    expected.endMs = 3600;
    QTRY_COMPARE_WITH_TIMEOUT(expected.opacityAt(player->property("framePosition").toLongLong()), 1.0, 5000);
    QVERIFY(!player->property("playing").toBool());
    QCOMPARE(player->property("position").toLongLong(), start + 400);
    // Resuming must release the editing time and follow delivered frames again.
    QVERIFY(QMetaObject::invokeMethod(player, "play"));
    QTRY_VERIFY_WITH_TIMEOUT(player->property("framePosition").toLongLong() > start + 400, 5000);
    QVERIFY(QMetaObject::invokeMethod(player, "pause"));
    backend.discard();
}

// #218: clicking a text or mask on the picture selects it, like its block
// on the timeline; a click on nothing still plays.
void tst_RecordingEditor::canvasClickSelectsObjects()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QObject* root = view->rootObject();
    QQuickItem* area = item(view, "previewVideoClickArea");
    QQuickItem* player = item(view, "previewVideoPlayer");
    QVERIFY(area && player);
    const int overlay = backend.addTextOverlay(0);
    QVERIFY(overlay >= 0);
    backend.setOverlayText(overlay, QStringLiteral("Click me"));
    QVERIFY(backend.setOverlayRange(overlay, 0, 600));
    const int mask = backend.addMask();
    QVERIFY(mask >= 0);
    QVERIFY(backend.setMaskRange(mask, 0, 1800));
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    // Hit-testing follows the shown frame, as the objects are drawn.
    const auto showFrame = [&](qint64 ms) {
        return seek(view, ms) && QTest::qWaitFor([player, ms] {
            return qAbs(player->property("framePosition").toLongLong() - ms) <= 100;
        }, 5000);
    };
    QVERIFY(showFrame(300));
    QTRY_VERIFY(player->property("contentRect").toRectF().width() > 0);
    const auto centerOf = [&](const QRectF& r) { return area->mapToScene(r.center()).toPoint(); };

    // A split marker has the keyboard; the selection takes it, so Delete
    // would act on the object and not join the clips.
    QVERIFY(backend.splitAt(1200));
    QQuickItem* marker = nullptr;
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    marker->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(marker->hasActiveFocus());
    QRectF overlayRect;
    QVERIFY(QMetaObject::invokeMethod(&backend, "overlayRectInView", Q_RETURN_ARG(QRectF, overlayRect),
                                      Q_ARG(int, overlay), Q_ARG(QRectF, root->property("zoomTarget").toRectF())));
    QVERIFY(!overlayRect.isEmpty());
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centerOf(overlayRect));
    QTRY_COMPARE(backend.selectedOverlay(), overlay);
    QVERIFY(!player->property("playing").toBool());
    QTRY_VERIFY(view->rootObject()->hasActiveFocus());
    QVERIFY(!marker->hasActiveFocus());
    QCOMPARE(backend.timelineSplits().size(), 1);

    // The text is gone at 1.0 s; the mask under it is what a click picks.
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    QVERIFY(showFrame(1000));
    const QRectF maskRect = backend.maskRectInView(mask, player->property("contentRect").toRectF());
    QVERIFY(!maskRect.isEmpty());
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centerOf(maskRect));
    QTRY_COMPARE(backend.selectedMask(), mask);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    QVERIFY(!player->property("playing").toBool());

    // Inside a zoom the picture is scaled: the click still finds the mask
    // where it is drawn.
    QVERIFY(backend.addZoomAt(1000) >= 0); // GIF draws zooms everywhere
    {
        QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
        QVERIFY(showFrame(1500));
        QTRY_VERIFY(root->property("zoomFactor").toReal() > 1.01);
        const QRectF target = root->property("zoomTarget").toRectF();
        const QRectF viewport = root->property("zoomView").toRectF();
        const qreal factor = root->property("zoomFactor").toReal();
        const QRectF masked = backend.maskRectInView(mask, player->property("contentRect").toRectF());
        // The visible part of the mask, in zoomed (screen) coordinates.
        const QRectF shown = QRectF(target.x() + (masked.x() - viewport.x()) * factor,
                                    target.y() + (masked.y() - viewport.y()) * factor,
                                    masked.width() * factor, masked.height() * factor).intersected(target);
        QVERIFY(!shown.isEmpty());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centerOf(shown));
        QTRY_COMPARE(backend.selectedMask(), mask);
    }
    backend.requestDiscard();
}

// #217: a chosen background image is shown as a thumbnail with its name.
void tst_RecordingEditor::backgroundImageShowsThumbnail()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    // '#' and a space: a hand-built file URL would cut the name at the '#'.
    const QString picture = dir.filePath("beach #1 background.png");
    QImage image(QSize(64, 40), QImage::Format_ARGB32);
    image.fill(QColor("#2a9d8f"));
    QVERIFY(image.save(picture));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY(backend.duration() > 0);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "appearance")));
    QQuickItem* chosen = item(view, "previewAppearanceImageChosen");
    QVERIFY(chosen);
    QTRY_VERIFY(item(view, "previewAppearancePanel")->isVisible());
    QVERIFY(!chosen->isVisible());
    QVERIFY(backend.setAppearanceImage(QUrl::fromLocalFile(picture)));
    QTRY_VERIFY(chosen->isVisible());
    QQuickItem* thumbnail = item(view, "previewAppearanceImageThumbnail");
    QVERIFY(thumbnail);
    QTRY_COMPARE(thumbnail->property("status").toInt(), 1); // Image.Ready
    QCOMPARE(backend.appearanceImageName(), QStringLiteral("beach #1 background.png"));
    backend.requestDiscard();
}

// #219: a split moved or joined from the keyboard leaves the keyboard on
// the timeline or the editor, so its shortcuts keep working.
void tst_RecordingEditor::splitMarkerKeepsKeyboard()
{
    EditorSession session;
    QVERIFY(session.open(RecordingPreviewBackend::GIF, kWideEditor));
    RecordingPreviewBackend& backend = *session.backend;
    QQuickView* view = session.view;
    QVERIFY(backend.splitAt(1000));
    QQuickItem* marker = nullptr;
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    marker->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(marker->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Right);
    QTRY_COMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1100));
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr && marker->hasActiveFocus());
    backend.undo();
    QCOMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1000)); // one step per press
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr && marker->hasActiveFocus());
    // A held key: the press, its repeats and the release are one undo step.
    QTest::keyPress(view, Qt::Key_Right);
    QTRY_COMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1100));
    for (const qint64 expected : {qint64(1200), qint64(1300)}) {
        QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr && marker->hasActiveFocus());
        QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(view, &repeat);
        QTRY_COMPARE(backend.timelineSplits().value(0).toLongLong(), expected);
    }
    // Focus leaves before the key is released: the repeats are already in
    // that one step, so undo and redo give the start and the final place.
    view->rootObject()->forceActiveFocus();
    QTRY_VERIFY(view->rootObject()->hasActiveFocus());
    QTest::keyRelease(view, Qt::Key_Right);
    backend.undo();
    QCOMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1000));
    backend.redo();
    QCOMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1300));
    backend.undo();
    QCOMPARE(backend.timelineSplits().value(0).toLongLong(), qint64(1000));
    QTRY_VERIFY((marker = delegate(view, "previewTimelineSplit0")) != nullptr);
    marker->forceActiveFocus(Qt::TabFocusReason);
    QTRY_VERIFY(marker->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Delete);
    QTRY_VERIFY(backend.timelineSplits().isEmpty());
    QTRY_VERIFY(view->rootObject()->hasActiveFocus());
    // The editor's shortcuts work again: S splits at the playhead.
    QVERIFY(seek(view, 800));
    QTest::keyClick(view, Qt::Key_S);
    QTRY_COMPARE(backend.timelineSplits().size(), 1);
    backend.requestDiscard();
}

// Screenshots of every editor state for review (#230). Runs only when
// SNAPTRAY_EDITOR_DESIGN_DIR is set; SNAPTRAY_EDITOR_CONCEPT optionally names
// the concept image to place next to the selected-effect screenshot.
void tst_RecordingEditor::designEvidence_data()
{
    stableLayoutAndExport_data();
}

void tst_RecordingEditor::designEvidence()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_DESIGN_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_DESIGN_DIR to capture design screenshots");
    QFETCH(bool, dark);
    QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
    // SNAPTRAY_EDITOR_TRANSLATION names a .qm (e.g. build/snaptray_de.qm) to
    // check long translations; its language is added to the file names.
    QTranslator translator;
    const QString qm = qEnvironmentVariable("SNAPTRAY_EDITOR_TRANSLATION");
    if (!qm.isEmpty()) {
        QVERIFY2(translator.load(qm), qPrintable(qm));
        QCoreApplication::installTranslator(&translator);
        theme += QLatin1Char('-') + QFileInfo(qm).completeBaseName().section(QLatin1Char('_'), 1);
    }
    auto removeTranslator = qScopeGuard([&translator] { QCoreApplication::removeTranslator(&translator); });
    auto restoreTheme = useEditorTheme(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    QDir().mkpath(out);
    QTemporaryDir dir;
    const QString video = dir.filePath("demo-recording.mp4");
    QVERIFY(writeRecording(video, 5, 240, QSize(1280, 720)));
    auto& settings = RecordingSettingsManager::instance();
    auto& files = FileSettingsManager::instance();
    const bool autoSave = files.loadAutoSaveRecordings();
    files.saveAutoSaveRecordings(false);
    const auto resetFiles = qScopeGuard([&] { files.saveAutoSaveRecordings(autoSave); });
    const bool keep = settings.keepProjects();
    auto restoreKeep = qScopeGuard([&] { settings.setKeepProjects(keep); });
    settings.setKeepProjects(false);
    {
        SnapTray::CursorTimelineWriter writer(SnapTray::CursorTimelineSidecar::pathFor(video));
        SnapTray::CursorTimelineInfo info;
        info.frameSize = QSize(1280, 720);
        QVERIFY(writer.open(info));
        writer.addSample({0, QPoint(350, 300), true, 0});
        writer.addSample({12000, QPoint(820, 310), true, 0});
        QVERIFY(writer.finish());
        SnapTray::KeyTimelineWriter keys(SnapTray::KeyTimelineSidecar::pathFor(video));
        QVERIFY(keys.open({SnapTray::KeyRecordingMode::Shortcuts, false}));
        keys.add({18000, Qt::Key_C, Qt::ControlModifier, {}});
        QVERIFY(keys.finish());
    }
    for (const auto track : {SnapTray::AudioTracks::Track::Microphone, SnapTray::AudioTracks::Track::SystemAudio}) {
        SnapTray::AudioTrackWriter writer(SnapTray::AudioTracks::pathFor(video, track));
        QVERIFY(writer.open());
        writer.write(QByteArray(48000 * 4, 0), 0);
        writer.close();
    }
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1280, 800);
    QTRY_VERIFY(backend.duration() > 0);
    QObject* root = view->rootObject();
    QVERIFY(seek(view, 12000));
    QTest::qWait(600);
    const auto settle = [&] {
        for (int i = 0; i < 3; ++i) {
            renderFrame(view, 500);
        }
        QTest::qWait(150);
    };
    bool saved = true;
    const auto shot = [&](const QString& name) -> QImage {
        settle();
        const bool expectsExport = name.startsWith("08-") || name.startsWith("09-")
            || name.startsWith("29-") || name.startsWith("33-");
        if (root->findChild<QObject*>("previewExportPanel")->property("opened").toBool() != expectsExport)
            saved = false;
        // Timeline edits invalidate the asynchronously decoded strip.
        if (auto* strip = root->findChild<RecordingFilmstrip*>()) {
            if (!QTest::qWaitFor([strip] { return !strip->loading(); }, 5000)) saved = false;
            renderFrame(view, 500);
        }
        const QImage image = view->grabWindow();
        if (name.startsWith(QStringLiteral("08-export")) || name.startsWith(QStringLiteral("09-export"))) {
            auto* footer = item(view, "previewExportFooter");
            auto* back = item(view, "previewExportBack");
            auto* save = delegate(view, QStringLiteral("previewSaveButton"));
            if (footer && back && save)
                qInfo() << "Export footer geometry" << theme << "footer" << footer->width()
                        << "text" << footer->property("contentWidth")
                        << "back" << back->mapRectToScene(QRectF(QPointF(), back->size()))
                        << "save" << save->mapRectToScene(QRectF(QPointF(), save->size()));
        }
        saved = image.save(out + "/" + name + "-" + theme + ".png") && saved;
        return image;
    };
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    shot("01-project-settings");
    backend.setAppearanceEnabled(true);
    backend.setAppearanceGradientPreset(2);
    backend.setAppearancePadding(2);
    backend.setAppearanceCorners(2);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    shot("00-canvas");
    // A fractional scale can round 979 up to 980 on the native window.
    // Check the actual root size and layout before labelling either capture.
    view->resize(979, 720);
    QTRY_COMPARE(view->width(), 979);
    QTRY_VERIFY(!root->property("wideEditor").toBool());
    QVERIFY(item(view, "editorInspectorScrim")->isVisible());
    shot("31-overlay");
    view->resize(980, 720);
    QTRY_COMPARE(view->width(), 980);
    QTRY_VERIFY(root->property("wideEditor").toBool());
    QVERIFY(!item(view, "editorInspectorScrim")->isVisible());
    shot("32-docked");
    if (qEnvironmentVariableIsSet("SNAPTRAY_EDITOR_BREAKPOINTS_ONLY")) {
        QVERIFY(saved);
        return;
    }
    view->resize(1280, 800);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "pointer")));
    shot("19-pointer");
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "keys")));
    QVERIFY(seek(view, 18200));
    shot("20-keys");
    QVERIFY(seek(view, 12000));
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    if (backend.audioMixAvailable()) {
        QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "audio")));
        shot("21-audio");
    }
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    backend.setAppearanceEnabled(false);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));

    // A realistic timeline: two clips, a zoom, a mask and a title.
    QVERIFY(backend.splitAt(8000));
    QVERIFY(backend.splitAt(16000));
    backend.addZoomAt(26000);
    backend.setZoomRange(0, 22000, 32000);
    const int mask = backend.addMask();
    QVERIFY(mask >= 0);
    QVERIFY(backend.setMaskRange(mask, 8000, 16000));
    QVERIFY(backend.addTextOverlay(6400) >= 0);
    QVERIFY(backend.setOverlayRange(0, 6000, 18000));
    backend.setOverlayText(0, QStringLiteral("Blue hour"));
    backend.setSelectedMask(mask);
    QTRY_VERIFY(item(view, "previewMaskPanel")->isVisible());
    QVERIFY(seek(view, 12000));
    settings.setKeepProjects(true);
    QTest::qWait(500);
    const QImage selected = shot("02-mask-selected");
    backend.setMaskStyle(mask, 1);
    shot("22-pixelate");
    backend.setMaskStyle(mask, 2);
    shot("23-blur");

    backend.setSelectedOverlay(0);
    QTRY_VERIFY(item(view, "previewOverlayPanel")->isVisible());
    shot("03-text-selected");

    if (!backend.zoomSegments().isEmpty()) {
        backend.setSelectedZoom(0);
        QTRY_VERIFY(item(view, "previewZoomPanel")->isVisible());
        shot("04-zoom-selected");
    }

    QVERIFY(QMetaObject::invokeMethod(root, "selectPart", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(item(view, "previewClipPanel")->isVisible());
    shot("05-clip-selected");
    backend.setPartSpeed(1, 2);
    QVERIFY(QMetaObject::invokeMethod(root, "selectPart", Q_ARG(QVariant, 1)));
    QVERIFY(seek(view, 12000));
    QCOMPARE(backend.outputTimeAt(12000), 10000);
    shot("24-speed");
    backend.setPartSpeed(1, 4);
    QVERIFY(QMetaObject::invokeMethod(root, "selectPart", Q_ARG(QVariant, 1)));
    shot("25-speed-4x");
    backend.setPartDeleted(1, true);
    QVERIFY(QMetaObject::invokeMethod(root, "selectPart", Q_ARG(QVariant, 1)));
    shot("26-cut");
    backend.setPartDeleted(1, false);
    backend.setPartSpeed(1, 1);
    backend.setTrimStart(3000);
    backend.setTrimEnd(41000);
    QCOMPARE(backend.outputDuration(), 38000);
    shot("27-trim");

    backend.setAppearanceEnabled(true);
    backend.setAppearancePadding(2);
    backend.setAppearanceCorners(2);
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "appearance")));
    QTRY_VERIFY(item(view, "previewAppearancePanel")->isVisible());
    shot("06-canvas-settings");
    backend.setAppearanceEnabled(false);

    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCropButton"), "clicked"));
    QTRY_VERIFY(item(view, "previewCropOverlay")->property("editing").toBool());
    settle();
    {
        const QRectF content = item(view, "previewVideoPlayer")->property("contentRect").toRectF();
        item(view, "previewCropOverlay")->setProperty("draftRect",
            QRectF(content.x() + content.width() * 0.15, content.y() + content.height() * 0.15,
                   content.width() * 0.6, content.height() * 0.6));
    }
    shot("07-crop-editing");
    auto* field = delegate(view, "previewCrop_width");
    QVERIFY(field);
    field->setProperty("text", "1800");
    field->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(root, "openExport"));
    QVERIFY(field->property("invalid").toBool());
    shot("28-crop-error");
    QVERIFY(QMetaObject::invokeMethod(field, "discardEdit"));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCropOverlay"), "cancel"));

    QObject* popup = root->findChild<QObject*>("previewExportPanel");
    QVERIFY(popup);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QVERIFY(QMetaObject::invokeMethod(root, "openExport"));
    QTRY_VERIFY(popup->property("opened").toBool());
    shot("08-export-mp4");
    settings.setKeepProjects(false);
    shot("29-retention");
    view->resize(640, 480);
    shot("33-compact-export");
    view->resize(1280, 800);
    QVERIFY(QMetaObject::invokeMethod(popup, "exportRequested"));
    QVERIFY(!backend.isProcessing());
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    shot("09-export-gif");
    backend.setSelectedFormat(RecordingPreviewBackend::WebP);
    shot("09-export-webp");
    QVERIFY(QMetaObject::invokeMethod(popup, "returnRequested"));
    QTRY_VERIFY(!popup->property("opened").toBool());

    view->resize(640, 480);
    QTRY_VERIFY(!root->property("wideEditor").toBool());
    backend.setSelectedMask(mask);
    root->setProperty("inspectorOpen", true);
    shot("10-narrow-inspector");
    root->setProperty("inspectorOpen", false);
    shot("11-narrow-preview");
    backend.setSelectedMask(-1);
    backend.setCropRect(QRect(120, 64, 800, 480));
    QVERIFY(QMetaObject::invokeMethod(item(view, "previewCompareButton"), "clicked"));
    QTRY_VERIFY(root->property("comparingOriginal").toBool());
    shot("34-compare");
    backend.requestDiscard();
    shot("30-discard");
    backend.cancelDiscard();
    QVERIFY(saved);

    // Side by side with the approved concept's editor (Concept 01, section 03).
    const QString concept = qEnvironmentVariable("SNAPTRAY_EDITOR_CONCEPT");
    if (!concept.isEmpty() && QFile::exists(concept)) {
        const QImage source(concept);
        // The "03 Video editor" section of the 1536×1024 concept board.
        const QRect editorArea(QPointF(36.0 / 1536 * source.width(), 565.0 / 1024 * source.height()).toPoint(),
                               QSizeF(1475.0 / 1536 * source.width(), 420.0 / 1024 * source.height()).toSize());
        const QImage designed = source.copy(editorArea);
        const int width = 1600;
        // Physical pixels on both sides: the window grab carries a device pixel ratio.
        QImage left = designed.scaledToWidth(width, Qt::SmoothTransformation);
        QImage right = selected.scaledToWidth(width, Qt::SmoothTransformation);
        left.setDevicePixelRatio(1.0);
        right.setDevicePixelRatio(1.0);
        const int gap = 24;
        const int label = 44;
        QImage board(width, label + left.height() + gap + label + right.height(), QImage::Format_ARGB32);
        board.fill(dark ? QColor("#17181b") : QColor("#f4f5f7"));
        QPainter painter(&board);
        painter.setRenderHint(QPainter::Antialiasing);
        QFont font = painter.font();
        font.setPixelSize(22);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(dark ? QColor("#eeeeee") : QColor("#212121"));
        painter.drawText(QRect(12, 0, width, label), Qt::AlignVCenter, QStringLiteral("Concept 01 · Video editor"));
        painter.drawImage(0, label, left);
        const int y = label + left.height() + gap;
        painter.drawText(QRect(12, y, width, label), Qt::AlignVCenter,
                         QStringLiteral("SnapTray editor (this PR) · %1").arg(theme));
        painter.drawImage(0, y + label, right);
        painter.end();
        QVERIFY(board.save(out + "/00-concept-comparison-" + theme + ".png"));
    }
    QVERIFY(saved);
    backend.requestDiscard();

}

void tst_RecordingEditor::designEvidenceError_data()
{
    designEvidence_data();
}

// The export error state, for the same review set (#216).
void tst_RecordingEditor::designEvidenceError()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_DESIGN_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_DESIGN_DIR to capture design screenshots");
    QFETCH(bool, dark);
    QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
    QTranslator translator;
    const auto qm = qEnvironmentVariable("SNAPTRAY_EDITOR_TRANSLATION");
    if (!qm.isEmpty()) {
        QVERIFY(translator.load(qm));
        QCoreApplication::installTranslator(&translator);
        theme += QLatin1Char('-') + QFileInfo(qm).completeBaseName().section(QLatin1Char('_'), 1);
    }
    const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
    auto restoreTheme = useEditorTheme(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    QDir().mkpath(out);
    QTemporaryDir dir;
    // An export that cannot read the recording.
    const QString broken = dir.filePath("broken.mp4");
    QFile file(broken);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("Incomplete recording data");
    file.close();
    RecordingPreviewBackend failing(broken);
    failing.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* errorView = openPreview(failing);
    QVERIFY(errorView);
    errorView->resize(1200, 800);
    failing.save();
    QTRY_VERIFY_WITH_TIMEOUT(!failing.isProcessing(), 20000);
    QTRY_VERIFY(!failing.errorMessage().isEmpty());
    for (int i = 0; i < 3; ++i) {
        renderFrame(errorView, 500);
    }
    QTest::qWait(150);
    QVERIFY(errorView->grabWindow().save(out + "/12-export-error-" + theme + ".png"));
    failing.requestDiscard();
}


void tst_RecordingEditor::operationVideo_data()
{
    QTest::addColumn<QString>("scenario");
    QTest::newRow("218-selection") << QStringLiteral("selection");
    QTest::newRow("219-timeline") << QStringLiteral("timeline");
    QTest::newRow("220-flow") << QStringLiteral("flow");
}

// Frames for the operation videos attached to #218, #219 and #220. Runs only
// when SNAPTRAY_EDITOR_VIDEO_DIR is set; each row writes <dir>/<row>/frame-*.png
// (turned into a video with ffmpeg, see docs/developer/ui-design-guidelines.md).
void tst_RecordingEditor::operationVideo()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_VIDEO_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_VIDEO_DIR to record the operation videos");
    QFETCH(QString, scenario);
    auto restoreTheme = useEditorTheme(ToolbarStyleType::Dark);
    QTemporaryDir dir;
    const QString video = dir.filePath("demo-recording.mp4");
    QVERIFY(writeRecording(video, 5)); // 4 s
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY(backend.duration() > 0);
    QObject* root = view->rootObject();
    QVERIFY(QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, "")));
    FrameRecorder rec(view, out + "/" + QString::fromLatin1(QTest::currentDataTag()));
    const auto at = [&](QQuickItem* target, qreal fx, qreal fy) {
        return target->mapToScene(QPointF(target->width() * fx, target->height() * fy)).toPoint();
    };
    QQuickItem* timeline = item(view, "previewTimeline");
    QQuickItem* scrubber = item(view, "previewScrubber");
    const auto timelinePoint = [&](qint64 ms) {
        QVariant x;
        QMetaObject::invokeMethod(timeline, "posToX", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, ms));
        return scrubber->mapToScene(QPointF(x.toReal(), scrubber->property("laneCenterY").toReal())).toPoint();
    };
    QVERIFY(timeline && scrubber);

    if (scenario == QLatin1String("selection")) {
        QVERIFY(backend.splitAt(2000));
        const int mask = backend.addMask();
        QVERIFY(backend.setMaskRange(mask, 300, 1800));
        const int text = backend.addTextOverlay(0);
        backend.setOverlayText(text, QStringLiteral("Release notes"));
        QVERIFY(backend.setOverlayRange(text, 1000, 3200));
        backend.addZoomAt(2600);
        QVERIFY(seek(view, 1300));
        rec.caption(QStringLiteral("#218 · One selection drives the picture, the timeline and the inspector"));
        rec.frame(12);
        rec.caption(QStringLiteral("Click a mask on the timeline: the inspector shows that mask"));
        QQuickItem* maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment%1").arg(mask));
        QVERIFY(maskBlock);
        rec.click(rec.centerOf(maskBlock), 14);
        QCOMPARE(backend.selectedMask(), mask);
        QVERIFY(seek(view, 1300)); // selecting moved the playhead to the mask's start
        rec.caption(QStringLiteral("Click the text on the picture: the same text is selected"));
        QRectF textRect;
        QVERIFY(QMetaObject::invokeMethod(&backend, "overlayRectInView", Q_RETURN_ARG(QRectF, textRect),
                                          Q_ARG(int, text), Q_ARG(QRectF, root->property("zoomTarget").toRectF())));
        rec.click(item(view, "previewVideoClickArea")->mapToScene(textRect.center()).toPoint(), 14);
        QCOMPARE(backend.selectedOverlay(), text);
        if (!backend.zoomSegments().isEmpty()) {
            rec.caption(QStringLiteral("Click a zoom block"));
            QQuickItem* zoomBlock = waitForVisibleDelegate(view, QStringLiteral("previewZoomSegment0"));
            QVERIFY(zoomBlock);
            rec.click(rec.centerOf(zoomBlock), 12);
        }
        rec.caption(QStringLiteral("Double-click a clip on the video lane"));
        rec.doubleClick(timelinePoint(2900), 12);
        QTRY_VERIFY(item(view, "previewClipPanel")->isVisible());
        rec.caption(QStringLiteral("Delete leaves the selected clip out of the export"));
        rec.key(Qt::Key_Delete, Qt::NoModifier, 14);
        rec.caption(QStringLiteral("Undo puts it back; the selection never points at another object"));
        rec.click(rec.centerOf(item(view, "previewUndoButton")), 14);
        rec.caption(QStringLiteral("Typing a time: Space and S are text, not play or split"));
        maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment%1").arg(mask));
        QVERIFY(maskBlock);
        rec.click(rec.centerOf(maskBlock), 6);
        QVERIFY(rec.retype("previewMaskStartField", QStringLiteral("0.5 s")));
        rec.frame(8);
        rec.key(Qt::Key_Return, Qt::NoModifier, 10);
        rec.caption(QStringLiteral("Escape returns to Project settings"));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 6);
        rec.key(Qt::Key_Escape, Qt::NoModifier, 16);
        QTRY_COMPARE(root->property("inspectorKind").toString(), QStringLiteral("project"));
    } else if (scenario == QLatin1String("timeline")) {
        const int mask = backend.addMask();
        QVERIFY(backend.setMaskRange(mask, 500, 1500));
        const int text = backend.addTextOverlay(0);
        backend.setOverlayText(text, QStringLiteral("Title"));
        QVERIFY(backend.setOverlayRange(text, 1800, 3000));
        QVERIFY(seek(view, 900));
        rec.caption(QStringLiteral("#219 · Effects sit on their own lanes and are edited in place"));
        rec.frame(12);
        QQuickItem* maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment%1").arg(mask));
        QVERIFY(maskBlock);
        rec.caption(QStringLiteral("Drag a block to move it"));
        rec.click(rec.centerOf(maskBlock), 4);
        rec.drag(rec.centerOf(maskBlock), rec.centerOf(maskBlock) + QPoint(90, 0));
        maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment%1").arg(mask));
        QVERIFY(maskBlock);
        rec.caption(QStringLiteral("Drag an edge to change its length"));
        rec.drag(at(maskBlock, 1.0, 0.5) - QPoint(2, 0), at(maskBlock, 1.0, 0.5) + QPoint(70, 0));
        rec.caption(QStringLiteral("Each drag is one undo step"));
        rec.click(rec.centerOf(item(view, "previewUndoButton")), 14);
        QQuickItem* textBlock = waitForVisibleDelegate(view, QStringLiteral("previewOverlaySegment%1").arg(text));
        QVERIFY(textBlock);
        rec.caption(QStringLiteral("Escape during a drag cancels it: nothing changes"));
        rec.click(rec.centerOf(textBlock), 4);
        rec.drag(rec.centerOf(textBlock), rec.centerOf(textBlock) - QPoint(120, 0), true);
        QCOMPARE(backend.overlays().at(text).toMap().value("start").toLongLong(), qint64(1800));
        rec.caption(QStringLiteral("Exact times in the inspector, for short or overlapping blocks"));
        maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment%1").arg(mask));
        QVERIFY(maskBlock);
        rec.click(rec.centerOf(maskBlock), 6);
        QVERIFY(rec.retype("previewMaskStartField", QStringLiteral("0.25")));
        rec.key(Qt::Key_Return, Qt::NoModifier, 12);
        rec.caption(QStringLiteral("Split twice and cut the middle clip"));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        QVERIFY(seek(view, 1200));
        rec.click(rec.centerOf(item(view, "previewSplit")), 6);
        QVERIFY(seek(view, 2400));
        rec.click(rec.centerOf(item(view, "previewSplit")), 6);
        rec.doubleClick(timelinePoint(1800), 6);
        rec.click(rec.centerOf(item(view, "previewPartCut")), 14);
        rec.caption(QStringLiteral("The export time follows cuts: the playhead in a cut part is not exported"));
        rec.click(timelinePoint(1700), 14);
        rec.click(timelinePoint(3000), 14);
        rec.caption(QStringLiteral("2× on the last clip: the export gets shorter"));
        rec.doubleClick(timelinePoint(3200), 6);
        QQuickItem* speed = item(view, "previewPartSpeed");
        QTRY_VERIFY(speed->isVisible());
        QQuickItem* speedControl = speed->findChild<QQuickItem*>("editorChoiceControl");
        rec.click(rec.centerOf(speedControl), 6);
        rec.key(Qt::Key_Down, Qt::NoModifier, 3);
        rec.key(Qt::Key_Down, Qt::NoModifier, 3);
        rec.key(Qt::Key_Return, Qt::NoModifier, 16);
    } else {
        QVERIFY(seek(view, 0)); // the first frame is on screen
        rec.caption(QStringLiteral("#220 · A new recording, from trim to export"));
        rec.frame(12);
        rec.caption(QStringLiteral("Trim: turn on the handles, then drag the start"));
        rec.click(rec.centerOf(item(view, "previewTrimButton")), 8);
        rec.drag(timelinePoint(backend.trimStart()), timelinePoint(backend.trimStart() + 300));
        rec.caption(QStringLiteral("Split at the playhead, then play the second clip at 2×"));
        QVERIFY(seek(view, 2000));
        rec.click(rec.centerOf(item(view, "previewSplit")), 8);
        rec.doubleClick(timelinePoint(2800), 6);
        QQuickItem* speed = item(view, "previewPartSpeed");
        QTRY_VERIFY(speed->isVisible());
        rec.click(rec.centerOf(speed->findChild<QQuickItem*>("editorChoiceControl")), 6);
        rec.key(Qt::Key_Down, Qt::NoModifier, 3);
        rec.key(Qt::Key_Down, Qt::NoModifier, 3);
        rec.key(Qt::Key_Return, Qt::NoModifier, 10);
        QCOMPARE(backend.timelineParts().size(), 2);
        QCOMPARE(backend.timelineParts().at(1).toMap().value("speed").toDouble(), 2.0);
        rec.caption(QStringLiteral("Canvas: a frame and a background for the whole recording"));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        rec.click(rec.centerOf(item(view, "previewAppearanceOptions")), 8);
        QQuickItem* toggle = item(view, "previewAppearanceToggle");
        QTRY_VERIFY(toggle->isVisible());
        if (!backend.appearanceEnabled()) rec.click(rec.centerOf(toggle), 8);
        if (QQuickItem* swatch = waitForVisibleDelegate(view, QStringLiteral("previewAppearanceGradient2"))) rec.click(rec.centerOf(swatch), 12);
        QVERIFY(seek(view, 1000));
        rec.caption(QStringLiteral("Add effect: text at the playhead"));
        rec.click(rec.centerOf(item(view, "previewAddEffect")), 6);
        QVERIFY(rec.clickWhenVisible("previewAddText", 6));
        QVERIFY(rec.retype("previewOverlayText", QStringLiteral("New in 2.0")));
        rec.frame(8);
        rec.caption(QStringLiteral("Add effect: a mask, then a zoom"));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        QVERIFY(seek(view, 1500));
        rec.click(rec.centerOf(item(view, "previewAddEffect")), 6);
        QVERIFY(rec.clickWhenVisible("previewAddMask", 10));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        QVERIFY(seek(view, 3000));
        rec.click(rec.centerOf(item(view, "previewAddEffect")), 6);
        QVERIFY(rec.clickWhenVisible("previewAddZoom", 12));
        QCOMPARE(backend.masks().size(), 1);
        QCOMPARE(backend.overlays().size(), 1);
        QCOMPARE(backend.zoomSegments().size(), 1);
        QVERIFY(backend.appearanceEnabled());
        QVERIFY(backend.hasTrim());
        rec.caption(QStringLiteral("Export: choose GIF, then Export"));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        rec.click(rec.centerOf(item(view, "previewExportOptions")), 10);
        QObject* panel = root->findChild<QObject*>("previewExportPanel");
        QTRY_VERIFY(panel->property("opened").toBool());
        rec.frame(10);
        QSignalSpy saveRequested(&backend, &RecordingPreviewBackend::saveRequested);
        QQuickItem* saveButton = delegate(view, QStringLiteral("previewSaveButton"));
        QVERIFY(saveButton);
        rec.click(rec.centerOf(saveButton), 2);
        rec.caption(QStringLiteral("Exporting… the edits stay in the recording"));
        for (int i = 0; i < 300 && saveRequested.isEmpty(); ++i) {
            rec.frame();
            QTest::qWait(50);
        }
        QVERIFY(!saveRequested.isEmpty());
        rec.caption(QStringLiteral("Exported: next, SnapTray asks where to save the GIF"));
        rec.frame(16);
        const QString resultDir = out + QStringLiteral("/220-flow");
        const auto retain = [](const QString& source, const QString& destination) {
            QFile input(source);
            QSaveFile output(destination);
            if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) return false;
            constexpr qint64 kChunkSize = 64 * 1024;
            while (!input.atEnd()) {
                const QByteArray bytes = input.read(kChunkSize);
                if (bytes.isEmpty() || output.write(bytes) != bytes.size()) return false;
            }
            return output.commit();
        };
        QVERIFY(retain(saveRequested.first().at(0).toString(), resultDir + "/export.gif"));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        // Keep the same edits and exercise MP4 through the export controls too.
        rec.caption(QStringLiteral("Export the same edits as MP4"));
        rec.click(rec.centerOf(item(view, "previewExportOptions")), 6);
        QTRY_VERIFY(panel->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(item(view, "previewExportFormat"), "activated", Q_ARG(int, 0)));
        QCOMPARE(backend.selectedFormat(), RecordingPreviewBackend::MP4);
        rec.frame(8);
        saveRequested.clear();
        rec.click(rec.centerOf(delegate(view, QStringLiteral("previewSaveButton"))), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!saveRequested.isEmpty() || !backend.errorMessage().isEmpty(), 90000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(!saveRequested.isEmpty());
        const QString mp4 = resultDir + "/export.mp4";
        QVERIFY(retain(saveRequested.first().at(0).toString(), mp4));
        auto transcoder = IVideoTranscoder::create();
        QVERIFY(transcoder);
        const auto probe = transcoder->probe(mp4);
        QVERIFY(probe.valid && probe.durationMs > 0);
        QCOMPARE(probe.videoCodec, QStringLiteral("h264"));
        QVERIFY(qAbs(probe.durationMs - backend.trimmedDuration()) <= 100);
        const QJsonObject edits{{"durationMs", double(backend.duration())},
            {"trimStart", double(backend.trimStart())}, {"trimEnd", double(backend.trimEnd())},
            {"outputDurationMs", double(backend.trimmedDuration())},
            {"parts", QJsonArray::fromVariantList(backend.timelineParts())},
            {"masks", backend.masks().size()}, {"overlays", backend.overlays().size()},
            {"zooms", backend.zoomSegments().size()}};
        QFile editsFile(resultDir + "/edit-state.json");
        QVERIFY(editsFile.open(QIODevice::WriteOnly));
        QVERIFY(editsFile.write(QJsonDocument(edits).toJson()) > 0);
        qInfo() << "Editor flow MP4" << probe.videoSize << probe.durationMs;
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Cancelled);
        rec.caption(QStringLiteral("GIF and MP4 exported with the same edits"));
        rec.frame(12);
    }
    backend.discard();
}

// #220: the export status is read on an opaque panel, not straight over
// whatever frame the video shows behind the dimmed overlay.
void tst_RecordingEditor::exportProgressSitsOnPanel()
{
    QFETCH(bool, dark);
    auto restoreTheme = useEditorTheme(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video, 30, 240, QSize(1280, 720)));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::GIF);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    view->resize(1200, 800);
    QTRY_VERIFY(backend.duration() > 0);
    backend.save();
    QTRY_VERIFY(backend.isProcessing());
    QQuickItem* card = item(view, "previewProcessingCard");
    QVERIFY(card);
    QVERIFY(card->isVisible());
    QCOMPARE(card->property("color").value<QColor>().alpha(), 255);
    QQuickItem* status = item(view, "previewProcessingStatus");
    QVERIFY(status);
    QVERIFY(card->isAncestorOf(status));
    QVERIFY(card->isAncestorOf(item(view, "previewCancelExportButton")));
    auto* segment = item(view, "previewIndeterminateProgress");
    QVERIFY(segment && segment->parentItem());
    auto* track = segment->parentItem();
    // Capture during a real determinate export, away from rounded ends.
    QTRY_VERIFY_WITH_TIMEOUT(backend.processProgress() >= 10 && !backend.processIndeterminate(), 20000);
    QVERIFY(backend.isProcessing());
    auto* fill = item(view, "previewDeterminateProgress");
    QVERIFY(fill);
    QTRY_VERIFY(fill->width() > 8 && fill->width() < track->width() - 8);
    QVERIFY(renderFrame(view, 500));
    const QImage image = view->grabWindow();
    QVERIFY(!image.isNull());
    const auto pixel = [&](qreal x) {
        const QPoint point = (track->mapToScene({x, track->height() / 2})
                              * image.devicePixelRatio()).toPoint();
        const QColor color = image.pixelColor(point);
        qInfo() << "Progress sample" << point << color.name();
        return color;
    };
    const auto foreground = pixel(fill->width() / 2);
    const auto background = pixel((fill->width() + track->width()) / 2);
    QCOMPARE(foreground, segment->property("color").value<QColor>());
    QCOMPARE(background, track->property("color").value<QColor>());
    QVERIFY(visualContrast(foreground, background) >= 3.0);
    QVERIFY(item(view, "previewCancelExportButton")->isEnabled());
    // Inside the window, with the close question's longer text too.
    view->close();
    QTRY_VERIFY(backend.exportCloseQuestionPending());
    const QRectF bounds = card->mapRectToScene(QRectF(0, 0, card->width(), card->height()));
    QVERIFY(QRectF(0, 0, view->width(), view->height()).contains(bounds));
    backend.cancelExportFromClose();
    QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
}

// #220: a kept project, from the first export to a second reopen, with real
// input. Runs only when SNAPTRAY_EDITOR_VIDEO_DIR is set; writes
// <dir>/220-reopen/frame-*.png.
void tst_RecordingEditor::operationVideoReopen()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_VIDEO_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_VIDEO_DIR to record the operation videos");
    auto restoreTheme = useEditorTheme(ToolbarStyleType::Dark);
    QTemporaryDir dir;
    auto& settings = RecordingSettingsManager::instance();
    const bool keptBefore = settings.keepProjects();
    auto restoreProjects = qScopeGuard([&settings, keptBefore] {
        settings.setKeepProjects(keptBefore);
        SnapTray::RecordingProjects::setRootForTests(QString());
    });
    SnapTray::RecordingProjects::setRootForTests(dir.filePath(QStringLiteral("projects")));
    settings.setKeepProjects(true);
    const QString video = dir.filePath(QStringLiteral("demo-recording.mp4"));
    QVERIFY(writeRecording(video, 5)); // 4 s
    FrameRecorder rec(nullptr, out + QStringLiteral("/220-reopen"));

    // As the library opens a project: the editor first, then the project.
    const auto open = [&](RecordingPreviewBackend& backend, const SnapTray::RecordingProject* project) -> QQuickView* {
        QQuickView* view = openPreview(backend);
        if (!view) return nullptr;
        if (project) backend.setProject(*project);
        view->resize(1200, 800);
        if (!QTest::qWaitFor([&] { return backend.duration() > 0 && !backend.projectLoading(); }, 10000)) return nullptr;
        QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, ""));
        rec.setView(view);
        return view;
    };
    // Export as GIF; the save dialog is replaced by a rename into the folder.
    const auto exportAs = [&](RecordingPreviewBackend& backend, QQuickView* view, const QString& name) {
        QSignalSpy saveRequested(&backend, &RecordingPreviewBackend::saveRequested);
        QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
        QSignalSpy exportClicked(item(view, "previewExportOptions"), SIGNAL(clicked()));
        qInfo() << "Reopen export button" << view->isActive() << view->devicePixelRatio()
                << rec.centerOf(item(view, "previewExportOptions"));
        rec.click(rec.centerOf(item(view, "previewExportOptions")), 10);
        qInfo() << "Reopen export clicks" << exportClicked.count();
        QCOMPARE(exportClicked.count(), 1);
        QObject* panel = view->rootObject()->findChild<QObject*>("previewExportPanel");
        QTRY_VERIFY(panel->property("opened").toBool());
        QQuickItem* saveButton = delegate(view, QStringLiteral("previewSaveButton"));
        QVERIFY(saveButton);
        rec.click(rec.centerOf(saveButton), 2);
        for (int i = 0; i < 300 && saveRequested.isEmpty(); ++i) {
            rec.frame();
            QTest::qWait(50);
        }
        QVERIFY(!saveRequested.isEmpty());
        const QString saved = dir.filePath(name);
        QVERIFY(QFile::rename(saveRequested.first().at(0).toString(), saved));
        backend.completeSave(RecordingPreviewBackend::SaveOutcome::Saved, saved);
        QTRY_COMPARE(closed.count(), 1);
    };

    // 1. A new recording: a title and a mask, exported.
    {
        RecordingPreviewBackend backend(video);
        backend.setSelectedFormat(RecordingPreviewBackend::GIF);
        QQuickView* view = open(backend, nullptr);
        QVERIFY(view);
        QVERIFY(seek(view, 600));
        rec.caption(QStringLiteral("#220 · A kept recording: edit, export, reopen, change, undo/redo, export, reopen"));
        rec.frame(14);
        rec.caption(QStringLiteral("Add a title and a mask"));
        rec.click(rec.centerOf(item(view, "previewAddEffect")), 6);
        QVERIFY(rec.clickWhenVisible("previewAddText", 6));
        QVERIFY(rec.retype("previewOverlayText", QStringLiteral("Version 1")));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        rec.key(Qt::Key_Escape, Qt::NoModifier, 4);
        QVERIFY(seek(view, 1500));
        rec.click(rec.centerOf(item(view, "previewAddEffect")), 6);
        QVERIFY(rec.clickWhenVisible("previewAddMask", 10));
        rec.key(Qt::Key_Escape, Qt::NoModifier, 6);
        rec.caption(QStringLiteral("Export: the recording is kept in Recording Library with its edits"));
        exportAs(backend, view, QStringLiteral("first.gif"));
    }
    QList<SnapTray::RecordingProject> projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);

    // 2. Reopened: the edits are there; a change, undone and redone, exported.
    {
        RecordingPreviewBackend backend(projects.first().videoPath(), true);
        QQuickView* view = open(backend, &projects.first());
        QVERIFY(view);
        QCOMPARE(backend.overlays().size(), 1);
        QCOMPARE(backend.masks().size(), 1);
        QVERIFY(seek(view, 1600));
        rec.caption(QStringLiteral("Reopened from Recording Library: \"Editable project\", the title and the mask are back"));
        rec.frame(20);
        rec.caption(QStringLiteral("Change: select the mask and delete it"));
        QQuickItem* maskBlock = waitForVisibleDelegate(view, QStringLiteral("previewMaskSegment0"));
        QVERIFY(maskBlock);
        rec.click(rec.centerOf(maskBlock), 8);
        QCOMPARE(backend.selectedMask(), 0);
        rec.key(Qt::Key_Delete, Qt::NoModifier, 12);
        QCOMPARE(backend.masks().size(), 0);
        rec.caption(QStringLiteral("Undo brings the mask back"));
        rec.click(rec.centerOf(item(view, "previewUndoButton")), 14);
        QCOMPARE(backend.masks().size(), 1);
        rec.caption(QStringLiteral("Redo deletes it again"));
        rec.click(rec.centerOf(item(view, "previewRedoButton")), 14);
        QCOMPARE(backend.masks().size(), 0);
        rec.caption(QStringLiteral("Export again: the project now keeps the title only"));
        exportAs(backend, view, QStringLiteral("second.gif"));
    }
    projects = SnapTray::RecordingProjects::list();
    QCOMPARE(projects.size(), 1);

    // 3. Reopened again: the second export's edits.
    {
        RecordingPreviewBackend backend(projects.first().videoPath(), true);
        QQuickView* view = open(backend, &projects.first());
        QVERIFY(view);
        QCOMPARE(backend.overlays().size(), 1);
        QCOMPARE(backend.masks().size(), 0);
        QVERIFY(seek(view, 1600));
        rec.caption(QStringLiteral("Reopened again: the title is kept and the deleted mask stays deleted"));
        rec.frame(12);
        QQuickItem* textBlock = waitForVisibleDelegate(view, QStringLiteral("previewOverlaySegment0"));
        QVERIFY(textBlock);
        rec.click(rec.centerOf(textBlock), 20);
        QCOMPARE(backend.selectedOverlay(), 0);
        backend.discard();
    }
}

void tst_RecordingEditor::designEvidenceStates_data()
{
    designEvidence_data();
}

// #220: the states around an export and a kept project, for the same review
// set as designEvidence. Runs only when SNAPTRAY_EDITOR_DESIGN_DIR is set.
void tst_RecordingEditor::designEvidenceStates()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_DESIGN_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_DESIGN_DIR to capture design screenshots");
    QFETCH(bool, dark);
    QString theme = dark ? QStringLiteral("dark") : QStringLiteral("light");
    QTranslator translator;
    const auto qm = qEnvironmentVariable("SNAPTRAY_EDITOR_TRANSLATION");
    if (!qm.isEmpty()) {
        QVERIFY(translator.load(qm));
        QCoreApplication::installTranslator(&translator);
        theme += QLatin1Char('-') + QFileInfo(qm).completeBaseName().section(QLatin1Char('_'), 1);
    }
    const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
    auto restoreTheme = useEditorTheme(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    QDir().mkpath(out);
    QTemporaryDir dir;
    const auto shot = [&](QQuickView* view, const QString& name) {
        for (int i = 0; i < 3; ++i) {
            renderFrame(view, 500);
        }
        return view->grabWindow().save(out + "/" + name + "-" + theme + ".png");
    };

    // Exporting, the close question during it, and the result of cancelling.
    // A longer, larger recording so the export is still running when grabbed.
    {
        const QString video = dir.filePath(QStringLiteral("demo-recording.mp4"));
        QVERIFY(writeRecording(video, 30, 240, QSize(1280, 720)));
        RecordingPreviewBackend backend(video);
        backend.setSelectedFormat(RecordingPreviewBackend::GIF);
        QQuickView* view = openPreview(backend);
        QVERIFY(view);
        view->resize(1200, 800);
        QTRY_VERIFY(backend.duration() > 0);
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "")));
        backend.setAppearanceEnabled(true);
        backend.setAppearancePadding(2);
        QVERIFY(backend.addTextOverlay(500) >= 0);
        backend.setOverlayText(0, QStringLiteral("Release notes"));
        backend.setSelectedOverlay(-1);
        backend.save();
        QTRY_VERIFY(backend.isProcessing());
        QTRY_VERIFY_WITH_TIMEOUT(backend.processProgress() > 5 || !backend.isProcessing(), 20000);
        QVERIFY2(backend.isProcessing(), "the export finished before it could be grabbed");
        QVERIFY(shot(view, QStringLiteral("15-exporting")));
        view->close(); // the window's close button
        QTRY_VERIFY(backend.exportCloseQuestionPending());
        QVERIFY(shot(view, QStringLiteral("16-close-while-exporting")));
        backend.keepExporting();
        QTRY_VERIFY(!backend.exportCloseQuestionPending());
        backend.cancelExport();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.isProcessing(), 20000);
        QVERIFY(shot(view, QStringLiteral("17-export-cancelled")));
        // Cancelling keeps the edits.
        QCOMPARE(backend.overlays().size(), 1);
        QVERIFY(backend.appearanceEnabled());
        backend.discard();
    }

    // A reopened project: the header says so and the saved edits are back.
    {
        const QString video = dir.filePath(QStringLiteral("recording.mp4"));
        QVERIFY(writeRecording(video));
        SnapTray::PreviewEditState state;
        SnapTray::RedactionMask mask;
        mask.rect = QRect(20, 20, 60, 30);
        mask.startMs = 0;
        mask.endMs = 1500;
        state.redaction.masks = {mask};
        SnapTray::RecordingProject project;
        project.dir = dir.path();
        project.videoName = QStringLiteral("recording.mp4");
        project.recipe = SnapTray::RecordingRecipe::toJson(state, {});
        RecordingPreviewBackend backend(project.videoPath(), true);
        backend.setSelectedFormat(RecordingPreviewBackend::GIF);
        QQuickView* view = openPreview(backend);
        QVERIFY(view);
        backend.setProject(project);
        view->resize(1200, 800);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.projectLoading(), 10000);
        QCOMPARE(backend.masks().size(), 1);
        QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "openSection", Q_ARG(QVariant, "")));
        QVERIFY(seek(view, 500));
        QVERIFY(shot(view, QStringLiteral("18-reopened-project")));
        backend.discard();
    }
}

void tst_RecordingEditor::dialogButtonPreservesMouseFocus()
{
    QTemporaryDir dir;
    const QString video = dir.filePath("recording.mp4");
    QVERIFY(writeRecording(video));
    RecordingPreviewBackend backend(video);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QQmlComponent component(view->engine());
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls.Basic
        import SnapTrayQml
        Item {
            width: 300; height: 150; z: 100
            TextField { objectName: "focusField"; width: 250; text: "pending input" }
            DialogButton { objectName: "focusButton"; y: 60; text: "Action" }
        }
    )", QUrl("qrc:/SnapTrayQml/FocusFixture.qml"));
    std::unique_ptr<QObject> fixture(component.create());
    QVERIFY2(fixture, qPrintable(component.errorString()));
    auto* container = qobject_cast<QQuickItem*>(fixture.get());
    QVERIFY(container);
    container->setParentItem(view->rootObject());
    auto* field = container->findChild<QQuickItem*>("focusField");
    auto* button = container->findChild<QQuickItem*>("focusButton");
    QVERIFY(field && button);
    field->forceActiveFocus();
    QTRY_VERIFY(field->hasActiveFocus());
    QSignalSpy editingFinished(field, SIGNAL(editingFinished()));
    QSignalSpy clicked(button, SIGNAL(clicked()));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, button->mapToScene(QPointF(30, 20)).toPoint());
    QCOMPARE(clicked.size(), 1);
    QVERIFY(field->hasActiveFocus());
    QCOMPARE(editingFinished.size(), 0);
    button->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(view, Qt::Key_Space);
    QCOMPARE(clicked.size(), 2);
    fixture.reset();
    backend.requestDiscard();
}

void tst_RecordingEditor::mixedDpiWindowMove()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_EDITOR_MIXED_DPI_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_EDITOR_MIXED_DPI_DIR for a real two-screen test");
    QScreen* primary = QGuiApplication::primaryScreen();
    QScreen* secondary = nullptr;
    for (auto* screen : QGuiApplication::screens()) {
        if (screen != primary && !qFuzzyCompare(screen->devicePixelRatio(), primary->devicePixelRatio())) {
            secondary = screen;
            break;
        }
    }
    if (!secondary) QSKIP("Two physical screens with different Qt DPRs are required");
    QVERIFY(QDir().mkpath(out));
    QTemporaryDir dir;
    const QString video = dir.filePath("mixed-dpi.mp4");
    QVERIFY(writeRecording(video));
    RecordingPreviewBackend backend(video);
    backend.setSelectedFormat(RecordingPreviewBackend::MP4);
    QQuickView* view = openPreview(backend);
    QVERIFY(view);
    QTRY_VERIFY(backend.duration() > 0);
    QVERIFY(seek(view, 1000)); // Static layout evidence; playback is checked separately.
    QVERIFY(backend.addTextOverlay(0) >= 0);
    QVERIFY(backend.addMask() >= 0);
    const auto masks = backend.masks();
    const auto overlays = backend.overlays();
    const auto crop = backend.cropRect();
    int capture = 0;
    for (const QSize size : {QSize(1200, 800), QSize(640, 480)}) {
        view->resize(size);
        QTRY_COMPARE(view->size(), size);
        const QMargins initialMargins = view->frameMargins();
        for (QScreen* screen : {primary, secondary, primary}) {
            view->setPosition(screen->availableGeometry().topLeft() + QPoint(20, 20));
            view->requestActivate();
            QTRY_COMPARE(view->screen(), screen);
            QTRY_COMPARE(view->devicePixelRatio(), screen->devicePixelRatio());
            QTest::qWait(200);
            const QSize actualSize = view->size();
#ifdef Q_OS_WIN
            // A client at the logical minimum must not inherit the previous
            // screen's larger physical minimum when moving to a lower DPI.
            if (size == view->minimumSize())
                QCOMPARE(actualSize, size);
#endif
            // Windows can adjust client size as native non-client margins
            // change. Verify a bounded adjustment and the real UI bounds.
            const QMargins margins = view->frameMargins();
            constexpr int kRoundingAllowance = 4;
            QVERIFY(qAbs(actualSize.width() - size.width()) <= initialMargins.left() + initialMargins.right()
                    + margins.left() + margins.right() + kRoundingAllowance);
            QVERIFY(qAbs(actualSize.height() - size.height()) <= initialMargins.top() + initialMargins.bottom()
                    + margins.top() + margins.bottom() + kRoundingAllowance);
            QTRY_COMPARE(view->rootObject()->width(), qreal(actualSize.width()));
            QTRY_COMPARE(view->rootObject()->height(), qreal(actualSize.height()));
            QTRY_COMPARE(view->rootObject()->property("wideEditor").toBool(), size == QSize(1200, 800));
            const auto* player = item(view, "previewVideoPlayer");
            QVERIFY(player && player->width() > 0 && player->height() > 0);
            const QRectF bounds(QPointF(0, 0), QSizeF(actualSize));
            QVERIFY(bounds.contains(player->mapRectToScene(QRectF(QPointF(0, 0), player->size()))));
            QCOMPARE(backend.masks(), masks);
            QCOMPARE(backend.overlays(), overlays);
            QCOMPARE(backend.cropRect(), crop);
            auto* exportButton = item(view, "previewExportOptions");
            QVERIFY(exportButton && exportButton->isVisible() && exportButton->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(exportButton, "clicked"));
            auto* panel = view->rootObject()->findChild<QObject*>("previewExportPanel");
            QVERIFY(panel);
            QTRY_VERIFY(panel->property("opened").toBool());
            const QRectF panelRect(panel->property("x").toReal(), panel->property("y").toReal(),
                                   panel->property("width").toReal(), panel->property("height").toReal());
            QVERIFY(bounds.contains(panelRect));
            QTest::qWait(200);
            QImage image = view->grabWindow();
            const qreal dpr = view->devicePixelRatio();
            QCOMPARE(image.size(), QSize(qRound(actualSize.width() * dpr), qRound(actualSize.height() * dpr)));
            image.setDevicePixelRatio(dpr);
            QVERIFY(image.save(out + QStringLiteral("/move-%1.png").arg(capture++, 2, 10, QLatin1Char('0'))));
            qInfo() << "Mixed DPI move" << screen->name() << "DPR" << dpr
                    << "requested" << size << "logical" << actualSize << "pixels" << image.size() << "export" << panelRect;
            QVERIFY(QMetaObject::invokeMethod(panel, "close"));
            QTRY_VERIFY(!panel->property("opened").toBool());
        }
    }
    backend.requestDiscard();
}

QTEST_MAIN(tst_RecordingEditor)
#include "tst_RecordingEditor.moc"
