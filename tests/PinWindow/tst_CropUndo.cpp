#include <QtTest/QtTest>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QScreen>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#endif

#include "annotations/MosaicBlurType.h"
#include "PinWindow.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "tools/ToolManager.h"
#include "tools/handlers/CropToolHandler.h"

#include "annotations/AnnotationLayer.h"
#include "annotations/MarkerStroke.h"
#include "annotations/MosaicRectAnnotation.h"
#include "annotations/MosaicStroke.h"
#include "annotations/PolylineAnnotation.h"
#include "pinwindow/RegionLayoutManager.h"
#include "pinwindow/RegionLayoutRenderer.h"
#include "utils/CoordinateHelper.h"

namespace {

QPixmap createPatternPixmap(int width, int height, qreal dpr = 1.0)
{
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            image.setPixelColor(x, y, QColor(x % 256, y % 256, (x + y) % 256, 255));
        }
    }
    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

bool pixmapsEqual(const QPixmap& lhs, const QPixmap& rhs)
{
    if (lhs.isNull() != rhs.isNull()) {
        return false;
    }
    if (lhs.size() != rhs.size()) {
        return false;
    }
    if (!qFuzzyCompare(lhs.devicePixelRatio(), rhs.devicePixelRatio())) {
        return false;
    }
    return lhs.toImage() == rhs.toImage();
}

bool regionHasNonWhitePixel(const QImage& image, const QRect& region)
{
    const QRect clipped = region.intersected(image.rect());
    if (clipped.isEmpty()) {
        return false;
    }

    for (int y = clipped.top(); y <= clipped.bottom(); ++y) {
        for (int x = clipped.left(); x <= clipped.right(); ++x) {
            const QColor color = image.pixelColor(x, y);
            if (color.red() != 255 || color.green() != 255 || color.blue() != 255 || color.alpha() != 255) {
                return true;
            }
        }
    }

    return false;
}

void addPolyline(AnnotationLayer& layer, const QVector<QPoint>& points,
                 const QColor& color = Qt::red, int width = 3)
{
    layer.addItem(std::make_unique<PolylineAnnotation>(
        points, color, width, LineEndStyle::None, LineStyle::Solid));
}

// Enough annotations to cover the former 50-item content limit.
void addFiftyPolylines(AnnotationLayer& layer)
{
    for (int i = 0; i < 50; ++i) {
        addPolyline(layer, {QPoint(20 + i, 20 + i), QPoint(80 + i, 40 + i)}, Qt::red, 2);
    }
}

void addSampleMarker(AnnotationLayer& layer)
{
    const QVector<QPointF> points = {
        QPointF(70, 55),
        QPointF(110, 75),
        QPointF(150, 85),
        QPointF(185, 95)
    };
    layer.addItem(std::make_unique<MarkerStroke>(points, QColor(Qt::red), 20));
}

QImage drawOnWhite(AnnotationLayer& layer, const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    layer.draw(painter);
    painter.end();
    return image;
}

QImage drawOnTransparent(const AnnotationItem& item, const QSize& size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    item.draw(painter);
    painter.end();
    return image;
}

constexpr int kMosaicBlockSize = 12;

QImage drawMosaic(const QRect& rect, const QPixmap& source, const QSize& size)
{
    const MosaicRectAnnotation mosaic(rect, std::make_shared<const QPixmap>(source),
                                      kMosaicBlockSize, MosaicBlurType::Pixelate);
    return drawOnTransparent(mosaic, size);
}

const QRect kLeftRegionRect(0, 0, 100, 100);
const QRect kRightRegionRect(110, 0, 100, 100);

LayoutRegion makeRegion(const QImage& source, const QRect& rect, int index = 0)
{
    LayoutRegion region;
    region.rect = rect;
    region.originalRect = rect;
    region.image = source.copy(rect);
    region.index = index;
    return region;
}

// Two 100x100 regions with a 10 px gap, cut from a 210x100 image.
QVector<LayoutRegion> sideBySideRegions(const QImage& source)
{
    return {makeRegion(source, kLeftRegionRect), makeRegion(source, kRightRegionRect)};
}

QVector<LayoutRegion> numberedSideBySideRegions(const QImage& source)
{
    return {makeRegion(source, kLeftRegionRect, 1), makeRegion(source, kRightRegionRect, 2)};
}

QImage redAndBlueRegionsImage()
{
    QImage image(210, 100, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.fillRect(kLeftRegionRect, Qt::red);
    painter.fillRect(kRightRegionRect, Qt::blue);
    painter.end();
    return image;
}

void dragRightRegionBy40(RegionLayoutManager& manager)
{
    manager.selectRegion(1);
    manager.startDrag(QPoint(160, 50));
    manager.updateDrag(QPoint(200, 50));
    manager.finishDrag();
}

QRect layoutButtonsRect(const QRect& controlsRect)
{
    return RegionLayoutRenderer::confirmButtonRect(controlsRect)
        .united(RegionLayoutRenderer::cancelButtonRect(controlsRect));
}

void sendMouse(PinWindow& window, QEvent::Type type, const QPointF& pos,
               Qt::MouseButtons buttons = Qt::LeftButton,
               Qt::MouseButton button = Qt::LeftButton)
{
    QMouseEvent event(type, pos, QPointF(window.mapToGlobal(pos.toPoint())),
                      button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &event);
}

}  // namespace

class TestPinWindowCropUndo : public QObject
{
    Q_OBJECT

private:
    static CropToolHandler* openCropTool(PinWindow& window);

private slots:
    void initTestCase();
    void benchmarkImageHistory_data();
    void benchmarkImageHistory();
    void imageHistoryBudget_data();
    void imageHistoryBudget();
    void imageHistoryCountsSharedRegions();
    void testApplyCrop_RotatedState_CropsExpectedOriginalRegion();
    void testApplyCrop_ZoomedState_CropsExpectedSourceRegion();
    void testApplyCrop_ClearsMultiRegionMetadataAndUndoRestoresIt();
    void testUndoCrop_ZoomedState_RestoresAnnotationPosition();
    void testUndoCrop_RestoresPixmapAndTransformState();
    void testUndoCrop_RestoresAnnotationPosition();
    void cropThenMoveUndoesInOrder();
    void moveThenCropUndoesInOrder();
    void undoDuringGestureLeavesCrop();
    void testApplyCrop_MarkerStroke_RemainsAlignedAfterTranslation();
    void testUndoCrop_MarkerStroke_RestoresOriginalPosition();
    void testApplyCrop_RefreshesMosaicSourceInsideRemoveCommand();
    void testApplyCrop_RefreshesMosaicSourceInsideUndoneAddCommand();
    void testRegionLayoutApply_MovesAnnotationAfterSuccessfulRecompose();
    void firstMosaicLayoutAtRoundedZoom()
    {
        auto source = createPatternPixmap(211, 100);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.resetZoom();
        window.initializeAnnotationComponents();
        auto stroke = std::make_unique<MosaicStroke>(
            QVector<QPoint>{{111, 30}, {111, 60}}, window.m_sharedSourcePixmap, 2);
        auto* mask = stroke.get();
        window.m_annotationLayer->addItem(std::move(stroke));
        window.setMultiRegionData({makeRegion(source.toImage(), kLeftRegionRect, 1),
                                   makeRegion(source.toImage(), QRect(111, 0, 100, 100), 2)});
        window.setZoomLevel(0.75);
        window.enterRegionLayoutMode();
        auto* manager = window.m_regionLayoutManager;
        QVERIFY(manager);
        manager->selectRegion(1);
        manager->startDrag({160, 50});
        manager->updateDrag({180, 50});
        manager->finishDrag();
        const auto preview = window.exportPixmapForMerge().toImage();
        QVERIFY(preview.pixel(131, 45) != source.toImage().pixel(111, 45));
        window.exitRegionLayoutMode(true);
        window.resetZoom();
        QCOMPARE(mask->exactOrigin(), QPointF(131, 30));
        QVERIFY(window.exportPixmapForMerge().toImage().pixel(131, 45) != source.toImage().pixel(111, 45));
        window.handleToolbarUndo();
        QCOMPARE(mask->exactOrigin(), QPointF(111, 30));
        window.handleToolbarRedo();
        QCOMPARE(mask->exactOrigin(), QPointF(131, 30));
    }

    void mosaicLayoutAcrossZoom_data()
    {
        QTest::addColumn<bool>("undo");
        QTest::newRow("fractional-move") << true;
        QTest::newRow("redo-near-gap") << false;
    }

    void mosaicLayoutAcrossZoom()
    {
        QFETCH(bool, undo);
        const QPixmap source = createPatternPixmap(211, 100);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setZoomLevel(undo ? 0.75 : 1.0);
        window.initializeAnnotationComponents();
        auto* layer = window.m_annotationLayer;
        const int x = undo ? 120 : 114;
        const qreal sourceX = qreal(x) * source.width() / window.width();
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{x, 30}, {x, 60}}, window.m_sharedSourcePixmap, 2));
        window.setMultiRegionData({makeRegion(source.toImage(), kLeftRegionRect, 1),
                                   makeRegion(source.toImage(), QRect(111, 0, 100, 100), 2)});
        window.enterRegionLayoutMode();
        auto* manager = window.m_regionLayoutManager;
        QVERIFY(manager);
        const int shift = undo ? 3 : 40;
        manager->selectRegion(1);
        manager->startDrag({160, 50});
        manager->updateDrag({160 + shift, 50});
        manager->finishDrag();
        window.exitRegionLayoutMode(true);
        const auto* stroke = dynamic_cast<const MosaicStroke*>(layer->itemAt(0));
        QVERIFY(stroke);
        const qreal movedX = (sourceX + shift) * window.width() / (source.width() + shift);
        QCOMPARE(stroke->exactOrigin().x(), movedX);
        QCOMPARE(stroke->points().first().x(), qRound(movedX));
        if (undo) {
            window.setZoomLevel(3.0);
            window.handleToolbarUndo();
            QCOMPARE(stroke->exactOrigin().x(), sourceX * 3);
            QCOMPARE(stroke->points().first().x(), qRound(sourceX * 3));
        } else {
            window.handleToolbarUndo();
            window.setZoomLevel(0.1);
            window.handleToolbarRedo();
            window.resetZoom();
            QCOMPARE(stroke->points().first().x(), x + shift);
        }
    }

    void automaticLayoutUndoPreservesAnnotationHistory();
    void automaticLayoutUndoBeforeOpeningToolbar();
    void automaticLayoutPreservesExistingRedoSnapshots();
    void testRegionLayoutApply_RefreshesMosaicSourceInsideUndoneAddCommand();
    void testRegionLayoutApply_PreservesNativeRegionForNextEdit();
    void testRegionLayoutApply_RecomposeFailureKeepsModeActive();
    void testRegionLayoutZoomMapsRenderingInputAndApply_data();
    void testRegionLayoutZoomMapsRenderingInputAndApply();
    void testRegionLayoutFreezesZoomDuringSession();
    void testRegionLayoutZoomedAnnotationFollowsRegion();
    void testRegionLayoutZoomAndRotationShareOneTransform();
    void testRegionLayoutChromeStaysFixedInView_data();
    void testRegionLayoutChromeStaysFixedInView();
    void testRegionLayoutOverlappingHandleTargetsChooseClosest();
    void testRegionLayoutKeepsControlsOnScreenAndRestoresPosition();
    void testRegionLayoutDefersScreenClampUntilGestureEnds();
    void transformedLayoutGesture_data();
    void transformedLayoutGesture();
    void testApplyCrop_EdgeEndpointCoordinate_ClampsToLastPixelColumn();
    void testPreciseSourceSampleRectForRegion_UsesScreenLocalCoordinates();
    void testDisplaySourceRectForTarget_PrefersTranslationOverScaling();
    void testSetSourceRegion_FractionalDpr_PreservesExactLogicalSize();
    void testSetSourceRegion_PreservesNativeColors_data();
    void testSetSourceRegion_PreservesNativeColors();
    void testCropUndoRedo_FractionalDpr_RestoresExactLogicalSize();
    void testHandleToolbarUndo_PrioritizesCropWhenNoPostCropAnnotations();
    void testHandleToolbarUndo_PrioritizesPostCropAnnotationsFirst();
    void testHandleToolbarUndo_DoesNothingDuringHistoryLock();
    void testHandleToolbarUndo_UsesStableCropBoundaryBeyondFiftyAnnotations();
    void testHandleToolbarRedo_ReappliesCropAfterUndo();
    void testHandleToolbarRedo_DoesNothingDuringHistoryLock();
    void testTransformChange_ClearsCropHistory();
    void testHandleToolbarRedo_PrioritizesCropBeforePostCropAnnotationRedo();
    void testHandleToolbarRedo_UsesStableCropBoundaryBeyondFiftyAnnotations();
    void testHandleToolbarUndo_InPlaceCacheInvalidationDoesNotPreemptCropUndo();
    void testHandleToolbarUndo_NonTopRemovalPrecedesCropUndo();
    void testHandleToolbarRedo_NewAnnotationBranchInvalidatesCropRedo();
    void testHistoryFloorInvalidatesUnreachableCropBoundary();
    void cropDraft_ReleaseDoesNotCropAndEscapeLeavesNoUndo();
    void cropDraft_EnterAppliesOnceAndUndoRestores();
    void cropDraft_SourcePixelsAtHighDpr_CropsExactPixels();
    void cropDraft_ZoomedView_MovesAnnotationsWithImage();
    void cropDraft_RotatedAndFlipped_CropsWhatIsSelected_data();
    void cropDraft_RotatedAndFlipped_CropsWhatIsSelected();
    void cropDraft_ArrowKeysMoveOneSourcePixelOnScreenDirection_data();
    void cropDraft_ArrowKeysMoveOneSourcePixelOnScreenDirection();
    void cropDraft_SwitchingToolDiscardsDraft();
    void cropDraft_ReplacedImageDiscardsDraft();
    void cropDraft_HidingToolbarWithSpaceDiscardsDraft();
    void cropDraft_FractionalSampleRect_KeepsExactExtent();
    void cropDraft_WholeImageAppliesWithoutUndoEntry();
    void cropDraft_SubToolbarShowsSizeAndAspect();
    void cropDraft_DoubleClickAppliesInsideOnly();
    void cropDraft_PressOverAnnotationBelongsToCropTool();
    void cropDraft_LiveUpdateGatesTheTool();
    void cropDraft_RefusedCommitKeepsDraft();
    void cropDraft_LostReleaseDoesNotLeaveADragBehind();
    void cropDraft_ChoosingCropAgainKeepsDraft();
    void cropDraft_AnnotationsMoveExactly_data();
    void cropDraft_AnnotationsMoveExactly();
    void cropDraft_OffGridCropMovesEveryAnnotationAlike();
    void cropDraft_ClearsMultiRegionMetadataAndUndoRestoresIt();
    void cropDraft_ZoomedOutAndLastColumn();
};

