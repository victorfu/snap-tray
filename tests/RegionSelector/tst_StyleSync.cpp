#include "../ClipboardTestIsolation.h"
#include <QtTest/QtTest>

#include <algorithm>
#include <memory>

#include <QBackingStore>
#include <QClipboard>
#include <QTextEdit>
#include "InlineTextEditor.h"
#include "region/TextAnnotationEditor.h"
#include <QGuiApplication>
#include <QSettings>
#include <QScreen>
#include <QQuickWindow>
#include <QQuickItem>
#include <QScopeGuard>
#include <QQmlDebuggingEnabler>
#include <QQmlEngine>
#include "qml/QmlOverlayManager.h"
#include "qml/QmlOverlayPanel.h"
#include "qml/RegionControlViewModel.h"
#include <QtMath>
#include "RegionSelector.h"
#include "RegionSelectorTestAccess.h"
#include "platform/CursorConfinement.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/ShapeAnnotation.h"
#include "annotations/MosaicRectAnnotation.h"
#include "history/HistoryRecorder.h"
#include "settings/FileSettingsManager.h"
#include "PlatformFeatures.h"
#include <QSemaphore>
#include <QQuickView>
#include "qml/InlineBeautify.h"
#include <QTranslator>
#include "qml/QmlBeautifyPanel.h"
#include "ui/DesignSystem.h"
#include "ToolbarStyle.h"
#include <QDir>
#include <atomic>
#include "annotations/EmojiStickerAnnotation.h"
#include "annotations/PolylineAnnotation.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorStyleCatalog.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "../ToolbarHostKeys.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/PinToolOptionsViewModel.h"
#include "platform/QtQuickBackendPolicy.h"
#include "settings/AnnotationSettingsManager.h"
#include "settings/OCRSettingsManager.h"
#include "detection/OCRTypes.h"
#include "detection/RecognitionSession.h"
#include "qml/OCRResultViewModel.h"
#include "detection/LiveTextOverlay.h"
#include "annotation/ColorPickOverlay.h"
#include "annotation/AnnotationSelectionController.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/Settings.h"
#include "region/RegionInputHandler.h"
#include "region/RegionSettingsHelper.h"
#include "region/RegionToolbarHandler.h"
#include "qml/RegionToolbarViewModel.h"
#include "region/CaptureShortcutHintsOverlay.h"
#include "region/CaptureChromeWindow.h"
#include "region/MagnifierOverlay.h"
#include "region/CursorRulerPainter.h"
#include "region/MagnifierPanel.h"
#include "region/SelectionDimensionLabel.h"
#include "region/SelectionDirtyRegionPlanner.h"
#include "tools/ToolManager.h"
#include "../ScopedWidthSettings.h"

namespace {
const QRect kSelectionRect(40, 40, 160, 120);
const QPoint kSelectionBodyPos(180, 140);
const QPoint kArrowControlHandlePos(100, 80);
const QPoint kArrowDraggedControlPos(110, 86);

// The completed selection shows the arrow while hovered and while dragged.
void verifySelectionBodyCursor(const QCursor& cursor)
{
    QCOMPARE(cursor.shape(), Qt::ArrowCursor);
}

bool isSelectionBodyCursor(const QCursor& cursor)
{
    return cursor.shape() == Qt::ArrowCursor;
}

// Repeater delegates are only reachable through the visual tree.
QQuickItem* findToolbarButton(QQuickItem* node, ToolId tool)
{
    // The delegate's Loader has a buttonId too; only the button has a tooltip.
    if (node->property("tooltipText").isValid()
        && node->property("buttonId").toInt() == static_cast<int>(tool)) {
        return node;
    }
    for (auto* child : node->childItems())
        if (auto* found = findToolbarButton(child, tool)) return found;
    return nullptr;
}

void addFilledRect(AnnotationLayer& layer, const QRect& rect, const QColor& color, int width)
{
    layer.addItem(std::make_unique<ShapeAnnotation>(rect, ShapeType::Rectangle, color, width, true));
}

void addSelectedArrow(AnnotationLayer& layer, const QColor& color = Qt::red)
{
    layer.addItem(std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), color, 3));
    layer.setSelectedIndex(0);
}

QImage transparentCanvas(const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    return image;
}

class ScopedAutoSaveOff
{
public:
    ScopedAutoSaveOff() { settings.saveAutoSaveScreenshots(false); }
    ~ScopedAutoSaveOff() { settings.saveAutoSaveScreenshots(previous); }
private:
    FileSettingsManager& settings = FileSettingsManager::instance();
    bool previous = settings.loadAutoSaveScreenshots();
};
}  // namespace

class TestRegionSelectorStyleSync : public QObject
{
    Q_OBJECT

private:
    static void prepareSelectionTool(RegionSelector& selector);
    static void addSelectedCurvedArrow(RegionSelector& selector);
    static QRect showToolbarForTool(RegionSelector& selector, ToolId tool);
    static void mouse(RegionSelector& selector, QEvent::Type type, QPoint pos,
                      Qt::MouseButton button = Qt::LeftButton);
    static void prepareLiveTextSelector(RegionSelector& selector, const QRect& area);
    static LiveTextOverlay* startLiveText(RegionSelector& selector);
    static void drag(RegionSelector& selector, QPoint from, QPoint via, QPoint to);
    static void dispatchHeldMouseMove(RegionSelector& selector, const QPoint& pos);
    static void initializeWithSolidCapture(RegionSelector& selector, QScreen* screen,
                                           const QColor& color);
    static void initializeRevealed(RegionSelector& selector, QScreen* screen);
    static QString moveCursorFromToolbarToSelection(RegionSelector& selector, ToolId tool);
    static void verifyColorShortcutsIgnored(RegionSelector& selector);
    static void prepareSmartFocus(RegionSelector& selector);
    static void detachToolbarWhenOffscreen(RegionSelector& selector);

private slots:
    void beautifyOutput_data()
    {
        QTest::addColumn<QString>("route");
        for (const auto* name : {"copy", "save", "pin"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void beautifyOutput()
    {
        QFETCH(QString, route);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto previous = qgetenv("SNAPTRAY_HISTORY_DIR");
        qputenv("SNAPTRAY_HISTORY_DIR", dir.filePath("history").toUtf8());
        const ScopedAutoSaveOff autoSaveOff;
        auto restore = qScopeGuard([&] {
            QCoreApplication::sendPostedEvents(qApp, QEvent::MetaCall);
            SnapTray::HistoryRecorder::instance().waitForIdleForTests();
            if (previous.isNull()) qunsetenv("SNAPTRAY_HISTORY_DIR");
            else qputenv("SNAPTRAY_HISTORY_DIR", previous);
        });
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setPostCaptureActionsEnabled(false);
        const QRect area(100, 100, 240, 160);
        preparePatternSelector(selector, area);
        selector.m_cornerRadius = 0;
        addFilledRect(*selector.m_annotationLayer, QRect(150, 150, 40, 40), Qt::red, 1);
        auto* vm = selector.m_toolbarViewModel;
        vm->handleButtonClicked(int(ToolId::Beautify));
        auto* look = selector.m_inlineLook.get();
        QVERIFY(look);
        BeautifySettings settings;
        settings.padding = 32;
        settings.backgroundType = BeautifyBackgroundType::Solid;
        settings.backgroundColor = Qt::green;
        settings.shadowEnabled = false;
        look->setSettings(settings);
        QSignalSpy written(&SnapTray::HistoryRecorder::instance(), &SnapTray::HistoryRecorder::captureSessionWritten);
        QImage output;
        if (route == "pin") {
            QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
            vm->handleButtonClicked(int(ToolId::Pin));
            QCOMPARE(pinned.size(), 1);
            output = pinned.first().first().value<QPixmap>().toImage();
            QCOMPARE(selector.pinBase().deviceIndependentSize().toSize(), area.size());
            auto annotations = selector.takePinItems();
            QCOMPARE(annotations.size(), size_t(1));
            QVERIFY(annotations.front()->boundingRect().contains(QPoint(70, 70)));
        } else if (route == "copy") {
            selector.m_guiClipboardWriter = [&](const QImage& image, auto done) { output = image; done(true); };
            vm->handleButtonClicked(int(ToolId::Copy));
        } else {
            const QString path = dir.filePath("styled.png");
            selector.m_exportManager->m_saveFileDialog = [path](auto...) { return path; };
            QSignalSpy saved(&selector, &RegionSelector::saveCompleted);
            vm->handleButtonClicked(int(ToolId::Save));
            QTRY_COMPARE(saved.size(), 1);
            output = QImage(path);
        }
        const auto dpr = selector.m_devicePixelRatio;
        QCOMPARE(output.size(), QSize(304, 224) * dpr);
        QVERIFY(output.pixelColor(4, 4).green() > 220);
        QVERIFY(output.pixelColor(QPoint(102, 102) * dpr).red() > 220);
        QTRY_COMPARE(written.size(), 1);
        QVERIFY(written.first().at(1).toBool());
        const auto entry = SnapTray::HistoryStore::loadEntry(written.first().at(0).toString());
        QVERIFY(entry && entry->beautify);
        QCOMPARE(entry->beautify->padding, 32);
    }

    void inlineBeautify_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void inlineBeautify()
    {
        QFETCH(bool, dark);
        QTranslator translator;
        const auto qm = qEnvironmentVariable("SNAPTRAY_INLINE_TRANSLATION");
        if (!qm.isEmpty()) {
            QVERIFY(translator.load(qm));
            QCoreApplication::installTranslator(&translator);
        }
        const auto oldStyle = ToolbarStyleConfig::loadStyle();
        auto restore = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            ToolbarStyleConfig::saveStyle(oldStyle);
            DesignSystem::instance().refreshTheme();
        });
        ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
        DesignSystem::instance().refreshTheme();
        const auto out = qEnvironmentVariable("SNAPTRAY_INLINE_EVIDENCE");
        const auto capture = [&](QWindow* window, const QString& name) {
            if (out.isEmpty()) return;
            auto* view = qobject_cast<QQuickView*>(window);
            QVERIFY(view && QTest::qWaitForWindowExposed(view));
            QTest::qWait(250);
            QVERIFY(view->grabWindow().save(QDir(out).filePath(name + (dark ? "-dark.png" : "-light.png"))));
        };
        QPixmap sample(QFINDTESTDATA("../../src/qml/settings/PreviewLake.jpg"));
        QVERIFY(!sample.isNull());
        sample = sample.scaled(800, 480, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).copy(0, 0, 800, 480);

        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QRect selection(40, 40, qMin(800, screen->size().width() - 80), qMin(480, screen->size().height() - 140));
        QPixmap background(screen->size() * dpr);
        background.setDevicePixelRatio(dpr);
        background.fill(QColor("#9293a6"));
        {
            QPainter painter(&background);
            painter.drawPixmap(selection, sample);
        }
        selector.initializeForScreen(screen, background);
        RegionSelectorTestAccess::markInitialRevealRevealed(selector);
        selector.show();
        selector.m_selectionManager->setFromDetectedWindow(selection);
        auto* vm = selector.m_toolbarViewModel;
        QVERIFY(vm->isToolVisible(ToolId::Beautify));
        vm->handleButtonClicked(int(ToolId::Beautify));
        auto* quick = selector.m_inlineLook.get();
        QVERIFY(quick && vm->beautifyActive());
        quick->applyPreset(2);
        quick->setPadding(64);
        quick->setAspectRatio(0);
        QTRY_VERIFY(selector.m_qmlSubToolbar->isVisible());
        const auto raw = selector.prepareSelectionExport(false);
        const auto result = selector.prepareSelectionExport();
        QVERIFY(result.isValid());
        QCOMPARE(result.pixmap.width(), raw.pixmap.width() + qRound(128 * dpr));
        QCOMPARE(selector.m_selectionManager->selectionRect(), selection);
        selector.syncCompletedSelectionFloatingUi();
        QTRY_VERIFY(selector.m_qmlToolbar->isVisible());
        const QRect frame = quick->fitFrame(selection, selector.rect());
        QVERIFY(selector.rect().contains(frame));
        QVERIFY(selector.rect().contains(quick->fitFrame(selector.rect(), selector.rect())));
        capture(selector.m_qmlToolbar->window(), "region-toolbar");
        capture(selector.m_qmlSubToolbar->window(), "region-quick");
        if (!out.isEmpty())
            QVERIFY(selector.grab(frame).save(QDir(out).filePath(dark ? "region-dark.png" : "region-light.png")));
        vm->handleButtonClicked(int(ToolId::Arrow));
        QVERIFY(vm->beautifyActive());
        QVERIFY(!selector.m_toolOptionsViewModel->quickBeautify());
        const auto center = frame.center();
        const auto from = center - QPoint(90, 40);
        const auto to = center + QPoint(90, 40);
        QTest::mousePress(&selector, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(&selector, center);
        QTest::mouseMove(&selector, to);
        QTest::mouseRelease(&selector, Qt::LeftButton, Qt::NoModifier, to);
        QTRY_COMPARE(selector.m_annotationLayer->itemCount(), size_t(1));
        QVERIFY(selector.m_annotationLayer->contentBoundingRect().contains(quick->toDocument(center).toPoint()));
        capture(selector.m_qmlSubToolbar->window(), "region-arrow");
        if (!out.isEmpty())
            QVERIFY(selector.grab(frame).save(QDir(out).filePath(dark ? "annotated-dark.png" : "annotated-light.png")));
        vm->handleButtonClicked(int(ToolId::Beautify));
        QCOMPARE(selector.m_inlineLook.get(), quick);
        quick->customize();
        QTRY_VERIFY(selector.m_beautifyEditor && selector.m_beautifyEditor->isVisible());
        auto* view = qobject_cast<QQuickView*>(selector.m_beautifyEditor->window());
        QVERIFY(view && view->rootObject());
        capture(view, "region-editor");
        if (!out.isEmpty()) {
            auto* root = view->rootObject();
            root->setProperty("maxWidth", 360);
            root->setProperty("maxHeight", 552);
            QTRY_COMPARE(view->width(), 360);
            capture(view, "region-compact");
        }
        auto* draft = selector.m_beautifyEditor->findChild<SnapTray::BeautifyPanelBackend*>();
        QVERIFY(draft);
        draft->setPadding(96);
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(!selector.m_beautifyEditor->isVisible());
        QCOMPARE(quick->padding(), 64);
        const auto history = RegionSelectorTestAccess::currentHistoryRequest(selector);
        QVERIFY(history && history->beautify);
        QCOMPARE(history->beautify->padding, 64);
        selector.disableBeautify();
        QVERIFY(!vm->beautifyActive());
        QCOMPARE(selector.prepareSelectionExport().pixmap.size(), raw.pixmap.size());
        selector.close();
    }

    void testHostToolbarKeys()
    {
        RegionSelector selector;
        selector.show();
        showToolbarForTool(selector, ToolId::Pencil);
        verifyToolbarHostKeys(selector, *selector.m_qmlSubToolbar, selector.m_toolbarViewModel,
                              selector.m_textEditor, Qt::Key_Space);
    }

    void toolbarIsReachableByKeyboard();
    void keyboardReachesVisibleRegionControls();
    void initTestCase();
    void testUsesAuthorityModeByDefault();
    void testStrokeAndMosaicWidthsRestoreIndependently();
    void selectedArrowStyleIsUndoable();
    void selectionStyleSurvivesTemporaryHide()
    {
        RegionSelector selector;
        RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
        addSelectedArrow(*selector.m_annotationLayer);
        auto* vm = selector.m_toolOptionsViewModel;
        QVERIFY(vm->showArrowStyleSection());
        selector.m_exportInProgress = true;
        selector.syncDetachedSelectionUiDuringPaint();
        selector.m_exportInProgress = false;
        selector.syncRegionSubToolbar(false);
        QVERIFY(vm->showArrowStyleSection());
        selector.m_inputState.showSubToolbar = false;
        selector.syncRegionSubToolbar(false);
        selector.m_inputState.showSubToolbar = true;
        selector.syncRegionSubToolbar(false);
        QVERIFY(vm->showArrowStyleSection());
    }
    void replayRulersUseCaptureScale()
    {
        MagnifierOverlay overlay(nullptr);
        overlay.m_style = RegionCaptureSettingsManager::CursorCompanionStyle::Rulers;
        overlay.m_captureDpr = overlay.devicePixelRatioF() + 1;
        overlay.m_cursorPos = QPoint(172, 120);
        QImage actual(400, 300, QImage::Format_ARGB32_Premultiplied);
        actual.fill(Qt::transparent);
        QImage expected = actual.copy();
        QPainter painter(&actual);
        overlay.paintCurrentStyle(painter, actual.size());
        painter.end();
        painter.begin(&expected);
        CursorRulerPainter::paint(painter, expected.size(), overlay.m_cursorPos, {}, overlay.m_captureDpr);
        painter.end();
        QCOMPARE(actual, expected);
    }
    void colorPickSamplesFrozenScreenshot_data();
    void colorPickSamplesFrozenScreenshot();
    void pickedColorEditsSelectionUndoably();
    void arrowEndpointDragIsUndoable();
    void annotationDragAcrossScreens_data();
    void annotationDragAcrossScreens();
    void hotkeyLeavesHistoryReplay();
    void hotkeyPreservesInlineText_data();
    void hotkeyPreservesInlineText();
    void mKeyPreservesCaptureSelection();
    void multiSelectionGroupEditsAreSingleSteps();
    void groupDragOwnsArrowKeys();
    void selectAllDuringSingleDragPreservesMoveUndo();
    void polylineVertexDragIsUndoable();
    void toolbarCopyCommitsInlineText();
    void screenRemovedDuringDropdown();
    void screenGeometryChangeCancelsCapture_data();
    void screenGeometryChangeCancelsCapture();
    void screenGeometryChangeDuringCopy_data();
    void screenGeometryChangeDuringCopy();
    void screenChangesCancelOnce_data();
    void screenChangesCancelOnce();
    void sendMenuCommitsOpenArrowPolyline();
    void emojiMoveIsUndoable();
    void shapeMoveIsUndoable();
    void escapeMidDragRestores();
    void rightClickMidDragRestores();
    void undoDisabledWhileDragging();
    void testRegionSelectionUsesOpenCenterCrosshair();
    void testSelectionBodyHoverUsesArrowCursor();
    void testSelectionBodyHoverUsesEventPosWhenLiveCursorLags();
    void testSelectionCompletionShowsToolbarBeforeChromePaint();
    void testSelectionCompletionPositionsToolbarBeforeChromePaint();
    void testSelectionDragUsesArrowCursor();
    void selectionDragKeepsPointerOnCaptureScreen_data();
    void selectionDragKeepsPointerOnCaptureScreen();
    void confinedResizeReachesScreenEdge_data();
    void confinedResizeReachesScreenEdge();
    void confinedMoveFromToolbarGap();
    void cursorConfinementCleanup();
    void testHiddenControlsDoNotSendMouseMovesDuringDrag();
    void testReleaseOverFloatingUiFinishesSelectionDrag();
    void testReleaseOverFloatingUiFinishesDrawingDrag();
    void testReleaseOverFloatingUiCancelsSingleClickAnnotation_data();
    void testReleaseOverFloatingUiCancelsSingleClickAnnotation();
    void testOverlayRequestRestoreReturnsArrowToolCursor();
    void testFloatingToolbarWindowOwnsArrowCursor();
    void testSuggestionKeepsToolbarPosition();
    void testToolbarLeaveRestoresArrowToolCrossCursor();
    void testToolbarLeaveRestoresSelectionBodyCursor();
    void testArrowControlReleaseRestoresSelectionBodyCursor();
    void testRestoreRegionCursorAfterArrowControlHoverReturnsSelectionBodyCursor();
    void testPopupRestoreReturnsSelectionBodyCursor();
    void testPopupRestoreReturnsMosaicCursor();
    void testMosaicWidthChangeImmediatelyUpdatesCursor();
    void testInitializeForScreen_DisabledMagnifierPreventsVisibility();
    void testInitializeForScreen_BeaverStyleDisablesMagnifierMode();
    void testInitializeForScreen_BeaverStyleSkipsMagnifierPrewarm();
    void testInitializeForScreen_MagnifierStylePrewarmsCache();
    void testSmartFocusDwellAndDrag();
    void testSmartFocusGeometry();
    void testSmartFocusRejectsUncertainEdges();
    void testSmartFocusIgnoresColorShortcuts();
    void testSmartFocusSelectionLifecycle();
    void testSmartFocusKeepsWindowWhileMoving();
    void testPresetRegionSurvivesReadyDetector();
    void testInitialHitWhileChildrenArePending();
#ifdef Q_OS_WIN
    void testCycleCaptureTargetBeforeSelection();
    void testElementMoveSchedulesOneProbe();
    void testPendingDetectorDoesNotBlockDrag();
    void testCompletedDragMatchesFullRepaint();
    void profileRegionDrag();
    void testVirtualScreenSwitchDuringDetection();
#endif
    void testCopySamplesLatestPointBeforePaint();
    void testRecognitionUsesVisiblePixels();
    void openTextEditorFollowsAnnotations()
    {
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        prepareLiveTextSelector(selector, QRect(20, 20, 100, 100));
        selector.m_ocrRunnerOverride = [](const QPixmap& pixels, const auto& done) {
            const auto center = pixels.toImage().pixelColor(pixels.rect().center());
            done({true, center == Qt::black ? "covered" : "visible"});
        };
        selector.showOCRResultDialog({true, "visible"}, selector.prepareSelectionExport().pixmap);
        auto* vm = selector.findChild<OCRResultViewModel*>();
        QVERIFY(vm);
        addFilledRect(*selector.m_annotationLayer, QRect(40, 40, 60, 60), Qt::black, 1);
        QTRY_COMPARE(vm->text(), QString("covered"));
        selector.m_annotationLayer->undo();
        QTRY_COMPARE(vm->text(), QString("visible"));
        vm->close();
    }
    void testLiveTextSelection();
    void testLiveTextReturnsToPreviousTool();
    static QColor pixelAt(int x, int y)
    {
        // Continuous ramps keep JPEG samples away from sharp wraparound edges.
        const auto ramp = [](int v) { return qAbs(v % 510 - 255); };
        return QColor(ramp(x), ramp(y), ramp(x + y));
    }

    static void preparePatternSelector(RegionSelector& selector, const QRect& area, qreal testDpr = 0)
    {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal scale = testDpr > 0 ? testDpr : screen->devicePixelRatio();
        const QSize canvas = testDpr > 0 ? QSize(400, 300) : screen->size();
        QImage image(canvas * scale, QImage::Format_RGB32);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::black);
        // Encode native coordinates independently of the production crop helper.
        const int right = qMin(image.width(), qCeil((area.right() + 1) * scale));
        const int bottom = qMin(image.height(), qCeil((area.bottom() + 1) * scale));
        for (int y = 0; y < bottom; ++y) {
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < right; ++x) row[x] = pixelAt(x, y).rgb();
        }
        if (testDpr > 0) {
            selector.resize(canvas);
            selector.applyCaptureContext({QPixmap::fromImage(image), scale, screen});
        } else {
            selector.initializeForScreen(screen, QPixmap::fromImage(image));
            selector.show();
        }
        selector.m_selectionManager->setFromDetectedWindow(area);
    }

    static SnapTray::ForegroundCutout::MaskResult leftHalf(const QImage& source)
    {
        QImage mask(source.size(), QImage::Format_Grayscale8);
        mask.fill(0);
        for (int y = 0; y < mask.height(); ++y)
            std::fill_n(mask.scanLine(y), mask.width() / 2, 255);
        return {mask, SnapTray::ForegroundCutout::Status::Success};
    }

