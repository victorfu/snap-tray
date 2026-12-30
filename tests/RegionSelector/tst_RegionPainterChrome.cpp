#include <QtTest/QtTest>

#include <QColorSpace>
#include <QBackingStore>
#include <QPaintEvent>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QWidget>

#include <memory>

#include "LoadingSpinnerRenderer.h"
#include "region/RegionPainter.h"
#include "region/CaptureChromeWindow.h"
#include "region/StaticCaptureBackgroundWindow.h"
#include "region/SelectionDimensionLabel.h"
#include "region/SelectionDirtyRegionPlanner.h"
#include "region/SelectionStateManager.h"
#include "annotations/AnnotationLayer.h"
#include "annotations/ShapeAnnotation.h"
#include "tools/ToolManager.h"
#include "utils/CoordinateHelper.h"

namespace {

const QRect kHostRect(0, 0, 420, 320);
const QRect kSelectionRect(90, 80, 180, 120);
constexpr int kDetachedAnnotationViewportMargin = 64;

QImage paintImage(RegionPainter& painter,
                  SelectionStateManager& selectionManager,
                  QWidget& hostWidget,
                  bool detectedWindow,
                  QRect* dimensionRect = nullptr)
{
    selectionManager.clearSelection();
    if (!detectedWindow) {
        selectionManager.setSelectionRect(kSelectionRect);
    }

    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(1.0);
    painter.setHighlightedWindowRect(detectedWindow ? kSelectionRect : QRect());

    QPixmap background(hostWidget.size());
    background.fill(QColor(245, 247, 250));

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);

    QPainter qp(&canvas);
    qp.setRenderHint(QPainter::Antialiasing);
    painter.paint(qp, background);
    qp.end();

    if (dimensionRect) {
        *dimensionRect = painter.lastDimensionInfoRect();
    }

    return canvas;
}

bool imagesEqualOutsideRect(const QImage& lhs, const QImage& rhs, const QRect& ignoredRect)
{
    if (lhs.size() != rhs.size()) {
        return false;
    }

    for (int y = 0; y < lhs.height(); ++y) {
        for (int x = 0; x < lhs.width(); ++x) {
            if (ignoredRect.contains(x, y)) {
                continue;
            }
            if (lhs.pixelColor(x, y) != rhs.pixelColor(x, y)) {
                return false;
            }
        }
    }

    return true;
}

bool regionHasRedStrokePixel(const QImage& image, const QRect& probe)
{
    const QRect boundedProbe = probe.intersected(image.rect());
    for (int y = boundedProbe.top(); y <= boundedProbe.bottom(); ++y) {
        for (int x = boundedProbe.left(); x <= boundedProbe.right(); ++x) {
            const QColor color = image.pixelColor(x, y);
            if (color.red() > color.green() + 40 &&
                color.red() > color.blue() + 40 &&
                color.alpha() > 0) {
                return true;
            }
        }
    }
    return false;
}

QImage paintFractionalDprImage(RegionPainter& painter,
                               SelectionStateManager& selectionManager,
                               QWidget& hostWidget,
                               const QPixmap& background,
                               const QRegion& dirtyRegion = QRegion())
{
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(background.devicePixelRatio());
    painter.setHighlightedWindowRect(QRect());

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);

    QPainter qp(&canvas);
    qp.setRenderHint(QPainter::Antialiasing);
    if (!dirtyRegion.isEmpty()) {
        qp.setClipRegion(dirtyRegion);
    }
    painter.paint(qp, background, dirtyRegion);
    qp.end();

    return canvas;
}

QImage applyFractionalTransitionPaint(RegionPainter& painter,
                                      SelectionStateManager& selectionManager,
                                      QWidget& hostWidget,
                                      const QPixmap& background,
                                      const QRect& previousHighlightRect,
                                      const QRect& currentSelectionRect,
                                      const QRegion& dirtyRegion)
{
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(background.devicePixelRatio());

    selectionManager.clearSelection();
    painter.setHighlightedWindowRect(previousHighlightRect);

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    {
        QPainter previousPainter(&canvas);
        previousPainter.setRenderHint(QPainter::Antialiasing);
        painter.paint(previousPainter, background);
    }

    selectionManager.setSelectionRect(currentSelectionRect);
    painter.setHighlightedWindowRect(QRect());

    QPainter transitionPainter(&canvas);
    transitionPainter.setRenderHint(QPainter::Antialiasing);
    if (!dirtyRegion.isEmpty()) {
        transitionPainter.setClipRegion(dirtyRegion);
    }
    painter.paint(transitionPainter, background, dirtyRegion);
    transitionPainter.end();

    return canvas;
}

} // namespace

class tst_RegionPainterChrome : public QObject
{
    Q_OBJECT

private slots:
    void testFrozenFrameKeepsNativePixels_data();
    void testFrozenFrameKeepsNativePixels();
    void testDirectDimmingMatchesCached_data();
    void testDirectDimmingMatchesCached();
    void testDetectedWindowChromeMatchesSelectionChrome();
    void testPartialHoverRepaintMatchesFullChrome();
    void testPartialDragMatchesFullChrome();
    void testCoalescedDragLeavesNoStalePixels_data();
    void testCoalescedDragLeavesNoStalePixels();
    void testDragFallbacks();
    void testSelectionDimensionLabelUsesPlatformUnits();
    void testChromeClipsToCapturePixels();
    void testWindowHighlightVisualRectIncludesHandlesAndPanel();
    void testCompactSelectionDimensionLabelStaysOutsideSelection();
    void testTopEdgeShortSelectionUsesCompactDimensionLabel();
    void testCompactDimensionLabelNeverCoversSelectionNearEdges_data();
    void testCompactDimensionLabelNeverCoversSelectionNearEdges();
    void testCompactDimensionLabelAtLeftEdgeMovesRight();
    void testDetectedWindowDimensionLabelNeverCoversSmallWindowNearEdges();
    void testFractionalDprPartialBackgroundRepaintMatchesFullPaint();
    void testFractionalDprSelectionTransitionNeedsFullRepaint();
    void testPencilPreviewExtendsBeyondDetachedAnnotationViewport();
    void testIdleSelectionDrawsInLayerOrder();
    void testSnapGuidesAreLocalAndTransient();
};

