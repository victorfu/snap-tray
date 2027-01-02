#include "../ClipboardTestIsolation.h"
#include "annotations/ShapeAnnotation.h"
#include <QtTest/QtTest>

#include <QApplication>
#include <QColorSpace>
#include <QQuickView>
#include "../Qml/ToolbarFrame.h"
#include "qml/InlineBeautify.h"
#include <QTranslator>
#include "qml/QmlBeautifyPanel.h"
#include "ui/DesignSystem.h"
#include "ToolbarStyle.h"
#include <QDir>
#include <QQuickItem>
#include <QFileDialog>
#include <QCloseEvent>
#include "settings/PinWindowSettingsManager.h"
#include "qml/BeautifyPanelBackend.h"
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QWindow>
#include <QMenu>
#include <QContextMenuEvent>
#include <QScopeGuard>
#include <QtMath>

#include "PinWindow.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/MosaicRectAnnotation.h"
#include "annotations/MosaicStroke.h"
#include "annotation/AnnotationSelectionController.h"
#include "annotation/AnnotationStyleEditor.h"
#include "annotations/TextBoxAnnotation.h"
#include "region/TextAnnotationEditor.h"
#include "InlineTextEditor.h"
#include <QTextEdit>
#include "annotations/EmojiStickerAnnotation.h"
#include "PinWindowManager.h"
#include "SnapTrayApplication.h"
#include "pinwindow/PinWindowPlacement.h"
#include "history/HistoryRecorder.h"
#include "pinwindow/PinExportJob.h"
#include "pinwindow/PinClosePrompt.h"
#include <QClipboard>
#include <QMimeData>
#include "PlatformFeatures.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/PinToolbarViewModel.h"
#include "qml/QmlEmojiPickerPopup.h"
#include "qml/QmlBeautifyPanel.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "../ToolbarHostKeys.h"
#include "qml/QmlToast.h"
#include "detection/OCRTypes.h"
#include "settings/OCRSettingsManager.h"
#include <QAccessible>
#include "qml/QmlWindowedToolbar.h"
#include "annotations/PolylineAnnotation.h"
#include "annotations/MosaicRectAnnotation.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorStyleCatalog.h"
#include "pinwindow/RegionLayoutManager.h"
#include "settings/AnnotationSettingsManager.h"
#include "annotation/ColorPickOverlay.h"
#include "settings/Settings.h"
#include "settings/FileSettingsManager.h"
#include "beautify/BeautifySettings.h"
#include <QTemporaryDir>
#include "tools/ToolManager.h"
#include "../ScopedWidthSettings.h"
#include "../HeadlessEmojiPickerPopup.h"

namespace {
constexpr int kToolbarOutsideClickGuardMs = 350;

QPixmap createTestPixmap(int width = 160, int height = 120)
{
    QPixmap pixmap(width, height);
    pixmap.fill(Qt::red);
    return pixmap;
}

void verifyMoveCursor(const QCursor& cursor)
{
#ifdef Q_OS_MACOS
    const QCursor expected =
        CursorStyleCatalog::instance().cursorForStyle(CursorStyleSpec::fromShape(Qt::SizeAllCursor));
    QCOMPARE(cursor.shape(), Qt::BitmapCursor);
    QVERIFY(!cursor.pixmap().isNull());
    QCOMPARE(cursor.hotSpot(), expected.hotSpot());
    QCOMPARE(cursor.pixmap().deviceIndependentSize(),
             expected.pixmap().deviceIndependentSize());
#else
    QCOMPARE(cursor.shape(), Qt::SizeAllCursor);
#endif
}

void hoverAt(QWidget& widget, const QPoint& pos)
{
    QMouseEvent event(QEvent::MouseMove, pos, widget.mapToGlobal(pos),
                      Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&widget, &event);
}

LayoutRegion makeRegion(const QRect& rect, const QColor& fill, int index)
{
    LayoutRegion region;
    region.rect = rect;
    region.originalRect = rect;
    region.image = QImage(rect.size(), QImage::Format_ARGB32_Premultiplied);
    region.image.fill(fill);
    region.index = index;
    return region;
}

void addSelectedArrow(AnnotationLayer& layer, const QColor& color = Qt::red)
{
    layer.addItem(std::make_unique<ArrowAnnotation>(QPoint(20, 20), QPoint(120, 20), color, 3));
    layer.setSelectedIndex(0);
}

void enableAutoSave(const QString& path, const QString& filenameTemplate = {})
{
    auto& settings = FileSettingsManager::instance();
    settings.saveScreenshotPath(path);
    settings.saveAutoSaveScreenshots(true);
    if (!filenameTemplate.isEmpty()) {
        settings.saveFilenameTemplate(filenameTemplate);
    }
}

// Rows for the tests that save through savePin().
void addSaveRouteRows()
{
    QTest::addColumn<bool>("beautify");
    QTest::newRow("pin") << false;
    QTest::newRow("beautify") << true;
}

}  // namespace

class TestPinWindowStyleSync : public QObject
{
    Q_OBJECT

private:
    static std::unique_ptr<PinWindow> arrowPin(QPixmap pixmap);
    static void drawPendingPolyline(PinWindow* pin);
    static void ensureAnnotationTools(PinWindow& window);
    static void enterAnnotationTool(PinWindow& window, ToolId tool);
    static void openHeadlessEmojiPicker(PinWindow& window);
    static void savePin(PinWindow& window, bool beautify);
    static void verifyShortcutDismissesBeautifyPanel(Qt::Key key);

private slots:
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

        PinWindow window(sample, QPoint(100, 100));
        window.showPreparedWindow();
        window.showToolbar();
        auto* vm = window.m_toolbar->viewModel();
        vm->handleButtonClicked(int(ToolId::Beautify));
        auto* quick = window.m_inlineLook.get();
        QVERIFY(quick && vm->beautifyActive());
        quick->applyPreset(2);
        quick->setPadding(64);
        const auto initial = window.editSnapshot();
        quick->setPadding(72);
        QVERIFY(!(initial == window.editSnapshot()));
        quick->setPadding(64);
        QVERIFY(initial == window.editSnapshot());
        QTRY_VERIFY(window.m_subToolbar->isVisible());
        capture(window.m_toolbar->window(), "pin-toolbar");
        capture(window.m_subToolbar->window(), "pin-quick");
        vm->handleButtonClicked(int(ToolId::Arrow));
        QVERIFY(vm->beautifyActive());
        QCOMPARE(vm->activeTool(), int(ToolId::Arrow));
        const auto center = window.rect().center();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, center - QPoint(80, 50));
        QTest::mouseMove(&window, center);
        QTest::mouseMove(&window, center + QPoint(80, 50));
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, center + QPoint(80, 50));
        QTRY_COMPARE(window.m_annotationLayer->itemCount(), size_t(1));
        capture(window.m_subToolbar->window(), "pin-arrow");
        vm->handleButtonClicked(int(ToolId::Beautify));
        auto* strip = qobject_cast<QQuickView*>(window.m_subToolbar->window());
        QVERIFY(strip && SnapTray::Test::waitForToolbarFrame(strip));
        auto* style = strip->rootObject()->findChild<QQuickItem*>("quickStyle");
        QVERIFY(style);
        QTest::mouseClick(strip, Qt::LeftButton, Qt::NoModifier,
                          style->mapToScene(style->boundingRect().center()).toPoint());
        QVERIFY(SnapTray::Test::waitForToolbarFrame(strip));
        QVERIFY(strip->rootObject()->findChild<QQuickItem*>("quickStyleOption0") ||
                style->property("caption").toString() == QStringLiteral("←"));
        capture(strip, "pin-styles");
        QTest::mouseClick(strip, Qt::LeftButton, Qt::NoModifier,
                          style->mapToScene(style->boundingRect().center()).toPoint());
        QVERIFY(SnapTray::Test::waitForToolbarFrame(strip));
        auto* custom = strip->rootObject()->findChild<QQuickItem*>("quickCustomize");
        QVERIFY(custom && custom->isVisible());
        const auto point = custom->mapToScene(custom->boundingRect().center()).toPoint();
        QVERIFY(strip->rootObject()->boundingRect().contains(point));
        QSignalSpy customize(quick, &SnapTray::InlineBeautify::customizeRequested);
        QTest::mouseClick(strip, Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(customize.count(), 1);
        QTRY_VERIFY(window.m_beautifyPanel && window.m_beautifyPanel->isVisible());
        auto* view = qobject_cast<QQuickView*>(window.m_beautifyPanel->window());
        QVERIFY(view && view->rootObject());
        QVERIFY(!window.isVisible());
        auto* draft = window.m_beautifyPanel->findChild<SnapTray::BeautifyPanelBackend*>();
        QVERIFY(draft);
        draft->applyPreset(0);
        draft->setPadding(88);
        QVERIFY(draft->canUndoLook());
        draft->stepLook(-1);
        QCOMPARE(draft->padding(), 64);
        draft->stepLook(1);
        QCOMPARE(draft->padding(), 88);
        capture(view, "pin-editor");
        QVERIFY(SnapTray::Test::waitForToolbarFrame(view));
        auto* apply = view->rootObject()->findChild<QQuickItem*>("studioApply");
        QVERIFY(apply && apply->isEnabled() && apply->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                          apply->mapToScene(apply->boundingRect().center()).toPoint());
        QTRY_VERIFY(window.isVisible());
        QCOMPARE(quick->padding(), 88);
        QVERIFY(!window.m_beautifyPanel->isVisible());
        if (!out.isEmpty())
            QVERIFY(window.grab().save(QDir(out).filePath(dark ? "pin-dark.png" : "pin-light.png")));
        window.disableQuickBeautify();
        QVERIFY(!vm->beautifyActive());
    }

    void testOversizedRecognitionFeedback()
    {
        PinWindow window(createTestPixmap(100, 10001), QPoint());
        const QString message = PinWindow::tr("The image is too large to scan");
        auto sizeErrorVisible = [&] {
            for (auto* surface : QGuiApplication::allWindows()) {
                auto* view = qobject_cast<QQuickView*>(surface);
                if (view && view->isVisible() && view->rootObject()
                    && view->rootObject()->property("title").toString() == message)
                    return true;
            }
            return false;
        };
        window.performQRCodeScan();
        QVERIFY(!window.m_qrCodeInProgress);
        QTRY_VERIFY_WITH_TIMEOUT(sizeErrorVisible(), 1000);

        QSignalSpy completed(&window, &PinWindow::ocrCompleted);
        window.performOCR();
        QVERIFY(!window.m_ocrInProgress);
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.first().first().toBool(), false);
        QCOMPARE(completed.first().last().toString(), message);
    }

    void testDirectOcrFeedback()
    {
        REQUIRE_ISOLATED_QT_CLIPBOARD();
        const bool active = QAccessible::isActive();
        QAccessible::setActive(true);
        static QStringList announcements;
        announcements.clear();
        auto previous = QAccessible::installUpdateHandler([](QAccessibleEvent* event) {
            if (event->type() == QAccessible::Announcement)
                announcements << static_cast<QAccessibleAnnouncementEvent*>(event)->message();
        });
        auto& settings = OCRSettingsManager::instance();
        const auto behavior = settings.behavior();
        auto restore = qScopeGuard([&] {
            settings.setBehavior(behavior);
            QAccessible::installUpdateHandler(previous);
            QAccessible::setActive(active);
        });
        if (!QAccessible::isActive())
            QSKIP("Platform plugin cannot activate accessibility");
        settings.setBehavior(OCRBehavior::DirectCopy);
        PinWindow window(createTestPixmap(640, 360), QPoint(0, 0));
        QSignalSpy completed(&window, &PinWindow::ocrCompleted);
        // Mirror the screen-level notification provided by MainApplication.
        connect(&window, &PinWindow::ocrCompleted, &window, [](bool ok, const QString& message) {
            using Toast = SnapTray::QmlToast;
            Toast::screenToast().showToast(ok ? Toast::Level::Success : Toast::Level::Error,
                                           QStringLiteral("OCR"), message);
        });
        const QString secret = QStringLiteral("Private OCR input");
        for (bool success : {true, false}) {
            OCRResult result;
            result.success = success;
            if (success) result.text = secret;
            else result.error = secret;
            window.onOCRComplete(result);
            QCOMPARE(completed.size(), 1);
            const auto feedback = completed.takeFirst();
            QCOMPARE(feedback.first().toBool(), success);
            const QString message = feedback.last().toString();
            QVERIFY(!message.isEmpty() && !message.contains(secret));
            QTRY_COMPARE(announcements.size(), 1);
            QVERIFY(announcements.takeFirst().contains(message));
        }
    }

    void testMouseSelectionLeavesPaletteNavigation()
    {
        PinWindow window(createTestPixmap(640, 360), QPoint(0, 0));
        window.show();
        window.showToolbar();
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
        auto& sub = *window.m_subToolbar;
        sub.showForTool(static_cast<int>(ToolId::Pencil));
        auto* view = qobject_cast<QQuickView*>(sub.window());
        QVERIFY(view && view->rootObject());
        QTRY_VERIFY(view->isExposed());
        auto* root = view->rootObject();
        QTest::keyClick(&window, Qt::Key_Tab);
        QVERIFY(sub.hasKeyboardFocus());
        QCOMPARE(root->property("keyboardOption").value<QQuickItem*>(), findPaletteSwatch(root, 0));
        auto* second = findPaletteSwatch(root, 1);
        QVERIFY(second && second->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier,
                          second->mapToScene(second->boundingRect().center()).toPoint());
        const QColor picked = sub.viewModel()->colorPalette().at(1).value<QColor>();
        QCOMPARE(sub.viewModel()->currentColor(), picked);
        QVERIFY(!sub.hasKeyboardFocus());
        QTest::keyClick(&window, Qt::Key_Space);
        QCOMPARE(sub.viewModel()->currentColor(), picked);
        QVERIFY(!window.m_toolbarVisible);
    }

    void testHostToolbarKeys()
    {
        PinWindow window(createTestPixmap(640, 360), QPoint(0, 0));
        window.show();
        window.showToolbar();
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
        verifyToolbarHostKeys(window, *window.m_subToolbar, window.m_toolbar->viewModel(),
                              window.m_textEditor, Qt::Key_Return);
    }

    void closeChoiceBeforeWait();
    void cancelClosePreservesCroppedPinAndRemainder();
    void closeProtectsPendingPolyline();
    void closeAllWithPendingRegionLayout();
    void closeWithUnchangedLayout_data();
    void closeWithUnchangedLayout();
    void mergeInheritsUnsavedEdits_data();
    void mergeInheritsUnsavedEdits();
    void mergePreservesPendingPolyline();
    void closeAllDuringSave_data();
    void closeAllDuringSave();
    void savedMosaicZoom_data();
    void savedMosaicZoom();
    void saveOnCloseCanRetry();
    void closeDuringFailedSaveOrClipboardRender();
    void lateTextEditSurvivesCloseDuringSave();
    void sendImageCommitsPendingAnnotations_data();
    void sendImageCommitsPendingAnnotations();
    void beautifiedFileCopySurvivesPinDestruction();
    void arrowBindingUsesReleasePosition();
    void arrowControlReleaseKeepsLastDragPosition();
    void testLongScreenshotAnnotationToolbar();
    void initTestCase();
    void testUsesAuthorityModeByDefault();
    void testAnnotationToolUsesWindowDevicePixelRatio();
    void testStrokeAndMosaicWidthsRestoreIndependently();
    void selectedArrowStyleIsUndoable();
    void colorPickSamplesPinnedPixelsNotAnnotations();
    void pickedColorEditsSelectionUndoably();
    void arrowEndpointDragIsUndoable();
    void annotationSnapRelease_data();
    void annotationSnapRelease();
    void emojiMoveIsUndoable();
    void multiSelectionGroupEditsAreSingleSteps();
    void escapeMidDragRestores();
    void toolbarUndoDisabledWhileDragging();
    void horizontalWheelPreservesZoomAndOpacity();
    void textReEditUsesEditorColor_data();
    void textReEditUsesEditorColor();
    void textDragEscapeRestores();
    void testMosaicPresetsUpdateCursorWithoutChangingStrokeWidth();
    void testNonAnnotationEdgeHoverUsesCorrectResizeCursor();
    void testOverlayRestoreReturnsArrowToolCursor();
    void testPolylineReleaseRecomputesHoverCursor();
    void testReleaseOverFloatingToolbarFinishesWindowDrag();
    void testUnorientedDisplaySourceUndoesRotation();
    void testMosaicGaussianCoversHiDpiRegion();
    void testAutomaticSavesPreserveEarlierImage_data();
    void testAutomaticSavesPreserveEarlierImage();
    void testFilePinSaveNameMatchesImage_data();
    void testFilePinSaveNameMatchesImage();
    void testSaveIsWrittenOffTheGuiThreadFromItsSnapshot_data();
    void testSaveIsWrittenOffTheGuiThreadFromItsSnapshot();
    void testClosingAPinMidSaveStillReportsIt_data();
    void testClosingAPinMidSaveStillReportsIt();
    void testFailedSaveIsReported_data();
    void testFailedSaveIsReported();
    void testBeautifyCopyBlocksSaveAndYieldsToANewerCopy();
    void testQuittingFinishesASaveInFlight();
    void testUnorientedDisplaySourceUndoesFlip();
    void testUnorientedDisplaySourceRestoresCombinedOrientation();
    void testLiveCaptureVersionGate_data();
    void testLiveCaptureVersionGate();
    void testPopupRestoreReturnsMosaicCursor();
    void testTemporaryToolbarHideRestoresEmojiPicker();
    void testExplicitToolbarHideClearsEmojiToolState();
    void testOutsideClickHidesEmojiPickerWithToolbar();
    void testApplicationDeactivateHidesEmojiPickerWithToolbar();
    void testBeautifyPanelMarksToolbarButtonActive();
    void testHiddenBeautifyKeepsDraft_data()
    {
        QTest::addColumn<bool>("toolbar");
        QTest::newRow("toolbar") << true;
        QTest::newRow("card") << false;
    }
    void testHiddenBeautifyKeepsDraft()
    {
        QFETCH(bool, toolbar);
        auto& settings = PinWindowSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        PinWindow window(createTestPixmap(), QPoint());
        if (toolbar) window.showToolbar();
        window.showBeautifyPanel();
        auto* backend = window.m_beautifyPanel->findChild<SnapTray::BeautifyPanelBackend*>();
        QVERIFY(backend);
        const int padding = backend->padding() == 20 ? 30 : 20;
        backend->setPadding(padding);
        settings.setHiddenToolbarTools({"Beautify"});
        QVERIFY(window.m_beautifyPanel->isVisible());
        QCOMPARE(backend->padding(), padding);
        window.m_beautifyPanel->hide();
        window.showToolbar();
        QVERIFY(!window.m_toolbar->viewModel()->isToolVisible(ToolId::Beautify));
    }
    void testSelectingBeautifyClearsPreviousToolSelection();
    void testSelectingOtherToolbarToolDismissesBeautifyPanel();
    void testTriggeringToolbarActionDismissesBeautifyPanel();
    void testSpaceShortcutDismissesBeautifyPanelWithToolbar();
    void testEscapeShortcutDismissesBeautifyPanelWithToolbar();
    void testRegionLayoutMoveCursorUsesAuthority();
    void testRegionLayoutRotatedHandleUsesVisualCursorDirection();
    void testLinuxBypassPinDoesNotBecomeToolbarTransientParent();
    void testLinuxBypassPinReceivesSpaceShortcutAfterShow();
    void testLinuxBypassPinReceivesSpaceShortcutAfterClickFocus();
};

