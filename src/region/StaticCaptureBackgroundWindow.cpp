#include "region/StaticCaptureBackgroundWindow.h"

#include "region/CapturePerfRecorder.h"
#include "platform/WindowLevel.h"

#include <QPaintEvent>
#include <QPainter>
#include <QShowEvent>
#include <QtMath>

namespace {

bool preferNativeLayeredBackend()
{
#if defined(Q_OS_WIN) && !defined(QT_NO_DEBUG_OUTPUT)
    return qEnvironmentVariableIntValue("SNAPTRAY_CAPTURE_NATIVE_WINDOWS") > 0;
#else
    return false;
#endif
}

} // namespace

StaticCaptureBackgroundWindow::StaticCaptureBackgroundWindow(QWidget* parent)
    : QWidget(nullptr,
              Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                  Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint)
    , m_useNativeLayeredBackend(preferNativeLayeredBackend())
{
    Q_UNUSED(parent);

    if (m_useNativeLayeredBackend) {
        setAttribute(Qt::WA_NativeWindow);
    }

    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    hide();
}

void StaticCaptureBackgroundWindow::syncToHost(QWidget* host,
                                               const QPixmap& backgroundPixmap,
                                               bool shouldShow)
{
    snaptray::region::CapturePerfScope perfScope("StaticCaptureBackgroundWindow.syncToHost");

    const qint64 previousCacheKey = m_backgroundPixmap.cacheKey();
    const qreal previousDpr = m_backgroundPixmap.devicePixelRatio();
    const QRect previousGeometry = geometry();
    const bool wasVisible = isVisible();

    m_host = host;
    m_backgroundPixmap = backgroundPixmap;

    if (!m_host || !m_host->isVisible() || !shouldShow || m_backgroundPixmap.isNull()) {
        hideOverlay();
        return;
    }

    const QRect globalRect(m_host->mapToGlobal(QPoint(0, 0)), m_host->size());
    const bool geometryChanged = previousGeometry != globalRect;
    if (geometry() != globalRect) {
        setGeometry(globalRect);
    }

    bool becameVisible = false;
    if (!isVisible()) {
        show();
        becameVisible = true;
    }

    if (m_host && (becameVisible || geometryChanged)) {
        m_host->raise();
    }

    const bool backgroundChanged =
        previousCacheKey != m_backgroundPixmap.cacheKey() ||
        !qFuzzyCompare(previousDpr, m_backgroundPixmap.devicePixelRatio());
    if (backgroundChanged || geometryChanged || becameVisible || !wasVisible) {
        update();
    }
}

void StaticCaptureBackgroundWindow::hideOverlay()
{
    hide();
}

void StaticCaptureBackgroundWindow::paintFrame(QPainter& painter, const QPixmap& frame,
                                               const QSize& windowSize, qreal devicePixelRatio)
{
    // At fractional scales Qt rounds the logical screen size, so the window can
    // be up to a logical pixel larger or smaller than the captured frame.
    // Stretching the frame to it would shift everything past the middle.
    constexpr qreal kMaxRoundingDifference = 1.0;
    const QRect windowRect(QPoint(0, 0), windowSize);
    const QSizeF nativeSize = QSizeF(frame.size()) / devicePixelRatio;
    if (qAbs(nativeSize.width() - windowSize.width()) >= kMaxRoundingDifference
        || qAbs(nativeSize.height() - windowSize.height()) >= kMaxRoundingDifference) {
        painter.drawPixmap(windowRect, frame);
        return;
    }

    // The window is opaque, so its uncovered edge still needs pixels.
    const QRect covered(0, 0, qFloor(nativeSize.width()), qFloor(nativeSize.height()));
    const QRegion uncovered = QRegion(windowRect).subtracted(covered);
    if (!uncovered.isEmpty()) {
        painter.save();
        painter.setClipRegion(uncovered, Qt::IntersectClip);
        painter.drawPixmap(windowRect, frame);
        painter.restore();
    }
    painter.drawPixmap(QRectF(QPointF(), nativeSize), frame, QRectF(frame.rect()));
}

void StaticCaptureBackgroundWindow::paintEvent(QPaintEvent* event)
{
    if (m_backgroundPixmap.isNull()) {
        return;
    }

    const QRegion dirtyRegion = event ? event->region() : QRegion(rect());
    QPainter painter(this);
    painter.setClipRegion(dirtyRegion);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    paintFrame(painter, m_backgroundPixmap, size(), devicePixelRatioF());
    m_timeline.mark("Capture.backgroundPainted");
    m_timeline = {};
}

void StaticCaptureBackgroundWindow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    setWindowClickThrough(this, true);
    setWindowFloatingWithoutFocus(this);
    setWindowExcludedFromCapture(this, true);
    setWindowVisibleOnAllWorkspaces(this, true);
    snaptray::region::CapturePerfRecorder::recordValue(
        "StaticCaptureBackgroundWindow.backend",
        m_useNativeLayeredBackend ? QStringLiteral("native-layered-gate")
                                  : QStringLiteral("qt-top-level"));
}
