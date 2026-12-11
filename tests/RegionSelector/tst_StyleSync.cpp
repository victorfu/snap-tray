#include "../ClipboardTestIsolation.h"
#include <QtTest/QtTest>

#include <memory>

#include <QClipboard>
#include <QGuiApplication>
#include <QSettings>
#include <QScreen>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QQmlDebuggingEnabler>
#include <QQmlEngine>
#include "qml/QmlOverlayManager.h"
#include <QtMath>
#include "RegionSelector.h"
#include "qml/RedactionReview.h"
#include "RegionSelectorTestAccess.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/ShapeAnnotation.h"
#include "annotations/EmojiStickerAnnotation.h"
#include "annotations/PolylineAnnotation.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorStyleCatalog.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/PinToolOptionsViewModel.h"
#include "platform/QtQuickBackendPolicy.h"
#include "settings/AnnotationSettingsManager.h"
#include "annotation/ColorPickOverlay.h"
#include "annotation/AnnotationSelectionController.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/Settings.h"
#include "region/RegionInputHandler.h"
#include "region/RegionToolbarHandler.h"
#include "qml/RegionToolbarViewModel.h"
#include "region/CaptureShortcutHintsOverlay.h"
#include "region/MagnifierOverlay.h"
#include "region/MagnifierPanel.h"
#include "region/SelectionDimensionLabel.h"
#include "region/SelectionDirtyRegionPlanner.h"
#include "tools/ToolManager.h"

namespace {
const QRect kSelectionRect(40, 40, 160, 120);
const QPoint kSelectionBodyPos(180, 140);
const QPoint kArrowControlHandlePos(100, 80);
const QPoint kArrowDraggedControlPos(110, 86);

class ScopedWidthSettings final
{
public:
    ScopedWidthSettings()
        : m_settings(SnapTray::getSettings())
        , m_hadStrokeWidth(m_settings.contains(QStringLiteral("annotationWidth")))
        , m_strokeWidth(m_settings.value(QStringLiteral("annotationWidth")))
        , m_hadMosaicWidth(m_settings.contains(QStringLiteral("mosaicBrushSize")))
        , m_mosaicWidth(m_settings.value(QStringLiteral("mosaicBrushSize")))
    {
    }

    ~ScopedWidthSettings()
    {
        restore(QStringLiteral("annotationWidth"), m_hadStrokeWidth, m_strokeWidth);
        restore(QStringLiteral("mosaicBrushSize"), m_hadMosaicWidth, m_mosaicWidth);
        m_settings.sync();
    }

private:
    void restore(const QString& key, bool existed, const QVariant& value)
    {
        if (existed) {
            m_settings.setValue(key, value);
        }
        else {
            m_settings.remove(key);
        }
    }