void TestPinWindowStyleSync::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("No screens available for PinWindow tests in this environment.");
    }
}

void TestPinWindowStyleSync::ensureAnnotationTools(PinWindow& window)
{
    if (!window.m_toolManager) {
        window.initializeAnnotationComponents();
    }
}

void TestPinWindowStyleSync::enterAnnotationTool(PinWindow& window, ToolId tool)
{
    window.enterAnnotationMode();
    window.m_currentToolId = tool;
    window.m_toolManager->setCurrentTool(tool);
}

void TestPinWindowStyleSync::openHeadlessEmojiPicker(PinWindow& window)
{
    ensureAnnotationTools(window);
    window.m_emojiPickerPopup = new HeadlessEmojiPickerPopup(&window);
    window.showToolbar();
    window.handleToolbarToolSelected(static_cast<int>(ToolId::EmojiSticker));
}

void TestPinWindowStyleSync::savePin(PinWindow& window, bool beautify)
{
    if (beautify) {
        BeautifySettings style;
        style.padding = 0;
        style.cornerRadius = 0;
        style.shadowEnabled = false;
        window.onBeautifySave(style);
    } else {
        window.saveToFile();
    }
}

void TestPinWindowStyleSync::testUsesAuthorityModeByDefault()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    QCOMPARE(CursorAuthority::instance().modeForWidget(&window), CursorSurfaceMode::Authority);
}

void TestPinWindowStyleSync::testAnnotationToolUsesWindowDevicePixelRatio()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    ensureAnnotationTools(window);

    QVERIFY(window.m_toolManager != nullptr);
    QCOMPARE(window.m_toolManager->context()->devicePixelRatio, window.devicePixelRatioF());
}

void TestPinWindowStyleSync::testStrokeAndMosaicWidthsRestoreIndependently()
{
    ScopedWidthSettings restoreSettings;
    auto& settings = AnnotationSettingsManager::instance();
    settings.saveWidthForTool(ToolId::Pencil, 4);
    settings.saveWidthForTool(ToolId::Mosaic, 18);

    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    ensureAnnotationTools(window);

    QVERIFY(window.m_subToolbar);
    auto* optionsVM = window.m_subToolbar->viewModel();
    QVERIFY(optionsVM);
    QCOMPARE(window.m_annotationWidth, 4);
    QCOMPARE(window.m_toolManager->width(), 4);
    QCOMPARE(optionsVM->currentWidth(), 4);

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
    QCOMPARE(window.m_currentToolId, ToolId::Pencil);
    QCOMPARE(window.m_annotationWidth, 4);
    QCOMPARE(window.m_toolManager->width(), 4);
    QCOMPARE(optionsVM->currentWidth(), 4);

    optionsVM->handleWidthChanged(6);
    QCOMPARE(window.m_annotationWidth, 6);
    QCOMPARE(window.m_toolManager->width(), 6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), 18);

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Mosaic));
    QCOMPARE(window.m_currentToolId, ToolId::Mosaic);
    QCOMPARE(window.m_annotationWidth, 18);
    QCOMPARE(window.m_toolManager->width(), 18);
    QCOMPARE(optionsVM->currentWidth(), 18);

    optionsVM->handleMosaicWidthPresetSelected(30);
    QCOMPARE(window.m_annotationWidth, 30);
    QCOMPARE(window.m_toolManager->width(), 30);
    QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 6);
    QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), 30);

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
    QCOMPARE(window.m_currentToolId, ToolId::Pencil);
    QCOMPARE(window.m_annotationWidth, 6);
    QCOMPARE(window.m_toolManager->width(), 6);
    QCOMPARE(optionsVM->currentWidth(), 6);
}

void TestPinWindowStyleSync::testMosaicPresetsUpdateCursorWithoutChangingStrokeWidth()
{
    ScopedWidthSettings restoreSettings;
    auto& settings = AnnotationSettingsManager::instance();
    settings.saveWidthForTool(ToolId::Pencil, 7);
    settings.saveWidthForTool(ToolId::Mosaic, 18);

    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    ensureAnnotationTools(window);

    QVERIFY(window.m_subToolbar);
    auto* optionsVM = window.m_subToolbar->viewModel();
    QVERIFY(optionsVM);

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Mosaic));
    QCOMPARE(window.m_currentToolId, ToolId::Mosaic);
    QCOMPARE(window.m_toolManager->currentTool(), ToolId::Mosaic);

    constexpr int cursorPadding = 4;
    const QList<int> presetWidths{10, 18, 30};
    for (const int width : presetWidths) {
        optionsVM->handleMosaicWidthPresetSelected(width);

        QCOMPARE(window.m_annotationWidth, width);
        QCOMPARE(window.m_toolManager->width(), width);
        QCOMPARE(optionsVM->currentWidth(), width);
        QCOMPARE(settings.loadWidthForTool(ToolId::Mosaic), width);
        QCOMPARE(settings.loadWidthForTool(ToolId::Pencil), 7);

        const QCursor cursor = window.cursor();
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

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
    QCOMPARE(window.m_annotationWidth, 7);
    QCOMPARE(window.m_toolManager->width(), 7);
    QCOMPARE(optionsVM->currentWidth(), 7);
}

void TestPinWindowStyleSync::testNonAnnotationEdgeHoverUsesCorrectResizeCursor()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));

    const QPoint leftPos(0, window.height() / 2);
    hoverAt(window, leftPos);
    QCOMPARE(window.cursor().shape(), Qt::SizeHorCursor);

    const QPoint topPos(window.width() / 2, 0);
    hoverAt(window, topPos);
    QCOMPARE(window.cursor().shape(), Qt::SizeVerCursor);

    const QPoint cornerPos(0, 0);
    hoverAt(window, cornerPos);
    QCOMPARE(window.cursor().shape(), Qt::SizeFDiagCursor);
}

