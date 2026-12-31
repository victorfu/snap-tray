#pragma once

#include <QSize>
#include <QString>

class QObject;
class ToolbarViewModelBase;
class QKeyEvent;
class RegionControlViewModel;
class QQuickItem;

namespace SnapTray {
class QmlFloatingSubToolbar;
class ToolbarOverflowPopup;
class ToolbarTooltipController;

// The widget keeps native focus. Tab visits visible groups in order:
// options, main toolbar, region controls, then back to the host.
namespace ToolbarNavigation {
bool active(QQuickItem* item);
void clear(QQuickItem* item);
QSize applyLayout(QQuickItem* item, const ToolbarViewModelBase& vm, ToolbarOverflowPopup* popup,
                  int width, int keepTool = -1, bool boundsChanged = false);
void showButtonTip(QQuickItem* item, const QObject* vm, ToolbarTooltipController& tooltip,
                   int id, double x, double width, QString (*actionHint)());
bool route(QKeyEvent* event, QQuickItem* main, ToolbarOverflowPopup* overflow,
           QmlFloatingSubToolbar* options, RegionControlViewModel* region = nullptr);
}
} // namespace SnapTray
