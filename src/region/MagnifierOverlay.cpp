#include "region/MagnifierOverlay.h"

#include "platform/WindowLevel.h"
#include "region/CursorRulerPainter.h"
#include "region/MagnifierPanel.h"
#include <QPainterPath>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QShowEvent>
#include <QCursor>
#include "ui/DesignSystem.h"
#include <QRadialGradient>

MagnifierOverlay::MagnifierOverlay(MagnifierPanel* panel, QWidget* parent)
    : QWidget(nullptr,
              Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                  Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint)
    , m_panel(panel)
    , m_beaverPixmap(QStringLiteral(":/icons/icons/cursor-beaver.png"))
{
    Q_UNUSED(parent);

    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);

    m_transition.setStartValue(0.0);
    m_transition.setEndValue(1.0);
    m_transition.setDuration(SmartFocus::kTransitionMs);
    m_transition.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_transition, &QVariantAnimation::valueChanged, this, [this] {
        emit companionRepaintRequested();
    }, Qt::QueuedConnection);

    hide();
}

void MagnifierOverlay::syncToHost(QWidget* host,
                                  const QPoint& cursorPos,
                                  const QPixmap* backgroundPixmap,
                                  RegionCaptureSettingsManager::CursorCompanionStyle style,
                                  bool shouldShow,
                                  const QRect& selectionRect,
                                  const QRect& focusTarget,
                                  qreal captureDpr)
{
    const bool stableFocus = focusTarget.isValid() && focusTarget == m_focusTarget &&
        m_transition.state() == QAbstractAnimation::Stopped && m_cursorPos != cursorPos &&
        m_host == host && m_backgroundPixmap == backgroundPixmap && m_captureDpr == captureDpr;
    m_selectionRect = selectionRect;
    m_host = host;
    m_backgroundPixmap = backgroundPixmap;
#ifdef Q_OS_LINUX
    // Linux paints in the host, whose dirty and clip regions use this cursor
    // snapshot. Resampling the live cursor can flip the companion outside the
    // host's clip region while a selection drag event is being processed.
    m_cursorPos = cursorPos;
#else
    const QPoint liveCursorPos = currentHostCursorPos();
    const QPoint effectiveCursorPos = liveCursorPos.isNull() ? cursorPos : liveCursorPos;
    m_cursorPos = style == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus
        ? cursorPos : effectiveCursorPos;
#endif
    m_style = style;
    const bool canRenderMagnifier =
        m_panel && m_backgroundPixmap && !m_backgroundPixmap->isNull();
    m_captureDpr = captureDpr;
    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus &&
        !selectionRect.isValid()) {
        updateSpotlight(focusTarget);
    } else {
        m_transition.stop();
        m_focusTarget = {};
        m_motionClock.invalidate();
    }
    const bool canRenderBeaver = !m_beaverPixmap.isNull();
    const bool canRenderCurrentStyle =
        m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Rulers ||
        m_style == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus ||
        (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier && canRenderMagnifier) ||
        (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Beaver &&
         canRenderBeaver);

    if (!m_host || !m_host->isVisible() || !shouldShow || !canRenderCurrentStyle) {
        // The host can paint the transition while the separate window is hidden.
        m_lastCompanionRegion = {};
        m_hasPaintedSinceShow = false;
        hide();
        return;
    }

    const QRect globalRect = hostGlobalRect();
    const bool geometryChanged = geometry() != globalRect;
    if (geometryChanged) {
        setGeometry(globalRect);
    }
    // The toolbar is shown and raised after this window, and a click raises
    // the host together with the toolbar it owns.
    keepWindowAboveOwnWindows(this);

    const QRegion currentCompanionRegion = companionRegion();
    if (stableFocus && isVisible() && !geometryChanged &&
        currentCompanionRegion == m_lastCompanionRegion && m_hintExclusion == m_lastHintExclusion) {
        return;
    }
    m_lastHintExclusion = m_hintExclusion;
    const QRegion dirtyRegion = currentCompanionRegion.united(m_lastCompanionRegion);

    if (!isVisible()) {
        m_hasPaintedSinceShow = false;
        m_lastCompanionRegion = currentCompanionRegion;
        show();
        raise();
        repaint();
        return;
    }

    m_lastCompanionRegion = currentCompanionRegion;
    if (!dirtyRegion.isEmpty()) {
        repaint(dirtyRegion);
    } else if (geometryChanged) {
        repaint();
    }
}