void TestPinWindowStyleSync::testOverlayRestoreReturnsArrowToolCursor()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    ensureAnnotationTools(window);

    enterAnnotationTool(window, ToolId::Arrow);

    const QPoint bodyPos(70, 40);
    window.restoreAnnotationCursorAt(bodyPos);
    QCOMPARE(window.cursor().shape(), Qt::CrossCursor);

    authority.submitWidgetRequest(
        &window, QStringLiteral("floating.overlay.toolbar"), CursorRequestSource::Overlay,
        CursorStyleSpec::fromShape(Qt::ArrowCursor));
    cursorManager.reapplyCursorForWidget(&window);
    QCOMPARE(window.cursor().shape(), Qt::ArrowCursor);

    authority.clearWidgetRequest(&window, QStringLiteral("floating.overlay.toolbar"));
    window.restoreAnnotationCursorAt(bodyPos);
    QCOMPARE(window.cursor().shape(), Qt::CrossCursor);
}

void TestPinWindowStyleSync::testPolylineReleaseRecomputesHoverCursor()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));

    ensureAnnotationTools(window);

    enterAnnotationTool(window, ToolId::Arrow);

    auto polyline = std::make_unique<PolylineAnnotation>(
        QVector<QPoint>{QPoint(40, 40), QPoint(100, 40), QPoint(120, 80)},
        Qt::green, 3);
    window.m_annotationLayer->addItem(std::move(polyline));
    window.m_annotationLayer->setSelectedIndex(0);

    const QPoint bodyPos(70, 40);
    QVERIFY(window.handlePolylineAnnotationPress(bodyPos));
    QVERIFY(window.m_isPolylineDragging);

    QVERIFY(window.handlePolylineAnnotationRelease(bodyPos));
    verifyMoveCursor(window.cursor());
}

void TestPinWindowStyleSync::testReleaseOverFloatingToolbarFinishesWindowDrag()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    window.showToolbar();
    QVERIFY(window.m_toolbar);
    QVERIFY(window.m_toolbar->isVisible());

    window.m_isDragging = true;
    const QPoint globalPos = window.m_toolbar->geometry().center();
    QVERIFY(window.isGlobalPosOverFloatingUi(globalPos));

    const QPoint localPos = window.mapFromGlobal(globalPos);
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             localPos,
                             globalPos,
                             Qt::LeftButton,
                             Qt::NoButton,
                             Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &releaseEvent);

    QVERIFY(!window.m_isDragging);
}

void TestPinWindowStyleSync::testAutomaticSavesPreserveEarlierImage_data()
{
    addSaveRouteRows();
}

void TestPinWindowStyleSync::testAutomaticSavesPreserveEarlierImage()
{
    QFETCH(bool, beautify);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "same.png");
    QPixmap red(24, 24), blue(24, 24);
    red.fill(Qt::red);
    blue.fill(Qt::blue);
    PinWindow first(red, QPoint(0, 0)), second(blue, QPoint(0, 0));
    QSignalSpy a(&first, &PinWindow::saveCompleted), b(&second, &PinWindow::saveCompleted);
    savePin(first, beautify);
    savePin(second, beautify);
    // Saves finish off the GUI thread (#353).
    QTRY_COMPARE(a.count(), 1);
    QTRY_COMPARE(b.count(), 1);
    const QString firstPath = a.first().at(1).toString();
    const QString secondPath = b.first().at(1).toString();
    QVERIFY(firstPath != secondPath);
    QCOMPARE(QImage(firstPath).pixelColor(12, 12), QColor(Qt::red));
    QCOMPARE(QImage(secondPath).pixelColor(12, 12), QColor(Qt::blue));
}

namespace {
class ScopedCloseProtection
{
public:
    ScopedCloseProtection() { settings.saveProtectUnsavedEdits(true); }
    ~ScopedCloseProtection() { settings.saveProtectUnsavedEdits(previous); }
private:
    PinWindowSettingsManager& settings = PinWindowSettingsManager::instance();
    bool previous = settings.loadProtectUnsavedEdits();
};

QObject* closeButton(const QString& name)
{
    for (auto* window : QGuiApplication::topLevelWindows()) {
        auto* view = qobject_cast<QQuickView*>(window);
        if (view && view->isVisible() && view->rootObject()
            && view->rootObject()->objectName() == "pinCloseDialog") {
            return view->rootObject()->findChild<QObject*>(name);
        }
    }
    return nullptr;
}

void whenCloseButtonShown(QObject* context, const QString& name,
                          std::function<void(QObject*)> action)
{
    auto* timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, name, action] {
        if (auto* button = closeButton(name)) {
            timer->stop();
            timer->deleteLater();
            action(button);
        }
    });
    timer->start(10);
}

void chooseCloseAction(QObject* context, const QString& name)
{
    whenCloseButtonShown(context, name, [](QObject* button) {
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    });
}
} // namespace

void TestPinWindowStyleSync::closeChoiceBeforeWait()
{
    PinClosePrompt prompt;
    prompt.save();
    QTimer::singleShot(0, &prompt, &PinClosePrompt::cancel);
    QCOMPARE(prompt.waitForChoice(), PinClosePrompt::Save);
}

void TestPinWindowStyleSync::closeProtectsPendingPolyline()
{
    ScopedCloseProtection guard;
    PinWindowManager manager;
    auto* pin = manager.createPinWindow(createTestPixmap(), {}, false);
    ensureAnnotationTools(*pin);
    pin->handleToolbarToolSelected(static_cast<int>(ToolId::Arrow));
    for (QPoint point : {QPoint(10, 10), QPoint(60, 40)}) {
        pin->m_toolManager->handleMousePress(point);
        pin->m_toolManager->handleMouseRelease(point);
    }
    QVERIFY(pin->m_toolManager->isDrawing());
    chooseCloseAction(this, "cancelClose");
    QVERIFY(!manager.closeAllWindows());
    QVERIFY(pin->hasUnsavedEdits());
    chooseCloseAction(this, "discardEdits");
    QVERIFY(manager.closeAllWindows());
}

void TestPinWindowStyleSync::cancelClosePreservesCroppedPinAndRemainder()
{
    ScopedCloseProtection guard;
    PinWindowManager manager;
    auto* edited = manager.createPinWindow(createTestPixmap(), {}, false);
    manager.createPinWindow(createTestPixmap(), {}, false);
    edited->setZoomLevel(1.5);
    edited->setOpacity(0.5);
    QVERIFY(!edited->hasUnsavedEdits());
    edited->applyCrop(QRect(0, 0, 40, 40));
    QVERIFY(edited->hasUnsavedEdits());
    edited->undoCrop();
    QVERIFY(!edited->hasUnsavedEdits());
    edited->redoCrop();
    whenCloseButtonShown(this, "cancelClose", [&](QObject* button) {
        QCloseEvent repeated;
        QApplication::sendEvent(edited, &repeated);
        QVERIFY(!repeated.isAccepted());
        QVERIFY(!manager.closeAllWindows());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    });
    QVERIFY(!manager.closeAllWindows());
    QCOMPARE(manager.windowCount(), 2);

    static_cast<SnapTrayApplication*>(qApp)->setPinWindowManager(&manager);
    QEvent quit(QEvent::Quit);
    whenCloseButtonShown(this, "cancelClose", [](QObject* button) {
        auto* cancel = qobject_cast<QQuickItem*>(button);
        QVERIFY(cancel && cancel->window());
        cancel->forceActiveFocus();
        QTest::keyClick(cancel->window(), Qt::Key_Escape);
    });
    QApplication::sendEvent(qApp, &quit);
    QVERIFY(!quit.isAccepted());
    QCOMPARE(manager.windowCount(), 2);
    chooseCloseAction(this, "discardEdits");
    QVERIFY(manager.closeAllWindows());
}

void TestPinWindowStyleSync::closeWithUnchangedLayout_data()
{
    QTest::addColumn<bool>("save");
    QTest::newRow("save-at-content-size") << true;
    QTest::newRow("discard-with-dialog-open") << false;
}

void TestPinWindowStyleSync::closeWithUnchangedLayout()
{
    QFETCH(bool, save);
    ScopedCloseProtection guard;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto& settings = FileSettingsManager::instance();
    settings.saveScreenshotPath(dir.path());
    settings.saveAutoSaveScreenshots(true);
    settings.saveFilenameTemplate("layout.png");
    PinWindow pin(createTestPixmap(400, 100), {});
    pin.setAttribute(Qt::WA_DeleteOnClose, false);
    LayoutRegion left;
    left.index = 1;
    left.rect = left.originalRect = QRect(0, 0, 200, 100);
    left.image = createTestPixmap(200, 100).toImage();
    auto right = left;
    right.index = 2;
    right.rect = right.originalRect = left.rect.translated(200, 0);
    pin.setMultiRegionData({left, right});
    pin.showToolbar();
    pin.m_annotationLayer->addItem(std::make_unique<ShapeAnnotation>(
        QRect(40, 60, 40, 30), ShapeType::Rectangle, QColor(Qt::blue), 2, true));
    const auto expected = pin.getExportPixmapWithAnnotations().toImage();
    pin.showRegionLayoutDialog();
    QVERIFY(pin.isRegionLayoutMode());
    QVERIFY(!pin.m_regionLayoutManager->hasPendingChanges());
    QSignalSpy saved(&pin, &PinWindow::saveCompleted);
    chooseCloseAction(this, save ? "saveEdits" : "discardEdits");
    QVERIFY(pin.close());
    QVERIFY(!pin.isRegionLayoutMode());
    QVERIFY(pin.m_regionLayoutDialog.isNull());
    if (!save) {
        QCOMPARE(saved.count(), 0);
        return;
    }
    QCOMPARE(saved.count(), 1);
    QImage written(saved.first().at(1).toString());
    // macOS tags unlabelled pixels with the screen profile during export.
    // Compare the annotation pixels without applying a colour transform.
    written.setColorSpace(expected.colorSpace());
    QCOMPARE(written.convertToFormat(expected.format()), expected);
}

void TestPinWindowStyleSync::closeAllWithPendingRegionLayout()
{
    ScopedCloseProtection guard;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path());
    PinWindowManager manager;
    auto* pin = manager.createPinWindow(createTestPixmap(160, 40), {}, false);
    manager.createPinWindow(createTestPixmap(), {}, false);
    pin->setMultiRegionData({makeRegion(QRect(0, 0, 80, 40), Qt::red, 1),
                             makeRegion(QRect(80, 0, 80, 40), Qt::blue, 2)});
    pin->showRegionLayoutDialog();
    QVERIFY(pin->isRegionLayoutMode());
    auto* layout = pin->m_regionLayoutManager;
    QVERIFY(!pin->hasUnsavedEdits());
    layout->setArrangementMode(3); // Vertical
    layout->setArrangementGap(0);
    QVERIFY(pin->hasUnsavedEdits());
    layout->setArrangementMode(0); // Restore free arrangement
    QVERIFY(!pin->hasUnsavedEdits());
    layout->setArrangementMode(3);

    chooseCloseAction(pin, "cancelClose");
    QVERIFY(!manager.closeAllWindows());
    QCOMPARE(manager.windowCount(), 2);
    QVERIFY(pin->isRegionLayoutMode());
    QCOMPARE(layout->regions().at(1).rect, QRect(0, 40, 80, 40));

    QSignalSpy saved(&manager, &PinWindowManager::saveCompleted);
    layout->setArrangementGap(PinLayoutGeometry::MaxCanvasExtent);
    QVERIFY(!layout->arrangementValid());
    chooseCloseAction(pin, "saveEdits");
    QVERIFY(!manager.confirmApplicationQuit());
    QVERIFY(pin->isRegionLayoutMode());
    QCOMPARE(saved.count(), 0);

    layout->setArrangementGap(0);
    chooseCloseAction(pin, "saveEdits");
    QVERIFY(manager.closeAllWindows());
    QCOMPARE(manager.windowCount(), 0);
    QCOMPARE(saved.count(), 1);
    const QImage written(saved.first().at(1).toString());
    QCOMPARE(written.size(), QSize(80, 80));
    QCOMPARE(written.pixelColor(40, 20), QColor(Qt::red));
    QCOMPARE(written.pixelColor(40, 60), QColor(Qt::blue));
}

void TestPinWindowStyleSync::mergeInheritsUnsavedEdits_data()
{
    QTest::addColumn<bool>("edited");
    QTest::addColumn<bool>("draftLayout");
    QTest::newRow("clean sources") << false << false;
    QTest::newRow("one edited source") << true << false;
    QTest::newRow("unapplied layout in source") << false << true;
}