CropToolHandler* TestPinWindowCropUndo::openCropTool(PinWindow& window)
{
    window.showToolbar();
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    return window.cropToolHandler();
}

void TestPinWindowCropUndo::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("No screens available for PinWindow tests in this environment.");
    }
}

void TestPinWindowCropUndo::benchmarkImageHistory_data()
{
    QTest::addColumn<QSize>("size");
    QTest::newRow("4k") << QSize(3840, 2160);
    QTest::newRow("long") << QSize(1440, 30000);
}

void TestPinWindowCropUndo::benchmarkImageHistory()
{
    if (!qEnvironmentVariableIsSet("SNAPTRAY_HISTORY_BENCHMARK"))
        QSKIP("Set SNAPTRAY_HISTORY_BENCHMARK=1 and run one size per process");
    QFETCH(QSize, size);
    constexpr int edits = 10;
    constexpr int rowsPerEdit = 8;
    QPixmap source(size);
    QVERIFY(!source.isNull());
    {
        QPainter painter(&source);
        QLinearGradient gradient(source.rect().topLeft(), source.rect().bottomRight());
        gradient.setColorAt(0, Qt::darkBlue);
        gradient.setColorAt(1, Qt::yellow);
        painter.fillRect(source.rect(), gradient);
    }
    PinWindow window(source, QPoint(), nullptr, false, false);
    source = {};
    const auto sample = [&](const char* phase) {
        qint64 privateBytes = -1, workingSet = -1, peak = -1;
#ifdef Q_OS_WIN
        PROCESS_MEMORY_COUNTERS_EX usage{};
        QVERIFY(K32GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage), sizeof(usage)));
        privateBytes = usage.PrivateUsage;
        workingSet = usage.WorkingSetSize;
        peak = usage.PeakWorkingSetSize;
#endif
        qInfo() << "IMAGE_HISTORY" << phase << window.m_cropUndoStack.size()
                << window.m_cropRedoStack.size() << privateBytes << workingSet << peak;
    };
    sample("start");
    for (int i = 1; i <= edits; ++i) {
        const QRect crop(0, 0, size.width(), size.height() - i * rowsPerEdit);
        QVERIFY(window.applyCropSourcePixels(crop));
        QCOMPARE(window.m_originalPixmap.size(), crop.size());
        sample("crop");
    }
    const int retained = int(window.m_cropUndoStack.size());
    QVERIFY(retained > 0);
    for (int i = 0; i < retained; ++i) {
        window.undoCrop();
        sample("undo");
    }
    QCOMPARE(window.m_cropRedoStack.size(), retained);
    for (int i = 0; i < retained; ++i) {
        window.redoCrop();
        sample("redo");
    }
    QCOMPARE(window.m_cropUndoStack.size(), retained);
    window.clearCropUndoHistory();
    sample("clear");
}

void TestPinWindowCropUndo::imageHistoryBudget_data()
{
    QTest::addColumn<qint64>("budget");
    QTest::addColumn<int>("retained");
    // At step 12 the canvas is 128 x 104. The two prior heights are 106 and 108.
    constexpr qint64 threeStates = 128LL * (104 + 106 + 108) * 4;
    QTest::newRow("exact-shared-boundary") << threeStates << 2;
    QTest::newRow("one-byte-short") << (threeStates - 1) << 1;
    QTest::newRow("oversized-latest") << qint64(1) << 1;
    QTest::newRow("step-cap") << PinWindow::kImageHistoryBudget << 10;
}

void TestPinWindowCropUndo::imageHistoryBudget()
{
    QFETCH(qint64, budget);
    QFETCH(int, retained);
    constexpr int edits = 12;
    constexpr int rows = 2;
    const QPixmap original = createPatternPixmap(128, 128, 2.0);
    PinWindow window(original, {}, nullptr, false, false);
    window.m_imageHistoryBudget = budget;
    for (int i = 0; i < edits; ++i) {
        const QRect crop(0, rows, original.width(), original.height() - (i + 1) * rows);
        QVERIFY(window.applyCropSourcePixels(crop));
    }
    QCOMPARE(window.m_cropUndoStack.size(), retained);
    const auto checkState = [&](int step) {
        const int top = step * rows;
        const auto expected = original.copy(0, top, original.width(), original.height() - top);
        QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));
        QCOMPARE(window.m_cropUndoStack.size() + window.m_cropRedoStack.size(), retained);
    };
    checkState(edits);
    for (int i = 1; i <= retained; ++i) {
        window.handleToolbarUndo();
        checkState(edits - i);
    }
    QVERIFY(!window.canUndoCrop());
    for (int i = retained; i > 0; --i) {
        window.handleToolbarRedo();
        checkState(edits - i + 1);
    }
    QVERIFY(!window.canRedoCrop());
    window.handleToolbarUndo();
    QVERIFY(window.canRedoCrop());
    const auto branch = window.m_originalPixmap;
    QVERIFY(window.applyCropSourcePixels(QRect(0, 0, branch.width() - rows, branch.height())));
    QVERIFY(!window.canRedoCrop());
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, branch));
    window.clearCropUndoHistory();
    QVERIFY(!window.canUndoCrop());
    QVERIFY(!window.canRedoCrop());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, branch));
}

void TestPinWindowCropUndo::imageHistoryCountsSharedRegions()
{
    const QPixmap source = createPatternPixmap(128, 128);
    PinWindow window(source, {}, nullptr, false, false);
    LayoutRegion left;
    left.rect = left.originalRect = QRect(0, 0, 64, 128);
    left.image = QImage(left.rect.size(), QImage::Format_RGB32);
    left.image.fill(Qt::red);
    LayoutRegion right = left;
    right.rect = right.originalRect = left.rect.translated(64, 0);
    right.index = 2;
    window.setMultiRegionData({left, right});
    // Both copies of the same region fit once alongside three distinct canvases.
    window.m_imageHistoryBudget = 128LL * (128 + 120 + 112) * 4 + left.image.sizeInBytes();
    QVERIFY(window.applyCropSourcePixels(QRect(0, 0, 128, 120)));
    QVERIFY(window.applyCropSourcePixels(QRect(0, 0, 128, 112)));
    QCOMPARE(window.m_cropUndoStack.size(), 2);
    window.undoCrop();
    // A larger replacement crop fits the pixmaps alone, but not the region.
    QVERIFY(window.applyCropSourcePixels(QRect(0, 0, 128, 116)));
    QCOMPARE(window.m_cropUndoStack.size(), 1);
    window.undoCrop();
    QCOMPARE(window.m_originalPixmap.size(), QSize(128, 120));
    QVERIFY(!window.canUndoCrop());
}

void TestPinWindowCropUndo::testApplyCrop_RotatedState_CropsExpectedOriginalRegion()
{
    QPixmap source = createPatternPixmap(140, 90);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.rotateRight();
    QCOMPARE(window.m_rotationAngle, 90);

    const QRect cropRect(15, 18, 50, 30);
    const QPixmap expected = source.copy(cropRect);

    window.applyCrop(cropRect);

    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));
    QCOMPARE(window.m_rotationAngle, 90);
    QCOMPARE(window.m_flipHorizontal, false);
    QCOMPARE(window.m_flipVertical, false);
}

void TestPinWindowCropUndo::testApplyCrop_ZoomedState_CropsExpectedSourceRegion()
{
    QPixmap source = createPatternPixmap(180, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.setZoomLevel(2.0);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    QVector<QPoint> points = {QPoint(100, 70), QPoint(130, 90)};
    addPolyline(*window.m_annotationLayer, points);

    const QRect toolCropRect(41, 21, 80, 60);  // tool-space (zoomed) coordinates
    const QPixmap expected = source.copy(QRect(20, 10, 41, 31));

    window.applyCrop(toolCropRect);

    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));

    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    const QVector<QPoint> shiftedPoints = polyline->points();
    QCOMPARE(shiftedPoints.size(), points.size());
    QCOMPARE(shiftedPoints[0], points[0] - QPoint(40, 20));
    QCOMPARE(shiftedPoints[1], points[1] - QPoint(40, 20));
}

void TestPinWindowCropUndo::testApplyCrop_ClearsMultiRegionMetadataAndUndoRestoresIt()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    QVector<LayoutRegion> regions = {
        makeRegion(source.toImage(), QRect(0, 0, 100, 120), 0),
        makeRegion(source.toImage(), QRect(100, 0, 100, 120), 1)
    };
    regions[0].color = QColor("#3daee9");
    regions[1].color = QColor("#2ecc71");

    window.setMultiRegionData(regions);
    QVERIFY(window.m_hasMultiRegionData);
    QCOMPARE(window.m_storedRegions.size(), regions.size());

    window.applyCrop(QRect(30, 20, 100, 70));

    QVERIFY(!window.m_hasMultiRegionData);
    QVERIFY(window.m_storedRegions.isEmpty());

    window.undoCrop();

    QVERIFY(window.m_hasMultiRegionData);
    QCOMPARE(window.m_storedRegions.size(), regions.size());
    QCOMPARE(window.m_storedRegions[0].rect, regions[0].rect);
    QCOMPARE(window.m_storedRegions[1].rect, regions[1].rect);
    QCOMPARE(window.m_storedRegions[0].originalRect, regions[0].originalRect);
    QCOMPARE(window.m_storedRegions[1].originalRect, regions[1].originalRect);
    QCOMPARE(window.m_storedRegions[0].index, regions[0].index);
    QCOMPARE(window.m_storedRegions[1].index, regions[1].index);
}

void TestPinWindowCropUndo::testUndoCrop_ZoomedState_RestoresAnnotationPosition()
{
    QPixmap source = createPatternPixmap(180, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.setZoomLevel(2.0);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    QVector<QPoint> points = {QPoint(100, 70), QPoint(130, 90)};
    addPolyline(*window.m_annotationLayer, points);

    const QRect toolCropRect(41, 21, 80, 60);
    window.applyCrop(toolCropRect);

    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    const QVector<QPoint> croppedPoints = polyline->points();
    QCOMPARE(croppedPoints[0], points[0] - QPoint(40, 20));
    QCOMPARE(croppedPoints[1], points[1] - QPoint(40, 20));

    window.undoCrop();

    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    QCOMPARE(polyline->points(), points);
}

void TestPinWindowCropUndo::testUndoCrop_RestoresPixmapAndTransformState()
{
    QPixmap source = createPatternPixmap(160, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.rotateRight();
    window.flipHorizontal();
    window.flipVertical();

    const QPixmap originalPixmap = window.m_originalPixmap;
    const int originalRotation = window.m_rotationAngle;
    const bool originalFlipH = window.m_flipHorizontal;
    const bool originalFlipV = window.m_flipVertical;

    window.applyCrop(QRect(25, 20, 70, 40));
    QVERIFY(!window.m_cropUndoStack.isEmpty());

    window.undoCrop();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, originalPixmap));
    QCOMPARE(window.m_rotationAngle, originalRotation);
    QCOMPARE(window.m_flipHorizontal, originalFlipH);
    QCOMPARE(window.m_flipVertical, originalFlipV);
    QVERIFY(window.m_cropUndoStack.isEmpty());
}

void TestPinWindowCropUndo::testUndoCrop_RestoresAnnotationPosition()
{
    QPixmap source(220, 140);
    source.fill(Qt::white);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();

    QVERIFY(window.m_annotationLayer != nullptr);

    QVector<QPoint> points = {QPoint(50, 40), QPoint(110, 60)};
    addPolyline(*window.m_annotationLayer, points);

    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    const QVector<QPoint> originalPoints = polyline->points();

    const QRect cropRect(20, 10, 150, 100);
    window.applyCrop(cropRect);

    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    const QVector<QPoint> croppedPoints = polyline->points();
    QCOMPARE(croppedPoints[0], originalPoints[0] - QPoint(20, 10));
    QCOMPARE(croppedPoints[1], originalPoints[1] - QPoint(20, 10));

    window.undoCrop();

    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    const QVector<QPoint> restoredPoints = polyline->points();
    QCOMPARE(restoredPoints, originalPoints);
}