void tst_RegionPainterChrome::testSnapGuidesAreLocalAndTransient()
{
    QWidget host;host.resize(kHostRect.size());
    SelectionStateManager manager;manager.setSelectionRect(kSelectionRect);
    manager.startResize(kSelectionRect.bottomRight(),SelectionStateManager::ResizeHandle::BottomRight);
    RegionPainter renderer;
    QPixmap background(host.size());background.fill(Qt::white);
    const auto paint=[&]() { return paintFractionalDprImage(renderer,manager,host,background); };
    const QImage plain=paint();
    manager.updateResize(kSelectionRect.bottomRight(),[](const QRect& raw,Qt::Edges edges) {
        return SelectionStateManager::ResizePreview{raw,edges};
    });
    const QImage guided=paint();
    const QRect right(kSelectionRect.right()-2,kSelectionRect.center().y()-19,7,39);
    const QRect bottom(kSelectionRect.center().x()-19,kSelectionRect.bottom()-2,39,7);
    bool rightChanged = false;
    bool bottomChanged = false;
    for (int y=0;y<plain.height();++y) for (int x=0;x<plain.width();++x) {
        if (plain.pixel(x,y)!=guided.pixel(x,y)) {
            QVERIFY(right.contains(x,y)||bottom.contains(x,y));
            rightChanged |= right.contains(x,y);
            bottomChanged |= bottom.contains(x,y);
        }
    }
    QVERIFY(rightChanged);
    QVERIFY(bottomChanged);
    manager.clearSnapGuides();QCOMPARE(paint(),plain);
    manager.finishResize();QCOMPARE(paint(),plain);
}

// #531: at 150% a 2560 px screen is 1707 logical pixels wide, so its window is
// 2561 px. The frame must stay pixel for pixel, not stretch to the window.
void tst_RegionPainterChrome::testFrozenFrameKeepsNativePixels_data()
{
    QTest::addColumn<qreal>("dpr");
    QTest::addColumn<QSize>("frameSize");
    QTest::addColumn<QSize>("windowSize");
    QTest::newRow("150% rounded up") << 1.5 << QSize(2560, 16) << QSize(1707, 11);
    QTest::newRow("150% rounded down") << 1.5 << QSize(2560, 16) << QSize(1706, 10);
    QTest::newRow("150% full panel") << 1.5 << QSize(2560, 1440) << QSize(1707, 960);
    QTest::newRow("125% exact") << 1.25 << QSize(1920, 20) << QSize(1536, 16);
    QTest::newRow("100%") << 1.0 << QSize(1920, 16) << QSize(1920, 16);
}

void tst_RegionPainterChrome::testFrozenFrameKeepsNativePixels()
{
    QFETCH(qreal, dpr);
    QFETCH(QSize, frameSize);
    QFETCH(QSize, windowSize);

    QImage frame(frameSize, QImage::Format_RGB32);
    for (int y = 0; y < frame.height(); ++y) {
        for (int x = 0; x < frame.width(); ++x)
            frame.setPixel(x, y, qRgb(x % 256, x / 256, y * 8));
    }
    QPixmap pixmap = QPixmap::fromImage(frame);
    pixmap.setDevicePixelRatio(dpr);

    const QColor unpainted(Qt::magenta);
    QImage window(qCeil(windowSize.width() * dpr), qCeil(windowSize.height() * dpr),
                  QImage::Format_RGB32);
    window.setDevicePixelRatio(dpr);
    window.fill(unpainted);
    QPainter painter(&window);
    StaticCaptureBackgroundWindow::paintFrame(painter, pixmap, windowSize, dpr);
    painter.end();

    window.setDevicePixelRatio(1.0);
    const QRect shared = window.rect().intersected(frame.rect());
    QCOMPARE(window.copy(shared), frame.copy(shared));
    for (int y = 0; y < window.height(); ++y) {
        for (int x = shared.width(); x < window.width(); ++x)
            QVERIFY(window.pixelColor(x, y) != unpainted);
    }
}

void tst_RegionPainterChrome::testDirectDimmingMatchesCached_data()
{
    QTest::addColumn<QString>("selectionState");
    QTest::addColumn<qreal>("devicePixelRatio");
    QTest::addColumn<bool>("partialRepaint");
    QTest::addColumn<bool>("displayP3");

    const QStringList states = {
        QStringLiteral("none"),
        QStringLiteral("highlight"),
        QStringLiteral("selection"),
    };
    const QList<qreal> devicePixelRatios = {1.0, 2.0};

    for (const QString& state : states) {
        for (qreal dpr : devicePixelRatios) {
            for (bool partial : {false, true}) {
                for (bool displayP3 : {false, true}) {
                    const QByteArray rowName = QStringLiteral("%1-dpr%2-%3-%4")
                        .arg(state)
                        .arg(dpr)
                        .arg(partial ? QStringLiteral("dirty") : QStringLiteral("full"))
                        .arg(displayP3 ? QStringLiteral("p3") : QStringLiteral("srgb"))
                        .toLatin1();
                    QTest::newRow(rowName.constData())
                        << state << dpr << partial << displayP3;
                }
            }
        }
    }
}