void MagnifierOverlay::hideOverlay()
{
    m_transition.stop();
    m_focusTarget = {};
    m_motionClock.invalidate();
    m_lastCompanionRegion = QRegion();
    m_hasPaintedSinceShow = false;
    hide();
}

void MagnifierOverlay::paintEvent(QPaintEvent* event)
{
    if (!m_hasPaintedSinceShow && m_style != RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus) {
        const QPoint liveCursorPos = currentHostCursorPos();
        if (!liveCursorPos.isNull() && liveCursorPos != m_cursorPos) {
            m_cursorPos = liveCursorPos;
            // The cursor can move between a screen switch and native exposure.
            // The next repaint must erase the position we actually draw.
            m_lastCompanionRegion = companionRegion();
        }
    }

    QPainter painter(this);
    painter.setClipRegion(event->region());
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const bool firstPaint = !m_hasPaintedSinceShow;
    m_hasPaintedSinceShow = true;
    paintCurrentStyle(painter, size());
    if (firstPaint) {
        emit firstFramePainted();
    }
}

void MagnifierOverlay::paintFallback(QPainter& painter, const QSize& viewportSize)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    paintCurrentStyle(painter, viewportSize);
    painter.restore();
}

void MagnifierOverlay::paintCurrentStyle(QPainter& painter, const QSize& viewportSize)
{
    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus) {
        if (!m_selectionRect.isValid()) paintSpotlight(painter);
        if (!m_focusTarget.isValid()) drawFocusFrame(painter);
        return;
    }
    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier) {
        if (!m_panel || !m_backgroundPixmap || m_backgroundPixmap->isNull()) {
            return;
        }
        m_panel->draw(painter, m_cursorPos, viewportSize, *m_backgroundPixmap);
        return;
    }

    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Rulers) {
        const qreal devicePixelRatio = m_host ? m_host->devicePixelRatioF() : devicePixelRatioF();
        CursorRulerPainter::paint(painter, viewportSize, m_cursorPos, m_selectionRect,
                                  devicePixelRatio);
        return;
    }

    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Beaver &&
        !m_beaverPixmap.isNull()) {
        drawBeaver(painter, viewportSize);
    }
}

QRegion MagnifierOverlay::companionRegion() const
{
    if (!m_host) return {};
    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::SmartFocus &&
        !m_selectionRect.isValid()) {
        return spotlightRect().toAlignedRect().adjusted(-3, -3, 3, 3).intersected(m_host->rect());
    }
    return m_dirtyRegionPlanner.cursorCompanionRegionForCursor(
        m_style, m_cursorPos, m_host->size(), m_selectionRect);
}

QRectF MagnifierOverlay::spotlightRect() const
{
    if (!m_focusTarget.isValid()) {
        const int radius = m_spotRadius;
        return QRectF(m_cursorPos.x() - radius, m_cursorPos.y() - radius, 2 * radius, 2 * radius);
    }
    if (m_transition.state() != QAbstractAnimation::Running) return m_focusTarget;
    const qreal t = m_transition.currentValue().toReal();
    const QRectF end(m_focusTarget);
    return QRectF(m_transitionStart.topLeft() * (1 - t) + end.topLeft() * t,
                  m_transitionStart.size() * (1 - t) + end.size() * t);
}

void MagnifierOverlay::updateSpotlight(const QRect& target)
{
    constexpr int kSampleMs = 32;
    constexpr int kFastDistance = 18;
    if (!m_motionClock.isValid() || m_motionClock.hasExpired(kSampleMs)) {
        m_spotRadius = m_motionClock.isValid() && !m_motionClock.hasExpired(3 * kSampleMs)
                && (m_cursorPos - m_motionOrigin).manhattanLength() > kFastDistance
            ? SmartFocus::kMovingRadius : SmartFocus::kSpotRadius;
        m_motionOrigin = m_cursorPos;
        m_motionClock.start();
    }
    if (target == m_focusTarget) return;
    m_transitionStart = spotlightRect();
    m_transition.stop();
    m_focusTarget = target;
    if (target.isValid()) m_transition.start();
}

