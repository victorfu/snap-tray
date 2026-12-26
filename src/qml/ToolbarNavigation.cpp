#include "ToolbarNavigation.h"

#include "qml/QmlFloatingSubToolbar.h"
#include "qml/RegionControlViewModel.h"
#include "qml/ToolbarOverflowPopup.h"

#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>

namespace SnapTray::ToolbarNavigation {

bool active(QQuickItem* item)
{
    return item && item->window() && item->window()->isVisible()
        && item->property("keyboardActive").toBool();
}

void clear(QQuickItem* item)
{
    if (item)
        item->setProperty("keyboardButton", item->property("noKeyboardButton"));
}

void setButtons(QQuickItem* item, const QVariantList& visible, const QVariantList& overflow)
{
    const bool navigating = active(item);
    item->setProperty("displayButtons", visible);
    item->setProperty("overflowButtons", overflow);
    if (navigating && !active(item)) {
        // If the focused tool moved into More, or More itself disappeared,
        // stay in this group. Never silently return the next key to the host.
        clear(item);
        QMetaObject::invokeMethod(item, "moveKeyboardFocus", Q_ARG(QVariant, -1), Q_ARG(QVariant, false));
    }
}

bool route(QKeyEvent* event, QQuickItem* main, ToolbarOverflowPopup* overflow,
           QmlFloatingSubToolbar* options, RegionControlViewModel* region)
{
    const int key = event->key();
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    const bool tab = (key == Qt::Key_Tab || key == Qt::Key_Backtab)
        && (mods == Qt::NoModifier || mods == Qt::ShiftModifier);
    const bool inMain = active(main);
    const bool inOptions = options && options->hasKeyboardFocus();

    const bool inRegion = region && region->hasKeyboardFocus();
    if (tab) {
        enum Group { Options, Main, Region, Count };
        const bool backwards = key == Qt::Key_Backtab || mods == Qt::ShiftModifier;
        const int step = backwards ? -1 : 1;
        int current = backwards ? Count : -1;
        if (inOptions) current = Options;
        else if (inMain) current = Main;
        else if (inRegion) current = Region;
        if (overflow) overflow->hide();
        if (inMain) clear(main);
        if (inOptions) options->clearKeyboardFocus();
        if (inRegion) region->clearKeyboardFocus();

        for (int next = current + step; next >= 0 && next < Count; next += step) {
            if (next == Options && options && options->enterKeyboardFocus(backwards))
                return true;
            if (next == Main && main && main->window() && main->window()->isVisible()) {
                QMetaObject::invokeMethod(main, "moveKeyboardFocus",
                                          Q_ARG(QVariant, step), Q_ARG(QVariant, false));
                if (active(main)) return true;
            }
            if (next == Region && region) {
                region->setKeyboardFocus(backwards ? RegionControlViewModel::Focus::Ratio
                                                   : RegionControlViewModel::Focus::Radius);
                return true;
            }
        }
        return inMain || inOptions || inRegion;
    }

    if ((!inMain && !inOptions && !inRegion) || mods != Qt::NoModifier)
        return false;
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta)
        return false;
    if (inOptions)
        return options->handleNavigationKey(event);
    if (inRegion)
        return region->handleNavigationKey(event);

    switch (key) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Home:
    case Qt::Key_End: {
        const bool edge = key == Qt::Key_Home || key == Qt::Key_End;
        const bool backwards = key == Qt::Key_Left || key == Qt::Key_Up || key == Qt::Key_End;
        if (overflow) overflow->hide();
        if (edge) clear(main);
        QMetaObject::invokeMethod(main, "moveKeyboardFocus",
                                  Q_ARG(QVariant, backwards ? -1 : 1), Q_ARG(QVariant, !edge));
        return true;
    }
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        // The action can close the host.
        if (!event->isAutoRepeat())
            QMetaObject::invokeMethod(main, "activateKeyboardButton");
        return true;
    default:
        clear(main);
        return key == Qt::Key_Escape;
    }
}

} // namespace SnapTray::ToolbarNavigation