void TestPinWindowStyleSync::mergeInheritsUnsavedEdits()
{
    QFETCH(bool, edited);
    QFETCH(bool, draftLayout);
    ScopedCloseProtection guard;
    PinWindowManager manager;
    auto* first = manager.createPinWindow(createTestPixmap(), {});
    auto* second = manager.createPinWindow(createTestPixmap(), {});
    if (edited) {
        second->applyCrop(QRect(0, 0, 40, 40));
    }
    if (draftLayout) {
        second->setMultiRegionData({makeRegion(QRect(0, 0, 80, 40), Qt::red, 1),
                                    makeRegion(QRect(80, 0, 80, 40), Qt::red, 2)});
        second->enterRegionLayoutMode();
        second->m_regionLayoutManager->setArrangementMode(3);
    }
    first->mergePinsFromContextMenu();
    QCOMPARE(manager.windowCount(), 1);
    QCOMPARE(manager.windows().first()->hasUnsavedEdits(), edited || draftLayout);
}

void TestPinWindowStyleSync::drawPendingPolyline(PinWindow* pin)
{
    pin->m_toolManager->setColor(Qt::blue);
    for (const QPoint point : {QPoint(10, 10), QPoint(60, 80), QPoint(100, 20)}) {
        pin->m_toolManager->handleMousePress(point);
        pin->m_toolManager->handleMouseRelease(point);
    }
    QVERIFY(pin->m_toolManager->isDrawing());
}

void TestPinWindowStyleSync::mergePreservesPendingPolyline()
{
    ScopedCloseProtection guard;
    PinWindowManager manager;
    auto* first = manager.createPinWindow(createTestPixmap(), {});
    auto* second = manager.createPinWindow(createTestPixmap(), {});
    if (!second->m_toolManager) second->initializeAnnotationComponents();
    second->handleToolbarToolSelected(static_cast<int>(ToolId::Arrow));
    drawPendingPolyline(second);
    first->mergePinsFromContextMenu();
    QCOMPARE(manager.windowCount(), 1);
    auto* merged = manager.windows().first();
    const QImage image = merged->m_originalPixmap.toImage();
    bool foundBlue = false;
    for (int y = 0; y < image.height() && !foundBlue; ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            if (color.blue() > color.red()) {
                foundBlue = true;
                break;
            }
        }
    }
    QVERIFY(foundBlue);
    QVERIFY(merged->hasUnsavedEdits());
}

void TestPinWindowStyleSync::closeAllDuringSave_data()
{
    QTest::addColumn<bool>("beautify");
    QTest::newRow("normal") << false;
    QTest::newRow("beautified") << true;
}

void TestPinWindowStyleSync::closeAllDuringSave()
{
    QFETCH(bool, beautify);
    auto& settings = PinWindowSettingsManager::instance();
    const bool protect = settings.loadProtectUnsavedEdits();
    const bool nativeDisabled = qApp->testAttribute(Qt::AA_DontUseNativeDialogs);
    const bool autoSave = FileSettingsManager::instance().loadAutoSaveScreenshots();
    const auto restore = qScopeGuard([&] {
        settings.saveProtectUnsavedEdits(protect);
        FileSettingsManager::instance().saveAutoSaveScreenshots(autoSave);
        qApp->setAttribute(Qt::AA_DontUseNativeDialogs, nativeDisabled);
    });
    settings.saveProtectUnsavedEdits(false);
    FileSettingsManager::instance().saveAutoSaveScreenshots(false);
    qApp->setAttribute(Qt::AA_DontUseNativeDialogs);
    PinWindowManager manager;
    auto* pin = manager.createPinWindow(createTestPixmap(), {});
    manager.createPinWindow(createTestPixmap(), {});
    bool blocked = false;
    QTimer::singleShot(0, pin, [&] {
        if (auto* picker = pin->findChild<QFileDialog*>()) {
            blocked = !manager.closeAllWindows() && manager.windows().contains(pin);
            static_cast<QDialog*>(picker)->reject();
        }
    });
    if (beautify) pin->onBeautifySave(BeautifySettings{});
    else pin->saveToFile();
    QVERIFY(blocked);
    QVERIFY(manager.closeAllWindows());
}

void TestPinWindowStyleSync::savedMosaicZoom_data()
{
    QTest::addColumn<bool>("stroke");
    QTest::newRow("stroke") << true;
    QTest::newRow("rectangle") << false;
}

void TestPinWindowStyleSync::savedMosaicZoom()
{
    QFETCH(bool, stroke);
    ScopedCloseProtection guard;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path());
    PinWindow window(createTestPixmap(), {});
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.initializeAnnotationComponents();
    auto* layer = window.m_annotationLayer;
    if (stroke) {
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{31, 29}, {75, 61}}, window.m_sharedSourcePixmap, 9));
    } else {
        layer->addItem(std::make_unique<MosaicRectAnnotation>(
            QRect(31, 29, 44, 32), window.m_sharedSourcePixmap));
    }
    QSignalSpy saved(&window, &PinWindow::saveCompleted);
    window.saveToFile();
    QTRY_COMPARE(saved.count(), 1);
    QVERIFY(!window.hasUnsavedEdits());
    window.setZoomLevel(0.65);
    QCOMPARE(window.zoomLevel(), 0.65);
    QVERIFY(!window.hasUnsavedEdits());

    // Saving a projected mask must also survive zoom while the write is pending.
    window.saveToFile();
    window.setZoomLevel(2.25);
    QCOMPARE(window.zoomLevel(), 2.25);
    QTRY_COMPARE(saved.count(), 2);
    QVERIFY(!window.hasUnsavedEdits());
    layer->itemAt(0)->translate(QPointF(1, 0));
    QVERIFY(window.hasUnsavedEdits());
    window.resetZoom();
    QVERIFY(window.hasUnsavedEdits());
    window.setZoomLevel(2.25);
    layer->itemAt(0)->translate(QPointF(-1, 0));
    QVERIFY(!window.hasUnsavedEdits());
    layer->undo();
    QVERIFY(window.hasUnsavedEdits());
    layer->redo();
    QVERIFY(!window.hasUnsavedEdits());
    QVERIFY(window.close());
}

void TestPinWindowStyleSync::saveOnCloseCanRetry()
{
    const bool previous = qApp->testAttribute(Qt::AA_DontUseNativeDialogs);
    qApp->setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard([previous] {
        qApp->setAttribute(Qt::AA_DontUseNativeDialogs, previous);
    });
    ScopedCloseProtection guard;
    PinWindow window(createTestPixmap(), {});
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.applyCrop(QRect(0, 0, 40, 40));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile blocker(dir.filePath("file"));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    auto& settings = FileSettingsManager::instance();
    settings.saveAutoSaveScreenshots(true);
    settings.saveScreenshotPath(blocker.fileName() + "/sub");
    QSignalSpy failed(&window, &PinWindow::saveFailed);
    settings.saveAutoSaveScreenshots(false);
    QTimer pickerPoll;
    connect(&pickerPoll, &QTimer::timeout, this, [&] {
        if (auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            pickerPoll.stop();
            static_cast<QDialog*>(picker)->reject();
        }
    });
    whenCloseButtonShown(this, "saveEdits", [&](QObject* saveButton) {
        pickerPoll.start(10);
        QVERIFY(QMetaObject::invokeMethod(saveButton, "clicked"));
    });
    QVERIFY(!window.close());
    QVERIFY(window.hasUnsavedEdits());
    QCOMPARE(failed.count(), 0);

    settings.saveAutoSaveScreenshots(true);
    chooseCloseAction(this, "saveEdits");
    QVERIFY(!window.close());
    QCOMPARE(failed.count(), 1);
    QVERIFY(window.hasUnsavedEdits());

    settings.saveScreenshotPath(dir.path());
    QSignalSpy saved(&window, &PinWindow::saveCompleted);
    chooseCloseAction(this, "saveEdits");
    QVERIFY(window.close());
    QCOMPARE(saved.count(), 1);
    window.show();
    window.undoCrop();
    QVERIFY(window.hasUnsavedEdits());
    window.applyCrop(QRect(0, 0, 40, 40));
    QVERIFY(!window.hasUnsavedEdits());
    saved.clear();
    window.saveToFile();
    QVERIFY(window.m_exportRunner->isBusy());
    QVERIFY(window.close());
    QCOMPARE(saved.count(), 1);
    QVERIFY(!window.hasUnsavedEdits());
}

void TestPinWindowStyleSync::closeDuringFailedSaveOrClipboardRender()
{
    REQUIRE_DISPOSABLE_CLIPBOARD();
    ScopedCloseProtection guard;
    PinWindow window(createTestPixmap(), {});
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile blocker(dir.filePath("file"));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    enableAutoSave(blocker.fileName() + "/sub");
    window.saveToFile();
    QVERIFY(window.m_exportRunner->isBusy());
    QVERIFY(!window.close());
    QVERIFY(!window.hasUnsavedEdits());

    window.applyCrop(QRect(0, 0, 40, 40));
    window.onBeautifyCopy(BeautifySettings{});
    QVERIFY(window.m_exportRunner->isBusy());
    QTimer poll;
    connect(&poll, &QTimer::timeout, this, [&poll] {
        if (auto* discard = closeButton("discardEdits")) {
            poll.stop();
            QVERIFY(QMetaObject::invokeMethod(discard, "clicked"));
        }
    });
    poll.start(5);
    QVERIFY(window.close());
    QVERIFY(!poll.isActive());
}

void TestPinWindowStyleSync::beautifiedFileCopySurvivesPinDestruction()
{
#ifndef CLIPBOARD_PROBE_PATH
    QSKIP("Requires the private X11 clipboard test");
#else
    if (qEnvironmentVariable("SNAPTRAY_TEST_X11_CLIPBOARD") != "1"
        || QGuiApplication::platformName() != QStringLiteral("xcb"))
        QSKIP("Requires a private Xvfb clipboard");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto previousData = qgetenv("XDG_DATA_HOME");
    const auto previousAppImage = qgetenv("APPIMAGE");
    auto& settings = FileSettingsManager::instance();
    const auto previousMode = settings.clipboardImageMode();
    const auto restore = qScopeGuard([&] {
        settings.setClipboardImageMode(previousMode);
        if (previousData.isNull()) qunsetenv("XDG_DATA_HOME"); else qputenv("XDG_DATA_HOME", previousData);
        if (previousAppImage.isNull()) qunsetenv("APPIMAGE"); else qputenv("APPIMAGE", previousAppImage);
    });
    qputenv("XDG_DATA_HOME", dir.path().toUtf8());
    qputenv("APPIMAGE", CLIPBOARD_PROBE_PATH);
    settings.setClipboardImageMode(FileSettingsManager::ClipboardImageMode::ImageAndFile);
    auto* clipboard = QGuiApplication::clipboard();
    clipboard->setText(QStringLiteral("sentinel"));
    QCoreApplication::processEvents();
    {
        QPixmap source(160, 100);
        source.fill(Qt::red);
        PinWindow pin(source, {});
        pin.initializeAnnotationComponents();
        pin.m_annotationLayer->addItem(std::make_unique<ShapeAnnotation>(
            QRect(0, 0, 160, 100), ShapeType::Rectangle, Qt::black, 2, true));
        pin.m_annotationLayer->addItem(std::make_unique<TextBoxAnnotation>(
            QPointF(5, 5), QStringLiteral("Visible"), QFont(), Qt::white));
        BeautifySettings look;
        look.backgroundType = BeautifyBackgroundType::Transparent;
        look.padding = 12;
        look.cornerRadius = 0;
        look.shadowEnabled = false;
        pin.onBeautifyCopy(look);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!clipboard->mimeData()->urls().isEmpty(), 15000);
    const auto urls = clipboard->mimeData()->urls();
    QCOMPARE(urls.size(), 1);
    const QImage file = QImage(urls.first().toLocalFile()).convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(file.size(), QSize(184, 124));
    QCOMPARE(clipboard->image().convertToFormat(file.format()), file);
    QCOMPARE(file.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(file.pixelColor(90, 62), QColor(Qt::black));
    bool hasText = false;
    for (int y = 12; y < 112; ++y) {
        for (int x = 12; x < 172; ++x) {
            const QColor pixel = file.pixelColor(x, y);
            QCOMPARE(pixel.red(), pixel.green()); // the underlying red pixels are fully masked
            hasText |= pixel.red() > 0;
        }
    }
    QVERIFY(hasText);
    clipboard->setText(QStringLiteral("done"));
    QVERIFY(SnapTray::HistoryRecorder::instance().waitForIdleForTests());
#endif
}

void TestPinWindowStyleSync::sendImageCommitsPendingAnnotations_data()
{
    QTest::addColumn<bool>("text");
    QTest::newRow("text") << true;
    QTest::newRow("polyline") << false;
}

void TestPinWindowStyleSync::sendImageCommitsPendingAnnotations()
{
    QFETCH(bool, text);
    auto pin = arrowPin(createTestPixmap());
    const auto original = pin->imageForSending();
    QVERIFY(!original.isNull());
    if (text) {
        pin->m_textAnnotationEditor->startEditing({10, 10}, pin->rect(), Qt::blue);
        pin->m_textEditor->textEdit()->setPlainText("Send me");
    } else {
        drawPendingPolyline(pin.get());
    }
    QCOMPARE(pin->m_annotationLayer->itemCount(), size_t(0));
    const auto sent = pin->imageForSending();
    QCOMPARE(pin->m_annotationLayer->itemCount(), size_t(1));
    QVERIFY(!sent.isNull() && sent != original);
    QCOMPARE(pin->imageForSending(), sent);
}

void TestPinWindowStyleSync::lateTextEditSurvivesCloseDuringSave()
{
    ScopedCloseProtection guard;
    PinWindow window(createTestPixmap(), {});
    window.setAttribute(Qt::WA_DeleteOnClose, false);
    window.initializeAnnotationComponents();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path());
    connect(&window, &PinWindow::saveCompleted, &window, [&] {
        window.m_textAnnotationEditor->startEditing({10, 10}, window.rect(), Qt::blue);
        window.m_textEditor->textEdit()->setPlainText("Late edit");
    });
    window.saveToFile();
    QVERIFY(!window.close());
    QVERIFY(window.hasUnsavedEdits());
    QCOMPARE(window.m_annotationLayer->itemCount(), size_t(1));
}