void tst_RegionPainterChrome::testDirectDimmingMatchesCached()
{
    QFETCH(QString, selectionState);
    QFETCH(qreal, devicePixelRatio);
    QFETCH(bool, partialRepaint);
    QFETCH(bool, displayP3);

    const QSize logicalSize(120, 90);
    const QRect logicalBounds(QPoint(), logicalSize);
    const QSize physicalSize(
        qRound(logicalSize.width() * devicePixelRatio),
        qRound(logicalSize.height() * devicePixelRatio));

    QWidget hostWidget;
    hostWidget.resize(logicalSize);

    QImage backgroundImage(physicalSize, QImage::Format_ARGB32_Premultiplied);
    backgroundImage.setColorSpace(
        displayP3 ? QColorSpace(QColorSpace::DisplayP3)
                  : QColorSpace(QColorSpace::SRgb));
    for (int y = 0; y < backgroundImage.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(backgroundImage.scanLine(y));
        for (int x = 0; x < backgroundImage.width(); ++x) {
            row[x] = qRgb(
                (x * 17 + y * 3) % 256,
                (x * 5 + y * 13) % 256,
                (x * 11 + y * 7) % 256);
        }
    }
    QPixmap background = QPixmap::fromImage(backgroundImage);
    background.setDevicePixelRatio(devicePixelRatio);

    const QRect focusRect(24, 18, 58, 42);
    const QRegion dirtyRegion = partialRepaint
        ? QRegion(QRect(2, 4, 39, 31)).united(QRegion(QRect(66, 40, 48, 43)))
        : QRegion(logicalBounds);

    auto render = [&](RegionPainter::DimmingComposition composition,
                      bool* cacheMaterialized) {
        SelectionStateManager selectionManager;
        selectionManager.setBounds(logicalBounds);

        RegionPainter painter;
        painter.setParentWidget(&hostWidget);
        painter.setSelectionManager(&selectionManager);
        painter.setCornerRadius(0);
        painter.setDevicePixelRatio(devicePixelRatio);
        painter.m_dimmingComposition = composition;

        if (selectionState == QStringLiteral("selection")) {
            selectionManager.setSelectionRect(focusRect);
        } else if (selectionState == QStringLiteral("highlight")) {
            painter.setHighlightedWindowRect(focusRect);
        }

        QImage canvas(physicalSize, QImage::Format_ARGB32_Premultiplied);
        canvas.setDevicePixelRatio(devicePixelRatio);
        canvas.setColorSpace(backgroundImage.colorSpace());
        canvas.fill(QColor(31, 47, 63, 255));

        QPainter canvasPainter(&canvas);
        canvasPainter.setRenderHint(QPainter::Antialiasing);
        if (partialRepaint) {
            canvasPainter.setClipRegion(dirtyRegion);
        }
        painter.paint(canvasPainter, background, dirtyRegion);
        canvasPainter.end();
        if (cacheMaterialized) {
            *cacheMaterialized = !painter.m_dimmedBackgroundCache.isNull();
        }
        return canvas;
    };

    bool cachedMaterialized = false;
    bool directMaterialized = true;
    bool platformDefaultMaterialized = true;
    const QImage cached = render(
        RegionPainter::DimmingComposition::Cached, &cachedMaterialized);
    const QImage direct = render(
        RegionPainter::DimmingComposition::Direct, &directMaterialized);
    render(RegionPainter::DimmingComposition::PlatformDefault,
           &platformDefaultMaterialized);

    QCOMPARE(direct, cached);
    QVERIFY(cachedMaterialized);
    QVERIFY(!directMaterialized);
#ifdef Q_OS_MACOS
    QVERIFY(!platformDefaultMaterialized);
#else
    QVERIFY(platformDefaultMaterialized);
#endif
}

void tst_RegionPainterChrome::testDetectedWindowChromeMatchesSelectionChrome()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);

    RegionPainter painter;
    QRect detectedDimensionRect;
    QRect selectionDimensionRect;

    const QImage detectedImage =
        paintImage(painter, selectionManager, hostWidget, true, &detectedDimensionRect);
    const QImage selectionImage =
        paintImage(painter, selectionManager, hostWidget, false, &selectionDimensionRect);

    const QRect ignoredRect = detectedDimensionRect
        .united(selectionDimensionRect)
        .adjusted(-8, -8, 8, 8)
        .intersected(QRect(QPoint(0, 0), hostWidget.size()));
    QVERIFY(imagesEqualOutsideRect(
        detectedImage,
        selectionImage,
        ignoredRect));
}

void tst_RegionPainterChrome::testPartialHoverRepaintMatchesFullChrome()
{
    QWidget host;
    host.resize(kHostRect.size());
    SelectionStateManager selection;
    selection.setBounds(kHostRect);
    RegionPainter renderer;
    renderer.setParentWidget(&host);
    renderer.setSelectionManager(&selection);
    const QRect first(12, 16, 81, 43);
    const QRect second(281, 221, 113, 65);
    // QImage always reports 96 logical DPI, but widgets report 72 on macOS.
    // Production paints on a widget, and getWindowHighlightVisualRect() measures
    // the label with screen font metrics, so give the canvas the host's DPI.
    constexpr qreal kInchesPerMeter = 100.0 / 2.54;
    const auto matchHostDpi = [&](QImage& canvas) {
        canvas.setDotsPerMeterX(qRound(host.logicalDpiX() * kInchesPerMeter));
        canvas.setDotsPerMeterY(qRound(host.logicalDpiY() * kInchesPerMeter));
    };
    for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
        renderer.setDevicePixelRatio(dpr);
        QImage actual(host.size() * dpr, QImage::Format_ARGB32_Premultiplied);
        actual.setDevicePixelRatio(dpr);
        matchHostDpi(actual);
        // Reuse a dirty surface, just like the detached window's backing store.
        actual.fill(Qt::magenta);
        const auto paint = [&](QImage& canvas, const QRect& target, const QRegion& dirty) {
            renderer.setHighlightedWindowRect(target);
            QPainter painter(&canvas);
            painter.setClipRegion(dirty);
            renderer.paint(painter, QPixmap(), dirty);
            QCOMPARE(painter.compositionMode(), QPainter::CompositionMode_SourceOver);
        };
        paint(actual, QRect(), host.rect());
        const QColor idleDim = actual.pixelColor(0, 0);
        QVERIFY(idleDim.alpha() > 0 && idleDim.alpha() < 255);
        paint(actual, first, host.rect());
        QCOMPARE(actual.pixelColor(first.center() * dpr).alpha(), 0);
        const auto visual = [&](const QRect& target) {
            return renderer.getWindowHighlightVisualRect(target).adjusted(-2, -2, 2, 2);
        };
        const QRegion dirty = QRegion(visual(first)) + visual(second);
        paint(actual, second, dirty.intersected(host.rect()));
        QCOMPARE(actual.pixelColor(first.center() * dpr), idleDim);
        QImage expected(actual.size(), actual.format());
        expected.setDevicePixelRatio(dpr);
        matchHostDpi(expected);
        expected.fill(Qt::transparent);
        paint(expected, second, host.rect());
        if (actual != expected) {
            QRect differences;
            for (int y = 0; y < actual.height(); ++y) {
                for (int x = 0; x < actual.width(); ++x) {
                    if (actual.pixel(x, y) != expected.pixel(x, y))
                        differences |= QRect(x, y, 1, 1);
                }
            }
            qWarning() << "Hover paint mismatch at DPR" << dpr << differences << dirty;
        }
        QCOMPARE(actual, expected);
    }
}