    QSettings m_settings;
    bool m_hadStrokeWidth;
    QVariant m_strokeWidth;
    bool m_hadMosaicWidth;
    QVariant m_mosaicWidth;
};

// The completed selection shows the arrow while hovered and while dragged.
void verifySelectionBodyCursor(const QCursor& cursor)
{
    QCOMPARE(cursor.shape(), Qt::ArrowCursor);
}

bool isSelectionBodyCursor(const QCursor& cursor)
{
    return cursor.shape() == Qt::ArrowCursor;
}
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

private slots:
    void initTestCase();
    void testUsesAuthorityModeByDefault();
    void testStrokeAndMosaicWidthsRestoreIndependently();
    void selectedArrowStyleIsUndoable();
    void colorPickSamplesFrozenScreenshot();
    void pickedColorEditsSelectionUndoably();
    void arrowEndpointDragIsUndoable();
    void mKeyPreservesCaptureSelection();
    void multiSelectionGroupEditsAreSingleSteps();
    void groupDragOwnsArrowKeys();
    void selectAllDuringSingleDragPreservesMoveUndo();
    void polylineVertexDragIsUndoable();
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
    void testReleaseOverFloatingUiFinishesSelectionDrag();
    void testReleaseOverFloatingUiFinishesDrawingDrag();
    void testReleaseOverFloatingUiCancelsSingleClickAnnotation_data();
    void testReleaseOverFloatingUiCancelsSingleClickAnnotation();
    void testAutoBlurRequestGuardRejectsStaleContext();
    void reviewOutcome_data();
    void reviewOutcome();
    void testAutoBlurGaussianCoversDetectedRegion_data();
    void testAutoBlurGaussianCoversDetectedRegion();
    void testOverlayRequestRestoreReturnsArrowToolCursor();
    void testFloatingToolbarWindowOwnsArrowCursor();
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
    void testColorDotLabelFadesInWhenCursorRests();
    void testDisabledMagnifierIgnoresShiftAndCopyShortcuts();
    void testBeaverStyleIgnoresShiftAndCopyShortcuts();
    void testHostFallbackPaintsAboveShortcutHints();
    void testHostFallbackUsesOverlayRenderHints();
    void testInitialRevealTimeoutRevealsReadySelector();
#ifdef Q_OS_MACOS
    void testMacInitialCursorCompanionUsesHostUntilDetachedUiAppears();
#endif
#ifdef Q_OS_LINUX
    void testLinuxCursorCompanionStaysInHost_data();
    void testLinuxCursorCompanionStaysInHost();
    void testLinuxCursorCompanionDragUsesOneCursorPosition_data();
    void testLinuxCursorCompanionDragUsesOneCursorPosition();
    void testLinuxCaptureSurfaceRemainsManaged();
    void testLinuxTransparentCaptureHelpersDoNotBypassWindowManager();
    void testLinuxSelectionToolbarPrewarmsAfterShow();
    void testLinuxSelectionToolbarPositionedBeforeShow();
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

    // Keep the magnifier below the cursor so its opaque panel overlaps the
    // top of the shortcut-hints panel.
    const QPoint cursorPos(hintsRect.left() + 16, hintsRect.top() - 32);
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