void TestPinWindowCropUndo::testApplyCrop_MarkerStroke_RemainsAlignedAfterTranslation()
{
    QPixmap source = createPatternPixmap(260, 180);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addSampleMarker(*window.m_annotationLayer);

    auto* marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    const QRect originalRect = marker->boundingRect();

    // Warm marker cache before crop to reproduce stale-cache behavior.
    drawOnWhite(*window.m_annotationLayer, QSize(260, 180));

    const QRect cropRect(60, 40, 140, 100);
    window.applyCrop(cropRect);

    marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);

    const QRect expectedRect = originalRect.translated(-cropRect.topLeft());
    QCOMPARE(marker->boundingRect(), expectedRect);

    const QImage translated = drawOnWhite(*window.m_annotationLayer, QSize(140, 100));

    QVERIFY(regionHasNonWhitePixel(translated, expectedRect.adjusted(-2, -2, 2, 2)));
}

void TestPinWindowCropUndo::testUndoCrop_MarkerStroke_RestoresOriginalPosition()
{
    QPixmap source = createPatternPixmap(260, 180);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addSampleMarker(*window.m_annotationLayer);

    auto* marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    const QRect originalRect = marker->boundingRect();

    drawOnWhite(*window.m_annotationLayer, QSize(260, 180));

    const QRect cropRect(60, 40, 140, 100);
    const QRect expectedRect = originalRect.translated(-cropRect.topLeft());

    window.applyCrop(cropRect);
    marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    QCOMPARE(marker->boundingRect(), expectedRect);

    window.undoCrop();
    marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    QCOMPARE(marker->boundingRect(), originalRect);
}

void TestPinWindowCropUndo::testApplyCrop_RefreshesMosaicSourceInsideRemoveCommand()
{
    QPixmap source = createPatternPixmap(240, 160);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);
    QVERIFY(window.m_sharedSourcePixmap != nullptr);

    const QRect originalRect(90, 70, 50, 30);
    window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
        originalRect, window.m_sharedSourcePixmap, kMosaicBlockSize, MosaicBlurType::Pixelate));

    window.m_annotationLayer->setSelectedIndex(0);
    QVERIFY(window.m_annotationLayer->removeSelectedItem());
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(0));
    QVERIFY(window.m_annotationLayer->canUndo());

    const QRect cropRect(60, 40, 120, 90);
    window.applyCrop(cropRect);

    // Undo deletion to restore the Mosaic item from command-owned storage.
    window.m_annotationLayer->undo();
    auto* restored = dynamic_cast<MosaicRectAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(restored != nullptr);

    const QImage actual = drawOnTransparent(*restored, QSize(120, 90));

    const QImage expected = drawMosaic(
        originalRect.translated(-cropRect.topLeft()), source.copy(cropRect), QSize(120, 90));

    QCOMPARE(actual, expected);
}

void TestPinWindowCropUndo::testApplyCrop_RefreshesMosaicSourceInsideUndoneAddCommand()
{
    QPixmap source = createPatternPixmap(240, 160);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QRect originalRect(90, 70, 50, 30);
    window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
        originalRect, window.m_sharedSourcePixmap, kMosaicBlockSize, MosaicBlurType::Pixelate));
    window.m_annotationLayer->undo();
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(0));
    QVERIFY(window.m_annotationLayer->canRedo());

    const QRect cropRect(60, 40, 120, 90);
    window.applyCrop(cropRect);
    window.m_annotationLayer->redo();

    auto* restored = dynamic_cast<MosaicRectAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(restored != nullptr);

    const QImage actual = drawOnTransparent(*restored, QSize(120, 90));

    const QImage expected = drawMosaic(
        originalRect.translated(-cropRect.topLeft()), source.copy(cropRect), QSize(120, 90));

    QCOMPARE(actual, expected);
}

void TestPinWindowCropUndo::testRegionLayoutApply_MovesAnnotationAfterSuccessfulRecompose()
{
    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QVector<LayoutRegion> regions = numberedSideBySideRegions(source.toImage());

    const QVector<QPointF> points = {QPointF(130, 30), QPointF(160, 60)};
    window.m_annotationLayer->addItem(
        std::make_unique<MarkerStroke>(points, QColor(Qt::red), 12));
    auto* marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    const QRect originalAnnotationRect = marker->boundingRect();

    window.setMultiRegionData(regions);
    window.enterRegionLayoutMode();
    QVERIFY(window.m_regionLayoutManager != nullptr);
    dragRightRegionBy40(*window.m_regionLayoutManager);
    window.exitRegionLayoutMode(true);

    marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    QCOMPARE(marker->boundingRect(), originalAnnotationRect.translated(40, 0));
    QCOMPARE(window.m_originalPixmap.deviceIndependentSize().toSize(), QSize(250, 100));
    QVERIFY(window.m_sharedSourcePixmap != nullptr);
    QVERIFY(pixmapsEqual(*window.m_sharedSourcePixmap, window.m_originalPixmap));
    const QPixmap arranged = window.m_originalPixmap;
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(marker->boundingRect(), originalAnnotationRect);
    window.handleToolbarRedo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, arranged));
    QCOMPARE(marker->boundingRect(), originalAnnotationRect.translated(40, 0));
}

void TestPinWindowCropUndo::automaticLayoutUndoPreservesAnnotationHistory()
{
    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, {0, 0}, nullptr, false);
    window.showToolbar();
    const QVector<LayoutRegion> regions = numberedSideBySideRegions(source.toImage());
    auto* layer = window.m_annotationLayer;
    addPolyline(*layer, {{130, 30}, {160, 60}});
    const auto id = layer->idAt(0);
    const QRect beforeMove = layer->itemAt(0)->boundingRect();
    QVERIFY(layer->beginGesture(id));
    layer->itemAt(0)->translate({5, 5});
    QVERIFY(layer->commitGesture(AnnotationLayer::ModifyGeometry));
    const QRect beforeLayout = layer->itemAt(0)->boundingRect();
    window.setMultiRegionData(regions);
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->setArrangementMode(3);
    window.m_regionLayoutManager->moveArrangementItem(1, -1);
    window.exitRegionLayoutMode(true);
    const QPixmap arranged = window.m_originalPixmap;
    const QRect afterLayout = layer->itemAt(0)->boundingRect();
    QVERIFY(afterLayout != beforeLayout);
    QCOMPARE(window.m_cropUndoStack.size(), 1);

    // A post-layout geometry edit creates newer hidden snapshots on undo.
    QVERIFY(layer->beginGesture(id));
    layer->itemAt(0)->translate({9, 4});
    QVERIFY(layer->commitGesture(AnnotationLayer::ModifyGeometry));
    const QRect afterNewMove = layer->itemAt(0)->boundingRect();
    window.handleToolbarUndo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), afterLayout);
    window.handleToolbarUndo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), beforeLayout);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    window.handleToolbarUndo(); // pre-layout Modify swaps its owned snapshot
    QCOMPARE(layer->itemAt(0)->boundingRect(), beforeMove);
    window.handleToolbarRedo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), beforeLayout);
    window.handleToolbarRedo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), afterLayout);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, arranged));
    window.handleToolbarRedo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), afterNewMove);
    window.handleToolbarUndo();
    window.handleToolbarUndo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), beforeLayout);
    window.handleToolbarRedo();
    window.handleToolbarRedo();
    QCOMPARE(layer->itemAt(0)->boundingRect(), afterNewMove);

    // A different crop discards the layout and its dependent geometry edit.
    window.handleToolbarUndo();
    window.handleToolbarUndo();
    window.applyCrop(QRect(0, 0, 210, 90));
    QCOMPARE(window.m_originalPixmap.height(), 90);
    QVERIFY(!layer->canRedo());
    QCOMPARE(layer->itemAt(0)->boundingRect(), beforeLayout);
}

void TestPinWindowCropUndo::automaticLayoutUndoBeforeOpeningToolbar()
{
    const auto source = createPatternPixmap(210, 100);
    PinWindow window(source, {0, 0}, nullptr, false);
    QVERIFY(!window.m_annotationLayer);
    window.setMultiRegionData(sideBySideRegions(source.toImage()));
    window.setZoomLevel(2.0);
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->setArrangementMode(3);
    window.exitRegionLayoutMode(true);
    const auto arranged = window.m_originalPixmap;
    QVERIFY(!pixmapsEqual(arranged, source));
    QCOMPARE(window.getExportPixmapWithAnnotations().size(), arranged.size());
    window.setZoomLevel(0.75);
    QCOMPARE(window.getExportPixmapWithAnnotations().size(), arranged.size());
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString outputPath = directory.filePath("arranged.png");
    QVERIFY(window.getExportPixmapWithAnnotations().save(outputPath));
    QCOMPARE(QImage(outputPath).convertToFormat(QImage::Format_ARGB32),
             arranged.toImage().convertToFormat(QImage::Format_ARGB32));
    window.showToolbar();
    QVERIFY(window.canUndoCrop());
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    window.handleToolbarRedo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, arranged));
}

void TestPinWindowCropUndo::automaticLayoutPreservesExistingRedoSnapshots()
{
    PinWindow window(createPatternPixmap(210, 100), {0, 0}, nullptr, false);
    window.showToolbar();
    auto* layer = window.m_annotationLayer;
    addPolyline(*layer, {{20, 30}, {50, 60}});
    const auto id = layer->idAt(0);
    const QRect left = layer->itemAt(0)->boundingRect();
    QVERIFY(layer->beginGesture(id));
    layer->itemAt(0)->translate({110, 0});
    QVERIFY(layer->commitGesture(AnnotationLayer::ModifyGeometry));
    layer->undo(); // an existing redo snapshot belongs to a different region
    window.setMultiRegionData(sideBySideRegions(window.m_originalPixmap.toImage()));
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->setArrangementMode(3);
    window.exitRegionLayoutMode(true);
    window.handleToolbarRedo(); // redo old Modify in the arranged coordinate space
    const QRect arrangedRight = layer->itemAt(0)->boundingRect();
    QCOMPARE(arrangedRight, left.translated(0, 108));
    for (int repeat = 0; repeat < 3; ++repeat) {
        window.handleToolbarUndo(); // replaces the Modify snapshot object
        window.handleToolbarUndo(); // undo layout
        QCOMPARE(layer->itemAt(0)->boundingRect(), left);
        window.handleToolbarRedo(); // redo layout
        window.handleToolbarRedo(); // redo old Modify
        QCOMPARE(layer->itemAt(0)->boundingRect(), arrangedRight);
    }
}

void TestPinWindowCropUndo::testRegionLayoutApply_RefreshesMosaicSourceInsideUndoneAddCommand()
{
    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);
    QVERIFY(window.m_sharedSourcePixmap != nullptr);

    const QVector<LayoutRegion> regions = numberedSideBySideRegions(source.toImage());

    const QRect originalRect(130, 30, 30, 30);
    window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
        originalRect, window.m_sharedSourcePixmap, kMosaicBlockSize, MosaicBlurType::Pixelate));
    window.m_annotationLayer->undo();
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(0));

    window.setMultiRegionData(regions);
    window.enterRegionLayoutMode();
    QVERIFY(window.m_regionLayoutManager != nullptr);
    dragRightRegionBy40(*window.m_regionLayoutManager);
    window.exitRegionLayoutMode(true);

    window.m_annotationLayer->redo();
    auto* restored = dynamic_cast<MosaicRectAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(restored != nullptr);

    const QImage actual = drawOnTransparent(*restored, QSize(250, 100));

    const QRect movedRect = originalRect.translated(40, 0);
    const QImage expected = drawMosaic(movedRect, window.m_originalPixmap, QSize(250, 100));
    const QImage stale = drawMosaic(movedRect, source, QSize(250, 100));

    QVERIFY(stale != expected);
    QCOMPARE(actual, expected);
}

void TestPinWindowCropUndo::testRegionLayoutApply_PreservesNativeRegionForNextEdit()
{
    const QPixmap source = createPatternPixmap(100, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    const LayoutRegion region = makeRegion(source.toImage(), QRect(0, 0, 100, 100), 1);
    window.setMultiRegionData({region});

    window.enterRegionLayoutMode();
    QVERIFY(window.m_regionLayoutManager != nullptr);
    window.m_regionLayoutManager->selectRegion(0);
    window.m_regionLayoutManager->startResize(
        ResizeHandler::Edge::BottomRight, QPoint(99, 99));
    window.m_regionLayoutManager->updateResize(QPoint(199, 199), false);
    window.m_regionLayoutManager->finishResize();
    window.exitRegionLayoutMode(true);

    QVERIFY(!window.isRegionLayoutMode());
    QCOMPARE(window.m_originalPixmap.deviceIndependentSize().toSize(), QSize(200, 200));
    QCOMPARE(window.m_storedRegions.size(), 1);
    QCOMPARE(window.m_storedRegions[0].rect, QRect(0, 0, 200, 200));
    QCOMPARE(window.m_storedRegions[0].originalRect, QRect(0, 0, 200, 200));
    QCOMPARE(window.m_storedRegions[0].image, source.toImage());
    const QPixmap firstApply = window.m_originalPixmap;

    // The renderer uses the explicit 200x200 rect with the retained 100x100
    // source. Re-entering must not create a transparent quadrant or resample
    // the already resized output again.
    window.enterRegionLayoutMode();
    window.exitRegionLayoutMode(true);

    QVERIFY(!window.isRegionLayoutMode());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, firstApply));
    QVERIFY(window.m_originalPixmap.toImage().pixelColor(199, 199).alpha() > 0);
}

