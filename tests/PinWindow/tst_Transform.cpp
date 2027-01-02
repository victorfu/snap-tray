#include "../ClipboardTestIsolation.h"
#include <QMenu>
#include <QtTest/QtTest>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QPixmap>
#include <QPainter>
#include <QAction>
#include <QClipboard>

#include "PinWindow.h"
#include "InlineTextEditor.h"
#include "detection/RecognitionSession.h"
#include "detection/LiveTextOverlay.h"
#include "qml/PinToolbarViewModel.h"
#include "qml/QRCodeResultViewModel.h"
#include "qml/QmlWindowedToolbar.h"
#include "settings/PinWindowSettingsManager.h"
#include "PinWindowManager.h"
#include "PlatformFeatures.h"
#include "annotations/MosaicStroke.h"
#include "annotations/MosaicRectAnnotation.h"
#include "annotations/MarkerStroke.h"
#include "annotations/ShapeAnnotation.h"
#include "annotations/ArrowAnnotation.h"
#include "capture/ICaptureEngine.h"
#include "pinwindow/ResizeHandler.h"
#include "pinwindow/ImageStripTransform.h"
#include "pinwindow/UIIndicators.h"
#include "pinwindow/ClickThroughExitButton.h"
#include "tools/ToolManager.h"
#include "tools/handlers/MosaicToolHandler.h"
#include <QScreen>
#include <QTemporaryDir>
#include <QColorSpace>
#include <QQuickView>
#include <QQuickItem>
#include <QtQml/qqmlextensionplugin.h>
#include "qml/QmlToast.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {
class PinFrameFixture final : public ICaptureEngine {
public:
    explicit PinFrameFixture(QObject* parent) : ICaptureEngine(parent) {}
    QImage frame;
    bool setRegion(const QRect&, QScreen*) override { return true; }
    bool start() override { return true; }
    void stop() override {}
    bool isRunning() const override { return true; }
    QImage captureFrame() override { return frame; }
    QString engineName() const override { return QStringLiteral("fixture"); }
};
}

class TestPinWindowTransform : public QObject
{
    Q_OBJECT

private:
    QPixmap createTestPixmap(int width, int height, const QColor& color = Qt::red) {
        QPixmap pixmap(width, height);
        pixmap.fill(color);
        // Draw a marker in top-left corner to verify transformations
        QPainter painter(&pixmap);
        painter.fillRect(0, 0, 10, 10, Qt::blue);
        return pixmap;
    }

private slots:
    void stretchedMosaicEraseGesture()
    {
        const auto source = createTestPixmap(320, 240);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.resetZoom();
        window.initializeAnnotationComponents();
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{60, 100}, {150, 100}}, window.m_sharedSourcePixmap, 18));
        window.setFixedSize(640, 240);
        window.m_pendingHighQualityUpdate = true;
        window.onResizeFinished();
        layer->beginEraseTransaction();
        QVERIFY(layer->removeItemsIntersecting({140, 135}, 20).empty());
        auto removed = layer->removeItemsIntersecting({140, 135}, {140, 125}, 20);
        QCOMPARE(removed.size(), size_t(1));
        QVERIFY(layer->cancelEraseTransaction(std::move(removed)));
        QCOMPARE(layer->itemCount(), size_t(1));
    }

    void orientedMosaicZoomRoundTrip_data()
    {
        QTest::addColumn<bool>("flip");
        QTest::newRow("horizontal-flip") << true;
        QTest::newRow("quarter-turn") << false;
    }

    void orientedMosaicZoomRoundTrip()
    {
        QFETCH(bool, flip);
        QPixmap source(5000, 5000);
        source.setDevicePixelRatio(2);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(1250, 0, 1, 2500, Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.resetZoom();
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{125, 125}, {2375, 2375}}, window.m_sharedSourcePixmap,
            MosaicToolHandler::kDefaultBrushWidth, MosaicToolHandler::kDefaultBlockSize));
        if (flip) window.flipHorizontal();
        else window.rotateRight();
        const auto before = window.getExportPixmapWithAnnotations().toImage();
        QVERIFY(!before.isNull());
        const int red = before.pixelColor(2499, 2500).red();
        QVERIFY(red > 0 && red < 255);
        QCOMPARE(window.exportPixmapForMerge().toImage(), before);
        window.setZoomLevel(0.5);
        window.resetZoom();
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), before);
        QCOMPARE(window.exportPixmapForMerge().toImage(), before);
    }

    void fractionalMosaicLeftEdge()
    {
        QPixmap source(250, 250);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(4, 0, 1, 250, Qt::black);
        }
        source.setDevicePixelRatio(1.25);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_smoothing = false;
        window.m_watermarkSettings.enabled = false;
        window.resetZoom();
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{13, 13}, {13, 14}}, window.m_sharedSourcePixmap,
            MosaicToolHandler::kDefaultBrushWidth, MosaicToolHandler::kDefaultBlockSize));
        const auto original = window.getExportPixmapWithAnnotations().toImage();
        QCOMPARE(original.size(), source.size());
        QVERIFY(qRed(original.pixel(4, 16)) > 0);
        window.setZoomLevel(4);
        const auto zoomed = window.getExportPixmapWithAnnotations().toImage();
        const auto background = window.getExportPixmap().toImage();
        QCOMPARE(zoomed.size(), QSize(1000, 1000));
        for (int y = 0; y < original.height(); ++y) {
            const bool covered = qRed(original.pixel(4, y)) != 0;
            for (int row = 4 * y; row < 4 * y + 4; ++row)
                for (int x = 16; x < 20; ++x)
                    QCOMPARE(zoomed.pixel(x, row) != background.pixel(x, row), covered);
        }
    }

    void mosaicFailureFeedback_data()
    {
        QTest::addColumn<bool>("copy");
        QTest::newRow("background-scan") << false;
        QTest::newRow("copy") << true;
    }

    void mosaicFailureFeedback()
    {
        QFETCH(bool, copy);
        if (copy) {
            REQUIRE_ISOLATED_QT_CLIPBOARD();
            QApplication::clipboard()->setText(QStringLiteral("untouched"));
        }
        PinWindow window(createTestPixmap(320, 240), QPoint(), nullptr, false, false);
        window.initializeAnnotationComponents();
        auto stroke = std::make_unique<MosaicStroke>(
            QVector<QPoint>{{10, 10}, {50, 50}}, window.m_sharedSourcePixmap);
        auto* mask = stroke.get();
        window.m_annotationLayer->addItem(std::move(stroke));
        mask->setSourcePixmap(nullptr);
        const auto previous = QStringLiteral("previous notification");
        window.m_toast->showToast(SnapTray::QmlToast::Level::Info, previous);
        QQuickItem* toast = nullptr;
        for (auto* surface : QGuiApplication::allWindows()) {
            auto* view = qobject_cast<QQuickView*>(surface);
            if (view && view->rootObject() && view->rootObject()->property("title").toString() == previous)
                toast = view->rootObject();
        }
        QVERIFY(toast);
        if (copy) {
            window.copyToClipboard();
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("untouched"));
            QCOMPARE(toast->property("title").toString(),
                     PinWindow::tr("Cannot export because a mosaic could not be rendered. Try zooming out."));
        } else {
            window.recognition()->requestCode({});
            window.recognition()->requestText({});
            QCOMPARE(toast->property("title").toString(), previous);
        }
    }

    void sparseMosaicPreviewMatchesExport()
    {
        QPixmap source(2000, 2000);
        source.setDevicePixelRatio(2);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(500, 0, 1, 1000, Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.resetZoom();
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{50, 50}, {950, 950}}, window.m_sharedSourcePixmap,
            MosaicToolHandler::kDefaultBrushWidth, MosaicToolHandler::kDefaultBlockSize));
        window.setZoomLevel(2.5);
        QPixmap preview = window.getExportPixmap();
        QCOMPARE(preview.size(), QSize(5000, 5000));
        {
            QPainter painter(&preview);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.setRenderHint(QPainter::Antialiasing);
            window.drawPinAnnotations(painter);
        }
        const auto output = window.getExportPixmapWithAnnotations().toImage();
        QVERIFY(!output.isNull());
        QCOMPARE(preview.toImage(), output);
        QCOMPARE(output.pixelColor(1000, 3000), QColor(Qt::white));
        QVERIFY(output.pixelColor(2500, 2500).red() > 0);
        // A screen with a different DPR still needs the oversized assembly.
        // Export must not silently replace its failed preview with a diagonal.
        QPixmap lowDpr(window.size());
        lowDpr.fill(Qt::white);
        {
            QPainter painter(&lowDpr);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            window.drawPinAnnotations(painter);
        }
        QVERIFY(window.getExportPixmapWithAnnotations().isNull());
        window.m_isLiveMode = true;
        QSignalSpy failed(&window, &PinWindow::saveFailed);
        window.exportImage();
        QVERIFY(window.isLivePaused());
        QVERIFY(!window.m_imageExport);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).toString(),
                 PinWindow::tr("Cannot export because a mosaic could not be rendered. Try zooming out."));
        window.stopLiveCapture();
        {
            QPainter painter(&preview);
            window.drawPinAnnotations(painter);
        }
        // Native merge needs a resampled surface larger than the scratch budget.
        QVERIFY(window.exportPixmapForMerge().isNull());
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), output);
    }

    void pixelateMinimumSurvivesZoom()
    {
        QPixmap source(120, 120);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            for (int x = 0; x < source.width(); x += 12)
                painter.fillRect(x, 0, 6, source.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.m_smoothing = false;
        window.resetZoom();
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{33, 33}, {34, 33}}, window.m_sharedSourcePixmap,
            ToolWidthDefaults::kMosaicBrushLarge, MosaicToolHandler::kDefaultBlockSize));
        const auto mixed = window.getExportPixmapWithAnnotations().toImage().pixel(28, 33);
        QVERIFY(qRed(mixed) > 0 && qRed(mixed) < 255);
        window.setZoomLevel(2);
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage().pixel(56, 66), mixed);
        QCOMPARE(window.exportPixmapForMerge().toImage().pixel(28, 33), mixed);
        window.resetZoom();
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage().pixel(28, 33), mixed);
    }

    void mosaicFailureBlocksExport_data()
    {
        QTest::addColumn<bool>("oversized");
        QTest::newRow("missing-source") << false;
        QTest::newRow("over-budget") << true;
    }

    void mosaicFailureBlocksExport()
    {
        QFETCH(bool, oversized);
        PinWindow window(createTestPixmap(320, 240), QPoint(), nullptr, false, false);
        window.initializeAnnotationComponents();
        auto stroke = std::make_unique<MosaicStroke>(
            QVector<QPoint>{{1, 1}, {2, 2}}, window.m_sharedSourcePixmap, 30, 6, MosaicBlurType::Gaussian);
        auto* mask = stroke.get();
        window.m_annotationLayer->addItem(std::move(stroke));
        if (oversized) {
            // One column over the 16 Mi pixel scratch limit. The projected
            // brush covers the source without allocating a full mask.
            auto large = std::make_shared<QPixmap>(4097, 4096);
            QVERIFY(!large->isNull());
            large->fill(Qt::white);
            mask->projectOntoSource(large, {400, 400});
        } else {
            mask->setSourcePixmap(nullptr);
        }
        QVERIFY(window.getExportPixmapWithAnnotations().isNull());
        QVERIFY(window.exportPixmapForMerge().isNull());
        mask->projectOntoSource(window.m_sharedSourcePixmap,
                                oversized ? QSizeF(1.0 / 400, 1.0 / 400) : QSizeF(1, 1));
        window.m_annotationLayer->invalidateCache();
        QVERIFY(!window.exportPixmapForMerge().isNull());
    }

    void eraseMosaicAcrossZoom()
    {
        auto source = createTestPixmap(320, 240);
        QPainter painter(&source);
        painter.fillRect(200, 0, 1, 240, Qt::black);
        painter.end();
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.resetZoom();
        window.showToolbar();
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Eraser));
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{200, 60}, {200, 100}}, window.m_sharedSourcePixmap, 8));
        const auto before = window.exportPixmapForMerge().toImage();
        QVERIFY(before.pixel(200, 80) != qRgb(0, 0, 0));
        window.m_toolManager->handleMousePress(QPoint(200, 80));
        QVERIFY(layer->isEmpty());
        window.setZoomLevel(1.1);
        window.m_toolManager->handleMouseRelease(QPoint(200, 80));
        window.resetZoom();
        window.handleToolbarUndo();
        const auto* stroke = dynamic_cast<const MosaicStroke*>(layer->itemAt(0));
        QVERIFY(stroke);
        QCOMPARE(stroke->exactOrigin(), QPointF(200, 60));
        QCOMPARE(window.exportPixmapForMerge().toImage(), before);
    }

    void disconnectedSourceDoesNotFollowWindow()
    {
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        auto* screen = window.screen();
        QVERIFY(screen);
        QCOMPARE(window.pinExportScreen(), screen);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), QSize(300, 200)), screen);
        QCOMPARE(window.pinExportScreen(), screen);
        window.m_sourceScreen.clear(); // QPointer after hot unplug
        QVERIFY(!window.pinExportScreen());