    auto makeCanvas = [&selector]() {
        QImage image(selector.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        return image;
    };
    auto drawFallback = [&selector, &fallbackRect](QImage& image) {
        QPainter painter(&image);
        painter.setClipRect(fallbackRect, Qt::IntersectClip);
        selector.m_magnifierOverlay->paintFallback(painter, selector.size());
    };
    auto drawHints = [&selector](QImage& image) {
        QPainter painter(&image);
        selector.m_shortcutHintsOverlay->draw(painter, selector.size());
    };

    QImage expected = makeCanvas();
    drawHints(expected);
    drawFallback(expected);

    QImage reversed = makeCanvas();
    drawFallback(reversed);
    drawHints(reversed);
    QVERIFY2(expected != reversed,
             "The probe must exercise pixels shared by the hints and companion.");

    QImage actual = makeCanvas();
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

    auto makeCanvas = [&selector]() {
        QImage image(selector.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        return image;
    };
    auto drawSource = [&](bool smooth) {
        QImage image = makeCanvas();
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

    QImage fallback = makeCanvas();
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
    selector.m_inputState.currentTool = ToolId::Selection;
    selector.m_toolManager->setCurrentTool(ToolId::Selection);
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
    selector.m_inputState.currentTool = tool;
    selector.m_toolManager->setCurrentTool(tool);
    selector.syncDetachedSelectionUiDuringPaint();
    QCoreApplication::processEvents();
    return RegionSelectorTestAccess::toolbarGeometry(selector);
}

void TestRegionSelectorStyleSync::testUsesAuthorityModeByDefault()
{
    RegionSelector selector;
    QCOMPARE(CursorAuthority::instance().modeForWidget(&selector), CursorSurfaceMode::Authority);
}

// #271: the eyedropper samples the frozen screenshot, not annotations, and
// only once a region is selected.
void TestRegionSelectorStyleSync::colorPickSamplesFrozenScreenshot()
{
    RegionSelector selector;
    selector.resize(200, 150);
    QImage screenshot(400, 300, QImage::Format_ARGB32_Premultiplied);
    screenshot.fill(QColor(10, 20, 30));
    screenshot.setPixelColor(41, 61, QColor(250, 128, 3));
    screenshot.setDevicePixelRatio(2.0);
    selector.m_backgroundPixmap = QPixmap::fromImage(screenshot);
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(0, 30), QPoint(200, 30), Qt::red, 12));

    const ColorPickSource source = selector.colorPickSource();
    QVERIFY(source.isValid());
    QCOMPARE(source.sampleRect.size(), QSize(200, 150));
    QCOMPARE(source.image.devicePixelRatio(), 2.0);
    // Logical (20.5, 30.5) is physical (41, 61), under the arrow.
    const QPoint pixel = ColorPick::pixelAt(QPointF(20.5, 30.5), 2.0, source.image.size());
    QCOMPARE(ColorPick::colorAt(source.image, pixel), QColor(250, 128, 3));

    // Before a region is selected there is nothing to annotate.
    selector.startColorPick();
    QVERIFY(!selector.m_colorPickOverlay);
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
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::green, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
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
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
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
    mouse(selector, QEvent::MouseButtonPress, QPoint(150, 60));
    mouse(selector, QEvent::MouseMove, QPoint(160, 80));
    mouse(selector, QEvent::MouseMove, QPoint(170, 90));
    mouse(selector, QEvent::MouseButtonRelease, QPoint(170, 90));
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
    layer->addItem(std::make_unique<ShapeAnnotation>(QRect(60, 60, 30, 30), ShapeType::Rectangle, Qt::red, 3, true));
    layer->addItem(std::make_unique<ShapeAnnotation>(QRect(120, 60, 30, 30), ShapeType::Rectangle, Qt::blue, 3, true));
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
    selector.m_inputState.currentTool = ToolId::Polyline;
    selector.m_toolManager->setCurrentTool(ToolId::Polyline);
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
        layer->addItem(std::make_unique<ShapeAnnotation>(
            QRect(x, 60, 30, 30), ShapeType::Rectangle, Qt::red, 3, true));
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
        layer->addItem(std::make_unique<ShapeAnnotation>(
            QRect(x, 60, 40, 40), ShapeType::Rectangle, Qt::red, 3, true));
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

void TestRegionSelectorStyleSync::polylineVertexDragIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    selector.m_annotationLayer->addItem(std::make_unique<PolylineAnnotation>(
        QVector<QPoint>{{60, 120}, {110, 70}, {160, 120}}, Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<PolylineAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    mouse(selector, QEvent::MouseButtonPress, QPoint(110, 70));
    mouse(selector, QEvent::MouseMove, QPoint(115, 60));
    mouse(selector, QEvent::MouseMove, QPoint(120, 55));
    mouse(selector, QEvent::MouseButtonRelease, QPoint(120, 55));
    QCOMPARE(item()->points().at(1), QPoint(120, 55));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->points().at(1), QPoint(110, 70));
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
    mouse(selector, QEvent::MouseButtonPress, start);
    mouse(selector, QEvent::MouseMove, start + QPoint(10, 0));
    mouse(selector, QEvent::MouseMove, start + QPoint(20, 5));
    mouse(selector, QEvent::MouseButtonRelease, start + QPoint(20, 5));
    QCOMPARE(item()->position(), QPoint(120, 105));
    emit selector.m_toolbarHandler->undoRequested();
    QCOMPARE(selector.m_annotationLayer->itemCount(), size_t(1));   // the edit, not the add
    QCOMPARE(item()->position(), QPoint(100, 100));
}

void TestRegionSelectorStyleSync::shapeMoveIsUndoable()
{
    RegionSelector selector;
    RegionSelectorTestAccess::setSelectionRect(selector, kSelectionRect);
    selector.m_annotationLayer->addItem(std::make_unique<ShapeAnnotation>(
        QRect(70, 70, 60, 40), ShapeType::Rectangle, Qt::red, 3, true));
    selector.m_annotationLayer->setSelectedIndex(0);
    auto item = [&] { return static_cast<ShapeAnnotation*>(selector.m_annotationLayer->itemAt(0)); };
    mouse(selector, QEvent::MouseButtonPress, QPoint(100, 90));
    mouse(selector, QEvent::MouseMove, QPoint(110, 90));
    mouse(selector, QEvent::MouseMove, QPoint(130, 95));
    mouse(selector, QEvent::MouseButtonRelease, QPoint(130, 95));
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
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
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
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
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
    selector.m_annotationLayer->addItem(
        std::make_unique<ArrowAnnotation>(QPoint(60, 60), QPoint(150, 60), Qt::red, 3));
    selector.m_annotationLayer->setSelectedIndex(0);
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

void TestRegionSelectorStyleSync::testLinuxSelectionToolbarPrewarmsAfterShow()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for toolbar prewarm test.");
    }

    RegionSelector selector;
    QVERIFY(!RegionSelectorTestAccess::toolbarWindow(selector));

    QPixmap capture(screen->geometry().size());
    capture.fill(Qt::black);
    selector.initializeForScreen(screen, capture);
    selector.show();
    QCoreApplication::processEvents();

    QTRY_VERIFY_WITH_TIMEOUT(RegionSelectorTestAccess::toolbarWindow(selector), 1000);
    QVERIFY(!RegionSelectorTestAccess::toolbarVisible(selector));

    selector.close();
}

void TestRegionSelectorStyleSync::testLinuxSelectionToolbarPositionedBeforeShow()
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

void TestRegionSelectorStyleSync::testSelectionCompletionShowsToolbarBeforeChromePaint()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for selection completion toolbar test.");
    }

    RegionSelector selector;
    QPixmap capture(screen->geometry().size());
    capture.fill(Qt::black);
    selector.initializeForScreen(screen, capture);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