void TestPinWindowCropUndo::testRegionLayoutApply_RecomposeFailureKeepsModeActive()
{
    const QPixmap source = createPatternPixmap(100, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    LayoutRegion invalidRegion;
    invalidRegion.rect = QRect(0, 0, 100, 100);
    invalidRegion.originalRect = invalidRegion.rect;
    invalidRegion.image = QImage();
    invalidRegion.index = 1;
    window.setMultiRegionData({invalidRegion});

    window.enterRegionLayoutMode();
    QVERIFY(window.m_regionLayoutManager != nullptr);
    window.m_regionLayoutManager->selectRegion(0);
    window.m_regionLayoutManager->startDrag(QPoint(50, 50));
    window.m_regionLayoutManager->updateDrag(QPoint(130, 50));
    window.m_regionLayoutManager->finishDrag();
    const QSize activeLayoutSize = window.size();
    QCOMPARE(activeLayoutSize, window.regionLayoutViewportSize(QSize(180, 100)));

    window.exitRegionLayoutMode(true);

    // A failed allocation/invalid source must not exit into a half-applied
    // state. The active layout is left intact so Cancel remains available.
    QVERIFY(window.isRegionLayoutMode());
    QCOMPARE(window.size(), activeLayoutSize);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_storedRegions[0].rect, invalidRegion.rect);

    window.exitRegionLayoutMode(false);
    QVERIFY(!window.isRegionLayoutMode());
    QCOMPARE(window.size(), QSize(100, 100));
}

void TestPinWindowCropUndo::testRegionLayoutZoomMapsRenderingInputAndApply_data()
{
    QTest::addColumn<qreal>("zoom");
    QTest::addColumn<int>("expectedModelDelta");

    QTest::newRow("half") << 0.5 << 40;
    QTest::newRow("double") << 2.0 << 10;
}

void TestPinWindowCropUndo::testRegionLayoutZoomMapsRenderingInputAndApply()
{
    QFETCH(qreal, zoom);
    QFETCH(int, expectedModelDelta);

    const QImage sourceImage = redAndBlueRegionsImage();
    const QPixmap source = QPixmap::fromImage(sourceImage);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.setZoomLevel(zoom);
    window.setMultiRegionData(numberedSideBySideRegions(sourceImage));
    window.enterRegionLayoutMode();
    QVERIFY(window.isRegionLayoutMode());
    QCOMPARE(window.size(), window.regionLayoutViewportSize(QSize(210, 100)));

    const QPointF secondCenterView(190.0 * zoom, 20.0 * zoom);
    const QPointF secondSampleView(180.0 * zoom, 10.0 * zoom);
    QImage rendered(window.size(), QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    window.render(&rendered);
    QCOMPARE(rendered.pixelColor(secondSampleView.toPoint()), QColor(Qt::blue));

    sendMouse(window, QEvent::MouseButtonPress, secondCenterView);
    QCOMPARE(window.m_regionLayoutManager->selectedIndex(), 1);

    const QPointF movedView = secondCenterView + QPointF(20.0, 0.0);
    sendMouse(window, QEvent::MouseMove, movedView, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(window.m_regionLayoutManager->regions()[1].rect.left(),
             110 + expectedModelDelta);
    QCOMPARE(window.size(), window.regionLayoutViewportSize(
        window.m_regionLayoutManager->canvasBounds().size()));

    sendMouse(window, QEvent::MouseButtonRelease, movedView, Qt::NoButton);

    const QPointF confirmView = RegionLayoutRenderer::confirmButtonRect(
        window.regionLayoutControlsRect(
            window.m_regionLayoutManager->canvasBounds().size())).center();
    sendMouse(window, QEvent::MouseButtonPress, confirmView);

    QVERIFY(!window.isRegionLayoutMode());
    QCOMPARE(window.zoomLevel(), zoom);
    const QSize expectedBaseSize(210 + expectedModelDelta, 100);
    QCOMPARE(window.baseContentLogicalSize(), expectedBaseSize);
    QCOMPARE(window.size(), CoordinateHelper::toPhysical(expectedBaseSize, zoom));
    QCOMPARE(window.m_displayPixmap.deviceIndependentSize().toSize(), window.size());
    const QSize appliedSize = window.size();
    window.updateSize();
    QCOMPARE(window.size(), appliedSize);
}

void TestPinWindowCropUndo::testRegionLayoutFreezesZoomDuringSession()
{
    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    window.setMultiRegionData(sideBySideRegions(source.toImage()));
    window.enterRegionLayoutMode();
    dragRightRegionBy40(*window.m_regionLayoutManager);
    QCOMPARE(window.m_regionLayoutManager->canvasBounds().size(), QSize(250, 100));

    window.setZoomLevel(2.0);
    QCOMPARE(window.zoomLevel(), 1.0);
    QCOMPARE(window.size(), window.regionLayoutViewportSize(QSize(250, 100)));
    window.setZoomLevel(0.5);
    QCOMPARE(window.zoomLevel(), 1.0);
    QCOMPARE(window.size(), window.regionLayoutViewportSize(QSize(250, 100)));

    window.exitRegionLayoutMode(false);
    QVERIFY(!window.isRegionLayoutMode());
    QCOMPARE(window.zoomLevel(), 1.0);
    QCOMPARE(window.size(), QSize(210, 100));
    window.updateSize();
    QCOMPARE(window.size(), QSize(210, 100));
}

void TestPinWindowCropUndo::testRegionLayoutZoomedAnnotationFollowsRegion()
{
    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setZoomLevel(2.0);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QVector<QPointF> points = {QPointF(260, 40), QPointF(320, 80)};
    window.m_annotationLayer->addItem(
        std::make_unique<MarkerStroke>(points, QColor(Qt::red), 12));
    auto* marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    const QRect originalRect = marker->boundingRect();

    window.setMultiRegionData(sideBySideRegions(source.toImage()));
    window.enterRegionLayoutMode();
    window.setZoomLevel(0.5);
    QCOMPARE(window.zoomLevel(), 2.0);
    dragRightRegionBy40(*window.m_regionLayoutManager);
    window.exitRegionLayoutMode(true);

    marker = dynamic_cast<MarkerStroke*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(marker != nullptr);
    QCOMPARE(marker->boundingRect(), originalRect.translated(80, 0));
    QCOMPARE(window.zoomLevel(), 2.0);
    QCOMPARE(window.size(), QSize(500, 200));
}

void TestPinWindowCropUndo::testRegionLayoutZoomAndRotationShareOneTransform()
{
    const QImage sourceImage = redAndBlueRegionsImage();
    PinWindow window(QPixmap::fromImage(sourceImage), QPoint(0, 0), nullptr, false);

    window.setZoomLevel(2.0);
    window.rotateRight();
    window.setMultiRegionData(sideBySideRegions(sourceImage));
    window.enterRegionLayoutMode();
    QCOMPARE(window.size(), window.regionLayoutViewportSize(QSize(210, 100)));

    const QSize activeSize = window.size();
    window.rotateRight();
    window.flipHorizontal();
    window.setZoomLevel(0.5);
    QCOMPARE(window.m_rotationAngle, 90);
    QCOMPARE(window.m_flipHorizontal, false);
    QCOMPARE(window.zoomLevel(), 2.0);
    QCOMPARE(window.size(), activeSize);

    const QPointF mappedCenter = window.regionLayoutViewTransform(QSize(210, 100)).map(
        QPointF(160, 50));
    QCOMPARE(mappedCenter.toPoint(), QPoint(100, 320));

    QImage rendered(window.size(), QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    window.render(&rendered);
    QCOMPARE(rendered.pixelColor(mappedCenter.toPoint()), QColor(Qt::blue));

    sendMouse(window, QEvent::MouseButtonPress, mappedCenter);
    QCOMPARE(window.m_regionLayoutManager->selectedIndex(), 1);
}

void TestPinWindowCropUndo::testRegionLayoutChromeStaysFixedInView_data()
{
    QTest::addColumn<qreal>("zoom");
    QTest::newRow("minimum") << 0.1;
    QTest::newRow("half") << 0.5;
    QTest::newRow("double") << 2.0;
    QTest::newRow("maximum") << 5.0;
}

void TestPinWindowCropUndo::testRegionLayoutChromeStaysFixedInView()
{
    QFETCH(qreal, zoom);

    const QPixmap source = createPatternPixmap(500, 300);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    const LayoutRegion region = makeRegion(source.toImage(), QRect(0, 0, 500, 300));

    window.setZoomLevel(zoom);
    window.setMultiRegionData({region});
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->selectRegion(0);

    const QRect controlsRect = window.regionLayoutControlsRect(QSize(500, 300));
    const QRect confirmRect = RegionLayoutRenderer::confirmButtonRect(controlsRect);
    const QRect cancelRect = RegionLayoutRenderer::cancelButtonRect(controlsRect);
    QCOMPARE(confirmRect.size(), QSize(
        LayoutModeConstants::kButtonWidth,
        LayoutModeConstants::kButtonHeight));
    QCOMPARE(cancelRect.size(), confirmRect.size());
    QVERIFY(window.rect().contains(confirmRect));
    QVERIFY(window.rect().contains(cancelRect));

    const QTransform modelToView = window.regionLayoutViewTransform(QSize(500, 300));
    const QPoint topLeft = modelToView.map(QPointF(0.0, 0.0)).toPoint();
    QCOMPARE(window.regionLayoutHandleAtWidget(topLeft),
             ResizeHandler::Edge::TopLeft);
    QCOMPARE(window.regionLayoutHandleAtWidget(topLeft + QPoint(7, 0)),
             ResizeHandler::Edge::TopLeft);
    QCOMPARE(window.regionLayoutHandleAtWidget(topLeft + QPoint(9, 0)),
             ResizeHandler::Edge::None);
}

void TestPinWindowCropUndo::testRegionLayoutOverlappingHandleTargetsChooseClosest()
{
    const QPixmap source = createPatternPixmap(100, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    const LayoutRegion region = makeRegion(source.toImage(), QRect(0, 0, 100, 100));

    window.setZoomLevel(0.1);
    window.setMultiRegionData({region});
    window.enterRegionLayoutMode();
    window.m_regionLayoutManager->selectRegion(0);

    const QTransform modelToView = window.regionLayoutViewTransform(QSize(100, 100));
    const QRect viewRect = modelToView.mapRect(QRectF(region.rect)).toAlignedRect();
    const QPair<ResizeHandler::Edge, QPoint> handles[] = {
        {ResizeHandler::Edge::TopLeft, viewRect.topLeft()},
        {ResizeHandler::Edge::Top, QPoint(viewRect.center().x(), viewRect.top())},
        {ResizeHandler::Edge::TopRight, viewRect.topRight()},
        {ResizeHandler::Edge::Right, QPoint(viewRect.right(), viewRect.center().y())},
        {ResizeHandler::Edge::BottomRight, viewRect.bottomRight()},
        {ResizeHandler::Edge::Bottom, QPoint(viewRect.center().x(), viewRect.bottom())},
        {ResizeHandler::Edge::BottomLeft, viewRect.bottomLeft()},
        {ResizeHandler::Edge::Left, QPoint(viewRect.left(), viewRect.center().y())}
    };
    for (const auto& handle : handles) {
        QCOMPARE(window.regionLayoutHandleAtWidget(handle.second), handle.first);
    }

    const QRect controlsRect = window.regionLayoutControlsRect(QSize(100, 100));
    QVERIFY(controlsRect.top() > viewRect.bottom());
    QVERIFY(!RegionLayoutRenderer::confirmButtonRect(controlsRect).intersects(viewRect));
    QVERIFY(!RegionLayoutRenderer::cancelButtonRect(controlsRect).intersects(viewRect));
}

void TestPinWindowCropUndo::testRegionLayoutKeepsControlsOnScreenAndRestoresPosition()
{
    QScreen* targetScreen = QGuiApplication::primaryScreen();
    QVERIFY(targetScreen != nullptr);
    const QRect available = targetScreen->availableGeometry();

    const QPixmap source = createPatternPixmap(100, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    const LayoutRegion region = makeRegion(source.toImage(), QRect(0, 0, 100, 100));

    const QPoint originalPos(
        available.left() + qMax(0, (available.width() - 100) / 2),
        available.bottom() - 99);
    window.move(originalPos);
    window.setMultiRegionData({region});
    window.enterRegionLayoutMode();

    const QRect controlsBand = window.regionLayoutControlsRect(QSize(100, 100));
    const QRect controlsGlobal = layoutButtonsRect(controlsBand).translated(window.pos());
    QVERIFY(available.contains(controlsGlobal));

    window.exitRegionLayoutMode(false);
    QCOMPARE(window.pos(), originalPos);

    // A layout wider than the screen cannot fit as a whole. The centered
    // button pair still must be clamped into the available geometry.
    if (available.width() >= LayoutModeConstants::kMaxCanvasSize) {
        QSKIP("Available screen is wider than the maximum legal layout canvas.");
    }
    const int wideLayoutWidth = qMin(
        LayoutModeConstants::kMaxCanvasSize,
        available.width() + 500);
    QVERIFY(wideLayoutWidth > available.width());
    PinWindow wideWindow(source, QPoint(0, 0), nullptr, false);
    LayoutRegion wideRegion = region;
    wideRegion.rect = QRect(0, 0, wideLayoutWidth, 100);
    wideRegion.originalRect = wideRegion.rect;
    wideWindow.move(originalPos);
    wideWindow.setMultiRegionData({wideRegion});
    wideWindow.enterRegionLayoutMode();

    const QRect wideControls = wideWindow.regionLayoutControlsRect(
        QSize(wideLayoutWidth, 100));
    const QRect buttonPairGlobal = layoutButtonsRect(wideControls).translated(wideWindow.pos());
    QVERIFY(available.contains(buttonPairGlobal));

    wideWindow.exitRegionLayoutMode(false);
    QCOMPARE(wideWindow.pos(), originalPos);
}

void TestPinWindowCropUndo::transformedLayoutGesture_data()
{
    QTest::addColumn<bool>("rotate");
    QTest::addColumn<bool>("resize");
    QTest::newRow("flip-drag") << false << false;
    QTest::newRow("flip-resize") << false << true;
    QTest::newRow("rotate-drag") << true << false;
    QTest::newRow("rotate-resize") << true << true;
}

void TestPinWindowCropUndo::transformedLayoutGesture()
{
    QFETCH(bool, rotate);
    QFETCH(bool, resize);
    const auto image = createPatternPixmap(400, 100);
    PinWindow window(image, QPoint(200, 200), nullptr, false);
    LayoutRegion left;
    left.rect = left.originalRect = QRect(0, 0, 200, 100);
    left.image = image.toImage().copy(left.rect);
    auto right = left;
    right.rect = right.originalRect = left.rect.translated(200, 0);
    if (rotate) {
        window.rotateRight();
        window.rotateRight();
    } else {
        window.flipHorizontal();
    }
    const auto screens = QGuiApplication::screens();
    QScreen* entryScreen = nullptr;
    if (QGuiApplication::platformName() == "offscreen" && screens.size() == 2) {
        entryScreen = screens.at(1);
        window.move(entryScreen->availableGeometry().topLeft() + QPoint(5, 100));
    }
    window.setMultiRegionData({left, right});
    window.enterRegionLayoutMode();
    auto* layout = window.m_regionLayoutManager;
    layout->selectRegion(1);
    const auto screenPoint = [&](QPoint point) {
        return window.mapToGlobal(window.regionLayoutViewTransform(layout->canvasBounds().size()).map(point));
    };
    const QPoint handle(resize ? 399 : 300, 50);
    const QPoint press = screenPoint(handle);
    QMouseEvent down(QEvent::MouseButtonPress, window.mapFromGlobal(press), press,
                     Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &down);
    QVERIFY(resize ? layout->isResizing() : layout->isDragging());
    const QPoint delta(10, 0);
    const QPoint target = screenPoint(handle + delta);
    for (int i = 0; i < 3; ++i) {
        QMouseEvent move(QEvent::MouseMove, window.mapFromGlobal(target), target,
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &move);
        QCOMPARE(layout->regions()[1].rect.right(), right.rect.right() + delta.x());
        QCOMPARE(screenPoint(handle + delta), target);
    }
    QMouseEvent up(QEvent::MouseButtonRelease, window.mapFromGlobal(target), target,
                   Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &up);
    if (entryScreen) {
        QCOMPARE(screenPoint(handle + delta), target);
        const auto controls = window.regionLayoutControlsRect(layout->canvasBounds().size());
        QVERIFY(entryScreen->availableGeometry().contains(
            RegionLayoutRenderer::confirmButtonRect(controls).translated(window.pos())));
    }
}

void TestPinWindowCropUndo::testRegionLayoutDefersScreenClampUntilGestureEnds()
{
    QScreen* targetScreen = QGuiApplication::primaryScreen();
    QVERIFY(targetScreen != nullptr);
    const QRect available = targetScreen->availableGeometry();

    const QPixmap source = createPatternPixmap(210, 100);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    const QPoint originalPos(available.right() - 209, available.top() + 40);
    window.move(originalPos);
    window.setMultiRegionData(sideBySideRegions(source.toImage()));
    window.enterRegionLayoutMode();
    const QPoint entryPos = window.pos();

    const QPointF pressPos(190.0, 20.0);
    sendMouse(window, QEvent::MouseButtonPress, pressPos);
    QVERIFY(window.m_regionLayoutManager->isDragging());

    const int dragDistance = qMin(
        available.width(),
        LayoutModeConstants::kMaxCanvasSize - 300);
    const QPointF movedPos = pressPos + QPointF(dragDistance, 0.0);
    sendMouse(window, QEvent::MouseMove, movedPos, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(window.pos(), entryPos);
    const QRect firstMovedRect = window.m_regionLayoutManager->regions()[1].rect;

    sendMouse(window, QEvent::MouseMove, movedPos, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(window.m_regionLayoutManager->regions()[1].rect, firstMovedRect);
    QCOMPARE(window.pos(), entryPos);

    sendMouse(window, QEvent::MouseButtonRelease, movedPos, Qt::NoButton);
    QVERIFY(!window.m_regionLayoutManager->isDragging());

    const QSize expandedLayoutSize = window.m_regionLayoutManager->canvasBounds().size();
    const QRect controls = window.regionLayoutControlsRect(expandedLayoutSize);
    const QRect buttonsGlobal = layoutButtonsRect(controls).translated(window.pos());
    // On a multi-monitor machine the grown window can overlap another screen
    // more than the one it sits on; the controls must still stay on the latter.
    QVERIFY(available.contains(buttonsGlobal));

    window.exitRegionLayoutMode(false);
    QCOMPARE(window.pos(), originalPos);
}

void TestPinWindowCropUndo::testApplyCrop_EdgeEndpointCoordinate_ClampsToLastPixelColumn()
{
    QPixmap source = createPatternPixmap(100, 60);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    const int endpointX = window.cropToolImageSize().width();
    const QRect endpointRect(QPoint(endpointX, 10), QPoint(endpointX, 40));
    const QPixmap expected = source.copy(QRect(99, 10, 1, 31));

    window.applyCrop(endpointRect);

    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));
}

void TestPinWindowCropUndo::testPreciseSourceSampleRectForRegion_UsesScreenLocalCoordinates()
{
    const QRect globalRegion(2025, 40, 100, 64);
    const QRect screenGeometry(1920, 0, 1536, 864);

    const QRectF sampleRect =
        PinWindow::preciseSourceSampleRectForRegion(globalRegion, screenGeometry, 1.25);

    QCOMPARE(sampleRect, QRectF(0.25, 0.0, 125.0, 80.0));
}

void TestPinWindowCropUndo::testDisplaySourceRectForTarget_PrefersTranslationOverScaling()
{
    const QRectF sampleRect(0.5, 0.5, 958.75, 421.25);
    const QRectF resolved = PinWindow::displaySourceRectForTarget(
        sampleRect,
        QSize(960, 422),
        QSize(959, 421));

    QCOMPARE(resolved, QRectF(1.0, 1.0, 959.0, 421.0));
}

void TestPinWindowCropUndo::testSetSourceRegion_FractionalDpr_PreservesExactLogicalSize()
{
    QPixmap source = createPatternPixmap(126, 80, 1.25);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);

    const QRect sourceRegion(25, 40, 100, 64);
    window.setSourceRegion(sourceRegion, screen);

    QCOMPARE(window.m_contentLogicalSize, sourceRegion.size());
    QCOMPARE(window.size(), sourceRegion.size());
    QCOMPARE(window.cropToolImageSize(), sourceRegion.size());
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.0, 125.0, 80.0));
    QCOMPARE(window.m_displayPixmap.size(), QSize(125, 80));
    QVERIFY(qFuzzyCompare(window.m_displayPixmap.devicePixelRatio(), 1.25));
}

void TestPinWindowCropUndo::testSetSourceRegion_PreservesNativeColors_data()
{
    QTest::addColumn<qreal>("dpr");
    QTest::newRow("100-percent") << qreal(1.0);
    QTest::newRow("125-percent") << qreal(1.25);
    QTest::newRow("150-percent") << qreal(1.5);
    QTest::newRow("200-percent") << qreal(2.0);
    QTest::newRow("250-percent") << qreal(2.5);
}

void TestPinWindowCropUndo::testSetSourceRegion_PreservesNativeColors()
{
    QFETCH(qreal, dpr);
    const QSize logicalSize(101, 81);
    const QSize capturedSize(qCeil(logicalSize.width() * dpr),
                             qCeil(logicalSize.height() * dpr));
    QImage captured(capturedSize, QImage::Format_RGB32);
    // Native-pixel stripes expose interpolation that a uniform color cannot.
    for (int y = 0; y < captured.height(); ++y) {
        for (int x = 0; x < captured.width(); ++x) {
            captured.setPixelColor(x, y, (x + y) % 2 ? Qt::red : Qt::cyan);
        }
    }
    QPixmap source = QPixmap::fromImage(captured);
    source.setDevicePixelRatio(dpr);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setShowBorder(false);
    window.setSourceRegion(QRect(QPoint(0, 0), logicalSize), nullptr);

    const QImage display = window.m_displayPixmap.toImage();
    QCOMPARE(display.size(), CoordinateHelper::toPhysical(logicalSize, dpr));
    int maxChannelError = 0;
    for (int y = 0; y < display.height(); ++y) {
        for (int x = 0; x < display.width(); ++x) {
            const QColor actual = display.pixelColor(x, y);
            const QColor expected = captured.pixelColor(x, y);
            maxChannelError = qMax(maxChannelError, qAbs(actual.red() - expected.red()));
            maxChannelError = qMax(maxChannelError, qAbs(actual.green() - expected.green()));
            maxChannelError = qMax(maxChannelError, qAbs(actual.blue() - expected.blue()));
        }
    }
    QCOMPARE(maxChannelError, 0);

    // The final widget paint must not resample the already-sized display
    // pixmap a second time. Render at the capture DPR, including fractional
    // backing-store extents, without relying on the test monitor's scale.
    QImage painted(display.size(), QImage::Format_ARGB32_Premultiplied);
    painted.setDevicePixelRatio(dpr);
    painted.fill(Qt::transparent);
    {
        QPainter painter(&painted);
        window.render(&painter);
    }
    const QRect interior = display.rect().adjusted(8, 8, -8, -8);
    painted.setDevicePixelRatio(1.0);
    QCOMPARE(painted.copy(interior).convertToFormat(QImage::Format_RGB32),
             captured.copy(interior).convertToFormat(QImage::Format_RGB32));
}

void TestPinWindowCropUndo::testCropUndoRedo_FractionalDpr_RestoresExactLogicalSize()
{
    QPixmap source = createPatternPixmap(126, 80, 1.25);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);

    const QRect sourceRegion(25, 40, 100, 64);
    window.setSourceRegion(sourceRegion, screen);

    const QRect cropRect(20, 10, 40, 30);
    window.applyCrop(cropRect);

    QCOMPARE(window.m_contentLogicalSize, cropRect.size());
    QCOMPARE(window.size(), cropRect.size());
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.5, 50.0, 37.5));

    window.undoCrop();
    QCOMPARE(window.m_contentLogicalSize, sourceRegion.size());
    QCOMPARE(window.size(), sourceRegion.size());
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.0, 125.0, 80.0));

    window.redoCrop();
    QCOMPARE(window.m_contentLogicalSize, cropRect.size());
    QCOMPARE(window.size(), cropRect.size());
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.5, 50.0, 37.5));
}