void TestPinWindowStyleSync::testFilePinSaveNameMatchesImage_data()
{
    addSaveRouteRows();
}

void TestPinWindowStyleSync::testFilePinSaveNameMatchesImage()
{
    QFETCH(bool, beautify);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "{w}x{h}.{ext}");
    PinWindow window(createTestPixmap(400, 200), QPoint(0, 0));
    window.setKeepsSourceResolution(true);
    window.setZoomLevel(0.5);
    QSignalSpy saved(&window, &PinWindow::saveCompleted);

    savePin(window, beautify);
    QTRY_COMPARE(saved.count(), 1);
    const QString path = saved.first().at(1).toString();
    QCOMPARE(QFileInfo(path).fileName(), QStringLiteral("400x200.png"));
    QCOMPARE(QImage(path).size(), QSize(400, 200));
}

void TestPinWindowStyleSync::testSaveIsWrittenOffTheGuiThreadFromItsSnapshot_data()
{
    addSaveRouteRows();
}

// #353: a pin's save returns before the save is reported, writes the picture
// as it was when Save was pressed, and a second press meanwhile starts nothing.
void TestPinWindowStyleSync::testSaveIsWrittenOffTheGuiThreadFromItsSnapshot()
{
    QFETCH(bool, beautify);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "snapshot.png");
    PinWindow window(createTestPixmap(64, 64), QPoint(0, 0));
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);
    QSignalSpy saved(&window, &PinWindow::saveCompleted);
    QSignalSpy failed(&window, &PinWindow::saveFailed);

    savePin(window, beautify);
    QCOMPARE(saved.count(), 0);
    // An edit made while the file is written, and a second press.
    window.m_annotationLayer->addItem(std::make_unique<ShapeAnnotation>(
        QRect(0, 0, 64, 64), ShapeType::Rectangle, QColor(Qt::blue), 4, true));
    savePin(window, beautify);

    QTRY_COMPARE(saved.count(), 1);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(QImage(saved.first().at(1).toString()).pixelColor(32, 32), QColor(Qt::red));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);

    QVERIFY(window.hasUnsavedEdits());
    window.m_annotationLayer->undo();
    QVERIFY(!window.hasUnsavedEdits());
    window.m_annotationLayer->redo();
    QVERIFY(window.hasUnsavedEdits());

    // Once it has finished, the next save takes the edited picture.
    savePin(window, beautify);
    QTRY_COMPARE(saved.count(), 2);
    QVERIFY(!window.hasUnsavedEdits());
    QCOMPARE(failed.count(), 0);
    QCOMPARE(QImage(saved.last().at(1).toString()).pixelColor(32, 32), QColor(Qt::blue));
}

void TestPinWindowStyleSync::testClosingAPinMidSaveStillReportsIt_data()
{
    addSaveRouteRows();
}

// #353: a pin closed while its save is written waits for it and reports it
// exactly once, with the picture it had when Save was pressed.
void TestPinWindowStyleSync::testClosingAPinMidSaveStillReportsIt()
{
    QFETCH(bool, beautify);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "closing.png");
    auto* window = new PinWindow(createTestPixmap(1600, 1200), QPoint(0, 0));
    QSignalSpy saved(window, &PinWindow::saveCompleted);
    QSignalSpy failed(window, &PinWindow::saveFailed);
    savePin(*window, beautify);
    QCOMPARE(saved.count(), 0);

    delete window;
    QCOMPARE(saved.count(), 1);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(QImage(saved.first().at(1).toString()).pixelColor(800, 600), QColor(Qt::red));
    QCoreApplication::sendPostedEvents();
    QCOMPARE(saved.count(), 1);
}

void TestPinWindowStyleSync::testFailedSaveIsReported_data()
{
    addSaveRouteRows();
}

// #353: a save that cannot be written is reported as failed, never as saved,
// and the pin can try again.
void TestPinWindowStyleSync::testFailedSaveIsReported()
{
    QFETCH(bool, beautify);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString blocker = dir.filePath(QStringLiteral("file"));
    {
        QFile file(blocker);
        QVERIFY(file.open(QIODevice::WriteOnly));
    }
    enableAutoSave(blocker + QStringLiteral("/sub"), "failed.png");
    PinWindow window(createTestPixmap(32, 32), QPoint(0, 0));
    QSignalSpy saved(&window, &PinWindow::saveCompleted);
    QSignalSpy failed(&window, &PinWindow::saveFailed);

    savePin(window, beautify);
    QTRY_COMPARE(failed.count(), 1);
    QCOMPARE(saved.count(), 0);
    QVERIFY(!window.m_exportRunner->isBusy());
    savePin(window, beautify);
    QTRY_COMPARE(failed.count(), 2);
    QCOMPARE(saved.count(), 0);
}

// #353: a Beautify copy and a save share one job at a time, and a copy made
// while the beautified picture renders is not overwritten by it.
void TestPinWindowStyleSync::testBeautifyCopyBlocksSaveAndYieldsToANewerCopy()
{
    REQUIRE_DISPOSABLE_CLIPBOARD();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "blocked.png");
    PinWindow window(createTestPixmap(64, 64), QPoint(0, 0));
    QSignalSpy saved(&window, &PinWindow::saveCompleted);
    QSignalSpy failed(&window, &PinWindow::saveFailed);
    const QImage clipboardBefore = QGuiApplication::clipboard()->image();

    window.onBeautifyCopy(BeautifySettings());
    QVERIFY(window.m_exportRunner->isBusy());
    window.saveToFile(); // rejected: the copy is still rendering
    // Another copy requested meanwhile (as a plain Copy would).
    PlatformFeatures::reserveClipboardRequest();

    QTRY_VERIFY(!window.m_exportRunner->isBusy());
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCOMPARE(saved.count(), 0);
    QCOMPARE(failed.count(), 0);
    QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    // The stale beautified picture was dropped, not written to the clipboard.
    QCOMPARE(QGuiApplication::clipboard()->image(), clipboardBefore);
}

// #353: on quit, closing a pin no longer deletes it, so the manager finishes
// a save still being written instead of leaving it half-written.
void TestPinWindowStyleSync::testQuittingFinishesASaveInFlight()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    enableAutoSave(dir.path(), "quit.png");
    auto* manager = new PinWindowManager;
    QPointer<PinWindow> window =
        manager->createPinWindow(createTestPixmap(3000, 2000), QPoint(0, 0), false);
    QVERIFY(window);
    QSignalSpy saved(window.data(), &PinWindow::saveCompleted);
    window->saveToFile();

    delete manager;
    // Published, with no staging file left, and not reported to a UI that
    // is going away.
    const QStringList files = QDir(dir.path()).entryList(QDir::Files | QDir::Hidden);
    QCOMPARE(files.size(), 1);
    QCOMPARE(QImage(dir.filePath(files.first())).pixelColor(1500, 1000), QColor(Qt::red));
    QCOMPARE(saved.count(), 0);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    delete window.data();
}

void TestPinWindowStyleSync::testMosaicGaussianCoversHiDpiRegion()
{
    QPixmap display(200, 240);
    display.fill(Qt::red);
    display.setDevicePixelRatio(2.0);
    const QPixmap source = PinWindow::buildUnorientedDisplaySource(display, 90, false, false);
    QCOMPARE(source.size(), QSize(240, 200));
    const QRect rect(40, 10, 40, 30);
    MosaicRectAnnotation annotation(rect, std::make_shared<const QPixmap>(source),
                                     12, MosaicBlurType::Gaussian);
    QImage output(source.size(), QImage::Format_ARGB32);
    output.setDevicePixelRatio(2.0);
    output.fill(Qt::transparent);
    { QPainter painter(&output); annotation.draw(painter); }
    for (int y = rect.y() * 2; y < (rect.y() + rect.height()) * 2; ++y)
        for (int x = rect.x() * 2; x < (rect.x() + rect.width()) * 2; ++x)
            QCOMPARE(output.pixelColor(x, y), QColor(Qt::red));
}

void TestPinWindowStyleSync::testUnorientedDisplaySourceUndoesRotation()
{
    QPixmap rotatedDisplay(100, 200);
    rotatedDisplay.fill(Qt::red);
    rotatedDisplay.setDevicePixelRatio(1.0);

    const QPixmap annotationSource = PinWindow::buildUnorientedDisplaySource(
        rotatedDisplay, 90, false, false);
    QCOMPARE(annotationSource.size(), QSize(200, 100));
}

void TestPinWindowStyleSync::testUnorientedDisplaySourceUndoesFlip()
{
    QPixmap flippedDisplay(200, 100);
    flippedDisplay.fill(Qt::transparent);
    {
        QPainter painter(&flippedDisplay);
        painter.fillRect(QRect(0, 0, 100, 100), Qt::red);
        painter.fillRect(QRect(100, 0, 100, 100), Qt::green);
    }
    flippedDisplay.setDevicePixelRatio(1.0);

    const QPixmap annotationSource = PinWindow::buildUnorientedDisplaySource(
        flippedDisplay, 0, true, false);
    QCOMPARE(annotationSource.size(), QSize(200, 100));
    const QImage restored = annotationSource.toImage();
    QCOMPARE(restored.pixelColor(25, 50), QColor(Qt::green));
    QCOMPARE(restored.pixelColor(175, 50), QColor(Qt::red));
}

void TestPinWindowStyleSync::testUnorientedDisplaySourceRestoresCombinedOrientation()
{
    QPixmap annotation(200, 100);
    annotation.fill(Qt::transparent);
    {
        QPainter painter(&annotation);
        painter.fillRect(QRect(0, 0, 100, 50), Qt::red);
        painter.fillRect(QRect(100, 0, 100, 50), Qt::green);
        painter.fillRect(QRect(0, 50, 100, 50), Qt::blue);
        painter.fillRect(QRect(100, 50, 100, 50), Qt::yellow);
    }

    QTransform orientation;
    orientation.rotate(90);
    orientation.scale(-1.0, 1.0);
    const QPixmap display = annotation.transformed(
        orientation, Qt::SmoothTransformation);
    const QPixmap restored = PinWindow::buildUnorientedDisplaySource(
        display, 90, true, false);

    QCOMPARE(restored.size(), annotation.size());
    const QImage restoredImage = restored.toImage();
    QCOMPARE(restoredImage.pixelColor(25, 25), QColor(Qt::red));
    QCOMPARE(restoredImage.pixelColor(175, 25), QColor(Qt::green));
    QCOMPARE(restoredImage.pixelColor(25, 75), QColor(Qt::blue));
    QCOMPARE(restoredImage.pixelColor(175, 75), QColor(Qt::yellow));
}

void TestPinWindowStyleSync::testLiveCaptureVersionGate_data()
{
    QTest::addColumn<int>("build");
    QTest::addColumn<bool>("supported");
    QTest::newRow("1809") << 17763 << false;
    QTest::newRow("1909") << 18363 << false;
    QTest::newRow("2004") << 19041 << true;
    QTest::newRow("22H2") << 19045 << true;
    QTest::newRow("Windows11") << 22000 << true;
}