void tst_RegionPainterChrome::testPartialDragMatchesFullChrome()
{
    QWidget host;
    host.resize(kHostRect.size());
    SelectionStateManager selection;
    selection.setBounds(host.rect());
    RegionPainter renderer;
    renderer.setParentWidget(&host);
    renderer.setSelectionManager(&selection);
    renderer.setCornerRadius(SelectionDirtyRegionPlanner::kSelectionHandleMargin);
    for (qreal dpr : {1.0, 1.25, 1.5, 2.0}) {
        renderer.setDevicePixelRatio(dpr);
        QImage actual(host.size() * dpr, QImage::Format_ARGB32_Premultiplied);
        actual.setDevicePixelRatio(dpr);
        constexpr qreal kInchesPerMeter = 100.0 / 2.54;
        actual.setDotsPerMeterX(qRound(host.logicalDpiX() * kInchesPerMeter));
        actual.setDotsPerMeterY(qRound(host.logicalDpiY() * kInchesPerMeter));
        actual.fill(Qt::magenta);
        const auto paint = [&](QImage& canvas, const QRegion& dirty) {
            QPainter painter(&canvas);
            painter.setClipRegion(dirty);
            renderer.paint(painter, QPixmap(), dirty);
        };
        selection.startSelection(QPoint(80, 75));
        selection.updateSelection(QPoint(290, 260));
        paint(actual, host.rect());
        for (const QPoint end : {QPoint(291, 261), QPoint(419, 319), QPoint(190, 92), QPoint(3, 4)}) {
            SelectionDirtyRegionPlanner::SelectionDragParams params;
            params.lastSelectionRect = selection.selectionRect();
            selection.updateSelection(end);
            params.currentSelectionRect = selection.selectionRect();
            params.viewportSize = host.size();
            params.devicePixelRatio = dpr;
            paint(actual, SelectionDirtyRegionPlanner().planSelectionDragRegion(params));
            QImage expected = actual.copy();
            paint(expected, host.rect());
            QCOMPARE(actual, expected);
        }
        selection.clearSelection();
    }
}

void tst_RegionPainterChrome::testCoalescedDragLeavesNoStalePixels_data()
{
    QTest::addColumn<qreal>("ratio");
    QTest::addColumn<bool>("sharedFrame");
    QTest::newRow("free") << qreal(0) << false;
    QTest::newRow("locked") << qreal(16.0 / 9.0) << false;
    QTest::newRow("shared-free") << qreal(0) << true;
    QTest::newRow("shared-locked") << qreal(16.0 / 9.0) << true;
}

void tst_RegionPainterChrome::testCoalescedDragLeavesNoStalePixels()
{
#ifndef Q_OS_WIN
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        QSKIP("Requires Windows or the offscreen raster backing store");
#endif
    QFETCH(qreal, ratio);
    QFETCH(bool, sharedFrame);
    // Observe the real paint before Qt flushes it. QWidget::grab would
    // force a fresh paint and hide any pixels left by an earlier frame.
    struct Chrome : CaptureChromeWindow {
        using CaptureChromeWindow::CaptureChromeWindow;
        QImage frame;
        QRegion dirty;
        void paintEvent(QPaintEvent* event) override
        {
            CaptureChromeWindow::paintEvent(event);
            dirty = event->region();
            if (auto* image = dynamic_cast<QImage*>(backingStore()->paintDevice()))
                frame = image->copy();
        }
    };
    QWidget host;
    host.resize(640, 480);
    host.show();
    SelectionStateManager selection;
    selection.setBounds(host.rect());
    selection.setAspectRatio(ratio);
    StaticCaptureBackgroundWindow background;
    const QColor frozenColor(32, 128, 224);
    if (sharedFrame) {
        QPixmap pixels(host.size() * host.devicePixelRatioF());
        pixels.setDevicePixelRatio(host.devicePixelRatioF());
        pixels.fill(frozenColor);
        background.syncToHost(&host, pixels, true);
    }
    Chrome chrome(sharedFrame ? &background : nullptr);
    chrome.setSelectionManager(&selection);
    QRect hover(180, 120, 160, 90);
    const auto sync = [&] {
        chrome.syncToHost(&host, selection.selectionRect(), selection.hasActiveSelection(),
                          hover, host.devicePixelRatioF(), host.size() * host.devicePixelRatioF(),
                          0, static_cast<int>(ToolId::Selection),
                          false, nullptr, false, selection.selectionRect().center(), true);
    };
    sync();
    QTRY_VERIFY(!chrome.frame.isNull());
    if (sharedFrame) {
        QCOMPARE(chrome.window(), &background);
        QVERIFY(!chrome.testAttribute(Qt::WA_NativeWindow));
        QCOMPARE(chrome.geometry(), background.rect());
        const auto inside = hover.center() * chrome.devicePixelRatioF();
        QCOMPARE(chrome.frame.pixelColor(inside), frozenColor);
        const auto outside = chrome.frame.pixelColor(0, 0);
        QCOMPARE(outside.alpha(), frozenColor.alpha());
        QVERIFY(outside.blue() > 0 && outside.blue() < frozenColor.blue());
    }
    const auto flush = [&] {
        chrome.dirty = {};
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        return !chrome.dirty.isEmpty();
    };
    const auto fullRepaint = [&] {
        chrome.update();
        return flush() && chrome.dirty == QRegion(chrome.rect());
    };
    // A pending window click becomes a drag before the detector clears.
    selection.startSelection(QPoint(220, 165));
    sync();
    hover = {};
    sync();
    QPoint start(510, 380);
    selection.updateSelection(start);
    sync();
    QVERIFY(flush());
    QVERIFY(chrome.dirty != QRegion(chrome.rect()));
    const auto firstDrag = chrome.frame;
    QVERIFY(fullRepaint());
    QCOMPARE(firstDrag, chrome.frame);
    for (const QPoint end : {QPoint(511, 381), QPoint(639, 479), QPoint(415, 202),
                             QPoint(221, 166), QPoint(0, 0), QPoint(590, 5)}) {
        constexpr int burst = 8;
        for (int step = 1; step <= burst; ++step) {
            selection.updateSelection(start + (end - start) * step / burst);
            sync();
        }
        start = end;
        QVERIFY(flush());
        QVERIFY(chrome.dirty != QRegion(chrome.rect()));
        const auto stopped = chrome.frame;
        QVERIFY(fullRepaint());
        QCOMPARE(stopped, chrome.frame);
    }
    selection.clearSelection();
    sync();
    QVERIFY(flush());
    const auto cleared = chrome.frame;
    QVERIFY(fullRepaint());
    QCOMPARE(cleared, chrome.frame);
}