    void cutoutBlocksEditsAndRejectsLateResults()
    {
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        const QRect area(100, 100, 240, 160);
        prepareLiveTextSelector(selector, area);
        auto* vm = selector.m_toolbarViewModel;
        auto gate = std::make_shared<QSemaphore>();
        auto calls = std::make_shared<std::atomic_int>(0);
        auto release = qScopeGuard([&] { gate->release(3); });
        selector.m_cutoutProvider = [gate, calls](const QImage& source) {
            const auto index = ++*calls;
            gate->acquire();
            auto result = leftHalf(source);
            if (index == 1) result.mask.invertPixels();
            return result;
        };
        QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
        QSignalSpy copied(&selector, &RegionSelector::copyRequested);
        auto* layer = selector.m_annotationLayer;
        addFilledRect(*layer, QRect(140, 140, 20, 20), Qt::red, 1);
        const auto click = [vm](ToolId id) { vm->handleButtonClicked(int(id)); };
        click(ToolId::RemoveBackground);
        QTRY_COMPARE(calls->load(), 1);
        for (auto id : {ToolId::Undo, ToolId::Redo, ToolId::Pin, ToolId::Save, ToolId::Copy, ToolId::Pencil})
            click(id);
        QTest::keyClick(&selector, Qt::Key_Return);
        QVERIFY(!selector.m_exportInProgress && !selector.m_isClosing);
        QVERIFY(pinned.isEmpty() && copied.isEmpty());
        QCOMPARE(layer->itemCount(), 1u);
        QVERIFY(selector.cutoutBusy());
        QTest::keyClick(&selector, Qt::Key_Escape);
        QVERIFY(!selector.cutoutFrozen() && selector.isVisible());
        click(ToolId::RemoveBackground);
        click(ToolId::RemoveBackground);
        QVERIFY(!selector.cutoutFrozen());
        click(ToolId::RemoveBackground);
        QVERIFY(selector.cutoutBusy());
        for (bool ready : {false, true}) {
            if (ready) {
                gate->release(3);
                QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
            }
            auto* selection = selector.m_selectionManager;
            selection->setSelectionRect(area.translated(20, 0));
            selection->startMove(area.center());
            selection->updateMove(area.center() + QPoint(4, 8));
            selection->startResize(area.topLeft(), SelectionStateManager::ResizeHandle::TopLeft);
            selection->updateResize(area.topLeft() - QPoint(4, 4));
            selection->resizeToPosition({10, 10}, SelectionStateManager::ResizeHandle::TopLeft);
            QTest::keyClick(&selector, Qt::Key_Right);
            QTest::keyClick(&selector, Qt::Key_Left, Qt::ShiftModifier);
            QVERIFY(selection->isComplete());
            QCOMPARE(selection->selectionRect(), area);
            QVERIFY(!selector.canNavigateHistoryReplay());
            QCOMPARE(layer->itemCount(), 1u);
        }
        const auto image = selector.prepareSelectionExport().image;
        QVERIFY(!image.isNull());
        QCOMPARE(image.pixelColor(1, 1).alpha(), 255);
        QCOMPARE(image.pixelColor(image.width()-2, 1).alpha(), 0);
        QTest::mouseClick(&selector, Qt::RightButton, {}, area.center());
        QVERIFY(!selector.cutoutFrozen());
        QVERIFY(!selector.m_selectionManager->hasSelection());
    }

    void failedScreenGrabPreservesEditingState()
    {
        RegionSelector selector;
        const QRect area(100, 100, 240, 160);
        prepareLiveTextSelector(selector, area);
        addFilledRect(*selector.m_annotationLayer, QRect(110, 110, 40, 40), Qt::red, 3);
        const auto key = selector.m_backgroundPixmap.cacheKey();
        const auto token = selector.m_initialRevealToken;
        const auto revision = selector.m_annotationLayer->revision();
        selector.applyScreenSwitch(QGuiApplication::primaryScreen(), QPixmap(), true);
        QCOMPARE(selector.m_initialRevealToken, token);
        QCOMPARE(selector.m_backgroundPixmap.cacheKey(), key);
        QVERIFY(!selector.m_hasPreservedSelection);
        QCOMPARE(selector.m_selectionManager->selectionRect(), area);
        QCOMPARE(selector.m_annotationLayer->revision(), revision);
        QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));
    }

    void frozenCutoutAcrossScreens()
    {
        const auto screens = QGuiApplication::screens();
        if (QGuiApplication::platformName() != "offscreen" || screens.size() < 2)
            QSKIP("Requires two virtual screens");
        auto* first = screens.first();
        auto* other = screens.at(1);
        QCursor::setPos(first->geometry().center());
        RegionSelectorTestAccess::TraceProbe trace;
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setUpdatesEnabled(false);
        const QRect area(100, 100, 240, 160);
        prepareLiveTextSelector(selector, area);
        selector.m_screenSwitchTimer->stop();
        selector.m_selectionToast = nullptr; // Only count requests on the virtual desktop.
        RegionSelectorTestAccess::attachTraceProbe(selector, &trace);
        auto gate = std::make_shared<QSemaphore>();
        auto release = qScopeGuard([&] { gate->release(); });
        selector.m_cutoutProvider = [gate](const QImage& source) {
            gate->acquire();
            return leftHalf(source);
        };
        const auto sourceKey = selector.m_backgroundPixmap.cacheKey();
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QCursor::setPos(other->geometry().center());
        QCOMPARE(QGuiApplication::screenAt(QCursor::pos()), other);
        for (bool ready : {false, true}) {
            if (ready) {
                gate->release();
                QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
            }
            trace.selectionErrors.clear();
            selector.handleCursorScreenSwitch();
            selector.handleCursorScreenSwitch();
            QVERIFY(trace.selectionErrors.isEmpty());
            selector.switchToScreen(other, true);
            QCOMPARE(trace.selectionErrors.size(), 1);
            QCOMPARE(selector.m_backgroundPixmap.cacheKey(), sourceKey);
            QCOMPARE(selector.m_currentScreen.data(), first);
            QCOMPARE(selector.m_selectionManager->selectionRect(), area);
            QVERIFY(!selector.m_hasPreservedSelection);
            QCOMPARE(selector.cutoutBusy(), !ready);
            QCOMPARE(RegionSelectorTestAccess::cutoutReady(selector), ready);
        }
    }

    void cutoutRefusalFeedback_data()
    {
        QTest::addColumn<QString>("activity");
        for (auto activity : {"text", "drawing", "ocr", "qr"})
            QTest::newRow(activity) << QString::fromLatin1(activity);
    }

    void cutoutRefusalFeedback()
    {
        QFETCH(QString, activity);
        RegionSelectorTestAccess::TraceProbe trace;
        RegionSelector selector;
        prepareLiveTextSelector(selector, kSelectionRect);
        RegionSelectorTestAccess::attachTraceProbe(selector, &trace);
        if (activity == "text") {
            selector.m_textAnnotationEditor->startEditing({70, 70}, kSelectionRect, Qt::black);
            QVERIFY(selector.m_textEditor->isEditing());
        } else if (activity == "drawing") {
            selector.m_inputState.isDrawing = true;
        } else if (activity == "ocr") {
            selector.m_ocrInProgress = true;
        } else {
            selector.m_qrCodeInProgress = true;
        }
        selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::RemoveBackground));
        QVERIFY(!selector.cutoutFrozen());
        QCOMPARE(trace.selectionErrors.size(), 1);
        const bool recognizing = activity == "ocr" || activity == "qr";
        QCOMPARE(trace.selectionErrors.first(), recognizing
            ? RegionSelector::tr("Wait for recognition to finish before removing the background.")
            : RegionSelector::tr("Finish editing before removing the background."));
        if (activity == "text") QVERIFY(selector.m_textEditor->isEditing());
    }

    void staleCutout_data()
    {
        QTest::addColumn<bool>("changeSource");
        QTest::newRow("source") << true;
        QTest::newRow("crop") << false;
    }

    void staleCutout()
    {
        QFETCH(bool, changeSource);
        RegionSelectorTestAccess::TraceProbe trace;
        RegionSelector selector;
        const QRect area(100, 100, 240, 160);
        prepareLiveTextSelector(selector, area);
        auto gate = std::make_shared<QSemaphore>();
        auto release = qScopeGuard([&] { gate->release(); });
        selector.m_cutoutProvider = [gate](const QImage& source) {
            gate->acquire();
            return leftHalf(source);
        };
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        // Bypass the normal replacement/geometry guards to exercise delivery.
        RegionSelectorTestAccess::attachTraceProbe(selector, &trace);
        if (changeSource) {
            selector.m_backgroundPixmap = selector.m_backgroundPixmap.copy();
        } else {
            selector.m_selectionManager->setGeometryLocked(false);
            selector.m_selectionManager->setSelectionRect(area.translated(1, 0));
        }
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(changeSource
            ? "^RegionSelector: cutout source changed" : "^RegionSelector: cutout crop changed"));
        gate->release();
        QTRY_VERIFY(!selector.cutoutFrozen());
        QVERIFY(selector.m_cutout.foreground.isNull());
        QCOMPARE(trace.selectionErrors.size(), 1);
        QCOMPARE(trace.selectionErrors.first(), QCoreApplication::translate(
            "PinWindow", "The image changed, so its background was not removed"));
        QVERIFY(!selector.m_selectionManager->geometryLocked());
    }

    void closeWhileCutoutRuns()
    {
        auto gate = std::make_shared<QSemaphore>();
        auto started = std::make_shared<std::atomic_bool>(false);
        auto release = qScopeGuard([&] { gate->release(); });
        {
            RegionSelector selector;
            selector.setAttribute(Qt::WA_DeleteOnClose, false);
            prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
            selector.m_cutoutProvider = [gate, started](const QImage& source) {
                *started = true;
                gate->acquire();
                return leftHalf(source);
            };
            selector.toggleCutout();
            QVERIFY(selector.cutoutBusy());
            QTRY_VERIFY(started->load());
            QVERIFY(selector.close());
            QVERIFY(!selector.cutoutFrozen());
            QVERIFY(!selector.m_cutoutRunner->isBusy());
        }
        gate->release();
        // The shared worker is serial. A second completion replaces a timing guess.
        bool delivered = false;
        SnapTray::ForegroundCutoutRunner barrier(leftHalf);
        QImage source(8, 8, QImage::Format_RGB32);
        source.fill(Qt::blue);
        QVERIFY(barrier.start(source, [&](const auto&) { delivered = true; }));
        QTRY_VERIFY(delivered);
    }

    void invalidCutoutSaveFailsBeforeDialog()
    {
        const ScopedAutoSaveOff autoSaveOff;
        RegionSelectorTestAccess::TraceProbe trace;
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setPostCaptureActionsEnabled(false);
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        RegionSelectorTestAccess::attachTraceProbe(selector, &trace);
        selector.m_cutoutProvider = leftHalf;
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
        selector.m_cutout.sourceKey++;
        int dialogs = 0;
        selector.m_exportManager->m_saveFileDialog = [&](auto...) {
            ++dialogs;
            return QStringLiteral("unused.png");
        };
        QSignalSpy failed(&selector, &RegionSelector::saveFailed);
        selector.saveToFile();
        QCOMPARE(dialogs, 0);
        QVERIFY(failed.isEmpty());
        QCOMPARE(trace.selectionErrors.size(), 1);
        QVERIFY(selector.isVisible() && !selector.m_exportInProgress && !selector.m_saveDialogOpen);
        QVERIFY(RegionSelectorTestAccess::cutoutReady(selector));
    }

    void cutoutMosaicAndMaskGuards()
    {
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        selector.m_cutoutProvider = leftHalf;
        auto* layer = selector.m_annotationLayer;
        const auto mosaic = [&] {
            layer->addItem(std::make_unique<MosaicRectAnnotation>(QRect(120, 120, 30, 30),
                                                                  selector.m_sharedSourcePixmap));
        };
        mosaic();
        selector.toggleCutout();
        QVERIFY(!selector.cutoutFrozen());
        layer->undo();
        selector.handleToolbarClick(ToolId::Mosaic);
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
        QCOMPARE(selector.m_inputState.currentTool, ToolId::Selection);
        QVERIFY(!layer->canRedo());
        layer->redo();
        QVERIFY(layer->isEmpty());
        selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Mosaic));
        QCOMPARE(selector.m_inputState.currentTool, ToolId::Selection);
        mosaic();
        QVERIFY(!selector.prepareSelectionExport().isValid());
        layer->undo();
        QVERIFY(selector.prepareSelectionExport().isValid());
        selector.m_cutout.pixels.translate(1, 0);
        QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
        selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Pin));
        QTest::keyClick(&selector, Qt::Key_Return);
        QVERIFY(pinned.isEmpty());
        QVERIFY(!selector.m_isClosing && selector.isVisible());
        selector.toggleCutout();
        QVERIFY(layer->canRedo());
        layer->redo();
        QVERIFY(layer->hasMosaic());
        layer->setSelectedIndex(0);
        QVERIFY(layer->removeSelectedItem());
        QVERIFY(layer->canUndo());
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
        QVERIFY(!layer->canUndo());
        layer->undo();
        QVERIFY(!layer->hasMosaic());
        QVERIFY(selector.prepareSelectionExport().isValid());
    }

    void cutoutFailure_data()
    {
        QTest::addColumn<int>("value");
        QTest::newRow("no-subject") << 0;
        QTest::newRow("all-subject") << 255;
        QTest::newRow("missing") << -1;
        QTest::newRow("bad-size") << -2;
    }
    void cutoutFailure()
    {
        QFETCH(int, value);
        RegionSelector selector;
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        const auto original = selector.prepareSelectionExport().image;
        selector.m_cutoutProvider = [value](const QImage& source) {
            using namespace SnapTray::ForegroundCutout;
            if (value == -1) return MaskResult{{}, Status::Failed};
            QImage mask(value < 0 ? QSize(1, 1) : source.size(), QImage::Format_Grayscale8);
            mask.fill(qMax(value, 0));
            return MaskResult{mask, Status::Success};
        };
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(!selector.cutoutFrozen());
        QVERIFY(!selector.m_selectionManager->geometryLocked());
        QVERIFY(selector.m_cutout.mask.isNull());
        QCOMPARE(selector.prepareSelectionExport().image, original);
    }

    void cutoutKeyboard_data()
    {
        QTest::addColumn<int>("key");
        QTest::newRow("enter") << int(Qt::Key_Return);
        QTest::newRow("space") << int(Qt::Key_Space);
    }
    void cutoutKeyboard()
    {
        if (!PlatformFeatures::instance().capabilities().supportsForegroundCutout) QSKIP("No cutout button");
        QFETCH(int, key);
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        auto gate = std::make_shared<QSemaphore>();
        auto release = qScopeGuard([&] { gate->release(); });
        selector.m_cutoutProvider = [gate](const QImage& source) {
            gate->acquire();
            return leftHalf(source);
        };
        selector.m_qmlToolbar->show();
        auto* root = qobject_cast<QQuickView*>(selector.m_qmlToolbar->window())->rootObject();
        for (int i = 0; i < 3 && !selector.m_qmlToolbar->hasKeyboardFocus(); ++i)
            QTest::keyClick(&selector, Qt::Key_Tab);
        for (int i = 0; i < int(ToolId::Count) && root->property("keyboardButton").toInt() != int(ToolId::RemoveBackground); ++i)
            QTest::keyClick(&selector, Qt::Key_Right);
        QCOMPARE(root->property("keyboardButton").toInt(), int(ToolId::RemoveBackground));
        QTest::keyClick(&selector, Qt::Key(key));
        QVERIFY(selector.cutoutBusy());
        auto& settings = RegionCaptureSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        const auto hasButton = [&] {
            for (const auto& button : selector.m_toolbarViewModel->buttons())
                if (button.toMap().value("id").toInt() == int(ToolId::RemoveBackground)) return true;
            return false;
        };
        settings.setHiddenToolbarTools({"RemoveBackground"});
        QVERIFY(hasButton());
        QTest::keyClick(&selector, Qt::Key_Escape);
        QVERIFY(selector.isVisible() && !selector.cutoutFrozen());
        QVERIFY(!hasButton());
    }

    void repeatedCaptureActionsAreIgnored()
    {
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setPostCaptureActionsEnabled(false);
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
        QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
        bool copied = false;
        selector.m_guiClipboardWriter = [&](const QImage&, auto) { copied = true; };
        bool prompted = false;
        selector.m_exportManager->m_saveFileDialog = [&](auto...) { prompted = true; return QString(); };
        const ScopedAutoSaveOff autoSaveOff;
        for (const auto& sequence : {QKeySequence(QKeySequence::Save), QKeySequence(QKeySequence::Copy),
                                     QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter),
                                     QKeySequence(Qt::Key_Escape)}) {
            const auto key = sequence[0];
            QKeyEvent repeat(QEvent::KeyPress, key.key(), key.keyboardModifiers(), {}, true);
            QApplication::sendEvent(&selector, &repeat);
            QVERIFY(!prompted && !copied && pinned.isEmpty() && cancelled.isEmpty());
            QVERIFY(selector.isVisible() && !selector.m_exportInProgress);
        }
        QTest::keyClick(&selector, Qt::Key_Escape);
        QCOMPARE(cancelled.size(), 1);
    }

    void outputWaitsForStrokeRelease()
    {
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setPostCaptureActionsEnabled(false);
        prepareLiveTextSelector(selector, QRect(100, 100, 240, 160));
        const auto before = selector.prepareSelectionExport().image;
        QVERIFY(!before.isNull());
        auto* tools = selector.m_toolManager;
        RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Pencil);
        tools->setColor(Qt::red);
        tools->handleMousePress(QPoint(120, 120));
        tools->handleMouseMove(QPoint(200, 200));
        QVERIFY(tools->isDrawing());

        QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
        bool copied = false;
        selector.m_guiClipboardWriter = [&](const QImage&, auto) { copied = true; };
        bool prompted = false;
        selector.m_exportManager->m_saveFileDialog = [&](auto...) { prompted = true; return QString(); };
        const ScopedAutoSaveOff autoSaveOff;
        QTest::keySequence(&selector, QKeySequence::Save);
        QTest::keySequence(&selector, QKeySequence::Copy);
        QTest::keyClick(&selector, Qt::Key_Return);
        QVERIFY(!prompted && !copied && pinned.isEmpty());
        QVERIFY(!selector.m_exportInProgress && !selector.m_isClosing);
        QVERIFY(tools->isDrawing());
        tools->handleMouseRelease(QPoint(200, 200));
        const auto after = selector.prepareSelectionExport().image;
        QVERIFY(!after.isNull() && after != before);
    }

    void cutoutOutput_data()
    {
        QTest::addColumn<QString>("route");
        for (auto name : {"pin", "enter", "copy", "send", "png", "jpg"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }
    void cutoutOutput()
    {
        QFETCH(QString, route);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto previous = qgetenv("SNAPTRAY_HISTORY_DIR");
        qputenv("SNAPTRAY_HISTORY_DIR", dir.filePath("history").toUtf8());
        const ScopedAutoSaveOff autoSaveOff;
        auto restore = qScopeGuard([&] {
            if (previous.isNull()) qunsetenv("SNAPTRAY_HISTORY_DIR");
            else qputenv("SNAPTRAY_HISTORY_DIR", previous);
        });
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setPostCaptureActionsEnabled(false);
        const QRect area(100, 100, 240, 160);
        preparePatternSelector(selector, area);
        selector.m_cutoutProvider = leftHalf;
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
        addFilledRect(*selector.m_annotationLayer, QRect(250, 140, 40, 40), Qt::red, 1);
        QImage output;
        QSignalSpy written(&SnapTray::HistoryRecorder::instance(), &SnapTray::HistoryRecorder::captureSessionWritten);
        if (route == "pin" || route == "enter") {
            QSignalSpy pinned(&selector, &RegionSelector::regionSelected);
            if (route == "pin") selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Pin));
            else QTest::keyClick(&selector, Qt::Key_Return);
            QCOMPARE(pinned.size(), 1);
            output = qvariant_cast<QPixmap>(pinned.first().first()).toImage();
        } else if (route == "copy") {
            selector.m_guiClipboardWriter = [&](const QImage& image, auto done) { output = image; done(true); };
            selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Copy));
        } else if (route == "send") {
            QImage rejected;
            selector.m_sendImage = [&](const auto&, const QImage& image) { rejected = image; return false; };
            selector.sendSelectionToDevice({});
            QVERIFY(!rejected.isNull());
            QVERIFY(selector.isVisible() && !selector.m_isClosing);
            QVERIFY(selector.lastRecordedHistoryEntryId().isEmpty());
            QCOMPARE(selector.m_selectionManager->selectionRect(), area);
            selector.m_sendImage = [&](const auto&, const QImage& image) { output = image; return true; };
            selector.sendSelectionToDevice({});
            QCOMPARE(output, rejected);
            QVERIFY(!selector.isVisible());
        } else {
            const QString path = dir.filePath("shot." + route);
            selector.m_exportManager->m_saveFileDialog = [path](auto...) { return path; };
            QSignalSpy saved(&selector, &RegionSelector::saveCompleted);
            selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Save));
            QTRY_COMPARE(saved.size(), 1);
            output = QImage(path);
        }
        QVERIFY(!output.isNull());
        const auto scale = selector.m_devicePixelRatio;
        const QPoint sample = QPoint(40, 60) * scale;
        const auto expected = pixelAt(qFloor(area.x() * scale) + sample.x(),
                                      qFloor(area.y() * scale) + sample.y());
        const auto actual = output.pixelColor(sample);
        if (route == "jpg") {
            // JPEG is lossy, including at fully opaque pixels.
            constexpr int tolerance = 10;
            QVERIFY(qAbs(expected.red() - actual.red()) <= tolerance);
            QVERIFY(qAbs(expected.green() - actual.green()) <= tolerance);
            QVERIFY(qAbs(expected.blue() - actual.blue()) <= tolerance);
        } else {
            QCOMPARE(actual, expected);
        }
        const auto red = output.pixelColor(QPoint(170, 60) * scale);
        QVERIFY(red.red() > 220 && red.green() < 40);
        QCOMPARE(output.pixelColor(QPoint(210, 80) * scale).alpha(), route == "jpg" ? 255 : 0);
        QTRY_VERIFY(!written.isEmpty());
        const auto entries = SnapTray::HistoryStore::loadEntries();
        QCOMPARE(entries.size(), 1);
        QVERIFY(entries.first().resultOnly && !entries.first().replayAvailable);
        QCOMPARE(QImage(entries.first().resultPath).pixelColor(QPoint(210, 80) * scale).alpha(), 0);
    }

    void cutoutPixels_data()
    {
        QTest::addColumn<bool>("annotated");
        QTest::addColumn<int>("radius");
        QTest::addColumn<qreal>("dpr");
        QTest::newRow("plain") << false << 0 << 1.0;
        QTest::newRow("annotated") << true << 0 << 2.0;
        QTest::newRow("rounded") << false << 12 << 1.5;
    }

    void cutoutPixels()
    {
        QFETCH(bool, annotated);
        QFETCH(int, radius);
        QFETCH(qreal, dpr);
        RegionSelector selector;
        const QRect area(100, 100, 240, 160);
        preparePatternSelector(selector, area, dpr);
        QCOMPARE(selector.m_devicePixelRatio, dpr);
        selector.m_cornerRadius = radius;
        if (annotated) addFilledRect(*selector.m_annotationLayer, QRect(250, 140, 40, 40), Qt::red, 1);
        QList<QImage> samples;
        selector.m_ocrRunnerOverride = [&](const QPixmap& pixels, const auto& done) {
            samples.append(pixels.toImage());
            done({true, "word"});
        };
        selector.m_recognition->requestText({});
        selector.m_cutoutProvider = leftHalf;
        selector.toggleCutout();
        QVERIFY(selector.cutoutBusy());
        QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(selector));
        selector.m_recognition->invalidate();
        selector.m_recognition->requestText({});
        QCOMPARE(samples.size(), 2);
        QCOMPARE(samples.first(), samples.last());
        const auto prepared = selector.prepareSelectionExport();
        QVERIFY(prepared.isValid());
        const auto image = prepared.pixmap.toImage();
        QCOMPARE(image.size(), area.size() * dpr);
        QImage preview(selector.m_backgroundPixmap.size(), QImage::Format_ARGB32_Premultiplied);
        preview.setDevicePixelRatio(selector.m_devicePixelRatio);
        QPainter painter(&preview);
        selector.paintSelectorScene(painter, QRegion(area));
        painter.end();
        const auto previewAt = [&](QPoint pos) {
            return preview.pixelColor((area.topLeft() + pos) * selector.m_devicePixelRatio);
        };
        const auto scale = selector.m_devicePixelRatio;
        for (const QPoint pos : {QPoint(40, 60), QPoint(72, 36)}) {
            const auto sample = pos * scale;
            const auto expected = pixelAt(qFloor(area.x() * scale) + sample.x(),
                                          qFloor(area.y() * scale) + sample.y());
            QCOMPARE(image.pixelColor(sample), expected);
            QCOMPARE(previewAt(pos), expected);
        }
        QVERIFY(previewAt({210, 80}) != previewAt({218, 80}));
        if (annotated) QCOMPARE(previewAt({170, 60}), QColor(Qt::red));
        if (qEnvironmentVariableIsSet("SNAPTRAY_CUTOUT_EVIDENCE") && annotated) {
            const auto dir = QDir(qEnvironmentVariable("SNAPTRAY_CUTOUT_EVIDENCE"));
            QVERIFY(preview.copy(selector.m_cutout.pixels).save(dir.filePath("preview.png")));
            QVERIFY(image.save(dir.filePath("output.png")));
        }
        QCOMPARE(image.pixelColor(0, 0).alpha(), radius ? 0 : 255);
        QCOMPARE(image.pixelColor(image.width()-20, 20).alpha(), 0);
        if (annotated) {
            const auto point = QPoint(170, 60) * prepared.pixmap.devicePixelRatio();
            QCOMPARE(image.pixelColor(point), QColor(Qt::red));
            selector.m_annotationLayer->undo();
            QCOMPARE(selector.prepareSelectionExport().image.pixelColor(point).alpha(), 0);
            selector.m_annotationLayer->redo();
            QCOMPARE(selector.prepareSelectionExport().image.pixelColor(point), QColor(Qt::red));
        }
        auto request = RegionSelectorTestAccess::currentHistoryRequest(selector);
        QVERIFY(request && request->resultOnly && request->canvasImage.isNull() && request->annotationsJson.isEmpty());
        selector.toggleCutout();
        request = RegionSelectorTestAccess::currentHistoryRequest(selector);
        QVERIFY(request && !request->resultOnly && !request->canvasImage.isNull());
    }

    void testHiddenRecognitionShortcut()
    {
        auto& settings = RegionCaptureSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        RegionSelector selector;
        prepareLiveTextSelector(selector, QRect(20, 30, 200, 100));
        selector.m_qmlToolbar->show();
        selector.m_recognition->requestText({});
        auto* vm = selector.m_toolbarViewModel;
        QSignalSpy menus(vm, &ToolbarViewModelBase::suggestionsRequested);
        const auto request = [&] {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_F10, Qt::ShiftModifier);
            selector.keyPressEvent(&key);
        };
        settings.setHiddenToolbarTools({"OCR"});
        request();
        QCOMPARE(menus.count(), 0);
        settings.setHiddenToolbarTools({"QRCode"});
        request();
        QCOMPARE(menus.count(), 1);
        settings.setHiddenToolbarTools({"OCR", "QRCode"});
        request();
        QCOMPARE(menus.count(), 1);
    }
    void testHideActiveTool_data()
    {
        QTest::addColumn<bool>("paused");
        QTest::addColumn<bool>("live");
        QTest::newRow("active") << false << false;
        QTest::newRow("paused") << true << false;
        QTest::newRow("live-text") << false << true;
    }
    void testHideActiveTool()
    {
        QFETCH(bool, paused);
        QFETCH(bool, live);
        auto& settings = RegionCaptureSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        RegionSelector selector;
        prepareLiveTextSelector(selector, QRect(20, 30, 200, 100));
        auto* vm = selector.m_toolbarViewModel;
        addFilledRect(*selector.m_annotationLayer, QRect(40, 40, 60, 60), Qt::black, 1);
        vm->handleButtonClicked(int(ToolId::Eraser));
        QCOMPARE(selector.m_inputState.currentTool, ToolId::Eraser);
        QPointer<LiveTextOverlay> overlay;
        if (live) {
            overlay = startLiveText(selector);
            QVERIFY(overlay);
        }
        if (paused) selector.setPausedForSettings(true);
        settings.setHiddenToolbarTools({"Eraser"});
        if (paused) {
            QVERIFY(vm->isToolVisible(ToolId::Eraser));
            selector.setPausedForSettings(false);
        }
        QVERIFY(!vm->isToolVisible(ToolId::Eraser));
        if (live) {
            QVERIFY(overlay && overlay->isVisible());
            QTest::keyClick(overlay, Qt::Key_Escape);
        }
        QCOMPARE(selector.m_inputState.currentTool, ToolId::Selection);
        QCOMPARE(selector.m_toolManager->currentTool(), ToolId::Selection);
        QVERIFY(!selector.m_inputState.showSubToolbar);
        QVERIFY(vm->activeTool() != int(ToolId::Eraser));
        QTest::mouseClick(&selector, Qt::LeftButton, {}, {60, 60});
        QCOMPARE(selector.m_annotationLayer->itemCount(), 1u);
    }
    void testLiveTextOutsideClickKeepsSelection();
    void testLiveTextHostKeysCopyAndExit();
    void testLiveTextProtectsAnnotations();
    void testDisabledMagnifierIgnoresShiftAndCopyShortcuts();
    void testBeaverStyleIgnoresShiftAndCopyShortcuts();
    void testHostFallbackPaintsAboveShortcutHints();
    void testHostFallbackUsesOverlayRenderHints();
    void testMagnifierTracksFirstPaintAfterScreenChange();