void MagnifierOverlay::paintSpotlight(QPainter& painter)
{
    if (!m_backgroundPixmap || m_backgroundPixmap->isNull()) return;
    const QRectF area = spotlightRect();
    const QRectF source(area.topLeft() * m_captureDpr, area.size() * m_captureDpr);
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    if (m_hintExclusion.isValid() && area.intersects(m_hintExclusion)) {
        painter.setClipRegion(QRegion(area.toAlignedRect().adjusted(-3, -3, 3, 3))
                                  .subtracted(m_hintExclusion), Qt::IntersectClip);
    }
    if (m_focusTarget.isValid()) {
        // Restore the undimmed pixels at their original scale, never zoom them.
        painter.drawPixmap(area, *m_backgroundPixmap, source);
        const QColor accent = DesignSystem::instance().captureSelectionAccent();
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0, 0, 0, 130), 3));
        painter.drawRect(area);
        painter.setPen(QPen(accent, 1.5));
        painter.drawRect(area);
    } else {
        // Limit alpha compositing to the small spotlight tile. DestinationIn
        // must never run against the host's own backing store.
        QPixmap tile((area.size() * m_captureDpr).toSize());
        tile.setDevicePixelRatio(m_captureDpr);
        tile.fill(Qt::transparent);
        QPainter mask(&tile);
        const QRectF local(QPointF(), area.size());
        mask.drawPixmap(local, *m_backgroundPixmap, source);
        QRadialGradient fade(local.center(), area.width() / 2);
        fade.setColorAt(0, Qt::black);
        fade.setColorAt(0.32, Qt::black);
        fade.setColorAt(1, Qt::transparent);
        mask.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        mask.fillRect(local, fade);
        mask.end();
        painter.drawPixmap(area.topLeft(), tile);
    }
    painter.restore();
}

void MagnifierOverlay::drawFocusFrame(QPainter& painter)
{
    const QRect frame = SmartFocus::frame(m_cursorPos, m_selectionRect);
    const qreal arm = qMin<qreal>(SmartFocus::kArm, qMin(frame.width(), frame.height()) / 2.0);
    const qreal radius = qMin(3.0, arm);
    QPainterPath path;
    for (int x : {-1, 1}) {
        for (int y : {-1, 1}) {
            const QPointF corner(x > 0 ? frame.left() : frame.right(),
                                 y > 0 ? frame.top() : frame.bottom());
            path.moveTo(corner + QPointF(x * arm, 0));
            path.lineTo(corner + QPointF(x * radius, 0));
            path.quadTo(corner, corner + QPointF(0, y * radius));
            path.lineTo(corner + QPointF(0, y * arm));
        }
    }
    painter.strokePath(path, QPen(QColor(0, 0, 0, 170), 3, Qt::SolidLine, Qt::RoundCap));
    painter.strokePath(path, QPen(Qt::white, 1.5, Qt::SolidLine, Qt::RoundCap));
}

void MagnifierOverlay::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    setWindowClickThrough(this, true);
    setWindowExcludedFromCapture(this, true);
    setWindowVisibleOnAllWorkspaces(this, true);
    raiseWindowAboveOverlays(this);
    raise();
}

QRect MagnifierOverlay::hostGlobalRect() const
{
    if (!m_host) {
        return QRect();
    }

    return QRect(m_host->mapToGlobal(QPoint(0, 0)), m_host->size());
}

QPoint MagnifierOverlay::currentHostCursorPos() const
{
    if (!m_host || !m_host->isVisible()) {
        return QPoint();
    }

    QPoint localPos = m_host->mapFromGlobal(QCursor::pos());
    const int maxX = qMax(0, m_host->width() - 1);
    const int maxY = qMax(0, m_host->height() - 1);
    localPos.setX(qBound(0, localPos.x(), maxX));
    localPos.setY(qBound(0, localPos.y(), maxY));
    return localPos;
}

void MagnifierOverlay::drawBeaver(QPainter& painter, const QSize& viewportSize)
{
    const QRect iconRect =
        m_dirtyRegionPlanner.beaverRectForCursor(m_cursorPos, viewportSize);
    if (!iconRect.isValid()) {
        return;
    }

    painter.drawPixmap(iconRect, m_beaverPixmap);
}
