#include "qml/RegionControlViewModel.h"

#include <QKeyEvent>

RegionControlViewModel::RegionControlViewModel(QObject* parent)
    : QObject(parent)
{
}

void RegionControlViewModel::setKeyboardFocus(Focus focus)
{
    if (focus == m_focus) return;
    m_focus = focus;
    emit keyboardFocusChanged();
}

bool RegionControlViewModel::handleNavigationKey(QKeyEvent* event)
{
    if (!hasKeyboardFocus()) return false;
    switch (event->key()) {
    case Qt::Key_Home: setKeyboardFocus(Focus::Radius); break;
    case Qt::Key_End: setKeyboardFocus(Focus::Ratio); break;
    case Qt::Key_Up:
    case Qt::Key_Down:
        if (radiusFocused() && isRadiusEnabled()) {
            if (event->key() == Qt::Key_Up) incrementRadius();
            else decrementRadius();
            break;
        }
        [[fallthrough]];
    case Qt::Key_Left:
    case Qt::Key_Right:
        setKeyboardFocus(radiusFocused() ? Focus::Ratio : Focus::Radius);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (!event->isAutoRepeat()) {
            if (radiusFocused()) toggleRadius();
            else toggleLock();
        }
        break;
    default:
        clearKeyboardFocus();
        return event->key() == Qt::Key_Escape;
    }
    return true;
}

void RegionControlViewModel::setPopupBelow(bool below)
{
    if (m_popupBelow == below)
        return;

    m_popupBelow = below;
    emit popupBelowChanged();
}

void RegionControlViewModel::setRadiusEnabled(bool enabled)
{
    if (m_radiusEnabled == enabled)
        return;

    m_radiusEnabled = enabled;
    emit radiusEnabledChanged(m_radiusEnabled);

    if (!m_radiusEnabled && m_currentRadius != 0) {
        m_currentRadius = 0;
        emit currentRadiusChanged();
        emit radiusChanged(0);
    }
}

void RegionControlViewModel::setCurrentRadius(int radius)
{
    const int previous = m_currentRadius;
    restoreRadius(radius);
    if (previous != m_currentRadius) emit radiusChanged(m_currentRadius);
}

// Replay updates the bound controls without publishing a user preference.
void RegionControlViewModel::restoreRadius(int radius)
{
    radius = qBound(0, radius, maxRadius());
    if (m_currentRadius == radius)
        return;

    m_currentRadius = radius;
    emit currentRadiusChanged();
}

QString RegionControlViewModel::ratioText() const
{
    return QStringLiteral("%1:%2").arg(m_ratioWidth).arg(m_ratioHeight);
}

void RegionControlViewModel::setLockedRatio(int w, int h)
{
    if (w > 0 && h > 0) {
        m_ratioWidth = w;
        m_ratioHeight = h;
        emit ratioLockChanged();
    }
}

void RegionControlViewModel::toggleRadius()
{
    m_radiusEnabled = !m_radiusEnabled;
    emit radiusEnabledChanged(m_radiusEnabled);

    if (!m_radiusEnabled && m_currentRadius != 0) {
        m_currentRadius = 0;
        emit currentRadiusChanged();
        emit radiusChanged(0);
    }
}

void RegionControlViewModel::toggleLock()
{
    m_ratioLocked = !m_ratioLocked;
    emit ratioLockChanged();
    emit lockChanged(m_ratioLocked);
}

void RegionControlViewModel::incrementRadius()
{
    int newRadius = qMin(maxRadius(), m_currentRadius + 5);
    if (newRadius != m_currentRadius) {
        m_currentRadius = newRadius;
        emit currentRadiusChanged();
        emit radiusChanged(m_currentRadius);
    }
}

void RegionControlViewModel::decrementRadius()
{
    int newRadius = qMax(0, m_currentRadius - 5);
    if (newRadius != m_currentRadius) {
        m_currentRadius = newRadius;
        emit currentRadiusChanged();
        emit radiusChanged(m_currentRadius);
    }
}