void TestPinWindowCropUndo::testHandleToolbarUndo_PrioritizesCropWhenNoPostCropAnnotations()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    QVector<QPoint> points = {QPoint(40, 35), QPoint(120, 55)};
    addPolyline(*window.m_annotationLayer, points);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));

    window.handleToolbarUndo();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
}

void TestPinWindowCropUndo::testHandleToolbarUndo_PrioritizesPostCropAnnotationsFirst()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    QVector<QPoint> preCropPoints = {QPoint(40, 35), QPoint(120, 55)};
    addPolyline(*window.m_annotationLayer, preCropPoints);

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    QVector<QPoint> postCropPoints = {QPoint(20, 20), QPoint(80, 45)};
    addPolyline(*window.m_annotationLayer, postCropPoints, Qt::blue);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));

    window.handleToolbarUndo();

    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    window.handleToolbarUndo();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
}

void TestPinWindowCropUndo::testHandleToolbarUndo_DoesNothingDuringHistoryLock()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addPolyline(*window.m_annotationLayer, {QPoint(40, 35), QPoint(120, 55)});

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    addPolyline(*window.m_annotationLayer, {QPoint(20, 20), QPoint(80, 45)}, Qt::blue);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));

    const qsizetype cropUndoCount = window.m_cropUndoStack.size();
    window.m_annotationLayer->beginEraseTransaction();
    QVERIFY(window.m_annotationLayer->isHistoryLocked());

    window.handleToolbarUndo();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));
    QCOMPARE(window.m_cropUndoStack.size(), cropUndoCount);

    QVERIFY(window.m_annotationLayer->endEraseTransaction());
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
}

void TestPinWindowCropUndo::testHandleToolbarUndo_UsesStableCropBoundaryBeyondFiftyAnnotations()
{
    QPixmap source = createPatternPixmap(260, 180);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addFiftyPolylines(*window.m_annotationLayer);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    AnnotationItem* firstAnnotation = window.m_annotationLayer->itemAt(0);
    QVERIFY(firstAnnotation != nullptr);

    const QRect cropRect(30, 20, 160, 110);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    const QVector<QPoint> postCropPoints = {QPoint(18, 16), QPoint(70, 42)};
    addPolyline(*window.m_annotationLayer, postCropPoints, Qt::blue, 2);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(51));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);

    window.handleToolbarUndo(); // Undo post-crop annotation first.
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    window.handleToolbarUndo(); // Then undo crop, not pre-crop annotation.
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
}

void TestPinWindowCropUndo::testHandleToolbarRedo_ReappliesCropAfterUndo()
{
    QPixmap source = createPatternPixmap(200, 130);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    const QRect cropRect(25, 15, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);

    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));

    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));

    window.handleToolbarRedo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QVERIFY(!window.m_cropUndoStack.isEmpty());
    QVERIFY(window.m_cropRedoStack.isEmpty());
}

