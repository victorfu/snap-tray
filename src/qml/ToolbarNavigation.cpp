#include "ToolbarNavigation.h"

#include "qml/QmlFloatingSubToolbar.h"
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

bool route(QKeyEvent* event, QQuickItem* main, ToolbarOverflowPopup* overflow,
           QmlFloatingSubToolbar* options)
{
    const int key = event->key();
    const auto mods = event->modifiers() & ~Qt::KeypadModifier;
    const bool tab = (key == Qt::Key_Tab || key == Qt::Key_Backtab)
        && (mods == Qt::NoModifier || mods == Qt::ShiftModifier);
    const bool inMain = active(main);
    const bool inOptions = options && options->hasKeyboardFocus();

    if (tab) {
        const bool backwards = key == Qt::Key_Backtab || mods == Qt::ShiftModifier;
        if (overflow) overflow->hide();
        if (inMain) clear(main);
        if (inOptions) options->clearKeyboardFocus();
        if (!inMain && !inOptions && !backwards && options && options->enterKeyboardFocus(false))
            return true;
        if (backwards && inMain && options)
            options->enterKeyboardFocus(true);
        if (inMain || (inOptions && backwards))
            return true;
        if (main && main->window() && main->window()->isVisible()) {
            QMetaObject::invokeMethod(main, "moveKeyboardFocus",
                                      Q_ARG(QVariant, backwards ? -1 : 1), Q_ARG(QVariant, false));
            if (active(main)) return true;
        }
        return inOptions || (backwards && options && options->enterKeyboardFocus(true));
    }

    if ((!inMain && !inOptions) || mods != Qt::NoModifier)
        return false;
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta)
        return false;
    if (inOptions)
        return options->handleNavigationKey(event);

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