#ifdef Q_OS_WIN
    selector.show();
    QCoreApplication::processEvents();
#endif

    const QPoint start(40, 40);
    const QPoint end(180, 150);
    RegionSelectorTestAccess::dispatchMousePress(selector, start);

    QMouseEvent moveEvent(QEvent::MouseMove,
                          QPointF(end),
                          QPointF(end),
                          Qt::NoButton,
                          Qt::LeftButton,
                          Qt::NoModifier);
    selector.m_inputHandler->handleMouseMove(&moveEvent);

    // Exercise the widget entry point as well as the input handler, including
    // the opt-in Windows release-to-toolbar timing start.
    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             QPointF(end),
                             QPointF(selector.mapToGlobal(end)),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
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
    QPixmap capture(screen->geometry().size());
    capture.fill(Qt::black);
    selector.initializeForScreen(screen, capture);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
#ifdef Q_OS_WIN
    selector.show();
    QCoreApplication::processEvents();
#endif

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
    QMouseEvent moveEvent(QEvent::MouseMove,
                          QPointF(end),
                          QPointF(end),
                          Qt::NoButton,
                          Qt::LeftButton,
                          Qt::NoModifier);
    selector.m_inputHandler->handleMouseMove(&moveEvent);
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

void TestRegionSelectorStyleSync::testSelectionDragUsesArrowCursor()
{
    RegionSelector selector;

    prepareSelectionTool(selector);

    QMouseEvent pressEvent(QEvent::MouseButtonPress, kSelectionBodyPos, kSelectionBodyPos,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&pressEvent);

    verifySelectionBodyCursor(selector.cursor());

    QMouseEvent releaseEvent(QEvent::MouseButtonRelease, kSelectionBodyPos, kSelectionBodyPos,
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseRelease(&releaseEvent);
}

void TestRegionSelectorStyleSync::testReleaseOverFloatingUiFinishesSelectionDrag()
{
    RegionSelector selector;
    const QRect toolbarGeometry = showToolbarForTool(selector, ToolId::Selection);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar is unavailable on this platform.");
    }

    QMouseEvent pressEvent(QEvent::MouseButtonPress,
                           kSelectionBodyPos, kSelectionBodyPos,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&pressEvent);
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

    QMouseEvent pressEvent(QEvent::MouseButtonPress,
                           kSelectionBodyPos, kSelectionBodyPos,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&pressEvent);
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
    QMouseEvent pressEvent(QEvent::MouseButtonPress,
                           kSelectionBodyPos, kSelectionBodyPos,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&pressEvent);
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
    QMouseEvent nextPressEvent(QEvent::MouseButtonPress,
                               kSelectionBodyPos, kSelectionBodyPos,
                               Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&nextPressEvent);
    QMouseEvent nextReleaseEvent(QEvent::MouseButtonRelease,
                                 kSelectionBodyPos, kSelectionBodyPos,
                                 Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseRelease(&nextReleaseEvent);

    QCOMPARE(selector.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QVERIFY(!selector.m_inputState.isDrawing);
}

void TestRegionSelectorStyleSync::testAutoBlurGaussianCoversDetectedRegion_data()
{
    QTest::addColumn<qreal>("dpr");
    for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
        QTest::addRow("dpr-%g", dpr) << dpr;
    }
}

void TestRegionSelectorStyleSync::testAutoBlurGaussianCoversDetectedRegion()
{
    QFETCH(qreal, dpr);
    RegionSelector selector;
    AnnotationLayer layer;
    QPixmap capture(240, 200);
    capture.fill(Qt::red);
    capture.setDevicePixelRatio(dpr);
    RegionSelector::AutoBlurRequestSnapshot request;
    request.selectionRect = QRect(16, 16, 80, 60);
    request.clampedPhysicalRect = QRect(16 * dpr, 16 * dpr, 80 * dpr, 60 * dpr);
    request.devicePixelRatio = dpr;
    request.sourcePixmap = std::make_shared<const QPixmap>(capture);
    request.annotationLayer = &layer;
    request.blockSize = 12;
    request.blurType = MosaicBlurType::Gaussian;
    const QRect detected(17, 13, 31, 21);
    selector.addAutoBlurRegions(request, {detected});
    QCOMPARE(layer.itemCount(), size_t(1));
    QImage output(240, 200, QImage::Format_ARGB32);
    output.setDevicePixelRatio(dpr);
    output.fill(Qt::transparent);
    { QPainter painter(&output); layer.itemAt(0)->draw(painter); }
    const QRect expected = detected.translated(request.clampedPhysicalRect.topLeft());
    for (int y = expected.top(); y <= expected.bottom(); ++y)
        for (int x = expected.left(); x <= expected.right(); ++x)
            QCOMPARE(output.pixelColor(x, y), QColor(Qt::red));
}

void TestRegionSelectorStyleSync::reviewOutcome_data()
{
    QTest::addColumn<QString>("action");
    for (const auto* action : {"apply", "cancel", "empty", "stale", "destroy"})
        QTest::newRow(action) << QString::fromLatin1(action);
}

void TestRegionSelectorStyleSync::reviewOutcome()
{
    QFETCH(QString, action);
    auto selector = std::make_unique<RegionSelector>();
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QPixmap capture(240, 160);
    capture.fill(Qt::white);
    selector->initializeForScreen(screen, capture);
    selector->m_selectionManager->setSelectionRect(QRect(0, 0, 200, 120));
    RegionSelector::AutoBlurRequestSnapshot request;
    request.generation = selector->m_autoBlurGeneration;
    request.selectionRect = selector->m_selectionManager->selectionRect();
    request.clampedPhysicalRect = capture.rect();
    request.devicePixelRatio = selector->m_devicePixelRatio;
    request.sourcePixmap = selector->m_sharedSourcePixmap;
    request.sourceScreen = screen;
    request.annotationLayer = selector->m_annotationLayer;
    selector->m_activeAutoBlurGeneration = request.generation;
    selector->m_autoBlurInProgress = true;
    selector->reviewAutoBlurResult(request, capture.toImage(), {{5, 5, 15, 20}},
                                   {{40, 40, 50, 15}}, QStringLiteral("Partial scan"));
    QPointer<SnapTray::RedactionReview> model = selector->findChild<SnapTray::RedactionReview*>();
    QVERIFY(model);
    QCOMPARE(model->property("warning").toString(), QStringLiteral("Partial scan"));
    QVERIFY(selector->m_autoBlurInProgress);
    if (action == "destroy") {
        selector.reset();
        QVERIFY(!model);
        return;
    }
    model->select(0, false);
    if (action == "stale")
        ++selector->m_autoBlurGeneration;
    if (action == "empty")
        model->select(1, false);
    if (action == "cancel")
        emit model->cancel();
    else
        emit model->apply();
    QVERIFY(!selector->m_autoBlurInProgress);
    QCOMPARE(selector->m_annotationLayer->itemCount(), size_t(action == "apply" ? 1 : 0));
}

void TestRegionSelectorStyleSync::testAutoBlurRequestGuardRejectsStaleContext()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for auto-blur request guard test.");
    }

    RegionSelector selector;
    QPixmap capture(240, 160);
    capture.fill(Qt::darkCyan);
    selector.initializeForScreen(screen, capture);
    selector.m_selectionManager->setSelectionRect(QRect(20, 20, 100, 80));

    RegionSelector::AutoBlurRequestSnapshot request;
    request.generation = selector.m_autoBlurGeneration;
    request.selectionRect = selector.m_selectionManager->selectionRect();
    request.clampedPhysicalRect = QRect(20, 20, 100, 80);
    request.devicePixelRatio = selector.m_devicePixelRatio;
    request.sourcePixmap = selector.m_sharedSourcePixmap;
    request.sourceScreen = selector.m_currentScreen;
    request.annotationLayer = selector.m_annotationLayer;
    request.blockSize = 14;
    request.blurType = MosaicBlurType::Pixelate;
    QVERIFY(selector.isAutoBlurRequestCurrent(request));

    auto stale = request;
    ++stale.generation;
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    stale = request;
    stale.selectionRect.translate(1, 0);
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    stale = request;
    stale.devicePixelRatio += 0.25;
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    stale = request;
    stale.sourcePixmap = std::make_shared<const QPixmap>(capture);
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    stale = request;
    stale.sourceScreen = nullptr;
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    QPointer<QScreen> savedCurrentScreen = selector.m_currentScreen;
    selector.m_currentScreen = nullptr;
    stale = request;
    stale.sourceScreen = nullptr;
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));
    selector.m_currentScreen = savedCurrentScreen;

    stale = request;
    stale.annotationLayer = nullptr;
    QVERIFY(!selector.isAutoBlurRequestCurrent(stale));

    const quint64 selectionGeneration = selector.m_autoBlurGeneration;
    selector.m_selectionManager->setSelectionRect(QRect(21, 20, 100, 80));
    QCOMPARE(selector.m_autoBlurGeneration, selectionGeneration + 1);
    QVERIFY(!selector.isAutoBlurRequestCurrent(request));

    const quint64 captureGeneration = selector.m_autoBlurGeneration;
    QPixmap replacementCapture(240, 160);
    replacementCapture.fill(Qt::darkMagenta);
    selector.applyCaptureContext(
        {replacementCapture, selector.m_devicePixelRatio, selector.m_currentScreen});
    QCOMPARE(selector.m_autoBlurGeneration, captureGeneration + 1);
}