void tst_RegionPainterChrome::testDragFallbacks()
{
    using Reason = snaptray::region::CaptureChromeDirtyReason;
    struct Chrome : CaptureChromeWindow {
        QRegion dirty;
        void paintEvent(QPaintEvent* event) override
        {
            CaptureChromeWindow::paintEvent(event);
            dirty = event->region();
        }
    };
    QWidget host;
    host.resize(640, 480);
    host.show();
    SelectionStateManager selection;
    selection.setBounds(host.rect());
    AnnotationLayer layer;
    LoadingSpinnerRenderer spinner;
    Chrome chrome;
    chrome.setSelectionManager(&selection);
    chrome.setAnnotationLayer(&layer);
    selection.startSelection(QPoint(80, 80));
    QPoint end(480, 360);
    const auto sync = [&](int radius, bool busy) {
        selection.updateSelection(end);
        chrome.syncToHost(&host, selection.selectionRect(), true, {}, host.devicePixelRatioF(),
                          host.size() * host.devicePixelRatioF(), radius, static_cast<int>(ToolId::Selection), false, &spinner,
                          busy, selection.selectionRect().center(), true);
    };
    sync(0, false);
    QTRY_VERIFY(!chrome.dirty.isEmpty());

    // Only the conservative path repaints the unchanged selection interior.
    const auto repaintsInterior = [&](int radius = 0, bool busy = false) {
        chrome.dirty = {};
        end += QPoint(1, 1);
        sync(radius, busy);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
        return chrome.dirty.contains(selection.selectionRect().center());
    };
    QVERIFY(!repaintsInterior());
    for (const auto reason : {Reason::Scene, Reason::PencilPreview, Reason::BusySpinner}) {
        chrome.markDirtyRegion(QRect(10, 10, 20, 20), reason);
        QVERIFY(repaintsInterior());
    }
    constexpr int largeRadius = SelectionDirtyRegionPlanner::kSelectionHandleMargin + 1;
    QVERIFY(repaintsInterior(largeRadius));
    QVERIFY(repaintsInterior(largeRadius)); // Same radius in both frames.
    QVERIFY(repaintsInterior());
    QVERIFY(repaintsInterior(0, true));
    QVERIFY(repaintsInterior(0, true));
    QVERIFY(repaintsInterior());
    QVERIFY(!repaintsInterior());
    layer.addItem(std::make_unique<ShapeAnnotation>(QRect(110, 110, 30, 30),
                                                   ShapeType::Rectangle, Qt::red, 3, true));
    QVERIFY(repaintsInterior());
}

void tst_RegionPainterChrome::testChromeClipsToCapturePixels()
{
    QWidget host;
    host.resize(571, 400);
    host.show();
    SelectionStateManager selection;
    selection.setBounds(host.rect());
    selection.setSelectionRect(QRect(0, 0, host.width(), 200));
    CaptureChromeWindow chrome;
    chrome.setSelectionManager(&selection);
    const QSize pixels(999, 700);
    const auto label = [&](qreal ratio) {
        chrome.syncToHost(&host, selection.selectionRect(), true, {}, ratio, pixels,
                          0, static_cast<int>(ToolId::Selection), false, nullptr, false, {}, true);
        const auto frame = chrome.grab();
        return frame.copy(CoordinateHelper::toPhysicalCoveringRect(
            chrome.lastDimensionInfoRect(), frame.devicePixelRatio())).toImage();
    };
    // At the exact width ratio even the unclipped label reads 999. At 175%
    // the logical right edge covers 1000 pixels but the capture ends at 999.
    const auto reference = label(qreal(pixels.width()) / host.width());
    QVERIFY(!reference.isNull());
    QVERIFY(chrome.lastDimensionInfoRect().isValid());
    QCOMPARE(label(1.75), reference);
}