void TestPinWindowCropUndo::testHandleToolbarRedo_DoesNothingDuringHistoryLock()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addPolyline(*window.m_annotationLayer, {QPoint(40, 35), QPoint(120, 55)});

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.m_cropRedoStack.isEmpty());

    const qsizetype cropRedoCount = window.m_cropRedoStack.size();
    window.m_annotationLayer->beginEraseTransaction();
    QVERIFY(window.m_annotationLayer->isHistoryLocked());

    window.handleToolbarRedo();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_cropRedoStack.size(), cropRedoCount);
    QVERIFY(window.m_cropUndoStack.isEmpty());

    QVERIFY(window.m_annotationLayer->endEraseTransaction());
    window.handleToolbarRedo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QVERIFY(window.m_cropRedoStack.isEmpty());
}

void TestPinWindowCropUndo::testTransformChange_ClearsCropHistory()
{
    QPixmap source = createPatternPixmap(200, 130);
    PinWindow window(source, QPoint(0, 0), nullptr, false);

    const QRect cropRect(25, 15, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);

    window.applyCrop(cropRect);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QVERIFY(!window.m_cropUndoStack.isEmpty());

    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(window.m_cropUndoStack.isEmpty());
    QVERIFY(!window.m_cropRedoStack.isEmpty());

    window.rotateRight();  // Any transform change should invalidate crop history.
    QCOMPARE(window.m_rotationAngle, 90);
    QVERIFY(window.m_cropUndoStack.isEmpty());
    QVERIFY(window.m_cropRedoStack.isEmpty());

    const QPixmap afterRotate = window.m_originalPixmap;
    window.handleToolbarRedo();  // Should be no-op because crop history was cleared.
    QCOMPARE(window.m_rotationAngle, 90);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, afterRotate));
}

void TestPinWindowCropUndo::testHandleToolbarRedo_PrioritizesCropBeforePostCropAnnotationRedo()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QVector<QPoint> preCropPoints = {QPoint(40, 35), QPoint(120, 55)};
    addPolyline(*window.m_annotationLayer, preCropPoints);

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);

    const QVector<QPoint> postCropPoints = {QPoint(20, 20), QPoint(80, 45)};
    addPolyline(*window.m_annotationLayer, postCropPoints, Qt::blue);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));

    window.handleToolbarUndo(); // Undo post-crop annotation
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));

    window.handleToolbarUndo(); // Undo crop
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));

    window.handleToolbarRedo(); // Redo crop first
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));

    window.handleToolbarRedo(); // Then redo post-crop annotation
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));
}

void TestPinWindowCropUndo::testHandleToolbarRedo_UsesStableCropBoundaryBeyondFiftyAnnotations()
{
    QPixmap source = createPatternPixmap(260, 180);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addFiftyPolylines(*window.m_annotationLayer);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    AnnotationItem* firstAnnotation = window.m_annotationLayer->itemAt(0);
    QVERIFY(firstAnnotation != nullptr);

    const QRect cropRect(30, 20, 160, 110);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);

    const QVector<QPoint> postCropPoints = {QPoint(18, 16), QPoint(70, 42)};
    addPolyline(*window.m_annotationLayer, postCropPoints, Qt::blue, 2);
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(51));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);

    window.handleToolbarUndo(); // Undo post-crop annotation
    window.handleToolbarUndo(); // Undo crop
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);

    window.handleToolbarRedo(); // Redo crop first when boundary matches via top item.
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(50));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);

    window.handleToolbarRedo(); // Then redo post-crop annotation.
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(51));
    QCOMPARE(window.m_annotationLayer->itemAt(0), firstAnnotation);
}

void TestPinWindowCropUndo::testHandleToolbarUndo_InPlaceCacheInvalidationDoesNotPreemptCropUndo()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QVector<QPoint> preCropPoints = {QPoint(40, 35), QPoint(120, 55)};
    addPolyline(*window.m_annotationLayer, preCropPoints);

    const QRect cropRect(30, 20, 120, 80);
    window.applyCrop(cropRect);
    QVERIFY(!pixmapsEqual(window.m_originalPixmap, source));

    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    polyline->moveBy(QPoint(7, 0));
    window.m_annotationLayer->invalidateCache();  // Mimic in-place edit flow in PinWindow handlers.

    window.handleToolbarUndo();

    // Cache invalidation after in-place edits does not create annotation undo entries.
    // Undo should restore crop first instead of deleting pre-crop annotations.
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QVERIFY(window.m_cropUndoStack.isEmpty());

    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    QCOMPARE(polyline->points(), QVector<QPoint>({QPoint(47, 35), QPoint(127, 55)}));

    window.handleToolbarUndo();
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(0));
}

void TestPinWindowCropUndo::testHandleToolbarUndo_NonTopRemovalPrecedesCropUndo()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addPolyline(*window.m_annotationLayer, {QPoint(40, 35), QPoint(100, 45)});
    addPolyline(*window.m_annotationLayer, {QPoint(50, 55), QPoint(120, 65)}, Qt::blue);
    AnnotationItem* topItem = window.m_annotationLayer->itemAt(1);

    const QRect cropRect(30, 20, 120, 80);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);

    // Removing a non-top item keeps the old top pointer unchanged. History
    // state, rather than scene shape, must still put this undo before crop.
    window.m_annotationLayer->setSelectedIndex(0);
    QVERIFY(window.m_annotationLayer->removeSelectedItem());
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(1));
    QCOMPARE(window.m_annotationLayer->itemAt(0), topItem);

    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));
    QCOMPARE(window.m_annotationLayer->itemAt(1), topItem);

    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));
}

void TestPinWindowCropUndo::testHandleToolbarRedo_NewAnnotationBranchInvalidatesCropRedo()
{
    QPixmap source = createPatternPixmap(220, 140);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    addPolyline(*window.m_annotationLayer, {QPoint(40, 35), QPoint(120, 55)});

    const QRect cropRect(30, 20, 120, 80);
    window.applyCrop(cropRect);
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.m_cropRedoStack.isEmpty());

    // The old crop boundary remains annotation-undo-reachable, but the new
    // branch must invalidate crop redo rather than reapply it out of order.
    addPolyline(*window.m_annotationLayer, {QPoint(20, 20), QPoint(80, 45)}, Qt::blue);
    window.handleToolbarRedo();

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(window.m_cropRedoStack.isEmpty());
    QCOMPARE(window.m_annotationLayer->itemCount(), static_cast<size_t>(2));
}

void TestPinWindowCropUndo::testHistoryFloorInvalidatesUnreachableCropBoundary()
{
    QPixmap source = createPatternPixmap(260, 180);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    QVERIFY(window.m_annotationLayer != nullptr);

    const QRect cropRect(30, 20, 160, 110);
    const QPixmap expectedCropped = source.copy(cropRect);
    window.applyCrop(cropRect);
    QVERIFY(!window.m_cropUndoStack.isEmpty());

    for (std::size_t i = 0; i <= AnnotationLayer::kMaxHistoryCommands; ++i) {
        const int offset = static_cast<int>(i % 20);
        addPolyline(*window.m_annotationLayer, {QPoint(10 + offset, 10), QPoint(60 + offset, 30)}, Qt::red, 2);
    }
    QCOMPARE(window.m_annotationLayer->historyCommandCount(),
             AnnotationLayer::kMaxHistoryCommands);
    QCOMPARE(window.m_annotationLayer->historyStateRelation(
                 window.m_cropUndoStack.constLast().annotationHistoryState),
             AnnotationLayer::HistoryStateRelation::Unreachable);

    window.handleToolbarUndo();

    // Committed post-crop annotations make the old crop unsafe to undo. The
    // crop entry is discarded while the latest annotation remains undoable.
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expectedCropped));
    QVERIFY(window.m_cropUndoStack.isEmpty());
    QCOMPARE(window.m_annotationLayer->itemCount(),
             AnnotationLayer::kMaxHistoryCommands);
}

namespace {
// One recorded move of the item at index 0 (#237), as a drag would record it.
void movePolyline(AnnotationLayer& layer, QPoint delta)
{
    QVERIFY(layer.beginGesture(layer.idAt(0)));
    static_cast<PolylineAnnotation*>(layer.itemAt(0))->moveBy(delta);
    QVERIFY(layer.commitGesture(AnnotationLayer::ModifyGeometry));
}
QPoint firstPoint(AnnotationLayer& layer)
{
    return static_cast<PolylineAnnotation*>(layer.itemAt(0))->points().first();
}
} // namespace

// #237: a move after a crop is undone first, then the crop.
void TestPinWindowCropUndo::cropThenMoveUndoesInOrder()
{
    QPixmap source(220, 140);
    source.fill(Qt::white);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    addPolyline(*window.m_annotationLayer, {QPoint(50, 40), QPoint(110, 60)});
    window.applyCrop(QRect(20, 10, 150, 100));
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(30, 30));
    movePolyline(*window.m_annotationLayer, QPoint(20, 0));
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(50, 30));
    window.handleToolbarUndo();   // the move
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(30, 30));
    QVERIFY(window.canUndoCrop());
    window.handleToolbarUndo();   // then the crop
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(50, 40));
}

void TestPinWindowCropUndo::moveThenCropUndoesInOrder()
{
    QPixmap source(220, 140);
    source.fill(Qt::white);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    addPolyline(*window.m_annotationLayer, {QPoint(50, 40), QPoint(110, 60)});
    movePolyline(*window.m_annotationLayer, QPoint(20, 0));
    window.applyCrop(QRect(20, 10, 150, 100));
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(50, 30));
    window.handleToolbarUndo();   // the crop
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(70, 40));
    window.handleToolbarUndo();   // then the move, at uncropped coordinates
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(50, 40));
}

// Undo during a drag must not reach past it and undo the crop.
void TestPinWindowCropUndo::undoDuringGestureLeavesCrop()
{
    QPixmap source(220, 140);
    source.fill(Qt::white);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    addPolyline(*window.m_annotationLayer, {QPoint(50, 40), QPoint(110, 60)});
    window.applyCrop(QRect(20, 10, 150, 100));
    QVERIFY(window.m_annotationLayer->beginGesture(window.m_annotationLayer->idAt(0)));
    window.handleToolbarUndo();
    QVERIFY(window.canUndoCrop());   // still cropped
    QCOMPARE(firstPoint(*window.m_annotationLayer), QPoint(30, 30));
    window.m_annotationLayer->cancelGesture();
}

namespace {

// Drags on the crop tool in tool (unrotated display) coordinates.
void dragCropTool(ToolManager* manager, const QPointF& from, const QPointF& to)
{
    manager->handleMousePress(from);
    manager->handleMouseMove((from + to) / 2.0);
    manager->handleMouseMove(to);
    manager->handleMouseRelease(to);
}

void pressKey(PinWindow& window, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    QKeyEvent event(QEvent::KeyPress, key, modifiers);
    QCoreApplication::sendEvent(&window, &event);
}

}  // namespace

void TestPinWindowCropUndo::cropDraft_ReleaseDoesNotCropAndEscapeLeavesNoUndo()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    QVERIFY(window.isCropToolActive());
    QVERIFY(crop != nullptr);
    addPolyline(*window.m_annotationLayer, {QPoint(100, 70), QPoint(130, 90)});
    const QRect annotationBounds = window.m_annotationLayer->itemAt(0)->boundingRect();

    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));

    // Releasing the mouse leaves an adjustable draft; the image is untouched.
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect(), QRect(20, 10, 100, 60));
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.canUndoCrop());
    QVERIFY(window.isCropToolActive());

    // Escape discards the draft only: the pin stays open, still in the crop tool.
    QSignalSpy closedSpy(&window, &PinWindow::closed);
    pressKey(window, Qt::Key_Escape);
    QVERIFY(!crop->hasDraft());
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(window.isCropToolActive());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.m_annotationLayer->itemAt(0)->boundingRect(), annotationBounds);
    QVERIFY(!window.canUndoCrop());
    QVERIFY(window.m_cropRedoStack.isEmpty());
}

void TestPinWindowCropUndo::cropDraft_EnterAppliesOnceAndUndoRestores()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);

    // Enter without a draft does nothing.
    pressKey(window, Qt::Key_Return);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));

    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    // Adjusting the draft never touches history.
    pressKey(window, Qt::Key_Right);
    pressKey(window, Qt::Key_Down);
    dragCropTool(window.m_toolManager, QPointF(70, 40), QPointF(80, 45));
    QCOMPARE(crop->draftRect(), QRect(31, 16, 100, 60));
    QVERIFY(!window.canUndoCrop());
    QVERIFY(!window.m_annotationLayer->canUndo());

    pressKey(window, Qt::Key_Return);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(QRect(31, 16, 100, 60))));
    QCOMPARE(window.size(), QSize(100, 60));
    QCOMPARE(window.m_cropUndoStack.size(), 1);
    QVERIFY(!window.isCropToolActive());
    QVERIFY(!crop->hasDraft());

    // A second Enter has no draft left to apply.
    pressKey(window, Qt::Key_Return);
    QCOMPARE(window.m_cropUndoStack.size(), 1);

    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.size(), QSize(200, 120));
    window.handleToolbarRedo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(QRect(31, 16, 100, 60))));
}