void TestPinWindowStyleSync::testLiveCaptureVersionGate()
{
    QFETCH(int, build);
    QFETCH(bool, supported);
    // Scope the simulated platform to this test process; no native capture is
    // started. Restore even if an assertion exits the test early.
    auto& capabilities = const_cast<SnapTray::PlatformCapabilities&>(
        PlatformFeatures::instance().capabilities());
    const auto saved = capabilities;
    const auto restore = qScopeGuard([&] { capabilities = saved; });
    capabilities = SnapTray::capabilitiesForPlatform(SnapTray::PlatformKind::Windows,
        SnapTray::DisplayServerKind::Unknown,
        QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, build));
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    window.setSourceRegion(QRect(screen->geometry().topLeft(), QSize(100, 80)), screen);
    QContextMenuEvent context(QContextMenuEvent::Mouse, QPoint(1, 1), QPoint(1, 1));
    window.contextMenuEvent(&context);
    QVERIFY(window.m_startLiveAction);
    QCOMPARE(window.m_startLiveAction->isEnabled(), supported);
    window.m_contextMenu->hide();
    if (!supported) {
        QVERIFY(window.m_startLiveAction->text().contains("2004"));
        window.startLiveCapture();
        QVERIFY(!window.m_captureEngine);
        QVERIFY(!window.m_isLiveMode);
        QKeyEvent key(QEvent::KeyPress, Qt::Key_L, Qt::NoModifier);
        window.keyPressEvent(&key);
        QVERIFY(!window.m_captureEngine);
        QVERIFY(!window.m_isLiveMode);
    }
}

void TestPinWindowStyleSync::testPopupRestoreReturnsMosaicCursor()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    ensureAnnotationTools(window);

    window.m_toolManager->setCurrentTool(ToolId::Mosaic);
    window.m_toolManager->setWidth(20);
    cursorManager.updateToolCursorForWidget(&window);
    cursorManager.reapplyCursorForWidget(&window);

    const QCursor toolCursor = window.cursor();
    QVERIFY(!toolCursor.pixmap().isNull());

    authority.submitWidgetRequest(
        &window, QStringLiteral("floating.popup"), CursorRequestSource::Popup,
        CursorStyleSpec::fromShape(Qt::ArrowCursor));
    cursorManager.reapplyCursorForWidget(&window);
    QCOMPARE(window.cursor().shape(), Qt::ArrowCursor);

    authority.clearWidgetRequest(&window, QStringLiteral("floating.popup"));
    cursorManager.reapplyCursorForWidget(&window);

    QCOMPARE(window.cursor().pixmap().cacheKey(), toolCursor.pixmap().cacheKey());
    QCOMPARE(window.cursor().hotSpot(), toolCursor.hotSpot());
}

void TestPinWindowStyleSync::testTemporaryToolbarHideRestoresEmojiPicker()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));

    ensureAnnotationTools(window);

    auto* popup = new HeadlessEmojiPickerPopup(&window);
    popup->showAt(QRect(QPoint(10, 10), QSize(1, 1)));
    window.m_emojiPickerPopup = popup;

    window.showToolbar();
    QVERIFY(window.isToolbarVisible());

    enterAnnotationTool(window, ToolId::EmojiSticker);

    QVERIFY(window.m_emojiPickerPopup->isVisible());

    window.hideToolbarPreservingToolState();
    QVERIFY(!window.isToolbarVisible());
    QVERIFY(!window.m_emojiPickerPopup->isVisible());

    window.showToolbar();
    QVERIFY(window.isToolbarVisible());
    QVERIFY(window.m_emojiPickerPopup->isVisible());
    QCOMPARE(window.m_currentToolId, ToolId::EmojiSticker);
}

void TestPinWindowStyleSync::testExplicitToolbarHideClearsEmojiToolState()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));

    ensureAnnotationTools(window);

    auto* popup = new HeadlessEmojiPickerPopup(&window);
    popup->showAt(QRect(QPoint(10, 10), QSize(1, 1)));
    window.m_emojiPickerPopup = popup;

    window.showToolbar();
    enterAnnotationTool(window, ToolId::EmojiSticker);

    window.hideToolbar();
    QVERIFY(!window.isToolbarVisible());
    QCOMPARE(window.m_currentToolId, ToolId::Selection);

    window.showToolbar();
    QVERIFY(window.isToolbarVisible());
    QVERIFY(!window.m_emojiPickerPopup->isVisible());
    QCOMPARE(window.m_currentToolId, ToolId::Selection);
}

void TestPinWindowStyleSync::testOutsideClickHidesEmojiPickerWithToolbar()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));

    openHeadlessEmojiPicker(window);

    QVERIFY(window.isToolbarVisible());
    QVERIFY(window.m_annotationMode);
    QVERIFY(window.m_emojiPickerPopup->isVisible());

    QWidget outsideTarget;
    outsideTarget.setAttribute(Qt::WA_DontShowOnScreen, true);
    outsideTarget.setGeometry(window.frameGeometry().right() + 200,
                              window.frameGeometry().bottom() + 200,
                              40, 40);
    outsideTarget.show();
    QTest::qWait(kToolbarOutsideClickGuardMs);

    const QPoint localPos(5, 5);
    const QPoint globalPos = outsideTarget.mapToGlobal(localPos);
    QMouseEvent pressEvent(QEvent::MouseButtonPress,
                           localPos,
                           globalPos,
                           Qt::LeftButton,
                           Qt::LeftButton,
                           Qt::NoModifier);
    QCoreApplication::sendEvent(&outsideTarget, &pressEvent);
    QCoreApplication::processEvents();

    QTRY_VERIFY(!window.isToolbarVisible());
    QTRY_VERIFY(!window.m_emojiPickerPopup->isVisible());
}

void TestPinWindowStyleSync::testApplicationDeactivateHidesEmojiPickerWithToolbar()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));

    openHeadlessEmojiPicker(window);

    QVERIFY(window.isToolbarVisible());
    QVERIFY(window.m_annotationMode);
    QVERIFY(window.m_emojiPickerPopup->isVisible());

    window.handleApplicationStateChanged(Qt::ApplicationInactive);

    QVERIFY(!window.isToolbarVisible());
    QVERIFY(!window.m_emojiPickerPopup->isVisible());
    QCOMPARE(window.m_currentToolId, ToolId::EmojiSticker);
}

void TestPinWindowStyleSync::testBeautifyPanelMarksToolbarButtonActive()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    window.showToolbar();

    QVERIFY(window.m_toolbar);
    window.showBeautifyPanel();

    QCOMPARE(window.m_toolbar->viewModel()->activeTool(),
             static_cast<int>(ToolId::Beautify));
}

void TestPinWindowStyleSync::testSelectingBeautifyClearsPreviousToolSelection()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));

    ensureAnnotationTools(window);

    window.showToolbar();
    enterAnnotationTool(window, ToolId::Crop);
    window.m_toolbar->viewModel()->setActiveTool(static_cast<int>(ToolId::Crop));

    window.showBeautifyPanel();
    QVERIFY(!window.isAnnotationMode());
    QCOMPARE(window.m_currentToolId, ToolId::Selection);
    QCOMPARE(window.m_toolbar->viewModel()->activeTool(),
             static_cast<int>(ToolId::Beautify));

    QVERIFY(window.m_beautifyPanel);
    window.m_beautifyPanel->hide();
    window.syncToolbarActiveButtonForVisibleState();

    QCOMPARE(window.m_toolbar->viewModel()->activeTool(), -1);
}

void TestPinWindowStyleSync::testSelectingOtherToolbarToolDismissesBeautifyPanel()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    window.showToolbar();
    window.showBeautifyPanel();

    QVERIFY(window.m_beautifyPanel);
    QVERIFY(window.m_beautifyPanel->isVisible());

    window.m_toolbar->viewModel()->handleButtonClicked(static_cast<int>(ToolId::Crop));

    QVERIFY(!window.m_beautifyPanel->isVisible());
    QCOMPARE(window.m_toolbar->viewModel()->activeTool(),
             static_cast<int>(ToolId::Crop));
}

void TestPinWindowStyleSync::testTriggeringToolbarActionDismissesBeautifyPanel()
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    window.showToolbar();
    window.showBeautifyPanel();

    QVERIFY(window.m_beautifyPanel);
    QVERIFY(window.m_beautifyPanel->isVisible());

    window.m_toolbar->viewModel()->handleButtonClicked(static_cast<int>(ToolId::Undo));

    QVERIFY(!window.m_beautifyPanel->isVisible());
    QCOMPARE(window.m_toolbar->viewModel()->activeTool(), -1);
}

void TestPinWindowStyleSync::verifyShortcutDismissesBeautifyPanel(Qt::Key key)
{
    PinWindow window(createTestPixmap(), QPoint(0, 0));
    window.showToolbar();
    window.showBeautifyPanel();

    QVERIFY(window.isToolbarVisible());
    QVERIFY(window.m_beautifyPanel);
    QVERIFY(window.m_beautifyPanel->isVisible());

    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &event);

    QVERIFY(!window.isToolbarVisible());
    QVERIFY(!window.m_beautifyPanel->isVisible());
}

void TestPinWindowStyleSync::testSpaceShortcutDismissesBeautifyPanelWithToolbar()
{
    verifyShortcutDismissesBeautifyPanel(Qt::Key_Space);
}

void TestPinWindowStyleSync::testEscapeShortcutDismissesBeautifyPanelWithToolbar()
{
    verifyShortcutDismissesBeautifyPanel(Qt::Key_Escape);
}

void TestPinWindowStyleSync::testRegionLayoutMoveCursorUsesAuthority()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    auto& authority = CursorAuthority::instance();

    LayoutRegion region = makeRegion(QRect(20, 20, 80, 60), Qt::blue, 1);
    region.color = Qt::green;

    window.setMultiRegionData({region});
    window.enterRegionLayoutMode();
    QVERIFY(window.isRegionLayoutMode());

    const QPoint localPos = region.rect.center();
    hoverAt(window, localPos);

    QCOMPARE(authority.resolvedSourceForWidget(&window), CursorRequestSource::LayoutMode);
    QCOMPARE(authority.resolvedStyleForWidget(&window).styleId, CursorStyleId::Move);
    verifyMoveCursor(window.cursor());
}

void TestPinWindowStyleSync::testRegionLayoutRotatedHandleUsesVisualCursorDirection()
{
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    auto& authority = CursorAuthority::instance();

    const LayoutRegion region = makeRegion(QRect(0, 0, 240, 160), Qt::blue, 1);

    window.rotateRight();
    window.setMultiRegionData({region});
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->selectRegion(0);

    const QPoint modelTop(region.rect.center().x(), region.rect.top());
    const QPoint viewTop = window.regionLayoutViewTransform(QSize(240, 160))
                               .map(QPointF(modelTop)).toPoint();
    QCOMPARE(window.regionLayoutHandleAtWidget(viewTop), ResizeHandler::Edge::Top);

    hoverAt(window, viewTop);

    QCOMPARE(authority.resolvedSourceForWidget(&window), CursorRequestSource::LayoutMode);
    QCOMPARE(authority.resolvedStyleForWidget(&window).styleId,
             CursorStyleId::ResizeHorizontal);
}

void TestPinWindowStyleSync::testLinuxBypassPinDoesNotBecomeToolbarTransientParent()
{
#ifndef Q_OS_LINUX
    QSKIP("Linux-only toolbar transient-parent policy.");
#else
    PinWindow window(createTestPixmap(), QPoint(0, 0), nullptr, false, false);
    QVERIFY(window.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));

    window.showPreparedWindow();
    QCoreApplication::processEvents();
    QVERIFY(window.windowHandle());

    SnapTray::QmlWindowedToolbar toolbar;
    toolbar.setAssociatedWidgets(&window, nullptr);
    toolbar.show();
    QCoreApplication::processEvents();

    QVERIFY(toolbar.window());
    QVERIFY(toolbar.window()->transientParent() != window.windowHandle());

    toolbar.close();
    window.close();
#endif
}

void TestPinWindowStyleSync::testLongScreenshotAnnotationToolbar()
{
    PinWindowManager manager;
    const auto pixmap = createTestPixmap(800, 30000);
    const auto placement = computeInitialPinWindowPlacement(pixmap, QRect(0, 0, 1920, 1080));
    auto* pin = manager.createPinWindow(pixmap, placement.position, true, placement.zoomLevel);
    pin->toggleToolbar();
    QCoreApplication::processEvents();
    QVERIFY(pin->isToolbarVisible());
    QCOMPARE(pin->size(), placement.displaySize);
    pin->toggleToolbar();
    QVERIFY(!pin->isToolbarVisible());
}