void tst_RegionPainterChrome::testSelectionDimensionLabelUsesPlatformUnits()
{
    const QRect logicalRect(1, 1, 3, 3);
    const QSize physicalSize(5120, 2820);
    const auto metrics = SelectionDimensionLabel::displayMetrics(logicalRect, 1.5);

#ifdef Q_OS_MACOS
    QCOMPARE(metrics.size, QSize(3, 3));
    QCOMPARE(metrics.unit, QStringLiteral("pt"));
    QCOMPARE(SelectionDimensionLabel::displayMetrics(physicalSize, 2.0).size, QSize(2560, 1410));
    QCOMPARE(SelectionDimensionLabel::displayMetrics(physicalSize, 2.0).unit, QStringLiteral("pt"));
    QCOMPARE(SelectionDimensionLabel::label(QRect(0, 0, 2560, 1410), 2.0),
             QStringLiteral("2560 x 1410 pt"));
    QCOMPARE(SelectionDimensionLabel::label(physicalSize, 2.0), QStringLiteral("2560 x 1410 pt"));
    QCOMPARE(SelectionDimensionLabel::sampleLabel(), QStringLiteral("9999 x 9999 pt"));
    QCOMPARE(SelectionDimensionLabel::widgetLabel(QRect(0, 0, 2560, 1410), 2.0),
             QStringLiteral("2560×1410 pt"));
    QCOMPARE(SelectionDimensionLabel::widgetSampleLabel(), QStringLiteral("9999×9999 pt"));
#else
    QCOMPARE(metrics.size, QSize(5, 5));
    QCOMPARE(metrics.unit, QStringLiteral("px"));
    QCOMPARE(SelectionDimensionLabel::displayMetrics(physicalSize, 2.0).size, physicalSize);
    QCOMPARE(SelectionDimensionLabel::displayMetrics(physicalSize, 2.0).unit, QStringLiteral("px"));
    QCOMPARE(SelectionDimensionLabel::label(logicalRect, 1.5), QStringLiteral("5 x 5 px"));
    QCOMPARE(SelectionDimensionLabel::label(physicalSize, 2.0), QStringLiteral("5120 x 2820 px"));
    QCOMPARE(SelectionDimensionLabel::sampleLabel(), QStringLiteral("9999 x 9999 px"));
    QCOMPARE(SelectionDimensionLabel::widgetLabel(physicalSize, 2.0), QStringLiteral("5120×2820 px"));
    QCOMPARE(SelectionDimensionLabel::widgetSampleLabel(), QStringLiteral("9999×9999 px"));
#endif
}

void tst_RegionPainterChrome::testWindowHighlightVisualRectIncludesHandlesAndPanel()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);
    selectionManager.setSelectionRect(kSelectionRect);

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(1.0);

    QPixmap background(hostWidget.size());
    background.fill(Qt::white);

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter qp(&canvas);
    qp.setRenderHint(QPainter::Antialiasing);
    painter.paint(qp, background);
    qp.end();

    const QRect visualRect = painter.getWindowHighlightVisualRect(kSelectionRect);
    const QRect handleBounds = kSelectionRect.adjusted(-4, -4, 4, 4);

    QVERIFY(visualRect.contains(handleBounds));
    QVERIFY(visualRect.contains(painter.lastDimensionInfoRect()));
}

void tst_RegionPainterChrome::testCompactSelectionDimensionLabelStaysOutsideSelection()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);
    const QRect compactSelectionRect(180, 160, 120, 30);
    selectionManager.setSelectionRect(compactSelectionRect);

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(1.0);

    QPixmap background(hostWidget.size());
    background.fill(Qt::white);

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter qp(&canvas);
    qp.setRenderHint(QPainter::Antialiasing);
    painter.paint(qp, background);
    qp.end();

    const QRect dimensionRect = painter.lastDimensionInfoRect();
    QVERIFY(dimensionRect.isValid());
    QCOMPARE(dimensionRect.top(), compactSelectionRect.top());
    QVERIFY(dimensionRect.right() < compactSelectionRect.left());
    QVERIFY(compactSelectionRect.left() - dimensionRect.right() >= 8);
    QVERIFY(!compactSelectionRect.contains(dimensionRect));
}

void tst_RegionPainterChrome::testTopEdgeShortSelectionUsesCompactDimensionLabel()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);
    const QRect topEdgeShortSelectionRect(180, 8, 220, 39);
    selectionManager.setSelectionRect(topEdgeShortSelectionRect);

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(1.0);

    QPixmap background(hostWidget.size());
    background.fill(Qt::white);

    QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter qp(&canvas);
    qp.setRenderHint(QPainter::Antialiasing);
    painter.paint(qp, background);
    qp.end();

    const QRect dimensionRect = painter.lastDimensionInfoRect();
    QVERIFY(dimensionRect.isValid());
    QVERIFY(dimensionRect.right() < topEdgeShortSelectionRect.left());
    QVERIFY(!topEdgeShortSelectionRect.intersects(dimensionRect));
}

namespace {

QRect dimensionPanelBounds(const QSize& viewportSize)
{
    constexpr int kPanelInset = 5;
    return QRect(QPoint(kPanelInset, kPanelInset),
                 QPoint(viewportSize.width() - kPanelInset,
                        viewportSize.height() - kPanelInset));
}

QRect widgetDimensionPanelRect(const QRect& selectionRect, const QSize& viewportSize)
{
    QFont font;
    font.setPointSize(12);
    font.setBold(true);
    return SelectionDimensionLabel::selectionPanelLayout(
        selectionRect,
        SelectionDimensionLabel::widgetLabel(selectionRect, 1.0),
        font,
        viewportSize,
        SelectionDimensionLabel::controlAnchorSize(false)).panelRect;
}

QList<QRect> smallSelectionsNearEdges(const QSize& viewportSize)
{
    const int w = viewportSize.width();
    const int h = viewportSize.height();
    return {
        QRect(0, 0, 30, 20),             // top-left corner
        QRect(4, 150, 40, 20),           // left edge
        QRect(w - 34, 150, 30, 20),      // right edge
        QRect(w - 30, h - 20, 30, 20),   // bottom-right corner
        QRect(0, h - 20, 30, 20),        // bottom-left corner
        QRect(w - 30, 0, 30, 20),        // top-right corner
        QRect(180, 0, 30, 12),           // top edge
        QRect(180, h - 12, 30, 12),      // bottom edge
        QRect(40, 150, 12, 12),          // tiny, close to left edge
    };
}

} // namespace

void tst_RegionPainterChrome::testCompactDimensionLabelNeverCoversSelectionNearEdges_data()
{
    QTest::addColumn<QRect>("selectionRect");
    const auto selections = smallSelectionsNearEdges(kHostRect.size());
    for (const QRect& rect : selections) {
        QTest::newRow(qPrintable(QStringLiteral("%1,%2 %3x%4")
                                     .arg(rect.x()).arg(rect.y())
                                     .arg(rect.width()).arg(rect.height())))
            << rect;
    }
}