void TestPinWindowCropUndo::cropDraft_SourcePixelsAtHighDpr_CropsExactPixels()
{
    // 2x image: 200x120 device pixels shown as 100x60 logical pixels.
    QPixmap source = createPatternPixmap(200, 120, 2.0);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    QCOMPARE(window.size(), QSize(100, 60));
    QCOMPARE(window.cropSourcePixelSize(), QSize(200, 120));

    // An odd pixel origin is not on the logical grid, yet crops exactly.
    QVERIFY(window.applyCropSourcePixels(QRect(11, 7, 100, 50)));
    QPixmap expected = source.copy(QRect(11, 7, 100, 50));
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));
    QCOMPARE(window.m_contentLogicalSize, QSize(50, 25));
    QCOMPARE(window.size(), QSize(50, 25));
    // The shown and exported image is a pixel copy, not a resample.
    const QImage expectedImage = expected.toImage();
    QCOMPARE(window.getExportPixmapCore(false, true).toImage().convertToFormat(expectedImage.format()),
             expectedImage);

    window.undoCrop();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(window.size(), QSize(100, 60));
    window.redoCrop();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));

    // A rect outside the image is refused and changes nothing.
    QVERIFY(!window.applyCropSourcePixels(QRect(500, 500, 10, 10)));
    QVERIFY(pixmapsEqual(window.m_originalPixmap, expected));
    QCOMPARE(window.m_cropUndoStack.size(), 1);
}

void TestPinWindowCropUndo::cropDraft_ZoomedView_MovesAnnotationsWithImage()
{
    QPixmap source = createPatternPixmap(180, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setZoomLevel(2.0);
    CropToolHandler* crop = openCropTool(window);

    const QVector<QPoint> points = {QPoint(100, 70), QPoint(130, 90)};
    addPolyline(*window.m_annotationLayer, points);

    // Tool space is the 360x240 zoomed view; the draft is in the 180x120 source.
    dragCropTool(window.m_toolManager, QPointF(40, 20), QPointF(122, 82));
    QCOMPARE(crop->draftRect(), QRect(20, 10, 41, 31));
    QVERIFY(crop->commitDraft());

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(QRect(20, 10, 41, 31))));
    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline != nullptr);
    QCOMPARE(polyline->points()[0], points[0] - QPoint(40, 20));
    QCOMPARE(polyline->points()[1], points[1] - QPoint(40, 20));

    window.handleToolbarUndo();
    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QCOMPARE(polyline->points()[0], points[0]);
}

void TestPinWindowCropUndo::cropDraft_RotatedAndFlipped_CropsWhatIsSelected_data()
{
    QTest::addColumn<int>("quarterTurns");
    QTest::addColumn<bool>("flipH");
    QTest::addColumn<bool>("flipV");

    QTest::newRow("plain") << 0 << false << false;
    QTest::newRow("90") << 1 << false << false;
    QTest::newRow("180") << 2 << false << false;
    QTest::newRow("270") << 3 << false << false;
    QTest::newRow("flipH") << 0 << true << false;
    QTest::newRow("90+flipV") << 1 << false << true;
}

void TestPinWindowCropUndo::cropDraft_RotatedAndFlipped_CropsWhatIsSelected()
{
    QFETCH(int, quarterTurns);
    QFETCH(bool, flipH);
    QFETCH(bool, flipV);

    QPixmap source = createPatternPixmap(140, 90);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    for (int i = 0; i < quarterTurns; ++i) window.rotateRight();
    if (flipH) window.flipHorizontal();
    if (flipV) window.flipVertical();
    CropToolHandler* crop = openCropTool(window);

    // Select on screen: the view rect (10,20)-(60,50), as the pointer sees it.
    const QRect viewRect(10, 20, 50, 30);
    dragCropTool(window.m_toolManager,
                 window.mapToOriginalCoords(QPointF(viewRect.topLeft())),
                 window.mapToOriginalCoords(QPointF(viewRect.x() + viewRect.width(),
                                                    viewRect.y() + viewRect.height())));
    QVERIFY(crop->hasDraft());
    const QImage shownBefore = window.getExportPixmapCore(false, true).toImage();

    QVERIFY(crop->commitDraft());
    // What is shown afterwards is exactly the part that was selected on screen.
    const QImage shownAfter = window.getExportPixmapCore(false, true).toImage();
    QCOMPARE(shownAfter.size(), viewRect.size());
    // Mirrored pins are drawn with a smooth transform that blends the
    // outermost pixel row with what lay beyond it, so compare inside it.
    const QRect inner = shownAfter.rect().adjusted(1, 1, -1, -1);
    QCOMPARE(shownAfter.copy(inner), shownBefore.copy(viewRect).copy(inner));
    QCOMPARE(window.m_rotationAngle, (quarterTurns * 90) % 360);
    QCOMPARE(window.m_flipHorizontal, flipH);
    QCOMPARE(window.m_flipVertical, flipV);
}

void TestPinWindowCropUndo::cropDraft_ArrowKeysMoveOneSourcePixelOnScreenDirection_data()
{
    QTest::addColumn<int>("quarterTurns");
    QTest::addColumn<bool>("flipH");
    QTest::addColumn<qreal>("dpr");
    QTest::addColumn<qreal>("zoom");

    QTest::newRow("plain") << 0 << false << 1.0 << 1.0;
    QTest::newRow("retina") << 0 << false << 2.0 << 1.0;
    QTest::newRow("fractional zoom") << 0 << false << 1.0 << 1.5;
    QTest::newRow("retina zoomed out") << 0 << false << 2.0 << 0.75;
    QTest::newRow("rotated 90") << 1 << false << 1.0 << 1.0;
    QTest::newRow("rotated 270 flipped") << 3 << true << 2.0 << 1.0;
    QTest::newRow("flipped") << 0 << true << 1.0 << 1.0;
}

void TestPinWindowCropUndo::cropDraft_ArrowKeysMoveOneSourcePixelOnScreenDirection()
{
    QFETCH(int, quarterTurns);
    QFETCH(bool, flipH);
    QFETCH(qreal, dpr);
    QFETCH(qreal, zoom);

    QPixmap source = createPatternPixmap(400, 240, dpr);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setZoomLevel(zoom);
    for (int i = 0; i < quarterTurns; ++i) window.rotateRight();
    if (flipH) window.flipHorizontal();
    CropToolHandler* crop = openCropTool(window);
    QVERIFY(crop->nudgeDraft(QPoint(1, 0)) == false);

    const QSize toolSize = window.cropToolImageSize();
    dragCropTool(window.m_toolManager,
                 QPointF(toolSize.width() * 0.25, toolSize.height() * 0.25),
                 QPointF(toolSize.width() * 0.75, toolSize.height() * 0.75));
    QVERIFY(crop->hasDraft());

    struct Step { int key; QPoint screen; };
    const Step steps[] = {
        {Qt::Key_Right, QPoint(1, 0)}, {Qt::Key_Left, QPoint(-1, 0)},
        {Qt::Key_Down, QPoint(0, 1)}, {Qt::Key_Up, QPoint(0, -1)},
    };
    for (const Step& step : steps) {
        const QRect before = crop->draftRect();
        const QPointF shownBefore = window.mapFromOriginalCoords(crop->draftToolRect().center());
        pressKey(window, step.key);
        const QRect after = crop->draftRect();
        const QPointF shownAfter = window.mapFromOriginalCoords(crop->draftToolRect().center());

        // Exactly one source pixel, whatever the zoom or pixel ratio...
        QCOMPARE(after.size(), before.size());
        QCOMPARE((after.topLeft() - before.topLeft()).manhattanLength(), 1);
        // ...in the direction of the arrow as the user sees the image.
        const QPointF moved = shownAfter - shownBefore;
        QVERIFY2(QPointF::dotProduct(moved, QPointF(step.screen)) > 0.0,
                 qPrintable(QStringLiteral("key %1 moved the draft by (%2, %3) on screen")
                                .arg(step.key).arg(moved.x()).arg(moved.y())));
        QVERIFY(qFuzzyIsNull(step.screen.x() == 0 ? moved.x() : moved.y()));
    }

    // Shift takes ten-pixel steps.
    const QRect before = crop->draftRect();
    pressKey(window, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE((crop->draftRect().topLeft() - before.topLeft()).manhattanLength(), 10);

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.canUndoCrop());
}

void TestPinWindowCropUndo::cropDraft_SwitchingToolDiscardsDraft()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    QVERIFY(crop->hasDraft());

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Pencil));
    QVERIFY(!crop->hasDraft());
    // Enter under another tool must not apply a crop that is no longer shown.
    pressKey(window, Qt::Key_Return);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QVERIFY(!crop->hasDraft());
    QVERIFY(!window.canUndoCrop());

    // Hiding the toolbar leaves the tool, and the draft with it.
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    QVERIFY(crop->hasDraft());
    window.hideToolbar();
    QVERIFY(!crop->hasDraft());
}

void TestPinWindowCropUndo::cropDraft_ReplacedImageDiscardsDraft()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);

    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    QVERIFY(crop->commitDraft());
    QCOMPARE(window.size(), QSize(100, 60));

    // Draft on the cropped image, then undo back to the larger one.
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    dragCropTool(window.m_toolManager, QPointF(10, 10), QPointF(60, 40));
    QVERIFY(crop->hasDraft());
    window.handleToolbarUndo();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY2(!crop->hasDraft(), "A draft must not carry over to another image");

    // Zooming and resizing the view show the same image: the draft stays.
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    const QRect draft = crop->draftRect();
    window.setZoomLevel(1.5);
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect(), draft);
}

void TestPinWindowCropUndo::cropDraft_HidingToolbarWithSpaceDiscardsDraft()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    QVERIFY(crop->hasDraft());

    // Space hides the toolbar but remembers the tool; the draft must not
    // come back with it.
    window.hideToolbarPreservingToolState();
    QVERIFY(!window.m_annotationMode);
    QVERIFY(!crop->hasDraft());
    QVERIFY(!window.m_subToolbar->viewModel()->cropHasDraft());
    pressKey(window, Qt::Key_Return);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));

    window.setZoomLevel(2.0);
    window.showToolbar();
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QVERIFY(!crop->hasDraft());
    QVERIFY(!window.canUndoCrop());
}

void TestPinWindowCropUndo::cropDraft_FractionalSampleRect_KeepsExactExtent()
{
    // A 125% capture: the shown region starts a quarter pixel into the pixmap.
    QPixmap source = createPatternPixmap(126, 80, 1.25);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);
    window.setSourceRegion(QRect(25, 40, 100, 64), screen);
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.0, 125.0, 80.0));
    QCOMPARE(window.cropSourcePixelSize(), QSize(125, 80));

    QVERIFY(window.applyCropSourcePixels(QRect(10, 10, 50, 40)));
    // The sampled extent is exactly the 50 x 40 device pixels selected, offset
    // by the same quarter pixel; it shows as 40 x 32 logical pixels.
    QCOMPARE(window.m_sourceSampleRect.size(), QSizeF(50.0, 40.0));
    QCOMPARE(window.m_sourceSampleRect.left() - qFloor(window.m_sourceSampleRect.left()), 0.25);
    QCOMPARE(window.m_contentLogicalSize, QSize(40, 32));
    QCOMPARE(window.cropSourcePixelSize(), QSize(50, 40));

    window.undoCrop();
    QCOMPARE(window.m_sourceSampleRect, QRectF(0.25, 0.0, 125.0, 80.0));
    QCOMPARE(window.m_contentLogicalSize, QSize(100, 64));
}

void TestPinWindowCropUndo::cropDraft_WholeImageAppliesWithoutUndoEntry()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);

    dragCropTool(window.m_toolManager, QPointF(0, 0), QPointF(200, 120));
    QCOMPARE(crop->draftRect(), QRect(0, 0, 200, 120));
    pressKey(window, Qt::Key_Return);

    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.canUndoCrop());
    QVERIFY(!window.isCropToolActive());
    QVERIFY(!crop->hasDraft());
}

void TestPinWindowCropUndo::cropDraft_SubToolbarShowsSizeAndAspect()
{
    QPixmap source = createPatternPixmap(400, 240, 2.0);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    auto* options = window.m_subToolbar->viewModel();

    QVERIFY(options->showCropSection());
    QVERIFY(options->hasContent());
    QVERIFY(!options->cropHasDraft());
    QVERIFY(options->cropSizeText().isEmpty());

    // The pin is 200x120 logical px; the label reports real source pixels.
    dragCropTool(window.m_toolManager, QPointF(10, 10), QPointF(110, 60));
    QVERIFY(options->cropHasDraft());
    QCOMPARE(options->cropSizeText(), QStringLiteral("200 \u00D7 100 px"));

    // Picking a preset in the strip re-fits the draft right away.
    options->handleCropAspectSelected(static_cast<int>(CropDraftModel::Aspect::Square));
    QCOMPARE(crop->aspect(), CropDraftModel::Aspect::Square);
    QCOMPARE(options->cropAspect(), static_cast<int>(CropDraftModel::Aspect::Square));
    QCOMPARE(crop->draftRect().width(), crop->draftRect().height());
    QCOMPARE(options->cropSizeText(),
             QStringLiteral("%1 \u00D7 %1 px").arg(crop->draftRect().width()));

    // Cancel in the strip discards, Apply crops.
    options->handleCropCancel();
    QVERIFY(!crop->hasDraft());
    QVERIFY(!options->cropHasDraft());
    options->handleCropApply();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));

    dragCropTool(window.m_toolManager, QPointF(10, 10), QPointF(110, 60));
    const QRect draft = crop->draftRect();
    options->handleCropApply();
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(draft)));
    QCOMPARE(window.m_cropUndoStack.size(), 1);
    QVERIFY(!window.isCropToolActive());
    QVERIFY(!options->cropHasDraft());
}