void TestPinWindowStyleSync::testLinuxBypassPinReceivesSpaceShortcutAfterShow()
{
#ifndef Q_OS_LINUX
    QSKIP("Linux-only pin focus policy.");
#else
    PinWindow window(createTestPixmap(), QPoint(0, 0), nullptr, false, false);
    QVERIFY(window.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));

    window.showPreparedWindow();
    window.showToolbar();
    QCoreApplication::processEvents();
    QVERIFY(window.isToolbarVisible());
    QTRY_COMPARE_WITH_TIMEOUT(QApplication::focusWidget(), &window, 1000);

    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Space);
    QCoreApplication::processEvents();
    QVERIFY(!window.isToolbarVisible());

    window.close();
#endif
}

void TestPinWindowStyleSync::testLinuxBypassPinReceivesSpaceShortcutAfterClickFocus()
{
#ifndef Q_OS_LINUX
    QSKIP("Linux-only pin focus policy.");
#else
    PinWindow window(createTestPixmap(), QPoint(0, 0), nullptr, false, false);
    QVERIFY(window.windowFlags().testFlag(Qt::X11BypassWindowManagerHint));

    window.showPreparedWindow();
    window.showToolbar();
    QCoreApplication::processEvents();
    QVERIFY(window.isToolbarVisible());

    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
    QCoreApplication::processEvents();
    QCOMPARE(QApplication::focusWidget(), &window);

    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Space);
    QCoreApplication::processEvents();
    QVERIFY(!window.isToolbarVisible());

    window.close();
#endif
}


void TestPinWindowStyleSync::selectedArrowStyleIsUndoable()
{
    auto& settings = AnnotationSettingsManager::instance();
    const QColor savedColor = settings.loadColor();
    const int savedWidth = settings.loadWidthForTool(ToolId::Arrow);
    const int savedMarker = settings.loadWidthForTool(ToolId::Marker);
    const auto restore = qScopeGuard([&] {
        settings.saveColor(savedColor);
        settings.saveWidthForTool(ToolId::Marker, savedMarker);
        settings.saveWidthForTool(ToolId::Arrow, savedWidth);
    });
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    ensureAnnotationTools(window);
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Arrow));
    addSelectedArrow(*window.m_annotationLayer);
    auto* vm = window.m_subToolbar->viewModel();
    QVERIFY(vm->editingSelection());
    QCOMPARE(vm->targetLabel(), QStringLiteral("Selected: Arrow"));
    vm->handleWidthChanged(11);
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(window.m_annotationLayer->itemAt(0)); };
    QCOMPARE(arrow()->width(), 11);
    QCOMPARE(settings.loadWidthForTool(ToolId::Arrow), savedWidth);
    // The line style menu result also edits the selection.
    window.onLineStyleChanged(LineStyle::Dotted);
    QCOMPARE(arrow()->lineStyle(), LineStyle::Dotted);
    window.handleToolbarUndo();
    QCOMPARE(arrow()->lineStyle(), LineStyle::Solid);
    window.handleToolbarUndo();
    QCOMPARE(arrow()->width(), 3);
    window.handleToolbarRedo();
    QCOMPARE(arrow()->width(), 11);
    QCOMPARE(settings.loadColor(), savedColor);
    // Picking a tool ends the selection and returns the strip to that tool,
    // showing that tool's own width (review #4).
    settings.saveWidthForTool(ToolId::Marker, 20);
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Marker));
    QVERIFY(!vm->editingSelection());
    QCOMPARE(vm->currentWidth(), window.m_toolManager->width());
}

namespace {
// Every pixel has its own color, so a wrong coordinate shows.
QImage uniquePixels(const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < size.height(); ++y)
        for (int x = 0; x < size.width(); ++x)
            image.setPixelColor(x, y, QColor(x * 5 % 256, y * 7 % 256, (x + y) % 256));
    return image;
}
}  // namespace

// #271: the eyedropper samples the pinned image as shown, never annotations,
// and a zoomed pin yields original pixels rather than blends of neighbours.
void TestPinWindowStyleSync::colorPickSamplesPinnedPixelsNotAnnotations()
{
    const QImage original = uniquePixels(QSize(40, 30));
    PinWindow window(QPixmap::fromImage(original), QPoint(0, 0));
    ensureAnnotationTools(window);
    window.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(0, 15), QPoint(40, 15), Qt::blue, 12));

    window.setZoomLevel(2.0);
    ColorPickSource source = window.colorPickSource();
    QVERIFY(source.isValid());
    QCOMPARE(source.sampleRect.size(), QSize(80, 60));
    QCOMPARE(source.image.size(), QSize(80, 60));
    for (const QPoint& pixel : {QPoint(0, 0), QPoint(13, 15), QPoint(39, 29), QPoint(20, 14)}) {
        for (const QPoint& sub : {QPoint(0, 0), QPoint(1, 1)}) {
            QCOMPARE(ColorPick::colorAt(source.image, pixel * 2 + sub),
                     original.pixelColor(pixel));
        }
    }

    // Rotation and flips are part of the image as shown.
    window.setZoomLevel(1.0);
    window.rotateRight();
    source = window.colorPickSource();
    const QImage rotated = original.transformed(QTransform().rotate(90));
    QCOMPARE(source.image.size(), rotated.size());
    QCOMPARE(ColorPick::colorAt(source.image, QPoint(3, 31)), rotated.pixelColor(3, 31));
    QCOMPARE(ColorPick::colorAt(source.image, QPoint(29, 0)), rotated.pixelColor(29, 0));
}

void TestPinWindowStyleSync::pickedColorEditsSelectionUndoably()
{
    auto& settings = AnnotationSettingsManager::instance();
    const QColor savedColor = settings.loadColor();
    const auto restore = qScopeGuard([&] { settings.saveColor(savedColor); });
    settings.saveColor(Qt::red);
    PinWindow window(createTestPixmap(240, 160), QPoint(0, 0));
    ensureAnnotationTools(window);
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Arrow));
    auto* vm = window.m_subToolbar->viewModel();
    const QColor picked(0x1a, 0x73, 0xe8);

    // Nothing selected: the picked color becomes the current, saved color.
    window.applyPickedColor(picked);
    QCOMPARE(vm->currentColor(), picked);
    QCOMPARE(window.m_toolManager->color(), picked);
    QCOMPARE(settings.loadColor(), picked);

    // A selected annotation takes it as one undoable change.
    settings.saveColor(Qt::red);
    addSelectedArrow(*window.m_annotationLayer, Qt::green);
    QVERIFY(vm->editingSelection());
    window.applyPickedColor(picked);
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(window.m_annotationLayer->itemAt(0)); };
    QCOMPARE(arrow()->color(), picked);
    QCOMPARE(settings.loadColor(), QColor(Qt::red));
    window.handleToolbarUndo();
    QCOMPARE(arrow()->color(), QColor(Qt::green));
}

// A PinWindow with the Arrow tool, so annotation handles take the mouse.
std::unique_ptr<PinWindow> TestPinWindowStyleSync::arrowPin(QPixmap pixmap)
{
    auto window = std::make_unique<PinWindow>(pixmap, QPoint(0, 0));
    ensureAnnotationTools(*window);
    window->handleToolbarToolSelected(static_cast<int>(ToolId::Arrow));
    return window;
}

// #237: dragging an arrow's end handle is one undo step.
void TestPinWindowStyleSync::arrowEndpointDragIsUndoable()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    addSelectedArrow(*window->m_annotationLayer);
    const auto view = [&](QPoint original) { return window->mapFromOriginalCoords(original); };
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(window->m_annotationLayer->itemAt(0)); };
    QVERIFY(window->handleArrowAnnotationPress(view(QPoint(120, 20))));
    window->handleArrowAnnotationMove(view(QPoint(130, 40)));
    window->handleArrowAnnotationMove(view(QPoint(140, 50)));
    window->handleArrowAnnotationRelease(view(QPoint(140, 50)));
    QCOMPARE(arrow()->end(), QPoint(140, 50));
    window->handleToolbarUndo();
    QCOMPARE(window->m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(arrow()->end(), QPoint(120, 20));
    window->handleToolbarRedo();
    QCOMPARE(arrow()->end(), QPoint(140, 50));
}

void TestPinWindowStyleSync::annotationSnapRelease_data()
{
    QTest::addColumn<qreal>("dpr"); QTest::addColumn<qreal>("zoom");
    for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) for (qreal zoom : {0.5, 1.0, 2.0})
        QTest::newRow(qPrintable(QString("%1/%2").arg(dpr).arg(zoom))) << dpr << zoom;
}
void TestPinWindowStyleSync::annotationSnapRelease()
{
    QFETCH(qreal, dpr); QFETCH(qreal, zoom);
    auto pixmap = createTestPixmap(1600,1200); pixmap.setDevicePixelRatio(dpr);
    auto window = arrowPin(pixmap); window->setZoomLevel(zoom);
    AnnotationSettingsManager::instance().saveAlignmentAssist(true);
    auto* layer = window->m_annotationLayer;
    layer->addItem(std::make_unique<EmojiStickerAnnotation>(QPoint(200,100),QStringLiteral("🙂")));
    layer->addItem(std::make_unique<EmojiStickerAnnotation>(QPoint(140,220),QStringLiteral("🙂")));
    layer->setSelectedIndex(1);
    auto emoji = [&] { return static_cast<EmojiStickerAnnotation*>(layer->itemAt(1)); };
    QVERIFY(window->handleEmojiStickerAnnotationPress({140,220}));
    QVERIFY(window->handleEmojiStickerAnnotationMove({197,220}));
    QCOMPARE(emoji()->precisePosition(),QPointF(200,220));
    QKeyEvent altDown(QEvent::KeyPress,Qt::Key_Alt,Qt::AltModifier);
    window->keyPressEvent(&altDown); QCOMPARE(emoji()->precisePosition(),QPointF(197,220));
    QKeyEvent altUp(QEvent::KeyRelease,Qt::Key_Alt,Qt::NoModifier);
    window->keyReleaseEvent(&altUp); QCOMPARE(emoji()->precisePosition(),QPointF(200,220));
    QVERIFY(window->handleEmojiStickerAnnotationRelease({240,220}));
    QCOMPARE(emoji()->precisePosition(),QPointF(240,220));
    QVERIFY(layer->snapController().guideBounds().isEmpty());
    layer->undo(); QCOMPARE(emoji()->precisePosition(),QPointF(140,220));
    layer->redo(); QCOMPARE(emoji()->precisePosition(),QPointF(240,220));
    QCOMPARE(static_cast<EmojiStickerAnnotation*>(layer->itemAt(0))->position(),QPoint(200,100));
}

void TestPinWindowStyleSync::emojiMoveIsUndoable()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    window->m_annotationLayer->addItem(
        std::make_unique<EmojiStickerAnnotation>(QPoint(100, 80), QStringLiteral("🙂"), 1.0));
    window->m_annotationLayer->setSelectedIndex(0);
    auto emoji = [&] { return static_cast<EmojiStickerAnnotation*>(window->m_annotationLayer->itemAt(0)); };
    const QPoint start = emoji()->center().toPoint();
    const auto view = [&](QPoint original) { return window->mapFromOriginalCoords(original); };
    QVERIFY(window->handleEmojiStickerAnnotationPress(view(start)));
    window->handleEmojiStickerAnnotationMove(view(start + QPoint(10, 0)));
    window->handleEmojiStickerAnnotationMove(view(start + QPoint(20, 5)));
    window->handleEmojiStickerAnnotationRelease(view(start + QPoint(20, 5)));
    QCOMPARE(emoji()->position(), QPoint(120, 85));
    window->handleToolbarUndo();
    QCOMPARE(window->m_annotationLayer->itemCount(), size_t(1));
    QCOMPARE(emoji()->position(), QPoint(100, 80));
}

