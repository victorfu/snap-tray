#include "PinWindow.h"
#include <QSet>
#include <QColorSpace>
#include <QScopeGuard>
#include <utility>
#include "pinwindow/PinHoverBar.h"
#include "sync/DeviceSyncController.h"
#include "qml/PinHoverBarViewModel.h"
#include "qml/ToolbarTooltipController.h"
#include "ui/DesignSystem.h"
#include "annotation/AnnotationContext.h"
#include "annotation/AnnotationStyleEditor.h"
#include "annotation/AnnotationSelectionController.h"
#include "annotation/ColorPickOverlay.h"
#include "annotations/AnnotationZOrderCommands.h"
#include "annotations/AnnotationStyle.h"
#include "PinWindowManager.h"
#include "OCRManager.h"
#include "detection/RecognitionSession.h"
#include "QRCodeManager.h"
#include "qml/QRCodeResultViewModel.h"
#include "PlatformFeatures.h"
#include "ImageColorSpaceHelper.h"
#include "WatermarkRenderer.h"
#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorPlatformApplier.h"
#include "platform/WindowLevel.h"
#include "capture/ICaptureEngine.h"
#include "pinwindow/ResizeHandler.h"
#include "pinwindow/UIIndicators.h"
#include "pinwindow/RegionLayoutManager.h"
#include "pinwindow/RegionLayoutRenderer.h"
#include "pinwindow/PinMergeHelper.h"
#include "pinwindow/PinExportJob.h"
#include "pinwindow/ForegroundCutoutRunner.h"
#include "history/AnnotationSerializer.h"
#include "history/HistoryRecorder.h"
#include "history/HistoryStore.h"
#include "pinwindow/PinWindowPlacement.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlEmojiPickerPopup.h"
#include "qml/QmlWindowedToolbar.h"
#include "qml/QmlBeautifyPanel.h"
#include "qml/InlineBeautify.h"
#include "qml/PinToolbarViewModel.h"
#include "annotations/AnnotationLayer.h"
#include "annotations/EmojiStickerAnnotation.h"
#include "annotations/MosaicStroke.h"
#include "annotations/MosaicRectAnnotation.h"
#include "tools/ToolManager.h"
#include "tools/ToolRepaintHelper.h"
#include "tools/handlers/EmojiStickerToolHandler.h"
#include "tools/handlers/CropToolHandler.h"
#include "qml/ImageExportDialogController.h"
#include "tools/handlers/CutOutToolHandler.h"
#include "tools/handlers/MeasureToolHandler.h"
#include "pinwindow/ImageStripTransform.h"
#include "settings/AnnotationSettingsManager.h"
#include "settings/FileSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "tools/ToolRegistry.h"
#include "settings/BeautifySettingsManager.h"
#include "beautify/BeautifyRenderer.h"
#include "settings/OCRSettingsManager.h"
#include "qml/QmlToast.h"
#include "qml/QmlDialog.h"
#include "utils/FilenameTemplateEngine.h"
#include "utils/ImageSaveUtils.h"
#include "utils/NativeFileDialogUtils.h"
#include "pinwindow/PinClosePrompt.h"
#include <QScopedValueRollback>
#include <algorithm>
#include <QEventLoop>
#include "qml/OCRResultViewModel.h"
#include "InlineTextEditor.h"
#include "region/TextAnnotationEditor.h"
#include "region/RegionSettingsHelper.h"
#include "region/SelectionDimensionLabel.h"
#include "annotations/TextBoxAnnotation.h"
#include "TransformationGizmo.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/PolylineAnnotation.h"
#include "utils/CoordinateHelper.h"
#include "colorwidgets/ColorPickerDialogCompat.h"
#include "tools/ToolTraits.h"

using snaptray::colorwidgets::ColorPickerDialogCompat;



#include <QPainter>
#include <QCursor>
#include <QImage>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QMoveEvent>
#include <QMenu>
#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QScreen>
#include <QtMath>
#include <QDateTime>
#include <QHelpEvent>
#include <QTextEdit>
#include <QLabel>
#include <QTimer>
#include "platform/WindowDragPolicy.h"
#include <QPointer>
#include <QTransform>
#include <QFontMetrics>
#include <QDebug>
#include <QActionGroup>
#include <QDesktopServices>
#include <QUrl>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <limits>

namespace {
    // Full opacity constant for pixel alpha check
    constexpr int kPixelFullOpacity = 255;
    constexpr qreal kTransformEpsilon = 1e-6;
    constexpr qreal kMergeTargetWidthRatio = 0.9;
    constexpr int kMergeMinRowWidth = 320;
    constexpr int kToolPreviewRepaintMargin = 30;
    constexpr int kAnnotationInteractionVisualMargin = 52;

    qreal normalizeAngleDelta(qreal deltaDegrees)
    {
        while (deltaDegrees > 180.0) {
            deltaDegrees -= 360.0;
        }
        while (deltaDegrees < -180.0) {
            deltaDegrees += 360.0;
        }
        return deltaDegrees;
    }

    bool containsGlobalPoint(const QWidget* widget, const QPoint& globalPos)
    {
        return widget && widget->isVisible() && widget->frameGeometry().contains(globalPos);
    }

    CursorStyleSpec cursorSpecForWidget(const QWidget* widget)
    {
        return widget ? CursorStyleSpec::fromCursor(widget->cursor())
                      : CursorStyleSpec::fromShape(Qt::ArrowCursor);
    }

    struct TextCompensation
    {
        qreal rotation = 0.0;
        bool mirrorX = false;
        bool mirrorY = false;
    };

    QSize logicalSizeFromPixmap(const QPixmap& pixmap)
    {
        if (pixmap.isNull()) {
            return QSize();
        }
        qreal dpr = pixmap.devicePixelRatio();
        if (dpr <= 0.0) {
            dpr = 1.0;
        }
        return CoordinateHelper::toLogical(pixmap.size(), dpr);
    }

    QSize transformedLogicalSizeForRotation(const QSize& logicalSize, int rotationAngle)
    {
        const int normalizedRotation = ((rotationAngle % 360) + 360) % 360;
        if (normalizedRotation == 90 || normalizedRotation == 270) {
            return QSize(logicalSize.height(), logicalSize.width());
        }
        return logicalSize;
    }

    QSize regionBoundsSize(const QVector<LayoutRegion>& regions)
    {
        QRect bounds;
        for (const auto& region : regions) {
            bounds = bounds.isNull() ? region.rect : bounds.united(region.rect);
        }
        return bounds.isEmpty() ? QSize() : bounds.size();
    }

    QRectF fullSampleRectForPixmap(const QPixmap& pixmap)
    {
        return pixmap.isNull()
            ? QRectF()
            : QRectF(QPointF(0.0, 0.0),
                     QSizeF(static_cast<qreal>(pixmap.width()),
                            static_cast<qreal>(pixmap.height())));
    }

    QRect coveringRectForRectF(const QRectF& rect)
    {
        if (!rect.isValid() || rect.isEmpty()) {
            return QRect();
        }

        const int left = qFloor(rect.left());
        const int top = qFloor(rect.top());
        const int right = qCeil(rect.left() + rect.width()) - 1;
        const int bottom = qCeil(rect.top() + rect.height()) - 1;
        return QRect(QPoint(left, top), QPoint(right, bottom));
    }

    QRectF preciseSampleRectForLocalRegion(const QRect& localRegion, qreal dpr)
    {
        if (!localRegion.isValid() || localRegion.isEmpty()) {
            return QRectF();
        }

        const QRect coveringRect = CoordinateHelper::toPhysicalCoveringRect(localRegion, dpr);
        return QRectF(localRegion.x() * dpr - coveringRect.left(),
                      localRegion.y() * dpr - coveringRect.top(),
                      localRegion.width() * dpr,
                      localRegion.height() * dpr);
    }

    QString saveErrorDetail(const ImageSaveUtils::Error& error)
    {
        if (error.stage.isEmpty()) {
            return error.message.isEmpty() ? QStringLiteral("Unknown error") : error.message;
        }
        if (error.message.isEmpty()) {
            return error.stage;
        }
        return QStringLiteral("%1: %2").arg(error.stage, error.message);
    }

    // Optimized: Only copy 4 single-pixel regions instead of the entire image.
    // On high-DPI displays (e.g., 4K at 200% scaling), the original toImage()
    // would copy ~15MB of pixel data just to check 4 corner pixels.
    bool hasTransparentCornerPixels(const QPixmap& pixmap)
    {
        if (pixmap.isNull()) {
            return false;
        }

        int width = pixmap.width();
        int height = pixmap.height();
        if (width <= 0 || height <= 0) {
            return false;
        }

        const QPoint corners[] = {
            {0, 0},
            {width - 1, 0},
            {0, height - 1},
            {width - 1, height - 1}
        };

        for (const QPoint& corner : corners) {
            QImage cornerImg = pixmap.copy(corner.x(), corner.y(), 1, 1).toImage();
            if (cornerImg.isNull()) {
                continue;
            }
            if (qAlpha(cornerImg.pixel(0, 0)) < kPixelFullOpacity) {
                return true;
            }
        }
        return false;
    }

    QTransform buildOrientationLinearTransform(int rotationAngle, bool flipHorizontal, bool flipVertical)
    {
        QTransform transform;
        if (rotationAngle != 0) {
            transform.rotate(rotationAngle);
        }
        if (flipHorizontal || flipVertical) {
            transform.scale(flipHorizontal ? -1.0 : 1.0, flipVertical ? -1.0 : 1.0);
        }
        return transform;
    }

    QTransform buildPinWindowTransform(const QRectF& pixmapRect, int rotationAngle,
                                       bool flipHorizontal, bool flipVertical)
    {
        QSizeF annotationSize = pixmapRect.size();
        if (rotationAngle == 90 || rotationAngle == 270) {
            annotationSize.transpose();
        }

        QTransform transform = buildOrientationLinearTransform(
            rotationAngle, flipHorizontal, flipVertical);
        const QRectF annotationRect(QPointF(0.0, 0.0), annotationSize);
        const QRectF mappedBounds = transform.mapRect(annotationRect).normalized();

        // QPixmap::transformed() translates the linear result so its bounding
        // rectangle begins at (0, 0). Reproduce that exact translation for
        // annotations and inverse coordinate mapping. Deriving it from the
        // pre-rotation annotation bounds also handles 90/270 + flip correctly.
        transform.setMatrix(
            transform.m11(), transform.m12(), transform.m13(),
            transform.m21(), transform.m22(), transform.m23(),
            transform.dx() - mappedBounds.left(),
            transform.dy() - mappedBounds.top(),
            transform.m33());
        if (!qFuzzyIsNull(pixmapRect.left()) || !qFuzzyIsNull(pixmapRect.top())) {
            transform.setMatrix(
                transform.m11(), transform.m12(), transform.m13(),
                transform.m21(), transform.m22(), transform.m23(),
                transform.dx() + pixmapRect.left(),
                transform.dy() + pixmapRect.top(),
                transform.m33());
        }
        return transform;
    }

    QPointF layoutHandlePosition(const QRectF& rect, ResizeHandler::Edge edge)
    {
        switch (edge) {
            case ResizeHandler::Edge::TopLeft: return rect.topLeft();
            case ResizeHandler::Edge::Top: return QPointF(rect.center().x(), rect.top());
            case ResizeHandler::Edge::TopRight: return rect.topRight();
            case ResizeHandler::Edge::Right: return QPointF(rect.right(), rect.center().y());
            case ResizeHandler::Edge::BottomRight: return rect.bottomRight();
            case ResizeHandler::Edge::Bottom: return QPointF(rect.center().x(), rect.bottom());
            case ResizeHandler::Edge::BottomLeft: return rect.bottomLeft();
            case ResizeHandler::Edge::Left: return QPointF(rect.left(), rect.center().y());
            default: return {};
        }
    }

    QPoint renderedLayoutHandlePosition(const QRect& rect, ResizeHandler::Edge edge)
    {
        switch (edge) {
            case ResizeHandler::Edge::TopLeft: return rect.topLeft();
            case ResizeHandler::Edge::Top: return QPoint(rect.center().x(), rect.top());
            case ResizeHandler::Edge::TopRight: return rect.topRight();
            case ResizeHandler::Edge::Right: return QPoint(rect.right(), rect.center().y());
            case ResizeHandler::Edge::BottomRight: return rect.bottomRight();
            case ResizeHandler::Edge::Bottom: return QPoint(rect.center().x(), rect.bottom());
            case ResizeHandler::Edge::BottomLeft: return rect.bottomLeft();
            case ResizeHandler::Edge::Left: return QPoint(rect.left(), rect.center().y());
            default: return {};
        }
    }

    QPoint snappedLayoutHandlePosition(const QRectF& modelRect,
                                       ResizeHandler::Edge modelEdge,
                                       const QTransform& modelToView)
    {
        static constexpr ResizeHandler::Edge kVisualEdges[] = {
            ResizeHandler::Edge::TopLeft,
            ResizeHandler::Edge::Top,
            ResizeHandler::Edge::TopRight,
            ResizeHandler::Edge::Right,
            ResizeHandler::Edge::BottomRight,
            ResizeHandler::Edge::Bottom,
            ResizeHandler::Edge::BottomLeft,
            ResizeHandler::Edge::Left
        };
        const QRect viewRect = modelToView.mapRect(modelRect).toAlignedRect();
        const QPointF mappedModelHandle = modelToView.map(
            layoutHandlePosition(modelRect, modelEdge));
        QPoint closest;
        qreal closestDistanceSquared = (std::numeric_limits<qreal>::max)();
        for (const auto visualEdge : kVisualEdges) {
            const QPoint candidate = renderedLayoutHandlePosition(viewRect, visualEdge);
            const QPointF delta = QPointF(candidate) - mappedModelHandle;
            const qreal distanceSquared =
                delta.x() * delta.x() + delta.y() * delta.y();
            if (distanceSquared < closestDistanceSquared) {
                closestDistanceSquared = distanceSquared;
                closest = candidate;
            }
        }
        return closest;
    }

    CursorStyleSpec layoutResizeCursorSpec(ResizeHandler::Edge edge,
                                           const QTransform& modelToView)
    {
        QPointF modelDirection;
        switch (edge) {
            case ResizeHandler::Edge::Left: modelDirection = QPointF(-1.0, 0.0); break;
            case ResizeHandler::Edge::Right: modelDirection = QPointF(1.0, 0.0); break;
            case ResizeHandler::Edge::Top: modelDirection = QPointF(0.0, -1.0); break;
            case ResizeHandler::Edge::Bottom: modelDirection = QPointF(0.0, 1.0); break;
            case ResizeHandler::Edge::TopLeft: modelDirection = QPointF(-1.0, -1.0); break;
            case ResizeHandler::Edge::TopRight: modelDirection = QPointF(1.0, -1.0); break;
            case ResizeHandler::Edge::BottomRight: modelDirection = QPointF(1.0, 1.0); break;
            case ResizeHandler::Edge::BottomLeft: modelDirection = QPointF(-1.0, 1.0); break;
            default: return CursorStyleSpec::fromShape(Qt::ArrowCursor);
        }

        const QPointF origin = modelToView.map(QPointF());
        const QPointF mapped = modelToView.map(modelDirection) - origin;
        const bool corner = edge == ResizeHandler::Edge::TopLeft ||
            edge == ResizeHandler::Edge::TopRight ||
            edge == ResizeHandler::Edge::BottomRight ||
            edge == ResizeHandler::Edge::BottomLeft;
        if (corner) {
            return CursorStyleSpec::fromShape(
                mapped.x() * mapped.y() >= 0.0
                    ? Qt::SizeFDiagCursor
                    : Qt::SizeBDiagCursor);
        }
        return CursorStyleSpec::fromShape(
            qAbs(mapped.x()) >= qAbs(mapped.y())
                ? Qt::SizeHorCursor
                : Qt::SizeVerCursor);
    }

    bool sameLinearTransform(const QTransform& lhs, const QTransform& rhs)
    {
        return qAbs(lhs.m11() - rhs.m11()) <= kTransformEpsilon &&
               qAbs(lhs.m12() - rhs.m12()) <= kTransformEpsilon &&
               qAbs(lhs.m21() - rhs.m21()) <= kTransformEpsilon &&
               qAbs(lhs.m22() - rhs.m22()) <= kTransformEpsilon;
    }

    TextCompensation computeTextCompensation(int rotationAngle, bool flipHorizontal, bool flipVertical)
    {
        const QTransform windowOrientation = buildOrientationLinearTransform(rotationAngle, flipHorizontal, flipVertical);
        const QTransform target = windowOrientation.inverted();

        struct Candidate
        {
            qreal rotation;
            bool mirrorX;
            bool mirrorY;
        };

        static const Candidate kCandidates[] = {
            {0.0, false, false},
            {90.0, false, false},
            {180.0, false, false},
            {270.0, false, false},
            {0.0, true, false},
            {0.0, false, true},
            {90.0, true, false},
            {90.0, false, true},
            {180.0, true, false},
            {180.0, false, true},
            {270.0, true, false},
            {270.0, false, true},
            {0.0, true, true},
            {90.0, true, true},
            {180.0, true, true},
            {270.0, true, true}
        };

        bool found = false;
        int bestCost = (std::numeric_limits<int>::max)();
        TextCompensation best;

        for (const Candidate& candidate : kCandidates) {
            QTransform candidateTransform = buildOrientationLinearTransform(
                static_cast<int>(candidate.rotation), candidate.mirrorX, candidate.mirrorY);
            if (!sameLinearTransform(candidateTransform, target)) {
                continue;
            }

            const int flipCost = (candidate.mirrorX ? 1 : 0) + (candidate.mirrorY ? 1 : 0);
            const int rotationCost = (qFuzzyIsNull(candidate.rotation) ? 0 : 1);
            const int cost = flipCost * 10 + rotationCost;
            if (!found || cost < bestCost) {
                found = true;
                bestCost = cost;
                best.rotation = candidate.rotation;
                best.mirrorX = candidate.mirrorX;
                best.mirrorY = candidate.mirrorY;
            }
        }

        return found ? best : TextCompensation{};
    }

    bool isMosaic(const AnnotationItem& item)
    {
        return dynamic_cast<const MosaicStroke*>(&item) || dynamic_cast<const MosaicRectAnnotation*>(&item);
    }

    QPointF mosaicModelCenter(const AnnotationItem& item, QSizeF scale)
    {
        const auto* stroke = dynamic_cast<const MosaicStroke*>(&item);
        const QPointF center = stroke ? stroke->exactCenter()
                                      : static_cast<const MosaicRectAnnotation&>(item).exactCenter();
        // Round trips can put an exact boundary a few ulps into the gap.
        const auto snap = [](qreal value) {
            const qreal nearest = qRound(value);
            return qFuzzyCompare(value, nearest) ? nearest : value;
        };
        return {snap(center.x() / scale.width()), snap(center.y() / scale.height())};
    }

    // History stores mosaic shifts in source units and other tools in display units.
    QPointF displayShift(const AnnotationItem& item, QPointF shift, QSizeF mosaicScale)
    {
        if (!isMosaic(item)) return shift;
        return QPointF(shift.x() * mosaicScale.width(), shift.y() * mosaicScale.height());
    }

    QSizeF mosaicResizeScale(const SharedPixmap& source, const QSize& target)
    {
        const QSize previous = source ? source->deviceIndependentSize().toSize() : QSize();
        if (previous.isEmpty() || target.isEmpty()) return QSizeF(1, 1);
        return QSizeF(qreal(target.width()) / previous.width(), qreal(target.height()) / previous.height());
    }

    void refreshAllMosaicSources(AnnotationLayer* layer, const SharedPixmap& sourcePixmap, QSizeF scale)
    {
        if (!layer) {
            return;
        }

        layer->forEachOwnedItem([&sourcePixmap, scale](AnnotationItem* item) {
            if (auto* stroke = dynamic_cast<MosaicStroke*>(item))
                stroke->projectOntoSource(sourcePixmap, scale);
            else if (auto* rect = dynamic_cast<MosaicRectAnnotation*>(item))
                rect->setSourcePixmap(sourcePixmap, scale);
        });
    }

    // Crop endpoints can land on the logical right/bottom boundary (x == width / y == height)
    // after inverse-transform mapping. Clamp using an endpoint-inclusive box first, then
    // convert back to pixel-index bounds so edge-aligned crops keep their final row/column.
    QRect clampCropRectToImagePixels(const QRect& cropRect, const QSize& imageSize)
    {
        if (!imageSize.isValid() || imageSize.isEmpty() || cropRect.isEmpty()) {
            return QRect();
        }

        const QRect endpointBounds(
            QPoint(0, 0),
            QSize(imageSize.width() + 1, imageSize.height() + 1));
        QRect clamped = cropRect.intersected(endpointBounds);
        if (clamped.isEmpty()) {
            return QRect();
        }

        const int maxX = imageSize.width() - 1;
        const int maxY = imageSize.height() - 1;
        clamped.setLeft(qBound(0, clamped.left(), maxX));
        clamped.setTop(qBound(0, clamped.top(), maxY));
        clamped.setRight(qBound(0, clamped.right(), maxX));
        clamped.setBottom(qBound(0, clamped.bottom(), maxY));

        return clamped.isValid() ? clamped : QRect();
    }
}  // namespace

PinWindow::PinWindow(const QPixmap& screenshot,
                     const QPoint& position,
                     QWidget* parent,
                     bool persistHistorySnapshot,
                     bool showImmediately)
    : QWidget(parent)
    , m_originalPixmap(screenshot)
    , m_zoomLevel(1.0)
    , m_initialPosition(position)
    , m_isDragging(false)
    , m_contextMenu(nullptr)
    , m_isResizing(false)
    , m_rotationAngle(0)
    , m_flipHorizontal(false)
    , m_flipVertical(false)
    , m_ocrManager(nullptr)
    , m_ocrInProgress(false)
    , m_qrCodeManager(nullptr)
    , m_qrCodeInProgress(false)
    , m_opacity(PinWindowSettingsManager::instance().loadDefaultOpacity())
    , m_currentZoomAction(nullptr)
    , m_smoothing(true)
    , m_clickThrough(false)
{
    Q_UNUSED(persistHistorySnapshot);

    // Frameless, always on top
    // Note: Removed Qt::Tool flag as it causes the window to hide when app loses focus on macOS
    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint;
#ifdef Q_OS_LINUX
    flags |= Qt::X11BypassWindowManagerHint;
#endif
    setWindowFlags(flags);

#ifdef Q_OS_LINUX
    setFocusPolicy(Qt::StrongFocus);
#endif

    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TranslucentBackground);
#ifdef Q_OS_MACOS
    // Ensure the window stays visible even when app is not focused
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
#endif

    connect(qApp, &QGuiApplication::applicationStateChanged,
            this, &PinWindow::handleApplicationStateChanged);

    // Initial size matches screenshot (use logical size for HiDPI)
    m_uneditedImageKey = m_originalPixmap.cacheKey();
    m_savedEdits = editSnapshot();
    m_displayPixmap = m_originalPixmap;
    m_contentLogicalSize = logicalSizeFromPixmap(m_displayPixmap);
    updateAccessibleName();
    resetSourceSampleRect();
    QSize logicalSize = transformedContentLogicalSize();
    setFixedSize(logicalSize);

    // Cache the base corner radius so pin window chrome matches rounded captures.
    qreal baseDpr = m_originalPixmap.devicePixelRatio();
    if (baseDpr <= 0.0) {
        baseDpr = 1.0;
    }
    QSize baseLogicalSize = logicalSizeFromPixmap(m_originalPixmap);
    int maxRadius = qMin(baseLogicalSize.width(), baseLogicalSize.height()) / 2;
    m_baseCornerRadius = qMin(AnnotationSettingsManager::instance().loadCornerRadius(), maxRadius);
    if (m_baseCornerRadius > 0 && !hasTransparentCornerPixels(m_originalPixmap)) {
        m_baseCornerRadius = 0;
    }

    // Load watermark settings (used by context menu when created lazily)
    m_watermarkSettings = WatermarkSettingsManager::instance().load();

    // Context menu is now created lazily in contextMenuEvent() to improve initial performance

    // OCR manager is now created lazily in performOCR() to improve initial performance

    // Enable mouse tracking for resize cursor
    setMouseTracking(true);

    // Register immediately so drag/resize cursor states work before toolbar init.
    CursorManager::instance().registerWidget(this);
    CursorManager::instance().pushCursorForWidget(this, CursorContext::Tool, Qt::ArrowCursor);

    // Initialize components
    m_resizeHandler = new ResizeHandler(0, kMinPinSize, this);
    m_uiIndicators = new UIIndicators(this, this);
    m_toast = new SnapTray::QmlToast(this);
    m_exportRunner = std::make_unique<SnapTray::PinExportRunner>();
    connect(m_uiIndicators, &UIIndicators::exitClickThroughRequested,
        this, [this]() { setClickThrough(false); });

    if (showImmediately) {
        showPreparedWindow();
    }

    // Apply the configured opacity (100% by default).
    setWindowOpacity(m_opacity);

    // Initialize loading spinner for OCR
    m_loadingSpinner = new LoadingSpinnerRenderer(this);
    connect(m_loadingSpinner, &LoadingSpinnerRenderer::needsRepaint,
        this, [this]() { update(m_loadingSpinner->bounds(rect().center())); });

    // Initialize resize finish timer for high-quality update
    m_resizeFinishTimer = new QTimer(this);
    m_resizeFinishTimer->setSingleShot(true);
    connect(m_resizeFinishTimer, &QTimer::timeout, this, &PinWindow::onResizeFinished);

    if (const int interval = SnapTray::windowDragUpdateIntervalMs(); interval > 0) {
        m_dragMoveTimer = new QTimer(this);
        m_dragMoveTimer->setTimerType(Qt::PreciseTimer);
        m_dragMoveTimer->setInterval(interval);
        connect(m_dragMoveTimer, &QTimer::timeout, this, &PinWindow::applyPendingDragPosition);
    }

    if (PlatformFeatures::instance().capabilities().supportsClickThrough) {
        // Track cursor near edges for click-through resize.
        m_clickThroughHoverTimer = new QTimer(this);
        m_clickThroughHoverTimer->setInterval(50);
        connect(m_clickThroughHoverTimer, &QTimer::timeout,
                this, &PinWindow::updateClickThroughForCursor);
    }

}

PinWindow::~PinWindow()
{
    m_isDestructing = true;
    // Closing the child dialog during teardown must not re-enter layout
    // cancellation after the layout manager has already been destroyed.
    if (m_regionLayoutDialog) {
        disconnect(m_regionLayoutDialog, nullptr, this, nullptr);
    }

    // A save still being written when the pin closes is finished, not
    // abandoned, and still reported (#353).
    if (m_exportRunner) {
        m_exportRunner->finishNow();
    }
    // A background removal still running is dropped, not waited for (#363).
    if (m_cutoutRunner) {
        m_cutoutRunner->cancel();
    }

    // Clean up cursor state before destruction (ensures Drag context is cleared)
    CursorManager::instance().clearAllForWidget(this);

    // Stop live capture if active
    if (m_isLiveMode) {
        stopLiveCapture();
    }

    // Clean up floating windows (not parented to this window)
    if (m_toolbar) {
        m_toolbar->close();
        m_toolbar.reset();
    }
    if (m_subToolbar) {
        m_subToolbar->close();
        m_subToolbar.reset();
    }
    if (m_emojiPickerPopup) {
        m_emojiPickerPopup->close();
        delete m_emojiPickerPopup;
        m_emojiPickerPopup = nullptr;
    }
    if (m_colorPickerDialog) {
        m_colorPickerDialog->close();
        m_colorPickerDialog.reset();
    }
    if (m_beautifyPanel) {
        m_beautifyPanel->hide();
        m_beautifyPanel.reset();
    }
    m_shapeAnnotationEditor.reset();
    // InlineTextEditor, TextAnnotationEditor are QObjects parented to this
}

void PinWindow::setPinWindowManager(PinWindowManager* manager)
{
    m_pinWindowManager = manager;
}

QString PinWindow::stretchedMosaicBlocker() const
{
    if (!m_annotationLayer || size() == (transformedContentLogicalSize() * m_zoomLevel).expandedTo(QSize(1, 1)))
        return {};

    // Normalizing the background alone would expose the original pixels,
    // including after a subsequent undo, export or Live Update retry.
    bool masked = false;
    std::as_const(*m_annotationLayer).forEachOwnedItem([&](const AnnotationItem* item) {
        masked = masked || dynamic_cast<const MosaicStroke*>(item)
                        || dynamic_cast<const MosaicRectAnnotation*>(item);
    });
    return masked ? tr("Cannot change proportions. Mosaics in the image or its history would move.") : QString();
}

bool PinWindow::rejectStretchedMosaics()
{
    const auto reason = stretchedMosaicBlocker();
    if (reason.isEmpty()) return false;
    m_toast->showToast(SnapTray::QmlToast::Level::Error, reason);
    return true;
}

void PinWindow::setZoomLevel(qreal zoom)
{
    // Erased items belong to the tool until it commits or cancels the gesture.
    if (m_annotationLayer && m_annotationLayer->isHistoryLocked()) return;
    // An unfinished stroke still belongs to the tool, outside the layer's history.
    if (m_toolManager && m_toolManager->currentTool() == ToolId::Mosaic && m_toolManager->isDrawing())
        return;
    if (rejectStretchedMosaics()) return;
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_isArrowDragging || m_isPolylineDragging
                              || m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    // Annotation geometry uses the zoom that was active when layout mode
    // began. Without a general annotation scale transform, changing zoom in
    // the middle of the session would reinterpret every item at a new scale.
    if (isRegionLayoutMode()) {
        return;
    }

    const auto previousZoom = m_zoomLevel;
    m_zoomLevel = qBound(minimumPinWindowZoom(transformedContentLogicalSize()), zoom, 5.0);
    // Resampling annotations changes the image used for recognition.
    if (!qFuzzyCompare(previousZoom, m_zoomLevel) && m_annotationLayer && !m_annotationLayer->isEmpty())
        recognitionSourceChanged();
    if (m_currentZoomAction) {
        m_currentZoomAction->setText(QString("%1%").arg(qRound(m_zoomLevel * 100)));
    }
    updateSize();
    syncCropHandlerImageSize();
    syncHoverBar();
}

void PinWindow::setOpacity(qreal opacity)
{
    m_opacity = qBound(0.1, opacity, 1.0);
    // Opacity and the watermark are baked into what Save, Copy and Export
    // write, so an open Export dialog now holds an out-of-date picture.
    closeStaleImageExport();
    setWindowOpacity(m_opacity);
    if (m_currentOpacityAction) {
        m_currentOpacityAction->setText(QString("%1%").arg(qRound(m_opacity * 100)));
    }
    syncHoverBar();
}

void PinWindow::showZoomBadge()
{
    m_uiIndicators->showZoomIndicator(tr("Zoom %1%").arg(qRound(m_zoomLevel * 100)), m_isLiveMode);
}

void PinWindow::showOpacityBadge()
{
    m_uiIndicators->showOpacityIndicator(tr("Opacity %1%").arg(qRound(m_opacity * 100)));
}

void PinWindow::applyUserZoom(qreal zoom)
{
    setZoomLevel(zoom);
    showZoomBadge();
}

void PinWindow::applyUserOpacity(qreal opacity)
{
    setOpacity(opacity);
    showOpacityBadge();
}

void PinWindow::resetZoom()
{
    applyUserZoom(1.0);
}

void PinWindow::resetOpacity()
{
    applyUserOpacity(1.0);
}

void PinWindow::zoomByStep(int direction)
{
    if (isRegionLayoutMode()) return;
    const qreal step = PinWindowSettingsManager::instance().loadZoomStep();
    const qreal target = qBound(minimumPinWindowZoom(transformedContentLogicalSize()),
                                m_zoomLevel + (direction >= 0 ? step : -step), 5.0);
    if (qFuzzyCompare(target, m_zoomLevel)) return;
    // Anchored at the top-left corner, like the wheel.
    applyUserZoom(target);
}

void PinWindow::adjustOpacityByStep(int direction)
{
    const qreal opacityStep = PinWindowSettingsManager::instance().loadOpacityStep();
    qreal oldOpacity = m_opacity;
    qreal newOpacity = m_opacity + (direction >= 0 ? opacityStep : -opacityStep);
    newOpacity = qBound(0.1, newOpacity, 1.0);

    if (qFuzzyCompare(oldOpacity, newOpacity)) {
        return;
    }

    applyUserOpacity(newOpacity);
}

void PinWindow::rotateRight()
{
    if (rejectStretchedMosaics()) return;
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_isArrowDragging || m_isPolylineDragging
                              || m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    if (isRegionLayoutMode()) {
        return;
    }
    m_rotationAngle = (m_rotationAngle + 90) % 360;
    recognitionSourceChanged();
    clearCropUndoHistory();
    updateSize();
    syncCropHandlerImageSize();
}

void PinWindow::rotateLeft()
{
    if (rejectStretchedMosaics()) return;
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_isArrowDragging || m_isPolylineDragging
                              || m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    if (isRegionLayoutMode()) {
        return;
    }
    m_rotationAngle = (m_rotationAngle + 270) % 360;  // +270 is same as -90
    recognitionSourceChanged();
    clearCropUndoHistory();
    updateSize();
    syncCropHandlerImageSize();
}

void PinWindow::flipHorizontal()
{
    if (rejectStretchedMosaics()) return;
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_isArrowDragging || m_isPolylineDragging
                              || m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    if (isRegionLayoutMode()) {
        return;
    }
    m_flipHorizontal = !m_flipHorizontal;
    recognitionSourceChanged();
    clearCropUndoHistory();
    updateSize();
    syncCropHandlerImageSize();
}

void PinWindow::flipVertical()
{
    if (rejectStretchedMosaics()) return;
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_isArrowDragging || m_isPolylineDragging
                              || m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    if (isRegionLayoutMode()) {
        return;
    }
    m_flipVertical = !m_flipVertical;
    recognitionSourceChanged();
    clearCropUndoHistory();
    updateSize();
    syncCropHandlerImageSize();
}

QPoint PinWindow::mapToOriginalCoords(const QPoint& displayPos) const
{
    return mapToOriginalCoords(QPointF(displayPos)).toPoint();
}

QPoint PinWindow::mapFromOriginalCoords(const QPoint& originalPos) const
{
    return mapFromOriginalCoords(QPointF(originalPos)).toPoint();
}

QPointF PinWindow::mapToOriginalCoords(const QPointF& displayPos) const
{
    if (m_rotationAngle == 0 && !m_flipHorizontal && !m_flipVertical) {
        return displayPos;
    }

    QTransform inverse = buildPinWindowTransform(rect(), m_rotationAngle, m_flipHorizontal, m_flipVertical).inverted();
    return inverse.map(displayPos);
}

QPointF PinWindow::mapFromOriginalCoords(const QPointF& originalPos) const
{
    if (m_rotationAngle == 0 && !m_flipHorizontal && !m_flipVertical) {
        return originalPos;
    }

    QTransform transform = buildPinWindowTransform(rect(), m_rotationAngle, m_flipHorizontal, m_flipVertical);
    return transform.map(originalPos);
}

bool PinWindow::hasActiveAnnotationInteraction() const
{
    const bool textInteraction =
        m_textAnnotationEditor &&
        (m_textAnnotationEditor->isDragging() || m_textAnnotationEditor->isTransforming());
    const bool shapeInteraction =
        m_shapeAnnotationEditor &&
        (m_shapeAnnotationEditor->isDragging() || m_shapeAnnotationEditor->isTransforming());

    return textInteraction || shapeInteraction ||
           m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating ||
           m_isArrowDragging || m_isPolylineDragging ||
           (m_multiSelection && m_multiSelection->isActive());
}

bool PinWindow::cancelAnnotationGesture()
{
    if (m_multiSelection && m_multiSelection->cancel()) {
        m_consumeNextToolRelease = true;
        CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
        updateUndoRedoState();
        update();
        return true;
    }
    bool cancelled = m_toolManager && m_toolManager->cancelAnnotationInteraction();
    // Pin drives its own text and shape editors, not only through the
    // ToolManager context (review #237-1).
    if (m_textAnnotationEditor
        && (m_textAnnotationEditor->isDragging() || m_textAnnotationEditor->isTransforming())) {
        m_textAnnotationEditor->cancelInteraction();
        cancelled = true;
    }
    if (m_shapeAnnotationEditor
        && (m_shapeAnnotationEditor->isDragging() || m_shapeAnnotationEditor->isTransforming())) {
        m_shapeAnnotationEditor->cancelInteraction();
        cancelled = true;
    }
    if (m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating
        || m_isArrowDragging || m_isPolylineDragging) {
        m_isEmojiDragging = m_isEmojiScaling = m_isEmojiRotating = false;
        m_emojiDragHandle = GizmoHandle::None;
        m_emojiStartDistance = 0.0;
        m_isArrowDragging = false;
        m_arrowDragHandle = GizmoHandle::None;
        m_isPolylineDragging = false;
        m_activePolylineVertexIndex = -1;
        cancelled = true;
    }
    // The button is still down: its release must not reach a single-click
    // tool (Emoji, StepBadge) and place a new annotation.
    if (cancelled) m_consumeNextToolRelease = true;
    // A text re-edit's gesture belongs to the inline editor, not to a drag.
    const bool reEditing = m_textAnnotationEditor && m_textAnnotationEditor->isEditing();
    if (!cancelled || reEditing || !m_annotationLayer) return cancelled;
    m_annotationLayer->cancelGesture();
    CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
    updateUndoRedoState();
    update();
    return true;
}

QRect PinWindow::mappedAnnotationRect(const QRect& originalRect) const
{
    if (!originalRect.isValid() || originalRect.isEmpty()) {
        return {};
    }

    QPolygonF polygon;
    polygon << mapFromOriginalCoords(QPointF(originalRect.topLeft()))
            << mapFromOriginalCoords(QPointF(originalRect.topRight()))
            << mapFromOriginalCoords(QPointF(originalRect.bottomRight()))
            << mapFromOriginalCoords(QPointF(originalRect.bottomLeft()));
    return polygon.boundingRect().toAlignedRect();
}

QRect PinWindow::selectedAnnotationInteractionVisualRect() const
{
    return mappedAnnotationRect(
        snaptray::tools::selectedAnnotationRepaintRect(
            m_annotationLayer,
            kAnnotationInteractionVisualMargin).united(m_annotationLayer ? m_annotationLayer->snapController().guideBounds().united(m_annotationLayer->bindingHintBounds()).united(m_annotationLayer->bindingDirtyBounds()) : QRect()));
}

bool PinWindow::requestLocalizedToolRepaint()
{
    const QRect previewRect = mappedAnnotationRect(
        snaptray::tools::previewRepaintRect(m_toolManager, kToolPreviewRepaintMargin));
    if (previewRect.isValid() && !previewRect.isEmpty()) {
        update(previewRect.united(m_lastAnnotationInteractionVisualRect));
        m_lastAnnotationInteractionVisualRect = previewRect;
        return true;
    }

    if (!hasActiveAnnotationInteraction()) {
        resetAnnotationInteractionTracking();
        return false;
    }

    const QRect currentVisualRect = selectedAnnotationInteractionVisualRect();
    QRect dirtyRect = currentVisualRect;
    if (m_lastAnnotationInteractionVisualRect.isValid()) {
        dirtyRect = dirtyRect.united(m_lastAnnotationInteractionVisualRect);
    }

    m_lastAnnotationInteractionVisualRect = currentVisualRect;
    if (!dirtyRect.isValid() || dirtyRect.isEmpty()) {
        return false;
    }

    update(dirtyRect);
    return true;
}

void PinWindow::resetAnnotationInteractionTracking()
{
    m_lastAnnotationInteractionVisualRect = QRect();
}

void PinWindow::applyTextOrientationCompensation(TextBoxAnnotation* textItem,
                                                 const QPointF& baselineOriginal) const
{
    if (!textItem) {
        return;
    }

    const TextCompensation compensation = computeTextCompensation(
        m_rotationAngle, m_flipHorizontal, m_flipVertical);
    textItem->setRotation(compensation.rotation);
    textItem->setMirror(compensation.mirrorX, compensation.mirrorY);

    QFontMetrics fm(textItem->font());
    QPointF localBaseline(TextBoxAnnotation::kPadding, fm.ascent() + TextBoxAnnotation::kPadding);
    textItem->setPosition(textItem->topLeftFromTransformedLocalPoint(baselineOriginal, localBaseline));
}

void PinWindow::applyEmojiOrientationCompensation(EmojiStickerAnnotation* emojiItem) const
{
    if (!emojiItem) {
        return;
    }

    const TextCompensation compensation = computeTextCompensation(
        m_rotationAngle, m_flipHorizontal, m_flipVertical);
    emojiItem->setRotation(compensation.rotation);
    emojiItem->setMirror(compensation.mirrorX, compensation.mirrorY);
}

void PinWindow::compensateNewestEmojiIfNeeded(const AnnotationItem* previousLastItem) const
{
    if (!m_annotationLayer) {
        return;
    }

    const size_t currentCount = m_annotationLayer->itemCount();
    if (currentCount == 0) {
        return;
    }

    auto* newestItem = m_annotationLayer->itemAt(static_cast<int>(currentCount - 1));
    // Compare the last-item pointer because this helper cares whether the top item changed.
    if (!newestItem || newestItem == previousLastItem) {
        return;
    }

    auto* newestEmoji = dynamic_cast<EmojiStickerAnnotation*>(newestItem);
    applyEmojiOrientationCompensation(newestEmoji);
}

void PinWindow::applyStepBadgeOrientationCompensation(StepBadgeAnnotation* badgeItem) const
{
    if (!badgeItem) {
        return;
    }

    const TextCompensation compensation = computeTextCompensation(
        m_rotationAngle, m_flipHorizontal, m_flipVertical);
    badgeItem->setRotation(compensation.rotation);
    badgeItem->setMirror(compensation.mirrorX, compensation.mirrorY);
}

void PinWindow::compensateNewestStepBadgeIfNeeded(const AnnotationItem* previousLastItem) const
{
    if (!m_annotationLayer) {
        return;
    }

    const size_t currentCount = m_annotationLayer->itemCount();
    if (currentCount == 0) {
        return;
    }

    auto* newestItem = m_annotationLayer->itemAt(static_cast<int>(currentCount - 1));
    // Compare the last-item pointer because this helper cares whether the top item changed.
    if (!newestItem || newestItem == previousLastItem) {
        return;
    }

    auto* newestBadge = dynamic_cast<StepBadgeAnnotation*>(newestItem);
    applyStepBadgeOrientationCompensation(newestBadge);
}

void PinWindow::setWatermarkSettings(const WatermarkRenderer::Settings& settings)
{
    m_watermarkSettings = settings;
    closeStaleImageExport();
    update();
}

void PinWindow::ensureTransformCacheValid() const
{
    // Check if cache needs to be rebuilt
    if (m_cachedRotation == m_rotationAngle &&
        m_cachedFlipH == m_flipHorizontal &&
        m_cachedFlipV == m_flipVertical &&
        !m_transformedCache.isNull()) {
        return;  // Cache is valid
    }

    // Rebuild cache
    if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
        QTransform transform;

        if (m_rotationAngle != 0) {
            transform.rotate(m_rotationAngle);
        }

        if (m_flipHorizontal || m_flipVertical) {
            qreal scaleX = m_flipHorizontal ? -1.0 : 1.0;
            qreal scaleY = m_flipVertical ? -1.0 : 1.0;
            transform.scale(scaleX, scaleY);
        }

        m_transformedCache = m_originalPixmap.transformed(transform, Qt::SmoothTransformation);
        m_transformedCache.setDevicePixelRatio(m_originalPixmap.devicePixelRatio());
    }
    else {
        m_transformedCache = m_originalPixmap;
    }

    m_cachedRotation = m_rotationAngle;
    m_cachedFlipH = m_flipHorizontal;
    m_cachedFlipV = m_flipVertical;
}

void PinWindow::refreshDisplayAtCurrentSize()
{
    m_displayPixmap = buildDisplayPixmap(size(), m_smoothing ? Qt::SmoothTransformation : Qt::FastTransformation);
    refreshMosaicSources();
    if (m_annotationLayer && !m_annotationLayer->isEmpty())
        recognitionSourceChanged();
    update();
}

void PinWindow::onResizeFinished()
{
    if (m_pendingHighQualityUpdate && !m_isResizing) {
        m_resizeFinishTimer->stop();
        refreshDisplayAtCurrentSize();
        m_pendingHighQualityUpdate = false;
    }
}

void PinWindow::showPreparedWindow()
{
    if (m_hasPerformedInitialShow) {
        show();
        return;
    }

    // macOS needs show() before move(). On Windows/Linux, position while
    // hidden so the first visible surface uses the requested screen and DPR,
    // rather than appearing at the default position and then jumping.
#ifdef Q_OS_MACOS
    show();
#else
    move(m_initialPosition);
    show();
#endif

    // Enable visibility on all virtual desktops/workspaces.
    setWindowVisibleOnAllWorkspaces(this, true);

#ifdef Q_OS_LINUX
    activateWindow();
    raise();
    requestNativeWindowFocus(this);
    setFocus(Qt::OtherFocusReason);
#endif

#ifdef Q_OS_MACOS
    move(m_initialPosition);
#endif
    m_hasPerformedInitialShow = true;
}

int PinWindow::effectiveCornerRadius(const QSize& contentSize) const
{
    if (m_baseCornerRadius <= 0 || contentSize.isEmpty()) {
        return 0;
    }

    const QSize baseLogicalSize = transformedContentLogicalSize();
    if (baseLogicalSize.isEmpty()) {
        return 0;
    }

    qreal scaleX = static_cast<qreal>(contentSize.width()) / baseLogicalSize.width();
    qreal scaleY = static_cast<qreal>(contentSize.height()) / baseLogicalSize.height();
    qreal scale = qMin(scaleX, scaleY);

    int radius = qRound(m_baseCornerRadius * scale);
    int maxRadius = qMin(contentSize.width(), contentSize.height()) / 2;
    return qMin(radius, maxRadius);
}

void PinWindow::updateSize(bool liveFrame)
{
    // The Export dialog holds a snapshot of the image as it was composed.
    closeStaleImageExport();
    const QSize transformedLogicalSize = transformedContentLogicalSize();
    QSize newLogicalSize = (transformedLogicalSize * m_zoomLevel).expandedTo(QSize(1, 1));

    Qt::TransformationMode mode = m_smoothing ? Qt::SmoothTransformation : Qt::FastTransformation;
    m_displayPixmap = buildDisplayPixmap(newLogicalSize, mode);
    refreshMosaicSources(liveFrame);

    setFixedSize(newLogicalSize);
    update();
}

QSize PinWindow::exportLogicalSize() const
{
    if (exportsNativeResolution()) return transformedContentLogicalSize();
    return logicalSizeFromPixmap(!m_displayPixmap.isNull() ? m_displayPixmap : m_originalPixmap);
}

QPixmap PinWindow::getExportPixmapCore(bool includeDisplayEffects, bool nativeResolution) const
{
    QPixmap scaledPixmap = buildDisplayPixmap(nativeResolution || exportsNativeResolution()
        ? transformedContentLogicalSize() : size(), Qt::SmoothTransformation);

    if (includeDisplayEffects) {
        // 3. If opacity is adjusted, paint with opacity
        if (m_opacity < 1.0) {
            QPixmap resultPixmap(scaledPixmap.size());
            resultPixmap.setDevicePixelRatio(scaledPixmap.devicePixelRatio());
            resultPixmap.fill(Qt::transparent);

            QPainter painter(&resultPixmap);
            painter.setOpacity(m_opacity);
            painter.drawPixmap(0, 0, scaledPixmap);
            painter.end();

            scaledPixmap = resultPixmap;
        }

        // 4. Apply watermark
        if (m_keepsSourceResolution && !size().isEmpty()) {
            if (m_watermarkSettings.enabled && !scaledPixmap.isNull()) {
                // Lay out the mark in the displayed pin, including one-edge stretches.
                // The painter clips to the export without allocating a zoom-sized logo.
                const QSizeF exported = scaledPixmap.deviceIndependentSize();
                QPainter painter(&scaledPixmap);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.scale(exported.width() / width(), exported.height() / height());
                WatermarkRenderer::render(painter, rect(), m_watermarkSettings);
            }
            return scaledPixmap;
        }
        return WatermarkRenderer::applyToPixmap(scaledPixmap, m_watermarkSettings);
    }

    return scaledPixmap;
}

QPixmap PinWindow::getExportPixmap() const
{
    return getExportPixmapCore(true);
}

void PinWindow::drawAnnotationsForExport(QPainter& painter, const QSize& logicalSize,
                                         bool nativeResolution) const
{
    if (!m_annotationLayer || m_annotationLayer->isEmpty() || logicalSize.isEmpty()) {
        return;
    }

    painter.save();
    const bool native = nativeResolution || exportsNativeResolution();
    // Map the displayed rectangle into the export before applying orientation.
    // A one-edge resize can stretch only one axis.
    const QSize displaySize = native && !size().isEmpty() ? size() : logicalSize;
    painter.scale(qreal(logicalSize.width()) / displaySize.width(),
                  qreal(logicalSize.height()) / displaySize.height());
    if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
        const QRectF pixmapRect(QPointF(0, 0), QSizeF(displaySize));
        QTransform transform = buildPinWindowTransform(
            pixmapRect, m_rotationAngle, m_flipHorizontal, m_flipVertical);
        painter.setTransform(transform, true);
    }
    drawPinAnnotations(painter);
    painter.restore();
}

void PinWindow::drawPinAnnotations(QPainter& painter) const
{
    if (!m_pendingHighQualityUpdate || !m_hasVisibleMosaicAnnotations) {
        m_annotationLayer->draw(painter);
        return;
    }
    // During a drag the mosaic source and caches still have the pre-drag size.
    // Project just those items until release commits the new geometry.
    const QSize target = m_rotationAngle % 180 ? size().transposed() : size();
    const QSizeF scale = mosaicResizeScale(m_sharedSourcePixmap, target);
    for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
        const auto* item = m_annotationLayer->itemAt(int(i));
        if (!item || !item->isVisible()) continue;
        painter.save();
        if (isMosaic(*item)) painter.scale(scale.width(), scale.height());
        item->draw(painter);
        painter.restore();
    }
}

void PinWindow::createContextMenu()
{
    m_contextMenu = new QMenu(this);

    // Grouped by task (#225): View | Output | Modes | Pins | Close.
    // Arrange leads while an annotation is selected (#268); hidden otherwise.
    m_arrangeMenu = m_contextMenu->addMenu(tr("Arrange"));
    m_arrangeMenu->menuAction()->setObjectName(QStringLiteral("pinMenuArrange"));
    for (const auto move : {AnnotationZOrderCommands::Move::Forward,
                            AnnotationZOrderCommands::Move::Backward,
                            AnnotationZOrderCommands::Move::ToFront,
                            AnnotationZOrderCommands::Move::ToBack}) {
        QAction* action = m_arrangeMenu->addAction(AnnotationZOrderCommands::actionText(move));
        action->setData(static_cast<int>(move));
        action->setShortcut(AnnotationZOrderCommands::shortcut(move));
        connect(action, &QAction::triggered, this, [this, move]() {
            if (m_styleEditor && m_styleEditor->applyZOrder(move)) update();
        });
    }
    m_contextMenu->addSeparator();

    // Show Toolbar action
    m_showToolbarAction = m_contextMenu->addAction(tr("Show Toolbar"));
    m_showToolbarAction->setObjectName(QStringLiteral("pinMenuShowToolbar"));
    m_showToolbarAction->setShortcut(QKeySequence(Qt::Key_Space));
    m_showToolbarAction->setCheckable(true);
    connect(m_showToolbarAction, &QAction::triggered, this, &PinWindow::toggleToolbar);

    // Show border option (placed right after Show Toolbar)
    m_showBorderAction = m_contextMenu->addAction(tr("Show Border"));
    m_showBorderAction->setObjectName(QStringLiteral("pinMenuShowBorder"));
    m_showBorderAction->setCheckable(true);
    m_showBorderAction->setChecked(m_showBorder);
    connect(m_showBorderAction, &QAction::toggled, this, &PinWindow::setShowBorder);

    // Zoom submenu
    QMenu* zoomMenu = m_contextMenu->addMenu(tr("Zoom"));
    zoomMenu->menuAction()->setObjectName(QStringLiteral("pinMenuZoom"));

    QAction* zoomInAction = zoomMenu->addAction(tr("Zoom In"));
    zoomInAction->setObjectName(QStringLiteral("pinMenuZoomIn"));
    zoomInAction->setShortcut(QKeySequence::ZoomIn);
    connect(zoomInAction, &QAction::triggered, this, [this]() { zoomByStep(1); });
    QAction* zoomOutAction = zoomMenu->addAction(tr("Zoom Out"));
    zoomOutAction->setObjectName(QStringLiteral("pinMenuZoomOut"));
    zoomOutAction->setShortcut(QKeySequence::ZoomOut);
    connect(zoomOutAction, &QAction::triggered, this, [this]() { zoomByStep(-1); });
    QAction* zoomResetAction = zoomMenu->addAction(tr("Reset to 100%"));
    zoomResetAction->setObjectName(QStringLiteral("pinMenuZoomReset"));
    zoomResetAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(zoomResetAction, &QAction::triggered, this, &PinWindow::resetZoom);
    zoomMenu->addSeparator();

    // Preset zoom levels
    QAction* zoom33Action = zoomMenu->addAction(tr("33.3%"));
    connect(zoom33Action, &QAction::triggered, this, [this]() { applyUserZoom(1.0 / 3.0); });

    QAction* zoom50Action = zoomMenu->addAction(tr("50%"));
    connect(zoom50Action, &QAction::triggered, this, [this]() { applyUserZoom(0.5); });

    QAction* zoom67Action = zoomMenu->addAction(tr("66.7%"));
    connect(zoom67Action, &QAction::triggered, this, [this]() { applyUserZoom(2.0 / 3.0); });

    QAction* zoom100Action = zoomMenu->addAction(tr("100%"));
    connect(zoom100Action, &QAction::triggered, this, [this]() { applyUserZoom(1.0); });

    QAction* zoom200Action = zoomMenu->addAction(tr("200%"));
    connect(zoom200Action, &QAction::triggered, this, [this]() { applyUserZoom(2.0); });

    zoomMenu->addSeparator();

    // Current zoom level display (disabled, for display only)
    m_currentZoomAction = zoomMenu->addAction(QString("%1%").arg(qRound(m_zoomLevel * 100)));
    m_currentZoomAction->setEnabled(false);

    // Smoothing option
    QAction* smoothingAction = zoomMenu->addAction(tr("Smoothing"));
    smoothingAction->setCheckable(true);
    smoothingAction->setChecked(m_smoothing);
    connect(smoothingAction, &QAction::toggled, this, [this](bool checked) {
        m_smoothing = checked;
        closeStaleImageExport();
        refreshDisplayAtCurrentSize();
    });

    // Opacity sits next to Zoom (#225), not under Image processing.
    QMenu* opacityMenu = m_contextMenu->addMenu(tr("Opacity"));
    opacityMenu->menuAction()->setObjectName(QStringLiteral("pinMenuOpacity"));
    const int opacityStepPercent = qRound(PinWindowSettingsManager::instance().loadOpacityStep() * 100);
    QAction* increaseOpacityAction = opacityMenu->addAction(
        tr("Increase by %1%").arg(opacityStepPercent));
    increaseOpacityAction->setShortcut(QKeySequence(Qt::Key_BracketRight));
    connect(increaseOpacityAction, &QAction::triggered, this, [this]() {
        adjustOpacityByStep(1);
        });

    QAction* decreaseOpacityAction = opacityMenu->addAction(
        tr("Decrease by %1%").arg(opacityStepPercent));
    decreaseOpacityAction->setShortcut(QKeySequence(Qt::Key_BracketLeft));
    connect(decreaseOpacityAction, &QAction::triggered, this, [this]() {
        adjustOpacityByStep(-1);
        });

    QAction* opacityResetAction = opacityMenu->addAction(tr("Reset to 100%"));
    opacityResetAction->setObjectName(QStringLiteral("pinMenuOpacityReset"));
    opacityResetAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketRight));
    connect(opacityResetAction, &QAction::triggered, this, &PinWindow::resetOpacity);
    opacityMenu->addSeparator();
    m_currentOpacityAction = opacityMenu->addAction(QString("%1%").arg(qRound(m_opacity * 100)));
    m_currentOpacityAction->setEnabled(false);

    // Image processing submenu
    QMenu* imageProcessingMenu = m_contextMenu->addMenu(tr("Image processing"));
    imageProcessingMenu->menuAction()->setObjectName(QStringLiteral("pinMenuImageProcessing"));

    QAction* rotateLeftAction = imageProcessingMenu->addAction(tr("Rotate left"));
    connect(rotateLeftAction, &QAction::triggered, this, &PinWindow::rotateLeft);

    QAction* rotateRightAction = imageProcessingMenu->addAction(tr("Rotate right"));
    connect(rotateRightAction, &QAction::triggered, this, &PinWindow::rotateRight);

    QAction* horizontalFlipAction = imageProcessingMenu->addAction(tr("Horizontal flip"));
    connect(horizontalFlipAction, &QAction::triggered, this, &PinWindow::flipHorizontal);

    QAction* verticalFlipAction = imageProcessingMenu->addAction(tr("Vertical flip"));
    connect(verticalFlipAction, &QAction::triggered, this, &PinWindow::flipVertical);

    imageProcessingMenu->addSeparator();
    QAction* cropAction = imageProcessingMenu->addAction(tr("Crop"));
    cropAction->setObjectName(QStringLiteral("pinMenuCrop"));
    const auto updateCrop = [cropAction] {
        const auto& registry = ToolRegistry::instance();
        cropAction->setVisible(registry.isToolVisible(ToolId::Crop, registry.hiddenTools(ToolbarType::PinWindow)));
    };
    updateCrop();
    connect(&PinWindowSettingsManager::instance(), &PinWindowSettingsManager::toolbarVisibilityChanged,
            cropAction, updateCrop);
    connect(cropAction, &QAction::triggered, this, [this, cropAction]() {
        if (!cropAction->isVisible()) return;
        if (!m_toolbar) {
            initializeAnnotationComponents();
        }
        showToolbar();
        handleToolbarToolSelected(static_cast<int>(ToolId::Crop));
    });

    if (PlatformFeatures::instance().capabilities().supportsForegroundCutout) {
        QAction* removeBackgroundAction = imageProcessingMenu->addAction(tr("Remove Background"));
        removeBackgroundAction->setObjectName(QStringLiteral("pinMenuRemoveBackground"));
        connect(removeBackgroundAction, &QAction::triggered, this, &PinWindow::removeBackground);
    }

    m_contextMenu->addSeparator();

    QAction* copyAction = m_contextMenu->addAction(tr("Copy to Clipboard"));
    copyAction->setObjectName(QStringLiteral("pinMenuCopy"));
    copyAction->setShortcut(QKeySequence::Copy);
    connect(copyAction, &QAction::triggered, this, [this] {
        if (m_toolbar && m_toolbar->viewModel()->activeTool() == static_cast<int>(ToolId::LiveText)) {
            m_toolbar->viewModel()->handleButtonClicked(static_cast<int>(ToolId::Copy));
            return;
        }
        copyToClipboard();
    });

    QAction* saveAction = m_contextMenu->addAction(tr("Save to file"));
    saveAction->setObjectName(QStringLiteral("pinMenuSave"));
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, &PinWindow::saveToFile);

    QAction* exportAction = m_contextMenu->addAction(tr("Export As..."));
    exportAction->setObjectName(QStringLiteral("pinMenuExport"));
    connect(exportAction, &QAction::triggered, this, &PinWindow::exportImage);

    // Filled and shown by refreshContextMenuState() while Device Sync is on.
    m_sendToDeviceMenu = m_contextMenu->addMenu(
        QCoreApplication::translate("ToolRegistry", "Send Image to Device"));
    m_sendToDeviceMenu->menuAction()->setObjectName(QStringLiteral("pinMenuSendToDevice"));
    m_sendToDeviceMenu->menuAction()->setVisible(false);
    m_outputActions = {copyAction, saveAction, exportAction, m_sendToDeviceMenu->menuAction()};

    // Watermark submenu
    QMenu* watermarkMenu = m_contextMenu->addMenu(tr("Watermark"));
    watermarkMenu->menuAction()->setObjectName(QStringLiteral("pinMenuWatermark"));

    // Enable watermark action
    QAction* enableWatermarkAction = watermarkMenu->addAction(tr("Enable"));
    enableWatermarkAction->setCheckable(true);
    enableWatermarkAction->setChecked(m_watermarkSettings.enabled);
    connect(enableWatermarkAction, &QAction::toggled, this, [this](bool checked) {
        m_watermarkSettings.enabled = checked;
        closeStaleImageExport();
        update();
        });

    watermarkMenu->addSeparator();

    // Position submenu
    QMenu* positionMenu = watermarkMenu->addMenu(tr("Position"));
    QActionGroup* positionGroup = new QActionGroup(this);

    QAction* topLeftAction = positionMenu->addAction(tr("Top-Left"));
    topLeftAction->setCheckable(true);
    topLeftAction->setData(static_cast<int>(WatermarkRenderer::TopLeft));
    positionGroup->addAction(topLeftAction);

    QAction* topRightAction = positionMenu->addAction(tr("Top-Right"));
    topRightAction->setCheckable(true);
    topRightAction->setData(static_cast<int>(WatermarkRenderer::TopRight));
    positionGroup->addAction(topRightAction);

    QAction* bottomLeftAction = positionMenu->addAction(tr("Bottom-Left"));
    bottomLeftAction->setCheckable(true);
    bottomLeftAction->setData(static_cast<int>(WatermarkRenderer::BottomLeft));
    positionGroup->addAction(bottomLeftAction);

    QAction* bottomRightAction = positionMenu->addAction(tr("Bottom-Right"));
    bottomRightAction->setCheckable(true);
    bottomRightAction->setData(static_cast<int>(WatermarkRenderer::BottomRight));
    positionGroup->addAction(bottomRightAction);

    // Set current position
    for (QAction* action : positionGroup->actions()) {
        if (action->data().toInt() == static_cast<int>(m_watermarkSettings.position)) {
            action->setChecked(true);
            break;
        }
    }

    connect(positionGroup, &QActionGroup::triggered, this, [this](QAction* action) {
        m_watermarkSettings.position = static_cast<WatermarkRenderer::Position>(action->data().toInt());
        closeStaleImageExport();
        update();
        });

    // Info submenu - displays image properties
    m_infoMenu = m_contextMenu->addMenu(currentDisplaySizeText());
    m_infoMenu->menuAction()->setObjectName(QStringLiteral("pinMenuInfo"));

    // Copy all info action
    QAction* copyAllInfoAction = m_infoMenu->addAction(tr("Copy All"));
    connect(copyAllInfoAction, &QAction::triggered, this, &PinWindow::copyAllInfo);

    m_infoMenu->addSeparator();

    // Info items - clicking copies that value
    auto addInfoItem = [this](const QString& label, const QString& value) {
        QAction* action = m_infoMenu->addAction(QString("%1: %2").arg(label, value));
        action->setData(value);
        QObject::connect(action, &QAction::triggered, action, [action]() {
            QGuiApplication::clipboard()->setText(action->data().toString());
            });
        return action;
        };

    m_sizeInfoAction = addInfoItem(tr("Size"), currentDisplaySizeText());
    m_zoomInfoAction = addInfoItem(tr("Zoom"), QString("%1%").arg(qRound(m_zoomLevel * 100)));
    m_rotationInfoAction = addInfoItem(tr("Rotation"), QString::fromUtf8("%1°").arg(m_rotationAngle));
    m_opacityInfoAction = addInfoItem(tr("Opacity"), QString("%1%").arg(qRound(m_opacity * 100)));
    m_flipHorizontalInfoAction = addInfoItem(tr("X-mirror"), m_flipHorizontal ? tr("Yes") : tr("No"));
    m_flipVerticalInfoAction = addInfoItem(tr("Y-mirror"), m_flipVertical ? tr("Yes") : tr("No"));

    // Reuse the HistoryWindow translation context for the shared label so PinWindow
    // stays aligned with the existing QML translation catalogs.
    QAction* openCacheFolderAction = m_contextMenu->addAction(
        QCoreApplication::translate("HistoryWindow", "Open History Folder"));
    openCacheFolderAction->setObjectName(QStringLiteral("pinMenuHistoryFolder"));
    connect(openCacheFolderAction, &QAction::triggered, this, &PinWindow::openCacheFolder);

    m_contextMenu->addSeparator();

    // Do not advertise click-through on platforms whose native implementation
    // cannot actually remove this window from pointer hit-testing.
    if (PlatformFeatures::instance().capabilities().supportsClickThrough) {
        m_clickThroughAction = m_contextMenu->addAction(tr("Click-through"));
        m_clickThroughAction->setObjectName(QStringLiteral("pinMenuClickThrough"));
        m_clickThroughAction->setCheckable(true);
        m_clickThroughAction->setChecked(m_clickThrough);
        connect(m_clickThroughAction, &QAction::toggled,
                this, &PinWindow::setClickThrough);
    }

    // Start/Stop Live action
    m_startLiveAction = m_contextMenu->addAction(tr("Start Live Update"));
    m_startLiveAction->setObjectName(QStringLiteral("pinMenuLive"));
    m_startLiveAction->setShortcut(QKeySequence(Qt::Key_L));
    connect(m_startLiveAction, &QAction::triggered, this, [this]() {
        if (m_isLiveMode) {
            stopLiveCapture();
        }
        else {
            startLiveCapture();
        }
        });

    // Pause/Resume Live action
    m_pauseLiveAction = m_contextMenu->addAction(tr("Pause Live Update"));
    m_pauseLiveAction->setObjectName(QStringLiteral("pinMenuLivePause"));
    m_pauseLiveAction->setShortcut(QKeySequence(Qt::Key_P));
    connect(m_pauseLiveAction, &QAction::triggered, this, [this]() {
        if (m_livePaused) {
            resumeLiveCapture();
        }
        else {
            pauseLiveCapture();
        }
        });

    // Frame rate submenu
    m_fpsMenu = m_contextMenu->addMenu(tr("Frame Rate"));
    m_fpsMenu->menuAction()->setObjectName(QStringLiteral("pinMenuFrameRate"));
    QActionGroup* fpsGroup = new QActionGroup(this);
    for (int fps : {5, 10, 15, 30}) {
        QAction* fpsAction = m_fpsMenu->addAction(tr("%1 FPS").arg(fps));
        fpsAction->setCheckable(true);
        fpsAction->setData(fps);
        fpsGroup->addAction(fpsAction);
        if (fps == m_captureFrameRate) {
            fpsAction->setChecked(true);
        }
    }
    connect(fpsGroup, &QActionGroup::triggered, this, [this](QAction* action) {
        setLiveFrameRate(action->data().toInt());
        });

    m_adjustRegionLayoutAction = m_contextMenu->addAction(tr("Adjust Region Layout"));
    m_adjustRegionLayoutAction->setObjectName(QStringLiteral("pinMenuRegionLayout"));
    connect(m_adjustRegionLayoutAction, &QAction::triggered, this, &PinWindow::showRegionLayoutDialog);

    m_contextMenu->addSeparator();

    m_moveToScreenMenu = m_contextMenu->addMenu(tr("Move to Screen"));
    m_moveToScreenMenu->menuAction()->setObjectName(QStringLiteral("pinMenuMoveToScreen"));
    m_mergePinsAction = m_contextMenu->addAction(tr("Merge Pins"));
    m_mergePinsAction->setObjectName(QStringLiteral("pinMenuMerge"));
    connect(m_mergePinsAction, &QAction::triggered, this, &PinWindow::mergePinsFromContextMenu);

    QAction* closeAllPinsAction = m_contextMenu->addAction(tr("Close All Pins"));
    closeAllPinsAction->setObjectName(QStringLiteral("pinMenuCloseAll"));
    connect(closeAllPinsAction, &QAction::triggered, this, [this]() {
        if (m_pinWindowManager) {
            m_pinWindowManager->closeAllWindows();
        }
        });

    m_contextMenu->addSeparator();

    QAction* closeAction = m_contextMenu->addAction(tr("Close"));
    closeAction->setObjectName(QStringLiteral("pinMenuClose"));
    closeAction->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(closeAction, &QAction::triggered, this, &PinWindow::close);
}

QImage PinWindow::imageForSending()
{
    if (m_backgroundRemovalInProgress) return {};
    finishPendingPolyline();
    finishPendingTextEdit();
    const QPixmap pixmap = getExportPixmapWithAnnotations();
    if (pixmap.isNull()) {
        return {};
    }
    return normalizeImageForExport(tagImageWithColorSpace(pixmap.toImage(), pinExportColorSpace()), pinExportScreen());
}

void PinWindow::refreshSendToDeviceMenu()
{
    if (!m_sendToDeviceMenu) {
        return;
    }
    auto& sync = SnapTray::DeviceSyncController::instance();
    m_sendToDeviceMenu->menuAction()->setVisible(sync.isEnabled());
    if (!sync.isEnabled()) {
        m_sendToDeviceMenu->clear();
        return;
    }
    // Disconnect the previous fill's live updates before filling again.
    if (sync.service()) {
        disconnect(sync.service(), nullptr, m_sendToDeviceMenu, nullptr);
    }
    QPointer<PinWindow> safeThis(this);
    sync.populateSendMenu(m_sendToDeviceMenu, [safeThis](const SnapTray::DeviceSyncController::SendTarget& target) {
        if (safeThis && !safeThis->m_backgroundRemovalInProgress) {
            SnapTray::DeviceSyncController::instance().send(target, safeThis->imageForSending());
        }
    });
}

void PinWindow::showSendToDeviceMenu()
{
    if (m_backgroundRemovalInProgress) return;
    finishPendingPolyline();
    finishPendingTextEdit();
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QPointer<PinWindow> safeThis(this);
    SnapTray::DeviceSyncController::instance().populateSendMenu(
        menu, [safeThis](const SnapTray::DeviceSyncController::SendTarget& target) {
            if (safeThis && !safeThis->m_backgroundRemovalInProgress) {
                SnapTray::DeviceSyncController::instance().send(target, safeThis->imageForSending());
            }
        });
    menu->popup(QCursor::pos());
}

void PinWindow::refreshMoveToScreenMenu()
{
    if (!m_moveToScreenMenu) {
        return;
    }

    m_moveToScreenMenu->clear();

    const QList<QScreen*> screens = QGuiApplication::screens();
    const bool hasMultipleScreens = screens.size() > 1;
    m_moveToScreenMenu->menuAction()->setVisible(hasMultipleScreens);
    m_moveToScreenMenu->menuAction()->setEnabled(hasMultipleScreens);
    if (!hasMultipleScreens) {
        return;
    }

    QScreen* currentScreen = QGuiApplication::screenAt(frameGeometry().center());
    if (!currentScreen) {
        currentScreen = screen();
    }

    QScreen* primaryScreen = QGuiApplication::primaryScreen();
    if (!currentScreen || !screens.contains(currentScreen)) {
        currentScreen = primaryScreen;
    }

    for (int i = 0; i < screens.size(); ++i) {
        QScreen* screenItem = screens.at(i);
        QAction* action = m_moveToScreenMenu->addAction(
            screenMenuLabel(screenItem, i, screenItem == primaryScreen));
        action->setCheckable(true);

        const bool isCurrentScreen = (screenItem == currentScreen);
        action->setChecked(isCurrentScreen);
        action->setEnabled(!isCurrentScreen);

        connect(action, &QAction::triggered, this, [this, screenItem]() {
            moveToScreen(screenItem);
        });
    }
}

void PinWindow::moveToScreen(QScreen* targetScreen)
{
    if (!targetScreen) {
        return;
    }

    const QList<QScreen*> screens = QGuiApplication::screens();
    if (!screens.contains(targetScreen)) {
        return;
    }

    QScreen* sourceScreen = QGuiApplication::screenAt(frameGeometry().center());
    if (!sourceScreen) {
        sourceScreen = screen();
    }
    if (!sourceScreen || !screens.contains(sourceScreen)) {
        sourceScreen = QGuiApplication::primaryScreen();
    }
    if (!sourceScreen) {
        sourceScreen = targetScreen;
    }

    const QPoint targetTopLeft = computePinWindowTopLeftForTargetScreen(
        frameGeometry(),
        sourceScreen ? sourceScreen->availableGeometry() : QRect(),
        targetScreen->availableGeometry());
    move(targetTopLeft);
}

void PinWindow::handleApplicationStateChanged(Qt::ApplicationState state)
{
    if (state == Qt::ApplicationActive) {
        return;
    }

    const bool emojiPopupVisible = m_emojiPickerPopup && m_emojiPickerPopup->isVisible();
    if (!emojiPopupVisible) {
        return;
    }

    if (m_toolbarVisible) {
        hideToolbarPreservingToolState();
        return;
    }

    m_emojiPickerPopup->hide();
}

QString PinWindow::screenMenuLabel(QScreen* screenItem, int index, bool isPrimary) const
{
    QString label = tr("Screen %1").arg(index + 1);
    if (isPrimary) {
        label += tr(" (Primary)");
    }

    if (screenItem) {
        const QString screenName = screenItem->name().trimmed();
        if (!screenName.isEmpty()) {
            label += QStringLiteral(" - %1").arg(screenName);
        }
    }

    return label;
}

int PinWindow::eligibleMergePinCount() const
{
    if (!m_pinWindowManager) {
        return 0;
    }

    const auto windows = m_pinWindowManager->windows();
    int count = 0;
    for (PinWindow* window : windows) {
        if (window && window->isVisible() && !window->isLiveMode()) {
            if (window->m_backgroundRemovalInProgress) return 0;
            ++count;
        }
    }
    return count;
}

void PinWindow::mergePinsFromContextMenu()
{
    if (!m_pinWindowManager) {
        return;
    }

    const auto windows = m_pinWindowManager->windows();
    QList<PinWindow*> mergeCandidates;
    mergeCandidates.reserve(windows.size());
    for (PinWindow* window : windows) {
        if (!window || !window->isVisible() || window->isLiveMode()) {
            continue;
        }
        if (window->m_backgroundRemovalInProgress) return;
        mergeCandidates.append(window);
    }

    if (mergeCandidates.size() > LayoutModeConstants::kMaxRegionCount) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Info,
                                          tr("Merge Pins"),
                                          tr("Cannot merge more than %1 pins at once")
                                              .arg(LayoutModeConstants::kMaxRegionCount));
        return;
    }

    if (mergeCandidates.size() < 2) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Info,
                                          tr("Merge Pins"),
                                          tr("Need at least 2 pins to merge"));
        return;
    }

    QScreen* targetScreen = screen();
    if (!targetScreen) {
        targetScreen = QGuiApplication::screenAt(frameGeometry().center());
    }
    if (!targetScreen) {
        targetScreen = QGuiApplication::primaryScreen();
    }
    if (!targetScreen) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Error,
                                          tr("Merge Pins"),
                                          tr("No primary screen available"));
        return;
    }

    const int availableWidth = targetScreen->availableGeometry().width();
    const int targetRowWidth = qMax(
        kMergeMinRowWidth,
        qFloor(static_cast<qreal>(availableWidth) * kMergeTargetWidthRatio));

    PinMergeLayoutOptions layoutOptions;
    layoutOptions.gap = PinMergeConstants::kDefaultGap;
    layoutOptions.maxRowWidth = targetRowWidth;

    for (PinWindow* source : mergeCandidates) {
        if (source->m_confirmingClose || source->m_choosingSavePath) {
            return;
        }
        source->finishPendingPolyline();
        source->finishPendingTextEdit();
    }
    const PinMergeResult result = PinMergeHelper::merge(mergeCandidates, layoutOptions);
    if (!result.success) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Info,
                                          tr("Merge Pins"),
                                          result.errorMessage);
        return;
    }

    const QRect screenGeometry = targetScreen->availableGeometry();
    const QSize logicalSize = logicalSizeFromPixmap(result.composedPixmap);
    const QPoint position = screenGeometry.center() - QPoint(logicalSize.width() / 2, logicalSize.height() / 2);

    const bool inheritsUnsavedEdits = std::any_of(result.mergedWindows.cbegin(),
        result.mergedWindows.cend(), [](const PinWindow* source) { return source->hasUnsavedEdits(); });
    PinWindow* mergedWindow = m_pinWindowManager->createPinWindow(result.composedPixmap, position);
    if (!mergedWindow) {
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Error,
                                          tr("Merge Pins"),
                                          tr("Failed to create merged pin"));
        return;
    }
    mergedWindow->setMultiRegionData(result.regions);
    if (inheritsUnsavedEdits) {
        mergedWindow->m_savedEdits.reset();
    }
    m_pinWindowManager->closeReplacedWindows(result.mergedWindows);
}

bool PinWindow::rejectIfExportInProgress()
{
    if (!m_exportRunner->isBusy()) {
        return false;
    }
    m_toast->showToast(SnapTray::QmlToast::Level::Info, tr("Still exporting the previous image"));
    return true;
}

void PinWindow::finishExportBeforeQuit()
{
    if (m_exportRunner) {
        m_exportRunner->waitWithoutReporting();
    }
}

void PinWindow::startFileExport(SnapTray::PinExportRequest request, const QPixmap& snapshot, EditSnapshot edits,
                                bool rememberDirectoryOnSuccess,
                                std::optional<SnapTray::CaptureSessionWriteRequest> history)
{
    const bool beautified = request.beautify.has_value();
    const QString requestedPath = request.filePath;
    const bool started = m_exportRunner->start(
        std::move(request),
        [this, snapshot, edits = std::move(edits), beautified, rememberDirectoryOnSuccess, history = std::move(history)](
            const SnapTray::PinExportResult& result) mutable {
            if (result.renderFailed) {
                emit saveFailed(result.filePath,
                                beautified ? tr("Beautify rendering failed")
                                           : tr("No image available to save"));
                return;
            }
            if (!result.renderWarning.isEmpty()) {
                qWarning() << "PinWindow: template warning:" << result.renderWarning;
            }
            if (!result.success) {
                const QString detail = saveErrorDetail(result.error);
                emit saveFailed(result.filePath,
                                beautified ? tr("Failed to save beautified screenshot: %1").arg(detail)
                                           : tr("Failed to save screenshot: %1").arg(detail));
                return;
            }
            m_savedEdits = edits;
            if (rememberDirectoryOnSuccess) {
                FileSettingsManager::instance().rememberManualScreenshotSaveDirectory(result.filePath);
            }
            if (history) {
                history->resultImage = result.image;
                SnapTray::HistoryRecorder::instance().submitCaptureSession(std::move(*history));
            }
            emit saveCompleted(beautified ? QPixmap::fromImage(result.image) : snapshot,
                               result.filePath);
        });
    if (!started) {
        // Only reachable if a save dialog let another export start meanwhile.
        emit saveFailed(requestedPath, tr("Still exporting the previous image"));
    }
}

void PinWindow::saveToFile()
{
    if (m_backgroundRemovalInProgress) return;
    finishPendingPolyline();
    finishPendingTextEdit();
    if (m_inlineLook) {
        if (m_inlineLook->imageReady()) onBeautifySave(m_inlineLook->draftSettings());
        else m_toast->showToast(SnapTray::QmlToast::Level::Error, m_inlineLook->imageStatus());
        return;
    }
    if (m_choosingSavePath) {
        return;
    }
    QScopedValueRollback<bool> choosingPath(m_choosingSavePath, true);
    if (rejectIfExportInProgress()) {
        return;
    }

    // Use FileSettingsManager for consistent path and filename format
    auto& fileSettings = FileSettingsManager::instance();
    QString savePath = fileSettings.loadScreenshotPath();
    const QPixmap sizeReferencePixmap = !m_displayPixmap.isNull() ? m_displayPixmap : m_originalPixmap;
    if (sizeReferencePixmap.isNull()) {
        emit saveFailed(QString(), tr("No image available to save"));
        return;
    }
    const QSize logicalSize = exportLogicalSize();

    QScreen* exportScreen = pinExportScreen();

    int monitorIndex = -1;
    if (exportScreen) {
        monitorIndex = QGuiApplication::screens().indexOf(exportScreen);
    }

    int regionIndex = -1;
    if (!m_storedRegions.isEmpty()) {
        regionIndex = m_storedRegions.first().index;
    }

    FilenameTemplateEngine::Context context;
    context.type = QStringLiteral("Screenshot");
    context.prefix = fileSettings.loadFilenamePrefix();
    context.width = logicalSize.width();
    context.height = logicalSize.height();
    context.monitor = monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown");
    context.windowTitle = QString();
    context.appName = QString();
    context.regionIndex = regionIndex;
    context.ext = QStringLiteral("png");
    context.dateFormat = fileSettings.loadDateFormat();
    context.outputDir = savePath;
    const QString templateValue = fileSettings.loadFilenameTemplate();

    SnapTray::PinExportRequest request;
    bool rememberDirectoryOnSuccess = false;
    // Check auto-save setting
    if (fileSettings.loadAutoSaveScreenshots()) {
        request.destination = SnapTray::PinExportRequest::Destination::UniqueFile;
        request.uniqueSave = {savePath, templateValue, context};
    } else {
        // Show save dialog
        rememberDirectoryOnSuccess = fileSettings.loadUseLastScreenshotSaveLocation();
        const QString manualSavePath =
            fileSettings.resolveManualScreenshotSaveDirectory(rememberDirectoryOnSuccess);
        context.reserveSaveFileSuffix = true;
        QString defaultName = FilenameTemplateEngine::buildUniqueFilePath(
            manualSavePath, templateValue, context, 1);
        const QString filePath = NativeFileDialogUtils::getSaveFileName(
            this,
            tr("Save Screenshot"),
            defaultName,
            tr("PNG Image (*.png);;JPEG Image (*.jpg *.jpeg);;All Files (*)"));
        if (filePath.isEmpty()) {
            return;
        }
        request.destination = SnapTray::PinExportRequest::Destination::ExactFile;
        request.filePath = filePath;
    }

    // The snapshot is taken on the GUI thread; encoding and writing are not.
    QString error;
    const QPixmap pixmapToSave = renderAnnotatedPixmap(&error);
    if (pixmapToSave.isNull()) {
        emit saveFailed(request.filePath, error.isEmpty() ? tr("No image available to save") : error);
        return;
    }
    request.source = pixmapToSave.toImage();
    request.screenColorSpace = pinExportColorSpace();
    startFileExport(std::move(request), pixmapToSave, editSnapshot(), rememberDirectoryOnSuccess, std::nullopt);
}

void PinWindow::exportImage()
{
    if (m_backgroundRemovalInProgress) return;
    pauseLiveCapture();
    finishPendingPolyline();
    finishPendingTextEdit();
    if (m_inlineLook) {
        if (m_inlineLook->imageReady()) onBeautifyExport(m_inlineLook->draftSettings());
        else m_toast->showToast(SnapTray::QmlToast::Level::Error, m_inlineLook->imageStatus());
        return;
    }
    QString error;
    const auto composed = renderAnnotatedPixmap(&error);
    if (!error.isEmpty()) {
        emit saveFailed(QString(), error);
        return;
    }
    openImageExport(composed);
}

void PinWindow::openImageExport(const QPixmap& composed)
{
    ++m_exportDialogRevision;
    if (composed.isNull()) {
        emit saveFailed(QString(), tr("No image available to save"));
        return;
    }

    QScreen* exportScreen = pinExportScreen();
    const int monitorIndex = exportScreen ? QGuiApplication::screens().indexOf(exportScreen) : -1;

    SnapTray::ImageExportDialogController::Request request;
    // The same composed, color-tagged pixels Save writes; the dialog only
    // derives a copy from them.
    request.image = tagImageWithColorSpace(composed.toImage(), pinExportColorSpace());
    request.nameContext.type = QStringLiteral("Screenshot");
    request.nameContext.prefix = FileSettingsManager::instance().loadFilenamePrefix();
    request.nameContext.monitor =
        monitorIndex >= 0 ? QString::number(monitorIndex) : QStringLiteral("unknown");
    request.nameContext.regionIndex = m_storedRegions.isEmpty() ? -1 : m_storedRegions.first().index;
    request.parentWidget = this;
    request.screen = screen();

    imageExportController()->open(request);
}

void PinWindow::closeStaleImageExport()
{
    ++m_exportDialogRevision;
    if (m_imageExport && m_imageExport->isOpen()) {
        m_imageExport->close();
    }
}

SnapTray::ImageExportDialogController* PinWindow::imageExportController()
{
    if (!m_imageExport) {
        m_imageExport = new SnapTray::ImageExportDialogController(this);
        // Announced like a save. No pixmap goes along: the exported file is a
        // derived copy, not the image this pin holds.
        connect(m_imageExport, &SnapTray::ImageExportDialogController::exported, this,
                [this](const QString& filePath) { emit saveCompleted(QPixmap(), filePath); });
    }
    return m_imageExport;
}

void PinWindow::copyToClipboard()
{
    if (m_backgroundRemovalInProgress) return;
    finishPendingPolyline();
    finishPendingTextEdit();
    if (m_inlineLook) {
        if (m_inlineLook->imageReady()) onBeautifyCopy(m_inlineLook->draftSettings());
        else m_toast->showToast(SnapTray::QmlToast::Level::Error, m_inlineLook->imageStatus());
        return;
    }
    QString error;
    const QPixmap pixmapToCopy = renderAnnotatedPixmap(&error);
    if (pixmapToCopy.isNull()) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, error.isEmpty() ? tr("Copy failed") : error);
        return;
    }

    const QImage clipboardImage = normalizeImageForExport(
        tagImageWithColorSpace(pixmapToCopy.toImage(), pinExportColorSpace()), pinExportScreen());
    QPointer<PinWindow> safeThis(this);
    PlatformFeatures::instance().copyImageToClipboardForGuiAsync(
        clipboardImage,
        qApp,
        [safeThis](PlatformFeatures::ClipboardCopyResult result) {
            if (!safeThis || result == PlatformFeatures::ClipboardCopyResult::Superseded) {
                return;
            }
            const bool success = result == PlatformFeatures::ClipboardCopyResult::Success;
            safeThis->m_toast->showToast(
                success ? SnapTray::QmlToast::Level::Success : SnapTray::QmlToast::Level::Error,
                success ? tr("Copied to clipboard") : PlatformFeatures::clipboardErrorMessage(result));
        });
}

QString PinWindow::backgroundRemovalBlocker() const
{
    if (m_isLiveMode) {
        return tr("Stop Live Update before removing the background");
    }
    // While an erase, a drag or a new stroke is open the history cannot take
    // a new step; a mosaic still being drawn holds the old pixels and would
    // carry them past the removal.
    if (m_originalPixmap.isNull() || isRegionLayoutMode()
        || (m_toolManager && m_toolManager->isDrawing())
        || (m_annotationLayer
            && (m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive()))) {
        return tr("The background cannot be removed right now");
    }
    return stretchedMosaicBlocker();
}

void PinWindow::removeBackground()
{
    if (m_backgroundRemovalInProgress || m_choosingSavePath || m_confirmingClose) {
        return;
    }
    if (const QString blocker = backgroundRemovalBlocker(); !blocker.isEmpty()) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, blocker);
        return;
    }
    if (const char* refusal = SnapTray::ForegroundCutout::statusText(
            SnapTray::ForegroundCutout::validateSize(m_originalPixmap.size()))) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr(refusal));
        return;
    }

    if (!m_cutoutRunner) {
        m_cutoutRunner = std::make_unique<SnapTray::ForegroundCutoutRunner>(m_foregroundMaskProvider);
    }

    // The worker gets an immutable snapshot; a result for any other image
    // (cropped, undone, a live frame) is dropped when it arrives.
    const qint64 sourceKey = m_originalPixmap.cacheKey();
    const bool started = m_cutoutRunner->start(m_originalPixmap.toImage(),
        [this, sourceKey](const SnapTray::ForegroundCutout::Result& result) {
            onBackgroundRemovalFinished(result, sourceKey);
        });
    if (!started) {
        return;
    }
    if (m_beautifyPanel && m_beautifyPanel->isVisible()) {
        m_cutoutBeautifyDraft = m_beautifyPanel->settings();
        dismissBeautifyPanelIfVisible();
    }
    setBackgroundRemovalInProgress(true);
    // The floating toolbar does not activate its owner. Escape must go
    // to the pin that started this request, even on its first interaction.
    if (isVisible()) {
        if (!isActiveWindow()) activateWindow();
        setFocus(Qt::OtherFocusReason);
    }
}

void PinWindow::setBackgroundRemovalInProgress(bool busy)
{
    m_backgroundRemovalInProgress = busy;
    if (busy) closeStaleImageExport();
    for (auto* action : m_outputActions) action->setEnabled(!busy);
    if (m_toolbar) m_toolbar->viewModel()->setOutputEnabled(!busy);
    updateLoadingSpinnerState();
    update();
}

void PinWindow::restoreCutoutDraft()
{
    if (!m_cutoutBeautifyDraft || m_backgroundRemovalInProgress || !isVisible()) return;
    const auto draft = std::exchange(m_cutoutBeautifyDraft, std::nullopt);
    presentBeautifyPanel(*draft);
}

bool PinWindow::cancelBackgroundRemoval()
{
    if (!m_backgroundRemovalInProgress) {
        return false;
    }
    if (m_cutoutRunner) {
        m_cutoutRunner->cancel();
    }
    setBackgroundRemovalInProgress(false);
    restoreCutoutDraft();
    return true;
}

void PinWindow::onBackgroundRemovalFinished(const SnapTray::ForegroundCutout::Result& result,
                                            qint64 sourceCacheKey)
{
    setBackgroundRemovalInProgress(false);

    const auto restore = qScopeGuard([this] { restoreCutoutDraft(); });
    if (result.status == SnapTray::ForegroundCutout::Status::Cancelled) {
        return;
    }
    if (m_originalPixmap.cacheKey() != sourceCacheKey) {
        m_toast->showToast(SnapTray::QmlToast::Level::Info,
                           tr("The image changed, so its background was not removed"));
        return;
    }
    if (const char* failure = SnapTray::ForegroundCutout::statusText(result.status)) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr(failure));
        return;
    }
    if (const QString blocker = backgroundRemovalBlocker(); !blocker.isEmpty()) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, blocker);
        return;
    }
    if (applyForegroundCutout(result.image)) {
        m_cutoutBeautifyDraft.reset();
    } else {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("Unable to remove the background"));
    }
}

bool PinWindow::applyForegroundCutout(const QImage& image)
{
    if (image.isNull() || image.size() != m_originalPixmap.size()) {
        qWarning() << "PinWindow::applyForegroundCutout: result does not match the image."
                   << "result:" << image.size() << "source:" << m_originalPixmap.size();
        return false;
    }
    QPixmap newPixmap = QPixmap::fromImage(image);
    if (newPixmap.isNull()) {
        return false;
    }
    newPixmap.setDevicePixelRatio(m_originalPixmap.devicePixelRatio());

    // The undo toolbar is where this step is taken back.
    if (!m_toolbar) {
        initializeAnnotationComponents();
    }

    // Same canvas, same size: an ordinary crop-undo entry that moves nothing.
    CropUndoEntry entry;
    entry.pixmap = m_originalPixmap;
    entry.contentLogicalSize = baseContentLogicalSize();
    entry.sourceSampleRect = sourceSampleRect();
    entry.rotationAngle = m_rotationAngle;
    entry.flipH = m_flipHorizontal;
    entry.flipV = m_flipVertical;
    entry.storedRegions = m_storedRegions;
    entry.hasMultiRegionData = m_hasMultiRegionData;
    entry.nativeResolutionExport = m_nativeResolutionExport;

    m_originalPixmap = newPixmap;
    recognitionSourceChanged();
    // A merged pin's regions hold copies of the old pixels, background
    // included, and recomposing overlapping regions cannot reproduce a cut
    // of the composed image. Drop them, as crop does, so Arrange is gone
    // until this step is undone; the export keeps its native resolution.
    m_storedRegions.clear();
    m_hasMultiRegionData = false;

    entry.croppedPixmap = m_originalPixmap;
    entry.croppedContentLogicalSize = entry.contentLogicalSize;
    entry.croppedSourceSampleRect = entry.sourceSampleRect;
    entry.croppedRotationAngle = m_rotationAngle;
    entry.croppedFlipH = m_flipHorizontal;
    entry.croppedFlipV = m_flipVertical;
    entry.croppedStoredRegions = m_storedRegions;
    entry.croppedHasMultiRegionData = m_hasMultiRegionData;
    entry.croppedNativeResolutionExport = m_nativeResolutionExport;

    if (m_annotationLayer) {
        m_annotationLayer->endModifyCoalescing();
        entry.annotationHistoryState = m_annotationLayer->historyStateToken();
    }

    recordImageEdit(std::move(entry));

    m_cachedRotation = -1;
    updateSize();
    if (isVisible()) {
        showToolbar();
        updateToolbarPosition();
    }
    syncCropHandlerImageSize();
    updateUndoRedoState();
    return true;
}

OCRManager* PinWindow::ensureOCRManager()
{
    if (!m_ocrManager) {
        m_ocrManager = PlatformFeatures::instance().createOCRManager(this);
        if (m_ocrManager) {
            m_ocrManager->setRecognitionLanguages(OCRSettingsManager::instance().languages());
        }
    }
    return m_ocrManager;
}

bool PinWindow::hasSpinnerTask() const
{
    return m_ocrInProgress || m_qrCodeInProgress || m_backgroundRemovalInProgress;
}

void PinWindow::updateLoadingSpinnerState()
{
    if (!m_loadingSpinner) {
        return;
    }

    if (hasSpinnerTask()) {
        m_loadingSpinner->start();
    } else {
        m_loadingSpinner->stop();
    }
}

QPixmap PinWindow::buildUnorientedDisplaySource(const QPixmap& displayPixmap,
                                                int rotationAngle,
                                                bool flipHorizontal,
                                                bool flipVertical)
{
    if (displayPixmap.isNull() ||
        (rotationAngle == 0 && !flipHorizontal && !flipVertical)) {
        return displayPixmap;
    }

    bool invertible = false;
    const QTransform inverse = buildOrientationLinearTransform(
        rotationAngle, flipHorizontal, flipVertical).inverted(&invertible);
    if (!invertible) {
        return {};
    }

    QPixmap annotationSource = displayPixmap.transformed(inverse, Qt::SmoothTransformation);
    annotationSource.setDevicePixelRatio(displayPixmap.devicePixelRatio());
    return annotationSource;
}

RecognitionSession* PinWindow::recognition()
{
    if (m_recognition) return m_recognition;
    m_recognition = new RecognitionSession(this, [this] {
        return RecognitionSession::Key{m_originalPixmap.cacheKey(),
            m_annotationLayer ? m_annotationLayer->revision() : 0,
            m_originalPixmap.rect(), OCRSettingsManager::instance().languages(),
            0, m_rotationAngle, m_flipHorizontal, m_flipVertical, sourceSampleRect()};
    }, [this] { return renderNativeSnapshot(); },
    [this](const QPixmap& image, const OCRCallback& done) {
        if (auto* manager = ensureOCRManager()) {
            manager->setRecognitionLanguages(OCRSettingsManager::instance().languages());
            manager->recognizeText(image, done);
        } else {
            OCRResult error;
            error.error = tr("OCR is unavailable");
            done(error);
        }
    }, [this](const QPixmap& image, const QRDecodeCallback& done) {
        if (!m_qrCodeManager) m_qrCodeManager = new QRCodeManager(this);
        m_qrCodeManager->decode(image, done);
    });
    connect(m_recognition, &RecognitionSession::invalidated, this, [this] {
        if (!m_ocrInProgress && !m_qrCodeInProgress) return;
        m_ocrInProgress = m_qrCodeInProgress = false;
        updateLoadingSpinnerState();
        update();
    });
    return m_recognition;
}

void PinWindow::recognitionSourceChanged()
{
    if (!m_recognition) return;
    m_recognition->invalidate();
    if (m_toolbarVisible && !m_isLiveMode) m_recognition->schedule();
}

bool PinWindow::checkRecognitionSize(ToolId tool)
{
    // Recognition uses the same full-resolution snapshot as Merge.
    if (!mergeSourceGeometry().pixels.isEmpty()) return true;

    const QString message = isRegionLayoutMode() || m_originalPixmap.isNull()
        ? QCoreApplication::translate("RegionSelector", "Failed to process selected region")
        : tr("The image is too large to scan");
    if (tool == ToolId::OCR) {
        emit ocrCompleted(false, message);
    } else {
        // A tall pin's top edge may be off screen.
        SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Error, message);
    }
    return false;
}

void PinWindow::performOCR()
{
    if (m_ocrInProgress || !checkRecognitionSize(ToolId::OCR)) return;
    if (m_isLiveMode && !m_livePaused) pauseLiveCapture();
    m_ocrInProgress = true;
    updateLoadingSpinnerState();
    update();
    recognition()->requestText([this](const OCRResult& result, const QPixmap& source) {
        onOCRComplete(result, source);
    });
}

void PinWindow::onOCRComplete(const OCRResult& result, const QPixmap& source)
{
    m_ocrInProgress = false;
    updateLoadingSpinnerState();

    const bool showEditor = OCRSettingsManager::instance().behavior() == OCRBehavior::ShowEditor;
    // Native OCR often finds nothing in vertical CJK text; the editor still
    // opens so the vertical retry stays reachable.
    if (showEditor && !source.isNull() && result.error == ocrNoTextDetectedError()) {
        showOCRResultDialog(result, source);
        return;
    }

    if (result.success && !result.text.isEmpty()) {
        if (showEditor) {
            showOCRResultDialog(result, source);
            return;
        }

        // Default behavior: direct copy
        QGuiApplication::clipboard()->setText(result.text);
        // MainApplication owns both the toast and its announcement.
        emit ocrCompleted(true, tr("Copied %1 characters").arg(result.text.length()));
        return;
    }

    const bool noText = result.error.isEmpty() || result.error == ocrNoTextDetectedError();
    if (!noText)
        qWarning() << "PinWindow: OCR engine failure";
    emit ocrCompleted(false, noText ? tr("No text found")
        : QCoreApplication::translate("RegionSelector", "Failed to process selected region"));
}

void PinWindow::showOCRResultDialog(const OCRResult& result, const QPixmap& source)
{
    auto* vm = new OCRResultViewModel(this);
    vm->setOCRResult(result, recognition()->analysisFor(result));
    recognition()->followResult(vm);
    if (!source.isNull()) {
        QPointer<PinWindow> safeThis = this;
        vm->setVerticalRetrySource(source,
            [safeThis](const QImage& image, const OCRResultViewModel::OCRResultCallback& done) {
                OCRManager* manager = safeThis ? safeThis->ensureOCRManager() : nullptr;
                if (!manager) {
                    done(OCRResult{});
                    return;
                }
                manager->recognizeText(QPixmap::fromImage(image), done);
            });
    }

    auto* dlg = new SnapTray::QmlDialog(
        QUrl("qrc:/SnapTrayQml/dialogs/OCRResultDialog.qml"),
        vm, "viewModel", this);

    connect(vm, &OCRResultViewModel::textCopied, this, [this](const QString& copiedText) {
        qDebug() << "OCR text copied:" << copiedText.length() << "characters";
        // Route OCR copy feedback through the shared completion path so PinWindow
        // does not stack a second local toast on top of the global notification.
        emit ocrCompleted(true, tr("Text copied"));
    });

    connect(vm, &OCRResultViewModel::dialogClosed, this, [dlg]() {
        dlg->close();
    });

    dlg->showCenteredOnScreen(QGuiApplication::screenAt(frameGeometry().center()));
}

void PinWindow::performQRCodeScan()
{
    if (m_qrCodeInProgress || !checkRecognitionSize(ToolId::QRCode)) return;
    if (m_isLiveMode && !m_livePaused) pauseLiveCapture();
    m_qrCodeInProgress = true;
    updateLoadingSpinnerState();
    update();
    recognition()->requestCode([this](const QRDecodeResult& result, const QPixmap& image) {
        onQRCodeComplete(result.success, result.text, result.format, result.error, image);
    });
}

void PinWindow::onQRCodeComplete(bool success, const QString& text, const QString& format, const QString& error, const QPixmap& image)
{
    m_qrCodeInProgress = false;
    updateLoadingSpinnerState();

    if (success && !text.isEmpty()) {
        auto* vm = new QRCodeResultViewModel(this);
        vm->setResult(text, format, image);
        recognition()->followResult(vm);

        auto* dlg = new SnapTray::QmlDialog(
            QUrl("qrc:/SnapTrayQml/dialogs/QRCodeResultDialog.qml"),
            vm, "viewModel", this);

        connect(vm, &QRCodeResultViewModel::textCopied, this, [this](const QString& copiedText) {
            qDebug() << "QR Code text copied:" << copiedText.length() << "characters";
            QString msg = tr("Copied %1 characters").arg(copiedText.length());
            m_toast->showToast(SnapTray::QmlToast::Level::Success, msg);
        });

        connect(vm, &QRCodeResultViewModel::dialogClosed, this, [dlg]() {
            dlg->close();
        });

        dlg->showCenteredOnScreen(QGuiApplication::screenAt(frameGeometry().center()));
    }
    else {
        QString msg = error.isEmpty() ? tr("No QR code found") : error;
        m_toast->showToast(SnapTray::QmlToast::Level::Error, msg);
    }
}

void PinWindow::updateOcrLanguages(const QStringList& languages)
{
    recognitionSourceChanged();
    if (m_ocrManager) {
        m_ocrManager->setRecognitionLanguages(languages);
    }
}

void PinWindow::copyAllInfo()
{
    QStringList info;
    info << tr("Size: %1").arg(currentDisplaySizeText());
    info << tr("Zoom: %1%").arg(qRound(m_zoomLevel * 100));
    info << tr("Rotation: %1°").arg(m_rotationAngle);
    info << tr("Opacity: %1%").arg(qRound(m_opacity * 100));
    info << tr("X-mirror: %1").arg(m_flipHorizontal ? tr("Yes") : tr("No"));
    info << tr("Y-mirror: %1").arg(m_flipVertical ? tr("Yes") : tr("No"));

    QGuiApplication::clipboard()->setText(info.join("\n"));
}

QString PinWindow::currentDisplaySizeText() const
{
    qreal dpr = m_originalPixmap.devicePixelRatio();
    if (dpr <= 0.0) {
        dpr = 1.0;
    }
    const QSize logicalSize = baseContentLogicalSize();
    if (logicalSize.isEmpty()) {
        return QString();
    }
    const QSize physicalSize = CoordinateHelper::toPhysical(logicalSize, dpr);
    return SelectionDimensionLabel::label(physicalSize, dpr)
        .replace(QStringLiteral(" x "), QStringLiteral(" × "));
}

QSize PinWindow::baseContentLogicalSize() const
{
    if (m_contentLogicalSize.isValid() && !m_contentLogicalSize.isEmpty()) {
        return m_contentLogicalSize;
    }
    return logicalSizeFromPixmap(m_originalPixmap);
}

QSize PinWindow::transformedContentLogicalSize() const
{
    return transformedLogicalSizeForRotation(baseContentLogicalSize(), m_rotationAngle);
}

void PinWindow::setContentLogicalSize(const QSize& logicalSize)
{
    if (logicalSize.isValid() && !logicalSize.isEmpty()) {
        m_contentLogicalSize = logicalSize;
    } else {
        m_contentLogicalSize = logicalSizeFromPixmap(m_originalPixmap);
    }
    updateAccessibleName();
}

void PinWindow::updateAccessibleName()
{
    // A frameless window has no title, so screen readers announced an
    // unnamed dialog (#238). macOS takes the window's name from its title;
    // the title is never drawn on this frameless window. The size tells
    // pins apart, as the window list named every pin the same (#253).
    const QString sizeText = currentDisplaySizeText();
    const QString name = sizeText.isEmpty()
        ? tr("Pinned image")
        : tr("Pinned image, %1").arg(sizeText);
    // Live pins set their size on every frame; only a change is announced.
    if (windowTitle() != name) {
        setWindowTitle(name);
    }
    if (accessibleName() != name) {
        setAccessibleName(name);
    }
}

QRectF PinWindow::preciseSourceSampleRectForRegion(const QRect& globalRegion,
                                                   const QRect& screenGeometry,
                                                   qreal dpr)
{
    if (!globalRegion.isValid() || globalRegion.isEmpty()) {
        return QRectF();
    }

    const QRect localRegion = globalRegion.translated(-screenGeometry.topLeft());
    return preciseSampleRectForLocalRegion(localRegion, dpr);
}

QRectF PinWindow::sourceSampleRect() const
{
    if (m_sourceSampleRect.isValid() && !m_sourceSampleRect.isEmpty()) {
        return m_sourceSampleRect;
    }
    return fullSampleRectForPixmap(m_originalPixmap);
}

QRectF PinWindow::transformedSourceSampleRect() const
{
    const QRectF sampleRect = sourceSampleRect();
    if (sampleRect.isEmpty() || sampleRect.isNull()) {
        return sampleRect;
    }

    if (m_rotationAngle == 0 && !m_flipHorizontal && !m_flipVertical) {
        return sampleRect;
    }

    return sourceOrientationTransform().mapRect(sampleRect);
}

QTransform PinWindow::sourceOrientationTransform() const
{
    QTransform transform;
    if (m_rotationAngle != 0) {
        transform.rotate(m_rotationAngle);
    }
    if (m_flipHorizontal || m_flipVertical) {
        transform.scale(m_flipHorizontal ? -1.0 : 1.0, m_flipVertical ? -1.0 : 1.0);
    }
    return QPixmap::trueMatrix(transform, m_originalPixmap.width(), m_originalPixmap.height());
}

void PinWindow::resetSourceSampleRect()
{
    m_sourceSampleRect = fullSampleRectForPixmap(m_originalPixmap);
}

void PinWindow::setSourceSampleRect(const QRectF& sampleRect)
{
    const QRectF fullRect = fullSampleRectForPixmap(m_originalPixmap);
    const QRectF normalized = sampleRect.intersected(fullRect);
    if (normalized.isValid() && !normalized.isEmpty()) {
        m_sourceSampleRect = normalized;
        return;
    }

    resetSourceSampleRect();
}

QRectF PinWindow::displaySourceRectForTarget(const QRectF& sampleRect,
                                             const QSize& sourcePixelSize,
                                             const QSize& targetPixelSize)
{
    if (!sampleRect.isValid() || sampleRect.isEmpty() || sourcePixelSize.isEmpty() || targetPixelSize.isEmpty()) {
        return QRectF();
    }

    auto resolveAxis = [](qreal origin,
                          qreal extent,
                          int sourceExtent,
                          int targetExtent) -> std::pair<qreal, qreal> {
        if (sourceExtent <= 0 || targetExtent <= 0) {
            return {0.0, 0.0};
        }

        qreal resolvedOrigin = origin;
        qreal resolvedExtent = extent;
        if (qAbs(extent - targetExtent) < 1.0) {
            resolvedExtent = static_cast<qreal>(targetExtent);
            resolvedOrigin = static_cast<qreal>(qRound(origin));
        }

        const qreal maxOrigin = qMax(0.0, static_cast<qreal>(sourceExtent) - resolvedExtent);
        resolvedOrigin = qBound(0.0, resolvedOrigin, maxOrigin);
        return {resolvedOrigin, resolvedExtent};
    };

    const auto [resolvedX, resolvedWidth] = resolveAxis(
        sampleRect.x(), sampleRect.width(), sourcePixelSize.width(), targetPixelSize.width());
    const auto [resolvedY, resolvedHeight] = resolveAxis(
        sampleRect.y(), sampleRect.height(), sourcePixelSize.height(), targetPixelSize.height());

    return QRectF(resolvedX, resolvedY, resolvedWidth, resolvedHeight);
}

const QPixmap& PinWindow::pixmapForPainting(qreal paintDpr) const
{
    // An image file's pixels are pin units, so a reduced pin has spare detail
    // that its 1x display pixmap drops on a high-DPI screen.
    if (!m_keepsSourceResolution || m_pendingHighQualityUpdate || m_displayPixmap.isNull()
        || paintDpr <= m_displayPixmap.devicePixelRatio()) {
        return m_displayPixmap;
    }
    const QSizeF available = transformedSourceSampleRect().size();
    if (available.width() <= m_displayPixmap.width() && available.height() <= m_displayPixmap.height())
        return m_displayPixmap;

    if (m_screenPixmap.isNull() || m_screenPixmapKey != m_displayPixmap.cacheKey()
        || !qFuzzyCompare(m_screenPixmap.devicePixelRatio(), paintDpr)) {
        m_screenPixmap = buildDisplayPixmap(
            size(), m_smoothing ? Qt::SmoothTransformation : Qt::FastTransformation, paintDpr);
        m_screenPixmapKey = m_displayPixmap.cacheKey();
    }
    return m_screenPixmap.isNull() ? m_displayPixmap : m_screenPixmap;
}

QPixmap PinWindow::buildDisplayPixmap(const QSize& logicalSize, Qt::TransformationMode mode, qreal dpr) const
{
    ensureTransformCacheValid();

    if (dpr <= 0.0) dpr = m_transformedCache.devicePixelRatio();
    if (dpr <= 0.0) dpr = 1.0;
    const QSize deviceSize = CoordinateHelper::toPhysical(logicalSize, dpr);
    if (deviceSize.isEmpty()) {
        return QPixmap();
    }

    QPixmap result(deviceSize);
    result.setDevicePixelRatio(dpr);
    result.fill(Qt::transparent);

    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, mode == Qt::SmoothTransformation);
    const QRectF sourceRect = displaySourceRectForTarget(
        transformedSourceSampleRect(), m_transformedCache.size(), deviceSize);
    // A logical extent can end between native pixels at fractional DPR. Use
    // the allocated pixel extent so an unscaled capture remains a pixel copy,
    // rather than blending adjacent colors to fit a half-pixel smaller rect.
    const QSizeF targetSize = QSizeF(deviceSize) / dpr;
    painter.drawPixmap(QRectF(QPointF(0.0, 0.0), targetSize),
                       m_transformedCache,
                       sourceRect);
    painter.end();

    return result;
}

void PinWindow::refreshInfoMenu()
{
    if (!m_infoMenu) {
        return;
    }

    const QString sizeText = currentDisplaySizeText();
    m_infoMenu->setTitle(sizeText);

    auto updateInfoAction = [](QAction* action, const QString& label, const QString& value) {
        if (!action) {
            return;
        }
        action->setText(QString("%1: %2").arg(label, value));
        action->setData(value);
    };

    updateInfoAction(m_sizeInfoAction, tr("Size"), sizeText);
    updateInfoAction(m_zoomInfoAction, tr("Zoom"), QString("%1%").arg(qRound(m_zoomLevel * 100)));
    updateInfoAction(m_rotationInfoAction, tr("Rotation"), QString::fromUtf8("%1°").arg(m_rotationAngle));
    updateInfoAction(m_opacityInfoAction, tr("Opacity"), QString("%1%").arg(qRound(m_opacity * 100)));
    updateInfoAction(m_flipHorizontalInfoAction, tr("X-mirror"), m_flipHorizontal ? tr("Yes") : tr("No"));
    updateInfoAction(m_flipVerticalInfoAction, tr("Y-mirror"), m_flipVertical ? tr("Yes") : tr("No"));
}

QString PinWindow::cacheFolderPath()
{
    return SnapTray::HistoryStore::historyRootPath();
}

void PinWindow::openCacheFolder()
{
    QString path = cacheFolderPath();

    QDir dir(path);
    if (!dir.exists()) {
        if (!dir.mkpath(".")) {
            qWarning() << "PinWindow: Failed to create cache folder:" << path;
            return;
        }
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void PinWindow::applyClickThroughState(bool enabled)
{
    if (enabled && !PlatformFeatures::instance().capabilities().supportsClickThrough) {
        return;
    }

    if (m_clickThroughApplied == enabled) {
        return;
    }

    setWindowClickThrough(this, enabled);
    m_clickThroughApplied = enabled;
}

void PinWindow::updateClickThroughForCursor()
{
    if (!m_clickThrough) {
        return;
    }

    bool needsInput = m_isResizing;
    if (!needsInput) {
        const QPoint globalPos = QCursor::pos();
        const QPoint localPos = mapFromGlobal(globalPos);
        if (rect().contains(localPos)) {
            ResizeHandler::Edge edge = m_resizeHandler->getEdgeAt(localPos, size());
            needsInput = edge != ResizeHandler::Edge::None;
        }
    }

    applyClickThroughState(!needsInput);
}

void PinWindow::setClickThrough(bool enabled)
{
    enabled = enabled && PlatformFeatures::instance().capabilities().supportsClickThrough;

    if (m_clickThrough == enabled)
        return;

    m_clickThrough = enabled;
    syncHoverBar();

    if (m_clickThrough) {
        if (m_clickThroughHoverTimer) {
            m_clickThroughHoverTimer->start();
        }
        updateClickThroughForCursor();
    }
    else {
        if (m_clickThroughHoverTimer) {
            m_clickThroughHoverTimer->stop();
        }
        applyClickThroughState(false);
    }

    m_uiIndicators->showClickThroughIndicator(enabled);
    update(); // Trigger repaint for border change

    // Sync context menu action state
    if (m_clickThroughAction && m_clickThroughAction->isChecked() != enabled) {
        m_clickThroughAction->setChecked(enabled);
    }
}

void PinWindow::setShowBorder(bool enabled)
{
    if (m_showBorder == enabled)
        return;

    m_showBorder = enabled;
    update();

    // Sync context menu action state
    if (m_showBorderAction && m_showBorderAction->isChecked() != enabled) {
        m_showBorderAction->setChecked(enabled);
    }
}

void PinWindow::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    if (event) {
        painter.setClipRegion(event->region(), Qt::IntersectClip);
    }
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);

    QRect pixmapRect = rect();
    const bool framed = m_inlineLook && m_inlineLook->imageReady() && !isRegionLayoutMode()
        && !(m_textEditor && m_textEditor->isEditing())
        && m_currentToolId != ToolId::Crop && m_currentToolId != ToolId::CutOut;
    if (framed) painter.save();

    // Draw the screenshot (skip in layout mode - regions are drawn separately)
    if (!isRegionLayoutMode()) {
        // Match the native backing-store extent. Drawing into the integer
        // logical rect would resample the display pixmap again at fractional
        // scale factors (for example, 101 logical pixels -> 151.5 pixels).
        // deviceTransform also covers redirected painting such as render().
        const qreal paintDpr = painter.deviceTransform().m11();
        const QSize nativeSize = CoordinateHelper::toPhysical(pixmapRect.size(), paintDpr);
        const QRectF imageRect(QPointF(pixmapRect.topLeft()), QSizeF(nativeSize) / paintDpr);
        const QPixmap& content = pixmapForPainting(paintDpr);
        if (framed) {
            m_inlineLook->paint(painter, pixmapRect, content, exportLogicalSize());
        } else {
            painter.drawPixmap(imageRect, content, QRectF(content.rect()));
        }
    } else {
        // Draw solid background for layout mode
        painter.fillRect(pixmapRect, QColor(40, 40, 40));
    }

    // Draw annotations with the same rotation/flip transform as the pixmap
    if (!isRegionLayoutMode() && m_annotationLayer && !m_annotationLayer->isEmpty()) {
        painter.save();

        // Apply the same rotation/flip transform used for the pixmap
        // QPixmap::transformed() with rotate() rotates around origin (0,0),
        // so we need to match that transformation exactly
        if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
            QTransform transform = buildPinWindowTransform(
                pixmapRect, m_rotationAngle, m_flipHorizontal, m_flipVertical);
            painter.setTransform(transform, true);
        }

        if (m_annotationLayer->isGestureActive()
            && m_annotationLayer->hasArrowDependents(m_annotationLayer->selectedItem())) {
            const QSize annotationSize = (m_rotationAngle == 90 || m_rotationAngle == 270)
                ? QSize(height(), width()) : size();
            m_annotationLayer->drawWithDirtyRegion(painter, annotationSize,
                devicePixelRatioF(), m_annotationLayer->selectedIndex());
        } else {
            drawPinAnnotations(painter);
        }
        m_annotationLayer->snapController().draw(painter);
        m_annotationLayer->drawBindingHint(painter);

        // Draw transformation gizmo for selected text annotation
        if (auto* textItem = getSelectedTextAnnotation()) {
            TransformationGizmo::draw(painter, textItem);
        }

        // Draw transformation gizmo for selected emoji sticker.
        if (auto* emojiItem = getSelectedEmojiStickerAnnotation()) {
            TransformationGizmo::draw(painter, emojiItem);
        }

        // Draw transformation gizmo for selected shape.
        if (auto* shapeItem = getSelectedShapeAnnotation()) {
            TransformationGizmo::draw(painter, shapeItem);
        }

        // Draw transformation gizmo for selected Arrow (in transformed space)
        if (auto* arrowItem = getSelectedArrowAnnotation()) {
            TransformationGizmo::draw(painter, arrowItem);
        }

        // Draw transformation gizmo for selected Polyline (in transformed space)
        if (auto* polylineItem = getSelectedPolylineAnnotation()) {
            TransformationGizmo::draw(painter, polylineItem);
        }

        // Outlines of a multi-object selection (#370).
        if (m_multiSelection) m_multiSelection->draw(painter);

        painter.restore();
    }

    // Draw annotation preview (current stroke in progress)
    if (m_annotationMode && m_toolManager) {
        painter.save();

        // Apply the same transform to preview (matching annotation layer transform above)
        if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
            QTransform transform = buildPinWindowTransform(
                pixmapRect, m_rotationAngle, m_flipHorizontal, m_flipVertical);
            painter.setTransform(transform, true);
        }

        m_toolManager->drawCurrentPreview(painter);
        painter.restore();
    }

    if (framed) {
        WatermarkRenderer::render(painter, pixmapRect, m_watermarkSettings);
        painter.restore();
    }

    // Draw border if enabled
    if (m_showBorder && !framed) {
        int cornerRadius = effectiveCornerRadius(size());
        // Define colors inline (previously in Constants.h but only used here)
        static const QColor kBorderIndigo{88, 86, 214, 200};
        static const QColor kBorderGreen{52, 199, 89, 200};
        static const QColor kBorderAccent = [] {
            QColor c = DesignSystem::instance().accentDefault();
            c.setAlpha(200);
            return c;
        }();
        
        if (m_clickThrough) {
            // Dashed indigo border for click-through mode
            painter.setPen(QPen(kBorderIndigo, 2, Qt::DashLine));
        }
        else if (m_annotationMode) {
            // Green border for annotation mode
            painter.setPen(QPen(kBorderGreen, 2));
        }
        else {
            // Accent border
            painter.setPen(QPen(kBorderAccent, 1.5));
        }
        painter.setBrush(Qt::NoBrush);
        if (cornerRadius > 0) {
            painter.drawRoundedRect(pixmapRect.adjusted(1, 1, -1, -1), cornerRadius, cornerRadius);
        }
        else {
            painter.drawRect(pixmapRect.adjusted(1, 1, -1, -1));
        }
    }

    // Draw watermark
    if (!framed) WatermarkRenderer::render(painter, pixmapRect, m_watermarkSettings);

    // Draw loading spinner while OCR, QR or background removal runs
    if (hasSpinnerTask()) {
        QPoint center = pixmapRect.center();
        m_loadingSpinner->draw(painter, center);
    }

    // Draw live capture indicator
    if (m_isLiveMode) {
        painter.save();

        constexpr int dotRadius = kLiveIndicatorRadius;
        constexpr int margin = kLiveIndicatorMargin;
        QPointF dotCenter(margin + dotRadius, margin + dotRadius);

        // Pulsing effect based on time
        qreal pulse = kPulseBase + kPulseAmplitude * qSin(QDateTime::currentMSecsSinceEpoch() / kPulsePeriodMs);
        
        // Define live indicator colors inline
        static const QColor kLiveActive{255, 0, 0, 150};
        static const QColor kLivePaused{255, 165, 0};
        
        QColor dotColor = m_livePaused
            ? kLivePaused.darker(kPausedDarkerPercent)
            : QColor(kLiveActive.red(), kLiveActive.green(),
                kLiveActive.blue(), kMinAlpha + static_cast<int>(pulse * kAlphaRange));

        painter.setPen(Qt::NoPen);
        painter.setBrush(dotColor);
        painter.drawEllipse(dotCenter, dotRadius, dotRadius);

        painter.restore();
    }

    // Draw region layout mode overlay
    if (isRegionLayoutMode()) {
        qreal dpr = m_originalPixmap.devicePixelRatio();
        if (dpr <= 0.0) {
            dpr = 1.0;
        }
        const auto& regions = m_regionLayoutManager->regions();
        int selectedIdx = m_regionLayoutManager->selectedIndex();
        int hoveredIdx = m_regionLayoutManager->hoveredIndex();
        const QSize layoutSize = m_regionLayoutManager->canvasBounds().size();
        const QTransform layoutTransform = regionLayoutViewTransform(layoutSize);

        // Draw region images in model coordinates through the shared layout
        // view transform.
        painter.save();
        painter.setTransform(layoutTransform, true);
        for (const auto& region : regions) {
            // Source images retain their native DPR/pixels. The logical
            // placement, not the source DPR or current display zoom, sets size.
            painter.drawImage(region.rect, region.image, region.image.rect());
        }
        painter.restore();

        // Preview annotations at their pending layout positions without
        // mutating the layer until Confirm succeeds.
        drawRegionLayoutAnnotations(painter, layoutSize, false);

        // Chrome stays in widget space so handles, badges, text, and buttons
        // remain upright and usable at every content zoom/orientation.
        QVector<LayoutRegion> viewRegions = regions;
        for (auto& region : viewRegions) {
            region.rect = layoutTransform.mapRect(QRectF(region.rect)).toAlignedRect();
            region.originalRect = region.rect;
        }
        RegionLayoutRenderer::drawRegions(
            painter, viewRegions, selectedIdx, hoveredIdx, dpr);

        // Draw confirm/cancel buttons
        RegionLayoutRenderer::drawConfirmCancelButtons(
            painter, regionLayoutControlsRect(layoutSize), m_layoutModeMousePos);
    }
}

void PinWindow::enterEvent(QEnterEvent* event)
{
    if (!isRegionLayoutMode()) {
        rebuildManagedCursorAt(event->position().toPoint());
    }
    ensureHoverBar();
    syncHoverBar();
    if (m_hoverBar) m_hoverBar->pointerEntered();
    QWidget::enterEvent(event);
}

void PinWindow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    // Rotation, flip, smoothing and window-manager resizes change the size
    // without a zoom change; the bar follows (review #225-3).
    syncHoverBar();
}

QString PinWindow::liveToolTipAt(const QPoint& pos) const
{
    if (!m_isLiveMode) return {};
    const QRect dot(kLiveIndicatorMargin, kLiveIndicatorMargin,
                    2 * kLiveIndicatorRadius, 2 * kLiveIndicatorRadius);
    return dot.adjusted(-kLiveIndicatorMargin / 2, -kLiveIndicatorMargin / 2,
                        kLiveIndicatorMargin / 2, kLiveIndicatorMargin / 2).contains(pos)
        ? tr("Live Update (L to stop, P to pause)") : QString();
}

bool PinWindow::event(QEvent* event)
{
    if (m_inlineLook && m_inlineLook->imageReady() && m_inlineLook->dispatchMouse(event, this,
        m_annotationMode && m_currentToolId != ToolId::Crop && m_currentToolId != ToolId::CutOut
        && !(m_textEditor && m_textEditor->isEditing()))) return true;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // The first embedded QQuickWidget can replace the native window.
    if (event->type() == QEvent::WinIdChange && internalWinId() && m_hasPerformedInitialShow) {
        setWindowVisibleOnAllWorkspaces(this, true);
        enableHoverWhileInactive(windowHandle());
        if (m_clickThroughApplied) setWindowClickThrough(this, true);
        if (m_isLiveMode) setWindowExcludedFromCapture(this, true);
    }
#endif
    if (event->type() == QEvent::Show) {
        // The pin receives the first enter before its hover bar exists.
        // Showing again may also recreate the native view.
        enableHoverWhileInactive(windowHandle());

        // A failed or cancelled job may finish during Hide All Pins. Wait for
        // the pin to finish mapping before restoring its independent panel.
        if (m_cutoutBeautifyDraft && !m_backgroundRemovalInProgress)
            QTimer::singleShot(0, this, &PinWindow::restoreCutoutDraft);
    }
    if (event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && cancelBackgroundRemoval()) {
        event->accept();
        return true;
    }
    if (m_toolbar && m_toolbarVisible) {
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::WindowDeactivate)
            m_toolbar->clearKeyboardFocus();
        if (event->type() == QEvent::KeyPress && !m_colorPickOverlay
            && !(m_textEditor && m_textEditor->isEditing())
            && m_toolbar->handleNavigationKey(static_cast<QKeyEvent*>(event)))
            return true;
    }
    // The release that ends a drag may never arrive once the window is
    // deactivated (Alt/Cmd-Tab, a dialog taking over): do not leave the crop
    // tool stuck in it, following the hover pointer.
    if (event->type() == QEvent::WindowDeactivate) {
        cancelImageEditGesture();
    }
    switch (event->type()) {
    case QEvent::ToolTip: {
        auto* help = static_cast<QHelpEvent*>(event);
        const QString text = isVisible() ? liveToolTipAt(help->pos()) : QString();
        if (text.isEmpty()) {
            if (m_liveTooltip) m_liveTooltip->hide();
            event->ignore();
        } else {
            ensureLiveTooltip();
            m_liveTooltip->showFor(text, QRect(help->globalPos(), QSize(1, 1)), windowHandle(),
                                   SnapTray::TooltipPlacement::Below);
        }
        return true;
    }
    case QEvent::MouseMove:
        if (m_liveTooltip && liveToolTipAt(static_cast<QMouseEvent*>(event)->position().toPoint()).isEmpty())
            m_liveTooltip->hide();
        break;
    case QEvent::Leave:
    case QEvent::Hide:
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
    case QEvent::KeyPress:
    case QEvent::WindowDeactivate:
        if (m_liveTooltip) m_liveTooltip->hide();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void PinWindow::ensureLiveTooltip()
{
    if (m_liveTooltip) return;
    m_liveTooltip = new SnapTray::ToolbarTooltipController(this);
    m_liveTooltip->setAssociatedWidget(this);
}

void PinWindow::leaveEvent(QEvent* event)
{
    if (m_hoverBar) m_hoverBar->pointerLeft();
    if (auto* measureHandler = measureToolHandler(); measureHandler && measureHandler->clearHover()) {
        update();
    }
    QWidget::leaveEvent(event);
}

void PinWindow::focusInEvent(QFocusEvent* event)
{
    QWidget::focusInEvent(event);
    // Keyboard users reach the same controls (#225).
    if (event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason) {
        ensureHoverBar();
        syncHoverBar();
        if (m_hoverBar) m_hoverBar->showNow();
    }
}

void PinWindow::ensureHoverBar()
{
    if (m_hoverBar) return;
    m_hoverBarViewModel = new PinHoverBarViewModel(this);
    m_hoverBar = new PinHoverBar(m_hoverBarViewModel, windowHandle(), this);
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::zoomRequested, this, &PinWindow::applyUserZoom);
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::opacityRequested, this, &PinWindow::applyUserOpacity);
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::annotateRequested, this, [this] {
        if (!m_toolbar) initializeAnnotationComponents();
        showToolbar();
    });
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::moreRequested, this, [this] {
        if (!m_contextMenu) createContextMenu();
        refreshContextMenuState();
        m_contextMenu->popup(m_hoverBar->barGeometry().topLeft());
    });
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::pauseRequested, this, &PinWindow::pauseLiveCapture);
    connect(m_hoverBarViewModel, &PinHoverBarViewModel::resumeRequested, this, &PinWindow::resumeLiveCapture);
}

bool PinWindow::hoverBarSuppressed() const
{
    return m_isDragging || m_isResizing || m_toolbarVisible || isRegionLayoutMode() || m_clickThrough
        || !PinWindowSettingsManager::instance().loadShowHoverControls();
}

void PinWindow::syncHoverBar()
{
    if (!m_hoverBar) return;
    // The native window can be recreated (see hideEvent); follow it.
    m_hoverBar->setOwner(windowHandle());
    m_hoverBarViewModel->setValues(m_zoomLevel, minimumPinWindowZoom(transformedContentLogicalSize()), m_opacity);
    m_hoverBarViewModel->setStatus(!m_isLiveMode ? PinHoverBarViewModel::None
                                   : m_livePaused ? PinHoverBarViewModel::Paused
                                                  : PinHoverBarViewModel::Live);
    m_hoverBar->setPinGeometry(QRect(mapToGlobal(QPoint(0, 0)), size()));
    m_hoverBar->setPinVisible(isVisible());
    m_hoverBar->setSuppressed(hoverBarSuppressed());
}

void PinWindow::mousePressEvent(QMouseEvent* event)
{
    if (isGlobalPosOverFloatingUi(event->globalPosition().toPoint())) {
        return;
    }

#ifdef Q_OS_LINUX
    if (!hasFocus()) {
        if (!isActiveWindow()) {
            activateWindow();
            raise();
        }
        requestNativeWindowFocus(this);
        setFocus(Qt::MouseFocusReason);
    }
#endif

    if (event->button() == Qt::LeftButton) {
        m_consumeNextToolRelease = false;

        // 0. Handle Region Layout Mode interactions
        if (isRegionLayoutMode()) {
            const QPoint viewPos = event->position().toPoint();
            const QPoint pos = regionLayoutPositionFromWidget(event->position());
            const QRect controlsRect = regionLayoutControlsRect(
                m_regionLayoutManager->canvasBounds().size());

            // Check confirm/cancel button clicks
            if (RegionLayoutRenderer::confirmButtonRect(controlsRect).contains(viewPos)) {
                exitRegionLayoutMode(true);
                return;
            }
            if (RegionLayoutRenderer::cancelButtonRect(controlsRect).contains(viewPos)) {
                exitRegionLayoutMode(false);
                return;
            }

            // Check for resize handle hit on selected region
            const ResizeHandler::Edge handle = regionLayoutHandleAtWidget(viewPos);
            if (handle != ResizeHandler::Edge::None) {
                m_regionLayoutManager->startResize(handle, pos);
                return;
            }

            // Check for region hit
            int regionIdx = m_regionLayoutManager->hitTestRegion(pos);
            if (regionIdx >= 0) {
                m_regionLayoutManager->selectRegion(regionIdx);
                m_regionLayoutManager->startDrag(pos);
                return;
            }

            // Click on empty space - deselect
            m_regionLayoutManager->selectRegion(-1);
            return;
        }

        // 1. First handle inline text editing (finish/cancel when clicking outside)
        if (handleTextEditorPress(event->pos())) {
            return;
        }

        // Shift+click and group drags of several annotations (#370). The pin
        // has no marquee: an empty-space drag moves the window or draws.
        // An open polyline takes its next point, Shift-constrained or not.
        if (m_annotationMode && m_multiSelection && !isImageEditToolActive()
            && m_currentToolId != ToolId::Eraser
            && !(m_toolManager && m_toolManager->isDrawing())
            && m_multiSelection->handlePress(mapToOriginalCoords(event->pos()), event->modifiers(), false)) {
            if (m_multiSelection->isActive()) {
                CursorManager::instance().setInputStateForWidget(this, InputState::Moving);
            }
            // A Shift+click only changes the selection: its release must not
            // place an emoji or step badge.
            m_consumeNextToolRelease = true;
            update();
            return;
        }

        // The crop draft owns every press: its handles and body must not be
        // taken by an annotation lying under them (#358).
        if (isImageEditToolActive()) {
            m_annotationLayer->clearSelection();
            m_toolManager->handleMousePress(mapToOriginalCoords(event->position()), event->modifiers());
            refreshCropCursor();
            return;
        }

        // Erasing must take precedence over selecting or transforming existing items.
        if (m_annotationMode && m_currentToolId == ToolId::Eraser && m_toolManager) {
            m_annotationLayer->clearSelection();
            m_toolManager->handleMousePress(mapToOriginalCoords(event->position()), event->modifiers());
            return;
        }

        if (m_annotationMode && m_toolManager && m_toolManager->isDrawing()) {
            m_toolManager->handleMousePress(mapToOriginalCoords(event->position()), event->modifiers());
            return;
        }

        // 2. Handle gizmo interaction (scale/rotate selected text)
        if (m_annotationMode && handleGizmoPress(event->pos())) {
            return;
        }

        // 3. Handle clicking on existing text annotations
        if (m_annotationMode && handleTextAnnotationPress(event->pos())) {
            return;
        }

        // 3.5 Handle emoji sticker interaction before clearing selection.
        if (m_annotationMode && handleEmojiStickerAnnotationPress(event->pos())) {
            return;
        }

        // 3.6 Handle selected shape interaction before selection clearing.
        // Shape rotation handles live outside the shape body, so clearing first
        // would make those handles unreachable.
        if (m_annotationMode &&
            m_annotationLayer &&
            getSelectedShapeAnnotation() &&
            m_toolManager &&
            m_toolManager->handleShapeInteractionPress(
                mapToOriginalCoords(event->pos()), event->modifiers())) {
            return;
        }

        // 4. Clear active annotation selection if clicking elsewhere.
        bool clearedSelectedEmojiInEmojiTool = false;
        if (m_annotationMode && m_annotationLayer && m_annotationLayer->selectedIndex() >= 0) {
            if (m_currentToolId == ToolId::EmojiSticker) {
                clearedSelectedEmojiInEmojiTool =
                    dynamic_cast<EmojiStickerAnnotation*>(m_annotationLayer->selectedItem()) != nullptr;
            }
            m_annotationLayer->clearSelection();
            update();
        }

        // 5. In annotation mode with a drawing tool
        if (m_annotationMode && isAnnotationTool(m_currentToolId)) {
            // Text tool: start new text editing
            if (m_currentToolId == ToolId::Text && m_textAnnotationEditor) {
                m_textAnnotationEditor->startEditing(mapToOriginalCoords(event->pos()), rect(), m_annotationColor);
                update();
                return;
            }

            // Check for Arrow annotation interaction (original coords handled inside)
            if (handleArrowAnnotationPress(event->pos())) {
                return;
            }

            // Check for Polyline annotation interaction (original coords handled inside)
            if (handlePolylineAnnotationPress(event->pos())) {
                return;
            }

            // Check shape interaction after arrow/polyline so top-most handles win.
            if (m_toolManager &&
                m_toolManager->handleShapeInteractionPress(
                    mapToOriginalCoords(event->pos()), event->modifiers())) {
                return;
            }

            // Other annotation tools route to ToolManager
            if (m_toolManager) {
                if (clearedSelectedEmojiInEmojiTool) {
                    // Keep this click for deselection only; do not place a new emoji on release.
                    m_consumeNextToolRelease = true;
                }
                // Transform display coordinates to original image coordinates
                // This is needed because annotations are stored in original space
                // but rendered with rotation/flip transforms applied
                m_toolManager->handleMousePress(mapToOriginalCoords(event->position()), event->modifiers());
                return;
            }
        }

        ResizeHandler::Edge edge = m_resizeHandler->getEdgeAt(event->pos(), size());

        if (edge != ResizeHandler::Edge::None) {
            if (rejectStretchedMosaics()) return;
            // Start resizing
            m_isResizing = true;
            m_resizeHandler->startResize(edge, event->globalPosition().toPoint(), size(), pos());
            syncHoverBar();
        }
        else {
            // Start dragging
            m_isDragging = true;
            m_dragStartPos = event->globalPosition().toPoint() - frameGeometry().topLeft();
            m_hasPendingDragPosition = false;
            if (m_dragMoveTimer) {
                m_dragMoveTimer->start();
            }
            CursorManager::instance().setDragStateForWidget(this, DragState::WidgetDrag);
            syncHoverBar();
        }
    }
}

void PinWindow::mouseMoveEvent(QMouseEvent* event)
{
    if (m_annotationLayer) m_annotationLayer->snapController().setInputModifiers(event->modifiers());
    if (isGlobalPosOverFloatingUi(event->globalPosition().toPoint())) {
        syncFloatingUiCursor();
        return;
    }

    // Handle Region Layout Mode
    if (isRegionLayoutMode()) {
        const QPointF local = mapFromGlobal(event->globalPosition());
        const QPoint viewPos = local.toPoint();
        const QPoint pos = regionLayoutPositionFromWidget(local);
        m_layoutModeMousePos = viewPos;  // View-space position for fixed chrome

        if (m_regionLayoutManager->isDragging() || m_regionLayoutManager->isResizing()) {
            // Growing a flipped or rotated canvas moves its model origin in
            // the widget. Keep that origin fixed on screen so the next move
            // maps the same pointer position to the same model point.
            const auto origin = [this] {
                return regionLayoutViewTransform(m_regionLayoutManager->canvasBounds().size()).map(QPoint());
            };
            const QPoint previousOrigin = origin();
            if (m_regionLayoutManager->isDragging()) {
                m_regionLayoutManager->updateDrag(pos);
            } else {
                m_regionLayoutManager->updateResize(pos, event->modifiers().testFlag(Qt::ShiftModifier));
            }
            const QPoint adjustment = previousOrigin - origin();
            if (!adjustment.isNull()) move(this->pos() + adjustment);
            return;
        }

        // Update hover state
        int hoveredRegion = m_regionLayoutManager->hitTestRegion(pos);
        m_regionLayoutManager->setHoveredIndex(hoveredRegion);

        // Update cursor based on what's under the mouse
        const ResizeHandler::Edge handle = regionLayoutHandleAtWidget(viewPos);
        CursorStyleSpec layoutSpec = CursorStyleSpec::fromShape(Qt::ArrowCursor);
        if (handle != ResizeHandler::Edge::None) {
            layoutSpec = layoutResizeCursorSpec(
                handle,
                regionLayoutViewTransform(
                    m_regionLayoutManager->canvasBounds().size()));
        } else if (hoveredRegion >= 0) {
            layoutSpec = CursorStyleSpec::fromShape(Qt::SizeAllCursor);
        } else {
            layoutSpec = CursorStyleSpec::fromShape(Qt::ArrowCursor);
        }

        auto& authority = CursorAuthority::instance();
        authority.submitWidgetRequest(
            this,
            QStringLiteral("pin.layout"),
            CursorRequestSource::LayoutMode,
            layoutSpec);
        if (authority.modeForWidget(this) == CursorSurfaceMode::Authority) {
            CursorManager::instance().reapplyCursorForWidget(this);
        } else {
            CursorPlatformApplier::applyWidgetCursor(this, layoutSpec);
        }

        update();
        return;
    }

    CursorAuthority::instance().clearWidgetRequest(this, QStringLiteral("pin.layout"));

    if (m_multiSelection && m_multiSelection->handleMove(mapToOriginalCoords(event->pos()), event->buttons())) {
        if (!m_multiSelection->isActive()) {
            CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
            updateAnnotationCursor(event->pos());
            updateUndoRedoState();
        }
        update();
        return;
    }

    // Handle confirm mode text dragging
    if (m_textEditor && m_textEditor->isConfirmMode() && m_textEditor->isDragging()) {
        m_textEditor->handleMouseMove(event->pos());
        update();
        return;
    }

    // Handle TextAnnotationEditor transformation (rotate/scale)
    if (m_textAnnotationEditor && m_textAnnotationEditor->isTransforming()) {
        m_textAnnotationEditor->updateTransformation(mapToOriginalCoords(event->pos()));
        requestLocalizedToolRepaint();
        return;
    }

    // Handle TextAnnotationEditor dragging
    if (m_textAnnotationEditor && m_textAnnotationEditor->isDragging()) {
        m_textAnnotationEditor->updateDragging(mapToOriginalCoords(event->pos()));
        requestLocalizedToolRepaint();
        return;
    }

    // Handle Emoji sticker dragging/scaling/rotating
    if (m_isEmojiDragging || m_isEmojiScaling || m_isEmojiRotating) {
        handleEmojiStickerAnnotationMove(event->pos());
        return;
    }

    if (m_toolManager &&
        m_toolManager->handleShapeInteractionMove(
            mapToOriginalCoords(event->pos()), event->modifiers())) {
        return;
    }

    // Handle Arrow dragging
    if (m_isArrowDragging) {
        handleArrowAnnotationMove(event->pos());
        return;
    }

    // Handle Polyline dragging
    if (m_isPolylineDragging) {
        handlePolylineAnnotationMove(event->pos());
        return;
    }

    // The crop tool also follows a hovering pointer, for its handle cursors.
    if (isImageEditToolActive() && !m_isResizing && !m_isDragging) {
        m_toolManager->handleMouseMove(mapToOriginalCoords(event->position()), event->modifiers());
        refreshCropCursor();
        return;
    }

    // In annotation mode with active drawing, route to ToolManager
    if (m_annotationMode && m_toolManager && m_toolManager->isDrawing()) {
        m_toolManager->handleMouseMove(mapToOriginalCoords(event->position()), event->modifiers());
        return;
    }

    if (m_isResizing) {
        QSize newSize;
        QPoint newPos;
        m_resizeHandler->updateResize(event->globalPosition().toPoint(), newSize, newPos);

        // Use cached transform (performance optimization)
        ensureTransformCacheValid();

        // Use transformed dimensions for zoom calculation
        QSize transformedLogicalSize = logicalSizeFromPixmap(m_transformedCache);
        qreal scaleX = static_cast<qreal>(newSize.width()) / transformedLogicalSize.width();
        qreal scaleY = static_cast<qreal>(newSize.height()) / transformedLogicalSize.height();
        m_zoomLevel = qMin(scaleX, scaleY);

        // Use FastTransformation during resize for responsiveness.
        // Rebuild mosaic sources and annotation caches only when resize finishes.
        if (newSize != size()) closeStaleImageExport();
        m_displayPixmap = buildDisplayPixmap(newSize, Qt::FastTransformation);

        // Schedule high-quality update after resize ends
        m_pendingHighQualityUpdate = true;
        m_resizeFinishTimer->start(150);  // Resize debounce

        // Apply new size and position
        setFixedSize(newSize);
        move(newPos);
        syncCropHandlerImageSize();
        update();

        showZoomBadge();
        syncHoverBar();

    }
    else if (m_isDragging) {
        const QPoint target = event->globalPosition().toPoint() - m_dragStartPos;
        if (m_dragMoveTimer) {
            m_pendingDragPosition = target;
            m_hasPendingDragPosition = true;
        } else {
            move(target);
        }
    }
    else {
        auto& cm = CursorManager::instance();
        // Only update resize cursor when NOT in annotation mode
        // In annotation mode, keep the tool cursor (set by updateCursorForTool)
        if (!m_annotationMode) {
            ResizeHandler::Edge edge = m_resizeHandler->getEdgeAt(event->pos(), size());
            if (edge != ResizeHandler::Edge::None) {
                cm.setHoverTargetForWidget(this, HoverTarget::WindowEdge, static_cast<int>(edge));
            } else {
                cm.setHoverTargetForWidget(this, HoverTarget::None);
            }
        } else {
            // In annotation mode, check for annotation hovers
            // updateAnnotationCursor uses state-driven API and handles cursor automatically
            updateAnnotationCursor(event->pos());
            // Auto measure follows a hovering pointer (#348).
            if (isMeasureHoverActive()) {
                m_toolManager->handleMouseMove(measureHoverToolPosition(event->position()),
                                               event->modifiers());
            }
        }
    }
}

void PinWindow::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_annotationLayer) m_annotationLayer->snapController().setInputModifiers(event->modifiers());
    // Qt keeps an implicit mouse grab for a press that started on this widget.
    // A release over a floating toolbar must still finish that interaction;
    // only suppress new single-click tool actions over the floating UI.
    const bool overFloatingUi =
        isGlobalPosOverFloatingUi(event->globalPosition().toPoint());

    if (event->button() == Qt::LeftButton) {
        // Handle Region Layout Mode
        if (isRegionLayoutMode()) {
            if (m_regionLayoutManager->isDragging()) {
                m_regionLayoutManager->finishDrag();
            }
            if (m_regionLayoutManager->isResizing()) {
                m_regionLayoutManager->finishResize();
            }
            keepRegionLayoutControlsOnScreen();
            return;
        }

        if (m_multiSelection && m_multiSelection->handleRelease(mapToOriginalCoords(event->pos()))) {
            CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
            updateUndoRedoState();
            update();
            return;
        }

        // Handle confirm mode text dragging end
        if (m_textEditor && m_textEditor->isDragging()) {
            m_textEditor->handleMouseRelease(event->pos());
            update();
            return;
        }

        // Handle TextAnnotationEditor transformation/dragging end
        if (m_textAnnotationEditor) {
            if (m_textAnnotationEditor->isTransforming()) {
                if (m_textAnnotationEditor->activeHandle() == GizmoHandle::Body)
                    m_textAnnotationEditor->updateTransformation(mapToOriginalCoords(event->pos()));
                m_textAnnotationEditor->finishTransformation();
                updateUndoRedoState();
                update();
                return;
            }
            if (m_textAnnotationEditor->isDragging()) {
                m_textAnnotationEditor->updateDragging(mapToOriginalCoords(event->pos()));
                m_textAnnotationEditor->finishDragging();
                updateUndoRedoState();
                update();
                return;
            }
        }

        // Handle emoji sticker release
        if (handleEmojiStickerAnnotationRelease(event->pos())) {
            return;
        }

        if (m_toolManager &&
            m_toolManager->handleShapeInteractionRelease(
                mapToOriginalCoords(event->pos()), event->modifiers())) {
            updateUndoRedoState();
            update();
            return;
        }

        // Handle Arrow release
        if (handleArrowAnnotationRelease(event->pos())) {
            return;
        }

        // Handle Polyline release
        if (handlePolylineAnnotationRelease(event->pos())) {
            return;
        }

        if (m_consumeNextToolRelease) {
            m_consumeNextToolRelease = false;
            return;
        }

        // In annotation mode, route to ToolManager
        if (m_annotationMode && m_toolManager) {
            // For drawing tools: only route if actively drawing
            // For single-click tools (Emoji, StepBadge): always route release
            const bool isSingleClickTool = !overFloatingUi &&
                (m_currentToolId == ToolId::EmojiSticker ||
                 m_currentToolId == ToolId::StepBadge);

            if (m_toolManager->isDrawing() || isSingleClickTool) {
                const AnnotationItem* previousLastItem = nullptr;
                if (m_annotationLayer && m_annotationLayer->itemCount() > 0) {
                    previousLastItem = m_annotationLayer->itemAt(
                        static_cast<int>(m_annotationLayer->itemCount() - 1));
                }
                m_toolManager->handleMouseRelease(mapToOriginalCoords(event->position()), event->modifiers());
                if (isImageEditToolActive()) {
                    refreshCropCursor();
                }
                if (m_currentToolId == ToolId::EmojiSticker) {
                    compensateNewestEmojiIfNeeded(previousLastItem);
                } else if (m_currentToolId == ToolId::StepBadge) {
                    compensateNewestStepBadgeIfNeeded(previousLastItem);
                }
                updateUndoRedoState();
                return;
            }
        }

        if (m_isResizing) {
            m_isResizing = false;
            m_resizeHandler->finishResize();
            syncHoverBar();
            // Flush even if the debounce already fired while the mouse was held.
            onResizeFinished();
            rebuildManagedCursorAt(event->pos());
        }
        if (m_isDragging) {
            if (m_dragMoveTimer) {
                // The release may arrive before the next tick, and can contain
                // a newer position than the last mouse move.
                m_pendingDragPosition = event->globalPosition().toPoint() - m_dragStartPos;
                m_hasPendingDragPosition = true;
                applyPendingDragPosition();
            }
            endWindowDrag();
            rebuildManagedCursorAt(mapFromGlobal(event->globalPosition().toPoint()));
        }
        if (m_clickThrough) {
            updateClickThroughForCursor();
        }
    }
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        // Double-clicking the crop draft applies it; elsewhere it does
        // nothing, rather than closing the pin in the middle of a crop (#358).
        if (isCropToolActive()) {
            // Qt delivers the second press before this event, so the tool is
            // already in a (sub-threshold) drag: abandon it either way.
            CropToolHandler* cropHandler = cropToolHandler();
            const bool inside =
                cropHandler && cropHandler->draftContains(mapToOriginalCoords(event->position()));
            cancelImageEditGesture();
            if (inside) {
                commitCropDraft();
            }
            return;
        }
        // The same for the cut-out band (#371).
        if (isCutOutToolActive()) {
            CutOutToolHandler* cutOutHandler = cutOutToolHandler();
            const bool inside =
                cutOutHandler && cutOutHandler->draftContains(mapToOriginalCoords(event->position()));
            cancelImageEditGesture();
            if (inside) {
                commitCutOutDraft();
            }
            return;
        }

        // In annotation mode with active drawing, forward to tool handler
        // (e.g., polyline mode uses double-click to finish drawing)
        if (m_annotationMode && m_toolManager && m_toolManager->isDrawing()) {
            m_toolManager->handleDoubleClick(mapToOriginalCoords(event->pos()));
            update();
            return;
        }

        // Check if double-click is on a text annotation (for re-editing)
        if (m_annotationMode && m_annotationLayer) {
            int hitIndex = m_annotationLayer->hitTestText(mapToOriginalCoords(event->pos()));
            if (hitIndex >= 0) {
                m_annotationLayer->setSelectedIndex(hitIndex);
                m_consumeNextToolRelease = true;
                m_textAnnotationEditor->startReEditing(hitIndex, m_annotationColor);
                update();
                return;
            }
        }

        // Otherwise, close the window (default behavior)
        close();
    }
}

void PinWindow::wheelEvent(QWheelEvent* event)
{
    if (isRegionLayoutMode()) {
        event->accept();
        return;
    }

    const int verticalDelta = event->angleDelta().y();
    if (verticalDelta == 0) {
        event->ignore();
        return;
    }

    // Ctrl+Wheel = Opacity adjustment
    if (event->modifiers() & Qt::ControlModifier) {
        adjustOpacityByStep(verticalDelta > 0 ? 1 : -1);
        event->accept();
        return;
    }

    // Plain wheel = Zoom (anchored at top-left corner)
    const qreal zoomStep = PinWindowSettingsManager::instance().loadZoomStep();
    qreal oldZoom = m_zoomLevel;
    qreal newZoom = (verticalDelta > 0)
        ? m_zoomLevel + zoomStep
        : m_zoomLevel - zoomStep;
    newZoom = qBound(minimumPinWindowZoom(transformedContentLogicalSize()), newZoom, 5.0);

    if (qFuzzyCompare(oldZoom, newZoom)) {
        event->accept();
        return;
    }

    // Keep top-left corner fixed - no position adjustment needed
    applyUserZoom(newZoom);
    event->accept();
}

void PinWindow::contextMenuEvent(QContextMenuEvent* event)
{
    if (isRegionLayoutMode()) {
        event->accept();
        return;
    }

    // Lazy-create context menu on first right-click to improve initial window creation performance
    if (!m_contextMenu) {
        createContextMenu();
    }
    refreshContextMenuState();

    // Use popup() instead of exec() to avoid blocking the event loop.
    // This prevents UI freeze when global hotkeys (like F2) are pressed
    // while the context menu is open.
    m_contextMenu->popup(event->globalPos());
}

void PinWindow::refreshContextMenuState()
{
    refreshMoveToScreenMenu();
    refreshSendToDeviceMenu();
    for (auto* action : m_outputActions) action->setEnabled(!m_backgroundRemovalInProgress);

    if (m_arrangeMenu) {
        const bool hasSelection = m_annotationMode && m_annotationLayer && m_styleEditor
            && m_annotationLayer->selectedIndex() >= 0;
        m_arrangeMenu->menuAction()->setVisible(hasSelection);
        for (QAction* action : m_arrangeMenu->actions()) {
            const auto move = static_cast<AnnotationLayer::ZOrderMove>(action->data().toInt());
            action->setEnabled(hasSelection && m_annotationLayer->zOrderTargetIndex(move) >= 0);
        }
    }

    // Update Show Toolbar checked state
    if (m_showToolbarAction) {
        m_showToolbarAction->setChecked(m_toolbarVisible);
    }

    if (m_adjustRegionLayoutAction) {
        const bool canAdjustLayout = m_hasMultiRegionData && !m_isLiveMode;
        m_adjustRegionLayoutAction->setVisible(canAdjustLayout);
        m_adjustRegionLayoutAction->setEnabled(canAdjustLayout);
    }

    if (m_mergePinsAction) {
        m_mergePinsAction->setEnabled(eligibleMergePinCount() >= 2);
    }

    // Update live mode menu items based on current state
    if (m_startLiveAction) {
        const auto& capabilities = PlatformFeatures::instance().capabilities();
        bool canStartLive = capabilities.supportsLiveCapture
            && !m_sourceRegion.isEmpty() && m_sourceScreen;
        m_startLiveAction->setEnabled(canStartLive || m_isLiveMode);
        m_startLiveAction->setText(!capabilities.supportsLiveCapture
            ? capabilities.liveCaptureUnavailableReason
            : m_isLiveMode ? tr("Stop Live Update") : tr("Start Live Update"));
    }
    if (m_pauseLiveAction) {
        m_pauseLiveAction->setVisible(m_isLiveMode);
        m_pauseLiveAction->setText(m_livePaused ? tr("Resume Live Update") : tr("Pause Live Update"));
    }
    if (m_fpsMenu) {
        // Use menuAction() to control visibility - direct setVisible on QMenu causes positioning issues
        m_fpsMenu->menuAction()->setVisible(m_isLiveMode);
        // Update checked state for current frame rate
        for (QAction* action : m_fpsMenu->actions()) {
            action->setChecked(action->data().toInt() == m_captureFrameRate);
        }
    }

    refreshInfoMenu();
}

void PinWindow::keyPressEvent(QKeyEvent* event)
{
    // The floating toolbar doesn't take focus. Route its menu key through the host.
    if (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier
        && m_toolbarVisible && m_toolbar && !m_toolbar->viewModel()->suggestedTools().isEmpty()
        && !(m_textEditor && m_textEditor->isEditing())) {
        event->accept();
        if (!event->isAutoRepeat())
            emit m_toolbar->viewModel()->suggestionsRequested();
        return;
    }
    if (event->key() == Qt::Key_Alt && m_annotationLayer && m_annotationLayer->snapController().active()) {
        m_annotationLayer->snapController().setSuspended(true);
        update();
        event->accept();
        return;
    }

    // Handle text editor state first (like RegionSelector)
    if (m_textEditor && m_textEditor->isEditing()) {
        if (event->key() == Qt::Key_Escape) {
            m_textEditor->cancelEditing();
            return;
        }
        if (m_textEditor->isConfirmMode()) {
            // In confirm mode: Enter finishes editing
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
                m_textEditor->finishEditing();  // Emits editingFinished signal
                return;
            }
        }
        else {
            // In typing mode: Ctrl+Enter or Shift+Enter enters confirm mode
            if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
                (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))) {
                if (!m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
                    m_textEditor->enterConfirmMode();
                }
                return;
            }
        }
        // Let other keys pass through to text editor
        return;
    }

    // Handle Region Layout Mode
    if (isRegionLayoutMode()) {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            exitRegionLayoutMode(true);  // Confirm
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            exitRegionLayoutMode(false);  // Cancel
            event->accept();
            return;
        }
        // Ignore other keys in layout mode
        return;
    }

    if (handleCropDraftKey(event) || handleCutOutDraftKey(event)) {
        event->accept();
        return;
    }

    // Multi-object selection keys (#370): Esc, Select All, Delete, and arrow
    // nudges of a group. Arrows follow the screen through rotation and flips.
    // Esc is handled in order below, after an open polyline and a running
    // background removal.
    if (m_annotationMode && m_multiSelection && !isImageEditToolActive()
        && event->key() != Qt::Key_Escape
        && m_multiSelection->handleKey(event, [this](const QPoint& step) {
               return buildOrientationLinearTransform(m_rotationAngle, m_flipHorizontal, m_flipVertical)
                   .inverted().map(QPointF(step));
           })) {
        updateUndoRedoState();
        update();
        event->accept();
        return;
    }

    // Spacebar toggles toolbar
    if (event->key() == Qt::Key_Space) {
        toggleToolbar();
        event->accept();
        return;
    }

    // Escape handling
    if (event->key() == Qt::Key_Escape) {
        // A background removal still running is cancelled, not the pin closed.
        if (cancelBackgroundRemoval()) {
            event->accept();
            return;
        }

        // Escape during a drag puts the annotation back (#237).
        if (cancelAnnotationGesture()) {
            event->accept();
            return;
        }

        // Try to handle escape in tool first (e.g. finish polyline)
        if (m_toolManager && m_toolManager->handleEscape()) {
            event->accept();
            return;
        }

        // Then Esc ends a group selection (#370), before it hides the toolbar.
        if (m_annotationMode && m_multiSelection && m_multiSelection->handleKey(event)) {
            update();
            event->accept();
            return;
        }

        if (m_toolbarVisible) {
            hideToolbar();
            event->accept();
            return;
        }
        close();
        return;
    }

    // I picks a color from the pinned image (#271).
    if (m_annotationMode && event->key() == Qt::Key_I && !event->modifiers()
        && m_subToolbar && m_subToolbar->viewModel()->showColorSection()) {
        startColorPick();
        event->accept();
        return;
    }

    // Undo/Redo in annotation mode
    if (m_annotationMode && m_annotationLayer) {
        if (event->matches(QKeySequence::Undo)) {
            handleToolbarUndo();
            event->accept();
            return;
        }
        if (event->matches(QKeySequence::Redo)) {
            handleToolbarRedo();
            event->accept();
            return;
        }
        // Drawing order (#268). With an annotation selected, Cmd/Ctrl+] is
        // Bring Forward rather than Reset Opacity; plain ] and [ stay opacity.
        if (m_styleEditor && m_styleEditor->handleZOrderKey(event)) {
            update();
            event->accept();
            return;
        }
    }

    // Live capture shortcuts
    // L - Toggle live mode (start/stop)
    if (event->key() == Qt::Key_L && !m_sourceRegion.isEmpty()) {
        if (m_isLiveMode) {
            stopLiveCapture();
        }
        else {
            startLiveCapture();
        }
        event->accept();
        return;
    }

    // P - Pause/Resume live capture (only when live mode is active)
    if (event->key() == Qt::Key_P && m_isLiveMode) {
        if (m_livePaused) {
            resumeLiveCapture();
        }
        else {
            pauseLiveCapture();
        }
        event->accept();
        return;
    }

    // Zoom and resets (#225). Ctrl/Cmd+] resets opacity; plain ] steps it.
    const bool command = event->modifiers() & Qt::ControlModifier;
    if (event->matches(QKeySequence::ZoomIn) || (command && event->key() == Qt::Key_Equal)) {
        zoomByStep(1);
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::ZoomOut) || (command && event->key() == Qt::Key_Minus)) {
        zoomByStep(-1);
        event->accept();
        return;
    }
    if (command && event->key() == Qt::Key_0) {
        resetZoom();
        event->accept();
        return;
    }
    if (command && event->key() == Qt::Key_BracketRight) {
        resetOpacity();
        event->accept();
        return;
    }

    // Rotation and flip shortcuts
    if (event->key() == Qt::Key_1) {
        rotateRight();
        event->accept();
        return;
    }
    else if (event->key() == Qt::Key_2) {
        rotateLeft();
        event->accept();
        return;
    }
    else if (event->key() == Qt::Key_3) {
        flipHorizontal();
        event->accept();
        return;
    }
    else if (event->key() == Qt::Key_4) {
        flipVertical();
        event->accept();
        return;
    }
    else if (event->key() == Qt::Key_BracketRight) {
        adjustOpacityByStep(1);
        event->accept();
        return;
    }
    else if (event->key() == Qt::Key_BracketLeft) {
        adjustOpacityByStep(-1);
        event->accept();
        return;
    }

    if (event->matches(QKeySequence::Save)) {
        saveToFile();
    }
    else if (event->matches(QKeySequence::Copy)) {
        copyToClipboard();
    }
    else {
        QWidget::keyPressEvent(event);
    }
}

bool PinWindow::EditSnapshot::operator==(const EditSnapshot& other) const
{
    if (appearance.has_value() != other.appearance.has_value()) return false;
    if (appearance && (!(SnapTray::FrameStyle::fromBeautify(*appearance)
                          == SnapTray::FrameStyle::fromBeautify(*other.appearance))
        || appearance->backgroundImageData != other.appearance->backgroundImageData)) return false;
    if (rotation != other.rotation || flipHorizontal != other.flipHorizontal
        || annotations != other.annotations) {
        return false;
    }
    // Live frames advance without an edit. Undo normally restores the same
    // backing store, while independently repeating a crop creates a new one.
    return (uneditedFrame && other.uneditedFrame) || image.cacheKey() == other.image.cacheKey()
        || (image.devicePixelRatio() == other.image.devicePixelRatio()
            && image.size() == other.image.size() && image.toImage() == other.image.toImage());
}

PinWindow::EditSnapshot PinWindow::editSnapshot() const
{
    EditSnapshot state;
    state.image = m_originalPixmap;
    if (m_inlineLook) state.appearance = m_inlineLook->draftSettings();
    state.uneditedFrame = m_originalPixmap.cacheKey() == m_uneditedImageKey;
    // A vertical flip is a half-turn followed by a horizontal flip.
    state.rotation = (m_rotationAngle + (m_flipVertical ? 180 : 0)) % 360;
    state.flipHorizontal = m_flipHorizontal != m_flipVertical;
    if (m_annotationLayer && !m_annotationLayer->isEmpty()) {
        state.annotations = SnapTray::annotationEditSnapshot(*m_annotationLayer, m_mosaicScale);
    }
    return state;
}

bool PinWindow::hasUnsavedEdits() const
{
    return (m_regionLayoutManager && m_regionLayoutManager->hasPendingChanges())
        || !m_savedEdits || !(*m_savedEdits == editSnapshot());
}

PinWindow::FileSaveOutcome PinWindow::waitForActiveExport()
{
    FileSaveOutcome outcome = FileSaveOutcome::NoFileSave;
    if (m_exportRunner->isBusy()) {
        QEventLoop loop;
        connect(m_exportRunner.get(), &SnapTray::PinExportRunner::finished, &loop,
                [&](SnapTray::PinExportRequest::Destination destination, bool success) {
            if (destination == SnapTray::PinExportRequest::Destination::ExactFile
                || destination == SnapTray::PinExportRequest::Destination::UniqueFile) {
                outcome = success ? FileSaveOutcome::Saved : FileSaveOutcome::Failed;
            }
            loop.quit();
        });
        m_toast->showToast(SnapTray::QmlToast::Level::Info, tr("Still exporting the previous image"));
        const bool enabled = isEnabled();
        setEnabled(false);
        loop.exec();
        setEnabled(enabled);
        finishPendingTextEdit();
    }
    return outcome;
}

void PinWindow::finishPendingPolyline()
{
    if (m_toolManager && m_toolManager->currentTool() == ToolId::Arrow && m_toolManager->isDrawing()) {
        m_toolManager->handleDoubleClick(mapToOriginalCoords(mapFromGlobal(QCursor::pos())));
    }
}

void PinWindow::finishPendingTextEdit()
{
    if (!m_textEditor || !m_textEditor->isEditing()) {
        return;
    }
    if (m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
        m_textEditor->cancelEditing();
    } else {
        m_textEditor->finishEditing();
    }
}

bool PinWindow::confirmClose()
{
    if (m_confirmingClose || m_choosingSavePath) {
        return false;
    }
    QScopedValueRollback<bool> confirming(m_confirmingClose, true);
    finishPendingTextEdit();
    finishPendingPolyline();
    const auto pending = waitForActiveExport();
    if (pending != FileSaveOutcome::NoFileSave) {
        return pending == FileSaveOutcome::Saved && !hasUnsavedEdits();
    }
    if (!hasUnsavedEdits()) {
        return true;
    }
    PinClosePrompt prompt;
    int choice = PinClosePrompt::Cancel;
    {
        SnapTray::QmlDialog dialog(QUrl("qrc:/SnapTrayQml/dialogs/PinCloseDialog.qml"),
            &prompt, "viewModel", this, SnapTray::QmlDialog::ViewModelOwnership::Borrowed);
        dialog.setModal(true);
        connect(&dialog, &SnapTray::QmlDialog::closed, &prompt, &PinClosePrompt::cancel);
        if (dialog.prepare()) {
            dialog.showCenteredOnScreen(screen());
            choice = prompt.waitForChoice();
        }
    }
    if (choice == PinClosePrompt::Save) {
        if (isRegionLayoutMode()) {
            // Remove the layout controls from the viewport before scaling
            // annotations for export, even when no regions have moved.
            exitRegionLayoutMode(m_regionLayoutManager->hasPendingChanges());
            if (isRegionLayoutMode()) {
                return false;
            }
        }
        if (m_inlineLook) {
            if (!m_inlineLook->imageReady()) return false;
            saveBeautified(m_inlineLook->draftSettings(), true);
        } else {
            saveToFile();
        }
        return waitForActiveExport() == FileSaveOutcome::Saved && !hasUnsavedEdits();
    }
    if (choice != PinClosePrompt::Discard) {
        return false;
    }
    // Close the layout dialog while its manager is still alive, including
    // when the pin is hidden on close and only destroyed later.
    if (isRegionLayoutMode()) {
        exitRegionLayoutMode(false);
    }
    return true;
}

void PinWindow::closeEvent(QCloseEvent* event)
{
    // Both save pickers run a nested event loop with this window as parent.
    if (m_choosingSavePath) {
        event->ignore();
        return;
    }
    if (!m_internalClose && PinWindowSettingsManager::instance().loadProtectUnsavedEdits()
        && !confirmClose()) {
        event->ignore();
        return;
    }
    if (m_colorPickOverlay) {
        m_colorPickOverlay->cancel();
    }
    if (m_recognition) m_recognition->invalidate();
    emit closed(this);
    event->accept();
}

void PinWindow::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    if (m_toolManager) {
        m_toolManager->setDevicePixelRatio(devicePixelRatioF());
    }
    updateToolbarPosition();
    syncHoverBar();
}

void PinWindow::applyPendingDragPosition()
{
    if (!m_isDragging || !m_hasPendingDragPosition) {
        return;
    }
    m_hasPendingDragPosition = false;
    move(m_pendingDragPosition);
}

void PinWindow::endWindowDrag()
{
    if (m_dragMoveTimer) {
        m_dragMoveTimer->stop();
    }
    m_hasPendingDragPosition = false;
    if (m_isDragging) {
        m_isDragging = false;
        CursorManager::instance().setDragStateForWidget(this, DragState::None);
        syncHoverBar();
    }
}

void PinWindow::hideEvent(QHideEvent* event)
{
    // Hidden pins can be shown again; discard work from the previous drag.
    endWindowDrag();
    // A native window recreation (the first QQuickWidget child, e.g. a badge)
    // hides and re-shows the pin at once: only a hide that lasts closes the bar.
    if (m_hoverBar) {
        QTimer::singleShot(0, this, [this] {
            if (!isVisible() && m_hoverBar) m_hoverBar->hideNow();
        });
    }
    QWidget::hideEvent(event);
}

// ============================================================================
// Toolbar and Annotation Methods
// ============================================================================

void PinWindow::refreshMosaicSources(bool liveFrame)
{
    if (!m_toolManager) {
        return;
    }

    const bool activeMosaicTool = m_annotationMode && m_toolManager->currentTool() == ToolId::Mosaic;
    if (liveFrame && !m_hasVisibleMosaicAnnotations && !activeMosaicTool) {
        // An initialized toolbar alone does not need a second raster pipeline.
        m_mosaicSourceDirty = true;
        return;
    }

    QPixmap source;
    if (liveFrame) {
        // Live frames cover the whole source. Sample them directly without
        // undoing the display's rotation/flip with another smooth transform.
        // At 100% scaled() shares the original pixels; zoomed live sources use
        // nearest-neighbor scaling until pause/stop restores full-quality output.
        QSize sourceSize = m_displayPixmap.size();
        if (m_rotationAngle % 180 != 0) sourceSize.transpose();
        source = m_originalPixmap.scaled(sourceSize, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        source.setDevicePixelRatio(m_displayPixmap.devicePixelRatio());
    } else {
        // Tool points are in zoomed, unrotated display coordinates. Full updates
        // also preserve fractional crop boundaries and display smoothing.
        source = buildUnorientedDisplaySource(
            m_displayPixmap, m_rotationAngle, m_flipHorizontal, m_flipVertical);
    }
    // Zoom and drag both round each axis independently. The unrotated
    // canvas is also the coordinate system used for drawing and cropping.
    const QSize base = baseContentLogicalSize();
    const QSize canvas = source.deviceIndependentSize().toSize();
    const QSizeF targetScale = base.isEmpty() || canvas.isEmpty()
        ? QSizeF(m_zoomLevel, m_zoomLevel)
        : QSizeF(qreal(canvas.width()) / base.width(), qreal(canvas.height()) / base.height());
    const QSizeF scale(targetScale.width() / m_mosaicScale.width(),
                       targetScale.height() / m_mosaicScale.height());
    m_sharedSourcePixmap = std::make_shared<const QPixmap>(source);
    m_toolManager->setSourcePixmap(m_sharedSourcePixmap);
    m_mosaicSourceDirty = false;
    // A live frame can restore the aspect ratio before the first stroke.
    // Reproject history now, before the tool commits points in the new grid.
    if (!liveFrame || m_hasVisibleMosaicAnnotations || targetScale != m_mosaicScale) {
        refreshAllMosaicSources(m_annotationLayer, m_sharedSourcePixmap, scale);
        m_mosaicScale = targetScale;
        if (m_annotationLayer) {
            m_annotationLayer->invalidateCache();
        }
    }
}

void PinWindow::initializeAnnotationComponents()
{
    // Initialize annotation layer
    m_annotationLayer = new AnnotationLayer(this);
    connect(m_annotationLayer, &AnnotationLayer::historyGeometrySwapped, this,
            [this](quint64 state, quint64 id) {
        // A redo after cutting a strip can change which geometry a command holds.
        // Transfer the shift with it, including a recorded shift of zero.
        const AnnotationLayer::LayoutItemKey scene{0, id}, snapshot{state, id};
        for (auto& strip : m_liveStrips) {
            if (state > strip.historyCeiling) continue;
            auto& shifts = strip.historyShifts;
            const bool hadScene = shifts.contains(scene);
            const bool hadSnapshot = shifts.contains(snapshot);
            const auto fromScene = shifts.take(scene);
            const auto fromSnapshot = shifts.take(snapshot);
            if (hadScene) shifts.insert(snapshot, fromScene);
            if (hadSnapshot) shifts.insert(scene, fromSnapshot);
        }
    });
    m_multiSelection = std::make_unique<AnnotationSelectionController>(m_annotationLayer);
    // Layout can be applied before the annotation toolbar is ever opened.
    // Bind those image-only undo entries to the newly created empty layer.
    for (auto* stack : {&m_cropUndoStack, &m_cropRedoStack}) {
        for (auto& entry : *stack) {
            if (entry.isLayout && entry.annotationHistoryState == 0) {
                entry.annotationHistoryState = m_annotationLayer->historyStateToken();
                entry.layoutHistoryCeiling = m_annotationLayer->latestHistoryGeneration();
            }
        }
    }
    connect(m_annotationLayer, &AnnotationLayer::changed,
        this, [this]() {
            // Track visible mosaic demand on edits, not on every frame.
            recognitionSourceChanged();
            const bool hadMosaics = m_hasVisibleMosaicAnnotations;
            m_hasVisibleMosaicAnnotations = false;
            for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
                const auto* item = m_annotationLayer->itemAt(static_cast<int>(i));
                if (dynamic_cast<const MosaicStroke*>(item) || dynamic_cast<const MosaicRectAnnotation*>(item)) {
                    m_hasVisibleMosaicAnnotations = true;
                    break;
                }
            }
            if (m_hasVisibleMosaicAnnotations && (m_mosaicSourceDirty || !hadMosaics)) {
                refreshMosaicSources();
            }
            closeStaleImageExport();
            resetAnnotationInteractionTracking();
            // Undo/Redo turn off while a drag is in progress and back on at
            // its end (#237). Only on that change: refreshing on every edit
            // would prune crop history in the middle of a crop.
            if (m_annotationLayer->isAnyGestureActive() != m_undoStateShowsGesture) {
                m_undoStateShowsGesture = m_annotationLayer->isAnyGestureActive();
                updateUndoRedoState();
            }
            update();
        });

    // Initialize tool manager
    m_toolManager = new ToolManager(this);
    m_toolManager->registerDefaultHandlers();
    m_toolManager->setAnnotationLayer(m_annotationLayer);
    refreshMosaicSources();

    // Set up crop tool callback
    if (auto* cropHandler = cropToolHandler()) {
        cropHandler->setCropCallback([this](const QRect& sourcePixelRect) {
            return applyCropSourcePixels(sourcePixelRect);
        });
        cropHandler->setDraftChangedCallback([this]() { syncCropDraftUi(); });
    } else {
        qWarning() << "PinWindow: Failed to get CropToolHandler. Crop tool will not function.";
    }
    if (auto* cutOutHandler = cutOutToolHandler()) {
        cutOutHandler->setCommitCallback([this](const ImageStrip::Request& request) {
            return applyStrip(request);
        });
        cutOutHandler->setDraftChangedCallback([this]() { syncCutOutDraftUi(); });
    }
    if (auto* measureHandler = measureToolHandler()) {
        measureHandler->setRasterProvider([this]() { return measureRaster(); },
                                          [this]() { m_measureRaster.reset(); });
        measureHandler->setAutoMode(PinWindowSettingsManager::instance().loadMeasureAutoMode());
    }
    syncCropHandlerImageSize();

    // Load saved annotation settings
    auto& annotationSettings = AnnotationSettingsManager::instance();
    m_annotationColor = annotationSettings.loadColor();
    m_annotationWidth = annotationSettings.loadWidthForTool(m_currentToolId);
    LineEndStyle savedArrowStyle = annotationSettings.loadArrowStyle();
    LineStyle savedLineStyle = annotationSettings.loadLineStyle();
    m_stepBadgeSize = annotationSettings.loadStepBadgeSize();
    m_toolManager->setColor(m_annotationColor);
    m_toolManager->setWidth(m_annotationWidth);
    m_toolManager->setArrowStyle(savedArrowStyle);
    m_toolManager->setLineStyle(savedLineStyle);
    m_toolManager->setDevicePixelRatio(devicePixelRatioF());

    // Connect tool manager signals
    connect(m_toolManager, &ToolManager::needsRepaint, this, [this]() {
        if (requestLocalizedToolRepaint()) {
            return;
        }
        update();
    });

    // Tool manager is created lazily; bind it to the already-registered widget now.
    auto& cursorManager = CursorManager::instance();
    cursorManager.setToolManagerForWidget(this, m_toolManager);

    // Initialize text annotation editor components
    m_textEditor = new InlineTextEditor(this);
    m_textAnnotationEditor = new TextAnnotationEditor(this);
    m_shapeAnnotationEditor = std::make_unique<ShapeAnnotationEditor>();
    m_shapeAnnotationEditor->setAnnotationLayer(m_annotationLayer);
    m_annotationLayer->snapController().setEnabled(true);
    m_textAnnotationEditor->setCoordinateMappers(
        [this](const QPointF& displayPos) { return mapToOriginalCoords(displayPos); },
        [this](const QPointF& originalPos) { return mapFromOriginalCoords(originalPos); });
    m_toolManager->setShapeAnnotationEditor(m_shapeAnnotationEditor.get());

    m_annotationContext = std::make_unique<AnnotationContext>(*this);
    m_annotationContext->setupTextAnnotationEditor(false);
    m_annotationContext->connectTextEditorSignals();

    // Initialize QML toolbar (separate floating QQuickView window)
    m_toolbar = std::make_unique<SnapTray::QmlWindowedToolbar>(nullptr);
    m_toolbar->viewModel()->setOCRAvailable(PlatformFeatures::instance().isOCRAvailable());

    // Connect toolbar ViewModel signals
    auto* vm = m_toolbar->viewModel();
    vm->setOutputEnabled(!m_backgroundRemovalInProgress);
    connect(&PinWindowSettingsManager::instance(), &PinWindowSettingsManager::toolbarVisibilityChanged,
            vm, [this, vm] {
        vm->refreshButtons();
        clearHiddenToolbarTool();
        updateSubToolbarPosition();
    });
    recognition()->attach(vm, [this] {
        return isVisible() && m_toolbarVisible && !m_isLiveMode && !isRegionLayoutMode() &&
            (!m_textEditor || !m_textEditor->isEditing());
    });
    connect(vm, &PinToolbarViewModel::removeBackgroundClicked, this, &PinWindow::removeBackground);
    connect(vm, &PinToolbarViewModel::toolSelected,
        this, &PinWindow::handleToolbarToolSelected);
    connect(vm, &PinToolbarViewModel::undoClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            handleToolbarUndo();
        });
    connect(vm, &PinToolbarViewModel::redoClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            handleToolbarRedo();
        });
    connect(vm, &ToolbarViewModelBase::liveTextRequested, this, [this] {
        if (isRegionLayoutMode() || m_ocrInProgress || m_qrCodeInProgress ||
            m_backgroundRemovalInProgress || (m_textEditor && m_textEditor->isEditing())) return;
        if (!checkRecognitionSize(ToolId::LiveText)) return;
        dismissBeautifyPanelIfVisible();
        if (m_isLiveMode && !m_livePaused) pauseLiveCapture();
        recognition()->startLiveText();
    });
    connect(vm, &PinToolbarViewModel::ocrClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            performOCR();
        });
    connect(vm, &PinToolbarViewModel::qrCodeClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            performQRCodeScan();
        });
    connect(vm, &PinToolbarViewModel::sendToDeviceClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            showSendToDeviceMenu();
        });
    // The Send button follows the Device Sync switch while the pin is open.
    connect(&SnapTray::DeviceSyncController::instance(), &SnapTray::DeviceSyncController::enabledChanged,
        vm, &PinToolbarViewModel::refreshButtons);
    connect(vm, &PinToolbarViewModel::beautifyClicked,
        this, &PinWindow::toggleQuickBeautify);
    connect(vm, &PinToolbarViewModel::copyClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            copyToClipboard();
        });
    connect(vm, &PinToolbarViewModel::saveClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            saveToFile();
        });
    connect(vm, &PinToolbarViewModel::doneClicked,
        this, [this]() {
            dismissBeautifyPanelIfVisible();
            hideToolbar();
        });

    // Initialize QML sub-toolbar
    m_subToolbar = std::make_unique<SnapTray::QmlFloatingSubToolbar>(static_cast<QObject*>(nullptr));
    auto* optionsVM = m_subToolbar->viewModel();
    connect(optionsVM, &PinToolOptionsViewModel::cropAspectSelected, this, [this](int aspect) {
        if (CropToolHandler* cropHandler = cropToolHandler()) {
            cropHandler->setAspect(static_cast<CropToolHandler::Aspect>(aspect));
            update();
        }
    });
    connect(optionsVM, &PinToolOptionsViewModel::cropApplyRequested, this, [this]() {
        commitCropDraft();
    });
    connect(optionsVM, &PinToolOptionsViewModel::cutOutOperationSelected, this, [this](int operation) {
        if (CutOutToolHandler* cutOutHandler = cutOutToolHandler()) {
            cutOutHandler->setOperation(static_cast<ImageStrip::Operation>(operation));
            update();
        }
    });
    connect(optionsVM, &PinToolOptionsViewModel::cutOutAxisSelected, this, [this](int axis) {
        if (CutOutToolHandler* cutOutHandler = cutOutToolHandler()) {
            cutOutHandler->setViewAxis(static_cast<ImageStrip::Axis>(axis));
            update();
        }
    });
    connect(optionsVM, &PinToolOptionsViewModel::measureModeSelected, this, [this](int mode) {
        setMeasureAutoMode(mode == PinToolOptionsViewModel::MeasureAuto);
    });
    if (const MeasureToolHandler* measureHandler = measureToolHandler()) {
        optionsVM->setMeasureMode(measureHandler->autoMode()
            ? PinToolOptionsViewModel::MeasureAuto : PinToolOptionsViewModel::MeasureManual);
    }
    connect(optionsVM, &PinToolOptionsViewModel::cutOutApplyRequested, this, [this]() {
        commitCutOutDraft();
    });
    connect(optionsVM, &PinToolOptionsViewModel::cutOutCancelRequested, this, [this]() {
        if (CutOutToolHandler* cutOutHandler = cutOutToolHandler()) {
            cutOutHandler->discardDraft();
            update();
        }
    });
    connect(optionsVM, &PinToolOptionsViewModel::cropCancelRequested, this, [this]() {
        if (CropToolHandler* cropHandler = cropToolHandler()) {
            cropHandler->discardDraft();
            update();
        }
    });
    auto syncTextFormattingToSubToolbar = [this, optionsVM]() {
        if (!m_textAnnotationEditor) {
            return;
        }
        const auto formatting = m_textAnnotationEditor->formatting();
        if (m_textEditor && m_textEditor->isEditing()) {
            optionsVM->setCurrentColor(m_textEditor->color());
        }
        optionsVM->setBold(formatting.bold);
        optionsVM->setItalic(formatting.italic);
        optionsVM->setUnderline(formatting.underline);
        optionsVM->setFontSize(formatting.fontSize);
        optionsVM->setFontFamily(formatting.fontFamily);
    };

    // Selected-annotation styling (#224): strip edits go to the selection.
    m_styleEditor = new AnnotationStyleEditor(m_annotationLayer, optionsVM, this);
    m_styleEditor->setInlineEditingPredicate(
        [this] { return m_textEditor && m_textEditor->isEditing(); });
    connect(m_styleEditor, &AnnotationStyleEditor::styleApplied, this, [this] {
        // A style edit pushes a Modify command, which clears redo.
        updateUndoRedoState();
        update();
    });
    connect(m_styleEditor, &AnnotationStyleEditor::targetShown, this, [this] {
        if (m_subToolbar && m_annotationMode) {
            m_subToolbar->show();
            updateSubToolbarPosition();
        }
    });
    connect(m_styleEditor, &AnnotationStyleEditor::targetCleared, this, [this] {
        if (m_subToolbar && m_annotationMode) {
            m_subToolbar->showForTool(static_cast<int>(m_currentToolId));
            updateSubToolbarPosition();
        }
    });
    connect(m_textAnnotationEditor, &TextAnnotationEditor::editingFinished,
        m_styleEditor, &AnnotationStyleEditor::refreshTarget);
    connect(m_textAnnotationEditor, &TextAnnotationEditor::editingCancelled,
        m_styleEditor, &AnnotationStyleEditor::refreshTarget);

    // Connect ViewModel action signals → PinWindow handlers
    connect(optionsVM, &PinToolOptionsViewModel::colorSelected,
        this, &PinWindow::onColorSelected);
    connect(optionsVM, &PinToolOptionsViewModel::customColorPickerRequested,
        this, &PinWindow::onMoreColorsRequested);
    connect(optionsVM, &PinToolOptionsViewModel::colorPickRequested,
        this, &PinWindow::startColorPick);
    connect(optionsVM, &PinToolOptionsViewModel::widthValueChanged,
        this, &PinWindow::onWidthChanged);
    connect(optionsVM, &PinToolOptionsViewModel::arrowStyleSelected,
        this, [this](int style) { onArrowStyleChanged(static_cast<LineEndStyle>(style)); });
    connect(optionsVM, &PinToolOptionsViewModel::lineStyleSelected,
        this, [this](int style) { onLineStyleChanged(static_cast<LineStyle>(style)); });
    connect(optionsVM, &PinToolOptionsViewModel::shapeTypeSelected,
        this, [this](int type) { onShapeTypeChanged(static_cast<ShapeType>(type)); });
    connect(optionsVM, &PinToolOptionsViewModel::shapeFillModeSelected,
        this, [this](int mode) { onShapeFillModeChanged(static_cast<ShapeFillMode>(mode)); });
    connect(optionsVM, &PinToolOptionsViewModel::stepBadgeSizeSelected,
        this, [this](int size) { onStepBadgeSizeChanged(static_cast<StepBadgeSize>(size)); });
    connect(m_subToolbar.get(), &SnapTray::QmlFloatingSubToolbar::emojiPickerRequested,
        this, [this]() { showEmojiPickerPopup(); });

    // Text formatting signals → TextAnnotationEditor
    connect(optionsVM, &PinToolOptionsViewModel::boldToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setBold);
    connect(optionsVM, &PinToolOptionsViewModel::italicToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setItalic);
    connect(optionsVM, &PinToolOptionsViewModel::underlineToggled,
        m_textAnnotationEditor, &TextAnnotationEditor::setUnderline);
    connect(m_textAnnotationEditor, &TextAnnotationEditor::formattingChanged,
        this, syncTextFormattingToSubToolbar);

    // Font dropdown signals → RegionSettingsHelper (global coords from QML)
    m_settingsHelper = new RegionSettingsHelper(this);
    connect(m_settingsHelper, &RegionSettingsHelper::dropdownShown,
        this, [this]() {
            auto& authority = CursorAuthority::instance();
            if (QWidget* popup = QApplication::activePopupWidget()) {
                authority.submitWidgetRequest(
                    this, QStringLiteral("floating.popup"), CursorRequestSource::Popup,
                    cursorSpecForWidget(popup));
            }
            auto& cursorManager = CursorManager::instance();
            if (authority.modeForWidget(this) == CursorSurfaceMode::Authority) {
                cursorManager.reapplyCursorForWidget(this);
            } else {
                cursorManager.pushCursorForWidget(this, CursorContext::Override, Qt::ArrowCursor);
                cursorManager.reapplyCursorForWidget(this);
            }
        });
    connect(m_settingsHelper, &RegionSettingsHelper::dropdownHidden,
        this, [this]() {
            QTimer::singleShot(0, this, &PinWindow::syncFloatingUiCursor);
        });
    connect(m_settingsHelper, &RegionSettingsHelper::fontSizeSelected,
        this, &PinWindow::onFontSizeSelected);
    connect(m_settingsHelper, &RegionSettingsHelper::fontFamilySelected,
        this, &PinWindow::onFontFamilySelected);
    connect(optionsVM, &PinToolOptionsViewModel::fontSizeDropdownRequested,
        this, [this](double globalX, double globalY) {
            QPoint globalPos(qRound(globalX), qRound(globalY));
            m_settingsHelper->showFontSizeDropdown(globalPos, m_subToolbar->viewModel()->fontSize());
        });
    connect(optionsVM, &PinToolOptionsViewModel::fontFamilyDropdownRequested,
        this, [this](double globalX, double globalY) {
            QPoint globalPos(qRound(globalX), qRound(globalY));
            m_settingsHelper->showFontFamilyDropdown(globalPos, m_subToolbar->viewModel()->fontFamily());
        });

    // Arrow/line style dropdown signals → RegionSettingsHelper
    connect(optionsVM, &PinToolOptionsViewModel::arrowStyleDropdownRequested,
        this, [this](double globalX, double globalY) {
            QPoint globalPos(qRound(globalX), qRound(globalY));
            m_settingsHelper->showArrowStyleDropdown(
                globalPos, static_cast<LineEndStyle>(m_subToolbar->viewModel()->arrowStyle()));
        });
    connect(optionsVM, &PinToolOptionsViewModel::lineStyleDropdownRequested,
        this, [this](double globalX, double globalY) {
            QPoint globalPos(qRound(globalX), qRound(globalY));
            m_settingsHelper->showLineStyleDropdown(
                globalPos, static_cast<LineStyle>(m_subToolbar->viewModel()->lineStyle()));
        });
    connect(m_settingsHelper, &RegionSettingsHelper::arrowStyleSelected,
        this, [this](LineEndStyle style) { onArrowStyleChanged(style); });
    connect(m_settingsHelper, &RegionSettingsHelper::lineStyleSelected,
        this, [this](LineStyle style) { onLineStyleChanged(style); });

    // Sync initial width and color to sub-toolbar ViewModel
    optionsVM->setCurrentWidth(m_annotationWidth);
    optionsVM->setCurrentColor(m_annotationColor);
    optionsVM->setArrowStyle(static_cast<int>(savedArrowStyle));
    optionsVM->setLineStyle(static_cast<int>(savedLineStyle));
    optionsVM->setStepBadgeSize(static_cast<int>(m_stepBadgeSize));
    syncTextFormattingToSubToolbar();
}

void PinWindow::toggleToolbar()
{
    if (m_toolbarVisible) {
        hideToolbarPreservingToolState();
    }
    else {
        showToolbar();
    }
}

void PinWindow::clearHiddenToolbarTool()
{
    auto* vm = m_toolbar->viewModel();
    if (vm->isToolVisible(m_currentToolId) && vm->isToolVisible(m_toolManager->currentTool())) return;
    m_toolManager->cancelDrawing();
    if (m_textEditor->isEditing()) m_textEditor->cancelEditing();
    if (m_emojiPickerPopup) m_emojiPickerPopup->hide();
    m_currentToolId = ToolId::Selection;
    m_toolManager->setCurrentTool(ToolId::Selection);
    exitAnnotationMode(false);
}

void PinWindow::showToolbar()
{
    // Lazy initialization of annotation components
    if (!m_toolbar) {
        initializeAnnotationComponents();
    }

    clearHiddenToolbarTool();

    // Set associated widgets for click-outside detection
    m_toolbar->setAssociatedWidgets(this, m_subToolbar.get());
    m_toolbar->setAssociatedTransientWidget(nullptr);
    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
        m_toolbar->setAssociatedTransientWindow(m_emojiPickerPopup->window());
    } else if (m_beautifyPanel && m_beautifyPanel->isVisible()) {
        m_toolbar->setAssociatedTransientWindow(m_beautifyPanel->window());
    } else {
        m_toolbar->setAssociatedTransientWindow(nullptr);
    }

    // Connect close request signal
    connect(m_toolbar.get(), &SnapTray::QmlWindowedToolbar::closeRequested,
        this, &PinWindow::hideToolbarPreservingToolState, Qt::UniqueConnection);

    updateUndoRedoState();
    m_toolbar->show();

    m_toolbarVisible = m_toolbar->isVisible();
    if (m_toolbarVisible) recognition()->schedule();
    syncHoverBar();
    if (!m_toolbarVisible) {
        return;
    }

    // Position AFTER show to ensure correct geometry on macOS
    updateToolbarPosition();

    if (!m_annotationMode && isAnnotationTool(m_currentToolId)) {
        handleToolbarToolSelected(static_cast<int>(m_currentToolId));
    }

    syncToolbarActiveButtonForVisibleState();
}

void PinWindow::hideToolbar()
{
    hideSubToolbar();
    if (m_toolbar) emit m_toolbar->viewModel()->liveTextDismissed();
    dismissBeautifyPanelIfVisible();
    if (m_toolbar) {
        m_toolbar->hide();
    }
    m_toolbarVisible = false;
    syncHoverBar();
    exitAnnotationMode();
}

void PinWindow::hideToolbarPreservingToolState()
{
    if (m_toolbar) emit m_toolbar->viewModel()->liveTextDismissed();
    dismissBeautifyPanelIfVisible();
    if (m_toolbar) {
        m_toolbar->hide();
    }
    m_toolbarVisible = false;
    syncHoverBar();
    exitAnnotationMode(false);
}

void PinWindow::updateToolbarPosition()
{
    if (m_toolbar && m_toolbarVisible) {
        m_toolbar->positionNear(frameGeometry());
        // Also update sub-toolbar position if visible
        updateSubToolbarPosition();
    }

    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
        const QRect anchor = (m_toolbar && m_toolbar->isVisible())
            ? m_toolbar->geometry()
            : frameGeometry();
        m_emojiPickerPopup->positionAt(anchor);
    }
}

void PinWindow::enterAnnotationMode()
{
    if (m_annotationMode) {
        return;
    }

    m_annotationMode = true;
    if (m_mosaicSourceDirty && m_toolManager && m_toolManager->currentTool() == ToolId::Mosaic) {
        refreshMosaicSources();
    }
    CursorManager::instance().clearAllForWidget(this);
    CursorManager::instance().resetStateForWidget(this);
    rebuildManagedCursorAt(mapFromGlobal(QCursor::pos()));
    update();
}

void PinWindow::updateCursorForTool()
{
    if (isRegionLayoutMode()) {
        return;
    }

    rebuildManagedCursorAt(mapFromGlobal(QCursor::pos()));
}

void PinWindow::exitAnnotationMode(bool clearActiveTool)
{
    finishPendingPolyline();
    if (!m_annotationMode) {
        return;
    }

    if (m_toolManager && m_toolManager->isDrawing()) {
        m_toolManager->cancelDrawing();
        update();
    }
    m_annotationMode = false;
    // A group selection belongs to the annotation tools (#370).
    if (m_multiSelection) m_multiSelection->cancel();
    if (m_annotationLayer && m_annotationLayer->isMultiSelection()) m_annotationLayer->clearSelection();
    // Space, the toolbar's close button or Done leave the tools without
    // switching to another one (that case reaches the handler's onDeactivate
    // by itself): an unapplied crop selection does not wait for a later return.
    if (CropToolHandler* cropHandler = cropToolHandler()) {
        cropHandler->discardDraft();
    }
    // Measure stays the current tool without a deactivate: drop its spans
    // and the image copy they were read from.
    if (MeasureToolHandler* measureHandler = measureToolHandler()) {
        measureHandler->clearHover();
    }
    m_measureRaster.reset();
    if (CutOutToolHandler* cutOutHandler = cutOutToolHandler()) {
        cutOutHandler->discardDraft();
    }
    if (clearActiveTool) {
        m_currentToolId = ToolId::Selection;
        if (m_toolManager) {
            m_toolManager->setCurrentTool(ToolId::Selection);
        }
    }

    CursorManager::instance().clearAllForWidget(this, Qt::ArrowCursor);
    CursorManager::instance().resetStateForWidget(this);

    if (clearActiveTool && m_toolbar) {
        m_toolbar->viewModel()->setActiveTool(-1);
    }

    // Hide sub-toolbar when exiting annotation mode
    hideSubToolbar();

    syncToolbarActiveButtonForVisibleState();
    rebuildManagedCursorAt(mapFromGlobal(QCursor::pos()));
    update();
}

void PinWindow::syncToolbarActiveButtonForVisibleState()
{
    if (!m_toolbar || m_toolbar->viewModel()->activeTool() == int(ToolId::LiveText)) {
        return;
    }

    if (m_beautifyPanel && m_beautifyPanel->isVisible()) {
        m_toolbar->viewModel()->setActiveTool(static_cast<int>(ToolId::Beautify));
        return;
    }

    if (m_annotationMode && isAnnotationTool(m_currentToolId)) {
        m_toolbar->viewModel()->setActiveTool(static_cast<int>(m_currentToolId));
        return;
    }

    m_toolbar->viewModel()->setActiveTool(-1);
}

void PinWindow::dismissBeautifyPanelIfVisible()
{
    if (!m_beautifyPanel || !m_beautifyPanel->isVisible()) {
        return;
    }

    m_beautifyPanel->hide();
    resumeAfterStudio();

    if (m_toolbar) {
        if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
            m_toolbar->setAssociatedTransientWindow(m_emojiPickerPopup->window());
        } else {
            m_toolbar->setAssociatedTransientWindow(nullptr);
        }
    }

    syncToolbarActiveButtonForVisibleState();
}

void PinWindow::clearSelectedToolForBeautify()
{
    if (m_annotationMode) {
        exitAnnotationMode();
        return;
    }

    if (isAnnotationTool(m_currentToolId)) {
        m_currentToolId = ToolId::Selection;
        if (m_toolManager) {
            m_toolManager->setCurrentTool(ToolId::Selection);
        }
    }

    hideSubToolbar();
    syncToolbarActiveButtonForVisibleState();
}

void PinWindow::handleToolbarToolSelected(int toolId)
{
    finishPendingPolyline();
    if (toolId < 0 || toolId >= static_cast<int>(ToolId::Count)) {
        return;
    }
    ToolId tool = static_cast<ToolId>(toolId);
    const bool emojiPickerVisible = m_emojiPickerPopup && m_emojiPickerPopup->isVisible();

    if (tool != ToolId::Beautify) {
        dismissBeautifyPanelIfVisible();
    }

    // Each live frame is a new image and would drop the crop selection as it
    // is drawn; say what to do instead of offering a tool that cannot work.
    if ((tool == ToolId::Crop || tool == ToolId::CutOut) && m_isLiveMode && !m_livePaused) {
        m_toast->showToast(SnapTray::QmlToast::Level::Info,
                           tool == ToolId::Crop ? tr("Pause Live Update to crop")
                                                : tr("Stop Live Update before cutting out a strip"));
        syncToolbarActiveButtonForVisibleState();
        return;
    }

    // Check if same tool clicked - toggle sub-toolbar visibility (matches RegionSelector behavior)
    const bool fromQuick = m_subToolbar && m_subToolbar->viewModel()->quickBeautify();
    bool sameToolClicked = m_currentToolId == tool && m_annotationMode && !fromQuick;

    // Choosing Crop again while a selection waits keeps it: the click is far
    // more likely a slip than a wish to throw the draft away. Esc or Cancel
    // discard it.
    if (sameToolClicked && (tool == ToolId::Crop || tool == ToolId::CutOut)) {
        const CropToolHandler* cropHandler = cropToolHandler();
        const CutOutToolHandler* cutOutHandler = cutOutToolHandler();
        const bool waiting = tool == ToolId::Crop
            ? (cropHandler && cropHandler->hasDraft())
            : (cutOutHandler && cutOutHandler->hasDraft());
        if (waiting) {
            if (m_toolbar) {
                m_toolbar->viewModel()->setActiveTool(toolId);
            }
            return;
        }
    }

    // Picking a tool ends any selected-annotation styling (#224). First, so the
    // strip's restored defaults are overwritten by this tool's width below.
    if (m_annotationLayer && isAnnotationTool(tool)) {
        m_annotationLayer->clearSelection();
    }

    m_currentToolId = tool;

    if (m_toolManager) {
        m_toolManager->setCurrentTool(tool);
    }
    if (tool == ToolId::Mosaic && m_mosaicSourceDirty) {
        refreshMosaicSources();
    }

    const int toolWidth =
        AnnotationSettingsManager::instance().loadWidthForTool(tool);
    m_annotationWidth = toolWidth;
    if (m_toolManager) {
        m_toolManager->setWidth(toolWidth);
    }
    if (m_subToolbar) {
        m_subToolbar->viewModel()->setCurrentWidth(toolWidth);
    }

    if (m_toolbar) {
        m_toolbar->viewModel()->setActiveTool(toolId);
    }

    if (isAnnotationTool(tool)) {
        if (!isActiveWindow()) {
            activateWindow();
            raise();
        }
        if (!hasFocus()) {
            setFocus(Qt::OtherFocusReason);
        }
        if (sameToolClicked
            && ((m_subToolbar && m_subToolbar->isVisible()) || emojiPickerVisible)) {
            // Same tool clicked while sub-toolbar visible - exit annotation mode entirely
            exitAnnotationMode();
            return;
        }

        enterAnnotationMode();
        // Update cursor for the new tool (enterAnnotationMode also calls this,
        // but we need to update when switching between annotation tools too)
        updateCursorForTool();

        if (tool != ToolId::EmojiSticker && emojiPickerVisible) {
            m_emojiPickerPopup->hide();
        }

        // Show sub-toolbar for the selected tool
        if (m_subToolbar) {
            m_subToolbar->showForTool(toolId);
            updateSubToolbarPosition();
        }
        if (tool == ToolId::Crop) {
            syncCropHandlerImageSize();
            syncCropDraftUi();
        } else if (tool == ToolId::CutOut) {
            syncCropHandlerImageSize();
            syncCutOutDraftUi();
        }
    }
    else {
        exitAnnotationMode();
        hideSubToolbar();
    }
}

void PinWindow::handleToolbarUndo()
{
    // Not during a drag either: canUndo() is false then, which would let a
    // crop undo jump past the gesture (#237).
    if (m_annotationLayer && (m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive())) {
        return;
    }

    pruneInvalidCropHistory();
    const bool annotationCanUndo = m_annotationLayer && m_annotationLayer->canUndo();
    const bool cropCanUndo = canUndoCrop();

    if (annotationCanUndo && cropCanUndo) {
        const CropUndoEntry& latestCrop = m_cropUndoStack.constLast();
        const bool hasPostCropAnnotationUndo = !matchesCropAnnotationBoundary(latestCrop);

        if (hasPostCropAnnotationUndo) {
            m_annotationLayer->undo();
            updateUndoRedoState();
            update();
        } else {
            undoCrop();
        }
        return;
    }

    if (annotationCanUndo) {
        m_annotationLayer->undo();
        updateUndoRedoState();
        update();
    } else if (cropCanUndo) {
        undoCrop();
    }
}

void PinWindow::handleToolbarRedo()
{
    if (m_annotationLayer && (m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive())) {
        return;
    }

    pruneInvalidCropHistory();

    if (canRedoCrop()) {
        redoCrop();
        return;
    }

    if (m_annotationLayer && m_annotationLayer->canRedo()) {
        m_annotationLayer->redo();
        updateUndoRedoState();
        update();
    }
}

QSize PinWindow::cropToolImageSize() const
{
    const QSize displaySize = rect().size();
    if (displaySize.isEmpty()) {
        return QSize();
    }

    if (m_rotationAngle == 0 && !m_flipHorizontal && !m_flipVertical) {
        return displaySize;
    }

    const QRectF displayRect(QPointF(0, 0), QSizeF(displaySize));
    const QTransform inverse = buildPinWindowTransform(
        displayRect, m_rotationAngle, m_flipHorizontal, m_flipVertical).inverted();
    const QRectF mapped = inverse.mapRect(displayRect);

    return QSize(qMax(1, qRound(mapped.width())), qMax(1, qRound(mapped.height())));
}

void PinWindow::syncCropHandlerImageSize()
{
    if (!m_toolManager) {
        return;
    }

    if (auto* cropHandler = cropToolHandler()) {
        cropHandler->setImageSize(cropToolImageSize());
        // A replaced image (undo, redo, layout, another capture) has another
        // cache key, which drops any crop draft made on the old one.
        cropHandler->setSource(cropSourcePixelSize(),
                               m_originalPixmap.devicePixelRatio(),
                               m_originalPixmap.cacheKey());
        cropHandler->setViewOrientation(m_rotationAngle, m_flipHorizontal, m_flipVertical);
        cropHandler->setPositionStep(cropPositionStep());
    }
    // The cut-out tool works on the same pixel grid.
    if (auto* cutOutHandler = cutOutToolHandler()) {
        cutOutHandler->setImageSize(cropToolImageSize());
        cutOutHandler->setSource(cropSourcePixelSize(),
                                 m_originalPixmap.devicePixelRatio(),
                                 m_originalPixmap.cacheKey());
        cutOutHandler->setViewOrientation(m_rotationAngle, m_flipHorizontal, m_flipVertical);
        // Whether a strip can be exact depends on the zoom just synced.
        if (m_subToolbar) {
            m_subToolbar->viewModel()->setCutOutAvailable(
                cutOutHandler->canMarkStrip(), !qFuzzyCompare(m_zoomLevel, 1.0));
        }
    }
    // Measure values are in the image's own pixels, whatever the zoom.
    if (auto* measureHandler = measureToolHandler()) {
        measureHandler->setImageGeometry(cropToolImageSize(),
                                         cropSourcePixelSize(),
                                         m_originalPixmap.devicePixelRatio(),
                                         m_originalPixmap.cacheKey());
    }
}

MeasureToolHandler* PinWindow::measureToolHandler() const
{
    return m_toolManager
        ? dynamic_cast<MeasureToolHandler*>(m_toolManager->handler(ToolId::Measure))
        : nullptr;
}

bool PinWindow::isMeasureHoverActive() const
{
    if (!m_annotationMode || m_currentToolId != ToolId::Measure) {
        return false;
    }
    // Every live frame is a new image: rescanning it per move would copy the
    // whole frame each time. Manual measuring still works.
    if (m_isLiveMode && !m_livePaused) {
        return false;
    }
    const MeasureToolHandler* measureHandler = measureToolHandler();
    return measureHandler && measureHandler->autoMode();
}

void PinWindow::setMeasureAutoMode(bool enabled)
{
    if (auto* measureHandler = measureToolHandler()) {
        measureHandler->setAutoMode(enabled);
    }
    PinWindowSettingsManager::instance().saveMeasureAutoMode(enabled);
    if (m_subToolbar) {
        m_subToolbar->viewModel()->setMeasureMode(
            enabled ? PinToolOptionsViewModel::MeasureAuto : PinToolOptionsViewModel::MeasureManual);
    }
    update();
}

std::shared_ptr<const QImage> PinWindow::measureRaster() const
{
    if ((m_isLiveMode && !m_livePaused) || m_originalPixmap.isNull()) {
        return nullptr;
    }
    const QRect rect = measureSourcePixelRect();
    if (rect.isEmpty()) {
        return nullptr;
    }
    const qint64 key = m_originalPixmap.cacheKey();
    if (m_measureRaster && key == m_measureRasterKey && rect == m_measureRasterRect) {
        return m_measureRaster;
    }
    // One 32-bit copy of the shown pixels (width x height x 4 bytes); released
    // when the Measure tool stops using it.
    m_measureRaster.reset();
    QImage image = m_originalPixmap.toImage();
    if (rect != image.rect()) {
        image = image.copy(rect);
    }
    if (!MeasureEdgeScanner::isSupportedFormat(image.format())) {
        image = std::move(image).convertToFormat(QImage::Format_ARGB32);
    }
    image.setDevicePixelRatio(1.0);
    m_measureRaster = std::make_shared<const QImage>(std::move(image));
    m_measureRasterKey = key;
    m_measureRasterRect = rect;
    ++m_measureRasterBuildCount;
    return m_measureRaster;
}

QRect PinWindow::measureSourcePixelRect() const
{
    const QRectF sampleRect = sourceSampleRect();
    const QSize pixelSize = cropSourcePixelSize();
    if (m_originalPixmap.isNull() || sampleRect.isEmpty() || pixelSize.isEmpty()) {
        return QRect();
    }

    QPoint origin(qFloor(sampleRect.x()), qFloor(sampleRect.y()));
    // Resolve the origin the way buildDisplayPixmap() does, in the rotated and
    // flipped image, then map it back: at native zoom a fractional origin
    // (a capture at an odd logical x on a 150% screen) is rounded there, and
    // a flip mirrors which way it rounds.
    const qreal dpr = m_originalPixmap.devicePixelRatio() > 0.0
        ? m_originalPixmap.devicePixelRatio()
        : 1.0;
    const QTransform orientation = sourceOrientationTransform();
    const QSize orientedSize =
        orientation.mapRect(QRectF(m_originalPixmap.rect())).size().toSize();
    const QRectF shown = displaySourceRectForTarget(orientation.mapRect(sampleRect),
                                                    orientedSize,
                                                    CoordinateHelper::toPhysical(size(), dpr));
    if (shown.isValid() && !shown.isEmpty()) {
        // Whole pixels map back to whole pixels; the tolerance only absorbs
        // floating-point error.
        constexpr qreal kPixelTolerance = 1e-6;
        const QRectF source = orientation.inverted().mapRect(shown);
        origin = QPoint(qFloor(source.x() + kPixelTolerance), qFloor(source.y() + kPixelTolerance));
    }
    return QRect(origin, pixelSize).intersected(m_originalPixmap.rect());
}

QPointF PinWindow::measureHoverToolPosition(const QPointF& displayPos) const
{
    // A pointer on the left edge of a displayed pixel maps, through a flip, to
    // the right edge of the source pixel shown there: the next pixel over, or
    // outside the image. Its center maps inside the pixel whatever the view.
    const qreal dpr = m_originalPixmap.devicePixelRatio() > 0.0
        ? m_originalPixmap.devicePixelRatio()
        : 1.0;
    const QPointF center((qFloor(displayPos.x() * dpr) + 0.5) / dpr,
                         (qFloor(displayPos.y() * dpr) + 0.5) / dpr);
    return mapToOriginalCoords(center);
}

CutOutToolHandler* PinWindow::cutOutToolHandler() const
{
    return m_toolManager
        ? dynamic_cast<CutOutToolHandler*>(m_toolManager->handler(ToolId::CutOut))
        : nullptr;
}

bool PinWindow::isCutOutToolActive() const
{
    return m_annotationMode && m_currentToolId == ToolId::CutOut && m_toolManager;
}

bool PinWindow::isImageEditToolActive() const
{
    return isCropToolActive() || isCutOutToolActive();
}

void PinWindow::syncCutOutDraftUi()
{
    CutOutToolHandler* cutOutHandler = cutOutToolHandler();
    if (!cutOutHandler) {
        return;
    }
    if (m_subToolbar) {
        // Sizes as the pin shows the image: a quarter turn swaps the sides.
        QSize shownResult = cutOutHandler->resultSize();
        if (m_rotationAngle % 180 != 0) shownResult.transpose();
        auto* optionsVM = m_subToolbar->viewModel();
        optionsVM->setCutOutState(static_cast<int>(cutOutHandler->operation()),
                                  static_cast<int>(cutOutHandler->viewAxis()));
        optionsVM->setCutOutDraft(cutOutHandler->hasDraft(),
                                  cutOutHandler->request().length, shownResult);
        optionsVM->setCutOutAvailable(cutOutHandler->canMarkStrip(),
                                      !qFuzzyCompare(m_zoomLevel, 1.0));
        updateSubToolbarPosition();
    }
    update();
}

bool PinWindow::handleCutOutDraftKey(QKeyEvent* event)
{
    if (!isCutOutToolActive()) {
        return false;
    }
    CutOutToolHandler* cutOutHandler = cutOutToolHandler();
    if (!cutOutHandler || !cutOutHandler->hasDraft()) {
        return false;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        commitCutOutDraft();
        return true;
    }

    // The band only moves along its own axis.
    QPoint sourceStep;
    if (!arrowKeySourceStep(event, &sourceStep)) {
        return false;
    }
    const int along = cutOutHandler->request().axis == ImageStrip::Axis::Rows
        ? sourceStep.y() : sourceStep.x();
    if (along == 0) {
        return false;
    }
    cutOutHandler->nudgeDraft(along);
    return true;
}

bool PinWindow::applyStrip(const ImageStrip::Request& request)
{
    if (rejectStretchedMosaics()) return false;
    if (m_isLiveMode) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error,
                           tr("Stop Live Update before cutting out a strip"));
        return false;
    }
    // While an erase or a drag is open the annotation layer refuses to move
    // its items; the image must not change without them.
    if (isRegionLayoutMode()
        || (m_annotationLayer
            && (m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive()))) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("This strip cannot be applied"));
        return false;
    }
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();

    const QSize gridSize = cropSourcePixelSize();
    const QSize toolImageSize = cropToolImageSize();
    if (toolImageSize.isEmpty() || ImageStrip::validate(gridSize, request) != ImageStrip::Error::None) {
        qWarning() << "PinWindow::applyStrip: strip does not fit the image."
                   << "start:" << request.start << "length:" << request.length << "source:" << gridSize;
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("This strip cannot be applied"));
        return false;
    }

    const bool rows = request.axis == ImageStrip::Axis::Rows;
    const int gridExtent = ImageStrip::extentAlong(gridSize, request.axis);
    // Annotations live in tool/display space, which may be zoomed.
    const qreal toolPerPixel =
        static_cast<qreal>(rows ? toolImageSize.height() : toolImageSize.width()) / gridExtent;
    // Pixels after the strip, and the annotations on them, must move by a
    // whole number of view units. A fraction would be rounded differently by
    // each annotation type and add up strip after strip, until a mosaic no
    // longer covers what it hides.
    qreal dprForStep = m_originalPixmap.devicePixelRatio();
    if (dprForStep <= 0.0) dprForStep = 1.0;
    const int lengthStep = ImageStrip::lengthStep(dprForStep, toolPerPixel);
    if (lengthStep <= 0 || request.length % lengthStep != 0) {
        // At 100% the cause is the image itself (a size that is not a whole
        // number of logical pixels), which resetting the zoom cannot help.
        m_toast->showToast(SnapTray::QmlToast::Level::Error,
                           qFuzzyCompare(m_zoomLevel, 1.0)
                               ? tr("This strip cannot be applied")
                               : tr("Reset zoom to 100% to cut out a strip"));
        return false;
    }
    const qreal toolStart = request.start * toolPerPixel;
    const qreal toolLength = request.length * toolPerPixel;
    const auto placementOf = [&](const AnnotationItem& item) {
        return ImageStrip::placementOf(QRectF(item.boundingRect()), request.axis, request.operation,
                                       toolStart, toolLength);
    };

    // A visible annotation touching the strip cannot simply be moved: a
    // mosaic would stop covering what it hides, a stroke would be joined
    // across the gap. Refuse instead of guessing.
    if (m_annotationLayer) {
        for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
            const AnnotationItem* item = m_annotationLayer->itemAt(static_cast<int>(i));
            if (item && placementOf(*item) == ImageStrip::Placement::Crossing) {
                m_toast->showToast(
                    SnapTray::QmlToast::Level::Error,
                    tr("Annotations cross this strip. Move or delete them first."));
                return false;
            }
        }
        // An undone annotation that Redo can bring back returns whole and, as
        // one piece, can only follow one side of the strip: part of what it
        // covered would be left bare. (Items that only an Undo restores are
        // fine: undoing that far undoes this strip first.)
        bool redoCrossing = false;
        m_annotationLayer->forEachRedoItem([&](const AnnotationItem* item) {
            redoCrossing = redoCrossing
                || (item && placementOf(*item) == ImageStrip::Placement::Crossing);
        });
        if (redoCrossing) {
            m_toast->showToast(
                SnapTray::QmlToast::Level::Error,
                tr("Annotations cross this strip. Move or delete them first."));
            return false;
        }
    }

    qreal dpr = m_originalPixmap.devicePixelRatio();
    if (dpr <= 0.0) dpr = 1.0;
    const QRectF previousSampleRect = sourceSampleRect();
    const qreal sampleOrigin = rows ? previousSampleRect.top() : previousSampleRect.left();
    const qreal sampleEnd = rows ? previousSampleRect.bottom() : previousSampleRect.right();

    // One strip unit is one device pixel of the sampled source. A blank strip
    // appended after the last pixel goes after any partly sampled row too.
    // The display rounds a fractional sample origin to a device row, so the
    // rows the user marked are counted from the same rounded origin.
    ImageStrip::Request deviceRequest = request;
    deviceRequest.start = qRound(sampleOrigin) + request.start;
    if (request.operation == ImageStrip::Operation::Insert && request.start >= gridExtent) {
        deviceRequest.start = qCeil(sampleEnd);
    }
    const int deviceExtent = rows ? m_originalPixmap.height() : m_originalPixmap.width();
    if (request.operation == ImageStrip::Operation::Insert) {
        deviceRequest.start = qMin(deviceRequest.start, deviceExtent);
    }

    // Annotations are shifted, never rescaled, so the pin must show the new
    // image at exactly the scale it shows the old one. With rounded sizes that
    // is not a given; check it before anything changes.
    const int signedLengthForScale =
        request.operation == ImageStrip::Operation::Remove ? -request.length : request.length;
    const int predictedLogicalExtent = qMax(1, qRound((gridExtent + signedLengthForScale) / dpr));
    const int oldToolExtent = rows ? toolImageSize.height() : toolImageSize.width();
    const int predictedToolExtent = qMax(1, qRound(predictedLogicalExtent * m_zoomLevel));
    const int toolShift = qRound(signedLengthForScale * toolPerPixel);
    if (predictedToolExtent != oldToolExtent + toolShift) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("This strip cannot be applied"));
        return false;
    }
    const ImageStrip::Result result = ImageStrip::apply(m_originalPixmap.toImage(), deviceRequest);
    QPixmap newPixmap = result.ok() ? QPixmap::fromImage(result.image) : QPixmap();
    if (newPixmap.isNull()) {
        // Nothing has been changed yet: the pin stays exactly as it was.
        qWarning() << "PinWindow::applyStrip: transform failed, error" << static_cast<int>(result.error);
        m_toast->showToast(
            SnapTray::QmlToast::Level::Error,
            result.error == ImageStrip::Error::TooLarge
                ? tr("The image would become too large")
                : tr("This strip cannot be applied"));
        return false;
    }
    newPixmap.setDevicePixelRatio(dpr);

    CropUndoEntry entry;
    entry.isStrip = true;
    entry.pixmap = m_originalPixmap;
    entry.contentLogicalSize = baseContentLogicalSize();
    entry.sourceSampleRect = previousSampleRect;
    entry.rotationAngle = m_rotationAngle;
    entry.flipH = m_flipHorizontal;
    entry.flipV = m_flipVertical;
    entry.storedRegions = m_storedRegions;
    entry.hasMultiRegionData = m_hasMultiRegionData;
    entry.nativeResolutionExport = m_nativeResolutionExport;

    const int signedLength =
        request.operation == ImageStrip::Operation::Remove ? -request.length : request.length;
    // The logical size follows from the real pixel count, so repeated
    // operations cannot drift at a fractional pixel ratio.
    const int newLogicalExtent = qMax(1, qRound((gridExtent + signedLength) / dpr));
    QSize newLogicalSize = entry.contentLogicalSize;
    QRectF newSampleRect = previousSampleRect;
    if (rows) {
        newLogicalSize.setHeight(newLogicalExtent);
        newSampleRect.setHeight(previousSampleRect.height() + signedLength);
    } else {
        newLogicalSize.setWidth(newLogicalExtent);
        newSampleRect.setWidth(previousSampleRect.width() + signedLength);
    }

    m_originalPixmap = newPixmap;
    recognitionSourceChanged();
    setContentLogicalSize(newLogicalSize);
    setSourceSampleRect(newSampleRect);
    // Region layout metadata describes the old pixel grid.
    m_storedRegions.clear();
    m_hasMultiRegionData = false;
    m_nativeResolutionExport = false;

    entry.croppedPixmap = m_originalPixmap;
    entry.croppedContentLogicalSize = baseContentLogicalSize();
    entry.croppedSourceSampleRect = sourceSampleRect();
    entry.croppedRotationAngle = m_rotationAngle;
    entry.croppedFlipH = m_flipHorizontal;
    entry.croppedFlipV = m_flipVertical;
    entry.croppedStoredRegions = m_storedRegions;
    entry.croppedHasMultiRegionData = m_hasMultiRegionData;
    entry.croppedNativeResolutionExport = m_nativeResolutionExport;

    if (m_annotationLayer) {
        m_annotationLayer->endModifyCoalescing();
        entry.annotationHistoryState = m_annotationLayer->historyStateToken();
        entry.layoutHistoryCeiling = m_annotationLayer->latestHistoryGeneration();
        const QPointF shift = ImageStrip::shiftAfter(request.axis, request.operation, toolLength);
        // Store the seam in uncropped coordinates. The mapping must survive
        // crop history eviction and apply to annotations added after the edit.
        qreal cropOffset = 0;
        for (const auto& crop : std::as_const(m_liveCrops))
            cropOffset += rows ? crop.offset.y() : crop.offset.x();
        // The tool extent is rounded at display zoom. Use source pixels for
        // the inverse mapping and keep the actual tool shift for snapshots.
        const qreal sourceLength = request.length / dpr;
        const qreal gap = request.operation == ImageStrip::Operation::Insert ? sourceLength : 0;
        entry.liveStrip = {cropOffset, gridExtent / dpr, (gridExtent + signedLengthForScale) / dpr,
                           request.start / dpr + gap / 2,
                           ImageStrip::shiftAfter(request.axis, request.operation, sourceLength),
                           entry.layoutHistoryCeiling, {}};
        const qreal toolMiddle = request.operation == ImageStrip::Operation::Remove
            ? toolStart + toolLength / 2.0 : toolStart;
        m_annotationLayer->translateLayoutOwnedItems(entry.layoutHistoryCeiling,
            [&](AnnotationLayer::LayoutItemKey key, const AnnotationItem& annotation) {
                ImageStrip::Placement placement = placementOf(annotation);
                if (placement == ImageStrip::Placement::Crossing) {
                    // Only Undo snapshots get here: follow their center.
                    const QPointF center = QRectF(annotation.boundingRect()).center();
                    placement = (rows ? center.y() : center.x()) >= toolMiddle
                        ? ImageStrip::Placement::After : ImageStrip::Placement::Before;
                }
                const QPointF movement = isMosaic(annotation) ? entry.liveStrip.shift : shift;
                const QPointF delta = placement == ImageStrip::Placement::After ? movement : QPointF();
                entry.layoutAnnotationOffsets.insert(key, delta);
                return displayShift(annotation, delta, m_mosaicScale);
            });
        // Live Update discards the strip's undo entry but still needs these.
        entry.liveStrip.historyShifts = entry.layoutAnnotationOffsets;
        m_liveStrips.append(entry.liveStrip);
    }

    recordImageEdit(std::move(entry));

    m_cachedRotation = -1;
    leaveCropTool();
    updateSize();
    updateToolbarPosition();
    syncCropHandlerImageSize();
    updateUndoRedoState();
    return true;
}

CropToolHandler* PinWindow::cropToolHandler() const
{
    return m_toolManager
        ? dynamic_cast<CropToolHandler*>(m_toolManager->handler(ToolId::Crop))
        : nullptr;
}

bool PinWindow::isCropToolActive() const
{
    return m_annotationMode && m_currentToolId == ToolId::Crop && m_toolManager;
}

void PinWindow::syncCropDraftUi()
{
    CropToolHandler* cropHandler = cropToolHandler();
    if (!cropHandler) {
        return;
    }
    if (m_subToolbar) {
        // Shown the way the pin shows the image: a quarter turn swaps the sides.
        QSize shownSize = cropHandler->draftRect().size();
        if (m_rotationAngle % 180 != 0) shownSize.transpose();
        auto* optionsVM = m_subToolbar->viewModel();
        optionsVM->setCropAspect(static_cast<int>(cropHandler->aspect()));
        optionsVM->setCropDraft(cropHandler->hasDraft(), shownSize);
        updateSubToolbarPosition();
    }
    update();
}

void PinWindow::refreshCropCursor()
{
    auto& cursorManager = CursorManager::instance();
    cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
    cursorManager.updateToolCursorForWidget(this);
    cursorManager.reapplyCursorForWidget(this);
}

bool PinWindow::handleCropDraftKey(QKeyEvent* event)
{
    if (!isCropToolActive()) {
        return false;
    }
    CropToolHandler* cropHandler = cropToolHandler();
    if (!cropHandler || !cropHandler->hasDraft()) {
        return false;
    }

    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        commitCropDraft();
        return true;
    }

    QPoint sourceStep;
    if (!arrowKeySourceStep(event, &sourceStep)) {
        return false;
    }
    cropHandler->nudgeDraft(sourceStep);
    return true;
}

bool PinWindow::arrowKeySourceStep(const QKeyEvent* event, QPoint* sourceStep) const
{
    static const QHash<int, QPoint> kArrowSteps = {
        {Qt::Key_Left, QPoint(-1, 0)},
        {Qt::Key_Right, QPoint(1, 0)},
        {Qt::Key_Up, QPoint(0, -1)},
        {Qt::Key_Down, QPoint(0, 1)},
    };
    const auto step = kArrowSteps.constFind(event->key());
    if (step == kArrowSteps.constEnd()) {
        return false;
    }
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    if (modifiers != Qt::NoModifier && modifiers != Qt::ShiftModifier) {
        return false;
    }
    // Arrows follow the screen; drafts are stored unrotated and unmirrored.
    const int distance = modifiers == Qt::ShiftModifier ? kCropNudgeLargeStep : kCropNudgeStep;
    *sourceStep = buildOrientationLinearTransform(
        m_rotationAngle, m_flipHorizontal, m_flipVertical).inverted().map(QPointF(*step) * distance).toPoint();
    return true;
}

void PinWindow::applyCrop(const QRect& cropRect)
{
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
    if (cropRect.isEmpty()) return;

    // Crop tool coordinates follow the same space used by annotation tools.
    // This space tracks display size (including zoom) and orientation mapping.
    const QSize toolImageSize = cropToolImageSize();
    if (!toolImageSize.isValid() || toolImageSize.isEmpty()) {
        qWarning() << "PinWindow::applyCrop: invalid crop tool image size:" << toolImageSize;
        return;
    }

    const QRect clampedToolRect = clampCropRectToImagePixels(cropRect, toolImageSize);
    if (clampedToolRect.isEmpty()) {
        qWarning() << "PinWindow::applyCrop: crop rect does not intersect tool bounds."
                   << "cropRect:" << cropRect << "toolImageSize:" << toolImageSize;
        return;
    }

    const QSize sourceLogicalSize = baseContentLogicalSize();
    if (sourceLogicalSize.isEmpty()) {
        qWarning() << "PinWindow::applyCrop: source logical size is empty.";
        return;
    }

    const qreal xScale = static_cast<qreal>(sourceLogicalSize.width()) / toolImageSize.width();
    const qreal yScale = static_cast<qreal>(sourceLogicalSize.height()) / toolImageSize.height();

    const qreal srcLeftF = clampedToolRect.left() * xScale;
    const qreal srcTopF = clampedToolRect.top() * yScale;
    const qreal srcRightF = (clampedToolRect.left() + clampedToolRect.width()) * xScale;
    const qreal srcBottomF = (clampedToolRect.top() + clampedToolRect.height()) * yScale;

    QRect sourceLogicalRect(
        qFloor(srcLeftF),
        qFloor(srcTopF),
        qCeil(srcRightF) - qFloor(srcLeftF),
        qCeil(srcBottomF) - qFloor(srcTopF));

    sourceLogicalRect = sourceLogicalRect.intersected(QRect(QPoint(0, 0), sourceLogicalSize));
    if (sourceLogicalRect.isEmpty()) {
        qWarning() << "PinWindow::applyCrop: source logical rect is empty after scaling."
                   << "toolRect:" << clampedToolRect << "sourceLogicalSize:" << sourceLogicalSize;
        return;
    }
    const QPoint sourceOffset = sourceLogicalRect.topLeft();
    // Annotations are authored in tool/display space, so keep a matching offset for translation.
    const QPointF annotationOffsetDisplay(
        static_cast<qreal>(sourceOffset.x()) * toolImageSize.width() / sourceLogicalSize.width(),
        static_cast<qreal>(sourceOffset.y()) * toolImageSize.height() / sourceLogicalSize.height());

    const QRectF previousSampleRect = sourceSampleRect();
    const QRectF exactPhysicalCropRect(
        previousSampleRect.left()
            + (static_cast<qreal>(sourceLogicalRect.left()) * previousSampleRect.width()
               / sourceLogicalSize.width()),
        previousSampleRect.top()
            + (static_cast<qreal>(sourceLogicalRect.top()) * previousSampleRect.height()
               / sourceLogicalSize.height()),
        static_cast<qreal>(sourceLogicalRect.width()) * previousSampleRect.width()
            / sourceLogicalSize.width(),
        static_cast<qreal>(sourceLogicalRect.height()) * previousSampleRect.height()
            / sourceLogicalSize.height());

    commitCropGeometry(exactPhysicalCropRect, sourceLogicalRect.size(), annotationOffsetDisplay);
}

bool PinWindow::commitCropGeometry(const QRectF& exactPhysicalCropRect,
                                   const QSize& croppedLogicalSize,
                                   const QPointF& annotationOffsetDisplay)
{
    if (rejectStretchedMosaics()) return false;
    qreal dpr = m_originalPixmap.devicePixelRatio();
    if (dpr <= 0.0) dpr = 1.0;
    const QRectF previousSampleRect = sourceSampleRect();

    // Convert the exact sampled crop into a covering device rect for QPixmap::copy.
    const QRect deviceRect = coveringRectForRectF(exactPhysicalCropRect);

    // Validate device rect against actual pixmap bounds
    QRect pixmapBounds(0, 0, m_originalPixmap.width(), m_originalPixmap.height());
    QRect clampedDeviceRect = deviceRect.intersected(pixmapBounds);
    if (clampedDeviceRect.isEmpty()) {
        qWarning() << "PinWindow::commitCropGeometry: crop rect does not intersect pixmap bounds."
                    << "deviceRect:" << deviceRect << "pixmapSize:" << m_originalPixmap.size();
        return false;
    }

    QPixmap cropped = m_originalPixmap.copy(clampedDeviceRect);
    if (cropped.isNull()) {
        qWarning() << "PinWindow::commitCropGeometry: QPixmap::copy returned null for rect:" << clampedDeviceRect;
        return false;
    }

    // Save current state for undo AFTER validation succeeds
    CropUndoEntry entry;
    entry.pixmap = m_originalPixmap;
    entry.contentLogicalSize = baseContentLogicalSize();
    entry.sourceSampleRect = previousSampleRect;
    entry.rotationAngle = m_rotationAngle;
    entry.flipH = m_flipHorizontal;
    entry.flipV = m_flipVertical;
    entry.storedRegions = m_storedRegions;
    entry.hasMultiRegionData = m_hasMultiRegionData;
    entry.nativeResolutionExport = m_nativeResolutionExport;

    // Apply the cropped pixmap
    m_originalPixmap = cropped;
    recognitionSourceChanged();
    m_originalPixmap.setDevicePixelRatio(dpr);
    setContentLogicalSize(croppedLogicalSize);
    setSourceSampleRect(exactPhysicalCropRect.translated(-clampedDeviceRect.topLeft()));

    // Cropping changes the canvas bounds/origin, so stored multi-region layout
    // metadata no longer matches the image.
    m_storedRegions.clear();
    m_hasMultiRegionData = false;
    m_nativeResolutionExport = false;
    entry.croppedPixmap = m_originalPixmap;
    entry.croppedContentLogicalSize = baseContentLogicalSize();
    entry.croppedSourceSampleRect = sourceSampleRect();
    entry.croppedRotationAngle = m_rotationAngle;
    entry.croppedFlipH = m_flipHorizontal;
    entry.croppedFlipV = m_flipVertical;
    entry.croppedStoredRegions = m_storedRegions;
    entry.croppedHasMultiRegionData = m_hasMultiRegionData;
    entry.croppedNativeResolutionExport = m_nativeResolutionExport;

    // Invalidate transform cache
    m_cachedRotation = -1;

    // Translate annotations in display/tool coordinates (same space as tool input).
    if (m_annotationLayer) {
        entry.annotationHistoryState = m_annotationLayer->historyStateToken();
        // Display dimensions are rounded at low zoom. Keep the exact origin
        // for annotations drawn after the crop, even if the zoom changes.
        const QPointF sourceOffset = (exactPhysicalCropRect.topLeft() - previousSampleRect.topLeft()) / dpr;
        entry.liveCrop = LiveCrop{sourceOffset, annotationOffsetDisplay,
                                  m_annotationLayer->latestHistoryGeneration(), m_zoomLevel,
                                  m_annotationLayer->latestAnnotationId()};
        m_liveCrops.append(*entry.liveCrop);
        m_annotationLayer->translateOwnedItems([this, &entry](const AnnotationItem& item) {
            return -entry.liveCrop->translation(isMosaic(item), m_mosaicScale);
        });
    }

    recordImageEdit(std::move(entry));

    leaveCropTool();

    // Update display
    updateSize();
    updateToolbarPosition();
    syncCropHandlerImageSize();
    updateUndoRedoState();
    return true;
}

void PinWindow::leaveCropTool()
{
    // Exit crop mode and switch to Selection
    if (m_toolbar) {
        m_toolbar->viewModel()->setActiveTool(static_cast<int>(ToolId::Selection));
    }
    m_currentToolId = ToolId::Selection;
    if (m_toolManager) {
        m_toolManager->setCurrentTool(ToolId::Selection);
    }
    exitAnnotationMode();
}

QSize PinWindow::cropSourcePixelSize() const
{
    const QRectF sampleRect = sourceSampleRect();
    if (sampleRect.isEmpty()) {
        return QSize();
    }
    return QSize(qMax(1, qRound(sampleRect.width())), qMax(1, qRound(sampleRect.height())));
}

bool PinWindow::applyCropSourcePixels(const QRect& sourcePixelRect)
{
    // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();

    const QSize gridSize = cropSourcePixelSize();
    const QSize toolImageSize = cropToolImageSize();
    const QRect pixelRect = sourcePixelRect.intersected(QRect(QPoint(0, 0), gridSize));
    if (pixelRect.isEmpty() || toolImageSize.isEmpty()) {
        qWarning() << "PinWindow::applyCropSourcePixels: nothing to crop."
                   << "rect:" << sourcePixelRect << "source:" << gridSize;
        return false;
    }
    if (pixelRect.size() == gridSize) {
        // The whole image is selected: nothing changes and nothing to undo.
        leaveCropTool();
        return true;
    }

    qreal dpr = m_originalPixmap.devicePixelRatio();
    if (dpr <= 0.0) dpr = 1.0;

    // One draft unit is one device pixel of the sampled source.
    const QRectF previousSampleRect = sourceSampleRect();
    const QRectF exactPhysicalCropRect = QRectF(
        previousSampleRect.left() + pixelRect.x(),
        previousSampleRect.top() + pixelRect.y(),
        pixelRect.width(),
        pixelRect.height()).intersected(previousSampleRect);
    if (exactPhysicalCropRect.isEmpty()) {
        qWarning() << "PinWindow::applyCropSourcePixels: crop rect misses the sampled source."
                   << "rect:" << sourcePixelRect << "sample:" << previousSampleRect
                   << "grid:" << gridSize;
        return false;
    }

    const QSize croppedLogicalSize(qMax(1, qRound(pixelRect.width() / dpr)),
                                   qMax(1, qRound(pixelRect.height() / dpr)));
    // Annotations live in tool/display space, which may be zoomed.
    const QPointF annotationOffsetDisplay(
        static_cast<qreal>(pixelRect.x()) * toolImageSize.width() / gridSize.width(),
        static_cast<qreal>(pixelRect.y()) * toolImageSize.height() / gridSize.height());
    return commitCropGeometry(exactPhysicalCropRect, croppedLogicalSize, annotationOffsetDisplay);
}

bool PinWindow::hasOwnedAnnotations() const
{
    if (!m_annotationLayer) {
        return false;
    }
    // Undone and erased annotations count: they move with the crop too.
    bool any = false;
    std::as_const(*m_annotationLayer).forEachItem(
        [&any](const AnnotationItem*) { any = true; }, true);
    return any;
}

QSize PinWindow::cropPositionStep() const
{
    // With nothing drawn on the image the draft may sit on any source pixel.
    if (!hasOwnedAnnotations()) {
        return QSize(1, 1);
    }
    const QSize gridSize = cropSourcePixelSize();
    const QSize toolImageSize = cropToolImageSize();
    if (gridSize.isEmpty() || toolImageSize.isEmpty()) {
        return QSize(1, 1);
    }
    // Otherwise only on pixels that are a whole number of annotation units
    // from the corner, so the crop moves every annotation exactly.
    const int stepX = CropDraftModel::exactPositionStep(
        static_cast<qreal>(toolImageSize.width()) / gridSize.width());
    const int stepY = CropDraftModel::exactPositionStep(
        static_cast<qreal>(toolImageSize.height()) / gridSize.height());
    return QSize(qMax(1, stepX), qMax(1, stepY));
}

bool PinWindow::commitCropDraft()
{
    CropToolHandler* cropHandler = cropToolHandler();
    if (!cropHandler || !isCropToolActive() || !cropHandler->hasDraft()) {
        return false;
    }
    // A press that began a drag (the second press of a double-click, say)
    // must not hold the commit back.
    cropHandler->cancelDrawing();
    if (cropHandler->commitDraft()) {
        return true;
    }
    // Refused: say so, instead of swallowing Enter or the click.
    m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("Unable to crop this selection"));
    return false;
}

void PinWindow::cancelImageEditGesture()
{
    CropToolHandler* cropHandler = cropToolHandler();
    CutOutToolHandler* cutOutHandler = cutOutToolHandler();
    const bool cropDrawing = cropHandler && cropHandler->isDrawing();
    const bool cutOutDrawing = cutOutHandler && cutOutHandler->isDrawing();
    if (cropDrawing) {
        cropHandler->cancelDrawing();
    }
    if (cutOutDrawing) {
        cutOutHandler->cancelDrawing();
    }
    if (cropDrawing || cutOutDrawing) {
        refreshCropCursor();
        update();
    }
}

bool PinWindow::commitCutOutDraft()
{
    CutOutToolHandler* cutOutHandler = cutOutToolHandler();
    if (!cutOutHandler || !isCutOutToolActive() || !cutOutHandler->hasDraft()) {
        return false;
    }
    // As for crop: the second press of a double-click began a drag.
    cutOutHandler->cancelDrawing();
    // applyStrip() explains every refusal itself.
    return cutOutHandler->commitDraft();
}

void PinWindow::recordImageEdit(CropUndoEntry&& entry)
{
    // A new edit is the only operation that grows the joint Undo/Redo history.
    // Undo and Redo transfer the same snapshots, including the active canvas.
    clearCropRedoHistory();
    m_cropUndoStack.append(std::move(entry));

    // Adjacent edits share their boundary pixmap. Layouts also share region
    // images across snapshots. Count physical pixels without reading them back.
    QSet<qint64> pixmaps;
    QSet<qint64> images;
    qint64 bytes = 0;
    const auto charge = [&](const QPixmap& pixmap, const QVector<LayoutRegion>& regions) {
        if (!pixmap.isNull() && !pixmaps.contains(pixmap.cacheKey())) {
            pixmaps.insert(pixmap.cacheKey());
            bytes += qint64(pixmap.width()) * pixmap.height() * pixmap.depth() / 8;
        }
        for (const auto& region : regions) {
            const auto& image = region.image;
            if (image.isNull() || images.contains(image.cacheKey())) continue;
            images.insert(image.cacheKey());
            bytes += image.sizeInBytes();
        }
    };

    // Keep a contiguous suffix. Even a single oversized edit must be undoable.
    qsizetype keep = 0;
    for (auto it = m_cropUndoStack.crbegin(); it != m_cropUndoStack.crend(); ++it) {
        if (keep == kMaxCropUndoSize) break;
        charge(it->croppedPixmap, it->croppedStoredRegions);
        charge(it->pixmap, it->storedRegions);
        if (bytes > m_imageHistoryBudget && keep > 0) break;
        ++keep;
    }
    if (keep < m_cropUndoStack.size())
        m_cropUndoStack.remove(0, m_cropUndoStack.size() - keep);
}

void PinWindow::undoCrop()
{
    if (rejectStretchedMosaics()) return;
    if (m_cropUndoStack.isEmpty()) return;

    // Restore previous state
    CropUndoEntry entry = m_cropUndoStack.takeLast();
    m_originalPixmap = entry.pixmap;
    recognitionSourceChanged();
    setContentLogicalSize(entry.contentLogicalSize);
    setSourceSampleRect(entry.sourceSampleRect);
    m_rotationAngle = entry.rotationAngle;
    m_flipHorizontal = entry.flipH;
    m_flipVertical = entry.flipV;
    m_storedRegions = entry.storedRegions;
    m_hasMultiRegionData = entry.hasMultiRegionData;
    m_nativeResolutionExport = entry.nativeResolutionExport;

    if (entry.isStrip && !m_liveStrips.isEmpty()) m_liveStrips.removeLast();
    if (m_annotationLayer) {
        if (entry.isLayout || entry.isStrip) {
            m_annotationLayer->translateLayoutOwnedItems(entry.layoutHistoryCeiling,
                [this, &entry](AnnotationLayer::LayoutItemKey key, const AnnotationItem& item) {
                    return -displayShift(item, entry.layoutAnnotationOffsets.value(key), m_mosaicScale);
                });
        } else if (entry.liveCrop) {
            if (!m_liveCrops.isEmpty()) m_liveCrops.removeLast();
            m_annotationLayer->translateOwnedItems([this, &entry](const AnnotationItem& item) {
                return entry.liveCrop->translation(isMosaic(item), m_mosaicScale);
            });
        }
    }
    m_cropRedoStack.append(std::move(entry));

    // Invalidate transform cache
    m_cachedRotation = -1;

    // Update display
    updateSize();
    updateToolbarPosition();
    syncCropHandlerImageSize();
    updateUndoRedoState();

}

void PinWindow::redoCrop()
{
    if (rejectStretchedMosaics()) return;
    if (m_cropRedoStack.isEmpty()) return;

    CropUndoEntry entry = m_cropRedoStack.takeLast();
    m_originalPixmap = entry.croppedPixmap;
    recognitionSourceChanged();
    setContentLogicalSize(entry.croppedContentLogicalSize);
    setSourceSampleRect(entry.croppedSourceSampleRect);
    m_rotationAngle = entry.croppedRotationAngle;
    m_flipHorizontal = entry.croppedFlipH;
    m_flipVertical = entry.croppedFlipV;
    m_storedRegions = entry.croppedStoredRegions;
    m_hasMultiRegionData = entry.croppedHasMultiRegionData;
    m_nativeResolutionExport = entry.croppedNativeResolutionExport;

    if (m_annotationLayer) {
        if (entry.isStrip) {
            // The same per-item shifts the strip applied the first time.
            m_liveStrips.append(entry.liveStrip);
            m_annotationLayer->translateLayoutOwnedItems(entry.layoutHistoryCeiling,
                [this, &entry](AnnotationLayer::LayoutItemKey key, const AnnotationItem& item) {
                    return displayShift(item, entry.layoutAnnotationOffsets.value(key), m_mosaicScale);
                });
        } else if (entry.isLayout) {
            m_annotationLayer->translateLayoutOwnedItems(entry.layoutHistoryCeiling,
                [this, &entry](AnnotationLayer::LayoutItemKey key, const AnnotationItem& item) {
                    const bool mosaic = isMosaic(item);
                    // At low zoom a rounded center can land in the gap between
                    // regions. Replay the original owner's shift when available.
                    if (mosaic && entry.layoutAnnotationOffsets.contains(key))
                        return displayShift(item, entry.layoutAnnotationOffsets.value(key), m_mosaicScale);
                    const QPointF delta = mosaic
                        ? RegionLayoutManager::modelTranslationBetween(
                            mosaicModelCenter(item, m_mosaicScale), entry.storedRegions, entry.croppedStoredRegions)
                        : RegionLayoutManager::annotationTranslationBetween(
                            item, entry.storedRegions, entry.croppedStoredRegions, entry.layoutViewScale);
                    entry.layoutAnnotationOffsets.insert(key, delta);
                    return displayShift(item, delta, m_mosaicScale);
                });
        } else if (entry.liveCrop) {
            m_liveCrops.append(*entry.liveCrop);
            m_annotationLayer->translateOwnedItems([this, &entry](const AnnotationItem& item) {
                return -entry.liveCrop->translation(isMosaic(item), m_mosaicScale);
            });
        }
    }

    m_cropUndoStack.append(std::move(entry));

    m_cachedRotation = -1;

    updateSize();
    updateToolbarPosition();
    syncCropHandlerImageSize();
    updateUndoRedoState();

}

bool PinWindow::canUndoCrop()
{
    pruneInvalidCropHistory();
    return !m_cropUndoStack.isEmpty();
}

bool PinWindow::canRedoCrop()
{
    pruneInvalidCropHistory();
    if (m_cropRedoStack.isEmpty()) {
        return false;
    }
    if (!m_annotationLayer) {
        return true;
    }

    return matchesCropAnnotationBoundary(m_cropRedoStack.constLast());
}

std::optional<quint64> PinWindow::cropRedoCeiling() const
{
    // Snapshots made on a later canvas cannot be replayed once the image
    // edit they depend on is gone. Image-only undo entries keep their grid.
    std::optional<quint64> ceiling;
    for (const auto& entry : m_cropRedoStack) {
        if (!entry.isStrip && !entry.isLayout && !entry.liveCrop) continue;
        const quint64 generation = entry.liveCrop ? entry.liveCrop->historyCeiling : entry.layoutHistoryCeiling;
        if (!ceiling || generation < *ceiling) ceiling = generation;
    }
    return ceiling;
}

void PinWindow::clearCropRedoHistory()
{
    const auto ceiling = cropRedoCeiling();
    if (m_annotationLayer && ceiling) m_annotationLayer->discardRedoAfter(*ceiling);
    m_cropRedoStack.clear();
}

void PinWindow::clearCropUndoHistory()
{
    if (m_cropUndoStack.isEmpty() && m_cropRedoStack.isEmpty()) {
        return;
    }

    m_cropUndoStack.clear();
    clearCropRedoHistory();
    updateUndoRedoState();
}

bool PinWindow::matchesCropAnnotationBoundary(const CropUndoEntry& entry) const
{
    if (!m_annotationLayer) {
        return true;
    }

    return m_annotationLayer->historyStateToken() == entry.annotationHistoryState;
}

void PinWindow::pruneInvalidCropHistory()
{
    if (!m_annotationLayer || m_annotationLayer->isHistoryLocked()) {
        return;
    }

    using Relation = AnnotationLayer::HistoryStateRelation;
    auto pruneInvalidPrefix = [this](QVector<CropUndoEntry>& stack,
                                     Relation firstValid,
                                     Relation secondValid) {
        qsizetype lastInvalid = -1;
        for (qsizetype i = 0; i < stack.size(); ++i) {
            const Relation relation = m_annotationLayer->historyStateRelation(
                stack.at(i).annotationHistoryState);
            if (relation != firstValid && relation != secondValid) {
                lastInvalid = i;
            }
        }
        if (lastInvalid >= 0) {
            stack.remove(0, lastInvalid + 1);
        }
    };

    // Applied crop boundaries are valid only in the current state or the
    // annotation undo path. Crop redo boundaries have the inverse direction;
    // UndoReachable there means a new annotation branch invalidated the redo.
    pruneInvalidPrefix(m_cropUndoStack, Relation::Current, Relation::UndoReachable);
    pruneInvalidPrefix(m_cropRedoStack, Relation::Current, Relation::RedoReachable);
}

void PinWindow::updateUndoRedoState()
{
    if (m_annotationLayer) {
        pruneInvalidCropHistory();
    }

    if (m_toolbar && m_annotationLayer) {
        // A drag in progress blocks history too (#237); crop undo included.
        const bool historyLocked = m_annotationLayer->isHistoryLocked() || m_annotationLayer->isAnyGestureActive();
        const bool canUndo = !historyLocked &&
            (m_annotationLayer->canUndo() || canUndoCrop());
        const bool canRedo = !historyLocked &&
            (m_annotationLayer->canRedo() || canRedoCrop());
        m_toolbar->viewModel()->setCanUndo(canUndo);
        m_toolbar->viewModel()->setCanRedo(canRedo);
    }
}

bool PinWindow::isAnnotationTool(ToolId toolId) const
{
    return ToolTraits::isAnnotationTool(toolId);
}

bool PinWindow::mosaicExportFailed(MosaicRenderPass pass, QString* error) const
{
    if (!m_annotationLayer) return false;
    // Check the preview before export redraws the strokes with another DPR.
    // Export-only failures (e.g. a resampled merge) belong to that attempt.
    bool failed = false;
    for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
        const auto* stroke = dynamic_cast<const MosaicStroke*>(m_annotationLayer->itemAt(int(i)));
        if (stroke && stroke->isVisible() && stroke->renderFailed()) {
            failed = true;
            if (pass == MosaicRenderPass::Export) stroke->clearRenderFailure();
        }
    }
    if (failed && error)
        *error = tr("Cannot export because a mosaic could not be rendered. Try zooming out.");
    return failed;
}

QPixmap PinWindow::getExportPixmapWithAnnotations() const
{
    QString error;
    const auto result = renderAnnotatedPixmap(&error);
    if (!error.isEmpty()) m_toast->showToast(SnapTray::QmlToast::Level::Error, error);
    return result;
}

QPixmap PinWindow::renderAnnotatedPixmap(QString* error) const
{
    if (mosaicExportFailed(MosaicRenderPass::Preview, error)) return {};
    QPixmap result = getExportPixmap();
    if (result.isNull()) {
        return result;
    }

    // Draw annotations onto the exported pixmap
    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    drawAnnotationsForExport(painter, logicalSizeFromPixmap(result));
    painter.end();

    return mosaicExportFailed(MosaicRenderPass::Export, error) ? QPixmap() : result;
}

PinLayoutGeometry::Source PinWindow::mergeSourceGeometry() const
{
    const qreal dpr = m_originalPixmap.devicePixelRatio();
    QSize logicalSize = transformedContentLogicalSize();
    if (isRegionLayoutMode()) {
        if (!m_regionLayoutManager->arrangementValid()) return {};
        QRect bounds;
        for (const auto& region : m_regionLayoutManager->regions()) bounds = bounds.united(region.rect);
        logicalSize = transformedLogicalSizeForRotation(bounds.size(), m_rotationAngle);
    }
    if (!PinLayoutGeometry::safeOutputSize(logicalSize, dpr)) return {};
    return {CoordinateHelper::toPhysical(logicalSize, dpr), dpr};
}

QPixmap PinWindow::exportPixmapForMerge() const
{
    QString error;
    const auto result = renderNativeSnapshot(&error);
    if (!error.isEmpty()) m_toast->showToast(SnapTray::QmlToast::Level::Error, error);
    return result;
}

QPixmap PinWindow::renderNativeSnapshot(QString* error) const
{
    if (mosaicExportFailed(MosaicRenderPass::Preview, error)) return {};
    if (mergeSourceGeometry().pixels.isEmpty()) return {};

    // Merge output is reopened in a PinWindow, so avoid baking display effects
    // (opacity/watermark) that the destination window can apply again.
    QPixmap result;
    bool usedActiveLayout = false;
    QSize activeLayoutSize;
    if (isRegionLayoutMode() && m_regionLayoutManager) {
        if (!m_regionLayoutManager->arrangementValid()) return {};
        const qreal dpr = m_originalPixmap.devicePixelRatio();
        const QPixmap layoutPixmap = m_regionLayoutManager->recomposeImage(dpr);
        if (layoutPixmap.isNull()) return {};
        activeLayoutSize = logicalSizeFromPixmap(layoutPixmap);
        result = layoutPixmap;
        if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
            result = layoutPixmap.transformed(buildOrientationLinearTransform(
                m_rotationAngle, m_flipHorizontal, m_flipVertical), Qt::SmoothTransformation);
            result.setDevicePixelRatio(dpr);
        }
        usedActiveLayout = true;
    } else {
        result = getExportPixmapCore(false, true);
    }
    if (result.isNull()) {
        return result;
    }

    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    if (usedActiveLayout) {
        drawRegionLayoutAnnotations(
            painter, activeLayoutSize, true, true);
    } else {
        drawAnnotationsForExport(painter, logicalSizeFromPixmap(result), true);
    }
    painter.end();

    return mosaicExportFailed(MosaicRenderPass::Export, error) ? QPixmap() : result;
}

QSize PinWindow::regionLayoutContentViewSize(const QSize& layoutSize) const
{
    const QSize orientedSize = transformedLogicalSizeForRotation(
        layoutSize, m_rotationAngle);
    return CoordinateHelper::toPhysical(orientedSize, m_zoomLevel);
}

QSize PinWindow::regionLayoutViewportSize(const QSize& layoutSize) const
{
    const QSize contentSize = regionLayoutContentViewSize(layoutSize);
    const int controlsWidth =
        RegionLayoutRenderer::buttonWidth() * 2 +
        LayoutModeConstants::kButtonSpacing +
        LayoutModeConstants::kButtonMargin * 2;
    const int controlsHeight =
        LayoutModeConstants::kButtonHeight +
        LayoutModeConstants::kButtonMargin * 2;
    return QSize(qMax(contentSize.width(), controlsWidth),
                 contentSize.height() + controlsHeight);
}

QRect PinWindow::regionLayoutControlsRect(const QSize& layoutSize) const
{
    const QSize contentSize = regionLayoutContentViewSize(layoutSize);
    const QSize viewportSize = regionLayoutViewportSize(layoutSize);
    return QRect(0,
                 contentSize.height(),
                 viewportSize.width(),
                 viewportSize.height() - contentSize.height());
}

QTransform PinWindow::regionLayoutViewTransform(const QSize& layoutSize) const
{
    const QSize contentViewSize = regionLayoutContentViewSize(layoutSize);
    QTransform transform = buildPinWindowTransform(
        QRectF(QPointF(0.0, 0.0), QSizeF(contentViewSize)),
        m_rotationAngle,
        m_flipHorizontal,
        m_flipVertical);
    transform.scale(m_zoomLevel, m_zoomLevel);
    return transform;
}

QPoint PinWindow::regionLayoutPositionFromWidget(const QPointF& widgetPos) const
{
    if (!m_regionLayoutManager) {
        return widgetPos.toPoint();
    }
    bool invertible = false;
    const QTransform inverse = regionLayoutViewTransform(
        m_regionLayoutManager->canvasBounds().size()).inverted(&invertible);
    if (!invertible) {
        return widgetPos.toPoint();
    }
    return inverse.map(widgetPos).toPoint();
}

ResizeHandler::Edge PinWindow::regionLayoutHandleAtWidget(
    const QPoint& widgetPos) const
{
    if (!m_regionLayoutManager) {
        return ResizeHandler::Edge::None;
    }
    const int selectedIndex = m_regionLayoutManager->selectedIndex();
    const auto regions = m_regionLayoutManager->regions();
    if (selectedIndex < 0 || selectedIndex >= regions.size()) {
        return ResizeHandler::Edge::None;
    }

    static constexpr ResizeHandler::Edge kEdges[] = {
        ResizeHandler::Edge::TopLeft,
        ResizeHandler::Edge::Top,
        ResizeHandler::Edge::TopRight,
        ResizeHandler::Edge::Right,
        ResizeHandler::Edge::BottomRight,
        ResizeHandler::Edge::Bottom,
        ResizeHandler::Edge::BottomLeft,
        ResizeHandler::Edge::Left
    };
    const QTransform modelToView = regionLayoutViewTransform(
        m_regionLayoutManager->canvasBounds().size());
    const QRectF modelRect(regions[selectedIndex].rect);
    const int halfHandle = LayoutModeConstants::kHandleSize / 2;
    ResizeHandler::Edge closestEdge = ResizeHandler::Edge::None;
    qreal closestDistanceSquared = (std::numeric_limits<qreal>::max)();
    for (const auto edge : kEdges) {
        const QPoint center = snappedLayoutHandlePosition(
            modelRect, edge, modelToView);
        const QRect hitRect = QRect(
            center.x() - halfHandle,
            center.y() - halfHandle,
            LayoutModeConstants::kHandleSize,
            LayoutModeConstants::kHandleSize).adjusted(
                -LayoutModeConstants::kHandleHitMargin,
                -LayoutModeConstants::kHandleHitMargin,
                LayoutModeConstants::kHandleHitMargin,
                LayoutModeConstants::kHandleHitMargin);
        if (hitRect.contains(widgetPos)) {
            const QPoint delta = widgetPos - center;
            const qreal distanceSquared =
                static_cast<qreal>(delta.x()) * delta.x() +
                static_cast<qreal>(delta.y()) * delta.y();
            if (distanceSquared < closestDistanceSquared) {
                closestDistanceSquared = distanceSquared;
                closestEdge = edge;
            }
        }
    }
    return closestEdge;
}

void PinWindow::keepRegionLayoutControlsOnScreen()
{
    if (!m_regionLayoutManager) {
        return;
    }
    // Both the larger overlap and the top-left corner can move to another
    // screen when a flipped canvas grows. Keep the original screen as anchor.
    QScreen* targetScreen = QGuiApplication::screenAt(
        m_hasRegionLayoutOriginalWindowPos ? m_regionLayoutOriginalWindowPos : pos());
    if (!targetScreen) {
        targetScreen = screen();
    }
    if (!targetScreen) {
        targetScreen = QGuiApplication::primaryScreen();
    }
    if (!targetScreen) {
        return;
    }

    const QRect available = targetScreen->availableGeometry();
    const QRect controlsBand = regionLayoutControlsRect(
        m_regionLayoutManager->canvasBounds().size());
    QRect controlsGlobal = RegionLayoutRenderer::confirmButtonRect(controlsBand)
                               .united(RegionLayoutRenderer::cancelButtonRect(controlsBand))
                               .translated(pos());
    QPoint adjustedPos = pos();

    if (controlsGlobal.right() > available.right()) {
        const int delta = controlsGlobal.right() - available.right();
        adjustedPos.rx() -= delta;
        controlsGlobal.translate(-delta, 0);
    }
    if (controlsGlobal.left() < available.left()) {
        const int delta = available.left() - controlsGlobal.left();
        adjustedPos.rx() += delta;
        controlsGlobal.translate(delta, 0);
    }
    if (controlsGlobal.bottom() > available.bottom()) {
        const int delta = controlsGlobal.bottom() - available.bottom();
        adjustedPos.ry() -= delta;
        controlsGlobal.translate(0, -delta);
    }
    if (controlsGlobal.top() < available.top()) {
        const int delta = available.top() - controlsGlobal.top();
        adjustedPos.ry() += delta;
    }

    if (adjustedPos != pos()) {
        move(adjustedPos);
    }
}

void PinWindow::drawRegionLayoutAnnotations(
    QPainter& painter,
    const QSize& layoutSize,
    bool normalizeToRecomposedOrigin,
    bool nativeResolution) const
{
    if (!m_regionLayoutManager || !m_annotationLayer || m_annotationLayer->isEmpty()) {
        return;
    }

    painter.save();
    if (m_rotationAngle != 0 || m_flipHorizontal || m_flipVertical) {
        QSize contentViewSize = nativeResolution ? layoutSize : regionLayoutContentViewSize(layoutSize);
        if (nativeResolution && m_rotationAngle % 180 != 0) contentViewSize.transpose();
        painter.setTransform(
            buildPinWindowTransform(
                QRectF(QPointF(0.0, 0.0), QSizeF(contentViewSize)),
                m_rotationAngle,
                m_flipHorizontal,
                m_flipVertical),
            true);
    }

    if (nativeResolution) painter.scale(1.0 / m_zoomLevel, 1.0 / m_zoomLevel);

    for (size_t i = 0; i < m_annotationLayer->itemCount(); ++i) {
        const AnnotationItem* item = m_annotationLayer->itemAt(static_cast<int>(i));
        if (!item || !item->isVisible()) {
            continue;
        }
        painter.save();
        if (isMosaic(*item)) {
            const QPointF shift = m_regionLayoutManager->modelTranslation(
                mosaicModelCenter(*item, m_mosaicScale), normalizeToRecomposedOrigin);
            painter.translate(shift * m_zoomLevel);
            painter.scale(m_zoomLevel / m_mosaicScale.width(), m_zoomLevel / m_mosaicScale.height());
        } else {
            painter.translate(m_regionLayoutManager->annotationTranslation(
                *item, m_zoomLevel, normalizeToRecomposedOrigin));
        }
        item->draw(painter);
        painter.restore();
    }
    painter.restore();
}

void PinWindow::updateSubToolbarPosition()
{
    if (m_toolbar) {
        QRect toolbarGeom = m_toolbar->geometry();
        if (m_subToolbar && m_subToolbar->isVisible()) {
            m_subToolbar->positionBelow(toolbarGeom);
        }
        if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
            m_emojiPickerPopup->positionAt(toolbarGeom);
        }
    }
}

void PinWindow::hideSubToolbar()
{
    if (m_subToolbar) {
        m_subToolbar->hide();
    }
    if (m_emojiPickerPopup) {
        m_emojiPickerPopup->hide();
    }
}

void PinWindow::showEmojiPickerPopup()
{
    if (!m_emojiPickerPopup) {
        m_emojiPickerPopup = new SnapTray::QmlEmojiPickerPopup(this);
        m_emojiPickerPopup->setParentWidget(this);
        connect(m_emojiPickerPopup, &SnapTray::QmlEmojiPickerPopup::emojiSelected,
                this, &PinWindow::onEmojiSelected);
    }

    // Position below the toolbar
    QRect anchor = m_toolbar ? m_toolbar->geometry() : frameGeometry();
    m_emojiPickerPopup->showAt(anchor);
    if (m_toolbar) {
        m_toolbar->setAssociatedTransientWindow(m_emojiPickerPopup->window());
    }
}

bool PinWindow::isGlobalPosOverFloatingUi(const QPoint& globalPos) const
{
    if (m_toolbar && m_toolbar->isVisible() && m_toolbar->geometry().contains(globalPos)) {
        return true;
    }

    if (m_subToolbar && m_subToolbar->isVisible() && m_subToolbar->geometry().contains(globalPos)) {
        return true;
    }

    if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible() &&
        m_emojiPickerPopup->geometry().contains(globalPos)) {
        return true;
    }

    if (QWidget* popup = QApplication::activePopupWidget(); containsGlobalPoint(popup, globalPos)) {
        return true;
    }

    return false;
}

void PinWindow::syncFloatingUiCursor()
{
    auto& cursorManager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    if (!m_annotationMode) {
        cursorManager.popCursorForWidget(this, CursorContext::Override);
        authority.clearWidgetRequest(this, QStringLiteral("floating.popup"));
        authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.toolbar"));
        authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.subtoolbar"));
        authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.emoji"));
        return;
    }

    const QPoint globalPos = QCursor::pos();
    bool popupMatched = false;
    if (QWidget* popup = QApplication::activePopupWidget();
        containsGlobalPoint(popup, globalPos)) {
        authority.submitWidgetRequest(
            this,
            QStringLiteral("floating.popup"),
            CursorRequestSource::Popup,
            cursorSpecForWidget(popup));
        popupMatched = true;
    } else {
        authority.clearWidgetRequest(this, QStringLiteral("floating.popup"));
    }

    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.toolbar"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.subtoolbar"));
    authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.emoji"));

    if (isGlobalPosOverFloatingUi(globalPos)) {
        cursorManager.popCursorForWidget(this, CursorContext::Override);
        return;
    }

    if (!popupMatched) {
        authority.clearWidgetRequest(this, QStringLiteral("floating.popup"));
        authority.clearWidgetRequest(this, QStringLiteral("floating.overlay.emoji"));
    }

    rebuildManagedCursorAt(mapFromGlobal(globalPos));
}

void PinWindow::rebuildManagedCursorAt(const QPoint& localPos)
{
    if (isRegionLayoutMode()) {
        return;
    }

    auto& cursorManager = CursorManager::instance();

    if (m_annotationMode) {
        if (m_toolManager) {
            cursorManager.updateToolCursorForWidget(this);
        } else {
            cursorManager.pushCursorForWidget(this, CursorContext::Tool, Qt::CrossCursor);
        }

        if (rect().contains(localPos)) {
            updateAnnotationCursor(localPos);
        } else {
            cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
        }
    } else {
        cursorManager.pushCursorForWidget(this, CursorContext::Tool, Qt::ArrowCursor);

        if (rect().contains(localPos) && m_resizeHandler) {
            ResizeHandler::Edge edge = m_resizeHandler->getEdgeAt(localPos, size());
            if (edge != ResizeHandler::Edge::None) {
                cursorManager.setHoverTargetForWidget(
                    this, HoverTarget::WindowEdge, static_cast<int>(edge));
            } else {
                cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
            }
        } else {
            cursorManager.setHoverTargetForWidget(this, HoverTarget::None);
        }
    }

    cursorManager.popCursorForWidget(this, CursorContext::Override);
    cursorManager.reapplyCursorForWidget(this);
}

void PinWindow::restoreAnnotationCursorAt(const QPoint& localPos)
{
    rebuildManagedCursorAt(localPos);
}

QWidget* PinWindow::annotationHostWidget() const
{
    return const_cast<PinWindow*>(this);
}

AnnotationLayer* PinWindow::annotationLayerForContext() const
{
    return m_annotationLayer;
}

InlineTextEditor* PinWindow::inlineTextEditorForContext() const
{
    return m_textEditor;
}

TextAnnotationEditor* PinWindow::textAnnotationEditorForContext() const
{
    return m_textAnnotationEditor;
}

void PinWindow::onContextColorSelected(const QColor& color)
{
    onColorSelected(color);
}

void PinWindow::onContextMoreColorsRequested()
{
    onMoreColorsRequested();
}

void PinWindow::onContextLineWidthChanged(int width)
{
    onWidthChanged(width);
}

void PinWindow::onContextArrowStyleChanged(LineEndStyle style)
{
    onArrowStyleChanged(style);
}

void PinWindow::onContextLineStyleChanged(LineStyle style)
{
    onLineStyleChanged(style);
}

void PinWindow::onContextFontSizeDropdownRequested(const QPoint& pos)
{
    onFontSizeDropdownRequested(pos);
}

void PinWindow::onContextFontFamilyDropdownRequested(const QPoint& pos)
{
    onFontFamilyDropdownRequested(pos);
}

void PinWindow::onContextTextEditingFinished(const QString& text, const QPoint& position)
{
    bool createdNew = m_textAnnotationEditor->finishEditing(text, position, m_textEditor->color());
    if (createdNew) {
        applyTextOrientationCompensation(
            getSelectedTextAnnotation(),
            mapToOriginalCoords(QPointF(position)));
    }
    updateUndoRedoState();
    update();
}

void PinWindow::onContextTextEditingCancelled()
{
    if (m_textAnnotationEditor) {
        m_textAnnotationEditor->cancelEditing();
    }
    update();
}

void PinWindow::onColorSelected(const QColor& color)
{
    if (m_textEditor && m_textEditor->isEditing()) {
        m_textEditor->setColor(color);
    }
    m_annotationColor = color;
    if (m_toolManager) {
        m_toolManager->setColor(color);
    }
    // Save to settings
    AnnotationSettingsManager::instance().saveColor(color);
}

void PinWindow::onWidthChanged(int width)
{
    m_annotationWidth = width;
    if (m_toolManager) {
        m_toolManager->setWidth(width);
    }
    // Update cursor if Mosaic tool is active
    if (m_annotationMode && m_currentToolId == ToolId::Mosaic) {
        updateCursorForTool();
    }
    // Save to the active tool's width slot.
    AnnotationSettingsManager::instance().saveWidthForTool(m_currentToolId, width);
}

void PinWindow::onEmojiSelected(const QString& emoji)
{
    // Set emoji in handler - user clicks canvas to place it (like RegionSelector)
    if (m_toolManager) {
        auto* handler = dynamic_cast<EmojiStickerToolHandler*>(
            m_toolManager->handler(ToolId::EmojiSticker));
        if (handler) {
            handler->setCurrentEmoji(emoji);
        }
    }
}

void PinWindow::onStepBadgeSizeChanged(StepBadgeSize size)
{
    m_stepBadgeSize = size;
    // Save to settings - StepBadgeToolHandler reads from AnnotationSettingsManager
    AnnotationSettingsManager::instance().saveStepBadgeSize(size);
}

void PinWindow::onShapeTypeChanged(ShapeType type)
{
    if (m_toolManager) {
        m_toolManager->setShapeType(static_cast<int>(type));
    }
}

void PinWindow::onShapeFillModeChanged(ShapeFillMode mode)
{
    if (m_toolManager) {
        m_toolManager->setShapeFillMode(static_cast<int>(mode));
    }
}

void PinWindow::onArrowStyleChanged(LineEndStyle style)
{
    if (m_subToolbar && m_subToolbar->viewModel()
        && m_subToolbar->viewModel()->routeToSelection(StyleProperty::ArrowStyle, static_cast<int>(style))) {
        return;
    }
    if (m_subToolbar && m_subToolbar->viewModel()) {
        m_subToolbar->viewModel()->setArrowStyle(static_cast<int>(style));
    }
    if (m_toolManager) {
        m_toolManager->setArrowStyle(style);
    }
    AnnotationSettingsManager::instance().saveArrowStyle(style);
    update();
}

void PinWindow::onLineStyleChanged(LineStyle style)
{
    if (m_subToolbar && m_subToolbar->viewModel()
        && m_subToolbar->viewModel()->routeToSelection(StyleProperty::LineStyle, static_cast<int>(style))) {
        return;
    }
    if (m_subToolbar && m_subToolbar->viewModel()) {
        m_subToolbar->viewModel()->setLineStyle(static_cast<int>(style));
    }
    if (m_toolManager) {
        m_toolManager->setLineStyle(style);
    }
    AnnotationSettingsManager::instance().saveLineStyle(style);
    update();
}

void PinWindow::onFontSizeDropdownRequested(const QPoint& pos)
{
    if (m_annotationContext && m_settingsHelper) {
        m_annotationContext->showTextFontSizeDropdown(*m_settingsHelper, pos);
    }
}

void PinWindow::onFontFamilyDropdownRequested(const QPoint& pos)
{
    if (m_annotationContext && m_settingsHelper) {
        m_annotationContext->showTextFontFamilyDropdown(*m_settingsHelper, pos);
    }
}

void PinWindow::onFontSizeSelected(int size)
{
    if (m_subToolbar && m_subToolbar->viewModel()
        && m_subToolbar->viewModel()->routeToSelection(StyleProperty::FontSize, size)) {
        return;
    }
    if (m_annotationContext) {
        m_annotationContext->applyTextFontSize(size);
    }
}

void PinWindow::onFontFamilySelected(const QString& family)
{
    if (m_subToolbar && m_subToolbar->viewModel()
        && m_subToolbar->viewModel()->routeToSelection(StyleProperty::FontFamily, family)) {
        return;
    }
    if (m_annotationContext) {
        m_annotationContext->applyTextFontFamily(family);
    }
}

void PinWindow::onMoreColorsRequested()
{
    const bool editingSelection = m_subToolbar && m_subToolbar->viewModel()->editingSelection();
    if (m_subToolbar && !editingSelection)
        m_subToolbar->viewModel()->setCurrentColor(m_annotationColor);

    AnnotationContext::showColorPickerDialog(
        this,
        m_colorPickerDialog,
        editingSelection ? m_subToolbar->viewModel()->currentColor() : m_annotationColor,
        frameGeometry().center(),
        [this](const QColor& color) {
            if (m_subToolbar
                && m_subToolbar->viewModel()->routeToSelection(StyleProperty::Color, color)) {
                return;
            }
            onColorSelected(color);
            if (m_subToolbar) {
                m_subToolbar->viewModel()->setCurrentColor(color);
            }
        });
}

ColorPickSource PinWindow::colorPickSource() const
{
    ColorPickSource source;
    source.sampleRect = QRect(mapToGlobal(QPoint(0, 0)), size());
    // Cover the pin's screen so the magnifier fits next to a small pin.
    const QScreen* pinScreen = screen();
    source.overlayGeometry = pinScreen ? pinScreen->geometry() : source.sampleRect;
    // The pinned image as shown (rotation, flip, crop, zoom) without
    // annotations. Nearest-neighbour scaling keeps every pixel an original
    // pixel instead of a blend of neighbours.
    source.image = buildDisplayPixmap(size(), Qt::FastTransformation).toImage();
    return source;
}

void PinWindow::startColorPick()
{
    if (m_colorPickOverlay || !m_annotationMode || isRegionLayoutMode()) {
        return;
    }
    m_colorPickOverlay = ColorPickOverlay::begin(
        this, colorPickSource(), [this](const QColor& color) { applyPickedColor(color); });
}

void PinWindow::applyPickedColor(const QColor& color)
{
    // Same path as the custom color dialog: a selected annotation takes the
    // color as one undoable change; otherwise it becomes the current color.
    if (m_subToolbar
        && m_subToolbar->viewModel()->routeToSelection(StyleProperty::Color, color)) {
        return;
    }
    onColorSelected(color);
    if (m_subToolbar) {
        m_subToolbar->viewModel()->setCurrentColor(color);
    }
}

// ============================================================================
// Text Annotation Helper Methods
// ============================================================================

TextBoxAnnotation* PinWindow::getSelectedTextAnnotation()
{
    if (!m_annotationLayer) return nullptr;
    int idx = m_annotationLayer->selectedIndex();
    if (idx < 0) return nullptr;
    return dynamic_cast<TextBoxAnnotation*>(m_annotationLayer->itemAt(idx));
}

EmojiStickerAnnotation* PinWindow::getSelectedEmojiStickerAnnotation()
{
    if (!m_annotationLayer) return nullptr;
    int idx = m_annotationLayer->selectedIndex();
    if (idx < 0) return nullptr;
    return dynamic_cast<EmojiStickerAnnotation*>(m_annotationLayer->itemAt(idx));
}

ShapeAnnotation* PinWindow::getSelectedShapeAnnotation()
{
    if (!m_annotationLayer) return nullptr;
    int idx = m_annotationLayer->selectedIndex();
    if (idx < 0) return nullptr;
    return dynamic_cast<ShapeAnnotation*>(m_annotationLayer->itemAt(idx));
}

bool PinWindow::handleEmojiStickerAnnotationPress(const QPoint& pos)
{
    if (!m_annotationLayer) {
        return false;
    }

    auto& cursorManager = CursorManager::instance();
    QPoint mappedPos = mapToOriginalCoords(pos);

    // First prefer handles/body on an already-selected emoji.
    if (auto* emojiItem = getSelectedEmojiStickerAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(emojiItem, mappedPos);
        if (handle != GizmoHandle::None) {
            m_isEmojiDragging = false;
            m_isEmojiScaling = false;
            m_isEmojiRotating = false;
            if (handle == GizmoHandle::Body) {
                m_isEmojiDragging = true;
                m_emojiStartPos = mappedPos;
            m_annotationLayer->snapController().begin(m_annotationLayer, mappedPos);
                cursorManager.setInputStateForWidget(this, InputState::Moving);
            } else if (handle == GizmoHandle::Rotation) {
                m_isEmojiRotating = true;
                m_emojiDragHandle = handle;
                m_emojiStartCenter = emojiItem->center();
                m_emojiStartRotation = emojiItem->rotation();
                QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
                m_emojiStartAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
                cursorManager.setHoverTargetForWidget(
                    this,
                    HoverTarget::GizmoHandle,
                    static_cast<int>(handle));
            } else {
                m_isEmojiScaling = true;
                m_emojiDragHandle = handle;
                m_emojiStartCenter = emojiItem->center();
                m_emojiStartScale = emojiItem->scale();
                QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
                m_emojiStartDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
                cursorManager.setHoverTargetForWidget(
                    this,
                    HoverTarget::GizmoHandle,
                    static_cast<int>(handle));
            }
            requestLocalizedToolRepaint();
            return true;
        }
    }

    int hitIndex = m_annotationLayer->hitTestEmojiSticker(mappedPos);
    if (hitIndex < 0) {
        return false;
    }

    m_annotationLayer->setSelectedIndex(hitIndex);
    if (auto* emojiItem = getSelectedEmojiStickerAnnotation()) {
        m_isEmojiDragging = false;
        m_isEmojiScaling = false;
        m_isEmojiRotating = false;
        GizmoHandle handle = TransformationGizmo::hitTest(emojiItem, mappedPos);
        if (handle == GizmoHandle::Body || handle == GizmoHandle::None) {
            m_isEmojiDragging = true;
            m_emojiStartPos = mappedPos;
            m_annotationLayer->snapController().begin(m_annotationLayer, mappedPos);
            cursorManager.setInputStateForWidget(this, InputState::Moving);
        } else if (handle == GizmoHandle::Rotation) {
            m_isEmojiRotating = true;
            m_emojiDragHandle = handle;
            m_emojiStartCenter = emojiItem->center();
            m_emojiStartRotation = emojiItem->rotation();
            QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
            m_emojiStartAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
            cursorManager.setHoverTargetForWidget(
                this,
                HoverTarget::GizmoHandle,
                static_cast<int>(handle));
        } else {
            m_isEmojiScaling = true;
            m_emojiDragHandle = handle;
            m_emojiStartCenter = emojiItem->center();
            m_emojiStartScale = emojiItem->scale();
            QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
            m_emojiStartDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
            cursorManager.setHoverTargetForWidget(
                this,
                HoverTarget::GizmoHandle,
                static_cast<int>(handle));
        }
    }

    requestLocalizedToolRepaint();
    return true;
}

bool PinWindow::handleEmojiStickerAnnotationMove(const QPoint& pos)
{
    QPoint mappedPos = mapToOriginalCoords(pos);
    if ((!m_isEmojiDragging && !m_isEmojiScaling && !m_isEmojiRotating) ||
        m_annotationLayer->selectedIndex() < 0) {
        return false;
    }

    auto* emojiItem = getSelectedEmojiStickerAnnotation();
    if (!emojiItem) {
        return false;
    }

    m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)
    if (m_isEmojiDragging) {
        QPoint delta = mappedPos - m_emojiStartPos;
        if (!m_annotationLayer->snapController().move(mappedPos, QGuiApplication::keyboardModifiers().testFlag(Qt::AltModifier)))
            emojiItem->moveBy(delta);
        m_emojiStartPos = mappedPos;
    } else if (m_isEmojiRotating) {
        QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
        qreal currentAngle = qRadiansToDegrees(qAtan2(delta.y(), delta.x()));
        qreal angleDelta = normalizeAngleDelta(currentAngle - m_emojiStartAngle);
        emojiItem->setRotation(m_emojiStartRotation + angleDelta);
    } else if (m_emojiStartDistance > 0.0) {
        QPointF delta = QPointF(mappedPos) - m_emojiStartCenter;
        qreal currentDistance = qSqrt(delta.x() * delta.x() + delta.y() * delta.y());
        qreal scaleFactor = currentDistance / m_emojiStartDistance;
        emojiItem->setScale(m_emojiStartScale * scaleFactor);
    } else {
        return false;
    }

    requestLocalizedToolRepaint();
    return true;
}

bool PinWindow::handleEmojiStickerAnnotationRelease(const QPoint& pos)
{
    if (!m_isEmojiDragging && !m_isEmojiScaling && !m_isEmojiRotating) {
        return false;
    }

    if (m_isEmojiDragging) handleEmojiStickerAnnotationMove(pos);
    m_annotationLayer->snapController().end();
    m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
    m_isEmojiDragging = false;
    m_isEmojiScaling = false;
    m_isEmojiRotating = false;
    m_emojiDragHandle = GizmoHandle::None;
    m_emojiStartDistance = 0.0;
    m_emojiStartAngle = 0.0;
    CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
    rebuildManagedCursorAt(pos);
    requestLocalizedToolRepaint();
    return true;
}

bool PinWindow::handleTextEditorPress(const QPoint& pos)
{
    if (!m_textEditor || !m_textEditor->isEditing()) {
        return false;
    }

    if (m_textEditor->isConfirmMode()) {
        if (!m_textEditor->contains(pos)) {
            m_textEditor->finishEditing();
            return false;
        }
        m_textEditor->handleMousePress(pos);
        return true;
    }

    // In typing mode
    if (!m_textEditor->contains(pos)) {
        if (!m_textEditor->textEdit()->toPlainText().trimmed().isEmpty()) {
            m_textEditor->finishEditing();
        }
        else {
            m_textEditor->cancelEditing();
        }
        return false;
    }

    return true;
}

bool PinWindow::handleTextAnnotationPress(const QPoint& pos)
{
    if (!m_annotationLayer) return false;

    QPoint mappedPos = mapToOriginalCoords(pos);
    int hitIndex = m_annotationLayer->hitTestText(mappedPos);
    if (hitIndex < 0) return false;

    qint64 now = QDateTime::currentMSecsSinceEpoch();
    // Double-click on ANY text annotation triggers re-edit (no need to be pre-selected)
    if (m_textAnnotationEditor->isDoubleClick(mappedPos, now)) {
        m_annotationLayer->setSelectedIndex(hitIndex);
        m_textAnnotationEditor->startReEditing(hitIndex, m_annotationColor);
        m_textAnnotationEditor->recordClick(QPoint(), 0);
        return true;
    }
    m_textAnnotationEditor->recordClick(mappedPos, now);

    // Single click: select and start dragging
    m_annotationLayer->setSelectedIndex(hitIndex);
    if (auto* textItem = getSelectedTextAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(textItem, mappedPos);
        if (handle == GizmoHandle::Body || handle == GizmoHandle::None) {
            m_textAnnotationEditor->startDragging(mappedPos);
        }
        else {
            m_textAnnotationEditor->startTransformation(mappedPos, handle);
        }
    }

    requestLocalizedToolRepaint();
    return true;
}

bool PinWindow::handleGizmoPress(const QPoint& pos)
{
    auto* textItem = getSelectedTextAnnotation();
    if (!textItem) return false;

    QPoint mappedPos = mapToOriginalCoords(pos);
    GizmoHandle handle = TransformationGizmo::hitTest(textItem, mappedPos);
    if (handle == GizmoHandle::None) return false;

    if (handle == GizmoHandle::Body) {
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_textAnnotationEditor->isDoubleClick(mappedPos, now)) {
            m_textAnnotationEditor->startReEditing(
                m_annotationLayer->selectedIndex(), m_annotationColor);
            m_textAnnotationEditor->recordClick(QPoint(), 0);
            return true;
        }
        m_textAnnotationEditor->recordClick(mappedPos, now);
        m_textAnnotationEditor->startDragging(mappedPos);
    }
    else {
        m_textAnnotationEditor->startTransformation(mappedPos, handle);
    }

    update();
    return true;
}

// ============================================================================
// Live Capture Mode
// ============================================================================

void PinWindow::setSourceRegion(const QRect& region, QScreen* screen)
{
    m_sourceRegion = region;
    m_liveCrops.clear();
    m_liveStrips.clear();
    m_sourceScreen = screen;
    if (region.isValid() && !region.isEmpty()) {
        setContentLogicalSize(region.size());
        qreal dpr = m_originalPixmap.devicePixelRatio();
        if (dpr <= 0.0) {
            dpr = 1.0;
        }
        const QRect screenGeometry = screen ? screen->geometry() : QRect(QPoint(0, 0), region.size());
        const QRectF sampleRect = preciseSourceSampleRectForRegion(region, screenGeometry, dpr);
        setSourceSampleRect(sampleRect);
        if (!m_isLiveMode) {
            updateSize();
            updateToolbarPosition();
            syncCropHandlerImageSize();
            refreshInfoMenu();
        }
    }
}

void PinWindow::startLiveCapture()
{
    const auto& capabilities = PlatformFeatures::instance().capabilities();
    if (!capabilities.supportsLiveCapture) {
        m_toast->showToast(SnapTray::QmlToast::Level::Info,
            capabilities.liveCaptureUnavailableReason);
        return;
    }

    QScreen* sourceScreen = m_sourceScreen.data();
    if (m_isLiveMode || m_sourceRegion.isEmpty() || !sourceScreen) {
        qWarning() << "Cannot start live capture: invalid state or no source region";
        return;
    }

    // Validate screen still exists
    if (!QGuiApplication::screens().contains(sourceScreen)) {
        qWarning() << "Source screen no longer available";
        return;
    }

    m_isLiveMode = true;
    recognitionSourceChanged();
    // Frames are about to replace the image under the crop tool.
    if (isImageEditToolActive()) {
        leaveCropTool();
    }
    syncHoverBar();

    // Create capture engine
    m_captureEngine = ICaptureEngine::createBestEngine(this);
    connectLiveCaptureEngineSignals();
    m_captureEngine->setRegion(m_sourceRegion, sourceScreen);
    m_captureEngine->setFrameRate(m_captureFrameRate);

    // Exclude self and the hover windows from capture to avoid infinite recursion
#ifdef Q_OS_MACOS
    m_captureEngine->setExcludedWindows(liveCaptureExcludedWindowIds());
#endif
    setWindowExcludedFromCapture(this, true);

    QString startError;
    if (!m_captureEngine->startCollectingError(&startError)) {
        qWarning() << "Failed to start live capture engine:" << startError;
        stopLiveCapture();
        if (!startError.isEmpty())
            m_toast->showToast(SnapTray::QmlToast::Level::Error, startError);
        return;
    }

    // Timer-driven polling
    m_captureTimer = new QTimer(this);
    connect(m_captureTimer, &QTimer::timeout, this, &PinWindow::updateLiveFrame);
    m_captureTimer->start(1000 / m_captureFrameRate);

    // Pulsing indicator animation timer
    m_liveIndicatorTimer = new QTimer(this);
    connect(m_liveIndicatorTimer, &QTimer::timeout, this, QOverload<>::of(&QWidget::update));
    m_liveIndicatorTimer->start(50);  // ~20fps for indicator animation
    update();
}

QList<WId> PinWindow::liveCaptureExcludedWindowIds()
{
    // Prepare all pin controls and both tooltip windows up front: ScreenCaptureKit
    // fixes its excluded windows when the stream starts (PR #241 review).
#ifdef Q_OS_MACOS
    m_uiIndicators->prepareLiveCapture();
#endif
    ensureHoverBar();
    QList<WId> ids{winId(), m_uiIndicators->exitButtonWindowId()};
    ids.append(m_hoverBar->captureExclusionWindowIds());
    ensureLiveTooltip();
    if (QWindow* tooltip = m_liveTooltip->prepareCaptureExclusion(windowHandle()))
        ids.append(tooltip->winId());
    return ids;
}

void PinWindow::connectLiveCaptureEngineSignals()
{
    const QPointer<ICaptureEngine> engine(m_captureEngine);
    connect(m_captureEngine, &ICaptureEngine::stoppedByUser, this, [this, engine]() {
        if (engine && m_captureEngine == engine.data()) {
            stopLiveCapture();
        }
    }, Qt::QueuedConnection);
    connect(m_captureEngine, &ICaptureEngine::error, this,
        [this, engine](const QString& message) {
            if (!engine || m_captureEngine != engine.data()) {
                return;
            }
            stopLiveCapture();
            m_toast->showToast(SnapTray::QmlToast::Level::Error, message);
        }, Qt::QueuedConnection);
}

void PinWindow::stopLiveCapture()
{
    if (m_liveTooltip) m_liveTooltip->hide();
    if (m_captureTimer) {
        m_captureTimer->stop();
        if (!m_isDestructing) {
            m_captureTimer->deleteLater();
        }
        m_captureTimer = nullptr;
    }

    if (m_liveIndicatorTimer) {
        m_liveIndicatorTimer->stop();
        if (!m_isDestructing) {
            m_liveIndicatorTimer->deleteLater();
        }
        m_liveIndicatorTimer = nullptr;
    }

    if (m_captureEngine) {
        m_captureEngine->stop();
        // During PinWindow destruction, QObject parent-child cleanup will delete this.
        if (!m_isDestructing) {
            m_captureEngine->deleteLater();
        }
        m_captureEngine = nullptr;
    }

    setWindowExcludedFromCapture(this, false);
    m_isLiveMode = false;
    syncHoverBar();
    m_livePaused = false;
    if (!m_isDestructing) {
        refreshMosaicSources();
        if (m_toolbarVisible && m_recognition) m_recognition->schedule();
    }
    update();
}

void PinWindow::pauseLiveCapture()
{
    if (!m_isLiveMode || m_livePaused) return;

    m_livePaused = true;
    if (m_captureTimer) {
        m_captureTimer->stop();
    }
    syncHoverBar();
    refreshMosaicSources();
    update();
}

void PinWindow::resumeLiveCapture()
{
    if (!m_isLiveMode || !m_livePaused) return;

    m_livePaused = false;
    // Frames are about to replace the image under the crop tool.
    if (isImageEditToolActive()) {
        leaveCropTool();
    }
    if (m_captureTimer) {
        m_captureTimer->start(1000 / m_captureFrameRate);
    }
    syncHoverBar();
    update();
}

void PinWindow::setLiveFrameRate(int fps)
{
    m_captureFrameRate = qBound(1, fps, 60);

    if (m_captureEngine) {
        m_captureEngine->setFrameRate(m_captureFrameRate);
    }

    if (m_captureTimer && m_captureTimer->isActive()) {
        m_captureTimer->setInterval(1000 / m_captureFrameRate);
    }
}

void PinWindow::updateLiveFrame()
{
    if (!m_captureEngine || !m_isLiveMode || m_livePaused) {
        return;
    }

    // Wait until pending edits have joined the layer before checking seams
    // or replacing the canvas under a drag or inline text editor.
    if (m_isResizing || hasActiveAnnotationInteraction()
        || (m_toolManager && m_toolManager->isDrawing())
        || (m_textEditor && m_textEditor->isEditing())
        || (m_annotationLayer && m_annotationLayer->isAnyGestureActive())) {
        return;
    }
    if (rejectStretchedMosaics()) {
        stopLiveCapture();
        return;
    }

    QScreen* sourceScreen = m_sourceScreen.data();
    if (!sourceScreen || !QGuiApplication::screens().contains(sourceScreen)) {
        qWarning() << "Source screen disconnected during live capture";
        stopLiveCapture();
        return;
    }

    QImage frame = m_captureEngine->captureFrame();
    if (!frame.isNull()) {
        // Restore source coordinates only when the first full frame arrives.
        // Walk the seams backwards, including for history-owned annotations.
        if (m_annotationLayer && (!m_liveCrops.isEmpty() || !m_liveStrips.isEmpty())) {
            const auto historyKeys = m_annotationLayer->historyItemKeys();
            QHash<const AnnotationItem*, quint64> sceneIds;
            for (int i = 0; i < int(m_annotationLayer->itemCount()); ++i)
                sceneIds.insert(m_annotationLayer->itemAt(i), m_annotationLayer->idAt(i));
            const auto restoreOffset = [this, &historyKeys, &sceneIds](const AnnotationItem& item, bool* crosses = nullptr) {
                const QRectF bounds(item.boundingRect());
                const auto key = historyKeys.constFind(&item);
                const auto predates = [&](quint64 ceiling) {
                    return key != historyKeys.cend() && key->first <= ceiling;
                };
                QPointF delta;
                for (const auto& crop : std::as_const(m_liveCrops)) {
                    // Both stacks and the scene moved together. An erase
                    // or redo changes ownership but preserves the original ID.
                    const auto id = key == historyKeys.cend() ? sceneIds.value(&item) : key->second;
                    const bool mosaic = isMosaic(item);
                    const bool existing = id && id <= crop.lastId && qFuzzyCompare(crop.zoom, m_zoomLevel);
                    delta += mosaic || existing || predates(crop.historyCeiling)
                        ? crop.translation(mosaic, m_mosaicScale) : crop.offset * m_zoomLevel;
                }
                for (auto it = m_liveStrips.crbegin(); it != m_liveStrips.crend(); ++it) {
                    if (predates(it->historyCeiling)) {
                        const auto shift = it->historyShifts.constFind(*key);
                        if (shift != it->historyShifts.cend()) {
                            delta -= displayShift(item, *shift, m_mosaicScale);
                            continue;
                        }
                    }
                    const QRectF at = bounds.translated(delta);
                    const bool rows = it->shift.x() == 0;
                    // The seam belongs to the edited grid. Its rounded extent
                    // can differ from the full image scale after a zoom change.
                    const int edited = qMax(1, qRound(qRound(it->editedExtent) * m_zoomLevel));
                    const int displayed = qMax(1, qRound(qRound(it->sourceExtent) * m_zoomLevel));
                    const qreal axisScale = rows ? m_mosaicScale.height() : m_mosaicScale.width();
                    const qreal scale = isMosaic(item) ? axisScale : displayed / it->sourceExtent;
                    const qreal seam = isMosaic(item) ? (it->cropOffset + it->boundary) * axisScale
                        : it->cropOffset * m_zoomLevel + it->boundary * edited / it->editedExtent;
                    if (crosses && (rows ? at.top() : at.left()) < seam
                        && (rows ? at.bottom() : at.right()) > seam) {
                        *crosses = true;
                    }
                    if ((rows ? at.center().y() : at.center().x()) >= seam)
                        delta -= it->shift * scale;
                }
                return delta;
            };
            // A rejected frame must leave redo intact. Exclude only snapshots
            // that clearCropRedoHistory will discard on a successful switch.
            QSet<const AnnotationItem*> discarded;
            if (const auto ceiling = cropRedoCeiling()) {
                m_annotationLayer->forEachRedoItem([&](const AnnotationItem* item) {
                    const auto key = historyKeys.constFind(item);
                    if (key != historyKeys.cend() && key->first > *ceiling) discarded.insert(item);
                });
            }
            bool crosses = false;
            std::as_const(*m_annotationLayer).forEachOwnedItem([&](const AnnotationItem* item) {
                if (crosses || discarded.contains(item)) return;
                if (dynamic_cast<const MosaicStroke*>(item) || dynamic_cast<const MosaicRectAnnotation*>(item)) {
                    restoreOffset(*item, &crosses);
                }
            });
            if (crosses) {
                stopLiveCapture();
                m_toast->showToast(SnapTray::QmlToast::Level::Error,
                    tr("Live Update stopped. A mosaic in the image or its history crosses a strip boundary."));
                return;
            }
            clearCropRedoHistory();
            m_annotationLayer->translateOwnedItems([&](const AnnotationItem& item) {
                return restoreOffset(item);
            });
        }
        m_liveCrops.clear();
        m_liveStrips.clear();
        m_originalPixmap = QPixmap::fromImage(frame);
        recognitionSourceChanged();
        m_originalPixmap.setDevicePixelRatio(sourceScreen->devicePixelRatio());
        m_uneditedImageKey = m_originalPixmap.cacheKey();
        setContentLogicalSize(!m_sourceRegion.isEmpty()
            ? m_sourceRegion.size()
            : logicalSizeFromPixmap(m_originalPixmap));
        resetSourceSampleRect();
        clearCropUndoHistory();

        // Invalidate transform cache
        m_cachedRotation = -1;

        // Update display
        updateSize(/*liveFrame=*/true);
        // A new frame is a new image: a crop draft made on the last one goes.
        syncCropHandlerImageSize();
    }
}

// ============================================================================
// Arrow and Polyline Handling
// ============================================================================

ArrowAnnotation* PinWindow::getSelectedArrowAnnotation()
{
    if (!m_annotationLayer) return nullptr;
    int index = m_annotationLayer->selectedIndex();
    if (index >= 0) {
        return dynamic_cast<ArrowAnnotation*>(m_annotationLayer->itemAt(index));
    }
    return nullptr;
}

bool PinWindow::handleArrowAnnotationPress(const QPoint& pos)
{
    auto& cursorManager = CursorManager::instance();

    // Use mapped position (Original Coords)
    QPoint mappedPos = mapToOriginalCoords(pos);

    if (auto* arrowItem = getSelectedArrowAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(arrowItem, mappedPos);
        if (handle != GizmoHandle::None) {
            m_isArrowDragging = true;
            m_arrowDragHandle = handle;
            m_annotationDragStartPos = mappedPos;
            if (handle == GizmoHandle::Body) {
                cursorManager.setInputStateForWidget(this, InputState::Moving);
            } else {
                cursorManager.setHoverTargetForWidget(
                    this, HoverTarget::GizmoHandle, static_cast<int>(handle));
            }
            requestLocalizedToolRepaint();
            return true;
        }
    }

    // Check hit test for unselected items
    int hitIndex = m_annotationLayer->hitTestArrow(mappedPos);
    if (hitIndex >= 0) {
        m_annotationLayer->setSelectedIndex(hitIndex);
        m_isArrowDragging = true;
        m_arrowDragHandle = GizmoHandle::Body; // Default to body drag on selection
        m_annotationDragStartPos = mappedPos;
        
        // Refine potential handle hit
        if (auto* arrowItem = getSelectedArrowAnnotation()) {
             GizmoHandle handle = TransformationGizmo::hitTest(arrowItem, mappedPos);
            if (handle != GizmoHandle::None) {
                m_arrowDragHandle = handle;
            }
        }

        if (m_arrowDragHandle == GizmoHandle::Body) {
            cursorManager.setInputStateForWidget(this, InputState::Moving);
        } else {
            cursorManager.setHoverTargetForWidget(
                this, HoverTarget::GizmoHandle, static_cast<int>(m_arrowDragHandle));
        }
        requestLocalizedToolRepaint();
        return true;
    }
    return false;
}

bool PinWindow::handleArrowAnnotationMove(const QPoint& pos)
{
    // Use mapped position (Original Coords)
    QPoint mappedPos = mapToOriginalCoords(pos);

    if (m_isArrowDragging && m_annotationLayer->selectedIndex() >= 0) {
        auto* arrowItem = getSelectedArrowAnnotation();
        if (arrowItem) {
            if (mappedPos == m_annotationDragStartPos) return true;
            m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)
            if (m_arrowDragHandle == GizmoHandle::Body) {
                QPoint delta = mappedPos - m_annotationDragStartPos;
                if (!delta.isNull()) arrowItem->detachBindings();
                arrowItem->moveBy(delta);
                m_annotationDragStartPos = mappedPos;
            } else if (m_arrowDragHandle == GizmoHandle::ArrowStart) {
                m_annotationLayer->editArrowEndpoint(*arrowItem, false, mappedPos);
            } else if (m_arrowDragHandle == GizmoHandle::ArrowEnd) {
                m_annotationLayer->editArrowEndpoint(*arrowItem, true, mappedPos);
            } else if (m_arrowDragHandle == GizmoHandle::ArrowControl) {
                // User drags the curve midpoint (t=0.5), calculate actual Bézier control point
                // P1 = 2*Mid - 0.5*(Start + End)
                QPointF start = arrowItem->start();
                QPointF end = arrowItem->end();
                QPointF newControl = 2.0 * QPointF(mappedPos) - 0.5 * (start + end);
                arrowItem->setControlPoint(newControl);
            }
            m_annotationDragStartPos = mappedPos;
            requestLocalizedToolRepaint();
            return true;
        }
    }
    return false;
}

bool PinWindow::handleArrowAnnotationRelease(const QPoint& pos)
{
    if (m_isArrowDragging) {
        // Resolve endpoint drop targets at release without changing curve/body drag semantics.
        if (m_arrowDragHandle == GizmoHandle::ArrowStart || m_arrowDragHandle == GizmoHandle::ArrowEnd) {
            handleArrowAnnotationMove(pos);
        }
        m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
        m_isArrowDragging = false;
        m_arrowDragHandle = GizmoHandle::None;
        CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
        rebuildManagedCursorAt(pos);
        requestLocalizedToolRepaint();
        return true;
    }
    return false;
}

PolylineAnnotation* PinWindow::getSelectedPolylineAnnotation()
{
    if (!m_annotationLayer) return nullptr;
    int index = m_annotationLayer->selectedIndex();
    if (index >= 0) {
        return dynamic_cast<PolylineAnnotation*>(m_annotationLayer->itemAt(index));
    }
    return nullptr;
}

bool PinWindow::handlePolylineAnnotationPress(const QPoint& pos)
{
    auto& cursorManager = CursorManager::instance();

    // Use mapped position (Original Coords)
    QPoint mappedPos = mapToOriginalCoords(pos);

    if (auto* polylineItem = getSelectedPolylineAnnotation()) {
        int vertexIndex = TransformationGizmo::hitTestVertex(polylineItem, mappedPos);
        if (vertexIndex >= 0) {
            // Vertex hit
            m_isPolylineDragging = true;
            m_activePolylineVertexIndex = vertexIndex;
            m_annotationDragStartPos = mappedPos;
            cursorManager.setHoverTargetForWidget(
                this, HoverTarget::GizmoHandle, static_cast<int>(GizmoHandle::ArrowStart));
            requestLocalizedToolRepaint();
            return true;
        } else if (vertexIndex == -1) {
            // Body hit
            m_isPolylineDragging = true;
            m_activePolylineVertexIndex = -1;
            m_annotationDragStartPos = mappedPos;
            cursorManager.setInputStateForWidget(this, InputState::Moving);
            requestLocalizedToolRepaint();
            return true;
        }
    }

    // Check hit test for unselected items
    int hitIndex = m_annotationLayer->hitTestPolyline(mappedPos);
    if (hitIndex >= 0) {
        m_annotationLayer->setSelectedIndex(hitIndex);
        m_isPolylineDragging = true;
        m_activePolylineVertexIndex = -1; // Default to body drag
        m_annotationDragStartPos = mappedPos;

        // Check if we actually hit a vertex though
        if (auto* polylineItem = getSelectedPolylineAnnotation()) {
            int vertexIndex = TransformationGizmo::hitTestVertex(polylineItem, mappedPos);
            if (vertexIndex >= 0) {
                m_activePolylineVertexIndex = vertexIndex;
            }
        }

        if (m_activePolylineVertexIndex >= 0) {
            cursorManager.setHoverTargetForWidget(
                this, HoverTarget::GizmoHandle, static_cast<int>(GizmoHandle::ArrowStart));
        } else {
            cursorManager.setInputStateForWidget(this, InputState::Moving);
        }
        requestLocalizedToolRepaint();
        return true;
    }
    return false;
}

bool PinWindow::handlePolylineAnnotationMove(const QPoint& pos)
{
    // Use mapped position (Original Coords)
    QPoint mappedPos = mapToOriginalCoords(pos);

    if (m_isPolylineDragging && m_annotationLayer->selectedIndex() >= 0) {
        auto* polylineItem = getSelectedPolylineAnnotation();
        if (polylineItem) {
             m_annotationLayer->ensureGesture();   // one undo step per gesture (#237)
             if (m_activePolylineVertexIndex >= 0) {
                 // Move specific vertex
                 polylineItem->setPoint(m_activePolylineVertexIndex, mappedPos);
             } else {
                 // Move entire polyline
                 QPoint delta = mappedPos - m_annotationDragStartPos;
                 polylineItem->moveBy(delta);
                 m_annotationDragStartPos = mappedPos;
             }
             requestLocalizedToolRepaint();
             return true;
        }
    }
    return false;
}

bool PinWindow::handlePolylineAnnotationRelease(const QPoint& pos)
{
    if (m_isPolylineDragging) {
        m_annotationLayer->commitGesture(AnnotationLayer::ModifyGeometry);
        m_isPolylineDragging = false;
        m_activePolylineVertexIndex = -1;
        CursorManager::instance().setInputStateForWidget(this, InputState::Idle);
        rebuildManagedCursorAt(pos);
        requestLocalizedToolRepaint();
        return true;
    }
    return false;
}

void PinWindow::updateAnnotationCursor(const QPoint& pos)
{
    if (isImageEditToolActive()) {
        // Crop presses never reach annotations, so their hover cursors would lie.
        CursorManager::instance().setHoverTargetForWidget(this, HoverTarget::None);
        CursorManager::instance().reapplyCursorForWidget(this);
        return;
    }

    // Map to original coords for hit testing
    QPoint mappedPos = mapToOriginalCoords(pos);
    auto& cursorManager = CursorManager::instance();
    auto applyHoverTarget = [&cursorManager, this](HoverTarget target, int handleIndex = -1) {
        cursorManager.setHoverTargetForWidget(this, target, handleIndex);
        cursorManager.reapplyCursorForWidget(this);
    };

    // Check selected text annotation's gizmo handles first (highest priority)
    if (auto* textItem = getSelectedTextAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(textItem, mappedPos);
        if (handle != GizmoHandle::None) {
            applyHoverTarget(HoverTarget::GizmoHandle, static_cast<int>(handle));
            return;
        }
    }

    if (auto* shapeItem = getSelectedShapeAnnotation()) {
        GizmoHandle handle = TransformationGizmo::hitTest(shapeItem, mappedPos);
        if (handle != GizmoHandle::None) {
            applyHoverTarget(HoverTarget::GizmoHandle, static_cast<int>(handle));
            return;
        }
    }

    // Use unified hit testing from CursorManager for other annotations
    auto result = CursorManager::hitTestAnnotations(
        mappedPos,
        m_annotationLayer,
        getSelectedEmojiStickerAnnotation(),
        getSelectedArrowAnnotation(),
        getSelectedPolylineAnnotation(),
        m_currentToolId != ToolId::EmojiSticker
    );

    if (result.hit) {
        applyHoverTarget(result.target, result.handleIndex);
    } else if (m_annotationLayer->hitTestShape(mappedPos) >= 0) {
        applyHoverTarget(HoverTarget::Annotation);
    } else {
        // No annotation hit - clear hover target to let tool cursor show
        applyHoverTarget(HoverTarget::None);
    }
}

// ============================================================================
// Region Layout Mode
// ============================================================================

void PinWindow::setMultiRegionData(const QVector<LayoutRegion>& regions)
{
    m_storedRegions = regions;
    m_hasMultiRegionData = !regions.isEmpty() && regions.size() <= LayoutModeConstants::kMaxRegionCount;
    m_nativeResolutionExport = m_hasMultiRegionData;
    if (m_hasMultiRegionData) {
        setContentLogicalSize(regionBoundsSize(regions));
        resetSourceSampleRect();
        updateSize();
        updateToolbarPosition();
        syncCropHandlerImageSize();
        refreshInfoMenu();
    }
}

void PinWindow::showRegionLayoutDialog()
{
    enterRegionLayoutMode();
    if (!isRegionLayoutMode() || m_regionLayoutDialog) return;
    auto* dialog = new SnapTray::QmlDialog(
        QUrl("qrc:/SnapTrayQml/dialogs/PinLayoutDialog.qml"),
        m_regionLayoutManager, "viewModel", this, SnapTray::QmlDialog::ViewModelOwnership::Borrowed);
    m_regionLayoutDialog = dialog;
    connect(dialog, &SnapTray::QmlDialog::closed, this, [this, dialog] {
        if (m_regionLayoutDialog == dialog && isRegionLayoutMode()) exitRegionLayoutMode(false);
    });
    dialog->showCenteredOnScreen(screen());
}

void PinWindow::enterRegionLayoutMode()
{
    // The hover bar hides while the layout is edited (#225).
    const auto syncBar = qScopeGuard([this] { syncHoverBar(); });
    if (!m_hasMultiRegionData || m_isLiveMode || isRegionLayoutMode()) {
        return;
    }

    if (rejectStretchedMosaics()) return;
    m_regionLayoutOriginalWindowPos = pos();
    m_hasRegionLayoutOriginalWindowPos = true;

    // Exit annotation mode if active
    if (m_annotationMode) {
        exitAnnotationMode();
    }

    // Hide toolbar if visible
    if (m_toolbarVisible) {
        hideToolbar();
    }

    // Create layout manager if needed
    if (!m_regionLayoutManager) {
        m_regionLayoutManager = new RegionLayoutManager(this);

        connect(m_regionLayoutManager, &RegionLayoutManager::confirmRequested,
                this, [this] { exitRegionLayoutMode(true); });
        connect(m_regionLayoutManager, &RegionLayoutManager::cancelRequested,
                this, [this] { exitRegionLayoutMode(false); });
        // Connect signals
        connect(m_regionLayoutManager, &RegionLayoutManager::layoutChanged,
                this, QOverload<>::of(&QWidget::update));
        connect(m_regionLayoutManager, &RegionLayoutManager::layoutChanged,
                this, &PinWindow::recognitionSourceChanged);
        connect(m_regionLayoutManager, &RegionLayoutManager::canvasSizeChanged,
                 this, [this](const QSize& newSize) {
                    setFixedSize(regionLayoutViewportSize(newSize));
                    if (!m_regionLayoutManager->isDragging() &&
                        !m_regionLayoutManager->isResizing()) {
                        keepRegionLayoutControlsOnScreen();
                    }
                 });
    }

    // Enter layout mode with stored regions
    QSize canvasSize = baseContentLogicalSize();
    m_regionLayoutManager->enterLayoutMode(m_storedRegions, canvasSize,
        m_originalPixmap.devicePixelRatio(),
        buildOrientationLinearTransform(m_rotationAngle, m_flipHorizontal, m_flipVertical));
    setFixedSize(regionLayoutViewportSize(canvasSize));
    keepRegionLayoutControlsOnScreen();

    update();
}

void PinWindow::exitRegionLayoutMode(bool apply)
{
    // The hover bar hides while the layout is edited (#225).
    const auto syncBar = qScopeGuard([this] { syncHoverBar(); });
    if (!m_regionLayoutManager || !m_regionLayoutManager->isActive()) {
        return;
    }

    if (apply) {
        if (!m_regionLayoutManager->arrangementValid()) return;
        // Recompose the image
        qreal dpr = m_originalPixmap.devicePixelRatio();
        QVector<LayoutRegion> committedRegions;
        QPixmap newPixmap = m_regionLayoutManager->recomposeImage(
            dpr, &committedRegions);

        if (newPixmap.isNull()) {
            qWarning() << "PinWindow::exitRegionLayoutMode: Failed to recompose layout";
            if (m_toast) {
                m_toast->showToast(
                    SnapTray::QmlToast::Level::Error,
                    tr("Unable to apply region layout"));
            }
            // Keep layout mode and its temporary canvas active so the user can
            // adjust the layout or cancel without leaving a half-applied state.
            return;
        }

        // A rotate, flip, zoom or crop changes the mapping a drag's start point used.
    if (m_annotationLayer && (m_annotationLayer->snapController().active()
                              || (m_multiSelection && m_multiSelection->isActive())))
        cancelAnnotationGesture();
        CropUndoEntry entry;
        entry.isLayout = true;
        entry.pixmap = m_originalPixmap;
        entry.contentLogicalSize = baseContentLogicalSize();
        entry.sourceSampleRect = sourceSampleRect();
        entry.rotationAngle = m_rotationAngle;
        entry.flipH = m_flipHorizontal;
        entry.flipV = m_flipVertical;
        entry.storedRegions = m_storedRegions;
        entry.hasMultiRegionData = m_hasMultiRegionData;
        entry.nativeResolutionExport = m_nativeResolutionExport;
        entry.layoutViewScale = m_zoomLevel;

        m_storedRegions = std::move(committedRegions);
        m_originalPixmap = newPixmap;
        recognitionSourceChanged();
        setContentLogicalSize(logicalSizeFromPixmap(newPixmap));
        resetSourceSampleRect();
        m_displayPixmap = newPixmap;
        entry.croppedPixmap = newPixmap;
        entry.croppedContentLogicalSize = baseContentLogicalSize();
        entry.croppedSourceSampleRect = sourceSampleRect();
        entry.croppedRotationAngle = m_rotationAngle;
        entry.croppedFlipH = m_flipHorizontal;
        entry.croppedFlipV = m_flipVertical;
        entry.croppedStoredRegions = m_storedRegions;
        entry.croppedHasMultiRegionData = m_hasMultiRegionData;
        entry.croppedNativeResolutionExport = m_nativeResolutionExport;
        if (m_annotationLayer) {
            m_annotationLayer->endModifyCoalescing();
            entry.annotationHistoryState = m_annotationLayer->historyStateToken();
            entry.layoutHistoryCeiling = m_annotationLayer->latestHistoryGeneration();
            m_annotationLayer->translateLayoutOwnedItems(entry.layoutHistoryCeiling,
                [this, &entry](AnnotationLayer::LayoutItemKey key, const AnnotationItem& annotation) {
                    const QPointF delta = isMosaic(annotation)
                        ? m_regionLayoutManager->modelTranslation(mosaicModelCenter(annotation, m_mosaicScale))
                        : m_regionLayoutManager->annotationTranslation(annotation, m_zoomLevel);
                    entry.layoutAnnotationOffsets.insert(key, delta);
                    return displayShift(annotation, delta, m_mosaicScale);
                });
        }
        recordImageEdit(std::move(entry));

        // Invalidate transform cache
        m_cachedRotation = -1;
        m_cachedFlipH = false;
        m_cachedFlipV = false;

    }

    m_regionLayoutManager->exitLayoutMode(apply);
    if (m_regionLayoutDialog) {
        auto* dialog = m_regionLayoutDialog.data();
        m_regionLayoutDialog = nullptr;
        dialog->close();
    }
    updateUndoRedoState();
    // Rebuild from the committed (or original, on Cancel) base content only
    // after leaving layout mode so updateSize() uses the normal display path.
    updateSize();
    syncCropHandlerImageSize();
    if (m_hasRegionLayoutOriginalWindowPos) {
        move(m_regionLayoutOriginalWindowPos);
        m_hasRegionLayoutOriginalWindowPos = false;
    }
    CursorAuthority::instance().clearWidgetRequest(this, QStringLiteral("pin.layout"));
    rebuildManagedCursorAt(mapFromGlobal(QCursor::pos()));
    update();
}

bool PinWindow::isRegionLayoutMode() const
{
    return m_regionLayoutManager && m_regionLayoutManager->isActive();
}

// ============================================================================
// Beautify
// ============================================================================

void PinWindow::applyCaptureAppearance(const BeautifySettings& look,
                                       std::vector<std::unique_ptr<AnnotationItem>> items)
{
    if (!m_toolbar) initializeAnnotationComponents();
    if (!items.empty()) m_annotationLayer->replaceItems(std::move(items));
    setInlineAppearance(look);
    m_savedEdits = editSnapshot();
}

void PinWindow::setInlineAppearance(const BeautifySettings& look)
{
    if (!m_inlineLook) {
        m_inlineLook = std::make_unique<SnapTray::InlineBeautify>(this);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::customizeRequested,
                this, &PinWindow::showBeautifyPanel, Qt::QueuedConnection);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::disableRequested,
                this, &PinWindow::disableQuickBeautify, Qt::QueuedConnection);
        connect(m_inlineLook.get(), &SnapTray::InlineBeautify::settingsStateChanged,
                this, [this] { update(); });
    }
    m_inlineLook->setSettings(look);
    if (m_toolbar) m_toolbar->viewModel()->setBeautifyActive(true);
    if (m_subToolbar) m_subToolbar->viewModel()->bindBeautify(m_inlineLook.get());
    update();
}

void PinWindow::disableQuickBeautify()
{
    if (!m_inlineLook) return;
    m_beautifySettings = m_inlineLook->draftSettings();
    m_inlineLook.reset();
    if (m_toolbar) m_toolbar->viewModel()->setBeautifyActive(false);
    if (m_subToolbar) {
        m_subToolbar->viewModel()->bindBeautify(nullptr);
        if (m_annotationMode) m_subToolbar->showForTool(int(m_currentToolId));
        else hideSubToolbar();
    }
    syncToolbarActiveButtonForVisibleState();
    update();
}

void PinWindow::toggleQuickBeautify()
{
    if (!m_subToolbar || m_backgroundRemovalInProgress || m_choosingSavePath || rejectIfExportInProgress()
        || (m_toolManager && m_toolManager->isDrawing())) return;
    finishPendingTextEdit();
    finishPendingPolyline();
    if (m_inlineLook && m_subToolbar->isVisible() && m_subToolbar->viewModel()->quickBeautify()) {
        disableQuickBeautify();
        return;
    }
    if (m_currentToolId == ToolId::Crop || m_currentToolId == ToolId::CutOut) return;
    if (!m_inlineLook) setInlineAppearance(beautifyPanelSettings());
    if (m_emojiPickerPopup) m_emojiPickerPopup->hide();
    m_subToolbar->showForTool(int(ToolId::Beautify));
    updateSubToolbarPosition();
}

void PinWindow::resumeAfterStudio()
{
    if (!m_pinHiddenForStudio || m_isDestructing) return;
    m_pinHiddenForStudio = false;
    show();
    if (m_toolbarVisible && m_toolbar) {
        m_toolbar->show();
        updateToolbarPosition();
        if (m_inlineLook && m_subToolbar) {
            m_subToolbar->showForTool(int(ToolId::Beautify));
            updateSubToolbarPosition();
        }
    }
    syncToolbarActiveButtonForVisibleState();
}

void PinWindow::showBeautifyPanel()
{
    if (m_backgroundRemovalInProgress) return;
    if (m_cutoutBeautifyDraft) {
        restoreCutoutDraft();
        return;
    }
    finishPendingPolyline();
    finishPendingTextEdit();
    if (!m_toolbar) initializeAnnotationComponents();
    if (!m_inlineLook) clearSelectedToolForBeautify();

    if (!m_beautifyPanel) {
        m_beautifyPanel = std::make_unique<SnapTray::QmlBeautifyPanel>(this);

        const auto syncBusy = [this] { m_beautifyPanel->setOutputBusy(m_exportRunner->isBusy()); };
        connect(m_exportRunner.get(), &SnapTray::PinExportRunner::started, m_beautifyPanel.get(), syncBusy);
        connect(m_exportRunner.get(), &SnapTray::PinExportRunner::finished, m_beautifyPanel.get(), syncBusy);
        connect(m_beautifyPanel.get(), &SnapTray::QmlBeautifyPanel::copyRequested,
                this, &PinWindow::onBeautifyCopy);
        connect(m_beautifyPanel.get(), &SnapTray::QmlBeautifyPanel::saveRequested,
                this, &PinWindow::onBeautifySave);
        connect(m_beautifyPanel.get(), &SnapTray::QmlBeautifyPanel::exportRequested,
                this, &PinWindow::onBeautifyExport);
        connect(m_beautifyPanel.get(), &SnapTray::QmlBeautifyPanel::applied,
                this, [this](const BeautifySettings& look, int tool) {
                    if (!m_inlineLook) setInlineAppearance(look);
                    m_beautifyPanel->transferTo(*m_inlineLook);
                    resumeAfterStudio();
                    if (tool >= 0 && m_toolbar) {
                        if (!m_toolbarVisible) showToolbar();
                        m_toolbar->viewModel()->handleButtonClicked(tool);
                    } else if (m_toolbarVisible) {
                        hideToolbar();
                    }
                });
        connect(m_beautifyPanel.get(), &SnapTray::QmlBeautifyPanel::closeRequested,
                this, [this]() {
                    resumeAfterStudio();
                    if (m_toolbar) {
                        if (m_emojiPickerPopup && m_emojiPickerPopup->isVisible()) {
                            m_toolbar->setAssociatedTransientWindow(m_emojiPickerPopup->window());
                        } else {
                            m_toolbar->setAssociatedTransientWindow(nullptr);
                        }
                    }
                    syncToolbarActiveButtonForVisibleState();
                });
    }

    presentBeautifyPanel(m_inlineLook ? m_inlineLook->draftSettings() : beautifyPanelSettings());
}

void PinWindow::presentBeautifyPanel(const BeautifySettings& settings)
{
    // Clear any stale preview first so the panel can appear before export work completes.
    m_beautifyPanel->configureStudio(m_toolbar ? m_toolbar->viewModel() : nullptr, nullptr, false);
    m_beautifyPanel->setSourcePixmap(QPixmap());
    m_beautifyPanel->setSettings(settings);
    m_beautifyPanel->setOutputBusy(m_exportRunner->isBusy());
    const QRect anchor = frameGeometry();
    if (isVisible()) {
        m_pinHiddenForStudio = true;
        hideSubToolbar();
        if (m_toolbar) m_toolbar->hide();
        hide();
    }
    m_beautifyPanel->showNear(anchor);
    if (m_toolbar) {
        m_toolbar->setAssociatedTransientWindow(m_beautifyPanel->window());
    }
    syncToolbarActiveButtonForVisibleState();

    QPointer<PinWindow> safeThis = this;
    QPointer<SnapTray::QmlBeautifyPanel> beautifyPanel = m_beautifyPanel.get();
    QTimer::singleShot(0, this, [safeThis, beautifyPanel]() {
        if (!safeThis || !beautifyPanel || !beautifyPanel->isVisible()) {
            return;
        }

        beautifyPanel->setSourcePixmap(safeThis->beautifySourcePixmap());
    });
}

QScreen* PinWindow::pinExportScreen() const
{
    // Imported images have no capture region. Only those pins may follow
    // the current screen when the original screen pointer is null.
    return m_sourceScreen || !m_sourceRegion.isEmpty() ? m_sourceScreen.data() : screen();
}

QColorSpace PinWindow::pinExportColorSpace() const
{
    auto* source = pinExportScreen();
#ifdef Q_OS_MACOS
    if (!source) return QColorSpace(QColorSpace::SRgb);
#endif
    return exportColorSpaceForScreen(source);
}

QPixmap PinWindow::beautifySourcePixmap() const
{
    const auto source = getExportPixmapWithAnnotations();
    // Compose the background in the same space Save will tag the capture with.
    const auto image = source.toImage();
    if (image.isNull() || image.colorSpace().isValid()) return source;
    const auto tagged = tagImageWithColorSpace(image, pinExportColorSpace());
    return tagged.colorSpace().isValid() ? QPixmap::fromImage(tagged) : source;
}

BeautifySettings PinWindow::beautifyPanelSettings() const
{
    return m_beautifySettings ? *m_beautifySettings
                              : BeautifySettingsManager::instance().loadSettings();
}

void PinWindow::rememberBeautifyLook(const BeautifySettings& settings)
{
    m_beautifySettings = settings;
    // A chosen file is reread when the panel reopens. A reopened history
    // entry's asset is kept, since the entry can be pruned meanwhile.
    if (settings.historyBackgroundPath.isEmpty()) m_beautifySettings->backgroundImageData.clear();

    auto global = settings;
    auto& manager = BeautifySettingsManager::instance();
    if (global.backgroundType == BeautifyBackgroundType::Image
        && (!global.historyBackgroundPath.isEmpty() || global.backgroundImagePath.isEmpty())) {
        // History owns the asset. The settings store can only restore a file
        // path, which may now contain unrelated pixels or be gone entirely.
        auto previous = manager.loadSettings();
        if (previous.backgroundType == BeautifyBackgroundType::Image
            && !QFileInfo(previous.backgroundImagePath).isReadable())
            previous = BeautifySettings{};
        global.backgroundType = previous.backgroundType;
        global.backgroundColor = previous.backgroundColor;
        global.gradientStartColor = previous.gradientStartColor;
        global.gradientEndColor = previous.gradientEndColor;
        global.gradientAngle = previous.gradientAngle;
        global.backgroundImagePath = previous.backgroundImagePath;
    }
    if (global.backgroundType != BeautifyBackgroundType::Image)
        global.backgroundImagePath.clear();
    global.historyBackgroundPath.clear();
    global.backgroundImageData.clear();
    manager.saveSettings(global);
}

QPixmap PinWindow::acceptBeautifyOutput(const BeautifySettings& settings, bool closingSave)
{
    if (m_backgroundRemovalInProgress || m_choosingSavePath || (m_confirmingClose && !closingSave)
        || m_isDestructing || rejectIfExportInProgress()) return {};
    if (settings.backgroundType == BeautifyBackgroundType::Image && settings.backgroundImageData.isEmpty())
        return {};
    const QPixmap source = beautifySourcePixmap();
    if (source.isNull()) {
        m_toast->showToast(SnapTray::QmlToast::Level::Error, tr("No image available to save"));
        return {};
    }
    rememberBeautifyLook(settings);
    return source;
}

void PinWindow::setHistoryOrigin(const QString& entryId,
                                 const std::optional<BeautifySettings>& beautify)
{
    m_historyDocumentEntryId = entryId;
    m_historyDocumentPixmap = entryId.isEmpty() ? QPixmap() : m_originalPixmap;
    m_beautifySettings = beautify;
}

SnapTray::CaptureSessionWriteRequest PinWindow::beautifiedHistoryRequest(
    const QPixmap& source, const BeautifySettings& settings) const
{
    // The document is the picture a pin reopened from this entry starts from,
    // so, as for a merge, without this pin's opacity and watermark: the
    // reopened pin applies its own, and baking them in would apply them twice.
    QPixmap document = exportPixmapForMerge();
    if (document.isNull()) {
        document = source;
    }
    const QImage documentImage = document.toImage();
    const QSize logicalSize = logicalSizeFromPixmap(document);

    SnapTray::CaptureSessionWriteRequest request;
    request.beautify = settings;
    request.maxEntries = PinWindowSettingsManager::instance().loadMaxCacheFiles();

    // Fallback document: that picture with the pin's own edits flattened in.
    // It keeps the Beautify settings adjustable.
    request.canvasImage = documentImage;
    request.selectionRect = QRect(QPoint(0, 0), logicalSize);
    request.annotationsJson = SnapTray::serializeAnnotationLayer(AnnotationLayer());
    request.devicePixelRatio = document.devicePixelRatio();
    request.canvasLogicalSize = logicalSize;

    // While the pin still shows exactly what its capture produced, the new
    // entry takes over that capture's canvas and annotations instead, so the
    // annotations stay editable when the entry is reopened.
    // Pixels are compared in one format and without colour space: the capture
    // is usually opaque RGB32 (tagged with the display's colour space on
    // macOS), the pin's export always ARGB32, and QImage's == tells those apart.
    const auto comparable = [](QImage image) {
        image = std::move(image).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        image.setColorSpace(QColorSpace());
        image.setDevicePixelRatio(1.0);
        return image;
    };
    if (!m_historyDocumentEntryId.isEmpty() &&
        qFuzzyCompare(document.devicePixelRatio(), m_historyDocumentPixmap.devicePixelRatio()) &&
        comparable(documentImage) == comparable(m_historyDocumentPixmap.toImage())) {
        request.documentSourceEntryId = m_historyDocumentEntryId;
    }

    return request;
}

void PinWindow::onBeautifyCopy(const BeautifySettings& settings)
{
    const QPixmap source = acceptBeautifyOutput(settings);
    if (source.isNull()) return;

    SnapTray::PinExportRequest request;
    request.destination = SnapTray::PinExportRequest::Destination::Clipboard;
    request.source = source.toImage();
    request.beautify = settings;
    request.screenColorSpace = pinExportColorSpace();
    // The clipboard's place is taken now, in the order the user asked: a copy
    // made while this one renders replaces it rather than being overwritten.
    const quint64 clipboardRequest = PlatformFeatures::reserveClipboardRequest();
    // Rendering runs off the GUI thread; the clipboard is written on it.
    const bool started = m_exportRunner->start(
        std::move(request),
        [this, clipboardRequest, historyRequest = beautifiedHistoryRequest(source, settings)](
            const SnapTray::PinExportResult& rendered) mutable {
            if (!rendered.success) {
                if (m_isDestructing) {
                    qWarning() << "PinWindow: Beautify copy failed while the pin closed";
                    return;
                }
                m_toast->showToast(SnapTray::QmlToast::Level::Error,
                                   rendered.renderFailed ? tr("Beautify rendering failed")
                                                         : tr("Copy failed"));
                return;
            }
            historyRequest.resultImage = rendered.image;
            QPointer<PinWindow> safeThis(m_isDestructing ? nullptr : this);
            PlatformFeatures::instance().copyImageToClipboardForGuiAsync(
                rendered.clipboardImage,
                qApp,
                [safeThis, historyRequest = std::move(historyRequest)](
                    PlatformFeatures::ClipboardCopyResult result) {
                    // The copy happened even if the pin was closed meanwhile.
                    if (result == PlatformFeatures::ClipboardCopyResult::Success) {
                        SnapTray::HistoryRecorder::instance().submitCaptureSession(historyRequest);
                    }
                    if (!safeThis || result == PlatformFeatures::ClipboardCopyResult::Superseded) {
                        return;
                    }
                    const bool success = result == PlatformFeatures::ClipboardCopyResult::Success;
                    safeThis->m_toast->showToast(
                        success ? SnapTray::QmlToast::Level::Success : SnapTray::QmlToast::Level::Error,
                        success ? tr("Beautified image copied") : PlatformFeatures::clipboardErrorMessage(result));
                },
                clipboardRequest);
        });
    if (!started) {
        // Only reachable if another export started since the check above.
        m_toast->showToast(SnapTray::QmlToast::Level::Info, tr("Still exporting the previous image"));
    }
}

void PinWindow::onBeautifyExport(const BeautifySettings& settings)
{
    const QPixmap source = acceptBeautifyOutput(settings);
    if (source.isNull()) return;
    // Freeze before rendering so a live frame cannot invalidate the job.
    pauseLiveCapture();
    SnapTray::PinExportRequest request;
    request.destination = SnapTray::PinExportRequest::Destination::ExportDialog;
    request.source = source.toImage();
    request.beautify = settings;
    const quint64 revision = ++m_exportDialogRevision;
    const bool started = m_exportRunner->start(std::move(request), [this, revision](const auto& result) {
        if (m_isDestructing || m_confirmingClose || revision != m_exportDialogRevision) return;
        if (!result.success) {
            emit saveFailed(QString(), tr("Beautify rendering failed"));
            return;
        }
        openImageExport(QPixmap::fromImage(result.image));
    });
    if (!started) {
        m_toast->showToast(SnapTray::QmlToast::Level::Info, tr("Still exporting the previous image"));
    }
}

void PinWindow::onBeautifySave(BeautifySettings settings)
{
    saveBeautified(std::move(settings), false);
}

void PinWindow::saveBeautified(BeautifySettings settings, bool closingSave)
{
    const QPixmap source = acceptBeautifyOutput(settings, closingSave);
    if (source.isNull()) return;
    // The modal picker runs a nested event loop. Keep the edit baseline
    // and history document paired with the pixels accepted above.
    auto edits = editSnapshot();
    if (m_inlineLook) edits.appearance = settings;
    auto history = beautifiedHistoryRequest(source, settings);
    QScopedValueRollback<bool> choosingPath(m_choosingSavePath, true);

    auto& fileSettings = FileSettingsManager::instance();
    QString savePath = fileSettings.loadScreenshotPath();
    QScreen* exportScreen = pinExportScreen();

    FilenameTemplateEngine::Context context;
    context.type = QStringLiteral("Screenshot");
    context.prefix = fileSettings.loadFilenamePrefix();
    const int monitor = QGuiApplication::screens().indexOf(exportScreen);
    if (monitor >= 0) context.monitor = QString::number(monitor);
    if (!m_storedRegions.isEmpty()) context.regionIndex = m_storedRegions.first().index;
    const QSize logicalSourceSize = exportLogicalSize();
    const QSize logicalOutputSize = BeautifyRenderer::calculateOutputSize(logicalSourceSize, settings);
    context.width = logicalOutputSize.width();
    context.height = logicalOutputSize.height();
    context.ext = QStringLiteral("png");
    context.dateFormat = fileSettings.loadDateFormat();
    context.outputDir = savePath;
    const QString templateValue = fileSettings.loadFilenameTemplate();

    SnapTray::PinExportRequest request;
    bool rememberDirectoryOnSuccess = false;
    if (fileSettings.loadAutoSaveScreenshots()) {
        request.destination = SnapTray::PinExportRequest::Destination::UniqueFile;
        request.uniqueSave = {savePath, templateValue, context};
    } else {
        rememberDirectoryOnSuccess = fileSettings.loadUseLastScreenshotSaveLocation();
        const QString manualSavePath =
            fileSettings.resolveManualScreenshotSaveDirectory(rememberDirectoryOnSuccess);
        context.reserveSaveFileSuffix = true;
        QString defaultName = FilenameTemplateEngine::buildUniqueFilePath(
            manualSavePath, templateValue, context, 1);
        const QString filePath = NativeFileDialogUtils::getSaveFileName(
            this,
            tr("Save Beautified Screenshot"),
            defaultName,
            tr("PNG Image (*.png);;JPEG Image (*.jpg *.jpeg);;All Files (*)"));
        if (filePath.isEmpty()) {
            return;
        }
        request.destination = SnapTray::PinExportRequest::Destination::ExactFile;
        request.filePath = filePath;
    }

    request.source = source.toImage();
    request.beautify = settings;
    request.screenColorSpace = pinExportColorSpace();
    startFileExport(std::move(request), source, std::move(edits), rememberDirectoryOnSuccess, std::move(history));
}

void PinWindow::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Alt && m_annotationLayer && m_annotationLayer->snapController().active()) {
        m_annotationLayer->snapController().setSuspended(false);
        update();
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}