#ifdef Q_OS_WIN
    void testDetachedChromeClearsMagnifierOnHost();
#endif
    void testInitialRevealTimeoutRevealsReadySelector();
#ifdef Q_OS_MACOS
    void testMacToolbarClickDeliveredToSelector();
    void testMacInitialCursorCompanionUsesHostUntilDetachedUiAppears();
#endif
#ifdef Q_OS_LINUX
    void testLinuxCursorCompanionStaysInHost_data();
    void testLinuxCursorCompanionStaysInHost();
    void testLinuxCursorCompanionDragUsesOneCursorPosition_data();
    void testLinuxCursorCompanionDragUsesOneCursorPosition();
    void testLinuxCaptureSurfaceRemainsManaged();
    void testLinuxTransparentCaptureHelpersDoNotBypassWindowManager();
#endif
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    void testSelectionToolbarPrewarm_data();
    void testSelectionToolbarPrewarm();
    void testSelectionToolbarPositionedBeforeShow();
#endif
#ifdef Q_OS_LINUX
    void testLinuxSelectionManipulationRestoresToolbarWithoutRepaint_data();
    void testLinuxSelectionManipulationRestoresToolbarWithoutRepaint();
#endif
};

void TestRegionSelectorStyleSync::initTestCase()
{
    // Test-only override for comparing identical capture paths in fresh
    // processes. Production platform policy remains unchanged.
    const QByteArray backend = qgetenv("SNAPTRAY_TEST_TOOLBAR_BACKEND");
    QVERIFY2(backend.isEmpty() || backend == "software" || backend == "default",
             "SNAPTRAY_TEST_TOOLBAR_BACKEND must be software or default");
    auto policy = SnapTray::currentQtQuickGraphicsBackendPolicy();
    if (backend == "software") {
        policy = SnapTray::QtQuickGraphicsBackendPolicy::Software;
    } else if (backend == "default") {
        policy = SnapTray::QtQuickGraphicsBackendPolicy::PlatformDefault;
    }
    SnapTray::applyQtQuickGraphicsBackendPolicy(policy);
}

void TestRegionSelectorStyleSync::testMagnifierTracksFirstPaintAfterScreenChange()
{
    QWidget host;
    host.setAttribute(Qt::WA_ShowWithoutActivating);
    host.resize(900, 600);
    host.move(QCursor::pos() - host.rect().center());
    host.show();
    MagnifierPanel panel;
    QPixmap background(host.size());
    background.fill(Qt::white);
    MagnifierOverlay overlay(&panel);
    overlay.resize(host.size());
    overlay.syncToHost(&host, {}, &background,
                       RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier, false);

    // Simulate movement between scheduling the first frame and its exposure
    // without moving the system cursor.
    const QPoint live = overlay.currentHostCursorPos();
    QVERIFY(!live.isNull());
    overlay.m_cursorPos = QPoint(live.x() < host.width() / 2 ? 850 : 50, 50);
    overlay.m_lastCompanionRegion = overlay.companionRegion();
    const QRegion scheduled = overlay.m_lastCompanionRegion;
    QSignalSpy firstFrame(&overlay, &MagnifierOverlay::firstFramePainted);
    QImage frame(host.size(), QImage::Format_ARGB32_Premultiplied);
    overlay.render(&frame);
    QVERIFY(overlay.companionRegion() != scheduled);
    QCOMPARE(overlay.m_lastCompanionRegion, overlay.companionRegion());
    overlay.render(&frame);
    QCOMPARE(firstFrame.count(), 1);
}

#ifdef Q_OS_WIN
void TestRegionSelectorStyleSync::testDetachedChromeClearsMagnifierOnHost()
{
    RegionSelectorTestAccess::TraceProbe probe;
    RegionSelector selector;
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QPixmap background(screen->size());
    background.fill(Qt::darkBlue);
    selector.initializeForScreen(screen, background);
    selector.m_cursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle::None;
    selector.show();
    QTRY_VERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));
    QVERIFY(selector.usesDetachedCaptureWindows());
    QCoreApplication::processEvents();

    // Simulate the host copy left behind when the overlay takes over.
    const QRect oldPanel(30, 40, 200, 240);
    selector.m_hostFallbackCursorCompanionRect = oldPanel;
    selector.m_hostFallbackCursorCompanionRegion = oldPanel;
    RegionSelectorTestAccess::attachTraceProbe(selector, &probe);
    selector.syncMagnifierOverlay();
    QVERIFY(selector.hostFallbackCursorCompanionRegion().isEmpty());
    QTRY_VERIFY(std::any_of(probe.paintEvents.cbegin(), probe.paintEvents.cend(),
                            [oldPanel](const auto& event) {
                                return QRegion(oldPanel).subtracted(event.dirtyRegion).isEmpty();
                            }));
    selector.close();
}
#endif

void TestRegionSelectorStyleSync::testHostFallbackPaintsAboveShortcutHints()
{
    RegionSelector selector;
    selector.resize(QSize(640, 480));
    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.m_cursorCompanionStyle =
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier;
    selector.m_shortcutHintsVisible = true;

    const QRect hintsRect =
        selector.m_shortcutHintsOverlay->panelRectForViewport(selector.size());
    QVERIFY(hintsRect.isValid());

    // Anchor near the bottom so the magnifier opens upward over the hints
    // regardless of the number of rows in the current shortcut preset.
    const QPoint cursorPos = hintsRect.bottomLeft();
    const SelectionDirtyRegionPlanner dirtyRegionPlanner;
    const QRect fallbackRect = dirtyRegionPlanner.cursorCompanionRectForCursor(
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier,
        cursorPos,
        selector.size());
    QVERIFY(fallbackRect.intersects(hintsRect));

    QPixmap background(selector.size());
    background.fill(QColor(72, 118, 164));

    selector.m_inputState.currentPoint = cursorPos;
    selector.m_hostFallbackCursorCompanionRect = fallbackRect;
    selector.m_magnifierOverlay->syncToHost(
        &selector,
        cursorPos,
        &background,
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier,
        false);

    auto drawFallback = [&selector, &fallbackRect](QImage& image) {
        QPainter painter(&image);
        painter.setClipRect(fallbackRect, Qt::IntersectClip);
        selector.m_magnifierOverlay->paintFallback(painter, selector.size());
    };
    auto drawHints = [&selector](QImage& image) {
        QPainter painter(&image);
        selector.m_shortcutHintsOverlay->draw(painter, selector.size());
    };

    QImage expected = transparentCanvas(selector.size());
    drawHints(expected);
    drawFallback(expected);

    QImage reversed = transparentCanvas(selector.size());
    drawFallback(reversed);
    drawHints(reversed);
    QVERIFY2(expected != reversed,
             "The probe must exercise pixels shared by the hints and companion.");

    QImage actual = transparentCanvas(selector.size());
    {
        QPainter painter(&actual);
        selector.paintHostForegroundOverlays(painter, false);
    }
    QCOMPARE(actual, expected);
}

void TestRegionSelectorStyleSync::testHostFallbackUsesOverlayRenderHints()
{
    RegionSelector selector;
    selector.resize(QSize(180, 160));

    QImage sourceImage(QSize(192, 192), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < sourceImage.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(sourceImage.scanLine(y));
        for (int x = 0; x < sourceImage.width(); ++x) {
            const bool light = ((x + y) % 3) == 0;
            row[x] = light ? qRgba(255, 255, 255, 255) : qRgba(0, 0, 0, 255);
        }
    }
    selector.m_magnifierOverlay->m_beaverPixmap = QPixmap::fromImage(sourceImage);

    const QPoint cursorPos(24, 24);
    const SelectionDirtyRegionPlanner dirtyRegionPlanner;
    const QRect targetRect = dirtyRegionPlanner.beaverRectForCursor(
        cursorPos, selector.size());
    selector.m_magnifierOverlay->syncToHost(
        &selector,
        cursorPos,
        nullptr,
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver,
        false);

    auto drawSource = [&](bool smooth) {
        QImage image = transparentCanvas(selector.size());
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, smooth);
        painter.drawPixmap(targetRect, selector.m_magnifierOverlay->m_beaverPixmap);
        return image;
    };

    const QImage fastReference = drawSource(false);
    const QImage smoothReference = drawSource(true);
    QVERIFY2(fastReference != smoothReference,
             "The probe image must distinguish fast and smooth pixmap scaling.");

    QImage fallback = transparentCanvas(selector.size());
    {
        QPainter painter(&fallback);
        QVERIFY(!painter.testRenderHint(QPainter::Antialiasing));
        QVERIFY(!painter.testRenderHint(QPainter::SmoothPixmapTransform));
        selector.m_magnifierOverlay->paintFallback(painter, selector.size());
        QVERIFY(!painter.testRenderHint(QPainter::Antialiasing));
        QVERIFY(!painter.testRenderHint(QPainter::SmoothPixmapTransform));
    }

    QCOMPARE(fallback, smoothReference);
}

#ifdef Q_OS_MACOS
void TestRegionSelectorStyleSync::testMacToolbarClickDeliveredToSelector()
{
    RegionSelector selector;
    QVERIFY(showToolbarForTool(selector, ToolId::Selection).isValid());
    auto* view = qobject_cast<QQuickView*>(selector.m_qmlToolbar->window());
    QVERIFY(view);
    QTRY_VERIFY(view->isExposed());
    auto* arrow = findToolbarButton(view->rootObject(), ToolId::Arrow);
    QVERIFY(arrow && arrow->isVisible() && arrow->isEnabled());
    const QPoint global = arrow->mapToGlobal(arrow->boundingRect().center()).toPoint();
    const QPoint button = selector.mapFromGlobal(global);
    const QRect selection = selector.m_selectionManager->selectionRect();
    QSignalSpy selected(selector.m_toolbarViewModel, &RegionToolbarViewModel::toolSelected);

    mouse(selector, QEvent::MouseButtonPress, button);
    mouse(selector, QEvent::MouseMove, selection.center());
    mouse(selector, QEvent::MouseButtonRelease, selection.center());
    QCOMPARE(selected.size(), 0);
    QCOMPARE(selector.m_selectionManager->selectionRect(), selection);

    mouse(selector, QEvent::MouseButtonPress, button);
    QCOMPARE(selected.size(), 0);
    mouse(selector, QEvent::MouseButtonRelease, button);
    QCOMPARE(selected.size(), 1);
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Arrow);
    QCOMPARE(selector.m_selectionManager->selectionRect(), selection);

    mouse(selector, QEvent::MouseButtonPress, selection.center());
    QVERIFY(selector.m_inputState.isDrawing);
    mouse(selector, QEvent::MouseButtonRelease, selection.center());
    // A single canvas click starts a polyline with the Arrow tool.
    QVERIFY(selector.m_toolManager->isDrawing());
    QCOMPARE(selected.size(), 1);
}

void TestRegionSelectorStyleSync::testMacInitialCursorCompanionUsesHostUntilDetachedUiAppears()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.resize(QSize(640, 480));
    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.m_cursorCompanionStyle =
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver;
    selector.m_inputState.currentPoint = selector.rect().center();

    QPixmap beaverProbe(QSize(192, 192));
    beaverProbe.fill(QColor(78, 142, 206));
    selector.m_magnifierOverlay->m_beaverPixmap = beaverProbe;

    // This assertion is platform-window independent: with no detached QML UI,
    // synchronization selects the host paint path and never shows the overlay.
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.cursorCompanionRequiresOverlay());
    QVERIFY(!selector.m_magnifierOverlay->isVisible());
    QVERIFY(selector.m_hostFallbackCursorCompanionRect.isValid());

    const QPoint cursorGlobal = QCursor::pos();
    QScreen* screen = QGuiApplication::screenAt(cursorGlobal);
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        return;
    }

    const QRect screenGeometry = screen->geometry();
    const QSize hostSize = screenGeometry.size().boundedTo(QSize(640, 480));
    QPoint hostTopLeft = cursorGlobal - QPoint(hostSize.width() / 2, hostSize.height() / 2);
    hostTopLeft.setX(qBound(screenGeometry.left(),
                            hostTopLeft.x(),
                            screenGeometry.right() - hostSize.width() + 1));
    hostTopLeft.setY(qBound(screenGeometry.top(),
                            hostTopLeft.y(),
                            screenGeometry.bottom() - hostSize.height() + 1));

    selector.setGeometry(QRect(hostTopLeft, hostSize));
    selector.m_inputState.currentPoint = cursorGlobal - hostTopLeft;

    selector.show();
    QTRY_VERIFY(selector.isVisible());
    selector.syncMagnifierOverlay();

    QVERIFY(!selector.cursorCompanionRequiresOverlay());
    QVERIFY(!selector.m_magnifierOverlay->isVisible());
    QVERIFY(selector.m_hostFallbackCursorCompanionRect.isValid());

    // Keep the toolbar visible and its explicit position stable during repaint.
    selector.m_selectionManager->setSelectionRect(selector.rect());
    selector.m_toolbarUserDragged = true;
    selector.m_qmlToolbar->setPosition(screenGeometry.topLeft() + QPoint(12, 12));
    selector.m_qmlToolbar->show();
    QTRY_VERIFY(selector.m_qmlToolbar->isVisible());
    if (selector.m_qmlToolbar->geometry().contains(cursorGlobal)) {
        const QSize toolbarSize = selector.m_qmlToolbar->geometry().size();
        selector.m_qmlToolbar->setPosition(
            screenGeometry.bottomRight() -
            QPoint(toolbarSize.width() + 12, toolbarSize.height() + 12));
    }
    QVERIFY(!selector.m_qmlToolbar->geometry().contains(cursorGlobal));

    QVERIFY(selector.cursorCompanionRequiresOverlay());
    selector.syncMagnifierOverlay();
    QVERIFY(selector.m_magnifierOverlay->isVisible());

    // Exercise the real paint event synchronously so native exposure timing and
    // unrelated cursor/focus events cannot interrupt the renderer handoff.
    QImage overlayFrame(selector.m_magnifierOverlay->size(),
                        QImage::Format_ARGB32_Premultiplied);
    overlayFrame.fill(Qt::transparent);
    selector.m_magnifierOverlay->render(&overlayFrame);
    QVERIFY(selector.m_magnifierOverlay->hasPaintedSinceShow());

    // Once the top-level renderer has painted, the next synchronization drops
    // the temporary host copy and leaves a single companion surface.
    selector.syncMagnifierOverlay();
    QVERIFY(selector.m_magnifierOverlay->isVisible());
    QVERIFY(selector.m_magnifierOverlay->hasPaintedSinceShow());
    QVERIFY(!selector.m_hostFallbackCursorCompanionRect.isValid());

    selector.m_qmlToolbar->hide();
    selector.m_magnifierOverlay->hideOverlay();
    selector.hide();
}
#endif

void TestRegionSelectorStyleSync::prepareSelectionTool(RegionSelector& selector)
{
    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Selection);
}

void TestRegionSelectorStyleSync::addSelectedCurvedArrow(RegionSelector& selector)
{
    auto arrow = std::make_unique<ArrowAnnotation>(
        QPoint(60, 100), QPoint(140, 100), Qt::green, 3);
    arrow->setControlPoint(QPoint(100, 60));
    selector.m_annotationLayer->addItem(std::move(arrow));
    selector.m_annotationLayer->setSelectedIndex(0);
}

QRect TestRegionSelectorStyleSync::showToolbarForTool(RegionSelector& selector, ToolId tool)
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        return {};
    }

    selector.setGeometry(screen->geometry());
    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, tool);
    selector.syncDetachedSelectionUiDuringPaint();
    QCoreApplication::processEvents();
    return RegionSelectorTestAccess::toolbarGeometry(selector);
}

void TestRegionSelectorStyleSync::initializeWithSolidCapture(
    RegionSelector& selector, QScreen* screen, const QColor& color)
{
    QPixmap preCapture(screen->geometry().size().boundedTo(QSize(320, 240)));
    preCapture.fill(color);
    selector.initializeForScreen(screen, preCapture);
}

void TestRegionSelectorStyleSync::initializeRevealed(RegionSelector& selector, QScreen* screen)
{
    QPixmap capture(screen->geometry().size());
    capture.fill(Qt::black);
    selector.initializeForScreen(screen, capture);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
#ifdef Q_OS_WIN
    selector.show();
    QCoreApplication::processEvents();
#endif
}

void TestRegionSelectorStyleSync::testUsesAuthorityModeByDefault()
{
    RegionSelector selector;
    QCOMPARE(CursorAuthority::instance().modeForWidget(&selector), CursorSurfaceMode::Authority);
}

// #271: the eyedropper samples the frozen screenshot, not annotations, and
// only once a region is selected.
void TestRegionSelectorStyleSync::colorPickSamplesFrozenScreenshot_data()
{
    QTest::addColumn<int>("dpr");
    QTest::newRow("1x") << 1;
    QTest::newRow("2x") << 2;
}

void TestRegionSelectorStyleSync::colorPickSamplesFrozenScreenshot()
{
    QFETCH(int, dpr);
    RegionSelector selector;
    selector.resize(200, 150);
    QImage screenshot(selector.size() * dpr, QImage::Format_ARGB32_Premultiplied);
    const QPointF underArrow(20.5, 30.5);
    const QPoint expected(qFloor(underArrow.x() * dpr), qFloor(underArrow.y() * dpr));
    screenshot.fill(QColor(10, 20, 30));
    screenshot.setPixelColor(expected, QColor(8, 8, 7));
    screenshot.setDevicePixelRatio(dpr);
    selector.m_backgroundPixmap = QPixmap::fromImage(screenshot);
    const QColor frozen = ColorPick::colorAt(selector.colorPickSource().image, expected);
    QCOMPARE(frozen, QColor(8, 8, 7));
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(0, 30), QPoint(200, 30), Qt::red, 12));

    const ColorPickSource source = selector.colorPickSource();
    QVERIFY(source.isValid());
    QCOMPARE(source.sampleRect.size(), QSize(200, 150));
    QCOMPARE(source.image.devicePixelRatio(), qreal(dpr));
    const QPoint pixel = ColorPick::pixelAt(underArrow, dpr, source.image.size());
    QCOMPARE(pixel, expected);
    QCOMPARE(ColorPick::colorAt(source.image, pixel), frozen);

    // Before a region is selected there is nothing to annotate.
    selector.startColorPick();
    QVERIFY(!selector.m_colorPickOverlay);

    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.show();
    selector.m_selectionManager->setSelectionRect(selector.rect());
    selector.m_annotationLayer->setSelectedIndex(0);
    QTRY_VERIFY(selector.m_qmlToolbar->isVisible());
    selector.m_toolOptionsViewModel->handleColorPickClicked();
    QPointer<ColorPickOverlay> picker = selector.m_colorPickOverlay;
    QVERIFY(picker && picker->isVisible());
    QCOMPARE(picker->window(), &selector);
    QCOMPARE(picker->geometry(), selector.rect());
    // QTest::mouseMove can rely on the system cursor, which may not move on CI.
    QMouseEvent move(QEvent::MouseMove, underArrow, picker->mapToGlobal(underArrow),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(picker, &move);
    QVERIFY(picker->hasSample());
    QCOMPARE(picker->samplePixel(), pixel);
    QCOMPARE(picker->currentColor(), screenshot.pixelColor(pixel));
    QImage frame(screenshot.size(), screenshot.format());
    frame.setDevicePixelRatio(screenshot.devicePixelRatio());
    frame.fill(Qt::white);
    selector.render(&frame);
    QCOMPARE(frame.pixelColor(0, 0), screenshot.pixelColor(0, 0));
    QVERIFY(!selector.m_qmlToolbar->isVisible());
    const auto beforeCancel = selector.m_toolOptionsViewModel->currentColor();
    QTest::keyClick(picker, Qt::Key_Escape);
    QCOMPARE(selector.m_toolOptionsViewModel->currentColor(), beforeCancel);
    QTRY_VERIFY(!picker);
    QVERIFY(selector.isVisible());
    QVERIFY(selector.m_selectionManager->isComplete());
    QTRY_VERIFY(selector.m_qmlToolbar->isVisible());

    selector.m_toolOptionsViewModel->handleColorPickClicked();
    picker = selector.m_colorPickOverlay;
    QVERIFY(picker && picker->isVisible());
    QTest::mouseClick(picker, Qt::LeftButton, Qt::NoModifier, QPoint(20, 30));
    QTRY_VERIFY(!picker);
    auto* arrow = static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0));
    QCOMPARE(arrow->color(), screenshot.pixelColor(20 * dpr, 30 * dpr));
    QTRY_VERIFY(selector.m_qmlToolbar->isVisible());
}

void TestRegionSelectorStyleSync::pickedColorEditsSelectionUndoably()
{
    ScopedWidthSettings restoreWidths;
    auto& settings = AnnotationSettingsManager::instance();
    const QColor savedColor = settings.loadColor();
    const auto restore = qScopeGuard([&] { settings.saveColor(savedColor); });
    settings.saveColor(Qt::red);
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    auto* vm = selector.m_toolOptionsViewModel;
    const QColor picked(0x1a, 0x73, 0xe8);

    selector.applyPickedColor(picked);
    QCOMPARE(vm->currentColor(), picked);
    QCOMPARE(selector.m_toolManager->color(), picked);
    QCOMPARE(settings.loadColor(), picked);

    settings.saveColor(Qt::red);
    addSelectedArrow(*selector.m_annotationLayer, Qt::green);
    QVERIFY(vm->editingSelection());
    selector.applyPickedColor(picked);
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    QCOMPARE(arrow()->color(), picked);
    QCOMPARE(settings.loadColor(), QColor(Qt::red));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(arrow()->color(), QColor(Qt::green));
}