void TestRegionSelectorStyleSync::testOverlayRequestRestoreReturnsArrowToolCursor()
{
    RegionSelector selector;
    auto& authority = CursorAuthority::instance();
    auto& cursorManager = CursorManager::instance();

    selector.m_selectionManager->setSelectionRect(kSelectionRect);
    selector.m_inputState.currentTool = ToolId::Arrow;
    selector.m_toolManager->setCurrentTool(ToolId::Arrow);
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

void TestRegionSelectorStyleSync::testToolbarLeaveRestoresArrowToolCrossCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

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
    const QPoint selectionBodyGlobal = selector.mapToGlobal(kSelectionBodyPos);

    QCursor::setPos(toolbarPos);
    if (QCursor::pos() != toolbarPos) {
        QSKIP("System cursor position could not be adjusted for toolbar round-trip test.");
    }

    RegionSelectorTestAccess::dispatchWindowEnter(toolbarWindow, toolbarPos);

    QCursor::setPos(selectionBodyGlobal);
    if (QCursor::pos() != selectionBodyGlobal) {
        QCursor::setPos(originalCursorPos);
        QSKIP("System cursor position could not be adjusted for selector restore test.");
    }

    QEvent leaveEvent(QEvent::Leave);
    QCoreApplication::sendEvent(toolbarWindow, &leaveEvent);
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, kSelectionBodyPos);
    cursorManager.reapplyCursorForWidget(&selector);

    QTRY_COMPARE(selector.cursor().shape(), Qt::CrossCursor);
    QCursor::setPos(originalCursorPos);
}

