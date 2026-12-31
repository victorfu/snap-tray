#include "ToolbarNavigation.h"

#include "qml/QmlFloatingSubToolbar.h"
#include "qml/RegionControlViewModel.h"
#include "qml/ToolbarOverflowPopup.h"
#include "qml/ToolbarOverflowLayout.h"
#include "qml/ToolbarViewModelBase.h"
#include "qml/ToolbarTooltipController.h"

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

QSize applyLayout(QQuickItem* item, const ToolbarViewModelBase& vm, ToolbarOverflowPopup* popup,
                  int width, int keepTool, bool boundsChanged)
{
    auto buttons = vm.buttons();
    if (!vm.ocrAvailable())
        buttons.removeIf([](const QVariant& button) { return button.toMap().value(QStringLiteral("isOCR")).toBool(); });
    const ToolbarLayoutMetrics metrics{
        item->property("buttonWidth").toInt(), item->property("buttonSpacing").toInt(),
        item->property("separatorWidth").toInt(), item->property("margin").toInt(),
        item->property("dragHandleWidth").toInt(), item->property("contentSpacing").toInt(),
        item->property("groupGap").toInt()};
    const auto layout = computeToolbarOverflow(buttons, width, vm.activeTool(), metrics, keepTool);
    const bool overflowChanged = item->property("overflowButtons").toList() != layout.overflowButtons;
    if (popup && (boundsChanged || overflowChanged)) popup->hide();

    const bool navigating = active(item);
    // The first assignment replaces the QML binding to the unfiltered model.
    if (item->property("constrainedWidth").toInt() < 0
        || item->property("displayButtons").toList() != layout.visibleButtons)
        item->setProperty("displayButtons", layout.visibleButtons);
    if (overflowChanged) item->setProperty("overflowButtons", layout.overflowButtons);
    if (navigating && !active(item)) {
        // If the focused tool moved into More, or More itself disappeared,
        // stay in this group. Never silently return the next key to the host.
        clear(item);
        QMetaObject::invokeMethod(item, "moveKeyboardFocus", Q_ARG(QVariant, -1), Q_ARG(QVariant, false));
    }
    item->setProperty("showDragHandle", layout.showDragHandle);
    item->setProperty("constrainedWidth", layout.width);
    return QSize(layout.width, item->property("barHeight").toInt());
}

void showButtonTip(QQuickItem* item, const QObject* vm, ToolbarTooltipController& tooltip,
                   int id, double x, double width, QString (*actionHint)())
{
    if (!item || !item->window() || !vm) return;
    QString tip;
    if (id == item->property("moreKeyboardButton").toInt()) {
        tip = item->property("moreTooltipText").toString();
    } else {
        const auto buttons = vm->property("buttons").toList();
        for (const auto& button : buttons) {
            const auto map = button.toMap();
            if (map.value(QStringLiteral("id")).toInt() != id) continue;
            tip = map.value(QStringLiteral("tooltip")).toString();
            if (vm->property("suggestedTools").toList().contains(id))
                tip += QStringLiteral(" · ") + actionHint() + QStringLiteral(" (Shift+F10)");
            break;
        }
    }
    if (tip.isEmpty()) return tooltip.hide();
    auto* view = item->window();
    const QRect anchor(view->x() + qRound(x), view->y(), qRound(width), view->height());
    if (active(item))
        tooltip.showFor(tip, anchor, view, TooltipPlacement::Above);
    else
        tooltip.showOnHover(tip, anchor, view, TooltipPlacement::Above);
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