// #370: Shift+click builds a group on a rotated pin; dragging, nudging and
// deleting it are each one undo step, and Esc clears it without closing.
void TestPinWindowStyleSync::multiSelectionGroupEditsAreSingleSteps()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    window->rotateRight();
    auto* layer = window->m_annotationLayer;
    layer->addItem(std::make_unique<ShapeAnnotation>(QRect(80, 20, 30, 30), ShapeType::Rectangle, Qt::red, 3, true));
    layer->addItem(std::make_unique<ShapeAnnotation>(QRect(160, 20, 30, 30), ShapeType::Rectangle, Qt::blue, 3, true));
    // Kept clear of the floating toolbar along the pin's top edge.
    auto rectAt = [layer](int i) { return static_cast<ShapeAnnotation*>(layer->itemAt(i))->rectF(); };
    const auto view = [&](QPoint original) { return window->mapFromOriginalCoords(original); };
    auto send = [&window](QEvent::Type type, QPoint pos, Qt::KeyboardModifiers modifiers) {
        const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, QPointF(pos), QPointF(window->mapToGlobal(pos)),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, modifiers);
        if (type == QEvent::MouseButtonPress) window->mousePressEvent(&event);
        else if (type == QEvent::MouseMove) window->mouseMoveEvent(&event);
        else window->mouseReleaseEvent(&event);
    };
    for (QPoint center : {QPoint(95, 35), QPoint(175, 35)}) {
        send(QEvent::MouseButtonPress, view(center), Qt::ShiftModifier);
        send(QEvent::MouseButtonRelease, view(center), Qt::ShiftModifier);
    }
    QCOMPARE(layer->selectionCount(), 2);
    QCOMPARE(layer->itemCount(), size_t(2));   // the Arrow tool drew nothing

    const auto history = layer->historyCommandCount();
    const QPoint from = view(QPoint(95, 35));
    const QPoint to = from + QPoint(12, 7);
    send(QEvent::MouseButtonPress, from, Qt::NoModifier);
    send(QEvent::MouseMove, from + QPoint(4, 2), Qt::NoModifier);
    send(QEvent::MouseMove, to, Qt::NoModifier);
    send(QEvent::MouseButtonRelease, to, Qt::NoModifier);
    const QPointF moved = window->mapToOriginalCoords(QPointF(to)) - window->mapToOriginalCoords(QPointF(from));
    QCOMPARE(rectAt(0), QRectF(80, 20, 30, 30).translated(moved.toPoint()));
    QCOMPARE(rectAt(1), QRectF(160, 20, 30, 30).translated(moved.toPoint()));
    QCOMPARE(layer->historyCommandCount(), history + 1);
    window->handleToolbarUndo();
    QCOMPARE(rectAt(0), QRectF(80, 20, 30, 30));
    QCOMPARE(rectAt(1), QRectF(160, 20, 30, 30));

    // Right on screen, through the rotation.
    QTest::keyClick(window.get(), Qt::Key_Right);
    const QPointF step = window->mapToOriginalCoords(QPointF(1, 0)) - window->mapToOriginalCoords(QPointF(0, 0));
    QCOMPARE(rectAt(0), QRectF(80, 20, 30, 30).translated(step.toPoint()));
    QVERIFY(!step.toPoint().isNull());

    QTest::keyClick(window.get(), Qt::Key_Delete);
    QCOMPARE(layer->itemCount(), size_t(0));
    window->handleToolbarUndo();
    QCOMPARE(layer->itemCount(), size_t(2));

    QTest::keyClick(window.get(), Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(layer->selectionCount(), 2);
    QTest::keyClick(window.get(), Qt::Key_Escape);
    QCOMPARE(layer->selectionCount(), 0);
    QVERIFY(window->m_annotationMode);   // Esc ended the group, not the tools

    // A rotation in the middle of a group drag puts the group back.
    QTest::keyClick(window.get(), Qt::Key_A, Qt::ControlModifier);
    const QRectF beforeDrag = rectAt(0);
    const QPoint grab = view(QPoint(95, 35));
    send(QEvent::MouseButtonPress, grab, Qt::NoModifier);
    send(QEvent::MouseMove, grab + QPoint(10, 10), Qt::NoModifier);
    QVERIFY(rectAt(0) != beforeDrag);
    window->rotateRight();
    QCOMPARE(rectAt(0), beforeDrag);
    QVERIFY(!window->m_multiSelection->isActive());
    QVERIFY(layer->canUndo());

    // With the Emoji tool, Shift+click only selects: its release places nothing.
    window->handleToolbarToolSelected(static_cast<int>(ToolId::EmojiSticker));
    const QPoint second = view(QPoint(175, 35));
    send(QEvent::MouseButtonPress, second, Qt::ShiftModifier);
    send(QEvent::MouseButtonRelease, second, Qt::ShiftModifier);
    QCOMPARE(layer->selectionCount(), 1);
    QCOMPARE(layer->itemCount(), size_t(2));
}

void TestPinWindowStyleSync::escapeMidDragRestores()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    addSelectedArrow(*window->m_annotationLayer);
    const auto token = window->m_annotationLayer->historyStateToken();
    const auto view = [&](QPoint original) { return window->mapFromOriginalCoords(original); };
    auto arrow = [&] { return static_cast<ArrowAnnotation*>(window->m_annotationLayer->itemAt(0)); };
    QVERIFY(window->handleArrowAnnotationPress(view(QPoint(40, 20))));
    window->handleArrowAnnotationMove(view(QPoint(50, 50)));
    QCOMPARE(arrow()->start(), QPoint(30, 50));
    QVERIFY(!window->m_consumeNextToolRelease);
    QTest::keyClick(window.get(), Qt::Key_Escape);
    QVERIFY(window->m_consumeNextToolRelease);   // the held button's release places nothing
    QCOMPARE(arrow()->start(), QPoint(20, 20));
    QCOMPARE(window->m_annotationLayer->historyStateToken(), token);
    window->handleArrowAnnotationMove(view(QPoint(70, 70)));   // the rest of the drag does nothing
    window->handleArrowAnnotationRelease(view(QPoint(70, 70)));
    QCOMPARE(arrow()->start(), QPoint(20, 20));
}

void TestPinWindowStyleSync::toolbarUndoDisabledWhileDragging()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    addSelectedArrow(*window->m_annotationLayer);
    window->updateUndoRedoState();
    QVERIFY(window->m_toolbar->viewModel()->canUndo());
    const auto view = [&](QPoint original) { return window->mapFromOriginalCoords(original); };
    QVERIFY(window->handleArrowAnnotationPress(view(QPoint(40, 20))));
    window->handleArrowAnnotationMove(view(QPoint(50, 50)));
    QVERIFY(!window->m_toolbar->viewModel()->canUndo());
    window->handleArrowAnnotationRelease(view(QPoint(50, 50)));
    QVERIFY(window->m_toolbar->viewModel()->canUndo());
}

void TestPinWindowStyleSync::horizontalWheelPreservesZoomAndOpacity()
{
    PinWindow window(createTestPixmap(240, 160), {});
    const qreal zoom = window.zoomLevel();
    const qreal opacity = window.opacity();
    for (Qt::KeyboardModifier modifier : {Qt::NoModifier, Qt::ControlModifier}) {
        QWheelEvent wheel({10, 10}, {10, 10}, {}, {120, 0}, Qt::NoButton, modifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(&window, &wheel);
        QVERIFY(!wheel.isAccepted());
        QCOMPARE(window.zoomLevel(), zoom);
        QCOMPARE(window.opacity(), opacity);
    }
}

void TestPinWindowStyleSync::textReEditUsesEditorColor_data()
{
    QTest::addColumn<bool>("changeColor");
    QTest::newRow("retain original") << false;
    QTest::newRow("choose new color") << true;
}

void TestPinWindowStyleSync::textReEditUsesEditorColor()
{
    QFETCH(bool, changeColor);
    PinWindow window(createTestPixmap(240, 160), {});
    window.initializeAnnotationComponents();
    window.m_annotationMode = true;
    // Keep the native floating style toolbar closed during the editor test.
    const QSignalBlocker blockToolbar(window.m_styleEditor);
    window.onColorSelected(Qt::blue);
    window.m_annotationLayer->addItem(std::make_unique<TextBoxAnnotation>(
        QPointF(30, 30), QStringLiteral("Pin text"), QFont(), Qt::red));
    auto* text = static_cast<TextBoxAnnotation*>(window.m_annotationLayer->itemAt(0));
    const QPoint pos = window.mapFromOriginalCoords(text->center()).toPoint();
    QMouseEvent event(QEvent::MouseButtonDblClick, pos, window.mapToGlobal(pos),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    window.mouseDoubleClickEvent(&event);
    QVERIFY(window.m_textEditor->isEditing());
    QCOMPARE(window.m_textEditor->color(), QColor(Qt::red));
    if (changeColor) {
        window.onColorSelected(Qt::green);
    }
    window.m_textEditor->textEdit()->setPlainText(QStringLiteral("Updated"));
    window.m_textEditor->finishEditing();
    QCOMPARE(text->text(), QStringLiteral("Updated"));
    QCOMPARE(text->color(), QColor(changeColor ? Qt::green : Qt::red));
}

// Review #237-1: Escape during a text drag in a pin puts the text back.
void TestPinWindowStyleSync::textDragEscapeRestores()
{
    auto window = arrowPin(createTestPixmap(240, 160));
    window->m_annotationLayer->addItem(
        std::make_unique<TextBoxAnnotation>(QPointF(30, 30), QStringLiteral("Pin"), QFont(), Qt::red));
    window->m_annotationLayer->setSelectedIndex(0);
    auto text = [&] { return static_cast<TextBoxAnnotation*>(window->m_annotationLayer->itemAt(0)); };
    window->m_textAnnotationEditor->startDragging(QPoint(35, 35));
    window->m_textAnnotationEditor->updateDragging(QPoint(65, 55));
    QCOMPARE(text()->position(), QPointF(60, 50));
    QTest::keyClick(window.get(), Qt::Key_Escape);
    QVERIFY(window->m_consumeNextToolRelease);
    QCOMPARE(text()->position(), QPointF(30, 30));
    QVERIFY(!window->m_textAnnotationEditor->isDragging());
    QVERIFY(!window->m_annotationLayer->isGestureActive());
}


void TestPinWindowStyleSync::arrowBindingUsesReleasePosition()
{
    auto& settings = AnnotationSettingsManager::instance();
    settings.saveArrowBinding(true);
    const auto reset = qScopeGuard([&] { settings.saveArrowBinding(false); });
    auto window = arrowPin(createTestPixmap(500,300));
    auto* layer = window->m_annotationLayer;

    layer->addItem(std::make_unique<ShapeAnnotation>(QRect(200,0,100,100),ShapeType::Rectangle,Qt::red,2));
    layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(20,20),QPoint(120,20),Qt::red,2));
    layer->setSelectedIndex(1);
    auto* arrow = static_cast<ArrowAnnotation*>(layer->itemAt(1));
    const auto press = [&](QPoint p) { return window->handleArrowAnnotationPress(window->mapFromOriginalCoords(p)); };
    const auto move = [&](QPoint p) { window->handleArrowAnnotationMove(window->mapFromOriginalCoords(p)); };
    const auto release = [&](QPoint p) { window->handleArrowAnnotationRelease(window->mapFromOriginalCoords(p)); };
    QVERIFY(press(QPoint(120,20)));
    move(QPoint(250,20));
    QVERIFY(!arrow->binding(true).targetId.isNull());
    release(QPoint(350,20));
    QCOMPARE(arrow->end(),QPoint(350,20));
    QVERIFY(arrow->binding(true).targetId.isNull());
    layer->undo(); QCOMPARE(arrow->end(),QPoint(120,20));
    layer->redo(); QCOMPARE(arrow->end(),QPoint(350,20));
    layer->setSelectedIndex(1);
    QVERIFY(press(QPoint(350,20)));
    release(QPoint(250,20)); // release without a move event must bind too
    QCOMPARE(arrow->binding(true).targetId,layer->itemAt(0)->persistentId());
    layer->undo(); QVERIFY(arrow->binding(true).targetId.isNull());
}

void TestPinWindowStyleSync::arrowControlReleaseKeepsLastDragPosition()
{
    auto& settings = AnnotationSettingsManager::instance();
    const auto reset = qScopeGuard([&] { settings.saveArrowBinding(false); });
    for (bool linking : {false, true}) {
        settings.saveArrowBinding(linking);
        auto window = arrowPin(createTestPixmap(500,300));
        auto* layer = window->m_annotationLayer;

        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(20,20),QPoint(120,20),Qt::red,2));
        layer->setSelectedIndex(0);
        auto* arrow = static_cast<ArrowAnnotation*>(layer->itemAt(0));
        const auto press = [&](QPoint p) { return window->handleArrowAnnotationPress(window->mapFromOriginalCoords(p)); };
        const auto move = [&](QPoint p) { window->handleArrowAnnotationMove(window->mapFromOriginalCoords(p)); };
        const auto release = [&](QPoint p) { window->handleArrowAnnotationRelease(window->mapFromOriginalCoords(p)); };
        const QPointF originalControl = arrow->controlPoint();
        QVERIFY(press(QPoint(70,20)));
        move(QPoint(80,50));
        const QPointF draggedControl = arrow->controlPoint();
        QVERIFY(draggedControl != originalControl);
        release(QPoint(350,200));
        QCOMPARE(arrow->controlPoint(),draggedControl);
        layer->undo(); QCOMPARE(arrow->controlPoint(),originalControl);
        layer->redo(); QCOMPARE(arrow->controlPoint(),draggedControl);
    }
}
QTEST_MAIN_WRAPPER(TestPinWindowStyleSync, QTEST_QAPP_SETUP(SnapTrayApplication))
#include "tst_StyleSync.moc"