void TestRegionSelectorStyleSync::testToolbarLeaveRestoresSelectionBodyCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

    const QRect toolbarGeometry = showToolbarForTool(selector, ToolId::Selection);
    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty()) {
        QSKIP("Floating toolbar did not produce a valid geometry in this environment.");
    }

    QWindow* toolbarWindow = RegionSelectorTestAccess::toolbarWindow(selector);
    if (!toolbarWindow) {
        QSKIP("Floating toolbar window did not initialize in this environment.");
    }

    const QPoint originalCursorPos = QCursor::pos();
    const QPoint toolbarPos = toolbarGeometry.center();
    const QPoint selectionBodyGlobal = selector.mapToGlobal(kSelectionBodyPos);

    QCursor::setPos(toolbarPos);
    if (QCursor::pos() != toolbarPos) {
        QSKIP("System cursor position could not be adjusted for selection restore test.");
    }

    RegionSelectorTestAccess::dispatchWindowEnter(toolbarWindow, toolbarPos);

    QCursor::setPos(selectionBodyGlobal);
    if (QCursor::pos() != selectionBodyGlobal) {
        QCursor::setPos(originalCursorPos);
        QSKIP("System cursor position could not be adjusted for selection restore test.");
    }

    QEvent leaveEvent(QEvent::Leave);
    QCoreApplication::sendEvent(toolbarWindow, &leaveEvent);
    RegionSelectorTestAccess::dispatchWidgetMouseMove(selector, kSelectionBodyPos);
    cursorManager.reapplyCursorForWidget(&selector);

    QTRY_VERIFY(isSelectionBodyCursor(selector.cursor()));
    QCursor::setPos(originalCursorPos);
}