void TestRegionSelectorStyleSync::selectedArrowStyleIsUndoable()
{
    ScopedWidthSettings restoreWidths;
    auto& settings = AnnotationSettingsManager::instance();
    const QColor savedColor = settings.loadColor();
    const auto savedArrow = settings.loadArrowStyle();
    const auto restore = qScopeGuard([&] {
        settings.saveColor(savedColor);
        settings.saveArrowStyle(savedArrow);
    });
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    addSelectedArrow(*selector.m_annotationLayer);
    auto* vm = selector.m_toolOptionsViewModel;
    QVERIFY(vm->editingSelection());
    QCOMPARE(vm->targetLabel(), QStringLiteral("Selected: Arrow"));
    const int paletteIndex = 2;
    const QColor chosen = vm->colorPalette().at(paletteIndex).value<QColor>();
    vm->handleColorClicked(paletteIndex);
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    QCOMPARE(arrow()->color(), chosen);
    QCOMPARE(settings.loadColor(), savedColor); // defaults untouched
    QVERIFY(selector.m_toolbarViewModel->canUndo());
    // A dropdown result (arrow style menu) also edits the selection.
    selector.onArrowStyleChanged(LineEndStyle::None);
    QCOMPARE(arrow()->lineEndStyle(), LineEndStyle::None);
    QCOMPARE(settings.loadArrowStyle(), savedArrow);
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(arrow()->lineEndStyle(), LineEndStyle::EndArrow);
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(arrow()->color(), QColor(Qt::red));
    emit selector.m_toolbarHandler->redoRequested();
    QCOMPARE(arrow()->color(), chosen);
    // Picking another tool ends the selection; the strip returns to that tool.
    emit selector.m_toolbarHandler->toolChanged(ToolId::Pencil, true);
    QVERIFY(!vm->editingSelection());
    QCOMPARE(selector.m_annotationLayer->selectedIndex(), -1);
}

void TestRegionSelectorStyleSync::mouse(RegionSelector& selector, QEvent::Type type, QPoint pos,
                                        Qt::MouseButton button)
{
    const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(button);
    QMouseEvent event(type, QPointF(pos), QPointF(selector.mapToGlobal(pos)),
                      type == QEvent::MouseMove ? Qt::NoButton : button, held, Qt::NoModifier);
    if (type == QEvent::MouseButtonPress) selector.mousePressEvent(&event);
    else if (type == QEvent::MouseMove) selector.mouseMoveEvent(&event);
    else selector.mouseReleaseEvent(&event);
}

void TestRegionSelectorStyleSync::drag(RegionSelector& selector, QPoint from, QPoint via, QPoint to)
{
    mouse(selector, QEvent::MouseButtonPress, from);
    mouse(selector, QEvent::MouseMove, via);
    mouse(selector, QEvent::MouseMove, to);
    mouse(selector, QEvent::MouseButtonRelease, to);
}

// A move delivered to the input handler while the left button is down.
void TestRegionSelectorStyleSync::dispatchHeldMouseMove(RegionSelector& selector, const QPoint& pos)
{
    QMouseEvent event(QEvent::MouseMove, pos, pos, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseMove(&event);
}

// #237: dragging an arrow's end handle is one undo step that also restores
// the curve's control point.
void TestRegionSelectorStyleSync::arrowEndpointDragIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    auto arrow = std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::red, 3);
    arrow->setControlPoint(QPointF(105, 40));
    selector.m_annotationLayer->addItem(std::move(arrow));
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    drag(selector, QPoint(150, 60), QPoint(160, 80), QPoint(170, 90));
    QCOMPARE(item()->end(), QPoint(170, 90));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->end(), QPoint(150, 60));
    QCOMPARE(item()->controlPoint(), QPointF(105, 40));
    emit selector.m_toolbarHandler->redoRequested();
    QCOMPARE(item()->end(), QPoint(170, 90));
}

void TestRegionSelectorStyleSync::mKeyPreservesCaptureSelection()
{
    RegionSelector selector;
    prepareSelectionTool(selector);
    selector.m_selectionManager->setFromDetectedWindow(kSelectionRect);
    const auto buttons = selector.m_toolbarViewModel->buttons();

    QTest::keyClick(&selector, Qt::Key_M);

    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);
    QVERIFY(selector.m_selectionManager->isComplete());
    QCOMPARE(selector.m_toolbarViewModel->buttons(), buttons);
}

// #370: Shift+drag marquee, Shift+click, a group drag, arrow nudges, Delete
// and Esc on several annotations, each a single undo step.
void TestRegionSelectorStyleSync::multiSelectionGroupEditsAreSingleSteps()
{
    RegionSelector selector;
    prepareSelectionTool(selector);
    auto* layer = selector.m_annotationLayer;
    addFilledRect(*layer, QRect(60, 60, 30, 30), Qt::red, 3);
    addFilledRect(*layer, QRect(120, 60, 30, 30), Qt::blue, 3);
    layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(60, 140), QPoint(150, 140), Qt::red, 4));
    auto rectAt = [layer](int i) { return static_cast<ShapeAnnotation*>(layer->itemAt(i))->rectF(); };
    auto send = [&selector](QEvent::Type type, QPoint pos, Qt::KeyboardModifiers modifiers) {
        const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, QPointF(pos), QPointF(selector.mapToGlobal(pos)),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, modifiers);
        if (type == QEvent::MouseButtonPress) selector.mousePressEvent(&event);
        else if (type == QEvent::MouseMove) selector.mouseMoveEvent(&event);
        else selector.mouseReleaseEvent(&event);
    };
    auto key = [&selector](int code, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, code, modifiers);
        selector.keyPressEvent(&event);
    };

    // Marquee over both shapes, inside the capture area.
    // Started clear of every annotation's hit margin and the area's handles.
    send(QEvent::MouseButtonPress, QPoint(170, 112), Qt::ShiftModifier);
    send(QEvent::MouseMove, QPoint(55, 55), Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, QPoint(55, 55), Qt::ShiftModifier);
    QCOMPARE(layer->selectionCount(), 2);
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);   // not moved

    const auto history = layer->historyCommandCount();
    send(QEvent::MouseButtonPress, QPoint(75, 75), Qt::NoModifier);
    send(QEvent::MouseMove, QPoint(80, 78), Qt::NoModifier);
    send(QEvent::MouseMove, QPoint(85, 80), Qt::NoModifier);
    send(QEvent::MouseButtonRelease, QPoint(85, 80), Qt::NoModifier);
    QCOMPARE(rectAt(0), QRectF(70, 65, 30, 30));
    QCOMPARE(rectAt(1), QRectF(130, 65, 30, 30));
    QCOMPARE(layer->historyCommandCount(), history + 1);
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(rectAt(0), QRectF(60, 60, 30, 30));
    QCOMPARE(rectAt(1), QRectF(120, 60, 30, 30));
    QCOMPARE(layer->selectionCount(), 2);

    // Arrows nudge the group, not the capture area.
    key(Qt::Key_Left);
    QCOMPARE(rectAt(0), QRectF(59, 60, 30, 30));
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);

    // Shift+click adds the arrow; Delete removes all three in one step.
    send(QEvent::MouseButtonPress, QPoint(100, 140), Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, QPoint(100, 140), Qt::ShiftModifier);
    QCOMPARE(layer->selectionCount(), 3);
    key(Qt::Key_Delete);
    QCOMPARE(layer->itemCount(), size_t(0));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(layer->itemCount(), size_t(3));

    // Select All, then Esc clears the group without leaving the capture.
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    key(Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(layer->selectionCount(), 3);
    QTest::keyClick(&selector, Qt::Key_Escape);
    QCOMPARE(layer->selectionCount(), 0);
    QCOMPARE(cancelled.count(), 0);

    // An open polyline takes a Shift+click on an annotation as its next point.
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Polyline);
    send(QEvent::MouseButtonPress, QPoint(170, 112), Qt::NoModifier);
    send(QEvent::MouseButtonRelease, QPoint(170, 112), Qt::NoModifier);
    QVERIFY(selector.m_toolManager->isDrawing());
    layer->setSelectedIndex(1);
    send(QEvent::MouseButtonPress, QPoint(75, 75), Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, QPoint(75, 75), Qt::ShiftModifier);
    QVERIFY(!layer->isMultiSelection());   // no toggle into a group
}

void TestRegionSelectorStyleSync::groupDragOwnsArrowKeys()
{
    RegionSelector selector;
    prepareSelectionTool(selector);
    auto* layer = selector.m_annotationLayer;
    for (const int x : {60, 120}) {
        addFilledRect(*layer, QRect(x, 60, 30, 30), Qt::red, 3);
    }
    layer->selectAll();
    const auto history = layer->historyCommandCount();
    const auto groupBounds = layer->selectionBoundingRect();
    mouse(selector, QEvent::MouseButtonPress, QPoint(75, 75));
    QTest::keyClick(&selector, Qt::Key_Right);
    QTest::keyClick(&selector, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);
    QCOMPARE(layer->selectionBoundingRect(), groupBounds);

    const QPoint delta(10, 5);
    mouse(selector, QEvent::MouseMove, QPoint(75, 75) + delta);
    QTest::keyClick(&selector, Qt::Key_Right);
    QTest::keyClick(&selector, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(layer->selectionBoundingRect(), groupBounds.translated(delta));
    QTest::keyClick(&selector, Qt::Key_Escape);
    mouse(selector, QEvent::MouseButtonRelease, QPoint(75, 75) + delta);
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);
    QCOMPARE(layer->selectionBoundingRect(), groupBounds);
    QCOMPARE(layer->historyCommandCount(), history);
}

void TestRegionSelectorStyleSync::selectAllDuringSingleDragPreservesMoveUndo()
{
    RegionSelector selector;
    prepareSelectionTool(selector);
    auto* layer = selector.m_annotationLayer;
    for (const int x : {60, 140}) {
        addFilledRect(*layer, QRect(x, 60, 40, 40), Qt::red, 3);
    }
    layer->setSelectedIndex(0);
    auto firstRect = [layer] { return static_cast<ShapeAnnotation*>(layer->itemAt(0))->rectF(); };
    const auto original = firstRect();
    mouse(selector, QEvent::MouseButtonPress, QPoint(80, 80));
    mouse(selector, QEvent::MouseMove, QPoint(90, 85));
    const auto dragged = firstRect();
    QVERIFY(dragged != original);
    QVERIFY(layer->isGestureActive());

    QTest::keyClick(&selector, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(layer->selectionCount(), 2);
    QTest::keyClick(&selector, Qt::Key_Delete);
    mouse(selector, QEvent::MouseButtonRelease, QPoint(90, 85));
    QCOMPARE(layer->itemCount(), size_t(0));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(layer->itemCount(), size_t(2));
    QCOMPARE(firstRect(), dragged);
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(layer->itemCount(), size_t(2));
    QCOMPARE(firstRect(), original);
}

void TestRegionSelectorStyleSync::toolbarCopyCommitsInlineText()
{
    RegionSelector selector;
    auto* screen = QGuiApplication::primaryScreen();
    QPixmap background(screen->size());
    background.fill(Qt::white);
    selector.initializeForScreen(screen, background);
    selector.m_selectionManager->setFromDetectedWindow(kSelectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Text);
    selector.m_inputState.annotationColor = Qt::black;
    selector.m_textAnnotationEditor->startEditing({70, 70}, kSelectionRect, Qt::black);
    selector.m_textEditor->textEdit()->setPlainText(QStringLiteral("Hello"));
    QImage copy;
    selector.m_guiClipboardWriter = [&](const QImage& image, auto) { copy = image; };
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Copy));
    QVERIFY(!copy.isNull());
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));
    QVERIFY(!selector.m_textEditor->isEditing());
}

void TestRegionSelectorStyleSync::screenRemovedDuringDropdown()
{
    QPointer<RegionSelector> selector = new RegionSelector;
    selector->m_currentScreen = QGuiApplication::primaryScreen();
    auto* helper = selector->m_settingsHelper;
    QSignalSpy cancelled(selector, &RegionSelector::selectionCancelled);
    QSignalSpy hidden(helper, &RegionSettingsHelper::dropdownHidden);
    helper->m_menuPresenter = [&](QMenu*, const QPoint&) {
        selector->onScreenRemoved(QGuiApplication::primaryScreen());
        QCoreApplication::sendPostedEvents(selector, QEvent::DeferredDelete);
        return true;
    };
    helper->showFontSizeDropdown({}, 12);
    QVERIFY(selector.isNull());
    QCOMPARE(cancelled.count(), 1);
    QCOMPARE(hidden.count(), 0);
}

void TestRegionSelectorStyleSync::screenGeometryChangeCancelsCapture_data()
{
    QTest::addColumn<bool>("saving");
    QTest::addColumn<bool>("savePathChosen");
    QTest::addColumn<bool>("writeFails");
    QTest::newRow("while selecting") << false << false << false;
    QTest::newRow("save dialog cancelled") << true << false << false;
    QTest::newRow("save dialog accepted") << true << true << false;
    QTest::newRow("save write fails") << true << true << true;
}

void TestRegionSelectorStyleSync::screenGeometryChangeCancelsCapture()
{
    QFETCH(bool, saving);
    QFETCH(bool, savePathChosen);
    QFETCH(bool, writeFails);
    const ScopedAutoSaveOff autoSaveOff;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("capture.png"));
    // A directory at the target path makes the background write fail.
    if (writeFails) QVERIFY(QDir().mkpath(path));

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.setPostCaptureActionsEnabled(false);
    auto* screen = QGuiApplication::primaryScreen();
    QPixmap background(screen->size());
    background.fill(Qt::white);
    selector.initializeForScreen(screen, background);
    selector.m_selectionManager->setFromDetectedWindow(kSelectionRect);
    selector.show();
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    QSignalSpy saved(&selector, &RegionSelector::saveCompleted);
    QSignalSpy failed(&selector, &RegionSelector::saveFailed);
    QSignalSpy resumed(&selector, &RegionSelector::captureResumed);
    const auto changeGeometry = [screen] {
        emit screen->geometryChanged(screen->geometry().adjusted(0, 0, 10, 10));
    };

    if (saving) {
        // The image is already frozen, so the change must not interrupt the save.
        int cancelledInDialog = -1;
        selector.m_exportManager->m_saveFileDialog = [&](auto...) {
            changeGeometry();
            cancelledInDialog = cancelled.count();
            return savePathChosen ? path : QString();
        };
        selector.saveToFile();
        QCOMPARE(cancelledInDialog, 0);
    } else {
        changeGeometry();
    }

    if (savePathChosen) {
        QTRY_COMPARE(saved.count() + failed.count(), 1);
        QCOMPARE(failed.count(), writeFails ? 1 : 0);
        QVERIFY(QFile::exists(path));
    }
    QCOMPARE(cancelled.count(), savePathChosen && !writeFails ? 0 : 1);
    QCOMPARE(resumed.count(), 0);
    QVERIFY(!selector.isVisible());
}

void TestRegionSelectorStyleSync::screenGeometryChangeDuringCopy_data()
{
    QTest::addColumn<bool>("success");
    QTest::newRow("copied") << true;
    QTest::newRow("failed") << false;
}

void TestRegionSelectorStyleSync::screenGeometryChangeDuringCopy()
{
    QFETCH(bool, success);
    const QString message = PlatformFeatures::clipboardErrorMessage(
        PlatformFeatures::ClipboardCopyResult::Failed);
    const auto shownError = [&message]() -> QWindow* {
        const auto windows = QGuiApplication::topLevelWindows();
        for (QWindow* window : windows) {
            const auto* view = qobject_cast<QQuickView*>(window);
            if (view && view->isVisible() && view->rootObject()
                && view->rootObject()->property("title").toString() == message) {
                return window;
            }
        }
        return nullptr;
    };
    const auto hideError = [&shownError] {
        if (QWindow* window = shownError()) window->hide();
    };
    hideError();
    const auto closeToast = qScopeGuard(hideError);

    QPointer<RegionSelector> selector = new RegionSelector;
    const auto cleanup = qScopeGuard([&] { delete selector.data(); });
    auto* screen = QGuiApplication::primaryScreen();
    initializeWithSolidCapture(*selector, screen, Qt::white);
    selector->m_selectionManager->setFromDetectedWindow(kSelectionRect);
    selector->show();
    QSignalSpy cancelled(selector, &RegionSelector::selectionCancelled);
    QSignalSpy copied(selector, &RegionSelector::copyRequested);
    QSignalSpy resumed(selector, &RegionSelector::captureResumed);
    std::function<void(bool)> complete;
    selector->m_guiClipboardWriter = [&](const QImage&, auto done) { complete = std::move(done); };

    selector->copyToClipboard();
    QVERIFY(complete);
    emit screen->geometryChanged(screen->geometry());
    QCOMPARE(cancelled.count(), 0);
    complete(success);

    QCOMPARE(copied.count(), success ? 1 : 0);
    QCOMPARE(cancelled.count(), success ? 0 : 1);
    QCOMPARE(resumed.count(), 0);
    // The error must stay readable after the selector that reported it is gone.
    QTRY_VERIFY(selector.isNull());
    if (success) {
        QVERIFY(!shownError());
    } else {
        QTRY_VERIFY(shownError());
    }
}

void TestRegionSelectorStyleSync::screenChangesCancelOnce_data()
{
    QTest::addColumn<bool>("removedFirst");
    QTest::addColumn<bool>("copying");
    QTest::newRow("geometry then removal") << false << false;
    QTest::newRow("removal then geometry") << true << false;
    QTest::newRow("geometry then removal while copying") << false << true;
    QTest::newRow("removal then geometry while copying") << true << true;
}

void TestRegionSelectorStyleSync::screenChangesCancelOnce()
{
    QFETCH(bool, removedFirst);
    QFETCH(bool, copying);
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    auto* screen = QGuiApplication::primaryScreen();
    initializeWithSolidCapture(selector, screen, Qt::white);
    selector.m_selectionManager->setFromDetectedWindow(kSelectionRect);
    selector.show();
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    std::function<void(bool)> complete;
    selector.m_guiClipboardWriter = [&](const QImage&, auto done) { complete = std::move(done); };
    if (copying) {
        selector.copyToClipboard();
        QVERIFY(complete);
    }

    // Both signals can arrive before the closed selector is deleted.
    if (removedFirst) selector.onScreenRemoved(screen);
    emit screen->geometryChanged(screen->geometry());
    if (!removedFirst) selector.onScreenRemoved(screen);
    if (copying) {
        QCOMPARE(cancelled.count(), 0);
        complete(false);
    }

    QCOMPARE(cancelled.count(), 1);
    QVERIFY(!selector.isVisible());
}

void TestRegionSelectorStyleSync::sendMenuCommitsOpenArrowPolyline()
{
    RegionSelector selector;
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    selector.m_inputState.currentTool = ToolId::Arrow;
    auto* tools = selector.m_toolManager;
    tools->setCurrentTool(ToolId::Arrow);
    const QVector<QPoint> vertices{{60, 60}, {110, 110}, {150, 70}};
    for (const QPoint& point : vertices) {
        tools->handleMousePress(point);
        tools->handleMouseRelease(point);
    }
    tools->handleMouseMove(QPoint(170, 120));  // Unconfirmed preview endpoint.
    QVERIFY(tools->isDrawing());
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(0));

    bool shown = false;
    bool committedBeforeMenu = false;
    selector.m_settingsHelper->m_menuPresenter = [&](QMenu*, const QPoint&) {
        shown = true;
        committedBeforeMenu = !tools->isDrawing() && selector.m_annotationLayer->itemCount() == 1;
        return true;
    };
    selector.m_toolbarViewModel->handleButtonClicked(static_cast<int>(ToolId::SendToDevice));
    QVERIFY(shown);
    QVERIFY(committedBeforeMenu);
    const auto* line = dynamic_cast<const PolylineAnnotation*>(selector.m_annotationLayer->itemAt(0));
    QVERIFY(line);
    QCOMPARE(line->points(), vertices);
}

void TestRegionSelectorStyleSync::polylineVertexDragIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    selector.m_annotationLayer->addItem(std::make_unique<PolylineAnnotation>(
        QVector<QPoint>{{60, 120}, {110, 70}, {160, 120}}, Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<PolylineAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    drag(selector, QPoint(110, 70), QPoint(115, 60), QPoint(120, 55));
    QCOMPARE(item()->points().at(1), QPoint(120, 55));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->points().at(1), QPoint(110, 70));
}

void TestRegionSelectorStyleSync::hotkeyLeavesHistoryReplay()
{
    const auto screens = QGuiApplication::screens();
    if (QGuiApplication::platformName() != "offscreen" || screens.size() < 2)
        QSKIP("Requires two virtual screens");
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    prepareLiveTextSelector(selector, kSelectionRect);
    selector.m_screenSwitchTimer->stop();
    const int liveRadius = selector.m_cornerRadius;
    selector.snapshotLiveReplaySlot();
    selector.m_historyReplayEntries.append(SnapTray::HistoryEntry{});
    selector.m_historyReplayBeautify.emplace();
    selector.m_cornerRadius = liveRadius == 0 ? 8 : 0;
    selector.setHistoryReplayIndex(0);

    selector.applyScreenSwitch(screens.last(), {}, true);
    QVERIFY(selector.m_historyReplayActive);
    QPixmap background(screens.last()->size());
    background.fill(Qt::yellow);
    selector.applyScreenSwitch(screens.last(), background, true);
    QCOMPARE(selector.m_currentScreen.data(), screens.last());
    QVERIFY(selector.m_preservedHistorySnapshot);
    QVERIFY(selector.m_preservedHistorySnapshot->origin.beautify);
    QVERIFY(!selector.m_historyReplayActive);
    QVERIFY(!selector.historyReplayBeautify());
    QVERIFY(!selector.m_historyLiveSlot.valid);
    QVERIFY(selector.m_historyReplayEntries.isEmpty());
    QCOMPARE(selector.m_historyReplayIndex, -1);
    QCOMPARE(selector.m_cornerRadius, liveRadius);
    QTest::keyClick(&selector, Qt::Key_Period);
    QCOMPARE(selector.m_backgroundPixmap.toImage().pixelColor(0, 0), QColor(Qt::yellow));
}

void TestRegionSelectorStyleSync::hotkeyPreservesInlineText_data()
{
    QTest::addColumn<bool>("reedit");
    QTest::newRow("new") << false;
    QTest::newRow("existing") << true;
}

void TestRegionSelectorStyleSync::hotkeyPreservesInlineText()
{
    QFETCH(bool, reedit);
    const auto screens = QGuiApplication::screens();
    if (QGuiApplication::platformName() != "offscreen" || screens.size() < 2)
        QSKIP("Requires two virtual screens");
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    prepareLiveTextSelector(selector, kSelectionRect);
    selector.m_screenSwitchTimer->stop();
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Text));
    selector.m_inputState.annotationColor = Qt::black;
    selector.m_textAnnotationEditor->startEditing({70, 70}, kSelectionRect, Qt::black);
    if (reedit) {
        selector.m_textEditor->textEdit()->setPlainText(QStringLiteral("Before"));
        selector.finishPendingTextEdit();
        selector.m_textAnnotationEditor->startReEditing(0, Qt::black);
    }
    selector.m_textEditor->textEdit()->setPlainText(QStringLiteral("After"));
    selector.applyScreenSwitch(screens.last(), {}, true);
    QVERIFY(selector.m_textEditor->isEditing());
    QPixmap background(screens.last()->size());
    background.fill(Qt::yellow);
    selector.applyScreenSwitch(screens.last(), background, true);
    QVERIFY(selector.m_preservedHistorySnapshot);
    const auto& annotations = selector.m_preservedHistorySnapshot->annotationsJson;
    QVERIFY(annotations.contains("After"));
    QVERIFY(!annotations.contains("Before"));
    QVERIFY(!selector.m_textEditor->isEditing());
    QVERIFY(!selector.m_textAnnotationEditor->isEditing());
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(0));
    const QImage image = selector.m_preservedSelectionPixmap.toImage().copy(20, 20, 100, 80);
    QVERIFY(!image.isNull());
    QImage blank = image;
    blank.fill(Qt::white);
    QVERIFY(image != blank);
}

void TestRegionSelectorStyleSync::annotationDragAcrossScreens_data()
{
    QTest::addColumn<QString>("gesture");
    for (const auto* name : {"sticker", "pencil", "select", "resize", "move", "escape-filter", "escape-widget", "window-click", "focus-click"})
        QTest::newRow(name) << QString::fromLatin1(name);
}