namespace {

// What Qt 6 delivers for a double-click: the second press arrives before
// the MouseButtonDblClick event.
void realDoubleClick(PinWindow& window, const QPoint& pos)
{
    sendMouse(window, QEvent::MouseButtonPress, pos);
    sendMouse(window, QEvent::MouseButtonRelease, pos, Qt::NoButton);
    sendMouse(window, QEvent::MouseButtonPress, pos);
    sendMouse(window, QEvent::MouseButtonDblClick, pos);
    sendMouse(window, QEvent::MouseButtonRelease, pos, Qt::NoButton);
}

void realDrag(PinWindow& window, const QPoint& from, const QPoint& to)
{
    sendMouse(window, QEvent::MouseButtonPress, from);
    sendMouse(window, QEvent::MouseMove, (from + to) / 2);
    sendMouse(window, QEvent::MouseMove, to);
    sendMouse(window, QEvent::MouseButtonRelease, to, Qt::NoButton);
}

}  // namespace

void TestPinWindowCropUndo::cropDraft_DoubleClickAppliesInsideOnly()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    realDrag(window, QPoint(20, 10), QPoint(120, 70));
    QCOMPARE(crop->draftRect(), QRect(20, 10, 100, 60));

    // Outside the draft: nothing is applied, the draft stays as it was and
    // the pin is not closed.
    QSignalSpy closedSpy(&window, &PinWindow::closed);
    realDoubleClick(window, QPoint(180, 100));
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect(), QRect(20, 10, 100, 60));
    QVERIFY(!crop->isDrawing());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QCOMPARE(closedSpy.count(), 0);

    // Inside, with the press Qt sends first: applied once.
    realDoubleClick(window, QPoint(60, 40));
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(QRect(20, 10, 100, 60))));
    QCOMPARE(window.m_cropUndoStack.size(), 1);
    QCOMPARE(closedSpy.count(), 0);
    QVERIFY(!crop->hasDraft());
    QVERIFY(!crop->isDrawing());

    // Near a handle the second press starts a resize; it still applies.
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    realDrag(window, QPoint(10, 10), QPoint(60, 40));
    const QRect draft = crop->draftRect();
    realDoubleClick(window, QPoint(11, 11));
    QCOMPARE(window.m_cropUndoStack.size(), 2);
    QCOMPARE(window.size(), draft.size());
}

void TestPinWindowCropUndo::cropDraft_PressOverAnnotationBelongsToCropTool()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    const QVector<QPoint> points = {QPoint(30, 30), QPoint(150, 90)};
    addPolyline(*window.m_annotationLayer, points, Qt::red, 6);
    window.m_annotationLayer->setSelectedIndex(0);
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    CropToolHandler* crop = window.cropToolHandler();

    // A drag that starts right on the stroke selects a crop area; it neither
    // selects nor moves the annotation.
    realDrag(window, QPoint(90, 60), QPoint(160, 100));
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect().size(), QSize(70, 40));
    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline);
    QCOMPARE(polyline->points(), points);
    QCOMPARE(window.m_annotationLayer->selectedIndex(), -1);
    QVERIFY(!window.m_annotationLayer->canUndo() || window.m_annotationLayer->itemCount() == 1);
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
}

void TestPinWindowCropUndo::cropDraft_LiveUpdateGatesTheTool()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();

    // Running: every frame would wipe the selection, so the tool is not offered.
    window.m_isLiveMode = true;
    window.m_livePaused = false;
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QVERIFY(!window.isCropToolActive());
    QVERIFY(window.m_currentToolId != ToolId::Crop);

    // Paused: the image holds still and crop works.
    window.m_livePaused = true;
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QVERIFY(window.isCropToolActive());
    CropToolHandler* crop = window.cropToolHandler();
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));
    QVERIFY(crop->hasDraft());

    // Resuming takes the tool away again rather than leaving it dead.
    window.resumeLiveCapture();
    QVERIFY(!window.isCropToolActive());
    QVERIFY(!crop->hasDraft());
    window.m_isLiveMode = false;
}

void TestPinWindowCropUndo::cropDraft_RefusedCommitKeepsDraft()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    int asked = 0;
    crop->setCropCallback([&asked](const QRect&) { ++asked; return false; });
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));

    // Enter, Apply and double-click all report the refusal the same way and
    // leave the draft for another try.
    QVERIFY(!window.commitCropDraft());
    pressKey(window, Qt::Key_Return);
    window.m_subToolbar->viewModel()->handleCropApply();
    realDoubleClick(window, QPoint(60, 40));
    QCOMPARE(asked, 4);
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect(), QRect(20, 10, 100, 60));
    QVERIFY(window.isCropToolActive());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source));
    QVERIFY(!window.canUndoCrop());

    // Nothing to commit is not a failure to report.
    crop->discardDraft();
    QVERIFY(!window.commitCropDraft());
    QCOMPARE(asked, 4);
}

void TestPinWindowCropUndo::cropDraft_LostReleaseDoesNotLeaveADragBehind()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    realDrag(window, QPoint(20, 10), QPoint(120, 70));
    const QRect draft = crop->draftRect();

    // A move is under way when another window takes over; no release follows.
    sendMouse(window, QEvent::MouseButtonPress, QPoint(60, 40));
    sendMouse(window, QEvent::MouseMove, QPoint(90, 60));
    QVERIFY(crop->isDrawing());
    QEvent deactivate(QEvent::WindowDeactivate);
    QCoreApplication::sendEvent(&window, &deactivate);
    QVERIFY(!crop->isDrawing());
    QCOMPARE(crop->draftRect(), draft);

    // Hovering afterwards does not drag the draft along, and the keys work.
    sendMouse(window, QEvent::MouseMove, QPoint(150, 100), Qt::NoButton);
    QCOMPARE(crop->draftRect(), draft);
    pressKey(window, Qt::Key_Right);
    QCOMPARE(crop->draftRect(), draft.translated(1, 0));
    pressKey(window, Qt::Key_Return);
    QCOMPARE(window.m_cropUndoStack.size(), 1);
}

void TestPinWindowCropUndo::cropDraft_ChoosingCropAgainKeepsDraft()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    CropToolHandler* crop = openCropTool(window);
    dragCropTool(window.m_toolManager, QPointF(20, 10), QPointF(120, 70));

    // The toolbar button or the context menu entry, chosen once more.
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QVERIFY(window.isCropToolActive());
    QVERIFY(crop->hasDraft());
    QCOMPARE(crop->draftRect(), QRect(20, 10, 100, 60));

    // Without a draft it toggles the tool off as other tools do.
    crop->discardDraft();
    const bool stripShown = window.m_subToolbar && window.m_subToolbar->isVisible();
    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    QCOMPARE(window.isCropToolActive(), !stripShown);
}

// Codex review on #386: arrows, polylines and mosaics store whole units and
// round a translation, pencil and text do not. A crop corner on an odd source
// pixel of a 2x image is 5.5 units: the first moved 6, the second 5.5.
void TestPinWindowCropUndo::cropDraft_AnnotationsMoveExactly_data()
{
    QTest::addColumn<qreal>("dpr");
    QTest::addColumn<qreal>("zoom");
    QTest::newRow("2x 100%") << 2.0 << 1.0;
    QTest::newRow("1x 150%") << 1.0 << 1.5;
    QTest::newRow("2x 150%") << 2.0 << 1.5;
    QTest::newRow("1.25x 100%") << 1.25 << 1.0;
    QTest::newRow("1x 100%") << 1.0 << 1.0;
}

void TestPinWindowCropUndo::cropDraft_AnnotationsMoveExactly()
{
    QFETCH(qreal, dpr);
    QFETCH(qreal, zoom);

    QPixmap source = createPatternPixmap(400, 300, dpr);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setZoomLevel(zoom);
    window.showToolbar();
    const QSize view = window.size();
    const qreal viewPerPixel = static_cast<qreal>(view.width()) / 400;

    // A polyline (whole units) and a mosaic (whole units) near the far corner.
    const QVector<QPoint> points = {QPoint(view.width() - 40, view.height() - 40),
                                    QPoint(view.width() - 20, view.height() - 25)};
    addPolyline(*window.m_annotationLayer, points);
    const QRect mosaicRect(view.width() - 60, view.height() - 60, 16, 12);
    window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
        mosaicRect, window.m_sharedSourcePixmap, 12, MosaicBlurType::Pixelate));

    window.handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    CropToolHandler* crop = window.cropToolHandler();
    // Ask for a corner on an odd source pixel.
    dragCropTool(window.m_toolManager,
                 QPointF(11 * viewPerPixel, 7 * viewPerPixel),
                 QPointF(view.width(), view.height()));
    QVERIFY(crop->hasDraft());
    for (int i = 0; i < 3; ++i) pressKey(window, Qt::Key_Right);
    const QPoint corner = crop->draftRect().topLeft();
    QVERIFY(corner.x() > 0 && corner.y() > 0);
    // With annotations present the corner is a whole number of their units.
    const QPointF offset(corner.x() * viewPerPixel, corner.y() * viewPerPixel);
    QCOMPARE(offset.x(), static_cast<qreal>(qRound(offset.x())));
    QCOMPARE(offset.y(), static_cast<qreal>(qRound(offset.y())));

    pressKey(window, Qt::Key_Return);
    QCOMPARE(window.m_cropUndoStack.size(), 1);
    const QPoint shift = offset.toPoint();
    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline);
    QCOMPARE(polyline->points()[0], points[0] - shift);
    QCOMPARE(polyline->points()[1], points[1] - shift);
    QCOMPARE(window.m_annotationLayer->itemAt(1)->boundingRect().topLeft(), mosaicRect.topLeft() - shift);

    // Undo and redo land on the same whole positions.
    window.handleToolbarUndo();
    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QCOMPARE(polyline->points(), points);
    QCOMPARE(window.m_annotationLayer->itemAt(1)->boundingRect().topLeft(), mosaicRect.topLeft());
    window.handleToolbarRedo();
    polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QCOMPARE(polyline->points()[0], points[0] - shift);
    QCOMPARE(window.m_annotationLayer->itemAt(1)->boundingRect().topLeft(), mosaicRect.topLeft() - shift);
}

void TestPinWindowCropUndo::cropDraft_OffGridCropMovesEveryAnnotationAlike()
{
    // Called directly with an odd corner (no draft grid in between): the
    // offset of 5.5 units is rounded once, for every annotation type.
    QPixmap source = createPatternPixmap(400, 300, 2.0);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.showToolbar();
    const QVector<QPoint> points = {QPoint(120, 100), QPoint(160, 120)};
    addPolyline(*window.m_annotationLayer, points);
    QVector<QPointF> markerPoints = {QPointF(120.0, 100.0), QPointF(160.0, 120.0)};
    window.m_annotationLayer->addItem(std::make_unique<MarkerStroke>(markerPoints, QColor(Qt::yellow), 8));
    const QRectF markerBefore = window.m_annotationLayer->itemAt(1)->boundingRect();

    QVERIFY(window.applyCropSourcePixels(QRect(11, 7, 300, 200)));
    auto* polyline = dynamic_cast<PolylineAnnotation*>(window.m_annotationLayer->itemAt(0));
    QVERIFY(polyline);
    const QPoint moved = points[0] - polyline->points()[0];
    QCOMPARE(points[1] - polyline->points()[1], moved);
    // The stroke that keeps fractions moved by the very same whole amount.
    const QRectF markerAfter = window.m_annotationLayer->itemAt(1)->boundingRect();
    QCOMPARE(markerBefore.topLeft() - markerAfter.topLeft(), QPointF(moved));
}

// Ported from the tool-rect crop tests, for the path the crop tool now takes.
void TestPinWindowCropUndo::cropDraft_ClearsMultiRegionMetadataAndUndoRestoresIt()
{
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.m_storedRegions = {
        makeRegion(source.toImage(), QRect(0, 0, 100, 120), 1),
        makeRegion(source.toImage(), QRect(100, 0, 100, 120), 2)
    };
    window.m_hasMultiRegionData = true;

    QVERIFY(window.applyCropSourcePixels(QRect(30, 20, 100, 70)));
    QVERIFY(!window.m_hasMultiRegionData);
    QVERIFY(window.m_storedRegions.isEmpty());
    window.undoCrop();
    QVERIFY(window.m_hasMultiRegionData);
    QCOMPARE(window.m_storedRegions.size(), 2);
    window.redoCrop();
    QVERIFY(!window.m_hasMultiRegionData);
}

void TestPinWindowCropUndo::cropDraft_ZoomedOutAndLastColumn()
{
    // At 50% one view pixel is two source pixels.
    QPixmap source = createPatternPixmap(200, 120);
    PinWindow window(source, QPoint(0, 0), nullptr, false);
    window.setZoomLevel(0.5);
    CropToolHandler* crop = openCropTool(window);
    QCOMPARE(window.size(), QSize(100, 60));

    // Dragged to the very right and bottom edge: the last column and row stay.
    dragCropTool(window.m_toolManager, QPointF(40, 20), QPointF(100, 60));
    QCOMPARE(crop->draftRect(), QRect(80, 40, 120, 80));
    QVERIFY(crop->commitDraft());
    QVERIFY(pixmapsEqual(window.m_originalPixmap, source.copy(QRect(80, 40, 120, 80))));
    QCOMPARE(window.m_originalPixmap.toImage().pixelColor(119, 79), source.toImage().pixelColor(199, 119));
    QCOMPARE(window.size(), QSize(60, 40));
}

QTEST_MAIN(TestPinWindowCropUndo)
#include "tst_CropUndo.moc"