void TestRegionSelectorStyleSync::testArrowControlReleaseRestoresSelectionBodyCursor()
{
    RegionSelector selector;
    auto& cursorManager = CursorManager::instance();

    prepareSelectionTool(selector);
    addSelectedCurvedArrow(selector);

    QMouseEvent pressEvent(QEvent::MouseButtonPress, kArrowControlHandlePos, kArrowControlHandlePos,
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMousePress(&pressEvent);
    QCOMPARE(selector.cursor().shape(), Qt::PointingHandCursor);

    QMouseEvent moveEvent(QEvent::MouseMove, kArrowDraggedControlPos, kArrowDraggedControlPos,
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseMove(&moveEvent);

    auto* arrow = dynamic_cast<ArrowAnnotation*>(selector.m_annotationLayer->selectedItem());
    QVERIFY(arrow);
    const QPointF draggedControl = arrow->controlPoint();

    QMouseEvent releaseEvent(QEvent::MouseButtonRelease, kSelectionBodyPos, kSelectionBodyPos,
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseRelease(&releaseEvent);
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
    selector.m_inputState.currentTool = ToolId::Mosaic;
    selector.m_toolManager->setCurrentTool(ToolId::Mosaic);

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::red);

    selector.initializeForScreen(screen, preCapture);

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::darkYellow);

    selector.initializeForScreen(screen, preCapture);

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::cyan);

    selector.initializeForScreen(screen, preCapture);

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::magenta);

    selector.initializeForScreen(screen, preCapture);

    QCOMPARE(selector.m_cursorCompanionStyle,
             RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier);
    QCursor::setPos(originalCursorPos);
    QCOMPARE(selector.m_magnifierPanel->currentColor(), QColor(Qt::magenta));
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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::blue);
    selector.initializeForScreen(screen, preCapture);

    selector.m_magnifierPanel->setShowHexColor(false);
    QGuiApplication::clipboard()->setText(QStringLiteral("keep-me"));

    QKeyEvent shiftEvent(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier);
    selector.keyPressEvent(&shiftEvent);
    QCOMPARE(selector.m_magnifierPanel->showHexColor(), false);

    QKeyEvent copyEvent(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    selector.keyPressEvent(&copyEvent);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("keep-me"));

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::darkGreen);
    selector.initializeForScreen(screen, preCapture);

    selector.m_magnifierPanel->setShowHexColor(false);
    QGuiApplication::clipboard()->setText(QStringLiteral("keep-me"));

    QKeyEvent shiftEvent(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier);
    selector.keyPressEvent(&shiftEvent);
    QCOMPARE(selector.m_magnifierPanel->showHexColor(), false);

    QKeyEvent copyEvent(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    selector.keyPressEvent(&copyEvent);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("keep-me"));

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
    const QSize size = screen->geometry().size().boundedTo(QSize(320, 240));
    QPixmap preCapture(size);
    preCapture.fill(Qt::darkBlue);

    selector.initializeForScreen(screen, preCapture);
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
void TestRegionSelectorStyleSync::testColorDotLabelFadesInWhenCursorRests()
{
    using Style = RegionCaptureSettingsManager::CursorCompanionStyle;

    QWidget host;
    host.resize(QSize(320, 240));
    QPixmap background(host.size());
    background.fill(QColor(58, 123, 213));
    MagnifierPanel panel;
    MagnifierOverlay overlay(&panel);
    QSignalSpy repaintSpy(&overlay, &MagnifierOverlay::companionRepaintRequested);

    // The host paints the companion itself here, as on Linux: the overlay
    // stays hidden but still drives the label.
    overlay.syncToHost(&host, QPoint(100, 100), &background, Style::ColorDot, false);
    QVERIFY(!overlay.isVisible());
    QCOMPARE(overlay.m_colorLabelProgress, 0.0);
    QVERIFY(overlay.m_colorLabelDwellTimer.isActive());
    QCOMPARE(panel.sampleColor(QPoint(100, 100), background), QColor(58, 123, 213));

    QTRY_COMPARE_WITH_TIMEOUT(overlay.m_colorLabelProgress, 1.0, 3000);
    QVERIFY(!overlay.m_colorLabelFadeTimer.isActive());
    QVERIFY(repaintSpy.count() > 0);

    // Resting at the same spot keeps the label; moving hides it again.
    overlay.syncToHost(&host, QPoint(100, 100), &background, Style::ColorDot, false);
    QCOMPARE(overlay.m_colorLabelProgress, 1.0);
    overlay.syncToHost(&host, QPoint(101, 100), &background, Style::ColorDot, false);
    QCOMPARE(overlay.m_colorLabelProgress, 0.0);
    QVERIFY(overlay.m_colorLabelDwellTimer.isActive());

    // Other styles stop the label timers.
    overlay.syncToHost(&host, QPoint(101, 100), &background, Style::Beaver, false);
    QVERIFY(!overlay.m_colorLabelDwellTimer.isActive());
    QVERIFY(!overlay.m_colorLabelFadeTimer.isActive());
}

#include "tst_StyleSync.moc"
