#include "region/MagnifierOverlay.h"

#include "platform/WindowLevel.h"
#include "region/CursorColorDotPainter.h"
#include "region/CursorRulerPainter.h"
#include "region/MagnifierPanel.h"

#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QShowEvent>
#include <QCursor>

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

    m_colorLabelDwellTimer.setSingleShot(true);
    m_colorLabelDwellTimer.setInterval(CursorColorDotPainter::kLabelDwellMs);
    connect(&m_colorLabelDwellTimer, &QTimer::timeout, this, [this]() {
        m_colorLabelFadeClock.start();
        m_colorLabelFadeTimer.start();
    });
    m_colorLabelFadeTimer.setInterval(16);
    connect(&m_colorLabelFadeTimer, &QTimer::timeout, this,
            &MagnifierOverlay::advanceColorLabelFade);

    hide();
}

void MagnifierOverlay::syncToHost(QWidget* host,
                                  const QPoint& cursorPos,
                                  const QPixmap* backgroundPixmap,
                                  RegionCaptureSettingsManager::CursorCompanionStyle style,
                                  bool shouldShow,
                                  const QRect& selectionRect)
{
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
    m_cursorPos = effectiveCursorPos;
#endif
    m_style = style;
    // Runs before the early return below: a host that paints the companion
    // itself (Linux) never shows this overlay but still uses its label state.
    updateColorLabelState();

    const bool canRenderMagnifier =
        m_panel && m_backgroundPixmap && !m_backgroundPixmap->isNull();
    const bool canRenderBeaver = !m_beaverPixmap.isNull();
    const bool canRenderCurrentStyle =
        m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Rulers ||
        ((m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Magnifier ||
          m_style == RegionCaptureSettingsManager::CursorCompanionStyle::ColorDot) &&
         canRenderMagnifier) ||
        (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Beaver &&
         canRenderBeaver);

    if (!m_host || !m_host->isVisible() || !shouldShow || !canRenderCurrentStyle) {
        hideOverlay();
        return;
    }

    const QRect globalRect = hostGlobalRect();
    const bool geometryChanged = geometry() != globalRect;
    if (geometryChanged) {
        setGeometry(globalRect);
    }

    const QRegion currentCompanionRegion =
        m_dirtyRegionPlanner.cursorCompanionRegionForCursor(m_style, m_cursorPos, m_host->size());
    const QRegion dirtyRegion = currentCompanionRegion.united(m_lastCompanionRegion);

    if (!isVisible()) {
        show();
        raise();
        m_hasPaintedSinceShow = false;
        m_lastCompanionRegion = currentCompanionRegion;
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
    m_lastCompanionRegion = QRegion();
    m_hasPaintedSinceShow = false;
    hide();
}

void MagnifierOverlay::paintEvent(QPaintEvent* event)
{
    if (!m_hasPaintedSinceShow) {
        const QPoint liveCursorPos = currentHostCursorPos();
        if (!liveCursorPos.isNull() && liveCursorPos != m_cursorPos) {
            m_cursorPos = liveCursorPos;
        }
    }

    QPainter painter(this);
    painter.setClipRegion(event->region());
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    m_hasPaintedSinceShow = true;

    paintCurrentStyle(painter, size());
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

    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::ColorDot) {
        drawColorDot(painter, viewportSize);
        return;
    }

    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::Beaver &&
        !m_beaverPixmap.isNull()) {
        drawBeaver(painter, viewportSize);
    }
}

void MagnifierOverlay::drawColorDot(QPainter& painter, const QSize& viewportSize)
{
    if (!m_panel || !m_backgroundPixmap || m_backgroundPixmap->isNull()) {
        return;
    }

    const QColor color = m_panel->sampleColor(m_cursorPos, *m_backgroundPixmap);
    if (!color.isValid()) {
        return;
    }

    CursorColorDotPainter::paint(painter, viewportSize, m_cursorPos, color,
                                 m_colorLabelProgress, m_colorDotLabelFormat);
}

void MagnifierOverlay::toggleColorDotLabelFormat()
{
    m_colorDotLabelFormat = m_colorDotLabelFormat == CursorColorDotPainter::LabelFormat::Hex
        ? CursorColorDotPainter::LabelFormat::Rgb
        : CursorColorDotPainter::LabelFormat::Hex;
    if (m_style == RegionCaptureSettingsManager::CursorCompanionStyle::ColorDot) {
        requestCompanionRepaint();
    }
}

void MagnifierOverlay::updateColorLabelState()
{
    if (m_style != RegionCaptureSettingsManager::CursorCompanionStyle::ColorDot) {
        m_colorLabelDwellTimer.stop();
        m_colorLabelFadeTimer.stop();
        m_colorLabelProgress = 0.0;
        m_hasColorLabelCursorPos = false;
        return;
    }

    if (m_hasColorLabelCursorPos && m_colorLabelCursorPos == m_cursorPos) {
        return;
    }

    // The cursor moved: hide the label until it rests again. The move already
    // repaints the companion, so no extra repaint is needed here.
    m_colorLabelCursorPos = m_cursorPos;
    m_hasColorLabelCursorPos = true;
    m_colorLabelProgress = 0.0;
    m_colorLabelFadeTimer.stop();
    m_colorLabelDwellTimer.start();
}

void MagnifierOverlay::advanceColorLabelFade()
{
    const qreal progress =
        static_cast<qreal>(m_colorLabelFadeClock.elapsed()) / CursorColorDotPainter::kLabelFadeMs;
    m_colorLabelProgress = qBound(0.0, progress, 1.0);
    if (m_colorLabelProgress >= 1.0) {
        m_colorLabelFadeTimer.stop();
    }
    requestCompanionRepaint();
}

void MagnifierOverlay::requestCompanionRepaint()
{
    if (isVisible() && m_host) {
        update(m_dirtyRegionPlanner.cursorCompanionRegionForCursor(
            m_style, m_cursorPos, m_host->size()));
    }
    emit companionRepaintRequested();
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