void TestRegionSelectorStyleSync::annotationDragAcrossScreens()
{
    const auto screens = QGuiApplication::screens();
    if (QGuiApplication::platformName() != "offscreen" || screens.size() < 2)
        QSKIP("Requires two virtual screens");
    QCursor::setPos(screens.first()->geometry().center());
    QList<QScreen*> clips;
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    prepareLiveTextSelector(selector, kSelectionRect);
    selector.m_cursorConfinement = std::make_unique<SnapTray::CursorConfinement>(
        [&clips](QScreen* screen) { clips.append(screen); return screen != nullptr; });
    selector.m_screenSwitchTimer->stop();
    auto* layer = selector.m_annotationLayer;
    const QPoint original(100, 100);
    layer->addItem(std::make_unique<EmojiStickerAnnotation>(original, QStringLiteral("🙂"), 1.0));
    auto item = [&] { return static_cast<EmojiStickerAnnotation*>(layer->itemAt(0)); };
    const QPoint start = item()->center().toPoint();
    QFETCH(QString, gesture);
    auto* selection = selector.m_selectionManager;
    const QPoint pencilStart(60, 60);
    if (gesture.startsWith("escape")) {
        selector.handleToolbarClick(ToolId::Arrow);
        mouse(selector, QEvent::MouseButtonPress, pencilStart);
        mouse(selector, QEvent::MouseButtonRelease, pencilStart);
        QVERIFY(selector.m_inputState.isDrawing);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        if (gesture == "escape-filter") QVERIFY(selector.eventFilter(&selector, &escape));
        else selector.keyPressEvent(&escape);
        QVERIFY(!selector.m_toolManager->isDrawing());
        QSignalSpy resumed(&selector, &RegionSelector::captureResumed);
        selector.returnToCapture(screens.at(1));
        QCOMPARE(resumed.count(), 1);
        QCOMPARE(selector.m_currentScreen.data(), screens.at(1));
        return;
    } else if (gesture == "focus-click") {
        selection->clearSelection();
        prepareSmartFocus(selector);
        const QPoint target = kSelectionRect.center();
        selector.m_focusLevels = {kSelectionRect};
        selector.m_focusLevel = 0;
        selector.m_focusWindowRegion = QRegion(kSelectionRect);
        mouse(selector, QEvent::MouseButtonPress, target);
        QVERIFY(selector.m_inputHandler->hasPendingFocusClick());
    } else if (gesture == "window-click") {
        selection->clearSelection();
        selector.m_inputState.hasDetectedWindow = true;
        selector.m_inputState.highlightedWindowRect = kSelectionRect;
        mouse(selector, QEvent::MouseButtonPress, pencilStart);
        QVERIFY(selector.m_inputHandler->hasPendingWindowClick());
    } else if (gesture == "pencil") {
        selector.handleToolbarClick(ToolId::Pencil);
        mouse(selector, QEvent::MouseButtonPress, pencilStart);
        mouse(selector, QEvent::MouseMove, pencilStart + QPoint(10, 0));
        QVERIFY(selector.m_inputState.isDrawing);
    } else if (gesture == "select") {
        selection->startSelection(QPoint(15, 15));
        QVERIFY(selection->isSelecting());
    } else if (gesture == "resize") {
        selection->startResize(kSelectionRect.topLeft(), SelectionStateManager::ResizeHandle::TopLeft);
        QVERIFY(selection->isResizing());
    } else if (gesture == "move") {
        selection->startMove(kSelectionRect.center());
        QVERIFY(selection->isMoving());
    } else {
        layer->setSelectedIndex(0);
        mouse(selector, QEvent::MouseButtonPress, start);
        mouse(selector, QEvent::MouseMove, start + QPoint(10, 0));
        QVERIFY(selector.hasActiveAnnotationInteraction());
    }
    const auto area = selection->selectionRect();
    QCursor::setPos(screens.at(1)->geometry().center());
    QCOMPARE(QGuiApplication::screenAt(QCursor::pos()), screens.at(1));
    selector.handleCursorScreenSwitch();
    QCOMPARE(selector.m_currentScreen.data(), screens.first());
    QSignalSpy resumed(&selector, &RegionSelector::captureResumed);
    selector.returnToCapture(screens.at(1));
    QCOMPARE(resumed.count(), 0);
    QCOMPARE(selector.m_currentScreen.data(), screens.first());
    QCOMPARE(selection->selectionRect(), area);
    QCOMPARE(layer->itemCount(), size_t(1));
    if (gesture == "pencil") {
        mouse(selector, QEvent::MouseButtonRelease, pencilStart + QPoint(20, 0));
        QCOMPARE(layer->itemCount(), size_t(2));
        QVERIFY(clips.isEmpty());
        selector.returnToCapture(screens.at(1));
        QCOMPARE(resumed.count(), 1);
        QCOMPARE(selector.m_currentScreen.data(), screens.at(1));
        selection->setSelectionRect(kSelectionRect);
        selection->startResize(kSelectionRect.topLeft(), SelectionStateManager::ResizeHandle::TopLeft);
        QCOMPARE(clips, QList<QScreen*>{screens.at(1)});
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QVERIFY(selector.eventFilter(&selector, &escape));
        QVERIFY(selection->isComplete());
        QCOMPARE(clips, (QList<QScreen*>{screens.at(1), nullptr}));
        return;
    }
    if (gesture == "focus-click") {
        QVERIFY(selector.m_inputHandler->hasPendingFocusClick());
        detachToolbarWhenOffscreen(selector);
        mouse(selector, QEvent::MouseButtonRelease, kSelectionRect.center());
        QCOMPARE(selection->selectionRect(), kSelectionRect);
        QVERIFY(!selector.m_inputHandler->hasPendingFocusClick());
        return;
    }
    if (gesture != "sticker") return;
    const QPoint delta(20, 5);
    mouse(selector, QEvent::MouseMove, start + delta);
    mouse(selector, QEvent::MouseButtonRelease, start + delta);
    QCOMPARE(item()->position(), original + delta);
    QVERIFY(clips.isEmpty());
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(layer->itemCount(), size_t(1));
    QCOMPARE(item()->position(), original);
    selector.handleCursorScreenSwitch();
    QCOMPARE(selector.m_currentScreen.data(), screens.at(1));
}

void TestRegionSelectorStyleSync::emojiMoveIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    selector.m_annotationLayer->addItem(
        std::make_unique<EmojiStickerAnnotation>(QPoint(100, 100), QStringLiteral("🙂"), 1.0));
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<EmojiStickerAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    const QPoint start = item()->center().toPoint();
    drag(selector, start, start + QPoint(10, 0), start + QPoint(20, 5));
    QCOMPARE(item()->position(), QPoint(120, 105));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->position(), QPoint(100, 100));
}

void TestRegionSelectorStyleSync::shapeMoveIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    addFilledRect(*selector.m_annotationLayer, QRect(70, 70, 60, 40), Qt::red, 3);
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<ShapeAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    drag(selector, QPoint(100, 90), QPoint(110, 90), QPoint(130, 95));
    QCOMPARE(item()->rectF().topLeft(), QPointF(100, 75));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->rectF().topLeft(), QPointF(70, 70));
}

// Escape during a drag puts the annotation back; the capture stays open.
void TestRegionSelectorStyleSync::escapeMidDragRestores()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    addSelectedArrow(*selector.m_annotationLayer);
    const auto token = selector.m_annotationLayer->historyStateToken();
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    auto item = [&] { return static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    mouse(selector, QEvent::MouseButtonPress, QPoint(80, 60));
    mouse(selector, QEvent::MouseMove, QPoint(90, 80));
    mouse(selector, QEvent::MouseMove, QPoint(100, 90));
    QCOMPARE(item()->start(), QPoint(80, 90));   // the body moved by (20, 30)
    QTest::keyClick(&selector, Qt::Key_Escape);
    QCOMPARE(item()->start(), QPoint(60, 60));
    QCOMPARE(item()->end(), QPoint(150, 60));
    QCOMPARE(selector.m_annotationLayer->historyStateToken(), token);
    QCOMPARE(cancelled.count(), 0);
    // The rest of the drag no longer moves it.
    mouse(selector, QEvent::MouseMove, QPoint(140, 100));
    mouse(selector, QEvent::MouseButtonRelease, QPoint(140, 100));
    QCOMPARE(item()->start(), QPoint(60, 60));
}

void TestRegionSelectorStyleSync::rightClickMidDragRestores()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    addSelectedArrow(*selector.m_annotationLayer);
    auto item = [&] { return static_cast<ArrowAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    mouse(selector, QEvent::MouseButtonPress, QPoint(80, 60));
    mouse(selector, QEvent::MouseMove, QPoint(100, 90));
    mouse(selector, QEvent::MouseButtonPress, QPoint(100, 90), Qt::RightButton);
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // not cleared
    QCOMPARE(item()->start(), QPoint(60, 60));
    QVERIFY(!selector.m_annotationLayer->isGestureActive());
}

void TestRegionSelectorStyleSync::undoDisabledWhileDragging()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    addSelectedArrow(*selector.m_annotationLayer);
    QTRY_VERIFY(selector.m_toolbarViewModel->canUndo());
    mouse(selector, QEvent::MouseButtonPress, QPoint(80, 60));
    mouse(selector, QEvent::MouseMove, QPoint(100, 90));
    QTRY_VERIFY(!selector.m_toolbarViewModel->canUndo());
    mouse(selector, QEvent::MouseButtonRelease, QPoint(100, 90));
    QTRY_VERIFY(selector.m_toolbarViewModel->canUndo());
}

void TestRegionSelectorStyleSync::testStrokeAndMosaicWidthsRestoreIndependently()
{
    ScopedWidthSettings restoreSettings;
    auto& settings = AnnotationSettingsManager::instance();
    settings.saveWidthForTool(ToolId::Pencil, 4);
    settings.saveWidthForTool(ToolId::Mosaic, 18);

    RegionSelector selector;
    selector.m_qmlSubToolbar.reset();
    QCOMPARE(selector.m_inputState.annotationWidth, 4);

    selector.handleToolbarClick(ToolId::Pencil);
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Pencil);
    QCOMPARE(selector.m_inputState.annotationWidth, 4);
    QCOMPARE(selector.m_toolManager->width(), 4);
    QCOMPARE(selector.m_toolOptionsViewModel->currentWidth(), 4);

    selector.onLineWidthChanged(6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), 18);

    selector.handleToolbarClick(ToolId::Mosaic);
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Mosaic);
    QCOMPARE(selector.m_inputState.annotationWidth, 18);
    QCOMPARE(selector.m_toolManager->width(), 18);
    QCOMPARE(selector.m_toolOptionsViewModel->currentWidth(), 18);

    selector.onLineWidthChanged(30);
    QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), 30);

    selector.handleToolbarClick(ToolId::Mosaic);
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Selection);
    QCOMPARE(selector.m_toolManager->currentTool(), ToolId::Selection);
    QCOMPARE(selector.m_inputState.annotationWidth, 6);
    QCOMPARE(selector.m_toolManager->width(), 6);
    QCOMPARE(selector.m_toolOptionsViewModel->currentWidth(), 6);

    selector.handleToolbarClick(ToolId::Pencil);
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Pencil);
    QCOMPARE(selector.m_inputState.annotationWidth, 6);
    QCOMPARE(selector.m_toolManager->width(), 6);
    QCOMPARE(selector.m_toolOptionsViewModel->currentWidth(), 6);
}

#ifdef Q_OS_LINUX
void TestRegionSelectorStyleSync::testLinuxCursorCompanionStaysInHost_data()
{
    using Style = RegionCaptureSettingsManager::CursorCompanionStyle;
    QTest::addColumn<Style>("style");
    QTest::newRow("beaver") << Style::Beaver;
    QTest::newRow("magnifier") << Style::Magnifier;
}

void TestRegionSelectorStyleSync::testLinuxCursorCompanionStaysInHost()
{
    QFETCH(RegionCaptureSettingsManager::CursorCompanionStyle, style);

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    // Center the host on the live cursor without moving the system pointer.
    selector.setGeometry(QRect(QCursor::pos() - QPoint(320, 240), QSize(640, 480)));
    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.m_cursorCompanionStyle = style;
    selector.m_shortcutHintsVisible = false;
    selector.m_backgroundPixmap = QPixmap(selector.size());
    selector.m_backgroundPixmap.fill(QColor(72, 118, 164));
    QPixmap beaverProbe(QSize(192, 192));
    beaverProbe.fill(QColor(78, 142, 206));
    selector.m_magnifierOverlay->m_beaverPixmap = beaverProbe;

    selector.show();
    QTRY_VERIFY(selector.isVisible());
    selector.m_inputState.currentPoint = selector.mapFromGlobal(QCursor::pos());
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.cursorCompanionRequiresOverlay());
    QVERIFY(!selector.m_magnifierOverlay->isVisible());
    QVERIFY(selector.m_hostFallbackCursorCompanionRect.isValid());

    // A visible toolbar must not switch Linux back to the independent window
    // that GNOME can stack below the focused full-screen capture host.
    selector.m_selectionManager->setSelectionRect(selector.rect());
    selector.m_toolbarUserDragged = true;
    selector.m_qmlToolbar->show();
    QTRY_VERIFY(selector.m_qmlToolbar->isVisible());
    selector.m_qmlToolbar->setPosition(QCursor::pos() + QPoint(40, 40));
    QVERIFY(!selector.m_qmlToolbar->geometry().contains(QCursor::pos()));

    const auto paintForeground = [&selector]() {
        QImage frame(selector.size(), QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::transparent);
        QPainter painter(&frame);
        selector.paintHostForegroundOverlays(painter, false);
        return frame;
    };

    for (int frame = 0; frame < 2; ++frame) {
        selector.syncMagnifierOverlay();
        QVERIFY(!selector.cursorCompanionRequiresOverlay());
        QVERIFY(!selector.m_magnifierOverlay->isVisible());
        const QRect companionRect = selector.m_hostFallbackCursorCompanionRect;
        QVERIFY(companionRect.isValid());
        QVERIFY(paintForeground().pixelColor(companionRect.center()).alpha() > 0);
    }

    // The host copy must still disappear when drawing or disabling companions.
    selector.m_inputState.isDrawing = true;
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.m_hostFallbackCursorCompanionRect.isValid());
    QImage emptyFrame(selector.size(), QImage::Format_ARGB32_Premultiplied);
    emptyFrame.fill(Qt::transparent);
    QCOMPARE(paintForeground(), emptyFrame);

    selector.m_inputState.isDrawing = false;
    selector.m_cursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle::None;
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.m_hostFallbackCursorCompanionRect.isValid());
    QCOMPARE(paintForeground(), emptyFrame);
}

void TestRegionSelectorStyleSync::testLinuxCursorCompanionDragUsesOneCursorPosition_data()
{
    using Style = RegionCaptureSettingsManager::CursorCompanionStyle;
    QTest::addColumn<Style>("style");
    QTest::addColumn<QPoint>("eventPos");
    QTest::addColumn<QPoint>("liveOffset");
    QTest::addColumn<QPoint>("companionPos");

    // At these positions in a 640x480 viewport, one more pixel makes the
    // companion flip to the opposite side of the cursor.
    QTest::newRow("beaver-right") << Style::Beaver << QPoint(538, 150) << QPoint(1, 0) << QPoint(538, 150);
    QTest::newRow("beaver-bottom") << Style::Beaver << QPoint(150, 378) << QPoint(0, 1) << QPoint(150, 378);
    QTest::newRow("magnifier-right") << Style::Magnifier << QPoint(430, 150) << QPoint(1, 0) << QPoint(430, 150);
    QTest::newRow("magnifier-bottom") << Style::Magnifier << QPoint(150, 245) << QPoint(0, 1) << QPoint(150, 245);

    // A grabbed mouse can leave the capture screen during a selection drag.
    // Only the companion position is clamped; selection input stays untouched.
    QTest::newRow("beaver-outside-right") << Style::Beaver << QPoint(750, 150) << QPoint() << QPoint(639, 150);
    QTest::newRow("beaver-outside-bottom") << Style::Beaver << QPoint(150, 600) << QPoint() << QPoint(150, 479);
    QTest::newRow("beaver-outside-left") << Style::Beaver << QPoint(-50, 150) << QPoint() << QPoint(0, 150);
    QTest::newRow("beaver-outside-top") << Style::Beaver << QPoint(150, -50) << QPoint() << QPoint(150, 0);
    QTest::newRow("magnifier-outside-right") << Style::Magnifier << QPoint(750, 150) << QPoint() << QPoint(639, 150);
    QTest::newRow("magnifier-outside-bottom") << Style::Magnifier << QPoint(150, 600) << QPoint() << QPoint(150, 479);
    QTest::newRow("magnifier-outside-left") << Style::Magnifier << QPoint(-50, 150) << QPoint() << QPoint(0, 150);
    QTest::newRow("magnifier-outside-top") << Style::Magnifier << QPoint(150, -50) << QPoint() << QPoint(150, 0);
}

void TestRegionSelectorStyleSync::testLinuxCursorCompanionDragUsesOneCursorPosition()
{
    QFETCH(RegionCaptureSettingsManager::CursorCompanionStyle, style);
    QFETCH(QPoint, eventPos);
    QFETCH(QPoint, liveOffset);
    QFETCH(QPoint, companionPos);

    const QPoint originalCursorPos = QCursor::pos();
    const auto restoreCursor = qScopeGuard([originalCursorPos]() {
        QCursor::setPos(originalCursorPos);
    });
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    // Leave room on every side for the native cursor to move outside the host.
    selector.setGeometry(QRect(100, 100, 640, 480));
    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.m_cursorCompanionStyle = style;
    selector.m_shortcutHintsVisible = false;
    selector.m_backgroundPixmap = QPixmap(selector.size());
    selector.m_backgroundPixmap.fill(QColor(72, 118, 164));
    QPixmap beaverProbe(QSize(192, 192));
    beaverProbe.fill(QColor(78, 142, 206));
    selector.m_magnifierOverlay->m_beaverPixmap = beaverProbe;
    selector.show();
    QCoreApplication::processEvents();

    const QPoint liveGlobalPos = selector.mapToGlobal(eventPos + liveOffset);
    QCursor::setPos(liveGlobalPos);
    if (QCursor::pos() != liveGlobalPos) {
        QSKIP("System cursor position could not be adjusted for cursor companion drag test.");
    }
    RegionSelectorTestAccess::dispatchMousePress(selector, QPoint(100, 100));
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, eventPos, Qt::LeftButton);
    QVERIFY(selector.m_selectionManager->isSelecting());
    QCOMPARE(selector.m_inputState.currentPoint, eventPos);
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.m_magnifierOverlay->isVisible());

    // Render an unclipped reference at the companion position, without a live host
    // that could replace the supplied cursor position during synchronization.
    MagnifierOverlay reference(selector.m_magnifierPanel);
    reference.m_beaverPixmap = beaverProbe;
    reference.syncToHost(nullptr, companionPos, &selector.m_backgroundPixmap, style, false);
    QImage expected(selector.size(), QImage::Format_ARGB32_Premultiplied);
    expected.fill(Qt::transparent);
    {
        QPainter painter(&expected);
        reference.paintFallback(painter, selector.size());
    }
    const QRect expectedRect = SelectionDirtyRegionPlanner().cursorCompanionRectForCursor(
        style, companionPos, selector.size());
    QVERIFY(expected.pixelColor(expectedRect.center()).alpha() > 0);
    QCOMPARE(selector.m_hostFallbackCursorCompanionRect, expectedRect);

    QImage actual(selector.size(), QImage::Format_ARGB32_Premultiplied);
    actual.fill(Qt::transparent);
    {
        QPainter painter(&actual);
        selector.paintHostForegroundOverlays(painter, false);
    }
    QCOMPARE(actual, expected);
    QCOMPARE(selector.m_magnifierOverlay->m_cursorPos, companionPos);
}

void TestRegionSelectorStyleSync::testLinuxCaptureSurfaceRemainsManaged()
{
    RegionSelector selector;
    QVERIFY(!selector.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));
}

void TestRegionSelectorStyleSync::testLinuxTransparentCaptureHelpersDoNotBypassWindowManager()
{
    MagnifierOverlay magnifierOverlay(nullptr);
    SelectionDimmingOverlay dimmingOverlay;
    SelectionPreviewOverlay previewOverlay;
    CaptureChromeWindow chromeWindow;

    QVERIFY(!magnifierOverlay.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));
    QVERIFY(!dimmingOverlay.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));
    QVERIFY(!previewOverlay.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));
    QVERIFY(!chromeWindow.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));
}

#endif

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
void TestRegionSelectorStyleSync::testSelectionToolbarPrewarm_data()
{
    QTest::addColumn<bool>("quickPin");
    QTest::addColumn<bool>("quickOCR");
    QTest::newRow("normal") << false << false;
#ifdef Q_OS_MACOS
    QTest::newRow("quick pin") << true << false;
    QTest::newRow("quick OCR") << false << true;
#endif
}

void TestRegionSelectorStyleSync::testSelectionToolbarPrewarm()
{
    QFETCH(bool, quickPin);
    QFETCH(bool, quickOCR);
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for toolbar prewarm test.");
    }

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    if (quickPin) selector.setQuickPinMode(true);
    if (quickOCR) selector.setQuickOCRMode();
    QVERIFY(!RegionSelectorTestAccess::toolbarWindow(selector));

    QPixmap capture(screen->geometry().size());
    capture.fill(Qt::black);
    selector.initializeForScreen(screen, capture);
    selector.show();
    QCoreApplication::processEvents();

#ifdef Q_OS_MACOS
    QVERIFY(!RegionSelectorTestAccess::toolbarWindow(selector));
    RegionSelectorTestAccess::dispatchWidgetMousePress(selector, QPoint(100, 100));
    QCoreApplication::processEvents();
#endif
    if (quickPin || quickOCR) {
        QVERIFY(!RegionSelectorTestAccess::toolbarWindow(selector));
    } else {
        QTRY_VERIFY_WITH_TIMEOUT(RegionSelectorTestAccess::toolbarWindow(selector), 1000);
    }
    QVERIFY(!RegionSelectorTestAccess::toolbarVisible(selector));

    selector.close();
}

void TestRegionSelectorStyleSync::testSelectionToolbarPositionedBeforeShow()
{
    RegionSelector selector;
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    QVERIFY(selector.m_currentScreen);
    selector.setGeometry(QRect(0, 0, 800, 600));
    selector.setUpdatesEnabled(false);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
    selector.m_qmlToolbar->prewarm();
    QWindow* toolbarWindow = RegionSelectorTestAccess::toolbarWindow(selector);
    QVERIFY(toolbarWindow);
    toolbarWindow->setPosition(QPoint(-10000, -10000));

    QRect geometryWhenShown;
    connect(toolbarWindow, &QWindow::visibleChanged, &selector, [&](bool visible) {
        if (visible) geometryWhenShown = toolbarWindow->geometry();
    });
    RegionSelectorTestAccess::dispatchMousePress(selector, QPoint(150, 150));
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, QPoint(600, 450), Qt::LeftButton);
    RegionSelectorTestAccess::dispatchMouseRelease(selector, QPoint(600, 450));

    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
    QVERIFY(geometryWhenShown.isValid());
    QCOMPARE(geometryWhenShown, RegionSelectorTestAccess::toolbarGeometry(selector));
    QVERIFY(selector.geometry().contains(geometryWhenShown));
}

#endif

#ifdef Q_OS_LINUX
void TestRegionSelectorStyleSync::testLinuxSelectionManipulationRestoresToolbarWithoutRepaint_data()
{
    QTest::addColumn<bool>("resize");
    QTest::newRow("move") << false;
    QTest::newRow("resize") << true;
}

void TestRegionSelectorStyleSync::testLinuxSelectionManipulationRestoresToolbarWithoutRepaint()
{
    QFETCH(bool, resize);
    RegionSelector selector;
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    QVERIFY(selector.m_currentScreen);
    selector.setGeometry(QRect(0, 0, 800, 600));
    selector.setUpdatesEnabled(false);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
    const QRect selection(150, 150, 400, 250);
    selector.m_selectionManager->setSelectionRect(selection);
    selector.syncCompletedSelectionFloatingUi();
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
    QWindow* originalWindow = RegionSelectorTestAccess::toolbarWindow(selector);

    const QPoint start = resize ? selection.bottomRight() : selection.center();
    const QPoint end = start + QPoint(50, 40);
    if (resize) {
        selector.m_selectionManager->startResize(start, SelectionStateManager::ResizeHandle::BottomRight);
    } else {
        selector.m_selectionManager->startMove(start);
    }
    QVERIFY(!RegionSelectorTestAccess::toolbarVisible(selector));
    RegionSelectorTestAccess::dispatchMouseRelease(selector, end);

    // No event processing or host repaint: releasing the selection must map
    // the existing toolbar at its new position immediately.
    QVERIFY(selector.m_selectionManager->isComplete());
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
    QCOMPARE(RegionSelectorTestAccess::toolbarWindow(selector), originalWindow);
    QCOMPARE(selector.m_selectionManager->selectionRect(),
             resize ? selection.adjusted(0, 0, 50, 40) : selection.translated(50, 40));
    const QPoint expectedTopLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selector.m_selectionManager->selectionRect(),
        selector.m_qmlToolbar->sizeHint(), selector.rect(),
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        selector.currentSelectionDimensionInfoRect());
    QCOMPARE(originalWindow->position(), selector.mapToGlobal(expectedTopLeft));
}
#endif