#ifdef Q_OS_MACOS
        QCOMPARE(window.pinExportColorSpace(), QColorSpace(QColorSpace::SRgb));
        QCOMPARE(window.beautifySourcePixmap().toImage().colorSpace(), QColorSpace(QColorSpace::SRgb));
#endif
    }

    void openCodeEditorFollowsAnnotations()
    {
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        window.show();
        const auto original = window.exportPixmapForMerge();
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); }, {},
            [&](const QPixmap& image, const QRDecodeCallback& done) {
                done({true, image.toImage() == original.toImage() ? "original" : "changed", "QR_CODE"});
            });
        window.initializeAnnotationComponents();
        window.onQRCodeComplete(true, "original", "QR_CODE", {}, original);
        auto* vm = window.findChild<QRCodeResultViewModel*>();
        QVERIFY(vm);
        window.m_annotationLayer->addItem(std::make_unique<ArrowAnnotation>(
            QPoint(10, 10), QPoint(80, 80), Qt::blue, 3));
        QTRY_COMPARE(vm->text(), QString("changed"));
        window.m_annotationLayer->undo();
        QTRY_COMPARE(vm->text(), QString("original"));
        vm->close();
    }

    void testLiveTextOnTransformedCrop() {
        QPixmap source(400, 300);
        source.fill(Qt::white);
        QPainter painter(&source);
        painter.fillRect(QRect(80, 90, 40, 30), Qt::red);
        painter.end();
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.applyCrop(QRect(40, 30, 300, 200));
        window.rotateRight();
        window.flipHorizontal();
        window.show();
        const auto before = window.exportPixmapForMerge().toImage();
        PinToolbarViewModel toolbar;
        toolbar.setOCRAvailable(true);
        int requests = 0;
        QVERIFY(!window.m_recognition);
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); },
            [&](const QPixmap& pixels, const OCRCallback& done) {
                ++requests;
                const auto image = pixels.toImage();
                QRect box;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = 0; x < image.width(); ++x)
                        if (image.pixelColor(x, y) == Qt::red) box |= QRect(x, y, 1, 1);
                QVERIFY(!box.isEmpty());
                const auto normalize = QTransform::fromScale(1.0 / image.width(), 1.0 / image.height());
                done({true, "red", {}, {{"red", normalize.mapRect(QRectF(box))}}});
            }, {});
        window.m_recognition->attach(&toolbar, [] { return true; });
        window.m_recognition->startLiveText();
        auto* overlay = window.findChild<LiveTextOverlay*>();
        QVERIFY(overlay && overlay->isVisible());
        for (double scale : {1.0, 1.25, 1.5, 2.0}) {
            window.setZoomLevel(scale);
            QCOMPARE(overlay->size(), window.size());
            // The pin mirrors in source axes before rotating clockwise.
            const QPoint center = QPoint(200 - 75, 300 - 60) * scale;
            QTest::mouseClick(overlay, Qt::LeftButton, {}, {10, 10});
            QVERIFY(overlay->selectedText().isEmpty());
            const auto displayed = window.grab().toImage();
            QCOMPARE(displayed.pixelColor(center * displayed.devicePixelRatio()), QColor(Qt::red));
            QTest::mouseClick(overlay, Qt::LeftButton, {}, center);
            QCOMPARE(overlay->selectedText(), QStringLiteral("red"));
            QCOMPARE(window.exportPixmapForMerge().toImage(), before);
        }
        QCOMPARE(requests, 1);
        window.flipVertical();
        QVERIFY(!overlay->isVisible());
    }

    void testLiveTextReturnsToPreviousTool() {
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        QVERIFY(!window.m_recognition);
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); },
            [](const QPixmap&, const OCRCallback& done) {
                done({true, "price", {}, {{"price", {0.1, 0.1, 0.4, 0.4}}}});
            }, {});
        window.show();
        window.showToolbar();
        auto* toolbar = window.m_toolbar->viewModel();
        toolbar->setOCRAvailable(true);
        toolbar->handleButtonClicked(int(ToolId::Arrow));
        QVERIFY(window.m_annotationMode);
        QCOMPARE(window.m_currentToolId, ToolId::Arrow);

        toolbar->handleButtonClicked(int(ToolId::LiveText));
        QPointer<LiveTextOverlay> overlay = window.findChild<LiveTextOverlay*>();
        QVERIFY(overlay && overlay->isVisible());

        // The highlight moved to Live Text, so clicking Arrow means "back to
        // Arrow", not "leave annotation mode".
        toolbar->handleButtonClicked(int(ToolId::Arrow));
        QVERIFY(!overlay || !overlay->isVisible());
        QVERIFY(window.m_annotationMode);
        QCOMPARE(window.m_currentToolId, ToolId::Arrow);
        QCOMPARE(toolbar->activeTool(), int(ToolId::Arrow));
    }

    void testHiddenToolNotRestored()
    {
        auto& settings = PinWindowSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); },
            [](const QPixmap&, const OCRCallback& done) {
                done({true, "price", {}, {{"price", {0.1, 0.1, 0.4, 0.4}}}});
            }, {});
        window.show();
        window.showToolbar();
        if (!window.m_contextMenu) window.createContextMenu();
        auto* crop = window.m_contextMenu->findChild<QAction*>("pinMenuCrop");
        QVERIFY(crop && crop->isVisible());
        auto* vm = window.m_toolbar->viewModel();
        vm->setOCRAvailable(true);
        vm->handleButtonClicked(int(ToolId::Eraser));
        window.hideToolbarPreservingToolState();
        QCOMPARE(window.m_currentToolId, ToolId::Eraser);
        settings.setHiddenToolbarTools({"Eraser", "Crop"});
        QVERIFY(!crop->isVisible());
        window.showToolbar();
        QVERIFY(!window.m_annotationMode);
        QCOMPARE(window.m_currentToolId, ToolId::Selection);
        QCOMPARE(window.m_toolManager->currentTool(), ToolId::Selection);
        settings.setHiddenToolbarTools({});
        QVERIFY(crop->isVisible());
        vm->handleButtonClicked(int(ToolId::Eraser));
        vm->handleButtonClicked(int(ToolId::LiveText));
        QPointer<LiveTextOverlay> overlay = window.findChild<LiveTextOverlay*>();
        QVERIFY(overlay && overlay->isVisible());
        settings.setHiddenToolbarTools({"Eraser"});
        QVERIFY(overlay && overlay->isVisible());
        QTest::keyClick(overlay, Qt::Key_Escape);
        QCOMPARE(window.m_currentToolId, ToolId::Selection);
        QCOMPARE(window.m_toolManager->currentTool(), ToolId::Selection);
        QVERIFY(!window.m_annotationMode);
        QVERIFY(vm->activeTool() != int(ToolId::Eraser));
        QSignalSpy menus(vm, &ToolbarViewModelBase::suggestionsRequested);
        const auto request = [&] {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_F10, Qt::ShiftModifier);
            window.keyPressEvent(&key);
        };
        settings.setHiddenToolbarTools({"OCR", "QRCode"});
        request();
        QCOMPARE(menus.count(), 0);
        settings.setHiddenToolbarTools({"QRCode"});
        request();
        QCOMPARE(menus.count(), 1);
    }

    void testLiveTextContextMenuCopy() {
        REQUIRE_ISOLATED_QT_CLIPBOARD();
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        window.show();
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); },
            [](const QPixmap&, const OCRCallback& done) {
                done({true, "price", {}, {{"price", {0.1, 0.1, 0.4, 0.4}}}});
            }, {});
        window.initializeAnnotationComponents();
        window.createContextMenu();
        auto* action = window.m_contextMenu->findChild<QAction*>(QStringLiteral("pinMenuCopy"));
        QVERIFY(action);
        auto* toolbar = window.m_toolbar->viewModel();
        toolbar->setOCRAvailable(true);
        toolbar->handleButtonClicked(int(ToolId::LiveText));
        auto* overlay = window.findChild<LiveTextOverlay*>();
        QVERIFY(overlay && overlay->isVisible());
        QSignalSpy copies(toolbar, &ToolbarViewModelBase::liveTextCopyRequested);
        QApplication::clipboard()->setText(QStringLiteral("before"));
        action->trigger();
        QCOMPARE(copies.count(), 1);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("before"));
        QTest::keySequence(overlay, QKeySequence::SelectAll);
        action->trigger();
        QCOMPARE(copies.count(), 2);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("price"));
        QVERIFY(overlay->isVisible());
    }

    void testLiveTextHostKeysCopyAndExit() {
        REQUIRE_ISOLATED_QT_CLIPBOARD();
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        window.show();
        PinToolbarViewModel toolbar;
        toolbar.setOCRAvailable(true);
        QVERIFY(!window.m_recognition);
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); },
            [](const QPixmap&, const OCRCallback& done) {
                done({true, "price", {}, {{"price", {0.1, 0.1, 0.4, 0.4}}}});
            }, {});
        window.m_recognition->attach(&toolbar, [] { return true; });
        window.m_recognition->startLiveText();
        QPointer<LiveTextOverlay> overlay = window.findChild<LiveTextOverlay*>();
        QVERIFY(overlay && overlay->isVisible());
        QTest::mouseClick(overlay, Qt::LeftButton, {}, QPoint(overlay->width() * 3 / 10, overlay->height() * 3 / 10));
        QCOMPARE(overlay->selectedText(), QStringLiteral("price"));
        QApplication::clipboard()->setText(QStringLiteral("before"));

        // Keys addressed to the pin itself would copy the image or close
        // the pin. While text is selected they belong to the selection.
        QTest::keySequence(&window, QKeySequence::Copy);
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("price"));
        QVERIFY(window.isVisible());
        QVERIFY(overlay && overlay->isVisible());

        QTest::keyClick(&window, Qt::Key_Escape);
        QVERIFY(!overlay || !overlay->isVisible());
        QVERIFY(window.isVisible());
    }

    // #225: keyboard zoom and resets.
    void testKeyboardZoomAndReset() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        const qreal step = PinWindowSettingsManager::instance().loadZoomStep();
        QTest::keyClick(&window, Qt::Key_Equal, Qt::ControlModifier);
        QCOMPARE(window.zoomLevel(), 1.0 + step);
        QTest::keyClick(&window, Qt::Key_Minus, Qt::ControlModifier);
        QCOMPARE(window.zoomLevel(), 1.0);
        window.setZoomLevel(2.0);
        QTest::keyClick(&window, Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(window.zoomLevel(), 1.0);
    }
    void testOpacityReset() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        window.setOpacity(0.4);
        QTest::keyClick(&window, Qt::Key_BracketRight, Qt::ControlModifier);
        QCOMPARE(window.opacity(), 1.0);
        // Plain ] still steps up.
        window.setOpacity(0.4);
        QTest::keyClick(&window, Qt::Key_BracketRight);
        QVERIFY(window.opacity() > 0.4 && window.opacity() < 1.0);
    }
    // #268: with an annotation selected, Cmd/Ctrl+] brings it forward instead
    // of resetting opacity; without one it still resets opacity, and plain
    // ] / [ always step opacity.
    void testZOrderShortcutTakesPrecedenceWithSelection() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        if (!window.m_toolManager) {
            window.initializeAnnotationComponents();
        }
        window.enterAnnotationMode();
        AnnotationLayer* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(10, 10), QPoint(80, 80), Qt::red, 3));
        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(10, 80), QPoint(80, 10), Qt::blue, 3));
        const auto bottomId = layer->idAt(0);
        layer->setSelectedIndex(0);

        window.setOpacity(0.4);
        QTest::keyClick(&window, Qt::Key_BracketRight, Qt::ControlModifier);
        QCOMPARE(layer->idAt(1), bottomId);
        QCOMPARE(window.opacity(), 0.4);
        // Already in front: still consumed, so opacity is untouched.
        QTest::keyClick(&window, Qt::Key_BracketRight, Qt::ControlModifier);
        QCOMPARE(window.opacity(), 0.4);
        QTest::keyClick(&window, Qt::Key_BracketLeft, Qt::ControlModifier);
        QCOMPARE(layer->idAt(0), bottomId);

        // Plain ] keeps stepping opacity with a selection.
        QTest::keyClick(&window, Qt::Key_BracketRight);
        QVERIFY(window.opacity() > 0.4);

        layer->clearSelection();
        window.setOpacity(0.4);
        QTest::keyClick(&window, Qt::Key_BracketRight, Qt::ControlModifier);
        QCOMPARE(window.opacity(), 1.0);
        QCOMPARE(layer->idAt(0), bottomId);
    }
    void testArrangeMenuFollowsSelection() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        if (!window.m_toolManager) {
            window.initializeAnnotationComponents();
        }
        window.enterAnnotationMode();
        window.createContextMenu();
        AnnotationLayer* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(10, 10), QPoint(80, 80), Qt::red, 3));
        layer->addItem(std::make_unique<ArrowAnnotation>(QPoint(10, 80), QPoint(80, 10), Qt::blue, 3));

        window.refreshContextMenuState();
        QVERIFY(!window.m_arrangeMenu->menuAction()->isVisible());

        layer->setSelectedIndex(1);   // already in front
        window.refreshContextMenuState();
        QVERIFY(window.m_arrangeMenu->menuAction()->isVisible());
        QAction* forward = nullptr;
        QAction* toBack = nullptr;
        for (QAction* action : window.m_arrangeMenu->actions()) {
            const auto move = static_cast<AnnotationLayer::ZOrderMove>(action->data().toInt());
            if (move == AnnotationLayer::ZOrderMove::Forward) forward = action;
            if (move == AnnotationLayer::ZOrderMove::ToBack) toBack = action;
        }
        QVERIFY(forward && toBack);
        QVERIFY(!forward->isEnabled());
        QVERIFY(toBack->isEnabled());
        const auto frontId = layer->idAt(1);
        toBack->trigger();
        QCOMPARE(layer->idAt(0), frontId);
    }
    // Badges say which value they show, for every way the value changes.
    void testBadgeNamesValueForEverySource() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        window.createContextMenu();
        QAction* preset200 = nullptr;
        for (QAction* action : window.m_contextMenu->findChildren<QAction*>())
            if (action->text() == QStringLiteral("200%")) preset200 = action;
        QVERIFY(preset200);
        preset200->trigger();
        QCOMPARE(window.m_uiIndicators->zoomBadgeText(), QStringLiteral("Zoom 200%"));
        window.resetZoom();
        QCOMPARE(window.m_uiIndicators->zoomBadgeText(), QStringLiteral("Zoom 100%"));
        window.setOpacity(1.0);
        window.adjustOpacityByStep(-1);
        QCOMPARE(window.m_uiIndicators->opacityBadgeText(),
                 QStringLiteral("Opacity %1%").arg(qRound(window.opacity() * 100)));
        window.resetOpacity();
        QCOMPARE(window.m_uiIndicators->opacityBadgeText(), QStringLiteral("Opacity 100%"));
    }

    // #225: the pill says what it does, in words and for screen readers.
    void testClickThroughPillTextAndName() {
        if (!PlatformFeatures::instance().capabilities().supportsClickThrough) {
            QSKIP("Click-through is not supported on this platform");
        }
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        window.setClickThrough(true);
        auto* button = window.findChild<ClickThroughExitButton*>();
        QVERIFY(button);
        QVERIFY(button->text().contains(QStringLiteral("Turn off")));
        QVERIFY(!button->accessibleName().isEmpty());
        window.setClickThrough(false);
    }

    void testSourceResolutionExport_data() {
        QTest::addColumn<bool>("keepSource");
        QTest::addColumn<qreal>("zoom");
        for (const bool keep : {false, true}) {
            for (const qreal zoom : {0.3, 1.0, 1.5}) {
                QTest::addRow("%s-%d", keep ? "source" : "display", qRound(zoom * 100)) << keep << zoom;
            }
        }
    }

    void testSourceResolutionExport() {
        QFETCH(bool, keepSource);
        QFETCH(qreal, zoom);
        PinWindow window(createTestPixmap(400, 200), QPoint(), nullptr, false, false);
        window.setKeepsSourceResolution(keepSource);
        window.setZoomLevel(zoom);

        const QSize expected = keepSource ? QSize(400, 200) : window.size();
        QCOMPARE(window.getExportPixmapWithAnnotations().size(), expected);
        QCOMPARE(window.exportLogicalSize(), expected);

        window.rotateRight();
        const QSize rotated = keepSource ? QSize(200, 400) : window.size();
        QCOMPARE(window.getExportPixmapWithAnnotations().size(), rotated);
    }

    void testSourceResolutionExportScalesAnnotations() {
        PinWindow window(createTestPixmap(400, 200, Qt::white), QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.initializeAnnotationComponents();
        window.setKeepsSourceResolution(true);
        window.setZoomLevel(0.5);
        window.m_annotationLayer->addItem(std::make_unique<ShapeAnnotation>(
            QRect(50, 25, 50, 25), ShapeType::Rectangle, Qt::blue, 1, true));

        const QImage exported = window.getExportPixmapWithAnnotations().toImage();
        QCOMPARE(exported.size(), QSize(400, 200));
        // Displayed (50,25 50x25) at 50% covers source (100,50 100x50).
        QCOMPARE(exported.pixelColor(150, 75), QColor(Qt::blue));
        QCOMPARE(exported.pixelColor(75, 37), QColor(Qt::white));
        QCOMPARE(exported.pixelColor(230, 75), QColor(Qt::white));
    }

    void testSourceResolutionExportSurvivesCropAndUndo_data() {
        QTest::addColumn<bool>("cutOut");
        QTest::addColumn<QSize>("edited");
        QTest::newRow("crop") << false << QSize(200, 120);
        QTest::newRow("cut-out") << true << QSize(400, 140);
    }

    void testSourceResolutionExportSurvivesCropAndUndo() {
        QFETCH(bool, cutOut);
        QFETCH(QSize, edited);
        PinWindow window(createTestPixmap(400, 200), QPoint(), nullptr, false, false);
        window.setKeepsSourceResolution(true);
        if (cutOut) {
            // Cut Out works at 100% only.
            ImageStrip::Request request;
            request.axis = ImageStrip::Axis::Rows;
            request.operation = ImageStrip::Operation::Remove;
            request.start = 40;
            request.length = 60;
            QVERIFY(window.applyStrip(request));
            window.setZoomLevel(0.5);
        } else {
            window.setZoomLevel(0.5);
            window.applyCrop(QRect(20, 20, 100, 60));
        }
        QVERIFY(window.size() != edited);
        QCOMPARE(window.getExportPixmapWithAnnotations().size(), edited);

        window.undoCrop();
        QCOMPARE(window.getExportPixmapWithAnnotations().size(), QSize(400, 200));
        window.redoCrop();
        window.setZoomLevel(0.5);
        QCOMPARE(window.getExportPixmapWithAnnotations().size(), edited);
    }

    // A reduced file pin still has enough pixels for a high-DPI screen.
    void testReducedFilePinPaintsAtScreenDensity() {
        QImage stripes(400, 200, QImage::Format_RGB32);
        for (int y = 0; y < stripes.height(); ++y)
            for (int x = 0; x < stripes.width(); ++x)
                stripes.setPixelColor(x, y, x % 2 ? Qt::white : Qt::black);
        PinWindow window(QPixmap::fromImage(stripes), QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.setKeepsSourceResolution(true);
        window.setZoomLevel(0.5);

        QImage screen(stripes.size(), QImage::Format_ARGB32_Premultiplied);
        screen.setDevicePixelRatio(2.0);
        screen.fill(Qt::transparent);
        window.render(&screen);
        // Away from the border, every source column has its own screen column.
        for (int x = 190; x < 210; ++x)
            QCOMPARE(screen.pixelColor(x, 100), stripes.pixelColor(x, 100));
    }

    void testSourceResolutionExportScalesWatermark_data() {
        QTest::addColumn<qreal>("zoom");
        QTest::addColumn<bool>("stretch");
        QTest::addColumn<QRect>("expected");
        QTest::newRow("zoomed-out") << 0.25 << false << QRect(40, 40, 80, 80);
        QTest::newRow("zoomed-in") << 2.0 << false << QRect(5, 5, 10, 10);
        QTest::newRow("stretched") << 1.0 << true << QRect(5, 10, 10, 20);
        // At minimum zoom the pin is 50 by 25. The lower five rows are clipped.
        QTest::newRow("clipped") << 0.0625 << false << QRect(160, 160, 320, 240);
    }

    // The saved watermark covers the same part of the picture as on screen.
    void testSourceResolutionExportScalesWatermark() {
        QFETCH(qreal, zoom);
        QFETCH(bool, stretch);
        QFETCH(QRect, expected);
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("mark.png"));
        QImage mark(20, 20, QImage::Format_RGB32);
        mark.fill(Qt::blue);
        QVERIFY(mark.save(path));
        QPixmap source(800, 400);
        source.fill(Qt::white);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setKeepsSourceResolution(true);
        window.setZoomLevel(zoom);
        if (stretch) window.setFixedSize(2 * window.width(), window.height());
        window.m_watermarkSettings.enabled = true;
        window.m_watermarkSettings.imagePath = path;
        window.m_watermarkSettings.imageScale = 100;
        window.m_watermarkSettings.opacity = 1.0;
        window.m_watermarkSettings.margin = 10;
        window.m_watermarkSettings.position = WatermarkRenderer::TopLeft;

        const QImage exported = window.getExportPixmapWithAnnotations().toImage();
        QCOMPARE(exported.size(), QSize(800, 400));
        QCOMPARE(exported.pixelColor(expected.topLeft()), QColor(Qt::blue));
        QCOMPARE(exported.pixelColor(expected.bottomRight()), QColor(Qt::blue));
        QCOMPARE(exported.pixelColor(expected.left() - 1, expected.center().y()), QColor(Qt::white));
        QCOMPARE(exported.pixelColor(expected.center().x(), expected.top() - 1), QColor(Qt::white));
        QCOMPARE(exported.pixelColor(expected.right() + 1, expected.center().y()), QColor(Qt::white));
        if (expected.bottom() + 1 < exported.height())
            QCOMPARE(exported.pixelColor(expected.center().x(), expected.bottom() + 1), QColor(Qt::white));
    }

    // The logo's own pixels reach the file; they are not reduced to the pin first.
    void testSourceResolutionExportKeepsWatermarkDetail() {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("mark.png"));
        QImage mark(200, 200, QImage::Format_RGB32);
        for (int y = 0; y < mark.height(); ++y)
            for (int x = 0; x < mark.width(); ++x)
                mark.setPixelColor(x, y, x % 4 < 2 ? Qt::blue : Qt::white);
        QVERIFY(mark.save(path));
        PinWindow window(createTestPixmap(1000, 500, Qt::red), QPoint(), nullptr, false, false);
        window.setKeepsSourceResolution(true);
        window.setZoomLevel(0.2);
        window.m_watermarkSettings.enabled = true;
        window.m_watermarkSettings.imagePath = path;
        window.m_watermarkSettings.imageScale = 20;
        window.m_watermarkSettings.opacity = 1.0;
        window.m_watermarkSettings.margin = 10;
        window.m_watermarkSettings.position = WatermarkRenderer::TopLeft;

        // 40 by 40 on the pin is 200 by 200 in the file, the logo's own size.
        const QImage exported = window.getExportPixmapWithAnnotations().toImage();
        QCOMPARE(exported.size(), QSize(1000, 500));
        for (int x = 100; x < 120; ++x)
            QCOMPARE(exported.pixelColor(50 + x, 150), mark.pixelColor(x, 100));
    }

    // #238: a frameless pin has no title, so VoiceOver read an unnamed dialog.
    // #253: every pin had the same name; the size tells them apart.
    void testPinWindowHasAccessibleName() {
        PinWindow window(createTestPixmap(200, 150), QPoint(), nullptr, false, false);
        QVERIFY2(window.windowTitle().startsWith(QStringLiteral("Pinned image, ")),
                 qPrintable(window.windowTitle()));
        QVERIFY2(window.windowTitle().contains(QStringLiteral("200 \u00D7 150")),
                 qPrintable(window.windowTitle()));
        QCOMPARE(window.accessibleName(), window.windowTitle());

        PinWindow other(createTestPixmap(320, 240), QPoint(), nullptr, false, false);
        QVERIFY(other.windowTitle().contains(QStringLiteral("320 \u00D7 240")));
        QVERIFY(other.accessibleName() != window.accessibleName());
    }

    void testClickThroughExitAfterShowAllPins() {
        if (!PlatformFeatures::instance().capabilities().supportsClickThrough) {
            QSKIP("Click-through is not supported on this platform");
        }
        PinWindowManager manager;
        auto* window = manager.createPinWindow(createTestPixmap(200, 150), QPoint(100, 100));
        window->setClickThrough(true);
        auto* button = window->findChild<ClickThroughExitButton*>();
        QVERIFY(button);
        QVERIFY(button->isVisible());
        manager.setAllPinsVisible(false);
        QVERIFY(window->isClickThrough());
        QVERIFY(!button->isVisible());
        manager.setAllPinsVisible(true);
        QVERIFY(window->isClickThrough());
        QVERIFY(button->isVisible());
        QTest::mouseClick(button, Qt::LeftButton);
        QVERIFY(!window->isClickThrough());
        QVERIFY(!button->isVisible());
    }

    void testClickThroughIndicatorRestoredAfterHide() {
        QWidget target;
        target.setGeometry(100, 100, 300, 200);
        UIIndicators indicators(&target);
        target.show();
        indicators.showClickThroughIndicator(true);
        auto* button = target.findChild<ClickThroughExitButton*>();
        QVERIFY(button);
        QVERIFY(button->isVisible());
        QSignalSpy exitSpy(&indicators, &UIIndicators::exitClickThroughRequested);
        for (int cycle = 0; cycle < 2; ++cycle) {
            target.hide();
            QVERIFY(!button->isVisible());
            target.move(150 + cycle * 20, 150);
            target.resize(350 + cycle * 20, 250);
            target.show();
            QVERIFY(button->isVisible());
            QCOMPARE(button->pos(), QPoint(target.x() + target.width() - button->width() - 16,
                                           target.y() + 16));
            QVERIFY(button->findChild<QTimer*>()->isActive());
        }
        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(exitSpy.count(), 1);
    }

    void testClickThroughIndicatorDisabledWhileHidden() {
        QWidget target;
        UIIndicators indicators(&target);
        target.show();
        indicators.showClickThroughIndicator(true);
        auto* button = target.findChild<ClickThroughExitButton*>();
        QVERIFY(button);
        QVERIFY(button->isVisible());
        target.hide();
        indicators.showClickThroughIndicator(false);
        target.show();
        QVERIFY(!button->isVisible());
        QVERIFY(!button->findChild<QTimer*>()->isActive());
    }

    void testClickThroughIndicatorEnabledWhileHidden() {
        QWidget target;
        UIIndicators indicators(&target);
        indicators.showClickThroughIndicator(true);
        auto* button = target.findChild<ClickThroughExitButton*>();
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        target.show();
        QVERIFY(button->isVisible());
        indicators.showClickThroughIndicator(false);
        target.hide();
        target.show();
        QVERIFY(!button->isVisible());
    }

    void testSuggestionsReturnAfterLiveCapture() {
        PinWindow window(createTestPixmap(300, 200), QPoint(), nullptr, false, false);
        window.m_recognition = new RecognitionSession(&window, [] { return RecognitionSession::Key{}; },
            [&] { return window.exportPixmapForMerge(); }, {},
            [](const QPixmap& image, const QRDecodeCallback& done) {
                if (image.toImage().pixelColor(0, 0) == Qt::green)
                    done({true, "last frame", "QR_CODE"});
                else
                    done({});
            });
        window.show();
        window.showToolbar();
        auto* vm = window.m_toolbar->viewModel();
        window.m_isLiveMode = true;
        window.m_originalPixmap.fill(Qt::green);
        window.recognitionSourceChanged();
        QVERIFY(vm->suggestedTools().isEmpty());
        window.stopLiveCapture();
        QTRY_VERIFY(vm->suggestedTools().contains(int(ToolId::QRCode)));
    }

    void testNativeStopEndsLivePin_data() {
        QTest::addColumn<bool>("replaceEngine");
        QTest::newRow("active-engine") << false;
        QTest::newRow("stale-engine") << true;
    }

    void testNativeStopEndsLivePin() {
        PinWindow window(createTestPixmap(100, 80), QPoint(), nullptr, false, false);
        QFETCH(bool, replaceEngine);
        const auto startFixture = [&window]() {
            auto* capture = new PinFrameFixture(&window);
            window.m_captureEngine = capture;
            window.m_isLiveMode = true;
            window.m_captureTimer = new QTimer(&window);
            window.m_captureTimer->start(1000);
            window.m_liveIndicatorTimer = new QTimer(&window);
            window.m_liveIndicatorTimer->start(1000);
            window.connectLiveCaptureEngineSignals();
            return capture;
        };
        auto* capture = startFixture();
        capture->stoppedByUser();
        if (replaceEngine) {
            window.stopLiveCapture();
            capture = startFixture();
            QCoreApplication::sendPostedEvents(&window, QEvent::MetaCall);
            QVERIFY(window.isLiveMode());
            QCOMPARE(window.m_captureEngine, capture);
            capture->stoppedByUser();
        }
        QTRY_VERIFY(!window.isLiveMode());
        QVERIFY(!window.m_captureEngine);
        QVERIFY(!window.m_captureTimer);
        QVERIFY(!window.m_liveIndicatorTimer);
        QVERIFY(!window.isLivePaused());
    }

    void testHiddenLiveMosaicToolDefersSources_data() {
        QTest::addColumn<bool>("showToolbar");
        QTest::newRow("toolbar-reopen") << true;
        QTest::newRow("annotation-mode-entry") << false;
    }

    void testHiddenLiveMosaicToolDefersSources() {
        QFETCH(bool, showToolbar);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        QPixmap source(QSize(100, 80) * screen->devicePixelRatio());
        source.setDevicePixelRatio(screen->devicePixelRatio());
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), QSize(100, 80)), screen);
        window.setZoomLevel(2.0);
        window.rotateRight();
        window.flipHorizontal();
        window.showToolbar();
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Mosaic));
        QVERIFY(window.isAnnotationMode());
        auto* capture = new PinFrameFixture(&window);
        capture->frame = source.toImage();
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;

        window.hideToolbarPreservingToolState();
        QVERIFY(!window.isAnnotationMode());
        QCOMPARE(window.m_toolManager->currentTool(), ToolId::Mosaic);
        const auto frozenSource = window.m_sharedSourcePixmap;
        const auto revision = window.m_annotationLayer->revision();
        capture->frame.fill(Qt::blue);
        window.updateLiveFrame();
        QCOMPARE(window.m_displayPixmap.toImage().pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(window.m_sharedSourcePixmap.get(), frozenSource.get());
        QCOMPARE(window.m_annotationLayer->revision(), revision);

        if (showToolbar) window.showToolbar();
        else window.enterAnnotationMode();
        QVERIFY(window.isAnnotationMode());
        QCOMPARE(window.m_sharedSourcePixmap->deviceIndependentSize().toSize(), QSize(200, 160));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::blue));
        capture->frame.fill(Qt::green);
        window.updateLiveFrame();
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::green));
        window.stopLiveCapture();
    }

    void testLiveFramesDeferUnusedMosaicSources() {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        QPixmap source(QSize(100, 80) * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), QSize(100, 80)), screen);
        window.setZoomLevel(2.0);
        window.rotateRight();
        window.flipHorizontal();
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MarkerStroke>(
            QVector<QPointF>{QPointF(10, 10), QPointF(30, 10)}, QColor(Qt::black), 4));
        const auto originalSource = window.m_sharedSourcePixmap;
        const auto revision = window.m_annotationLayer->revision();
        auto* capture = new PinFrameFixture(&window);
        capture->frame = source.toImage();
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        for (const QColor& color : {QColor(Qt::green), QColor(Qt::blue)}) {
            capture->frame.fill(color);
            window.updateLiveFrame();
            QCOMPARE(window.m_displayPixmap.toImage().pixelColor(0, 0), color);
            QCOMPARE(window.m_sharedSourcePixmap.get(), originalSource.get());
            QCOMPARE(window.m_annotationLayer->revision(), revision);
        }
        window.pauseLiveCapture();
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::blue));
        window.resumeLiveCapture();
        capture->frame.fill(Qt::green);
        window.updateLiveFrame();
        // Selecting mosaic after deferred frames must use the latest pixels.
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Mosaic));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::green));
        const auto editingRevision = window.m_annotationLayer->revision();
        capture->frame.fill(Qt::yellow);
        window.updateLiveFrame();
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::yellow));
        QCOMPARE(window.m_annotationLayer->revision(), editingRevision);
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Selection));
        capture->frame.fill(Qt::blue);
        window.updateLiveFrame();
        window.stopLiveCapture();
        QCOMPARE(window.m_sharedSourcePixmap->deviceIndependentSize().toSize(), QSize(200, 160));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(0, 0), QColor(Qt::blue));
    }

    void firstLiveMosaicAfterStretch()
    {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(200, 0, 1, size.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.resetZoom();
        window.setFixedSize(2 * size.width(), size.height());
        window.m_pendingHighQualityUpdate = true;
        window.onResizeFinished();
        window.showToolbar();
        window.handleToolbarToolSelected(static_cast<int>(ToolId::Mosaic));
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.size(), size);

        auto* tools = window.m_toolManager;
        tools->handleMousePress(QPoint(200, 60));
        tools->handleMouseMove(QPoint(200, 100));
        QPixmap preview = window.getExportPixmap();
        const QPoint sample = QPoint(200, 80) * dpr;
        const auto original = preview.toImage().pixel(sample);
        {
            QPainter painter(&preview);
            tools->drawCurrentPreview(painter);
        }
        QVERIFY(preview.toImage().pixel(sample) != original);
        tools->handleMouseRelease(QPoint(200, 100));
        QCOMPARE(window.m_annotationLayer->itemCount(), size_t(1));
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage().pixel(sample),
                 preview.toImage().pixel(sample));
        window.stopLiveCapture();
    }

    void testLiveMosaicsUseCurrentUnrotatedFrame_data() {
        QTest::addColumn<qreal>("zoom");
        QTest::addColumn<bool>("rectangle");
        for (qreal zoom : {1.0, 2.0}) {
            for (bool rectangle : {false, true}) {
                QTest::addRow("zoom-%.1f-rect-%d", zoom, rectangle) << zoom << rectangle;
            }
        }
    }

    void liveFrameRestoresStripRedactions()
    {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        const QRect before(8, 8, 24, 24);
        const QRect after(200, 164, 48, 40);
        for (const auto& rect : {before, after})
            window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
                rect, window.m_sharedSourcePixmap, 12, MosaicBlurType::Pixelate));
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(64 * dpr), qRound(48 * dpr)}));
        QVERIFY(window.applyStrip({Axis::Columns, Operation::Insert, qRound(80 * dpr), qRound(32 * dpr)}));
        window.handleToolbarUndo();
        window.handleToolbarRedo();
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        window.updateLiveFrame(); // No frame yet: keep the edited positions.
        const auto position = [&] { return window.m_annotationLayer->itemAt(1)->boundingRect().topLeft(); };
        QCOMPARE(position(), after.topLeft() + QPoint(32, -48));
        capture->frame = source.toImage();
        for (int x = 0; x < capture->frame.width(); ++x)
            for (int y = 0; y < capture->frame.height(); ++y)
                capture->frame.setPixelColor(x, y, x % 2 ? Qt::white : Qt::black);
        window.updateLiveFrame();
        QCOMPARE(position(), after.topLeft());
        QCOMPARE(window.m_annotationLayer->itemAt(0)->boundingRect().topLeft(), before.topLeft());
        const auto image = window.getExportPixmapWithAnnotations().toImage();
        const QPoint pixel = after.center() * dpr;
        QVERIFY(image.pixelColor(pixel) != capture->frame.pixelColor(pixel));
        window.updateLiveFrame();
        QCOMPARE(position(), after.topLeft());
        window.stopLiveCapture();
    }

    void liveFrameAfterHistoryChanges_data()
    {
        QTest::addColumn<QString>("edit");
        for (const auto* name : {"cutout-undo", "cutout-redo", "move-redo", "delete-redo", "rounded-crop"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void liveFrameAfterHistoryChanges()
    {
        QFETCH(QString, edit);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const bool rounded = edit == "rounded-crop";
        const QSize size(rounded ? 1504 : 320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        auto* layer = window.m_annotationLayer;
        const bool move = edit == "move-redo";
        const bool deletion = edit == "delete-redo";
        QRect expected(20, deletion ? 160 : 20, 40, 20);
        if (!move && !deletion) {
            const int left = rounded ? 752 : 50;
            if (rounded) window.setZoomLevel(0.1);
            QVERIFY(window.applyCropSourcePixels(QRect(qRound(left * dpr), 0,
                source.width() - qRound(left * dpr), source.height())));
            window.setZoomLevel(1.0);
            layer->addItem(std::make_unique<MosaicRectAnnotation>(expected, window.m_sharedSourcePixmap, 12));
            expected.translate(left, 0);
            if (!rounded) {
                window.flipHorizontal();
                QImage cutout = window.m_originalPixmap.toImage();
                cutout.fill(Qt::blue);
                QVERIFY(window.applyForegroundCutout(cutout));
                window.handleToolbarUndo();
                if (edit == "cutout-redo") window.handleToolbarRedo();
                window.flipHorizontal();
            }
        } else {
            if (move) {
                layer->addItem(std::make_unique<ShapeAnnotation>(expected, ShapeType::Rectangle, Qt::green, 2, true));
                expected = layer->itemAt(0)->boundingRect();
                layer->setSelectedIndex(0);
                QVERIFY(layer->translateSelectedItems(QPointF(0, 140), QStringLiteral("move")));
            } else {
                layer->addItem(std::make_unique<MosaicRectAnnotation>(expected, window.m_sharedSourcePixmap, 12));
                layer->setSelectedIndex(0);
                QVERIFY(layer->removeSelectedItem());
            }
            window.handleToolbarUndo();
            using namespace ImageStrip;
            QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(80 * dpr), qRound(40 * dpr)}));
            window.handleToolbarRedo();
            QCOMPARE(layer->itemCount(), deletion ? size_t(0) : size_t(1));
            if (move) QCOMPARE(layer->itemAt(0)->boundingRect(), expected.translated(0, 100));
        }
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage().convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < source.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(capture->frame.scanLine(y));
            for (int x = 0; x < source.width(); ++x)
                row[x] = x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
        }
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        if (move || deletion) window.handleToolbarUndo();
        QCOMPARE(layer->itemCount(), size_t(1));
        QCOMPARE(layer->itemAt(0)->boundingRect(), expected);
        const auto image = window.getExportPixmapWithAnnotations().toImage();
        const QPoint pixel = expected.center() * dpr;
        QVERIFY(image.pixelColor(pixel) != capture->frame.pixelColor(pixel));
        window.stopLiveCapture();
    }

    void liveFrameRestoresMosaicDeletedBeforeCut_data()
    {
        QTest::addColumn<int>("top");
        QTest::addColumn<QString>("edit");
        const QString cut = QStringLiteral("cut");
        QTest::newRow("above") << 40 << cut;
        QTest::newRow("removed-upper-half") << 85 << cut;
        QTest::newRow("removed-lower-half") << 105 << cut;
        QTest::newRow("below") << 145 << cut;
        QTest::newRow("two-cuts-after-redo") << 105 << QStringLiteral("repeat-cut");
        const QString zoomedCut = QStringLiteral("zoomed-cut");
        QTest::newRow("zoomed-above") << 40 << zoomedCut;
        QTest::newRow("zoomed-removed-upper-half") << 85 << zoomedCut;
        QTest::newRow("zoomed-removed-lower-half") << 105 << zoomedCut;
        QTest::newRow("zoomed-below") << 145 << zoomedCut;
        QTest::newRow("zoomed-ordinary-undo") << 105 << QStringLiteral("zoomed-undo");
        QTest::newRow("zoomed-crop") << 105 << QStringLiteral("zoomed-crop");
        QTest::newRow("zoomed-crop-and-cut") << 105 << QStringLiteral("zoomed-crop-cut");
    }

    void liveFrameRestoresMosaicDeletedBeforeCut()
    {
        QFETCH(int, top);
        QFETCH(QString, edit);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        auto* layer = window.m_annotationLayer;
        const QRect original(32, top, 40, 10);
        layer->addItem(std::make_unique<MosaicRectAnnotation>(original, window.m_sharedSourcePixmap, 12));
        layer->setSelectedIndex(0);
        QVERIFY(layer->removeSelectedItem());
        using namespace ImageStrip;
        // The hidden snapshot moves in display units at the zoom of the edit.
        const bool zoomed = edit.startsWith("zoomed");
        const qreal zoom = zoomed ? 2.0 : 1.0;
        if (zoomed) window.setZoomLevel(zoom);
        if (edit.startsWith("zoomed-crop"))
            window.applyCrop(QRect(16, 32, 560, 400));
        if (edit != "zoomed-crop")
            QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove,
                qRound(80 / zoom * dpr), qRound(40 / zoom * dpr)}));
        if (zoomed) window.setZoomLevel(1.0);
        if (edit == "zoomed-undo") {
            window.handleToolbarUndo();
            window.handleToolbarUndo();
            QCOMPARE(layer->itemCount(), size_t(1));
            QCOMPARE(layer->itemAt(0)->boundingRect(), original);
            return;
        }
        if (edit == "repeat-cut") {
            window.handleToolbarUndo();
            window.handleToolbarRedo();
            // Now at y=65, the same snapshot falls in the upper half of this cut.
            QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(60 * dpr), qRound(40 * dpr)}));
        }
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        window.handleToolbarUndo();
        QCOMPARE(layer->itemCount(), size_t(1));
        QCOMPARE(layer->itemAt(0)->boundingRect(), original);
        window.stopLiveCapture();
    }

    void liveFrameAfterRoundedStrip_data()
    {
        QTest::addColumn<bool>("columns");
        QTest::newRow("12-percent-columns") << true;
        QTest::newRow("21-percent-touching-seam") << false;
    }

    void liveFrameAfterRoundedStrip()
    {
        QFETCH(bool, columns);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        // Use the source pixel grid at DPR 1 independently of the test display.
        const QSize size(696, 240);
        QPixmap source(size);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(columns ? 0.12 : 0.21);
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({columns ? Axis::Columns : Axis::Rows, Operation::Remove,
            columns ? 58 : 96, columns ? 522 : 120}));
        window.setZoomLevel(1.0);
        auto* layer = window.m_annotationLayer;
        if (columns)
            layer->addItem(std::make_unique<MosaicRectAnnotation>(
                QRect(100, 60, 40, 40), window.m_sharedSourcePixmap, 12));
        else
            layer->addItem(std::make_unique<MosaicStroke>(
                QVector<QPoint>{{100, 80}, {140, 80}}, window.m_sharedSourcePixmap, 4, 12));
        const auto expected = layer->itemAt(0)->boundingRect().translated(columns ? 522 : 0, 0);
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        const qreal dpr = screen->devicePixelRatio();
        capture->frame = QImage(size * dpr, QImage::Format_RGB32);
        for (int y = 0; y < capture->frame.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(capture->frame.scanLine(y));
            for (int x = 0; x < capture->frame.width(); ++x)
                row[x] = x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0);
        }
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        QCOMPARE(layer->itemAt(0)->boundingRect(), expected);
        const auto output = window.getExportPixmapWithAnnotations().toImage();
        for (const int x : {101, 138}) {
            const QPoint pixel = QPoint(x + (columns ? 522 : 0), 80) * dpr;
            QVERIFY(output.pixelColor(pixel) != capture->frame.pixelColor(pixel));
        }
        window.stopLiveCapture();
    }

    void liveFrameDropsRedoDependentOnUndoneEdit_data()
    {
        QTest::addColumn<bool>("crop");
        QTest::newRow("strip") << false;
        QTest::newRow("zoomed-crop") << true;
    }

    void liveFrameDropsRedoDependentOnUndoneEdit()
    {
        QFETCH(bool, crop);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        auto* layer = window.m_annotationLayer;
        const auto addMask = [&](int y) {
            layer->addItem(std::make_unique<MosaicRectAnnotation>(
                QRect(40, y, 40, 20), window.m_sharedSourcePixmap, 12));
        };
        addMask(20);
        using namespace ImageStrip;
        if (crop) {
            window.applyCrop(QRect(0, 40, 320, 200));
            window.setZoomLevel(2.0);
        } else {
            QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(80 * dpr), qRound(40 * dpr)}));
        }
        addMask(120);
        window.handleToolbarUndo(); // mask on the edited canvas
        window.handleToolbarUndo(); // strip or crop
        window.handleToolbarUndo(); // independent mask
        QCOMPARE(layer->itemCount(), size_t(0));
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        window.handleToolbarRedo();
        QCOMPARE(layer->itemCount(), size_t(1));
        QCOMPARE(layer->itemAt(0)->boundingRect().top(), qRound(20 * window.zoomLevel()));
        QVERIFY(!window.canRedoCrop());
        QVERIFY(!layer->canRedo());
        window.stopLiveCapture();
    }

    void liveFrameWaitsForMosaicRelease_data()
    {
        QTest::addColumn<bool>("crossing");
        QTest::newRow("below") << false;
        QTest::newRow("crossing") << true;
    }

    void liveFrameWaitsForMosaicRelease()
    {
        QFETCH(bool, crossing);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(80 * dpr), qRound(40 * dpr)}));
        const auto imageKey = window.m_originalPixmap.cacheKey();
        auto* tools = window.m_toolManager;
        tools->setCurrentTool(ToolId::Mosaic);
        tools->setWidth(4);
        const int y = crossing ? 80 : 120;
        tools->handleMousePress(QPoint(40, y));
        QVERIFY(tools->isDrawing());
        window.setZoomLevel(2.0);
        QCOMPARE(window.zoomLevel(), 1.0);
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.m_originalPixmap.cacheKey(), imageKey);
        tools->handleMouseRelease(QPoint(80, y));
        auto* layer = window.m_annotationLayer;
        QCOMPARE(layer->itemCount(), size_t(1));
        const auto bounds = layer->itemAt(0)->boundingRect();
        window.updateLiveFrame();
        QCOMPARE(window.isLiveMode(), !crossing);
        if (crossing) QCOMPARE(window.m_originalPixmap.cacheKey(), imageKey);
        QCOMPARE(layer->itemAt(0)->boundingRect(), crossing ? bounds : bounds.translated(0, 40));
        window.stopLiveCapture();
    }

    void liveFrameWaitsForEditor_data()
    {
        QTest::addColumn<bool>("text");
        QTest::newRow("text") << true;
        QTest::newRow("drag") << false;
    }

    void liveFrameWaitsForEditor()
    {
        QFETCH(bool, text);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        QPixmap source(320, 240);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), source.size()), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, 80, 40}));
        auto* layer = window.m_annotationLayer;
        if (text) {
            window.m_textEditor->startEditing({40, 130}, window.rect());
            QVERIFY(window.m_textEditor->isEditing());
        } else {
            layer->addItem(std::make_unique<ShapeAnnotation>(
                QRect(40, 120, 30, 20), ShapeType::Rectangle, Qt::green, 2, true));
            QVERIFY(layer->beginGesture(layer->idAt(0)));
        }
        const auto key = window.m_originalPixmap.cacheKey();
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.m_originalPixmap.cacheKey(), key);
        if (text) window.m_textEditor->cancelEditing();
        else layer->cancelGesture();
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        QVERIFY(window.m_originalPixmap.cacheKey() != key);
        window.stopLiveCapture();
    }

    void liveFrameWaitsForArrowPress()
    {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        QPixmap source(320, 240);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), source.size()), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, 80, 40}));
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<ArrowAnnotation>(
            QPoint(40, 140), QPoint(180, 140), Qt::red, 3));
        layer->setSelectedIndex(0);
        QVERIFY(window.handleArrowAnnotationPress({180, 140}));
        QVERIFY(!layer->isAnyGestureActive());
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.height(), 200);
        QVERIFY(window.handleArrowAnnotationMove({180, 141}));
        QVERIFY(window.handleArrowAnnotationRelease({180, 141}));
        window.updateLiveFrame();
        const auto* arrow = dynamic_cast<const ArrowAnnotation*>(layer->itemAt(0));
        QVERIFY(arrow);
        QCOMPARE(arrow->start(), QPoint(40, 180));
        QCOMPARE(arrow->end(), QPoint(180, 181));
        window.stopLiveCapture();
    }

    void liveFrameAfterCropAtRoundedZoom_data()
    {
        QTest::addColumn<bool>("redo");
        QTest::addColumn<bool>("erase");
        QTest::newRow("visible") << false << false;
        QTest::newRow("erase-after") << false << true;
        QTest::newRow("redo-after") << true << false;
        QTest::newRow("redo-then-erase") << true << true;
    }

    void liveFrameAfterCropAtRoundedZoom()
    {
        QFETCH(bool, redo);
        QFETCH(bool, erase);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QSize size(320, 237);
        QImage pattern(size, QImage::Format_RGB32);
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                pattern.setPixel(x, y, x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
        const QPixmap source = QPixmap::fromImage(pattern);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(0.9);
        auto* layer = window.m_annotationLayer;
        const auto stroke = [&](int y) {
            layer->addItem(std::make_unique<MosaicStroke>(
                QVector<QPoint>{{50, y}, {100, y}}, window.m_sharedSourcePixmap, 4, 12));
        };
        stroke(150);
        const auto before = layer->itemAt(0)->boundingRect();
        const auto masked = window.getExportPixmapWithAnnotations().toImage();
        const auto unmasked = window.getExportPixmap().toImage();
        if (redo) layer->undo();
        QVERIFY(window.applyCropSourcePixels(QRect(0, 94, 320, 143)));
        if (redo) layer->redo();
        // Use the projected center, since the conservative brush margin
        // grows when the rounded canvas places a stamp between pixels.
        const auto origin = [layer](int index) {
            return static_cast<const MosaicStroke*>(layer->itemAt(index))->exactOrigin();
        };
        const qreal croppedY = (150.0 * 237 / 213 - 94) * 129 / 143;
        QCOMPARE(origin(0), QPointF(50, croppedY));
        stroke(70);
        QVERIFY(window.applyCropSourcePixels(QRect(0, 10, 320, 133)));
        if (erase) {
            layer->setSelectedIndex(0);
            QVERIFY(layer->removeSelectedItem());
        }
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        if (erase) layer->undo();
        QCOMPARE(layer->itemAt(0)->boundingRect(), before);
        const qreal restoredY = (70.0 * 143 / 129 + 94) * 213 / 237;
        QCOMPARE(origin(1), QPointF(50, restoredY));
        if (screen->devicePixelRatio() == 1) {
            // Compare the first masked scanline, above the second stroke.
            const QImage output = window.getExportPixmapWithAnnotations().toImage();
            QCOMPARE(output.size(), masked.size());
            const QImage liveBackground = window.getExportPixmap().toImage();
            bool found = false;
            for (int y = 0; !found && y < masked.height(); ++y) {
                for (int x = 0; x < masked.width(); ++x) {
                    if (masked.pixel(x, y) == unmasked.pixel(x, y)) continue;
                    // Live sampling uses nearest-neighbour scaling, so the
                    // masked color may change but the edge must stay covered.
                    QVERIFY(output.pixel(x, y) != liveBackground.pixel(x, y));
                    found = true;
                    break;
                }
            }
            QVERIFY(found);
        }
        window.stopLiveCapture();
    }

    void liveFrameAfterResizedStrip_data()
    {
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("y");
        QTest::newRow("stretched-over-seam") << 400 << 160;
        QTest::newRow("stretched-below") << 250 << 200;
        QTest::newRow("plain-stretched") << 400 << 200;
        QTest::newRow("rounded-after-cut") << 0 << 148;
    }

    void liveFrameAfterResizedStrip()
    {
        QFETCH(int, height);
        QFETCH(int, y);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QSize size(320, 240);
        QImage pattern(size, QImage::Format_RGB32);
        for (int row = 0; row < size.height(); ++row)
            for (int x = 0; x < size.width(); ++x)
                pattern.setPixel(x, row, x % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
        const QPixmap source = QPixmap::fromImage(pattern);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        using namespace ImageStrip;
        const bool plain = height == 400 && y == 200;
        if (!plain)
            QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, height ? 80 : 147, height ? 40 : 44}));
        if (height) {
            window.setFixedSize(320, height);
            window.m_pendingHighQualityUpdate = true;
            window.onResizeFinished();
        } else window.setZoomLevel(0.9);
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{50, y}, {100, y}}, window.m_sharedSourcePixmap, 4, 12));
        const QRect before = layer->itemAt(0)->boundingRect();
        const auto key = window.m_originalPixmap.cacheKey();
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.isLiveMode(), !height);
        if (height) {
            QCOMPARE(window.m_originalPixmap.cacheKey(), key);
            QCOMPARE(layer->itemAt(0)->boundingRect(), before);
            const auto output = window.getExportPixmapWithAnnotations().toImage();
            QVERIFY(output.pixel(70, y) != window.getExportPixmap().toImage().pixel(70, y));
            if (!window.m_contextMenu) window.createContextMenu();
            QAction* smoothing = nullptr;
            for (auto* action : window.m_contextMenu->findChildren<QAction*>())
                if (action->text() == PinWindow::tr("Smoothing")) smoothing = action;
            QVERIFY(smoothing);
            smoothing->trigger();
            QCOMPARE(window.height(), height);
            smoothing->trigger();
            window.resetZoom();
            QCOMPARE(window.height(), height);
            capture = new PinFrameFixture(&window);
            window.m_captureEngine = capture;
            window.m_isLiveMode = true;
            capture->frame = source.toImage();
            window.updateLiveFrame();
            QVERIFY(!window.isLiveMode());
            QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), output);
            window.handleToolbarUndo();
            QCOMPARE(window.canUndoCrop(), !plain);
        } else {
            QCOMPARE(before.top(), 132);
            const auto* stroke = dynamic_cast<const MosaicStroke*>(layer->itemAt(0));
            QVERIFY(stroke);
            // The cut canvas rounded to 176 rows. Restore the 44 source rows
            // before mapping to the full 216-row display.
            QCOMPARE(stroke->exactOrigin().y(), (y * 196.0 / 176 + 44) * 216 / 240);
            QCOMPARE(stroke->points().first(), QPoint(50, y + 40));
            window.stopLiveCapture();
        }
    }

    void liveFrameAtUnchangedRoundedZoom()
    {
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QSize size(320, 236);
        QPixmap source(size);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(0.90);
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{50, 175}, {100, 175}}, window.m_sharedSourcePixmap, 4, 12));
        const QRect initial = layer->itemAt(0)->boundingRect();
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, 118, 59}));
        QCOMPARE(layer->itemAt(0)->boundingRect().top(), 106);
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QVERIFY(window.isLiveMode());
        QCOMPARE(layer->itemAt(0)->boundingRect(), initial);
        window.stopLiveCapture();
    }

    void liveFramePreflightsOnlyRetainedHistory_data()
    {
        QTest::addColumn<bool>("crossing");
        QTest::newRow("discarded-redo") << false;
        QTest::newRow("retained-mask-crosses") << true;
    }

    void liveFramePreflightsOnlyRetainedHistory()
    {
        QFETCH(bool, crossing);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QSize size(320, 240);
        QPixmap source(size);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.setZoomLevel(1.0);
        auto* layer = window.m_annotationLayer;
        const auto addMask = [&](int y) {
            layer->addItem(std::make_unique<MosaicRectAnnotation>(
                QRect(40, y, 40, 20), window.m_sharedSourcePixmap, 12));
        };
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, 80, 40}));
        if (crossing) addMask(70);
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, crossing ? 20 : 40, 40}));
        addMask(70);
        window.handleToolbarUndo();
        window.handleToolbarUndo();
        if (crossing) window.handleToolbarUndo();
        QCOMPARE(layer->itemCount(), size_t(0));
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        QCOMPARE(window.isLiveMode(), !crossing);
        if (crossing) {
            window.handleToolbarRedo();
            window.handleToolbarRedo();
            window.handleToolbarRedo();
            QCOMPARE(layer->itemCount(), size_t(2));
        } else {
            QVERIFY(!layer->canRedo());
            QVERIFY(!window.canRedoCrop());
            window.stopLiveCapture();
        }
    }

    void liveFrameAfterZoomedCut_data()
    {
        QTest::addColumn<bool>("crossing");
        QTest::addColumn<bool>("stroke");
        QTest::addColumn<QString>("restore");
        QTest::newRow("below") << false << false << QString();
        QTest::newRow("crossing") << true << false << QString();
        QTest::newRow("crossing-stroke") << true << true << QString();
        QTest::newRow("deleted-crossing") << true << false << QStringLiteral("undo");
        QTest::newRow("undone-crossing-stroke") << true << true << QStringLiteral("redo");
        QTest::newRow("deleted-below") << false << false << QStringLiteral("undo");
        QTest::newRow("undone-below") << false << false << QStringLiteral("redo");
    }

    void liveFrameAfterZoomedCut()
    {
        QFETCH(bool, crossing);
        QFETCH(bool, stroke);
        QFETCH(QString, restore);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        const QSize size(320, 240);
        QPixmap source(size * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), size), screen);
        window.showToolbar();
        window.applyCrop(QRect(8, 16, 304, 208));
        using namespace ImageStrip;
        QVERIFY(window.applyStrip({Axis::Rows, Operation::Remove, qRound(80 * dpr), qRound(40 * dpr)}));
        window.setZoomLevel(2.0);
        const QRect rect(32, crossing ? 150 : 180, 40, 20);
        if (stroke)
            window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
                QVector<QPoint>{rect.topLeft(), rect.bottomRight()}, window.m_sharedSourcePixmap, 4));
        else
            window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
                rect, window.m_sharedSourcePixmap, 12));
        const auto bounds = [&] { return window.m_annotationLayer->itemAt(0)->boundingRect(); };
        const QRect initial = bounds();
        auto* layer = window.m_annotationLayer;
        if (restore == "undo") {
            layer->setSelectedIndex(0);
            QVERIFY(layer->removeSelectedItem());
        } else if (restore == "redo") {
            layer->undo();
        }
        if (!restore.isEmpty()) QCOMPARE(layer->itemCount(), size_t(0));
        const auto key = window.m_originalPixmap.cacheKey();
        auto* capture = new PinFrameFixture(&window);
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        capture->frame = source.toImage();
        window.updateLiveFrame();
        if (restore == "undo") layer->undo();
        if (restore == "redo") layer->redo();
        QCOMPARE(layer->itemCount(), size_t(1));
        QCOMPARE(bounds(), crossing ? initial : initial.translated(16, 112));
        QCOMPARE(window.isLiveMode(), !crossing);
        if (crossing) {
            QCOMPARE(window.m_originalPixmap.cacheKey(), key);
        } else {
            window.stopLiveCapture();
        }
    }

    void testLiveMosaicsUseCurrentUnrotatedFrame() {
        QFETCH(qreal, zoom);
        QFETCH(bool, rectangle);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const qreal dpr = screen->devicePixelRatio();
        QPixmap source(QSize(100, 80) * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setSourceRegion(QRect(screen->geometry().topLeft(), QSize(100, 80)), screen);
        window.setZoomLevel(zoom);
        window.rotateRight();
        window.flipHorizontal();
        window.initializeAnnotationComponents();
        const QPoint sample(qRound(60 * zoom), qRound(40 * zoom));
        if (rectangle) {
            window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
                QRect(sample - QPoint(10, 10), QSize(30, 30)), window.m_sharedSourcePixmap, 12));
        } else {
            window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
                QVector<QPoint>{sample, sample + QPoint(2, 0)}, window.m_sharedSourcePixmap, 2));
        }
        auto* capture = new PinFrameFixture(&window);
        capture->frame = source.toImage();
        for (int y = 0; y < capture->frame.height(); ++y) {
            for (int x = 0; x < capture->frame.width(); ++x) {
                capture->frame.setPixelColor(x, y, x % 2 ? Qt::blue : Qt::green);
            }
        }
        window.m_captureEngine = capture;
        window.m_isLiveMode = true;
        window.updateLiveFrame();
        if (zoom == 1.0) {
            QCOMPARE(window.m_sharedSourcePixmap->cacheKey(), window.m_originalPixmap.cacheKey());
        }
        const QPixmap expected = window.m_originalPixmap.scaled(
            QSize(100, 80) * zoom * dpr, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        QCOMPARE(window.m_sharedSourcePixmap->toImage(), expected.toImage());
        QImage liveMask(expected.size(), QImage::Format_ARGB32_Premultiplied);
        liveMask.setDevicePixelRatio(dpr);
        liveMask.fill(Qt::transparent);
        { QPainter painter(&liveMask); window.m_annotationLayer->draw(painter); }
        const QColor livePixel = liveMask.pixelColor(sample * dpr);
        QCOMPARE(livePixel.alpha(), 255);
        QCOMPARE(livePixel.red(), 0); // The old source was red; the new frame is blue/green.
        QVERIFY(livePixel.green() + livePixel.blue() > 0);

        // Redo after unused live frames must refresh a history-owned mosaic.
        window.m_annotationLayer->undo();
        capture->frame.fill(Qt::yellow);
        window.updateLiveFrame();
        window.m_annotationLayer->redo();
        QImage rendered(expected.size(), QImage::Format_ARGB32_Premultiplied);
        rendered.setDevicePixelRatio(dpr);
        rendered.fill(Qt::transparent);
        { QPainter painter(&rendered); window.m_annotationLayer->draw(painter); }
        QCOMPARE(rendered.pixelColor(sample * dpr), QColor(Qt::yellow));
        window.stopLiveCapture();
    }

    void testInteractiveResizeDefersMosaicRefresh_data() {
        QTest::addColumn<bool>("transform");
        QTest::addColumn<bool>("expireDebounce");
        for (bool transform : {false, true}) {
            for (bool expireDebounce : {false, true}) {
                QTest::addRow("transform-%d-expired-%d", transform, expireDebounce)
                    << transform << expireDebounce;
            }
        }
    }

    void testInteractiveResizeDefersMosaicRefresh() {
        QFETCH(bool, transform);
        QFETCH(bool, expireDebounce);
        constexpr qreal dpr = 2.0;
        const QSize logicalSize(100, 80);
        QPixmap source(logicalSize * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        { QPainter painter(&source); painter.fillRect(50, 0, 50, 80, Qt::blue); }
        PinWindow window(source, QPoint(), nullptr, false, false);
        if (transform) { window.rotateRight(); window.flipHorizontal(); }
        window.initializeAnnotationComponents();
        const QPoint sample(65, 40);
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{sample, sample + QPoint(2, 0)}, window.m_sharedSourcePixmap, 2));
        const auto render = [&window]() {
            const auto& canvas = *window.m_sharedSourcePixmap;
            QImage image(canvas.size(), QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(canvas.devicePixelRatio());
            image.fill(Qt::transparent);
            QPainter painter(&image);
            window.m_annotationLayer->drawCached(
                painter, canvas.deviceIndependentSize().toSize(), canvas.devicePixelRatio());
            return image;
        };
        QCOMPARE(render().pixelColor(sample * dpr), QColor(Qt::blue));
        const auto originalSource = window.m_sharedSourcePixmap;
        const auto cachedEntries = window.m_annotationLayer->cacheStats().entryCount;
        QVERIFY(cachedEntries > 0);

        const QSize originalSize = window.size();
        const QPoint corner(originalSize.width() - 1, originalSize.height() - 1);
        const QPoint globalCorner = window.mapToGlobal(corner);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(corner), QPointF(globalCorner),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        window.mousePressEvent(&press);
        QVERIFY(window.m_isResizing);
        for (qreal scale : {1.5, 2.0}) {
            const QSize newSize = originalSize * scale;
            const QPoint delta(newSize.width() - originalSize.width(),
                               newSize.height() - originalSize.height());
            QMouseEvent move(QEvent::MouseMove, QPointF(corner + delta), QPointF(globalCorner + delta),
                             Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            window.mouseMoveEvent(&move);
            QCOMPARE(window.size(), newSize);
            QCOMPARE(window.m_sharedSourcePixmap.get(), originalSource.get());
            QCOMPARE(window.m_annotationLayer->cacheStats().entryCount, cachedEntries);
        }
        if (expireDebounce) {
            // The single-shot timer may fire while the pointer is held still.
            QTRY_VERIFY_WITH_TIMEOUT(!window.m_resizeFinishTimer->isActive(), 1000);
            QCOMPARE(window.m_sharedSourcePixmap.get(), originalSource.get());
            QVERIFY(window.m_pendingHighQualityUpdate);
        }
        const QPoint releasePos(window.width() - 1, window.height() - 1);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(releasePos),
                            QPointF(window.mapToGlobal(releasePos)), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        window.mouseReleaseEvent(&release);
        QVERIFY(!window.m_isResizing);
        QVERIFY(!window.m_resizeHandler->isResizing());
        QVERIFY(!window.m_pendingHighQualityUpdate);
        QVERIFY(!window.m_resizeFinishTimer->isActive());
        QVERIFY(window.m_sharedSourcePixmap != originalSource);
        QCOMPARE(window.m_sharedSourcePixmap->deviceIndependentSize().toSize(), logicalSize * 2);
        // The mask follows its blue source, including rotated and flipped pins.
        QCOMPARE(render().pixelColor(sample * 2 * dpr), QColor(Qt::blue));
    }

    void mosaicExportCoverage_data()
    {
        QTest::addColumn<qreal>("initialZoom");
        QTest::addColumn<qreal>("exportZoom");
        QTest::addColumn<bool>("rotate");
        QTest::addColumn<bool>("stroke");
        for (bool stroke : {true, false}) {
            const char* kind = stroke ? "stroke" : "legacy-rect";
            QTest::addRow("%s-normal", kind) << 1.0 << 1.0 << false << stroke;
            QTest::addRow("%s-rotated", kind) << 1.0 << 1.0 << true << stroke;
            QTest::addRow("%s-draw-at-2x", kind) << 2.0 << 2.0 << false << stroke;
            QTest::addRow("%s-zoom", kind) << 1.0 << 2.0 << false << stroke;
            QTest::addRow("%s-reset", kind) << 2.0 << 1.0 << false << stroke;
            QTest::addRow("%s-zoom-rotate", kind) << 1.0 << 2.0 << true << stroke;
        }
    }

    void mosaicExportCoverage()
    {
        QFETCH(qreal, initialZoom);
        QFETCH(qreal, exportZoom);
        QFETCH(bool, rotate);
        QFETCH(bool, stroke);
        const QSize canvas(320, 240);
        const QRect mask(112, 84, 48, 48);
        QPixmap source(canvas);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            for (int x = 0; x < canvas.width(); x += 4)
                painter.fillRect(x, 0, 2, canvas.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.setZoomLevel(initialZoom);
        window.initializeAnnotationComponents();
        if (stroke) {
            const QPoint start = mask.center() * initialZoom;
            window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
                QVector<QPoint>{start, start + QPoint(2, 0)}, window.m_sharedSourcePixmap,
                qRound(16 * initialZoom), 12, MosaicBlurType::Pixelate));
        } else {
            window.m_annotationLayer->addItem(std::make_unique<MosaicRectAnnotation>(
                QRect(mask.topLeft() * initialZoom, mask.size() * initialZoom),
                window.m_sharedSourcePixmap, 12, MosaicBlurType::Pixelate));
        }
        if (exportZoom != initialZoom) window.setZoomLevel(exportZoom);
        if (rotate) window.rotateRight();
        const auto result = window.getExportPixmapWithAnnotations().toImage();
        const QSize oriented = rotate ? canvas.transposed() : canvas;
        QCOMPARE(result.size(), oriented * exportZoom);
        // Locate the original stripes independently of the annotation transform.
        const QPoint center = mask.center();
        const QPoint target = rotate ? QPoint(canvas.height() - 1 - center.y(), center.x()) : center;
        const auto covered = [&](const QImage& image, qreal scale) {
            const QRect interior(target * scale - QPoint(4, 4), QSize(9, 9));
            if (!image.rect().contains(interior)) return false;
            for (int y = interior.top(); y <= interior.bottom(); ++y) {
                for (int x = interior.left(); x <= interior.right(); ++x) {
                    const int value = qRed(image.pixel(x, y));
                    if (value == 0 || value == 255) return false;
                }
            }
            return true;
        };
        const auto merged = window.exportPixmapForMerge().toImage();
        QCOMPARE(merged.size(), oriented);
        QVERIFY(covered(result, exportZoom));
        QVERIFY(covered(merged, 1.0));
        if (rotate || initialZoom != 1.0 || exportZoom != 1.0) return;

        // Drag the right edge. While the source cache is deferred, the visible
        // mask and the exported mask must both follow the horizontal stretch.
        const QPoint edge(canvas.width() - 1, canvas.height() / 2);
        const QPoint global = window.mapToGlobal(edge);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(edge), QPointF(global),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        window.mousePressEvent(&press);
        QVERIFY(window.m_isResizing);
        const QPoint delta(canvas.width(), 0);
        QMouseEvent move(QEvent::MouseMove, QPointF(edge + delta), QPointF(global + delta),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        window.mouseMoveEvent(&move);
        QCOMPARE(window.size(), QSize(640, 240));
        const auto verify = [&] {
            const QPoint stretched(center.x() * 2, center.y());
            QImage view(window.size(), QImage::Format_ARGB32_Premultiplied);
            view.fill(Qt::transparent);
            window.render(&view);
            for (const auto& image : {view, window.getExportPixmapWithAnnotations().toImage()}) {
                for (int x = stretched.x() - 4; x <= stretched.x() + 4; ++x) {
                    const int gray = image.pixelColor(x, stretched.y()).red();
                    QVERIFY(gray > 0 && gray < 255);
                }
            }
        };
        verify();
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(edge + delta), QPointF(global + delta),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        window.mouseReleaseEvent(&release);
        QVERIFY(!window.m_isResizing);
        verify();
    }

    void mosaicResizeReset()
    {
        QPixmap source(2000, 1012);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(800, 0, 20, source.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.resetZoom();
        window.initializeAnnotationComponents();
        const QRect original(400, 980, 100, 20);
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicRectAnnotation>(original, window.m_sharedSourcePixmap));
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{700, 990}, {900, 990}}, window.m_sharedSourcePixmap, 10, 12));
        // Commit the rounded canvas a corner drag produces at 5%.
        window.m_zoomLevel = 0.05;
        window.setFixedSize(100, 51);
        window.m_pendingHighQualityUpdate = true;
        window.onResizeFinished();
        if (!window.m_contextMenu) window.createContextMenu();
        QAction* smoothing = nullptr;
        for (auto* action : window.m_contextMenu->findChildren<QAction*>())
            if (action->text() == PinWindow::tr("Smoothing")) smoothing = action;
        QVERIFY(smoothing);
        for (int pass = 0; pass < 2; ++pass) {
            if (pass) smoothing->trigger();
            const auto merged = window.exportPixmapForMerge().toImage();
            QCOMPARE(merged.size(), source.size());
            QVERIFY(merged.pixel(810, 999) != qRgb(0, 0, 0));
        }
        window.resetZoom();
        QCOMPARE(window.size(), source.size());
        QCOMPARE(layer->itemAt(0)->boundingRect(), original);
    }

    void mosaicMergeAfterFractionalCrop()
    {
        QPixmap source(1200, 2000);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            painter.fillRect(600, 0, 20, source.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setZoomLevel(0.09);
        window.initializeAnnotationComponents();
        window.m_annotationLayer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{40, 120}, {70, 120}}, window.m_sharedSourcePixmap, 4, 12));
        QVERIFY(window.applyCropSourcePixels(QRect(0, 1006, 1200, 900)));
        // The last stamp ends at display row 124 - 90.54 = 33.46.
        // A whole-pixel shift loses the part below native row 366.
        const QImage merged = window.exportPixmapForMerge().toImage();
        QCOMPARE(merged.size(), QSize(1200, 900));
        QVERIFY(merged.pixel(610, 370) != qRgb(0, 0, 0));
        QCOMPARE(merged.pixel(610, 380), qRgb(0, 0, 0));
    }

    void mosaicFractionalCrop_data()
    {
        QTest::addColumn<int>("height");
        QTest::addColumn<qreal>("zoom");
        QTest::addColumn<int>("top");
        QTest::addColumn<QRect>("crop");
        QTest::newRow("fractional-offset") << 2000 << 0.09 << 1100 << QRect(0, 1006, 1200, 900);
        QTest::newRow("rounded-height") << 2004 << 0.10 << 1600 << QRect(0, 1503, 1200, 501);
    }

    void mosaicFractionalCrop()
    {
        QFETCH(int, height);
        QFETCH(qreal, zoom);
        QFETCH(int, top);
        QFETCH(QRect, crop);
        QPixmap source(1200, height);
        source.fill(Qt::white);
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.resetZoom();
        window.initializeAnnotationComponents();
        auto* layer = window.m_annotationLayer;
        const QRect original(400, top, 100, 40);
        layer->addItem(std::make_unique<MosaicRectAnnotation>(original, window.m_sharedSourcePixmap));
        window.setZoomLevel(zoom);
        QVERIFY(window.applyCropSourcePixels(crop));
        window.resetZoom();
        QCOMPARE(layer->itemAt(0)->boundingRect(), original.translated(-crop.topLeft()));
        window.handleToolbarUndo();
        QCOMPARE(layer->itemAt(0)->boundingRect(), original);
        window.handleToolbarRedo();
        QCOMPARE(layer->itemAt(0)->boundingRect(), original.translated(-crop.topLeft()));
    }

    void mosaicDiagonalCoverage_data()
    {
        QTest::addColumn<bool>("gaussian");
        QTest::newRow("pixelate") << false;
        QTest::newRow("gaussian") << true;
    }

    void mosaicDiagonalCoverage()
    {
        QFETCH(bool, gaussian);
        QPixmap source(200, 200);
        source.fill(Qt::white);
        {
            QPainter stripes(&source);
            for (int x = 0; x < source.width(); x += 5)
                stripes.fillRect(x, 0, 1, source.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.initializeAnnotationComponents();
        auto* layer = window.m_annotationLayer;
        layer->addItem(std::make_unique<MosaicStroke>(
            QVector<QPoint>{{100, 100}, {110, 110}}, window.m_sharedSourcePixmap, 10, 12,
            gaussian ? MosaicBlurType::Gaussian : MosaicBlurType::Pixelate));
        window.setZoomLevel(1.5);
        QImage actual(window.size(), QImage::Format_ARGB32_Premultiplied);
        actual.fill(Qt::transparent);
        QPainter painter(&actual);
        window.drawPinAnnotations(painter);
        painter.end();
        // The original squares start at 90, 95 and 100. Project their outer edges.
        const QRegion expected = QRegion(135, 135, 30, 30) + QRect(142, 142, 31, 31)
            + QRect(150, 150, 30, 30);
        const QImage background = window.getExportPixmap().toImage();
        const QImage output = window.getExportPixmapWithAnnotations().toImage();
        const QImage merged = window.exportPixmapForMerge().toImage();
        const QImage native = source.toImage();
        const QRegion original = QRegion(90, 90, 20, 20) + QRect(95, 95, 20, 20)
            + QRect(100, 100, 20, 20);
        QCOMPARE(output.size(), actual.size());
        QCOMPARE(merged.size(), native.size());
        for (int y = 0; y < actual.height(); ++y) {
            for (int x = 0; x < actual.width(); ++x) {
                const bool covered = expected.contains(QPoint(x, y));
                QCOMPARE(qAlpha(actual.pixel(x, y)), covered ? 255 : 0);
                QCOMPARE(output.pixel(x, y) != background.pixel(x, y), covered);
            }
        }
        for (int y = 0; y < merged.height(); ++y)
            for (int x = 0; x < merged.width(); ++x)
                QCOMPARE(merged.pixel(x, y) != native.pixel(x, y), original.contains(QPoint(x, y)));
    }

    void mosaicZoomHistory_data()
    {
        QTest::addColumn<qreal>("dpr");
        for (qreal dpr : {1.0, 1.25, 1.5, 2.0})
            QTest::addRow("dpr-%.2f", dpr) << dpr;
    }

    void mosaicZoomHistory()
    {
        QFETCH(qreal, dpr);
        const QSize canvas(320, 240);
        QPixmap source(canvas * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::white);
        {
            QPainter painter(&source);
            for (int x = 0; x < canvas.width(); x += 4)
                painter.fillRect(x, 0, 2, canvas.height(), Qt::black);
        }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.m_watermarkSettings.enabled = false;
        window.initializeAnnotationComponents();
        auto* layer = window.m_annotationLayer;
        const QRect rect(81, 65, 40, 32);
        const QVector<QPoint> points{{181, 121}, {201, 141}};
        layer->addItem(std::make_unique<MosaicRectAnnotation>(rect, window.m_sharedSourcePixmap));
        layer->addItem(std::make_unique<MosaicStroke>(points, window.m_sharedSourcePixmap, 9));
        const auto original = window.getExportPixmapWithAnnotations().toImage();
        window.setZoomLevel(1.25);
        const auto* projected = dynamic_cast<const MosaicRectAnnotation*>(layer->itemAt(0));
        QVERIFY(projected);
        QCOMPARE(projected->rect(), QRectF(QPointF(rect.topLeft()) * 1.25,
                                           QSizeF(rect.size()) * 1.25).toAlignedRect());
        const auto* projectedLine = dynamic_cast<const MosaicStroke*>(layer->itemAt(1));
        QVERIFY(projectedLine);
        QVERIFY(projectedLine->width() >= 9 * 1.25);
        window.resetZoom();
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), original);
        const auto check = [&](qreal zoom, QPoint offset) {
            QCOMPARE(layer->itemCount(), size_t(2));
            const auto* box = dynamic_cast<const MosaicRectAnnotation*>(layer->itemAt(0));
            const auto* line = dynamic_cast<const MosaicStroke*>(layer->itemAt(1));
            QVERIFY(box && line);
            QCOMPARE(box->rect(), QRect((rect.topLeft() - offset) * zoom, rect.size() * zoom));
            QCOMPARE(line->points().first(), (points.first() - offset) * zoom);
            QCOMPARE(line->points().last(), (points.last() - offset) * zoom);
            QCOMPARE(line->width(), qRound(9 * zoom));
        };
        window.handleToolbarUndo();
        QCOMPARE(layer->itemCount(), size_t(1));
        window.setZoomLevel(2.0);
        window.handleToolbarRedo();
        check(2.0, {});
        const QRect crop(32, 24, 240, 176);
        window.applyCrop(QRect(crop.topLeft() * 2, crop.size() * 2));
        QCOMPARE(window.size(), crop.size() * 2);
        window.setZoomLevel(1.0);
        check(1.0, crop.topLeft());
        window.handleToolbarUndo();
        check(1.0, {});
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), original);
        window.setZoomLevel(0.75);
        window.handleToolbarRedo();
        window.setZoomLevel(2.0);
        check(2.0, crop.topLeft());
        window.handleToolbarUndo();
        for (qreal zoom : {0.35, 1.15, 0.65, 2.25, 1.0})
            window.setZoomLevel(zoom);
        check(1.0, {});
        QCOMPARE(window.getExportPixmapWithAnnotations().toImage(), original);
    }

    void testManualMosaicSamplesZoomedCanvas_data() {
        QTest::addColumn<qreal>("zoom");
        QTest::addColumn<qreal>("dpr");
        QTest::addColumn<bool>("transform");
        for (qreal zoom : {0.5, 2.0}) {
            for (qreal dpr : {1.0, 2.0}) {
                for (bool transform : {false, true}) {
                    QTest::newRow(qPrintable(QString("zoom%1-dpr%2-transform%3").arg(zoom).arg(dpr).arg(transform)))
                        << zoom << dpr << transform;
                }
            }
        }
    }

    void testManualMosaicSamplesZoomedCanvas() {
        QFETCH(qreal, zoom);
        QFETCH(qreal, dpr);
        QFETCH(bool, transform);
        QPixmap source(QSize(100, 80) * dpr);
        source.setDevicePixelRatio(dpr);
        source.fill(Qt::red);
        { QPainter painter(&source); painter.fillRect(50, 0, 50, 80, Qt::blue); }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setZoomLevel(zoom);
        if (transform) { window.rotateRight(); window.flipHorizontal(); }
        window.initializeAnnotationComponents();
        window.m_toolManager->setCurrentTool(ToolId::Mosaic);
        window.m_toolManager->setWidth(2);
        const QPoint start(qRound(76 * zoom), qRound(48 * zoom));
        const QPoint end = start + QPoint(2, 0);
        window.m_toolManager->handleMousePress(window.mapToOriginalCoords(window.mapFromOriginalCoords(start)));
        window.m_toolManager->handleMouseRelease(window.mapToOriginalCoords(window.mapFromOriginalCoords(end)));
        QCOMPARE(window.m_annotationLayer->itemCount(), size_t(1));
        QImage actual(QSize(100, 80) * zoom * dpr, QImage::Format_ARGB32);
        actual.setDevicePixelRatio(dpr);
        actual.fill(Qt::transparent);
        { QPainter painter(&actual); window.m_annotationLayer->draw(painter); }
        QCOMPARE(actual.pixelColor(start * dpr), QColor(Qt::blue));

        // A subsequent zoom must also refresh strokes held by undo history.
        window.m_annotationLayer->undo();
        window.setZoomLevel(2.0);
        window.m_annotationLayer->redo();
        QCOMPARE(window.m_sharedSourcePixmap->deviceIndependentSize().toSize(), QSize(200, 160));
        QImage replayed(QSize(200, 160) * dpr, QImage::Format_ARGB32);
        replayed.setDevicePixelRatio(dpr);
        replayed.fill(Qt::transparent);
        { QPainter painter(&replayed); window.m_annotationLayer->draw(painter); }
        QCOMPARE(replayed.pixelColor(start * (2.0 / zoom) * dpr), QColor(Qt::blue));
    }

    void testMosaicCanvasFollowsZoomedCrop() {
        QPixmap source(100, 80);
        source.fill(Qt::red);
        { QPainter painter(&source); painter.fillRect(50, 0, 50, 80, Qt::blue); }
        PinWindow window(source, QPoint(), nullptr, false, false);
        window.setZoomLevel(2.0);
        window.initializeAnnotationComponents();
        window.applyCrop(QRect(100, 0, 100, 160));
        QCOMPARE(window.m_sharedSourcePixmap->size(), QSize(100, 160));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(50, 80), QColor(Qt::blue));
        window.undoCrop();
        QCOMPARE(window.m_sharedSourcePixmap->size(), QSize(200, 160));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(50, 80), QColor(Qt::red));
        window.redoCrop();
        QCOMPARE(window.m_sharedSourcePixmap->size(), QSize(100, 160));
        QCOMPARE(window.m_sharedSourcePixmap->toImage().pixelColor(50, 80), QColor(Qt::blue));
    }

    void testInfoCopyTracksCurrentTransform() {
        REQUIRE_ISOLATED_QT_CLIPBOARD();
        PinWindow window(createTestPixmap(200, 160), QPoint(), nullptr, false, false);
        window.createContextMenu();
        const auto verifyInfo = [&] {
            window.refreshInfoMenu();
            const QList<QPair<QAction*, QString>> rows{
                {window.m_sizeInfoAction, window.currentDisplaySizeText()},
                {window.m_zoomInfoAction, QString("%1%").arg(qRound(window.zoomLevel() * 100))},
                {window.m_rotationInfoAction, QString::fromUtf8("%1°").arg(window.m_rotationAngle)},
                {window.m_opacityInfoAction, QString("%1%").arg(qRound(window.opacity() * 100))},
                {window.m_flipHorizontalInfoAction, window.m_flipHorizontal ? window.tr("Yes") : window.tr("No")},
                {window.m_flipVerticalInfoAction, window.m_flipVertical ? window.tr("Yes") : window.tr("No")}
            };
            for (const auto& row : rows) {
                QVERIFY(row.first);
                QVERIFY(row.first->text().endsWith(": " + row.second));
                QGuiApplication::clipboard()->setText(QStringLiteral("stale"));
                row.first->trigger();
                QCOMPARE(QGuiApplication::clipboard()->text(), row.second);
            }
        };
        verifyInfo();
        window.setZoomLevel(1.75);
        window.rotateRight();
        window.setOpacity(0.6);
        window.flipHorizontal();
        window.flipVertical();
        verifyInfo();
        window.applyCrop(QRect(10, 10, 60, 40));
        verifyInfo();
        window.setZoomLevel(0.75);
        window.rotateLeft();
        window.setOpacity(0.9);
        window.flipHorizontal();
        window.flipVertical();
        verifyInfo();
    }

    void initTestCase() {
        if (QGuiApplication::screens().isEmpty()) {
            QSKIP("No screens available for PinWindow tests in this environment.");
        }
    }

    // =========================================================================
    // Initial State Tests
    // =========================================================================

    void testInitialZoomLevel() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QCOMPARE(window.zoomLevel(), 1.0);
    }

    void testInitialOpacity() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QCOMPARE(window.opacity(), 1.0);
    }

    // =========================================================================
    // Zoom Tests
    // =========================================================================

    void testSetZoomLevel() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        window.setZoomLevel(2.0);
        QCOMPARE(window.zoomLevel(), 2.0);

        window.setZoomLevel(0.5);
        QCOMPARE(window.zoomLevel(), 0.5);
    }

    void testZoomLevelClamping() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        // Test lower bound (0.1)
        window.setZoomLevel(0.05);
        QCOMPARE(window.zoomLevel(), 0.1);

        // Test upper bound (5.0)
        window.setZoomLevel(10.0);
        QCOMPARE(window.zoomLevel(), 5.0);
    }

    void testZoomLevelBoundaryValues() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        // Exactly at boundaries
        window.setZoomLevel(0.1);
        QCOMPARE(window.zoomLevel(), 0.1);

        window.setZoomLevel(5.0);
        QCOMPARE(window.zoomLevel(), 5.0);
    }

    // =========================================================================
    // Opacity Tests
    // =========================================================================

    void testSetOpacity() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        window.setOpacity(0.5);
        QCOMPARE(window.opacity(), 0.5);

        window.setOpacity(0.8);
        QCOMPARE(window.opacity(), 0.8);
    }

    void testOpacityClamping() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        // Test lower bound (0.1)
        window.setOpacity(0.0);
        QCOMPARE(window.opacity(), 0.1);

        // Test upper bound (1.0)
        window.setOpacity(1.5);
        QCOMPARE(window.opacity(), 1.0);
    }

    void testOpacityBoundaryValues() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        window.setOpacity(0.1);
        QCOMPARE(window.opacity(), 0.1);

        window.setOpacity(1.0);
        QCOMPARE(window.opacity(), 1.0);
    }

    // =========================================================================
    // Rotation Tests
    // =========================================================================

    void testRotateRightThenLeft() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QSize originalSize = window.size();

        window.rotateRight();
        window.rotateLeft();

        // Should return to original size
        QCOMPARE(window.size(), originalSize);
    }

    void testRotateNonSquarePixmap() {
        // Non-square pixmap: width != height
        QPixmap pixmap = createTestPixmap(200, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QSize originalSize = window.size();

        window.rotateRight();
        QSize rotatedSize = window.size();

        // Width and height should swap (accounting for shadow margin)
        // Original: 200 + margins x 100 + margins
        // Rotated: 100 + margins x 200 + margins
        QVERIFY(rotatedSize.width() != originalSize.width() ||
                rotatedSize.height() != originalSize.height());
    }

    // =========================================================================
    // Flip Tests
    // =========================================================================

    void testFlipHorizontal() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QSize originalSize = window.size();

        window.flipHorizontal();
        QCOMPARE(window.size(), originalSize);

        // Double flip = original
        window.flipHorizontal();
        QCOMPARE(window.size(), originalSize);
    }

    void testFlipVertical() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QSize originalSize = window.size();

        window.flipVertical();
        QCOMPARE(window.size(), originalSize);

        // Double flip = original
        window.flipVertical();
        QCOMPARE(window.size(), originalSize);
    }

    void testCombinedFlips() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QSize originalSize = window.size();

        window.flipHorizontal();
        window.flipVertical();

        // Size should remain the same
        QCOMPARE(window.size(), originalSize);

        // Flip both back
        window.flipHorizontal();
        window.flipVertical();
        QCOMPARE(window.size(), originalSize);
    }

    // =========================================================================
    // Combined Transform Tests
    // =========================================================================

    void testRotateAndZoom() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        window.setZoomLevel(2.0);
        window.rotateRight();

        QCOMPARE(window.zoomLevel(), 2.0);
    }

    void testTransformSequence() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        // Complex sequence of transforms
        window.setZoomLevel(1.5);
        window.rotateRight();
        window.flipHorizontal();
        window.setOpacity(0.7);
        window.rotateRight();
        window.flipVertical();
        window.setZoomLevel(0.8);

        // Verify state
        QCOMPARE(window.zoomLevel(), 0.8);
        QCOMPARE(window.opacity(), 0.7);
    }

    // =========================================================================
    // Watermark Tests
    // =========================================================================

    // =========================================================================
    // Click-Through Tests
    // =========================================================================

    void testInitialClickThrough() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        QCOMPARE(window.isClickThrough(), false);
    }

    void testSetClickThrough() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow window(pixmap, QPoint(0, 0));

        window.setClickThrough(true);
        QCOMPARE(window.isClickThrough(),
                 PlatformFeatures::instance().capabilities().supportsClickThrough);

        window.setClickThrough(false);
        QCOMPARE(window.isClickThrough(), false);
    }

    // =========================================================================
    // Signal Tests
    // =========================================================================

    void testClosedSignal() {
        QPixmap pixmap = createTestPixmap(100, 100);
        PinWindow *window = new PinWindow(pixmap, QPoint(0, 0));

        QSignalSpy spy(window, &PinWindow::closed);
        QVERIFY(spy.isValid());

        window->close();

        QCOMPARE(spy.count(), 1);
        QList<QVariant> arguments = spy.takeFirst();
        QCOMPARE(arguments.at(0).value<PinWindow*>(), window);
    }
};

QTEST_MAIN(TestPinWindowTransform)
#include "tst_Transform.moc"