void tst_RegionPainterChrome::testCompactDimensionLabelNeverCoversSelectionNearEdges()
{
    QFETCH(QRect, selectionRect);

    const QRect panelRect = widgetDimensionPanelRect(selectionRect, kHostRect.size());
    QVERIFY(panelRect.isValid());
    QVERIFY2(!panelRect.intersects(selectionRect),
             qPrintable(QStringLiteral("panel %1,%2 %3x%4 covers selection")
                            .arg(panelRect.x()).arg(panelRect.y())
                            .arg(panelRect.width()).arg(panelRect.height())));
    QVERIFY(dimensionPanelBounds(kHostRect.size()).contains(panelRect));
}

void tst_RegionPainterChrome::testCompactDimensionLabelAtLeftEdgeMovesRight()
{
    const QRect selectionRect(4, 150, 40, 20);
    const QRect panelRect = widgetDimensionPanelRect(selectionRect, kHostRect.size());

    QVERIFY(panelRect.isValid());
    QCOMPARE(panelRect.top(), selectionRect.top());
    QVERIFY(panelRect.left() - selectionRect.right() >= 8);
}

void tst_RegionPainterChrome::testDetectedWindowDimensionLabelNeverCoversSmallWindowNearEdges()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setDevicePixelRatio(1.0);

    const auto selections = smallSelectionsNearEdges(kHostRect.size());
    for (const QRect& selectionRect : selections) {
        const QRect panelRect = painter.dimensionInfoPanelRect(
            selectionRect, SelectionDimensionLabel::label(selectionRect, 1.0), QFont());
        QVERIFY(panelRect.isValid());
        QVERIFY2(!panelRect.intersects(selectionRect),
                 qPrintable(QStringLiteral("selection %1,%2 covered")
                                .arg(selectionRect.x()).arg(selectionRect.y())));
        QVERIFY(dimensionPanelBounds(kHostRect.size()).contains(panelRect));
    }
}

void tst_RegionPainterChrome::testFractionalDprPartialBackgroundRepaintMatchesFullPaint()
{
    QWidget hostWidget;
    hostWidget.resize(QSize(200, 120));

    SelectionStateManager selectionManager;
    selectionManager.setBounds(QRect(QPoint(0, 0), hostWidget.size()));

    QImage backgroundImage(QSize(300, 180), QImage::Format_ARGB32_Premultiplied);
    backgroundImage.fill(Qt::black);
    for (int y = 0; y < backgroundImage.height(); ++y) {
        backgroundImage.setPixelColor(151, y, Qt::red);
        backgroundImage.setPixelColor(152, y, Qt::green);
        backgroundImage.setPixelColor(153, y, Qt::blue);
    }

    QPixmap background = QPixmap::fromImage(backgroundImage);
    background.setDevicePixelRatio(1.5);

    RegionPainter painter;
    const QImage fullCanvas = paintFractionalDprImage(
        painter, selectionManager, hostWidget, background);

    const QRegion dirtyRegion(QRect(101, 20, 1, 10));
    const QImage partialCanvas = paintFractionalDprImage(
        painter, selectionManager, hostWidget, background, dirtyRegion);

    for (int y = dirtyRegion.boundingRect().top(); y <= dirtyRegion.boundingRect().bottom(); ++y) {
        for (int x = dirtyRegion.boundingRect().left(); x <= dirtyRegion.boundingRect().right(); ++x) {
            QVERIFY(dirtyRegion.contains(QPoint(x, y)));
            QCOMPARE(partialCanvas.pixelColor(x, y), fullCanvas.pixelColor(x, y));
        }
    }
}

void tst_RegionPainterChrome::testFractionalDprSelectionTransitionNeedsFullRepaint()
{
    QWidget hostWidget;
    hostWidget.resize(QSize(200, 120));

    SelectionStateManager selectionManager;
    selectionManager.setBounds(QRect(QPoint(0, 0), hostWidget.size()));

    QImage backgroundImage(QSize(300, 180), QImage::Format_ARGB32_Premultiplied);
    backgroundImage.fill(Qt::black);
    for (int y = 0; y < backgroundImage.height(); ++y) {
        backgroundImage.setPixelColor(0, y, QColor(64, 96, 160));
        backgroundImage.setPixelColor(1, y, QColor(128, 160, 224));
        backgroundImage.setPixelColor(2, y, QColor(32, 64, 128));
    }

    QPixmap background = QPixmap::fromImage(backgroundImage);
    background.setDevicePixelRatio(1.5);

    RegionPainter painter;
    const QRect previousHighlightRect(0, 0, 160, 80);
    const QRect currentSelectionRect(60, 32, 90, 54);

    selectionManager.setSelectionRect(currentSelectionRect);
    const QImage fullSelectionCanvas = paintFractionalDprImage(
        painter, selectionManager, hostWidget, background);

    const QRegion partialDirtyRegion(QRect(56, 28, 98, 62));
    const QImage partialTransitionCanvas = applyFractionalTransitionPaint(
        painter,
        selectionManager,
        hostWidget,
        background,
        previousHighlightRect,
        currentSelectionRect,
        partialDirtyRegion);
    QVERIFY(partialTransitionCanvas != fullSelectionCanvas);

    const QImage fullTransitionCanvas = applyFractionalTransitionPaint(
        painter,
        selectionManager,
        hostWidget,
        background,
        previousHighlightRect,
        currentSelectionRect,
        QRegion(hostWidget.rect()));
    QCOMPARE(fullTransitionCanvas, fullSelectionCanvas);
}