void TestRegionSelectorStyleSync::testRegionSelectionUsesOpenCenterCrosshair()
{
    RegionSelector selector;
    selector.ensureCrossCursor();
    const QCursor cursor = selector.cursor();
    QCOMPARE(cursor.shape(), Qt::BitmapCursor);

    const QPixmap pixmap = cursor.pixmap();
    const QPoint center = cursor.hotSpot();
    QCOMPARE(center, QRect(QPoint(), pixmap.deviceIndependentSize().toSize()).center());
    const QImage image = pixmap.toImage();
    const auto alphaAt = [&](QPoint offset) {
        return image.pixelColor(((center + offset) * pixmap.devicePixelRatio())).alpha();
    };
    QCOMPARE(alphaAt(QPoint()), 0);
    for (const QPoint arm : {QPoint(-5, 0), QPoint(5, 0), QPoint(0, -5), QPoint(0, 5)}) {
        QCOMPARE(alphaAt(arm), 255);
    }

    selector.restoreRegionCursorAt(QPoint(40, 40));
    QCOMPARE(selector.cursor().pixmap().cacheKey(), pixmap.cacheKey());
    CursorManager::instance().setInputStateForWidget(&selector, InputState::Selecting);
    QCOMPARE(selector.cursor().pixmap().cacheKey(), pixmap.cacheKey());
}

void TestRegionSelectorStyleSync::testSelectionBodyHoverUsesArrowCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

    prepareSelectionTool(selector);

    selector.m_inputHandler->syncHoverCursorAt(kSelectionBodyPos);
    cursorManager.reapplyCursorForWidget(&selector);

    verifySelectionBodyCursor(selector.cursor());
}

void TestRegionSelectorStyleSync::testSelectionBodyHoverUsesEventPosWhenLiveCursorLags()
{
    RegionSelector selector;

    prepareSelectionTool(selector);
    selector.setGeometry(0, 0, 320, 240);

    const QPoint originalCursorPos = QCursor::pos();
    const QPoint laggedCursorPos = selector.mapToGlobal(QPoint(1, 1));
    QCursor::setPos(laggedCursorPos);
    if (QCursor::pos() != laggedCursorPos) {
        QSKIP("System cursor position could not be adjusted for live-cursor lag test.");
    }

    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, kSelectionBodyPos);

    verifySelectionBodyCursor(selector.cursor());

    QCursor::setPos(originalCursorPos);
}

// #531: the toolbar window never takes focus, so the selector routes Tab to it.
void TestRegionSelectorStyleSync::keyboardReachesVisibleRegionControls()
{
    auto& settings = AnnotationSettingsManager::instance();
    const int radius = settings.loadCornerRadius();
    const bool enabled = settings.loadCornerRadiusEnabled();
    const QSize ratio(settings.loadAspectRatioWidth(), settings.loadAspectRatioHeight());
    const auto restore = qScopeGuard([&] {
        settings.saveCornerRadius(radius);
        settings.saveCornerRadiusEnabled(enabled);
        settings.saveAspectRatio(ratio.width(), ratio.height());
    });
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.resize(900, 600);
    selector.m_initialRevealState = RegionSelector::InitialRevealState::Revealed;
    selector.m_selectionManager->setSelectionRect(QRect(40, 40, 640, 440));
    selector.show();
    selector.positionRegionControlPanel();
    QTRY_VERIFY(selector.m_regionControlPanel->isVisible());
    selector.m_qmlSubToolbar->hide();
    selector.m_qmlToolbar->show();
    auto* controls = selector.m_regionControlViewModel;
    controls->setRadiusEnabled(false);
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(selector.m_qmlToolbar->hasKeyboardFocus());
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(controls->radiusFocused());
    QVERIFY(!selector.m_qmlToolbar->hasKeyboardFocus());
    QTest::keyClick(&selector, Qt::Key_Space);
    QVERIFY(controls->isRadiusEnabled());
    const int before = controls->currentRadius();
    QTest::keyClick(&selector, Qt::Key_Up);
    QCOMPARE(controls->currentRadius(), qMin(controls->maxRadius(), before + 5));
    QTest::keyClick(&selector, Qt::Key_Right);
    QVERIFY(controls->ratioFocused());
    QTest::keyClick(&selector, Qt::Key_Return);
    QVERIFY(controls->isRatioLocked());
    QTest::keyClick(&selector, Qt::Key_Return);
    QVERIFY(!controls->isRatioLocked());
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(!controls->hasKeyboardFocus());
    QTest::keyClick(&selector, Qt::Key_Backtab, Qt::ShiftModifier);
    QVERIFY(controls->ratioFocused());
    QTest::keyClick(selector.windowHandle(), Qt::Key_Escape);
    QVERIFY(!controls->hasKeyboardFocus());
    QVERIFY(selector.isVisible());
    QTest::keyClick(&selector, Qt::Key_Backtab, Qt::ShiftModifier);
    selector.hideRegionControlPanel();
    QVERIFY(!controls->hasKeyboardFocus());
}

void TestRegionSelectorStyleSync::toolbarIsReachableByKeyboard()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false); // On the stack.
    selector.show();
    showToolbarForTool(selector, ToolId::Pencil);
    auto& toolbar = *selector.m_qmlToolbar;
    auto& sub = *selector.m_qmlSubToolbar;
    sub.showForTool(static_cast<int>(ToolId::Pencil));
    toolbar.show();
    QVERIFY(toolbar.isVisible() && sub.isVisible());
    auto* root = qobject_cast<QQuickView*>(toolbar.window())->rootObject();
    QVERIFY(root);
    const auto focused = [root] { return root->property("keyboardButton").toInt(); };
    const int none = root->property("noKeyboardButton").toInt();
    const int first = root->property("displayButtons").toList().constFirst().toMap().value("id").toInt();

    // Forward: palette, toolbar, out. Backward: the same stops in reverse.
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(sub.hasKeyboardFocus());
    QVERIFY(!toolbar.hasKeyboardFocus());
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(!sub.hasKeyboardFocus());
    QCOMPARE(focused(), first);
    auto* firstButton = findToolbarButton(root, static_cast<ToolId>(first));
    auto* copyButton = findToolbarButton(root, ToolId::Copy);
    QVERIFY(firstButton && firstButton->property("keyboardFocused").toBool());
    QVERIFY(copyButton && !copyButton->property("keyboardFocused").toBool());
    QTest::keyClick(&selector, Qt::Key_Backtab, Qt::ShiftModifier);
    QVERIFY(!toolbar.hasKeyboardFocus());
    QVERIFY(sub.hasKeyboardFocus());
    QTest::keyClick(&selector, Qt::Key_Escape);
    QVERIFY(!sub.hasKeyboardFocus());

    // From outside, Shift+Tab enters at the end. Arrows wrap; Tab leaves.
    QTest::keyClick(&selector, Qt::Key_Backtab, Qt::ShiftModifier);
    const int last = focused();
    QVERIFY(toolbar.hasKeyboardFocus() && last != first);
    QTest::keyClick(&selector, Qt::Key_Right);
    QCOMPARE(focused(), first);
    QTest::keyClick(&selector, Qt::Key_Left);
    QCOMPARE(focused(), last);
    QTest::keyClick(&selector, Qt::Key_Tab);
    QCOMPARE(focused(), none);

    // Enter activates the button instead of finishing the capture, and arrows
    // move between buttons instead of nudging the selection.
    QSignalSpy finished(&selector, &RegionSelector::regionSelected);
    QSignalSpy tools(selector.m_toolbarViewModel, &RegionToolbarViewModel::toolSelected);
    const QRect area = selector.m_selectionManager->selectionRect();
    QTest::keyClick(&selector, Qt::Key_Backtab, Qt::ShiftModifier);
    QTest::keyClick(&selector, Qt::Key_Right);
    QTest::keyClick(&selector, Qt::Key_Return);
    QCOMPARE(tools.size(), 1);
    QCOMPARE(tools.constFirst().constFirst().toInt(), first);
    QCOMPARE(finished.size(), 0);
    QCOMPARE(selector.m_selectionManager->selectionRect(), area);

    // Escape leaves the toolbar or the palette but keeps the capture open. Send
    // it to the window: the application-wide Escape handler sees it there first.
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    QVERIFY(toolbar.hasKeyboardFocus());
    QTest::keyClick(selector.windowHandle(), Qt::Key_Escape);
    QVERIFY(!toolbar.hasKeyboardFocus());
    QVERIFY(selector.isVisible());
    sub.showForTool(static_cast<int>(ToolId::Pencil));
    QTest::keyClick(&selector, Qt::Key_Tab);
    QVERIFY(sub.hasKeyboardFocus());
    QTest::keyClick(selector.windowHandle(), Qt::Key_Escape);
    QVERIFY(!sub.hasKeyboardFocus());
    QVERIFY(selector.isVisible());
    QCOMPARE(cancelled.size(), 0);
}

void TestRegionSelectorStyleSync::testSelectionCompletionShowsToolbarBeforeChromePaint()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for selection completion toolbar test.");
    }

    RegionSelector selector;
    initializeRevealed(selector, screen);

    const QPoint start(40, 40);
    const QPoint end(180, 150);
    RegionSelectorTestAccess::dispatchMousePress(selector, start);

    dispatchHeldMouseMove(selector, end);

    // Exercise the widget entry point as well as the input handler, including
    // the opt-in Windows release-to-toolbar timing start.
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             QPointF(end),
                             QPointF(selector.mapToGlobal(end)),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
#ifdef Q_OS_WIN
    const bool probeClick = qEnvironmentVariableIntValue("SNAPTRAY_PROBE_TOOLBAR_CLICK") > 0;
    QElapsedTimer releaseClock;
    if (probeClick) releaseClock.start();
#endif
    QApplication::sendEvent(&selector, &releaseEvent);

#ifdef Q_OS_WIN
    // The detached chrome/control-panel handoff still runs, but the toolbar
    // must already be visible without processing another paint event.
    QVERIFY(RegionSelectorTestAccess::selectionCompletionHandoffPending(selector));
#endif
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
#ifdef Q_OS_WIN
    auto* toolbar = qobject_cast<QQuickWindow*>(
        RegionSelectorTestAccess::toolbarWindow(selector));
    QVERIFY(toolbar);
    QSignalSpy frameSpy(toolbar, &QQuickWindow::frameSwapped);
    if (probeClick) {
        // Exercise the actual hit target without invoking the clipboard or closing the selector.
        auto* model = selector.m_toolbarViewModel;
        QVERIFY(QObject::disconnect(model, &RegionToolbarViewModel::copyClicked, &selector, nullptr));
        QSignalSpy copied(model, &RegionToolbarViewModel::copyClicked);
        // QTest::mouseClick drains events after delivery, which can include
        // the first swap. Timestamp the signal itself, before that drain.
        connect(model, &RegionToolbarViewModel::copyClicked, &selector, [&releaseClock] {
            qInfo() << "ReleaseToCopyMs" << releaseClock.nsecsElapsed() / 1e6;
        });
        auto* copy = findToolbarButton(toolbar->contentItem(), ToolId::Copy);
        QVERIFY(copy && copy->isVisible() && copy->isEnabled());
        QTest::mouseClick(toolbar, Qt::LeftButton, Qt::NoModifier,
                          copy->mapToScene(copy->boundingRect().center()).toPoint(), 0);
        QCOMPARE(copied.size(), 1);
    }
    QTRY_VERIFY(!frameSpy.isEmpty());
    QTRY_VERIFY(!RegionSelectorTestAccess::selectionCompletionHandoffPending(selector));
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
#endif
}

void TestRegionSelectorStyleSync::testSelectionCompletionPositionsToolbarBeforeChromePaint()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for selection completion toolbar placement test.");
    }

    RegionSelector selector;
    initializeRevealed(selector, screen);

    const QSize viewportSize = selector.size();
    if (viewportSize.width() < 360 || viewportSize.height() < 260) {
        QSKIP("Screen is too small for deterministic toolbar placement test.");
    }

    const int selectionWidth = qMin(260, viewportSize.width() - 80);
    const int selectionHeight = 100;
    const int left = qMax(40, (viewportSize.width() - selectionWidth) / 2);
    const int top = viewportSize.height() - selectionHeight - 40;
    const QPoint start(left, top);
    const QPoint end(left + selectionWidth, top + selectionHeight);

    RegionSelectorTestAccess::dispatchMousePress(selector, start);
    dispatchHeldMouseMove(selector, end);
    RegionSelectorTestAccess::dispatchMouseRelease(selector, end);

#ifdef Q_OS_WIN
    QVERIFY(RegionSelectorTestAccess::selectionCompletionHandoffPending(selector));
#endif
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
    const QRect toolbarGeometry = RegionSelectorTestAccess::toolbarGeometry(selector);
    QVERIFY(toolbarGeometry.isValid());
    QVERIFY(!toolbarGeometry.isEmpty());

    const QRect selectionRect = RegionSelectorTestAccess::selectionRect(selector);
    QFont labelFont;
    labelFont.setPointSize(12);
    labelFont.setBold(true);
    const QString dimensions = SelectionDimensionLabel::widgetLabel(
        selectionRect,
        RegionSelectorTestAccess::devicePixelRatio(selector));
    const QRect dimensionRect = SelectionDimensionLabel::selectionPanelLayout(
        selectionRect,
        dimensions,
        labelFont,
        viewportSize,
        SelectionDimensionLabel::controlAnchorSize(false)).panelRect;
    QVERIFY(dimensionRect.isValid());
    QVERIFY(!dimensionRect.isEmpty());

    const QPoint expectedLocalTopLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarGeometry.size(),
        QRect(QPoint(), viewportSize),
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        dimensionRect);

    QCOMPARE(toolbarGeometry.topLeft(), selector.mapToGlobal(expectedLocalTopLeft));
#ifdef Q_OS_WIN
    QTRY_VERIFY(!RegionSelectorTestAccess::selectionCompletionHandoffPending(selector));
    QCoreApplication::processEvents();
    QCOMPARE(RegionSelectorTestAccess::toolbarGeometry(selector), toolbarGeometry);
    QVERIFY(RegionSelectorTestAccess::toolbarVisible(selector));
#endif
}

void TestRegionSelectorStyleSync::testHiddenControlsDoNotSendMouseMovesDuringDrag()
{
    struct MoveCounter : QObject {
        int moves = 0;
        bool eventFilter(QObject*, QEvent* event) override
        {
            if (event->type() == QEvent::MouseMove) ++moves;
            return false;
        }
    } counter;

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.setAttribute(Qt::WA_DontShowOnScreen);
    initializeRevealed(selector, QGuiApplication::primaryScreen());
    selector.move(QCursor::pos() - selector.rect().center());
    selector.show();
    selector.m_selectionManager->startSelection(QPoint(20, 20));
    selector.m_selectionManager->updateSelection(QPoint(100, 100));
    QVERIFY(!selector.m_qmlToolbar->isVisible());
    QVERIFY(!selector.m_regionControlPanel->isVisible());
    selector.installEventFilter(&counter);

    // A drag paint hides both controls. A queued cursor restore would
    // synthesize a move at the stationary pointer and invalidate the border.
    selector.hideSelectionFloatingUi(false);
    QCoreApplication::sendPostedEvents(selector.m_qmlToolbar.get(), QEvent::MetaCall);
    QCoreApplication::sendPostedEvents(selector.m_regionControlPanel.get(), QEvent::MetaCall);
    QCOMPARE(counter.moves, 0);
}

void TestRegionSelectorStyleSync::testSelectionDragUsesArrowCursor()
{
    RegionSelector selector;

    prepareSelectionTool(selector);

    RegionSelectorTestAccess::dispatchMousePress(selector, kSelectionBodyPos);

    verifySelectionBodyCursor(selector.cursor());

    RegionSelectorTestAccess::dispatchMouseRelease(selector, kSelectionBodyPos);
}

// A monitor below or beside the capture screen let the pointer leave it at the
// shared edge, so a drag could not follow that edge to the corner.
void TestRegionSelectorStyleSync::selectionDragKeepsPointerOnCaptureScreen_data()
{
    QTest::addColumn<QString>("gesture");
    QTest::addColumn<QString>("end");
    for (const char* gesture : {"select", "resize", "move"}) {
        for (const char* end : {"release", "clear", "close"}) {
            QTest::addRow("%s-%s", gesture, end) << QString(gesture) << QString(end);
        }
    }
}

void TestRegionSelectorStyleSync::selectionDragKeepsPointerOnCaptureScreen()
{
    QFETCH(QString, gesture);
    QFETCH(QString, end);
    QList<QScreen*> clips;
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    initializeWithSolidCapture(selector, QGuiApplication::primaryScreen(), Qt::white);
    selector.m_cursorConfinement = std::make_unique<SnapTray::CursorConfinement>(
        [&clips](QScreen* screen) { clips.append(screen); return screen != nullptr; });

    auto* selection = selector.m_selectionManager;
    if (gesture == "select") {
        selection->startSelection(QPoint(40, 40));
    } else {
        selection->setSelectionRect(kSelectionRect);
        QVERIFY(clips.isEmpty());
        if (gesture == "resize")
            selection->startResize(kSelectionRect.bottomRight(), SelectionStateManager::ResizeHandle::BottomRight);
        else
            selection->startMove(kSelectionRect.center());
    }
    QCOMPARE(clips, QList<QScreen*>{selector.m_currentScreen.data()});

    if (end == "release") {
        if (gesture == "select") {
            selection->updateSelection(QPoint(140, 120));
            selection->finishSelection();
        } else if (gesture == "resize") {
            selection->finishResize();
        } else {
            selection->finishMove();
        }
        QVERIFY(selection->isComplete());
    } else if (end == "clear") {
        selection->clearSelection();
    } else {
        selector.close();
    }
    QCOMPARE(clips.size(), 2);
    QCOMPARE(clips.last(), nullptr);
}

void TestRegionSelectorStyleSync::confinedResizeReachesScreenEdge_data()
{
    QTest::addColumn<QPoint>("press");
    QTest::addColumn<QPoint>("release");
    QTest::addColumn<bool>("confined");
    QTest::addColumn<QRect>("expected");
    const QPoint right(kSelectionRect.right() + 4, kSelectionRect.center().y());
    const QPoint end(319, right.y());
    QTest::newRow("right") << right << end << true << QRect(40, 40, 280, 120);
    QTest::newRow("rounded-past-edge") << right << QPoint(320, right.y()) << true << QRect(40, 40, 280, 120);
    QTest::newRow("interior") << right << QPoint(318, right.y()) << true << QRect(40, 40, 275, 120);
    QTest::newRow("failed-clip") << right << end << false << QRect(40, 40, 276, 120);
    QTest::newRow("top-left") << QPoint(36, 37) << QPoint(0, 0) << true << QRect(0, 0, 200, 160);
    QTest::newRow("bottom-right") << QPoint(203, 162) << QPoint(319, 239) << true << QRect(40, 40, 280, 200);
    QTest::newRow("flip-centered") << QPoint(199, 99) << QPoint(0, 99) << true << QRect(0, 40, 40, 120);
    QTest::newRow("flip-unconfined") << QPoint(199, 99) << QPoint(0, 99) << false << QRect(1, 40, 39, 120);
    QTest::newRow("flip-right-to-left") << QPoint(195, 99) << QPoint(0, 99) << true << QRect(0, 40, 40, 120);
    QTest::newRow("flip-both") << QPoint(44, 43) << QPoint(319, 239) << true << QRect(200, 160, 120, 80);
    QTest::newRow("flip-interior") << QPoint(195, 99) << QPoint(1, 99) << true << QRect(6, 40, 34, 120);
    QTest::newRow("one-axis") << QPoint(203, 162) << QPoint(319, 200) << true << QRect(40, 40, 280, 158);
}

void TestRegionSelectorStyleSync::confinedResizeReachesScreenEdge()
{
    QFETCH(QPoint, press);
    QFETCH(QPoint, release);
    QFETCH(bool, confined);
    QFETCH(QRect, expected);
    RegionSelector selector;
    initializeWithSolidCapture(selector, QGuiApplication::primaryScreen(), Qt::white);
    prepareSelectionTool(selector);
    auto* selection = selector.m_selectionManager;
    selection->setBounds(QRect(0, 0, 320, 240));
    selector.m_cursorConfinement = std::make_unique<SnapTray::CursorConfinement>(
        [confined](QScreen* screen) { return screen && confined; });
    RegionSelectorTestAccess::dispatchMousePress(selector, press);
    QVERIFY(selection->isResizing());
    RegionSelectorTestAccess::dispatchMouseMove(selector, release);
    QCOMPARE(selection->selectionRect(), expected);
    RegionSelectorTestAccess::dispatchMouseRelease(selector, release);
    QVERIFY(selection->isComplete());
    QCOMPARE(selection->selectionRect(), expected);
}

void TestRegionSelectorStyleSync::confinedMoveFromToolbarGap()
{
    RegionSelector selector;
    initializeWithSolidCapture(selector, QGuiApplication::primaryScreen(), Qt::white);
    prepareSelectionTool(selector);
    auto* selection = selector.m_selectionManager;
    selection->setBounds(QRect(0, 0, 320, 240));
    selector.m_cursorConfinement = std::make_unique<SnapTray::CursorConfinement>(
        [](QScreen* screen) { return screen != nullptr; });
    const QPoint gap(80, kSelectionRect.bottom() + 4);
    selector.m_inputHandler->setSelectionMoveExtensionProvider(
        [gap](const QPoint& pos) { return pos == gap; });
    RegionSelectorTestAccess::dispatchMousePress(selector, gap);
    QVERIFY(selection->isMoving());
    RegionSelectorTestAccess::dispatchMouseRelease(selector, QPoint(gap.x(), 239));
    QCOMPARE(selection->selectionRect(), QRect(40, 120, 160, 120));
}

void TestRegionSelectorStyleSync::cursorConfinementCleanup()
{
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    int releases = 0;
    {
        SnapTray::CursorConfinement failed([&](QScreen* target) {
            if (!target) ++releases;
            return false;
        });
        failed.confineTo(screen);
    }
    QCOMPARE(releases, 0);
    {
        SnapTray::CursorConfinement clip([&](QScreen* target) {
            // The first release fails, leaving the cursor confined.
            return target || ++releases == 1;
        });
        clip.confineTo(screen);
        clip.release();
        QCOMPARE(releases, 1);
    }
    QCOMPARE(releases, 2);
}

void TestRegionSelectorStyleSync::testReleaseOverFloatingUiFinishesSelectionDrag()
{
    RegionSelector selector;
    const QRect toolbarGeometry = showToolbarForTool(selector, ToolId::Selection);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar is unavailable on this platform.");
    }

    RegionSelectorTestAccess::dispatchMousePress(selector, kSelectionBodyPos);
    QVERIFY(selector.m_selectionManager->isMoving());

    // Selection dragging normally suppresses its toolbar. Re-show it to exercise
    // the release path where a captured mouse-up lands on a floating surface.
    selector.m_qmlToolbar->show();
    QCoreApplication::processEvents();
    const QPoint releaseGlobalPos = selector.m_qmlToolbar->geometry().center();
    QVERIFY(selector.isGlobalPosOverFloatingUi(releaseGlobalPos));
    const QPoint releaseLocalPos = selector.mapFromGlobal(releaseGlobalPos);
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             QPointF(releaseLocalPos),
                             QPointF(releaseLocalPos),
                             QPointF(releaseGlobalPos),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.mouseReleaseEvent(&releaseEvent);

    QVERIFY(selector.m_selectionManager->isComplete());
    QCOMPARE(CursorManager::instance().dragStateForWidget(&selector), DragState::None);
}

void TestRegionSelectorStyleSync::testReleaseOverFloatingUiFinishesDrawingDrag()
{
    RegionSelector selector;
    const QRect toolbarGeometry = showToolbarForTool(selector, ToolId::Shape);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar is unavailable on this platform.");
    }

    RegionSelectorTestAccess::dispatchMousePress(selector, kSelectionBodyPos);
    QVERIFY(selector.m_inputState.isDrawing);

    const QPoint releaseGlobalPos = toolbarGeometry.center();
    QVERIFY(selector.isGlobalPosOverFloatingUi(releaseGlobalPos));
    const QPoint releaseLocalPos = selector.mapFromGlobal(releaseGlobalPos);
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             QPointF(releaseLocalPos),
                             QPointF(releaseLocalPos),
                             QPointF(releaseGlobalPos),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.mouseReleaseEvent(&releaseEvent);

    QCOMPARE(selector.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QVERIFY(!selector.m_inputState.isDrawing);
    QVERIFY(!selector.m_toolManager->isDrawing());
}

void TestRegionSelectorStyleSync::testReleaseOverFloatingUiCancelsSingleClickAnnotation_data()
{
    QTest::addColumn<int>("toolId");

    QTest::newRow("step-badge") << static_cast<int>(ToolId::StepBadge);
    QTest::newRow("emoji-sticker") << static_cast<int>(ToolId::EmojiSticker);
}

void TestRegionSelectorStyleSync::testReleaseOverFloatingUiCancelsSingleClickAnnotation()
{
    QFETCH(int, toolId);
    const ToolId tool = static_cast<ToolId>(toolId);

    RegionSelector selector;
    const QRect toolbarGeometry = showToolbarForTool(selector, tool);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar is unavailable on this platform.");
    }

    QSignalSpy drawingStateSpy(
        selector.m_inputHandler, &RegionInputHandler::drawingStateChanged);
    RegionSelectorTestAccess::dispatchMousePress(selector, kSelectionBodyPos);
    QVERIFY(selector.m_inputState.isDrawing);
    QCOMPARE(selector.m_annotationLayer->itemCount(), static_cast<size_t>(0));

    const QPoint releaseGlobalPos = toolbarGeometry.center();
    QVERIFY(selector.isGlobalPosOverFloatingUi(releaseGlobalPos));
    const QPoint releaseLocalPos = selector.mapFromGlobal(releaseGlobalPos);
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             QPointF(releaseLocalPos),
                             QPointF(releaseLocalPos),
                             QPointF(releaseGlobalPos),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.mouseReleaseEvent(&releaseEvent);

    QCOMPARE(selector.m_annotationLayer->itemCount(), static_cast<size_t>(0));
    QVERIFY(!selector.m_inputState.isDrawing);
    QVERIFY(!selector.m_toolManager->isDrawing());
    QCOMPARE(drawingStateSpy.count(), 2);
    QCOMPARE(drawingStateSpy.at(0).at(0).toBool(), true);
    QCOMPARE(drawingStateSpy.at(1).at(0).toBool(), false);

    // Cancelling the captured release must leave the tool ready for the next
    // ordinary canvas click.
    RegionSelectorTestAccess::dispatchMousePress(selector, kSelectionBodyPos);
    RegionSelectorTestAccess::dispatchMouseRelease(selector, kSelectionBodyPos);

    QCOMPARE(selector.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QVERIFY(!selector.m_inputState.isDrawing);
}

void TestRegionSelectorStyleSync::testOverlayRequestRestoreReturnsArrowToolCursor()
{
    RegionSelector selector;
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Arrow);
    selector.restoreRegionCursorAt(kSelectionBodyPos);

    QCOMPARE(selector.cursor().shape(), Qt::CrossCursor);

    authority.submitWidgetRequest(
        &selector, QStringLiteral("floating.overlay.test"), CursorRequestSource::Overlay,
        CursorStyleSpec::fromShape(Qt::ArrowCursor));
    cursorManager.reapplyCursorForWidget(&selector);
    QCOMPARE(selector.cursor().shape(), Qt::ArrowCursor);

    authority.clearWidgetRequest(&selector, QStringLiteral("floating.overlay.test"));
    selector.restoreRegionCursorAt(kSelectionBodyPos);
    QCOMPARE(selector.cursor().shape(), Qt::CrossCursor);
}

void TestRegionSelectorStyleSync::testSuggestionKeepsToolbarPosition()
{
    RegionSelector selector;
    const QRect before = showToolbarForTool(selector, ToolId::Selection);
    auto* window = qobject_cast<QQuickWindow*>(RegionSelectorTestAccess::toolbarWindow(selector));
    QVERIFY(window);
    const int id = static_cast<int>(ToolId::QRCode);
    const QString name = QStringLiteral("suggestionDot_%1").arg(id);
    std::function<QQuickItem*(QQuickItem*)> find = [&](QQuickItem* item) -> QQuickItem* {
        if (item->objectName() == name) return item;
        for (auto* child : item->childItems())
            if (auto* match = find(child)) return match;
        return nullptr;
    };
    auto* dot = find(window->contentItem());
    if (!dot) QSKIP("QR action is in the overflow menu on narrow displays");
    QVERIFY(!dot->isVisible());
    const QPointF center = dot->parentItem()->mapToScene(dot->parentItem()->boundingRect().center());
    QSignalSpy opened(selector.m_toolbarViewModel, &ToolbarViewModelBase::suggestionsRequested);
    selector.m_toolbarViewModel->setSuggestedTools({id});
    QTRY_VERIFY(dot->isVisible());
    QCOMPARE(RegionSelectorTestAccess::toolbarGeometry(selector), before);
    QCOMPARE(dot->parentItem()->mapToScene(dot->parentItem()->boundingRect().center()), center);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, center.toPoint());
    QTRY_COMPARE(opened.size(), 1);
}

void TestRegionSelectorStyleSync::testFloatingToolbarWindowOwnsArrowCursor()
{
    RegionSelector selector;
    auto& authority = CursorAuthority::instance();

    const QRect toolbarGeometry = showToolbarForTool(selector, ToolId::Arrow);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar did not produce a valid geometry in this environment.");
    }

    QWindow* toolbarWindow = RegionSelectorTestAccess::toolbarWindow(selector);
    if (!toolbarWindow) {
        QSKIP("Floating toolbar window did not initialize in this environment.");
    }

    const QPoint originalCursorPos = QCursor::pos();
    const QPoint toolbarPos = toolbarGeometry.center();
    QCursor::setPos(toolbarPos);
    if (QCursor::pos() != toolbarPos) {
        QSKIP("System cursor position could not be adjusted for toolbar hover test.");
    }

    RegionSelectorTestAccess::dispatchWindowEnter(toolbarWindow, toolbarPos);

    QCOMPARE(authority.resolvedStyleForWindow(toolbarWindow).styleId, CursorStyleId::Arrow);
    QCOMPARE(selector.cursor().shape(), Qt::CrossCursor);
    QVERIFY(authority.resolvedOwner(authority.surfaceIdForWidget(&selector)) !=
            QStringLiteral("floating.overlay.toolbar"));

    QCursor::setPos(originalCursorPos);
}

// Moves the system cursor onto the toolbar and back over the selection body.
// Returns why the environment cannot run this, or an empty string.
QString TestRegionSelectorStyleSync::moveCursorFromToolbarToSelection(RegionSelector& selector, ToolId tool)
{
    const QRect toolbarGeometry = showToolbarForTool(selector, tool);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        return QStringLiteral("Floating toolbar did not produce a valid geometry in this environment.");
    }

    QWindow* toolbarWindow = RegionSelectorTestAccess::toolbarWindow(selector);
    if (!toolbarWindow) {
        return QStringLiteral("Floating toolbar window did not initialize in this environment.");
    }

    const QPoint originalCursorPos = QCursor::pos();
    const QPoint toolbarPos = toolbarGeometry.center();
    const QPoint selectionBodyGlobal = selector.mapToGlobal(kSelectionBodyPos);

    QCursor::setPos(toolbarPos);
    if (QCursor::pos() != toolbarPos) {
        return QStringLiteral("System cursor position could not be adjusted for toolbar hover.");
    }

    RegionSelectorTestAccess::dispatchWindowEnter(toolbarWindow, toolbarPos);

    QCursor::setPos(selectionBodyGlobal);
    if (QCursor::pos() != selectionBodyGlobal) {
        QCursor::setPos(originalCursorPos);
        return QStringLiteral("System cursor position could not be adjusted for selection restore.");
    }

    QEvent leaveEvent(QEvent::Leave);
    QCoreApplication::sendEvent(toolbarWindow, &leaveEvent);
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, kSelectionBodyPos);
    CursorManager::instance().reapplyCursorForWidget(&selector);
    return {};
}

void TestRegionSelectorStyleSync::testToolbarLeaveRestoresArrowToolCrossCursor()
{
    RegionSelector selector;
    const QPoint originalCursorPos = QCursor::pos();
    const QString skipReason = moveCursorFromToolbarToSelection(selector, ToolId::Arrow);
    if (!skipReason.isEmpty()) {
        QSKIP(qPrintable(skipReason));
    }

    QTRY_COMPARE(selector.cursor().shape(), Qt::CrossCursor);
    QCursor::setPos(originalCursorPos);
}

void TestRegionSelectorStyleSync::testToolbarLeaveRestoresSelectionBodyCursor()
{
    RegionSelector selector;
    const QPoint originalCursorPos = QCursor::pos();
    const QString skipReason = moveCursorFromToolbarToSelection(selector, ToolId::Selection);
    if (!skipReason.isEmpty()) {
        QSKIP(qPrintable(skipReason));
    }

    QTRY_VERIFY(isSelectionBodyCursor(selector.cursor()));
    QCursor::setPos(originalCursorPos);
}

void TestRegionSelectorStyleSync::testArrowControlReleaseRestoresSelectionBodyCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

    prepareSelectionTool(selector);
    addSelectedCurvedArrow(selector);

    RegionSelectorTestAccess::dispatchMousePress(selector, kArrowControlHandlePos);
    QCOMPARE(selector.cursor().shape(), Qt::PointingHandCursor);

    dispatchHeldMouseMove(selector, kArrowDraggedControlPos);

    auto* arrow = dynamic_cast<ArrowAnnotation*>(selector.m_annotationLayer->selectedItem());
    QVERIFY(arrow);
    const QPointF draggedControl = arrow->controlPoint();

    RegionSelectorTestAccess::dispatchMouseRelease(selector, kSelectionBodyPos);
    cursorManager.reapplyCursorForWidget(&selector);

    QCOMPARE(arrow->controlPoint(), draggedControl);
    verifySelectionBodyCursor(selector.cursor());
}

void TestRegionSelectorStyleSync::testRestoreRegionCursorAfterArrowControlHoverReturnsSelectionBodyCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

    prepareSelectionTool(selector);
    addSelectedCurvedArrow(selector);

    selector.m_inputHandler->syncHoverCursorAt(kArrowControlHandlePos);
    cursorManager.reapplyCursorForWidget(&selector);
    QCOMPARE(selector.cursor().shape(), Qt::PointingHandCursor);

    selector.restoreRegionCursorAt(kSelectionBodyPos);
    verifySelectionBodyCursor(selector.cursor());
}

void TestRegionSelectorStyleSync::testPopupRestoreReturnsSelectionBodyCursor()
{
    RegionSelector selector;
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    prepareSelectionTool(selector);
    selector.restoreRegionCursorAt(kSelectionBodyPos);

    verifySelectionBodyCursor(selector.cursor());

    authority.submitWidgetRequest(
        &selector, QStringLiteral("floating.popup"), CursorRequestSource::Popup,
        CursorStyleSpec::fromShape(Qt::ArrowCursor));
    cursorManager.reapplyCursorForWidget(&selector);
    QCOMPARE(selector.cursor().shape(), Qt::ArrowCursor);

    authority.clearWidgetRequest(&selector, QStringLiteral("floating.popup"));
    selector.restoreRegionCursorAt(kSelectionBodyPos);
    verifySelectionBodyCursor(selector.cursor());
}

void TestRegionSelectorStyleSync::testPopupRestoreReturnsMosaicCursor()
{
    RegionSelector selector;
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    selector.m_toolManager->setCurrentTool(ToolId::Mosaic);
    selector.m_toolManager->setWidth(18);
    cursorManager.updateToolCursorForWidget(&selector);
    cursorManager.reapplyCursorForWidget(&selector);

    const QCursor toolCursor = selector.cursor();
    QVERIFY(!toolCursor.pixmap().isNull());

    authority.submitWidgetRequest(
        &selector, QStringLiteral("floating.popup"), CursorRequestSource::Popup,
        CursorStyleSpec::fromShape(Qt::ArrowCursor));
    cursorManager.reapplyCursorForWidget(&selector);
    QCOMPARE(selector.cursor().shape(), Qt::ArrowCursor);

    authority.clearWidgetRequest(&selector, QStringLiteral("floating.popup"));
    cursorManager.reapplyCursorForWidget(&selector);

    const QCursor restoredCursor = selector.cursor();
    QVERIFY(!restoredCursor.pixmap().isNull());
    QCOMPARE(restoredCursor.shape(), Qt::BitmapCursor);
    QCOMPARE(restoredCursor.hotSpot(), toolCursor.hotSpot());
    QCOMPARE(restoredCursor.pixmap().deviceIndependentSize(),
             toolCursor.pixmap().deviceIndependentSize());
}

void TestRegionSelectorStyleSync::testMosaicWidthChangeImmediatelyUpdatesCursor()
{
    ScopedWidthSettings restoreSettings;
    auto& settings = AnnotationSettingsManager::instance();
    settings.saveWidthForTool(ToolId::Pencil, 7);
    settings.saveWidthForTool(ToolId::Mosaic, 18);

    RegionSelector selector;
    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Mosaic);

    constexpr int cursorPadding = 4;
    const QList<int> presetWidths{10, 18, 30};
    for (const int width : presetWidths) {
        selector.onLineWidthChanged(width);

        QCOMPARE(selector.m_inputState.annotationWidth, width);
        QCOMPARE(selector.m_toolManager->width(), width);
        QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), width);
        QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 7);

        const QCursor cursor = selector.cursor();
        QVERIFY(!cursor.pixmap().isNull());
        QCOMPARE(cursor.shape(), Qt::BitmapCursor);

        const int brushFootprint = width * 2;
        const int expectedLogicalExtent = brushFootprint + (cursorPadding * 2);
        const qreal cursorDpr = cursor.pixmap().devicePixelRatio();
        const qreal expectedDeviceIndependentExtent =
            qCeil(expectedLogicalExtent * cursorDpr) / cursorDpr;
        const QSizeF expectedCursorSize(expectedDeviceIndependentExtent,
                                        expectedDeviceIndependentExtent);
        QCOMPARE(cursor.pixmap().deviceIndependentSize(), expectedCursorSize);
        QCOMPARE(cursor.hotSpot(),
                 QPoint(expectedLogicalExtent / 2,
                        expectedLogicalExtent / 2));
    }

    selector.m_toolManager->setCurrentTool(ToolId::Pencil);
    QCOMPARE(selector.m_toolManager->width(), 7);
}

void TestRegionSelectorStyleSync::testInitializeForScreen_DisabledMagnifierPreventsVisibility()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector magnifier setting test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setMagnifierEnabled(false);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::red);

    QVERIFY(!selector.shouldShowMagnifier());
    QCOMPARE(selector.m_magnifierEnabled, false);

    settings.setMagnifierEnabled(true);
}

void TestRegionSelectorStyleSync::testInitializeForScreen_BeaverStyleDisablesMagnifierMode()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector cursor companion setting test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::darkYellow);

    QCOMPARE(
        selector.m_cursorCompanionStyle,
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver);
    QCOMPARE(selector.m_magnifierEnabled, false);
    QVERIFY(!selector.shouldShowMagnifier());

    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);
}

void TestRegionSelectorStyleSync::testInitializeForScreen_BeaverStyleSkipsMagnifierPrewarm()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector cursor companion setting test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::cyan);

    QCOMPARE(selector.m_cursorCompanionStyle,
             RegionCaptureSettingsManager::CursorCompanionStyle::Beaver);
    QCOMPARE(selector.m_magnifierPanel->currentColor(), QColor());

    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);
}

void TestRegionSelectorStyleSync::testInitializeForScreen_MagnifierStylePrewarmsCache()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector cursor companion setting test.");
    }

    const QPoint originalCursorPos = QCursor::pos();
    const QPoint cursorPos = screen->geometry().topLeft() + QPoint(100, 100);
    QCursor::setPos(cursorPos);
    QCoreApplication::processEvents();
    if (QCursor::pos() != cursorPos) {
        QCursor::setPos(originalCursorPos);
        QSKIP("System cursor position could not be adjusted for magnifier prewarm test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::magenta);

    QCOMPARE(selector.m_cursorCompanionStyle,
             RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);
    QCursor::setPos(originalCursorPos);
    QCOMPARE(selector.m_magnifierPanel->currentColor(), QColor(Qt::magenta));
}

void TestRegionSelectorStyleSync::testLiveTextSelection()
{
    RegionSelector selector;
    const QRect area(20, 30, 200, 100);
    prepareLiveTextSelector(selector, area);
    if (QTest::currentTestFailed()) return;
    const auto before = selector.capturePlainSelectionPixmap().toImage();
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::LiveText));
    auto* overlay = selector.findChild<LiveTextOverlay*>();
    QVERIFY(overlay && overlay->isVisible());
    QCOMPARE(overlay->geometry(), area);
    QTest::mouseClick(overlay, Qt::LeftButton, {}, {50, 20});
    QCOMPARE(overlay->selectedText(), QStringLiteral("price"));
    QCOMPARE(selector.capturePlainSelectionPixmap().toImage(), before);
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(!overlay->isVisible());
    QVERIFY(selector.isVisible());
    QCOMPARE(selector.m_selectionManager->selectionRect(), area);
}

void TestRegionSelectorStyleSync::prepareLiveTextSelector(RegionSelector& selector, const QRect& area)
{
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QPixmap image(screen->size() * screen->devicePixelRatio());
    image.setDevicePixelRatio(screen->devicePixelRatio());
    image.fill(Qt::white);
    selector.initializeForScreen(screen, image);
    selector.show();
    selector.m_selectionManager->setFromDetectedWindow(area);
    selector.m_ocrRunnerOverride = [](const QPixmap&, const auto& done) {
        done({true, "price", {}, {{"price", {0.1, 0.1, 0.4, 0.4}}}});
    };
    selector.m_toolbarViewModel->setOCRAvailable(true);
}

LiveTextOverlay* TestRegionSelectorStyleSync::startLiveText(RegionSelector& selector)
{
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::LiveText));
    // A dismissed overlay stays a hidden child until its deferred delete runs.
    const auto overlays = selector.findChildren<LiveTextOverlay*>();
    const auto visible = std::find_if(overlays.begin(), overlays.end(),
        [](const LiveTextOverlay* overlay) { return overlay->isVisible(); });
    return visible == overlays.end() ? nullptr : *visible;
}

void TestRegionSelectorStyleSync::testLiveTextReturnsToPreviousTool()
{
    RegionSelector selector;
    prepareLiveTextSelector(selector, QRect(20, 30, 200, 100));
    if (QTest::currentTestFailed()) return;
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Arrow));
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Arrow);
    QPointer<LiveTextOverlay> overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Arrow);

    // The highlight moved to Live Text, so clicking Arrow means "back to
    // Arrow", not "toggle Arrow off".
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Arrow));
    QVERIFY(!overlay || !overlay->isVisible());
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Arrow);
    QCOMPARE(selector.m_toolManager->currentTool(), ToolId::Arrow);
    QCOMPARE(selector.m_toolbarViewModel->activeTool(), int(ToolId::Arrow));

    // A different tool still switches normally.
    overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    selector.m_toolbarViewModel->handleButtonClicked(int(ToolId::Pencil));
    QVERIFY(!overlay || !overlay->isVisible());
    QCOMPARE(selector.m_inputState.currentTool, ToolId::Pencil);
}

void TestRegionSelectorStyleSync::testLiveTextOutsideClickKeepsSelection()
{
    RegionSelector selector;
    const QRect area(20, 30, 200, 100);
    prepareLiveTextSelector(selector, area);
    if (QTest::currentTestFailed()) return;
    QPointer<LiveTextOverlay> overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    const QPoint outside = area.bottomRight() + QPoint(80, 60);
    QVERIFY(selector.rect().contains(outside));

    // The click only leaves text selection; it must not move an edge.
    QTest::mouseClick(&selector, Qt::LeftButton, {}, outside);
    QVERIFY(!overlay || !overlay->isVisible());
    QCOMPARE(selector.m_selectionManager->selectionRect(), area);
    QVERIFY(selector.m_annotationLayer->isEmpty());
    QVERIFY(selector.isVisible());
}

void TestRegionSelectorStyleSync::testLiveTextProtectsAnnotations()
{
    RegionSelector selector;
    prepareLiveTextSelector(selector, QRect(20, 30, 200, 100));
    if (QTest::currentTestFailed()) return;
    auto* layer = selector.m_annotationLayer;
    for (int x : {60, 120})
        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(x, 60), QPoint(x + 30, 90), Qt::red, 3));
    layer->setSelectedIndex(0);
    QPointer<LiveTextOverlay> overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    QTest::mouseClick(overlay, Qt::LeftButton, {}, {50, 20});
    const auto revision = layer->revision();
    QTest::keyClick(overlay, Qt::Key_Delete);
    QCOMPARE(layer->revision(), revision);
    QTest::keyClick(&selector, Qt::Key_BracketRight, Qt::ControlModifier);
    QTest::keySequence(overlay, QKeySequence::Undo);
    QCOMPARE(layer->revision(), revision);
    QCOMPARE(overlay->selectedText(), QStringLiteral("price"));
    QTest::keyClick(overlay, Qt::Key_Escape);

    layer->selectAll();
    const auto bounds = layer->selectionBoundingRect();
    overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    QTest::keyClick(&selector, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(layer->selectionBoundingRect(), bounds);
    QTest::keyClick(overlay, Qt::Key_Backspace);
    QCOMPARE(layer->selectionCount(), 2);
    QTest::keyClick(overlay, Qt::Key_Escape);
    QTest::keyClick(&selector, Qt::Key_Backspace);
    QVERIFY(layer->isEmpty());
}

void TestRegionSelectorStyleSync::testLiveTextHostKeysCopyAndExit()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    RegionSelector selector;
    const QRect area(20, 30, 200, 100);
    prepareLiveTextSelector(selector, area);
    if (QTest::currentTestFailed()) return;
    QPointer<LiveTextOverlay> overlay = startLiveText(selector);
    QVERIFY(overlay && overlay->isVisible());
    QTest::mouseClick(overlay, Qt::LeftButton, {}, {50, 20});
    QCOMPARE(overlay->selectedText(), QStringLiteral("price"));
    QApplication::clipboard()->setText(QStringLiteral("before"));

    // Keys addressed to the capture itself would copy the image and close
    // it. While text is selected they belong to the selection.
    QTest::keySequence(&selector, QKeySequence::Copy);
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("price"));
    QVERIFY(selector.isVisible());
    QVERIFY(overlay && overlay->isVisible());

    QTest::keyClick(&selector, Qt::Key_Escape);
    QVERIFY(!overlay || !overlay->isVisible());
    QVERIFY(selector.isVisible());
    QCOMPARE(selector.m_selectionManager->selectionRect(), area);
}

void TestRegionSelectorStyleSync::testRecognitionUsesVisiblePixels()
{
    RegionSelector selector;
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QPixmap image(screen->size() * screen->devicePixelRatio());
    image.setDevicePixelRatio(screen->devicePixelRatio());
    image.fill(Qt::white);
    selector.initializeForScreen(screen, image);
    selector.m_selectionManager->setFromDetectedWindow(QRect(20, 20, 100, 100));
    QList<QColor> samples;
    RegionSelector::OCRCompletion finish;
    selector.m_ocrRunnerOverride = [&](const QPixmap& pixels, const auto& done) {
        samples.append(pixels.toImage().pixelColor(pixels.rect().center()));
        finish = done;
    };
    selector.m_recognition->requestText({});
    auto original = finish;
    addFilledRect(*selector.m_annotationLayer, QRect(40, 40, 60, 60), Qt::black, 1);
    selector.m_recognition->requestText({});
    original({true, "hidden"});
    QVERIFY(selector.m_recognition->suggestions().isEmpty());
    QCOMPARE(samples.size(), 2);
    QCOMPARE(samples.first(), QColor(Qt::white));
    QCOMPARE(samples.last(), QColor(Qt::black));
    finish({true, "visible"});
    QCOMPARE(selector.m_recognition->suggestions().size(), 1);
    selector.m_annotationLayer->undo();
    QVERIFY(selector.m_recognition->suggestions().isEmpty());
}

void TestRegionSelectorStyleSync::testCopySamplesLatestPointBeforePaint()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    RegionSelector selector;
    selector.m_magnifierEnabled = true;
    selector.m_magnifierPanel->setShowHexColor(false);
    QImage image(100, 100, QImage::Format_RGB32);
    image.fill(Qt::blue);
    image.setPixelColor(51, 50, Qt::red);
    selector.m_backgroundPixmap = QPixmap::fromImage(image);
    selector.m_magnifierPanel->preWarmCache(QPoint(50, 50), selector.m_backgroundPixmap);
    QCOMPARE(selector.m_magnifierPanel->currentColor(), QColor(Qt::blue));

    selector.m_inputState.currentPoint = QPoint(51, 50);
    QKeyEvent copyEvent(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    selector.keyPressEvent(&copyEvent);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("rgb(255, 0, 0)"));
}

void TestRegionSelectorStyleSync::verifyColorShortcutsIgnored(RegionSelector& selector)
{
    selector.m_magnifierPanel->setShowHexColor(false);
    QGuiApplication::clipboard()->setText(QStringLiteral("keep-me"));

    QKeyEvent shiftEvent(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier);
    selector.keyPressEvent(&shiftEvent);
    QCOMPARE(selector.m_magnifierPanel->showHexColor(), false);

    QKeyEvent copyEvent(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    selector.keyPressEvent(&copyEvent);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("keep-me"));
}

void TestRegionSelectorStyleSync::testDisabledMagnifierIgnoresShiftAndCopyShortcuts()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector magnifier shortcut test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setMagnifierEnabled(false);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::blue);

    verifyColorShortcutsIgnored(selector);

    settings.setMagnifierEnabled(true);
}

void TestRegionSelectorStyleSync::testBeaverStyleIgnoresShiftAndCopyShortcuts()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector favicon shortcut test.");
    }

    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Beaver);

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::darkGreen);

    verifyColorShortcutsIgnored(selector);

    settings.setCursorCompanionStyle(
        RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);
}