void tst_RegionPainterChrome::testPencilPreviewExtendsBeyondDetachedAnnotationViewport()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    const QRect selectionRect(20, 80, 60, 100);
    const QRect detachedViewport =
        selectionRect.adjusted(-kDetachedAnnotationViewportMargin,
                               -kDetachedAnnotationViewportMargin,
                               kDetachedAnnotationViewportMargin,
                               kDetachedAnnotationViewportMargin)
            .intersected(hostWidget.rect());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);
    selectionManager.setSelectionRect(selectionRect);

    AnnotationLayer annotationLayer;
    ToolManager toolManager;
    toolManager.registerDefaultHandlers();
    toolManager.setAnnotationLayer(&annotationLayer);
    toolManager.setColor(Qt::red);
    toolManager.setWidth(5);
    toolManager.setLineStyle(LineStyle::Solid);
    toolManager.setCurrentTool(ToolId::Pencil);

    const QPointF start(50.0, 130.0);
    const QPointF outside(400.0, 130.0);
    toolManager.handleMousePress(start);
    for (qreal x = 100.0; x <= outside.x(); x += 50.0) {
        toolManager.handleMouseMove(QPointF(x, outside.y()));
    }
    QVERIFY(toolManager.isDrawing());
    QVERIFY(toolManager.currentHandler() != nullptr);
    const QRect previewBounds = toolManager.currentHandler()->previewBounds();
    QVERIFY(previewBounds.left() > detachedViewport.right());

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setAnnotationLayer(&annotationLayer);
    painter.setToolManager(&toolManager);
    painter.setCurrentTool(static_cast<int>(ToolId::Pencil));
    painter.setDevicePixelRatio(1.0);
    painter.setAnnotationViewport(detachedViewport);

    QImage liveCanvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    liveCanvas.fill(Qt::transparent);
    const QRect previewDirtyRect = previewBounds.adjusted(
        -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
        -SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
        SelectionDirtyRegionPlanner::kAnnotationRepaintMargin,
        SelectionDirtyRegionPlanner::kAnnotationRepaintMargin).intersected(hostWidget.rect());
    {
        QPainter livePainter(&liveCanvas);
        livePainter.setRenderHint(QPainter::Antialiasing);
        livePainter.setClipRect(previewDirtyRect);
        painter.paint(livePainter, QPixmap(), QRegion(previewDirtyRect));
    }

    const QRect outsideProbe(
        qMax(previewBounds.left(), detachedViewport.right() + 10),
        124,
        qMin(50, previewBounds.right() - qMax(
            previewBounds.left(), detachedViewport.right() + 10) + 1),
        13);
    QVERIFY(outsideProbe.isValid() && !outsideProbe.isEmpty());
    QVERIFY(!detachedViewport.intersects(outsideProbe));
    QVERIFY(regionHasRedStrokePixel(liveCanvas, outsideProbe));

    // A full repaint must also redraw the older prefix between the static
    // viewport and the current dirty tail.
    const QRect prefixProbe(
        detachedViewport.right() + 4,
        124,
        previewBounds.left() - detachedViewport.right() - 8,
        13);
    QVERIFY(prefixProbe.isValid() && !prefixProbe.isEmpty());

    QImage fullLiveCanvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    fullLiveCanvas.fill(Qt::transparent);
    {
        QPainter fullLivePainter(&fullLiveCanvas);
        fullLivePainter.setRenderHint(QPainter::Antialiasing);
        painter.paint(fullLivePainter, QPixmap(), QRegion(hostWidget.rect()));
    }
    QVERIFY(regionHasRedStrokePixel(fullLiveCanvas, prefixProbe));

    toolManager.handleMouseRelease(outside);
    QCOMPARE(annotationLayer.itemCount(), static_cast<size_t>(1));

    QImage completedCanvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
    completedCanvas.fill(Qt::transparent);
    {
        QPainter completedPainter(&completedCanvas);
        completedPainter.setRenderHint(QPainter::Antialiasing);
        painter.paint(completedPainter, QPixmap(), QRegion(hostWidget.rect()));
    }
    QVERIFY(regionHasRedStrokePixel(completedCanvas, outsideProbe));
    QVERIFY(regionHasRedStrokePixel(completedCanvas, prefixProbe));
}

void tst_RegionPainterChrome::testIdleSelectionDrawsInLayerOrder()
{
    QWidget hostWidget;
    hostWidget.resize(kHostRect.size());

    SelectionStateManager selectionManager;
    selectionManager.setBounds(kHostRect);
    selectionManager.setSelectionRect(kSelectionRect);

    // Blue below, red above; they overlap around kOverlapProbe.
    AnnotationLayer annotationLayer;
    annotationLayer.addItem(std::make_unique<ShapeAnnotation>(
        QRect(100, 90, 100, 80), ShapeType::Rectangle, QColor(0, 0, 255), 2, true));
    annotationLayer.addItem(std::make_unique<ShapeAnnotation>(
        QRect(150, 120, 100, 70), ShapeType::Rectangle, QColor(255, 0, 0), 2, true));
    const QPoint kOverlapProbe(175, 145);

    RegionPainter painter;
    painter.setParentWidget(&hostWidget);
    painter.setSelectionManager(&selectionManager);
    painter.setAnnotationLayer(&annotationLayer);
    painter.setCornerRadius(0);
    painter.setDevicePixelRatio(1.0);

    QPixmap background(hostWidget.size());
    background.fill(QColor(245, 247, 250));

    const auto paintOverlap = [&]() {
        QImage canvas(hostWidget.size(), QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter qp(&canvas);
        qp.setRenderHint(QPainter::Antialiasing);
        painter.paint(qp, background);
        qp.end();
        return canvas.pixelColor(kOverlapProbe);
    };
    const auto isBlue = [](const QColor& c) { return c.blue() > c.red() + 40; };
    const auto isRed = [](const QColor& c) { return c.red() > c.blue() + 40; };

    // Select the red rectangle and send it to the back: the blue one must
    // cover the overlap while the selection stays.
    annotationLayer.setSelectedIndex(1);
    QVERIFY(annotationLayer.moveSelectedItem(AnnotationLayer::ZOrderMove::ToBack));
    QCOMPARE(annotationLayer.selectedIndex(), 0);
    const QColor idleColor = paintOverlap();
    QVERIFY2(isBlue(idleColor), qPrintable(idleColor.name()));

    // While the selection is being dragged it is lifted on top.
    QVERIFY(annotationLayer.ensureGesture());
    const QColor dragColor = paintOverlap();
    QVERIFY2(isRed(dragColor), qPrintable(dragColor.name()));
    annotationLayer.cancelGesture();

    const QColor afterDragColor = paintOverlap();
    QVERIFY2(isBlue(afterDragColor), qPrintable(afterDragColor.name()));
}

QTEST_MAIN(tst_RegionPainterChrome)
#include "tst_RegionPainterChrome.moc"