void TestRegionSelectorStyleSync::testInitialRevealTimeoutRevealsReadySelector()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screens available for RegionSelector initial reveal test.");
    }

    RegionSelector selector;
    initializeWithSolidCapture(selector, screen, Qt::darkBlue);
    selector.show();
    QCoreApplication::processEvents();

    RegionSelectorTestAccess::markInitialRevealReadyToReveal(selector);
    selector.setWindowOpacity(0.0);

    QVERIFY(!RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));

    RegionSelectorTestAccess::invokeHandleInitialRevealTimeout(selector);

    QVERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));
    QCOMPARE(selector.windowOpacity(), 1.0);

    selector.close();
}

int main(int argc, char** argv)
{
    const bool profileToolbar = qEnvironmentVariableIntValue("SNAPTRAY_PROFILE_TOOLBAR") > 0;
    // Profile a fresh process running only the selection-completion test.
    // Keep debugging disabled for normal tests and restrict enabled services
    // to profiling (no JavaScript debugger or object inspector).
    if (profileToolbar) {
        QQmlDebuggingEnabler::enableDebugging(true);
    }
    QApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);
    if (profileToolbar) {
        QQmlDebuggingEnabler::setServices(QQmlDebuggingEnabler::profilerServices());
    }
    TestRegionSelectorStyleSync test;
    QTEST_SET_MAIN_SOURCE_PATH
    const int result = QTest::qExec(&test, argc, argv);
    if (profileToolbar) {
        // The overlay engine intentionally survives until process exit. Stop
        // recording explicitly and let the profiler receive its buffered data.
        SnapTray::QmlOverlayManager::instance().engine()->evaluate(QStringLiteral("console.profileEnd()"));
        constexpr int kProfilerFlushWaitMs = 2000;
        QTest::qWait(kProfilerFlushWaitMs);
    }
    return result;
}
namespace {
const QRect kFocusScreen(0, 0, 640, 480);
const QRect kFocusWindow(24, 12, 580, 440);
const QRect kCard(56, 64, 432, 320);
const QRect kButton(140, 156, 160, 64);
const QPoint kFocusPoint(184, 180);

QImage focusSource(qreal dpr)
{
    QImage source(kFocusScreen.size() * dpr, QImage::Format_RGB32);
    source.fill(Qt::white);
    QPainter p(&source);
    p.scale(dpr, dpr);
    p.fillRect(kCard, Qt::lightGray);
    p.fillRect(kButton, Qt::darkBlue);
    return source;
}
} // namespace

void TestRegionSelectorStyleSync::prepareSmartFocus(RegionSelector& selector)
{
    selector.resize(kFocusScreen.size());
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    selector.m_cursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus;
    selector.m_inputHandler->setBoundarySnapSource(focusSource(1), 1);
    selector.m_backgroundPixmap = QPixmap::fromImage(focusSource(1));
}

void TestRegionSelectorStyleSync::detachToolbarWhenOffscreen(RegionSelector& selector)
{
    // The offscreen plugin has no native handle for the Cocoa toolbar.
    // Keep gesture handling intact and test the toolbar on native desktops.
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        QObject::disconnect(selector.m_inputHandler, &RegionInputHandler::selectionFinished,
                            &selector, nullptr);
    }
}

void TestRegionSelectorStyleSync::testSmartFocusGeometry()
{
    for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
        BoundarySnapIndex index;
        index.setImage(focusSource(dpr));
        const auto levels = SmartFocus::levels(index, dpr, kFocusPoint, kFocusScreen,
                                                kButton, kFocusWindow);
        QCOMPARE(levels, QVector<QRect>({kButton, kCard, kFocusWindow, kFocusScreen}));
        QCOMPARE(SmartFocus::levels(index, dpr, kFocusPoint, kFocusScreen),
                 QVector<QRect>({kButton, kCard, kFocusScreen}));
        QCOMPARE(SmartFocus::levels(index, dpr, QPoint(80, 100), kFocusScreen),
                 QVector<QRect>({kCard, kFocusScreen}));
        QCOMPARE(SmartFocus::levels(index, dpr, QPoint(4, 4), kFocusScreen, kButton, kFocusWindow),
                 QVector<QRect>({kFocusScreen}));
    }
}

void TestRegionSelectorStyleSync::testSmartFocusRejectsUncertainEdges()
{
    BoundarySnapIndex index;
    const QPoint cursor(100, 100);
    QImage source(200, 200, QImage::Format_RGB32);
    source.fill(Qt::white);
    index.setImage(source);
    const QVector<QRect> fallback{source.rect()};
    QCOMPARE(SmartFocus::levels(index, 1, cursor, source.rect()), fallback);
    QPainter p(&source);
    p.fillRect(QRect(40, 90, 120, 20), Qt::black);
    p.fillRect(QRect(90, 40, 20, 120), Qt::black);
    p.end();
    index.setImage(source);
    QCOMPARE(SmartFocus::levels(index, 1, cursor, source.rect()), fallback);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixel(x, y, (x + y) % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
    index.setImage(source);
    QCOMPARE(SmartFocus::levels(index, 1, cursor, source.rect()), fallback);
}

void TestRegionSelectorStyleSync::testSmartFocusDwellAndDrag()
{
    RegionSelector selector;
    prepareSmartFocus(selector);
    detachToolbarWhenOffscreen(selector);
    selector.m_inputState.currentPoint = kFocusPoint;
    selector.syncMagnifierOverlay();
    auto& overlay = *selector.m_magnifierOverlay;
    auto paint = [&] {
        QImage image = transparentCanvas(selector.size());
        QPainter painter(&image);
        overlay.paintFallback(painter, selector.size());
        painter.end();
        return image;
    };
    const auto spot = paint();
    QCOMPARE(spot.pixelColor(kFocusPoint), QColor(Qt::darkBlue));
    const int alpha = spot.pixelColor(kFocusPoint + QPoint(60, 0)).alpha();
    QVERIFY(alpha > 0 && alpha < 255);
    QCOMPARE(spot.pixelColor(QPoint(0, 0)).alpha(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(selector.currentFocusTarget(), kButton, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(overlay.spotlightRect(), QRectF(kButton), 1000);
    QCOMPARE(paint().pixelColor(kFocusPoint + QPoint(60, 0)), QColor(Qt::darkBlue));
    QVERIFY(!selector.m_magnifierPanel->currentColor().isValid());

    QMouseEvent press(QEvent::MouseButtonPress, kFocusPoint, kFocusPoint,
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.mousePressEvent(&press);
    const QPoint end(390, 310);
    QMouseEvent release(QEvent::MouseButtonRelease, end, end, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    selector.mouseReleaseEvent(&release);
    QCOMPARE(selector.m_selectionManager->selectionRect(), QRect(kFocusPoint, end));
    QVERIFY(selector.m_selectionManager->isComplete());
    selector.syncMagnifierOverlay();
    QVERIFY(!selector.shouldShowCursorCompanion());
    QVERIFY(!selector.m_focusTimer->isActive());
    QVERIFY(selector.currentFocusTarget().isEmpty());
}

#ifdef Q_OS_WIN
void TestRegionSelectorStyleSync::testVirtualScreenSwitchDuringDetection()
{
    const auto screens = QGuiApplication::screens();
    if (QGuiApplication::platformName() != QStringLiteral("offscreen") || screens.size() < 2)
        QSKIP("Requires two virtual screens");

    WindowDetector detector;
    RegionSelector selector;
    selector.setWindowDetector(&detector);
    auto* first = screens.first();
    QCursor::setPos(first->geometry().center());
    detector.setScreen(first);
    QPixmap background(first->size() * first->devicePixelRatio());
    background.setDevicePixelRatio(first->devicePixelRatio());
    background.fill(Qt::darkCyan);
    selector.initializeForScreen(first, background);
    selector.show();
    QCoreApplication::processEvents();
    for (auto* target : {screens.at(1), first, screens.at(1)}) {
        detector.refreshWindowListAsync(WindowDetector::QueryMode::TopLevelOnly);
        QCursor::setPos(target->geometry().center());
        selector.handleCursorScreenSwitch();
        QCOMPARE(selector.m_currentScreen.data(), target);
        QCOMPARE(selector.m_devicePixelRatio, target->devicePixelRatio());
        auto* chrome = selector.m_captureChromeWindow.get();
        QCOMPARE(chrome->window(), selector.m_staticCaptureBackgroundWindow.get());
        QCOMPARE(chrome->geometry(), selector.rect());
        QVERIFY(!chrome->testAttribute(Qt::WA_NativeWindow));
        QVERIFY(!selector.m_inputState.hasDetectedWindow);
    }
    QTRY_VERIFY(detector.isRefreshComplete());
    QCOMPARE(selector.m_currentScreen.data(), screens.at(1));
    selector.close();
}

void TestRegionSelectorStyleSync::profileRegionDrag()
{
#ifdef QT_DEBUG
    QSKIP("Use a Release build for timing");
#endif
    if (!qEnvironmentVariableIntValue("SNAPTRAY_PROFILE_REGION_DRAG") ||
        QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        QSKIP("Opt-in virtual cursor test, offscreen only");
    }
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    RegionSelector selector;
    QPixmap background(screen->size() * screen->devicePixelRatio());
    background.setDevicePixelRatio(screen->devicePixelRatio());
    background.fill(Qt::darkCyan);
    selector.initializeForScreen(screen, background);
    selector.show();
    QCoreApplication::processEvents();
    QVERIFY(selector.usesDetachedCaptureWindows());
    const QPoint anchor(50, 50);
    QCursor::setPos(selector.mapToGlobal(anchor));
    RegionSelectorTestAccess::dispatchWidgetMousePress(selector, anchor);
    QVERIFY(selector.m_selectionManager->isSelecting());

    constexpr int moves = 120;
    constexpr int intervalMs = 16;
    QElapsedTimer clock;
    QList<qint64> latencies;
    QList<qint64> intervals;
    qint64 previousPaint = 0;
    qint64 pending = -1;
    QEventLoop loop;
    connect(selector.m_captureChromeWindow.get(), &CaptureChromeWindow::framePainted,
            &loop, [&] {
        if (pending < 0) return;
        const auto now = clock.nsecsElapsed();
        latencies.append(now - pending);
        if (previousPaint) intervals.append(now - previousPaint);
        previousPaint = now;
        pending = -1;
    });
    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    int step = 0;
    connect(&tick, &QTimer::timeout, &loop, [&] {
        if (step == moves) {
            loop.quit();
            return;
        }
        const QPoint pos(150 + step * (selector.width() - 200) / moves,
                         150 + step * (selector.height() - 200) / moves);
        ++step;
        QCursor::setPos(selector.mapToGlobal(pos));
        pending = clock.nsecsElapsed();
        RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, pos, Qt::LeftButton);
    });
    clock.start();
    tick.start(intervalMs);
    loop.exec();
    tick.stop();
    selector.close();
    QVERIFY(!intervals.isEmpty());
    qInfo() << "Drag moves without a chrome paint before the next tick" << moves - latencies.size();
    for (auto ns : latencies)
        qInfo().noquote() << QStringLiteral("CapturePerf Drag.moveToPaint elapsedMs=%1").arg(ns / 1e6, 0, 'f', 3);
    for (auto ns : intervals)
        qInfo().noquote() << QStringLiteral("CapturePerf Drag.paintInterval elapsedMs=%1").arg(ns / 1e6, 0, 'f', 3);
}

#endif

void TestRegionSelectorStyleSync::testPresetRegionSurvivesReadyDetector()
{
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    QVERIFY(screen);
    WindowDetector detector;
    detector.setScreen(screen);
    RegionSelector selector;
    selector.setWindowDetector(&detector);
    QPixmap background(screen->size());
    background.fill(Qt::darkBlue);
    selector.initializeWithRegion(screen, kSelectionRect.translated(screen->geometry().topLeft()), background);

    DetectedElement window{};
    window.bounds = screen->geometry();
    detector.m_cacheScreen = screen;
    detector.m_cacheReady = true;
    detector.m_windowCache = {window};
    QVERIFY(detector.detectWindowAt(QCursor::pos(), WindowDetector::QueryMode::TopLevelOnly));
    selector.show();
    QVERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));
    QCOMPARE(selector.m_selectionManager->selectionRect(), kSelectionRect);
    QVERIFY(!selector.m_inputState.hasDetectedWindow);
    selector.close();
}

void TestRegionSelectorStyleSync::testInitialHitWhileChildrenArePending()
{
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    QVERIFY(screen);
    WindowDetector detector;
    detector.setScreen(screen);
    RegionSelector selector;
    selector.setWindowDetector(&detector);
#ifdef Q_OS_WIN
    selector.m_targetMode = RegionSelector::TargetMode::Element;
#endif
    QPixmap background(screen->size());
    background.fill(Qt::darkBlue);
    selector.initializeForScreen(screen, background);

    // Publish both snapshots synchronously so no native worker or live window
    // can change the hit between showEvent and the ready notification.
    DetectedElement window{};
    window.bounds = screen->geometry();
    detector.m_cacheScreen = screen;
    detector.m_cacheReady = true;
    detector.m_windowCache = {window};
#ifndef Q_OS_LINUX
    detector.m_refreshComplete = false;
    QVERIFY(!detector.isRefreshComplete());
#endif
    selector.show();
    QVERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));
    QVERIFY(selector.m_inputState.hasDetectedWindow);
    QCOMPARE(selector.m_inputState.highlightedWindowRect, selector.rect());

    DetectedElement refined{};
    refined.bounds = QRect(QCursor::pos() - QPoint(40, 30), QSize(80, 60));
#ifdef Q_OS_WIN
    refined.windowLayer = 1;
    detector.m_windowCache.push_back(refined);
    QVERIFY(selector.m_elementTimer->isActive());
    selector.m_elementTimer->stop();
#else
    // macOS resolves child hits through native accessibility. Change the
    // cached window bounds to observe the second lookup without native IPC.
    detector.m_windowCache = {refined};
#endif
    detector.m_cacheQueryMode = WindowDetector::QueryMode::IncludeChildControls;
    detector.m_refreshComplete = true;
#ifdef Q_OS_LINUX
    // X11 refreshes synchronously. Run the refinement queued by commitInitialReveal.
    QCoreApplication::sendPostedEvents(&selector, QEvent::MetaCall);
#else
    emit detector.windowListReady();
#endif
    QCOMPARE(selector.m_inputState.highlightedWindowRect,
             selector.globalToLocal(refined.bounds).intersected(selector.rect()));
#ifdef Q_OS_WIN
    QVERIFY(selector.m_elementTimer->isActive());
#endif
    selector.close();
}

#ifdef Q_OS_WIN
void TestRegionSelectorStyleSync::testPendingDetectorDoesNotBlockDrag()
{
    WindowDetector detector;
    RegionSelector selector;
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    detector.setScreen(screen);
    selector.setWindowDetector(&detector);
    QPixmap background(screen->size());
    background.fill(Qt::darkBlue);
    detector.refreshWindowListAsync(WindowDetector::QueryMode::TopLevelOnly);
    selector.initializeForScreen(screen, background);
    selector.show();
    QVERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(selector));
    RegionSelectorTestAccess::dispatchWidgetMousePress(selector, QPoint(50, 50));
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, QPoint(260, 180), Qt::LeftButton);
    QVERIFY(selector.m_selectionManager->isSelecting());
    const QRect drag = selector.m_selectionManager->selectionRect();
    QVERIFY(drag.isValid());
    // Deliver the ready notification before the next live cursor poll can
    // replace our synthetic drag coordinates with the desktop pointer.
    selector.handleInitialRevealDetectorReady();
    QCOMPARE(selector.m_selectionManager->selectionRect(), drag);
    QVERIFY(!selector.m_inputState.hasDetectedWindow);

    selector.close();
}

void TestRegionSelectorStyleSync::testCompletedDragMatchesFullRepaint()
{
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    QVERIFY(screen);
    RegionSelector selector;
    QPixmap background(screen->size());
    background.fill(Qt::darkBlue);
    selector.initializeForScreen(screen, background);
    selector.m_cursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle::None;
    selector.show();
    auto* chrome = selector.m_captureChromeWindow.get();
    QVERIFY(chrome && chrome->isVisible());
    QCOMPARE(chrome->window(), selector.m_staticCaptureBackgroundWindow.get());
    QVERIFY(QTest::qWaitForWindowExposed(chrome->window()));

    // Read during paint, before the backing store is flushed. Keep the first
    // frame after release so a later repaint cannot mask stale drag pixels.
    QImage frame;
    QObject observer;
    connect(chrome, &CaptureChromeWindow::framePainted, &observer, [&] {
        if (frame.isNull()) {
            if (auto* image = dynamic_cast<QImage*>(chrome->backingStore()->paintDevice()))
                frame = image->copy();
        }
    });
    const QPoint end(260, 180);
    RegionSelectorTestAccess::dispatchWidgetMousePress(selector, QPoint(50, 50));
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, end, Qt::LeftButton);
    QVERIFY(selector.m_selectionManager->isSelecting());
    chrome->repaint();
    QVERIFY(!frame.isNull());
    frame = {};
    RegionSelectorTestAccess::dispatchWidgetMouseRelease(selector, end);
    QVERIFY(selector.m_selectionManager->isComplete());
    QTRY_VERIFY(!frame.isNull());
    const auto completed = frame;
    frame = {};
    chrome->repaint();
    QCOMPARE(frame, completed);
    selector.close();
}

void TestRegionSelectorStyleSync::testElementMoveSchedulesOneProbe()
{
    WindowDetector detector;
    RegionSelector selector;
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    selector.setWindowDetector(&detector);
    selector.m_targetMode = RegionSelector::TargetMode::Element;
    for (const QPoint pos : {QPoint(120, 100), QPoint(121, 100), QPoint(350, 210)}) {
        const auto generation = selector.m_elementGeneration;
        RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, pos);
        QCOMPARE(selector.m_elementGeneration, generation + 1);
        QVERIFY(selector.m_elementTimer->isActive());
    }
}

void TestRegionSelectorStyleSync::testCycleCaptureTargetBeforeSelection()
{
    WindowDetector detector;
    RegionSelector selector;
    selector.m_currentScreen = QGuiApplication::primaryScreen();
    selector.setWindowDetector(&detector);
    selector.m_cursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus;
    using Mode = RegionSelector::TargetMode;
    const auto cycle = [&] {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_F6, Qt::NoModifier);
        selector.keyPressEvent(&key);
    };
    QVERIFY(selector.smartFocusEnabled());
    cycle();
    QCOMPARE(selector.m_targetMode, Mode::Element);
    QVERIFY(!selector.smartFocusEnabled());
    QVERIFY(selector.m_elementTimer->isActive());
    cycle();
    QCOMPARE(selector.m_targetMode, Mode::Window);
    QVERIFY(!selector.m_elementTimer->isActive());
    RegionSelectorTestAccess::seedDetectedWindowHighlight(selector, QRect(10, 20, 40, 50));
    cycle();
    QCOMPARE(selector.m_targetMode, Mode::Manual);
    QVERIFY(!selector.m_inputState.hasDetectedWindow);
    QVERIFY(selector.m_inputState.highlightedWindowRect.isEmpty());
    cycle();
    QVERIFY(selector.smartFocusEnabled());
    selector.m_selectionManager->startSelection(QPoint(20, 40));
    cycle();
    QCOMPARE(selector.m_targetMode, Mode::Automatic);
}
#endif

void TestRegionSelectorStyleSync::testSmartFocusKeepsWindowWhileMoving()
{
    RegionSelectorTestAccess::TraceProbe probe;
    RegionSelector selector;
    RegionSelectorTestAccess::attachTraceProbe(selector, &probe);
    prepareSmartFocus(selector);
    selector.m_inputState.hasDetectedWindow = true;
    selector.m_inputState.highlightedWindowRect = kFocusWindow;
    selector.m_inputState.currentPoint = QPoint(530, 260);
    selector.syncMagnifierOverlay();
    auto& overlay = *selector.m_magnifierOverlay;
    QTRY_COMPARE_WITH_TIMEOUT(selector.currentFocusTarget(), kFocusWindow, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(overlay.spotlightRect(), QRectF(kFocusWindow), 1000);
    QSignalSpy timeout(selector.m_focusTimer, &QTimer::timeout);
    QSignalSpy transition(&overlay.m_transition, &QVariantAnimation::stateChanged);

    // Cross the card and button without losing the already focused window.
    for (QPoint pos : {QPoint(490, 250), QPoint(310, 210), kFocusPoint}) {
        RegionSelectorTestAccess::dispatchMouseMove(selector, pos);
        QCOMPARE(selector.currentFocusTarget(), kFocusWindow);
        QCOMPARE(overlay.spotlightRect(), QRectF(kFocusWindow));
        QVERIFY(!selector.m_focusTimer->isActive());
    }
    // Stop live cursor polling so the desktop pointer cannot replace the synthetic points.
    selector.m_inputHandler->resetDirtyTracking();
    QTest::qWait(SmartFocus::kDwellMs + 50);
    QCOMPARE(timeout.count(), 0);
    QCOMPARE(transition.count(), 0);
    QVERIFY(probe.windowDetectionRequests.isEmpty());

    // Explicit zoom-in should discover the card under the new cursor.
    QWheelEvent wheel(kFocusPoint, kFocusPoint, {}, QPoint(0, 120),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    selector.wheelEvent(&wheel);
    QCOMPARE(selector.currentFocusTarget(), kCard);
    RegionSelectorTestAccess::dispatchMouseMove(selector, QPoint(80, 90));
    QCOMPARE(selector.currentFocusTarget(), kCard);
    RegionSelectorTestAccess::dispatchMouseMove(selector, QPoint(10, 10));
    QVERIFY(selector.currentFocusTarget().isEmpty());
    QVERIFY(selector.m_focusTimer->isActive());
    QVERIFY(!probe.windowDetectionRequests.isEmpty());
}

void TestRegionSelectorStyleSync::testSmartFocusSelectionLifecycle()
{
    RegionSelector selector;
    prepareSmartFocus(selector);
    detachToolbarWhenOffscreen(selector);
    selector.m_inputState.currentPoint = kFocusPoint;
    selector.m_inputState.hasDetectedWindow = true;
    selector.m_inputState.highlightedWindowRect = kFocusWindow;
    selector.syncMagnifierOverlay();
    const auto scroll = [&](int delta) {
        QWheelEvent wheel(kFocusPoint, kFocusPoint, {}, QPoint(0, delta),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        selector.wheelEvent(&wheel);
        return wheel.isAccepted();
    };
    QVERIFY(scroll(-120));
    QCOMPARE(selector.currentFocusTarget(), kCard);
    QVERIFY(scroll(-120));
    QCOMPARE(selector.currentFocusTarget(), kFocusWindow);
    QVERIFY(scroll(-120));
    QCOMPARE(selector.currentFocusTarget(), kFocusScreen);
    QVERIFY(scroll(120));
    QVERIFY(scroll(120));
    QCOMPARE(selector.currentFocusTarget(), kCard);

    QMouseEvent press(QEvent::MouseButtonPress, kFocusPoint, kFocusPoint,
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.mousePressEvent(&press);
    // A later window detection result must not replace the pressed target.
    selector.m_inputState.highlightedWindowRect = kFocusScreen;
    const QPoint end = kFocusPoint + QPoint(2, 0);
    QMouseEvent release(QEvent::MouseButtonRelease, end, end, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    selector.mouseReleaseEvent(&release);
    QCOMPARE(selector.m_selectionManager->selectionRect(), kCard);
    QCOMPARE(selector.capturePlainSelectionImage().convertToFormat(QImage::Format_RGB32),
             focusSource(1).copy(kCard));
    QVERIFY(!scroll(-120));
    QCOMPARE(selector.m_selectionManager->selectionRect(), kCard);
}

void TestRegionSelectorStyleSync::testSmartFocusIgnoresColorShortcuts()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    auto* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available");
    }
    auto& settings = RegionCaptureSettingsManager::instance();
    const auto previous = settings.cursorCompanionStyle();
    settings.setCursorCompanionStyle(RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus);
    RegionSelector selector;
    QPixmap background(320, 240);
    background.fill(QColor(58, 123, 213));
    selector.initializeForScreen(screen, background);
    settings.setCursorCompanionStyle(previous);
    selector.m_inputState.currentPoint = QPoint(10, 10);
    QVERIFY(!selector.m_magnifierEnabled);
    QGuiApplication::clipboard()->setText(QStringLiteral("preserved"));
    QKeyEvent copy(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    QKeyEvent shift(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
    const bool initial = selector.m_magnifierPanel->showHexColor();
    selector.keyPressEvent(&shift);
    selector.keyPressEvent(&copy);
    selector.m_selectionManager->setSelectionRect(QRect(0, 0, 100, 100));
    selector.keyPressEvent(&shift);
    selector.keyPressEvent(&copy);
    QCOMPARE(selector.m_magnifierPanel->showHexColor(), initial);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("preserved"));
}

#include "tst_StyleSync.moc"
